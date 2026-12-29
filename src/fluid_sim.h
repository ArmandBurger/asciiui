#ifndef ASCIIUI_FLUID_SIM_H
#define ASCIIUI_FLUID_SIM_H

#include "theme.h"

#include <stdbool.h>
#include <stdint.h>

#define FLUID_MAX_MG_LEVELS 8
#define FLUID_P2G_STRIPS    16

typedef enum {
    FLUID_CELL_AIR = 0,
    FLUID_CELL_FLUID = 1,
    FLUID_CELL_SOLID = 2
} FluidCellType;

typedef struct {
    int nx;
    int ny;
    float *a_diag;
    float *a_px;     /* Symmetric off-diagonal to (i+1, j), <= 0 */
    float *a_py;     /* Symmetric off-diagonal to (i, j+1), <= 0 */
    float *x;
    float *b;
    float *r;
    uint8_t *active;
} MgLevel;

typedef struct {
    int nx;
    int ny;
    int max_particles;
    int num_particles;
    int recycle_cursor;

    /* SoA APIC particles */
    float *px;
    float *py;
    float *vx;
    float *vy;
    float *c00;
    float *c01;
    float *c10;
    float *c11;

    /* O(N) horizontal strip buckets for lock-free Red-Black parallel P2G */
    int *strip_indices;
    int strip_offset[FLUID_P2G_STRIPS + 1];
    int strip_cursor[FLUID_P2G_STRIPS];

    /* Staggered MAC face arrays */
    float *u;        /* (nx + 1) * ny */
    float *u_w;
    float *u_theta;  /* Variational open aperture [0..1] */
    uint8_t *u_valid;

    float *v;        /* nx * (ny + 1) */
    float *v_w;
    float *v_theta;  /* Variational open aperture [0..1] */
    uint8_t *v_valid;

    /* Cell-centered fields (nx * ny) */
    float *user_wall_sdf;
    float *logo_sdf;
    float *solid_sdf;
    float *node_sdf; /* (nx + 1) * (ny + 1) */
    float *liquid_phi;
    float *density;
    float *pressure;
    float *vorticity;
    float *pcg_r;
    float *pcg_z;
    float *pcg_p;
    float *pcg_ap;
    uint8_t *cell_type;
    uint8_t *wall_adj;

    /* Matrix-free Geometric Multigrid hierarchy */
    int mg_levels;
    MgLevel mg[FLUID_MAX_MG_LEVELS];

    /* Runtime control & diagnostics */
    bool logo_obstacle_enabled;
    bool solid_dirty;
    float gravity_tilt_x;  /* [-1..1] */
    float gravity_tilt_y;  /* [-1..1] */
    float emitter_accum;
    unsigned int rng_state;

    double last_step_ms;
    int last_pcg_iters;
} FluidSim;

void fluid_sim_compute_dims(SimQuality quality, float aspect,
                            int *out_nx, int *out_ny, int *out_max_particles);
bool fluid_sim_init(FluidSim *sim, SimQuality quality);
bool fluid_sim_init_aspect(FluidSim *sim, SimQuality quality, float aspect);
void fluid_sim_free(FluidSim *sim);
bool fluid_sim_reconfigure(FluidSim *sim, SimQuality quality, SimPreset preset);
bool fluid_sim_reconfigure_aspect(FluidSim *sim, SimQuality quality, SimPreset preset, float aspect);

void fluid_sim_load_preset(FluidSim *sim, SimPreset preset);
void fluid_sim_clear_user_walls(FluidSim *sim);
void fluid_sim_set_logo_mask(FluidSim *sim, const uint8_t *solid_mask, int mask_w, int mask_h);
void fluid_sim_set_logo_enabled(FluidSim *sim, bool enabled);

void fluid_sim_apply_stir(FluidSim *sim, float gx, float gy, float dvx, float dvy, float radius);
void fluid_sim_paint_wall(FluidSim *sim, float gx, float gy, float radius, bool erase);
void fluid_sim_emit_blob(FluidSim *sim, float gx, float gy, float vx, float vy, float radius, int count);

void fluid_sim_step(FluidSim *sim, const AppSettings *settings, float dt);

/* Fast bilinear field sampling for decoupled ASCII rendering (u, v in [0, 1]) */
void fluid_sim_sample(const FluidSim *sim, float norm_x, float norm_y,
                      float *out_density, float *out_vx, float *out_vy,
                      float *out_vorticity, float *out_pressure, float *out_user_wall);

#endif /* ASCIIUI_FLUID_SIM_H */
