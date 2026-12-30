#ifndef ASCIIUI_FLUID_WORLD_H
#define ASCIIUI_FLUID_WORLD_H

#include "asciiui_sim/asciiui_sim.h"
#include "config.h"
#include "rigid_letters.h"

#include <stdbool.h>

/* App-level simulation world combining the reusable asciiui_sim fluid library
 * with ASCIIUI's 5x7 rigid-letter physics, 7 presets, and gravity point anchor. */
typedef struct {
    AsimSim *sim;
    int nx;
    int ny;

    RigidLetterWorld letters;
    bool logo_obstacle_enabled;

    float gravity_tilt_x;  /* [-1..1] */
    float gravity_tilt_y;  /* [-1..1] */
    float grav_point_x;    /* Controllable gravity point X in sim grid coords */
    float grav_point_y;    /* Controllable gravity point Y in sim grid coords */
    int grav_letter_idx;   /* >= 0 if attached to letters.items[idx], else -1 */

    double last_step_ms;
} FluidWorld;

void fluid_world_compute_dims(SimQuality quality, float aspect,
                              int *out_nx, int *out_ny, int *out_max_particles);
bool fluid_world_init(FluidWorld *w, SimQuality quality);
bool fluid_world_init_aspect(FluidWorld *w, SimQuality quality, float aspect);
void fluid_world_free(FluidWorld *w);
bool fluid_world_reconfigure_aspect(FluidWorld *w, SimQuality quality, SimPreset preset, float aspect);

void fluid_world_load_preset(FluidWorld *w, SimPreset preset);
void fluid_world_clear_all_objects(FluidWorld *w);
void fluid_world_set_logo_enabled(FluidWorld *w, bool enabled);
void fluid_world_mark_solids_dirty(FluidWorld *w);

/* User-placed spigots & drains (tag 0, capped at FLUID_MAX_FLOW_EMITTERS / FLUID_MAX_FLOW_DRAINS) */
int fluid_world_add_user_emitter(FluidWorld *w, float gx, float gy);
int fluid_world_add_user_drain(FluidWorld *w, float gx, float gy);
int fluid_world_user_emitter_count(const FluidWorld *w);
int fluid_world_user_drain_count(const FluidWorld *w);

/* Controllable gravity point (free point or anchored to a rigid letter) */
void fluid_world_set_gravity_point(FluidWorld *w, float gx, float gy);
void fluid_world_set_gravity_letter(FluidWorld *w, int letter_idx);
void fluid_world_clear_gravity_letter(FluidWorld *w);

/* Build AsimStepParams from AppSettings + current tilt/point gravity state */
void fluid_world_build_step_params(FluidWorld *w, const AppSettings *settings,
                                   AsimStepParams *out_params);

/* Sync dirty rigid letters into asciiui_sim dynamic solid buffers */
bool fluid_world_sync_letters(FluidWorld *w);

/* Advance CPU fluid + rigid letters by dt seconds */
void fluid_world_step_cpu(FluidWorld *w, const AppSettings *settings, float dt);

#endif /* ASCIIUI_FLUID_WORLD_H */
