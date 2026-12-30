#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "asim_internal.h"

#if !defined(_OPENMP) && (defined(__GNUC__) || defined(__clang__))
#pragma GCC diagnostic ignored "-Wunknown-pragmas"
#endif

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <time.h>
#endif

double asim_now_ms(void)
{
#ifdef _WIN32
    static LARGE_INTEGER s_freq = { 0 };
    if (s_freq.QuadPart == 0) {
        QueryPerformanceFrequency(&s_freq);
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart * 1000.0 / (double)s_freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec * 1e-6;
#endif
}

static inline float fast_hypot(float x, float y)
{
    return sqrtf(x * x + y * y);
}

static int round_mult16(float val, int min_v, int max_v)
{
    int r = ((int)roundf(val / 16.0f)) * 16;
    if (r < min_v) r = min_v;
    if (r > max_v) r = max_v;
    return r;
}

/* ============================================================================
 * Config & Sizing Helpers
 * ============================================================================ */

AsimConfig asim_config_default(int nx, int ny)
{
    AsimConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.nx = (nx >= 16) ? nx : 192;
    cfg.ny = (ny >= 8) ? ny : 96;
    cfg.max_particles = 0; /* Auto: ~1.5x cells */
    cfg.max_threads = 0;   /* Auto safe OpenMP heuristic */
    cfg.seed = 0x51A7C0DEu;
    return cfg;
}

AsimStepParams asim_step_params_default(int ny)
{
    AsimStepParams p;
    memset(&p, 0, sizeof(p));
    const float g_mag = 56.0f * ((float)((ny > 0) ? ny : 96) / 96.0f);
    p.gravity = asim_gravity_uniform(0.0f, g_mag);
    p.viscosity = 0.05f;
    p.emitter_flow = 0.50f;
    p.compute_vorticity = false;
    p.allow_sleep = true;
    return p;
}

void asim_compute_dims_for_aspect(int base_nx, int base_ny, float aspect,
                                  int *out_nx, int *out_ny)
{
    const float clamped_aspect = asim_clampf(aspect, 0.38f, 3.2f);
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
}

/* ============================================================================
 * Solid Geometry, Sleep Tiles, and Particle Spawning
 * ============================================================================ */

static void rebuild_solid_geometry(AsimSim *sim)
{
    const int nx = sim->nx;
    const int ny = sim->ny;
    const int nxp = nx + 1;
    const int nyp = ny + 1;
    const int g_threads = asim_resolve_threads(sim->max_threads, 4);
    (void)g_threads;

    /* 1. Combine outer domain walls, painted walls, and external dynamic solids */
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
        const int j0 = asim_clampi(j - 1, 0, ny - 1);
        const int j1 = asim_clampi(j, 0, ny - 1);
        const int r0 = j0 * nx;
        const int r1 = j1 * nx;
        const int nr = j * nxp;
        for (int i = 0; i < nxp; i++) {
            const int i0 = asim_clampi(i - 1, 0, nx - 1);
            const int i1 = asim_clampi(i, 0, nx - 1);
            sim->node_sdf[nr + i] = 0.25f * (
                sim->solid_sdf[r0 + i0] +
                sim->solid_sdf[r0 + i1] +
                sim->solid_sdf[r1 + i0] +
                sim->solid_sdf[r1 + i1]
            );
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
                    const float th = asim_open_aperture(pa, pb);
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
                    const float th = asim_open_aperture(pa, pb);
                    sim->v_theta[v_idx] = (th < 0.05f) ? 0.0f : th;
                }
            }
        }
    }

    sim->solid_dirty = false;
}

static void wake_all_tiles(AsimSim *sim, int cooldown, int mg_warmup)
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

void asim_wake_region(AsimSim *sim, float x0, float y0, float x1, float y1)
{
    if (!sim || !sim->tile_sleep || !sim->tile_calm_streak) return;
    const int tx0 = asim_clampi(((int)floorf(x0) >> 3) - 1, 0, sim->tile_nx - 1);
    const int tx1 = asim_clampi(((int)ceilf(x1) >> 3) + 1, 0, sim->tile_nx - 1);
    const int ty0 = asim_clampi(((int)floorf(y0) >> 3) - 1, 0, sim->tile_ny - 1);
    const int ty1 = asim_clampi(((int)ceilf(y1) >> 3) + 1, 0, sim->tile_ny - 1);
    for (int tj = ty0; tj <= ty1; tj++) {
        const int row = tj * sim->tile_nx;
        for (int ti = tx0; ti <= tx1; ti++) {
            sim->tile_sleep[row + ti] = 0;
            sim->tile_calm_streak[row + ti] = 0;
        }
    }
}

void asim_wake_all(AsimSim *sim)
{
    wake_all_tiles(sim, 12, 2);
}

static void spawn_particle(AsimSim *sim, float x, float y, float vx, float vy)
{
    if (x < 1.5f || x > (float)sim->nx - 1.5f || y < 1.5f || y > (float)sim->ny - 1.5f) {
        return;
    }

    const int ci = asim_clampi((int)x, 0, sim->nx - 1);
    const int cj = asim_clampi((int)y, 0, sim->ny - 1);
    if (sim->solid_sdf[cj * sim->nx + ci] < 0.05f) {
        return;
    }

    int idx;
    if (sim->num_particles < sim->max_particles) {
        idx = sim->num_particles++;
    } else {
        idx = sim->recycle_cursor;
        sim->recycle_cursor = (sim->recycle_cursor + 1) % sim->max_particles;
        asim_wake_region(sim, sim->px[idx], sim->py[idx], sim->px[idx], sim->py[idx]);
    }

    sim->px[idx] = x;
    sim->py[idx] = y;
    sim->vx[idx] = vx;
    sim->vy[idx] = vy;
}

static void emit_blob_particles(AsimSim *sim, float gx, float gy,
                                float vx, float vy, float radius, int count)
{
    if (!sim || count <= 0) return;
    asim_wake_region(sim, gx - radius - 2.0f, gy - radius - 2.0f,
                     gx + radius + 2.0f, gy + radius + 2.0f);
    for (int k = 0; k < count; k++) {
        const float angle = asim_rng_next_f32(&sim->rng) * 6.2831853f;
        const float r = sqrtf(asim_rng_next_f32(&sim->rng)) * radius;
        const float jvx = (asim_rng_next_f32(&sim->rng) - 0.5f) * 4.0f;
        const float jvy = (asim_rng_next_f32(&sim->rng) - 0.5f) * 4.0f;
        spawn_particle(sim, gx + cosf(angle) * r, gy + sinf(angle) * r, vx + jvx, vy + jvy);
    }
}

/* ============================================================================
 * Lifecycle
 * ============================================================================ */

AsimSim *asim_create(const AsimConfig *cfg)
{
    AsimConfig c = cfg ? *cfg : asim_config_default(192, 96);
    if (c.nx < 16 || c.ny < 8) return NULL;

    const int nx = c.nx;
    const int ny = c.ny;
    const int max_p = (c.max_particles > 0) ? c.max_particles : (nx * ny * 3 / 2);

    AsimSim *sim = (AsimSim *)calloc(1, sizeof(*sim));
    if (!sim) return NULL;

    sim->nx = nx;
    sim->ny = ny;
    sim->max_particles = max_p;
    sim->max_threads = c.max_threads;
    asim_rng_seed(&sim->rng, c.seed);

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

    if (!sim->px || !sim->py || !sim->vx || !sim->vy ||
        !sim->strip_indices ||
        !sim->u || !sim->u_prev || !sim->u_w || !sim->u_theta || !sim->u_valid ||
        !sim->v || !sim->v_prev || !sim->v_w || !sim->v_theta || !sim->v_valid ||
        !sim->user_wall_sdf ||
        !sim->rigid_sdf || !sim->rigid_vx || !sim->rigid_vy ||
        !sim->solid_sdf || !sim->node_sdf ||
        !sim->liquid_phi || !sim->density || !sim->pressure || !sim->vorticity ||
        !sim->impact_foam || !sim->pcg_b0 ||
        !sim->cell_type || !sim->wall_adj ||
        !sim->tile_sleep || !sim->tile_calm_streak || !sim->tile_awake_tmp ||
        !asim_mg_init(&sim->mg, nx, ny, c.max_threads)) {
        asim_destroy(sim);
        return NULL;
    }

    for (size_t i = 0; i < n_cells; i++) {
        sim->user_wall_sdf[i] = 1000.0f;
        sim->rigid_sdf[i] = 1000.0f;
    }

    rebuild_solid_geometry(sim);
    return sim;
}

