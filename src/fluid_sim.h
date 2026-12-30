#ifndef ASCIIUI_FLUID_SIM_H
#define ASCIIUI_FLUID_SIM_H

#include "config.h"
#include "rigid_letters.h"

#include <stdbool.h>
#include <stdint.h>

#define FLUID_MAX_MG_LEVELS 8
#define FLUID_P2G_STRIPS    16

typedef enum {
    FLOW_NODE_SPIGOT = 0,
    FLOW_NODE_DRAIN  = 1
} FlowNodeKind;

typedef struct {
    bool active;
    FlowNodeKind kind;
    float gx, gy;
    float dir_x, dir_y;
    float accum;
} FluidFlowNode;

typedef enum {
    FLUID_CELL_AIR = 0,
    FLUID_CELL_FLUID = 1,
    FLUID_CELL_SOLID = 2
} FluidCellType;

typedef struct {
    int nx;
    int ny;
    float *a_diag;
    float *inv_diag; /* Precomputed 1 / a_diag (0 for inactive cells) */
    float *a_px;     /* Symmetric off-diagonal to (i+1, j), <= 0 */
    float *a_py;     /* Symmetric off-diagonal to (i, j+1), <= 0 */
    float *x;
    float *b;
    uint8_t *active;
} MgLevel;

typedef struct {
    int nx;
    int ny;
    int max_particles;
    int num_particles;
    int recycle_cursor;

    /* Compact SoA FLIP/PIC particles (16 bytes/particle: 2x smaller than APIC) */
    float *px;
    float *py;
    float *vx;
    float *vy;

    /* O(N) horizontal strip buckets for lock-free Red-Black parallel P2G */
    int *strip_indices;
    int strip_offset[FLUID_P2G_STRIPS + 1];
    int strip_cursor[FLUID_P2G_STRIPS];

    /* Staggered MAC face arrays */
    float *u;        /* (nx + 1) * ny */
    float *u_prev;   /* Pre-force velocity -> overwritten with FLIP delta (u - u_prev) */
    float *u_w;
    float *u_theta;  /* Variational open aperture [0..1] */
    uint8_t *u_valid;

    float *v;        /* nx * (ny + 1) */
    float *v_prev;   /* Pre-force velocity -> overwritten with FLIP delta (v - v_prev) */
    float *v_w;
    float *v_theta;  /* Variational open aperture [0..1] */
    uint8_t *v_valid;

    /* Cell-centered fields (nx * ny) */
    float *user_wall_sdf;
    float *logo_sdf;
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

    /* 8x8 calm-water sleep tiles (skips P2G/G2P/SDF on settled hydrostatic regions) */
    int tile_nx;
    int tile_ny;
    uint8_t *tile_sleep;
    uint8_t *tile_calm_streak;
    uint8_t *tile_awake_tmp;
    int sleep_cooldown;
    int mg_warmup_frames;
    SimGravityDir last_grav_dir;
    SimGravityMode last_grav_mode;

    /* Interactive physics letters & placeable flow nodes (strictly capped) */
    RigidLetterWorld letters;
    FluidFlowNode emitters[FLUID_MAX_FLOW_EMITTERS];
    FluidFlowNode drains[FLUID_MAX_FLOW_DRAINS];

    /* Matrix-free Geometric Multigrid hierarchy */
    int mg_levels;
    MgLevel mg[FLUID_MAX_MG_LEVELS];

    /* Runtime control & diagnostics */
    bool logo_obstacle_enabled;
    bool solid_dirty;
    bool has_user_walls;
    float gravity_tilt_x;  /* [-1..1] */
    float gravity_tilt_y;  /* [-1..1] */
    float grav_point_x;    /* Controllable gravity point X in sim grid coords */
    float grav_point_y;    /* Controllable gravity point Y in sim grid coords */
    int grav_letter_idx;   /* >= 0 if gravity point is attached to letters.items[idx], else -1 */
    float emitter_accum;
    unsigned int rng_state;

    /* Pending user brush impulses for GPU solver consumption (supports up to 4 multi-touch fingers) */
    int gpu_stir_count;
    float gpu_stir_seg[4 * 4]; /* (x0, y0, x1, y1) swept capsule */
    float gpu_stir_vel[4 * 4]; /* (target_vx, target_vy, radius, strength) */

    bool gpu_pour_pending;
    float gpu_pour_x, gpu_pour_y;
    float gpu_pour_vx, gpu_pour_vy;
    float gpu_pour_r;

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
void fluid_sim_clear_all_objects(FluidSim *sim);
void fluid_sim_set_logo_mask(FluidSim *sim, const uint8_t *solid_mask, int mask_w, int mask_h);
void fluid_sim_set_logo_enabled(FluidSim *sim, bool enabled);

/* Placeable spigots & drains (capped at FLUID_MAX_FLOW_EMITTERS / FLUID_MAX_FLOW_DRAINS) */
int fluid_sim_add_emitter(FluidSim *sim, float gx, float gy);
int fluid_sim_add_drain(FluidSim *sim, float gx, float gy);
bool fluid_sim_remove_flow_node_near(FluidSim *sim, float gx, float gy, float radius);
void fluid_sim_clear_flow_nodes(FluidSim *sim);
int fluid_sim_emitter_count(const FluidSim *sim);
int fluid_sim_drain_count(const FluidSim *sim);

void fluid_sim_apply_stir(FluidSim *sim, float gx, float gy, float dvx, float dvy, float radius);
void fluid_sim_apply_stir_segment(FluidSim *sim, float x0, float y0, float x1, float y1,
                                  float target_vx, float target_vy, float radius, float strength);
void fluid_sim_clear_gpu_brushes(FluidSim *sim);
void fluid_sim_paint_wall(FluidSim *sim, float gx, float gy, float radius, bool erase);
void fluid_sim_emit_blob(FluidSim *sim, float gx, float gy, float vx, float vy, float radius, int count);

/* Controllable gravity point (simple point or attached to an existing rigid letter) */
void fluid_sim_set_gravity_point(FluidSim *sim, float gx, float gy);
void fluid_sim_set_gravity_letter(FluidSim *sim, int letter_idx);
void fluid_sim_clear_gravity_letter(FluidSim *sim);

/* Shared helpers for GPU Ping-Pong FBO solver */
void fluid_sim_compute_gravity(FluidSim *sim, const AppSettings *settings,
                               RigidGravityField *out_grav);
bool fluid_sim_sync_solid_geometry(FluidSim *sim);
void fluid_sim_rasterize_particles_to_grid(FluidSim *sim);

void fluid_sim_step(FluidSim *sim, const AppSettings *settings, float dt);

#endif /* ASCIIUI_FLUID_SIM_H */
