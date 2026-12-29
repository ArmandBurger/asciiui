#include "fluid_hud.h"
#include "platform.h"
#include "util.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    const char *label;
    int id;
    int kind; /* 0 = tool, 1 = zero-g, 2 = preset */
} HudButtonSpec;

static const HudButtonSpec k_hud_buttons[] = {
    { "[STIR]",    SIM_TOOL_STIR,             0 },
    { "[WALL]",    SIM_TOOL_WALL,             0 },
    { "[POUR]",    SIM_TOOL_POUR,             0 },
    { "[ERASE]",   SIM_TOOL_ERASE,            0 },
    { "[0G]",      0,                         1 },
    { "[1:DAM]",   SIM_PRESET_DAM_BREAK,      2 },
    { "[2:FALL]",  SIM_PRESET_LOGO_WATERFALL, 2 },
    { "[3:JETS]",  SIM_PRESET_TWIN_JETS,      2 },
    { "[4:SLOSH]", SIM_PRESET_SLOSHING_TANK,  2 }
};

void fluid_hud_init(FluidHudState *hud)
{
    if (!hud) return;
    memset(hud, 0, sizeof(*hud));
    hud->active_tool = SIM_TOOL_STIR;
    hud->vsync_enabled = true;
}

static bool handle_toolbar_click(FluidHudState *hud, AppSettings *settings,
                                 const AsciiGrid *grid, int mc, int mr)
{
    if (!settings->sim_hud_toolbar || mr != grid->rows - 1) return false;

    int x = 1;
    const int btn_count = (int)(sizeof(k_hud_buttons) / sizeof(k_hud_buttons[0]));
    for (int i = 0; i < btn_count; i++) {
        if (i == 5) x += 2;
        const int w = (int)strlen(k_hud_buttons[i].label);
        if (mc >= x && mc < x + w) {
            const int kind = k_hud_buttons[i].kind;
            const int id = k_hud_buttons[i].id;
            if (kind == 0) {
                hud->active_tool = (SimTool)id;
            } else if (kind == 1) {
                settings->sim_gravity = (settings->sim_gravity == SIM_GRAV_ZERO)
                    ? SIM_GRAV_EARTH : SIM_GRAV_ZERO;
                hud->settings_changed = true;
            } else if (kind == 2) {
                settings->sim_preset = (SimPreset)id;
                hud->request_preset_reload = true;
                hud->settings_changed = true;
            }
            return true;
        }
        x += w + 1;
    }
    return true;
}

static void handle_keyboard_shortcuts(FluidHudState *hud, FluidSim *sim,
                                      AppSettings *settings, float dt)
{
    if (IsKeyPressed(KEY_ONE)) {
        settings->sim_preset = SIM_PRESET_DAM_BREAK;
        hud->request_preset_reload = true;
        hud->settings_changed = true;
    } else if (IsKeyPressed(KEY_TWO)) {
        settings->sim_preset = SIM_PRESET_LOGO_WATERFALL;
        hud->request_preset_reload = true;
        hud->settings_changed = true;
    } else if (IsKeyPressed(KEY_THREE)) {
        settings->sim_preset = SIM_PRESET_TWIN_JETS;
        hud->request_preset_reload = true;
        hud->settings_changed = true;
    } else if (IsKeyPressed(KEY_FOUR)) {
        settings->sim_preset = SIM_PRESET_SLOSHING_TANK;
        hud->request_preset_reload = true;
        hud->settings_changed = true;
    }

    if (IsKeyPressed(KEY_G)) {
        settings->sim_gravity = (settings->sim_gravity == SIM_GRAV_ZERO)
            ? SIM_GRAV_EARTH : SIM_GRAV_ZERO;
        hud->settings_changed = true;
    }
    if (IsKeyPressed(KEY_V)) {
        settings->sim_viz = (SimVizMode)(((int)settings->sim_viz + 1) % SIM_VIZ_COUNT);
        hud->settings_changed = true;
    }
    if (IsKeyPressed(KEY_B)) {
        settings->sim_palette = (SimWaterPalette)(((int)settings->sim_palette + 1) % SIM_PALETTE_COUNT);
        hud->settings_changed = true;
    }
    if (IsKeyPressed(KEY_P)) {
        settings->sim_paused = !settings->sim_paused;
    }
    if (IsKeyPressed(KEY_R)) {
        hud->request_preset_reload = true;
    }
    if (IsKeyPressed(KEY_C)) {
        hud->request_clear_walls = true;
    }
    if (IsKeyPressed(KEY_H)) {
        settings->sim_hud_toolbar = !settings->sim_hud_toolbar;
        hud->settings_changed = true;
    }
    if (IsKeyPressed(KEY_F) && !platform_is_web()) {
        hud->vsync_enabled = !hud->vsync_enabled;
        hud->request_vsync_toggle = true;
    }

    /* Quick 1px live cell scaling via - / = or Ctrl + Mouse Wheel */
    int scale_delta = 0;
    if (IsKeyPressed(KEY_EQUAL) || IsKeyPressedRepeat(KEY_EQUAL) ||
        IsKeyPressed(KEY_KP_ADD) || IsKeyPressedRepeat(KEY_KP_ADD)) {
        scale_delta += 1;
    }
    if (IsKeyPressed(KEY_MINUS) || IsKeyPressedRepeat(KEY_MINUS) ||
        IsKeyPressed(KEY_KP_SUBTRACT) || IsKeyPressedRepeat(KEY_KP_SUBTRACT)) {
        scale_delta -= 1;
    }
    if (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) {
        const float wheel = GetMouseWheelMove();
        if (wheel > 0.0f) scale_delta += 1;
        else if (wheel < 0.0f) scale_delta -= 1;
    }
    if (scale_delta != 0) {
        const int next_scale = util_clamp_int(settings->cell_scale + scale_delta, 12, 30);
        if (next_scale != settings->cell_scale) {
            settings->cell_scale = next_scale;
            hud->settings_changed = true;
        }
    }

    const float tilt_rate = 2.4f * dt;
    if (IsKeyDown(KEY_LEFT))  sim->gravity_tilt_x -= tilt_rate;
    if (IsKeyDown(KEY_RIGHT)) sim->gravity_tilt_x += tilt_rate;
    if (IsKeyDown(KEY_UP))    sim->gravity_tilt_y -= tilt_rate;
    if (IsKeyDown(KEY_DOWN)) {
        sim->gravity_tilt_x *= fmaxf(0.0f, 1.0f - 6.0f * dt);
        sim->gravity_tilt_y += tilt_rate;
    }
    const float tlen = hypotf(sim->gravity_tilt_x, sim->gravity_tilt_y);
    if (tlen > 1e-4f) {
        sim->gravity_tilt_x /= tlen;
        sim->gravity_tilt_y /= tlen;
    } else {
        sim->gravity_tilt_x = 0.0f;
        sim->gravity_tilt_y = 1.0f;
    }
}

