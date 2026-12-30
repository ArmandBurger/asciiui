#include "platform.h"
#include "util.h"

#include <stdio.h>

bool platform_init_window(const AppSettings *settings, const char *title)
{
    unsigned int flags = FLAG_WINDOW_RESIZABLE |
                         FLAG_WINDOW_MAXIMIZED |
                         FLAG_WINDOW_TRANSPARENT;
    if (!settings->decorated) flags |= FLAG_WINDOW_UNDECORATED;
    if (settings->always_on_top) flags |= FLAG_WINDOW_TOPMOST;

    SetConfigFlags(flags);
    InitWindow(1280, 720, title);
    if (!IsWindowReady()) {
        platform_notify_render_error();
        return false;
    }
    MaximizeWindow();
    SetExitKey(KEY_NULL);
    platform_set_frame_pace(FRAME_PACE_MATCH_HZ, true);
    return true;
}

void platform_sync_window_flags(const AppSettings *settings)
{
    const bool want_undecorated = !settings->decorated;
    if (want_undecorated && !IsWindowState(FLAG_WINDOW_UNDECORATED)) {
        SetWindowState(FLAG_WINDOW_UNDECORATED);
    } else if (!want_undecorated && IsWindowState(FLAG_WINDOW_UNDECORATED)) {
        ClearWindowState(FLAG_WINDOW_UNDECORATED);
    }

    if (settings->always_on_top && !IsWindowState(FLAG_WINDOW_TOPMOST)) {
        SetWindowState(FLAG_WINDOW_TOPMOST);
    } else if (!settings->always_on_top && IsWindowState(FLAG_WINDOW_TOPMOST)) {
        ClearWindowState(FLAG_WINDOW_TOPMOST);
    }
}

static int g_cached_monitor_hz = 0;
static double g_last_hz_query_time = -10.0;

static int query_monitor_hz_uncached(void)
{
    int hz = GetMonitorRefreshRate(GetCurrentMonitor());
    if (hz < 30 || hz > 1000) {
        hz = GetMonitorRefreshRate(0);
    }
    if (hz < 30 || hz > 1000) {
        hz = 240;
    }
    g_cached_monitor_hz = hz;
    g_last_hz_query_time = GetTime();
    return hz;
}

int platform_get_monitor_hz(void)
{
    /* Avoid per-frame synchronous XRRGetScreenResourcesCurrent X11 round-trips
     * (which cost 5-15ms/frame on multi-monitor X11 desktops): cache for 1.0s. */
    const double now = GetTime();
    if (g_cached_monitor_hz <= 0 || (now - g_last_hz_query_time) >= 1.0) {
        return query_monitor_hz_uncached();
    }
    return g_cached_monitor_hz;
}

static void force_disable_vsync(void)
{
    /* Raylib's ClearWindowState(FLAG_VSYNC_HINT) is a no-op if the bit isn't set,
     * even when a driver/compositor reset swap interval after window maximize/focus. */
    if (!IsWindowState(FLAG_VSYNC_HINT)) {
        SetWindowState(FLAG_VSYNC_HINT);
    }
    ClearWindowState(FLAG_VSYNC_HINT);
}

void platform_set_frame_pace(FramePaceMode mode, bool focused)
{
    if (!focused && mode != FRAME_PACE_UNCAP) {
        /* Yield compositor & GPU queues cleanly when user switches to another game/app */
        force_disable_vsync();
        SetTargetFPS(30);
        return;
    }

    if (mode == FRAME_PACE_VSYNC) {
        SetTargetFPS(0);
        SetWindowState(FLAG_VSYNC_HINT);
    } else if (mode == FRAME_PACE_UNCAP) {
        force_disable_vsync();
        SetTargetFPS(0);
    } else {
        /* Software-paced to active monitor Hz: avoids both X11 60Hz compositor VSync
         * clamping on mixed-refresh monitors and DRI3 swapchain flooding at 3000 FPS. */
        force_disable_vsync();
        SetTargetFPS(query_monitor_hz_uncached());
    }
}

void platform_sync_viewport(void)
{
    /* Native window resizing is driven directly by the OS window manager */
}

void platform_sync_page_bg(Color bg)
{
    (void)bg;
}

