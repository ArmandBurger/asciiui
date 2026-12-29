#include "fluid_render.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline float clamp01(float v)
{
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

static inline float sample_field_bilinear(const float *field, int nx, int ny, float gx, float gy)
{
    const float sx = gx - 0.5f;
    const float sy = gy - 0.5f;
    int i0 = (int)floorf(sx);
    int j0 = (int)floorf(sy);
    if (i0 < 0) i0 = 0;
    if (i0 > nx - 2) i0 = nx - 2;
    if (j0 < 0) j0 = 0;
    if (j0 > ny - 2) j0 = ny - 2;

    const float fx = clamp01(sx - (float)i0);
    const float fy = clamp01(sy - (float)j0);
    const int idx = j0 * nx + i0;

    const float a = field[idx] + (field[idx + 1] - field[idx]) * fx;
    const float b = field[idx + nx] + (field[idx + nx + 1] - field[idx + nx]) * fx;
    return a + (b - a) * fy;
}

static Color lerp_color(Color a, Color b, float t)
{
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    Color out;
    out.r = (unsigned char)((float)a.r + ((float)b.r - (float)a.r) * t);
    out.g = (unsigned char)((float)a.g + ((float)b.g - (float)a.g) * t);
    out.b = (unsigned char)((float)a.b + ((float)b.b - (float)a.b) * t);
    out.a = (unsigned char)((float)a.a + ((float)b.a - (float)a.a) * t);
    return out;
}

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

void fluid_hud_free(FluidHudState *hud)
{
    if (!hud) return;
    free(hud->smooth_dens);
    free(hud->smooth_speed);
    memset(hud, 0, sizeof(*hud));
}

void fluid_hud_reset_smoothing(FluidHudState *hud)
{
    if (!hud || !hud->smooth_dens || !hud->smooth_speed) return;
    const size_t n = (size_t)hud->smooth_cols * (size_t)hud->smooth_rows;
    memset(hud->smooth_dens, 0, n * sizeof(float));
    memset(hud->smooth_speed, 0, n * sizeof(float));
}

static bool ensure_smooth_buffers(FluidHudState *hud, int cols, int rows)
{
    const int needed = cols * rows;
    if (hud->smooth_cols == cols && hud->smooth_rows == rows && hud->smooth_dens && hud->smooth_speed) {
        return true;
    }

    const int old_cols = hud->smooth_cols;
    const int old_rows = hud->smooth_rows;
    const bool had_old = (old_cols > 1 && old_rows > 1 && hud->smooth_dens && hud->smooth_speed);

    /* Bilinearly resample existing smooth buffers into new grid size so water NEVER blinks */
    float *new_d = (float *)calloc((size_t)needed, sizeof(float));
    float *new_s = (float *)calloc((size_t)needed, sizeof(float));
    if (!new_d || !new_s) {
        free(new_d);
        free(new_s);
        return false;
    }

    if (had_old) {
        const float sx = (float)old_cols / (float)cols;
        const float sy = (float)old_rows / (float)rows;
        for (int r = 0; r < rows; r++) {
            const float oy = ((float)r + 0.5f) * sy;
            const int row = r * cols;
            for (int c = 0; c < cols; c++) {
                const float ox = ((float)c + 0.5f) * sx;
                new_d[row + c] = sample_field_bilinear(hud->smooth_dens, old_cols, old_rows, ox, oy);
                new_s[row + c] = sample_field_bilinear(hud->smooth_speed, old_cols, old_rows, ox, oy);
            }
        }
    }

    free(hud->smooth_dens);
    free(hud->smooth_speed);
    hud->smooth_dens = new_d;
    hud->smooth_speed = new_s;
    hud->smooth_cols = cols;
    hud->smooth_rows = rows;
    hud->smooth_cap = needed;
    return true;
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

void fluid_hud_handle_input(FluidHudState *hud, FluidSim *sim, AppSettings *settings,
                            const AsciiGrid *grid, bool menu_is_open,
                            bool hero_prompt_hovered, float dt)
{
    if (!hud || !sim || !settings || !grid) return;

    if (menu_is_open) {
        hud->prev_mouse_valid = false;
        return;
    }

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
    if (IsKeyPressed(KEY_F)) {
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
        int next_scale = settings->cell_scale + scale_delta;
        if (next_scale < 12) next_scale = 12;
        if (next_scale > 30) next_scale = 30;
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

    const Vector2 mpos = GetMousePosition();
    int mc = -1, mr = -1;
    const bool on_grid = ascii_grid_screen_to_cell(grid, mpos, &mc, &mr);

    if (on_grid && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (handle_toolbar_click(hud, settings, grid, mc, mr)) {
            hud->prev_mouse_valid = false;
            return;
        }
    }

    const bool on_hud = (settings->sim_hud_toolbar && on_grid && mr == grid->rows - 1);
    if (on_hud || hero_prompt_hovered) {
        hud->prev_mouse_valid = false;
        return;
    }

    const float norm_x = (mpos.x - grid->origin_x) / ((float)grid->cols * grid->cell_w);
    const float norm_y = (mpos.y - grid->origin_y) / ((float)grid->rows * grid->cell_h);
    const float gx = norm_x * (float)sim->nx;
    const float gy = norm_y * (float)sim->ny;

    const bool ldown = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    const bool rdown = IsMouseButtonDown(MOUSE_BUTTON_RIGHT);

    if (ldown || rdown) {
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
                const int steps = (int)ceilf(dist / fmaxf(radius * 0.4f, 0.5f));
                const int clamped = (steps < 1) ? 1 : ((steps > 24) ? 24 : steps);
                for (int s = 1; s <= clamped; s++) {
                    const float t = (float)s / (float)clamped;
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
                if (mag < 2.0f) {
                    dvy = -12.0f;
                }
                fluid_sim_apply_stir(sim, gx, gy, dvx, dvy, r);
            } else if (hud->active_tool == SIM_TOOL_WALL || hud->active_tool == SIM_TOOL_ERASE) {
                const bool erase = (hud->active_tool == SIM_TOOL_ERASE);
                const float radius = (float)sim->ny * 0.032f;
                fluid_sim_paint_wall(sim, gx, gy, radius, erase);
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
    } else {
        hud->prev_mouse_valid = false;
    }
}

static int velocity_arrow_glyph(float vx, float vy, bool unicode)
{
    const float angle = atan2f(vy, vx);
    int oct = (int)floorf((angle + 3.14159265f + 0.392699f) / 0.785398f) & 7;
    if (unicode) {
        static const int k_u[8] = {
            0x2190, '\\', 0x2191, '/', 0x2192, '\\', 0x2193, '/'
        };
        return k_u[oct];
    }
    static const int k_a[8] = { '<', '\\', '^', '/', '>', '\\', 'v', '/' };
    return k_a[oct];
}

static Color water_gradient_color(const ThemePalette *palette, float dens_n, float spd_n, bool is_crest)
{
    /* Calm, cohesive gradient from light crest -> mid water -> deep pool */
    Color fg;
    if (dens_n < 0.45f) {
        fg = lerp_color(palette->water_crest, palette->water_mid, dens_n / 0.45f);
    } else {
        fg = lerp_color(palette->water_mid, palette->water_deep, (dens_n - 0.45f) / 0.55f);
    }
    if (is_crest && spd_n > 0.25f) {
        const float foam_t = clamp01((spd_n - 0.25f) * 0.9f);
        fg = lerp_color(fg, palette->water_foam, foam_t * 0.75f);
    }
    return fg;
}

void fluid_render_to_grid(FluidHudState *hud, AsciiGrid *grid, const FluidSim *sim,
                          const AppSettings *settings, const ThemePalette *palette,
                          const GlyphSet *glyphs, float dt)
{
    if (!hud || !grid || !sim || !settings || !palette || !glyphs) return;

    const bool use_unicode = (settings->charset == CHARSET_UNICODE);
    const int cols = grid->cols;
    const int rows = grid->rows;
    const int bottom_limit = settings->sim_hud_toolbar ? (rows - 1) : rows;
    const int snx = sim->nx;
    const int sny = sim->ny;
    const int snxp = snx + 1;
    const float inv_cols = 1.0f / (float)cols;
    const float inv_rows = 1.0f / (float)rows;
    const float speed_scale = 1.0f / fmaxf(14.0f, (float)snx * 0.26f);

    if (!ensure_smooth_buffers(hud, cols, rows)) return;

    /* Frame-rate-independent temporal EMA (silky at 280Hz, identical feel at 60Hz) */
    const float safe_dt = (dt > 0.0f && dt < 0.1f) ? dt : (1.0f / 280.0f);
    const float alpha_rise = settings->sim_paused ? 0.0f : (1.0f - expf(-safe_dt * 20.0f));
    const float alpha_fall = settings->sim_paused ? 0.0f : (1.0f - expf(-safe_dt * 11.0f));

    const float *s_dens = sim->density;
    const float *s_wall = sim->user_wall_sdf;
    const float *s_u = sim->u;
    const float *s_v = sim->v;
    const float *s_vort = sim->vorticity;
    const float *s_press = sim->pressure;

    /* Pass 1: Spatial bilinear + 5-tap smooth filter & temporal EMA */
    const float step_x = (float)snx * inv_cols;
    const float step_y = (float)sny * inv_rows;

    for (int r = 0; r < bottom_limit; r++) {
        const float gy = ((float)r + 0.5f) * step_y;
        int j0 = (int)gy;
        if (j0 < 0) j0 = 0;
        if (j0 >= sny) j0 = sny - 1;
        const int row_u = j0 * snxp;
        const int row_v0 = j0 * snx;
        const int row_v1 = (j0 + 1) * snx;
        const int grow = r * cols;

        for (int c = 0; c < cols; c++) {
            const float gx = ((float)c + 0.5f) * step_x;
            const float d_c = sample_field_bilinear(s_dens, snx, sny, gx, gy);
            const float d_l = sample_field_bilinear(s_dens, snx, sny, gx - 0.65f, gy);
            const float d_r = sample_field_bilinear(s_dens, snx, sny, gx + 0.65f, gy);
            const float d_u = sample_field_bilinear(s_dens, snx, sny, gx, gy - 0.65f);
            const float d_d = sample_field_bilinear(s_dens, snx, sny, gx, gy + 0.65f);
            const float target_d = 0.50f * d_c + 0.125f * (d_l + d_r + d_u + d_d);

            const int gidx = grow + c;
            const float prev_d = hud->smooth_dens[gidx];
            const float a = (target_d > prev_d) ? alpha_rise : alpha_fall;
            float next_d = prev_d + (target_d - prev_d) * a;
            if (next_d < 0.015f) next_d = 0.0f;
            hud->smooth_dens[gidx] = next_d;

            int i0 = (int)gx;
            if (i0 < 0) i0 = 0;
            if (i0 >= snx) i0 = snx - 1;
            const float vx = 0.5f * (s_u[row_u + i0] + s_u[row_u + i0 + 1]);
            const float vy = 0.5f * (s_v[row_v0 + i0] + s_v[row_v1 + i0]);
            const float target_spd = clamp01(sqrtf(vx * vx + vy * vy) * speed_scale);
            hud->smooth_speed[gidx] += (target_spd - hud->smooth_speed[gidx]) * alpha_fall;
        }
    }

    /* 14-step perceptually ordered pure 7-bit ASCII ink-density ramp */
    static const char k_tonal_ascii[14] = {
        '.', ',', ':', ';', '-', '~', '=', '+', '*', 'o', 'O', '#', '%', '@'
    };
    static const char k_halftone_ascii[6] = {
        '.', ':', '-', '=', '+', '#'
    };
    static const int k_halftone_unicode[5] = {
        0x00B7, 0x2591, 0x2592, 0x2593, 0x2588 /* · ░ ▒ ▓ █ */
    };
    static const int k_braille_bits[8] = {
        0x01, 0x02, 0x04, 0x40, /* left column rows 0..3 */
        0x08, 0x10, 0x20, 0x80  /* right column rows 0..3 */
    };

    /* Pass 2: Render smooth fluid & walls onto the 2D ASCII cell grid */
    for (int r = 0; r < bottom_limit; r++) {
        const float gy = ((float)r + 0.5f) * step_y;
        int j0 = (int)gy;
        if (j0 < 0) j0 = 0;
        if (j0 >= sny) j0 = sny - 1;
        const int row_s = j0 * snx;
        const int row_u = j0 * snxp;
        const int row_v0 = j0 * snx;
        const int row_v1 = (j0 + 1) * snx;
        const int grow = r * cols;
        const int grow_up = (r > 0) ? (r - 1) * cols : 0;
        const int grow_dn = (r + 1 < bottom_limit) ? (r + 1) * cols : grow;

        for (int c = 0; c < cols; c++) {
            const float gx = ((float)c + 0.5f) * step_x;
            int i0 = (int)gx;
            if (i0 < 0) i0 = 0;
            if (i0 >= snx) i0 = snx - 1;

            const int sidx = row_s + i0;
            const int gidx = grow + c;
            const Color cell_bg = grid->cells[gidx].bg;

            /* 1. Sculpted user walls keep raised drop shadows */
            const float user_wall = s_wall[sidx];
            if (user_wall <= 0.0f) {
                const bool edge = (user_wall > -1.0f);
                const int wcp = use_unicode
                    ? (edge ? glyphs->shade_heavy : glyphs->block_full)
                    : (edge ? '+' : '#');
                const Color wfg = edge ? palette->accent : palette->wall_fg;
                ascii_grid_set(grid, c, r, wcp, wfg, cell_bg, CELL_FLAG_RAISED);
                continue;
            }

            const float dens = hud->smooth_dens[gidx];
            const float spd_n = hud->smooth_speed[gidx];

            if (settings->sim_viz == SIM_VIZ_SURFACE_FOAM) {
                if (settings->sim_palette == SIM_PALETTE_BRAILLE) {
                    if (dens < 0.03f) continue;

                    const float base_x = (float)c * step_x;
                    const float base_y = (float)r * step_y;
                    int bits = 0;
                    for (int bc = 0; bc < 2; bc++) {
                        const float sub_x = base_x + ((float)bc + 0.5f) * (step_x * 0.5f);
                        for (int br = 0; br < 4; br++) {
                            const float sub_y = base_y + ((float)br + 0.5f) * (step_y * 0.25f);
                            const float sd = sample_field_bilinear(s_dens, snx, sny, sub_x, sub_y);
                            /* Blend instantaneous sub-cell sample with smooth cell density to prevent 280Hz sparkle */
                            if (0.55f * sd + 0.45f * dens >= 0.24f) {
                                bits |= k_braille_bits[bc * 4 + br];
                            }
                        }
                    }
                    if (bits == 0) continue;

                    const float dens_above = hud->smooth_dens[grow_up + c];
                    const bool is_crest = (dens_above < 0.22f);
                    const float dens_n = clamp01((dens - 0.06f) / 1.05f);
                    const Color fg = water_gradient_color(palette, dens_n, spd_n, is_crest);
                    ascii_grid_set(grid, c, r, 0x2800 | bits, fg, cell_bg, CELL_FLAG_NONE);
                    continue;
                }

                if (dens < 0.07f) continue;

                const float dens_above = hud->smooth_dens[grow_up + c];
                const bool is_crest = (dens_above < 0.20f);
                const float dens_n = clamp01((dens - 0.07f) / 1.08f);
                const Color fg = water_gradient_color(palette, dens_n, spd_n, is_crest);
                int cp = '.';

                if (settings->sim_palette == SIM_PALETTE_TONAL_ASCII) {
                    int idx = (int)(dens_n * 13.99f);
                    if (idx < 0) idx = 0;
                    if (idx > 13) idx = 13;
                    cp = (int)k_tonal_ascii[idx];
                } else if (settings->sim_palette == SIM_PALETTE_HALFTONE) {
                    if (use_unicode) {
                        int idx = (int)(dens_n * 4.99f);
                        if (idx < 0) idx = 0;
                        if (idx > 4) idx = 4;
                        cp = k_halftone_unicode[idx];
                    } else {
                        int idx = (int)(dens_n * 5.99f);
                        if (idx < 0) idx = 0;
                        if (idx > 5) idx = 5;
                        cp = (int)k_halftone_ascii[idx];
                    }
                } else {
                    /* SIM_PALETTE_CONTOUR: smooth slope strokes on surface + serene body */
                    if (is_crest) {
                        const int cl = (c > 0) ? c - 1 : 0;
                        const int cr = (c + 1 < cols) ? c + 1 : cols - 1;
                        const float ddx = hud->smooth_dens[grow + cr] - hud->smooth_dens[grow + cl];
                        const float ddy = hud->smooth_dens[grow_dn + c] - dens_above;
                        if (ddx > 0.14f && ddy > 0.05f) {
                            cp = '/';
                        } else if (ddx < -0.14f && ddy > 0.05f) {
                            cp = '\\';
                        } else if (dens < 0.22f) {
                            cp = '.';
                        } else if (spd_n > 0.35f) {
                            cp = use_unicode ? 0x2248 : '~';
                        } else {
                            cp = (dens < 0.45f) ? '-' : '_';
                        }
                    } else {
                        if (use_unicode) {
                            if (dens_n < 0.35f) cp = glyphs->shade_light;
                            else if (dens_n < 0.70f) cp = glyphs->shade_med;
                            else cp = glyphs->shade_heavy;
                        } else {
                            if (dens_n < 0.30f) cp = ':';
                            else if (dens_n < 0.60f) cp = '-';
                            else if (dens_n < 0.85f) cp = '=';
                            else cp = '#';
                        }
                    }
                }

                /* Flat, calm water: no popping drop shadows on liquid cells */
                ascii_grid_set(grid, c, r, cp, fg, cell_bg, CELL_FLAG_NONE);
            } else if (settings->sim_viz == SIM_VIZ_VELOCITY_FLOW) {
                if (dens < 0.08f) continue;
                const float vx = 0.5f * (s_u[row_u + i0] + s_u[row_u + i0 + 1]);
                const float vy = 0.5f * (s_v[row_v0 + i0] + s_v[row_v1 + i0]);
                const int cp = (spd_n < 0.08f)
                    ? (use_unicode ? 0x00B7 : '.')
                    : velocity_arrow_glyph(vx, vy, use_unicode);
                Color fg = lerp_color(palette->water_deep, palette->water_crest, clamp01(spd_n * 1.3f));
                if (spd_n > 0.7f) {
                    fg = lerp_color(fg, palette->water_foam, (spd_n - 0.7f) / 0.3f);
                }
                ascii_grid_set(grid, c, r, cp, fg, cell_bg, CELL_FLAG_NONE);
            } else {
                if (dens < 0.08f) continue;
                const float vort = s_vort[sidx];
                const float press = s_press[sidx];
                const float av = fabsf(vort) * 0.08f;
                const float ap = clamp01(fabsf(press) * 0.004f);
                Color fg;
                int cp;
                if (av > 0.18f) {
                    const Color cw_col = { 255, 138, 102, 255 };
                    const Color ccw_col = palette->accent;
                    fg = lerp_color(palette->text_muted, (vort > 0.0f) ? cw_col : ccw_col, clamp01(av));
                    cp = (av > 0.65f) ? (use_unicode ? glyphs->shade_heavy : '@')
                                      : ((vort > 0.0f) ? '+' : '-');
                } else {
                    fg = lerp_color(palette->water_deep, palette->water_foam, ap);
                    cp = (ap > 0.55f) ? (use_unicode ? glyphs->block_full : '#')
                                      : (use_unicode ? glyphs->shade_light : ':');
                }
                ascii_grid_set(grid, c, r, cp, fg, cell_bg, CELL_FLAG_NONE);
            }
        }
    }

    /* Draw ASCII spigot nozzle graphic for active emitter presets */
    if (settings->sim_spigot_flow > 0) {
        if (settings->sim_preset == SIM_PRESET_LOGO_WATERFALL) {
            const char *nozzle = use_unicode ? "╚═╦═╝" : "+===+";
            const int nw = GetCodepointCount(nozzle);
            ascii_grid_put_str(grid, (cols - nw) / 2, 0, nozzle,
                               palette->accent_text, palette->accent, CELL_FLAG_NONE);
        } else if (settings->sim_preset == SIM_PRESET_TWIN_JETS) {
            const int jr = (int)((float)rows * 0.38f);
            ascii_grid_put_str(grid, 0, jr, use_unicode ? "═►" : "=>",
                               palette->accent_text, palette->accent, CELL_FLAG_NONE);
            ascii_grid_put_str(grid, cols - 2, jr, use_unicode ? "◄═" : "<=",
                               palette->accent_text, palette->accent, CELL_FLAG_NONE);
        }
    }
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
#ifdef PLATFORM_WEB
    snprintf(stats, sizeof(stats), " %3d FPS | %.2fms SIM | %.2fms CPU | %.1fk P | [B:%s]%s ",
             current_fps,
             hud->smoothed_sim_ms,
             hud->smoothed_rend_ms,
             (double)sim->num_particles / 1000.0,
             sim_palette_name(settings->sim_palette),
             settings->sim_paused ? " [PAUSED]" : "");
#else
    snprintf(stats, sizeof(stats), " %3d FPS | %.2fms SIM | %.2fms CPU | %.1fk P | [B:%s] [F:%s]%s ",
             current_fps,
             hud->smoothed_sim_ms,
             hud->smoothed_rend_ms,
             (double)sim->num_particles / 1000.0,
             sim_palette_name(settings->sim_palette),
             hud->vsync_enabled ? "VSYNC" : "UNCAP",
             settings->sim_paused ? " [PAUSED]" : "");
#endif
    const int sw = (int)strlen(stats);
    const int sx = grid->cols - sw;
    if (sx > x) {
        ascii_grid_put_str(grid, sx, y, stats, palette->accent_text, palette->accent, CELL_FLAG_NONE);
    }
}
