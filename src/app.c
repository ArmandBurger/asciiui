#include "app.h"
#include "ascii_art.h"
#include "platform.h"
#include "theme.h"
#include "util.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define CONFIG_STORAGE_KEY "asciiui.cfg"
#define UI_BASE_CELL_SCALE 22.0f /* Exact 2:1 downscale of the 44px glyph atlas */
#define UI_MIN_CELL_SCALE  12.0f

static float compute_ui_cell_scale(int win_w, int win_h, float glyph_aspect)
{
    /* Keep UI elements at a static 22px cell size independent of settings.cell_scale;
     * only shrink smoothly if the viewport itself is too small for the 68x22 submenu. */
    const float fit_w = (float)win_w / (72.0f * fmaxf(glyph_aspect, 0.4f));
    const float fit_h = (float)win_h / 24.0f;
    const float s = fminf(UI_BASE_CELL_SCALE, fminf(fit_w, fit_h));
    return fmaxf(UI_MIN_CELL_SCALE, floorf(s));
}

static float current_viewport_aspect(void)
{
    const int w = GetScreenWidth();
    const int h = GetScreenHeight();
    if (h <= 0) return 2.0f;
    return (float)w / (float)h;
}

static void save_settings(const AppSettings *settings)
{
    char buf[1024];
    if (settings_format_text(settings, buf, sizeof(buf)) > 0) {
        platform_storage_save(CONFIG_STORAGE_KEY, buf);
    }
}

static void load_settings(AppSettings *settings)
{
    char buf[1024];
    if (platform_storage_load(CONFIG_STORAGE_KEY, buf, sizeof(buf))) {
        settings_parse_text(settings, buf);
    }
}

static void sync_logo_obstacle_sdf(App *app)
{
    const int cols = app->ui_grid.cols;
    const int rows = app->ui_grid.rows;
    uint8_t *mask = (uint8_t *)malloc((size_t)cols * (size_t)rows);
    if (!mask) return;

    ascii_art_fill_logo_mask(mask, cols, rows, app->settings.charset);
    fluid_sim_set_logo_mask(&app->sim, mask, cols, rows);
    free(mask);

    app->last_logo_cols = cols;
    app->last_logo_rows = rows;
    app->last_logo_charset = app->settings.charset;
    app->last_sim_nx = app->sim.nx;
    app->last_sim_ny = app->sim.ny;
}

static void reconfigure_sim(App *app)
{
    fluid_sim_reconfigure_aspect(&app->sim, app->settings.sim_quality,
                                 app->settings.sim_preset, current_viewport_aspect());
    fluid_sim_set_logo_enabled(&app->sim, app->settings.sim_logo_obstacle);
    sync_logo_obstacle_sdf(app);
    fluid_sim_load_preset(&app->sim, app->settings.sim_preset);
    fluid_render_reset_smoothing(&app->fluid_render);
}

static void update_viewport_and_grid(App *app, float dt, double time_sec)
{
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

    const float cell_h = app->display_cell_scale;
    const float cell_w = fmaxf(6.0f, cell_h * app->renderer.glyph_aspect);
    ascii_grid_resize(&app->canvas_grid, win_w, win_h, cell_w, cell_h);

    app->ui_cell_scale = compute_ui_cell_scale(win_w, win_h, app->renderer.glyph_aspect);
    const float ui_cell_h = app->ui_cell_scale;
    const float ui_cell_w = fmaxf(6.0f, ui_cell_h * app->renderer.glyph_aspect);
    ascii_grid_resize(&app->ui_grid, win_w, win_h, ui_cell_w, ui_cell_h);

    /* Debounced dynamic MAC aspect-ratio adaptation after viewport resize settles */
    if (app->pending_aspect_sync && app->preset_loaded && (time_sec - app->last_resize_time) > 0.25) {
        app->pending_aspect_sync = false;
        int want_nx = 0, want_ny = 0;
        fluid_sim_compute_dims(app->settings.sim_quality, current_viewport_aspect(),
                               &want_nx, &want_ny, NULL);
        if (want_nx != app->sim.nx || want_ny != app->sim.ny) {
            reconfigure_sim(app);
        }
    }

    /* Keep ASCIIUI logo obstacle SDF synchronized with the static UI grid */
    const bool logo_needs_sync = (app->ui_grid.cols != app->last_logo_cols ||
                                  app->ui_grid.rows != app->last_logo_rows ||
                                  app->settings.charset != app->last_logo_charset ||
                                  app->sim.nx != app->last_sim_nx ||
                                  app->sim.ny != app->last_sim_ny);
    if (logo_needs_sync &&
        (!app->preset_loaded || (time_sec - app->last_logo_sdf_time) > 0.08)) {
        sync_logo_obstacle_sdf(app);
        app->last_logo_sdf_time = time_sec;
        if (!app->preset_loaded) {
            fluid_sim_load_preset(&app->sim, app->settings.sim_preset);
            app->preset_loaded = true;
        }
    }
}

