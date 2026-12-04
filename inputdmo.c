/* Standalone INPUTDMO source optimized for 80386SX / 2 MB RAM.
 * by @mmoroca & Arena.AI 2026 (http://arena.ai/)
 * SDL3-DOS 386+ input diagnostic; keyboard table pages show SDL scancodes,
 * not raw BIOS port 60h scan bytes. /L enables optional startup/exit log.
 *
 * 386SX optimizations:
 * - O(1) 256-entry glyph lookup table (replaces O(60) linear scan per char).
 * - Dirty-flag presentation: zero redraw and zero ISA VGA writes while idle.
 * - Integer mouse tracking from events (avoids per-frame float INT 7 traps).
 * - Contiguous memset horizontal spans for rects/boxes.
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define W 320
#define H 200
#define DOS_PIXEL_FORMAT_PROPERTY "SDL_PIXELFORMAT"
#define LOG_FILE "INPUTDMO.LOG"
#define BLACK 0
#define WHITE 1
#define CYAN 31
#define GREEN 28
#define YELLOW 252
#define RED 224
#define GRAY 146
#define ORANGE 240
#define PURPLE 131
#define COUNT(a) (sizeof(a)/sizeof((a)[0]))

typedef struct Glyph {
    char character;
    Uint8 rows[7];
} Glyph;

static const Glyph font_5x7[] = {
    { 'A', { 14,17,17,31,17,17,17 } }, { 'B', { 30,17,17,30,17,17,30 } },
    { 'C', { 14,17,16,16,16,17,14 } }, { 'D', { 30,17,17,17,17,17,30 } },
    { 'E', { 31,16,16,30,16,16,31 } }, { 'F', { 31,16,16,30,16,16,16 } },
    { 'G', { 14,17,16,23,17,17,15 } }, { 'H', { 17,17,17,31,17,17,17 } },
    { 'I', { 31,4,4,4,4,4,31 } }, { 'J', { 7,2,2,2,18,18,12 } },
    { 'K', { 17,18,20,24,20,18,17 } }, { 'L', { 16,16,16,16,16,16,31 } },
    { 'M', { 17,27,21,21,17,17,17 } }, { 'N', { 17,25,21,19,17,17,17 } },
    { 'O', { 14,17,17,17,17,17,14 } }, { 'P', { 30,17,17,30,16,16,16 } },
    { 'Q', { 14,17,17,17,21,18,13 } }, { 'R', { 30,17,17,30,20,18,17 } },
    { 'S', { 15,16,16,14,1,1,30 } }, { 'T', { 31,4,4,4,4,4,4 } },
    { 'U', { 17,17,17,17,17,17,14 } }, { 'V', { 17,17,17,17,17,10,4 } },
    { 'W', { 17,17,17,21,21,21,10 } }, { 'X', { 17,17,10,4,10,17,17 } },
    { 'Y', { 17,17,10,4,4,4,4 } }, { 'Z', { 31,1,2,4,8,16,31 } },
    { '0', { 14,17,19,21,25,17,14 } }, { '1', { 4,12,4,4,4,4,14 } },
    { '2', { 14,17,1,2,4,8,31 } }, { '3', { 30,1,1,14,1,1,30 } },
    { '4', { 2,6,10,18,31,2,2 } }, { '5', { 31,16,16,30,1,1,30 } },
    { '6', { 14,16,16,30,17,17,14 } }, { '7', { 31,1,2,4,8,8,8 } },
    { '8', { 14,17,17,14,17,17,14 } }, { '9', { 14,17,17,15,1,1,14 } },
    { '!', { 4,4,4,4,4,0,4 } }, { '?', { 14,17,1,2,4,0,4 } },
    { ':', { 0,4,4,0,4,4,0 } }, { ';', { 0,4,4,0,4,4,8 } },
    { '=', { 0,31,0,31,0,0,0 } }, { '.', { 0,0,0,0,0,4,4 } },
    { ',', { 0,0,0,0,0,4,8 } }, { '-', { 0,0,0,31,0,0,0 } },
    { '+', { 0,4,4,31,4,4,0 } }, { '/', { 1,2,2,4,8,8,16 } },
    { '_', { 0,0,0,0,0,0,31 } }, { '%', { 17,2,4,8,17,0,0 } },
    { '[', { 14,8,8,8,8,8,14 } }, { ']', { 14,2,2,2,2,2,14 } },
    { '(', { 2,4,8,8,8,4,2 } }, { ')', { 8,4,2,2,2,4,8 } },
    { '<', { 2,4,8,16,8,4,2 } }, { '>', { 8,4,2,1,2,4,8 } },
    { '|', { 4,4,4,4,4,4,4 } }, { '*', { 0,21,14,31,14,21,0 } }
};

static Uint8 glyph_lut[256][7];
static FILE *log_file;
#define LOG(...) do { if (log_file) { fprintf(log_file, __VA_ARGS__); \
    fputc('\n', log_file); fflush(log_file); } } while (0)

static void init_glyph_lut(void)
{
    size_t i;
    memset(glyph_lut, 0, sizeof(glyph_lut));
    for (i = 0; i < COUNT(font_5x7); ++i) {
        unsigned char c = (unsigned char)font_5x7[i].character;
        memcpy(glyph_lut[c], font_5x7[i].rows, 7);
        if (c >= 'A' && c <= 'Z') {
            memcpy(glyph_lut[c + ('a' - 'A')], font_5x7[i].rows, 7);
        }
    }
}

static void rect(SDL_Surface *s, int x, int y, int w, int h, Uint8 c)
{
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > W ? W : x + w;
    int y1 = y + h > H ? H : y + h;
    int yy;
    Uint8 *dst;
    if (!s || !s->pixels || x0 >= x1 || y0 >= y1) return;
    dst = (Uint8 *)s->pixels + y0 * s->pitch + x0;
    for (yy = y0; yy < y1; ++yy) {
        memset(dst, c, (size_t)(x1 - x0));
        dst += s->pitch;
    }
}

static void text(SDL_Surface *s, int x, int y, const char *str, Uint8 c)
{
    Uint8 *base;
    int pitch;
    if (!s || !s->pixels) return;
    base = (Uint8 *)s->pixels;
    pitch = s->pitch;
    while (*str && x < W) {
        const Uint8 *rows = glyph_lut[(unsigned char)*str++];
        int yy;
        if (x >= 0 && x + 5 <= W && y >= 0 && y + 7 <= H) {
            Uint8 *dst = base + y * pitch + x;
            for (yy = 0; yy < 7; ++yy) {
                Uint8 bits = rows[yy];
                if (bits & 16u) dst[0] = c;
                if (bits & 8u)  dst[1] = c;
                if (bits & 4u)  dst[2] = c;
                if (bits & 2u)  dst[3] = c;
                if (bits & 1u)  dst[4] = c;
                dst += pitch;
            }
        } else {
            for (yy = 0; yy < 7; ++yy) {
                int py = y + yy;
                Uint8 bits = rows[yy];
                int xx;
                if ((unsigned)py >= H) continue;
                for (xx = 0; xx < 5; ++xx) {
                    int px = x + xx;
                    if ((unsigned)px < W && (bits & (1u << (4 - xx)))) {
                        base[py * pitch + px] = c;
                    }
                }
            }
        }
        x += 6;
    }
}

static void box(SDL_Surface *s, int x, int y, int w, int h)
{
    rect(s, x, y, w, 1, CYAN);
    rect(s, x, y + h - 1, w, 1, CYAN);
    rect(s, x, y, 1, h, CYAN);
    rect(s, x + w - 1, y, 1, h, CYAN);
}

static bool video_init(SDL_Window **window, SDL_Surface **canvas,
                       bool *owns_canvas)
{
    SDL_PropertiesID props;
    SDL_Surface *screen;
    SDL_Palette *palette;
    SDL_Color colors[256];
    int i;

    props = SDL_CreateProperties();
    if (!props) return false;
    (void)SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING,
                                "INPUTDEMO - keyboard/mouse/joystick");
    (void)SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, W);
    (void)SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, H);
    (void)SDL_SetNumberProperty(props, DOS_PIXEL_FORMAT_PROPERTY,
                                SDL_PIXELFORMAT_INDEX8);
    *window = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);
    if (!*window) return false;
    (void)SDL_HideCursor(); /* our crosshair is drawn explicitly */
    screen = SDL_GetWindowSurface(*window);
    if (!screen) return false;
    if (screen->format == SDL_PIXELFORMAT_INDEX8) {
        *canvas = screen;
        *owns_canvas = false;
    } else {
        *canvas = SDL_CreateSurface(W, H, SDL_PIXELFORMAT_INDEX8);
        if (!*canvas) return false;
        *owns_canvas = true;
    }
    palette = SDL_GetSurfacePalette(*canvas);
    if (!palette) palette = SDL_CreateSurfacePalette(*canvas);
    if (!palette) return false;
    for (i = 0; i < 256; ++i) {
        colors[i] = (SDL_Color){(Uint8)(((i >> 5) & 7) * 255 / 7),
                                (Uint8)(((i >> 2) & 7) * 255 / 7),
                                (Uint8)((i & 3) * 255 / 3), SDL_ALPHA_OPAQUE};
    }
    colors[WHITE] = (SDL_Color){255, 255, 255, SDL_ALPHA_OPAQUE};
    if (!SDL_SetPaletteColors(palette, colors, 0, 256)) return false;
    return true;
}

