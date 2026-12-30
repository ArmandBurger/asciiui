#ifndef ASCIIUI_PLATFORM_H
#define ASCIIUI_PLATFORM_H

#include "config.h"
#include "raylib.h"

#include <stdbool.h>
#include <stddef.h>

typedef void (*PlatformFrameFn)(void *ctx);
typedef bool (*PlatformShouldExitFn)(void *ctx);

typedef enum {
    FRAME_PACE_MATCH_HZ = 0, /* Software-paced to active monitor Hz (avoids X11 60Hz VSync trap & DRI3 spam) */
    FRAME_PACE_UNCAP    = 1, /* Uncapped maximum FPS */
    FRAME_PACE_VSYNC    = 2, /* Hardware swap-interval VSync */
    FRAME_PACE_COUNT    = 3
} FramePaceMode;

typedef enum {
    TILT_SENSOR_OFF         = 0,
    TILT_SENSOR_ACTIVE      = 1,
    TILT_SENSOR_UNAVAILABLE = 2,
    TILT_SENSOR_DENIED      = 3
} TiltSensorState;

/* Window lifecycle & platform capabilities */
bool platform_init_window(const AppSettings *settings, const char *title);
void platform_sync_window_flags(const AppSettings *settings);
void platform_set_frame_pace(FramePaceMode mode, bool focused);
int platform_get_monitor_hz(void);
void platform_sync_viewport(void);
void platform_sync_page_bg(Color bg);
void platform_toggle_fullscreen(void);
void platform_notify_ready(void);
void platform_notify_render_error(void);

/* Mobile touch, safe-area insets & device tilt gravity */
bool platform_is_touch(void);
void platform_get_safe_insets(int *top, int *bottom, int *left, int *right);
void platform_request_tilt_gravity(void);
TiltSensorState platform_get_tilt_gravity(float *out_gx, float *out_gy);

/* Platform-aware backdrop computation */
void platform_compute_backdrop(BackdropMode mode, float menu_progress,
                               Color scrim_bg, Color shadow_color,
                               Color *out_clear, Color *out_grid_bg,
                               float *out_dot_opacity);

/* Key-value text persistence (file on desktop, localStorage on web) */
bool platform_storage_load(const char *key, char *out_buf, size_t buf_cap);
bool platform_storage_save(const char *key, const char *text);
const char *platform_storage_label(void);

/* Platform main loop (blocking while-loop on desktop, emscripten loop on web) */
void platform_run_loop(PlatformFrameFn frame_fn, PlatformShouldExitFn should_exit_fn, void *ctx);

/* Platform capability queries (keeps #ifdef PLATFORM_WEB out of UI modules) */
bool platform_is_web(void);
SimQuality platform_recommended_quality(void);

#endif /* ASCIIUI_PLATFORM_H */
