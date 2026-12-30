#include "platform.h"
#include "util.h"

#include <emscripten/emscripten.h>
#include <emscripten/html5_webgl.h>

static int g_web_resize_pending = 0;
static int g_web_vw = 1280;
static int g_web_vh = 720;

EMSCRIPTEN_KEEPALIVE void asciiui_on_web_resize(int w, int h)
{
    g_web_vw = (w > 320) ? w : 320;
    g_web_vh = (h > 240) ? h : 240;
    g_web_resize_pending = 1;
}

bool platform_init_window(const AppSettings *settings, const char *title)
{
    (void)settings;
    const int init_w = EM_ASM_INT({ return Math.max(320, Math.floor(window.innerWidth)); });
    const int init_h = EM_ASM_INT({ return Math.max(240, Math.floor(window.innerHeight)); });
    g_web_vw = init_w;
    g_web_vh = init_h;
    g_web_resize_pending = 0;

    EM_ASM({
        if (!window['__asciiuiResizeHooked']) {
            window['__asciiuiResizeHooked'] = true;
            window.addEventListener('resize', function() {
                if (Module['_asciiui_on_web_resize']) {
                    Module['_asciiui_on_web_resize'](
                        Math.max(320, Math.floor(window.innerWidth)),
                        Math.max(240, Math.floor(window.innerHeight)));
                }
            }, { passive: true });
        }
    });

    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_HIGHDPI | FLAG_VSYNC_HINT);
    InitWindow(init_w, init_h, title);
    if (!IsWindowReady()) {
        platform_notify_render_error();
        return false;
    }
    SetExitKey(KEY_NULL);

    /* Enable WebGL2 float/half-float FBO extensions for GPU ping-pong fluid solver */
    EMSCRIPTEN_WEBGL_CONTEXT_HANDLE gl_ctx = emscripten_webgl_get_current_context();
    if (gl_ctx > 0) {
        emscripten_webgl_enable_extension(gl_ctx, "EXT_color_buffer_float");
        emscripten_webgl_enable_extension(gl_ctx, "EXT_color_buffer_half_float");
        emscripten_webgl_enable_extension(gl_ctx, "OES_texture_float_linear");
    }
    return true;
}

void platform_sync_window_flags(const AppSettings *settings)
{
    (void)settings;
}

int platform_get_monitor_hz(void)
{
    return 60;
}

void platform_set_frame_pace(FramePaceMode mode, bool focused)
{
    (void)mode;
    (void)focused;
}

void platform_sync_viewport(void)
{
    if (!g_web_resize_pending) return;
    g_web_resize_pending = 0;
    if (g_web_vw != GetScreenWidth() || g_web_vh != GetScreenHeight()) {
        SetWindowSize(g_web_vw, g_web_vh);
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

SimQuality platform_recommended_quality(void)
{
    const int is_mobile_or_low = EM_ASM_INT({
        try {
            var coarse = window.matchMedia && window.matchMedia('(pointer: coarse)').matches;
            var narrow = Math.min(window.innerWidth || 0, window.innerHeight || 0) < 768;
            var lowCores = (navigator.hardwareConcurrency && navigator.hardwareConcurrency <= 4);
            return (coarse || narrow || lowCores) ? 1 : 0;
        } catch (e) {
            return 0;
        }
    });
    return is_mobile_or_low ? SIM_QUALITY_LOW : SIM_QUALITY_MED;
}
