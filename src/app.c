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
#define UI_MIN_CELL_SCALE   9.0f

static float compute_ui_cell_scale(int win_w, int win_h, float glyph_aspect)
{
    /* Keep UI at static 22px on standard desktop; on narrow/mobile screens (< 780px),
     * switch menus to the 44-col compact layout so text stays crisp & tappable (12-18px). */
    const float ga = fmaxf(glyph_aspect, 0.4f);
    const float target_cols = (win_w < 780) ? 46.0f : 72.0f;
    const float fit_w = (float)win_w / (target_cols * ga);
    const float fit_h = (float)win_h / 26.0f;
    const float s = fminf(UI_BASE_CELL_SCALE, fminf(fit_w, fit_h));
    return fmaxf(UI_MIN_CELL_SCALE, floorf(s));
}

static float compute_effective_canvas_scale(int win_w, int win_h, float glyph_aspect, int user_scale)
{
    /* Non-destructive auto-fit: keep at least ~60 Braille cols x 30 rows on narrow/portrait
     * screens without overwriting settings.cell_scale so widening restores user preference. */
    const float ga = fmaxf(glyph_aspect, 0.4f);
    const float fit_w = (float)win_w / (60.0f * ga);
    const float fit_h = (float)win_h / 30.0f;
    const float auto_cap = fmaxf(10.0f, floorf(fminf(fit_w, fit_h)));
    return fminf((float)user_scale, auto_cap);
}

