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

#define CONFIG_FILE_PATH "asciiui.cfg"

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
        "assets/fonts/JetBrainsMono-Regular.ttf",
        "../assets/fonts/JetBrainsMono-Regular.ttf"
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

static void update_logo_obstacle_sdf(FluidSim *sim, int cols, int rows, CharsetMode charset)
{
    uint8_t *mask = (uint8_t *)malloc((size_t)cols * (size_t)rows);
    if (!mask) return;
    ascii_art_fill_logo_mask(mask, cols, rows, charset);
    fluid_sim_set_logo_mask(sim, mask, cols, rows);
    free(mask);
}

int main(void)
{
    AppSettings settings;
    settings_set_defaults(&settings);
    settings_load(&settings, CONFIG_FILE_PATH);

    unsigned int init_flags = FLAG_WINDOW_RESIZABLE |
                              FLAG_WINDOW_MAXIMIZED |
                              FLAG_WINDOW_TRANSPARENT |
                              FLAG_VSYNC_HINT;
    if (!settings.decorated) init_flags |= FLAG_WINDOW_UNDECORATED;
    if (settings.always_on_top) init_flags |= FLAG_WINDOW_TOPMOST;

    SetConfigFlags(init_flags);
    InitWindow(1280, 720, "asciiui");
    MaximizeWindow();
    SetExitKey(KEY_NULL); /* Esc opens/closes the ASCII menu instead of instant exit */
    /* No SetTargetFPS(60) cap: FLAG_VSYNC_HINT natively locks to 280 Hz monitor VSync */

    int codepoints[640];
    int ttf_cp_count = 0;
    const int cp_count = build_font_codepoints(codepoints,
                                               (int)(sizeof(codepoints) / sizeof(codepoints[0])),
                                               &ttf_cp_count);

    bool custom_font_loaded = false;
    Font ui_font = load_ui_font(codepoints, ttf_cp_count, &custom_font_loaded);

    AsciiGrid grid;
    ascii_grid_init(&grid);
    ascii_grid_init_gpu(&grid, ui_font, codepoints, cp_count);

    FluidSim sim;
    fluid_sim_init(&sim, settings.sim_quality);
    fluid_sim_set_logo_enabled(&sim, settings.sim_logo_obstacle);

    FluidHudState hud;
    fluid_hud_init(&hud);

    MenuState menu;
    menu_ui_init(&menu);

    int last_logo_cols = -1;
    int last_logo_rows = -1;
    CharsetMode last_logo_charset = settings.charset;
    int last_sim_nx = -1;
    bool preset_loaded = false;
    double last_rend_ms = 0.0;
    double last_logo_sdf_time = -10.0;

    /* Measure monospace aspect ratio once so cell scaling is continuous & silky */
    const float ref_w = MeasureTextEx(ui_font, "M", 48.0f, 0.0f).x;
    const float glyph_aspect = (ref_w > 4.0f) ? (ref_w / 48.0f) : 0.6f;
    float display_cell_scale = (float)settings.cell_scale;

    while (!WindowShouldClose() && !menu.should_exit) {
        const float raw_dt = GetFrameTime();
        const float dt = (raw_dt > 0.0f && raw_dt < 0.05f) ? raw_dt : (1.0f / 280.0f);
        const double time_sec = GetTime();

        const float target_scale = (float)settings.cell_scale;
        if (settings.animations) {
            const float ease = 1.0f - expf(-dt * 18.0f);
            display_cell_scale += (target_scale - display_cell_scale) * ease;
            if (fabsf(target_scale - display_cell_scale) < 0.02f) {
                display_cell_scale = target_scale;
            }
        } else {
            display_cell_scale = target_scale;
        }

        const float font_size = display_cell_scale;
        const float cell_w = fmaxf(6.0f, font_size * glyph_aspect);
        const float cell_h = font_size;

        ascii_grid_resize(&grid, GetScreenWidth(), GetScreenHeight(), cell_w, cell_h);

        /* Keep ASCIIUI logo obstacle SDF synchronized without stuttering mid-zoom */
        const bool scale_settled = (fabsf(target_scale - display_cell_scale) < 0.05f);
        const bool logo_needs_sync = (grid.cols != last_logo_cols || grid.rows != last_logo_rows ||
                                      settings.charset != last_logo_charset || sim.nx != last_sim_nx);
        if (logo_needs_sync && (scale_settled || !preset_loaded || (time_sec - last_logo_sdf_time) > 0.08)) {
            update_logo_obstacle_sdf(&sim, grid.cols, grid.rows, settings.charset);
            last_logo_cols = grid.cols;
            last_logo_rows = grid.rows;
            last_logo_charset = settings.charset;
            last_sim_nx = sim.nx;
            last_logo_sdf_time = time_sec;
            if (!preset_loaded) {
                fluid_sim_load_preset(&sim, settings.sim_preset);
                preset_loaded = true;
            }
        }

        /* 1. Update Menu Overlay & Canvas/HUD Input */
        menu_ui_update(&menu, &settings, &grid, dt);
        fluid_hud_handle_input(&hud, &sim, &settings, &grid,
                               menu.screen != MENU_CLOSED, menu.hero_prompt_hovered, dt);

        /* 2. Apply live reconfigures, preset resets, window flags & config save */
        if (menu.request_sim_reconfigure) {
            fluid_sim_reconfigure(&sim, settings.sim_quality, settings.sim_preset);
            fluid_sim_set_logo_enabled(&sim, settings.sim_logo_obstacle);
            update_logo_obstacle_sdf(&sim, grid.cols, grid.rows, settings.charset);
            fluid_sim_load_preset(&sim, settings.sim_preset);
            fluid_hud_reset_smoothing(&hud);
            last_sim_nx = sim.nx;
            menu.request_sim_reconfigure = false;
            menu.request_sim_preset_reload = false;
        }
        if (menu.request_sim_clear_walls || hud.request_clear_walls) {
            fluid_sim_clear_user_walls(&sim);
            menu.request_sim_clear_walls = false;
            hud.request_clear_walls = false;
        }
        if (menu.request_sim_preset_reload || hud.request_preset_reload) {
            fluid_sim_load_preset(&sim, settings.sim_preset);
            fluid_hud_reset_smoothing(&hud);
            menu.request_sim_preset_reload = false;
            hud.request_preset_reload = false;
        }
        if (hud.request_vsync_toggle) {
            if (hud.vsync_enabled) {
                SetWindowState(FLAG_VSYNC_HINT);
            } else {
                ClearWindowState(FLAG_VSYNC_HINT);
            }
            hud.request_vsync_toggle = false;
        }
        if (menu.settings_dirty || hud.settings_changed) {
            sync_window_flags(&settings);
            fluid_sim_set_logo_enabled(&sim, settings.sim_logo_obstacle);
            settings_save(&settings, CONFIG_FILE_PATH);
            menu.settings_dirty = false;
            hud.settings_changed = false;
        }

        /* 3. Step MAC-APIC Fluid Physics (always 1 crisp step; never double-step spiral) */
        if (!settings.sim_paused) {
            const float sim_dt = fminf(dt, 1.0f / 100.0f);
            fluid_sim_step(&sim, &settings, sim_dt);
        }

        const double rend_t0 = GetTime();

        const ThemePalette *palette = theme_get_palette(settings.theme);
        const GlyphSet *glyphs = theme_get_glyphs(settings.charset);

        /* 4. Prepare clear color & grid backdrop */
        Color clear_color = BLANK;
        Color grid_bg = BLANK;
        float dot_opacity = 0.0f;

        if (settings.backdrop_mode == BACKDROP_SOLID) {
            clear_color = palette->scrim_bg;
            dot_opacity = 1.0f;
        } else if (settings.backdrop_mode == BACKDROP_DIMMED_SCRIM && menu.open_progress > 0.01f) {
            const float eased = ascii_ease_out_cubic(menu.open_progress);
            grid_bg = palette->scrim_bg;
            grid_bg.a = (unsigned char)(170.0f * eased);
            dot_opacity = eased;
        }

        ascii_grid_clear(&grid, grid_bg);

        if (dot_opacity > 0.01f) {
            ascii_art_draw_backdrop_dots(&grid, &settings, palette, dot_opacity);
        }

        /* 5. Render ASCII Water & User Walls into the 2D Cell Buffer */
        fluid_render_to_grid(&hud, &grid, &sim, &settings, palette, glyphs, dt);

        /* 6. Draw Raised ASCIIUI Hero Wordmark, Emblem & Clickable Menu Tag */
        const float hero_dim = ascii_ease_out_cubic(menu.open_progress);
        menu.last_hero_prompt = ascii_art_draw_hero(&grid, &settings, palette, glyphs,
                                                    time_sec, menu.hero_prompt_hovered, hero_dim);

        /* 7. Draw Bottom Kernel Blueprint Toolbar & 280Hz Telemetry Strip */
        if (menu.screen == MENU_CLOSED) {
            fluid_hud_draw(&hud, &grid, &sim, &settings, palette, glyphs, GetFPS(), last_rend_ms);
        }

        /* 8. Draw Floating ASCII Menu Overlay on Top */
        menu_ui_draw(&menu, &grid, &settings, palette, glyphs, time_sec);

        /* 9. Single-Draw-Call GPU Render Pass */
        BeginDrawing();
        ClearBackground(clear_color);
        ascii_grid_render(&grid, ui_font, font_size,
                          shadow_depth_pixels(settings.shadow_depth), palette->shadow);
        last_rend_ms = (GetTime() - rend_t0) * 1000.0;
        EndDrawing();
    }

    fluid_hud_free(&hud);
    fluid_sim_free(&sim);
    ascii_grid_free(&grid);
    if (custom_font_loaded) {
        UnloadFont(ui_font);
    }
    CloseWindow();
    return 0;
}
