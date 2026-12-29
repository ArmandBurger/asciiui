#include "fluid_render.h"
#include "util.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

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

    const float fx = util_clamp01(sx - (float)i0);
    const float fy = util_clamp01(sy - (float)j0);
    const int idx = j0 * nx + i0;

    const float a = field[idx] + (field[idx + 1] - field[idx]) * fx;
    const float b = field[idx + nx] + (field[idx + nx + 1] - field[idx + nx]) * fx;
    return a + (b - a) * fy;
}

void fluid_render_init(FluidRenderState *state)
{
    if (!state) return;
    memset(state, 0, sizeof(*state));
}

void fluid_render_free(FluidRenderState *state)
{
    if (!state) return;
    free(state->smooth_dens);
    free(state->smooth_speed);
    memset(state, 0, sizeof(*state));
}

void fluid_render_reset_smoothing(FluidRenderState *state)
{
    if (!state || !state->smooth_dens || !state->smooth_speed) return;
    const size_t n = (size_t)state->smooth_cols * (size_t)state->smooth_rows;
    memset(state->smooth_dens, 0, n * sizeof(float));
    memset(state->smooth_speed, 0, n * sizeof(float));
}

static bool ensure_smooth_buffers(FluidRenderState *state, int cols, int rows)
{
    const int needed = cols * rows;
    if (state->smooth_cols == cols && state->smooth_rows == rows &&
        state->smooth_dens && state->smooth_speed) {
        return true;
    }

    const int old_cols = state->smooth_cols;
    const int old_rows = state->smooth_rows;
    const bool had_old = (old_cols > 1 && old_rows > 1 && state->smooth_dens && state->smooth_speed);

    /* Bilinearly resample existing smooth buffers into new grid size so water never blinks */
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
                new_d[row + c] = sample_field_bilinear(state->smooth_dens, old_cols, old_rows, ox, oy);
                new_s[row + c] = sample_field_bilinear(state->smooth_speed, old_cols, old_rows, ox, oy);
            }
        }
    }

    free(state->smooth_dens);
    free(state->smooth_speed);
    state->smooth_dens = new_d;
    state->smooth_speed = new_s;
    state->smooth_cols = cols;
    state->smooth_rows = rows;
    state->smooth_cap = needed;
    return true;
}

static int velocity_arrow_glyph(float vx, float vy, bool unicode)
{
    const float angle = atan2f(vy, vx);
    const int oct = (int)floorf((angle + 3.14159265f + 0.392699f) / 0.785398f) & 7;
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
    Color fg;
    if (dens_n < 0.45f) {
        fg = util_lerp_color(palette->water_crest, palette->water_mid, dens_n / 0.45f);
    } else {
        fg = util_lerp_color(palette->water_mid, palette->water_deep, (dens_n - 0.45f) / 0.55f);
    }
    if (is_crest && spd_n > 0.25f) {
        const float foam_t = util_clamp01((spd_n - 0.25f) * 0.9f);
        fg = util_lerp_color(fg, palette->water_foam, foam_t * 0.75f);
    }
    return fg;
}

