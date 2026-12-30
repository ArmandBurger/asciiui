#ifndef ASCIIUI_SIM_INTERNAL_H
#define ASCIIUI_SIM_INTERNAL_H

#include "asciiui_sim/sim.h"

#ifdef _OPENMP
#include <omp.h>
#endif

#define ASIM_P2G_STRIPS 16

/* Pick a bounded OpenMP worker count that leaves physical cores free for the
 * OS scheduler, compositor, and GPU driver (prevents barrier convoys). */
static inline int asim_resolve_threads(int configured_max, int cap)
{
#ifdef _OPENMP
    if (configured_max == 1) return 1;
    const int avail = omp_get_max_threads();
    int safe;
    if (configured_max > 1) {
        safe = configured_max;
        if (safe > avail) safe = avail;
    } else {
        safe = (avail >= 8) ? (avail / 2 - 2) : (avail > 2 ? avail - 1 : 1);
        if (safe < 2 && avail >= 2) safe = 2;
    }
    if (safe > cap) safe = cap;
    if (safe < 1) safe = 1;
    return safe;
#else
    (void)configured_max;
    (void)cap;
    return 1;
#endif
}

struct AsimSim {
    int nx;
    int ny;
    int max_particles;
    int num_particles;
    int recycle_cursor;
    int max_threads;

    /* Compact SoA FLIP/PIC particles (16 bytes/particle) */
    float *px;
    float *py;
    float *vx;
    float *vy;

    /* O(N) horizontal strip buckets for lock-free Red-Black parallel P2G */
    int *strip_indices;
    int strip_offset[ASIM_P2G_STRIPS + 1];
    int strip_cursor[ASIM_P2G_STRIPS];

    /* Staggered MAC face arrays */
    float *u;        /* (nx + 1) * ny */
    float *u_prev;
    float *u_w;
    float *u_theta;  /* Variational open aperture [0..1] */
    uint8_t *u_valid;

    float *v;        /* nx * (ny + 1) */
    float *v_prev;
    float *v_w;
    float *v_theta;  /* Variational open aperture [0..1] */
    uint8_t *v_valid;

    /* Cell-centered fields (nx * ny) */
    float *user_wall_sdf;
    float *rigid_sdf;
    float *rigid_vx;
    float *rigid_vy;
    float *solid_sdf;
    float *node_sdf; /* (nx + 1) * (ny + 1) */
    float *liquid_phi;
    float *density;
    float *pressure;
    float *vorticity;
    float *impact_foam;
    float *pcg_b0;
    uint8_t *cell_type;
    uint8_t *wall_adj;

    /* 8x8 calm-water sleep tiles */
    int tile_nx;
    int tile_ny;
    uint8_t *tile_sleep;
    uint8_t *tile_calm_streak;
    uint8_t *tile_awake_tmp;
    int sleep_cooldown;
    int mg_warmup_frames;
    bool has_last_grav;
    bool last_grav_is_point;
    float last_grav_gx;
    float last_grav_gy;
    float last_grav_mag;

    /* Placeable emitters & drains */
    AsimFlowNode emitters[ASIM_MAX_EMITTERS];
    AsimFlowNode drains[ASIM_MAX_DRAINS];

    /* Matrix-free Geometric Multigrid solver */
    AsimMgSolver mg;

    /* Runtime state & RNG */
    bool solid_dirty;
    bool has_user_walls;
    AsimRng rng;

    /* Pending user brush impulses for GPU solver consumption */
    int gpu_stir_count;
    float gpu_stir_seg[ASIM_MAX_STIRS * 4]; /* (x0, y0, x1, y1) */
    float gpu_stir_vel[ASIM_MAX_STIRS * 4]; /* (target_vx, target_vy, radius, strength) */

    bool gpu_pour_pending;
    float gpu_pour_x;
    float gpu_pour_y;
    float gpu_pour_vx;
    float gpu_pour_vy;
    float gpu_pour_r;

    double last_step_ms;
    int last_mg_iters;
};

/* Internal time helper */
double asim_now_ms(void);

#endif /* ASCIIUI_SIM_INTERNAL_H */
