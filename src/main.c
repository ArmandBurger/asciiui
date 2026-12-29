#include "ascii_art.h"
#include "ascii_grid.h"
#include "fluid_render.h"
#include "fluid_sim.h"
#include "menu_ui.h"
#include "raylib.h"
#include "theme.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>

#ifdef PLATFORM_WEB
#include <emscripten/emscripten.h>
#endif

#define CONFIG_FILE_PATH "asciiui.cfg"

typedef struct {
    AppSettings settings;
    Font ui_font;
    bool custom_font_loaded;
    AsciiGrid grid;
    FluidSim sim;
    FluidHudState hud;
    MenuState menu;

    int last_logo_cols;
    int last_logo_rows;
    CharsetMode last_logo_charset;
    int last_sim_nx;
    int last_sim_ny;
    bool preset_loaded;

    double last_rend_ms;
    double last_logo_sdf_time;
    float glyph_aspect;
    float display_cell_scale;

    int last_win_w;
    int last_win_h;
    double last_resize_time;
    bool pending_aspect_sync;
    ThemeId last_synced_theme;
} AppState;

static int build_font_codepoints(int *out, int max_count, int *out_ttf_count)
{
    int count = 0;

    /* Printable 7-bit ASCII */
    for (int cp = 0x0020; cp <= 0x007E && count < max_count; cp++) {
        out[count++] = cp;
    }

    /* Degree, middle dot, almost-equal wave crest */
    if (count < max_count) out[count++] = 0x00B0;
    if (count < max_count) out[count++] = 0x00B7;
    if (count < max_count) out[count++] = 0x2248;

    /* Box Drawing (U+2500..U+257F) */
    for (int cp = 0x2500; cp <= 0x257F && count < max_count; cp++) {
        out[count++] = cp;
    }

    /* Block Elements (U+2580..U+259F) */
    for (int cp = 0x2580; cp <= 0x259F && count < max_count; cp++) {
        out[count++] = cp;
    }

    /* Arrows & geometric UI markers */
    static const int k_extra[] = {
        0x2190, 0x2191, 0x2192, 0x2193,
        0x25B2, 0x25BA, 0x25BC, 0x25C4, 0x25C6
    };
    const int extra_count = (int)(sizeof(k_extra) / sizeof(k_extra[0]));
    for (int i = 0; i < extra_count && count < max_count; i++) {
        out[count++] = k_extra[i];
    }

    if (out_ttf_count) *out_ttf_count = count;

    /* Braille 2x4 patterns (U+2800..U+28FF, procedurally baked in GPU atlas) */
    for (int cp = 0x2800; cp <= 0x28FF && count < max_count; cp++) {
        out[count++] = cp;
    }

    return count;
}

static Font load_ui_font(const int *codepoints, int cp_count, bool *out_custom)
{
    static const char *const k_candidates[] = {
        "assets/fonts/JetBrainsMono-Web.ttf",
        "assets/fonts/JetBrainsMono-Regular.ttf",
        "../assets/fonts/JetBrainsMono-Regular.ttf",
        "../../assets/fonts/JetBrainsMono-Regular.ttf"
    };

    for (size_t i = 0; i < sizeof(k_candidates) / sizeof(k_candidates[0]); i++) {
        if (FileExists(k_candidates[i])) {
            Font font = LoadFontEx(k_candidates[i], 48, codepoints, cp_count);
            if (font.texture.id != 0) {
                SetTextureFilter(font.texture, TEXTURE_FILTER_BILINEAR);
                if (out_custom) *out_custom = true;
                return font;
            }
        }
    }

    if (out_custom) *out_custom = false;
    return GetFontDefault();
}

static void sync_window_flags(const AppSettings *settings)
{
#ifdef PLATFORM_WEB
    (void)settings;
#else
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
#endif
}

static void update_logo_obstacle_sdf(FluidSim *sim, int cols, int rows, CharsetMode charset)
{
    uint8_t *mask = (uint8_t *)malloc((size_t)cols * (size_t)rows);
    if (!mask) return;
    ascii_art_fill_logo_mask(mask, cols, rows, charset);
    fluid_sim_set_logo_mask(sim, mask, cols, rows);
    free(mask);
}

#ifdef PLATFORM_WEB
static void web_sync_viewport(void)
{
    const int vw = EM_ASM_INT({ return Math.max(320, Math.floor(window.innerWidth)); });
    const int vh = EM_ASM_INT({ return Math.max(240, Math.floor(window.innerHeight)); });
    if (vw != GetScreenWidth() || vh != GetScreenHeight()) {
        SetWindowSize(vw, vh);
    }
}