void asim_destroy(AsimSim *sim)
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

    asim_mg_free(&sim->mg);
    free(sim);
}

void asim_reset(AsimSim *sim)
{
    if (!sim) return;

    sim->num_particles = 0;
    sim->recycle_cursor = 0;
    sim->gpu_stir_count = 0;
    sim->gpu_pour_pending = false;
    sim->has_last_grav = false;
    memset(sim->emitters, 0, sizeof(sim->emitters));
    memset(sim->drains, 0, sizeof(sim->drains));

    const size_t n_cells = (size_t)sim->nx * (size_t)sim->ny;
    memset(sim->u, 0, (size_t)(sim->nx + 1) * (size_t)sim->ny * sizeof(float));
    memset(sim->u_prev, 0, (size_t)(sim->nx + 1) * (size_t)sim->ny * sizeof(float));
    memset(sim->v, 0, (size_t)sim->nx * (size_t)(sim->ny + 1) * sizeof(float));
    memset(sim->v_prev, 0, (size_t)sim->nx * (size_t)(sim->ny + 1) * sizeof(float));
    memset(sim->pressure, 0, n_cells * sizeof(float));
    memset(sim->density, 0, n_cells * sizeof(float));
    memset(sim->vorticity, 0, n_cells * sizeof(float));
    memset(sim->impact_foam, 0, n_cells * sizeof(float));
    memset(sim->cell_type, 0, n_cells * sizeof(uint8_t));

    wake_all_tiles(sim, 16, 3);
}

/* ============================================================================
 * Read-Only Field Inspection & Sampling
 * ============================================================================ */

AsimView asim_view(const AsimSim *sim)
{
    AsimView v;
    memset(&v, 0, sizeof(v));
    if (!sim) return v;

    v.nx = sim->nx;
    v.ny = sim->ny;
    v.num_particles = sim->num_particles;
    v.max_particles = sim->max_particles;
    v.density = sim->density;
    v.u = sim->u;
    v.v = sim->v;
    v.pressure = sim->pressure;
    v.vorticity = sim->vorticity;
    v.impact_foam = sim->impact_foam;
    v.solid_sdf = sim->solid_sdf;
    v.user_wall_sdf = sim->user_wall_sdf;
    v.rigid_sdf = sim->rigid_sdf;
    v.rigid_vx = sim->rigid_vx;
    v.rigid_vy = sim->rigid_vy;
    v.cell_type = sim->cell_type;
    v.px = sim->px;
    v.py = sim->py;
    v.vx = sim->vx;
    v.vy = sim->vy;
    v.has_user_walls = sim->has_user_walls;
    v.last_step_ms = sim->last_step_ms;
    v.last_mg_iters = sim->last_mg_iters;
    return v;
}

void asim_sample_fluid(const AsimSim *sim, float gx, float gy,
                       float *out_density, float *out_vx, float *out_vy)
{
    if (!sim) {
        if (out_density) *out_density = 0.0f;
        if (out_vx) *out_vx = 0.0f;
        if (out_vy) *out_vy = 0.0f;
        return;
    }
    if (out_density) {
        *out_density = asim_mac_sample_cell(sim->density, sim->nx, sim->ny, gx, gy);
    }
    if (out_vx) {
        *out_vx = asim_mac_sample_u(sim->u, sim->nx, sim->ny, gx, gy);
    }
    if (out_vy) {
        *out_vy = asim_mac_sample_v(sim->v, sim->nx, sim->ny, gx, gy);
    }
}

void asim_norm_to_grid(const AsimSim *sim, float nx_norm, float ny_norm,
                       float *out_gx, float *out_gy)
{
    if (!sim) return;
    if (out_gx) *out_gx = asim_clampf(nx_norm, 0.0f, 1.0f) * (float)sim->nx;
    if (out_gy) *out_gy = asim_clampf(ny_norm, 0.0f, 1.0f) * (float)sim->ny;
}

/* ============================================================================
 * Composable Water Volume & Scene Primitives
 * ============================================================================ */

void asim_fill_rect(AsimSim *sim, float x0, float y0, float x1, float y1,
                    float vx, float vy)
{
    if (!sim) return;
    if (sim->solid_dirty) rebuild_solid_geometry(sim);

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
                const float px = (float)i + k_ox[k] + (asim_rng_next_f32(&sim->rng) - 0.5f) * 0.22f;
                const float py = (float)j + k_oy[k] + (asim_rng_next_f32(&sim->rng) - 0.5f) * 0.22f;
                if (px >= x0 && px < x1 && py >= y0 && py < y1) {
                    spawn_particle(sim, px, py, vx, vy);
                }
            }
        }
    }
    asim_wake_region(sim, x0, y0, x1, y1);
}

void asim_fill_circle(AsimSim *sim, float cx, float cy, float radius,
                      float vx, float vy)
{
    if (!sim || radius <= 0.0f) return;
    if (sim->solid_dirty) rebuild_solid_geometry(sim);

    const float r2 = radius * radius;
    const int ix0 = asim_clampi((int)floorf(cx - radius), 1, sim->nx - 2);
    const int iy0 = asim_clampi((int)floorf(cy - radius), 1, sim->ny - 2);
    const int ix1 = asim_clampi((int)ceilf(cx + radius), 1, sim->nx - 1);
    const int iy1 = asim_clampi((int)ceilf(cy + radius), 1, sim->ny - 1);
    static const float k_ox[2] = { 0.28f, 0.72f };
    static const float k_oy[2] = { 0.28f, 0.72f };

    for (int j = iy0; j < iy1; j++) {
        for (int i = ix0; i < ix1; i++) {
            for (int k = 0; k < 2; k++) {
                const float px = (float)i + k_ox[k] + (asim_rng_next_f32(&sim->rng) - 0.5f) * 0.22f;
                const float py = (float)j + k_oy[k] + (asim_rng_next_f32(&sim->rng) - 0.5f) * 0.22f;
                const float dx = px - cx;
                const float dy = py - cy;
                if (dx * dx + dy * dy <= r2) {
                    spawn_particle(sim, px, py, vx, vy);
                }
            }
        }
    }
    asim_wake_region(sim, cx - radius, cy - radius, cx + radius, cy + radius);
}

void asim_fill_sdf(AsimSim *sim, AsimSdfFn sdf_fn, void *userdata,
                   float vx, float vy)
{
    if (!sim || !sdf_fn) return;
    if (sim->solid_dirty) rebuild_solid_geometry(sim);

    static const float k_ox[2] = { 0.28f, 0.72f };
    static const float k_oy[2] = { 0.28f, 0.72f };
    for (int j = 2; j < sim->ny - 2; j++) {
        for (int i = 2; i < sim->nx - 2; i++) {
            for (int k = 0; k < 2; k++) {
                const float px = (float)i + k_ox[k] + (asim_rng_next_f32(&sim->rng) - 0.5f) * 0.22f;
                const float py = (float)j + k_oy[k] + (asim_rng_next_f32(&sim->rng) - 0.5f) * 0.22f;
                if (sdf_fn(px, py, userdata) <= 0.0f) {
                    spawn_particle(sim, px, py, vx, vy);
                }
            }
        }
    }
    wake_all_tiles(sim, 16, 3);
}

