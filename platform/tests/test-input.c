/* Host integration test. Uses SDL's real virtual-driver, event queue, controller
 * mapper and polling code without requiring a display, ROM, or physical pad. */
#include "../sdl_compat.h"
#include <stdarg.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "FAIL line %d: %s (%s)\n", __LINE__, #expr, SDL_GetError()); exit(1); \
} } while (0)

static SDL_JoystickID virtual_id(int i) {
    return SDL_JoystickIsVirtual(i) ? SDL_JoystickGetDeviceInstanceID(i) : -1;
}
static Uint8 keys[SDL_NUM_SCANCODES];
static Uint32 mock_ticks;
/* Ignore any controllers attached to the computer running this test. */
#define SDL_JoystickGetDeviceInstanceID virtual_id
#define SDL_GetKeyboardState(count) keys
#define SDL_GetTicks() mock_ticks
#include "../input_sdl.c"
#undef SDL_JoystickGetDeviceInstanceID
#undef SDL_GetKeyboardState
#undef SDL_GetTicks

void diagnostics_write(const char *format, ...) {
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    putchar('\n');
}
void srpc_log(int error, const char *format, ...) { (void)error; (void)format; }
void diagnostics_flush_frames(void) {}
void diagnostics_close(void) {}
void platform_audio_shutdown(void) {}
void platform_gl_shutdown(void) {}
void platform_audio_pause(int paused) { (void)paused; }

static SDL_Joystick *attach(SDL_JoystickType type, int axes, int buttons, int hats) {
    int index = SDL_JoystickAttachVirtual(type, axes, buttons, hats);
    CHECK(index >= 0);
    SDL_Joystick *joy = SDL_JoystickOpen(index);
    CHECK(joy);
    return joy;
}
static void detach(SDL_Joystick *joy) {
    SDL_JoystickID id = SDL_JoystickInstanceID(joy);
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        if (virtual_id(i) == id) {
            CHECK(!SDL_JoystickDetachVirtual(i));
            SDL_JoystickClose(joy);
            platform_sdl_pump();
            return;
        }
    }
    CHECK(0);
}
static void button(SDL_Joystick *joy, int id, int state) {
    CHECK(!SDL_JoystickSetVirtualButton(joy, id, (Uint8)state));
}
static void axis(SDL_Joystick *joy, int id, int value) {
    CHECK(!SDL_JoystickSetVirtualAxis(joy, id, (Sint16)value));
}
static void focus(int gained) {
    SDL_Event ev = {0};
    ev.type = SDL_WINDOWEVENT;
    ev.window.event = gained ? SDL_WINDOWEVENT_FOCUS_GAINED : SDL_WINDOWEVENT_FOCUS_LOST;
    CHECK(SDL_PushEvent(&ev) == 1);
}