void platform_toggle_fullscreen(void)
{
    ToggleFullscreen();
}

void platform_notify_ready(void)
{
    /* No browser loader to dismiss on desktop */
}

void platform_notify_render_error(void)
{
    static const char k_notice[] =
        "\n"
        "╔══════════════════════════════════════════════════════════════╗\n"
        "║  ASCIIUI // GPU RENDERER FAILED TO INITIALIZE                ║\n"
        "╠══════════════════════════════════════════════════════════════╣\n"
        "║ * STATUS : ERR_RENDER_FAULT                                  ║\n"
        "║                                                              ║\n"
        "║ * This program is fine. GPU / WebGL2 is unavailable on your  ║\n"
        "║   system.                                                    ║\n"
        "║                                                              ║\n"
        "║ * Probable causes:                                           ║\n"
        "║   ├── Hardware acceleration is disabled in your browser      ║\n"
        "║   ├── WebGL2 / OpenGL 3.3 is blocked by an extension or OS   ║\n"
        "║   ├── Missing, outdated, or broken GPU drivers               ║\n"
        "║   └── You are trying to run this on a potato                 ║\n"
        "║                                                              ║\n"
        "║ * Enable GPU acceleration or update your drivers and retry.  ║\n"
        "╠══════════════════════════════════════════════════════════════╣\n"
        "║  [ RETRY ]                                 ERR_RENDER_FAULT  ║\n"
        "╚══════════════════════════════════════════════════════════════╝\n";
    fputs(k_notice, stderr);
}

void platform_compute_backdrop(BackdropMode mode, float menu_progress,
                               Color scrim_bg, Color shadow_color,
                               Color *out_clear, Color *out_grid_bg,
                               float *out_dot_opacity)
{
    (void)shadow_color;
    Color clear_color = BLANK;
    Color grid_bg = BLANK;
    float dot_opacity = 0.0f;

    if (mode == BACKDROP_SOLID) {
        clear_color = scrim_bg;
        dot_opacity = 1.0f;
    } else if (mode == BACKDROP_DIMMED_SCRIM && menu_progress > 0.01f) {
        const float eased = util_ease_out_cubic(menu_progress);
        grid_bg = scrim_bg;
        grid_bg.a = (unsigned char)(170.0f * eased);
        dot_opacity = eased;
    }

    if (out_clear) *out_clear = clear_color;
    if (out_grid_bg) *out_grid_bg = grid_bg;
    if (out_dot_opacity) *out_dot_opacity = dot_opacity;
}

bool platform_storage_load(const char *key, char *out_buf, size_t buf_cap)
{
    if (!key || !out_buf || buf_cap < 2) return false;
    FILE *fp = fopen(key, "r");
    if (!fp) return false;

    const size_t n = fread(out_buf, 1, buf_cap - 1, fp);
    out_buf[n] = '\0';
    fclose(fp);
    return true;
}

bool platform_storage_save(const char *key, const char *text)
{
    if (!key || !text) return false;
    FILE *fp = fopen(key, "w");
    if (!fp) return false;
    fputs(text, fp);
    fclose(fp);
    return true;
}

const char *platform_storage_label(void)
{
    return "asciiui.cfg";
}

void platform_run_loop(PlatformFrameFn frame_fn, PlatformShouldExitFn should_exit_fn, void *ctx)
{
    while (!WindowShouldClose() && (!should_exit_fn || !should_exit_fn(ctx))) {
        frame_fn(ctx);
    }
}

bool platform_is_web(void)
{
    return false;
}

bool platform_is_touch(void)
{
    return false;
}

void platform_get_safe_insets(int *top, int *bottom, int *left, int *right)
{
    if (top) *top = 0;
    if (bottom) *bottom = 0;
    if (left) *left = 0;
    if (right) *right = 0;
}

void platform_request_tilt_gravity(void)
{
    /* Desktop platforms do not expose mobile orientation sensors */
}

TiltSensorState platform_get_tilt_gravity(float *out_gx, float *out_gy)
{
    if (out_gx) *out_gx = 0.0f;
    if (out_gy) *out_gy = 1.0f;
    return TILT_SENSOR_UNAVAILABLE;
}

SimQuality platform_recommended_quality(void)
{
    return SIM_QUALITY_MED;
}
