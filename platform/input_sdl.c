/* SDL2 window, OpenGL 2.1 / GLES 2.0 context, event pump, keyboard and gamepad input
 * (replaces dreamcast/game/engine/input.c). */
#include "sdl_compat.h"
#include "platform.h"
#include "compat/rush_display.h"
#include "../dreamcast/dreamcast/game/engine/input.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#ifdef __ANDROID__
#include <jni.h>
#endif

extern float g_view_x, g_view_w;

int g_input_deadzone = 32;
int g_input_dir_threshold = 64;

static SDL_Window *s_window = NULL;
static SDL_GLContext s_gl_ctx = NULL;
typedef struct {
    SDL_GameController *map;
    SDL_Joystick *joy; /* borrowed from map, or owned for an unmapped pad */
    SDL_JoystickID id;
    int buttons, axes, hats;
    uint32_t stick, suppress;
    Uint32 back_since;
    int check_initial, back_down;
} Gamepad;

static Gamepad s_pads[2];
static int s_pad_count; /* also read by the Android UI thread */
static int s_focus_lost;
static int s_headless = 0;
static int s_fullscreen = 0;
static int s_quit = 0;
static int s_sdl_ready = 0;
static volatile int s_in_background = 0;
static volatile uint32_t s_touch_mask = 0;

/* Direct pointer state (left mouse button or primary touch finger) in DS 256x192 coords */
static int s_ptr_down = 0;
static int s_ptr_pressed = 0;
static int s_ptr_tap_pending = 0;
static int s_ptr_ds_x = 128;
static int s_ptr_ds_y = 96;
static int s_ptr_is_touch = 0;
static SDL_FingerID s_ptr_finger = 0;

/* One row per launcher action, up to three physical keys per row. */
typedef struct {
    uint32_t action;
    SDL_Scancode keys[3];
} KeyboardRow;

static const KeyboardRow default_keyboard[] = {
    { IN_LEFT,  { SDL_SCANCODE_LEFT, SDL_SCANCODE_A } },
    { IN_RIGHT, { SDL_SCANCODE_RIGHT, SDL_SCANCODE_D } },
    { IN_UP,    { SDL_SCANCODE_UP, SDL_SCANCODE_W } },
    { IN_DOWN,  { SDL_SCANCODE_DOWN, SDL_SCANCODE_S } },
    { IN_JUMP,  { SDL_SCANCODE_Z, SDL_SCANCODE_SPACE, SDL_SCANCODE_J } },
    { IN_BOOST, { SDL_SCANCODE_X, SDL_SCANCODE_LSHIFT, SDL_SCANCODE_K } },
    { IN_TRICK, { SDL_SCANCODE_C, SDL_SCANCODE_L } },
    { IN_ALT,   { SDL_SCANCODE_V, SDL_SCANCODE_I } },
    { IN_START, { SDL_SCANCODE_RETURN } },
    { IN_L,     { SDL_SCANCODE_Q, SDL_SCANCODE_U } },
    { IN_R,     { SDL_SCANCODE_E, SDL_SCANCODE_O } },
};
static const KeyboardRow *s_keyboard = default_keyboard;

/* SDL positions are independent of the printed labels on a particular pad.
 * RUSH_GAMEPAD is one action index per position, in this order. Reserve the
 * low four bits of the raw button mask for the fixed D-pad directions. */
enum { GP_A, GP_B, GP_X, GP_Y, GP_LB, GP_RB, GP_LT, GP_RT, GP_START, GP_COUNT };
#define GP_MASK(key) (1u << (4 + (key)))
static const uint32_t default_gamepad[GP_COUNT] = {
    IN_JUMP, IN_TRICK, IN_BOOST, IN_ALT, IN_L, IN_R, IN_L, IN_R, IN_START
};
static const uint32_t *s_gamepad = default_gamepad;

static int configure_gamepad(const char *spec) {
    static const uint32_t actions[] = {
        IN_JUMP, IN_TRICK, IN_BOOST, IN_ALT, IN_L, IN_R, IN_START
    };
    static uint32_t custom[GP_COUNT];
    s_gamepad = default_gamepad;
    if (!spec)
        return 1;
    unsigned used = 0;
    for (int i = 0; i < GP_COUNT; ++i) {
        if (i && *spec++ != ',')
            return 0;
        unsigned action = (unsigned)(*spec++ - '0');
        if (action >= SDL_arraysize(actions))
            return 0;
        custom[i] = actions[action];
        used |= 1u << action;
    }
    if (*spec || used != (1u << SDL_arraysize(actions)) - 1)
        return 0;
    s_gamepad = custom;
    return 1;
}

#ifndef __ANDROID__
/* RUSH_KEYBOARD is a flat CSV of SDL2 scancodes. Zero denotes an empty
 * slot. Only activate a complete, valid layout, leaving Escape for quit. */
