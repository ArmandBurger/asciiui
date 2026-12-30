#ifndef ASCIIUI_FLUID_WORLD_GPU_H
#define ASCIIUI_FLUID_WORLD_GPU_H

#include "asciiui_sim/gpu.h"
#include "fluid_world.h"
#include "raylib.h"

#include <stdbool.h>

typedef struct {
    AsimGpu *gpu;
} FluidWorldGpu;

bool fluid_world_gpu_init(FluidWorldGpu *g);
void fluid_world_gpu_free(FluidWorldGpu *g);
bool fluid_world_gpu_is_ready(const FluidWorldGpu *g);
void fluid_world_gpu_invalidate(FluidWorldGpu *g);

bool fluid_world_gpu_sync(FluidWorldGpu *g, FluidWorld *w, SimVizMode viz_mode);
void fluid_world_gpu_step(FluidWorldGpu *g, FluidWorld *w, const AppSettings *settings, float dt);
void fluid_world_gpu_finish_frame(FluidWorldGpu *g, FluidWorld *w, const AppSettings *settings, float frame_dt);
void fluid_world_gpu_repack(FluidWorldGpu *g, SimVizMode viz_mode);
Texture2D fluid_world_gpu_output_texture(const FluidWorldGpu *g);

#endif /* ASCIIUI_FLUID_WORLD_GPU_H */