static void check_keyboard(void) {
    const char *layout =
        "4,0,0,5,0,0,6,0,0,7,0,0,8,0,25,9,26,0,10,0,0,11,0,0,12,0,0,13,0,0,14,0,0";
    const uint32_t actions[] = {
        IN_LEFT, IN_RIGHT, IN_UP, IN_DOWN, IN_JUMP, IN_BOOST,
        IN_TRICK, IN_ALT, IN_START, IN_L, IN_R,
    };
    InputState p1 = {0}, p2 = {0};
    CHECK(configure_keyboard(layout));
    for (size_t i = 0; i < SDL_arraysize(actions); ++i) {
        keys[SDL_SCANCODE_A + i] = 1;
        input_poll(&p1);
        input_poll_port(1, &p2);
        CHECK(p1.pressed == actions[i] && !p2.held);
        CHECK(p1.dpad == (i < 4 ? actions[i] : 0));
        CHECK(p1.lt == (actions[i] == IN_L ? 255 : 0));
        CHECK(p1.rt == (actions[i] == IN_R ? 255 : 0));
        keys[SDL_SCANCODE_A + i] = 0;
        input_poll(&p1);
        CHECK(p1.released == actions[i]);
    }
    keys[SDL_SCANCODE_Z] = keys[SDL_SCANCODE_RETURN] = 1;
    input_poll(&p1);
    CHECK(!p1.held); /* Defaults have been replaced. */
    keys[SDL_SCANCODE_V] = keys[SDL_SCANCODE_W] = 1;
    input_poll(&p1);
    CHECK(p1.held == (IN_JUMP | IN_BOOST));
    keys[SDL_SCANCODE_V] = keys[SDL_SCANCODE_W] = 0;

    char bad[128];
    const char *invalid_first_rows[] = {
        "0,0,0", "5,0,0", "41,0,0", "-1,0,0", "512,0,0", "999999999999,0,0", "4,,0"
    };
    for (size_t i = 0; i < SDL_arraysize(invalid_first_rows); ++i) {
        snprintf(bad, sizeof(bad), "%s%s", invalid_first_rows[i], layout + 5);
        CHECK(!configure_keyboard(bad));
        CHECK(keyboard_buttons(keys) == (IN_JUMP | IN_START));
    }
    CHECK(!configure_keyboard("4,0,0"));
    snprintf(bad, sizeof(bad), "%s,0", layout);
    CHECK(!configure_keyboard(bad));
    CHECK(configure_keyboard(layout) && configure_keyboard(NULL));
    CHECK(keyboard_buttons(keys) == (IN_JUMP | IN_START));
    SDL_zero(keys);
    puts("PASS 11 keyboard actions, alternate slots, triggers, invalid layouts and fallback");
}

