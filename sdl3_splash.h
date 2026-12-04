/* by @mmoroca & Arena.AI 2026 (http://arena.ai/)
 * A single reusable, header-only startup call optimized for 80386SX / 2 MB RAM:
 * - Frees SDL3DOS.BMP immediately after copying into the borrowed canvas (-65 KB peak).
 * - Uses zero-VRAM palette-only VGA DAC updates during fades when canvas == screen.
 * - Uses bit-shift palette scaling (no per-channel division) quantized to 6-bit DAC.
 * - Respects paused audio streams (resumes only for ZARVOX.WAV and re-pauses when idle).
 */
#ifndef SDL3_DOS_SPLASH_H
#define SDL3_DOS_SPLASH_H

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#define SDL3_SPLASH_FADE_MS 500u
#define SDL3_SPLASH_TOTAL_MS 3000u

typedef enum SDL3SplashResult {
    SDL3_SPLASH_DONE,        /* Three seconds completed. */
    SDL3_SPLASH_SKIPPED,     /* Esc: proceed with the host program. */
    SDL3_SPLASH_QUIT,        /* Window close: caller shuts down normally. */
    SDL3_SPLASH_UNAVAILABLE  /* Missing/invalid image or unusable surface. */
} SDL3SplashResult;

static Uint8 sdl3_splash_brightness(Uint64 elapsed)
{
    Uint8 level;
    if (elapsed < SDL3_SPLASH_FADE_MS)
        level = (Uint8)((Uint32)elapsed * 255u / SDL3_SPLASH_FADE_MS);
    else if (elapsed < SDL3_SPLASH_TOTAL_MS - SDL3_SPLASH_FADE_MS)
        return 255u;
    else if (elapsed < SDL3_SPLASH_TOTAL_MS)
        level = (Uint8)((Uint32)(SDL3_SPLASH_TOTAL_MS - elapsed) * 255u / SDL3_SPLASH_FADE_MS);
    else
        return 0u;
    /* Quantize to 64 levels (matching 6-bit VGA DAC precision) to skip no-op updates. */
    return level == 255u ? 255u : (Uint8)(level & 0xFCu);
}

static bool sdl3_splash_asset_path(char path[512], const char *base,
                                   const char *directory, const char *name)
{
    const size_t length = strlen(directory);
    const int count = snprintf(path, 512, "%s%s%s%s", base, directory,
                               directory[length - 1] == '/' ? "" : "/", name);
    return count >= 0 && count < 512;
}

static bool sdl3_splash_present(SDL_Window *window, SDL_Surface *canvas,
                                SDL_Surface *screen, const SDL_Color colors[256],
                                Uint8 brightness, bool full_upload)
{
    SDL_Color faded[256];
    SDL_Palette *palette = SDL_GetSurfacePalette(canvas);
    if (!palette) return false;
    if (brightness == 255u) {
        if (!SDL_SetPaletteColors(palette, colors, 0, 256)) return false;
    } else if (brightness == 0u) {
        for (int i = 0; i < 256; ++i) {
            faded[i].r = 0;
            faded[i].g = 0;
            faded[i].b = 0;
            faded[i].a = SDL_ALPHA_OPAQUE;
        }
        if (!SDL_SetPaletteColors(palette, faded, 0, 256)) return false;
    } else {
        const unsigned scale = (unsigned)brightness + 1u;
        for (int i = 0; i < 256; ++i) {
            faded[i].r = (Uint8)(((unsigned)colors[i].r * scale) >> 8);
            faded[i].g = (Uint8)(((unsigned)colors[i].g * scale) >> 8);
            faded[i].b = (Uint8)(((unsigned)colors[i].b * scale) >> 8);
            faded[i].a = SDL_ALPHA_OPAQUE;
        }
        if (!SDL_SetPaletteColors(palette, faded, 0, 256)) return false;
    }
    if (canvas != screen) {
        if (!SDL_BlitSurface(canvas, NULL, screen, NULL)) return false;
        return SDL_UpdateWindowSurface(window);
    }
    /* On direct Mode 13h, only upload pixels once; fade steps program the VGA DAC only. */
    if (full_upload) {
        return SDL_UpdateWindowSurface(window);
    }
    return SDL_UpdateWindowSurfaceRects(window, NULL, 0);
}

static SDL3SplashResult sdl3_splash_animate(SDL_Window *window,
                                            SDL_Surface *canvas,
                                            SDL_Surface *screen,
                                            const SDL_Color logo[256],
                                            SDL_AudioStream *audio,
                                            const Uint8 *sound,
                                            Uint32 sound_length,
                                            bool audio_was_paused)
{
    Uint64 started;
    int last_level = -1;
    bool sound_started = false;
    bool sound_resumed = false;
    bool need_full_upload = true;

    if (!sdl3_splash_present(window, canvas, screen, logo, 0, true))
        return SDL3_SPLASH_UNAVAILABLE;
    need_full_upload = false;
    started = SDL_GetTicks();
    for (;;) {
        SDL_Event event;
        Uint64 elapsed;
        Uint8 level;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) return SDL3_SPLASH_QUIT;
            if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE)
                return SDL3_SPLASH_SKIPPED;
            if (event.type == SDL_EVENT_WINDOW_EXPOSED) {
                last_level = -1;
                need_full_upload = true;
            }
        }
        elapsed = SDL_GetTicks() - started;
        level = sdl3_splash_brightness(elapsed);
        if (last_level != (int)level || need_full_upload) {
            if (!sdl3_splash_present(window, canvas, screen, logo, level, need_full_upload))
                return SDL3_SPLASH_UNAVAILABLE;
            last_level = level;
            need_full_upload = false;
        }
        if (!sound_started && elapsed >= SDL3_SPLASH_FADE_MS) {
            if (audio && sound) {
                if (audio_was_paused) {
                    (void)SDL_ResumeAudioStreamDevice(audio);
                    sound_resumed = true;
                }
                (void)SDL_PutAudioStreamData(audio, sound, (int)sound_length);
            }
            sound_started = true;
        } else if (sound_resumed && audio && SDL_GetAudioStreamAvailable(audio) <= 0) {
            (void)SDL_PauseAudioStreamDevice(audio);
            sound_resumed = false;
        }
        if (elapsed >= SDL3_SPLASH_TOTAL_MS) return SDL3_SPLASH_DONE;
        SDL_Delay(15);
    }
}

