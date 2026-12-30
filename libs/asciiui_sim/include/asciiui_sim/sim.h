#ifndef ASCIIUI_SIM_SIM_H
#define ASCIIUI_SIM_SIM_H

#include "asciiui_sim/math.h"
#include "asciiui_sim/mg.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * High-Level 2D FLIP/PIC + Geometric Multigrid Fluid Simulation (CPU Core)
 *
 * Zero graphics/window dependencies. Coordinates are in grid space [0..nx, 0..ny]
 * where each cell has unit size h = 1.0.
 *
 * 5-line quickstart:
 *   AsimConfig cfg = asim_config_default(192, 96);
 *   AsimSim *sim = asim_create(&cfg);
 *   asim_load_preset(sim, ASIM_PRESET_DAM_BREAK);
 *   AsimStepParams p = asim_step_params_default(96);
 *   asim_step(sim, &p, 1.0f / 120.0f);
 * ============================================================================ */

#define ASIM_MAX_EMITTERS 6
#define ASIM_MAX_DRAINS   4
#define ASIM_MAX_STIRS    4

typedef enum AsimCellType {
    ASIM_CELL_AIR   = 0,
    ASIM_CELL_FLUID = 1,
    ASIM_CELL_SOLID = 2
} AsimCellType;

typedef enum AsimPreset {
    ASIM_PRESET_EMPTY         = 0,
    ASIM_PRESET_DAM_BREAK     = 1,
    ASIM_PRESET_TWIN_JETS     = 2,
    ASIM_PRESET_SLOSHING_TANK = 3
} AsimPreset;

typedef enum AsimFlowNodeKind {
    ASIM_FLOW_EMITTER = 0,
    ASIM_FLOW_DRAIN   = 1
} AsimFlowNodeKind;

typedef struct AsimFlowNode {
    bool active;
    AsimFlowNodeKind kind;
    uint8_t tag;      /* User-defined category (e.g. 0 = user-placed, 1 = scene preset) */
    float gx;
    float gy;
    float vx;         /* Initial jet velocity X (grid cells / s) for emitters */
    float vy;         /* Initial jet velocity Y (grid cells / s) for emitters */
    float radius;     /* Emission/drain radius in grid cells (<=0 uses default) */
    float rate_scale; /* Relative emission rate multiplier (1.0 = standard spigot) */
    float min_flow;   /* Minimum effective flow floor [0..1] when global emitter_flow is low */
    float accum;      /* Internal fractional particle accumulator */
} AsimFlowNode;

typedef struct AsimConfig {
    int nx;            /* Grid width in cells (recommended multiple of 16, min 16) */
    int ny;            /* Grid height in cells (recommended multiple of 16, min 8) */
    int max_particles; /* Particle cap (0 = auto ~1.5x cells, matching 2-PPC scenes) */
    int max_threads;   /* 0 = auto safe OpenMP heuristic, 1 = single-threaded */
    uint32_t seed;     /* RNG seed (0 = default deterministic seed) */
} AsimConfig;

typedef struct AsimStepParams {
    AsimGravityField gravity; /* Uniform directional, tilt, or radial point gravity */
    float viscosity;          /* [0..1], 0 = inviscid water, 1 = syrupy */
    float emitter_flow;       /* [0..1], global flow rate multiplier for emitters */
    bool compute_vorticity;   /* Compute cell-centered vorticity field (skip when unused) */
    bool allow_sleep;         /* Enable 8x8 calm-water sleep tiles under axis-aligned gravity */
} AsimStepParams;

/* Read-only snapshot view of simulation fields (valid until next destroy/reconfigure) */
typedef struct AsimView {
    int nx;
    int ny;
    int num_particles;
    int max_particles;

    const float *density;       /* nx * ny, ~1.0 in full liquid, 0 in air */
    const float *u;             /* (nx + 1) * ny, staggered horizontal velocity */
    const float *v;             /* nx * (ny + 1), staggered vertical velocity */
    const float *pressure;      /* nx * ny */
    const float *vorticity;     /* nx * ny */
    const float *impact_foam;   /* nx * ny, [0..1] */
    const float *solid_sdf;     /* nx * ny, <= 0 inside walls or dynamic solids */
    const float *user_wall_sdf; /* nx * ny, <= 0 inside painted static walls */
    const float *rigid_sdf;     /* nx * ny, <= 0 inside external dynamic solids */
    const float *rigid_vx;      /* nx * ny, external dynamic solid velocity X */
    const float *rigid_vy;      /* nx * ny, external dynamic solid velocity Y */
    const uint8_t *cell_type;   /* nx * ny, AsimCellType */

    const float *px;            /* num_particles */
    const float *py;            /* num_particles */
    const float *vx;            /* num_particles */
    const float *vy;            /* num_particles */

    bool has_user_walls;
    double last_step_ms;
    int last_mg_iters;
} AsimView;

