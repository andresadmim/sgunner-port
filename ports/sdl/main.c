#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "sgunner/machine.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VIEW_W SG_VISIBLE_W
#define VIEW_H SG_VISIBLE_H

typedef struct {
    SDL_Gamepad    *gamepad;
    SDL_Joystick   *joystick;
    SDL_JoystickID  id;
    bool            used;
} PadSlot;

static int pad_slot_count(const PadSlot pads[2]) {
    int n = 0;
    for (int i = 0; i < 2; i++)
        if (pads[i].gamepad || pads[i].joystick) n++;
    return n;
}

static void pad_close_slot(PadSlot *slot) {
    if (slot->gamepad) { SDL_CloseGamepad(slot->gamepad); slot->gamepad = NULL; }
    else if (slot->joystick) { SDL_CloseJoystick(slot->joystick); slot->joystick = NULL; }
    memset(slot, 0, sizeof(*slot));
}

static bool pad_open_slot(PadSlot *slot, SDL_JoystickID id) {
    if (SDL_IsGamepad(id)) {
        SDL_Gamepad *gp = SDL_OpenGamepad(id);
        if (gp) {
            slot->gamepad = gp;
            slot->joystick = NULL;
            slot->id = id;
            slot->used = true;
            return true;
        }
    }
    SDL_Joystick *js = SDL_OpenJoystick(id);
    if (js) {
        slot->joystick = js;
        slot->gamepad = NULL;
        slot->id = id;
        slot->used = true;
        return true;
    }
    return false;
}

static void add_pad_slot(PadSlot pads[2], SDL_JoystickID id) {
    for (int i = 0; i < 2; i++) {
        if (pads[i].used && pads[i].id == id) {
            if (!pads[i].gamepad && SDL_IsGamepad(id)) {
                pad_close_slot(&pads[i]);
                pad_open_slot(&pads[i], id);
            }
            return;
        }
    }
    for (int i = 0; i < 2; i++) {
        if (!pads[i].used) { if (pad_open_slot(&pads[i], id)) return; }
    }
}

static void remove_pad_slot(PadSlot pads[2], SDL_JoystickID id) {
    for (int i = 0; i < 2; i++)
        if (pads[i].used && pads[i].id == id) pad_close_slot(&pads[i]);
}

/* Steel Gunner inputs are active-low in the MCU ports.
 * We build an active-high bitmask then the MCU reads active-low. */

static void poll_gamepad_lightgun(SDL_Gamepad *gp,
                                  int *gun_x, int *gun_y,
                                  bool *trigger, bool *btn2,
                                  bool *start, bool *coin) {
    if (!gp) return;
    const int deadzone = 8000;
    int lx = SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFTX);
    int ly = SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFTY);
    int rx = SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_RIGHTX);
    int ry = SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_RIGHTY);

    /* Right stick aims the gun */
    if (rx < -deadzone || rx > deadzone || ry < -deadzone || ry > deadzone) {
        *gun_x += rx / 400;
        *gun_y += ry / 400;
    }
    *trigger = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_SOUTH);
    *btn2    = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_EAST);
    *start   = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_START);
    *coin    = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_BACK);
}

static void poll_joystick_lightgun(SDL_Joystick *js,
                                   int *gun_x, int *gun_y,
                                   bool *trigger, bool *btn2,
                                   bool *start, bool *coin) {
    if (!js) return;
    const int deadzone = 12000;
    int ax = SDL_GetJoystickAxis(js, 0);
    int ay = SDL_GetJoystickAxis(js, 1);
    int rx = SDL_GetNumJoystickAxes(js) > 2 ? SDL_GetJoystickAxis(js, 2) : 0;
    int ry = SDL_GetNumJoystickAxes(js) > 3 ? SDL_GetJoystickAxis(js, 3) : 0;

    if (rx < -deadzone || rx > deadzone || ry < -deadzone || ry > deadzone) {
        *gun_x += rx / 400;
        *gun_y += ry / 400;
    }
    int nb = SDL_GetNumJoystickButtons(js);
    if (nb > 0 && SDL_GetJoystickButton(js, 0)) *trigger = true;
    if (nb > 1 && SDL_GetJoystickButton(js, 1)) *btn2 = true;
    if (nb > 8 && SDL_GetJoystickButton(js, 8)) *coin = true;
    if (nb > 9 && SDL_GetJoystickButton(js, 9)) *start = true;
}