static void web_sync_page_bg(Color bg)
{
    EM_ASM({
        var c = 'rgb(' + $0 + ',' + $1 + ',' + $2 + ')';
        document.documentElement.style.backgroundColor = c;
        document.body.style.backgroundColor = c;
    }, (int)bg.r, (int)bg.g, (int)bg.b);
}

static void web_toggle_fullscreen(void)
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
#endif

static float viewport_aspect(void)
{
    const int w = GetScreenWidth();
    const int h = GetScreenHeight();
    if (h <= 0) return 2.0f;
    return (float)w / (float)h;
}

static void app_frame(void *arg)
{
    AppState *app = (AppState *)arg;

#ifdef PLATFORM_WEB
    web_sync_viewport();
#endif

    const float raw_dt = GetFrameTime();
    const float dt = (raw_dt > 0.0f && raw_dt < 0.05f) ? raw_dt : (1.0f / 280.0f);
    const double time_sec = GetTime();

    const int win_w = GetScreenWidth();
    const int win_h = GetScreenHeight();
    if (win_w != app->last_win_w || win_h != app->last_win_h) {
        app->last_win_w = win_w;
        app->last_win_h = win_h;
        app->last_resize_time = time_sec;
        app->pending_aspect_sync = true;
    }

    const float target_scale = (float)app->settings.cell_scale;
    if (app->settings.animations) {
        const float ease = 1.0f - expf(-dt * 18.0f);
        app->display_cell_scale += (target_scale - app->display_cell_scale) * ease;
        if (fabsf(target_scale - app->display_cell_scale) < 0.02f) {
            app->display_cell_scale = target_scale;
        }
    } else {
        app->display_cell_scale = target_scale;
    }

    const float font_size = app->display_cell_scale;
    const float cell_w = fmaxf(6.0f, font_size * app->glyph_aspect);
    const float cell_h = font_size;

    ascii_grid_resize(&app->grid, win_w, win_h, cell_w, cell_h);

    /* Debounced dynamic MAC aspect-ratio adaptation after viewport resize settles */
    if (app->pending_aspect_sync && app->preset_loaded && (time_sec - app->last_resize_time) > 0.25) {
        app->pending_aspect_sync = false;
        int want_nx = 0, want_ny = 0;
        fluid_sim_compute_dims(app->settings.sim_quality, viewport_aspect(), &want_nx, &want_ny, NULL);
        if (want_nx != app->sim.nx || want_ny != app->sim.ny) {
            fluid_sim_reconfigure_aspect(&app->sim, app->settings.sim_quality,
                                         app->settings.sim_preset, viewport_aspect());
            fluid_sim_set_logo_enabled(&app->sim, app->settings.sim_logo_obstacle);
            update_logo_obstacle_sdf(&app->sim, app->grid.cols, app->grid.rows, app->settings.charset);
            fluid_sim_load_preset(&app->sim, app->settings.sim_preset);
            fluid_hud_reset_smoothing(&app->hud);
            app->last_sim_nx = app->sim.nx;
            app->last_sim_ny = app->sim.ny;
            app->last_logo_cols = app->grid.cols;
            app->last_logo_rows = app->grid.rows;
        }
    }

    /* Keep ASCIIUI logo obstacle SDF synchronized without stuttering mid-zoom */
    const bool scale_settled = (fabsf(target_scale - app->display_cell_scale) < 0.05f);
    const bool logo_needs_sync = (app->grid.cols != app->last_logo_cols ||
                                  app->grid.rows != app->last_logo_rows ||
                                  app->settings.charset != app->last_logo_charset ||
                                  app->sim.nx != app->last_sim_nx ||
                                  app->sim.ny != app->last_sim_ny);
    if (logo_needs_sync && (scale_settled || !app->preset_loaded || (time_sec - app->last_logo_sdf_time) > 0.08)) {
        update_logo_obstacle_sdf(&app->sim, app->grid.cols, app->grid.rows, app->settings.charset);
        app->last_logo_cols = app->grid.cols;
        app->last_logo_rows = app->grid.rows;
        app->last_logo_charset = app->settings.charset;
        app->last_sim_nx = app->sim.nx;
        app->last_sim_ny = app->sim.ny;
        app->last_logo_sdf_time = time_sec;
        if (!app->preset_loaded) {
            fluid_sim_load_preset(&app->sim, app->settings.sim_preset);
            app->preset_loaded = true;
        }
    }

    /* 1. Update Menu Overlay & Canvas/HUD Input */
    menu_ui_update(&app->menu, &app->settings, &app->grid, dt);
    fluid_hud_handle_input(&app->hud, &app->sim, &app->settings, &app->grid,
                           app->menu.screen != MENU_CLOSED, app->menu.hero_prompt_hovered, dt);

    /* 2. Apply live reconfigures, preset resets, window flags & config save */
    if (app->menu.request_sim_reconfigure) {
        fluid_sim_reconfigure_aspect(&app->sim, app->settings.sim_quality,
                                     app->settings.sim_preset, viewport_aspect());
        fluid_sim_set_logo_enabled(&app->sim, app->settings.sim_logo_obstacle);
        update_logo_obstacle_sdf(&app->sim, app->grid.cols, app->grid.rows, app->settings.charset);
        fluid_sim_load_preset(&app->sim, app->settings.sim_preset);
        fluid_hud_reset_smoothing(&app->hud);
        app->last_sim_nx = app->sim.nx;
        app->last_sim_ny = app->sim.ny;
        app->menu.request_sim_reconfigure = false;
        app->menu.request_sim_preset_reload = false;
    }
    if (app->menu.request_sim_clear_walls || app->hud.request_clear_walls) {
        fluid_sim_clear_user_walls(&app->sim);
        app->menu.request_sim_clear_walls = false;
        app->hud.request_clear_walls = false;
    }
    if (app->menu.request_sim_preset_reload || app->hud.request_preset_reload) {
        fluid_sim_load_preset(&app->sim, app->settings.sim_preset);
        fluid_hud_reset_smoothing(&app->hud);
        app->menu.request_sim_preset_reload = false;
        app->hud.request_preset_reload = false;
    }
#ifdef PLATFORM_WEB
    if (app->menu.request_web_fullscreen) {
        web_toggle_fullscreen();
        app->menu.request_web_fullscreen = false;
    }
    app->hud.request_vsync_toggle = false;
#else
    if (app->hud.request_vsync_toggle) {
        if (app->hud.vsync_enabled) {
            SetWindowState(FLAG_VSYNC_HINT);
        } else {
            ClearWindowState(FLAG_VSYNC_HINT);
        }
        app->hud.request_vsync_toggle = false;
    }
#endif
    if (app->menu.settings_dirty || app->hud.settings_changed) {
        sync_window_flags(&app->settings);
        fluid_sim_set_logo_enabled(&app->sim, app->settings.sim_logo_obstacle);
        settings_save(&app->settings, CONFIG_FILE_PATH);
        app->menu.settings_dirty = false;
        app->hud.settings_changed = false;
    }

    /* 3. Step MAC-APIC Fluid Physics (always 1 crisp step; never double-step spiral) */
    if (!app->settings.sim_paused) {
        const float sim_dt = fminf(dt, 1.0f / 100.0f);
        fluid_sim_step(&app->sim, &app->settings, sim_dt);
    }

    const double rend_t0 = GetTime();
    const ThemePalette *palette = theme_get_palette(app->settings.theme);
    const GlyphSet *glyphs = theme_get_glyphs(app->settings.charset);

#ifdef PLATFORM_WEB
    if (app->settings.theme != app->last_synced_theme) {
        web_sync_page_bg(palette->scrim_bg);
        app->last_synced_theme = app->settings.theme;
    }
#endif

    /* 4. Prepare clear color & grid backdrop */
#ifdef PLATFORM_WEB
    /* Web always renders an opaque theme canvas (no desktop transparency needed) */
    Color clear_color = palette->scrim_bg;
    Color grid_bg = BLANK;
    float dot_opacity = (app->settings.backdrop_mode == BACKDROP_SOLID) ? 1.0f : 0.0f;
    if (app->settings.backdrop_mode == BACKDROP_DIMMED_SCRIM && app->menu.open_progress > 0.01f) {
        const float eased = ascii_ease_out_cubic(app->menu.open_progress);
        grid_bg = palette->shadow;
        grid_bg.a = (unsigned char)(110.0f * eased);
        dot_opacity = eased;
    }
#else
    Color clear_color = BLANK;
    Color grid_bg = BLANK;
    float dot_opacity = 0.0f;

    if (app->settings.backdrop_mode == BACKDROP_SOLID) {
        clear_color = palette->scrim_bg;
        dot_opacity = 1.0f;
    } else if (app->settings.backdrop_mode == BACKDROP_DIMMED_SCRIM && app->menu.open_progress > 0.01f) {
        const float eased = ascii_ease_out_cubic(app->menu.open_progress);
        grid_bg = palette->scrim_bg;
        grid_bg.a = (unsigned char)(170.0f * eased);
        dot_opacity = eased;
    }
#endif

    ascii_grid_clear(&app->grid, grid_bg);

    if (dot_opacity > 0.01f) {
        ascii_art_draw_backdrop_dots(&app->grid, &app->settings, palette, dot_opacity);
    }

    /* 5. Render ASCII Water & User Walls into the 2D Cell Buffer */
    fluid_render_to_grid(&app->hud, &app->grid, &app->sim, &app->settings, palette, glyphs, dt);

    /* 6. Draw Raised ASCIIUI Hero Wordmark, Emblem & Clickable Menu Tag */
    const float hero_dim = ascii_ease_out_cubic(app->menu.open_progress);
    app->menu.last_hero_prompt = ascii_art_draw_hero(&app->grid, &app->settings, palette, glyphs,
                                                     time_sec, app->menu.hero_prompt_hovered, hero_dim);

    /* 7. Draw Bottom Kernel Blueprint Toolbar & Telemetry Strip */
    if (app->menu.screen == MENU_CLOSED) {
        fluid_hud_draw(&app->hud, &app->grid, &app->sim, &app->settings, palette, glyphs,
                       GetFPS(), app->last_rend_ms);
    }

    /* 8. Draw Floating ASCII Menu Overlay on Top */
    menu_ui_draw(&app->menu, &app->grid, &app->settings, palette, glyphs, time_sec);

    /* 9. Single-Draw-Call GPU Render Pass */
    BeginDrawing();
    ClearBackground(clear_color);
    ascii_grid_render(&app->grid, app->ui_font, font_size,
                      shadow_depth_pixels(app->settings.shadow_depth), palette->shadow);
    app->last_rend_ms = (GetTime() - rend_t0) * 1000.0;
    EndDrawing();
}

