/* by @mmoroca & Arena.AI 2026 (http://arena.ai/) */

/*
 * Dedicated MS-DOS 80386 / 386SX / 2-MB-RAM hardware compatibility & memory layer.
 *
 * Linked into every target of sdl3-dos-386 via CMake (-Wl,--wrap=...) without
 * modifying the upstream SDL3 submodule, so both the included suite and future
 * user programs inherit every 386 optimization automatically:
 *
 * 1. Physical RAM budget for 2 MB 386SX machines (~880 KB free XMS above 1 MB):
 *    - Shrinks DJGPP's default 512 KB stack (_stklen) to 64 KB (-448 KB RAM).
 *    - Leaves SDL_RunApp()'s heap policy intact: static code/data/BSS/stack stay
 *      locked for hardware ISRs while dynamic malloc() blocks stay unlocked so
 *      CWSDPMI never runs out of unpinned page frames during asset loading.
 *
 * 2. Zero-latency 32-bit protected-mode IRQ 1 keyboard handling:
 *    - Upstream SDL3 chains IRQ 1 (INT 09h) to real-mode BIOS and drains the BIOS
 *      queue every frame with INT 16h (__dpmi_int), causing ~90-120 protected/real
 *      mode switches per second plus 30 heap allocations/sec (SDL_SendKeyboardText)
 *      when holding printable keys like SPACE on a 386SX.
 *    - Installs a locked 32-bit protected-mode IRET wrapper on vector 0x09 without
 *      chaining to BIOS INT 09h, short-circuits INT 16h buffer drains without mode
 *      switches, suppresses hardware typematic repeat floods on already-held keys
 *      (except Backspace), and skips SDL_SendKeyboardText when text input is off.
 *
 * 3. VGA Mode 13h direct framebuffer & non-VESA clean exit:
 *    - Enables SDL_DOS_ALLOW_DIRECT_FRAMEBUFFER=1 by default.
 *    - Guards DOSVESA_SetDisplayMode against desktop_mode.internal == NULL on pure
 *      VGA 320x200 hardware without VBE so SDL_Quit() cleanly restores text mode.
 *
 * 4. 8254 PIT frame pacing (--wrap=SDL_SYS_DelayNS):
 *    - Uses uclock() + DOS_Yield() instead of BIOS INT 15h AH=86h delay(1).
 *    - Uses a single 32x32->64 reciprocal multiply for sub-4.29s delays, avoiding
 *      expensive software 64-bit __udivdi3 division on 80386 CPUs.
 *
 * 5. Partial dirty-rect & zero-VRAM palette-only ISA VGA transfer
 *    (--wrap=DOSVESA_UpdateWindowFramebuffer):
 *    - Transfers only modified full-width bands OR arbitrary dirty sub-rectangles
 *      over the 8/16-bit ISA VGA bus once frame 1 has programmed the VGA DAC.
 *    - Tracks SDL_Palette::version so palette changes stay synchronized with the
 *      VGA DAC even during partial-rect updates, and supports numrects == 0 for
 *      zero-VRAM-copy palette fades (programming only the 768-byte VGA DAC).
 */

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#ifdef __DJGPP__
#include <dpmi.h>
#include <dos.h>
#include <go32.h>
#include <stdint.h>
#include <sys/movedata.h>
#include <time.h>

/* 64 KB stack saves 448 KB of extended RAM compared to DJGPP's 512 KB default. */
unsigned _stklen = 65536U;

typedef struct SDL_VideoDevice SDL_VideoDevice;
typedef struct SDL_VideoDisplay SDL_VideoDisplay;

extern bool __real_DOSVESA_SetDisplayMode(SDL_VideoDevice *_this,
                                          SDL_VideoDisplay *display,
                                          SDL_DisplayMode *mode);
extern bool __real_DOSVESA_UpdateWindowFramebuffer(SDL_VideoDevice *device,
                                                   SDL_Window *window,
                                                   const SDL_Rect *rects,
                                                   int numrects);
extern bool __real_DOS_HookInterrupt(int irq, void (*handler)(void),
                                     void *old_handler);
extern void __real_DOS_UnhookInterrupt(int irq, void *old_handler);
extern int __real___dpmi_int(int vector, __dpmi_regs *regs);
extern bool __real_SDL_SendKeyboardKey(Uint64 timestamp, SDL_KeyboardID devid,
                                       int rawcode, SDL_Scancode scancode,
                                       bool down);
extern bool __real_SDL_SendKeyboardText(const char *text);
extern void DOS_Yield(void);