static int configure_keyboard(const char *spec) {
    static KeyboardRow custom[SDL_arraysize(default_keyboard)];
    Uint8 used[SDL_NUM_SCANCODES] = {0};
    s_keyboard = default_keyboard;
    if (!spec)
        return 1;
    for (size_t i = 0; i < SDL_arraysize(custom); ++i) {
        int assigned = 0;
        custom[i].action = default_keyboard[i].action;
        for (size_t j = 0; j < SDL_arraysize(custom[i].keys); ++j) {
            if ((i || j) && *spec++ != ',')
                return 0;
            if (*spec < '0' || *spec > '9')
                return 0;
            int code = 0;
            do {
                code = code * 10 + (*spec++ - '0');
                if (code >= SDL_NUM_SCANCODES)
                    return 0;
            } while (*spec >= '0' && *spec <= '9');
            if (code) {
                if (code < SDL_SCANCODE_A || code == SDL_SCANCODE_ESCAPE || used[code])
                    return 0;
                used[code] = 1;
                assigned = 1;
            }
            custom[i].keys[j] = (SDL_Scancode)code;
        }
        if (!assigned)
            return 0;
    }
    if (*spec)
        return 0;
    s_keyboard = custom;
    return 1;
}
#endif

static uint32_t keyboard_buttons(const Uint8 *state) {
    uint32_t buttons = 0;
    int alt = state[SDL_SCANCODE_LALT] || state[SDL_SCANCODE_RALT];
    for (size_t i = 0; i < SDL_arraysize(default_keyboard); ++i) {
        const KeyboardRow *row = &s_keyboard[i];
        for (size_t j = 0; j < SDL_arraysize(row->keys); ++j) {
            SDL_Scancode key = row->keys[j];
            if (alt && (key == SDL_SCANCODE_RETURN || key == SDL_SCANCODE_KP_ENTER))
                continue;
            if (key && state[key]) {
                buttons |= row->action;
                break;
            }
        }
    }
    return buttons;
}

void platform_input_set_touch_mask(uint32_t mask) {
    __atomic_store_n(&s_touch_mask, mask, __ATOMIC_RELAXED);
}

int platform_input_has_gamepad(void) {
    return __atomic_load_n(&s_pad_count, __ATOMIC_RELAXED) > 0;
}

int platform_is_background(void) {
    return __atomic_load_n(&s_in_background, __ATOMIC_RELAXED);
}

#ifdef __ANDROID__
JNIEXPORT void JNICALL
Java_com_sonicrush_port_SonicRushActivity_nativeSetTouchMask(JNIEnv *env, jclass cls, jint mask) {
    (void)env; (void)cls;
    platform_input_set_touch_mask((uint32_t)mask);
}

JNIEXPORT void JNICALL
Java_com_sonicrush_port_SonicRushActivity_nativeSetFillScreen(JNIEnv *env, jclass cls, jint fill) {
    (void)env; (void)cls;
    platform_gl_set_fill_screen(fill != 0);
}

JNIEXPORT void JNICALL
Java_com_sonicrush_port_SonicRushActivity_nativeSetTouchVisible(JNIEnv *env, jclass cls, jint visible) {
    (void)env; (void)cls;
    platform_gl_set_touch_visible(visible != 0);
}

JNIEXPORT jint JNICALL
Java_com_sonicrush_port_SonicRushActivity_nativeHasGamepad(JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    return platform_input_has_gamepad();
}
#endif

/* Optional scripted input for automated menu/gameplay testing:
 * format: "frame:BTN,frame:BTN,..." where BTN is A|B|X|Y|L|R|START|UP|DOWN|LEFT|RIGHT (held 4 frames). */
#define MAX_SCRIPT_EVS 64
typedef struct { int frame; uint32_t mask; } ScriptEv;
static ScriptEv s_script[MAX_SCRIPT_EVS];
static int s_script_n = 0;
static int s_script_frame = 0;

void platform_input_set_script(const char *spec) {
    const char *p = spec;
    s_script_n = 0;
    s_script_frame = 0;
    while (p && *p && s_script_n < MAX_SCRIPT_EVS) {
        int fr = 0;
        uint32_t m = 0;
        while (*p == ' ' || *p == ',') p++;
        if (!*p) break;
        while (*p >= '0' && *p <= '9') { fr = fr * 10 + (*p - '0'); p++; }
        if (*p == ':') p++;
        if (strncmp(p, "START", 5) == 0) { m = IN_START; p += 5; }
        else if (strncmp(p, "RIGHT", 5) == 0) { m = IN_RIGHT; p += 5; }
        else if (strncmp(p, "LEFT", 4) == 0) { m = IN_LEFT; p += 4; }
        else if (strncmp(p, "DOWN", 4) == 0) { m = IN_DOWN; p += 4; }
        else if (strncmp(p, "UP", 2) == 0) { m = IN_UP; p += 2; }
        else if (*p == 'A') { m = IN_JUMP; p++; }
        else if (*p == 'B') { m = IN_TRICK; p++; }
        else if (*p == 'X') { m = IN_BOOST; p++; }
        else if (*p == 'Y') { m = IN_ALT; p++; }
        else if (*p == 'L') { m = IN_L; p++; }
        else if (*p == 'R') { m = IN_R; p++; }
        while (*p && *p != ',') p++;
        if (m) {
            s_script[s_script_n].frame = fr;
            s_script[s_script_n].mask = m;
            s_script_n++;
        }
    }
}