void asim_load_preset(AsimSim *sim, AsimPreset preset)
{
    if (!sim) return;
    asim_reset(sim);
    if (sim->solid_dirty) rebuild_solid_geometry(sim);

    const float nx = (float)sim->nx;
    const float ny = (float)sim->ny;
    const float res_scale = fmaxf(0.55f, fmaxf(nx, ny) / 192.0f);

    switch (preset) {
        case ASIM_PRESET_DAM_BREAK:
            asim_fill_rect(sim, 2.0f, ny * 0.22f, nx * 0.34f, ny - 2.0f, 6.0f, 0.0f);
            break;

        case ASIM_PRESET_TWIN_JETS: {
            const float ey = ny * 0.38f;
            const float margin = 2.5f + 1.2f * res_scale;
            asim_add_emitter_ex(sim, margin, ey,
                                48.0f * res_scale, -4.0f * res_scale,
                                2.0f * res_scale, 0.90f, 0.0f, 1);
            asim_add_emitter_ex(sim, nx - margin, ey,
                                -48.0f * res_scale, -4.0f * res_scale,
                                2.0f * res_scale, 0.90f, 0.0f, 1);
            asim_fill_rect(sim, 2.0f, ny * 0.84f, nx - 2.0f, ny - 2.0f, 0.0f, 0.0f);
            asim_fill_rect(sim, 4.0f, ny * 0.34f, nx * 0.16f, ny * 0.44f, 44.0f, -6.0f);
            asim_fill_rect(sim, nx * 0.84f, ny * 0.34f, nx - 4.0f, ny * 0.44f, -44.0f, -6.0f);
            break;
        }

        case ASIM_PRESET_SLOSHING_TANK: {
            const int j_start = asim_clampi((int)(ny * 0.38f), 2, sim->ny - 2);
            for (int j = j_start; j < sim->ny - 2; j++) {
                for (int i = 2; i < sim->nx - 2; i++) {
                    const float t = (float)i / nx;
                    const float surface = ny * (0.56f + 0.16f * cosf(t * 3.14159265f));
                    if ((float)j + 0.5f >= surface) {
                        asim_fill_rect(sim, (float)i, (float)j, (float)(i + 1), (float)(j + 1),
                                       12.0f * sinf(t * 3.14159265f), 0.0f);
                    }
                }
            }
            break;
        }

        case ASIM_PRESET_EMPTY:
        default:
            break;
    }
}

/* ============================================================================
 * Interactive Brushes, Walls, Emitters, Drains, and Dynamic Solids
 * ============================================================================ */

void asim_clear_walls(AsimSim *sim)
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

void asim_paint_wall(AsimSim *sim, float gx, float gy, float radius, bool erase)
{
    if (!sim || radius <= 0.1f) return;
    const int pad = (int)ceilf(radius) + 3;
    const int x0 = asim_clampi((int)floorf(gx) - pad, 1, sim->nx - 2);
    const int x1 = asim_clampi((int)ceilf(gx) + pad, 1, sim->nx - 2);
    const int y0 = asim_clampi((int)floorf(gy) - pad, 1, sim->ny - 2);
    const int y1 = asim_clampi((int)ceilf(gy) + pad, 1, sim->ny - 2);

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
    asim_wake_region(sim, gx - radius - 2.0f, gy - radius - 2.0f,
                     gx + radius + 2.0f, gy + radius + 2.0f);
}