static void process_requests(App *app)
{
    if (app->menu.request_sim_reconfigure) {
        reconfigure_sim(app);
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
        fluid_render_reset_smoothing(&app->fluid_render);
        app->menu.request_sim_preset_reload = false;
        app->hud.request_preset_reload = false;
    }
    if (app->menu.request_web_fullscreen) {
        platform_toggle_fullscreen();
        app->menu.request_web_fullscreen = false;
    }
    if (app->hud.request_vsync_toggle) {
        platform_set_vsync(app->hud.vsync_enabled);
        app->hud.request_vsync_toggle = false;
    }
    if (app->menu.settings_dirty || app->hud.settings_changed) {
        platform_sync_window_flags(&app->settings);
        fluid_sim_set_logo_enabled(&app->sim, app->settings.sim_logo_obstacle);
        save_settings(&app->settings);
        app->menu.settings_dirty = false;
        app->hud.settings_changed = false;
    }
}

static void compose_and_render(App *app, float dt, double time_sec)
{
    const double rend_t0 = GetTime();
    const ThemePalette *palette = theme_get_palette(app->settings.theme);
    const GlyphSet *glyphs = theme_get_glyphs(app->settings.charset);

    if (app->settings.theme != app->last_synced_theme) {
        platform_sync_page_bg(palette->scrim_bg);
        app->last_synced_theme = app->settings.theme;
    }

    Color clear_color = BLANK;
    Color grid_bg = BLANK;
    float dot_opacity = 0.0f;
    platform_compute_backdrop(app->settings.backdrop_mode, app->menu.open_progress,
                              palette->scrim_bg, palette->shadow,
                              &clear_color, &grid_bg, &dot_opacity);

    /* Pass 1: Scaled simulation & backdrop canvas grid */
    ascii_grid_clear(&app->canvas_grid, grid_bg);

    if (dot_opacity > 0.01f) {
        ascii_art_draw_backdrop_dots(&app->canvas_grid, &app->settings, palette, dot_opacity);
    }

    fluid_render_to_grid(&app->fluid_render, &app->canvas_grid, &app->sim,
                         &app->settings, palette, glyphs, dt);

    /* Pass 2: Static-size UI layer (hero wordmark, HUD toolbar, floating menu) */
    ascii_grid_clear(&app->ui_grid, BLANK);

    const float hero_dim = util_ease_out_cubic(app->menu.open_progress);
    app->menu.last_hero_prompt = ascii_art_draw_hero(&app->ui_grid, &app->settings, palette, glyphs,
                                                     time_sec, app->menu.hero_prompt_hovered, hero_dim);

    if (app->menu.screen == MENU_CLOSED) {
        fluid_hud_draw(&app->hud, &app->ui_grid, &app->sim, &app->settings, palette, glyphs,
                       GetFPS(), app->last_rend_ms);
    }

    menu_ui_draw(&app->menu, &app->ui_grid, &app->settings, palette, glyphs, time_sec);

    const int shadow_px = shadow_depth_pixels(app->settings.shadow_depth);
    BeginDrawing();
    ClearBackground(clear_color);
    ascii_renderer_draw(&app->renderer, &app->canvas_grid, app->display_cell_scale,
                        shadow_px, palette->shadow);
    ascii_renderer_draw(&app->renderer, &app->ui_grid, app->ui_cell_scale,
                        shadow_px, palette->shadow);
    app->last_rend_ms = (GetTime() - rend_t0) * 1000.0;
    EndDrawing();
}

