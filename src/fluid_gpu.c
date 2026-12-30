#include "fluid_gpu.h"
#include "rlgl.h"
#include "util.h"

#include "gpu_fluid_advect_dens_shader.h"
#include "gpu_fluid_advect_vel_shader.h"
#include "gpu_fluid_div_shader.h"
#include "gpu_fluid_extrap_shader.h"
#include "gpu_fluid_forces_shader.h"
#include "gpu_fluid_inject_shader.h"
#include "gpu_fluid_mg_prolong_shader.h"
#include "gpu_fluid_mg_restrict_shader.h"
#include "gpu_fluid_mg_smooth_shader.h"
#include "gpu_fluid_pack_shader.h"
#include "gpu_fluid_project_shader.h"
#include "gpu_fluid_sharpen_shader.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef PLATFORM_WEB
#include <GLES3/gl3.h>
#include <webgl/webgl2.h>
#endif

static Shader load_gpu_frag_shader(const char *body_src, size_t body_len)
{
#ifdef PLATFORM_WEB
    static const char k_vs[] =
        "#version 300 es\n"
        "layout(location = 0) in vec2 vertexPosition;\n"
        "out vec2 fragTexCoord;\n"
        "out vec4 fragColor;\n"
        "void main() {\n"
        "    gl_Position = vec4(vertexPosition, 0.0, 1.0);\n"
        "    fragTexCoord = vertexPosition * 0.5 + vec2(0.5);\n"
        "    fragColor = vec4(1.0);\n"
        "}\n";
    static const char k_header[] =
        "#version 300 es\n"
        "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
        "precision highp float;\n"
        "#else\n"
        "precision mediump float;\n"
        "#endif\n";
#else
    static const char k_vs[] =
        "#version 330\n"
        "layout(location = 0) in vec2 vertexPosition;\n"
        "out vec2 fragTexCoord;\n"
        "out vec4 fragColor;\n"
        "void main() {\n"
        "    gl_Position = vec4(vertexPosition, 0.0, 1.0);\n"
        "    fragTexCoord = vertexPosition * 0.5 + vec2(0.5);\n"
        "    fragColor = vec4(1.0);\n"
        "}\n";
    static const char k_header[] = "#version 330\n";
#endif
    const size_t hdr_len = sizeof(k_header) - 1;
    char *full_src = (char *)malloc(hdr_len + body_len + 1);
    if (!full_src) return (Shader){ 0 };
    memcpy(full_src, k_header, hdr_len);
    memcpy(full_src + hdr_len, body_src, body_len + 1);
    Shader sh = LoadShaderFromMemory(k_vs, full_src);
    free(full_src);
    return sh;
}

static int get_array_loc(Shader sh, const char *base, const char *elem0)
{
    int loc = GetShaderLocation(sh, base);
    if (loc < 0) loc = GetShaderLocation(sh, elem0);
    return loc;
}