void fluid_hud_handle_input(FluidHudState *hud, FluidSim *sim, AppSettings *settings,
                            const AsciiGrid *canvas_grid, const AsciiGrid *ui_grid,
                            bool menu_is_open, bool hero_prompt_hovered, float dt)
{
    if (!hud || !sim || !settings || !canvas_grid || !ui_grid) return;

    if (menu_is_open) {
        hud->prev_mouse_valid = false;
        return;
    }

    handle_keyboard_shortcuts(hud, sim, settings, dt);

    const Vector2 mpos = GetMousePosition();
    int ui_mc = -1, ui_mr = -1;
    const bool on_ui_grid = ascii_grid_screen_to_cell(ui_grid, mpos, &ui_mc, &ui_mr);

    if (on_ui_grid && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (handle_toolbar_click(hud, settings, ui_grid, ui_mc, ui_mr)) {
            hud->prev_mouse_valid = false;
            return;
        }
    }

    const bool on_hud = (settings->sim_hud_toolbar && on_ui_grid && ui_mr == ui_grid->rows - 1);
    if (on_hud || hero_prompt_hovered) {
        hud->prev_mouse_valid = false;
        return;
    }

    const float norm_x = (mpos.x - canvas_grid->origin_x) / ((float)canvas_grid->cols * canvas_grid->cell_w);
    const float norm_y = (mpos.y - canvas_grid->origin_y) / ((float)canvas_grid->rows * canvas_grid->cell_h);
    const float gx = norm_x * (float)sim->nx;
    const float gy = norm_y * (float)sim->ny;

    const bool ldown = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    const bool rdown = IsMouseButtonDown(MOUSE_BUTTON_RIGHT);

    if (!ldown && !rdown) {
        hud->prev_mouse_valid = false;
        return;
    }

    float vx = 0.0f, vy = 0.0f;
    if (hud->prev_mouse_valid && dt > 1e-5f) {
        vx = (gx - hud->prev_gx) / dt;
        vy = (gy - hud->prev_gy) / dt;
    }

    if (rdown) {
        const bool erase = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        const float radius = (float)sim->ny * 0.032f;
        if (hud->prev_mouse_valid) {
            const float dist = hypotf(gx - hud->prev_gx, gy - hud->prev_gy);
            const int steps = util_clamp_int((int)ceilf(dist / fmaxf(radius * 0.4f, 0.5f)), 1, 24);
            for (int s = 1; s <= steps; s++) {
                const float t = (float)s / (float)steps;
                fluid_sim_paint_wall(sim,
                                     hud->prev_gx + (gx - hud->prev_gx) * t,
                                     hud->prev_gy + (gy - hud->prev_gy) * t,
                                     radius, erase);
            }
        } else {
            fluid_sim_paint_wall(sim, gx, gy, radius, erase);
        }
    } else if (ldown) {
        if (hud->active_tool == SIM_TOOL_STIR) {
            const float r = (float)sim->ny * 0.085f;
            const float max_imp = (float)sim->nx * 0.7f;
            float dvx = vx * 0.35f;
            float dvy = vy * 0.35f;
            const float mag = hypotf(dvx, dvy);
            if (mag > max_imp) {
                dvx *= max_imp / mag;
                dvy *= max_imp / mag;
            }
            if (mag < 2.0f) dvy = -12.0f;
            fluid_sim_apply_stir(sim, gx, gy, dvx, dvy, r);
        } else if (hud->active_tool == SIM_TOOL_WALL || hud->active_tool == SIM_TOOL_ERASE) {
            const bool erase = (hud->active_tool == SIM_TOOL_ERASE);
            fluid_sim_paint_wall(sim, gx, gy, (float)sim->ny * 0.032f, erase);
        } else if (hud->active_tool == SIM_TOOL_POUR) {
            const float res_scale = (float)sim->nx / 192.0f;
            const int count = (int)fmaxf(4.0f, 360.0f * res_scale * res_scale * dt);
            fluid_sim_emit_blob(sim, gx, gy, vx * 0.25f, vy * 0.25f + 16.0f * res_scale,
                                2.4f * res_scale, count);
        }
    }

    hud->prev_gx = gx;
    hud->prev_gy = gy;
    hud->prev_mouse_valid = true;
}