static void keyboard_panel(SDL_Surface *s, const bool *state,
                           int key_count, int page)
{
    static const char hex[16] = "0123456789ABCDEF";
    char str[64];
    char cell[3];
    int col, row, down = 0, pages = (key_count + 127) / 128;
    if (pages < 1) pages = 1;
    box(s, 2, 11, 316, 102);
    SDL_snprintf(str, sizeof(str), "KEYBOARD SDL SCANCODES  PAGE %d/%d  PGUP/DN",
                 page + 1, pages);
    text(s, 5, 13, str, WHITE);
    cell[1] = '\0';
    for (col = 0; col < 16; ++col) {
        cell[0] = hex[col];
        text(s, 33 + col * 17, 24, cell, YELLOW);
    }
    cell[2] = '\0';
    for (row = 0; row < 8; ++row) {
        int first = page * 128 + row * 16;
        int py = 34 + row * 9;
        SDL_snprintf(str, sizeof(str), "%03X", first);
        text(s, 5, py, str, ORANGE);
        for (col = 0; col < 16; ++col) {
            int sc = first + col;
            if (sc >= key_count || !state) continue;
            cell[0] = hex[(sc >> 4) & 15];
            cell[1] = hex[sc & 15];
            text(s, 27 + col * 18, py, cell, state[sc] ? GREEN : GRAY);
        }
    }
    if (state) for (row = 0; row < key_count; ++row) if (state[row]) ++down;
    SDL_snprintf(str, sizeof(str), "DOWN:%d   KEYS:%d   GREEN=DOWN", down, key_count);
    text(s, 5, 104, str, WHITE);
}

