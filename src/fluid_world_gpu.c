#include "fluid_world_gpu.h"
#include "rlgl.h"

#include <string.h>

bool fluid_world_gpu_init(FluidWorldGpu *g)
{
    if (!g) return false;
    memset(g, 0, sizeof(*g));
    rlDrawRenderBatchActive();
    AsimGpuConfig cfg = asim_gpu_config_default();
    g->gpu = asim_gpu_create(&cfg);
    if (!g->gpu || !asim_gpu_is_ready(g->gpu)) {
        asim_gpu_destroy(g->gpu);
        g->gpu = NULL;
        return false;
    }
    return true;
}

void fluid_world_gpu_free(FluidWorldGpu *g)
{
    if (!g) return;
    if (g->gpu) {
        rlDrawRenderBatchActive();
        asim_gpu_destroy(g->gpu);
        g->gpu = NULL;
    }
}

bool fluid_world_gpu_is_ready(const FluidWorldGpu *g)
{
    return g && g->gpu && asim_gpu_is_ready(g->gpu);
}

void fluid_world_gpu_invalidate(FluidWorldGpu *g)
{
    if (g && g->gpu) asim_gpu_invalidate_sync(g->gpu);
}

bool fluid_world_gpu_sync(FluidWorldGpu *g, FluidWorld *w, SimVizMode viz_mode)
{
    if (!g || !g->gpu || !w || !w->sim) return false;
    rlDrawRenderBatchActive();
    fluid_world_sync_letters(w);
    if (!asim_gpu_sync_from_sim(g->gpu, w->sim, (AsimGpuVizMode)viz_mode)) {
        return false;
    }
    if (rigid_world_has_dynamic(&w->letters)) {
        asim_gpu_refresh_probe(g->gpu, (AsimGpuVizMode)viz_mode, true);
    }
    return true;
}

void fluid_world_gpu_step(FluidWorldGpu *g, FluidWorld *w, const AppSettings *settings, float dt)
{
    if (!g || !g->gpu || !w || !w->sim || !settings || dt <= 0.0f) return;

    rlDrawRenderBatchActive();

    if (!asim_gpu_is_synced(g->gpu)) {
        if (!fluid_world_gpu_sync(g, w, settings->sim_viz)) return;
    }

    AsimStepParams params;
    fluid_world_build_step_params(w, settings, &params);

    /* Step dynamic rigid letters from the compact 64x32 GPU buoyancy probe */
    if (w->letters.count > 0 && rigid_world_has_dynamic(&w->letters)) {
        AsimFluidProbe probe = asim_gpu_probe(g->gpu);
        if (!probe.valid) {
            asim_gpu_refresh_probe(g->gpu, (AsimGpuVizMode)settings->sim_viz, true);
            probe = asim_gpu_probe(g->gpu);
        }
        if (probe.valid) {
            AsimView v = asim_view(w->sim);
            const bool moved = rigid_world_step_probe(&w->letters, v.nx, v.ny,
                                                      probe.rgba, probe.width, probe.height,
                                                      v.solid_sdf, v.user_wall_sdf,
                                                      &params.gravity, dt);
            if (w->grav_letter_idx >= 0 && w->letters.items[w->grav_letter_idx].active) {
                w->grav_point_x = w->letters.items[w->grav_letter_idx].x;
                w->grav_point_y = w->letters.items[w->grav_letter_idx].y;
                params.gravity.point_x = w->grav_point_x;
                params.gravity.point_y = w->grav_point_y;
            }
            if (moved) {
                w->letters.geometry_dirty = true;
            }
        }
    }

    if (w->letters.geometry_dirty) {
        AsimDynamicSolids ds = asim_begin_dynamic_solids(w->sim, false);
        rigid_world_rasterize_sdf(&w->letters, ds.nx, ds.ny, ds.sdf, ds.vx, ds.vy);
        asim_end_dynamic_solids(w->sim, true);
        w->letters.geometry_dirty = false;
    }

    asim_gpu_step(g->gpu, w->sim, &params, dt);
    w->last_step_ms = asim_gpu_last_step_ms(g->gpu);
}

void fluid_world_gpu_finish_frame(FluidWorldGpu *g, FluidWorld *w, const AppSettings *settings, float frame_dt)
{
    if (!g || !g->gpu || !w || !w->sim || !settings) return;
    rlDrawRenderBatchActive();
    const bool has_dyn = (w->letters.count > 0 && rigid_world_has_dynamic(&w->letters));
    const double before = asim_gpu_last_step_ms(g->gpu);
    asim_gpu_finish_frame(g->gpu, w->sim, (AsimGpuVizMode)settings->sim_viz, has_dyn, frame_dt);
    const double after = asim_gpu_last_step_ms(g->gpu);
    w->last_step_ms += (after - before);
}

void fluid_world_gpu_repack(FluidWorldGpu *g, SimVizMode viz_mode)
{
    if (!g || !g->gpu) return;
    rlDrawRenderBatchActive();
    asim_gpu_pack(g->gpu, (AsimGpuVizMode)viz_mode);
}

Texture2D fluid_world_gpu_output_texture(const FluidWorldGpu *g)
{
    Texture2D tex;
    memset(&tex, 0, sizeof(tex));
    if (!g || !g->gpu) return tex;
    AsimGpuTextures gt = asim_gpu_textures(g->gpu);
    if (gt.packed_rgba8_tex == 0) return tex;
    tex.id = gt.packed_rgba8_tex;
    tex.width = gt.width;
    tex.height = gt.height;
    tex.mipmaps = 1;
    tex.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    return tex;
}