static void load_mapping_file(const char *path, const char *source, int required) {
    SDL_RWops *rw = SDL_RWFromFile(path, "rb");
    if (rw) {
        int added = SDL_GameControllerAddMappingsFromRW(rw, 1);
        /* "added" excludes profiles that updated an existing SDL mapping. */
        diagnostics_write("Controllers: %s %s, added=%d total=%d", source,
                          added < 0 ? "read failed" : "loaded", added, SDL_GameControllerNumMappings());
    } else if (required) {
        diagnostics_write("Controllers: %s unavailable, using built-in mappings", source);
    }
}

static void load_controller_mappings(void) {
    const char *custom = SDL_GetHint(SDL_HINT_GAMECONTROLLERCONFIG_FILE);
#ifdef __ANDROID__
    /* SDL_RWFromFile resolves the packaged asset through Android's AssetManager. */
    load_mapping_file("gamecontrollerdb.txt", "gamecontrollerdb.txt", 1);
    if (!custom || !*custom) {
        const char *dir = SDL_AndroidGetInternalStoragePath();
        char *path = NULL;
        if (dir && SDL_asprintf(&path, "%s/controller_map.txt", dir) >= 0) {
            load_mapping_file(path, "controller_map.txt", 0);
            SDL_free(path);
        }
    }
#else
    char *base = SDL_GetBasePath();
    static const char *const names[] = { "gamecontrollerdb.txt", "gamecontrollerdb.user.txt" };
    for (int i = 0; i < 2; ++i) {
        char *path = NULL;
        if (SDL_asprintf(&path, "%s%s", base ? base : "", names[i]) >= 0) {
            load_mapping_file(path, names[i], i == 0);
            SDL_free(path);
        }
    }
    SDL_free(base);
#endif
    /* SDL loads this at init too. Reapply it after the bundled database.
     * Inline SDL_GAMECONTROLLERCONFIG already has the highest SDL priority. */
    if (custom && *custom)
        load_mapping_file(custom, "SDL_GAMECONTROLLERCONFIG_FILE", 0);
}

static void close_pad(Gamepad *pad) {
    if (pad->map)
        SDL_GameControllerClose(pad->map);
    else if (pad->joy)
        SDL_JoystickClose(pad->joy);
    SDL_zero(*pad);
}

static int acceptable_pad(const Gamepad *pad) {
    if (!pad->map) {
        SDL_JoystickType type = SDL_JoystickGetType(pad->joy);
        if (type != SDL_JOYSTICK_TYPE_UNKNOWN && type != SDL_JOYSTICK_TYPE_GAMECONTROLLER)
            return 0;
#ifdef __ANDROID__
        /* SDL Android translates hats to buttons 11-14 and BUTTON_1..16
         * to 20-35, even if the device has no named A/B/X/Y keys. */
        if (pad->buttons >= 22)
            return 1;
#endif
        return pad->buttons >= 2 && (pad->axes >= 2 || pad->hats > 0);
    }
#ifdef __ANDROID__
    /* SDL also reports D-pad remotes, sometimes with CENTER/BACK as A/B.
     * Don't take the player slot or hide touch controls for those. */
    if (pad->axes < 2 && !pad->hats &&
        !SDL_GameControllerHasButton(pad->map, SDL_CONTROLLER_BUTTON_X) &&
        !SDL_GameControllerHasButton(pad->map, SDL_CONTROLLER_BUTTON_Y) &&
        !SDL_GameControllerHasButton(pad->map, SDL_CONTROLLER_BUTTON_LEFTSHOULDER) &&
        !SDL_GameControllerHasButton(pad->map, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) &&
        !(SDL_GameControllerHasButton(pad->map, SDL_CONTROLLER_BUTTON_B) &&
          SDL_GameControllerHasButton(pad->map, SDL_CONTROLLER_BUTTON_BACK)))
        return 0;
#endif
    return 1;
}

static void reset_pad(Gamepad *pad) {
    pad->stick = 0;
    pad->back_down = 0;
    pad->check_initial = 1;
}

static void release_pointer(void) {
    s_ptr_down = 0;
    s_ptr_pressed = 0;
    s_ptr_tap_pending = 0;
    s_ptr_is_touch = 0;
    s_ptr_finger = 0;
}

static void pointer_map_drawable(int px, int py, int *ds_x, int *ds_y) {
    int vx = 0, vy = 0, vw = 0, vh = 0;
    float u, v;
    int x, y;
    platform_gl_get_viewport(&vx, &vy, &vw, &vh);
    if (vw <= 0 || vh <= 0) {
        int dw = 640, dh = 480;
        platform_sdl_get_drawable_size(&dw, &dh);
        vx = 0;
        vy = 0;
        vw = dw;
        vh = dh;
    }
    if (vw <= 0 || vh <= 0) {
        *ds_x = 128;
        *ds_y = 96;
        return;
    }
    u = (float)(px - vx) / (float)vw;
    v = (float)(py - vy) / (float)vh;
    if (g_view_w > 640.0f) {
        x = (int)floorf((g_view_x + u * g_view_w) / 2.5f);
    } else {
        x = (int)(u * 256.0f);
        if (x < 0) x = 0;
        if (x > 255) x = 255;
    }
    y = (int)(v * 192.0f);
    if (y < 0) y = 0;
    if (y > 191) y = 191;
    *ds_x = x;
    *ds_y = y;
}