static void mouse_panel(SDL_Surface *s, int mx, int my,
                        SDL_MouseButtonFlags buttons, int wheel,
                        int motion_x, int motion_y)
{
    char str[96];
    const int ids[5] = {SDL_BUTTON_LEFT, SDL_BUTTON_RIGHT, SDL_BUTTON_MIDDLE,
                        SDL_BUTTON_X1, SDL_BUTTON_X2};
    const char *labels[5] = {"L", "R", "M", "X1", "X2"};
    int i;
    box(s, 2, 114, 316, 36);
    text(s, 5, 116, "MOUSE", WHITE);
    SDL_snprintf(str, sizeof(str), "X:%d  Y:%d", mx, my);
    text(s, 5, 124, str, ORANGE);
    text(s, 5, 132, "BTN:", YELLOW);
    for (i = 0; i < 5; ++i)
        text(s, 37 + i * 30, 132, labels[i],
             (buttons & SDL_BUTTON_MASK(ids[i])) ? GREEN : GRAY);
    SDL_snprintf(str, sizeof(str), "WHEEL:%d   LAST MOVE:%d,%d",
                 wheel, motion_x, motion_y);
    text(s, 5, 141, str, WHITE);
    if ((unsigned)mx < W && (unsigned)my < H) {
        rect(s, mx - 4, my, 9, 1, YELLOW);
        rect(s, mx, my - 4, 1, 9, YELLOW);
    }
}