static float current_viewport_aspect(const App *app)
{
    const int w = GetScreenWidth();
    const int h = GetScreenHeight();
    if (h <= 0) return 2.0f;
    if (app && mobile_ui_is_active(w, &app->ui_grid) && app->ui_grid.rows > 0) {
        float cx = 0.0f, cy = 0.0f, cw = (float)w, ch = (float)h;
        mobile_ui_get_canvas_rect(&app->ui_grid, &app->settings, w, h, &cx, &cy, &cw, &ch);
        if (ch > 1.0f) return cw / ch;
    }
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

static inline bool app_using_gpu_solver(const App *app)
{
    return app &&
           app->settings.sim_solver == SIM_SOLVER_GPU &&
           fluid_world_gpu_is_ready(&app->gpu_sim) &&
           app->renderer.fluid_gpu_ready;
}

static void reconfigure_sim(App *app)
{
    fluid_world_reconfigure_aspect(&app->sim, app->settings.sim_quality,
                                   app->settings.sim_preset, current_viewport_aspect(app));
    fluid_world_set_logo_enabled(&app->sim, app->settings.sim_logo_obstacle);
    fluid_world_load_preset(&app->sim, app->settings.sim_preset);
    if (app_using_gpu_solver(app)) {
        fluid_world_gpu_sync(&app->gpu_sim, &app->sim, app->settings.sim_viz);
        app->last_viz_mode = app->settings.sim_viz;
    } else {
        fluid_world_gpu_invalidate(&app->gpu_sim);
    }
    fluid_render_reset_smoothing(&app->fluid_render);
    ascii_renderer_reset_fluid_ema(&app->renderer);
    fluid_hud_clear_pending_brushes(&app->hud);
    app->sim_accum = 0.0f;
    app->ema_accum = 0.0f;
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

    app->ui_cell_scale = compute_ui_cell_scale(win_w, win_h, app->renderer.glyph_aspect);
    const float ui_cell_h = app->ui_cell_scale;
    const float ui_cell_w = fmaxf(6.0f, roundf(ui_cell_h * app->renderer.glyph_aspect));
    ascii_grid_resize(&app->ui_grid, win_w, win_h, ui_cell_w, ui_cell_h);

    float canvas_x = 0.0f, canvas_y = 0.0f;
    float canvas_w = (float)win_w, canvas_h = (float)win_h;
    const bool use_mobile_ui = mobile_ui_is_active(win_w, &app->ui_grid);
    if (use_mobile_ui != app->last_mobile_ui_active) {
        app->last_mobile_ui_active = use_mobile_ui;
        app->last_resize_time = time_sec;
        app->pending_aspect_sync = true;
    }
    if (use_mobile_ui) {
        mobile_ui_get_canvas_rect(&app->ui_grid, &app->settings, win_w, win_h,
                                  &canvas_x, &canvas_y, &canvas_w, &canvas_h);
    }

    const float target_scale = compute_effective_canvas_scale(
        (int)canvas_w, (int)canvas_h, app->renderer.glyph_aspect, app->settings.cell_scale);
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
    const float raw_cell_w = cell_h * app->renderer.glyph_aspect;
    const float cell_w = fmaxf(6.0f, (app->display_cell_scale == target_scale)
                                     ? roundf(raw_cell_w) : raw_cell_w);
    ascii_grid_resize_rect(&app->canvas_grid, canvas_x, canvas_y, canvas_w, canvas_h, cell_w, cell_h);

    /* Debounced dynamic MAC aspect-ratio adaptation after viewport resize settles */
    if (app->pending_aspect_sync && app->preset_loaded && (time_sec - app->last_resize_time) > 0.25) {
        app->pending_aspect_sync = false;
        int want_nx = 0, want_ny = 0;
        fluid_world_compute_dims(app->settings.sim_quality, current_viewport_aspect(app),
                                 &want_nx, &want_ny, NULL);
        if (want_nx != app->sim.nx || want_ny != app->sim.ny) {
            reconfigure_sim(app);
        }
    }

    if (!app->preset_loaded) {
        fluid_world_load_preset(&app->sim, app->settings.sim_preset);
        if (app_using_gpu_solver(app)) {
            fluid_world_gpu_sync(&app->gpu_sim, &app->sim, app->settings.sim_viz);
            app->last_viz_mode = app->settings.sim_viz;
        }
        app->preset_loaded = true;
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
        fluid_world_clear_all_objects(&app->sim);
        app->menu.request_sim_clear_walls = false;
        app->hud.request_clear_walls = false;
    }
    if (app->menu.request_sim_preset_reload || app->hud.request_preset_reload) {
        fluid_world_set_logo_enabled(&app->sim, app->settings.sim_logo_obstacle);
        fluid_world_load_preset(&app->sim, app->settings.sim_preset);
        if (app_using_gpu_solver(app)) {
            fluid_world_gpu_sync(&app->gpu_sim, &app->sim, app->settings.sim_viz);
            app->last_viz_mode = app->settings.sim_viz;
        } else {
            fluid_world_gpu_invalidate(&app->gpu_sim);
        }
        fluid_render_reset_smoothing(&app->fluid_render);
        ascii_renderer_reset_fluid_ema(&app->renderer);
        fluid_hud_clear_pending_brushes(&app->hud);
        app->sim_accum = 0.0f;
        app->ema_accum = 0.0f;
        app->menu.request_sim_preset_reload = false;
        app->hud.request_preset_reload = false;
    }
    if (app->menu.request_web_fullscreen) {
        platform_toggle_fullscreen();
        app->menu.request_web_fullscreen = false;
    }
    if (app->hud.request_pace_update) {
        app->last_window_focused = IsWindowFocused();
        app->last_monitor_hz = platform_get_monitor_hz();
        platform_set_frame_pace(app->hud.frame_pace, app->last_window_focused);
        app->hud.request_pace_update = false;
    }
    if (app->menu.settings_dirty || app->hud.settings_changed) {
        const bool logo_toggled = (app->sim.logo_obstacle_enabled != app->settings.sim_logo_obstacle);
        const bool solver_toggled = (app->last_solver_mode != app->settings.sim_solver);
        platform_sync_window_flags(&app->settings);
        fluid_world_set_logo_enabled(&app->sim, app->settings.sim_logo_obstacle);
        if (logo_toggled) {
            fluid_world_load_preset(&app->sim, app->settings.sim_preset);
            if (app_using_gpu_solver(app)) {
                fluid_world_gpu_sync(&app->gpu_sim, &app->sim, app->settings.sim_viz);
                app->last_viz_mode = app->settings.sim_viz;
            } else {
                fluid_world_gpu_invalidate(&app->gpu_sim);
            }
            fluid_render_reset_smoothing(&app->fluid_render);
            ascii_renderer_reset_fluid_ema(&app->renderer);
            fluid_hud_clear_pending_brushes(&app->hud);
            app->sim_accum = 0.0f;
            app->ema_accum = 0.0f;
        } else if (solver_toggled) {
            app->last_solver_mode = app->settings.sim_solver;
            if (app_using_gpu_solver(app)) {
                fluid_world_gpu_sync(&app->gpu_sim, &app->sim, app->settings.sim_viz);
                app->last_viz_mode = app->settings.sim_viz;
            } else {
                /* Reload clean particle distribution when switching back to CPU FLIP/PIC */
                fluid_world_load_preset(&app->sim, app->settings.sim_preset);
                fluid_world_gpu_invalidate(&app->gpu_sim);
            }
            fluid_render_reset_smoothing(&app->fluid_render);
            ascii_renderer_reset_fluid_ema(&app->renderer);
            fluid_hud_clear_pending_brushes(&app->hud);
            app->sim_accum = 0.0f;
            app->ema_accum = 0.0f;
        }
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

    const bool use_mobile_ui = mobile_ui_is_active(GetScreenWidth(), &app->ui_grid);
    const float menu_open_p = use_mobile_ui
        ? util_clamp01(app->mobile_ui.sheet_progress)
        : app->menu.open_progress;

    Color clear_color = BLANK;
    Color grid_bg = BLANK;
    float dot_opacity = 0.0f;
    platform_compute_backdrop(app->settings.backdrop_mode, menu_open_p,
                              palette->scrim_bg, palette->shadow,
                              &clear_color, &grid_bg, &dot_opacity);

    /* Pass 1: Scaled simulation & sparse canvas overlays */
    const bool using_gpu = app_using_gpu_solver(app);
    if (app->renderer.fluid_gpu_ready) {
        app->ema_accum += dt;
        const bool viz_changed = (using_gpu && app->settings.sim_viz != app->last_viz_mode);
        if (viz_changed) {
            fluid_world_gpu_repack(&app->gpu_sim, app->settings.sim_viz);
            app->last_viz_mode = app->settings.sim_viz;
        }
        /* Bound EMA pass rate to <=280Hz (or whenever a physics step ran) so uncapped
         * multi-thousand-FPS desktop rendering avoids redundant FBO passes & 16-bit stalls. */
        const bool run_ema = !app->renderer.ema_valid || viz_changed ||
                             app->sim_stepped_frame || app->ema_accum >= (1.0f / 280.0f);
        if (run_ema) {
            const float ema_dt = fminf(app->ema_accum, 0.1f);
            app->ema_accum = 0.0f;
            if (using_gpu) {
                ascii_renderer_prepare_fluid_tex(&app->renderer,
                                                 fluid_world_gpu_output_texture(&app->gpu_sim),
                                                 app->sim.nx, app->sim.ny,
                                                 app->canvas_grid.cols, app->canvas_grid.rows,
                                                 &app->settings, ema_dt);
            } else {
                /* CPU solver + GPU renderer: pack raw field & update 16-bit EMA FBO */
                ascii_renderer_prepare_fluid(&app->renderer, &app->sim,
                                             app->canvas_grid.cols, app->canvas_grid.rows,
                                             &app->settings, ema_dt);
            }
        }
        ascii_grid_clear(&app->canvas_grid, BLANK);
        fluid_render_overlays_to_grid(&app->canvas_grid, &app->sim,
                                      &app->settings, palette, glyphs, &app->hud.preview);
    } else {
        ascii_grid_clear(&app->canvas_grid, grid_bg);
        if (dot_opacity > 0.01f) {
            ascii_art_draw_backdrop_dots(&app->canvas_grid, &app->settings, palette, dot_opacity);
        }
        fluid_render_to_grid(&app->fluid_render, &app->canvas_grid, &app->sim,
                             &app->settings, palette, glyphs, &app->hud.preview, dt);
    }

    /* Pass 2: Static-size UI layer (responsive mobile touch UI vs wide desktop HUD + overlay) */
    ascii_grid_clear(&app->ui_grid, BLANK);

    if (use_mobile_ui) {
        mobile_ui_draw(&app->mobile_ui, &app->ui_grid, &app->menu, &app->hud, &app->sim,
                       &app->settings, palette, glyphs, GetFPS(), using_gpu, time_sec);
    } else {
        const float hero_dim = util_ease_out_cubic(app->menu.open_progress);
        app->menu.last_hero_prompt = ascii_art_draw_hero(&app->ui_grid, &app->settings, palette, glyphs,
                                                         time_sec, app->menu.hero_prompt_hovered, hero_dim);

        if (app->menu.screen == MENU_CLOSED) {
            fluid_hud_draw(&app->hud, &app->ui_grid, &app->sim, &app->settings, palette, glyphs,
                           GetFPS(), app->last_rend_ms, using_gpu);
        }

        menu_ui_draw(&app->menu, &app->ui_grid, &app->settings, palette, glyphs, time_sec);
    }

    const int shadow_px = shadow_depth_pixels(app->settings.shadow_depth);
    BeginDrawing();
    ClearBackground(clear_color);
    if (app->renderer.fluid_gpu_ready) {
        ascii_renderer_draw_fluid_canvas(&app->renderer, &app->canvas_grid,
                                         &app->settings, palette, glyphs,
                                         grid_bg, dot_opacity,
                                         app->display_cell_scale, shadow_px, palette->shadow);
    } else {
        ascii_renderer_draw(&app->renderer, &app->canvas_grid, app->display_cell_scale,
                            shadow_px, palette->shadow);
    }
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
    app->settings.sim_quality = platform_recommended_quality();
    load_settings(&app->settings);

    if (!platform_init_window(&app->settings, "asciiui")) {
        return false;
    }

    ascii_grid_init(&app->canvas_grid);
    ascii_grid_init(&app->ui_grid);
    ascii_renderer_init(&app->renderer);
    if (!app->renderer.gpu_ready) {
        platform_notify_render_error();
    } else if (app->renderer.fluid_gpu_ready) {
        fluid_world_gpu_init(&app->gpu_sim);
    }

    /* Size ui_grid first so mobile_ui_get_canvas_rect yields the exact initial tank aspect */
    app->last_win_w = GetScreenWidth();
    app->last_win_h = GetScreenHeight();
    app->ui_cell_scale = compute_ui_cell_scale(app->last_win_w, app->last_win_h,
                                               app->renderer.glyph_aspect);
    const float init_ui_w = fmaxf(6.0f, roundf(app->ui_cell_scale * app->renderer.glyph_aspect));
    ascii_grid_resize(&app->ui_grid, app->last_win_w, app->last_win_h, init_ui_w, app->ui_cell_scale);

    if (!fluid_world_init_aspect(&app->sim, app->settings.sim_quality, current_viewport_aspect(app))) {
        return false;
    }
    fluid_world_set_logo_enabled(&app->sim, app->settings.sim_logo_obstacle);

    fluid_render_init(&app->fluid_render);
    fluid_hud_init(&app->hud);
    menu_ui_init(&app->menu);
    mobile_ui_init(&app->mobile_ui);
    app->menu.gpu_solver_available = (fluid_world_gpu_is_ready(&app->gpu_sim) && app->renderer.fluid_gpu_ready);
    app->last_solver_mode = app->settings.sim_solver;
    app->last_viz_mode = app->settings.sim_viz;

    app->last_mobile_ui_active = mobile_ui_is_active(app->last_win_w, &app->ui_grid);
    app->last_window_focused = IsWindowFocused();
    app->last_monitor_hz = platform_get_monitor_hz();
    platform_set_frame_pace(app->hud.frame_pace, app->last_window_focused);
    {
        float init_cw = (float)app->last_win_w, init_ch = (float)app->last_win_h;
        if (app->last_mobile_ui_active) {
            mobile_ui_get_canvas_rect(&app->ui_grid, &app->settings,
                                      app->last_win_w, app->last_win_h,
                                      NULL, NULL, &init_cw, &init_ch);
        }
        app->display_cell_scale = compute_effective_canvas_scale(
            (int)init_cw, (int)init_ch, app->renderer.glyph_aspect, app->settings.cell_scale);
    }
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
        fluid_world_gpu_free(&app->gpu_sim);
        ascii_renderer_free(&app->renderer);
        ascii_renderer_init(&app->renderer);
        if (app->renderer.gpu_ready) {
            if (app->renderer.fluid_gpu_ready) {
                fluid_world_gpu_init(&app->gpu_sim);
            }
            app->menu.gpu_solver_available = (fluid_world_gpu_is_ready(&app->gpu_sim) && app->renderer.fluid_gpu_ready);
            if (app_using_gpu_solver(app)) {
                fluid_world_gpu_sync(&app->gpu_sim, &app->sim, app->settings.sim_viz);
                app->last_viz_mode = app->settings.sim_viz;
            }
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

    if (!platform_is_web()) {
        const bool focused = IsWindowFocused();
        const int mon_hz = (focused && app->hud.frame_pace == FRAME_PACE_MATCH_HZ)
            ? platform_get_monitor_hz() : app->last_monitor_hz;
        if (focused != app->last_window_focused || mon_hz != app->last_monitor_hz) {
            app->last_window_focused = focused;
            app->last_monitor_hz = mon_hz;
            platform_set_frame_pace(app->hud.frame_pace, focused);
        }
    }

    const float raw_dt = GetFrameTime();
    const float dt = (raw_dt <= 0.0f) ? (1.0f / 60.0f) : fminf(raw_dt, 0.05f);
    const double time_sec = GetTime();

    update_viewport_and_grid(app, dt, time_sec);

    if (!app->renderer.gpu_ready) {
        render_gpu_error_frame(app);
        return;
    }

    const bool use_mobile_ui = mobile_ui_is_active(GetScreenWidth(), &app->ui_grid);
    app->hud.external_chrome = use_mobile_ui;
    if (use_mobile_ui) {
        if (app->menu.screen != MENU_CLOSED) {
            app->menu.screen = MENU_CLOSED;
            app->menu.open_progress = 0.0f;
        }
        mobile_ui_update(&app->mobile_ui, &app->menu, &app->hud, &app->sim,
                         &app->settings, &app->ui_grid, dt);
        app->hud.external_top_bar = app->mobile_ui.top_bar_rect;
        app->hud.external_bot_bar = app->mobile_ui.bot_bar_rect;
        fluid_hud_handle_input(&app->hud, &app->sim, &app->settings,
                               &app->canvas_grid, &app->ui_grid,
                               app->mobile_ui.sheet_blocking,
                               app->mobile_ui.pointer_over_ui, dt);
    } else {
        if (app->mobile_ui.sheet_open || app->mobile_ui.sheet_progress > 0.0f) {
            app->mobile_ui.sheet_open = false;
            app->mobile_ui.sheet_progress = 0.0f;
            app->mobile_ui.sheet_vel = 0.0f;
        }
        menu_ui_update(&app->menu, &app->settings, &app->ui_grid, dt);
        fluid_hud_handle_input(&app->hud, &app->sim, &app->settings,
                               &app->canvas_grid, &app->ui_grid,
                               app->menu.screen != MENU_CLOSED, app->menu.hero_prompt_hovered, dt);
    }

    process_requests(app);

    if (app->settings.sim_gravity_dir == SIM_GRAV_DIR_TILT) {
        float tgx = 0.0f, tgy = 1.0f;
        const TiltSensorState ts = platform_get_tilt_gravity(&tgx, &tgy);
        if (ts == TILT_SENSOR_ACTIVE) {
            app->sim.gravity_tilt_x = tgx;
            app->sim.gravity_tilt_y = tgy;
        } else {
            app->sim.gravity_tilt_x = 0.0f;
            app->sim.gravity_tilt_y = 1.0f;
        }
    }

    app->sim_stepped_frame = false;
    if (!app->settings.sim_paused) {
        /* Fixed 120Hz physics accumulator decoupled from render FPS:
         * - 60Hz web/VSync runs exactly 2 steps/frame (no spiral-of-death)
         * - 280Hz Match-Hz and 2000+ FPS Uncapped desktop step at exact 120Hz instead of
         *   running 25x per-step numerical diffusion/sharpening or zero-velocity stir frames. */
        const float k_fixed_dt = 1.0f / 120.0f;
        const int max_steps = (platform_is_web() || app->last_window_focused ||
                               app->hud.frame_pace == FRAME_PACE_UNCAP) ? 2 : 1;
        app->sim_accum = fminf(app->sim_accum + dt, k_fixed_dt * (float)max_steps);

        if (app->sim_accum >= k_fixed_dt) {
            fluid_hud_apply_pending_brushes(&app->hud, &app->sim);
            const bool using_gpu = app_using_gpu_solver(app);
            double total_step_ms = 0.0;
            int steps_run = 0;
            while (app->sim_accum >= k_fixed_dt && steps_run < max_steps) {
                if (using_gpu) {
                    fluid_world_gpu_step(&app->gpu_sim, &app->sim, &app->settings, k_fixed_dt);
                } else {
                    fluid_world_step_cpu(&app->sim, &app->settings, k_fixed_dt);
                }
                total_step_ms += app->sim.last_step_ms;
                app->sim_accum -= k_fixed_dt;
                steps_run++;
            }
            if (using_gpu) {
                const double before_finish = app->sim.last_step_ms;
                fluid_world_gpu_finish_frame(&app->gpu_sim, &app->sim, &app->settings,
                                             (float)steps_run * k_fixed_dt);
                app->last_viz_mode = app->settings.sim_viz;
                total_step_ms += (app->sim.last_step_ms - before_finish);
            }
            app->sim.last_step_ms = total_step_ms;
            app->sim_stepped_frame = true;
            asim_clear_pending_brushes(app->sim.sim);
        }
    } else {
        /* Drain queued brushes while paused so they don't fire on resume */
        app->sim_accum = 0.0f;
        fluid_hud_clear_pending_brushes(&app->hud);
        asim_clear_pending_brushes(app->sim.sim);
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
    fluid_world_gpu_free(&app->gpu_sim);
    fluid_render_free(&app->fluid_render);
    fluid_world_free(&app->sim);
    ascii_renderer_free(&app->renderer);
    ascii_grid_free(&app->ui_grid);
    ascii_grid_free(&app->canvas_grid);
    CloseWindow();
}