static void pointer_map_mouse(int mx, int my, int *ds_x, int *ds_y) {
    int ww = 0, wh = 0, dw = 0, dh = 0;
    int px = mx, py = my;
    if (s_window) {
        SDL_GetWindowSize(s_window, &ww, &wh);
        platform_sdl_get_drawable_size(&dw, &dh);
        if (ww > 0 && wh > 0 && dw > 0 && dh > 0) {
            px = (int)((float)mx * (float)dw / (float)ww);
            py = (int)((float)my * (float)dh / (float)wh);
        }
    }
    pointer_map_drawable(px, py, ds_x, ds_y);
}

int platform_input_get_pointer(int *ds_x, int *ds_y, int *just_pressed) {
    int interactive = s_sdl_ready && !s_headless && !s_focus_lost && !platform_is_background();
    if (ds_x) *ds_x = s_ptr_ds_x;
    if (ds_y) *ds_y = s_ptr_ds_y;
    if (!interactive) {
        if (just_pressed) *just_pressed = 0;
        return 0;
    }
    if (just_pressed) *just_pressed = (s_ptr_pressed || s_ptr_tap_pending) ? 1 : 0;
    return s_ptr_down ? 1 : 0;
}

static void release_input(void) {
    platform_input_set_touch_mask(0);
    release_pointer();
    for (int i = 0; i < 2; ++i)
        reset_pad(&s_pads[i]);
}

static void sync_controllers(void) {
    if (s_headless)
        return;
    int count = 0;
    /* Device indices change after hotplug. Match open handles by instance ID,
     * and promote the surviving controller when player one disconnects. */
    for (int i = 0; i < 2; ++i) {
        Gamepad *pad = &s_pads[i];
        if (!pad->joy)
            continue;
        if (!SDL_JoystickGetAttached(pad->joy)) {
            diagnostics_write("Controller P%d disconnected", i + 1);
            close_pad(pad);
            continue;
        }
        if (i != count) {
            s_pads[count] = *pad;
            SDL_zero(*pad);
            reset_pad(&s_pads[count]);
            diagnostics_write("Controller P%d moved to P%d", i + 1, count + 1);
        }
        ++count;
    }
    int n = SDL_NumJoysticks();
    for (int i = 0; i < n && count < 2; ++i) {
        SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
        if (id < 0 || (count && s_pads[0].id == id))
            continue;
        Gamepad pad = {0};
        if (SDL_IsGameController(i))
            pad.map = SDL_GameControllerOpen(i);
        pad.joy = pad.map ? SDL_GameControllerGetJoystick(pad.map) : SDL_JoystickOpen(i);
        if (!pad.joy || SDL_JoystickInstanceID(pad.joy) != id) {
            close_pad(&pad);
            continue;
        }
        pad.id = id;
        pad.buttons = SDL_JoystickNumButtons(pad.joy);
        pad.axes = SDL_JoystickNumAxes(pad.joy);
        pad.hats = SDL_JoystickNumHats(pad.joy);
        if (!acceptable_pad(&pad)) {
            close_pad(&pad);
            continue;
        }
        const char *name = pad.map ? SDL_GameControllerName(pad.map) : SDL_JoystickName(pad.joy);
        char model[80];
        SDL_strlcpy(model, name ? name : "unknown", sizeof(model));
        model[strcspn(model, "\r\n")] = 0;
        diagnostics_write("Controller P%d: %s | %s | buttons=%d axes=%d hats=%d", count + 1,
                          model, pad.map ? "SDL mapped" : "generic joystick", pad.buttons, pad.axes, pad.hats);
        reset_pad(&pad);
        s_pads[count++] = pad;
    }
    __atomic_store_n(&s_pad_count, count, __ATOMIC_RELAXED);
}

void platform_sdl_set_fullscreen(int fullscreen) {
    s_fullscreen = fullscreen ? 1 : 0;
}

#ifndef __ANDROID__
static void toggle_fullscreen(void) {
    if (!s_window || s_headless)
        return;
    s_fullscreen = !s_fullscreen;
    if (SDL_SetWindowFullscreen(s_window, s_fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0) != 0) {
        SRPC_LOGE("platform: SDL_SetWindowFullscreen failed: %s", SDL_GetError());
        s_fullscreen = !s_fullscreen;
        return;
    }
    diagnostics_write("Fullscreen %s", s_fullscreen ? "on" : "off");
}
#endif

int platform_sdl_init(int headless) {
    uint32_t flags = SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_TIMER | SDL_INIT_GAMECONTROLLER;
    uint32_t win_flags;
    s_headless = headless;
    s_quit = 0;
    s_focus_lost = 0;
    __atomic_store_n(&s_in_background, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&s_touch_mask, 0, __ATOMIC_RELAXED);
    release_pointer();

#ifndef __ANDROID__
    SDL_SetMainReady();
    const char *keyboard = SDL_getenv("RUSH_KEYBOARD");
    if (!configure_keyboard(keyboard))
        diagnostics_write("Keyboard: invalid bindings, using defaults");
    else if (keyboard)
        diagnostics_write("Keyboard: launcher bindings loaded");
#endif
    const char *gamepad = SDL_getenv("RUSH_GAMEPAD");
    if (!configure_gamepad(gamepad))
        diagnostics_write("Gamepad: invalid bindings, using defaults");
    else if (gamepad)
        diagnostics_write("Gamepad: launcher bindings loaded");
    if (SDL_Init(flags) != 0) {
        SRPC_LOGE("platform: SDL_Init failed: %s (continuing without GL/video)", SDL_GetError());
        s_headless = 1;
        return -1;
    }
    s_sdl_ready = 1;

#if defined(__ANDROID__) || defined(SRPC_GLES2)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
#endif
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

#ifdef __ANDROID__
    /* Allow live portrait <-> landscape rotation while avoiding upside-down flips. */
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "Portrait LandscapeLeft LandscapeRight");
    win_flags = SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_RESIZABLE;