int main(void) {
    SDL_SetMainReady();
    CHECK(!SDL_Init(SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS | SDL_INIT_TIMER));
    s_sdl_ready = 1;
    load_controller_mappings();
    check_keyboard();
    InputState p1 = {0}, p2 = {0};
    SDL_Joystick *first = attach(SDL_JOYSTICK_TYPE_GAMECONTROLLER, 6, 15, 0);
    button(first, SDL_CONTROLLER_BUTTON_A, 1);
    button(first, SDL_CONTROLLER_BUTTON_START, 1);
    SDL_JoystickUpdate();
    sync_controllers();
    input_poll(&p1);
    CHECK(platform_input_has_gamepad() && !input_port_present(1));
    CHECK(s_pads[0].map && !p1.held);
    button(first, SDL_CONTROLLER_BUTTON_A, 0);
    button(first, SDL_CONTROLLER_BUTTON_START, 0);
    input_poll(&p1);
    CHECK(!p1.released);
    button(first, SDL_CONTROLLER_BUTTON_A, 1);
    button(first, SDL_CONTROLLER_BUTTON_START, 1);
    input_poll(&p1);
    CHECK(p1.pressed == (IN_JUMP | IN_START));
    input_poll(&p1);
    CHECK(!p1.pressed && p1.held == (IN_JUMP | IN_START));
    button(first, SDL_CONTROLLER_BUTTON_A, 0);
    button(first, SDL_CONTROLLER_BUTTON_START, 0);
    input_poll(&p1);
    CHECK(p1.released == (IN_JUMP | IN_START));
    puts("PASS duplicate event handling, held launcher buttons, edges");

    axis(first, 0, 4500);
    input_poll(&p1);
    CHECK(!p1.ax && !p1.held);
    axis(first, 0, 18500);
    axis(first, 1, -32768);
    input_poll(&p1);
    CHECK(p1.pressed == (IN_UP | IN_RIGHT) && !p1.dpad && p1.ay == -128);
    axis(first, 0, 14700);
    input_poll(&p1);
    CHECK(p1.held == (IN_UP | IN_RIGHT) && !p1.pressed);
    axis(first, 0, 10000);
    input_poll(&p1);
    CHECK(p1.released == IN_RIGHT);
    button(first, SDL_CONTROLLER_BUTTON_DPAD_DOWN, 1);
    input_poll(&p1);
    CHECK(p1.dpad == IN_DOWN && p1.held == IN_DOWN && !p1.ay);
    axis(first, 1, 0);
    axis(first, 4, 20000);
    axis(first, 5, -18000);
    input_poll(&p1);
    CHECK(p1.lt > 128 && p1.lt < 255 && p1.rt > 0 && p1.rt < 128);
    CHECK(p1.held == (IN_DOWN | IN_L));
    keys[SDL_SCANCODE_Q] = 1;
    platform_input_set_touch_mask(IN_RIGHT | IN_R);
    input_poll(&p1);
    CHECK(p1.lt == 255 && p1.rt == 255 && p1.dpad == (IN_DOWN | IN_RIGHT));
    keys[SDL_SCANCODE_Q] = 0;
    focus(0);
    input_poll(&p1);
    CHECK(!p1.held && !p1.rt && !p1.lt && !p1.dpad);
    button(first, SDL_CONTROLLER_BUTTON_DPAD_DOWN, 0);
    button(first, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, 1);
    axis(first, 4, -32768);
    axis(first, 5, -32768);
    focus(1);
    input_poll(&p1);
    CHECK(p1.held == IN_R && p1.rt == 255 && !p1.lt);
    puts("PASS stick hysteresis, D-pad, triggers, keyboard, touch, focus");

    SDL_Joystick *second = attach(SDL_JOYSTICK_TYPE_GAMECONTROLLER, 6, 15, 0);
    input_poll_port(1, &p2);
    CHECK(input_port_present(1) && s_pads[0].id != s_pads[1].id);
    button(second, SDL_CONTROLLER_BUTTON_X, 1);
    input_poll(&p1);
    input_poll_port(1, &p2);
    CHECK(p1.held == IN_R && p2.held == IN_BOOST);
    SDL_Joystick *third = attach(SDL_JOYSTICK_TYPE_UNKNOWN, 2, 10, 1);
    detach(first);
    input_poll(&p1);
    input_poll_port(1, &p2);
    CHECK(p1.held == IN_BOOST && p1.released == IN_R && !p2.held);
    CHECK(s_pads[1].joy == third && !s_pads[1].map);
    detach(second);
    input_poll(&p1);
    CHECK(!p1.held && !input_port_present(1) && s_pads[0].joy == third);
    puts("PASS two ports, unplug, promotion, waiting third controller");

    CHECK(!SDL_JoystickSetVirtualHat(third, 0, SDL_HAT_LEFTUP));
    button(third, 0, 1);
    button(third, 7, 1);
    button(third, 9, 1);
    input_poll(&p1);
    CHECK(p1.dpad == (IN_UP | IN_LEFT));
    CHECK(p1.held == (IN_UP | IN_LEFT | IN_JUMP | IN_START | IN_R) && p1.rt == 255);
    button(third, 8, 1);
    input_poll(&p1);
    mock_ticks += 1499;
    input_poll(&p1);
    CHECK(!platform_should_quit());
    detach(third);
    input_poll(&p1);
    CHECK(!p1.held && !platform_input_has_gamepad());
    SDL_Joystick *wheel = attach(SDL_JOYSTICK_TYPE_WHEEL, 3, 10, 0);
    input_poll(&p1);
    CHECK(!platform_input_has_gamepad());
    detach(wheel);
    SDL_Joystick *last = attach(SDL_JOYSTICK_TYPE_UNKNOWN, 2, 8, 0);
    button(last, 6, 1);
    mock_ticks += 1000;
    input_poll(&p1);
    CHECK(!platform_should_quit());
    focus(0);
    input_poll(&p1);
    mock_ticks += 2000;
    focus(1);
    input_poll(&p1);
    CHECK(!platform_should_quit());
    mock_ticks += 1500;
    input_poll(&p1);
    CHECK(platform_should_quit());
    detach(last);
    s_quit = 0;
    SDL_Event close = {0};
    close.type = SDL_WINDOWEVENT;
    close.window.event = SDL_WINDOWEVENT_CLOSE;
    CHECK(SDL_PushEvent(&close) == 1);
    platform_sdl_pump();
    CHECK(platform_should_quit());
    puts("PASS launcher window close requests orderly shutdown");
    platform_sdl_shutdown();
    CHECK(!platform_input_has_gamepad());
    puts("PASS generic fallback, wheel exclusion, reconnect, hold Back to quit");
    return 0;
}