static bool g_initial_full_present_done;
static Uint32 g_last_palette_version;
static volatile bool g_kb_pm_active;
static void (*volatile g_sdl_kb_handler)(void);
static _go32_dpmi_seginfo g_orig_kb_vec;
static _go32_dpmi_seginfo g_kb_iret_wrapper;

__attribute__((constructor))
static void dos_compat_init_hints(void)
{
    (void)SDL_SetHintWithPriority(SDL_HINT_DOS_ALLOW_DIRECT_FRAMEBUFFER,
                                  "1", SDL_HINT_DEFAULT);
}

static void dos_pm_keyboard_isr(void)
{
    void (*handler)(void) = g_sdl_kb_handler;
    if (handler) {
        handler();
    }
}

bool __wrap_DOS_HookInterrupt(int irq, void (*handler)(void),
                              void *old_handler)
{
    if (irq != 1 || !handler) {
        return __real_DOS_HookInterrupt(irq, handler, old_handler);
    }

    g_sdl_kb_handler = handler;
    (void)_go32_dpmi_lock_code((void *)(uintptr_t)dos_pm_keyboard_isr, 128UL);
    (void)_go32_dpmi_lock_code((void *)(uintptr_t)handler, 512UL);
    (void)_go32_dpmi_lock_data((void *)&g_sdl_kb_handler,
                               sizeof(g_sdl_kb_handler));

    if (_go32_dpmi_get_protected_mode_interrupt_vector(0x09,
                                                       &g_orig_kb_vec) != 0) {
        return __real_DOS_HookInterrupt(irq, handler, old_handler);
    }

    g_kb_iret_wrapper.pm_offset = (unsigned long)(uintptr_t)dos_pm_keyboard_isr;
    g_kb_iret_wrapper.pm_selector = (unsigned short)_go32_my_cs();
    if (_go32_dpmi_allocate_iret_wrapper(&g_kb_iret_wrapper) != 0) {
        return __real_DOS_HookInterrupt(irq, handler, old_handler);
    }
    if (_go32_dpmi_set_protected_mode_interrupt_vector(
            0x09, &g_kb_iret_wrapper) != 0) {
        (void)_go32_dpmi_free_iret_wrapper(&g_kb_iret_wrapper);
        return __real_DOS_HookInterrupt(irq, handler, old_handler);
    }

    g_kb_pm_active = true;
    return true;
}

void __wrap_DOS_UnhookInterrupt(int irq, void *old_handler)
{
    if (irq == 1 && g_kb_pm_active) {
        g_kb_pm_active = false;
        (void)_go32_dpmi_set_protected_mode_interrupt_vector(0x09,
                                                             &g_orig_kb_vec);
        (void)_go32_dpmi_free_iret_wrapper(&g_kb_iret_wrapper);
        g_sdl_kb_handler = NULL;
        return;
    }
    __real_DOS_UnhookInterrupt(irq, old_handler);
}

int __wrap___dpmi_int(int vector, __dpmi_regs *regs)
{
    /* When IRQ 1 runs purely in protected mode, BIOS keyboard buffer stays empty;
       answer INT 16h AH=01h immediately with ZF=1 (empty) without mode switch. */
    if (vector == 0x16 && g_kb_pm_active && regs) {
        regs->x.flags |= 0x0040U;
        regs->x.ax = 0U;
        return 0;
    }
    return __real___dpmi_int(vector, regs);
}

bool __wrap_SDL_SendKeyboardKey(Uint64 timestamp, SDL_KeyboardID devid,
                                int rawcode, SDL_Scancode scancode, bool down)
{
    if (down && (int)scancode > 0 && scancode < SDL_SCANCODE_COUNT &&
        scancode != SDL_SCANCODE_BACKSPACE) {
        const bool *state = SDL_GetKeyboardState(NULL);
        if (state && state[scancode]) {
            return false;
        }
    }
    return __real_SDL_SendKeyboardKey(timestamp, devid, rawcode, scancode,
                                      down);
}

bool __wrap_SDL_SendKeyboardText(const char *text)
{
    SDL_Window *focus = SDL_GetKeyboardFocus();
    if (!focus || !SDL_TextInputActive(focus)) {
        return false;
    }
    return __real_SDL_SendKeyboardText(text);
}

bool __wrap_DOSVESA_SetDisplayMode(SDL_VideoDevice *_this,
                                   SDL_VideoDisplay *display,
                                   SDL_DisplayMode *mode)
{
    g_initial_full_present_done = false;
    g_last_palette_version = 0U;
    if (!mode || !mode->internal) {
        return true;
    }
    return __real_DOSVESA_SetDisplayMode(_this, display, mode);
}