/* Zero-copy writable dynamic obstacle buffers for external physics engines
 * (e.g. Box2D, Chipmunk, or custom rigid bodies). */
typedef struct AsimDynamicSolids {
    int nx;
    int ny;
    float *sdf;         /* nx * ny: positive = open, <= 0 = solid */
    float *vx;          /* nx * ny: solid X velocity in grid cells/s */
    float *vy;          /* nx * ny: solid Y velocity in grid cells/s */
    float *impact_foam; /* nx * ny: optional [0..1] splash foam accumulator */
} AsimDynamicSolids;

typedef struct AsimSim AsimSim;

/* Configuration & sizing helpers */
AsimConfig asim_config_default(int nx, int ny);
AsimStepParams asim_step_params_default(int ny);
void asim_compute_dims_for_aspect(int base_nx, int base_ny, float aspect,
                                  int *out_nx, int *out_ny);

/* Lifecycle */
AsimSim *asim_create(const AsimConfig *cfg);
void asim_destroy(AsimSim *sim);
void asim_reset(AsimSim *sim);

/* Read-only field inspection & point sampling */
AsimView asim_view(const AsimSim *sim);
void asim_sample_fluid(const AsimSim *sim, float gx, float gy,
                       float *out_density, float *out_vx, float *out_vy);
void asim_norm_to_grid(const AsimSim *sim, float nx_norm, float ny_norm,
                       float *out_gx, float *out_gy);

/* Composable water volume & scene primitives */
void asim_fill_rect(AsimSim *sim, float x0, float y0, float x1, float y1,
                    float vx, float vy);
void asim_fill_circle(AsimSim *sim, float cx, float cy, float radius,
                      float vx, float vy);
void asim_fill_sdf(AsimSim *sim, AsimSdfFn sdf_fn, void *userdata,
                   float vx, float vy);
void asim_load_preset(AsimSim *sim, AsimPreset preset);

/* Interactive fluid brushes & static wall painting */
void asim_paint_wall(AsimSim *sim, float gx, float gy, float radius, bool erase);
void asim_paint_wall_segment(AsimSim *sim, float x0, float y0, float x1, float y1,
                             float radius, bool erase);
void asim_clear_walls(AsimSim *sim);

void asim_apply_stir(AsimSim *sim, float gx, float gy, float dvx, float dvy, float radius);
void asim_apply_stir_segment(AsimSim *sim, float x0, float y0, float x1, float y1,
                             float target_vx, float target_vy, float radius, float strength);
void asim_emit_blob(AsimSim *sim, float gx, float gy, float vx, float vy,
                    float radius, int count);

/* Normalized [0..1] interaction convenience helpers */
void asim_stir_norm(AsimSim *sim, float x0, float y0, float x1, float y1,
                    float target_vx, float target_vy, float radius_cells, float strength);
void asim_paint_wall_norm(AsimSim *sim, float nx_norm, float ny_norm,
                          float radius_cells, bool erase);

/* Placeable emitters & drains */
int asim_add_emitter(AsimSim *sim, float gx, float gy);
int asim_add_emitter_ex(AsimSim *sim, float gx, float gy,
                        float vx, float vy, float radius,
                        float rate_scale, float min_flow, uint8_t tag);
int asim_add_drain(AsimSim *sim, float gx, float gy);
bool asim_remove_flow_node_near(AsimSim *sim, float gx, float gy, float radius, int tag_filter);
void asim_clear_flow_nodes(AsimSim *sim, int tag_filter);
int asim_emitter_count(const AsimSim *sim, int tag_filter);
int asim_drain_count(const AsimSim *sim);
const AsimFlowNode *asim_get_emitters(const AsimSim *sim, int *out_cap);
const AsimFlowNode *asim_get_drains(const AsimSim *sim, int *out_cap);

/* Zero-copy two-way dynamic obstacle coupling */
AsimDynamicSolids asim_begin_dynamic_solids(AsimSim *sim, bool clear_sdf);
void asim_stamp_solid_circle(AsimDynamicSolids *ds, float cx, float cy, float radius,
                             float vx, float vy);
void asim_stamp_solid_box(AsimDynamicSolids *ds, float cx, float cy,
                          float half_w, float half_h, float vx, float vy);
void asim_end_dynamic_solids(AsimSim *sim, bool mark_dirty);
void asim_mark_solids_dirty(AsimSim *sim);

/* Sleep control, solid geometry sync, and GPU handoff helpers */
void asim_wake_region(AsimSim *sim, float x0, float y0, float x1, float y1);
void asim_wake_all(AsimSim *sim);
bool asim_sync_solids(AsimSim *sim);
void asim_rasterize_to_grid(AsimSim *sim);
void asim_clear_pending_brushes(AsimSim *sim);

/* Advance CPU FLIP/PIC + Multigrid simulation by dt seconds */
void asim_step(AsimSim *sim, const AsimStepParams *params, float dt);

#ifdef __cplusplus
}
#endif

#endif /* ASCIIUI_SIM_SIM_H */
