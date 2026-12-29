#define _POSIX_C_SOURCE 200809L
#include "fluid_sim.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _OPENMP
#include <omp.h>
#endif

static inline float clampf_val(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline int clampi_val(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline float fast_randf(unsigned int *state)
{
    unsigned int x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return (float)(x & 0x00FFFFFFu) / 16777216.0f;
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec * 1e-6;
}

static inline float open_aperture_fraction(float phi_a, float phi_b)
{
    if (phi_a >= 0.0f && phi_b >= 0.0f) return 1.0f;
    if (phi_a <= 0.0f && phi_b <= 0.0f) return 0.0f;
    const float denom = fabsf(phi_a) + fabsf(phi_b);
    if (denom < 1e-6f) return 0.0f;
    return clampf_val(fmaxf(phi_a, phi_b) / denom, 0.0f, 1.0f);
}

static bool alloc_mg_level(MgLevel *lvl, int nx, int ny)
{
    const size_t n = (size_t)nx * (size_t)ny;
    lvl->nx = nx;
    lvl->ny = ny;
    lvl->a_diag = (float *)calloc(n, sizeof(float));
    lvl->a_px = (float *)calloc(n, sizeof(float));
    lvl->a_py = (float *)calloc(n, sizeof(float));
    lvl->x = (float *)calloc(n, sizeof(float));
    lvl->b = (float *)calloc(n, sizeof(float));
    lvl->r = (float *)calloc(n, sizeof(float));
    lvl->active = (uint8_t *)calloc(n, sizeof(uint8_t));
    return lvl->a_diag && lvl->a_px && lvl->a_py && lvl->x && lvl->b && lvl->r && lvl->active;
}

static void free_mg_level(MgLevel *lvl)
{
    free(lvl->a_diag);
    free(lvl->a_px);
    free(lvl->a_py);
    free(lvl->x);
    free(lvl->b);
    free(lvl->r);
    free(lvl->active);
    memset(lvl, 0, sizeof(*lvl));
}

static void rebuild_solid_geometry(FluidSim *sim)
{
    const int nx = sim->nx;
    const int ny = sim->ny;

    /* 1. Combine outer domain walls, user-painted walls, and optional ASCIIUI logo SDF */
    for (int j = 0; j < ny; j++) {
        for (int i = 0; i < nx; i++) {
            const int idx = j * nx + i;
            const float d_left = (float)i - 0.5f;
            const float d_right = (float)(nx - 1 - i) - 0.5f;
            const float d_top = (float)j - 0.5f;
            const float d_bot = (float)(ny - 1 - j) - 0.5f;
            float d = fminf(fminf(d_left, d_right), fminf(d_top, d_bot));

            if (sim->user_wall_sdf[idx] < d) {
                d = sim->user_wall_sdf[idx];
            }
            if (sim->logo_obstacle_enabled && sim->logo_sdf[idx] < d) {
                d = sim->logo_sdf[idx];
            }
            sim->solid_sdf[idx] = d;
        }
    }

    /* 2. Interpolate nodal SDF at grid corners (nx+1) x (ny+1) */
    const int nxp = nx + 1;
    const int nyp = ny + 1;
    for (int j = 0; j < nyp; j++) {
        const int j0 = clampi_val(j - 1, 0, ny - 1);
        const int j1 = clampi_val(j, 0, ny - 1);
        for (int i = 0; i < nxp; i++) {
            const int i0 = clampi_val(i - 1, 0, nx - 1);
            const int i1 = clampi_val(i, 0, nx - 1);
            const float s = 0.25f * (
                sim->solid_sdf[j0 * nx + i0] +
                sim->solid_sdf[j0 * nx + i1] +
                sim->solid_sdf[j1 * nx + i0] +
                sim->solid_sdf[j1 * nx + i1]
            );
            sim->node_sdf[j * nxp + i] = s;
        }
    }

    /* 3. Compute Variational Face-Aperture fractions theta_f in [0, 1] */
    for (int j = 0; j < ny; j++) {
        for (int i = 0; i <= nx; i++) {
            const int u_idx = j * nxp + i;
            if (i <= 1 || i >= nx - 1 || j == 0 || j == ny - 1) {
                sim->u_theta[u_idx] = 0.0f;
            } else {
                const float pa = sim->node_sdf[j * nxp + i];
                const float pb = sim->node_sdf[(j + 1) * nxp + i];
                sim->u_theta[u_idx] = open_aperture_fraction(pa, pb);
            }
        }
    }

    for (int j = 0; j <= ny; j++) {
        for (int i = 0; i < nx; i++) {
            const int v_idx = j * nx + i;
            if (j <= 1 || j >= ny - 1 || i == 0 || i == nx - 1) {
                sim->v_theta[v_idx] = 0.0f;
            } else {
                const float pa = sim->node_sdf[j * nxp + i];
                const float pb = sim->node_sdf[j * nxp + (i + 1)];
                sim->v_theta[v_idx] = open_aperture_fraction(pa, pb);
            }
        }
    }

    sim->solid_dirty = false;
}

static void spawn_particle(FluidSim *sim, float x, float y, float vx, float vy)
{
    if (x < 1.5f || x > (float)sim->nx - 1.5f || y < 1.5f || y > (float)sim->ny - 1.5f) {
        return;
    }

    const int ci = clampi_val((int)x, 0, sim->nx - 1);
    const int cj = clampi_val((int)y, 0, sim->ny - 1);
    if (sim->solid_sdf[cj * sim->nx + ci] < 0.05f) {
        return;
    }

    int idx;
    if (sim->num_particles < sim->max_particles) {
        idx = sim->num_particles++;
    } else {
        idx = sim->recycle_cursor;
        sim->recycle_cursor = (sim->recycle_cursor + 1) % sim->max_particles;
    }

    sim->px[idx] = x;
    sim->py[idx] = y;
    sim->vx[idx] = vx;
    sim->vy[idx] = vy;
    sim->c00[idx] = 0.0f;
    sim->c01[idx] = 0.0f;
    sim->c10[idx] = 0.0f;
    sim->c11[idx] = 0.0f;
}

static int round_mult16(float val, int min_v, int max_v)
{
    int r = ((int)roundf(val / 16.0f)) * 16;
    if (r < min_v) r = min_v;
    if (r > max_v) r = max_v;
    return r;
}

void fluid_sim_compute_dims(SimQuality quality, float aspect,
                            int *out_nx, int *out_ny, int *out_max_particles)
{
    int base_nx = 192, base_ny = 96, max_p = 28000;
    sim_quality_dims(quality, &base_nx, &base_ny, &max_p);

    const float clamped_aspect = clampf_val(aspect, 0.45f, 3.2f);
    int nx = base_nx;
    int ny = base_ny;

    if (fabsf(clamped_aspect - 2.0f) > 0.22f) {
        const float area = (float)base_nx * (float)base_ny;
        const float ideal_ny = sqrtf(area / clamped_aspect);
        const float ideal_nx = ideal_ny * clamped_aspect;
        ny = round_mult16(ideal_ny, 48, 384);
        nx = round_mult16(ideal_nx, 48, 640);
    }

    if (out_nx) *out_nx = nx;
    if (out_ny) *out_ny = ny;
    if (out_max_particles) *out_max_particles = max_p;
}

bool fluid_sim_init_aspect(FluidSim *sim, SimQuality quality, float aspect)
{
    if (!sim) return false;
    memset(sim, 0, sizeof(*sim));

    int nx = 0, ny = 0, max_p = 0;
    fluid_sim_compute_dims(quality, aspect, &nx, &ny, &max_p);

    sim->nx = nx;
    sim->ny = ny;
    sim->max_particles = max_p;
    sim->rng_state = 0x51A7C0DEu;
    sim->logo_obstacle_enabled = true;
    sim->gravity_tilt_x = 0.0f;
    sim->gravity_tilt_y = 1.0f;

    const size_t n_cells = (size_t)nx * (size_t)ny;
    const size_t n_u = (size_t)(nx + 1) * (size_t)ny;
    const size_t n_v = (size_t)nx * (size_t)(ny + 1);
    const size_t n_nodes = (size_t)(nx + 1) * (size_t)(ny + 1);
    const size_t n_p = (size_t)max_p;

    sim->px = (float *)calloc(n_p, sizeof(float));
    sim->py = (float *)calloc(n_p, sizeof(float));
    sim->vx = (float *)calloc(n_p, sizeof(float));
    sim->vy = (float *)calloc(n_p, sizeof(float));
    sim->c00 = (float *)calloc(n_p, sizeof(float));
    sim->c01 = (float *)calloc(n_p, sizeof(float));
    sim->c10 = (float *)calloc(n_p, sizeof(float));
    sim->c11 = (float *)calloc(n_p, sizeof(float));

    sim->strip_indices = (int *)malloc(n_p * sizeof(int));

    sim->u = (float *)calloc(n_u, sizeof(float));
    sim->u_w = (float *)calloc(n_u, sizeof(float));
    sim->u_theta = (float *)calloc(n_u, sizeof(float));
    sim->u_valid = (uint8_t *)calloc(n_u, sizeof(uint8_t));

    sim->v = (float *)calloc(n_v, sizeof(float));
    sim->v_w = (float *)calloc(n_v, sizeof(float));
    sim->v_theta = (float *)calloc(n_v, sizeof(float));
    sim->v_valid = (uint8_t *)calloc(n_v, sizeof(uint8_t));

    sim->user_wall_sdf = (float *)malloc(n_cells * sizeof(float));
    sim->logo_sdf = (float *)malloc(n_cells * sizeof(float));
    sim->solid_sdf = (float *)malloc(n_cells * sizeof(float));
    sim->node_sdf = (float *)malloc(n_nodes * sizeof(float));
    sim->liquid_phi = (float *)calloc(n_cells, sizeof(float));
    sim->density = (float *)calloc(n_cells, sizeof(float));
    sim->pressure = (float *)calloc(n_cells, sizeof(float));
    sim->vorticity = (float *)calloc(n_cells, sizeof(float));
    sim->pcg_r = (float *)calloc(n_cells, sizeof(float));
    sim->pcg_z = (float *)calloc(n_cells, sizeof(float));
    sim->pcg_p = (float *)calloc(n_cells, sizeof(float));
    sim->pcg_ap = (float *)calloc(n_cells, sizeof(float));
    sim->cell_type = (uint8_t *)calloc(n_cells, sizeof(uint8_t));
    sim->wall_adj = (uint8_t *)calloc(n_cells, sizeof(uint8_t));

    if (!sim->px || !sim->py || !sim->vx || !sim->vy ||
        !sim->c00 || !sim->c01 || !sim->c10 || !sim->c11 ||
        !sim->strip_indices ||
        !sim->u || !sim->u_w || !sim->u_theta || !sim->u_valid ||
        !sim->v || !sim->v_w || !sim->v_theta || !sim->v_valid ||
        !sim->user_wall_sdf || !sim->logo_sdf || !sim->solid_sdf || !sim->node_sdf ||
        !sim->liquid_phi || !sim->density || !sim->pressure || !sim->vorticity ||
        !sim->pcg_r || !sim->pcg_z || !sim->pcg_p || !sim->pcg_ap ||
        !sim->cell_type || !sim->wall_adj) {
        fluid_sim_free(sim);
        return false;
    }

    for (size_t i = 0; i < n_cells; i++) {
        sim->user_wall_sdf[i] = 1000.0f;
        sim->logo_sdf[i] = 1000.0f;
    }

    /* Build Geometric Multigrid hierarchy down to ~12x6 or 8x4 */
    int lnx = nx;
    int lny = ny;
    sim->mg_levels = 0;
    while (sim->mg_levels < FLUID_MAX_MG_LEVELS && lnx >= 8 && lny >= 4) {
        if (!alloc_mg_level(&sim->mg[sim->mg_levels], lnx, lny)) {
            fluid_sim_free(sim);
            return false;
        }
        sim->mg_levels++;
        if ((lnx % 2) != 0 || (lny % 2) != 0) break;
        lnx /= 2;
        lny /= 2;
    }

    rebuild_solid_geometry(sim);
    return true;
}

bool fluid_sim_init(FluidSim *sim, SimQuality quality)
{
    return fluid_sim_init_aspect(sim, quality, 2.0f);
}

void fluid_sim_free(FluidSim *sim)
{
    if (!sim) return;

    free(sim->px);
    free(sim->py);
    free(sim->vx);
    free(sim->vy);
    free(sim->c00);
    free(sim->c01);
    free(sim->c10);
    free(sim->c11);
    free(sim->strip_indices);

    free(sim->u);
    free(sim->u_w);
    free(sim->u_theta);
    free(sim->u_valid);
    free(sim->v);
    free(sim->v_w);
    free(sim->v_theta);
    free(sim->v_valid);

    free(sim->user_wall_sdf);
    free(sim->logo_sdf);
    free(sim->solid_sdf);
    free(sim->node_sdf);
    free(sim->liquid_phi);
    free(sim->density);
    free(sim->pressure);
    free(sim->vorticity);
    free(sim->pcg_r);
    free(sim->pcg_z);
    free(sim->pcg_p);
    free(sim->pcg_ap);
    free(sim->cell_type);
    free(sim->wall_adj);

    for (int l = 0; l < sim->mg_levels; l++) {
        free_mg_level(&sim->mg[l]);
    }
    memset(sim, 0, sizeof(*sim));
}

bool fluid_sim_reconfigure_aspect(FluidSim *sim, SimQuality quality, SimPreset preset, float aspect)
{
    const bool logo_en = sim->logo_obstacle_enabled;
    fluid_sim_free(sim);
    if (!fluid_sim_init_aspect(sim, quality, aspect)) return false;
    sim->logo_obstacle_enabled = logo_en;
    fluid_sim_load_preset(sim, preset);
    return true;
}

bool fluid_sim_reconfigure(FluidSim *sim, SimQuality quality, SimPreset preset)
{
    return fluid_sim_reconfigure_aspect(sim, quality, preset, 2.0f);
}

void fluid_sim_clear_user_walls(FluidSim *sim)
{
    if (!sim || !sim->user_wall_sdf) return;
    const int n = sim->nx * sim->ny;
    for (int i = 0; i < n; i++) {
        sim->user_wall_sdf[i] = 1000.0f;
    }
    sim->solid_dirty = true;
}

void fluid_sim_set_logo_enabled(FluidSim *sim, bool enabled)
{
    if (!sim) return;
    if (sim->logo_obstacle_enabled != enabled) {
        sim->logo_obstacle_enabled = enabled;
        sim->solid_dirty = true;
    }
}

void fluid_sim_set_logo_mask(FluidSim *sim, const uint8_t *solid_mask, int mask_w, int mask_h)
{
    if (!sim || !solid_mask || mask_w <= 0 || mask_h <= 0) return;

    const int nx = sim->nx;
    const int ny = sim->ny;
    const int n = nx * ny;

    /* Compute approximate Euclidean SDF using two-pass Chamfer 3-4 distance transform */
    float *dist_out = (float *)malloc((size_t)n * sizeof(float));
    float *dist_in = (float *)malloc((size_t)n * sizeof(float));
    if (!dist_out || !dist_in) {
        free(dist_out);
        free(dist_in);
        return;
    }

    const float big = 1000.0f;
    for (int j = 0; j < ny; j++) {
        const int my = clampi_val((j * mask_h) / ny, 0, mask_h - 1);
        for (int i = 0; i < nx; i++) {
            const int mx = clampi_val((i * mask_w) / nx, 0, mask_w - 1);
            const int idx = j * nx + i;
            const bool solid = (solid_mask[my * mask_w + mx] != 0);
            dist_out[idx] = solid ? 0.0f : big;
            dist_in[idx] = solid ? big : 0.0f;
        }
    }

    /* Forward Chamfer pass */
    for (int j = 0; j < ny; j++) {
        for (int i = 0; i < nx; i++) {
            const int idx = j * nx + i;
            float do_v = dist_out[idx];
            float di_v = dist_in[idx];
            if (i > 0) {
                do_v = fminf(do_v, dist_out[idx - 1] + 1.0f);
                di_v = fminf(di_v, dist_in[idx - 1] + 1.0f);
            }
            if (j > 0) {
                do_v = fminf(do_v, dist_out[idx - nx] + 1.0f);
                di_v = fminf(di_v, dist_in[idx - nx] + 1.0f);
                if (i > 0) {
                    do_v = fminf(do_v, dist_out[idx - nx - 1] + 1.414f);
                    di_v = fminf(di_v, dist_in[idx - nx - 1] + 1.414f);
                }
                if (i + 1 < nx) {
                    do_v = fminf(do_v, dist_out[idx - nx + 1] + 1.414f);
                    di_v = fminf(di_v, dist_in[idx - nx + 1] + 1.414f);
                }
            }
            dist_out[idx] = do_v;
            dist_in[idx] = di_v;
        }
    }

    /* Backward Chamfer pass */
    for (int j = ny - 1; j >= 0; j--) {
        for (int i = nx - 1; i >= 0; i--) {
            const int idx = j * nx + i;
            float do_v = dist_out[idx];
            float di_v = dist_in[idx];
            if (i + 1 < nx) {
                do_v = fminf(do_v, dist_out[idx + 1] + 1.0f);
                di_v = fminf(di_v, dist_in[idx + 1] + 1.0f);
            }
            if (j + 1 < ny) {
                do_v = fminf(do_v, dist_out[idx + nx] + 1.0f);
                di_v = fminf(di_v, dist_in[idx + nx] + 1.0f);
                if (i + 1 < nx) {
                    do_v = fminf(do_v, dist_out[idx + nx + 1] + 1.414f);
                    di_v = fminf(di_v, dist_in[idx + nx + 1] + 1.414f);
                }
                if (i > 0) {
                    do_v = fminf(do_v, dist_out[idx + nx - 1] + 1.414f);
                    di_v = fminf(di_v, dist_in[idx + nx - 1] + 1.414f);
                }
            }
            dist_out[idx] = do_v;
            dist_in[idx] = di_v;
            sim->logo_sdf[idx] = (do_v > 0.0f) ? (do_v - 0.35f) : -(di_v - 0.35f);
        }
    }

    free(dist_out);
    free(dist_in);
    sim->solid_dirty = true;
}

static void fill_fluid_box(FluidSim *sim, float x0, float y0, float x1, float y1,
                           float init_vx, float init_vy, int per_axis)
{
    const float step = 1.0f / (float)per_axis;
    for (float y = y0 + step * 0.5f; y < y1; y += step) {
        for (float x = x0 + step * 0.5f; x < x1; x += step) {
            const float jx = (fast_randf(&sim->rng_state) - 0.5f) * step * 0.45f;
            const float jy = (fast_randf(&sim->rng_state) - 0.5f) * step * 0.45f;
            spawn_particle(sim, x + jx, y + jy, init_vx, init_vy);
        }
    }
}

void fluid_sim_load_preset(FluidSim *sim, SimPreset preset)
{
    if (!sim) return;

    if (sim->solid_dirty) {
        rebuild_solid_geometry(sim);
    }

    sim->num_particles = 0;
    sim->recycle_cursor = 0;
    sim->emitter_accum = 0.0f;
    sim->gravity_tilt_x = 0.0f;
    sim->gravity_tilt_y = 1.0f;

    memset(sim->u, 0, (size_t)(sim->nx + 1) * (size_t)sim->ny * sizeof(float));
    memset(sim->v, 0, (size_t)sim->nx * (size_t)(sim->ny + 1) * sizeof(float));
    memset(sim->pressure, 0, (size_t)sim->nx * (size_t)sim->ny * sizeof(float));
    memset(sim->density, 0, (size_t)sim->nx * (size_t)sim->ny * sizeof(float));
    memset(sim->vorticity, 0, (size_t)sim->nx * (size_t)sim->ny * sizeof(float));

    const float nx = (float)sim->nx;
    const float ny = (float)sim->ny;

    switch (preset) {
        case SIM_PRESET_DAM_BREAK:
            fill_fluid_box(sim, 2.0f, ny * 0.22f, nx * 0.34f, ny - 2.0f, 6.0f, 0.0f, 2);
            break;

        case SIM_PRESET_LOGO_WATERFALL:
            /* Calm bottom basin + overhead active stream */
            fill_fluid_box(sim, 2.0f, ny * 0.84f, nx - 2.0f, ny - 2.0f, 0.0f, 0.0f, 2);
            fill_fluid_box(sim, nx * 0.44f, 3.0f, nx * 0.56f, ny * 0.22f, 0.0f, 18.0f, 2);
            break;

        case SIM_PRESET_TWIN_JETS:
            fill_fluid_box(sim, 2.0f, ny * 0.86f, nx - 2.0f, ny - 2.0f, 0.0f, 0.0f, 2);
            fill_fluid_box(sim, 4.0f, ny * 0.34f, nx * 0.16f, ny * 0.44f, 44.0f, -6.0f, 2);
            fill_fluid_box(sim, nx * 0.84f, ny * 0.34f, nx - 4.0f, ny * 0.44f, -44.0f, -6.0f, 2);
            break;

        case SIM_PRESET_SLOSHING_TANK:
            for (int j = (int)(ny * 0.55f); j < sim->ny - 2; j++) {
                for (int i = 2; i < sim->nx - 2; i++) {
                    const float t = (float)i / nx;
                    const float surface = ny * (0.60f + 0.18f * cosf(t * 3.14159265f));
                    if ((float)j + 0.5f >= surface) {
                        fill_fluid_box(sim, (float)i, (float)j, (float)(i + 1), (float)(j + 1),
                                       12.0f * sinf(t * 3.14159265f), 0.0f, 2);
                    }
                }
            }
            break;

        default:
            break;
    }
}

void fluid_sim_apply_stir(FluidSim *sim, float gx, float gy, float dvx, float dvy, float radius)
{
    if (!sim || radius <= 0.1f) return;
    const float r2 = radius * radius;
    const int n = sim->num_particles;
    for (int p = 0; p < n; p++) {
        const float dx = sim->px[p] - gx;
        const float dy = sim->py[p] - gy;
        const float d2 = dx * dx + dy * dy;
        if (d2 < r2) {
            const float w = 1.0f - sqrtf(d2) / radius;
            sim->vx[p] += dvx * w;
            sim->vy[p] += dvy * w;
        }
    }
}

void fluid_sim_paint_wall(FluidSim *sim, float gx, float gy, float radius, bool erase)
{
    if (!sim || radius <= 0.1f) return;
    const int pad = (int)ceilf(radius) + 3;
    const int x0 = clampi_val((int)floorf(gx) - pad, 1, sim->nx - 2);
    const int x1 = clampi_val((int)ceilf(gx) + pad, 1, sim->nx - 2);
    const int y0 = clampi_val((int)floorf(gy) - pad, 1, sim->ny - 2);
    const int y1 = clampi_val((int)ceilf(gy) + pad, 1, sim->ny - 2);

    for (int j = y0; j <= y1; j++) {
        const float cy = (float)j + 0.5f;
        for (int i = x0; i <= x1; i++) {
            const float cx = (float)i + 0.5f;
            const float dist = hypotf(cx - gx, cy - gy) - radius;
            const int idx = j * sim->nx + i;
            if (erase) {
                const float inv = -dist;
                if (inv > sim->user_wall_sdf[idx]) {
                    sim->user_wall_sdf[idx] = inv;
                }
            } else {
                if (dist < sim->user_wall_sdf[idx]) {
                    sim->user_wall_sdf[idx] = dist;
                }
            }
        }
    }
    sim->solid_dirty = true;
}

void fluid_sim_emit_blob(FluidSim *sim, float gx, float gy, float vx, float vy, float radius, int count)
{
    if (!sim || count <= 0) return;
    for (int k = 0; k < count; k++) {
        const float angle = fast_randf(&sim->rng_state) * 6.2831853f;
        const float r = sqrtf(fast_randf(&sim->rng_state)) * radius;
        const float jvx = (fast_randf(&sim->rng_state) - 0.5f) * 4.0f;
        const float jvy = (fast_randf(&sim->rng_state) - 0.5f) * 4.0f;
        spawn_particle(sim, gx + cosf(angle) * r, gy + sinf(angle) * r, vx + jvx, vy + jvy);
    }
}

/* ============================================================================
 * Matrix-Free Geometric Multigrid Preconditioned Conjugate Gradient (MGPCG)
 * with Galerkin Coarsening & Projected Red-Black Gauss-Seidel (Wall LCP)
 * ============================================================================ */

static void mg_apply_operator(const MgLevel *lvl, const float *x, float *ax)
{
    const int nx = lvl->nx;
    const int ny = lvl->ny;
    const float *a_diag = lvl->a_diag;
    const float *a_px = lvl->a_px;
    const float *a_py = lvl->a_py;
    const uint8_t *active = lvl->active;

    #pragma omp parallel for schedule(static) num_threads(8) if (nx * ny >= 65536)
    for (int j = 0; j < ny; j++) {
        const int row = j * nx;
        for (int i = 0; i < nx; i++) {
            const int idx = row + i;
            if (!active[idx]) {
                ax[idx] = 0.0f;
                continue;
            }
            float sum = a_diag[idx] * x[idx];
            if (i + 1 < nx) sum += a_px[idx] * x[idx + 1];
            if (i > 0)      sum += a_px[idx - 1] * x[idx - 1];
            if (j + 1 < ny) sum += a_py[idx] * x[idx + nx];
            if (j > 0)      sum += a_py[idx - nx] * x[idx - nx];
            ax[idx] = sum;
        }
    }
}

static void mg_smooth_rbgs(MgLevel *lvl, int sweeps, const uint8_t *lcp_wall_adj)
{
    const int nx = lvl->nx;
    const int ny = lvl->ny;
    const float *a_diag = lvl->a_diag;
    const float *a_px = lvl->a_px;
    const float *a_py = lvl->a_py;
    const float *b = lvl->b;
    const uint8_t *active = lvl->active;
    float *x = lvl->x;

    for (int s = 0; s < sweeps; s++) {
        for (int color = 0; color < 2; color++) {
            #pragma omp parallel for schedule(static) num_threads(8) if (nx * ny >= 65536)
            for (int j = 0; j < ny; j++) {
                const int row = j * nx;
                const int start_i = (j + color) & 1;
                for (int i = start_i; i < nx; i += 2) {
                    const int idx = row + i;
                    if (!active[idx]) continue;

                    float rhs = b[idx];
                    if (i + 1 < nx) rhs -= a_px[idx] * x[idx + 1];
                    if (i > 0)      rhs -= a_px[idx - 1] * x[idx - 1];
                    if (j + 1 < ny) rhs -= a_py[idx] * x[idx + nx];
                    if (j > 0)      rhs -= a_py[idx - nx] * x[idx - nx];

                    float next_x = rhs / a_diag[idx];
                    if (lcp_wall_adj != NULL && lcp_wall_adj[idx] && next_x < 0.0f) {
                        next_x = 0.0f;
                    }
                    x[idx] = next_x;
                }
            }
        }
    }
}

static void mg_build_coarse_operators(FluidSim *sim)
{
    for (int l = 1; l < sim->mg_levels; l++) {
        const MgLevel *fine = &sim->mg[l - 1];
        MgLevel *coarse = &sim->mg[l];
        const int fnx = fine->nx;
        const int cnx = coarse->nx;
        const int cny = coarse->ny;

        #pragma omp parallel for schedule(static) num_threads(8) if (cnx * cny >= 16384)
        for (int J = 0; J < cny; J++) {
            const int j0 = J * 2;
            const int j1 = j0 + 1;
            for (int I = 0; I < cnx; I++) {
                const int i0 = I * 2;
                const int i1 = i0 + 1;
                const int cidx = J * cnx + I;

                const int f00 = j0 * fnx + i0;
                const int f10 = j0 * fnx + i1;
                const int f01 = j1 * fnx + i0;
                const int f11 = j1 * fnx + i1;

                const uint8_t act = (uint8_t)(fine->active[f00] | fine->active[f10] |
                                              fine->active[f01] | fine->active[f11]);
                coarse->active[cidx] = act;
                coarse->a_px[cidx] = 0.0f;
                coarse->a_py[cidx] = 0.0f;
                coarse->a_diag[cidx] = 0.0f;

                if (!act) continue;

                /* Galerkin face conductance across right boundary (i1 -> i1+1) */
                if (I + 1 < cnx) {
                    coarse->a_px[cidx] = 0.25f * (fine->a_px[f10] + fine->a_px[f11]);
                }
                /* Galerkin face conductance across bottom boundary (j1 -> j1+1) */
                if (J + 1 < cny) {
                    coarse->a_py[cidx] = 0.25f * (fine->a_py[f01] + fine->a_py[f11]);
                }
            }
        }

        /* Compute Galerkin coarse diagonal = sum(|off_diag|) + 0.25 * sum(fine Dirichlet excess) */
        #pragma omp parallel for schedule(static) num_threads(8) if (cnx * cny >= 16384)
        for (int J = 0; J < cny; J++) {
            const int j0 = J * 2;
            const int j1 = j0 + 1;
            for (int I = 0; I < cnx; I++) {
                const int cidx = J * cnx + I;
                if (!coarse->active[cidx]) continue;

                const int i0 = I * 2;
                const int i1 = i0 + 1;
                const int kids[4] = {
                    j0 * fnx + i0, j0 * fnx + i1,
                    j1 * fnx + i0, j1 * fnx + i1
                };
                const int ki[4] = { i0, i1, i0, i1 };
                const int kj[4] = { j0, j0, j1, j1 };

                float dirichlet_sum = 0.0f;
                for (int k = 0; k < 4; k++) {
                    const int fidx = kids[k];
                    if (!fine->active[fidx]) continue;
                    float excess = fine->a_diag[fidx];
                    if (ki[k] + 1 < fnx)      excess += fine->a_px[fidx];
                    if (ki[k] > 0)            excess += fine->a_px[fidx - 1];
                    if (kj[k] + 1 < fine->ny) excess += fine->a_py[fidx];
                    if (kj[k] > 0)            excess += fine->a_py[fidx - fnx];
                    if (excess > 0.0f) dirichlet_sum += excess;
                }

                float diag = 0.25f * dirichlet_sum;
                if (I + 1 < cnx) diag -= coarse->a_px[cidx];
                if (I > 0)       diag -= coarse->a_px[cidx - 1];
                if (J + 1 < cny) diag -= coarse->a_py[cidx];
                if (J > 0)       diag -= coarse->a_py[cidx - cnx];

                coarse->a_diag[cidx] = (diag > 1e-6f) ? diag : 1.0f;
            }
        }
    }
}

static void mg_vcycle(FluidSim *sim)
{
    int top = sim->mg_levels - 1;
    if (top >= FLUID_MAX_MG_LEVELS) top = FLUID_MAX_MG_LEVELS - 1;
    if (top < 0) return;

    /* Downward leg: pre-smooth + residual + restrict */
    for (int level = 0; level < top; level++) {
        MgLevel *lvl = &sim->mg[level];
        MgLevel *coarse = &sim->mg[level + 1];
        const int n = lvl->nx * lvl->ny;

        mg_smooth_rbgs(lvl, 1, NULL);
        mg_apply_operator(lvl, lvl->x, lvl->r);

        #pragma omp parallel for schedule(static) num_threads(8) if (n >= 65536)
        for (int i = 0; i < n; i++) {
            lvl->r[i] = lvl->active[i] ? (lvl->b[i] - lvl->r[i]) : 0.0f;
        }

        const int fnx = lvl->nx;
        const int cnx = coarse->nx;
        const int cny = coarse->ny;
        #pragma omp parallel for schedule(static) num_threads(8) if (cnx * cny >= 16384)
        for (int J = 0; J < cny; J++) {
            const int j0 = J * 2;
            const int j1 = j0 + 1;
            for (int I = 0; I < cnx; I++) {
                const int i0 = I * 2;
                const int i1 = i0 + 1;
                const int cidx = J * cnx + I;
                coarse->x[cidx] = 0.0f;
                if (!coarse->active[cidx]) {
                    coarse->b[cidx] = 0.0f;
                    continue;
                }
                coarse->b[cidx] = 0.25f * (
                    lvl->r[j0 * fnx + i0] + lvl->r[j0 * fnx + i1] +
                    lvl->r[j1 * fnx + i0] + lvl->r[j1 * fnx + i1]
                );
            }
        }
    }

    /* Coarsest level solve */
    mg_smooth_rbgs(&sim->mg[top], 6, NULL);

    /* Upward leg: prolongate + post-smooth */
    for (int level = top - 1; level >= 0; level--) {
        MgLevel *lvl = &sim->mg[level];
        const MgLevel *coarse = &sim->mg[level + 1];
        const int fnx = lvl->nx;
        const int cnx = coarse->nx;

        #pragma omp parallel for schedule(static) num_threads(8) if (fnx * lvl->ny >= 65536)
        for (int j = 0; j < lvl->ny; j++) {
            const int J = j / 2;
            const int frow = j * fnx;
            const int crow = J * cnx;
            for (int i = 0; i < fnx; i++) {
                const int idx = frow + i;
                if (lvl->active[idx]) {
                    lvl->x[idx] += coarse->x[crow + (i >> 1)];
                }
            }
        }

        mg_smooth_rbgs(lvl, 1, NULL);
    }
}

static void solve_pressure_mgpcg(FluidSim *sim, float dt)
{
    const int nx = sim->nx;
    const int ny = sim->ny;
    const int n = nx * ny;
    const int nxp = nx + 1;
    MgLevel *lvl0 = &sim->mg[0];

    /* 1. Assemble level-0 variational cut-cell + ghost-fluid SPD Poisson system */
    int fluid_count = 0;
    #pragma omp parallel for schedule(static) reduction(+:fluid_count) num_threads(8) if (n >= 65536)
    for (int j = 0; j < ny; j++) {
        const int row = j * nx;
        for (int i = 0; i < nx; i++) {
            const int idx = row + i;
            lvl0->a_diag[idx] = 0.0f;
            lvl0->a_px[idx] = 0.0f;
            lvl0->a_py[idx] = 0.0f;
            lvl0->b[idx] = 0.0f;
            lvl0->active[idx] = 0;
            sim->wall_adj[idx] = 0;

            if (sim->cell_type[idx] != FLUID_CELL_FLUID) {
                sim->pressure[idx] = 0.0f;
                continue;
            }

            const float tu_l = sim->u_theta[j * nxp + i];
            const float tu_r = sim->u_theta[j * nxp + (i + 1)];
            const float tv_t = sim->v_theta[j * nx + i];
            const float tv_b = sim->v_theta[(j + 1) * nx + i];

            if (tu_l < 0.999f || tu_r < 0.999f || tv_t < 0.999f || tv_b < 0.999f) {
                sim->wall_adj[idx] = 1;
            }

            /* Divergence RHS with variational face apertures */
            const float div =
                tu_r * sim->u[j * nxp + (i + 1)] - tu_l * sim->u[j * nxp + i] +
                tv_b * sim->v[(j + 1) * nx + i] - tv_t * sim->v[j * nx + i];

            /* Mild volume-drift correction from density target (~4 particles/cell) */
            const float vol_err = fmaxf(0.0f, sim->density[idx] - 1.05f);
            lvl0->b[idx] = -div / dt + 2.0f * vol_err / dt;

            float diag = 0.0f;
            const float phi_c = sim->liquid_phi[idx];

            /* Right neighbor */
            if (i + 1 < nx && tu_r > 1e-4f) {
                const uint8_t rt = sim->cell_type[idx + 1];
                if (rt == FLUID_CELL_FLUID) {
                    lvl0->a_px[idx] = -tu_r;
                    diag += tu_r;
                } else if (rt == FLUID_CELL_AIR) {
                    const float phi_n = sim->liquid_phi[idx + 1];
                    const float theta_air = clampf_val(-phi_c / fmaxf(phi_n - phi_c, 1e-3f), 0.15f, 1.0f);
                    diag += tu_r / theta_air;
                }
            }
            /* Left neighbor */
            if (i > 0 && tu_l > 1e-4f) {
                const uint8_t lt = sim->cell_type[idx - 1];
                if (lt == FLUID_CELL_FLUID) {
                    diag += tu_l;
                } else if (lt == FLUID_CELL_AIR) {
                    const float phi_n = sim->liquid_phi[idx - 1];
                    const float theta_air = clampf_val(-phi_c / fmaxf(phi_n - phi_c, 1e-3f), 0.15f, 1.0f);
                    diag += tu_l / theta_air;
                }
            }
            /* Bottom neighbor */
            if (j + 1 < ny && tv_b > 1e-4f) {
                const uint8_t bt = sim->cell_type[idx + nx];
                if (bt == FLUID_CELL_FLUID) {
                    lvl0->a_py[idx] = -tv_b;
                    diag += tv_b;
                } else if (bt == FLUID_CELL_AIR) {
                    const float phi_n = sim->liquid_phi[idx + nx];
                    const float theta_air = clampf_val(-phi_c / fmaxf(phi_n - phi_c, 1e-3f), 0.15f, 1.0f);
                    diag += tv_b / theta_air;
                }
            }
            /* Top neighbor */
            if (j > 0 && tv_t > 1e-4f) {
                const uint8_t tt = sim->cell_type[idx - nx];
                if (tt == FLUID_CELL_FLUID) {
                    diag += tv_t;
                } else if (tt == FLUID_CELL_AIR) {
                    const float phi_n = sim->liquid_phi[idx - nx];
                    const float theta_air = clampf_val(-phi_c / fmaxf(phi_n - phi_c, 1e-3f), 0.15f, 1.0f);
                    diag += tv_t / theta_air;
                }
            }

            if (diag > 1e-5f) {
                lvl0->a_diag[idx] = diag;
                lvl0->active[idx] = 1;
                fluid_count++;
            } else {
                sim->pressure[idx] = 0.0f;
            }
        }
    }

    if (fluid_count == 0) {
        sim->last_pcg_iters = 0;
        return;
    }

    /* 2. Build Galerkin coarse MG levels */
    mg_build_coarse_operators(sim);

    /* 3. Matrix-Free MGPCG (warm-started from previous frame's pressure) */
    float *x = sim->pressure;
    float *r = sim->pcg_r;
    float *z = sim->pcg_z;
    float *p = sim->pcg_p;
    float *ap = sim->pcg_ap;

    mg_apply_operator(lvl0, x, ap);

    double r_norm2 = 0.0;
    double b_norm2 = 0.0;
    for (int i = 0; i < n; i++) {
        if (lvl0->active[i]) {
            const float ri = lvl0->b[i] - ap[i];
            r[i] = ri;
            r_norm2 += (double)ri * (double)ri;
            b_norm2 += (double)lvl0->b[i] * (double)lvl0->b[i];
        } else {
            x[i] = 0.0f;
            r[i] = 0.0f;
        }
    }

    const double tol2 = fmax(1e-8, b_norm2 * 1e-5);
    int iters = 0;
    const int max_pcg_iters = (n >= 65536) ? 2 : 3;

    if (r_norm2 > tol2) {
        /* z = MG_Vcycle(r) */
        memcpy(lvl0->b, r, (size_t)n * sizeof(float));
        memset(lvl0->x, 0, (size_t)n * sizeof(float));
        mg_vcycle(sim);
        memcpy(z, lvl0->x, (size_t)n * sizeof(float));
        memcpy(p, z, (size_t)n * sizeof(float));

        double rz_old = 0.0;
        for (int i = 0; i < n; i++) {
            rz_old += (double)r[i] * (double)z[i];
        }

        for (iters = 1; iters <= max_pcg_iters; iters++) {
            mg_apply_operator(lvl0, p, ap);

            double pap = 0.0;
            for (int i = 0; i < n; i++) {
                pap += (double)p[i] * (double)ap[i];
            }
            if (pap <= 1e-12) break;

            const float alpha = (float)(rz_old / pap);
            double new_r2 = 0.0;
            for (int i = 0; i < n; i++) {
                if (lvl0->active[i]) {
                    x[i] += alpha * p[i];
                    r[i] -= alpha * ap[i];
                    new_r2 += (double)r[i] * (double)r[i];
                }
            }
            if (new_r2 <= tol2) break;

            memcpy(lvl0->b, r, (size_t)n * sizeof(float));
            memset(lvl0->x, 0, (size_t)n * sizeof(float));
            mg_vcycle(sim);
            memcpy(z, lvl0->x, (size_t)n * sizeof(float));

            double rz_new = 0.0;
            for (int i = 0; i < n; i++) {
                rz_new += (double)r[i] * (double)z[i];
            }
            if (fabs(rz_old) <= 1e-16) break;

            const float beta = (float)(rz_new / rz_old);
            for (int i = 0; i < n; i++) {
                if (lvl0->active[i]) {
                    p[i] = z[i] + beta * p[i];
                }
            }
            rz_old = rz_new;
        }
    }

    /* 4. Final Projected RBGS LCP sweeps on wall-adjacent cells so water peels off overhangs */
    for (int i = 0; i < n; i++) {
        lvl0->x[i] = x[i];
    }
    /* Restore original divergence RHS for LCP polish */
    #pragma omp parallel for schedule(static) num_threads(8) if (n >= 65536)
    for (int j = 0; j < ny; j++) {
        const int row = j * nx;
        for (int i = 0; i < nx; i++) {
            const int idx = row + i;
            if (!lvl0->active[idx]) {
                lvl0->b[idx] = 0.0f;
                continue;
            }
            const float tu_l = sim->u_theta[j * nxp + i];
            const float tu_r = sim->u_theta[j * nxp + (i + 1)];
            const float tv_t = sim->v_theta[j * nx + i];
            const float tv_b = sim->v_theta[(j + 1) * nx + i];
            const float div =
                tu_r * sim->u[j * nxp + (i + 1)] - tu_l * sim->u[j * nxp + i] +
                tv_b * sim->v[(j + 1) * nx + i] - tv_t * sim->v[j * nx + i];
            const float vol_err = fmaxf(0.0f, sim->density[idx] - 1.05f);
            lvl0->b[idx] = -div / dt + 2.0f * vol_err / dt;
        }
    }
    mg_smooth_rbgs(lvl0, 1, sim->wall_adj);
    memcpy(x, lvl0->x, (size_t)n * sizeof(float));

    sim->last_pcg_iters = (iters > max_pcg_iters) ? max_pcg_iters : iters;
}

/* ============================================================================
 * Main Hybrid MAC-APIC Step
 * ============================================================================ */

static void extrapolate_velocities(FluidSim *sim)
{
    const int nx = sim->nx;
    const int ny = sim->ny;
    const int nxp = nx + 1;

    /* 2 passes of neighbor extrapolation into air around free surface */
    for (int pass = 0; pass < 2; pass++) {
        #pragma omp parallel for schedule(static) num_threads(8) if (nx * ny >= 65536)
        for (int j = 1; j < ny - 1; j++) {
            for (int i = 1; i < nx; i++) {
                const int idx = j * nxp + i;
                if (sim->u_valid[idx]) continue;
                float sum = 0.0f;
                int cnt = 0;
                if (sim->u_valid[idx - 1])   { sum += sim->u[idx - 1]; cnt++; }
                if (sim->u_valid[idx + 1])   { sum += sim->u[idx + 1]; cnt++; }
                if (sim->u_valid[idx - nxp]) { sum += sim->u[idx - nxp]; cnt++; }
                if (sim->u_valid[idx + nxp]) { sum += sim->u[idx + nxp]; cnt++; }
                if (cnt > 0) {
                    sim->u[idx] = sum / (float)cnt;
                    sim->u_valid[idx] = 2;
                }
            }
        }
        for (int i = 0; i < nxp * ny; i++) {
            if (sim->u_valid[i] == 2) sim->u_valid[i] = 1;
        }

        #pragma omp parallel for schedule(static) num_threads(8) if (nx * ny >= 65536)
        for (int j = 1; j < ny; j++) {
            for (int i = 1; i < nx - 1; i++) {
                const int idx = j * nx + i;
                if (sim->v_valid[idx]) continue;
                float sum = 0.0f;
                int cnt = 0;
                if (sim->v_valid[idx - 1])  { sum += sim->v[idx - 1]; cnt++; }
                if (sim->v_valid[idx + 1])  { sum += sim->v[idx + 1]; cnt++; }
                if (sim->v_valid[idx - nx]) { sum += sim->v[idx - nx]; cnt++; }
                if (sim->v_valid[idx + nx]) { sum += sim->v[idx + nx]; cnt++; }
                if (cnt > 0) {
                    sim->v[idx] = sum / (float)cnt;
                    sim->v_valid[idx] = 2;
                }
            }
        }
        for (int i = 0; i < nx * (ny + 1); i++) {
            if (sim->v_valid[i] == 2) sim->v_valid[i] = 1;
        }
    }
}

static void resolve_particle_solid_sdf(const FluidSim *sim, float *x, float *y, float *vx, float *vy)
{
    const int nx = sim->nx;
    const int ny = sim->ny;

    *x = clampf_val(*x, 1.55f, (float)nx - 1.55f);
    *y = clampf_val(*y, 1.55f, (float)ny - 1.55f);

    const float sx = *x - 0.5f;
    const float sy = *y - 0.5f;
    const int i0 = clampi_val((int)floorf(sx), 0, nx - 2);
    const int j0 = clampi_val((int)floorf(sy), 0, ny - 2);
    const float fx = clampf_val(sx - (float)i0, 0.0f, 1.0f);
    const float fy = clampf_val(sy - (float)j0, 0.0f, 1.0f);

    const float s00 = sim->solid_sdf[j0 * nx + i0];
    const float s10 = sim->solid_sdf[j0 * nx + (i0 + 1)];
    const float s01 = sim->solid_sdf[(j0 + 1) * nx + i0];
    const float s11 = sim->solid_sdf[(j0 + 1) * nx + (i0 + 1)];

    const float phi = (1.0f - fy) * ((1.0f - fx) * s00 + fx * s10) +
                      fy * ((1.0f - fx) * s01 + fx * s11);

    if (phi < 0.08f) {
        float gx = (1.0f - fy) * (s10 - s00) + fy * (s11 - s01);
        float gy = (1.0f - fx) * (s01 - s00) + fx * (s11 - s10);
        const float glen = hypotf(gx, gy);
        if (glen > 1e-5f) {
            gx /= glen;
            gy /= glen;
            const float push = (0.08f - phi);
            *x = clampf_val(*x + gx * push, 1.55f, (float)nx - 1.55f);
            *y = clampf_val(*y + gy * push, 1.55f, (float)ny - 1.55f);

            const float vn = (*vx) * gx + (*vy) * gy;
            if (vn < 0.0f) {
                *vx -= vn * gx;
                *vy -= vn * gy;
            }
        }
    }
}

static void p2g_scatter_particle(FluidSim *sim, int p, int nx, int ny, int nxp)
{
    const float px = sim->px[p];
    const float py = sim->py[p];
    const float vx = sim->vx[p];
    const float vy = sim->vy[p];
    const float c00 = sim->c00[p];
    const float c01 = sim->c01[p];
    const float c10 = sim->c10[p];
    const float c11 = sim->c11[p];

    {
        const int ci = clampi_val((int)px, 0, nx - 1);
        const int cj = clampi_val((int)py, 0, ny - 1);
        sim->density[cj * nx + ci] += 0.25f;
    }

    /* Staggered u-faces at (i, j + 0.5) — branchless inner 3x3 */
    {
        const float qx = px;
        const float qy = py - 0.5f;
        const int bx = clampi_val((int)floorf(qx - 0.5f), 0, nx - 2);
        const int by = clampi_val((int)floorf(qy - 0.5f), 0, ny - 3);
        const float fx = qx - (float)bx;
        const float fy = qy - (float)by;

        const float wx0 = 0.5f * (1.5f - fx) * (1.5f - fx);
        const float wx1 = 0.75f - (fx - 1.0f) * (fx - 1.0f);
        const float wx2 = 0.5f * (fx - 0.5f) * (fx - 0.5f);
        const float wy[3] = {
            0.5f * (1.5f - fy) * (1.5f - fy),
            0.75f - (fy - 1.0f) * (fy - 1.0f),
            0.5f * (fy - 0.5f) * (fy - 0.5f)
        };
        const float dx0 = -fx;
        const float dx1 = 1.0f - fx;
        const float dx2 = 2.0f - fx;

        for (int oy = 0; oy < 3; oy++) {
            const float wyv = wy[oy];
            const float dy_term = c01 * ((float)oy - fy);
            const int idx = (by + oy) * nxp + bx;
            const float w0 = wx0 * wyv;
            const float w1 = wx1 * wyv;
            const float w2 = wx2 * wyv;
            sim->u[idx + 0] += w0 * (vx + c00 * dx0 + dy_term);
            sim->u[idx + 1] += w1 * (vx + c00 * dx1 + dy_term);
            sim->u[idx + 2] += w2 * (vx + c00 * dx2 + dy_term);
            sim->u_w[idx + 0] += w0;
            sim->u_w[idx + 1] += w1;
            sim->u_w[idx + 2] += w2;
        }
    }

    /* Staggered v-faces at (i + 0.5, j) — branchless inner 3x3 */
    {
        const float qx = px - 0.5f;
        const float qy = py;
        const int bx = clampi_val((int)floorf(qx - 0.5f), 0, nx - 3);
        const int by = clampi_val((int)floorf(qy - 0.5f), 0, ny - 2);
        const float fx = qx - (float)bx;
        const float fy = qy - (float)by;

        const float wx0 = 0.5f * (1.5f - fx) * (1.5f - fx);
        const float wx1 = 0.75f - (fx - 1.0f) * (fx - 1.0f);
        const float wx2 = 0.5f * (fx - 0.5f) * (fx - 0.5f);
        const float wy[3] = {
            0.5f * (1.5f - fy) * (1.5f - fy),
            0.75f - (fy - 1.0f) * (fy - 1.0f),
            0.5f * (fy - 0.5f) * (fy - 0.5f)
        };
        const float dx0 = -fx;
        const float dx1 = 1.0f - fx;
        const float dx2 = 2.0f - fx;

        for (int oy = 0; oy < 3; oy++) {
            const float wyv = wy[oy];
            const float dy_term = c11 * ((float)oy - fy);
            const int idx = (by + oy) * nx + bx;
            const float w0 = wx0 * wyv;
            const float w1 = wx1 * wyv;
            const float w2 = wx2 * wyv;
            sim->v[idx + 0] += w0 * (vy + c10 * dx0 + dy_term);
            sim->v[idx + 1] += w1 * (vy + c10 * dx1 + dy_term);
            sim->v[idx + 2] += w2 * (vy + c10 * dx2 + dy_term);
            sim->v_w[idx + 0] += w0;
            sim->v_w[idx + 1] += w1;
            sim->v_w[idx + 2] += w2;
        }
    }
}

static void relax_particle_density(FluidSim *sim)
{
    const int nx = sim->nx;
    const int ny = sim->ny;
    const int n_p = sim->num_particles;
    const float *dens = sim->density;

    #pragma omp parallel for schedule(static) num_threads(8) if (n_p >= 18000)
    for (int p = 0; p < n_p; p++) {
        float px = sim->px[p];
        float py = sim->py[p];
        const int ci = clampi_val((int)px, 1, nx - 2);
        const int cj = clampi_val((int)py, 1, ny - 2);
        const int idx = cj * nx + ci;
        if (dens[idx] > 1.05f) {
            const float gx = dens[idx + 1] - dens[idx - 1];
            const float gy = dens[idx + nx] - dens[idx - nx];
            px -= clampf_val(gx * 0.045f, -0.18f, 0.18f);
            py -= clampf_val(gy * 0.045f, -0.18f, 0.18f);
            resolve_particle_solid_sdf(sim, &px, &py, &sim->vx[p], &sim->vy[p]);
            sim->px[p] = px;
            sim->py[p] = py;
        }
    }
}

void fluid_sim_step(FluidSim *sim, const AppSettings *settings, float dt)
{
    if (!sim || !settings) return;
    if (dt <= 0.0f) return;
    if (dt > 1.0f / 60.0f) dt = 1.0f / 60.0f;

    const double t0 = now_ms();

    if (sim->solid_dirty) {
        rebuild_solid_geometry(sim);
    }

    /* 1. Continuous preset emitters (Logo Waterfall & Twin Jets), resolution-scaled */
    if (settings->sim_spigot_flow > 0) {
        const float flow = (float)settings->sim_spigot_flow / 100.0f;
        const float res_scale = (float)sim->nx / 192.0f;
        const float rate = 268.0f * res_scale * res_scale * flow;
        sim->emitter_accum += rate * dt;
        const int to_spawn = (int)sim->emitter_accum;
        sim->emitter_accum -= (float)to_spawn;

        if (to_spawn > 0) {
            if (settings->sim_preset == SIM_PRESET_LOGO_WATERFALL) {
                const float ex = (float)sim->nx * 0.5f;
                const float ey = 2.5f + 1.0f * res_scale;
                fluid_sim_emit_blob(sim, ex, ey, 0.0f, (18.0f + 18.0f * flow) * res_scale,
                                    2.2f * res_scale, to_spawn);
            } else if (settings->sim_preset == SIM_PRESET_TWIN_JETS) {
                const int half = (to_spawn + 1) / 2;
                const float ey = (float)sim->ny * 0.38f;
                const float spd = (34.0f + 28.0f * flow) * res_scale;
                const float margin = 2.5f + 1.2f * res_scale;
                fluid_sim_emit_blob(sim, margin, ey, spd, -4.0f * res_scale,
                                    1.8f * res_scale, half);
                fluid_sim_emit_blob(sim, (float)sim->nx - margin, ey, -spd, -4.0f * res_scale,
                                    1.8f * res_scale, half);
            }
        }
    }

    const int nx = sim->nx;
    const int ny = sim->ny;
    const int nxp = nx + 1;
    const int n_cells = nx * ny;
    const int n_u = nxp * ny;
    const int n_v = nx * (ny + 1);
    const int n_p = sim->num_particles;

    /* 2. Zero MAC grid accumulators */
    memset(sim->u, 0, (size_t)n_u * sizeof(float));
    memset(sim->u_w, 0, (size_t)n_u * sizeof(float));
    memset(sim->u_valid, 0, (size_t)n_u * sizeof(uint8_t));
    memset(sim->v, 0, (size_t)n_v * sizeof(float));
    memset(sim->v_w, 0, (size_t)n_v * sizeof(float));
    memset(sim->v_valid, 0, (size_t)n_v * sizeof(uint8_t));
    memset(sim->density, 0, (size_t)n_cells * sizeof(float));

    /* 3. APIC Quadratic B-Spline P2G Transfer (Lock-free Red-Black Strip Parallel on High+ tiers) */
    if (n_p >= 18000 && ny >= 128) {
        int counts[FLUID_P2G_STRIPS];
        memset(counts, 0, sizeof(counts));
        const float inv_strip_h = (float)FLUID_P2G_STRIPS / (float)ny;

        for (int p = 0; p < n_p; p++) {
            int s = (int)(sim->py[p] * inv_strip_h);
            if (s < 0) s = 0;
            if (s >= FLUID_P2G_STRIPS) s = FLUID_P2G_STRIPS - 1;
            counts[s]++;
        }

        int acc = 0;
        for (int s = 0; s < FLUID_P2G_STRIPS; s++) {
            sim->strip_offset[s] = acc;
            sim->strip_cursor[s] = acc;
            acc += counts[s];
        }
        sim->strip_offset[FLUID_P2G_STRIPS] = acc;

        for (int p = 0; p < n_p; p++) {
            int s = (int)(sim->py[p] * inv_strip_h);
            if (s < 0) s = 0;
            if (s >= FLUID_P2G_STRIPS) s = FLUID_P2G_STRIPS - 1;
            sim->strip_indices[sim->strip_cursor[s]++] = p;
        }

        /* Two conflict-free passes: even strips (0,2,..,14) then odd strips (1,3,..,15) */
        for (int parity = 0; parity < 2; parity++) {
            #pragma omp parallel for schedule(dynamic, 1) num_threads(8)
            for (int k = 0; k < FLUID_P2G_STRIPS / 2; k++) {
                const int s = k * 2 + parity;
                const int beg = sim->strip_offset[s];
                const int end = sim->strip_offset[s + 1];
                for (int idx = beg; idx < end; idx++) {
                    p2g_scatter_particle(sim, sim->strip_indices[idx], nx, ny, nxp);
                }
            }
        }
    } else {
        for (int p = 0; p < n_p; p++) {
            p2g_scatter_particle(sim, p, nx, ny, nxp);
        }
    }

    /* 4. Normalize face velocities + classify cells + build smooth liquid_phi */
    float g_mag = 56.0f * ((float)ny / 96.0f);
    if (settings->sim_gravity == SIM_GRAV_ZERO) g_mag = 0.0f;
    else if (settings->sim_gravity == SIM_GRAV_LOW) g_mag *= 0.4f;
    else if (settings->sim_gravity == SIM_GRAV_HIGH) g_mag *= 1.8f;

    const float gx = sim->gravity_tilt_x * g_mag;
    const float gy = sim->gravity_tilt_y * g_mag;

    #pragma omp parallel for schedule(static) num_threads(8) if (n_u >= 65536)
    for (int i = 0; i < n_u; i++) {
        if (sim->u_theta[i] <= 1e-4f) {
            sim->u[i] = 0.0f;
            sim->u_valid[i] = 0;
        } else if (sim->u_w[i] > 1e-6f) {
            sim->u[i] = sim->u[i] / sim->u_w[i] + gx * dt;
            sim->u_valid[i] = 1;
        }
    }

    #pragma omp parallel for schedule(static) num_threads(8) if (n_v >= 65536)
    for (int i = 0; i < n_v; i++) {
        if (sim->v_theta[i] <= 1e-4f) {
            sim->v[i] = 0.0f;
            sim->v_valid[i] = 0;
        } else if (sim->v_w[i] > 1e-6f) {
            sim->v[i] = sim->v[i] / sim->v_w[i] + gy * dt;
            sim->v_valid[i] = 1;
        }
    }

    #pragma omp parallel for schedule(static) num_threads(8) if (n_cells >= 65536)
    for (int i = 0; i < n_cells; i++) {
        if (sim->solid_sdf[i] <= 0.0f) {
            sim->cell_type[i] = FLUID_CELL_SOLID;
            sim->liquid_phi[i] = 1.0f;
        } else if (sim->density[i] > 0.05f) {
            sim->cell_type[i] = FLUID_CELL_FLUID;
            sim->liquid_phi[i] = clampf_val(0.35f - sim->density[i], -1.0f, -0.05f);
        } else {
            sim->cell_type[i] = FLUID_CELL_AIR;
            sim->liquid_phi[i] = 0.65f;
        }
    }

    /* 5. Solve Pressure Poisson Equation via Matrix-Free MGPCG + Wall LCP */
    solve_pressure_mgpcg(sim, dt);

    /* 6. Apply Pressure Gradient Projection (with Ghost-Fluid free-surface scaling) */
    #pragma omp parallel for schedule(static) num_threads(8) if (n_cells >= 65536)
    for (int j = 0; j < ny; j++) {
        const int u_row = j * nxp;
        const int c_row = j * nx;
        for (int i = 1; i < nx; i++) {
            const int uidx = u_row + i;
            if (sim->u_theta[uidx] <= 1e-4f) {
                sim->u[uidx] = 0.0f;
                continue;
            }
            const int lidx = c_row + (i - 1);
            const int ridx = c_row + i;
            const uint8_t lt = sim->cell_type[lidx];
            const uint8_t rt = sim->cell_type[ridx];
            if (lt == FLUID_CELL_FLUID && rt == FLUID_CELL_FLUID) {
                sim->u[uidx] -= dt * (sim->pressure[ridx] - sim->pressure[lidx]);
                sim->u_valid[uidx] = 1;
            } else if (lt == FLUID_CELL_FLUID && rt == FLUID_CELL_AIR) {
                const float th = clampf_val(-sim->liquid_phi[lidx] / fmaxf(sim->liquid_phi[ridx] - sim->liquid_phi[lidx], 1e-3f), 0.15f, 1.0f);
                sim->u[uidx] += dt * (sim->pressure[lidx] / th);
                sim->u_valid[uidx] = 1;
            } else if (lt == FLUID_CELL_AIR && rt == FLUID_CELL_FLUID) {
                const float th = clampf_val(-sim->liquid_phi[ridx] / fmaxf(sim->liquid_phi[lidx] - sim->liquid_phi[ridx], 1e-3f), 0.15f, 1.0f);
                sim->u[uidx] -= dt * (sim->pressure[ridx] / th);
                sim->u_valid[uidx] = 1;
            }
        }
    }

    #pragma omp parallel for schedule(static) num_threads(8) if (n_cells >= 65536)
    for (int j = 1; j < ny; j++) {
        const int v_row = j * nx;
        const int t_row = (j - 1) * nx;
        const int b_row = j * nx;
        for (int i = 0; i < nx; i++) {
            const int vidx = v_row + i;
            if (sim->v_theta[vidx] <= 1e-4f) {
                sim->v[vidx] = 0.0f;
                continue;
            }
            const int tidx = t_row + i;
            const int bidx = b_row + i;
            const uint8_t tt = sim->cell_type[tidx];
            const uint8_t bt = sim->cell_type[bidx];
            if (tt == FLUID_CELL_FLUID && bt == FLUID_CELL_FLUID) {
                sim->v[vidx] -= dt * (sim->pressure[bidx] - sim->pressure[tidx]);
                sim->v_valid[vidx] = 1;
            } else if (tt == FLUID_CELL_FLUID && bt == FLUID_CELL_AIR) {
                const float th = clampf_val(-sim->liquid_phi[tidx] / fmaxf(sim->liquid_phi[bidx] - sim->liquid_phi[tidx], 1e-3f), 0.15f, 1.0f);
                sim->v[vidx] += dt * (sim->pressure[tidx] / th);
                sim->v_valid[vidx] = 1;
            } else if (tt == FLUID_CELL_AIR && bt == FLUID_CELL_FLUID) {
                const float th = clampf_val(-sim->liquid_phi[bidx] / fmaxf(sim->liquid_phi[tidx] - sim->liquid_phi[bidx], 1e-3f), 0.15f, 1.0f);
                sim->v[vidx] -= dt * (sim->pressure[bidx] / th);
                sim->v_valid[vidx] = 1;
            }
        }
    }

    /* 7. Extrapolate face velocities across free surface + compute vorticity diagnostic */
    extrapolate_velocities(sim);

    #pragma omp parallel for schedule(static) num_threads(8) if (n_cells >= 65536)
    for (int j = 1; j < ny - 1; j++) {
        for (int i = 1; i < nx - 1; i++) {
            const int idx = j * nx + i;
            if (sim->cell_type[idx] != FLUID_CELL_FLUID) {
                sim->vorticity[idx] = 0.0f;
                continue;
            }
            const float dv_dx = 0.5f * (
                (sim->v[j * nx + (i + 1)] + sim->v[(j + 1) * nx + (i + 1)]) -
                (sim->v[j * nx + (i - 1)] + sim->v[(j + 1) * nx + (i - 1)])
            ) * 0.5f;
            const float du_dy = 0.5f * (
                (sim->u[(j + 1) * nxp + i] + sim->u[(j + 1) * nxp + (i + 1)]) -
                (sim->u[(j - 1) * nxp + i] + sim->u[(j - 1) * nxp + (i + 1)])
            ) * 0.5f;
            sim->vorticity[idx] = dv_dx - du_dy;
        }
    }

    /* 8. APIC Quadratic B-Spline G2P Transfer + Advection + Smooth SDF Collision */
    const float visc_damp = fmaxf(0.5f, 1.0f - ((float)settings->sim_viscosity * 0.04f) * dt);
    const float max_speed = (float)nx * 1.15f;

    #pragma omp parallel for schedule(static) num_threads(8) if (n_p >= 18000)
    for (int p = 0; p < n_p; p++) {
        float px = sim->px[p];
        float py = sim->py[p];

        float new_vx = 0.0f, new_vy = 0.0f;
        float nc00 = 0.0f, nc01 = 0.0f, nc10 = 0.0f, nc11 = 0.0f;

        /* Gather u & affine row 0 (branchless 3x3) */
        {
            const float qx = px;
            const float qy = py - 0.5f;
            const int bx = clampi_val((int)floorf(qx - 0.5f), 0, nx - 2);
            const int by = clampi_val((int)floorf(qy - 0.5f), 0, ny - 3);
            const float fx = qx - (float)bx;
            const float fy = qy - (float)by;

            const float wx0 = 0.5f * (1.5f - fx) * (1.5f - fx);
            const float wx1 = 0.75f - (fx - 1.0f) * (fx - 1.0f);
            const float wx2 = 0.5f * (fx - 0.5f) * (fx - 0.5f);
            const float wy[3] = {
                0.5f * (1.5f - fy) * (1.5f - fy),
                0.75f - (fy - 1.0f) * (fy - 1.0f),
                0.5f * (fy - 0.5f) * (fy - 0.5f)
            };
            const float dx0 = -fx;
            const float dx1 = 1.0f - fx;
            const float dx2 = 2.0f - fx;

            for (int oy = 0; oy < 3; oy++) {
                const float wyv = wy[oy];
                const float dy = (float)oy - fy;
                const int idx = (by + oy) * nxp + bx;
                const float w0 = wx0 * wyv * sim->u[idx + 0];
                const float w1 = wx1 * wyv * sim->u[idx + 1];
                const float w2 = wx2 * wyv * sim->u[idx + 2];
                const float row_sum = w0 + w1 + w2;
                new_vx += row_sum;
                nc00 += w0 * dx0 + w1 * dx1 + w2 * dx2;
                nc01 += row_sum * dy;
            }
            nc00 *= 4.0f;
            nc01 *= 4.0f;
        }

        /* Gather v & affine row 1 (branchless 3x3) */
        {
            const float qx = px - 0.5f;
            const float qy = py;
            const int bx = clampi_val((int)floorf(qx - 0.5f), 0, nx - 3);
            const int by = clampi_val((int)floorf(qy - 0.5f), 0, ny - 2);
            const float fx = qx - (float)bx;
            const float fy = qy - (float)by;

            const float wx0 = 0.5f * (1.5f - fx) * (1.5f - fx);
            const float wx1 = 0.75f - (fx - 1.0f) * (fx - 1.0f);
            const float wx2 = 0.5f * (fx - 0.5f) * (fx - 0.5f);
            const float wy[3] = {
                0.5f * (1.5f - fy) * (1.5f - fy),
                0.75f - (fy - 1.0f) * (fy - 1.0f),
                0.5f * (fy - 0.5f) * (fy - 0.5f)
            };
            const float dx0 = -fx;
            const float dx1 = 1.0f - fx;
            const float dx2 = 2.0f - fx;

            for (int oy = 0; oy < 3; oy++) {
                const float wyv = wy[oy];
                const float dy = (float)oy - fy;
                const int idx = (by + oy) * nx + bx;
                const float w0 = wx0 * wyv * sim->v[idx + 0];
                const float w1 = wx1 * wyv * sim->v[idx + 1];
                const float w2 = wx2 * wyv * sim->v[idx + 2];
                const float row_sum = w0 + w1 + w2;
                new_vy += row_sum;
                nc10 += w0 * dx0 + w1 * dx1 + w2 * dx2;
                nc11 += row_sum * dy;
            }
            nc10 *= 4.0f;
            nc11 *= 4.0f;
        }

        new_vx = clampf_val(new_vx * visc_damp, -max_speed, max_speed);
        new_vy = clampf_val(new_vy * visc_damp, -max_speed, max_speed);

        px += new_vx * dt;
        py += new_vy * dt;

        resolve_particle_solid_sdf(sim, &px, &py, &new_vx, &new_vy);

        sim->px[p] = px;
        sim->py[p] = py;
        sim->vx[p] = new_vx;
        sim->vy[p] = new_vy;
        sim->c00[p] = nc00 * visc_damp;
        sim->c01[p] = nc01 * visc_damp;
        sim->c10[p] = nc10 * visc_damp;
        sim->c11[p] = nc11 * visc_damp;
    }

    /* 9. Cache-local grid density-gradient relaxation to keep calm pools even */
    relax_particle_density(sim);

    sim->last_step_ms = now_ms() - t0;
}

void fluid_sim_sample(const FluidSim *sim, float norm_x, float norm_y,
                      float *out_density, float *out_vx, float *out_vy,
                      float *out_vorticity, float *out_pressure, float *out_user_wall)
{
    if (!sim) return;

    const float gx = clampf_val(norm_x * (float)sim->nx, 0.5f, (float)sim->nx - 1.5f);
    const float gy = clampf_val(norm_y * (float)sim->ny, 0.5f, (float)sim->ny - 1.5f);

    const int i0 = clampi_val((int)floorf(gx - 0.5f), 0, sim->nx - 2);
    const int j0 = clampi_val((int)floorf(gy - 0.5f), 0, sim->ny - 2);
    const float fx = clampf_val((gx - 0.5f) - (float)i0, 0.0f, 1.0f);
    const float fy = clampf_val((gy - 0.5f) - (float)j0, 0.0f, 1.0f);

    const int idx00 = j0 * sim->nx + i0;
    const int idx10 = idx00 + 1;
    const int idx01 = idx00 + sim->nx;
    const int idx11 = idx01 + 1;

    const float w00 = (1.0f - fx) * (1.0f - fy);
    const float w10 = fx * (1.0f - fy);
    const float w01 = (1.0f - fx) * fy;
    const float w11 = fx * fy;

    if (out_density) {
        *out_density = w00 * sim->density[idx00] + w10 * sim->density[idx10] +
                       w01 * sim->density[idx01] + w11 * sim->density[idx11];
    }
    if (out_vorticity) {
        *out_vorticity = w00 * sim->vorticity[idx00] + w10 * sim->vorticity[idx10] +
                         w01 * sim->vorticity[idx01] + w11 * sim->vorticity[idx11];
    }
    if (out_pressure) {
        *out_pressure = w00 * sim->pressure[idx00] + w10 * sim->pressure[idx10] +
                        w01 * sim->pressure[idx01] + w11 * sim->pressure[idx11];
    }
    if (out_user_wall) {
        *out_user_wall = w00 * sim->user_wall_sdf[idx00] + w10 * sim->user_wall_sdf[idx10] +
                         w01 * sim->user_wall_sdf[idx01] + w11 * sim->user_wall_sdf[idx11];
    }
    if (out_vx) {
        const int nxp = sim->nx + 1;
        const int ui = clampi_val((int)gx, 0, sim->nx - 1);
        const int uj = clampi_val((int)gy, 0, sim->ny - 1);
        *out_vx = 0.5f * (sim->u[uj * nxp + ui] + sim->u[uj * nxp + ui + 1]);
    }
    if (out_vy) {
        const int vi = clampi_val((int)gx, 0, sim->nx - 1);
        const int vj = clampi_val((int)gy, 0, sim->ny - 1);
        *out_vy = 0.5f * (sim->v[vj * sim->nx + vi] + sim->v[(vj + 1) * sim->nx + vi]);
    }
}