static int joystick_pages(SDL_Joystick *j)
{
    int axes, buttons, hats, pages;
    if (!j) return 1;
    axes = (SDL_GetNumJoystickAxes(j) + 5) / 6;
    buttons = (SDL_GetNumJoystickButtons(j) + 7) / 8;
    hats = SDL_GetNumJoystickHats(j);
    pages = axes > buttons ? axes : buttons;
    if (hats > pages) pages = hats;
    return pages > 0 ? pages : 1;
}

static void joystick_panel(SDL_Surface *s, SDL_Joystick *j, int page)
{
    char str[100];
    int i, axes, buttons, hats, limit;
    const char *name;
    box(s, 2, 151, 316, 39);
    if (!j) {
        text(s, 5, 154, "JOYSTICK: NONE  (HOTPLUG SUPPORTED)", GRAY);
        return;
    }
    axes = SDL_GetNumJoystickAxes(j);
    buttons = SDL_GetNumJoystickButtons(j);
    hats = SDL_GetNumJoystickHats(j);
    name = SDL_GetJoystickName(j);
    SDL_snprintf(str, sizeof(str), "JOY %d/%d: %.35s", page + 1,
                 joystick_pages(j), name ? name : "UNKNOWN");
    text(s, 5, 154, str, WHITE);
    for (i = 0; i < 6; ++i) {
        int axis = page * 6 + i;
        if (axis >= axes) break;
        SDL_snprintf(str, sizeof(str), "A%d:%d", axis,
                     (int)SDL_GetJoystickAxis(j, axis));
        text(s, 5 + (i % 3) * 103, 163 + (i / 3) * 8, str, CYAN);
    }
    if (page < hats) {
        Uint8 hat = SDL_GetJoystickHat(j, page);
        SDL_snprintf(str, sizeof(str), "H%d:%02X", page, (unsigned)hat);
        text(s, 5, 180, str, ORANGE);
    }
    text(s, 63, 180, "B:", YELLOW);
    limit = buttons - page * 8;
    if (limit > 8) limit = 8;
    for (i = 0; i < limit; ++i) {
        int n = page * 8 + i;
        char digit[2];
        digit[0] = (char)('0' + (n % 10));
        digit[1] = '\0';
        text(s, 82 + i * 10, 180, digit,
             SDL_GetJoystickButton(j, n) ? GREEN : GRAY);
    }
    SDL_snprintf(str, sizeof(str), "A:%d H:%d B:%d", axes, hats, buttons);
    text(s, 172, 180, str, WHITE);
    text(s, 271, 180, "J:PG", YELLOW);
}

static void refresh_joystick(SDL_Joystick **j)
{
    int count = 0;
    SDL_JoystickID *ids;
    if (*j && SDL_JoystickConnected(*j)) return;
    if (*j) { SDL_CloseJoystick(*j); *j = NULL; }
    ids = SDL_GetJoysticks(&count);
    if (ids && count > 0) *j = SDL_OpenJoystick(ids[0]);
    SDL_free(ids);
}

