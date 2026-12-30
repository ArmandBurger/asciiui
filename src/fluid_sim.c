#define _POSIX_C_SOURCE 200809L
#include "fluid_sim_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _OPENMP
#include <omp.h>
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

static void wake_all_tiles(FluidSim *sim, int cooldown, int mg_warmup)
{
    if (!sim) return;
    if (sim->tile_sleep && sim->tile_calm_streak) {
        const size_t nt = (size_t)sim->tile_nx * (size_t)sim->tile_ny;
        memset(sim->tile_sleep, 0, nt);
        memset(sim->tile_calm_streak, 0, nt);
    }
    if (cooldown > sim->sleep_cooldown) sim->sleep_cooldown = cooldown;
    if (mg_warmup > sim->mg_warmup_frames) sim->mg_warmup_frames = mg_warmup;
}

static void wake_tiles_region(FluidSim *sim, float x0, float y0, float x1, float y1)
{
    if (!sim || !sim->tile_sleep || !sim->tile_calm_streak) return;
    const int tx0 = clampi_val(((int)floorf(x0) >> 3) - 1, 0, sim->tile_nx - 1);
    const int tx1 = clampi_val(((int)ceilf(x1) >> 3) + 1, 0, sim->tile_nx - 1);
    const int ty0 = clampi_val(((int)floorf(y0) >> 3) - 1, 0, sim->tile_ny - 1);
    const int ty1 = clampi_val(((int)ceilf(y1) >> 3) + 1, 0, sim->tile_ny - 1);
    for (int tj = ty0; tj <= ty1; tj++) {
        const int row = tj * sim->tile_nx;
        for (int ti = tx0; ti <= tx1; ti++) {
            sim->tile_sleep[row + ti] = 0;
            sim->tile_calm_streak[row + ti] = 0;
        }
    }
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
        /* Wake the old tile before teleporting a recycled particle out of it */
        wake_tiles_region(sim, sim->px[idx], sim->py[idx], sim->px[idx], sim->py[idx]);
    }

    sim->px[idx] = x;
    sim->py[idx] = y;
    sim->vx[idx] = vx;
    sim->vy[idx] = vy;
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

    const float clamped_aspect = clampf_val(aspect, 0.38f, 3.2f);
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

    sim->strip_indices = (int *)malloc(n_p * sizeof(int));

    /* +4 float tail padding guarantees 4-wide SIMD loads at the last cell stay in-bounds */
    sim->u = (float *)calloc(n_u + 4, sizeof(float));
    sim->u_prev = (float *)calloc(n_u + 4, sizeof(float));
    sim->u_w = (float *)calloc(n_u + 4, sizeof(float));
    sim->u_theta = (float *)calloc(n_u + 4, sizeof(float));
    sim->u_valid = (uint8_t *)calloc(n_u + 4, sizeof(uint8_t));

    sim->v = (float *)calloc(n_v + 4, sizeof(float));
    sim->v_prev = (float *)calloc(n_v + 4, sizeof(float));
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
    sim->pcg_b0 = (float *)calloc(n_cells, sizeof(float));
    sim->cell_type = (uint8_t *)calloc(n_cells, sizeof(uint8_t));
    sim->wall_adj = (uint8_t *)calloc(n_cells, sizeof(uint8_t));

    sim->tile_nx = (nx + 7) >> 3;
    sim->tile_ny = (ny + 7) >> 3;
    const size_t n_tiles = (size_t)sim->tile_nx * (size_t)sim->tile_ny;
    sim->tile_sleep = (uint8_t *)calloc(n_tiles, sizeof(uint8_t));
    sim->tile_calm_streak = (uint8_t *)calloc(n_tiles, sizeof(uint8_t));
    sim->tile_awake_tmp = (uint8_t *)calloc(n_tiles, sizeof(uint8_t));
    sim->sleep_cooldown = 16;
    sim->mg_warmup_frames = 3;
    sim->last_grav_dir = SIM_GRAV_DIR_BOTTOM;
    sim->last_grav_mode = SIM_GRAV_EARTH;

    if (!sim->px || !sim->py || !sim->vx || !sim->vy ||
        !sim->strip_indices ||
        !sim->u || !sim->u_prev || !sim->u_w || !sim->u_theta || !sim->u_valid ||
        !sim->v || !sim->v_prev || !sim->v_w || !sim->v_theta || !sim->v_valid ||
        !sim->user_wall_sdf || !sim->logo_sdf ||
        !sim->rigid_sdf || !sim->rigid_vx || !sim->rigid_vy ||
        !sim->solid_sdf || !sim->node_sdf ||
        !sim->liquid_phi || !sim->density || !sim->pressure || !sim->vorticity ||
        !sim->impact_foam || !sim->pcg_b0 ||
        !sim->cell_type || !sim->wall_adj ||
        !sim->tile_sleep || !sim->tile_calm_streak || !sim->tile_awake_tmp) {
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
    free(sim->strip_indices);

    free(sim->u);
    free(sim->u_prev);
    free(sim->u_w);
    free(sim->u_theta);
    free(sim->u_valid);
    free(sim->v);
    free(sim->v_prev);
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
    free(sim->pcg_b0);
    free(sim->cell_type);
    free(sim->wall_adj);
    free(sim->tile_sleep);
    free(sim->tile_calm_streak);
    free(sim->tile_awake_tmp);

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
    wake_all_tiles(sim, 12, 2);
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
    wake_all_tiles(sim, 12, 2);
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
    (void)per_axis;
    /* 2 diagonally staggered particles per cell (2 PPC) -> 0.5 density per particle */
    const int ix0 = (int)floorf(x0);
    const int iy0 = (int)floorf(y0);
    const int ix1 = (int)ceilf(x1);
    const int iy1 = (int)ceilf(y1);
    static const float k_ox[2] = { 0.28f, 0.72f };
    static const float k_oy[2] = { 0.28f, 0.72f };

    for (int j = iy0; j < iy1; j++) {
        for (int i = ix0; i < ix1; i++) {
            for (int k = 0; k < 2; k++) {
                const float px = (float)i + k_ox[k] + (fast_randf(&sim->rng_state) - 0.5f) * 0.22f;
                const float py = (float)j + k_oy[k] + (fast_randf(&sim->rng_state) - 0.5f) * 0.22f;
                if (px >= x0 && px < x1 && py >= y0 && py < y1) {
                    spawn_particle(sim, px, py, init_vx, init_vy);
                }
            }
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
    memset(sim->u_prev, 0, (size_t)(sim->nx + 1) * (size_t)sim->ny * sizeof(float));
    memset(sim->v, 0, (size_t)sim->nx * (size_t)(sim->ny + 1) * sizeof(float));
    memset(sim->v_prev, 0, (size_t)sim->nx * (size_t)(sim->ny + 1) * sizeof(float));
    memset(sim->pressure, 0, n_cells * sizeof(float));
    memset(sim->density, 0, n_cells * sizeof(float));
    memset(sim->vorticity, 0, n_cells * sizeof(float));
    memset(sim->impact_foam, 0, n_cells * sizeof(float));
    wake_all_tiles(sim, 16, 3);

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
            const bool portrait = (nx < ny * 1.05f);
            if (portrait) {
                static const char k_pegs_top_p[3] = { '+', 'O', '+' };
                static const char k_pegs_mid_p[2] = { '/', '\\' };
                for (int i = 0; i < 3; i++) {
                    const float px = nx * (0.24f + 0.26f * (float)i);
                    rigid_world_spawn(&sim->letters, k_pegs_top_p[i], 1, LETTER_BODY_PIN,
                                      px, ny * 0.36f, sim->nx, sim->ny, false, false);
                }
                for (int i = 0; i < 2; i++) {
                    const float px = nx * (0.34f + 0.32f * (float)i);
                    rigid_world_spawn(&sim->letters, k_pegs_mid_p[i], 1, LETTER_BODY_PIN,
                                      px, ny * 0.56f, sim->nx, sim->ny, false, false);
                }
            } else {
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
            }
            fluid_sim_add_emitter(sim, nx * 0.34f, ny * 0.08f);
            fluid_sim_add_emitter(sim, nx * 0.66f, ny * 0.08f);
            rigid_world_spawn_word(&sim->letters, portrait ? "UI" : "ASCII", 1, LETTER_BODY_FLOAT,
                                   nx * 0.50f, ny * 0.18f, sim->nx, sim->ny, false, false);
            break;
        }

        case SIM_PRESET_DAM_BREAK:
            if (sim->logo_obstacle_enabled) {
                const bool portrait = (nx < ny * 1.05f);
                rigid_world_spawn_word(&sim->letters, portrait ? "W" : "WAVE", 2, LETTER_BODY_FLOAT,
                                       nx * 0.68f, ny * 0.68f, sim->nx, sim->ny, false, false);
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

static inline float point_seg_dist(float px, float py, float x0, float y0, float x1, float y1)
{
    const float abx = x1 - x0;
    const float aby = y1 - y0;
    const float l2 = abx * abx + aby * aby;
    if (l2 < 1e-4f) return fast_hypot(px - x0, py - y0);
    const float t = clampf_val(((px - x0) * abx + (py - y0) * aby) / l2, 0.0f, 1.0f);
    return fast_hypot(px - (x0 + abx * t), py - (y0 + aby * t));
}

void fluid_sim_apply_stir_segment(FluidSim *sim, float x0, float y0, float x1, float y1,
                                  float target_vx, float target_vy, float radius, float strength)
{
    if (!sim || radius <= 0.1f) return;
    const float blend = clampf_val(strength, 0.05f, 0.95f);

    if (sim->gpu_stir_count < 4) {
        const int idx = sim->gpu_stir_count++;
        sim->gpu_stir_seg[idx * 4 + 0] = x0;
        sim->gpu_stir_seg[idx * 4 + 1] = y0;
        sim->gpu_stir_seg[idx * 4 + 2] = x1;
        sim->gpu_stir_seg[idx * 4 + 3] = y1;
        sim->gpu_stir_vel[idx * 4 + 0] = target_vx;
        sim->gpu_stir_vel[idx * 4 + 1] = target_vy;
        sim->gpu_stir_vel[idx * 4 + 2] = radius;
        sim->gpu_stir_vel[idx * 4 + 3] = blend;
    }

    const float min_x = fminf(x0, x1) - radius;
    const float max_x = fmaxf(x0, x1) + radius;
    const float min_y = fminf(y0, y1) - radius;
    const float max_y = fmaxf(y0, y1) + radius;
    wake_tiles_region(sim, min_x, min_y, max_x, max_y);

    const float inv_r = 1.0f / radius;
    const int n = sim->num_particles;
    for (int p = 0; p < n; p++) {
        const float px = sim->px[p];
        const float py = sim->py[p];
        if (px < min_x || px > max_x || py < min_y || py > max_y) continue;
        const float d = point_seg_dist(px, py, x0, y0, x1, y1);
        if (d < radius) {
            const float w = 1.0f - d * inv_r;
            const float w2 = w * w * (3.0f - 2.0f * w);
            const float k = w2 * blend;
            sim->vx[p] += (target_vx - sim->vx[p]) * k;
            sim->vy[p] += (target_vy - sim->vy[p]) * k;
        }
    }
}

void fluid_sim_apply_stir(FluidSim *sim, float gx, float gy, float dvx, float dvy, float radius)
{
    fluid_sim_apply_stir_segment(sim, gx, gy, gx, gy, dvx * 1.5f, dvy * 1.5f, radius, 0.72f);
}

void fluid_sim_clear_gpu_brushes(FluidSim *sim)
{
    if (!sim) return;
    sim->gpu_stir_count = 0;
    sim->gpu_pour_pending = false;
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
    wake_tiles_region(sim, gx - radius - 2.0f, gy - radius - 2.0f,
                      gx + radius + 2.0f, gy + radius + 2.0f);
}

void fluid_sim_emit_blob(FluidSim *sim, float gx, float gy, float vx, float vy, float radius, int count)
{
    if (!sim || count <= 0) return;
    sim->gpu_pour_pending = true;
    sim->gpu_pour_x = gx;
    sim->gpu_pour_y = gy;
    sim->gpu_pour_vx = vx;
    sim->gpu_pour_vy = vy;
    sim->gpu_pour_r = radius;

    wake_tiles_region(sim, gx - radius - 2.0f, gy - radius - 2.0f,
                      gx + radius + 2.0f, gy + radius + 2.0f);
    for (int k = 0; k < count; k++) {
        const float angle = fast_randf(&sim->rng_state) * 6.2831853f;
        const float r = sqrtf(fast_randf(&sim->rng_state)) * radius;
        const float jvx = (fast_randf(&sim->rng_state) - 0.5f) * 4.0f;
        const float jvy = (fast_randf(&sim->rng_state) - 0.5f) * 4.0f;
        spawn_particle(sim, gx + cosf(angle) * r, gy + sinf(angle) * r, vx + jvx, vy + jvy);
    }
}

/* ============================================================================
 * Main Hybrid MAC-FLIP/PIC Step (2x2 Bilinear, 2 PPC, 1-Pass Extrap, 8x8 Sleep)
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

    /* Single-pass neighbor extrapolation into the 1-cell air layer around the free
     * surface (exact support for 2x2 bilinear G2P). */
    const int g_threads = fluid_omp_threads(4);
    (void)g_threads;
    #pragma omp parallel num_threads(g_threads) if (nx * ny >= 65536)
    {
        #pragma omp for schedule(static) nowait
        for (int j = 1; j < ny - 1; j++) {
            const int row = j * nxp;
            for (int i = 1; i < nx; i++) {
                const int idx = row + i;
                if (u_valid[idx]) continue;
                const int ml = (u_valid[idx - 1] == 1);
                const int mr = (u_valid[idx + 1] == 1);
                const int mt = (u_valid[idx - nxp] == 1);
                const int mb = (u_valid[idx + nxp] == 1);
                const int cnt = ml + mr + mt + mb;
                if (cnt > 0) {
                    float sum = 0.0f;
                    if (ml) sum += u[idx - 1];
                    if (mr) sum += u[idx + 1];
                    if (mt) sum += u[idx - nxp];
                    if (mb) sum += u[idx + nxp];
                    u[idx] = sum / (float)cnt;
                    u_valid[idx] = 2;
                }
            }
        }

        #pragma omp for schedule(static) nowait
        for (int j = 1; j < ny; j++) {
            const int row = j * nx;
            for (int i = 1; i < nx - 1; i++) {
                const int idx = row + i;
                if (v_valid[idx]) continue;
                const int ml = (v_valid[idx - 1] == 1);
                const int mr = (v_valid[idx + 1] == 1);
                const int mt = (v_valid[idx - nx] == 1);
                const int mb = (v_valid[idx + nx] == 1);
                const int cnt = ml + mr + mt + mb;
                if (cnt > 0) {
                    float sum = 0.0f;
                    if (ml) sum += v[idx - 1];
                    if (mr) sum += v[idx + 1];
                    if (mt) sum += v[idx - nx];
                    if (mb) sum += v[idx + nx];
                    v[idx] = sum / (float)cnt;
                    v_valid[idx] = 2;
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
                const float max_v = fmaxf((float)nx, (float)ny) * 1.15f;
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
                                        int nx, int ny, int nxp,
                                        float *restrict u, float *restrict u_w,
                                        float *restrict v, float *restrict v_w,
                                        float *restrict density)
{
    /* Staggered u-faces at (i, j + 0.5): 2x2 bilinear stencil */
    const float qy_u = py - 0.5f;
    const int by_u = clampi_val((int)qy_u, 0, ny - 2);
    const float fy_u = clampf_val(qy_u - (float)by_u, 0.0f, 1.0f);
    const float wy0_u = 1.0f - fy_u;
    {
        const float qx = px;
        const int bx = clampi_val((int)qx, 0, nx - 1);
        const float fx = clampf_val(qx - (float)bx, 0.0f, 1.0f);
        const float wx0 = 1.0f - fx;

        const float w00 = wx0 * wy0_u;
        const float w10 = fx  * wy0_u;
        const float w01 = wx0 * fy_u;
        const float w11 = fx  * fy_u;

        const int idx0 = by_u * nxp + bx;
        const int idx1 = idx0 + nxp;
        u[idx0]     += w00 * vx; u_w[idx0]     += w00;
        u[idx0 + 1] += w10 * vx; u_w[idx0 + 1] += w10;
        u[idx1]     += w01 * vx; u_w[idx1]     += w01;
        u[idx1 + 1] += w11 * vx; u_w[idx1 + 1] += w11;
    }

    /* Staggered v-faces at (i + 0.5, j): 2x2 bilinear stencil */
    const float qx_v = px - 0.5f;
    const int bx_v = clampi_val((int)qx_v, 0, nx - 2);
    const float fx_v = clampf_val(qx_v - (float)bx_v, 0.0f, 1.0f);
    const float wx0_v = 1.0f - fx_v;
    {
        const float qy = py;
        const int by = clampi_val((int)qy, 0, ny - 1);
        const float fy = clampf_val(qy - (float)by, 0.0f, 1.0f);
        const float wy0 = 1.0f - fy;

        const float w00 = wx0_v * wy0;
        const float w10 = fx_v  * wy0;
        const float w01 = wx0_v * fy;
        const float w11 = fx_v  * fy;

        const int idx0 = by * nx + bx_v;
        const int idx1 = idx0 + nx;
        v[idx0]     += w00 * vy; v_w[idx0]     += w00;
        v[idx0 + 1] += w10 * vy; v_w[idx0 + 1] += w10;
        v[idx1]     += w01 * vy; v_w[idx1]     += w01;
        v[idx1 + 1] += w11 * vy; v_w[idx1 + 1] += w11;
    }

    /* Smooth 2x2 bilinear density at cell centers (i + 0.5, j + 0.5) reusing (bx_v, by_u) */
    {
        const int d0 = by_u * nx + bx_v;
        const int d1 = d0 + nx;
        density[d0]     += 0.5f * wx0_v * wy0_u;
        density[d0 + 1] += 0.5f * fx_v  * wy0_u;
        density[d1]     += 0.5f * wx0_v * fy_u;
        density[d1 + 1] += 0.5f * fx_v  * fy_u;
    }
}

static inline void p2g_scatter_particle_sleep_safe(float px, float py, float vx, float vy,
                                                   int nx, int ny, int nxp, int tile_nx,
                                                   const uint8_t *restrict tile_sleep,
                                                   float *restrict u, float *restrict u_w,
                                                   float *restrict v, float *restrict v_w,
                                                   float *restrict density)
{
    const float qy_u = py - 0.5f;
    const int by_u = clampi_val((int)qy_u, 0, ny - 2);
    const float fy_u = clampf_val(qy_u - (float)by_u, 0.0f, 1.0f);
    const float wy0_u = 1.0f - fy_u;
    {
        const float qx = px;
        const int bx = clampi_val((int)qx, 0, nx - 1);
        const float fx = clampf_val(qx - (float)bx, 0.0f, 1.0f);
        const float wx0 = 1.0f - fx;
        const float w00 = wx0 * wy0_u;
        const float w10 = fx  * wy0_u;
        const float w01 = wx0 * fy_u;
        const float w11 = fx  * fy_u;
        const int idx0 = by_u * nxp + bx;
        const int idx1 = idx0 + nxp;
        u[idx0]     += w00 * vx; u_w[idx0]     += w00;
        u[idx0 + 1] += w10 * vx; u_w[idx0 + 1] += w10;
        u[idx1]     += w01 * vx; u_w[idx1]     += w01;
        u[idx1 + 1] += w11 * vx; u_w[idx1 + 1] += w11;
    }

    const float qx_v = px - 0.5f;
    const int bx_v = clampi_val((int)qx_v, 0, nx - 2);
    const float fx_v = clampf_val(qx_v - (float)bx_v, 0.0f, 1.0f);
    const float wx0_v = 1.0f - fx_v;
    {
        const float qy = py;
        const int by = clampi_val((int)qy, 0, ny - 1);
        const float fy = clampf_val(qy - (float)by, 0.0f, 1.0f);
        const float wy0 = 1.0f - fy;
        const float w00 = wx0_v * wy0;
        const float w10 = fx_v  * wy0;
        const float w01 = wx0_v * fy;
        const float w11 = fx_v  * fy;
        const int idx0 = by * nx + bx_v;
        const int idx1 = idx0 + nx;
        v[idx0]     += w00 * vy; v_w[idx0]     += w00;
        v[idx0 + 1] += w10 * vy; v_w[idx0 + 1] += w10;
        v[idx1]     += w01 * vy; v_w[idx1]     += w01;
        v[idx1 + 1] += w11 * vy; v_w[idx1 + 1] += w11;
    }

    /* Only write density into awake cells so frozen sleeping tiles never drift at seams */
    const int ty0 = (by_u >> 3) * tile_nx;
    const int ty1 = ((by_u + 1) >> 3) * tile_nx;
    const int tx0 = bx_v >> 3;
    const int tx1 = (bx_v + 1) >> 3;
    const int d0 = by_u * nx + bx_v;
    const int d1 = d0 + nx;
    if (!tile_sleep[ty0 + tx0]) density[d0]     += 0.5f * wx0_v * wy0_u;
    if (!tile_sleep[ty0 + tx1]) density[d0 + 1] += 0.5f * fx_v  * wy0_u;
    if (!tile_sleep[ty1 + tx0]) density[d1]     += 0.5f * wx0_v * fy_u;
    if (!tile_sleep[ty1 + tx1]) density[d1 + 1] += 0.5f * fx_v  * fy_u;
}

void fluid_sim_set_gravity_point(FluidSim *sim, float gx, float gy)
{
    if (!sim) return;
    sim->grav_letter_idx = -1;
    sim->grav_point_x = clampf_val(gx, 2.0f, (float)sim->nx - 2.0f);
    sim->grav_point_y = clampf_val(gy, 2.0f, (float)sim->ny - 2.0f);
    wake_all_tiles(sim, 12, 2);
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
    wake_all_tiles(sim, 12, 2);
}

void fluid_sim_clear_gravity_letter(FluidSim *sim)
{
    if (!sim) return;
    sim->grav_letter_idx = -1;
    wake_all_tiles(sim, 12, 2);
}

void fluid_sim_compute_gravity(FluidSim *sim, const AppSettings *settings,
                               RigidGravityField *out_grav)
{
    if (!sim || !settings || !out_grav) return;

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

    float g_mag = 56.0f * ((float)sim->ny / 96.0f);
    if (settings->sim_gravity == SIM_GRAV_ZERO) g_mag = 0.0f;
    else if (settings->sim_gravity == SIM_GRAV_LOW) g_mag *= 0.4f;
    else if (settings->sim_gravity == SIM_GRAV_HIGH) g_mag *= 1.8f;

    memset(out_grav, 0, sizeof(*out_grav));
    out_grav->anchor_letter_idx = -1;

    switch (settings->sim_gravity_dir) {
        case SIM_GRAV_DIR_TOP:
            sim->gravity_tilt_x = 0.0f;
            sim->gravity_tilt_y = -1.0f;
            out_grav->gx = 0.0f;
            out_grav->gy = -g_mag;
            break;
        case SIM_GRAV_DIR_LEFT:
            sim->gravity_tilt_x = -1.0f;
            sim->gravity_tilt_y = 0.0f;
            out_grav->gx = -g_mag;
            out_grav->gy = 0.0f;
            break;
        case SIM_GRAV_DIR_RIGHT:
            sim->gravity_tilt_x = 1.0f;
            sim->gravity_tilt_y = 0.0f;
            out_grav->gx = g_mag;
            out_grav->gy = 0.0f;
            break;
        case SIM_GRAV_DIR_TILT: {
            float tx = clampf_val(sim->gravity_tilt_x, -1.0f, 1.0f);
            float ty = clampf_val(sim->gravity_tilt_y, -1.0f, 1.0f);
            const float len = fast_hypot(tx, ty);
            if (len < 0.05f) {
                tx = 0.0f;
                ty = 1.0f;
            } else if (len > 1.0f) {
                tx /= len;
                ty /= len;
            }
            out_grav->gx = tx * g_mag;
            out_grav->gy = ty * g_mag;
            break;
        }
        case SIM_GRAV_DIR_POINT: {
            out_grav->is_point = true;
            out_grav->point_x = sim->grav_point_x;
            out_grav->point_y = sim->grav_point_y;
            out_grav->mag = g_mag;
            float soft_r = fmaxf(2.5f, (float)sim->ny * 0.045f);
            if (sim->grav_letter_idx >= 0) {
                const RigidLetter *anchor = &sim->letters.items[sim->grav_letter_idx];
                soft_r = fmaxf(soft_r, anchor->bound_r * 0.55f);
                out_grav->anchor_letter_idx = sim->grav_letter_idx;
            }
            out_grav->soft_r = soft_r;
            break;
        }
        case SIM_GRAV_DIR_BOTTOM:
        default:
            sim->gravity_tilt_x = 0.0f;
            sim->gravity_tilt_y = 1.0f;
            out_grav->gx = 0.0f;
            out_grav->gy = g_mag;
            break;
    }
}

bool fluid_sim_sync_solid_geometry(FluidSim *sim)
{
    if (!sim) return false;
    bool changed = false;
    if (sim->letters.geometry_dirty) {
        rigid_world_rasterize_sdf(&sim->letters, sim->nx, sim->ny,
                                  sim->rigid_sdf, sim->rigid_vx, sim->rigid_vy);
        sim->letters.geometry_dirty = false;
        sim->solid_dirty = true;
        changed = true;
    }
    if (sim->solid_dirty) {
        rebuild_solid_geometry(sim);
        changed = true;
    }
    return changed;
}

void fluid_sim_rasterize_particles_to_grid(FluidSim *sim)
{
    if (!sim) return;
    const int nx = sim->nx;
    const int ny = sim->ny;
    const int nxp = nx + 1;
    const int n_cells = nx * ny;
    const int n_u = nxp * ny;
    const int n_v = nx * (ny + 1);

    memset(sim->u, 0, (size_t)n_u * sizeof(float));
    memset(sim->u_w, 0, (size_t)n_u * sizeof(float));
    memset(sim->v, 0, (size_t)n_v * sizeof(float));
    memset(sim->v_w, 0, (size_t)n_v * sizeof(float));
    memset(sim->density, 0, (size_t)n_cells * sizeof(float));

    const int n_p = sim->num_particles;
    for (int p = 0; p < n_p; p++) {
        const float px = sim->px[p];
        const float py = sim->py[p];
        const float pvx = sim->vx[p];
        const float pvy = sim->vy[p];

        /* 2x2 bilinear u-face scatter */
        const float qu_y = py - 0.5f;
        const int bx_u = clampi_val((int)px, 0, nx - 1);
        const int by_u = clampi_val((int)qu_y, 0, ny - 2);
        const float fx_u = clampf_val(px - (float)bx_u, 0.0f, 1.0f);
        const float fy_u = clampf_val(qu_y - (float)by_u, 0.0f, 1.0f);
        const float wx0_u = 1.0f - fx_u;
        const float wy0_u = 1.0f - fy_u;
        const int u0 = by_u * nxp + bx_u;
        const int u1 = u0 + nxp;
        const float wu00 = wx0_u * wy0_u, wu10 = fx_u * wy0_u;
        const float wu01 = wx0_u * fy_u,  wu11 = fx_u * fy_u;
        sim->u[u0] += wu00 * pvx; sim->u_w[u0] += wu00;
        sim->u[u0 + 1] += wu10 * pvx; sim->u_w[u0 + 1] += wu10;
        sim->u[u1] += wu01 * pvx; sim->u_w[u1] += wu01;
        sim->u[u1 + 1] += wu11 * pvx; sim->u_w[u1 + 1] += wu11;

        /* 2x2 bilinear v-face & cell density scatter */
        const float qv_x = px - 0.5f;
        const int bx_v = clampi_val((int)qv_x, 0, nx - 2);
        const int by_v = clampi_val((int)py, 0, ny - 1);
        const float fx_v = clampf_val(qv_x - (float)bx_v, 0.0f, 1.0f);
        const float fy_v = clampf_val(py - (float)by_v, 0.0f, 1.0f);
        const float wx0_v = 1.0f - fx_v;
        const float wy0_v = 1.0f - fy_v;
        const int v0 = by_v * nx + bx_v;
        const int v1 = v0 + nx;
        const float wv00 = wx0_v * wy0_v, wv10 = fx_v * wy0_v;
        const float wv01 = wx0_v * fy_v,  wv11 = fx_v * fy_v;
        sim->v[v0] += wv00 * pvy; sim->v_w[v0] += wv00;
        sim->v[v0 + 1] += wv10 * pvy; sim->v_w[v0 + 1] += wv10;
        sim->v[v1] += wv01 * pvy; sim->v_w[v1] += wv01;
        sim->v[v1 + 1] += wv11 * pvy; sim->v_w[v1 + 1] += wv11;

        const int d0 = by_u * nx + bx_v;
        const int d1 = d0 + nx;
        sim->density[d0]     += 0.5f * wx0_v * wy0_u;
        sim->density[d0 + 1] += 0.5f * fx_v  * wy0_u;
        sim->density[d1]     += 0.5f * wx0_v * fy_u;
        sim->density[d1 + 1] += 0.5f * fx_v  * fy_u;
    }

    for (int i = 0; i < n_u; i++) {
        sim->u[i] = (sim->u_w[i] > 1e-6f) ? (sim->u[i] / sim->u_w[i]) : 0.0f;
    }
    for (int i = 0; i < n_v; i++) {
        sim->v[i] = (sim->v_w[i] > 1e-6f) ? (sim->v[i] / sim->v_w[i]) : 0.0f;
    }
    for (int i = 0; i < n_cells; i++) {
        if (sim->solid_sdf[i] <= 0.0f) {
            sim->density[i] = 0.0f;
        } else if (sim->density[i] > 1.0f) {
            sim->density[i] = 1.0f;
        }
    }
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

    /* Wake all tiles & warm up pressure solver if gravity settings changed */
    if (settings->sim_gravity_dir != sim->last_grav_dir ||
        settings->sim_gravity != sim->last_grav_mode) {
        sim->last_grav_dir = settings->sim_gravity_dir;
        sim->last_grav_mode = settings->sim_gravity;
        wake_all_tiles(sim, 16, 3);
    }

    RigidGravityField gfield;
    fluid_sim_compute_gravity(sim, settings, &gfield);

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
        for (int bi = 0; bi < FLUID_MAX_RIGID_LETTERS; bi++) {
            const RigidLetter *b = &sim->letters.items[bi];
            if (!b->active) continue;
            if (b->mode != LETTER_BODY_PIN || (sim->letters.grab_active && sim->letters.grabbed_idx == bi)) {
                const float r = b->bound_r + 2.5f;
                wake_tiles_region(sim, b->x - r, b->y - r, b->x + r, b->y + r);
            }
        }
        sim->letters.geometry_dirty = false;
        sim->solid_dirty = true;
    }

    if (sim->solid_dirty) {
        rebuild_solid_geometry(sim);
    }

    /* 1. Continuous preset emitters + user-placed mini-spigots (capped, scaled for 2 PPC) */
    const float res_scale = (float)nx / 192.0f;
    if (settings->sim_spigot_flow > 0) {
        const float flow = (float)settings->sim_spigot_flow / 100.0f;
        const float rate = 134.0f * res_scale * res_scale * flow;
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

    /* User-placed mini-spigots (max FLUID_MAX_FLOW_EMITTERS = 4, scaled for 2 PPC) */
    {
        const float user_flow = fmaxf(0.45f, (float)settings->sim_spigot_flow / 100.0f);
        const float node_rate = 75.0f * res_scale * res_scale * user_flow;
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
            if (sim->drains[d].active) {
                has_drain = true;
                wake_tiles_region(sim, sim->drains[d].gx - pull_r, sim->drains[d].gy - pull_r,
                                  sim->drains[d].gx + pull_r, sim->drains[d].gy + pull_r);
            }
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
                        wake_tiles_region(sim, sim->px[last], sim->py[last], sim->px[last], sim->py[last]);
                        sim->px[p] = sim->px[last];
                        sim->py[p] = sim->py[last];
                        sim->vx[p] = sim->vx[last];
                        sim->vy[p] = sim->vy[last];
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
    const int tile_nx = sim->tile_nx;
    const int tile_ny = sim->tile_ny;
    const int n_tiles = tile_nx * tile_ny;
    const uint8_t *restrict tile_sleep = sim->tile_sleep;
    bool any_sleeping = false;
    if (sim->sleep_cooldown <= 0) {
        for (int t = 0; t < n_tiles; t++) {
            if (tile_sleep[t]) { any_sleeping = true; break; }
        }
    }

    /* 2. Zero MAC grid accumulators (preserve cached density inside sleeping 8x8 tiles) */
    memset(sim->u, 0, (size_t)n_u * sizeof(float));
    memset(sim->u_prev, 0, (size_t)n_u * sizeof(float));
    memset(sim->u_w, 0, (size_t)n_u * sizeof(float));
    memset(sim->u_valid, 0, (size_t)n_u * sizeof(uint8_t));
    memset(sim->v, 0, (size_t)n_v * sizeof(float));
    memset(sim->v_prev, 0, (size_t)n_v * sizeof(float));
    memset(sim->v_w, 0, (size_t)n_v * sizeof(float));
    memset(sim->v_valid, 0, (size_t)n_v * sizeof(uint8_t));

    if (!any_sleeping) {
        memset(sim->density, 0, (size_t)n_cells * sizeof(float));
    } else {
        for (int tj = 0; tj < tile_ny; tj++) {
            const int j0 = tj << 3;
            const int j1 = (j0 + 8 < ny) ? (j0 + 8) : ny;
            const int trow = tj * tile_nx;
            for (int ti = 0; ti < tile_nx; ti++) {
                if (tile_sleep[trow + ti]) continue;
                const int i0 = ti << 3;
                const int w = (i0 + 8 <= nx) ? 8 : (nx - i0);
                for (int j = j0; j < j1; j++) {
                    memset(&sim->density[j * nx + i0], 0, (size_t)w * sizeof(float));
                }
            }
        }
    }

    /* 3. 2x2 Bilinear FLIP/PIC P2G Transfer (skips sleeping 8x8 tiles) */
    const int p_threads = fluid_omp_threads(6);
    const int g_threads = fluid_omp_threads(4);
    (void)p_threads;
    (void)g_threads;

    {
        const float *restrict px_arr = sim->px;
        const float *restrict py_arr = sim->py;
        const float *restrict vx_arr = sim->vx;
        const float *restrict vy_arr = sim->vy;
        float *restrict u_arr = sim->u;
        float *restrict u_w_arr = sim->u_w;
        float *restrict v_arr = sim->v;
        float *restrict v_w_arr = sim->v_w;
        float *restrict dens_arr = sim->density;

#ifdef _OPENMP
        if (n_p >= 14000 && ny >= 128 && p_threads > 1) {
            int counts[FLUID_P2G_STRIPS];
            memset(counts, 0, sizeof(counts));
            const float inv_strip_h = (float)FLUID_P2G_STRIPS / (float)ny;

            for (int p = 0; p < n_p; p++) {
                if (any_sleeping) {
                    const int ti = clampi_val((int)px_arr[p] >> 3, 0, tile_nx - 1);
                    const int tj = clampi_val((int)py_arr[p] >> 3, 0, tile_ny - 1);
                    if (tile_sleep[tj * tile_nx + ti]) continue;
                }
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
                if (any_sleeping) {
                    const int ti = clampi_val((int)px_arr[p] >> 3, 0, tile_nx - 1);
                    const int tj = clampi_val((int)py_arr[p] >> 3, 0, tile_ny - 1);
                    if (tile_sleep[tj * tile_nx + ti]) continue;
                }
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
                            if (any_sleeping) {
                                p2g_scatter_particle_sleep_safe(px_arr[p], py_arr[p], vx_arr[p], vy_arr[p],
                                                                nx, ny, nxp, tile_nx, tile_sleep,
                                                                u_arr, u_w_arr, v_arr, v_w_arr, dens_arr);
                            } else {
                                p2g_scatter_particle(px_arr[p], py_arr[p], vx_arr[p], vy_arr[p],
                                                     nx, ny, nxp,
                                                     u_arr, u_w_arr, v_arr, v_w_arr, dens_arr);
                            }
                        }
                    }
                }
            }
        } else
#endif
        {
            if (any_sleeping) {
                for (int p = 0; p < n_p; p++) {
                    const float px = px_arr[p];
                    const float py = py_arr[p];
                    const int ti = clampi_val((int)px >> 3, 0, tile_nx - 1);
                    const int tj = clampi_val((int)py >> 3, 0, tile_ny - 1);
                    if (tile_sleep[tj * tile_nx + ti]) continue;
                    p2g_scatter_particle_sleep_safe(px, py, vx_arr[p], vy_arr[p],
                                                    nx, ny, nxp, tile_nx, tile_sleep,
                                                    u_arr, u_w_arr, v_arr, v_w_arr, dens_arr);
                }
            } else {
                for (int p = 0; p < n_p; p++) {
                    p2g_scatter_particle(px_arr[p], py_arr[p], vx_arr[p], vy_arr[p],
                                         nx, ny, nxp,
                                         u_arr, u_w_arr, v_arr, v_w_arr, dens_arr);
                }
            }
        }
    }

    /* 4. Normalize face velocities, snapshot u_prev/v_prev for FLIP, apply gravity & classify cells */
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
            for (int j = 0; j < ny; j++) {
                const int u_row = j * nxp;
                const int c_row = j * nx;
                for (int i = 0; i <= nx; i++) {
                    const int idx = u_row + i;
                    if (sim->u_theta[idx] <= 1e-4f) {
                        sim->u[idx] = 0.0f;
                        sim->u_prev[idx] = 0.0f;
                        sim->u_valid[idx] = 0;
                    } else if (sim->u_w[idx] > 1e-6f) {
                        const float u_norm = sim->u[idx] / sim->u_w[idx];
                        sim->u_prev[idx] = u_norm;
                        sim->u[idx] = u_norm + gx * dt;
                        sim->u_valid[idx] = 1;
                    } else if (any_sleeping && i > 0 && i < nx &&
                               (sim->density[c_row + i - 1] > 0.28f || sim->density[c_row + i] > 0.28f)) {
                        sim->u_prev[idx] = 0.0f;
                        sim->u[idx] = gx * dt;
                        sim->u_valid[idx] = 1;
                    }
                }
            }

            #pragma omp for schedule(static) nowait
            for (int j = 0; j <= ny; j++) {
                const int v_row = j * nx;
                for (int i = 0; i < nx; i++) {
                    const int idx = v_row + i;
                    if (sim->v_theta[idx] <= 1e-4f) {
                        sim->v[idx] = 0.0f;
                        sim->v_prev[idx] = 0.0f;
                        sim->v_valid[idx] = 0;
                    } else if (sim->v_w[idx] > 1e-6f) {
                        const float v_norm = sim->v[idx] / sim->v_w[idx];
                        sim->v_prev[idx] = v_norm;
                        sim->v[idx] = v_norm + gy * dt;
                        sim->v_valid[idx] = 1;
                    } else if (any_sleeping && j > 0 && j < ny &&
                               (sim->density[(j - 1) * nx + i] > 0.28f || sim->density[j * nx + i] > 0.28f)) {
                        sim->v_prev[idx] = 0.0f;
                        sim->v[idx] = gy * dt;
                        sim->v_valid[idx] = 1;
                    }
                }
            }
        } else {
            #pragma omp for schedule(static) nowait
            for (int j = 0; j < ny; j++) {
                const float dy = gpy - ((float)j + 0.5f);
                const float dy2_s = dy * dy + soft_r2;
                const int row = j * nxp;
                const int c_row = j * nx;
                for (int i = 0; i <= nx; i++) {
                    const int idx = row + i;
                    if (sim->u_theta[idx] <= 1e-4f) {
                        sim->u[idx] = 0.0f;
                        sim->u_prev[idx] = 0.0f;
                        sim->u_valid[idx] = 0;
                    } else if (sim->u_w[idx] > 1e-6f) {
                        const float dx = gpx - (float)i;
                        const float inv_d = 1.0f / sqrtf(dx * dx + dy2_s);
                        const float u_norm = sim->u[idx] / sim->u_w[idx];
                        sim->u_prev[idx] = u_norm;
                        sim->u[idx] = u_norm + dx * inv_d * g_dt;
                        sim->u_valid[idx] = 1;
                    } else if (any_sleeping && i > 0 && i < nx &&
                               (sim->density[c_row + i - 1] > 0.28f || sim->density[c_row + i] > 0.28f)) {
                        const float dx = gpx - (float)i;
                        const float inv_d = 1.0f / sqrtf(dx * dx + dy2_s);
                        sim->u_prev[idx] = 0.0f;
                        sim->u[idx] = dx * inv_d * g_dt;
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
                        sim->v_prev[idx] = 0.0f;
                        sim->v_valid[idx] = 0;
                    } else if (sim->v_w[idx] > 1e-6f) {
                        const float dx = gpx - ((float)i + 0.5f);
                        const float inv_d = 1.0f / sqrtf(dx * dx + dy2_s);
                        const float v_norm = sim->v[idx] / sim->v_w[idx];
                        sim->v_prev[idx] = v_norm;
                        sim->v[idx] = v_norm + dy * inv_d * g_dt;
                        sim->v_valid[idx] = 1;
                    } else if (any_sleeping && j > 0 && j < ny &&
                               (sim->density[(j - 1) * nx + i] > 0.28f || sim->density[j * nx + i] > 0.28f)) {
                        const float dx = gpx - ((float)i + 0.5f);
                        const float inv_d = 1.0f / sqrtf(dx * dx + dy2_s);
                        sim->v_prev[idx] = 0.0f;
                        sim->v[idx] = dy * inv_d * g_dt;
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
            } else if (sim->density[i] > 0.28f) {
                sim->cell_type[i] = FLUID_CELL_FLUID;
                sim->liquid_phi[i] = clampf_val(0.55f - sim->density[i], -1.0f, -0.05f);
            } else {
                sim->cell_type[i] = FLUID_CELL_AIR;
                sim->liquid_phi[i] = clampf_val(0.55f - sim->density[i], 0.05f, 0.75f);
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

    /* 7. 1-Pass Extrapolation + FLIP Delta Precompute + Gated Vorticity & Splash Foam */
    extrapolate_velocities(sim);

    {
        const float *restrict u_cur = sim->u;
        const float *restrict v_cur = sim->v;
        float *restrict du = sim->u_prev;
        float *restrict dv = sim->v_prev;
        #pragma omp parallel num_threads(g_threads) if (n_cells >= 65536)
        {
            #pragma omp for schedule(static) nowait
            for (int i = 0; i < n_u; i++) {
                du[i] = u_cur[i] - du[i];
            }
            #pragma omp for schedule(static) nowait
            for (int i = 0; i < n_v; i++) {
                dv[i] = v_cur[i] - dv[i];
            }
        }
    }

    const bool need_vorticity = (settings->sim_viz == SIM_VIZ_VORTICITY_PRESS);
    const float splash_thresh = (float)ny * 0.34f;
    const float splash_thresh2 = splash_thresh * splash_thresh;
    #pragma omp parallel for schedule(static) num_threads(g_threads) if (n_cells >= 65536)
    for (int j = 1; j < ny - 1; j++) {
        const int tj_row = (j >> 3) * tile_nx;
        const int row = j * nx;
        for (int i = 1; i < nx - 1; i++) {
            const int idx = row + i;
            if (sim->cell_type[idx] != FLUID_CELL_FLUID) {
                if (need_vorticity) sim->vorticity[idx] = 0.0f;
                continue;
            }
            if (need_vorticity) {
                const float dv_dx = 0.25f * (
                    (sim->v[row + (i + 1)] + sim->v[row + nx + (i + 1)]) -
                    (sim->v[row + (i - 1)] + sim->v[row + nx + (i - 1)])
                );
                const float du_dy = 0.25f * (
                    (sim->u[(j + 1) * nxp + i] + sim->u[(j + 1) * nxp + (i + 1)]) -
                    (sim->u[(j - 1) * nxp + i] + sim->u[(j - 1) * nxp + (i + 1)])
                );
                sim->vorticity[idx] = dv_dx - du_dy;
            }
            if (any_sleeping && tile_sleep[tj_row + (i >> 3)]) continue;

            const bool near_air = (sim->cell_type[idx - nx] == FLUID_CELL_AIR ||
                                   sim->cell_type[idx + nx] == FLUID_CELL_AIR ||
                                   sim->cell_type[idx - 1] == FLUID_CELL_AIR ||
                                   sim->cell_type[idx + 1] == FLUID_CELL_AIR);
            if (near_air || sim->solid_sdf[idx] < 1.6f) {
                const float cu = 0.5f * (sim->u[j * nxp + i] + sim->u[j * nxp + i + 1]);
                const float cv = 0.5f * (sim->v[row + i] + sim->v[row + nx + i]);
                const float cspd2 = cu * cu + cv * cv;
                if (cspd2 > splash_thresh2) {
                    const float cspd = sqrtf(cspd2);
                    const float f = clampf_val((cspd - splash_thresh) / (splash_thresh * 1.15f), 0.0f, 1.0f);
                    if (f > sim->impact_foam[idx]) sim->impact_foam[idx] = f;
                }
            }
        }
    }

    /* 8. Fused 2x2 Bilinear FLIP/PIC G2P + Advection + Density Relaxation + Single Fast-Path SDF */
    const float pic_blend = clampf_val(0.06f + (float)settings->sim_viscosity * 0.004f, 0.06f, 0.35f);
    const float flip_blend = 1.0f - pic_blend;
    const float visc_damp = fmaxf(0.5f, 1.0f - ((float)settings->sim_viscosity * 0.03f) * dt);
    const float max_speed = fmaxf((float)nx, (float)ny) * 1.45f;
    const float *restrict u_grid = sim->u;
    const float *restrict du_grid = sim->u_prev;
    const float *restrict v_grid = sim->v;
    const float *restrict dv_grid = sim->v_prev;
    const float *restrict dens_grid = sim->density;
    const float *restrict solid_grid = sim->solid_sdf;
    float *restrict px_arr = sim->px;
    float *restrict py_arr = sim->py;
    float *restrict vx_arr = sim->vx;
    float *restrict vy_arr = sim->vy;

    #pragma omp parallel for schedule(static) num_threads(p_threads) if (n_p >= 14000)
    for (int p = 0; p < n_p; p++) {
        float px = px_arr[p];
        float py = py_arr[p];

        if (any_sleeping) {
            const int ti = clampi_val((int)px >> 3, 0, tile_nx - 1);
            const int tj = clampi_val((int)py >> 3, 0, tile_ny - 1);
            if (tile_sleep[tj * tile_nx + ti]) continue;
        }

        /* Gather 2x2 bilinear u_pic & u_delta */
        float u_pic, u_del;
        {
            const float qx = px;
            const float qy = py - 0.5f;
            const int bx = clampi_val((int)qx, 0, nx - 1);
            const int by = clampi_val((int)qy, 0, ny - 2);
            const float fx = clampf_val(qx - (float)bx, 0.0f, 1.0f);
            const float fy = clampf_val(qy - (float)by, 0.0f, 1.0f);
            const float wx0 = 1.0f - fx;
            const float wy0 = 1.0f - fy;
            const float w00 = wx0 * wy0;
            const float w10 = fx  * wy0;
            const float w01 = wx0 * fy;
            const float w11 = fx  * fy;
            const int idx0 = by * nxp + bx;
            const int idx1 = idx0 + nxp;

            u_pic = w00 * u_grid[idx0]  + w10 * u_grid[idx0 + 1] +
                    w01 * u_grid[idx1]  + w11 * u_grid[idx1 + 1];
            u_del = w00 * du_grid[idx0] + w10 * du_grid[idx0 + 1] +
                    w01 * du_grid[idx1] + w11 * du_grid[idx1 + 1];
        }

        /* Gather 2x2 bilinear v_pic & v_delta */
        float v_pic, v_del;
        {
            const float qx = px - 0.5f;
            const float qy = py;
            const int bx = clampi_val((int)qx, 0, nx - 2);
            const int by = clampi_val((int)qy, 0, ny - 1);
            const float fx = clampf_val(qx - (float)bx, 0.0f, 1.0f);
            const float fy = clampf_val(qy - (float)by, 0.0f, 1.0f);
            const float wx0 = 1.0f - fx;
            const float wy0 = 1.0f - fy;
            const float w00 = wx0 * wy0;
            const float w10 = fx  * wy0;
            const float w01 = wx0 * fy;
            const float w11 = fx  * fy;
            const int idx0 = by * nx + bx;
            const int idx1 = idx0 + nx;

            v_pic = w00 * v_grid[idx0]  + w10 * v_grid[idx0 + 1] +
                    w01 * v_grid[idx1]  + w11 * v_grid[idx1 + 1];
            v_del = w00 * dv_grid[idx0] + w10 * dv_grid[idx0 + 1] +
                    w01 * dv_grid[idx1] + w11 * dv_grid[idx1 + 1];
        }

        float new_vx = pic_blend * u_pic + flip_blend * (vx_arr[p] + u_del);
        float new_vy = pic_blend * v_pic + flip_blend * (vy_arr[p] + v_del);
        new_vx = clampf_val(new_vx * visc_damp, -max_speed, max_speed);
        new_vy = clampf_val(new_vy * visc_damp, -max_speed, max_speed);

        px += new_vx * dt;
        py += new_vy * dt;

        /* Relax over-dense bulk particles BEFORE the single fast-path SDF push */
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
    }

    /* 9. Update 8x8 calm-water sleep tiles (1-tile 8-connected dilation + 6-frame hysteresis) */
    if (sim->sleep_cooldown > 0) {
        sim->sleep_cooldown--;
        memset(sim->tile_sleep, 0, (size_t)n_tiles);
        memset(sim->tile_calm_streak, 0, (size_t)n_tiles);
    } else {
        uint8_t *restrict awake_raw = sim->tile_awake_tmp;
        const float wake_spd = fmaxf(0.95f, (float)ny * 0.014f);
        const float wake_spd2 = wake_spd * wake_spd;

        for (int tj = 0; tj < tile_ny; tj++) {
            const int j0 = tj << 3;
            const int j1 = (j0 + 8 < ny) ? (j0 + 8) : ny;
            const int trow = tj * tile_nx;
            for (int ti = 0; ti < tile_nx; ti++) {
                const int i0 = ti << 3;
                const int i1 = (i0 + 8 < nx) ? (i0 + 8) : nx;
                uint8_t awake = 0;
                for (int j = j0; j < j1 && !awake; j++) {
                    const int crow = j * nx;
                    const int urow = j * nxp;
                    for (int i = i0; i < i1; i++) {
                        const int cidx = crow + i;
                        if (sim->cell_type[cidx] != FLUID_CELL_FLUID) continue;
                        const float cu = 0.5f * (u_grid[urow + i] + u_grid[urow + i + 1]);
                        const float cv = 0.5f * (v_grid[crow + i] + v_grid[crow + nx + i]);
                        if (cu * cu + cv * cv > wake_spd2) { awake = 1; break; }
                    }
                }
                awake_raw[trow + ti] = awake;
            }
        }

        /* Keep tiles around dynamic rigid letters & active flow nodes awake */
        for (int bi = 0; bi < FLUID_MAX_RIGID_LETTERS; bi++) {
            const RigidLetter *b = &sim->letters.items[bi];
            if (!b->active || b->mode == LETTER_BODY_PIN) continue;
            const float bspd2 = b->vx * b->vx + b->vy * b->vy + b->omega * b->omega * 4.0f;
            if (bspd2 > 0.04f || (sim->letters.grab_active && sim->letters.grabbed_idx == bi)) {
                const int tx0 = clampi_val((int)floorf(b->x - b->bound_r) >> 3, 0, tile_nx - 1);
                const int tx1 = clampi_val((int)ceilf(b->x + b->bound_r) >> 3, 0, tile_nx - 1);
                const int ty0 = clampi_val((int)floorf(b->y - b->bound_r) >> 3, 0, tile_ny - 1);
                const int ty1 = clampi_val((int)ceilf(b->y + b->bound_r) >> 3, 0, tile_ny - 1);
                for (int tj = ty0; tj <= ty1; tj++) {
                    for (int ti = tx0; ti <= tx1; ti++) awake_raw[tj * tile_nx + ti] = 1;
                }
            }
        }

        for (int tj = 0; tj < tile_ny; tj++) {
            const int jmin = (tj > 0) ? tj - 1 : 0;
            const int jmax = (tj + 1 < tile_ny) ? tj + 1 : tile_ny - 1;
            const int trow = tj * tile_nx;
            for (int ti = 0; ti < tile_nx; ti++) {
                const int imin = (ti > 0) ? ti - 1 : 0;
                const int imax = (ti + 1 < tile_nx) ? ti + 1 : tile_nx - 1;
                uint8_t near_awake = 0;
                for (int nj = jmin; nj <= jmax && !near_awake; nj++) {
                    const int nrow = nj * tile_nx;
                    for (int ni = imin; ni <= imax; ni++) {
                        if (awake_raw[nrow + ni]) { near_awake = 1; break; }
                    }
                }
                const int tidx = trow + ti;
                if (near_awake) {
                    sim->tile_calm_streak[tidx] = 0;
                    sim->tile_sleep[tidx] = 0;
                } else {
                    if (sim->tile_calm_streak[tidx] < 255) sim->tile_calm_streak[tidx]++;
                    if (sim->tile_calm_streak[tidx] >= 6) sim->tile_sleep[tidx] = 1;
                }
            }
        }
    }

    sim->last_step_ms = now_ms() - t0;
}
