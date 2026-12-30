#include "fluid_render.h"
#include "util.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if defined(__wasm_simd128__)
#include <wasm_simd128.h>
#endif

static inline void bilinear_axis(float coord, int limit, int *out_i0, float *out_f)
{
    const float s = coord - 0.5f;
    int i0 = (int)floorf(s);
    if (i0 < 0) i0 = 0;
    if (i0 > limit - 2) i0 = limit - 2;
    *out_i0 = i0;
    *out_f = util_clamp01(s - (float)i0);
}

static inline float sample_row_bilinear(const float *restrict r0, const float *restrict r1,
                                        int i0, float fx, float fy)
{
    const float a = r0[i0] + (r0[i0 + 1] - r0[i0]) * fx;
    const float b = r1[i0] + (r1[i0 + 1] - r1[i0]) * fx;
    return a + (b - a) * fy;
}

static inline float sample_field_bilinear(const float *restrict field, int nx, int ny, float gx, float gy)
{
    int i0, j0;
    float fx, fy;
    bilinear_axis(gx, nx, &i0, &fx);
    bilinear_axis(gy, ny, &j0, &fy);
    const float *r0 = field + j0 * nx;
    return sample_row_bilinear(r0, r0 + nx, i0, fx, fy);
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
    free(state->col_lut);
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

static bool ensure_col_lut(FluidRenderState *state, int cols, int snx)
{
    if (state->col_lut && state->lut_cols == cols && state->lut_snx == snx) {
        return true;
    }
    FluidColLut *lut = (FluidColLut *)realloc(state->col_lut, (size_t)cols * sizeof(FluidColLut));
    if (!lut) return false;
    state->col_lut = lut;
    state->lut_cols = cols;
    state->lut_snx = snx;

    const float step_x = (float)snx / (float)cols;
    for (int c = 0; c < cols; c++) {
        const float gx = ((float)c + 0.5f) * step_x;
        const float base_x = (float)c * step_x;
        bilinear_axis(gx, snx, &lut[c].i0_c, &lut[c].fx_c);
        bilinear_axis(gx - 0.65f, snx, &lut[c].i0_l, &lut[c].fx_l);
        bilinear_axis(gx + 0.65f, snx, &lut[c].i0_r, &lut[c].fx_r);
        bilinear_axis(base_x + step_x * 0.25f, snx, &lut[c].i0_br0, &lut[c].fx_br0);
        bilinear_axis(base_x + step_x * 0.75f, snx, &lut[c].i0_br1, &lut[c].fx_br1);
        int i0 = (int)gx;
        if (i0 < 0) i0 = 0;
        if (i0 >= snx) i0 = snx - 1;
        lut[c].cell_i0 = i0;
    }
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

static inline bool cell_is_crest(const float *smooth_dens, int cols, int bottom_limit,
                                 int c, int r, int grow, int grow_up, int grow_dn,
                                 SimGravityDir dir, float thresh)
{
    switch (dir) {
        case SIM_GRAV_DIR_TOP:
            return (r + 1 < bottom_limit) ? (smooth_dens[grow_dn + c] < thresh) : true;
        case SIM_GRAV_DIR_LEFT:
            return (c + 1 < cols) ? (smooth_dens[grow + c + 1] < thresh) : true;
        case SIM_GRAV_DIR_RIGHT:
            return (c > 0) ? (smooth_dens[grow + c - 1] < thresh) : true;
        case SIM_GRAV_DIR_POINT:
        case SIM_GRAV_DIR_TILT: {
            const float du = (r > 0) ? smooth_dens[grow_up + c] : 0.0f;
            const float dd = (r + 1 < bottom_limit) ? smooth_dens[grow_dn + c] : 0.0f;
            const float dl = (c > 0) ? smooth_dens[grow + c - 1] : 0.0f;
            const float dr = (c + 1 < cols) ? smooth_dens[grow + c + 1] : 0.0f;
            return (du < thresh || dd < thresh || dl < thresh || dr < thresh);
        }
        case SIM_GRAV_DIR_BOTTOM:
        default:
            return (r > 0) ? (smooth_dens[grow_up + c] < thresh) : true;
    }
}

void fluid_render_to_grid(FluidRenderState *state, AsciiGrid *grid, const FluidWorld *sim,
                          const AppSettings *settings, const ThemePalette *palette,
                          const GlyphSet *glyphs, const FluidCursorPreview *preview, float dt)
{
    if (!state || !grid || !sim || !sim->sim || !settings || !palette || !glyphs) return;

    const AsimView sv = asim_view(sim->sim);
    const bool use_unicode = (settings->charset == CHARSET_UNICODE);
    const int cols = grid->cols;
    const int rows = grid->rows;
    const int bottom_limit = rows;
    const int snx = sv.nx;
    const int sny = sv.ny;
    const int snxp = snx + 1;
    const float inv_rows = 1.0f / (float)rows;
    const float speed_scale = 1.0f / fmaxf(14.0f, fmaxf((float)snx, (float)sny) * 0.26f);

    if (!ensure_smooth_buffers(state, cols, rows)) return;
    if (!ensure_col_lut(state, cols, snx)) return;
    const FluidColLut *restrict col_lut = state->col_lut;

    /* Frame-rate-independent temporal EMA (silky at 280Hz, identical feel at 60Hz) */
    const float safe_dt = (dt <= 0.0f) ? (1.0f / 60.0f) : fminf(dt, 0.1f);
    const float alpha_rise = settings->sim_paused ? 0.0f : (1.0f - expf(-safe_dt * 20.0f));
    const float alpha_fall = settings->sim_paused ? 0.0f : (1.0f - expf(-safe_dt * 11.0f));

    const float *restrict s_dens = sv.density;
    const float *restrict s_wall = sv.user_wall_sdf;
    const float *restrict s_u = sv.u;
    const float *restrict s_v = sv.v;
    const float *restrict s_vort = sv.vorticity;
    const float *restrict s_press = sv.pressure;
    const float *restrict s_foam = sv.impact_foam;
    float *restrict smooth_d = state->smooth_dens;
    float *restrict smooth_s = state->smooth_speed;

    const float step_y = (float)sny * inv_rows;

    /* Pass 1: Spatial bilinear + 5-tap smooth filter & temporal EMA
     * (Hoist all 3 row bilinear indices outside the inner column loop) */
    for (int r = 0; r < bottom_limit; r++) {
        const float gy = ((float)r + 0.5f) * step_y;
        int j0 = (int)gy;
        if (j0 < 0) j0 = 0;
        if (j0 >= sny) j0 = sny - 1;
        const int row_u = j0 * snxp;
        const int row_v0 = j0 * snx;
        const int row_v1 = (j0 + 1) * snx;
        const int grow = r * cols;

        int jy_c, jy_u, jy_d;
        float fy_c, fy_u, fy_d;
        bilinear_axis(gy, sny, &jy_c, &fy_c);
        bilinear_axis(gy - 0.65f, sny, &jy_u, &fy_u);
        bilinear_axis(gy + 0.65f, sny, &jy_d, &fy_d);
        const float *restrict rc0 = s_dens + jy_c * snx;
        const float *restrict rc1 = rc0 + snx;
        const float *restrict ru0 = s_dens + jy_u * snx;
        const float *restrict ru1 = ru0 + snx;
        const float *restrict rd0 = s_dens + jy_d * snx;
        const float *restrict rd1 = rd0 + snx;

        for (int c = 0; c < cols; c++) {
            const FluidColLut *lut_c = &col_lut[c];
            const float d_c = sample_row_bilinear(rc0, rc1, lut_c->i0_c, lut_c->fx_c, fy_c);
            const float d_l = sample_row_bilinear(rc0, rc1, lut_c->i0_l, lut_c->fx_l, fy_c);
            const float d_r = sample_row_bilinear(rc0, rc1, lut_c->i0_r, lut_c->fx_r, fy_c);
            const float d_u = sample_row_bilinear(ru0, ru1, lut_c->i0_c, lut_c->fx_c, fy_u);
            const float d_d = sample_row_bilinear(rd0, rd1, lut_c->i0_c, lut_c->fx_c, fy_d);
            const float target_d = 0.50f * d_c + 0.125f * (d_l + d_r + d_u + d_d);

            const int gidx = grow + c;
            const float prev_d = smooth_d[gidx];
            if (target_d == 0.0f && prev_d == 0.0f) {
                smooth_s[gidx] = 0.0f;
                continue;
            }
            const float a = (target_d > prev_d) ? alpha_rise : alpha_fall;
            float next_d = prev_d + (target_d - prev_d) * a;
            if (target_d < 0.015f && next_d < 0.015f) next_d = 0.0f;
            smooth_d[gidx] = next_d;

            const int i0 = lut_c->cell_i0;
            const float vx = 0.5f * (s_u[row_u + i0] + s_u[row_u + i0 + 1]);
            const float vy = 0.5f * (s_v[row_v0 + i0] + s_v[row_v1 + i0]);
            const float target_spd = util_clamp01(sqrtf(vx * vx + vy * vy) * speed_scale);
            smooth_s[gidx] += (target_spd - smooth_s[gidx]) * alpha_fall;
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

        /* Precompute the 4 Braille sub-row bilinear slices once per screen row */
        const float *restrict br_r0[4];
        const float *restrict br_r1[4];
        float br_fy[4];
        const float base_y = (float)r * step_y;
        const float sub_step_y = step_y * 0.25f;
        for (int br = 0; br < 4; br++) {
            int bj0;
            bilinear_axis(base_y + ((float)br + 0.5f) * sub_step_y, sny, &bj0, &br_fy[br]);
            br_r0[br] = s_dens + bj0 * snx;
            br_r1[br] = br_r0[br] + snx;
        }
        int foam_j0;
        float foam_fy;
        bilinear_axis(gy, sny, &foam_j0, &foam_fy);
        const float *restrict fm_r0 = s_foam ? (s_foam + foam_j0 * snx) : NULL;
        const float *restrict fm_r1 = fm_r0 ? (fm_r0 + snx) : NULL;

        for (int c = 0; c < cols; c++) {
            const FluidColLut *lut_c = &col_lut[c];
            const int i0 = lut_c->cell_i0;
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

            const float dens = smooth_d[gidx];
            const float spd_n = smooth_s[gidx];
            float foam = 0.0f;
            if (fm_r0 && s_foam[sidx] > 0.05f) {
                foam = sample_row_bilinear(fm_r0, fm_r1, lut_c->i0_c, lut_c->fx_c, foam_fy);
            }

            if (settings->sim_viz == SIM_VIZ_SURFACE_FOAM) {
                /* High-impact spray / splash foam highlights on free crests & collisions */
                if (foam > 0.36f && dens < 0.72f) {
                    const int fcp = (foam > 0.74f)
                        ? '*'
                        : ((foam > 0.54f) ? (use_unicode ? 0x00B0 : 'o')
                                          : (use_unicode ? 0x00B7 : '.'));
                    const Color ffg = util_lerp_color(palette->water_crest, palette->water_foam,
                                                      util_clamp01((foam - 0.30f) * 1.4f));
                    ascii_grid_set(grid, c, r, fcp, ffg, cell_bg, CELL_FLAG_RAISED);
                    continue;
                }

                if (settings->sim_palette == SIM_PALETTE_BRAILLE) {
                    if (dens < 0.03f) continue;

                    const float thresh = (0.24f - 0.45f * dens) * (1.0f / 0.55f);
                    const int bi0 = lut_c->i0_br0;
                    const float bfx0 = lut_c->fx_br0;
                    const int bi1 = lut_c->i0_br1;
                    const float bfx1 = lut_c->fx_br1;
                    int bits = 0;
                    if (sample_row_bilinear(br_r0[0], br_r1[0], bi0, bfx0, br_fy[0]) >= thresh) bits |= k_braille_bits[0];
                    if (sample_row_bilinear(br_r0[1], br_r1[1], bi0, bfx0, br_fy[1]) >= thresh) bits |= k_braille_bits[1];
                    if (sample_row_bilinear(br_r0[2], br_r1[2], bi0, bfx0, br_fy[2]) >= thresh) bits |= k_braille_bits[2];
                    if (sample_row_bilinear(br_r0[3], br_r1[3], bi0, bfx0, br_fy[3]) >= thresh) bits |= k_braille_bits[3];
                    if (sample_row_bilinear(br_r0[0], br_r1[0], bi1, bfx1, br_fy[0]) >= thresh) bits |= k_braille_bits[4];
                    if (sample_row_bilinear(br_r0[1], br_r1[1], bi1, bfx1, br_fy[1]) >= thresh) bits |= k_braille_bits[5];
                    if (sample_row_bilinear(br_r0[2], br_r1[2], bi1, bfx1, br_fy[2]) >= thresh) bits |= k_braille_bits[6];
                    if (sample_row_bilinear(br_r0[3], br_r1[3], bi1, bfx1, br_fy[3]) >= thresh) bits |= k_braille_bits[7];
                    if (bits == 0) continue;

                    const bool is_crest = cell_is_crest(state->smooth_dens, cols, bottom_limit,
                                                        c, r, grow, grow_up, grow_dn,
                                                        settings->sim_gravity_dir, 0.22f);
                    const float dens_n = util_clamp01((dens - 0.06f) / 1.05f);
                    const Color fg = water_gradient_color(palette, dens_n, spd_n, is_crest);
                    ascii_grid_set(grid, c, r, 0x2800 | bits, fg, cell_bg, CELL_FLAG_NONE);
                    continue;
                }

                if (dens < 0.07f) continue;

                const float dens_above = state->smooth_dens[grow_up + c];
                const bool is_crest = cell_is_crest(state->smooth_dens, cols, bottom_limit,
                                                    c, r, grow, grow_up, grow_dn,
                                                    settings->sim_gravity_dir, 0.20f);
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

    /* Draw sparse overlays (nozzles, flow nodes, rigid letters, gravity well, cursor ghost) */
    fluid_render_overlays_to_grid(grid, sim, settings, palette, glyphs, preview);
}

static inline uint32_t pack_rgba_u32(int r, int g, int b, int a)
{
    return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) | ((uint32_t)a << 24);
}

void fluid_render_pack_gpu_field(const FluidWorld *sim, const AppSettings *settings, uint8_t *out_rgba)
{
    if (!sim || !sim->sim || !settings || !out_rgba) return;

    const AsimView sv = asim_view(sim->sim);
    const int snx = sv.nx;
    const int sny = sv.ny;
    const int snxp = snx + 1;
    const float *restrict s_dens = sv.density;
    const float *restrict s_foam = sv.impact_foam;
    uint32_t *restrict dst32 = (uint32_t *)out_rgba;

    const float dens_to_u8 = 255.0f / 1.6f;

    if (settings->sim_viz != SIM_VIZ_VORTICITY_PRESS) {
        const float *restrict s_u = sv.u;
        const float *restrict s_v = sv.v;
        const float speed_scale = 1.0f / fmaxf(14.0f, fmaxf((float)snx, (float)sny) * 0.26f);
        const float vel_to_u8 = 0.5f * 127.0f * speed_scale; /* includes 0.5f MAC face average */

#if defined(__wasm_simd128__)
        const v128_t v_eps = wasm_f32x4_splat(0.001f);
        const v128_t v_feps = wasm_f32x4_splat(0.01f);
        const v128_t v_zero = wasm_f32x4_splat(0.0f);
        const v128_t v_one = wasm_f32x4_splat(1.0f);
        const v128_t v_255 = wasm_f32x4_splat(255.0f);
        const v128_t v_128 = wasm_f32x4_splat(128.0f);
        const v128_t v_dscale = wasm_f32x4_splat(dens_to_u8);
        const v128_t v_vscale = wasm_f32x4_splat(vel_to_u8);
        const v128_t v_air = wasm_i32x4_splat(0x00808000);
#endif

        for (int j = 0; j < sny; j++) {
            const int row = j * snx;
            const int row_u = j * snxp;
            const int row_v1 = row + snx;
            int i = 0;

#if defined(__wasm_simd128__)
            for (; i <= snx - 4; i += 4) {
                const v128_t d = wasm_v128_load(&s_dens[row + i]);
                const v128_t f = s_foam ? wasm_v128_load(&s_foam[row + i]) : v_zero;
                const v128_t wet = wasm_f32x4_gt(d, v_eps);
                const v128_t active = wasm_v128_or(wet, wasm_f32x4_gt(f, v_feps));
                if (!wasm_v128_any_true(active)) {
                    wasm_v128_store(&dst32[row + i], v_air);
                    continue;
                }

                const v128_t u0 = wasm_v128_load(&s_u[row_u + i]);
                const v128_t u1 = wasm_v128_load(&s_u[row_u + i + 1]);
                const v128_t v0 = wasm_v128_load(&s_v[row + i]);
                const v128_t v1 = wasm_v128_load(&s_v[row_v1 + i]);

                const v128_t vx = wasm_v128_and(wasm_f32x4_add(u0, u1), wet);
                const v128_t vy = wasm_v128_and(wasm_f32x4_add(v0, v1), wet);

                const v128_t rf = wasm_f32x4_pmin(wasm_f32x4_pmax(wasm_f32x4_mul(d, v_dscale), v_zero), v_255);
                const v128_t gf = wasm_f32x4_pmin(wasm_f32x4_pmax(wasm_f32x4_add(v_128, wasm_f32x4_mul(vx, v_vscale)), v_one), v_255);
                const v128_t bf = wasm_f32x4_pmin(wasm_f32x4_pmax(wasm_f32x4_add(v_128, wasm_f32x4_mul(vy, v_vscale)), v_one), v_255);
                const v128_t af = wasm_f32x4_pmin(wasm_f32x4_pmax(wasm_f32x4_mul(f, v_255), v_zero), v_255);

                const v128_t ri = wasm_i32x4_trunc_sat_f32x4(rf);
                const v128_t gi = wasm_i32x4_shl(wasm_i32x4_trunc_sat_f32x4(gf), 8);
                const v128_t bi = wasm_i32x4_shl(wasm_i32x4_trunc_sat_f32x4(bf), 16);
                const v128_t ai = wasm_i32x4_shl(wasm_i32x4_trunc_sat_f32x4(af), 24);

                const v128_t rgba = wasm_v128_or(wasm_v128_or(ri, gi), wasm_v128_or(bi, ai));
                wasm_v128_store(&dst32[row + i], rgba);
            }
#endif
            const float *restrict r_dens = s_dens + row;
            const float *restrict r_foam = s_foam ? (s_foam + row) : NULL;
            const float *restrict r_u0 = s_u + row_u;
            const float *restrict r_u1 = r_u0 + 1;
            const float *restrict r_v0 = s_v + row;
            const float *restrict r_v1 = s_v + row_v1;
            uint32_t *restrict r_dst = dst32 + row;

            for (; i < snx; i++) {
                const float d = r_dens[i];
                const float f = r_foam ? r_foam[i] : 0.0f;
                const float wet = (d > 0.001f) ? 1.0f : 0.0f;
                const float ux = (r_u0[i] + r_u1[i]) * wet;
                const float vy = (r_v0[i] + r_v1[i]) * wet;

                float rf = d * dens_to_u8;
                rf = (rf < 0.0f) ? 0.0f : ((rf > 255.0f) ? 255.0f : rf);
                float gf = 128.0f + ux * vel_to_u8;
                gf = (gf < 1.0f) ? 1.0f : ((gf > 255.0f) ? 255.0f : gf);
                float bf = 128.0f + vy * vel_to_u8;
                bf = (bf < 1.0f) ? 1.0f : ((bf > 255.0f) ? 255.0f : bf);
                float af = f * 255.0f;
                af = (af < 0.0f) ? 0.0f : ((af > 255.0f) ? 255.0f : af);

                r_dst[i] = pack_rgba_u32((int)rf, (int)gf, (int)bf, (int)af);
            }
        }
    } else {
        const float *restrict s_vort = sv.vorticity;
        const float *restrict s_press = sv.pressure;
        const float vort_to_u8 = 127.0f * 0.08f;
        const float press_to_u8 = 255.0f * 0.004f;
        const int n_cells = snx * sny;

        for (int idx = 0; idx < n_cells; idx++) {
            const float d = s_dens[idx];
            if (d <= 0.001f) {
                dst32[idx] = 0x00008000u;
                continue;
            }
            int r = (int)(d * dens_to_u8);
            if (r < 0) r = 0; else if (r > 255) r = 255;

            int g = (int)(128.0f + s_vort[idx] * vort_to_u8);
            if (g < 1) g = 1; else if (g > 255) g = 255;

            int b = (int)(fabsf(s_press[idx]) * press_to_u8);
            if (b < 0) b = 0; else if (b > 255) b = 255;

            dst32[idx] = pack_rgba_u32(r, g, b, 0);
        }
    }
}

void fluid_render_overlays_to_grid(AsciiGrid *grid, const FluidWorld *sim,
                                   const AppSettings *settings, const ThemePalette *palette,
                                   const GlyphSet *glyphs, const FluidCursorPreview *preview)
{
    if (!grid || !sim || !sim->sim || !settings || !palette || !glyphs) return;

    const AsimView sv = asim_view(sim->sim);
    const bool use_unicode = (settings->charset == CHARSET_UNICODE);
    const int cols = grid->cols;
    const int rows = grid->rows;
    const int snx = sv.nx;
    const int sny = sv.ny;
    const float step_x = (float)snx / (float)cols;
    const float step_y = (float)sny / (float)rows;

    /* 1. Sculpted user walls (only scanned when user has actually painted walls) */
    if (sv.has_user_walls && sv.user_wall_sdf) {
        const float *restrict s_wall = sv.user_wall_sdf;
        for (int r = 0; r < rows; r++) {
            int j0 = (int)(((float)r + 0.5f) * step_y);
            if (j0 < 0) j0 = 0;
            if (j0 >= sny) j0 = sny - 1;
            const int row_s = j0 * snx;
            const int grow = r * cols;
            for (int c = 0; c < cols; c++) {
                int i0 = (int)(((float)c + 0.5f) * step_x);
                if (i0 < 0) i0 = 0;
                if (i0 >= snx) i0 = snx - 1;
                const float user_wall = s_wall[row_s + i0];
                if (user_wall <= 0.0f) {
                    const bool edge = (user_wall > -1.0f);
                    const int wcp = use_unicode
                        ? (edge ? glyphs->shade_heavy : glyphs->block_full)
                        : (edge ? '+' : '#');
                    const Color wfg = edge ? palette->accent : palette->wall_fg;
                    ascii_grid_set(grid, c, r, wcp, wfg, grid->cells[grow + c].bg, CELL_FLAG_RAISED);
                }
            }
        }
    }

    /* 2. Draw ASCII spigot nozzle graphic for active preset emitters */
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

    /* 3. Render user-placed mini-spigots & drains */
    int em_cap = 0;
    const AsimFlowNode *emitters = asim_get_emitters(sim->sim, &em_cap);
    for (int e = 0; e < em_cap; e++) {
        const AsimFlowNode *em = &emitters[e];
        if (!em->active || em->tag != 0) continue;
        const int ec = (int)roundf(em->gx * (float)cols / (float)snx);
        const int er = (int)roundf(em->gy * (float)rows / (float)sny);
        const char *tag = use_unicode ? "[▼]" : "[v]";
        ascii_grid_put_str(grid, ec - 1, er, tag,
                           palette->accent_text, palette->accent, CELL_FLAG_RAISED);
    }
    int dr_cap = 0;
    const AsimFlowNode *drains = asim_get_drains(sim->sim, &dr_cap);
    for (int d = 0; d < dr_cap; d++) {
        const AsimFlowNode *dr = &drains[d];
        if (!dr->active) continue;
        const int dc = (int)roundf(dr->gx * (float)cols / (float)snx);
        const int dr_r = (int)roundf(dr->gy * (float)rows / (float)sny);
        const char *tag = use_unicode ? "[◆]" : "[o]";
        Color dbg = palette->panel_bg;
        dbg.a = 235;
        ascii_grid_put_str(grid, dc - 1, dr_r, tag,
                           palette->accent, dbg, CELL_FLAG_RAISED);
    }

    /* 4. Render interactive variable-sized rigid physics ASCII letters */
    const float cols_per_sim = (float)cols / (float)snx;
    const float rows_per_sim = (float)rows / (float)sny;

    for (int bi = 0; bi < FLUID_MAX_RIGID_LETTERS; bi++) {
        const RigidLetter *b = &sim->letters.items[bi];
        if (!b->active) continue;

        const bool is_grabbed = (sim->letters.grab_active && sim->letters.grabbed_idx == bi);
        const bool is_grav_letter = (settings->sim_gravity_dir == SIM_GRAV_DIR_POINT &&
                                     sim->grav_letter_idx == bi);
        const float ca = cosf(-b->angle);
        const float sa = sinf(-b->angle);

        const int c0 = util_clamp_int((int)floorf((b->x - b->bound_r) * cols_per_sim) - 1, 0, cols - 1);
        const int c1 = util_clamp_int((int)ceilf((b->x + b->bound_r) * cols_per_sim) + 1, 0, cols - 1);
        const int r0 = util_clamp_int((int)floorf((b->y - b->bound_r) * rows_per_sim) - 1, 0, rows - 1);
        const int r1 = util_clamp_int((int)ceilf((b->y + b->bound_r) * rows_per_sim) + 1, 0, rows - 1);

        Color base_fg = palette->hero_fg;
        int fill_cp = use_unicode ? glyphs->block_full : '#';
        int edge_cp = use_unicode ? glyphs->shade_heavy : b->ch;

        if (b->mode == LETTER_BODY_SINK) {
            base_fg = util_lerp_color(palette->text_primary, palette->wall_fg, 0.45f);
            fill_cp = use_unicode ? glyphs->shade_heavy : '@';
            edge_cp = use_unicode ? glyphs->block_full : '#';
        } else if (b->mode == LETTER_BODY_PIN && !b->is_hero_letter) {
            base_fg = palette->accent;
            fill_cp = use_unicode ? glyphs->shade_heavy : '=';
            edge_cp = use_unicode ? glyphs->block_full : '+';
        }

        if (is_grabbed || is_grav_letter) {
            base_fg = palette->accent;
        } else if (b->splash_flash > 0.05f) {
            base_fg = util_lerp_color(base_fg, palette->hero_highlight, b->splash_flash * 0.85f);
        }

        const float half_px = fmaxf(0.55f * b->pixel_size, 0.46f * step_x);
        const float half_py = fmaxf(0.55f * b->pixel_size, 0.27f * step_y);
        const bool fine_letter = (b->pixel_size < step_y * 0.92f);

        for (int r = r0; r <= r1; r++) {
            /* 2x vertical half-block supersampling (▀ / ▄ / █) gives square effective
             * pixels so horizontal bars of 5x7 glyphs never slip between canvas rows. */
            const float wy_top = ((float)r + 0.25f) * step_y;
            const float wy_bot = ((float)r + 0.75f) * step_y;
            const float dy_top = wy_top - b->y;
            const float dy_bot = wy_bot - b->y;
            const int grow = r * cols;
            for (int c = c0; c <= c1; c++) {
                const float wx = ((float)c + 0.5f) * step_x;
                const float dx = wx - b->x;
                const float lx_top = dx * ca - dy_top * sa;
                const float ly_top = dx * sa + dy_top * ca;
                const float lx_bot = dx * ca - dy_bot * sa;
                const float ly_bot = dx * sa + dy_bot * ca;

                float min_d_top = 1000.0f;
                float min_d_bot = 1000.0f;
                for (int k = 0; k < b->cell_count; k++) {
                    const float cx_k = b->cell_lx[k];
                    const float cy_k = b->cell_ly[k];
                    const float dt = fmaxf(fabsf(lx_top - cx_k) - half_px,
                                           fabsf(ly_top - cy_k) - half_py);
                    if (dt < min_d_top) min_d_top = dt;
                    const float db = fmaxf(fabsf(lx_bot - cx_k) - half_px,
                                           fabsf(ly_bot - cy_k) - half_py);
                    if (db < min_d_bot) min_d_bot = db;
                }

                const bool hit_top = (min_d_top <= 0.0f);
                const bool hit_bot = (min_d_bot <= 0.0f);
                if (!hit_top && !hit_bot) continue;

                int cp;
                Color fg;
                if (use_unicode) {
                    if (hit_top && !hit_bot) {
                        cp = 0x2580; /* ▀ upper half block */
                        fg = base_fg;
                    } else if (!hit_top && hit_bot) {
                        cp = 0x2584; /* ▄ lower half block */
                        fg = base_fg;
                    } else {
                        const float min_d = fmaxf(min_d_top, min_d_bot);
                        const bool is_edge = (!fine_letter) && (min_d > -0.28f * b->pixel_size);
                        cp = is_edge ? edge_cp : fill_cp;
                        fg = is_edge ? util_lerp_color(base_fg, palette->hero_highlight, 0.35f) : base_fg;
                    }
                } else {
                    const float min_d = fminf(min_d_top, min_d_bot);
                    const bool is_edge = (min_d > -0.28f * b->pixel_size);
                    if (hit_top && !hit_bot) {
                        cp = (b->mode == LETTER_BODY_FLOAT) ? (int)b->ch : '^';
                    } else if (!hit_top && hit_bot) {
                        cp = (b->mode == LETTER_BODY_FLOAT) ? (int)b->ch : '_';
                    } else {
                        cp = is_edge ? edge_cp : ((b->mode == LETTER_BODY_FLOAT) ? (int)b->ch : fill_cp);
                    }
                    fg = is_edge ? util_lerp_color(base_fg, palette->hero_highlight, 0.35f) : base_fg;
                }
                ascii_grid_set(grid, c, r, cp, fg, grid->cells[grow + c].bg, CELL_FLAG_RAISED);
            }
        }

        /* Draw inward gravity chevrons around the bound gravity letter */
        if (is_grav_letter) {
            const int mid_c = (c0 + c1) / 2;
            const int mid_r = (r0 + r1) / 2;
            const Color g_col = (settings->sim_gravity == SIM_GRAV_ZERO)
                ? palette->text_muted : palette->accent;
            const int cp_dn = use_unicode ? 0x2193 : 'v';
            const int cp_up = use_unicode ? 0x2191 : '^';
            const int cp_rt = use_unicode ? 0x2192 : '>';
            const int cp_lt = use_unicode ? 0x2190 : '<';
            if (r0 > 0)         ascii_grid_set(grid, mid_c, r0 - 1, cp_dn, g_col, grid->cells[(r0 - 1) * cols + mid_c].bg, CELL_FLAG_RAISED);
            if (r1 + 1 < rows)  ascii_grid_set(grid, mid_c, r1 + 1, cp_up, g_col, grid->cells[(r1 + 1) * cols + mid_c].bg, CELL_FLAG_RAISED);
            if (c0 > 0)         ascii_grid_set(grid, c0 - 1, mid_r, cp_rt, g_col, grid->cells[mid_r * cols + (c0 - 1)].bg, CELL_FLAG_RAISED);
            if (c1 + 1 < cols)  ascii_grid_set(grid, c1 + 1, mid_r, cp_lt, g_col, grid->cells[mid_r * cols + (c1 + 1)].bg, CELL_FLAG_RAISED);
        }
    }

    /* 4b. Render active simple gravity point well (when POINT mode & not bound to a letter) */
    if (settings->sim_gravity_dir == SIM_GRAV_DIR_POINT && sim->grav_letter_idx < 0 &&
        cols > 0 && rows > 0) {
        const int gc = (cols >= 3)
            ? util_clamp_int((int)roundf(sim->grav_point_x * cols_per_sim), 1, cols - 2)
            : util_clamp_int((int)roundf(sim->grav_point_x * cols_per_sim), 0, cols - 1);
        const int gr = (rows >= 3)
            ? util_clamp_int((int)roundf(sim->grav_point_y * rows_per_sim), 1, rows - 2)
            : util_clamp_int((int)roundf(sim->grav_point_y * rows_per_sim), 0, rows - 1);
        const bool is_zero = (settings->sim_gravity == SIM_GRAV_ZERO);
        const Color core_bg = is_zero ? palette->panel_bg : palette->accent;
        const Color core_fg = is_zero ? palette->text_muted : palette->accent_text;
        const Color ray_fg = is_zero ? palette->text_muted : palette->accent;

        const int cp_core = use_unicode ? 0x256C : '@'; /* ╬ or @ */
        const int cp_dn = use_unicode ? 0x2193 : 'v';
        const int cp_up = use_unicode ? 0x2191 : '^';
        const int cp_rt = use_unicode ? 0x2192 : '>';
        const int cp_lt = use_unicode ? 0x2190 : '<';

        ascii_grid_set(grid, gc, gr, cp_core, core_fg, core_bg, CELL_FLAG_RAISED);
        if (gr > 0)        ascii_grid_set(grid, gc, gr - 1, cp_dn, ray_fg, grid->cells[(gr - 1) * cols + gc].bg, CELL_FLAG_RAISED);
        if (gr + 1 < rows) ascii_grid_set(grid, gc, gr + 1, cp_up, ray_fg, grid->cells[(gr + 1) * cols + gc].bg, CELL_FLAG_RAISED);
        if (gc > 0)        ascii_grid_set(grid, gc - 1, gr, cp_rt, ray_fg, grid->cells[gr * cols + (gc - 1)].bg, CELL_FLAG_RAISED);
        if (gc + 1 < cols) ascii_grid_set(grid, gc + 1, gr, cp_lt, ray_fg, grid->cells[gr * cols + (gc + 1)].bg, CELL_FLAG_RAISED);
    }

    /* 5. Placement cursor preview ghost for LETTER, FLOW & GRAV tools */
    if (preview && preview->active) {
        if (preview->tool == SIM_TOOL_LETTER) {
            const uint8_t *lrows = rigid_letter_glyph_rows(preview->letter_char);
            const float base_unit = fmaxf(0.65f, fminf((float)sny / 68.0f, (float)snx / 54.0f));
            const float px = base_unit * (0.62f + 0.44f * (float)preview->letter_scale);
            const float half_px = fmaxf(0.54f * px, 0.46f * step_x);
            const float half_py = fmaxf(0.54f * px, 0.27f * step_y);

            /* Match build_letter_geometry() Center-of-Mass centering so asymmetric glyphs don't shift on spawn */
            float sum_cx = 0.0f, sum_cy = 0.0f;
            int cnt = 0;
            for (int gr = 0; gr < 7; gr++) {
                const uint8_t bits = lrows[gr];
                for (int gc = 0; gc < 5; gc++) {
                    if ((bits & (1u << (4 - gc))) == 0) continue;
                    sum_cx += ((float)gc - 2.0f) * px;
                    sum_cy += ((float)gr - 3.0f) * px;
                    cnt++;
                }
            }
            const float com_x = (cnt > 0) ? (sum_cx / (float)cnt) : 0.0f;
            const float com_y = (cnt > 0) ? (sum_cy / (float)cnt) : 0.0f;

            const float half_w = 3.5f * px;
            const float half_h = 4.5f * px;

            const int c0 = util_clamp_int((int)floorf((preview->gx - half_w) * cols_per_sim), 0, cols - 1);
            const int c1 = util_clamp_int((int)ceilf((preview->gx + half_w) * cols_per_sim), 0, cols - 1);
            const int r0 = util_clamp_int((int)floorf((preview->gy - half_h) * rows_per_sim), 0, rows - 1);
            const int r1 = util_clamp_int((int)ceilf((preview->gy + half_h) * rows_per_sim), 0, rows - 1);

            Color ghost_fg = preview->at_limit ? (Color){ 235, 95, 85, 220 } : palette->accent;
            ghost_fg.a = 175;
            const int gcp = use_unicode ? glyphs->shade_light : (int)preview->letter_char;

            for (int r = r0; r <= r1; r++) {
                const float ly_top = ((float)r + 0.25f) * step_y - preview->gy;
                const float ly_bot = ((float)r + 0.75f) * step_y - preview->gy;
                const int grow = r * cols;
                for (int c = c0; c <= c1; c++) {
                    const float lx = ((float)c + 0.5f) * step_x - preview->gx;
                    bool hit_top = false, hit_bot = false;
                    for (int gr = 0; gr < 7 && !(hit_top && hit_bot); gr++) {
                        const float cy = ((float)gr - 3.0f) * px - com_y;
                        const bool y_t = (fabsf(ly_top - cy) <= half_py);
                        const bool y_b = (fabsf(ly_bot - cy) <= half_py);
                        if (!y_t && !y_b) continue;
                        const uint8_t bits = lrows[gr];
                        for (int gc = 0; gc < 5; gc++) {
                            if ((bits & (1u << (4 - gc))) == 0) continue;
                            const float cx = ((float)gc - 2.0f) * px - com_x;
                            if (fabsf(lx - cx) <= half_px) {
                                if (y_t) hit_top = true;
                                if (y_b) hit_bot = true;
                                break;
                            }
                        }
                    }
                    if (hit_top || hit_bot) {
                        int cp = gcp;
                        if (use_unicode && hit_top != hit_bot) {
                            cp = hit_top ? 0x2580 : 0x2584;
                        }
                        ascii_grid_set(grid, c, r, cp, ghost_fg, grid->cells[grow + c].bg, CELL_FLAG_NONE);
                    }
                }
            }
        } else if (preview->tool == SIM_TOOL_FLOW) {
            const int fc = (int)roundf(preview->gx * cols_per_sim);
            const int fr = (int)roundf(preview->gy * rows_per_sim);
            const char *tag = (preview->flow_kind == ASIM_FLOW_EMITTER)
                ? (use_unicode ? "[▼]" : "[v]")
                : (use_unicode ? "[◆]" : "[o]");
            Color fg = preview->at_limit ? (Color){ 235, 95, 85, 220 } : palette->accent;
            ascii_grid_put_str(grid, fc - 1, fr, tag, fg, BLANK, CELL_FLAG_NONE);
        } else if (preview->tool == SIM_TOOL_GRAV) {
            const int gc = util_clamp_int((int)roundf(preview->gx * cols_per_sim), 0, cols - 1);
            const int gr = util_clamp_int((int)roundf(preview->gy * rows_per_sim), 0, rows - 1);
            Color fg = palette->accent;
            fg.a = 195;
            if (preview->grav_hover_letter) {
                char tag[16];
                if (use_unicode) {
                    tag[0] = '['; tag[1] = (char)0xE2; tag[2] = (char)0x95; tag[3] = (char)0xAC; /* ╬ */
                    tag[4] = ' '; tag[5] = preview->grav_hover_char; tag[6] = ']'; tag[7] = '\0';
                } else {
                    tag[0] = '['; tag[1] = '@'; tag[2] = ' '; tag[3] = preview->grav_hover_char;
                    tag[4] = ']'; tag[5] = '\0';
                }
                ascii_grid_put_str(grid, gc - 2, gr, tag, palette->accent_text, palette->accent, CELL_FLAG_NONE);
            } else {
                const int cp_core = use_unicode ? 0x256C : '@';
                const int cp_dn = use_unicode ? 0x2193 : 'v';
                const int cp_up = use_unicode ? 0x2191 : '^';
                const int cp_rt = use_unicode ? 0x2192 : '>';
                const int cp_lt = use_unicode ? 0x2190 : '<';
                ascii_grid_set(grid, gc, gr, cp_core, fg, BLANK, CELL_FLAG_NONE);
                if (gr > 0)        ascii_grid_set(grid, gc, gr - 1, cp_dn, fg, BLANK, CELL_FLAG_NONE);
                if (gr + 1 < rows) ascii_grid_set(grid, gc, gr + 1, cp_up, fg, BLANK, CELL_FLAG_NONE);
                if (gc > 0)        ascii_grid_set(grid, gc - 1, gr, cp_rt, fg, BLANK, CELL_FLAG_NONE);
                if (gc + 1 < cols) ascii_grid_set(grid, gc + 1, gr, cp_lt, fg, BLANK, CELL_FLAG_NONE);
            }
        }
    }
}
