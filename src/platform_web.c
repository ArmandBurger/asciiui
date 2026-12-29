#include "platform.h"
#include "util.h"

#include <emscripten/emscripten.h>

bool platform_init_window(const AppSettings *settings, const char *title)
{
    (void)settings;
    const int init_w = EM_ASM_INT({ return Math.max(320, Math.floor(window.innerWidth)); });
    const int init_h = EM_ASM_INT({ return Math.max(240, Math.floor(window.innerHeight)); });
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_HIGHDPI | FLAG_VSYNC_HINT);
    InitWindow(init_w, init_h, title);
    if (!IsWindowReady()) {
        platform_notify_render_error();
        return false;
    }
    SetExitKey(KEY_NULL);
    return true;
}

void platform_sync_window_flags(const AppSettings *settings)
{
    (void)settings;
}

void platform_set_vsync(bool enabled)
{
    (void)enabled;
}

void platform_sync_viewport(void)
{
    const int vw = EM_ASM_INT({ return Math.max(320, Math.floor(window.innerWidth)); });
    const int vh = EM_ASM_INT({ return Math.max(240, Math.floor(window.innerHeight)); });
    if (vw != GetScreenWidth() || vh != GetScreenHeight()) {
        SetWindowSize(vw, vh);
    }
}

void platform_sync_page_bg(Color bg)
{
    EM_ASM({
        var c = 'rgb(' + $0 + ',' + $1 + ',' + $2 + ')';
        document.documentElement.style.backgroundColor = c;
        document.body.style.backgroundColor = c;
    }, (int)bg.r, (int)bg.g, (int)bg.b);
}

void platform_toggle_fullscreen(void)
{
    EM_ASM({
        try {
            if (!document.fullscreenElement) {
                document.documentElement.requestFullscreen();
            } else {
                document.exitFullscreen();
            }
        } catch (e) {}
    });
}

void platform_notify_ready(void)
{
    EM_ASM({
        if (window['__asciiuiReady']) window['__asciiuiReady']();
    });
}

void platform_notify_render_error(void)
{
    EM_ASM({
        if (window['__asciiuiRenderError']) window['__asciiuiRenderError']();
    });
}

void platform_compute_backdrop(BackdropMode mode, float menu_progress,
                               Color scrim_bg, Color shadow_color,
                               Color *out_clear, Color *out_grid_bg,
                               float *out_dot_opacity)
{
    /* Web always renders an opaque theme canvas */
    Color clear_color = scrim_bg;
    Color grid_bg = BLANK;
    float dot_opacity = (mode == BACKDROP_SOLID) ? 1.0f : 0.0f;

    if (mode == BACKDROP_DIMMED_SCRIM && menu_progress > 0.01f) {
        const float eased = util_ease_out_cubic(menu_progress);
        grid_bg = shadow_color;
        grid_bg.a = (unsigned char)(110.0f * eased);
        dot_opacity = eased;
    }

    if (out_clear) *out_clear = clear_color;
    if (out_grid_bg) *out_grid_bg = grid_bg;
    if (out_dot_opacity) *out_dot_opacity = dot_opacity;
}

bool platform_storage_load(const char *key, char *out_buf, size_t buf_cap)
{
    (void)key;
    if (!out_buf || buf_cap < 2) return false;
    const int found = EM_ASM_INT({
        try {
            var s = window.localStorage.getItem('asciiui_cfg');
            if (!s) return 0;
            Module['stringToUTF8'](s, $0, $1);
            return 1;
        } catch (e) {
            return 0;
        }
    }, out_buf, (int)buf_cap);
    return found != 0;
}

bool platform_storage_save(const char *key, const char *text)
{
    (void)key;
    if (!text) return false;
    EM_ASM({
        try {
            window.localStorage.setItem('asciiui_cfg', Module['UTF8ToString']($0));
        } catch (e) {}
    }, text);
    return true;
}

const char *platform_storage_label(void)
{
    return "localStore ";
}

void platform_run_loop(PlatformFrameFn frame_fn, PlatformShouldExitFn should_exit_fn, void *ctx)
{
    (void)should_exit_fn;
    emscripten_set_main_loop_arg(frame_fn, ctx, 0, 1);
}

bool platform_is_web(void)
{
    return true;
}
