#ifndef ASCIIUI_SIM_GPU_H
#define ASCIIUI_SIM_GPU_H

#include "asciiui_sim/sim.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Optional Pure OpenGL 3.3 Core / WebGL2 (ES 3.0) Ping-Pong FBO Fluid Solver
 *
 * Zero raylib/SDL/GLFW dependency. Works inside any active OpenGL 3.3 Core or
 * WebGL2 context. Preserves and restores host GL state (FBO, viewport, shader,
 * VAO, active texture, blend/depth/scissor) around every pass.
 * ============================================================================ */

#define ASIM_GPU_MAX_MG   4
#define ASIM_GPU_PROBE_W 64
#define ASIM_GPU_PROBE_H 32

typedef void *(*AsimGlGetProcAddress)(const char *proc_name);

typedef enum AsimGpuVizMode {
    ASIM_GPU_VIZ_SURFACE_FOAM    = 0,
    ASIM_GPU_VIZ_VELOCITY_FLOW   = 1,
    ASIM_GPU_VIZ_VORTICITY_PRESS = 2
} AsimGpuVizMode;

typedef struct AsimGpuConfig {
    /* Desktop OpenGL function loader (e.g. glfwGetProcAddress, SDL_GL_GetProcAddress).
     * Pass NULL to auto-resolve via glXGetProcAddress/dlsym (Linux) or wglGetProcAddress (Windows).
     * Ignored on Emscripten/WebGL2 (uses native GLES3 entry points directly). */
    AsimGlGetProcAddress get_proc_address;
    bool enable_rgba8_pack;     /* Enable optional RGBA8 visualization output texture (default: true) */
    bool enable_buoyancy_probe; /* Enable 64x32 RGBA8 fluid probe for CPU rigid-body buoyancy (default: true) */
} AsimGpuConfig;

/* Raw physical OpenGL texture handles + optional packed RGBA8 visualization output */
typedef struct AsimGpuTextures {
    uint32_t density_tex;      /* R32F (or fallback): .r = liquid volume fraction phi [0..1] */
    uint32_t velocity_tex;     /* RGBA16F/32F: .r = MAC u, .g = MAC v, .b = foam, .a = vorticity */
    uint32_t pressure_tex;     /* R32F (or fallback): .r = pressure */
    uint32_t solid_tex;        /* RGBA8: .r = encoded SDF, .gb = encoded solid vel, .a = solid flag */
    uint32_t packed_rgba8_tex; /* RGBA8 GL_LINEAR visualization output (0 if disabled) */
    int width;
    int height;
} AsimGpuTextures;

/* Compact downsampled CPU fluid probe (for two-way GPU fluid -> CPU rigid body buoyancy) */
typedef struct AsimFluidProbe {
    const uint8_t *rgba; /* width * height * 4 bytes: R=density/1.6, G=128+vx, B=128+vy, A=foam */
    int width;
    int height;
    bool valid;
} AsimFluidProbe;

typedef struct AsimGpu AsimGpu;

AsimGpuConfig asim_gpu_config_default(void);

/* Must be called with an active OpenGL 3.3 Core or WebGL2 (ES 3.0) context */
AsimGpu *asim_gpu_create(const AsimGpuConfig *cfg);
void asim_gpu_destroy(AsimGpu *gpu);

bool asim_gpu_is_ready(const AsimGpu *gpu);
bool asim_gpu_is_synced(const AsimGpu *gpu);
const char *asim_gpu_last_error(const AsimGpu *gpu);

/* Allocates/resizes GPU FBOs to match sim dimensions and uploads fluid + solid state */
bool asim_gpu_sync_from_sim(AsimGpu *gpu, AsimSim *sim, AsimGpuVizMode viz_mode);
void asim_gpu_invalidate_sync(AsimGpu *gpu);

/* Advances GPU Ping-Pong FBO fluid solver by dt seconds (consuming pending stir/pour/emitters/solids) */
void asim_gpu_step(AsimGpu *gpu, AsimSim *sim, const AsimStepParams *params, float dt);

/* Packs current GPU fields into packed_rgba8_tex (no-op if enable_rgba8_pack is false) */
void asim_gpu_pack(AsimGpu *gpu, AsimGpuVizMode viz_mode);

/* Refreshes the 64x32 CPU buoyancy probe (uses async PBO on WebGL2 unless force_sync is true) */
void asim_gpu_refresh_probe(AsimGpu *gpu, AsimGpuVizMode current_viz_mode, bool force_sync);

/* Convenience end-of-frame helper: packs RGBA8 visualization and throttles buoyancy probe (~40Hz) */
void asim_gpu_finish_frame(AsimGpu *gpu, AsimSim *sim, AsimGpuVizMode viz_mode,
                           bool need_probe, float frame_dt);

AsimGpuTextures asim_gpu_textures(const AsimGpu *gpu);
AsimFluidProbe asim_gpu_probe(const AsimGpu *gpu);
double asim_gpu_last_step_ms(const AsimGpu *gpu);

#ifdef __cplusplus
}
#endif

#endif /* ASCIIUI_SIM_GPU_H */
