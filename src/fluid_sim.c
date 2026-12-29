#define _POSIX_C_SOURCE 200809L
#include "fluid_sim_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _OPENMP
#include <omp.h>
#endif

#if defined(__wasm_simd128__)
#include <wasm_simd128.h>
#endif

static inline float fast_hypot(float x, float y)
{
    return sqrtf(x * x + y * y);
}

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

static void rebuild_solid_geometry(FluidSim *sim)
{
    const int nx = sim->nx;
    const int ny = sim->ny;
    const int nxp = nx + 1;
    const int nyp = ny + 1;
    const int g_threads = fluid_omp_threads(4);
    (void)g_threads;

    /* 1. Combine outer domain walls, user-painted walls, and active physics letters */
    #pragma omp parallel for schedule(static) num_threads(g_threads) if (nx * ny >= 65536)
    for (int j = 0; j < ny; j++) {
        const float d_top = (float)j - 0.5f;
        const float d_bot = (float)(ny - 1 - j) - 0.5f;
        const float dy_wall = fminf(d_top, d_bot);
        const int row = j * nx;
        for (int i = 0; i < nx; i++) {
            const int idx = row + i;
            const float d_left = (float)i - 0.5f;
            const float d_right = (float)(nx - 1 - i) - 0.5f;
            float d = fminf(fminf(d_left, d_right), dy_wall);

            if (sim->user_wall_sdf[idx] < d) {
                d = sim->user_wall_sdf[idx];
            }
            if (sim->rigid_sdf[idx] < d) {
                d = sim->rigid_sdf[idx];
            }
            sim->solid_sdf[idx] = d;
        }
    }

    /* 2. Interpolate nodal SDF at grid corners (nx+1) x (ny+1) */
    #pragma omp parallel for schedule(static) num_threads(g_threads) if (nx * ny >= 65536)
    for (int j = 0; j < nyp; j++) {
        const int j0 = clampi_val(j - 1, 0, ny - 1);
        const int j1 = clampi_val(j, 0, ny - 1);
        const int r0 = j0 * nx;
        const int r1 = j1 * nx;
        const int nr = j * nxp;
        for (int i = 0; i < nxp; i++) {
            const int i0 = clampi_val(i - 1, 0, nx - 1);
            const int i1 = clampi_val(i, 0, nx - 1);
            const float s = 0.25f * (
                sim->solid_sdf[r0 + i0] +
                sim->solid_sdf[r0 + i1] +
                sim->solid_sdf[r1 + i0] +
                sim->solid_sdf[r1 + i1]
            );
            sim->node_sdf[nr + i] = s;
        }
    }

    /* 3. Compute Variational Face-Aperture fractions theta_f in [0, 1] */
    #pragma omp parallel num_threads(g_threads) if (nx * ny >= 65536)
    {
        #pragma omp for schedule(static) nowait
        for (int j = 0; j < ny; j++) {
            for (int i = 0; i <= nx; i++) {
                const int u_idx = j * nxp + i;
                if (i <= 1 || i >= nx - 1 || j == 0 || j == ny - 1) {
                    sim->u_theta[u_idx] = 0.0f;
                } else {
                    const float pa = sim->node_sdf[j * nxp + i];
                    const float pb = sim->node_sdf[(j + 1) * nxp + i];
                    const float th = open_aperture_fraction(pa, pb);
                    sim->u_theta[u_idx] = (th < 0.05f) ? 0.0f : th;
                }
            }
        }

        #pragma omp for schedule(static) nowait
        for (int j = 0; j <= ny; j++) {
            for (int i = 0; i < nx; i++) {
                const int v_idx = j * nx + i;
                if (j <= 1 || j >= ny - 1 || i == 0 || i == nx - 1) {
                    sim->v_theta[v_idx] = 0.0f;
                } else {
                    const float pa = sim->node_sdf[j * nxp + i];
                    const float pb = sim->node_sdf[j * nxp + (i + 1)];
                    const float th = open_aperture_fraction(pa, pb);
                    sim->v_theta[v_idx] = (th < 0.05f) ? 0.0f : th;
                }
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
    sim->grav_point_x = (float)nx * 0.5f;
    sim->grav_point_y = (float)ny * 0.5f;
    sim->grav_letter_idx = -1;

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

    /* +4 float tail padding guarantees 4-wide SIMD loads at the last cell stay in-bounds */
    sim->u = (float *)calloc(n_u + 4, sizeof(float));
    sim->u_w = (float *)calloc(n_u + 4, sizeof(float));
    sim->u_theta = (float *)calloc(n_u + 4, sizeof(float));
    sim->u_valid = (uint8_t *)calloc(n_u + 4, sizeof(uint8_t));

    sim->v = (float *)calloc(n_v + 4, sizeof(float));
    sim->v_w = (float *)calloc(n_v + 4, sizeof(float));
    sim->v_theta = (float *)calloc(n_v + 4, sizeof(float));
    sim->v_valid = (uint8_t *)calloc(n_v + 4, sizeof(uint8_t));

    sim->user_wall_sdf = (float *)malloc(n_cells * sizeof(float));
    sim->logo_sdf = (float *)malloc(n_cells * sizeof(float));
    sim->rigid_sdf = (float *)malloc(n_cells * sizeof(float));
    sim->rigid_vx = (float *)calloc(n_cells, sizeof(float));
    sim->rigid_vy = (float *)calloc(n_cells, sizeof(float));
    sim->solid_sdf = (float *)malloc(n_cells * sizeof(float));
    sim->node_sdf = (float *)malloc(n_nodes * sizeof(float));
    sim->liquid_phi = (float *)calloc(n_cells, sizeof(float));
    sim->density = (float *)calloc(n_cells, sizeof(float));
    sim->pressure = (float *)calloc(n_cells, sizeof(float));
    sim->vorticity = (float *)calloc(n_cells, sizeof(float));
    sim->impact_foam = (float *)calloc(n_cells, sizeof(float));
    sim->pcg_r = (float *)calloc(n_cells, sizeof(float));
    sim->pcg_z = (float *)calloc(n_cells, sizeof(float));
    sim->pcg_p = (float *)calloc(n_cells, sizeof(float));
    sim->pcg_ap = (float *)calloc(n_cells, sizeof(float));
    sim->pcg_b0 = (float *)calloc(n_cells, sizeof(float));
    sim->cell_type = (uint8_t *)calloc(n_cells, sizeof(uint8_t));
    sim->wall_adj = (uint8_t *)calloc(n_cells, sizeof(uint8_t));

    if (!sim->px || !sim->py || !sim->vx || !sim->vy ||
        !sim->c00 || !sim->c01 || !sim->c10 || !sim->c11 ||
        !sim->strip_indices ||
        !sim->u || !sim->u_w || !sim->u_theta || !sim->u_valid ||
        !sim->v || !sim->v_w || !sim->v_theta || !sim->v_valid ||
        !sim->user_wall_sdf || !sim->logo_sdf ||
        !sim->rigid_sdf || !sim->rigid_vx || !sim->rigid_vy ||
        !sim->solid_sdf || !sim->node_sdf ||
        !sim->liquid_phi || !sim->density || !sim->pressure || !sim->vorticity ||
        !sim->impact_foam ||
        !sim->pcg_r || !sim->pcg_z || !sim->pcg_p || !sim->pcg_ap || !sim->pcg_b0 ||
        !sim->cell_type || !sim->wall_adj) {
        fluid_sim_free(sim);
        return false;
    }

    for (size_t i = 0; i < n_cells; i++) {
        sim->user_wall_sdf[i] = 1000.0f;
        sim->logo_sdf[i] = 1000.0f;
        sim->rigid_sdf[i] = 1000.0f;
    }

    rigid_world_init(&sim->letters);

    /* Build Geometric Multigrid hierarchy down to ~12x6 or 8x4 */
    int lnx = nx;
    int lny = ny;
    sim->mg_levels = 0;
    while (sim->mg_levels < FLUID_MAX_MG_LEVELS && lnx >= 8 && lny >= 4) {
        if (!fluid_mg_alloc_level(&sim->mg[sim->mg_levels], lnx, lny)) {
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
    free(sim->rigid_sdf);
    free(sim->rigid_vx);
    free(sim->rigid_vy);
    free(sim->solid_sdf);
    free(sim->node_sdf);
    free(sim->liquid_phi);
    free(sim->density);
    free(sim->pressure);
    free(sim->vorticity);
    free(sim->impact_foam);
    free(sim->pcg_r);
    free(sim->pcg_z);
    free(sim->pcg_p);
    free(sim->pcg_ap);
    free(sim->pcg_b0);
    free(sim->cell_type);
    free(sim->wall_adj);

    for (int l = 0; l < sim->mg_levels; l++) {
        fluid_mg_free_level(&sim->mg[l]);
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
    sim->has_user_walls = false;
    sim->solid_dirty = true;
}

void fluid_sim_clear_flow_nodes(FluidSim *sim)
{
    if (!sim) return;
    memset(sim->emitters, 0, sizeof(sim->emitters));
    memset(sim->drains, 0, sizeof(sim->drains));
}

void fluid_sim_clear_all_objects(FluidSim *sim)
{
    if (!sim) return;
    fluid_sim_clear_user_walls(sim);
    fluid_sim_clear_flow_nodes(sim);
    rigid_world_clear(&sim->letters);
    sim->grav_letter_idx = -1;
    if (sim->rigid_sdf) {
        const int n = sim->nx * sim->ny;
        for (int i = 0; i < n; i++) {
            sim->rigid_sdf[i] = 1000.0f;
            sim->rigid_vx[i] = 0.0f;
            sim->rigid_vy[i] = 0.0f;
        }
    }
    sim->solid_dirty = true;
}

int fluid_sim_emitter_count(const FluidSim *sim)
{
    if (!sim) return 0;
    int c = 0;
    for (int i = 0; i < FLUID_MAX_FLOW_EMITTERS; i++) {
        if (sim->emitters[i].active) c++;
    }
    return c;
}

int fluid_sim_drain_count(const FluidSim *sim)
{
    if (!sim) return 0;
    int c = 0;
    for (int i = 0; i < FLUID_MAX_FLOW_DRAINS; i++) {
        if (sim->drains[i].active) c++;
    }
    return c;
}

int fluid_sim_add_emitter(FluidSim *sim, float gx, float gy)
{
    if (!sim) return -1;
    for (int i = 0; i < FLUID_MAX_FLOW_EMITTERS; i++) {
        if (!sim->emitters[i].active) {
            sim->emitters[i].active = true;
            sim->emitters[i].kind = FLOW_NODE_SPIGOT;
            sim->emitters[i].gx = clampf_val(gx, 3.0f, (float)sim->nx - 3.0f);
            sim->emitters[i].gy = clampf_val(gy, 3.0f, (float)sim->ny - 3.0f);
            sim->emitters[i].dir_x = 0.0f;
            sim->emitters[i].dir_y = 1.0f;
            sim->emitters[i].accum = 0.0f;
            return i;
        }
    }
    return -1;
}

int fluid_sim_add_drain(FluidSim *sim, float gx, float gy)
{
    if (!sim) return -1;
    for (int i = 0; i < FLUID_MAX_FLOW_DRAINS; i++) {
        if (!sim->drains[i].active) {
            sim->drains[i].active = true;
            sim->drains[i].kind = FLOW_NODE_DRAIN;
            sim->drains[i].gx = clampf_val(gx, 3.0f, (float)sim->nx - 3.0f);
            sim->drains[i].gy = clampf_val(gy, 3.0f, (float)sim->ny - 3.0f);
            sim->drains[i].dir_x = 0.0f;
            sim->drains[i].dir_y = 0.0f;
            sim->drains[i].accum = 0.0f;
            return i;
        }
    }
    return -1;
}

bool fluid_sim_remove_flow_node_near(FluidSim *sim, float gx, float gy, float radius)
{
    if (!sim || radius <= 0.0f) return false;
    const float r2 = radius * radius;
    float best_d2 = r2;
    int best_kind = -1;
    int best_idx = -1;

    for (int i = 0; i < FLUID_MAX_FLOW_EMITTERS; i++) {
        if (!sim->emitters[i].active) continue;
        const float dx = sim->emitters[i].gx - gx;
        const float dy = sim->emitters[i].gy - gy;
        const float d2 = dx * dx + dy * dy;
        if (d2 <= best_d2) {
            best_d2 = d2;
            best_kind = 0;
            best_idx = i;
        }
    }
    for (int i = 0; i < FLUID_MAX_FLOW_DRAINS; i++) {
        if (!sim->drains[i].active) continue;
        const float dx = sim->drains[i].gx - gx;
        const float dy = sim->drains[i].gy - gy;
        const float d2 = dx * dx + dy * dy;
        if (d2 <= best_d2) {
            best_d2 = d2;
            best_kind = 1;
            best_idx = i;
        }
    }

    if (best_kind == 0) {
        sim->emitters[best_idx].active = false;
        return true;
    }
    if (best_kind == 1) {
        sim->drains[best_idx].active = false;
        return true;
    }
    return false;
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

    sim->num_particles = 0;
    sim->recycle_cursor = 0;
    sim->emitter_accum = 0.0f;
    sim->gravity_tilt_x = 0.0f;
    sim->gravity_tilt_y = 1.0f;
    sim->grav_point_x = (float)sim->nx * 0.5f;
    sim->grav_point_y = (float)sim->ny * 0.5f;
    sim->grav_letter_idx = -1;

    rigid_world_clear(&sim->letters);
    fluid_sim_clear_flow_nodes(sim);

    const size_t n_cells = (size_t)sim->nx * (size_t)sim->ny;
    memset(sim->u, 0, (size_t)(sim->nx + 1) * (size_t)sim->ny * sizeof(float));
    memset(sim->v, 0, (size_t)sim->nx * (size_t)(sim->ny + 1) * sizeof(float));
    memset(sim->pressure, 0, n_cells * sizeof(float));
    memset(sim->density, 0, n_cells * sizeof(float));
    memset(sim->vorticity, 0, n_cells * sizeof(float));
    memset(sim->impact_foam, 0, n_cells * sizeof(float));

    const float nx = (float)sim->nx;
    const float ny = (float)sim->ny;

    /* 1. Spawn preset physics letters & flow nodes BEFORE filling water so
     *    particles never overlap inside solid letters on frame 0. */
    switch (preset) {
        case SIM_PRESET_FLOATING_LOGO:
            if (sim->logo_obstacle_enabled) {
                /* Hero ASCIIUI starts static in place; clicking or dragging any letter
                 * wakes it into dynamic floating physics. */
                rigid_world_spawn_word(&sim->letters, "ASCIIUI", 2, LETTER_BODY_PIN,
                                       nx * 0.50f, ny * 0.49f, sim->nx, sim->ny, true, false);
            }
            break;

        case SIM_PRESET_LOGO_COLLAPSE:
            if (sim->logo_obstacle_enabled) {
                rigid_world_spawn_word(&sim->letters, "ASCIIUI", 2, LETTER_BODY_FLOAT,
                                       nx * 0.50f, ny * 0.19f, sim->nx, sim->ny, true, false);
            }
            break;

        case SIM_PRESET_GLYPH_PACHINKO: {
            /* Staggered pinned glyph pegs + 2 top mini-spigots + tumbling letters */
            static const char k_pegs_top[4] = { '+', 'O', 'O', '+' };
            static const char k_pegs_mid[3] = { '/', '+', '\\' };
            for (int i = 0; i < 4; i++) {
                const float px = nx * (0.20f + 0.20f * (float)i);
                rigid_world_spawn(&sim->letters, k_pegs_top[i], 1, LETTER_BODY_PIN,
                                  px, ny * 0.34f, sim->nx, sim->ny, false, false);
            }
            for (int i = 0; i < 3; i++) {
                const float px = nx * (0.30f + 0.20f * (float)i);
                rigid_world_spawn(&sim->letters, k_pegs_mid[i], 1, LETTER_BODY_PIN,
                                  px, ny * 0.56f, sim->nx, sim->ny, false, false);
            }
            fluid_sim_add_emitter(sim, nx * 0.35f, ny * 0.08f);
            fluid_sim_add_emitter(sim, nx * 0.65f, ny * 0.08f);
            rigid_world_spawn_word(&sim->letters, "ASCII", 1, LETTER_BODY_FLOAT,
                                   nx * 0.50f, ny * 0.16f, sim->nx, sim->ny, false, false);
            break;
        }

        case SIM_PRESET_DAM_BREAK:
            if (sim->logo_obstacle_enabled) {
                rigid_world_spawn_word(&sim->letters, "WAVE", 2, LETTER_BODY_FLOAT,
                                       nx * 0.66f, ny * 0.68f, sim->nx, sim->ny, false, false);
            }
            break;

        case SIM_PRESET_LOGO_WATERFALL:
            if (sim->logo_obstacle_enabled) {
                rigid_world_spawn_word(&sim->letters, "ASCIIUI", 2, LETTER_BODY_PIN,
                                       nx * 0.50f, ny * 0.48f, sim->nx, sim->ny, true, false);
            }
            break;

        case SIM_PRESET_TWIN_JETS:
            if (sim->logo_obstacle_enabled) {
                rigid_world_spawn_word(&sim->letters, "XOX", 2, LETTER_BODY_FLOAT,
                                       nx * 0.50f, ny * 0.48f, sim->nx, sim->ny, false, false);
            }
            break;

        case SIM_PRESET_SLOSHING_TANK:
            if (sim->logo_obstacle_enabled) {
                rigid_world_spawn_word(&sim->letters, "ASCIIUI", 2, LETTER_BODY_FLOAT,
                                       nx * 0.50f, ny * 0.52f, sim->nx, sim->ny, true, false);
            }
            break;

        default:
            break;
    }

    rigid_world_rasterize_sdf(&sim->letters, sim->nx, sim->ny,
                              sim->rigid_sdf, sim->rigid_vx, sim->rigid_vy);
    sim->letters.geometry_dirty = false;
    rebuild_solid_geometry(sim);

    /* 2. Fill water volumes around spawned bodies */
    switch (preset) {
        case SIM_PRESET_FLOATING_LOGO:
            /* Half-filled calm basin with floating ASCIIUI letters at the waterline */
            fill_fluid_box(sim, 2.0f, ny * 0.51f, nx - 2.0f, ny - 2.0f, 0.0f, 0.0f, 2);
            break;

        case SIM_PRESET_LOGO_COLLAPSE:
            /* Half-filled calm pool waiting for the title to splash in */
            fill_fluid_box(sim, 2.0f, ny * 0.54f, nx - 2.0f, ny - 2.0f, 0.0f, 0.0f, 2);
            break;

        case SIM_PRESET_GLYPH_PACHINKO:
            fill_fluid_box(sim, 2.0f, ny * 0.84f, nx - 2.0f, ny - 2.0f, 0.0f, 0.0f, 2);
            fill_fluid_box(sim, nx * 0.30f, ny * 0.10f, nx * 0.40f, ny * 0.20f, 0.0f, 14.0f, 2);
            fill_fluid_box(sim, nx * 0.60f, ny * 0.10f, nx * 0.70f, ny * 0.20f, 0.0f, 14.0f, 2);
            break;

        case SIM_PRESET_DAM_BREAK:
            fill_fluid_box(sim, 2.0f, ny * 0.22f, nx * 0.34f, ny - 2.0f, 6.0f, 0.0f, 2);
            break;

        case SIM_PRESET_LOGO_WATERFALL:
            fill_fluid_box(sim, 2.0f, ny * 0.84f, nx - 2.0f, ny - 2.0f, 0.0f, 0.0f, 2);
            fill_fluid_box(sim, nx * 0.44f, 3.0f, nx * 0.56f, ny * 0.22f, 0.0f, 18.0f, 2);
            break;

        case SIM_PRESET_TWIN_JETS:
            fill_fluid_box(sim, 2.0f, ny * 0.84f, nx - 2.0f, ny - 2.0f, 0.0f, 0.0f, 2);
            fill_fluid_box(sim, 4.0f, ny * 0.34f, nx * 0.16f, ny * 0.44f, 44.0f, -6.0f, 2);
            fill_fluid_box(sim, nx * 0.84f, ny * 0.34f, nx - 4.0f, ny * 0.44f, -44.0f, -6.0f, 2);
            break;

        case SIM_PRESET_SLOSHING_TANK:
            for (int j = (int)(ny * 0.52f); j < sim->ny - 2; j++) {
                for (int i = 2; i < sim->nx - 2; i++) {
                    const float t = (float)i / nx;
                    const float surface = ny * (0.56f + 0.16f * cosf(t * 3.14159265f));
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
            const float dist = fast_hypot(cx - gx, cy - gy) - radius;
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
    if (!erase) sim->has_user_walls = true;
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
 * Main Hybrid MAC-APIC Step
 * ============================================================================ */

static void extrapolate_velocities(FluidSim *sim)
{
    const int nx = sim->nx;
    const int ny = sim->ny;
    const int nxp = nx + 1;
    float *restrict u = sim->u;
    float *restrict v = sim->v;
    uint8_t *restrict u_valid = sim->u_valid;
    uint8_t *restrict v_valid = sim->v_valid;

    /* 2 passes of neighbor extrapolation into air around free surface.
     * Using pass tags (pass 0: read 1 -> write 2; pass 1: read 1|2 -> write 3)
     * eliminates both full-grid 2->1 cleanup passes completely. */
    const int g_threads = fluid_omp_threads(4);
    (void)g_threads;
    for (int pass = 0; pass < 2; pass++) {
        const uint8_t write_tag = (uint8_t)(pass + 2);
        #pragma omp parallel for schedule(static) num_threads(g_threads) if (nx * ny >= 65536)
        for (int j = 1; j < ny - 1; j++) {
            const int row = j * nxp;
            for (int i = 1; i < nx; i++) {
                const int idx = row + i;
                if (u_valid[idx]) continue;
                const uint8_t vl = u_valid[idx - 1];
                const uint8_t vr = u_valid[idx + 1];
                const uint8_t vt = u_valid[idx - nxp];
                const uint8_t vb = u_valid[idx + nxp];
                const int ml = (vl > 0 && vl < write_tag);
                const int mr = (vr > 0 && vr < write_tag);
                const int mt = (vt > 0 && vt < write_tag);
                const int mb = (vb > 0 && vb < write_tag);
                const int cnt = ml + mr + mt + mb;
                if (cnt > 0) {
                    float sum = 0.0f;
                    if (ml) sum += u[idx - 1];
                    if (mr) sum += u[idx + 1];
                    if (mt) sum += u[idx - nxp];
                    if (mb) sum += u[idx + nxp];
                    u[idx] = sum / (float)cnt;
                    u_valid[idx] = write_tag;
                }
            }
        }

        #pragma omp parallel for schedule(static) num_threads(g_threads) if (nx * ny >= 65536)
        for (int j = 1; j < ny; j++) {
            const int row = j * nx;
            for (int i = 1; i < nx - 1; i++) {
                const int idx = row + i;
                if (v_valid[idx]) continue;
                const uint8_t vl = v_valid[idx - 1];
                const uint8_t vr = v_valid[idx + 1];
                const uint8_t vt = v_valid[idx - nx];
                const uint8_t vb = v_valid[idx + nx];
                const int ml = (vl > 0 && vl < write_tag);
                const int mr = (vr > 0 && vr < write_tag);
                const int mt = (vt > 0 && vt < write_tag);
                const int mb = (vb > 0 && vb < write_tag);
                const int cnt = ml + mr + mt + mb;
                if (cnt > 0) {
                    float sum = 0.0f;
                    if (ml) sum += v[idx - 1];
                    if (mr) sum += v[idx + 1];
                    if (mt) sum += v[idx - nx];
                    if (mb) sum += v[idx + nx];
                    v[idx] = sum / (float)cnt;
                    v_valid[idx] = write_tag;
                }
            }
        }
    }
}

static inline void resolve_particle_solid_sdf(const FluidSim *sim,
                                              const float *restrict solid_sdf,
                                              float *x, float *y, float *vx, float *vy)
{
    const int nx = sim->nx;
    const int ny = sim->ny;

    *x = clampf_val(*x, 1.55f, (float)nx - 1.55f);
    *y = clampf_val(*y, 1.55f, (float)ny - 1.55f);

    /* Exact Lipschitz fast-path: |grad(SDF)| <= 1 and the furthest bilinear corner
     * is <= sqrt(2) cells from (ci, cj), so solid_sdf[ci,cj] > 1.6f guarantees
     * bilinear phi > 0.18 > 0.08 — skipping 4 bilinear loads for ~85% of particles. */
    const int ci0 = (int)(*x);
    const int cj0 = (int)(*y);
    if (solid_sdf[cj0 * nx + ci0] > 1.6f) {
        return;
    }

    const float sx = *x - 0.5f;
    const float sy = *y - 0.5f;
    const int i0 = clampi_val((int)sx, 0, nx - 2);
    const int j0 = clampi_val((int)sy, 0, ny - 2);
    const float fx = clampf_val(sx - (float)i0, 0.0f, 1.0f);
    const float fy = clampf_val(sy - (float)j0, 0.0f, 1.0f);

    const int row0 = j0 * nx + i0;
    const float s00 = solid_sdf[row0];
    const float s10 = solid_sdf[row0 + 1];
    const float s01 = solid_sdf[row0 + nx];
    const float s11 = solid_sdf[row0 + nx + 1];

    const float phi = (1.0f - fy) * ((1.0f - fx) * s00 + fx * s10) +
                      fy * ((1.0f - fx) * s01 + fx * s11);

    if (phi < 0.08f) {
        float gx = (1.0f - fy) * (s10 - s00) + fy * (s11 - s01);
        float gy = (1.0f - fx) * (s01 - s00) + fx * (s11 - s10);
        const float glen2 = gx * gx + gy * gy;
        if (glen2 > 1e-10f) {
            const float inv_g = 1.0f / sqrtf(glen2);
            gx *= inv_g;
            gy *= inv_g;
            const float push = (0.08f - phi);
            *x = clampf_val(*x + gx * push, 1.55f, (float)nx - 1.55f);
            *y = clampf_val(*y + gy * push, 1.55f, (float)ny - 1.55f);

            const int ci = clampi_val((int)(*x), 0, nx - 1);
            const int cj = clampi_val((int)(*y), 0, ny - 1);
            const int cidx = cj * nx + ci;
            float svx = 0.0f, svy = 0.0f;
            const bool hit_rigid = (sim->rigid_sdf[cidx] < 0.55f);
            if (hit_rigid) {
                const float vcap = (float)nx * 0.65f;
                svx = clampf_val(sim->rigid_vx[cidx], -vcap, vcap);
                svy = clampf_val(sim->rigid_vy[cidx], -vcap, vcap);
            }

            const float vn_rel = (*vx - svx) * gx + (*vy - svy) * gy;
            if (vn_rel < 0.0f) {
                *vx -= vn_rel * gx;
                *vy -= vn_rel * gy;
                if (hit_rigid) {
                    *vx += (svx - *vx) * 0.08f;
                    *vy += (svy - *vy) * 0.08f;
                }
                const float max_v = (float)nx * 0.85f;
                const float sp2 = (*vx) * (*vx) + (*vy) * (*vy);
                if (sp2 > max_v * max_v) {
                    const float inv_sp = max_v / sqrtf(sp2);
                    *vx *= inv_sp;
                    *vy *= inv_sp;
                }
            }
        }
    }
}

static inline void p2g_scatter_particle(float px, float py, float vx, float vy,
                                        float c00, float c01, float c10, float c11,
                                        int nx, int ny, int nxp,
                                        float *restrict u, float *restrict u_w,
                                        float *restrict v, float *restrict v_w,
                                        float *restrict density)
{
    {
        const int ci = clampi_val((int)px, 0, nx - 1);
        const int cj = clampi_val((int)py, 0, ny - 1);
        density[cj * nx + ci] += 0.25f;
    }

    /* Staggered u-faces at (i, j + 0.5) — branchless 3x3 (4-lane Wasm SIMD when enabled) */
    {
        const float qx = px;
        const float qy = py - 0.5f;
        const int bx = clampi_val((int)(qx - 0.5f), 0, nx - 2);
        const int by = clampi_val((int)(qy - 0.5f), 0, ny - 3);
        const float fx = qx - (float)bx;
        const float fy = qy - (float)by;

        const float wx0 = 0.5f * (1.5f - fx) * (1.5f - fx);
        const float wx1 = 0.75f - (fx - 1.0f) * (fx - 1.0f);
        const float wx2 = 0.5f * (fx - 0.5f) * (fx - 0.5f);
        const float wy0 = 0.5f * (1.5f - fy) * (1.5f - fy);
        const float wy1 = 0.75f - (fy - 1.0f) * (fy - 1.0f);
        const float wy2 = 0.5f * (fy - 0.5f) * (fy - 0.5f);
        const float dx0 = -fx;
        const float dx1 = 1.0f - fx;
        const float dx2 = 2.0f - fx;

#if defined(__wasm_simd128__)
        const v128_t v_wx = wasm_f32x4_make(wx0, wx1, wx2, 0.0f);
        const v128_t v_base = wasm_f32x4_make(vx + c00 * dx0, vx + c00 * dx1, vx + c00 * dx2, 0.0f);
        const int idx0 = by * nxp + bx;
        const int idx1 = idx0 + nxp;
        const int idx2 = idx1 + nxp;

        {
            const v128_t w = wasm_f32x4_mul(v_wx, wasm_f32x4_splat(wy0));
            const v128_t vel = wasm_f32x4_add(v_base, wasm_f32x4_splat(c01 * (-fy)));
            wasm_v128_store(&u[idx0], wasm_f32x4_add(wasm_v128_load(&u[idx0]), wasm_f32x4_mul(w, vel)));
            wasm_v128_store(&u_w[idx0], wasm_f32x4_add(wasm_v128_load(&u_w[idx0]), w));
        }
        {
            const v128_t w = wasm_f32x4_mul(v_wx, wasm_f32x4_splat(wy1));
            const v128_t vel = wasm_f32x4_add(v_base, wasm_f32x4_splat(c01 * (1.0f - fy)));
            wasm_v128_store(&u[idx1], wasm_f32x4_add(wasm_v128_load(&u[idx1]), wasm_f32x4_mul(w, vel)));
            wasm_v128_store(&u_w[idx1], wasm_f32x4_add(wasm_v128_load(&u_w[idx1]), w));
        }
        {
            const v128_t w = wasm_f32x4_mul(v_wx, wasm_f32x4_splat(wy2));
            const v128_t vel = wasm_f32x4_add(v_base, wasm_f32x4_splat(c01 * (2.0f - fy)));
            wasm_v128_store(&u[idx2], wasm_f32x4_add(wasm_v128_load(&u[idx2]), wasm_f32x4_mul(w, vel)));
            wasm_v128_store(&u_w[idx2], wasm_f32x4_add(wasm_v128_load(&u_w[idx2]), w));
        }
#else
        const float wy[3] = { wy0, wy1, wy2 };
        const float vx0 = vx + c00 * dx0;
        const float vx1 = vx + c00 * dx1;
        const float vx2 = vx + c00 * dx2;
        for (int oy = 0; oy < 3; oy++) {
            const float wyv = wy[oy];
            const float dy_term = c01 * ((float)oy - fy);
            const int idx = (by + oy) * nxp + bx;
            const float w0 = wx0 * wyv;
            const float w1 = wx1 * wyv;
            const float w2 = wx2 * wyv;
            u[idx + 0] += w0 * (vx0 + dy_term);
            u[idx + 1] += w1 * (vx1 + dy_term);
            u[idx + 2] += w2 * (vx2 + dy_term);
            u_w[idx + 0] += w0;
            u_w[idx + 1] += w1;
            u_w[idx + 2] += w2;
        }
#endif
    }

    /* Staggered v-faces at (i + 0.5, j) — branchless 3x3 (4-lane Wasm SIMD when enabled) */
    {
        const float qx = px - 0.5f;
        const float qy = py;
        const int bx = clampi_val((int)(qx - 0.5f), 0, nx - 3);
        const int by = clampi_val((int)(qy - 0.5f), 0, ny - 2);
        const float fx = qx - (float)bx;
        const float fy = qy - (float)by;

        const float wx0 = 0.5f * (1.5f - fx) * (1.5f - fx);
        const float wx1 = 0.75f - (fx - 1.0f) * (fx - 1.0f);
        const float wx2 = 0.5f * (fx - 0.5f) * (fx - 0.5f);
        const float wy0 = 0.5f * (1.5f - fy) * (1.5f - fy);
        const float wy1 = 0.75f - (fy - 1.0f) * (fy - 1.0f);
        const float wy2 = 0.5f * (fy - 0.5f) * (fy - 0.5f);
        const float dx0 = -fx;
        const float dx1 = 1.0f - fx;
        const float dx2 = 2.0f - fx;

#if defined(__wasm_simd128__)
        const v128_t v_wx = wasm_f32x4_make(wx0, wx1, wx2, 0.0f);
        const v128_t v_base = wasm_f32x4_make(vy + c10 * dx0, vy + c10 * dx1, vy + c10 * dx2, 0.0f);
        const int idx0 = by * nx + bx;
        const int idx1 = idx0 + nx;
        const int idx2 = idx1 + nx;

        {
            const v128_t w = wasm_f32x4_mul(v_wx, wasm_f32x4_splat(wy0));
            const v128_t vel = wasm_f32x4_add(v_base, wasm_f32x4_splat(c11 * (-fy)));
            wasm_v128_store(&v[idx0], wasm_f32x4_add(wasm_v128_load(&v[idx0]), wasm_f32x4_mul(w, vel)));
            wasm_v128_store(&v_w[idx0], wasm_f32x4_add(wasm_v128_load(&v_w[idx0]), w));
        }
        {
            const v128_t w = wasm_f32x4_mul(v_wx, wasm_f32x4_splat(wy1));
            const v128_t vel = wasm_f32x4_add(v_base, wasm_f32x4_splat(c11 * (1.0f - fy)));
            wasm_v128_store(&v[idx1], wasm_f32x4_add(wasm_v128_load(&v[idx1]), wasm_f32x4_mul(w, vel)));
            wasm_v128_store(&v_w[idx1], wasm_f32x4_add(wasm_v128_load(&v_w[idx1]), w));
        }
        {
            const v128_t w = wasm_f32x4_mul(v_wx, wasm_f32x4_splat(wy2));
            const v128_t vel = wasm_f32x4_add(v_base, wasm_f32x4_splat(c11 * (2.0f - fy)));
            wasm_v128_store(&v[idx2], wasm_f32x4_add(wasm_v128_load(&v[idx2]), wasm_f32x4_mul(w, vel)));
            wasm_v128_store(&v_w[idx2], wasm_f32x4_add(wasm_v128_load(&v_w[idx2]), w));
        }
#else
        const float wy[3] = { wy0, wy1, wy2 };
        const float vy0 = vy + c10 * dx0;
        const float vy1 = vy + c10 * dx1;
        const float vy2 = vy + c10 * dx2;
        for (int oy = 0; oy < 3; oy++) {
            const float wyv = wy[oy];
            const float dy_term = c11 * ((float)oy - fy);
            const int idx = (by + oy) * nx + bx;
            const float w0 = wx0 * wyv;
            const float w1 = wx1 * wyv;
            const float w2 = wx2 * wyv;
            v[idx + 0] += w0 * (vy0 + dy_term);
            v[idx + 1] += w1 * (vy1 + dy_term);
            v[idx + 2] += w2 * (vy2 + dy_term);
            v_w[idx + 0] += w0;
            v_w[idx + 1] += w1;
            v_w[idx + 2] += w2;
        }
#endif
    }
}

void fluid_sim_set_gravity_point(FluidSim *sim, float gx, float gy)
{
    if (!sim) return;
    sim->grav_letter_idx = -1;
    sim->grav_point_x = clampf_val(gx, 2.0f, (float)sim->nx - 2.0f);
    sim->grav_point_y = clampf_val(gy, 2.0f, (float)sim->ny - 2.0f);
}

void fluid_sim_set_gravity_letter(FluidSim *sim, int letter_idx)
{
    if (!sim) return;
    if (letter_idx >= 0 && letter_idx < FLUID_MAX_RIGID_LETTERS &&
        sim->letters.items[letter_idx].active) {
        sim->grav_letter_idx = letter_idx;
        sim->grav_point_x = sim->letters.items[letter_idx].x;
        sim->grav_point_y = sim->letters.items[letter_idx].y;
    } else {
        sim->grav_letter_idx = -1;
    }
}

void fluid_sim_clear_gravity_letter(FluidSim *sim)
{
    if (!sim) return;
    sim->grav_letter_idx = -1;
}

void fluid_sim_step(FluidSim *sim, const AppSettings *settings, float dt)
{
    if (!sim || !settings) return;
    if (dt <= 0.0f) return;
    if (dt > 1.0f / 60.0f) dt = 1.0f / 60.0f;

    const double t0 = now_ms();

    const int nx = sim->nx;
    const int ny = sim->ny;
    const int nxp = nx + 1;
    const int n_cells = nx * ny;
    const int n_u = nxp * ny;
    const int n_v = nx * (ny + 1);

    /* Sync gravity point if bound to a rigid letter (auto-detach if letter removed) */
    if (sim->grav_letter_idx >= 0) {
        if (sim->grav_letter_idx < FLUID_MAX_RIGID_LETTERS &&
            sim->letters.items[sim->grav_letter_idx].active) {
            sim->grav_point_x = sim->letters.items[sim->grav_letter_idx].x;
            sim->grav_point_y = sim->letters.items[sim->grav_letter_idx].y;
        } else {
            sim->grav_letter_idx = -1;
        }
    }

    /* Compute gravity field (directional bottom/top/left/right or radial point) */
    float g_mag = 56.0f * ((float)ny / 96.0f);
    if (settings->sim_gravity == SIM_GRAV_ZERO) g_mag = 0.0f;
    else if (settings->sim_gravity == SIM_GRAV_LOW) g_mag *= 0.4f;
    else if (settings->sim_gravity == SIM_GRAV_HIGH) g_mag *= 1.8f;

    RigidGravityField gfield;
    memset(&gfield, 0, sizeof(gfield));
    gfield.anchor_letter_idx = -1;

    switch (settings->sim_gravity_dir) {
        case SIM_GRAV_DIR_TOP:
            sim->gravity_tilt_x = 0.0f;
            sim->gravity_tilt_y = -1.0f;
            gfield.gx = 0.0f;
            gfield.gy = -g_mag;
            break;
        case SIM_GRAV_DIR_LEFT:
            sim->gravity_tilt_x = -1.0f;
            sim->gravity_tilt_y = 0.0f;
            gfield.gx = -g_mag;
            gfield.gy = 0.0f;
            break;
        case SIM_GRAV_DIR_RIGHT:
            sim->gravity_tilt_x = 1.0f;
            sim->gravity_tilt_y = 0.0f;
            gfield.gx = g_mag;
            gfield.gy = 0.0f;
            break;
        case SIM_GRAV_DIR_POINT: {
            gfield.is_point = true;
            gfield.point_x = sim->grav_point_x;
            gfield.point_y = sim->grav_point_y;
            gfield.mag = g_mag;
            float soft_r = fmaxf(2.5f, (float)ny * 0.045f);
            if (sim->grav_letter_idx >= 0) {
                const RigidLetter *anchor = &sim->letters.items[sim->grav_letter_idx];
                soft_r = fmaxf(soft_r, anchor->bound_r * 0.55f);
                gfield.anchor_letter_idx = sim->grav_letter_idx;
            }
            gfield.soft_r = soft_r;
            break;
        }
        case SIM_GRAV_DIR_BOTTOM:
        default:
            sim->gravity_tilt_x = 0.0f;
            sim->gravity_tilt_y = 1.0f;
            gfield.gx = 0.0f;
            gfield.gy = g_mag;
            break;
    }

    /* 0. Decay impact foam & step dynamic rigid physics letters */
    const float foam_decay = expf(-dt * 7.5f);
    float *restrict foam_arr = sim->impact_foam;
    for (int i = 0; i < n_cells; i++) {
        const float fv = foam_arr[i] * foam_decay;
        foam_arr[i] = (fv >= 0.01f) ? fv : 0.0f;
    }

    bool letters_moved = false;
    if (sim->letters.count > 0) {
        letters_moved = rigid_world_step(&sim->letters, nx, ny,
                                         sim->density, sim->u, sim->v,
                                         sim->solid_sdf, sim->user_wall_sdf,
                                         sim->impact_foam,
                                         &gfield, dt);
        if (sim->grav_letter_idx >= 0 &&
            sim->letters.items[sim->grav_letter_idx].active) {
            sim->grav_point_x = sim->letters.items[sim->grav_letter_idx].x;
            sim->grav_point_y = sim->letters.items[sim->grav_letter_idx].y;
            gfield.point_x = sim->grav_point_x;
            gfield.point_y = sim->grav_point_y;
        }
    }

    if (letters_moved || sim->letters.geometry_dirty) {
        rigid_world_rasterize_sdf(&sim->letters, nx, ny,
                                  sim->rigid_sdf, sim->rigid_vx, sim->rigid_vy);
        sim->letters.geometry_dirty = false;
        sim->solid_dirty = true;
    }

    if (sim->solid_dirty) {
        rebuild_solid_geometry(sim);
    }

    /* 1. Continuous preset emitters + user-placed mini-spigots (capped) */
    const float res_scale = (float)nx / 192.0f;
    if (settings->sim_spigot_flow > 0) {
        const float flow = (float)settings->sim_spigot_flow / 100.0f;
        const float rate = 268.0f * res_scale * res_scale * flow;
        sim->emitter_accum += rate * dt;
        const int to_spawn = (int)sim->emitter_accum;
        sim->emitter_accum -= (float)to_spawn;

        if (to_spawn > 0) {
            if (settings->sim_preset == SIM_PRESET_LOGO_WATERFALL) {
                const float ex = (float)nx * 0.5f;
                const float ey = 2.5f + 1.0f * res_scale;
                fluid_sim_emit_blob(sim, ex, ey, 0.0f, (18.0f + 18.0f * flow) * res_scale,
                                    2.2f * res_scale, to_spawn);
            } else if (settings->sim_preset == SIM_PRESET_TWIN_JETS) {
                const int half = (to_spawn + 1) / 2;
                const float ey = (float)ny * 0.38f;
                const float spd = (34.0f + 28.0f * flow) * res_scale;
                const float margin = 2.5f + 1.2f * res_scale;
                fluid_sim_emit_blob(sim, margin, ey, spd, -4.0f * res_scale,
                                    1.8f * res_scale, half);
                fluid_sim_emit_blob(sim, (float)nx - margin, ey, -spd, -4.0f * res_scale,
                                    1.8f * res_scale, half);
            }
        }
    }

    /* User-placed mini-spigots (max FLUID_MAX_FLOW_EMITTERS = 4) */
    {
        const float user_flow = fmaxf(0.45f, (float)settings->sim_spigot_flow / 100.0f);
        const float node_rate = 150.0f * res_scale * res_scale * user_flow;
        for (int e = 0; e < FLUID_MAX_FLOW_EMITTERS; e++) {
            FluidFlowNode *em = &sim->emitters[e];
            if (!em->active) continue;
            em->accum += node_rate * dt;
            const int n_spawn = (int)em->accum;
            em->accum -= (float)n_spawn;
            if (n_spawn > 0) {
                fluid_sim_emit_blob(sim, em->gx, em->gy + 1.2f * res_scale,
                                    em->dir_x * 16.0f * res_scale,
                                    em->dir_y * 22.0f * res_scale,
                                    1.6f * res_scale, n_spawn);
            }
        }
    }

    /* User-placed drains (max FLUID_MAX_FLOW_DRAINS = 4): gentle suction + particle sink */
    {
        const float pull_r = 7.5f * res_scale;
        const float pull_r2 = pull_r * pull_r;
        const float core_r2 = (2.1f * res_scale) * (2.1f * res_scale);
        bool has_drain = false;
        for (int d = 0; d < FLUID_MAX_FLOW_DRAINS; d++) {
            if (sim->drains[d].active) { has_drain = true; break; }
        }
        if (has_drain) {
            int p = 0;
            while (p < sim->num_particles) {
                bool removed = false;
                for (int d = 0; d < FLUID_MAX_FLOW_DRAINS; d++) {
                    const FluidFlowNode *dr = &sim->drains[d];
                    if (!dr->active) continue;
                    const float dx = dr->gx - sim->px[p];
                    const float dy = dr->gy - sim->py[p];
                    const float dist2 = dx * dx + dy * dy;
                    if (dist2 <= core_r2) {
                        const int last = sim->num_particles - 1;
                        sim->px[p] = sim->px[last];
                        sim->py[p] = sim->py[last];
                        sim->vx[p] = sim->vx[last];
                        sim->vy[p] = sim->vy[last];
                        sim->c00[p] = sim->c00[last];
                        sim->c01[p] = sim->c01[last];
                        sim->c10[p] = sim->c10[last];
                        sim->c11[p] = sim->c11[last];
                        sim->num_particles--;
                        if (sim->recycle_cursor >= sim->num_particles && sim->num_particles > 0) {
                            sim->recycle_cursor = 0;
                        }
                        removed = true;
                        break;
                    } else if (dist2 < pull_r2 && dist2 > 1e-4f) {
                        const float dist = sqrtf(dist2);
                        const float pull = (1.0f - dist / pull_r) * 140.0f * res_scale * dt;
                        sim->vx[p] += (dx / dist) * pull;
                        sim->vy[p] += (dy / dist) * pull;
                    }
                }
                if (!removed) p++;
            }
        }
    }

    const int n_p = sim->num_particles;

    /* 2. Zero MAC grid accumulators */
    memset(sim->u, 0, (size_t)n_u * sizeof(float));
    memset(sim->u_w, 0, (size_t)n_u * sizeof(float));
    memset(sim->u_valid, 0, (size_t)n_u * sizeof(uint8_t));
    memset(sim->v, 0, (size_t)n_v * sizeof(float));
    memset(sim->v_w, 0, (size_t)n_v * sizeof(float));
    memset(sim->v_valid, 0, (size_t)n_v * sizeof(uint8_t));
    memset(sim->density, 0, (size_t)n_cells * sizeof(float));

    /* 3. APIC Quadratic B-Spline P2G Transfer (Lock-free Red-Black Strip Parallel on OpenMP) */
    const int p_threads = fluid_omp_threads(6);
    const int g_threads = fluid_omp_threads(4);
    (void)p_threads;
    (void)g_threads;

    {
        const float *restrict px_arr = sim->px;
        const float *restrict py_arr = sim->py;
        const float *restrict vx_arr = sim->vx;
        const float *restrict vy_arr = sim->vy;
        const float *restrict c00_arr = sim->c00;
        const float *restrict c01_arr = sim->c01;
        const float *restrict c10_arr = sim->c10;
        const float *restrict c11_arr = sim->c11;
        float *restrict u_arr = sim->u;
        float *restrict u_w_arr = sim->u_w;
        float *restrict v_arr = sim->v;
        float *restrict v_w_arr = sim->v_w;
        float *restrict dens_arr = sim->density;

#ifdef _OPENMP
        if (n_p >= 18000 && ny >= 128 && p_threads > 1) {
            int counts[FLUID_P2G_STRIPS];
            memset(counts, 0, sizeof(counts));
            const float inv_strip_h = (float)FLUID_P2G_STRIPS / (float)ny;

            for (int p = 0; p < n_p; p++) {
                int s = (int)(py_arr[p] * inv_strip_h);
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
                int s = (int)(py_arr[p] * inv_strip_h);
                if (s < 0) s = 0;
                if (s >= FLUID_P2G_STRIPS) s = FLUID_P2G_STRIPS - 1;
                sim->strip_indices[sim->strip_cursor[s]++] = p;
            }

            /* Single parallel team: even strips (0,2,..,14), barrier, then odd strips (1,3,..,15) */
            #pragma omp parallel num_threads(p_threads)
            {
                for (int parity = 0; parity < 2; parity++) {
                    #pragma omp for schedule(dynamic, 1)
                    for (int k = 0; k < FLUID_P2G_STRIPS / 2; k++) {
                        const int s = k * 2 + parity;
                        const int beg = sim->strip_offset[s];
                        const int end = sim->strip_offset[s + 1];
                        for (int idx = beg; idx < end; idx++) {
                            const int p = sim->strip_indices[idx];
                            p2g_scatter_particle(px_arr[p], py_arr[p], vx_arr[p], vy_arr[p],
                                                 c00_arr[p], c01_arr[p], c10_arr[p], c11_arr[p],
                                                 nx, ny, nxp,
                                                 u_arr, u_w_arr, v_arr, v_w_arr, dens_arr);
                        }
                    }
                }
            }
        } else
#endif
        {
            for (int p = 0; p < n_p; p++) {
                p2g_scatter_particle(px_arr[p], py_arr[p], vx_arr[p], vy_arr[p],
                                     c00_arr[p], c01_arr[p], c10_arr[p], c11_arr[p],
                                     nx, ny, nxp,
                                     u_arr, u_w_arr, v_arr, v_w_arr, dens_arr);
            }
        }
    }

    /* 4. Normalize face velocities + apply directional or point gravity + classify cells */
    const float gx = gfield.gx;
    const float gy = gfield.gy;
    const bool is_pt_grav = gfield.is_point;
    const float gpx = gfield.point_x;
    const float gpy = gfield.point_y;
    const float g_dt = gfield.mag * dt;
    const float soft_r2 = gfield.soft_r * gfield.soft_r;

    #pragma omp parallel num_threads(g_threads) if (n_cells >= 65536)
    {
        if (!is_pt_grav) {
            #pragma omp for schedule(static) nowait
            for (int i = 0; i < n_u; i++) {
                if (sim->u_theta[i] <= 1e-4f) {
                    sim->u[i] = 0.0f;
                    sim->u_valid[i] = 0;
                } else if (sim->u_w[i] > 1e-6f) {
                    sim->u[i] = sim->u[i] / sim->u_w[i] + gx * dt;
                    sim->u_valid[i] = 1;
                }
            }

            #pragma omp for schedule(static) nowait
            for (int i = 0; i < n_v; i++) {
                if (sim->v_theta[i] <= 1e-4f) {
                    sim->v[i] = 0.0f;
                    sim->v_valid[i] = 0;
                } else if (sim->v_w[i] > 1e-6f) {
                    sim->v[i] = sim->v[i] / sim->v_w[i] + gy * dt;
                    sim->v_valid[i] = 1;
                }
            }
        } else {
            #pragma omp for schedule(static) nowait
            for (int j = 0; j < ny; j++) {
                const float dy = gpy - ((float)j + 0.5f);
                const float dy2_s = dy * dy + soft_r2;
                const int row = j * nxp;
                for (int i = 0; i <= nx; i++) {
                    const int idx = row + i;
                    if (sim->u_theta[idx] <= 1e-4f) {
                        sim->u[idx] = 0.0f;
                        sim->u_valid[idx] = 0;
                    } else if (sim->u_w[idx] > 1e-6f) {
                        const float dx = gpx - (float)i;
                        const float inv_d = 1.0f / sqrtf(dx * dx + dy2_s);
                        sim->u[idx] = sim->u[idx] / sim->u_w[idx] + dx * inv_d * g_dt;
                        sim->u_valid[idx] = 1;
                    }
                }
            }

            #pragma omp for schedule(static) nowait
            for (int j = 0; j <= ny; j++) {
                const float dy = gpy - (float)j;
                const float dy2_s = dy * dy + soft_r2;
                const int row = j * nx;
                for (int i = 0; i < nx; i++) {
                    const int idx = row + i;
                    if (sim->v_theta[idx] <= 1e-4f) {
                        sim->v[idx] = 0.0f;
                        sim->v_valid[idx] = 0;
                    } else if (sim->v_w[idx] > 1e-6f) {
                        const float dx = gpx - ((float)i + 0.5f);
                        const float inv_d = 1.0f / sqrtf(dx * dx + dy2_s);
                        sim->v[idx] = sim->v[idx] / sim->v_w[idx] + dy * inv_d * g_dt;
                        sim->v_valid[idx] = 1;
                    }
                }
            }
        }

        #pragma omp for schedule(static) nowait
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
    }

    /* 5. Solve Pressure Poisson Equation via Matrix-Free MGPCG + Wall LCP */
    fluid_mg_solve_pressure(sim, dt);

    /* 6. Apply Pressure Gradient Projection (with Ghost-Fluid free-surface scaling) */
    #pragma omp parallel num_threads(g_threads) if (n_cells >= 65536)
    {
        #pragma omp for schedule(static) nowait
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

        #pragma omp for schedule(static) nowait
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
    }

    /* 7. Extrapolate face velocities across free surface + compute vorticity & splash foam */
    extrapolate_velocities(sim);

    const float splash_thresh = (float)ny * 0.34f;
    #pragma omp parallel for schedule(static) num_threads(g_threads) if (n_cells >= 65536)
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

            /* Highlight high-speed splashes at free surfaces or against walls/letters */
            const bool near_air = (sim->cell_type[idx - nx] == FLUID_CELL_AIR ||
                                   sim->cell_type[idx + nx] == FLUID_CELL_AIR ||
                                   sim->cell_type[idx - 1] == FLUID_CELL_AIR ||
                                   sim->cell_type[idx + 1] == FLUID_CELL_AIR);
            if (near_air || sim->solid_sdf[idx] < 1.6f) {
                const float cu = 0.5f * (sim->u[j * nxp + i] + sim->u[j * nxp + i + 1]);
                const float cv = 0.5f * (sim->v[j * nx + i] + sim->v[(j + 1) * nx + i]);
                const float cspd2 = cu * cu + cv * cv;
                if (cspd2 > splash_thresh * splash_thresh) {
                    const float cspd = sqrtf(cspd2);
                    const float f = clampf_val((cspd - splash_thresh) / (splash_thresh * 1.15f), 0.0f, 1.0f);
                    if (f > sim->impact_foam[idx]) sim->impact_foam[idx] = f;
                }
            }
        }
    }

    /* 8. Fused APIC G2P Transfer + Advection + Density Relaxation + Single Fast-Path SDF Collision */
    const float visc_damp = fmaxf(0.5f, 1.0f - ((float)settings->sim_viscosity * 0.04f) * dt);
    const float max_speed = (float)nx * 1.15f;
    const float *restrict u_grid = sim->u;
    const float *restrict v_grid = sim->v;
    const float *restrict dens_grid = sim->density;
    const float *restrict solid_grid = sim->solid_sdf;
    float *restrict px_arr = sim->px;
    float *restrict py_arr = sim->py;
    float *restrict vx_arr = sim->vx;
    float *restrict vy_arr = sim->vy;
    float *restrict c00_arr = sim->c00;
    float *restrict c01_arr = sim->c01;
    float *restrict c10_arr = sim->c10;
    float *restrict c11_arr = sim->c11;

    #pragma omp parallel for schedule(static) num_threads(p_threads) if (n_p >= 18000)
    for (int p = 0; p < n_p; p++) {
        float px = px_arr[p];
        float py = py_arr[p];

        float new_vx = 0.0f, new_vy = 0.0f;
        float nc00 = 0.0f, nc01 = 0.0f, nc10 = 0.0f, nc11 = 0.0f;

        /* Gather u & affine row 0 (branchless 3x3; explicit 4-lane Wasm SIMD when enabled) */
        {
            const float qx = px;
            const float qy = py - 0.5f;
            const int bx = clampi_val((int)(qx - 0.5f), 0, nx - 2);
            const int by = clampi_val((int)(qy - 0.5f), 0, ny - 3);
            const float fx = qx - (float)bx;
            const float fy = qy - (float)by;

            const float wx0 = 0.5f * (1.5f - fx) * (1.5f - fx);
            const float wx1 = 0.75f - (fx - 1.0f) * (fx - 1.0f);
            const float wx2 = 0.5f * (fx - 0.5f) * (fx - 0.5f);
            const float wy0 = 0.5f * (1.5f - fy) * (1.5f - fy);
            const float wy1 = 0.75f - (fy - 1.0f) * (fy - 1.0f);
            const float wy2 = 0.5f * (fy - 0.5f) * (fy - 0.5f);
            const float dx0 = -fx;
            const float dx1 = 1.0f - fx;
            const float dx2 = 2.0f - fx;

#if defined(__wasm_simd128__)
            const v128_t v_wx = wasm_f32x4_make(wx0, wx1, wx2, 0.0f);
            const v128_t v_dx = wasm_f32x4_make(dx0, dx1, dx2, 0.0f);
            const int row0 = by * nxp + bx;
            const v128_t u0 = wasm_v128_load(&u_grid[row0]);
            const v128_t u1 = wasm_v128_load(&u_grid[row0 + nxp]);
            const v128_t u2 = wasm_v128_load(&u_grid[row0 + 2 * nxp]);

            const v128_t vy0 = wasm_f32x4_splat(wy0);
            const v128_t vy1 = wasm_f32x4_splat(wy1);
            const v128_t vy2 = wasm_f32x4_splat(wy2);

            const v128_t wsum_y = wasm_f32x4_add(
                wasm_f32x4_add(wasm_f32x4_mul(u0, vy0), wasm_f32x4_mul(u1, vy1)),
                wasm_f32x4_mul(u2, vy2));
            const v128_t w_u = wasm_f32x4_mul(wsum_y, v_wx);
            const v128_t w_udx = wasm_f32x4_mul(w_u, v_dx);

            const v128_t wsum_dy = wasm_f32x4_add(
                wasm_f32x4_add(wasm_f32x4_mul(u0, wasm_f32x4_splat(wy0 * (-fy))),
                               wasm_f32x4_mul(u1, wasm_f32x4_splat(wy1 * (1.0f - fy)))),
                wasm_f32x4_mul(u2, wasm_f32x4_splat(wy2 * (2.0f - fy))));
            const v128_t w_udy = wasm_f32x4_mul(wsum_dy, v_wx);

            new_vx = wasm_f32x4_extract_lane(w_u, 0) + wasm_f32x4_extract_lane(w_u, 1) + wasm_f32x4_extract_lane(w_u, 2);
            nc00 = 4.0f * (wasm_f32x4_extract_lane(w_udx, 0) + wasm_f32x4_extract_lane(w_udx, 1) + wasm_f32x4_extract_lane(w_udx, 2));
            nc01 = 4.0f * (wasm_f32x4_extract_lane(w_udy, 0) + wasm_f32x4_extract_lane(w_udy, 1) + wasm_f32x4_extract_lane(w_udy, 2));
#else
            const float wy[3] = { wy0, wy1, wy2 };
            for (int oy = 0; oy < 3; oy++) {
                const float wyv = wy[oy];
                const float dy = (float)oy - fy;
                const int idx = (by + oy) * nxp + bx;
                const float w0 = wx0 * wyv * u_grid[idx + 0];
                const float w1 = wx1 * wyv * u_grid[idx + 1];
                const float w2 = wx2 * wyv * u_grid[idx + 2];
                const float row_sum = w0 + w1 + w2;
                new_vx += row_sum;
                nc00 += w0 * dx0 + w1 * dx1 + w2 * dx2;
                nc01 += row_sum * dy;
            }
            nc00 *= 4.0f;
            nc01 *= 4.0f;
#endif
        }

        /* Gather v & affine row 1 (branchless 3x3; explicit 4-lane Wasm SIMD when enabled) */
        {
            const float qx = px - 0.5f;
            const float qy = py;
            const int bx = clampi_val((int)(qx - 0.5f), 0, nx - 3);
            const int by = clampi_val((int)(qy - 0.5f), 0, ny - 2);
            const float fx = qx - (float)bx;
            const float fy = qy - (float)by;

            const float wx0 = 0.5f * (1.5f - fx) * (1.5f - fx);
            const float wx1 = 0.75f - (fx - 1.0f) * (fx - 1.0f);
            const float wx2 = 0.5f * (fx - 0.5f) * (fx - 0.5f);
            const float wy0 = 0.5f * (1.5f - fy) * (1.5f - fy);
            const float wy1 = 0.75f - (fy - 1.0f) * (fy - 1.0f);
            const float wy2 = 0.5f * (fy - 0.5f) * (fy - 0.5f);
            const float dx0 = -fx;
            const float dx1 = 1.0f - fx;
            const float dx2 = 2.0f - fx;

#if defined(__wasm_simd128__)
            const v128_t v_wx = wasm_f32x4_make(wx0, wx1, wx2, 0.0f);
            const v128_t v_dx = wasm_f32x4_make(dx0, dx1, dx2, 0.0f);
            const int row0 = by * nx + bx;
            const v128_t v0 = wasm_v128_load(&v_grid[row0]);
            const v128_t v1 = wasm_v128_load(&v_grid[row0 + nx]);
            const v128_t v2 = wasm_v128_load(&v_grid[row0 + 2 * nx]);

            const v128_t vy0 = wasm_f32x4_splat(wy0);
            const v128_t vy1 = wasm_f32x4_splat(wy1);
            const v128_t vy2 = wasm_f32x4_splat(wy2);

            const v128_t wsum_y = wasm_f32x4_add(
                wasm_f32x4_add(wasm_f32x4_mul(v0, vy0), wasm_f32x4_mul(v1, vy1)),
                wasm_f32x4_mul(v2, vy2));
            const v128_t w_v = wasm_f32x4_mul(wsum_y, v_wx);
            const v128_t w_vdx = wasm_f32x4_mul(w_v, v_dx);

            const v128_t wsum_dy = wasm_f32x4_add(
                wasm_f32x4_add(wasm_f32x4_mul(v0, wasm_f32x4_splat(wy0 * (-fy))),
                               wasm_f32x4_mul(v1, wasm_f32x4_splat(wy1 * (1.0f - fy)))),
                wasm_f32x4_mul(v2, wasm_f32x4_splat(wy2 * (2.0f - fy))));
            const v128_t w_vdy = wasm_f32x4_mul(wsum_dy, v_wx);

            new_vy = wasm_f32x4_extract_lane(w_v, 0) + wasm_f32x4_extract_lane(w_v, 1) + wasm_f32x4_extract_lane(w_v, 2);
            nc10 = 4.0f * (wasm_f32x4_extract_lane(w_vdx, 0) + wasm_f32x4_extract_lane(w_vdx, 1) + wasm_f32x4_extract_lane(w_vdx, 2));
            nc11 = 4.0f * (wasm_f32x4_extract_lane(w_vdy, 0) + wasm_f32x4_extract_lane(w_vdy, 1) + wasm_f32x4_extract_lane(w_vdy, 2));
#else
            const float wy[3] = { wy0, wy1, wy2 };
            for (int oy = 0; oy < 3; oy++) {
                const float wyv = wy[oy];
                const float dy = (float)oy - fy;
                const int idx = (by + oy) * nx + bx;
                const float w0 = wx0 * wyv * v_grid[idx + 0];
                const float w1 = wx1 * wyv * v_grid[idx + 1];
                const float w2 = wx2 * wyv * v_grid[idx + 2];
                const float row_sum = w0 + w1 + w2;
                new_vy += row_sum;
                nc10 += w0 * dx0 + w1 * dx1 + w2 * dx2;
                nc11 += row_sum * dy;
            }
            nc10 *= 4.0f;
            nc11 *= 4.0f;
#endif
        }

        new_vx = clampf_val(new_vx * visc_damp, -max_speed, max_speed);
        new_vy = clampf_val(new_vy * visc_damp, -max_speed, max_speed);

        px += new_vx * dt;
        py += new_vy * dt;

        /* Relax over-dense bulk particles BEFORE the single fast-path SDF push
         * so final particle positions are strictly outside solids with 1 SDF check. */
        const int ci = clampi_val((int)px, 1, nx - 2);
        const int cj = clampi_val((int)py, 1, ny - 2);
        const int cidx = cj * nx + ci;
        if (dens_grid[cidx] > 1.05f) {
            const float dgx = dens_grid[cidx + 1] - dens_grid[cidx - 1];
            const float dgy = dens_grid[cidx + nx] - dens_grid[cidx - nx];
            px -= clampf_val(dgx * 0.045f, -0.18f, 0.18f);
            py -= clampf_val(dgy * 0.045f, -0.18f, 0.18f);
        }

        resolve_particle_solid_sdf(sim, solid_grid, &px, &py, &new_vx, &new_vy);

        px_arr[p] = px;
        py_arr[p] = py;
        vx_arr[p] = new_vx;
        vy_arr[p] = new_vy;
        c00_arr[p] = nc00 * visc_damp;
        c01_arr[p] = nc01 * visc_damp;
        c10_arr[p] = nc10 * visc_damp;
        c11_arr[p] = nc11 * visc_damp;
    }

    sim->last_step_ms = now_ms() - t0;
}
