#ifndef SRPC_PLATFORM_H
#define SRPC_PLATFORM_H

#include <stddef.h>
#include <stdint.h>
#include "mods/mods.h"

void diagnostics_open(void);
void diagnostics_write(const char *format, ...) __attribute__((format(printf, 1, 2)));
void diagnostics_frame(int frame, uint64_t before_swap_us);
void diagnostics_flush_frames(void);
void diagnostics_close(void);

/* Virtual /cd/ filesystem backed by host directory (PC / Android) */
void platform_fs_init(const char *data_dir);
void platform_fs_mount_mods(const char *root, int trace);
const SrModGameplay *platform_mods_gameplay(void);
const char *platform_fs_data_dir(void);
int platform_fs_resolve(const char *path, char *out, size_t out_sz);

/* File-backed save storage (replaces Dreamcast VMU) */
void platform_save_init(const char *save_path);

/* SDL2 window, OpenGL context, event pump, input */
void platform_sdl_set_fullscreen(int fullscreen);
int platform_sdl_init(int headless);
void platform_sdl_shutdown(void);
void platform_sdl_pump(void);
int platform_should_quit(void);
int platform_is_background(void);
int platform_sdl_has_gl(void);
void platform_sdl_get_drawable_size(int *w, int *h);
void platform_sdl_swap(void);
int platform_refresh_rate(void);
int platform_fast_frames(void);
int srpc_dual_requested(void);
void platform_midpoint(void);
void platform_input_set_touch_mask(uint32_t mask);
int platform_input_has_gamepad(void);
int platform_input_get_pointer(int *ds_x, int *ds_y, int *just_pressed);

/* OpenGL renderer lifecycle & optional screenshot capture */
int platform_gl_init(void);
void platform_gl_shutdown(void);
int platform_gl_save_screenshot(const char *bmp_path);
void platform_gl_set_fill_screen(int fill);
void platform_gl_set_touch_visible(int visible);
void platform_gl_get_viewport(int *x, int *y, int *w, int *h);

/* SDL2 Audio lifecycle & offline WAV verification dump */
void platform_audio_set_headless(int headless);
int platform_audio_set_dump_wav(const char *path);
void platform_audio_pause(int paused);
void platform_audio_shutdown(void);

/* Frame pacing & smoke-test hook called by render_end_frame() */
void platform_set_max_frames(int max_frames);
void platform_set_screenshot_path(const char *path);
void platform_input_set_script(const char *spec);
void platform_on_frame_end(void);

/* Game entry point (dreamcast/game/src/main.c compiled with -Dmain=srdc_game_main) */
int srdc_game_main(int argc, char **argv);

#endif /* SRPC_PLATFORM_H */