#else
    win_flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | (headless ? SDL_WINDOW_HIDDEN : SDL_WINDOW_SHOWN);
    if (!headless && s_fullscreen)
        win_flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
#endif
    int initial_w = 640, initial_h = 480;
#ifndef __ANDROID__
    if (srpc_display.wide) {
        SDL_Rect work = {0, 0, 1280, 720};
        SDL_GetDisplayUsableBounds(0, &work);
        SDL_DisplayMode mode = {0};
        SDL_GetDesktopDisplayMode(0, &mode);
        float aspect = srpc_aspect(srpc_display.wide, mode.w, mode.h);
        if (work.h < 600) initial_h = work.h * 4 / 5;
        if (initial_h * aspect > work.w * 0.95f) initial_h = (int)(work.w * 0.95f / aspect);
        initial_w = (int)(initial_h * aspect + 0.5f);
    }
#endif
    s_window = SDL_CreateWindow(
        "Sonic Rush",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        initial_w, initial_h,
        win_flags
    );
    if (!s_window) {
        SRPC_LOGE("platform: SDL_CreateWindow failed: %s", SDL_GetError());
        return -1;
    }

    s_gl_ctx = SDL_GL_CreateContext(s_window);
    if (!s_gl_ctx) {
        /* Fallback to 16-bit depth buffer on mobile GPUs without 24-bit depth configs */
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 16);
        s_gl_ctx = SDL_GL_CreateContext(s_window);
    }
    if (!s_gl_ctx) {
        SRPC_LOGE("platform: SDL_GL_CreateContext failed: %s", SDL_GetError());
        return -1;
    }

    SDL_GL_MakeCurrent(s_window, s_gl_ctx);
    SDL_GL_SetSwapInterval(headless ? 0 : 1);
    int dw, dh;
    platform_sdl_get_drawable_size(&dw, &dh);
    diagnostics_write("Video driver=%s drawable=%dx%d swap_interval=%d",
                      SDL_GetCurrentVideoDriver(), dw, dh, SDL_GL_GetSwapInterval());

    if (!s_headless) {
        load_controller_mappings();
        sync_controllers();
    }

    return 0;
}

void platform_sdl_shutdown(void) {
    int i;
    diagnostics_close();
    platform_audio_shutdown();
    platform_gl_shutdown();
    __atomic_store_n(&s_pad_count, 0, __ATOMIC_RELAXED);
    for (i = 0; i < 2; i++)
        close_pad(&s_pads[i]);
    if (s_gl_ctx) {
        SDL_GL_DeleteContext(s_gl_ctx);
        s_gl_ctx = NULL;
    }
    if (s_window) {
        SDL_DestroyWindow(s_window);
        s_window = NULL;
    }
    if (s_sdl_ready) {
        SDL_Quit();
        s_sdl_ready = 0;
    }
}

int platform_sdl_has_gl(void) {
    return s_gl_ctx != NULL;
}

void platform_sdl_get_drawable_size(int *w, int *h) {
    int dw = 640, dh = 480;
    if (s_window)
        SDL_GL_GetDrawableSize(s_window, &dw, &dh);
    if (dw <= 0) dw = 640;
    if (dh <= 0) dh = 480;
    if (w) *w = dw;
    if (h) *h = dh;
}

int platform_refresh_rate(void) {
    SDL_DisplayMode mode;
    int display = s_window ? SDL_GetWindowDisplayIndex(s_window) : -1;
    return display >= 0 && SDL_GetCurrentDisplayMode(display, &mode) == 0 ? mode.refresh_rate : 0;
}

void platform_sdl_swap(void) {
    if (s_window && s_gl_ctx)
        SDL_GL_SwapWindow(s_window);
}

void platform_sdl_pump(void) {
    SDL_Event ev;
    int changed = 0;
    if (!s_sdl_ready)
        return;
    s_ptr_pressed = 0;
    s_ptr_tap_pending = 0;
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_QUIT:
        case SDL_APP_TERMINATING:
            s_quit = 1;
            break;
        case SDL_APP_WILLENTERBACKGROUND:
        case SDL_APP_DIDENTERBACKGROUND:
            if (!platform_is_background()) {
                diagnostics_flush_frames();
                diagnostics_write("Background");
            }
            __atomic_store_n(&s_in_background, 1, __ATOMIC_RELAXED);
            release_input();
            platform_audio_pause(1);
            break;
        case SDL_APP_WILLENTERFOREGROUND:
        case SDL_APP_DIDENTERFOREGROUND:
            if (platform_is_background()) {
                diagnostics_flush_frames();
                diagnostics_write("Foreground");
            }
            __atomic_store_n(&s_in_background, 0, __ATOMIC_RELAXED);
            platform_audio_pause(0);
            changed = 1;
            break;
        case SDL_WINDOWEVENT:
#ifndef __ANDROID__
            /* WM_CLOSE from the launcher follows the normal frame-end shutdown. */
            if (ev.window.event == SDL_WINDOWEVENT_CLOSE &&
                (!s_window || ev.window.windowID == SDL_GetWindowID(s_window)))
                s_quit = 1;
#endif
            if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED)
                diagnostics_write("Window resized %dx%d", ev.window.data1, ev.window.data2);
            if (ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                s_focus_lost = 1;
                release_input();
            } else if (ev.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
                s_focus_lost = 0;
                changed = 1;
            }
            break;