void fluid_render_to_grid(FluidRenderState *state, AsciiGrid *grid, const FluidSim *sim,
                          const AppSettings *settings, const ThemePalette *palette,
                          const GlyphSet *glyphs, float dt)
{
    if (!state || !grid || !sim || !settings || !palette || !glyphs) return;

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

    if (!ensure_smooth_buffers(state, cols, rows)) return;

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

    const float step_x = (float)snx * inv_cols;
    const float step_y = (float)sny * inv_rows;

    /* Pass 1: Spatial bilinear + 5-tap smooth filter & temporal EMA */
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
            const float prev_d = state->smooth_dens[gidx];
            const float a = (target_d > prev_d) ? alpha_rise : alpha_fall;
            float next_d = prev_d + (target_d - prev_d) * a;
            if (next_d < 0.015f) next_d = 0.0f;
            state->smooth_dens[gidx] = next_d;

            int i0 = (int)gx;
            if (i0 < 0) i0 = 0;
            if (i0 >= snx) i0 = snx - 1;
            const float vx = 0.5f * (s_u[row_u + i0] + s_u[row_u + i0 + 1]);
            const float vy = 0.5f * (s_v[row_v0 + i0] + s_v[row_v1 + i0]);
            const float target_spd = util_clamp01(sqrtf(vx * vx + vy * vy) * speed_scale);
            state->smooth_speed[gidx] += (target_spd - state->smooth_speed[gidx]) * alpha_fall;
        }
    }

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

            const float dens = state->smooth_dens[gidx];
            const float spd_n = state->smooth_speed[gidx];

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
                            if (0.55f * sd + 0.45f * dens >= 0.24f) {
                                bits |= k_braille_bits[bc * 4 + br];
                            }
                        }
                    }
                    if (bits == 0) continue;

                    const float dens_above = state->smooth_dens[grow_up + c];
                    const bool is_crest = (dens_above < 0.22f);
                    const float dens_n = util_clamp01((dens - 0.06f) / 1.05f);
                    const Color fg = water_gradient_color(palette, dens_n, spd_n, is_crest);
                    ascii_grid_set(grid, c, r, 0x2800 | bits, fg, cell_bg, CELL_FLAG_NONE);
                    continue;
                }

                if (dens < 0.07f) continue;

                const float dens_above = state->smooth_dens[grow_up + c];
                const bool is_crest = (dens_above < 0.20f);
                const float dens_n = util_clamp01((dens - 0.07f) / 1.08f);
                const Color fg = water_gradient_color(palette, dens_n, spd_n, is_crest);
                int cp = '.';

                if (settings->sim_palette == SIM_PALETTE_TONAL_ASCII) {
                    const int idx = util_clamp_int((int)(dens_n * 13.99f), 0, 13);
                    cp = (int)k_tonal_ascii[idx];
                } else if (settings->sim_palette == SIM_PALETTE_HALFTONE) {
                    if (use_unicode) {
                        const int idx = util_clamp_int((int)(dens_n * 4.99f), 0, 4);
                        cp = k_halftone_unicode[idx];
                    } else {
                        const int idx = util_clamp_int((int)(dens_n * 5.99f), 0, 5);
                        cp = (int)k_halftone_ascii[idx];
                    }
                } else {
                    if (is_crest) {
                        const int cl = (c > 0) ? c - 1 : 0;
                        const int cr = (c + 1 < cols) ? c + 1 : cols - 1;
                        const float ddx = state->smooth_dens[grow + cr] - state->smooth_dens[grow + cl];
                        const float ddy = state->smooth_dens[grow_dn + c] - dens_above;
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

                ascii_grid_set(grid, c, r, cp, fg, cell_bg, CELL_FLAG_NONE);
            } else if (settings->sim_viz == SIM_VIZ_VELOCITY_FLOW) {
                if (dens < 0.08f) continue;
                const float vx = 0.5f * (s_u[row_u + i0] + s_u[row_u + i0 + 1]);
                const float vy = 0.5f * (s_v[row_v0 + i0] + s_v[row_v1 + i0]);
                const int cp = (spd_n < 0.08f)
                    ? (use_unicode ? 0x00B7 : '.')
                    : velocity_arrow_glyph(vx, vy, use_unicode);
                Color fg = util_lerp_color(palette->water_deep, palette->water_crest, util_clamp01(spd_n * 1.3f));
                if (spd_n > 0.7f) {
                    fg = util_lerp_color(fg, palette->water_foam, (spd_n - 0.7f) / 0.3f);
                }
                ascii_grid_set(grid, c, r, cp, fg, cell_bg, CELL_FLAG_NONE);
            } else {
                if (dens < 0.08f) continue;
                const float vort = s_vort[sidx];
                const float press = s_press[sidx];
                const float av = fabsf(vort) * 0.08f;
                const float ap = util_clamp01(fabsf(press) * 0.004f);
                Color fg;
                int cp;
                if (av > 0.18f) {
                    const Color cw_col = { 255, 138, 102, 255 };
                    const Color ccw_col = palette->accent;
                    fg = util_lerp_color(palette->text_muted, (vort > 0.0f) ? cw_col : ccw_col, util_clamp01(av));
                    cp = (av > 0.65f) ? (use_unicode ? glyphs->shade_heavy : '@')
                                      : ((vort > 0.0f) ? '+' : '-');
                } else {
                    fg = util_lerp_color(palette->water_deep, palette->water_foam, ap);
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