static void draw_crt_scanlines(SDL_Renderer *ren, const SDL_FRect *dst) {
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    float line_h = dst->h / (float)VIEW_H;
    float bar_h = line_h * 0.40f;
    if (bar_h < 1.0f) bar_h = 1.0f;

    SDL_SetRenderDrawColor(ren, 0, 0, 0, 96);
    for (int y = 0; y < VIEW_H; y++) {
        SDL_FRect bar = { dst->x, dst->y + (float)y * line_h + (line_h - bar_h), dst->w, bar_h };
        SDL_RenderFillRect(ren, &bar);
    }
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 140);
    SDL_FRect top = { dst->x, dst->y, dst->w, 2.0f };
    SDL_FRect bot = { dst->x, dst->y + dst->h - 2.0f, dst->w, 2.0f };
    SDL_RenderFillRect(ren, &top);
    SDL_RenderFillRect(ren, &bot);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
}

static void nvram_get_path(char *out, size_t cap) {
    const char *base = SDL_GetBasePath();
    if (base && base[0])
        snprintf(out, cap, "%ssgunner.nvram", base);
    else
        snprintf(out, cap, "sgunner.nvram");
}

static void nvram_load(SGMachine *m) {
    char path[512];
    nvram_get_path(path, sizeof(path));
    FILE *f = fopen(path, "rb");
    if (!f) return;
    uint8_t tmp[SG_NVRAM_SIZE];
    if (fread(tmp, 1, SG_NVRAM_SIZE, f) == SG_NVRAM_SIZE) {
        memcpy(m->nvram.data, tmp, SG_NVRAM_SIZE);
    }
    fclose(f);
}

static void nvram_save(const SGMachine *m) {
    char path[512];
    nvram_get_path(path, sizeof(path));
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite(m->nvram.data, 1, SG_NVRAM_SIZE, f);
    fclose(f);
}