void fluid_hud_draw(FluidHudState *hud, AsciiGrid *grid, const FluidSim *sim,
                    const AppSettings *settings, const ThemePalette *palette,
                    const GlyphSet *glyphs, int current_fps, double rend_ms)
{
    if (!hud || !grid || !sim || !settings || !palette || !glyphs) return;
    if (!settings->sim_hud_toolbar || grid->rows < 2) return;

    if (hud->smoothed_sim_ms <= 0.001) {
        hud->smoothed_sim_ms = sim->last_step_ms;
    } else {
        hud->smoothed_sim_ms = hud->smoothed_sim_ms * 0.90 + sim->last_step_ms * 0.10;
    }
    if (hud->smoothed_rend_ms <= 0.001) {
        hud->smoothed_rend_ms = rend_ms;
    } else {
        hud->smoothed_rend_ms = hud->smoothed_rend_ms * 0.90 + rend_ms * 0.10;
    }

    const int y = grid->rows - 1;
    Color bar_bg = palette->panel_bg;
    bar_bg.a = 235;
    ascii_grid_fill_rect(grid, 0, y, grid->cols, 1, ' ', palette->text_muted, bar_bg, CELL_FLAG_NONE);

    int x = 1;
    const int btn_count = (int)(sizeof(k_hud_buttons) / sizeof(k_hud_buttons[0]));
    for (int i = 0; i < btn_count; i++) {
        if (i == 5) {
            ascii_grid_set(grid, x, y, glyphs->v, palette->text_muted, bar_bg, CELL_FLAG_NONE);
            x += 2;
        }
        const int w = (int)strlen(k_hud_buttons[i].label);
        if (x + w >= grid->cols - 28) break;

        bool active = false;
        if (k_hud_buttons[i].kind == 0) {
            active = ((int)hud->active_tool == k_hud_buttons[i].id);
        } else if (k_hud_buttons[i].kind == 1) {
            active = (settings->sim_gravity == SIM_GRAV_ZERO);
        } else if (k_hud_buttons[i].kind == 2) {
            active = ((int)settings->sim_preset == k_hud_buttons[i].id);
        }

        const Color fg = active ? palette->accent_text : palette->text_primary;
        const Color bg = active ? palette->accent : bar_bg;
        ascii_grid_put_str(grid, x, y, k_hud_buttons[i].label, fg, bg, CELL_FLAG_NONE);
        x += w + 1;
    }

    char stats[128];
    if (platform_is_web()) {
        snprintf(stats, sizeof(stats), " %3d FPS | %.2fms SIM | %.2fms CPU | %.1fk P | [B:%s]%s ",
                 current_fps,
                 hud->smoothed_sim_ms,
                 hud->smoothed_rend_ms,
                 (double)sim->num_particles / 1000.0,
                 sim_palette_name(settings->sim_palette),
                 settings->sim_paused ? " [PAUSED]" : "");
    } else {
        snprintf(stats, sizeof(stats), " %3d FPS | %.2fms SIM | %.2fms CPU | %.1fk P | [B:%s] [F:%s]%s ",
                 current_fps,
                 hud->smoothed_sim_ms,
                 hud->smoothed_rend_ms,
                 (double)sim->num_particles / 1000.0,
                 sim_palette_name(settings->sim_palette),
                 hud->vsync_enabled ? "VSYNC" : "UNCAP",
                 settings->sim_paused ? " [PAUSED]" : "");
    }

    const int sw = (int)strlen(stats);
    const int sx = grid->cols - sw;
    if (sx > x) {
        ascii_grid_put_str(grid, sx, y, stats, palette->accent_text, palette->accent, CELL_FLAG_NONE);
    }
}