static RenderTexture2D create_custom_rt(int w, int h, int format, int filter)
{
    RenderTexture2D rt;
    memset(&rt, 0, sizeof(rt));

    unsigned int fbo = rlLoadFramebuffer();
    if (fbo == 0) return rt;

    unsigned int tex = rlLoadTexture(NULL, w, h, format, 1);
    if (tex == 0) {
        rlUnloadFramebuffer(fbo);
        return rt;
    }

    rlTextureParameters(tex, RL_TEXTURE_MIN_FILTER, filter);
    rlTextureParameters(tex, RL_TEXTURE_MAG_FILTER, filter);
    rlTextureParameters(tex, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
    rlTextureParameters(tex, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);

    rlFramebufferAttach(fbo, tex, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    if (!rlFramebufferComplete(fbo)) {
        rlUnloadTexture(tex);
        rlUnloadFramebuffer(fbo);
        return rt;
    }

    rt.id = fbo;
    rt.texture.id = tex;
    rt.texture.width = w;
    rt.texture.height = h;
    rt.texture.mipmaps = 1;
    rt.texture.format = format;
    return rt;
}

static void destroy_custom_rt(RenderTexture2D *rt)
{
    if (!rt) return;
    if (rt->texture.id != 0) {
        rlUnloadTexture(rt->texture.id);
        rt->texture.id = 0;
    }
    if (rt->id != 0) {
        rlUnloadFramebuffer(rt->id);
        rt->id = 0;
    }
}

static void clear_rt_zero(RenderTexture2D rt)
{
    if (rt.id == 0) return;
    BeginTextureMode(rt);
    ClearBackground(BLANK);
    EndTextureMode();
}

static inline uint16_t float_to_f16(float f)
{
    uint32_t x = 0;
    memcpy(&x, &f, sizeof(x));
    const uint32_t sign = (x >> 16) & 0x8000u;
    const int32_t exp = (int32_t)((x >> 23) & 0xFFu) - 127 + 15;
    uint32_t mant = x & 0x007FFFFFu;

    if (exp <= 0) {
        if (exp < -10) return (uint16_t)sign;
        mant = (mant | 0x00800000u) >> (1 - exp);
        return (uint16_t)(sign | ((mant + 0x00001000u) >> 13));
    }
    if (exp >= 31) {
        return (uint16_t)(sign | 0x7BFFu); /* Clamp finite max (65504) instead of Inf */
    }
    return (uint16_t)(sign | ((uint32_t)exp << 10) | ((mant + 0x00001000u) >> 13));
}

static void upload_scalar_tex(Texture2D tex, int format, const float *r_floats)
{
    const int n = tex.width * tex.height;
    if (format == RL_PIXELFORMAT_UNCOMPRESSED_R32) {
        rlUpdateTexture(tex.id, 0, 0, tex.width, tex.height, format, r_floats);
    } else if (format == RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32) {
        float *rgba = (float *)calloc((size_t)n * 4u, sizeof(float));
        if (!rgba) return;
        for (int i = 0; i < n; i++) rgba[i * 4 + 0] = r_floats[i];
        rlUpdateTexture(tex.id, 0, 0, tex.width, tex.height, format, rgba);
        free(rgba);
    } else {
        uint16_t *half = (uint16_t *)calloc((size_t)n * 4u, sizeof(uint16_t));
        if (!half) return;
        for (int i = 0; i < n; i++) half[i * 4 + 0] = float_to_f16(r_floats[i]);
        rlUpdateTexture(tex.id, 0, 0, tex.width, tex.height, format, half);
        free(half);
    }
}

static void upload_float_tex(Texture2D tex, int format, const float *rgba_floats)
{
    const int count = tex.width * tex.height * 4;
    if (format == RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16) {
        uint16_t *half = (uint16_t *)malloc((size_t)count * sizeof(uint16_t));
        if (!half) return;
        for (int i = 0; i < count; i++) {
            half[i] = float_to_f16(rgba_floats[i]);
        }
        rlUpdateTexture(tex.id, 0, 0, tex.width, tex.height, format, half);
        free(half);
    } else {
        rlUpdateTexture(tex.id, 0, 0, tex.width, tex.height, format, rgba_floats);
    }
}

typedef struct {
    unsigned int cur_shader;
    unsigned int cur_fbo;
    int cur_vp_w;
    int cur_vp_h;
    unsigned int cur_tex[4];
} GpuPassCtx;

static void gpu_begin_passes(GpuPassCtx *ctx, const FluidGpuSolver *gpu)
{
    memset(ctx, 0, sizeof(*ctx));
    rlDrawRenderBatchActive();
    rlDisableColorBlend();
    rlDisableDepthTest();
    rlEnableVertexArray(gpu->fs_vao);
}

static void gpu_pass_shader(GpuPassCtx *ctx, unsigned int sh_id)
{
    if (ctx->cur_shader != sh_id) {
        rlEnableShader(sh_id);
        ctx->cur_shader = sh_id;
    }
}

static void gpu_pass_draw(GpuPassCtx *ctx, RenderTexture2D dst,
                          unsigned int t0, unsigned int t1,
                          unsigned int t2, unsigned int t3)
{
    const unsigned int want[4] = { t0, t1, t2, t3 };
    const unsigned int dst_tex = dst.texture.id;

    /* Prevent WebGL2 FBO-sampler feedback loops by unbinding any slot holding dst_tex */
    for (int u = 0; u < 4; u++) {
        unsigned int tid = want[u];
        if (tid == 0 && ctx->cur_tex[u] == dst_tex) {
            rlActiveTextureSlot(u);
            rlDisableTexture();
            ctx->cur_tex[u] = 0;
        } else if (tid != 0 && ctx->cur_tex[u] != tid) {
            rlActiveTextureSlot(u);
            rlEnableTexture(tid);
            ctx->cur_tex[u] = tid;
        }
    }

    if (ctx->cur_fbo != dst.id) {
        rlEnableFramebuffer(dst.id);
        ctx->cur_fbo = dst.id;
    }
    if (ctx->cur_vp_w != dst.texture.width || ctx->cur_vp_h != dst.texture.height) {
        rlViewport(0, 0, dst.texture.width, dst.texture.height);
        ctx->cur_vp_w = dst.texture.width;
        ctx->cur_vp_h = dst.texture.height;
    }

    rlDrawVertexArray(0, 3);
}

static void gpu_end_passes(GpuPassCtx *ctx)
{
    for (int u = 3; u >= 0; u--) {
        if (ctx->cur_tex[u] != 0) {
            rlActiveTextureSlot(u);
            rlDisableTexture();
            ctx->cur_tex[u] = 0;
        }
    }
    rlActiveTextureSlot(0);
    rlDisableVertexArray();
    rlDisableShader();
    rlDisableFramebuffer();
    rlViewport(0, 0, GetRenderWidth(), GetRenderHeight());
    rlEnableColorBlend();
}

static inline void set_u_int(int loc, int v)
{
    if (loc >= 0) rlSetUniform(loc, &v, SHADER_UNIFORM_INT, 1);
}

static inline void set_u_float(int loc, float v)
{
    if (loc >= 0) rlSetUniform(loc, &v, SHADER_UNIFORM_FLOAT, 1);
}

static inline void set_u_vec2(int loc, const float v[2])
{
    if (loc >= 0) rlSetUniform(loc, v, SHADER_UNIFORM_VEC2, 1);
}

static inline void set_u_vec3(int loc, const float v[3])
{
    if (loc >= 0) rlSetUniform(loc, v, SHADER_UNIFORM_VEC3, 1);
}

static inline void set_u_vec4(int loc, const float v[4])
{
    if (loc >= 0) rlSetUniform(loc, v, SHADER_UNIFORM_VEC4, 1);
}

static inline void set_u_vec2_arr(int loc, const float *v, int count)
{
    if (loc >= 0 && count > 0) rlSetUniform(loc, v, SHADER_UNIFORM_VEC2, count);
}

static inline void set_u_vec4_arr(int loc, const float *v, int count)
{
    if (loc >= 0 && count > 0) rlSetUniform(loc, v, SHADER_UNIFORM_VEC4, count);
}

static void bind_static_sampler_units(Shader sh, int loc1, int loc2, int loc3)
{
    rlEnableShader(sh.id);
    int u0 = 0, u1 = 1, u2 = 2, u3 = 3;
    int loc0 = GetShaderLocation(sh, "texture0");
    if (loc0 >= 0) rlSetUniform(loc0, &u0, SHADER_UNIFORM_INT, 1);
    if (loc1 >= 0) rlSetUniform(loc1, &u1, SHADER_UNIFORM_INT, 1);
    if (loc2 >= 0) rlSetUniform(loc2, &u2, SHADER_UNIFORM_INT, 1);
    if (loc3 >= 0) rlSetUniform(loc3, &u3, SHADER_UNIFORM_INT, 1);
    rlDisableShader();
}

static void sync_sim_size_uniforms(const FluidGpuSolver *gpu)
{
    const float sim_v[2] = { (float)gpu->nx, (float)gpu->ny };
    const struct { unsigned int id; int loc; } k_list[] = {
        { gpu->sh_inject.id,      gpu->loc_inject.sim_size      },
        { gpu->sh_forces.id,      gpu->loc_forces.sim_size      },
        { gpu->sh_extrap.id,      gpu->loc_extrap.sim_size      },
        { gpu->sh_advect_vel.id,  gpu->loc_advect_vel.sim_size  },
        { gpu->sh_advect_dens.id, gpu->loc_advect_dens.sim_size },
        { gpu->sh_sharpen.id,     gpu->loc_sharpen.sim_size     },
        { gpu->sh_div.id,         gpu->loc_div.sim_size         },
        { gpu->sh_project.id,     gpu->loc_project.sim_size     },
        { gpu->sh_pack.id,        gpu->loc_pack.sim_size        },
    };
    for (size_t i = 0; i < sizeof(k_list) / sizeof(k_list[0]); i++) {
        if (k_list[i].id != 0 && k_list[i].loc >= 0) {
            rlEnableShader(k_list[i].id);
            rlSetUniform(k_list[i].loc, sim_v, SHADER_UNIFORM_VEC2, 1);
        }
    }
    rlDisableShader();
}

static void unload_grid_resources(FluidGpuSolver *gpu)
{
    for (int s = 0; s < 2; s++) {
        destroy_custom_rt(&gpu->vel_rt[s]);
        destroy_custom_rt(&gpu->dens_rt[s]);
    }
    for (int l = 0; l < FLUID_GPU_MAX_MG; l++) {
        destroy_custom_rt(&gpu->mg_p_rt[l][0]);
        destroy_custom_rt(&gpu->mg_p_rt[l][1]);
        destroy_custom_rt(&gpu->mg_rhs_rt[l]);
        gpu->mg_w[l] = 0;
        gpu->mg_h[l] = 0;
    }
    destroy_custom_rt(&gpu->out_raw_rt);
    if (gpu->solid_tex.id != 0) {
        UnloadTexture(gpu->solid_tex);
        gpu->solid_tex.id = 0;
    }
    gpu->nx = 0;
    gpu->ny = 0;
    gpu->mg_levels = 0;
    gpu->synced = false;
}

static bool ensure_grid_resources(FluidGpuSolver *gpu, int nx, int ny)
{
    if (gpu->nx == nx && gpu->ny == ny && gpu->vel_rt[0].id != 0) {
        return true;
    }

    unload_grid_resources(gpu);

    const int fmt = gpu->float_format;
    const int sfmt = gpu->scalar_format;
    for (int s = 0; s < 2; s++) {
        gpu->vel_rt[s] = create_custom_rt(nx, ny, fmt, RL_TEXTURE_FILTER_LINEAR);
        gpu->dens_rt[s] = create_custom_rt(nx, ny, sfmt, RL_TEXTURE_FILTER_NEAREST);
        if (gpu->vel_rt[s].id == 0 || gpu->dens_rt[s].id == 0) {
            unload_grid_resources(gpu);
            return false;
        }
    }

    int levels = 0;
    int lw = nx;
    int lh = ny;
    for (int l = 0; l < FLUID_GPU_MAX_MG; l++) {
        if (l > 0 && (lw < 16 || lh < 8)) break;
        gpu->mg_w[l] = lw;
        gpu->mg_h[l] = lh;
        gpu->mg_p_rt[l][0] = create_custom_rt(lw, lh, sfmt, RL_TEXTURE_FILTER_NEAREST);
        gpu->mg_p_rt[l][1] = create_custom_rt(lw, lh, sfmt, RL_TEXTURE_FILTER_NEAREST);
        gpu->mg_rhs_rt[l] = create_custom_rt(lw, lh, fmt, RL_TEXTURE_FILTER_NEAREST);
        if (gpu->mg_p_rt[l][0].id == 0 || gpu->mg_p_rt[l][1].id == 0 || gpu->mg_rhs_rt[l].id == 0) {
            unload_grid_resources(gpu);
            return false;
        }
        clear_rt_zero(gpu->mg_p_rt[l][0]);
        clear_rt_zero(gpu->mg_p_rt[l][1]);
        clear_rt_zero(gpu->mg_rhs_rt[l]);
        gpu->mg_p_slot[l] = 0;
        levels++;
        lw = (lw + 1) / 2;
        lh = (lh + 1) / 2;
    }
    gpu->mg_levels = levels;

    gpu->out_raw_rt = create_custom_rt(nx, ny, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
                                       RL_TEXTURE_FILTER_LINEAR);
    if (gpu->out_raw_rt.id == 0) {
        unload_grid_resources(gpu);
        return false;
    }

    const int n_cells = nx * ny;
    if (n_cells > gpu->solid_buf_cap) {
        uint8_t *nb = (uint8_t *)realloc(gpu->solid_buf, (size_t)n_cells * 4u);
        if (!nb) {
            unload_grid_resources(gpu);
            return false;
        }
        gpu->solid_buf = nb;
        gpu->solid_buf_cap = n_cells;
    }

    Image blank_solid = GenImageColor(nx, ny, (Color){ 255, 128, 128, 0 });
    gpu->solid_tex = LoadTextureFromImage(blank_solid);
    UnloadImage(blank_solid);
    SetTextureFilter(gpu->solid_tex, TEXTURE_FILTER_POINT);
    SetTextureWrap(gpu->solid_tex, TEXTURE_WRAP_CLAMP);

    gpu->nx = nx;
    gpu->ny = ny;
    gpu->vel_slot = 0;
    gpu->dens_slot = 0;
    gpu->warmup_frames = 3;
    sync_sim_size_uniforms(gpu);
    return true;
}

static void upload_solid_texture(FluidGpuSolver *gpu, const FluidSim *sim)
{
    if (!gpu || !sim || gpu->solid_tex.id == 0) return;
    const int nx = sim->nx;
    const int ny = sim->ny;
    const float char_dim = fmaxf((float)nx, (float)ny);
    const float max_solid_v = fmaxf(14.0f, char_dim * 0.85f);
    const float inv_v = 127.0f / max_solid_v;
    uint8_t *restrict dst = gpu->solid_buf;

    for (int j = 0; j < ny; j++) {
        const int row = j * nx;
        const bool border_y = (j == 0 || j == ny - 1);
        for (int i = 0; i < nx; i++) {
            const int idx = row + i;
            const float sdf = sim->solid_sdf[idx];
            const bool is_solid = (border_y || i == 0 || i == nx - 1 || sdf <= 0.0f);

            int r = (int)((sdf + 8.0f) * (255.0f / 16.0f) + 0.5f);
            if (r < 0) r = 0; else if (r > 255) r = 255;

            int g = 128;
            int b = 128;
            if (is_solid) {
                g = (int)(128.0f + sim->rigid_vx[idx] * inv_v + 0.5f);
                if (g < 1) g = 1; else if (g > 255) g = 255;
                b = (int)(128.0f + sim->rigid_vy[idx] * inv_v + 0.5f);
                if (b < 1) b = 1; else if (b > 255) b = 255;
            }

            dst[idx * 4 + 0] = (uint8_t)r;
            dst[idx * 4 + 1] = (uint8_t)g;
            dst[idx * 4 + 2] = (uint8_t)b;
            dst[idx * 4 + 3] = is_solid ? 255u : 0u;
        }
    }

    const Rectangle rec = { 0.0f, 0.0f, (float)nx, (float)ny };
    UpdateTextureRec(gpu->solid_tex, rec, gpu->solid_buf);
}

static void refresh_buoyancy_probe(FluidGpuSolver *gpu, bool force_sync)
{
    if (!gpu || gpu->probe_rt.id == 0 || gpu->out_raw_rt.id == 0) return;

    /* Hardware GL_LINEAR downsample of out_raw_rt into tiny 48x24 probe_rt.
     * Flush before re-enabling blend (out_raw_rt.a is foam=0 in calm water!), and use
     * negative src height to counteract BeginTextureMode's Y-inversion so GL row 0
     * matches sim row 0 (top air) and row H-1 matches bottom water. */
    BeginTextureMode(gpu->probe_rt);
    rlDrawRenderBatchActive();
    rlDisableColorBlend();
    DrawTexturePro(gpu->out_raw_rt.texture,
                   (Rectangle){ 0.0f, 0.0f, (float)gpu->out_raw_rt.texture.width,
                                -(float)gpu->out_raw_rt.texture.height },
                   (Rectangle){ 0.0f, 0.0f, (float)FLUID_GPU_PROBE_W, (float)FLUID_GPU_PROBE_H },
                   (Vector2){ 0.0f, 0.0f }, 0.0f, WHITE);
    rlDrawRenderBatchActive();
    rlEnableColorBlend();
    EndTextureMode();

#ifdef PLATFORM_WEB
    const size_t nbytes = (size_t)FLUID_GPU_PROBE_W * (size_t)FLUID_GPU_PROBE_H * 4u;
    if (force_sync) {
        glBindFramebuffer(GL_FRAMEBUFFER, gpu->probe_rt.id);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glReadPixels(0, 0, FLUID_GPU_PROBE_W, FLUID_GPU_PROBE_H,
                     GL_RGBA, GL_UNSIGNED_BYTE, gpu->probe_rgba);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        gpu->probe_valid = true;
        return;
    }

    /* Non-blocking 2-slot async PBO readback: zero WebGL2 pipeline stall */
    if (gpu->pbo_ids[0] != 0) {
        const int read_idx = 1 - gpu->pbo_write_idx;
        if (gpu->pbo_fences[read_idx] != NULL) {
            GLsync fence = (GLsync)gpu->pbo_fences[read_idx];
            GLenum status = glClientWaitSync(fence, 0, 0);
            if (status == GL_ALREADY_SIGNALED || status == GL_CONDITION_SATISFIED) {
                glBindBuffer(GL_PIXEL_PACK_BUFFER, gpu->pbo_ids[read_idx]);
                glGetBufferSubData(GL_PIXEL_PACK_BUFFER, 0, (GLsizeiptr)nbytes, gpu->probe_rgba);
                glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
                glDeleteSync(fence);
                gpu->pbo_fences[read_idx] = NULL;
                gpu->probe_valid = true;
            }
        }

        const int wr = gpu->pbo_write_idx;
        if (gpu->pbo_fences[wr] == NULL) {
            glBindFramebuffer(GL_FRAMEBUFFER, gpu->probe_rt.id);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, gpu->pbo_ids[wr]);
            glReadPixels(0, 0, FLUID_GPU_PROBE_W, FLUID_GPU_PROBE_H,
                         GL_RGBA, GL_UNSIGNED_BYTE, 0);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            gpu->pbo_fences[wr] = (void *)glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
            gpu->pbo_write_idx = 1 - wr;
        }
        return;
    }
#else
    (void)force_sync;
#endif

    void *pix = rlReadTexturePixels(gpu->probe_rt.texture.id,
                                    FLUID_GPU_PROBE_W, FLUID_GPU_PROBE_H,
                                    RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    if (pix) {
        memcpy(gpu->probe_rgba, pix,
               (size_t)FLUID_GPU_PROBE_W * (size_t)FLUID_GPU_PROBE_H * 4u);
        RL_FREE(pix);
        gpu->probe_valid = true;
    }
}

bool fluid_gpu_init(FluidGpuSolver *gpu)
{
    if (!gpu) return false;
    memset(gpu, 0, sizeof(*gpu));

    /* Probe renderable float FBO format: prefer RGBA16F (2x less VRAM & linearly filterable on WebGL2) */
    int chosen_fmt = 0;
    RenderTexture2D probe_f16 = create_custom_rt(16, 16, RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16,
                                                 RL_TEXTURE_FILTER_LINEAR);
    if (probe_f16.id != 0) {
        destroy_custom_rt(&probe_f16);
        chosen_fmt = RL_PIXELFORMAT_UNCOMPRESSED_R16G16B16A16;
    } else {
        RenderTexture2D probe_f32 = create_custom_rt(16, 16, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32,
                                                     RL_TEXTURE_FILTER_LINEAR);
        if (probe_f32.id != 0) {
            destroy_custom_rt(&probe_f32);
            chosen_fmt = RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32;
        }
    }

    if (chosen_fmt == 0) {
        gpu->ready = false;
        return false;
    }
    gpu->float_format = chosen_fmt;

    /* Prefer 32-bit R32F (4B/texel, 24-bit mantissa) for dens_rt & mg_p_rt so conservative
     * fluxes have zero fp16 rounding bias around phi=1.0 and 2x lower bandwidth! */
    int chosen_sfmt = 0;
    RenderTexture2D probe_r32 = create_custom_rt(16, 16, RL_PIXELFORMAT_UNCOMPRESSED_R32,
                                                 RL_TEXTURE_FILTER_NEAREST);
    if (probe_r32.id != 0) {
        destroy_custom_rt(&probe_r32);
        chosen_sfmt = RL_PIXELFORMAT_UNCOMPRESSED_R32;
    } else {
        RenderTexture2D probe_f32s = create_custom_rt(16, 16, RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32,
                                                      RL_TEXTURE_FILTER_NEAREST);
        if (probe_f32s.id != 0) {
            destroy_custom_rt(&probe_f32s);
            chosen_sfmt = RL_PIXELFORMAT_UNCOMPRESSED_R32G32B32A32;
        } else {
            chosen_sfmt = chosen_fmt;
        }
    }
    gpu->scalar_format = chosen_sfmt;

    gpu->sh_inject      = load_gpu_frag_shader(k_gpu_fluid_inject_frag_src,      sizeof(k_gpu_fluid_inject_frag_src) - 1);
    gpu->sh_forces      = load_gpu_frag_shader(k_gpu_fluid_forces_frag_src,      sizeof(k_gpu_fluid_forces_frag_src) - 1);
    gpu->sh_extrap      = load_gpu_frag_shader(k_gpu_fluid_extrap_frag_src,      sizeof(k_gpu_fluid_extrap_frag_src) - 1);
    gpu->sh_advect_vel  = load_gpu_frag_shader(k_gpu_fluid_advect_vel_frag_src,  sizeof(k_gpu_fluid_advect_vel_frag_src) - 1);
    gpu->sh_advect_dens = load_gpu_frag_shader(k_gpu_fluid_advect_dens_frag_src, sizeof(k_gpu_fluid_advect_dens_frag_src) - 1);
    gpu->sh_sharpen     = load_gpu_frag_shader(k_gpu_fluid_sharpen_frag_src,     sizeof(k_gpu_fluid_sharpen_frag_src) - 1);
    gpu->sh_div         = load_gpu_frag_shader(k_gpu_fluid_div_frag_src,         sizeof(k_gpu_fluid_div_frag_src) - 1);
    gpu->sh_mg_smooth   = load_gpu_frag_shader(k_gpu_fluid_mg_smooth_frag_src,   sizeof(k_gpu_fluid_mg_smooth_frag_src) - 1);
    gpu->sh_mg_restrict = load_gpu_frag_shader(k_gpu_fluid_mg_restrict_frag_src, sizeof(k_gpu_fluid_mg_restrict_frag_src) - 1);
    gpu->sh_mg_prolong  = load_gpu_frag_shader(k_gpu_fluid_mg_prolong_frag_src,  sizeof(k_gpu_fluid_mg_prolong_frag_src) - 1);
    gpu->sh_project     = load_gpu_frag_shader(k_gpu_fluid_project_frag_src,     sizeof(k_gpu_fluid_project_frag_src) - 1);
    gpu->sh_pack        = load_gpu_frag_shader(k_gpu_fluid_pack_frag_src,        sizeof(k_gpu_fluid_pack_frag_src) - 1);

    if (gpu->sh_inject.id == 0 || gpu->sh_forces.id == 0 || gpu->sh_extrap.id == 0 ||
        gpu->sh_advect_vel.id == 0 || gpu->sh_advect_dens.id == 0 || gpu->sh_sharpen.id == 0 ||
        gpu->sh_div.id == 0 || gpu->sh_mg_smooth.id == 0 || gpu->sh_mg_restrict.id == 0 ||
        gpu->sh_mg_prolong.id == 0 || gpu->sh_project.id == 0 || gpu->sh_pack.id == 0) {
        fluid_gpu_free(gpu);
        return false;
    }

    gpu->probe_rt = create_custom_rt(FLUID_GPU_PROBE_W, FLUID_GPU_PROBE_H,
                                     RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
                                     RL_TEXTURE_FILTER_LINEAR);
    if (gpu->probe_rt.id == 0) {
        fluid_gpu_free(gpu);
        return false;
    }

    /* Static fullscreen-triangle VAO/VBO (24 bytes) for direct zero-overhead FBO passes */
    static const float k_fs_tri[6] = { -1.0f, -1.0f, 3.0f, -1.0f, -1.0f, 3.0f };
    gpu->fs_vao = rlLoadVertexArray();
    if (gpu->fs_vao != 0) {
        rlEnableVertexArray(gpu->fs_vao);
        gpu->fs_vbo = rlLoadVertexBuffer(k_fs_tri, (int)sizeof(k_fs_tri), false);
        rlSetVertexAttribute(0, 2, RL_FLOAT, false, 0, 0);
        rlEnableVertexAttribute(0);
        rlDisableVertexArray();
    }
    if (gpu->fs_vao == 0 || gpu->fs_vbo == 0) {
        fluid_gpu_free(gpu);
        return false;
    }

#ifdef PLATFORM_WEB
    glGenBuffers(2, gpu->pbo_ids);
    const size_t nbytes = (size_t)FLUID_GPU_PROBE_W * (size_t)FLUID_GPU_PROBE_H * 4u;
    for (int i = 0; i < 2; i++) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, gpu->pbo_ids[i]);
        glBufferData(GL_PIXEL_PACK_BUFFER, (GLsizeiptr)nbytes, NULL, GL_STREAM_READ);
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
#endif

    /* Cache all shader uniform locations */
    gpu->loc_inject.tex_solid    = GetShaderLocation(gpu->sh_inject, "u_tex_solid");
    gpu->loc_inject.sim_size     = GetShaderLocation(gpu->sh_inject, "u_sim_size");
    gpu->loc_inject.dt           = GetShaderLocation(gpu->sh_inject, "u_dt");
    gpu->loc_inject.grav_dir     = GetShaderLocation(gpu->sh_inject, "u_grav_dir");
    gpu->loc_inject.num_emitters = GetShaderLocation(gpu->sh_inject, "u_num_emitters");
    gpu->loc_inject.emitters     = get_array_loc(gpu->sh_inject, "u_emitters", "u_emitters[0]");
    gpu->loc_inject.num_drains   = GetShaderLocation(gpu->sh_inject, "u_num_drains");
    gpu->loc_inject.drains       = get_array_loc(gpu->sh_inject, "u_drains", "u_drains[0]");
    gpu->loc_inject.pour         = GetShaderLocation(gpu->sh_inject, "u_pour");

    gpu->loc_forces.tex_dens        = GetShaderLocation(gpu->sh_forces, "u_tex_dens");
    gpu->loc_forces.tex_solid       = GetShaderLocation(gpu->sh_forces, "u_tex_solid");
    gpu->loc_forces.sim_size        = GetShaderLocation(gpu->sh_forces, "u_sim_size");
    gpu->loc_forces.dt              = GetShaderLocation(gpu->sh_forces, "u_dt");
    gpu->loc_forces.gravity         = GetShaderLocation(gpu->sh_forces, "u_gravity");
    gpu->loc_forces.grav_point      = GetShaderLocation(gpu->sh_forces, "u_grav_point");
    gpu->loc_forces.visc_damp       = GetShaderLocation(gpu->sh_forces, "u_visc_damp");
    gpu->loc_forces.max_speed       = GetShaderLocation(gpu->sh_forces, "u_max_speed");
    gpu->loc_forces.solid_vel_scale = GetShaderLocation(gpu->sh_forces, "u_solid_vel_scale");
    gpu->loc_forces.num_stirs       = GetShaderLocation(gpu->sh_forces, "u_num_stirs");
    gpu->loc_forces.stir_pos        = get_array_loc(gpu->sh_forces, "u_stir_pos", "u_stir_pos[0]");
    gpu->loc_forces.stir_vel        = get_array_loc(gpu->sh_forces, "u_stir_vel", "u_stir_vel[0]");
    gpu->loc_forces.pour_pos        = GetShaderLocation(gpu->sh_forces, "u_pour_pos");
    gpu->loc_forces.pour_vel        = GetShaderLocation(gpu->sh_forces, "u_pour_vel");
    gpu->loc_forces.num_emitters    = GetShaderLocation(gpu->sh_forces, "u_num_emitters");
    gpu->loc_forces.emit_pos        = get_array_loc(gpu->sh_forces, "u_emit_pos", "u_emit_pos[0]");
    gpu->loc_forces.emit_vel        = get_array_loc(gpu->sh_forces, "u_emit_vel", "u_emit_vel[0]");
    gpu->loc_forces.num_drains      = GetShaderLocation(gpu->sh_forces, "u_num_drains");
    gpu->loc_forces.drains          = get_array_loc(gpu->sh_forces, "u_drains", "u_drains[0]");

    gpu->loc_extrap.tex_dens  = GetShaderLocation(gpu->sh_extrap, "u_tex_dens");
    gpu->loc_extrap.tex_solid = GetShaderLocation(gpu->sh_extrap, "u_tex_solid");
    gpu->loc_extrap.sim_size  = GetShaderLocation(gpu->sh_extrap, "u_sim_size");
    gpu->loc_extrap.pass      = GetShaderLocation(gpu->sh_extrap, "u_pass");

    gpu->loc_advect_vel.tex_dens        = GetShaderLocation(gpu->sh_advect_vel, "u_tex_dens");
    gpu->loc_advect_vel.tex_solid       = GetShaderLocation(gpu->sh_advect_vel, "u_tex_solid");
    gpu->loc_advect_vel.sim_size        = GetShaderLocation(gpu->sh_advect_vel, "u_sim_size");
    gpu->loc_advect_vel.dt              = GetShaderLocation(gpu->sh_advect_vel, "u_dt");
    gpu->loc_advect_vel.max_speed       = GetShaderLocation(gpu->sh_advect_vel, "u_max_speed");
    gpu->loc_advect_vel.solid_vel_scale = GetShaderLocation(gpu->sh_advect_vel, "u_solid_vel_scale");

    gpu->loc_advect_dens.tex_vel   = GetShaderLocation(gpu->sh_advect_dens, "u_tex_vel");
    gpu->loc_advect_dens.tex_solid = GetShaderLocation(gpu->sh_advect_dens, "u_tex_solid");
    gpu->loc_advect_dens.sim_size  = GetShaderLocation(gpu->sh_advect_dens, "u_sim_size");
    gpu->loc_advect_dens.dt        = GetShaderLocation(gpu->sh_advect_dens, "u_dt");
    gpu->loc_advect_dens.axis      = GetShaderLocation(gpu->sh_advect_dens, "u_axis");

    gpu->loc_sharpen.tex_solid = GetShaderLocation(gpu->sh_sharpen, "u_tex_solid");
    gpu->loc_sharpen.sim_size  = GetShaderLocation(gpu->sh_sharpen, "u_sim_size");
    gpu->loc_sharpen.gamma     = GetShaderLocation(gpu->sh_sharpen, "u_gamma");
    gpu->loc_sharpen.eps       = GetShaderLocation(gpu->sh_sharpen, "u_eps");

    gpu->loc_div.tex_dens        = GetShaderLocation(gpu->sh_div, "u_tex_dens");
    gpu->loc_div.tex_solid       = GetShaderLocation(gpu->sh_div, "u_tex_solid");
    gpu->loc_div.sim_size        = GetShaderLocation(gpu->sh_div, "u_sim_size");
    gpu->loc_div.dt              = GetShaderLocation(gpu->sh_div, "u_dt");
    gpu->loc_div.solid_vel_scale = GetShaderLocation(gpu->sh_div, "u_solid_vel_scale");

    gpu->loc_mg_smooth.tex_rhs    = GetShaderLocation(gpu->sh_mg_smooth, "u_tex_rhs");
    gpu->loc_mg_smooth.level_size = GetShaderLocation(gpu->sh_mg_smooth, "u_level_size");
    gpu->loc_mg_smooth.omega      = GetShaderLocation(gpu->sh_mg_smooth, "u_omega");
    gpu->loc_mg_smooth.lcp        = GetShaderLocation(gpu->sh_mg_smooth, "u_lcp");

    gpu->loc_mg_restrict.tex_rhs     = GetShaderLocation(gpu->sh_mg_restrict, "u_tex_rhs");
    gpu->loc_mg_restrict.fine_size   = GetShaderLocation(gpu->sh_mg_restrict, "u_fine_size");
    gpu->loc_mg_restrict.coarse_size = GetShaderLocation(gpu->sh_mg_restrict, "u_coarse_size");

    gpu->loc_mg_prolong.tex_coarse  = GetShaderLocation(gpu->sh_mg_prolong, "u_tex_coarse");
    gpu->loc_mg_prolong.tex_rhs     = GetShaderLocation(gpu->sh_mg_prolong, "u_tex_rhs");
    gpu->loc_mg_prolong.fine_size   = GetShaderLocation(gpu->sh_mg_prolong, "u_fine_size");
    gpu->loc_mg_prolong.coarse_size = GetShaderLocation(gpu->sh_mg_prolong, "u_coarse_size");

    gpu->loc_project.tex_press       = GetShaderLocation(gpu->sh_project, "u_tex_press");
    gpu->loc_project.tex_dens        = GetShaderLocation(gpu->sh_project, "u_tex_dens");
    gpu->loc_project.tex_solid       = GetShaderLocation(gpu->sh_project, "u_tex_solid");
    gpu->loc_project.sim_size        = GetShaderLocation(gpu->sh_project, "u_sim_size");
    gpu->loc_project.max_speed       = GetShaderLocation(gpu->sh_project, "u_max_speed");
    gpu->loc_project.solid_vel_scale = GetShaderLocation(gpu->sh_project, "u_solid_vel_scale");

    gpu->loc_pack.tex_vel     = GetShaderLocation(gpu->sh_pack, "u_tex_vel");
    gpu->loc_pack.tex_press   = GetShaderLocation(gpu->sh_pack, "u_tex_press");
    gpu->loc_pack.sim_size    = GetShaderLocation(gpu->sh_pack, "u_sim_size");
    gpu->loc_pack.viz_mode    = GetShaderLocation(gpu->sh_pack, "u_viz_mode");
    gpu->loc_pack.speed_scale = GetShaderLocation(gpu->sh_pack, "u_speed_scale");

    /* Bind fixed texture unit indices ONCE per shader (eliminates per-pass glUniform1i) */
    bind_static_sampler_units(gpu->sh_inject,      gpu->loc_inject.tex_solid, -1, -1);
    bind_static_sampler_units(gpu->sh_forces,      gpu->loc_forces.tex_dens, gpu->loc_forces.tex_solid, -1);
    bind_static_sampler_units(gpu->sh_extrap,      gpu->loc_extrap.tex_dens, gpu->loc_extrap.tex_solid, -1);
    bind_static_sampler_units(gpu->sh_advect_vel,  gpu->loc_advect_vel.tex_dens, gpu->loc_advect_vel.tex_solid, -1);
    bind_static_sampler_units(gpu->sh_advect_dens, gpu->loc_advect_dens.tex_vel, gpu->loc_advect_dens.tex_solid, -1);
    bind_static_sampler_units(gpu->sh_sharpen,     gpu->loc_sharpen.tex_solid, -1, -1);
    bind_static_sampler_units(gpu->sh_div,         gpu->loc_div.tex_dens, gpu->loc_div.tex_solid, -1);
    bind_static_sampler_units(gpu->sh_mg_smooth,   gpu->loc_mg_smooth.tex_rhs, -1, -1);
    bind_static_sampler_units(gpu->sh_mg_restrict, gpu->loc_mg_restrict.tex_rhs, -1, -1);
    bind_static_sampler_units(gpu->sh_mg_prolong,  gpu->loc_mg_prolong.tex_coarse, gpu->loc_mg_prolong.tex_rhs, -1);
    bind_static_sampler_units(gpu->sh_project,     gpu->loc_project.tex_press, gpu->loc_project.tex_dens, gpu->loc_project.tex_solid);
    bind_static_sampler_units(gpu->sh_pack,        gpu->loc_pack.tex_vel, gpu->loc_pack.tex_press, -1);

    gpu->ready = true;
    return true;
}

void fluid_gpu_free(FluidGpuSolver *gpu)
{
    if (!gpu) return;

    unload_grid_resources(gpu);
    destroy_custom_rt(&gpu->probe_rt);
    if (gpu->fs_vao != 0) rlUnloadVertexArray(gpu->fs_vao);
    if (gpu->fs_vbo != 0) rlUnloadVertexBuffer(gpu->fs_vbo);

#ifdef PLATFORM_WEB
    for (int i = 0; i < 2; i++) {
        if (gpu->pbo_fences[i] != NULL) {
            glDeleteSync((GLsync)gpu->pbo_fences[i]);
            gpu->pbo_fences[i] = NULL;
        }
    }
    if (gpu->pbo_ids[0] != 0 || gpu->pbo_ids[1] != 0) {
        glDeleteBuffers(2, gpu->pbo_ids);
    }
#endif

    if (gpu->sh_inject.id != 0)      UnloadShader(gpu->sh_inject);
    if (gpu->sh_forces.id != 0)      UnloadShader(gpu->sh_forces);
    if (gpu->sh_extrap.id != 0)      UnloadShader(gpu->sh_extrap);
    if (gpu->sh_advect_vel.id != 0)  UnloadShader(gpu->sh_advect_vel);
    if (gpu->sh_advect_dens.id != 0) UnloadShader(gpu->sh_advect_dens);
    if (gpu->sh_sharpen.id != 0)     UnloadShader(gpu->sh_sharpen);
    if (gpu->sh_div.id != 0)         UnloadShader(gpu->sh_div);
    if (gpu->sh_mg_smooth.id != 0)   UnloadShader(gpu->sh_mg_smooth);
    if (gpu->sh_mg_restrict.id != 0) UnloadShader(gpu->sh_mg_restrict);
    if (gpu->sh_mg_prolong.id != 0)  UnloadShader(gpu->sh_mg_prolong);
    if (gpu->sh_project.id != 0)     UnloadShader(gpu->sh_project);
    if (gpu->sh_pack.id != 0)        UnloadShader(gpu->sh_pack);

    free(gpu->solid_buf);
    memset(gpu, 0, sizeof(*gpu));
}

static void pack_output_field_ctx(GpuPassCtx *ctx, FluidGpuSolver *gpu, int viz_mode)
{
    const float char_dim = fmaxf((float)gpu->nx, (float)gpu->ny);
    const float speed_scale = 1.0f / fmaxf(14.0f, char_dim * 0.26f);

    gpu_pass_shader(ctx, gpu->sh_pack.id);
    set_u_int(gpu->loc_pack.viz_mode, viz_mode);
    set_u_float(gpu->loc_pack.speed_scale, speed_scale);

    gpu_pass_draw(ctx, gpu->out_raw_rt,
                  gpu->dens_rt[gpu->dens_slot].texture.id,
                  gpu->vel_rt[gpu->vel_slot].texture.id,
                  gpu->mg_p_rt[0][gpu->mg_p_slot[0]].texture.id,
                  0);
}

static void pack_output_field(FluidGpuSolver *gpu, int viz_mode)
{
    GpuPassCtx ctx;
    gpu_begin_passes(&ctx, gpu);
    pack_output_field_ctx(&ctx, gpu, viz_mode);
    gpu_end_passes(&ctx);
}

bool fluid_gpu_sync_from_sim(FluidGpuSolver *gpu, FluidSim *sim, SimVizMode viz_mode)
{
    if (!gpu || !gpu->ready || !sim || sim->nx < 16 || sim->ny < 8) return false;

    if (!ensure_grid_resources(gpu, sim->nx, sim->ny)) {
        gpu->ready = false;
        return false;
    }

    fluid_sim_sync_solid_geometry(sim);
    fluid_sim_rasterize_particles_to_grid(sim);
    upload_solid_texture(gpu, sim);

    const int nx = sim->nx;
    const int ny = sim->ny;
    const int nxp = nx + 1;
    const int n_cells = nx * ny;

    float *init_dens = (float *)calloc((size_t)n_cells, sizeof(float));
    float *init_vel = (float *)calloc((size_t)n_cells * 4u, sizeof(float));
    if (!init_dens || !init_vel) {
        free(init_dens);
        free(init_vel);
        return false;
    }

    for (int j = 0; j < ny; j++) {
        const int row = j * nx;
        const int u_row = j * nxp;
        for (int i = 0; i < nx; i++) {
            const int idx = row + i;
            float d = sim->density[idx];
            /* Close 1-cell margin gaps along outer tank floor/walls left by particle jitter */
            if (sim->solid_sdf[idx] > 0.0f && d < 0.85f) {
                if (j == ny - 2 && sim->density[(j - 1) * nx + i] > 0.5f) d = 1.0f;
                if (i == 1 && sim->density[row + 2] > 0.5f) d = 1.0f;
                if (i == nx - 2 && sim->density[row + nx - 3] > 0.5f) d = 1.0f;
            }
            if (d > 0.65f) d = 1.0f; /* Remove random 2-PPC jitter inside initial liquid bulk */
            init_dens[idx]        = d;
            init_vel[idx * 4 + 0] = sim->u[u_row + i];
            init_vel[idx * 4 + 1] = sim->v[idx];
            init_vel[idx * 4 + 2] = sim->impact_foam ? sim->impact_foam[idx] : 0.0f;
            init_vel[idx * 4 + 3] = sim->vorticity ? sim->vorticity[idx] : 0.0f;
        }
    }

    gpu->dens_slot = 0;
    gpu->vel_slot = 0;
    upload_scalar_tex(gpu->dens_rt[0].texture, gpu->scalar_format, init_dens);
    upload_float_tex(gpu->vel_rt[0].texture, gpu->float_format, init_vel);
    free(init_dens);
    free(init_vel);

    for (int l = 0; l < gpu->mg_levels; l++) {
        clear_rt_zero(gpu->mg_p_rt[l][0]);
        clear_rt_zero(gpu->mg_p_rt[l][1]);
        gpu->mg_p_slot[l] = 0;
    }

    sim->gpu_stir_count = 0;
    sim->gpu_pour_pending = false;
    gpu->warmup_frames = 3;
    gpu->synced = true;
    gpu->probe_valid = false;
    gpu->probe_timer = 0.0f;

    /* Always probe velocity/density (mode 0) first so dynamic rigid letters get true
     * hydrodynamic drag even when the display visualizer is VORTICITY / PRESS (mode 2). */
    pack_output_field(gpu, 0);
    if (rigid_world_has_dynamic(&sim->letters)) {
        refresh_buoyancy_probe(gpu, true);
    }
    if (viz_mode != SIM_VIZ_SURFACE_FOAM) {
        pack_output_field(gpu, (int)viz_mode);
    }
    return true;
}

static void run_mg_smooth(GpuPassCtx *ctx, FluidGpuSolver *gpu, int level, int iters,
                          float omega, int lcp, bool zero_init)
{
    const float sz[2] = { (float)gpu->mg_w[level], (float)gpu->mg_h[level] };
    gpu_pass_shader(ctx, gpu->sh_mg_smooth.id);
    set_u_vec2(gpu->loc_mg_smooth.level_size, sz);
    set_u_float(gpu->loc_mg_smooth.omega, omega);

    int last_mode = -1;
    const unsigned int rhs_tex = gpu->mg_rhs_rt[level].texture.id;
    for (int it = 0; it < iters; it++) {
        int mode = 0;
        if (zero_init && it == 0) {
            mode = 2; /* Zero initial guess: skip texture0 read and separate clear pass */
        } else if (lcp != 0 && it == iters - 1) {
            mode = 1;
        }
        if (mode != last_mode) {
            set_u_int(gpu->loc_mg_smooth.lcp, mode);
            last_mode = mode;
        }
        const int src = gpu->mg_p_slot[level];
        const int dst = 1 - src;
        gpu_pass_draw(ctx, gpu->mg_p_rt[level][dst],
                      gpu->mg_p_rt[level][src].texture.id,
                      rhs_tex, 0, 0);
        gpu->mg_p_slot[level] = dst;
    }
}

static void run_mg_vcycle(GpuPassCtx *ctx, FluidGpuSolver *gpu, bool warmup)
{
    const int n_lvls = gpu->mg_levels;
    if (n_lvls <= 0) return;

    const int pre_iters = warmup ? 2 : 1;

    /* Downward leg: pre-smooth & restrict residual to coarser levels (zero_init skips clear passes!) */
    for (int l = 0; l < n_lvls - 1; l++) {
        run_mg_smooth(ctx, gpu, l, pre_iters, 0.75f, 0, l > 0);

        const float f_sz[2] = { (float)gpu->mg_w[l], (float)gpu->mg_h[l] };
        const float c_sz[2] = { (float)gpu->mg_w[l + 1], (float)gpu->mg_h[l + 1] };
        gpu_pass_shader(ctx, gpu->sh_mg_restrict.id);
        set_u_vec2(gpu->loc_mg_restrict.fine_size, f_sz);
        set_u_vec2(gpu->loc_mg_restrict.coarse_size, c_sz);

        gpu_pass_draw(ctx, gpu->mg_rhs_rt[l + 1],
                      gpu->mg_p_rt[l][gpu->mg_p_slot[l]].texture.id,
                      gpu->mg_rhs_rt[l].texture.id, 0, 0);
    }

    /* Coarsest level solve (first sweep uses zero_init, no separate clear FBO pass) */
    run_mg_smooth(ctx, gpu, n_lvls - 1, warmup ? 8 : 5, 0.85f, 0, true);

    /* Upward leg: prolong coarse correction & post-smooth (2 sweeps on finest L0, 1 on coarse) */
    for (int l = n_lvls - 2; l >= 0; l--) {
        const float f_sz[2] = { (float)gpu->mg_w[l], (float)gpu->mg_h[l] };
        const float c_sz[2] = { (float)gpu->mg_w[l + 1], (float)gpu->mg_h[l + 1] };
        gpu_pass_shader(ctx, gpu->sh_mg_prolong.id);
        set_u_vec2(gpu->loc_mg_prolong.fine_size, f_sz);
        set_u_vec2(gpu->loc_mg_prolong.coarse_size, c_sz);

        const int src = gpu->mg_p_slot[l];
        const int dst = 1 - src;
        gpu_pass_draw(ctx, gpu->mg_p_rt[l][dst],
                      gpu->mg_p_rt[l][src].texture.id,
                      gpu->mg_p_rt[l + 1][gpu->mg_p_slot[l + 1]].texture.id,
                      gpu->mg_rhs_rt[l].texture.id, 0);
        gpu->mg_p_slot[l] = dst;

        /* Keep lcp = 0: wall-only p>=0 clamping creates artificial pressure cliffs against
         * negative dynamic pressure along walls, tearing open wall voids during sloshes. */
        run_mg_smooth(ctx, gpu, l, (l == 0 || warmup) ? 2 : 1, 0.75f, 0, false);
    }
}

void fluid_gpu_step(FluidGpuSolver *gpu, FluidSim *sim, const AppSettings *settings, float dt)
{
    if (!gpu || !gpu->ready || !sim || !settings) return;
    if (dt <= 0.0f) return;
    if (dt > 1.0f / 60.0f) dt = 1.0f / 60.0f;

    const double t0 = GetTime();

    if (!gpu->synced || gpu->nx != sim->nx || gpu->ny != sim->ny) {
        if (!fluid_gpu_sync_from_sim(gpu, sim, settings->sim_viz)) return;
    }

    const int nx = gpu->nx;
    const int ny = gpu->ny;
    const float char_dim = fmaxf((float)nx, (float)ny);
    const float res_scale = char_dim / 192.0f;
    const float max_speed = char_dim * 1.45f;
    const float max_solid_v = fmaxf(14.0f, char_dim * 0.85f);

    /* Reset pressure warm-start on gravity flip */
    if (settings->sim_gravity_dir != gpu->last_grav_dir ||
        settings->sim_gravity != gpu->last_grav_mode) {
        gpu->last_grav_dir = settings->sim_gravity_dir;
        gpu->last_grav_mode = settings->sim_gravity;
        clear_rt_zero(gpu->mg_p_rt[0][0]);
        clear_rt_zero(gpu->mg_p_rt[0][1]);
        gpu->mg_p_slot[0] = 0;
        gpu->warmup_frames = 3;
    }

    RigidGravityField gfield;
    fluid_sim_compute_gravity(sim, settings, &gfield);

    /* 0. Step dynamic rigid physics letters (zero readback when all letters are static) */
    bool solid_changed = false;
    if (sim->letters.count > 0 && rigid_world_has_dynamic(&sim->letters)) {
        if (!gpu->probe_valid) {
            if (settings->sim_viz == SIM_VIZ_VORTICITY_PRESS) {
                pack_output_field(gpu, 0);
                refresh_buoyancy_probe(gpu, true);
                pack_output_field(gpu, (int)settings->sim_viz);
            } else {
                refresh_buoyancy_probe(gpu, true);
            }
        }
        const bool moved = rigid_world_step_probe(&sim->letters, nx, ny,
                                                  gpu->probe_rgba,
                                                  FLUID_GPU_PROBE_W, FLUID_GPU_PROBE_H,
                                                  sim->solid_sdf, sim->user_wall_sdf,
                                                  &gfield, dt);
        if (sim->grav_letter_idx >= 0 && sim->letters.items[sim->grav_letter_idx].active) {
            sim->grav_point_x = sim->letters.items[sim->grav_letter_idx].x;
            sim->grav_point_y = sim->letters.items[sim->grav_letter_idx].y;
            gfield.point_x = sim->grav_point_x;
            gfield.point_y = sim->grav_point_y;
        }
        if (moved) {
            sim->letters.geometry_dirty = true;
        }
    }

    if (fluid_sim_sync_solid_geometry(sim)) {
        solid_changed = true;
    }
    if (solid_changed) {
        upload_solid_texture(gpu, sim);
    }

    /* Collect active preset + user emitters & drains into compact uniform arrays */
    float emit_pos_rate[6 * 4];
    float emit_vel[6 * 2];
    int num_emitters = 0;

    if (settings->sim_spigot_flow > 0) {
        const float flow = (float)settings->sim_spigot_flow / 100.0f;
        if (settings->sim_preset == SIM_PRESET_LOGO_WATERFALL && num_emitters < 6) {
            emit_pos_rate[num_emitters * 4 + 0] = (float)nx * 0.5f;
            emit_pos_rate[num_emitters * 4 + 1] = 2.6f + 1.0f * res_scale;
            emit_pos_rate[num_emitters * 4 + 2] = 2.6f * res_scale;
            emit_pos_rate[num_emitters * 4 + 3] = 18.0f * flow;
            emit_vel[num_emitters * 2 + 0] = 0.0f;
            emit_vel[num_emitters * 2 + 1] = (20.0f + 22.0f * flow) * res_scale;
            num_emitters++;
        } else if (settings->sim_preset == SIM_PRESET_TWIN_JETS && num_emitters + 2 <= 6) {
            const float ey = (float)ny * 0.38f;
            const float spd = (36.0f + 30.0f * flow) * res_scale;
            const float margin = 2.6f + 1.2f * res_scale;

            emit_pos_rate[num_emitters * 4 + 0] = margin;
            emit_pos_rate[num_emitters * 4 + 1] = ey;
            emit_pos_rate[num_emitters * 4 + 2] = 2.2f * res_scale;
            emit_pos_rate[num_emitters * 4 + 3] = 18.0f * flow;
            emit_vel[num_emitters * 2 + 0] = spd;
            emit_vel[num_emitters * 2 + 1] = -4.0f * res_scale;
            num_emitters++;

            emit_pos_rate[num_emitters * 4 + 0] = (float)nx - margin;
            emit_pos_rate[num_emitters * 4 + 1] = ey;
            emit_pos_rate[num_emitters * 4 + 2] = 2.2f * res_scale;
            emit_pos_rate[num_emitters * 4 + 3] = 18.0f * flow;
            emit_vel[num_emitters * 2 + 0] = -spd;
            emit_vel[num_emitters * 2 + 1] = -4.0f * res_scale;
            num_emitters++;
        }
    }

    const float user_flow = fmaxf(0.45f, (float)settings->sim_spigot_flow / 100.0f);
    for (int e = 0; e < FLUID_MAX_FLOW_EMITTERS && num_emitters < 6; e++) {
        const FluidFlowNode *em = &sim->emitters[e];
        if (!em->active) continue;
        emit_pos_rate[num_emitters * 4 + 0] = em->gx;
        emit_pos_rate[num_emitters * 4 + 1] = em->gy + 1.2f * res_scale;
        emit_pos_rate[num_emitters * 4 + 2] = 2.0f * res_scale;
        emit_pos_rate[num_emitters * 4 + 3] = 14.0f * user_flow;
        emit_vel[num_emitters * 2 + 0] = em->dir_x * 16.0f * res_scale;
        emit_vel[num_emitters * 2 + 1] = em->dir_y * 24.0f * res_scale;
        num_emitters++;
    }

    float drains_dens[4 * 4];
    float drains_vel[4 * 4];
    int num_drains = 0;
    for (int d = 0; d < FLUID_MAX_FLOW_DRAINS && num_drains < 4; d++) {
        const FluidFlowNode *dr = &sim->drains[d];
        if (!dr->active) continue;
        drains_dens[num_drains * 4 + 0] = dr->gx;
        drains_dens[num_drains * 4 + 1] = dr->gy;
        drains_dens[num_drains * 4 + 2] = 2.6f * res_scale;
        drains_dens[num_drains * 4 + 3] = 0.0f;

        drains_vel[num_drains * 4 + 0] = dr->gx;
        drains_vel[num_drains * 4 + 1] = dr->gy;
        drains_vel[num_drains * 4 + 2] = 7.5f * res_scale;
        drains_vel[num_drains * 4 + 3] = 140.0f * res_scale;
        num_drains++;
    }

    const float pour_pos[4] = {
        sim->gpu_pour_x, sim->gpu_pour_y, fmaxf(sim->gpu_pour_r, 1.5f),
        sim->gpu_pour_pending ? 1.0f : 0.0f
    };
    const float pour_vel[2] = { sim->gpu_pour_vx, sim->gpu_pour_vy };
    const int num_stirs = (sim->gpu_stir_count > 4) ? 4 : sim->gpu_stir_count;
    float stir_pos[4 * 4];
    float stir_vel[4 * 4];
    for (int st = 0; st < num_stirs; st++) {
        stir_pos[st * 4 + 0] = sim->gpu_stir_seg[st * 4 + 0];
        stir_pos[st * 4 + 1] = sim->gpu_stir_seg[st * 4 + 1];
        stir_pos[st * 4 + 2] = sim->gpu_stir_seg[st * 4 + 2];
        stir_pos[st * 4 + 3] = sim->gpu_stir_seg[st * 4 + 3];
        stir_vel[st * 4 + 0] = sim->gpu_stir_vel[st * 4 + 0];
        stir_vel[st * 4 + 1] = sim->gpu_stir_vel[st * 4 + 1];
        stir_vel[st * 4 + 2] = fmaxf(sim->gpu_stir_vel[st * 4 + 2], 1.5f);
        stir_vel[st * 4 + 3] = sim->gpu_stir_vel[st * 4 + 3];
    }

    const unsigned int solid_id = gpu->solid_tex.id;

    GpuPassCtx ctx;
    gpu_begin_passes(&ctx, gpu);

    /* 1. Inject emitters, pour brush, drains, and solid exclusion into dens_rt
     *    (skipped completely when no emitters/drains/pour and solid geometry did not move). */
    if (num_emitters > 0 || num_drains > 0 || sim->gpu_pour_pending || solid_changed) {
        gpu_pass_shader(&ctx, gpu->sh_inject.id);
        set_u_float(gpu->loc_inject.dt, dt);
        set_u_int(gpu->loc_inject.grav_dir, (int)settings->sim_gravity_dir);
        set_u_int(gpu->loc_inject.num_emitters, num_emitters);
        set_u_vec4_arr(gpu->loc_inject.emitters, emit_pos_rate, num_emitters);
        set_u_int(gpu->loc_inject.num_drains, num_drains);
        set_u_vec4_arr(gpu->loc_inject.drains, drains_dens, num_drains);
        set_u_vec4(gpu->loc_inject.pour, pour_pos);

        const int src = gpu->dens_slot;
        const int dst = 1 - src;
        gpu_pass_draw(&ctx, gpu->dens_rt[dst],
                      gpu->dens_rt[src].texture.id, solid_id, 0, 0);
        gpu->dens_slot = dst;
    }

    /* 2. Apply gravity, viscosity, stir, pour, jets, drains, foam & solid velocity on MAC vel_rt */
    {
        const float grav_v[4] = { gfield.gx, gfield.gy, gfield.mag, gfield.soft_r };
        const float gpoint_v[3] = { gfield.point_x, gfield.point_y, gfield.is_point ? 1.0f : 0.0f };
        const float visc_damp = fmaxf(0.5f, expf(-((float)settings->sim_viscosity * 0.045f) * dt));

        gpu_pass_shader(&ctx, gpu->sh_forces.id);
        set_u_float(gpu->loc_forces.dt, dt);
        set_u_vec4(gpu->loc_forces.gravity, grav_v);
        set_u_vec3(gpu->loc_forces.grav_point, gpoint_v);
        set_u_float(gpu->loc_forces.visc_damp, visc_damp);
        set_u_float(gpu->loc_forces.max_speed, max_speed);
        set_u_float(gpu->loc_forces.solid_vel_scale, max_solid_v);
        set_u_int(gpu->loc_forces.num_stirs, num_stirs);
        set_u_vec4_arr(gpu->loc_forces.stir_pos, stir_pos, num_stirs);
        set_u_vec4_arr(gpu->loc_forces.stir_vel, stir_vel, num_stirs);
        set_u_vec4(gpu->loc_forces.pour_pos, pour_pos);
        if (sim->gpu_pour_pending) set_u_vec2(gpu->loc_forces.pour_vel, pour_vel);
        set_u_int(gpu->loc_forces.num_emitters, num_emitters);
        set_u_vec4_arr(gpu->loc_forces.emit_pos, emit_pos_rate, num_emitters);
        set_u_vec2_arr(gpu->loc_forces.emit_vel, emit_vel, num_emitters);
        set_u_int(gpu->loc_forces.num_drains, num_drains);
        set_u_vec4_arr(gpu->loc_forces.drains, drains_vel, num_drains);

        const int src = gpu->vel_slot;
        const int dst = 1 - src;
        gpu_pass_draw(&ctx, gpu->vel_rt[dst],
                      gpu->vel_rt[src].texture.id,
                      gpu->dens_rt[gpu->dens_slot].texture.id,
                      solid_id, 0);
        gpu->vel_slot = dst;
    }

    /* Keep pending user stir/pour intact across multi-substep frames; app.c clears after loop. */

    /* 3. Compute staggered MAC divergence + volume-preservation RHS into mg_rhs_rt[0] */
    {
        gpu_pass_shader(&ctx, gpu->sh_div.id);
        set_u_float(gpu->loc_div.dt, dt);
        set_u_float(gpu->loc_div.solid_vel_scale, max_solid_v);

        gpu_pass_draw(&ctx, gpu->mg_rhs_rt[0],
                      gpu->vel_rt[gpu->vel_slot].texture.id,
                      gpu->dens_rt[gpu->dens_slot].texture.id,
                      solid_id, 0);
    }

    /* 4. GPU Geometric Multigrid V-Cycle Pressure Solve (warm-started) */
    const bool is_warmup = (gpu->warmup_frames > 0);
    const int n_vcycles = is_warmup ? 2 : 1;
    if (gpu->warmup_frames > 0) gpu->warmup_frames--;
    for (int vc = 0; vc < n_vcycles; vc++) {
        run_mg_vcycle(&ctx, gpu, is_warmup);
    }

    /* 5. Staggered MAC pressure projection + vorticity */
    {
        gpu_pass_shader(&ctx, gpu->sh_project.id);
        set_u_float(gpu->loc_project.max_speed, max_speed);
        set_u_float(gpu->loc_project.solid_vel_scale, max_solid_v);

        const int src = gpu->vel_slot;
        const int dst = 1 - src;
        gpu_pass_draw(&ctx, gpu->vel_rt[dst],
                      gpu->vel_rt[src].texture.id,
                      gpu->mg_p_rt[0][gpu->mg_p_slot[0]].texture.id,
                      gpu->dens_rt[gpu->dens_slot].texture.id,
                      solid_id);
        gpu->vel_slot = dst;
    }

    /* 6. 2-pass velocity extrapolation into air so RK2 vel advection stays sharp at free surfaces */
    {
        gpu_pass_shader(&ctx, gpu->sh_extrap.id);
        const unsigned int dens_id = gpu->dens_rt[gpu->dens_slot].texture.id;
        for (int pass = 0; pass < 2; pass++) {
            set_u_int(gpu->loc_extrap.pass, pass);
            const int src = gpu->vel_slot;
            const int dst = 1 - src;
            gpu_pass_draw(&ctx, gpu->vel_rt[dst],
                          gpu->vel_rt[src].texture.id, dens_id, solid_id, 0);
            gpu->vel_slot = dst;
        }
    }

    /* 7. Conservative 1D TVD Superbee Flux-Form density advection (exact mass conservation!) */
    {
        /* Scale substeps with grid speed so EXTREME grids never exceed the 0.82 TVD CFL limit */
        int substeps = (int)ceilf((max_speed * 0.55f * dt) / 0.75f);
        if (substeps < 2 && dt > 0.006f) substeps = 2;
        if (substeps < 1) substeps = 1;
        if (substeps > 4) substeps = 4;
        const float sub_dt = dt / (float)substeps;
        gpu_pass_shader(&ctx, gpu->sh_advect_dens.id);
        set_u_float(gpu->loc_advect_dens.dt, sub_dt);

        const unsigned int vel_id = gpu->vel_rt[gpu->vel_slot].texture.id;
        const int first_axis = gpu->frame_index & 1;
        for (int s = 0; s < substeps; s++) {
            const int a0 = (s == 0) ? first_axis : (1 - first_axis);
            const int a1 = 1 - a0;

            set_u_int(gpu->loc_advect_dens.axis, a0);
            {
                const int src = gpu->dens_slot;
                const int dst = 1 - src;
                gpu_pass_draw(&ctx, gpu->dens_rt[dst],
                              gpu->dens_rt[src].texture.id, vel_id, solid_id, 0);
                gpu->dens_slot = dst;
            }

            set_u_int(gpu->loc_advect_dens.axis, a1);
            {
                const int src = gpu->dens_slot;
                const int dst = 1 - src;
                gpu_pass_draw(&ctx, gpu->dens_rt[dst],
                              gpu->dens_rt[src].texture.id, vel_id, solid_id, 0);
                gpu->dens_slot = dst;
            }
        }
    }

    /* 8. Conservative Olsson-Kreiss interface sharpening (keeps crisp liquid surface, zero mass loss).
     * u_eps >= 0.50 is strictly required so bulk water dips (phi < 1) never anti-diffuse into voids. */
    {
        gpu_pass_shader(&ctx, gpu->sh_sharpen.id);
        set_u_float(gpu->loc_sharpen.gamma, 0.14f);
        set_u_float(gpu->loc_sharpen.eps, 0.62f);

        const int src = gpu->dens_slot;
        const int dst = 1 - src;
        gpu_pass_draw(&ctx, gpu->dens_rt[dst],
                      gpu->dens_rt[src].texture.id, solid_id, 0, 0);
        gpu->dens_slot = dst;
    }

    /* 9. Staggered MAC RK2 Semi-Lagrangian velocity + foam advection */
    {
        gpu_pass_shader(&ctx, gpu->sh_advect_vel.id);
        set_u_float(gpu->loc_advect_vel.dt, dt);
        set_u_float(gpu->loc_advect_vel.max_speed, max_speed);
        set_u_float(gpu->loc_advect_vel.solid_vel_scale, max_solid_v);

        const int src = gpu->vel_slot;
        const int dst = 1 - src;
        gpu_pass_draw(&ctx, gpu->vel_rt[dst],
                      gpu->vel_rt[src].texture.id,
                      gpu->dens_rt[gpu->dens_slot].texture.id,
                      solid_id, 0);
        gpu->vel_slot = dst;
    }

    gpu_end_passes(&ctx);

    gpu->frame_index++;
    gpu->last_step_ms = (GetTime() - t0) * 1000.0;
    sim->last_step_ms = gpu->last_step_ms;
    sim->last_pcg_iters = n_vcycles;
}

void fluid_gpu_finish_frame(FluidGpuSolver *gpu, FluidSim *sim, const AppSettings *settings, float frame_dt)
{
    if (!gpu || !gpu->ready || !gpu->synced || !sim || !settings) return;

    const double t0 = GetTime();
    const bool has_dyn = (sim->letters.count > 0 && rigid_world_has_dynamic(&sim->letters));
    bool do_probe = false;
    if (has_dyn) {
        gpu->probe_timer -= (frame_dt > 0.0f) ? frame_dt : (1.0f / 60.0f);
        if (gpu->probe_timer <= 0.0f || !gpu->probe_valid) {
            do_probe = true;
            /* Refresh buoyancy probe at ~40Hz (~25ms) so 280Hz desktop doesn't stall every 4th frame */
            gpu->probe_timer = 0.025f;
        }
    }

    if (do_probe && settings->sim_viz == SIM_VIZ_VORTICITY_PRESS) {
        pack_output_field(gpu, 0);
        refresh_buoyancy_probe(gpu, false);
        pack_output_field(gpu, (int)settings->sim_viz);
    } else {
        pack_output_field(gpu, (int)settings->sim_viz);
        if (do_probe) {
            refresh_buoyancy_probe(gpu, false);
        }
    }

    const double finish_ms = (GetTime() - t0) * 1000.0;
    gpu->last_step_ms += finish_ms;
    sim->last_step_ms += finish_ms;
}

void fluid_gpu_repack(FluidGpuSolver *gpu, SimVizMode viz_mode)
{
    if (!gpu || !gpu->ready || !gpu->synced) return;
    pack_output_field(gpu, (int)viz_mode);
}

Texture2D fluid_gpu_output_texture(const FluidGpuSolver *gpu)
{
    if (!gpu || !gpu->ready || !gpu->synced) return (Texture2D){ 0 };
    return gpu->out_raw_rt.texture;
}