#ifndef __ANDROID__
        case SDL_KEYDOWN:
            if (ev.key.keysym.sym == SDLK_ESCAPE) {
                s_quit = 1;
            } else if (!ev.key.repeat &&
                       (ev.key.keysym.sym == SDLK_F11 ||
                        ((ev.key.keysym.sym == SDLK_RETURN || ev.key.keysym.sym == SDLK_KP_ENTER) &&
                         (ev.key.keysym.mod & KMOD_ALT)))) {
                toggle_fullscreen();
            }
            break;
#endif
        case SDL_FINGERDOWN: {
            if (!s_ptr_is_touch || !s_ptr_down) {
                int dw = 0, dh = 0;
                platform_sdl_get_drawable_size(&dw, &dh);
                s_ptr_is_touch = 1;
                s_ptr_finger = ev.tfinger.fingerId;
                s_ptr_down = 1;
                s_ptr_pressed = 1;
                s_ptr_tap_pending = 0;
                pointer_map_drawable((int)(ev.tfinger.x * (float)dw + 0.5f),
                                     (int)(ev.tfinger.y * (float)dh + 0.5f),
                                     &s_ptr_ds_x, &s_ptr_ds_y);
            }
            break;
        }
        case SDL_FINGERMOTION: {
            if (s_ptr_is_touch && s_ptr_down && ev.tfinger.fingerId == s_ptr_finger) {
                int dw = 0, dh = 0;
                platform_sdl_get_drawable_size(&dw, &dh);
                pointer_map_drawable((int)(ev.tfinger.x * (float)dw + 0.5f),
                                     (int)(ev.tfinger.y * (float)dh + 0.5f),
                                     &s_ptr_ds_x, &s_ptr_ds_y);
            }
            break;
        }
        case SDL_FINGERUP:
            if (s_ptr_is_touch && ev.tfinger.fingerId == s_ptr_finger) {
                if (s_ptr_pressed)
                    s_ptr_tap_pending = 1;
                s_ptr_down = 0;
                s_ptr_is_touch = 0;
                s_ptr_finger = 0;
            }
            break;
        case SDL_MOUSEBUTTONDOWN:
            if (ev.button.which == SDL_TOUCH_MOUSEID || s_ptr_is_touch)
                break;
            if (ev.button.button == SDL_BUTTON_LEFT) {
                s_ptr_down = 1;
                s_ptr_pressed = 1;
                s_ptr_tap_pending = 0;
                pointer_map_mouse(ev.button.x, ev.button.y, &s_ptr_ds_x, &s_ptr_ds_y);
            }
            break;
        case SDL_MOUSEMOTION:
            if (ev.motion.which == SDL_TOUCH_MOUSEID || s_ptr_is_touch)
                break;
            if (s_ptr_down)
                pointer_map_mouse(ev.motion.x, ev.motion.y, &s_ptr_ds_x, &s_ptr_ds_y);
            break;
        case SDL_MOUSEBUTTONUP:
            if (ev.button.which == SDL_TOUCH_MOUSEID || s_ptr_is_touch)
                break;
            if (ev.button.button == SDL_BUTTON_LEFT && s_ptr_down) {
                if (s_ptr_pressed)
                    s_ptr_tap_pending = 1;
                s_ptr_down = 0;
            }
            break;
        case SDL_JOYDEVICEADDED:
        case SDL_JOYDEVICEREMOVED:
        case SDL_CONTROLLERDEVICEADDED:
        case SDL_CONTROLLERDEVICEREMOVED:
            changed = 1;
            break;
        case SDL_CONTROLLERDEVICEREMAPPED:
            for (int i = 0; i < 2; ++i)
                if (s_pads[i].joy && s_pads[i].id == ev.cdevice.which)
                    reset_pad(&s_pads[i]);
            break;
        default:
            break;
        }
    }
    if (changed)
        sync_controllers();
}

int platform_should_quit(void) {
    return s_quit;
}

static int apply_deadzone(int v) {
    if (v > -g_input_deadzone && v < g_input_deadzone)
        return 0;
    return v;
}

static int raw_button(const Gamepad *pad, int index) {
    return index < pad->buttons && SDL_JoystickGetButton(pad->joy, index);
}

/* Unknown USB pads often expose the same 8 or 10 buttons with no SDL
 * mapping. Only use this layout if SDL has no profile for the device. */