static SDL3SplashResult sdl3_splash_show(SDL_Window *window,
                                         SDL_Surface *canvas,
                                         SDL_AudioStream *audio,
                                         const char *directory)
{
    SDL3SplashResult result = SDL3_SPLASH_UNAVAILABLE;
    SDL_Surface *image = NULL, *screen;
    SDL_Color original[256], logo[256];
    SDL_Palette *palette, *image_palette;
    SDL_AudioSpec sound_spec, stream_spec;
    Uint8 *sound = NULL;
    Uint32 sound_length = 0;
    char path[512];
    const char *base;
    bool touched_canvas = false;
    bool audio_was_paused = false;
    Uint8 black = 0;

    if (!window || !canvas || !directory || !*directory ||
        canvas->w != 320 || canvas->h != 200 ||
        canvas->format != SDL_PIXELFORMAT_INDEX8) return result;
    screen = SDL_GetWindowSurface(window);
    palette = SDL_GetSurfacePalette(canvas);
    if (!screen || screen->w != 320 || screen->h != 200 ||
        !palette || palette->ncolors != 256) return result;
    memcpy(original, palette->colors, sizeof(original));
    unsigned best = 766;
    for (int i = 0; i < 256; ++i) {
        const unsigned light = (unsigned)original[i].r + original[i].g + original[i].b;
        if (light < best) { best = light; black = (Uint8)i; }
    }
    base = SDL_GetBasePath();
    if (base && sdl3_splash_asset_path(path, base, directory, "SDL3DOS.BMP"))
        image = SDL_LoadBMP(path);
    if (!image && sdl3_splash_asset_path(path, "", directory, "SDL3DOS.BMP"))
        image = SDL_LoadBMP(path);
    image_palette = image ? SDL_GetSurfacePalette(image) : NULL;
    if (image && image->format == SDL_PIXELFORMAT_INDEX8 &&
        image->w == 320 && image->h == 200 &&
        image_palette && image_palette->ncolors == 256) {
        memcpy(logo, image_palette->colors, sizeof(logo));
        if (SDL_LockSurface(image)) {
            if (SDL_LockSurface(canvas)) {
                for (int row = 0; row < 200; ++row)
                    memcpy((Uint8 *)canvas->pixels + row * canvas->pitch,
                           (Uint8 *)image->pixels + row * image->pitch, 320);
                SDL_UnlockSurface(canvas);
                touched_canvas = true;
            }
            SDL_UnlockSurface(image);
        }
    }
    /* Release the 64 KB BMP surface BEFORE loading WAV or animating (2 MB RAM budget). */
    if (image) {
        SDL_DestroySurface(image);
        image = NULL;
    }

    if (touched_canvas) {
        if (audio) {
            audio_was_paused = SDL_AudioStreamDevicePaused(audio);
            if (SDL_GetAudioStreamFormat(audio, &stream_spec, NULL) &&
                stream_spec.format == SDL_AUDIO_U8 && stream_spec.channels == 1 &&
                stream_spec.freq == 11025) {
                bool loaded = false;
                if (base && sdl3_splash_asset_path(path, base, directory, "ZARVOX.WAV"))
                    loaded = SDL_LoadWAV(path, &sound_spec, &sound, &sound_length);
                if (!loaded && sdl3_splash_asset_path(path, "", directory, "ZARVOX.WAV"))
                    loaded = SDL_LoadWAV(path, &sound_spec, &sound, &sound_length);
                if (!loaded || sound_spec.format != SDL_AUDIO_U8 ||
                    sound_spec.channels != 1 || sound_spec.freq != 11025 || !sound_length) {
                    SDL_free(sound);
                    sound = NULL;
                }
            }
            (void)SDL_ClearAudioStream(audio);
        }
        result = sdl3_splash_animate(window, canvas, screen, logo,
                                      audio, sound, sound_length,
                                      audio_was_paused);
    }

    if (audio && touched_canvas) {
        (void)SDL_ClearAudioStream(audio);
        if (audio_was_paused) {
            (void)SDL_PauseAudioStreamDevice(audio);
        }
    }
    if (touched_canvas) {
        if (SDL_LockSurface(canvas)) {
            for (int row = 0; row < 200; ++row)
                memset((Uint8 *)canvas->pixels + row * canvas->pitch, black, 320);
            SDL_UnlockSurface(canvas);
        }
        (void)SDL_SetPaletteColors(palette, original, 0, 256);
        if (result != SDL3_SPLASH_QUIT) {
            if (canvas != screen) (void)SDL_BlitSurface(canvas, NULL, screen, NULL);
            (void)SDL_UpdateWindowSurface(window);
        }
    }
    if (sound) SDL_free(sound);
    return result;
}

#endif /* SDL3_DOS_SPLASH_H */