bool __wrap_DOSVESA_UpdateWindowFramebuffer(SDL_VideoDevice *device,
                                            SDL_Window *window,
                                            const SDL_Rect *rects,
                                            int numrects)
{
    SDL_Surface *surface;
    SDL_Palette *pal;
    int i;
    int total_area = 0;

    if (!window || numrects <= 0 || !g_initial_full_present_done) {
        const bool ok = __real_DOSVESA_UpdateWindowFramebuffer(
            device, window, rects, numrects);
        if (ok && window) {
            surface = SDL_GetWindowSurface(window);
            pal = surface ? SDL_GetSurfacePalette(surface) : NULL;
            if (pal) {
                g_last_palette_version = pal->version;
            }
            if (numrects > 0) {
                g_initial_full_present_done = true;
            }
        }
        return ok;
    }

    surface = SDL_GetWindowSurface(window);
    if (!surface || surface->format != SDL_PIXELFORMAT_INDEX8 ||
        surface->w != 320 || surface->h != 200 || surface->pitch != 320 ||
        !surface->pixels) {
        return __real_DOSVESA_UpdateWindowFramebuffer(
            device, window, rects, numrects);
    }

    /* Keep VGA DAC synchronized if the palette changed before a partial update. */
    pal = SDL_GetSurfacePalette(surface);
    if (pal && pal->version != g_last_palette_version) {
        if (!__real_DOSVESA_UpdateWindowFramebuffer(device, window, NULL, 0)) {
            return false;
        }
        g_last_palette_version = pal->version;
    }

    for (i = 0; i < numrects; ++i) {
        int rx = rects[i].x;
        int ry = rects[i].y;
        int rw = rects[i].w;
        int rh = rects[i].h;
        if (rx < 0) { rw += rx; rx = 0; }
        if (ry < 0) { rh += ry; ry = 0; }
        if (rx + rw > 320) { rw = 320 - rx; }
        if (ry + rh > 200) { rh = 200 - ry; }
        if (rw > 0 && rh > 0) {
            total_area += rw * rh;
        }
    }

    if (total_area <= 0) {
        return true;
    }
    /* When almost the full screen is dirty, one contiguous 64 KB transfer wins. */
    if (total_area >= 56000) {
        return __real_DOSVESA_UpdateWindowFramebuffer(
            device, window, rects, numrects);
    }

    for (i = 0; i < numrects; ++i) {
        int rx = rects[i].x;
        int ry = rects[i].y;
        int rw = rects[i].w;
        int rh = rects[i].h;
        if (rx < 0) { rw += rx; rx = 0; }
        if (ry < 0) { rh += ry; ry = 0; }
        if (rx + rw > 320) { rw = 320 - rx; }
        if (ry + rh > 200) { rh = 200 - ry; }
        if (rw <= 0 || rh <= 0) {
            continue;
        }
        if (rx == 0 && rw == 320) {
            dosmemput((const Uint8 *)surface->pixels + (ry * 320),
                      (size_t)(rh * 320),
                      0xA0000UL + (unsigned long)(ry * 320));
        } else {
            const Uint8 *sp = (const Uint8 *)surface->pixels + (ry * 320) + rx;
            unsigned long dst = 0xA0000UL + (unsigned long)((ry * 320) + rx);
            int row;
            for (row = 0; row < rh; ++row) {
                dosmemput(sp, (size_t)rw, dst);
                sp += 320;
                dst += 320UL;
            }
        }
    }
    return true;
}

void __wrap_SDL_SYS_DelayNS(Uint64 ns)
{
    uclock_t start;
    uclock_t ticks_needed;

    if (ns == 0ULL) {
        return;
    }
    /* 32x32->64 multiply avoids slow software 64-bit __udivdi3 on 80386 CPUs:
       floor(2^32 * 1193180 / 10^9) = 5124669 (accurate to <0.0001% for <=4.29s). */
    if (ns < 0x100000000ULL && (Uint64)UCLOCKS_PER_SEC == 1193180ULL) {
        ticks_needed = (uclock_t)(((Uint64)(Uint32)ns * 5124669ULL) >> 32);
    } else {
        ticks_needed = (uclock_t)((ns * (Uint64)UCLOCKS_PER_SEC) / 1000000000ULL);
    }
    if (ticks_needed <= 0) {
        ticks_needed = 1;
    }
    start = uclock();
    while ((uclock() - start) < ticks_needed) {
        DOS_Yield();
    }
}
#else
typedef int sdl3_dos_compat_unused_t;
#endif