static uint32_t generic_buttons(const Gamepad *pad, int *back) {
    uint32_t buttons = 0;
    int offset = 0;
#ifdef __ANDROID__
    /* Android's SDL driver has standard key numbers even on an unmapped
     * joystick, and translates hat axes to the same D-pad button numbers. */
    if (pad->buttons >= 22)
        offset = 20;
    if (raw_button(pad, SDL_CONTROLLER_BUTTON_DPAD_LEFT))  buttons |= IN_LEFT;
    if (raw_button(pad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) buttons |= IN_RIGHT;
    if (raw_button(pad, SDL_CONTROLLER_BUTTON_DPAD_UP))    buttons |= IN_UP;
    if (raw_button(pad, SDL_CONTROLLER_BUTTON_DPAD_DOWN))  buttons |= IN_DOWN;
    if (raw_button(pad, SDL_CONTROLLER_BUTTON_START)) buttons |= GP_MASK(GP_START);
    if (raw_button(pad, SDL_CONTROLLER_BUTTON_LEFTSHOULDER)) buttons |= GP_MASK(GP_LB);
    if (raw_button(pad, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) buttons |= GP_MASK(GP_RB);
    if (raw_button(pad, 15)) buttons |= GP_MASK(GP_LT);
    if (raw_button(pad, 16)) buttons |= GP_MASK(GP_RT);
    *back = raw_button(pad, SDL_CONTROLLER_BUTTON_BACK);
#endif
    if (pad->hats) {
        Uint8 hat = SDL_JoystickGetHat(pad->joy, 0);
        if (hat & SDL_HAT_LEFT)  buttons |= IN_LEFT;
        if (hat & SDL_HAT_RIGHT) buttons |= IN_RIGHT;
        if (hat & SDL_HAT_UP)    buttons |= IN_UP;
        if (hat & SDL_HAT_DOWN)  buttons |= IN_DOWN;
    }
    if (raw_button(pad, offset))     buttons |= GP_MASK(GP_A);
    if (raw_button(pad, offset + 1)) buttons |= GP_MASK(GP_B);
    if (raw_button(pad, offset + 2)) buttons |= GP_MASK(GP_X);
    if (raw_button(pad, offset + 3)) buttons |= GP_MASK(GP_Y);
#ifdef __ANDROID__
    if (!offset)
        return buttons;
#endif
    if (raw_button(pad, offset + 4)) buttons |= GP_MASK(GP_LB);
    if (raw_button(pad, offset + 5)) buttons |= GP_MASK(GP_RB);
    int select = offset + 6;
    if (pad->buttons >= offset + 10) {
        if (raw_button(pad, offset + 6)) buttons |= GP_MASK(GP_LT);
        if (raw_button(pad, offset + 7)) buttons |= GP_MASK(GP_RT);
        select += 2;
    }
    *back |= raw_button(pad, select);
    if (raw_button(pad, select + 1)) buttons |= GP_MASK(GP_START);
    return buttons;
}

static uint32_t mapped_buttons(const Gamepad *pad, int *back) {
    static const struct {
        SDL_GameControllerButton button;
        uint32_t mask;
    } keys[] = {
        {SDL_CONTROLLER_BUTTON_DPAD_LEFT, IN_LEFT},
        {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, IN_RIGHT},
        {SDL_CONTROLLER_BUTTON_DPAD_UP, IN_UP},
        {SDL_CONTROLLER_BUTTON_DPAD_DOWN, IN_DOWN},
        {SDL_CONTROLLER_BUTTON_A, GP_MASK(GP_A)},
        {SDL_CONTROLLER_BUTTON_B, GP_MASK(GP_B)},
        {SDL_CONTROLLER_BUTTON_X, GP_MASK(GP_X)},
        {SDL_CONTROLLER_BUTTON_Y, GP_MASK(GP_Y)},
        {SDL_CONTROLLER_BUTTON_START, GP_MASK(GP_START)},
        {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, GP_MASK(GP_LB)},
        {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, GP_MASK(GP_RB)},
    };
    uint32_t buttons = 0;
    for (size_t i = 0; i < SDL_arraysize(keys); ++i)
        if (SDL_GameControllerGetButton(pad->map, keys[i].button))
            buttons |= keys[i].mask;
    *back = SDL_GameControllerGetButton(pad->map, SDL_CONTROLLER_BUTTON_BACK);
#ifdef __ANDROID__
    /* SDL2's Android auto-mapper omits digital-only L2/R2. */
    if (!SDL_GameControllerHasAxis(pad->map, SDL_CONTROLLER_AXIS_TRIGGERLEFT) && raw_button(pad, 15))
        buttons |= GP_MASK(GP_LT);
    if (!SDL_GameControllerHasAxis(pad->map, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) && raw_button(pad, 16))
        buttons |= GP_MASK(GP_RT);
#endif
    return buttons;
}

static uint32_t stick_direction(int axis, uint32_t prev, uint32_t negative, uint32_t positive) {
    /* A smaller release threshold prevents repeated menu steps when the
     * stick hovers near half travel. Each axis works independently. */
    int press = g_input_dir_threshold;
    int release = press * 3 / 4;
    if (axis < 0 && -axis >= ((prev & negative) ? release : press))
        return negative;
    if (axis > 0 && axis >= ((prev & positive) ? release : press))
        return positive;
    return 0;
}

static void poll_controller(Gamepad *pad, uint32_t *held, uint32_t *dpad,
                            int *ax, int *ay, int *lt, int *rt) {
    int back = 0;
    uint32_t buttons = pad->map ? mapped_buttons(pad, &back) : generic_buttons(pad, &back);
    if (pad->check_initial) {
        /* A or Start may still be held from selecting Play in the launcher. */
        pad->suppress = buttons & (GP_MASK(GP_A) | GP_MASK(GP_START));
        pad->check_initial = 0;
    }
    pad->suppress &= buttons;
    buttons &= ~pad->suppress;
    *dpad |= buttons & (IN_LEFT | IN_RIGHT | IN_UP | IN_DOWN);
    *held |= *dpad;
    for (int i = 0; i < GP_COUNT; ++i)
        if (buttons & GP_MASK(i))
            *held |= s_gamepad[i];
    if (back) {
        Uint32 now = SDL_GetTicks();
        if (!pad->back_down)
            pad->back_since = now;
        else if (now - pad->back_since >= 1500)
            s_quit = 1;
    }
    pad->back_down = back;
    if (pad->map) {
        *ax = SDL_GameControllerGetAxis(pad->map, SDL_CONTROLLER_AXIS_LEFTX) / 256;
        *ay = SDL_GameControllerGetAxis(pad->map, SDL_CONTROLLER_AXIS_LEFTY) / 256;
        /* Preserve analogue travel after swapping L/R. A trigger bound to
         * another action acts as a digital button only, without leaking its
         * raw value to Special Stages. Two sources can share one action. */
        for (int i = GP_LT; i <= GP_RT; ++i) {
            SDL_GameControllerAxis axis = i == GP_LT ? SDL_CONTROLLER_AXIS_TRIGGERLEFT
                                                     : SDL_CONTROLLER_AXIS_TRIGGERRIGHT;
            int value = SDL_GameControllerGetAxis(pad->map, axis) / 128;
            const uint32_t action = s_gamepad[i];
            if (action == IN_L) {
                if (value > *lt) *lt = value;
            } else if (action == IN_R) {
                if (value > *rt) *rt = value;
            } else if (value >= 128) {
                *held |= action;
            }
        }
    } else if (pad->axes >= 2) {
        *ax = SDL_JoystickGetAxis(pad->joy, 0) / 256;
        *ay = SDL_JoystickGetAxis(pad->joy, 1) / 256;
    }
    *ax = apply_deadzone(*ax);
    *ay = apply_deadzone(*ay);
    pad->stick = stick_direction(*ax, pad->stick, IN_LEFT, IN_RIGHT) |
                 stick_direction(*ay, pad->stick, IN_UP, IN_DOWN);
    *held |= pad->stick;
}

void input_poll_port(int port, InputState *in) {
    uint32_t prev = in->held;
    uint32_t held = 0, dpad = 0;
    int ax = 0, ay = 0, lt = 0, rt = 0;

    platform_sdl_pump();

    int interactive = s_sdl_ready && !s_headless && !s_focus_lost && !platform_is_background();
    if (port == 0 && interactive) {
        const uint8_t *ks = SDL_GetKeyboardState(NULL);
        if (ks) {
            held = keyboard_buttons(ks);
            dpad = held & (IN_LEFT | IN_RIGHT | IN_UP | IN_DOWN);
        }
    }

    if (interactive && port >= 0 && port < 2 && s_pads[port].joy) {
        poll_controller(&s_pads[port], &held, &dpad, &ax, &ay, &lt, &rt);
    }

    if (port == 0 && interactive) {
        uint32_t tm = __atomic_load_n(&s_touch_mask, __ATOMIC_RELAXED);
        if (tm) {
            held |= tm;
            dpad |= (tm & (IN_LEFT | IN_RIGHT | IN_UP | IN_DOWN));
        }
    }

    if (port == 0 && s_script_n > 0) {
        int i;
        for (i = 0; i < s_script_n; i++) {
            if (s_script_frame >= s_script[i].frame && s_script_frame < s_script[i].frame + 4)
                held |= s_script[i].mask;
        }
        s_script_frame++;
    }

    /* Raw trigger strength is used by Special Stages. Keep the analogue
     * value when available, and give every digital L/R source full travel. */
    if (held & IN_L) lt = 255;
    if (held & IN_R) rt = 255;
    if (lt >= 128) held |= IN_L;
    if (rt >= 128) held |= IN_R;

    /* Digital input wins over a conflicting stick on the same axis. If two
     * digital sources push against each other, treat that axis as neutral. */
    const uint32_t horizontal = IN_LEFT | IN_RIGHT, vertical = IN_UP | IN_DOWN;
    if ((held & horizontal) == horizontal) {
        ax = 0;
        if ((dpad & horizontal) == horizontal) dpad &= ~horizontal;
        held = (held & ~horizontal) | (dpad & horizontal);
    }
    if ((held & vertical) == vertical) {
        ay = 0;
        if ((dpad & vertical) == vertical) dpad &= ~vertical;
        held = (held & ~vertical) | (dpad & vertical);
    }
    in->held = held;
    in->pressed = held & ~prev;
    in->released = prev & ~held;
    in->ax = ax;
    in->ay = ay;
    in->lt = lt;
    in->rt = rt;
    in->dpad = dpad;
}

void input_poll(InputState *in) {
    input_poll_port(0, in);
}

int input_port_present(int port) {
    if (port == 0)
        return 1;
    if (port == 1)
        return __atomic_load_n(&s_pad_count, __ATOMIC_RELAXED) >= 2;
    return 0;
}