int main(int argc, char **argv) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK)) {
        SDL_Log("No se pudo inicializar SDL: %s", SDL_GetError());
        return 1;
    }

    SDL_AudioSpec want = { SDL_AUDIO_S16, 2, 48000 };
    SDL_AudioStream *audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &want, NULL, NULL);
    if (audio) SDL_ResumeAudioStreamDevice(audio);

    PadSlot pads[2];
    memset(pads, 0, sizeof(pads));
    int gp_count = 0;
    SDL_JoystickID *gp_ids = SDL_GetJoysticks(&gp_count);
    if (gp_ids) {
        for (int i = 0; i < gp_count; i++) add_pad_slot(pads, gp_ids[i]);
        SDL_free(gp_ids);
    }

    SDL_Window *win = SDL_CreateWindow(
        "Steel Gunner Port — Arrastra sgunner.zip aqui",
        VIEW_W * 3, VIEW_H * 3, SDL_WINDOW_RESIZABLE);
    if (!win) {
        if (audio) SDL_DestroyAudioStream(audio);
        SDL_Quit();
        return 1;
    }

    SDL_Renderer *ren = SDL_CreateRenderer(win, NULL);
    SDL_SetRenderVSync(ren, 1);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888,
                                         SDL_TEXTUREACCESS_STREAMING, VIEW_W, VIEW_H);
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);

    SGMachine *m = (SGMachine *)calloc(1, sizeof(SGMachine));
    uint32_t *view_fb = (uint32_t *)calloc(VIEW_W * VIEW_H, sizeof(uint32_t));
    int16_t *audio_buf = (int16_t *)malloc(48000 * 2 * sizeof(int16_t));
    bool loaded = false;
    char status[512] = "Arrastra sgunner.zip sobre la ventana";

    /* Default crosshair position (center) */
    int mx = VIEW_W / 2, my = VIEW_H / 2;

    if (argc >= 2) {
        if (sg_machine_init(m, argv[1], status, sizeof(status))) loaded = true;
    } else {
        const char *base = SDL_GetBasePath();
        if (base) {
            char cand[512];
            snprintf(cand, sizeof(cand), "%ssgunner.zip", base);
            if (sg_machine_init(m, cand, status, sizeof(status))) loaded = true;
        }
        if (!loaded) {
            if (sg_machine_init(m, "sgunner.zip", status, sizeof(status))) loaded = true;
        }
    }

    if (loaded) nvram_load(m);

    uint8_t last_nvram[SG_NVRAM_SIZE];
    if (loaded) memcpy(last_nvram, m->nvram.data, SG_NVRAM_SIZE);
    Uint64 last_nvram_save = SDL_GetTicks();

    bool running = true;
    bool fullscreen = false;
    bool crt_mode = false;
    bool integer_scale = true;
    uint64_t title_tick = 0;
    const uint64_t frame_ns = 16499332ull; /* ~60.606 Hz */
    uint64_t next_frame_ns = SDL_GetTicksNS();

    /* Mouse relative mode for light gun */
    SDL_SetWindowRelativeMouseMode(win, false);

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) {
                running = false;
            }
            else if (ev.type == SDL_EVENT_GAMEPAD_ADDED) {
                add_pad_slot(pads, ev.gdevice.which);
            }
            else if (ev.type == SDL_EVENT_GAMEPAD_REMOVED) {
                remove_pad_slot(pads, ev.gdevice.which);
            }
            else if (ev.type == SDL_EVENT_JOYSTICK_ADDED) {
                add_pad_slot(pads, ev.jdevice.which);
            }
            else if (ev.type == SDL_EVENT_JOYSTICK_REMOVED) {
                remove_pad_slot(pads, ev.jdevice.which);
            }
            else if (ev.type == SDL_EVENT_DROP_FILE && ev.drop.data) {
                if (loaded) {
                    nvram_save(m);
                    sg_machine_free(m);
                }
                m = (SGMachine *)calloc(1, sizeof(SGMachine));
                if (sg_machine_init(m, ev.drop.data, status, sizeof(status))) {
                    loaded = true;
                    nvram_load(m);
                    memcpy(last_nvram, m->nvram.data, SG_NVRAM_SIZE);
                    mx = VIEW_W / 2; my = VIEW_H / 2;
                }
            }
            else if (ev.type == SDL_EVENT_KEY_DOWN) {
                switch (ev.key.key) {
                    case SDLK_ESCAPE: running = false; break;
                    case SDLK_F2: crt_mode = !crt_mode; break;
                    case SDLK_F3: integer_scale = !integer_scale; break;
                    case SDLK_F5: if (loaded) sg_machine_reset(m); break;
                    case SDLK_F11:
                        fullscreen = !fullscreen;
                        SDL_SetWindowFullscreen(win, fullscreen);
                        break;
                    default: break;
                }
            }
            else if (ev.type == SDL_EVENT_MOUSE_MOTION && loaded) {
                /* Mouse aims the light gun (map window coords to screen coords) */
                int ww = 0, wh = 0;
                SDL_GetWindowSizeInPixels(win, &ww, &wh);
                float scale = (float)ww / VIEW_W;
                if ((float)wh / VIEW_H < scale) scale = (float)wh / VIEW_H;
                if (integer_scale && scale >= 1.0f) scale = floorf(scale);
                float offx = (ww - VIEW_W * scale) * 0.5f;
                float offy = (wh - VIEW_H * scale) * 0.5f;
                int gx = (int)((ev.motion.x - offx) / scale);
                int gy = (int)((ev.motion.y - offy) / scale);
                if (gx < 0) gx = 0; if (gx >= VIEW_W) gx = VIEW_W - 1;
                if (gy < 0) gy = 0; if (gy >= VIEW_H) gy = VIEW_H - 1;
                mx = gx; my = gy;
                sg_input_set_mouse(m, 0, mx, my);
            }
        }

        if (loaded) {
            const bool *ks = SDL_GetKeyboardState(NULL);
            SDL_MouseButtonFlags mb = SDL_GetMouseState(NULL, NULL);

            /* Poll up to 2 gamepads/joysticks + keyboard + mouse */
            int gx1 = mx, gy1 = my;
            bool t1 = ks[SDL_SCANCODE_LCTRL] || ks[SDL_SCANCODE_RCTRL] || ks[SDL_SCANCODE_7] || ((mb & SDL_BUTTON_LMASK) != 0);
            bool b2_1 = ks[SDL_SCANCODE_LALT] || ks[SDL_SCANCODE_RALT] || ks[SDL_SCANCODE_8] || ((mb & SDL_BUTTON_RMASK) != 0);
            bool s1 = ks[SDL_SCANCODE_1];
            bool c1 = ks[SDL_SCANCODE_5];

            if (ks[SDL_SCANCODE_LEFT])  gx1 -= 3;
            if (ks[SDL_SCANCODE_RIGHT]) gx1 += 3;
            if (ks[SDL_SCANCODE_UP])    gy1 -= 3;
            if (ks[SDL_SCANCODE_DOWN])  gy1 += 3;

            if (pads[0].gamepad) {
                poll_gamepad_lightgun(pads[0].gamepad, &gx1, &gy1, &t1, &b2_1, &s1, &c1);
            } else if (pads[0].joystick) {
                poll_joystick_lightgun(pads[0].joystick, &gx1, &gy1, &t1, &b2_1, &s1, &c1);
            }

            /* Clamp gun 1 position */
            if (gx1 < 0) gx1 = 0; if (gx1 >= VIEW_W) gx1 = VIEW_W - 1;
            if (gy1 < 0) gy1 = 0; if (gy1 >= VIEW_H) gy1 = VIEW_H - 1;
            mx = gx1; my = gy1;

            sg_input_set_mouse(m, 0, mx, my);
            sg_input_set_button(m, 0, 0, t1);
            sg_input_set_button(m, 0, 1, b2_1);
            sg_input_set_start_coin(m, 0, s1, c1);

            /* Player 2 controls (keyboard 2/6 + pad 1) */
            int gx2 = m->input.gun2_x, gy2 = m->input.gun2_y;
            bool t2 = false, b2_2 = false;
            bool s2 = ks[SDL_SCANCODE_2];
            bool c2 = ks[SDL_SCANCODE_6];
            if (pads[1].gamepad) {
                poll_gamepad_lightgun(pads[1].gamepad, &gx2, &gy2, &t2, &b2_2, &s2, &c2);
            } else if (pads[1].joystick) {
                poll_joystick_lightgun(pads[1].joystick, &gx2, &gy2, &t2, &b2_2, &s2, &c2);
            }
            if (gx2 < 0) gx2 = 0; if (gx2 >= VIEW_W) gx2 = VIEW_W - 1;
            if (gy2 < 0) gy2 = 0; if (gy2 >= VIEW_H) gy2 = VIEW_H - 1;
            sg_input_set_mouse(m, 1, gx2, gy2);
            sg_input_set_button(m, 1, 0, t2);
            sg_input_set_button(m, 1, 1, b2_2);
            sg_input_set_start_coin(m, 1, s2, c2);

            /* Run one frame */
            sg_machine_run_frame(m);

            /* Auto-save NVRAM (high scores) every 3 seconds if modified */
            Uint64 now_nv = SDL_GetTicks();
            if (now_nv - last_nvram_save >= 3000) {
                last_nvram_save = now_nv;
                if (memcmp(last_nvram, m->nvram.data, SG_NVRAM_SIZE) != 0) {
                    nvram_save(m);
                    memcpy(last_nvram, m->nvram.data, SG_NVRAM_SIZE);
                }
            }

            /* Copy framebuffer to view */
            memcpy(view_fb, m->framebuffer, VIEW_W * VIEW_H * sizeof(uint32_t));

            /* Audio (~792 stereo samples/frame at 48 kHz / 60.606 Hz) */
            if (audio) {
                int frames = sg_machine_get_audio(m, audio_buf, 792);
                if (frames > 0) {
                    int max_q = 792 * 4 * 2 * (int)sizeof(int16_t);
                    if (SDL_GetAudioStreamQueued(audio) < max_q) {
                        SDL_PutAudioStreamData(audio, audio_buf, frames * 2 * (int)sizeof(int16_t));
                    }
                }
            }
        }

        uint64_t now = SDL_GetTicks();
        if (now - title_tick > 250) {
            title_tick = now;
            int connected = pad_slot_count(pads);
            char title[320];
            if (!loaded) {
                snprintf(title, sizeof(title), "Steel Gunner Port — %s", status);
            } else {
                snprintf(title, sizeof(title),
                         "Steel Gunner [%s%s] Pad:%d | F2:CRT F3:Int F5:Reset F11:Full",
                         crt_mode ? "CRT" : "60Hz",
                         integer_scale ? " INT" : " FIT",
                         connected);
            }
            SDL_SetWindowTitle(win, title);
        }

        SDL_UpdateTexture(tex, NULL, view_fb, VIEW_W * (int)sizeof(uint32_t));
        SDL_SetRenderDrawColor(ren, 8, 10, 16, 255);
        SDL_RenderClear(ren);

        int ww = 0, wh = 0;
        SDL_GetWindowSizeInPixels(win, &ww, &wh);
        SDL_FRect src = { 0.0f, 0.0f, (float)VIEW_W, (float)VIEW_H };

        float scale = (float)ww / VIEW_W;
        if ((float)wh / VIEW_H < scale) scale = (float)wh / VIEW_H;
        if (integer_scale && scale >= 1.0f) scale = floorf(scale);
        SDL_FRect dst = {
            floorf((ww - VIEW_W * scale) * 0.5f),
            floorf((wh - VIEW_H * scale) * 0.5f),
            VIEW_W * scale,
            VIEW_H * scale
        };
        SDL_RenderTexture(ren, tex, &src, &dst);

        if (crt_mode) draw_crt_scanlines(ren, &dst);

        /* Draw light gun crosshair */
        if (loaded) {
            SDL_SetRenderDrawColor(ren, 255, 0, 0, 255);
            float cx = dst.x + (float)mx * scale;
            float cy = dst.y + (float)my * scale;
            SDL_FRect ch = { cx - 4.0f, cy - 4.0f, 8.0f, 8.0f };
            SDL_RenderFillRect(ren, &ch);
        }

        SDL_RenderPresent(ren);

        next_frame_ns += frame_ns;
        uint64_t now_ns = SDL_GetTicksNS();
        if (next_frame_ns > now_ns) {
            SDL_DelayPrecise(next_frame_ns - now_ns);
        } else if (now_ns - next_frame_ns > frame_ns * 4) {
            next_frame_ns = now_ns;
        }
    }

    for (int i = 0; i < 2; i++) pad_close_slot(&pads[i]);
    if (audio) SDL_DestroyAudioStream(audio);
    if (loaded) {
        nvram_save(m);
        sg_machine_free(m);
    }
    free(m);
    free(view_fb);
    free(audio_buf);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
