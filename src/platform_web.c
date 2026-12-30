#include "platform.h"
#include "util.h"

#include <emscripten/emscripten.h>
#include <emscripten/html5_webgl.h>
#include <math.h>

static int g_web_resize_pending = 0;
static int g_web_vw = 1280;
static int g_web_vh = 720;
static int g_web_is_touch = 0;
static int g_safe_top = 0;
static int g_safe_bottom = 0;
static int g_safe_left = 0;
static int g_safe_right = 0;
static int g_tilt_state = TILT_SENSOR_OFF;
static float g_tilt_gx = 0.0f;
static float g_tilt_gy = 1.0f;

EMSCRIPTEN_KEEPALIVE void asciiui_on_web_resize(int w, int h)
{
    g_web_vw = (w > 240) ? w : 240;
    g_web_vh = (h > 240) ? h : 240;
    g_web_resize_pending = 1;
}

EMSCRIPTEN_KEEPALIVE void asciiui_on_touch_detected(void)
{
    g_web_is_touch = 1;
}

EMSCRIPTEN_KEEPALIVE void asciiui_on_safe_insets(int top, int bottom, int left, int right)
{
    g_safe_top = (top > 0 && top < 120) ? top : 0;
    g_safe_bottom = (bottom > 0 && bottom < 120) ? bottom : 0;
    g_safe_left = (left > 0 && left < 120) ? left : 0;
    g_safe_right = (right > 0 && right < 120) ? right : 0;
}

EMSCRIPTEN_KEEPALIVE void asciiui_on_tilt_update(float gx, float gy, int state)
{
    g_tilt_state = state;
    if (state == TILT_SENSOR_ACTIVE) {
        const float len = hypotf(gx, gy);
        if (len > 0.08f) {
            const float inv = (len > 1.0f) ? (1.0f / len) : 1.0f;
            const float tx = gx * inv;
            const float ty = gy * inv;
            g_tilt_gx = g_tilt_gx * 0.72f + tx * 0.28f;
            g_tilt_gy = g_tilt_gy * 0.72f + ty * 0.28f;
        }
    }
}

bool platform_init_window(const AppSettings *settings, const char *title)
{
    (void)settings;
    const int init_w = EM_ASM_INT({
        var vv = window.visualViewport;
        return Math.max(240, Math.floor(vv ? vv.width : window.innerWidth));
    });
    const int init_h = EM_ASM_INT({
        var vv = window.visualViewport;
        return Math.max(240, Math.floor(vv ? vv.height : window.innerHeight));
    });
    g_web_vw = init_w;
    g_web_vh = init_h;
    g_web_resize_pending = 0;

    g_web_is_touch = EM_ASM_INT({
        try {
            if (window['__asciiuiTouchSeen']) return 1;
            var coarse = window.matchMedia && window.matchMedia('(pointer: coarse)').matches;
            var tp = (navigator.maxTouchPoints && navigator.maxTouchPoints > 0);
            return (coarse || tp || ('ontouchstart' in window)) ? 1 : 0;
        } catch (e) { return 0; }
    });

    EM_ASM({
        function reportInsets() {
            try {
                var cs = getComputedStyle(document.documentElement);
                var t = Math.round(parseFloat(cs.getPropertyValue('--sat')) || 0);
                var b = Math.round(parseFloat(cs.getPropertyValue('--sab')) || 0);
                var l = Math.round(parseFloat(cs.getPropertyValue('--sal')) || 0);
                var r = Math.round(parseFloat(cs.getPropertyValue('--sar')) || 0);
                if (Module['_asciiui_on_safe_insets']) {
                    Module['_asciiui_on_safe_insets'](t, b, l, r);
                }
            } catch (e) {}
        }
        function reportSize() {
            var vv = window.visualViewport;
            var w = Math.max(240, Math.floor(vv ? vv.width : window.innerWidth));
            var h = Math.max(240, Math.floor(vv ? vv.height : window.innerHeight));
            if (Module['_asciiui_on_web_resize']) {
                Module['_asciiui_on_web_resize'](w, h);
            }
            reportInsets();
        }
        reportInsets();
        if (!window['__asciiuiResizeHooked']) {
            window['__asciiuiResizeHooked'] = true;
            window.addEventListener('resize', reportSize, { passive: true });
            window.addEventListener('orientationchange', function() {
                setTimeout(reportSize, 60);
                setTimeout(reportSize, 240);
            }, { passive: true });
            if (window.visualViewport) {
                window.visualViewport.addEventListener('resize', reportSize, { passive: true });
            }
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

bool platform_is_touch(void)
{
    return g_web_is_touch != 0;
}

void platform_get_safe_insets(int *top, int *bottom, int *left, int *right)
{
    if (top) *top = g_safe_top;
    if (bottom) *bottom = g_safe_bottom;
    if (left) *left = g_safe_left;
    if (right) *right = g_safe_right;
}

void platform_request_tilt_gravity(void)
{
    EM_ASM({
        if (!window.DeviceOrientationEvent) {
            if (Module['_asciiui_on_tilt_update']) Module['_asciiui_on_tilt_update'](0, 1, 2);
            return;
        }
        function attachOrientation() {
            if (window['__asciiuiTiltHooked']) {
                if (Module['_asciiui_on_tilt_update']) {
                    Module['_asciiui_on_tilt_update'](0, 1, window['__asciiuiTiltGotEvent'] ? 1 : 2);
                }
                return;
            }
            window['__asciiuiTiltHooked'] = true;
            window['__asciiuiTiltGotEvent'] = false;
            window.addEventListener('deviceorientation', function(e) {
                if (e.beta === null || e.gamma === null) return;
                window['__asciiuiTiltGotEvent'] = true;
                var rad = Math.PI / 180.0;
                var sx = Math.sin((e.gamma || 0) * rad);
                var sy = Math.sin((e.beta || 0) * rad);
                var ang = (window.screen && window.screen.orientation && typeof window.screen.orientation.angle === 'number')
                    ? window.screen.orientation.angle : (typeof window.orientation === 'number' ? window.orientation : 0);
                var gx = sx, gy = sy;
                if (ang === 90)       { gx = sy;  gy = -sx; }
                else if (ang === -90 || ang === 270) { gx = -sy; gy = sx; }
                else if (ang === 180) { gx = -sx; gy = -sy; }
                if (Module['_asciiui_on_tilt_update']) {
                    Module['_asciiui_on_tilt_update'](gx * 1.4, gy * 1.4, 1);
                }
            }, { passive: true });
            /* If desktop browser fires no orientation event within 1.5s, mark unavailable */
            setTimeout(function() {
                if (!window['__asciiuiTiltGotEvent'] && Module['_asciiui_on_tilt_update']) {
                    Module['_asciiui_on_tilt_update'](0, 1, 2);
                }
            }, 1500);
        }
        if (typeof DeviceOrientationEvent.requestPermission === 'function') {
            DeviceOrientationEvent.requestPermission().then(function(res) {
                if (res === 'granted') {
                    attachOrientation();
                } else if (Module['_asciiui_on_tilt_update']) {
                    Module['_asciiui_on_tilt_update'](0, 1, 3);
                }
            }).catch(function() {
                if (Module['_asciiui_on_tilt_update']) Module['_asciiui_on_tilt_update'](0, 1, 3);
            });
        } else {
            attachOrientation();
        }
    });
}

TiltSensorState platform_get_tilt_gravity(float *out_gx, float *out_gy)
{
    if (out_gx) *out_gx = g_tilt_gx;
    if (out_gy) *out_gy = g_tilt_gy;
    return (TiltSensorState)g_tilt_state;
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