void asim_paint_wall_segment(AsimSim *sim, float x0, float y0, float x1, float y1,
                             float radius, bool erase)
{
    if (!sim || radius <= 0.1f) return;
    const int pad = (int)ceilf(radius) + 3;
    const int ix0 = asim_clampi((int)floorf(fminf(x0, x1)) - pad, 1, sim->nx - 2);
    const int ix1 = asim_clampi((int)ceilf(fmaxf(x0, x1)) + pad, 1, sim->nx - 2);
    const int iy0 = asim_clampi((int)floorf(fminf(y0, y1)) - pad, 1, sim->ny - 2);
    const int iy1 = asim_clampi((int)ceilf(fmaxf(y0, y1)) + pad, 1, sim->ny - 2);

    for (int j = iy0; j <= iy1; j++) {
        const float cy = (float)j + 0.5f;
        for (int i = ix0; i <= ix1; i++) {
            const float cx = (float)i + 0.5f;
            const float dist = asim_sdf_segment(cx, cy, x0, y0, x1, y1, radius);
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
    asim_wake_region(sim, fminf(x0, x1) - radius - 2.0f, fminf(y0, y1) - radius - 2.0f,
                     fmaxf(x0, x1) + radius + 2.0f, fmaxf(y0, y1) + radius + 2.0f);
}

static inline float point_seg_dist(float px, float py, float x0, float y0, float x1, float y1)
{
    const float abx = x1 - x0;
    const float aby = y1 - y0;
    const float l2 = abx * abx + aby * aby;
    if (l2 < 1e-4f) return fast_hypot(px - x0, py - y0);
    const float t = asim_clampf(((px - x0) * abx + (py - y0) * aby) / l2, 0.0f, 1.0f);
    return fast_hypot(px - (x0 + abx * t), py - (y0 + aby * t));
}

void asim_apply_stir_segment(AsimSim *sim, float x0, float y0, float x1, float y1,
                             float target_vx, float target_vy, float radius, float strength)
{
    if (!sim || radius <= 0.1f) return;
    const float blend = asim_clampf(strength, 0.05f, 0.95f);

    if (sim->gpu_stir_count < ASIM_MAX_STIRS) {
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
    asim_wake_region(sim, min_x, min_y, max_x, max_y);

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

void asim_apply_stir(AsimSim *sim, float gx, float gy, float dvx, float dvy, float radius)
{
    asim_apply_stir_segment(sim, gx, gy, gx, gy, dvx * 1.5f, dvy * 1.5f, radius, 0.72f);
}

void asim_emit_blob(AsimSim *sim, float gx, float gy, float vx, float vy,
                    float radius, int count)
{
    if (!sim || count <= 0) return;
    sim->gpu_pour_pending = true;
    sim->gpu_pour_x = gx;
    sim->gpu_pour_y = gy;
    sim->gpu_pour_vx = vx;
    sim->gpu_pour_vy = vy;
    sim->gpu_pour_r = radius;
    emit_blob_particles(sim, gx, gy, vx, vy, radius, count);
}

void asim_stir_norm(AsimSim *sim, float x0, float y0, float x1, float y1,
                    float target_vx, float target_vy, float radius_cells, float strength)
{
    if (!sim) return;
    float gx0 = 0.0f, gy0 = 0.0f, gx1 = 0.0f, gy1 = 0.0f;
    asim_norm_to_grid(sim, x0, y0, &gx0, &gy0);
    asim_norm_to_grid(sim, x1, y1, &gx1, &gy1);
    asim_apply_stir_segment(sim, gx0, gy0, gx1, gy1, target_vx, target_vy, radius_cells, strength);
}

void asim_paint_wall_norm(AsimSim *sim, float nx_norm, float ny_norm,
                          float radius_cells, bool erase)
{
    if (!sim) return;
    float gx = 0.0f, gy = 0.0f;
    asim_norm_to_grid(sim, nx_norm, ny_norm, &gx, &gy);
    asim_paint_wall(sim, gx, gy, radius_cells, erase);
}

void asim_clear_pending_brushes(AsimSim *sim)
{
    if (!sim) return;
    sim->gpu_stir_count = 0;
    sim->gpu_pour_pending = false;
}

int asim_add_emitter_ex(AsimSim *sim, float gx, float gy,
                        float vx, float vy, float radius,
                        float rate_scale, float min_flow, uint8_t tag)
{
    if (!sim) return -1;
    const float res_scale = fmaxf(0.55f, fmaxf((float)sim->nx, (float)sim->ny) / 192.0f);
    for (int i = 0; i < ASIM_MAX_EMITTERS; i++) {
        if (!sim->emitters[i].active) {
            AsimFlowNode *em = &sim->emitters[i];
            em->active = true;
            em->kind = ASIM_FLOW_EMITTER;
            em->tag = tag;
            em->gx = asim_clampf(gx, 2.5f, (float)sim->nx - 2.5f);
            em->gy = asim_clampf(gy, 2.5f, (float)sim->ny - 2.5f);
            em->vx = vx;
            em->vy = vy;
            em->radius = (radius > 0.1f) ? radius : (1.8f * res_scale);
            em->rate_scale = (rate_scale > 0.0f) ? rate_scale : 1.0f;
            em->min_flow = asim_clampf(min_flow, 0.0f, 1.0f);
            em->accum = 0.0f;
            return i;
        }
    }
    return -1;
}

int asim_add_emitter(AsimSim *sim, float gx, float gy)
{
    if (!sim) return -1;
    const float res_scale = fmaxf(0.55f, fmaxf((float)sim->nx, (float)sim->ny) / 192.0f);
    return asim_add_emitter_ex(sim, gx, gy,
                               0.0f, 22.0f * res_scale,
                               1.8f * res_scale, 1.0f, 0.45f, 0);
}

int asim_add_drain(AsimSim *sim, float gx, float gy)
{
    if (!sim) return -1;
    const float res_scale = fmaxf(0.55f, fmaxf((float)sim->nx, (float)sim->ny) / 192.0f);
    for (int i = 0; i < ASIM_MAX_DRAINS; i++) {
        if (!sim->drains[i].active) {
            AsimFlowNode *dr = &sim->drains[i];
            dr->active = true;
            dr->kind = ASIM_FLOW_DRAIN;
            dr->tag = 0;
            dr->gx = asim_clampf(gx, 3.0f, (float)sim->nx - 3.0f);
            dr->gy = asim_clampf(gy, 3.0f, (float)sim->ny - 3.0f);
            dr->vx = 0.0f;
            dr->vy = 0.0f;
            dr->radius = 2.4f * res_scale;
            dr->rate_scale = 1.0f;
            dr->min_flow = 0.0f;
            dr->accum = 0.0f;
            return i;
        }
    }
    return -1;
}

bool asim_remove_flow_node_near(AsimSim *sim, float gx, float gy, float radius, int tag_filter)
{
    if (!sim || radius <= 0.0f) return false;
    const float r2 = radius * radius;
    float best_d2 = r2;
    int best_kind = -1;
    int best_idx = -1;

    for (int i = 0; i < ASIM_MAX_EMITTERS; i++) {
        if (!sim->emitters[i].active) continue;
        if (tag_filter >= 0 && (int)sim->emitters[i].tag != tag_filter) continue;
        const float dx = sim->emitters[i].gx - gx;
        const float dy = sim->emitters[i].gy - gy;
        const float d2 = dx * dx + dy * dy;
        if (d2 <= best_d2) {
            best_d2 = d2;
            best_kind = 0;
            best_idx = i;
        }
    }
    for (int i = 0; i < ASIM_MAX_DRAINS; i++) {
        if (!sim->drains[i].active) continue;
        if (tag_filter >= 0 && (int)sim->drains[i].tag != tag_filter) continue;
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

void asim_clear_flow_nodes(AsimSim *sim, int tag_filter)
{
    if (!sim) return;
    if (tag_filter < 0) {
        memset(sim->emitters, 0, sizeof(sim->emitters));
        memset(sim->drains, 0, sizeof(sim->drains));
        return;
    }
    for (int i = 0; i < ASIM_MAX_EMITTERS; i++) {
        if (sim->emitters[i].active && (int)sim->emitters[i].tag == tag_filter) {
            sim->emitters[i].active = false;
        }
    }
    for (int i = 0; i < ASIM_MAX_DRAINS; i++) {
        if (sim->drains[i].active && (int)sim->drains[i].tag == tag_filter) {
            sim->drains[i].active = false;
        }
    }
}

int asim_emitter_count(const AsimSim *sim, int tag_filter)
{
    if (!sim) return 0;
    int c = 0;
    for (int i = 0; i < ASIM_MAX_EMITTERS; i++) {
        if (!sim->emitters[i].active) continue;
        if (tag_filter >= 0 && (int)sim->emitters[i].tag != tag_filter) continue;
        c++;
    }
    return c;
}

int asim_drain_count(const AsimSim *sim)
{
    if (!sim) return 0;
    int c = 0;
    for (int i = 0; i < ASIM_MAX_DRAINS; i++) {
        if (sim->drains[i].active) c++;
    }
    return c;
}

const AsimFlowNode *asim_get_emitters(const AsimSim *sim, int *out_cap)
{
    if (out_cap) *out_cap = sim ? ASIM_MAX_EMITTERS : 0;
    return sim ? sim->emitters : NULL;
}

const AsimFlowNode *asim_get_drains(const AsimSim *sim, int *out_cap)
{
    if (out_cap) *out_cap = sim ? ASIM_MAX_DRAINS : 0;
    return sim ? sim->drains : NULL;
}

AsimDynamicSolids asim_begin_dynamic_solids(AsimSim *sim, bool clear_sdf)
{
    AsimDynamicSolids ds;
    memset(&ds, 0, sizeof(ds));
    if (!sim) return ds;
    if (clear_sdf) {
        const int n = sim->nx * sim->ny;
        for (int i = 0; i < n; i++) {
            sim->rigid_sdf[i] = 1000.0f;
            sim->rigid_vx[i] = 0.0f;
            sim->rigid_vy[i] = 0.0f;
        }
    }
    ds.nx = sim->nx;
    ds.ny = sim->ny;
    ds.sdf = sim->rigid_sdf;
    ds.vx = sim->rigid_vx;
    ds.vy = sim->rigid_vy;
    ds.impact_foam = sim->impact_foam;
    return ds;
}

void asim_stamp_solid_circle(AsimDynamicSolids *ds, float cx, float cy, float radius,
                             float vx, float vy)
{
    if (!ds || !ds->sdf || radius <= 0.0f) return;
    const int pad = (int)ceilf(radius) + 2;
    const int x0 = asim_clampi((int)floorf(cx) - pad, 0, ds->nx - 1);
    const int x1 = asim_clampi((int)ceilf(cx) + pad, 0, ds->nx - 1);
    const int y0 = asim_clampi((int)floorf(cy) - pad, 0, ds->ny - 1);
    const int y1 = asim_clampi((int)ceilf(cy) + pad, 0, ds->ny - 1);
    for (int j = y0; j <= y1; j++) {
        const float py = (float)j + 0.5f;
        const int row = j * ds->nx;
        for (int i = x0; i <= x1; i++) {
            const float px = (float)i + 0.5f;
            const float d = asim_sdf_circle(px, py, cx, cy, radius);
            const int idx = row + i;
            if (d < ds->sdf[idx]) {
                ds->sdf[idx] = d;
                if (ds->vx) ds->vx[idx] = vx;
                if (ds->vy) ds->vy[idx] = vy;
            }
        }
    }
}

void asim_stamp_solid_box(AsimDynamicSolids *ds, float cx, float cy,
                          float half_w, float half_h, float vx, float vy)
{
    if (!ds || !ds->sdf || half_w <= 0.0f || half_h <= 0.0f) return;
    const int x0 = asim_clampi((int)floorf(cx - half_w) - 2, 0, ds->nx - 1);
    const int x1 = asim_clampi((int)ceilf(cx + half_w) + 2, 0, ds->nx - 1);
    const int y0 = asim_clampi((int)floorf(cy - half_h) - 2, 0, ds->ny - 1);
    const int y1 = asim_clampi((int)ceilf(cy + half_h) + 2, 0, ds->ny - 1);
    for (int j = y0; j <= y1; j++) {
        const float py = (float)j + 0.5f;
        const int row = j * ds->nx;
        for (int i = x0; i <= x1; i++) {
            const float px = (float)i + 0.5f;
            const float d = asim_sdf_box(px, py, cx, cy, half_w, half_h);
            const int idx = row + i;
            if (d < ds->sdf[idx]) {
                ds->sdf[idx] = d;
                if (ds->vx) ds->vx[idx] = vx;
                if (ds->vy) ds->vy[idx] = vy;
            }
        }
    }
}

void asim_end_dynamic_solids(AsimSim *sim, bool mark_dirty)
{
    if (!sim) return;
    if (mark_dirty) {
        sim->solid_dirty = true;
    }
}

void asim_mark_solids_dirty(AsimSim *sim)
{
    if (!sim) return;
    sim->solid_dirty = true;
}

bool asim_sync_solids(AsimSim *sim)
{
    if (!sim || !sim->solid_dirty) return false;
    rebuild_solid_geometry(sim);
    return true;
}

void asim_rasterize_to_grid(AsimSim *sim)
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

        const float qu_y = py - 0.5f;
        const int bx_u = asim_clampi((int)px, 0, nx - 1);
        const int by_u = asim_clampi((int)qu_y, 0, ny - 2);
        const float fx_u = asim_clampf(px - (float)bx_u, 0.0f, 1.0f);
        const float fy_u = asim_clampf(qu_y - (float)by_u, 0.0f, 1.0f);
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

        const float qv_x = px - 0.5f;
        const int bx_v = asim_clampi((int)qv_x, 0, nx - 2);
        const int by_v = asim_clampi((int)py, 0, ny - 1);
        const float fx_v = asim_clampf(qv_x - (float)bx_v, 0.0f, 1.0f);
        const float fy_v = asim_clampf(py - (float)by_v, 0.0f, 1.0f);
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

/* ============================================================================
 * Main Hybrid MAC-FLIP/PIC Step
 * ============================================================================ */

static void solve_pressure_fluid(AsimSim *sim, float dt)
{
    const int nx = sim->nx;
    const int ny = sim->ny;
    const int n = nx * ny;
    (void)n;
    const int nxp = nx + 1;
    AsimMgLevel *lvl0 = asim_mg_finest(&sim->mg);
    if (!lvl0) return;

    const int n_threads = asim_resolve_threads(sim->max_threads, 4);
    (void)n_threads;
    float *restrict b0 = sim->pcg_b0;
    const float inv_dt = 1.0f / dt;
    int fluid_count = 0;

    #pragma omp parallel for schedule(static) reduction(+:fluid_count) num_threads(n_threads) if (n >= 65536)
    for (int j = 0; j < ny; j++) {
        const int row = j * nx;
        for (int i = 0; i < nx; i++) {
            const int idx = row + i;
            lvl0->a_diag[idx] = 0.0f;
            lvl0->inv_diag[idx] = 0.0f;
            lvl0->a_px[idx] = 0.0f;
            lvl0->a_py[idx] = 0.0f;
            b0[idx] = 0.0f;
            lvl0->active[idx] = 0;
            sim->wall_adj[idx] = 0;

            if (sim->cell_type[idx] != ASIM_CELL_FLUID) {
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

            const float div =
                tu_r * sim->u[j * nxp + (i + 1)] - tu_l * sim->u[j * nxp + i] +
                tv_b * sim->v[(j + 1) * nx + i] - tv_t * sim->v[j * nx + i];

            const float open_frac = asim_clampf(0.25f * (tu_l + tu_r + tv_t + tv_b), 0.0f, 1.0f);
            float vol_term = 0.0f;
            const float d_cur = sim->density[idx];
            if (d_cur > 1.06f) {
                vol_term = 1.4f * open_frac * asim_clampf(d_cur - 1.06f, 0.0f, 0.75f);
            }

            float diag = 0.0f;
            const float phi_c = sim->liquid_phi[idx];
            bool touches_air = false;

            if (i + 1 < nx && tu_r > 1e-4f) {
                const uint8_t rt = sim->cell_type[idx + 1];
                if (rt == ASIM_CELL_FLUID) {
                    lvl0->a_px[idx] = -tu_r;
                    diag += tu_r;
                } else if (rt == ASIM_CELL_AIR) {
                    touches_air = true;
                    const float phi_n = sim->liquid_phi[idx + 1];
                    const float theta_air = asim_clampf(-phi_c / fmaxf(phi_n - phi_c, 1e-3f), 0.15f, 1.0f);
                    diag += tu_r / theta_air;
                }
            }
            if (i > 0 && tu_l > 1e-4f) {
                const uint8_t lt = sim->cell_type[idx - 1];
                if (lt == ASIM_CELL_FLUID) {
                    diag += tu_l;
                } else if (lt == ASIM_CELL_AIR) {
                    touches_air = true;
                    const float phi_n = sim->liquid_phi[idx - 1];
                    const float theta_air = asim_clampf(-phi_c / fmaxf(phi_n - phi_c, 1e-3f), 0.15f, 1.0f);
                    diag += tu_l / theta_air;
                }
            }
            if (j + 1 < ny && tv_b > 1e-4f) {
                const uint8_t bt = sim->cell_type[idx + nx];
                if (bt == ASIM_CELL_FLUID) {
                    lvl0->a_py[idx] = -tv_b;
                    diag += tv_b;
                } else if (bt == ASIM_CELL_AIR) {
                    touches_air = true;
                    const float phi_n = sim->liquid_phi[idx + nx];
                    const float theta_air = asim_clampf(-phi_c / fmaxf(phi_n - phi_c, 1e-3f), 0.15f, 1.0f);
                    diag += tv_b / theta_air;
                }
            }
            if (j > 0 && tv_t > 1e-4f) {
                const uint8_t tt = sim->cell_type[idx - nx];
                if (tt == ASIM_CELL_FLUID) {
                    diag += tv_t;
                } else if (tt == ASIM_CELL_AIR) {
                    touches_air = true;
                    const float phi_n = sim->liquid_phi[idx - nx];
                    const float theta_air = asim_clampf(-phi_c / fmaxf(phi_n - phi_c, 1e-3f), 0.15f, 1.0f);
                    diag += tv_t / theta_air;
                }
            }

            if (!touches_air && d_cur < 0.92f) {
                vol_term = 0.85f * open_frac * asim_clampf(d_cur - 0.96f, -0.45f, 0.0f);
            }
            b0[idx] = (-div + vol_term) * inv_dt;

            if (diag > 0.12f) {
                lvl0->a_diag[idx] = diag;
                lvl0->inv_diag[idx] = 1.0f / diag;
                lvl0->active[idx] = 1;
                fluid_count++;
            } else {
                lvl0->a_px[idx] = 0.0f;
                lvl0->a_py[idx] = 0.0f;
                b0[idx] = 0.0f;
                sim->pressure[idx] = 0.0f;
            }
        }
    }

    if (fluid_count == 0) {
        sim->last_mg_iters = 0;
        return;
    }

    asim_mg_build_hierarchy(&sim->mg);

    if (sim->mg_warmup_frames > 0) {
        asim_mg_vcycle(&sim->mg, b0, sim->pressure, NULL);
        asim_mg_vcycle(&sim->mg, b0, sim->pressure, sim->wall_adj);
        sim->mg_warmup_frames--;
        sim->last_mg_iters = 2;
    } else {
        asim_mg_vcycle(&sim->mg, b0, sim->pressure, sim->wall_adj);
        sim->last_mg_iters = 1;
    }
}

static void extrapolate_velocities(AsimSim *sim)
{
    const int nx = sim->nx;
    const int ny = sim->ny;
    const int nxp = nx + 1;
    float *restrict u = sim->u;
    float *restrict v = sim->v;
    uint8_t *restrict u_valid = sim->u_valid;
    uint8_t *restrict v_valid = sim->v_valid;

    const int g_threads = asim_resolve_threads(sim->max_threads, 4);
    (void)g_threads;
    #pragma omp parallel num_threads(g_threads) if (nx * ny >= 65536)
    {
        #pragma omp for schedule(static) nowait
        for (int j = 1; j < ny - 1; j++) {
            const int row = j * nxp;
            for (int i = 1; i < nx; i++) {
                const int idx = row + i;
                if (u_valid[idx] || sim->u_theta[idx] <= 1e-4f) continue;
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
                if (v_valid[idx] || sim->v_theta[idx] <= 1e-4f) continue;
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

static inline void resolve_particle_solid_sdf(const AsimSim *sim,
                                              const float *restrict solid_sdf,
                                              float *x, float *y, float *vx, float *vy)
{
    const int nx = sim->nx;
    const int ny = sim->ny;

    const float max_x = (float)nx - 1.55f;
    const float max_y = (float)ny - 1.55f;
    if (*x <= 1.55f) {
        *x = 1.55f;
        if (*vx < 0.0f) *vx = 0.0f;
    } else if (*x >= max_x) {
        *x = max_x;
        if (*vx > 0.0f) *vx = 0.0f;
    }
    if (*y <= 1.55f) {
        *y = 1.55f;
        if (*vy < 0.0f) *vy = 0.0f;
    } else if (*y >= max_y) {
        *y = max_y;
        if (*vy > 0.0f) *vy = 0.0f;
    }

    const int ci0 = (int)(*x);
    const int cj0 = (int)(*y);
    if (solid_sdf[cj0 * nx + ci0] > 1.6f) {
        return;
    }

    const float sx = *x - 0.5f;
    const float sy = *y - 0.5f;
    const int i0 = asim_clampi((int)sx, 0, nx - 2);
    const int j0 = asim_clampi((int)sy, 0, ny - 2);
    const float fx = asim_clampf(sx - (float)i0, 0.0f, 1.0f);
    const float fy = asim_clampf(sy - (float)j0, 0.0f, 1.0f);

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
            *x = asim_clampf(*x + gx * push, 1.55f, (float)nx - 1.55f);
            *y = asim_clampf(*y + gy * push, 1.55f, (float)ny - 1.55f);

            const int ci = asim_clampi((int)(*x), 0, nx - 1);
            const int cj = asim_clampi((int)(*y), 0, ny - 1);
            const int cidx = cj * nx + ci;
            float svx = 0.0f, svy = 0.0f;
            const bool hit_rigid = (sim->rigid_sdf[cidx] < 0.55f);
            if (hit_rigid) {
                const float vcap = (float)nx * 0.65f;
                svx = asim_clampf(sim->rigid_vx[cidx], -vcap, vcap);
                svy = asim_clampf(sim->rigid_vy[cidx], -vcap, vcap);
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
    const float qy_u = py - 0.5f;
    const int by_u = asim_clampi((int)qy_u, 0, ny - 2);
    const float fy_u = asim_clampf(qy_u - (float)by_u, 0.0f, 1.0f);
    const float wy0_u = 1.0f - fy_u;
    {
        const float qx = px;
        const int bx = asim_clampi((int)qx, 0, nx - 1);
        const float fx = asim_clampf(qx - (float)bx, 0.0f, 1.0f);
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
    const int bx_v = asim_clampi((int)qx_v, 0, nx - 2);
    const float fx_v = asim_clampf(qx_v - (float)bx_v, 0.0f, 1.0f);
    const float wx0_v = 1.0f - fx_v;
    {
        const float qy = py;
        const int by = asim_clampi((int)qy, 0, ny - 1);
        const float fy = asim_clampf(qy - (float)by, 0.0f, 1.0f);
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
    const int by_u = asim_clampi((int)qy_u, 0, ny - 2);
    const float fy_u = asim_clampf(qy_u - (float)by_u, 0.0f, 1.0f);
    const float wy0_u = 1.0f - fy_u;
    {
        const float qx = px;
        const int bx = asim_clampi((int)qx, 0, nx - 1);
        const float fx = asim_clampf(qx - (float)bx, 0.0f, 1.0f);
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
    const int bx_v = asim_clampi((int)qx_v, 0, nx - 2);
    const float fx_v = asim_clampf(qx_v - (float)bx_v, 0.0f, 1.0f);
    const float wx0_v = 1.0f - fx_v;
    {
        const float qy = py;
        const int by = asim_clampi((int)qy, 0, ny - 1);
        const float fy = asim_clampf(qy - (float)by, 0.0f, 1.0f);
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

void asim_step(AsimSim *sim, const AsimStepParams *params, float dt)
{
    if (!sim || dt <= 0.0f) return;
    if (dt > 1.0f / 60.0f) dt = 1.0f / 60.0f;

    const AsimStepParams p = params ? *params : asim_step_params_default(sim->ny);
    const AsimGravityField gfield = p.gravity;

    const double t0 = asim_now_ms();

    const int nx = sim->nx;
    const int ny = sim->ny;
    const int nxp = nx + 1;
    const int n_cells = nx * ny;
    const int n_u = nxp * ny;
    const int n_v = nx * (ny + 1);

    /* Wake all tiles & warm up pressure solver if gravity vector/mode changed */
    if (!sim->has_last_grav ||
        gfield.is_point != sim->last_grav_is_point ||
        fabsf(gfield.gx - sim->last_grav_gx) > 0.5f ||
        fabsf(gfield.gy - sim->last_grav_gy) > 0.5f ||
        fabsf(gfield.mag - sim->last_grav_mag) > 0.5f) {
        sim->has_last_grav = true;
        sim->last_grav_is_point = gfield.is_point;
        sim->last_grav_gx = gfield.gx;
        sim->last_grav_gy = gfield.gy;
        sim->last_grav_mag = gfield.mag;
        wake_all_tiles(sim, 16, 3);
    }

    /* 0. Decay impact foam & sync solid geometry if modified externally */
    const float foam_decay = expf(-dt * 7.5f);
    float *restrict foam_arr = sim->impact_foam;
    for (int i = 0; i < n_cells; i++) {
        const float fv = foam_arr[i] * foam_decay;
        foam_arr[i] = (fv >= 0.01f) ? fv : 0.0f;
    }

    if (sim->solid_dirty) {
        rebuild_solid_geometry(sim);
    }

    /* 1. Active emitters & drains */
    const float res_scale = fmaxf(0.55f, fmaxf((float)nx, (float)ny) / 192.0f);
    const float global_flow = asim_clampf(p.emitter_flow, 0.0f, 1.0f);
    for (int e = 0; e < ASIM_MAX_EMITTERS; e++) {
        AsimFlowNode *em = &sim->emitters[e];
        if (!em->active) continue;
        const float eff_flow = fmaxf(em->min_flow, global_flow);
        if (eff_flow <= 0.0f) continue;
        const float node_rate = 75.0f * res_scale * res_scale * eff_flow * em->rate_scale;
        em->accum += node_rate * dt;
        const int n_spawn = (int)em->accum;
        em->accum -= (float)n_spawn;
        if (n_spawn > 0) {
            const float spawn_y = (em->tag == 0) ? (em->gy + 1.2f * res_scale) : em->gy;
            emit_blob_particles(sim, em->gx, spawn_y, em->vx, em->vy, em->radius, n_spawn);
        }
    }

    {
        const float pull_r = 7.5f * res_scale;
        const float pull_r2 = pull_r * pull_r;
        const float core_r2 = (2.1f * res_scale) * (2.1f * res_scale);
        bool has_drain = false;
        for (int d = 0; d < ASIM_MAX_DRAINS; d++) {
            if (sim->drains[d].active) {
                has_drain = true;
                asim_wake_region(sim, sim->drains[d].gx - pull_r, sim->drains[d].gy - pull_r,
                                 sim->drains[d].gx + pull_r, sim->drains[d].gy + pull_r);
            }
        }
        if (has_drain) {
            int pi = 0;
            while (pi < sim->num_particles) {
                bool removed = false;
                for (int d = 0; d < ASIM_MAX_DRAINS; d++) {
                    const AsimFlowNode *dr = &sim->drains[d];
                    if (!dr->active) continue;
                    const float dx = dr->gx - sim->px[pi];
                    const float dy = dr->gy - sim->py[pi];
                    const float dist2 = dx * dx + dy * dy;
                    if (dist2 <= core_r2) {
                        const int last = sim->num_particles - 1;
                        asim_wake_region(sim, sim->px[last], sim->py[last],
                                         sim->px[last], sim->py[last]);
                        sim->px[pi] = sim->px[last];
                        sim->py[pi] = sim->py[last];
                        sim->vx[pi] = sim->vx[last];
                        sim->vy[pi] = sim->vy[last];
                        sim->num_particles--;
                        if (sim->recycle_cursor >= sim->num_particles && sim->num_particles > 0) {
                            sim->recycle_cursor = 0;
                        }
                        removed = true;
                        break;
                    } else if (dist2 < pull_r2 && dist2 > 1e-4f) {
                        const float dist = sqrtf(dist2);
                        const float pull = (1.0f - dist / pull_r) * 140.0f * res_scale * dt;
                        sim->vx[pi] += (dx / dist) * pull;
                        sim->vy[pi] += (dy / dist) * pull;
                    }
                }
                if (!removed) pi++;
            }
        }
    }

    const int n_p = sim->num_particles;
    const int tile_nx = sim->tile_nx;
    const int tile_ny = sim->tile_ny;
    const int n_tiles = tile_nx * tile_ny;
    const uint8_t *restrict tile_sleep = sim->tile_sleep;
    bool any_sleeping = false;
    if (sim->sleep_cooldown <= 0 && p.allow_sleep) {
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

    /* 3. 2x2 Bilinear FLIP/PIC P2G Transfer */
    const int p_threads = asim_resolve_threads(sim->max_threads, 6);
    const int g_threads = asim_resolve_threads(sim->max_threads, 4);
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
            int counts[ASIM_P2G_STRIPS];
            memset(counts, 0, sizeof(counts));
            const float inv_strip_h = (float)ASIM_P2G_STRIPS / (float)ny;

            for (int pi = 0; pi < n_p; pi++) {
                if (any_sleeping) {
                    const int ti = asim_clampi((int)px_arr[pi] >> 3, 0, tile_nx - 1);
                    const int tj = asim_clampi((int)py_arr[pi] >> 3, 0, tile_ny - 1);
                    if (tile_sleep[tj * tile_nx + ti]) continue;
                }
                int s = (int)(py_arr[pi] * inv_strip_h);
                if (s < 0) s = 0;
                if (s >= ASIM_P2G_STRIPS) s = ASIM_P2G_STRIPS - 1;
                counts[s]++;
            }

            int acc = 0;
            for (int s = 0; s < ASIM_P2G_STRIPS; s++) {
                sim->strip_offset[s] = acc;
                sim->strip_cursor[s] = acc;
                acc += counts[s];
            }
            sim->strip_offset[ASIM_P2G_STRIPS] = acc;

            for (int pi = 0; pi < n_p; pi++) {
                if (any_sleeping) {
                    const int ti = asim_clampi((int)px_arr[pi] >> 3, 0, tile_nx - 1);
                    const int tj = asim_clampi((int)py_arr[pi] >> 3, 0, tile_ny - 1);
                    if (tile_sleep[tj * tile_nx + ti]) continue;
                }
                int s = (int)(py_arr[pi] * inv_strip_h);
                if (s < 0) s = 0;
                if (s >= ASIM_P2G_STRIPS) s = ASIM_P2G_STRIPS - 1;
                sim->strip_indices[sim->strip_cursor[s]++] = pi;
            }

            #pragma omp parallel num_threads(p_threads)
            {
                for (int parity = 0; parity < 2; parity++) {
                    #pragma omp for schedule(dynamic, 1)
                    for (int k = 0; k < ASIM_P2G_STRIPS / 2; k++) {
                        const int s = k * 2 + parity;
                        const int beg = sim->strip_offset[s];
                        const int end = sim->strip_offset[s + 1];
                        for (int idx = beg; idx < end; idx++) {
                            const int pi = sim->strip_indices[idx];
                            if (any_sleeping) {
                                p2g_scatter_particle_sleep_safe(px_arr[pi], py_arr[pi], vx_arr[pi], vy_arr[pi],
                                                                nx, ny, nxp, tile_nx, tile_sleep,
                                                                u_arr, u_w_arr, v_arr, v_w_arr, dens_arr);
                            } else {
                                p2g_scatter_particle(px_arr[pi], py_arr[pi], vx_arr[pi], vy_arr[pi],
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
                for (int pi = 0; pi < n_p; pi++) {
                    const float px = px_arr[pi];
                    const float py = py_arr[pi];
                    const int ti = asim_clampi((int)px >> 3, 0, tile_nx - 1);
                    const int tj = asim_clampi((int)py >> 3, 0, tile_ny - 1);
                    if (tile_sleep[tj * tile_nx + ti]) continue;
                    p2g_scatter_particle_sleep_safe(px, py, vx_arr[pi], vy_arr[pi],
                                                    nx, ny, nxp, tile_nx, tile_sleep,
                                                    u_arr, u_w_arr, v_arr, v_w_arr, dens_arr);
                }
            } else {
                for (int pi = 0; pi < n_p; pi++) {
                    p2g_scatter_particle(px_arr[pi], py_arr[pi], vx_arr[pi], vy_arr[pi],
                                         nx, ny, nxp,
                                         u_arr, u_w_arr, v_arr, v_w_arr, dens_arr);
                }
            }
        }
    }

    /* 4. Normalize face velocities, snapshot u_prev/v_prev, apply gravity & classify cells */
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
                sim->cell_type[i] = ASIM_CELL_SOLID;
                sim->liquid_phi[i] = 1.0f;
            } else if (sim->density[i] > 0.28f) {
                sim->cell_type[i] = ASIM_CELL_FLUID;
                sim->liquid_phi[i] = asim_clampf(0.55f - sim->density[i], -1.0f, -0.05f);
            } else {
                sim->cell_type[i] = ASIM_CELL_AIR;
                sim->liquid_phi[i] = asim_clampf(0.55f - sim->density[i], 0.05f, 0.75f);
            }
        }
    }

    /* 5. Solve Pressure Poisson Equation via Matrix-Free Geometric Multigrid + Wall LCP */
    solve_pressure_fluid(sim, dt);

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
                if (lt == ASIM_CELL_FLUID && rt == ASIM_CELL_FLUID) {
                    sim->u[uidx] -= dt * (sim->pressure[ridx] - sim->pressure[lidx]);
                    sim->u_valid[uidx] = 1;
                } else if (lt == ASIM_CELL_FLUID && rt == ASIM_CELL_AIR) {
                    const float th = asim_clampf(-sim->liquid_phi[lidx] / fmaxf(sim->liquid_phi[ridx] - sim->liquid_phi[lidx], 1e-3f), 0.15f, 1.0f);
                    sim->u[uidx] += dt * (sim->pressure[lidx] / th);
                    sim->u_valid[uidx] = 1;
                } else if (lt == ASIM_CELL_AIR && rt == ASIM_CELL_FLUID) {
                    const float th = asim_clampf(-sim->liquid_phi[ridx] / fmaxf(sim->liquid_phi[lidx] - sim->liquid_phi[ridx], 1e-3f), 0.15f, 1.0f);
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
                if (tt == ASIM_CELL_FLUID && bt == ASIM_CELL_FLUID) {
                    sim->v[vidx] -= dt * (sim->pressure[bidx] - sim->pressure[tidx]);
                    sim->v_valid[vidx] = 1;
                } else if (tt == ASIM_CELL_FLUID && bt == ASIM_CELL_AIR) {
                    const float th = asim_clampf(-sim->liquid_phi[tidx] / fmaxf(sim->liquid_phi[bidx] - sim->liquid_phi[tidx], 1e-3f), 0.15f, 1.0f);
                    sim->v[vidx] += dt * (sim->pressure[tidx] / th);
                    sim->v_valid[vidx] = 1;
                } else if (tt == ASIM_CELL_AIR && bt == ASIM_CELL_FLUID) {
                    const float th = asim_clampf(-sim->liquid_phi[bidx] / fmaxf(sim->liquid_phi[tidx] - sim->liquid_phi[bidx], 1e-3f), 0.15f, 1.0f);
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

    const bool need_vorticity = p.compute_vorticity;
    const float splash_thresh = (float)ny * 0.34f;
    const float splash_thresh2 = splash_thresh * splash_thresh;
    #pragma omp parallel for schedule(static) num_threads(g_threads) if (n_cells >= 65536)
    for (int j = 1; j < ny - 1; j++) {
        const int tj_row = (j >> 3) * tile_nx;
        const int row = j * nx;
        for (int i = 1; i < nx - 1; i++) {
            const int idx = row + i;
            if (sim->cell_type[idx] != ASIM_CELL_FLUID) {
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

            const bool near_air = (sim->cell_type[idx - nx] == ASIM_CELL_AIR ||
                                   sim->cell_type[idx + nx] == ASIM_CELL_AIR ||
                                   sim->cell_type[idx - 1] == ASIM_CELL_AIR ||
                                   sim->cell_type[idx + 1] == ASIM_CELL_AIR);
            if (near_air || sim->solid_sdf[idx] < 1.6f) {
                const float cu = 0.5f * (sim->u[j * nxp + i] + sim->u[j * nxp + i + 1]);
                const float cv = 0.5f * (sim->v[row + i] + sim->v[row + nx + i]);
                const float cspd2 = cu * cu + cv * cv;
                if (cspd2 > splash_thresh2) {
                    const float cspd = sqrtf(cspd2);
                    const float f = asim_clampf((cspd - splash_thresh) / (splash_thresh * 1.15f), 0.0f, 1.0f);
                    if (f > sim->impact_foam[idx]) sim->impact_foam[idx] = f;
                }
            }
        }
    }

    /* 8. Fused 2x2 Bilinear FLIP/PIC G2P + Advection + Density Relaxation + SDF Push */
    const float visc_pct = asim_clampf(p.viscosity, 0.0f, 1.0f) * 100.0f;
    const float pic_blend = asim_clampf(0.06f + visc_pct * 0.004f, 0.06f, 0.35f);
    const float flip_blend = 1.0f - pic_blend;
    const float visc_damp = fmaxf(0.5f, 1.0f - (visc_pct * 0.03f) * dt);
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
    for (int pi = 0; pi < n_p; pi++) {
        float px = px_arr[pi];
        float py = py_arr[pi];

        if (any_sleeping) {
            const int ti = asim_clampi((int)px >> 3, 0, tile_nx - 1);
            const int tj = asim_clampi((int)py >> 3, 0, tile_ny - 1);
            if (tile_sleep[tj * tile_nx + ti]) continue;
        }

        float u_pic, u_del;
        {
            const float qx = px;
            const float qy = py - 0.5f;
            const int bx = asim_clampi((int)qx, 0, nx - 1);
            const int by = asim_clampi((int)qy, 0, ny - 2);
            const float fx = asim_clampf(qx - (float)bx, 0.0f, 1.0f);
            const float fy = asim_clampf(qy - (float)by, 0.0f, 1.0f);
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

        float v_pic, v_del;
        {
            const float qx = px - 0.5f;
            const float qy = py;
            const int bx = asim_clampi((int)qx, 0, nx - 2);
            const int by = asim_clampi((int)qy, 0, ny - 1);
            const float fx = asim_clampf(qx - (float)bx, 0.0f, 1.0f);
            const float fy = asim_clampf(qy - (float)by, 0.0f, 1.0f);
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

        float new_vx = pic_blend * u_pic + flip_blend * (vx_arr[pi] + u_del);
        float new_vy = pic_blend * v_pic + flip_blend * (vy_arr[pi] + v_del);
        new_vx = asim_clampf(new_vx * visc_damp, -max_speed, max_speed);
        new_vy = asim_clampf(new_vy * visc_damp, -max_speed, max_speed);

        px += new_vx * dt;
        py += new_vy * dt;

        const int ci = asim_clampi((int)px, 1, nx - 2);
        const int cj = asim_clampi((int)py, 1, ny - 2);
        const int cidx = cj * nx + ci;
        const float dc = dens_grid[cidx];
        if (dc > 1.05f) {
            const float dr = (solid_grid[cidx + 1]  <= 0.0f) ? dc : dens_grid[cidx + 1];
            const float dl = (solid_grid[cidx - 1]  <= 0.0f) ? dc : dens_grid[cidx - 1];
            const float dd = (solid_grid[cidx + nx] <= 0.0f) ? dc : dens_grid[cidx + nx];
            const float du = (solid_grid[cidx - nx] <= 0.0f) ? dc : dens_grid[cidx - nx];
            px -= asim_clampf((dr - dl) * 0.045f, -0.18f, 0.18f);
            py -= asim_clampf((dd - du) * 0.045f, -0.18f, 0.18f);
        }

        resolve_particle_solid_sdf(sim, solid_grid, &px, &py, &new_vx, &new_vy);

        px_arr[pi] = px;
        py_arr[pi] = py;
        vx_arr[pi] = new_vx;
        vy_arr[pi] = new_vy;
    }

    /* 9. Update 8x8 calm-water sleep tiles (only under non-zero axis-aligned gravity) */
    int grav_off = 0;
    if (p.allow_sleep && !gfield.is_point) {
        if (fabsf(gfield.gx) < 1e-3f && gfield.gy > 0.1f) grav_off = nx;
        else if (fabsf(gfield.gx) < 1e-3f && gfield.gy < -0.1f) grav_off = -nx;
        else if (fabsf(gfield.gy) < 1e-3f && gfield.gx < -0.1f) grav_off = -1;
        else if (fabsf(gfield.gy) < 1e-3f && gfield.gx > 0.1f) grav_off = 1;
    }

    if (sim->sleep_cooldown > 0 || grav_off == 0) {
        if (sim->sleep_cooldown > 0) sim->sleep_cooldown--;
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
                        const uint8_t ct = sim->cell_type[cidx];
                        if (ct == ASIM_CELL_AIR) {
                            if (dens_grid[cidx] > 0.005f) { awake = 1; break; }
                            continue;
                        }
                        if (ct != ASIM_CELL_FLUID) continue;
                        if (j > 0 && j < ny - 1 && i > 0 && i < nx - 1 &&
                            sim->cell_type[cidx + grav_off] == ASIM_CELL_AIR) {
                            awake = 1;
                            break;
                        }
                        const float cu = 0.5f * (u_grid[urow + i] + u_grid[urow + i + 1]);
                        const float cv = 0.5f * (v_grid[crow + i] + v_grid[crow + nx + i]);
                        if (cu * cu + cv * cv > wake_spd2) { awake = 1; break; }
                    }
                }
                awake_raw[trow + ti] = awake;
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

    sim->last_step_ms = asim_now_ms() - t0;
}