int main(int argc, char **argv)
{
    SDL_Window *window = NULL;
    SDL_Surface *canvas = NULL;
    SDL_Joystick *joystick = NULL;
    bool own_canvas = false, running = true, sdl_ready = false;
    bool joy_ready = false, dirty = true;
    const bool *keys = NULL;
    int key_count = 0, key_page = 0, joy_page = 0, wheel = 0;
    int mx = 0, my = 0, dx = 0, dy = 0, status = 1, i;
    SDL_MouseButtonFlags buttons = 0;
    SDL_Event e;
    char last_event[55] = "READY";

    for (i = 1; i < argc; ++i) {
        if (!SDL_strcasecmp(argv[i], "/H") ||
            !SDL_strcasecmp(argv[i], "-H") ||
            !SDL_strcasecmp(argv[i], "--help") || !strcmp(argv[i], "/?")) {
            puts("INPUTDMO.EXE [/L] [/H]\n"
                 "Esc: quit. PgUp/PgDn: keyboard page. J: joystick page.\n"
                 "/L: INPUTDMO.LOG (startup and exit only).");
            return 0;
        }
        if (!SDL_strcasecmp(argv[i], "/L") ||
            !SDL_strcasecmp(argv[i], "/LOG")) {
            log_file = fopen(LOG_FILE, "w");
            if (!log_file) fprintf(stderr, "Cannot open %s\n", LOG_FILE);
        }
    }
    init_glyph_lut();
    LOG("INPUTDMO start");
    do {
        float fmx = 0.0f, fmy = 0.0f;
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            fprintf(stderr, "SDL init failed: %s\n", SDL_GetError());
            break;
        }
        sdl_ready = true;
        if (!video_init(&window, &canvas, &own_canvas)) {
            fprintf(stderr, "Video init failed: %s\n", SDL_GetError());
            break;
        }
        joy_ready = SDL_InitSubSystem(SDL_INIT_JOYSTICK);
        if (joy_ready) refresh_joystick(&joystick);
        else LOG("Joystick unavailable: %s", SDL_GetError());
        keys = SDL_GetKeyboardState(&key_count);
        buttons = SDL_GetMouseState(&fmx, &fmy);
        mx = (int)fmx;
        my = (int)fmy;
        LOG("Video OK, %d SDL scancodes, joystick=%s", key_count,
            joystick ? "detected" : "none");

        while (running) {
            while (SDL_PollEvent(&e)) {
                switch (e.type) {
                case SDL_EVENT_QUIT: running = false; break;
                case SDL_EVENT_WINDOW_EXPOSED: dirty = true; break;
                case SDL_EVENT_KEY_DOWN:
                    SDL_snprintf(last_event, sizeof(last_event), "KEY DOWN SC:%d", (int)e.key.scancode);
                    if (e.key.key == SDLK_ESCAPE) running = false;
                    else if (e.key.key == SDLK_PAGEUP && key_page > 0) --key_page;
                    else if (e.key.key == SDLK_PAGEDOWN && (key_page + 1) * 128 < key_count) ++key_page;
                    else if (e.key.key == SDLK_J && joystick) joy_page = (joy_page + 1) % joystick_pages(joystick);
                    dirty = true;
                    break;
                case SDL_EVENT_KEY_UP:
                    SDL_snprintf(last_event, sizeof(last_event), "KEY UP SC:%d", (int)e.key.scancode);
                    dirty = true;
                    break;
                case SDL_EVENT_MOUSE_MOTION:
                    mx = (int)e.motion.x;
                    my = (int)e.motion.y;
                    dx = (int)e.motion.xrel;
                    dy = (int)e.motion.yrel;
                    buttons = e.motion.state;
                    SDL_snprintf(last_event, sizeof(last_event), "MOUSE MOVE X:%d Y:%d", mx, my);
                    dirty = true;
                    break;
                case SDL_EVENT_MOUSE_WHEEL:
                    wheel += (int)e.wheel.y;
                    SDL_snprintf(last_event, sizeof(last_event), "WHEEL Y:%d", (int)e.wheel.y);
                    dirty = true;
                    break;
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                case SDL_EVENT_MOUSE_BUTTON_UP:
                    mx = (int)e.button.x;
                    my = (int)e.button.y;
                    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
                        buttons |= SDL_BUTTON_MASK(e.button.button);
                    else
                        buttons &= ~SDL_BUTTON_MASK(e.button.button);
                    SDL_snprintf(last_event, sizeof(last_event), "MOUSE BUTTON %d %s",
                                 (int)e.button.button, e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? "DOWN" : "UP");
                    dirty = true;
                    break;
                case SDL_EVENT_JOYSTICK_ADDED:
                case SDL_EVENT_JOYSTICK_REMOVED:
                    if (joy_ready) refresh_joystick(&joystick);
                    joy_page = 0;
                    SDL_snprintf(last_event, sizeof(last_event), "JOYSTICK %s",
                                 e.type == SDL_EVENT_JOYSTICK_ADDED ? "ADDED" : "REMOVED");
                    dirty = true;
                    break;
                case SDL_EVENT_JOYSTICK_AXIS_MOTION:
                    SDL_snprintf(last_event, sizeof(last_event), "JOY AXIS %d:%d",
                                 (int)e.jaxis.axis, (int)e.jaxis.value);
                    dirty = true;
                    break;
                case SDL_EVENT_JOYSTICK_HAT_MOTION:
                    SDL_snprintf(last_event, sizeof(last_event), "JOY HAT %d:%02X",
                                 (int)e.jhat.hat, (unsigned)e.jhat.value);
                    dirty = true;
                    break;
                case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
                case SDL_EVENT_JOYSTICK_BUTTON_UP:
                    SDL_snprintf(last_event, sizeof(last_event), "JOY BUTTON %d %s",
                                 (int)e.jbutton.button,
                                 e.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN ? "DOWN" : "UP");
                    dirty = true;
                    break;
                default: break;
                }
            }
            if (!running) break;
            if (joy_ready && joystick && !SDL_JoystickConnected(joystick)) {
                refresh_joystick(&joystick);
                joy_page = 0;
                dirty = true;
            }
            if (dirty) {
                SDL_Surface *screen;
                rect(canvas, 0, 0, W, H, BLACK);
                rect(canvas, 0, 0, W, 10, PURPLE);
                text(canvas, 5, 1, "INPUTDEMO - SDL3 DOS", WHITE);
                text(canvas, 204, 1, "ESC:QUIT", YELLOW);
                keyboard_panel(canvas, keys, key_count, key_page);
                mouse_panel(canvas, mx, my, buttons, wheel, dx, dy);
                joystick_panel(canvas, joystick, joy_page);
                rect(canvas, 0, 191, W, 9, PURPLE);
                text(canvas, 4, 192, last_event, WHITE);
                screen = SDL_GetWindowSurface(window);
                if (!screen || (own_canvas && !SDL_BlitSurface(canvas, NULL, screen, NULL)) ||
                    !SDL_UpdateWindowSurface(window)) {
                    fprintf(stderr, "Present failed: %s\n", SDL_GetError());
                    break;
                }
                dirty = false;
            }
            SDL_Delay(16);
        }
        if (!running) status = 0;
    } while (0);
    LOG("INPUTDMO exit status=%d", status);
    if (joystick) SDL_CloseJoystick(joystick);
    if (joy_ready) SDL_QuitSubSystem(SDL_INIT_JOYSTICK);
    if (own_canvas) SDL_DestroySurface(canvas);
    if (window) SDL_DestroyWindow(window);
    if (sdl_ready) SDL_Quit();
    if (log_file) { fclose(log_file); log_file = NULL; }
    return status;
}
