#include "platform.h"
#include "util.h"

#include <stdio.h>

bool platform_init_window(const AppSettings *settings, const char *title)
{
    unsigned int flags = FLAG_WINDOW_RESIZABLE |
                         FLAG_WINDOW_MAXIMIZED |
                         FLAG_WINDOW_TRANSPARENT |
                         FLAG_VSYNC_HINT;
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

void platform_set_vsync(bool enabled)
{
    if (enabled) {
        SetWindowState(FLAG_VSYNC_HINT);
    } else {
        ClearWindowState(FLAG_VSYNC_HINT);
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

SimQuality platform_recommended_quality(void)
{
    return SIM_QUALITY_MED;
}
