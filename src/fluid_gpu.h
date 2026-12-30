#ifndef ASCIIUI_FLUID_GPU_H
#define ASCIIUI_FLUID_GPU_H

#include "config.h"
#include "fluid_sim.h"
#include "raylib.h"

#include <stdbool.h>
#include <stdint.h>

#define FLUID_GPU_MAX_MG    4
#define FLUID_GPU_PROBE_W  64
#define FLUID_GPU_PROBE_H  32

typedef struct {
    bool ready;
    bool synced;
    int float_format;  /* RGBA16F or RGBA32F for 4-channel vel_rt / mg_rhs_rt */
    int scalar_format; /* R32F (4B/texel, 24-bit mantissa) for exact mass-conserving dens_rt & mg_p_rt */

    int nx;
    int ny;
    int mg_levels;
    int mg_w[FLUID_GPU_MAX_MG];
    int mg_h[FLUID_GPU_MAX_MG];

    /* Ping-pong simulation state FBOs */
    RenderTexture2D vel_rt[2];
    RenderTexture2D dens_rt[2];
    RenderTexture2D mg_p_rt[FLUID_GPU_MAX_MG][2];
    RenderTexture2D mg_rhs_rt[FLUID_GPU_MAX_MG];
    RenderTexture2D out_raw_rt; /* RGBA8 GL_LINEAR output fed directly into fluid_ema.frag */
    RenderTexture2D probe_rt;   /* Tiny 48x24 RGBA8 downsample for dynamic rigid-letter buoyancy */

    Texture2D solid_tex;        /* snx x sny RGBA8: .r=sdf, .gb=rigid_vel, .a=solid_flag */
    uint8_t *solid_buf;
    int solid_buf_cap;

    int vel_slot;
    int dens_slot;
    int mg_p_slot[FLUID_GPU_MAX_MG];
    int frame_index;
    int warmup_frames;
    SimGravityDir last_grav_dir;
    SimGravityMode last_grav_mode;

    /* Static fullscreen-triangle VAO/VBO for zero-overhead direct FBO passes */
    unsigned int fs_vao;
    unsigned int fs_vbo;

    /* Compact CPU buoyancy probe cache (only refreshed when dynamic rigid letters exist) */
    uint8_t probe_rgba[FLUID_GPU_PROBE_W * FLUID_GPU_PROBE_H * 4];
    bool probe_valid;
    float probe_timer;
#ifdef PLATFORM_WEB
    unsigned int pbo_ids[2];
    void *pbo_fences[2];
    int pbo_write_idx;
#endif

    /* Compiled GPU fluid shaders */
    Shader sh_inject;
    Shader sh_forces;
    Shader sh_extrap;
    Shader sh_advect_vel;
    Shader sh_advect_dens;
    Shader sh_sharpen;
    Shader sh_div;
    Shader sh_mg_smooth;
    Shader sh_mg_restrict;
    Shader sh_mg_prolong;
    Shader sh_project;
    Shader sh_pack;

    /* Cached uniform locations */
    struct {
        int tex_solid, sim_size, dt, grav_dir, num_emitters, emitters, num_drains, drains, pour;
    } loc_inject;

    struct {
        int tex_dens, tex_solid, sim_size, dt, gravity, grav_point, visc_damp;
        int max_speed, solid_vel_scale, num_stirs, stir_pos, stir_vel, pour_pos, pour_vel;
        int num_emitters, emit_pos, emit_vel, num_drains, drains;
    } loc_forces;

    struct {
        int tex_dens, tex_solid, sim_size, pass;
    } loc_extrap;

    struct {
        int tex_dens, tex_solid, sim_size, dt, max_speed, solid_vel_scale;
    } loc_advect_vel;

    struct {
        int tex_vel, tex_solid, sim_size, dt, axis;
    } loc_advect_dens;

    struct {
        int tex_solid, sim_size, gamma, eps;
    } loc_sharpen;

    struct {
        int tex_dens, tex_solid, sim_size, dt, solid_vel_scale;
    } loc_div;

    struct {
        int tex_rhs, level_size, omega, lcp;
    } loc_mg_smooth;

    struct {
        int tex_rhs, fine_size, coarse_size;
    } loc_mg_restrict;

    struct {
        int tex_coarse, tex_rhs, fine_size, coarse_size;
    } loc_mg_prolong;

    struct {
        int tex_press, tex_dens, tex_solid, sim_size, max_speed, solid_vel_scale;
    } loc_project;

    struct {
        int tex_vel, tex_press, sim_size, viz_mode, speed_scale;
    } loc_pack;

    double last_step_ms;
} FluidGpuSolver;

bool fluid_gpu_init(FluidGpuSolver *gpu);
void fluid_gpu_free(FluidGpuSolver *gpu);

/* Allocates/resizes GPU FBOs to match sim->nx x sim->ny and uploads current fluid + solid state */
bool fluid_gpu_sync_from_sim(FluidGpuSolver *gpu, FluidSim *sim, SimVizMode viz_mode);

/* Advances the GPU Ping-Pong FBO fluid solver (plus CPU rigid letters & solid upload when active) */
void fluid_gpu_step(FluidGpuSolver *gpu, FluidSim *sim, const AppSettings *settings, float dt);

/* Packs final RGBA8 fluid field for rendering & refreshes throttled buoyancy probe once per frame */
void fluid_gpu_finish_frame(FluidGpuSolver *gpu, FluidSim *sim, const AppSettings *settings, float frame_dt);

/* Repacks current GPU state into out_raw_rt (used when viz mode changes while paused) */
void fluid_gpu_repack(FluidGpuSolver *gpu, SimVizMode viz_mode);

/* Returns the GPU-resident RGBA8 raw field texture for direct handoff to fluid_ema.frag */
Texture2D fluid_gpu_output_texture(const FluidGpuSolver *gpu);

#endif /* ASCIIUI_FLUID_GPU_H */