int main(void)
{
    static AppState app;

    settings_set_defaults(&app.settings);
    settings_load(&app.settings, CONFIG_FILE_PATH);

#ifdef PLATFORM_WEB
    const int init_w = EM_ASM_INT({ return Math.max(320, Math.floor(window.innerWidth)); });
    const int init_h = EM_ASM_INT({ return Math.max(240, Math.floor(window.innerHeight)); });
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_HIGHDPI | FLAG_VSYNC_HINT);
    InitWindow(init_w, init_h, "asciiui");
#else
    unsigned int init_flags = FLAG_WINDOW_RESIZABLE |
                              FLAG_WINDOW_MAXIMIZED |
                              FLAG_WINDOW_TRANSPARENT |
                              FLAG_VSYNC_HINT;
    if (!app.settings.decorated) init_flags |= FLAG_WINDOW_UNDECORATED;
    if (app.settings.always_on_top) init_flags |= FLAG_WINDOW_TOPMOST;

    SetConfigFlags(init_flags);
    InitWindow(1280, 720, "asciiui");
    MaximizeWindow();
#endif

    SetExitKey(KEY_NULL); /* Esc opens/closes the ASCII menu instead of instant exit */

    int codepoints[640];
    int ttf_cp_count = 0;
    const int cp_count = build_font_codepoints(codepoints,
                                               (int)(sizeof(codepoints) / sizeof(codepoints[0])),
                                               &ttf_cp_count);

    app.ui_font = load_ui_font(codepoints, ttf_cp_count, &app.custom_font_loaded);

    ascii_grid_init(&app.grid);
    ascii_grid_init_gpu(&app.grid, app.ui_font, codepoints, cp_count);

    fluid_sim_init_aspect(&app.sim, app.settings.sim_quality, viewport_aspect());
    fluid_sim_set_logo_enabled(&app.sim, app.settings.sim_logo_obstacle);

    fluid_hud_init(&app.hud);
    menu_ui_init(&app.menu);

    app.last_logo_cols = -1;
    app.last_logo_rows = -1;
    app.last_logo_charset = app.settings.charset;
    app.last_sim_nx = -1;
    app.last_sim_ny = -1;
    app.preset_loaded = false;
    app.last_rend_ms = 0.0;
    app.last_logo_sdf_time = -10.0;
    app.last_win_w = GetScreenWidth();
    app.last_win_h = GetScreenHeight();
    app.last_resize_time = 0.0;
    app.pending_aspect_sync = false;
    app.last_synced_theme = THEME_COUNT;

    const float ref_w = MeasureTextEx(app.ui_font, "M", 48.0f, 0.0f).x;
    app.glyph_aspect = (ref_w > 4.0f) ? (ref_w / 48.0f) : 0.6f;
    app.display_cell_scale = (float)app.settings.cell_scale;

#ifdef PLATFORM_WEB
    web_sync_page_bg(theme_get_palette(app.settings.theme)->scrim_bg);
    app.last_synced_theme = app.settings.theme;
    EM_ASM({
        if (window['__asciiuiReady']) window['__asciiuiReady']();
    });
    emscripten_set_main_loop_arg(app_frame, &app, 0, 1);
#else
    while (!WindowShouldClose() && !app.menu.should_exit) {
        app_frame(&app);
    }

    fluid_hud_free(&app.hud);
    fluid_sim_free(&app.sim);
    ascii_grid_free(&app.grid);
    if (app.custom_font_loaded) {
        UnloadFont(app.ui_font);
    }
    CloseWindow();
#endif

    return 0;
}