bool app_init(App *app)
{
    if (!app) return false;
    memset(app, 0, sizeof(*app));

    settings_set_defaults(&app->settings);
    load_settings(&app->settings);

    if (!platform_init_window(&app->settings, "asciiui")) {
        return false;
    }

    ascii_grid_init(&app->canvas_grid);
    ascii_grid_init(&app->ui_grid);
    ascii_renderer_init(&app->renderer);
    if (!app->renderer.gpu_ready) {
        platform_notify_render_error();
    }

    if (!fluid_sim_init_aspect(&app->sim, app->settings.sim_quality, current_viewport_aspect())) {
        return false;
    }
    fluid_sim_set_logo_enabled(&app->sim, app->settings.sim_logo_obstacle);

    fluid_render_init(&app->fluid_render);
    fluid_hud_init(&app->hud);
    menu_ui_init(&app->menu);

    app->last_logo_cols = -1;
    app->last_logo_rows = -1;
    app->last_logo_charset = app->settings.charset;
    app->last_sim_nx = -1;
    app->last_sim_ny = -1;
    app->last_logo_sdf_time = -10.0;
    app->last_win_w = GetScreenWidth();
    app->last_win_h = GetScreenHeight();
    app->display_cell_scale = (float)app->settings.cell_scale;
    app->ui_cell_scale = compute_ui_cell_scale(app->last_win_w, app->last_win_h,
                                               app->renderer.glyph_aspect);
    app->last_synced_theme = app->settings.theme;

    platform_sync_page_bg(theme_get_palette(app->settings.theme)->scrim_bg);
    if (app->renderer.gpu_ready) {
        platform_notify_ready();
    }
    return true;
}

static void render_gpu_error_frame(App *app)
{
    const ThemePalette *palette = theme_get_palette(app->settings.theme);
    const GlyphSet *glyphs = theme_get_glyphs(app->settings.charset);

    int mc = -1, mr = -1;
    const bool on_grid = ascii_grid_screen_to_cell(&app->ui_grid, GetMousePosition(), &mc, &mr);
    app->render_error_retry_hovered = on_grid &&
        util_cell_in_rect(mc, mr, app->render_error_retry_rect);

    if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_Q)) {
        app->menu.should_exit = true;
        return;
    }
    if (IsKeyPressed(KEY_R) ||
        (app->render_error_retry_hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))) {
        ascii_renderer_free(&app->renderer);
        ascii_renderer_init(&app->renderer);
        if (app->renderer.gpu_ready) {
            platform_notify_ready();
            return;
        }
        platform_notify_render_error();
    }

    ascii_grid_clear(&app->ui_grid, BLANK);
    app->render_error_retry_rect = ascii_art_draw_render_error(
        &app->ui_grid, &app->settings, palette, glyphs, app->render_error_retry_hovered);

    BeginDrawing();
    ClearBackground(palette->scrim_bg);
    ascii_renderer_draw(&app->renderer, &app->ui_grid, app->ui_cell_scale, 0, palette->shadow);
    EndDrawing();
}

void app_frame(void *ctx)
{
    App *app = (App *)ctx;

    platform_sync_viewport();

    const float raw_dt = GetFrameTime();
    const float dt = (raw_dt > 0.0f && raw_dt < 0.05f) ? raw_dt : (1.0f / 280.0f);
    const double time_sec = GetTime();

    update_viewport_and_grid(app, dt, time_sec);

    if (!app->renderer.gpu_ready) {
        render_gpu_error_frame(app);
        return;
    }

    menu_ui_update(&app->menu, &app->settings, &app->ui_grid, dt);
    fluid_hud_handle_input(&app->hud, &app->sim, &app->settings,
                           &app->canvas_grid, &app->ui_grid,
                           app->menu.screen != MENU_CLOSED, app->menu.hero_prompt_hovered, dt);

    process_requests(app);

    if (!app->settings.sim_paused) {
        fluid_sim_step(&app->sim, &app->settings, fminf(dt, 1.0f / 100.0f));
    }

    compose_and_render(app, dt, time_sec);
}

bool app_should_exit(void *ctx)
{
    const App *app = (const App *)ctx;
    return app->menu.should_exit;
}

void app_shutdown(App *app)
{
    if (!app) return;
    fluid_render_free(&app->fluid_render);
    fluid_sim_free(&app->sim);
    ascii_renderer_free(&app->renderer);
    ascii_grid_free(&app->ui_grid);
    ascii_grid_free(&app->canvas_grid);
    CloseWindow();
}
