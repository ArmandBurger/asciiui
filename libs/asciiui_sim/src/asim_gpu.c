#include "asciiui_sim/gpu.h"
#include "asim_internal.h"

#ifdef ASIM_GPU_USE_CMAKE_SHADERS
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
#else
#include "asim_gpu_shaders_fallback.h"
#endif

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Minimal Self-Contained OpenGL 3.3 Core / WebGL2 (ES 3.0) Loader
 * ============================================================================ */

#ifdef __EMSCRIPTEN__
#include <GLES3/gl3.h>
#include <webgl/webgl2.h>
#include <emscripten/html5_webgl.h>
#else

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#ifndef ASIM_GL_APIENTRY
#define ASIM_GL_APIENTRY __stdcall
#endif
#else
#include <dlfcn.h>
#ifndef ASIM_GL_APIENTRY
#define ASIM_GL_APIENTRY
#endif
#endif

typedef unsigned int   GLenum;
typedef unsigned char  GLboolean;
typedef unsigned int   GLbitfield;
typedef int            GLint;
typedef int            GLsizei;
typedef unsigned int   GLuint;
typedef float          GLfloat;
typedef char           GLchar;
typedef ptrdiff_t      GLsizeiptr;

#define GL_FALSE                     0
#define GL_TRUE                      1
#define GL_COLOR_BUFFER_BIT          0x00004000u
#define GL_TRIANGLES                 0x0004u
#define GL_BLEND                     0x0BE2u
#define GL_DEPTH_TEST                0x0B71u
#define GL_SCISSOR_TEST              0x0C11u
#define GL_TEXTURE_2D                0x0DE1u
#define GL_UNSIGNED_BYTE             0x1401u
#define GL_FLOAT                     0x1406u
#define GL_HALF_FLOAT                0x140Bu
#define GL_RED                       0x1903u
#define GL_RGBA                      0x1908u
#define GL_RGBA8                     0x8058u
#define GL_R32F                      0x822Eu
#define GL_RGBA32F                   0x8814u
#define GL_RGBA16F                   0x881Au
#define GL_NEAREST                   0x2600
#define GL_LINEAR                    0x2601
#define GL_TEXTURE_MAG_FILTER        0x2800u
#define GL_TEXTURE_MIN_FILTER        0x2801u
#define GL_TEXTURE_WRAP_S            0x2802u
#define GL_TEXTURE_WRAP_T            0x2803u
#define GL_CLAMP_TO_EDGE             0x812F
#define GL_TEXTURE0                  0x84C0u
#define GL_ARRAY_BUFFER              0x8892u
#define GL_STATIC_DRAW               0x88E4u
#define GL_FRAGMENT_SHADER           0x8B30u
#define GL_VERTEX_SHADER             0x8B31u
#define GL_COMPILE_STATUS            0x8B81u
#define GL_LINK_STATUS               0x8B82u
#define GL_FRAMEBUFFER               0x8D40u
#define GL_READ_FRAMEBUFFER          0x8CA8u
#define GL_DRAW_FRAMEBUFFER          0x8CA9u
#define GL_COLOR_ATTACHMENT0         0x8CE0u
#define GL_FRAMEBUFFER_COMPLETE      0x8CD5u
#define GL_VIEWPORT                  0x0BA2u
#define GL_CURRENT_PROGRAM           0x8B8Du
#define GL_VERTEX_ARRAY_BINDING      0x85B5u
#define GL_ACTIVE_TEXTURE            0x84E0u
#define GL_DRAW_FRAMEBUFFER_BINDING  0x8CA6u
#define GL_READ_FRAMEBUFFER_BINDING  0x8CAAu

typedef struct AsimGlFuncs {
    void (ASIM_GL_APIENTRY *ActiveTexture)(GLenum);
    void (ASIM_GL_APIENTRY *AttachShader)(GLuint, GLuint);
    void (ASIM_GL_APIENTRY *BindBuffer)(GLenum, GLuint);
    void (ASIM_GL_APIENTRY *BindFramebuffer)(GLenum, GLuint);
    void (ASIM_GL_APIENTRY *BindTexture)(GLenum, GLuint);
    void (ASIM_GL_APIENTRY *BindVertexArray)(GLuint);
    void (ASIM_GL_APIENTRY *BlitFramebuffer)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
    void (ASIM_GL_APIENTRY *BufferData)(GLenum, GLsizeiptr, const void *, GLenum);
    GLenum (ASIM_GL_APIENTRY *CheckFramebufferStatus)(GLenum);
    void (ASIM_GL_APIENTRY *Clear)(GLbitfield);
    void (ASIM_GL_APIENTRY *ClearColor)(GLfloat, GLfloat, GLfloat, GLfloat);
    void (ASIM_GL_APIENTRY *CompileShader)(GLuint);
    GLuint (ASIM_GL_APIENTRY *CreateProgram)(void);
    GLuint (ASIM_GL_APIENTRY *CreateShader)(GLenum);
    void (ASIM_GL_APIENTRY *DeleteBuffers)(GLsizei, const GLuint *);
    void (ASIM_GL_APIENTRY *DeleteFramebuffers)(GLsizei, const GLuint *);
    void (ASIM_GL_APIENTRY *DeleteProgram)(GLuint);
    void (ASIM_GL_APIENTRY *DeleteShader)(GLuint);
    void (ASIM_GL_APIENTRY *DeleteTextures)(GLsizei, const GLuint *);
    void (ASIM_GL_APIENTRY *DeleteVertexArrays)(GLsizei, const GLuint *);
    void (ASIM_GL_APIENTRY *Disable)(GLenum);
    void (ASIM_GL_APIENTRY *DrawArrays)(GLenum, GLint, GLsizei);
    void (ASIM_GL_APIENTRY *Enable)(GLenum);
    void (ASIM_GL_APIENTRY *EnableVertexAttribArray)(GLuint);
    void (ASIM_GL_APIENTRY *FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
    void (ASIM_GL_APIENTRY *GenBuffers)(GLsizei, GLuint *);
    void (ASIM_GL_APIENTRY *GenFramebuffers)(GLsizei, GLuint *);
    void (ASIM_GL_APIENTRY *GenTextures)(GLsizei, GLuint *);
    void (ASIM_GL_APIENTRY *GenVertexArrays)(GLsizei, GLuint *);
    void (ASIM_GL_APIENTRY *GetIntegerv)(GLenum, GLint *);
    void (ASIM_GL_APIENTRY *GetProgramInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
    void (ASIM_GL_APIENTRY *GetProgramiv)(GLuint, GLenum, GLint *);
    void (ASIM_GL_APIENTRY *GetShaderInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
    void (ASIM_GL_APIENTRY *GetShaderiv)(GLuint, GLenum, GLint *);
    GLint (ASIM_GL_APIENTRY *GetUniformLocation)(GLuint, const GLchar *);
    GLboolean (ASIM_GL_APIENTRY *IsEnabled)(GLenum);
    void (ASIM_GL_APIENTRY *LinkProgram)(GLuint);
    void (ASIM_GL_APIENTRY *ReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *);
    void (ASIM_GL_APIENTRY *ShaderSource)(GLuint, GLsizei, const GLchar *const *, const GLint *);
    void (ASIM_GL_APIENTRY *TexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
    void (ASIM_GL_APIENTRY *TexParameteri)(GLenum, GLenum, GLint);
    void (ASIM_GL_APIENTRY *TexSubImage2D)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *);
    void (ASIM_GL_APIENTRY *Uniform1f)(GLint, GLfloat);
    void (ASIM_GL_APIENTRY *Uniform1i)(GLint, GLint);
    void (ASIM_GL_APIENTRY *Uniform2fv)(GLint, GLsizei, const GLfloat *);
    void (ASIM_GL_APIENTRY *Uniform3fv)(GLint, GLsizei, const GLfloat *);
    void (ASIM_GL_APIENTRY *Uniform4fv)(GLint, GLsizei, const GLfloat *);
    void (ASIM_GL_APIENTRY *UseProgram)(GLuint);
    void (ASIM_GL_APIENTRY *VertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void *);
    void (ASIM_GL_APIENTRY *Viewport)(GLint, GLint, GLsizei, GLsizei);
} AsimGlFuncs;

typedef struct AsimGlLoaderCtx {
    AsimGlGetProcAddress user_loader;
#ifdef _WIN32
    HMODULE gl_lib;
    PROC (WINAPI *wgl_get_proc)(LPCSTR);
#else
    void *gl_lib;
    void *(*glx_get_proc)(const unsigned char *);
#endif
} AsimGlLoaderCtx;

static void *gl_resolve_sym(AsimGlLoaderCtx *ctx, const char *name)
{
    void *p = NULL;
    if (ctx->user_loader) {
        p = ctx->user_loader(name);
        if (p) return p;
    }
#ifdef _WIN32
    if (ctx->wgl_get_proc) {
        PROC wp = ctx->wgl_get_proc(name);
        /* wglGetProcAddress can return small sentinel integers (-1, 1, 2, 3) on failure */
        uintptr_t uv = 0;
        memcpy(&uv, &wp, sizeof(uv));
        if (wp && uv != 1u && uv != 2u && uv != 3u && uv != (uintptr_t)-1) {
            memcpy(&p, &wp, sizeof(p));
            return p;
        }
    }
    if (ctx->gl_lib) {
        FARPROC gp = GetProcAddress(ctx->gl_lib, name);
        memcpy(&p, &gp, sizeof(p));
        return p;
    }
#else
    if (ctx->glx_get_proc) {
        p = ctx->glx_get_proc((const unsigned char *)name);
        if (p) return p;
    }
    if (ctx->gl_lib) {
        p = dlsym(ctx->gl_lib, name);
        if (p) return p;
    }
#endif
    return NULL;
}

static bool load_gl_funcs(AsimGlFuncs *gl, AsimGlGetProcAddress user_loader)
{
    memset(gl, 0, sizeof(*gl));
    AsimGlLoaderCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.user_loader = user_loader;

#ifdef _WIN32
    ctx.gl_lib = GetModuleHandleA("opengl32.dll");
    if (!ctx.gl_lib) ctx.gl_lib = LoadLibraryA("opengl32.dll");
    if (ctx.gl_lib) {
        FARPROC fp = GetProcAddress(ctx.gl_lib, "wglGetProcAddress");
        memcpy(&ctx.wgl_get_proc, &fp, sizeof(fp));
    }
#else
    ctx.gl_lib = dlopen("libGL.so.1", RTLD_LAZY | RTLD_LOCAL);
    if (!ctx.gl_lib) ctx.gl_lib = dlopen("libGL.so", RTLD_LAZY | RTLD_LOCAL);
    if (ctx.gl_lib) {
        void *fp = dlsym(ctx.gl_lib, "glXGetProcAddressARB");
        if (!fp) fp = dlsym(ctx.gl_lib, "glXGetProcAddress");
        memcpy(&ctx.glx_get_proc, &fp, sizeof(fp));
    }
#endif

#define ASIM_LOAD_GL(field, sym)                                    \
    do {                                                            \
        void *fn_ptr_ = gl_resolve_sym(&ctx, sym);                  \
        if (!fn_ptr_) return false;                                 \
        memcpy(&gl->field, &fn_ptr_, sizeof(fn_ptr_));              \
    } while (0)

    ASIM_LOAD_GL(ActiveTexture,          "glActiveTexture");
    ASIM_LOAD_GL(AttachShader,           "glAttachShader");
    ASIM_LOAD_GL(BindBuffer,             "glBindBuffer");
    ASIM_LOAD_GL(BindFramebuffer,        "glBindFramebuffer");
    ASIM_LOAD_GL(BindTexture,            "glBindTexture");
    ASIM_LOAD_GL(BindVertexArray,        "glBindVertexArray");
    ASIM_LOAD_GL(BlitFramebuffer,        "glBlitFramebuffer");
    ASIM_LOAD_GL(BufferData,             "glBufferData");
    ASIM_LOAD_GL(CheckFramebufferStatus, "glCheckFramebufferStatus");
    ASIM_LOAD_GL(Clear,                  "glClear");
    ASIM_LOAD_GL(ClearColor,             "glClearColor");
    ASIM_LOAD_GL(CompileShader,          "glCompileShader");
    ASIM_LOAD_GL(CreateProgram,          "glCreateProgram");
    ASIM_LOAD_GL(CreateShader,           "glCreateShader");
    ASIM_LOAD_GL(DeleteBuffers,          "glDeleteBuffers");
    ASIM_LOAD_GL(DeleteFramebuffers,     "glDeleteFramebuffers");
    ASIM_LOAD_GL(DeleteProgram,          "glDeleteProgram");
    ASIM_LOAD_GL(DeleteShader,           "glDeleteShader");
    ASIM_LOAD_GL(DeleteTextures,         "glDeleteTextures");
    ASIM_LOAD_GL(DeleteVertexArrays,     "glDeleteVertexArrays");
    ASIM_LOAD_GL(Disable,                "glDisable");
    ASIM_LOAD_GL(DrawArrays,             "glDrawArrays");
    ASIM_LOAD_GL(Enable,                 "glEnable");
    ASIM_LOAD_GL(EnableVertexAttribArray,"glEnableVertexAttribArray");
    ASIM_LOAD_GL(FramebufferTexture2D,   "glFramebufferTexture2D");
    ASIM_LOAD_GL(GenBuffers,             "glGenBuffers");
    ASIM_LOAD_GL(GenFramebuffers,        "glGenFramebuffers");
    ASIM_LOAD_GL(GenTextures,            "glGenTextures");
    ASIM_LOAD_GL(GenVertexArrays,        "glGenVertexArrays");
    ASIM_LOAD_GL(GetIntegerv,            "glGetIntegerv");
    ASIM_LOAD_GL(GetProgramInfoLog,      "glGetProgramInfoLog");
    ASIM_LOAD_GL(GetProgramiv,           "glGetProgramiv");
    ASIM_LOAD_GL(GetShaderInfoLog,       "glGetShaderInfoLog");
    ASIM_LOAD_GL(GetShaderiv,            "glGetShaderiv");
    ASIM_LOAD_GL(GetUniformLocation,     "glGetUniformLocation");
    ASIM_LOAD_GL(IsEnabled,              "glIsEnabled");
    ASIM_LOAD_GL(LinkProgram,            "glLinkProgram");
    ASIM_LOAD_GL(ReadPixels,             "glReadPixels");
    ASIM_LOAD_GL(ShaderSource,           "glShaderSource");
    ASIM_LOAD_GL(TexImage2D,             "glTexImage2D");
    ASIM_LOAD_GL(TexParameteri,          "glTexParameteri");
    ASIM_LOAD_GL(TexSubImage2D,          "glTexSubImage2D");
    ASIM_LOAD_GL(Uniform1f,              "glUniform1f");
    ASIM_LOAD_GL(Uniform1i,              "glUniform1i");
    ASIM_LOAD_GL(Uniform2fv,             "glUniform2fv");
    ASIM_LOAD_GL(Uniform3fv,             "glUniform3fv");
    ASIM_LOAD_GL(Uniform4fv,             "glUniform4fv");
    ASIM_LOAD_GL(UseProgram,             "glUseProgram");
    ASIM_LOAD_GL(VertexAttribPointer,    "glVertexAttribPointer");
    ASIM_LOAD_GL(Viewport,               "glViewport");

#undef ASIM_LOAD_GL
    return true;
}

#endif /* __EMSCRIPTEN__ */

#ifdef __EMSCRIPTEN__
#define GL_CALL(gpu, fn) ((void)(gpu), gl##fn)
#else
#define GL_CALL(gpu, fn) ((gpu)->gl.fn)
#endif

/* ============================================================================
 * GPU Solver Internal Structures
 * ============================================================================ */

typedef enum AsimTexFmt {
    ASIM_FMT_NONE    = 0,
    ASIM_FMT_RGBA8   = 1,
    ASIM_FMT_RGBA16F = 2,
    ASIM_FMT_RGBA32F = 3,
    ASIM_FMT_R32F    = 4
} AsimTexFmt;

typedef struct AsimGpuRt {
    GLuint fbo;
    GLuint tex;
    int w;
    int h;
    AsimTexFmt fmt;
} AsimGpuRt;

typedef struct AsimGlSavedState {
    GLint draw_fbo;
    GLint read_fbo;
    GLint viewport[4];
    GLint program;
    GLint vao;
    GLint active_tex;
    GLboolean blend;
    GLboolean depth_test;
    GLboolean scissor_test;
} AsimGlSavedState;

struct AsimGpu {
#ifndef __EMSCRIPTEN__
    AsimGlFuncs gl;
#endif
    bool ready;
    bool synced;
    bool enable_rgba8_pack;
    bool enable_buoyancy_probe;
    AsimTexFmt float_format;
    AsimTexFmt scalar_format;

    int nx;
    int ny;
    int mg_levels;
    int mg_w[ASIM_GPU_MAX_MG];
    int mg_h[ASIM_GPU_MAX_MG];

    AsimGpuRt vel_rt[2];
    AsimGpuRt dens_rt[2];
    AsimGpuRt mg_p_rt[ASIM_GPU_MAX_MG][2];
    AsimGpuRt mg_rhs_rt[ASIM_GPU_MAX_MG];
    AsimGpuRt out_raw_rt;
    AsimGpuRt probe_rt;

    GLuint solid_tex;
    uint8_t *solid_buf;
    int solid_buf_cap;

    int vel_slot;
    int dens_slot;
    int mg_p_slot[ASIM_GPU_MAX_MG];
    int frame_index;
    int warmup_frames;

    bool has_last_grav;
    bool last_grav_is_point;
    float last_grav_gx;
    float last_grav_gy;
    float last_grav_mag;

    GLuint fs_vao;
    GLuint fs_vbo;

    uint8_t probe_rgba[ASIM_GPU_PROBE_W * ASIM_GPU_PROBE_H * 4];
    bool probe_valid;
    float probe_timer;
#ifdef __EMSCRIPTEN__
    GLuint pbo_ids[2];
    GLsync pbo_fences[2];
    int pbo_write_idx;
#endif

    GLuint sh_inject;
    GLuint sh_forces;
    GLuint sh_extrap;
    GLuint sh_advect_vel;
    GLuint sh_advect_dens;
    GLuint sh_sharpen;
    GLuint sh_div;
    GLuint sh_mg_smooth;
    GLuint sh_mg_restrict;
    GLuint sh_mg_prolong;
    GLuint sh_project;
    GLuint sh_pack;

    struct {
        GLint tex_solid, sim_size, dt, grav_dir, num_emitters, emitters, num_drains, drains, pour;
    } loc_inject;

    struct {
        GLint tex_dens, tex_solid, sim_size, dt, gravity, grav_point, visc_damp;
        GLint max_speed, solid_vel_scale, num_stirs, stir_pos, stir_vel, pour_pos, pour_vel;
        GLint num_emitters, emit_pos, emit_vel, num_drains, drains;
    } loc_forces;

    struct {
        GLint tex_dens, tex_solid, sim_size, pass;
    } loc_extrap;

    struct {
        GLint tex_dens, tex_solid, sim_size, dt, max_speed, solid_vel_scale;
    } loc_advect_vel;

    struct {
        GLint tex_vel, tex_solid, sim_size, dt, axis;
    } loc_advect_dens;

    struct {
        GLint tex_solid, sim_size, gamma, eps;
    } loc_sharpen;

    struct {
        GLint tex_dens, tex_solid, sim_size, dt, solid_vel_scale;
    } loc_div;

    struct {
        GLint tex_rhs, level_size, omega, lcp;
    } loc_mg_smooth;

    struct {
        GLint tex_rhs, fine_size, coarse_size;
    } loc_mg_restrict;

    struct {
        GLint tex_coarse, tex_rhs, fine_size, coarse_size;
    } loc_mg_prolong;

    struct {
        GLint tex_press, tex_dens, tex_solid, sim_size, max_speed, solid_vel_scale;
    } loc_project;

    struct {
        GLint tex_vel, tex_press, sim_size, viz_mode, speed_scale;
    } loc_pack;

    double last_step_ms;
    char last_error[256];
};

static void set_error(AsimGpu *gpu, const char *msg)
{
    if (!gpu || !msg) return;
    snprintf(gpu->last_error, sizeof(gpu->last_error), "%s", msg);
}

static void save_gl_state(const AsimGpu *gpu, AsimGlSavedState *st)
{
    GL_CALL(gpu, GetIntegerv)(GL_DRAW_FRAMEBUFFER_BINDING, &st->draw_fbo);
    GL_CALL(gpu, GetIntegerv)(GL_READ_FRAMEBUFFER_BINDING, &st->read_fbo);
    GL_CALL(gpu, GetIntegerv)(GL_VIEWPORT, st->viewport);
    GL_CALL(gpu, GetIntegerv)(GL_CURRENT_PROGRAM, &st->program);
    GL_CALL(gpu, GetIntegerv)(GL_VERTEX_ARRAY_BINDING, &st->vao);
    GL_CALL(gpu, GetIntegerv)(GL_ACTIVE_TEXTURE, &st->active_tex);
    st->blend = GL_CALL(gpu, IsEnabled)(GL_BLEND);
    st->depth_test = GL_CALL(gpu, IsEnabled)(GL_DEPTH_TEST);
    st->scissor_test = GL_CALL(gpu, IsEnabled)(GL_SCISSOR_TEST);
}

static void restore_gl_state(const AsimGpu *gpu, const AsimGlSavedState *st)
{
    GL_CALL(gpu, BindFramebuffer)(GL_DRAW_FRAMEBUFFER, (GLuint)st->draw_fbo);
    GL_CALL(gpu, BindFramebuffer)(GL_READ_FRAMEBUFFER, (GLuint)st->read_fbo);
    GL_CALL(gpu, Viewport)(st->viewport[0], st->viewport[1], st->viewport[2], st->viewport[3]);
    GL_CALL(gpu, UseProgram)((GLuint)st->program);
    GL_CALL(gpu, BindVertexArray)((GLuint)st->vao);
    GL_CALL(gpu, ActiveTexture)((GLenum)st->active_tex);
    if (st->blend) GL_CALL(gpu, Enable)(GL_BLEND); else GL_CALL(gpu, Disable)(GL_BLEND);
    if (st->depth_test) GL_CALL(gpu, Enable)(GL_DEPTH_TEST); else GL_CALL(gpu, Disable)(GL_DEPTH_TEST);
    if (st->scissor_test) GL_CALL(gpu, Enable)(GL_SCISSOR_TEST); else GL_CALL(gpu, Disable)(GL_SCISSOR_TEST);
}

static void fmt_to_gl(AsimTexFmt fmt, GLint *internal_fmt, GLenum *gl_fmt, GLenum *gl_type)
{
    switch (fmt) {
        case ASIM_FMT_RGBA16F:
            *internal_fmt = GL_RGBA16F;
            *gl_fmt = GL_RGBA;
            *gl_type = GL_HALF_FLOAT;
            break;
        case ASIM_FMT_RGBA32F:
            *internal_fmt = GL_RGBA32F;
            *gl_fmt = GL_RGBA;
            *gl_type = GL_FLOAT;
            break;
        case ASIM_FMT_R32F:
            *internal_fmt = GL_R32F;
            *gl_fmt = GL_RED;
            *gl_type = GL_FLOAT;
            break;
        case ASIM_FMT_RGBA8:
        default:
            *internal_fmt = GL_RGBA8;
            *gl_fmt = GL_RGBA;
            *gl_type = GL_UNSIGNED_BYTE;
            break;
    }
}

static GLuint compile_shader(AsimGpu *gpu, GLenum type, const char *src, const char *label)
{
    GLuint sh = GL_CALL(gpu, CreateShader)(type);
    if (sh == 0) return 0;
    GL_CALL(gpu, ShaderSource)(sh, 1, &src, NULL);
    GL_CALL(gpu, CompileShader)(sh);
    GLint ok = 0;
    GL_CALL(gpu, GetShaderiv)(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[192] = { 0 };
        GL_CALL(gpu, GetShaderInfoLog)(sh, (GLsizei)sizeof(log) - 1, NULL, log);
        snprintf(gpu->last_error, sizeof(gpu->last_error),
                 "Shader compile failed (%s): %s", label, log);
        GL_CALL(gpu, DeleteShader)(sh);
        return 0;
    }
    return sh;
}

static GLuint load_gpu_frag_program(AsimGpu *gpu, const char *body_src, size_t body_len,
                                    const char *label)
{
#ifdef __EMSCRIPTEN__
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
        "#version 330 core\n"
        "layout(location = 0) in vec2 vertexPosition;\n"
        "out vec2 fragTexCoord;\n"
        "out vec4 fragColor;\n"
        "void main() {\n"
        "    gl_Position = vec4(vertexPosition, 0.0, 1.0);\n"
        "    fragTexCoord = vertexPosition * 0.5 + vec2(0.5);\n"
        "    fragColor = vec4(1.0);\n"
        "}\n";
    static const char k_header[] = "#version 330 core\n";
#endif

    const size_t hdr_len = sizeof(k_header) - 1;
    char *full_fs = (char *)malloc(hdr_len + body_len + 1);
    if (!full_fs) {
        set_error(gpu, "Out of memory allocating shader source");
        return 0;
    }
    memcpy(full_fs, k_header, hdr_len);
    memcpy(full_fs + hdr_len, body_src, body_len + 1);

    GLuint vs = compile_shader(gpu, GL_VERTEX_SHADER, k_vs, "vs");
    GLuint fs = compile_shader(gpu, GL_FRAGMENT_SHADER, full_fs, label);
    free(full_fs);

    if (vs == 0 || fs == 0) {
        if (vs) GL_CALL(gpu, DeleteShader)(vs);
        if (fs) GL_CALL(gpu, DeleteShader)(fs);
        return 0;
    }

    GLuint prog = GL_CALL(gpu, CreateProgram)();
    GL_CALL(gpu, AttachShader)(prog, vs);
    GL_CALL(gpu, AttachShader)(prog, fs);
    GL_CALL(gpu, LinkProgram)(prog);
    GL_CALL(gpu, DeleteShader)(vs);
    GL_CALL(gpu, DeleteShader)(fs);

    GLint ok = 0;
    GL_CALL(gpu, GetProgramiv)(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[192] = { 0 };
        GL_CALL(gpu, GetProgramInfoLog)(prog, (GLsizei)sizeof(log) - 1, NULL, log);
        snprintf(gpu->last_error, sizeof(gpu->last_error),
                 "Program link failed (%s): %s", label, log);
        GL_CALL(gpu, DeleteProgram)(prog);
        return 0;
    }
    return prog;
}

static GLint get_array_loc(const AsimGpu *gpu, GLuint prog, const char *base, const char *elem0)
{
    GLint loc = GL_CALL(gpu, GetUniformLocation)(prog, base);
    if (loc < 0) loc = GL_CALL(gpu, GetUniformLocation)(prog, elem0);
    return loc;
}

static AsimGpuRt create_custom_rt(const AsimGpu *gpu, int w, int h, AsimTexFmt fmt, GLint filter)
{
    AsimGpuRt rt;
    memset(&rt, 0, sizeof(rt));

    GLint ifmt = 0;
    GLenum gfmt = 0, gtype = 0;
    fmt_to_gl(fmt, &ifmt, &gfmt, &gtype);

    GLuint tex = 0;
    GL_CALL(gpu, GenTextures)(1, &tex);
    if (tex == 0) return rt;

    GL_CALL(gpu, ActiveTexture)(GL_TEXTURE0);
    GL_CALL(gpu, BindTexture)(GL_TEXTURE_2D, tex);
    GL_CALL(gpu, TexImage2D)(GL_TEXTURE_2D, 0, ifmt, w, h, 0, gfmt, gtype, NULL);
    GL_CALL(gpu, TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    GL_CALL(gpu, TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    GL_CALL(gpu, TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    GL_CALL(gpu, TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    GL_CALL(gpu, BindTexture)(GL_TEXTURE_2D, 0);

    GLuint fbo = 0;
    GL_CALL(gpu, GenFramebuffers)(1, &fbo);
    if (fbo == 0) {
        GL_CALL(gpu, DeleteTextures)(1, &tex);
        return rt;
    }

    GL_CALL(gpu, BindFramebuffer)(GL_FRAMEBUFFER, fbo);
    GL_CALL(gpu, FramebufferTexture2D)(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    const GLenum status = GL_CALL(gpu, CheckFramebufferStatus)(GL_FRAMEBUFFER);
    GL_CALL(gpu, BindFramebuffer)(GL_FRAMEBUFFER, 0);

    if (status != GL_FRAMEBUFFER_COMPLETE) {
        GL_CALL(gpu, DeleteTextures)(1, &tex);
        GL_CALL(gpu, DeleteFramebuffers)(1, &fbo);
        return rt;
    }

    rt.fbo = fbo;
    rt.tex = tex;
    rt.w = w;
    rt.h = h;
    rt.fmt = fmt;
    return rt;
}

static void destroy_custom_rt(const AsimGpu *gpu, AsimGpuRt *rt)
{
    if (!rt) return;
    if (rt->tex != 0) {
        GL_CALL(gpu, DeleteTextures)(1, &rt->tex);
        rt->tex = 0;
    }
    if (rt->fbo != 0) {
        GL_CALL(gpu, DeleteFramebuffers)(1, &rt->fbo);
        rt->fbo = 0;
    }
    rt->w = 0;
    rt->h = 0;
    rt->fmt = ASIM_FMT_NONE;
}

static void clear_rt_zero(const AsimGpu *gpu, AsimGpuRt rt)
{
    if (rt.fbo == 0) return;
    GL_CALL(gpu, BindFramebuffer)(GL_FRAMEBUFFER, rt.fbo);
    GL_CALL(gpu, Viewport)(0, 0, rt.w, rt.h);
    GL_CALL(gpu, ClearColor)(0.0f, 0.0f, 0.0f, 0.0f);
    GL_CALL(gpu, Clear)(GL_COLOR_BUFFER_BIT);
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
        return (uint16_t)(sign | 0x7BFFu);
    }
    return (uint16_t)(sign | ((uint32_t)exp << 10) | ((mant + 0x00001000u) >> 13));
}

static void upload_scalar_tex(const AsimGpu *gpu, AsimGpuRt rt, const float *r_floats)
{
    const int n = rt.w * rt.h;
    GL_CALL(gpu, ActiveTexture)(GL_TEXTURE0);
    GL_CALL(gpu, BindTexture)(GL_TEXTURE_2D, rt.tex);

    if (rt.fmt == ASIM_FMT_R32F) {
        GL_CALL(gpu, TexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, rt.w, rt.h,
                                    GL_RED, GL_FLOAT, r_floats);
    } else if (rt.fmt == ASIM_FMT_RGBA32F) {
        float *rgba = (float *)calloc((size_t)n * 4u, sizeof(float));
        if (rgba) {
            for (int i = 0; i < n; i++) rgba[i * 4 + 0] = r_floats[i];
            GL_CALL(gpu, TexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, rt.w, rt.h,
                                        GL_RGBA, GL_FLOAT, rgba);
            free(rgba);
        }
    } else {
        uint16_t *half = (uint16_t *)calloc((size_t)n * 4u, sizeof(uint16_t));
        if (half) {
            for (int i = 0; i < n; i++) half[i * 4 + 0] = float_to_f16(r_floats[i]);
            GL_CALL(gpu, TexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, rt.w, rt.h,
                                        GL_RGBA, GL_HALF_FLOAT, half);
            free(half);
        }
    }
    GL_CALL(gpu, BindTexture)(GL_TEXTURE_2D, 0);
}

static void upload_float_tex(const AsimGpu *gpu, AsimGpuRt rt, const float *rgba_floats)
{
    const int count = rt.w * rt.h * 4;
    GL_CALL(gpu, ActiveTexture)(GL_TEXTURE0);
    GL_CALL(gpu, BindTexture)(GL_TEXTURE_2D, rt.tex);

    if (rt.fmt == ASIM_FMT_RGBA16F) {
        uint16_t *half = (uint16_t *)malloc((size_t)count * sizeof(uint16_t));
        if (half) {
            for (int i = 0; i < count; i++) half[i] = float_to_f16(rgba_floats[i]);
            GL_CALL(gpu, TexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, rt.w, rt.h,
                                        GL_RGBA, GL_HALF_FLOAT, half);
            free(half);
        }
    } else {
        GL_CALL(gpu, TexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, rt.w, rt.h,
                                    GL_RGBA, GL_FLOAT, rgba_floats);
    }
    GL_CALL(gpu, BindTexture)(GL_TEXTURE_2D, 0);
}

typedef struct GpuPassCtx {
    const AsimGpu *gpu;
    AsimGlSavedState saved;
    GLuint cur_shader;
    GLuint cur_fbo;
    int cur_vp_w;
    int cur_vp_h;
    GLuint cur_tex[4];
} GpuPassCtx;

static void gpu_begin_passes(GpuPassCtx *ctx, const AsimGpu *gpu)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->gpu = gpu;
    save_gl_state(gpu, &ctx->saved);
    GL_CALL(gpu, Disable)(GL_BLEND);
    GL_CALL(gpu, Disable)(GL_DEPTH_TEST);
    GL_CALL(gpu, Disable)(GL_SCISSOR_TEST);
    GL_CALL(gpu, BindVertexArray)(gpu->fs_vao);
}

static void gpu_pass_shader(GpuPassCtx *ctx, GLuint sh_id)
{
    if (ctx->cur_shader != sh_id) {
        GL_CALL(ctx->gpu, UseProgram)(sh_id);
        ctx->cur_shader = sh_id;
    }
}

static void gpu_pass_draw(GpuPassCtx *ctx, AsimGpuRt dst,
                          GLuint t0, GLuint t1, GLuint t2, GLuint t3)
{
    const AsimGpu *gpu = ctx->gpu;
    const GLuint want[4] = { t0, t1, t2, t3 };
    const GLuint dst_tex = dst.tex;

    /* Prevent WebGL2 FBO-sampler feedback loops */
    for (int u = 0; u < 4; u++) {
        const GLuint tid = want[u];
        if (tid == 0 && ctx->cur_tex[u] == dst_tex) {
            GL_CALL(gpu, ActiveTexture)(GL_TEXTURE0 + (GLenum)u);
            GL_CALL(gpu, BindTexture)(GL_TEXTURE_2D, 0);
            ctx->cur_tex[u] = 0;
        } else if (tid != 0 && ctx->cur_tex[u] != tid) {
            GL_CALL(gpu, ActiveTexture)(GL_TEXTURE0 + (GLenum)u);
            GL_CALL(gpu, BindTexture)(GL_TEXTURE_2D, tid);
            ctx->cur_tex[u] = tid;
        }
    }

    if (ctx->cur_fbo != dst.fbo) {
        GL_CALL(gpu, BindFramebuffer)(GL_FRAMEBUFFER, dst.fbo);
        ctx->cur_fbo = dst.fbo;
    }
    if (ctx->cur_vp_w != dst.w || ctx->cur_vp_h != dst.h) {
        GL_CALL(gpu, Viewport)(0, 0, dst.w, dst.h);
        ctx->cur_vp_w = dst.w;
        ctx->cur_vp_h = dst.h;
    }

    GL_CALL(gpu, DrawArrays)(GL_TRIANGLES, 0, 3);
}

static void gpu_end_passes(GpuPassCtx *ctx)
{
    const AsimGpu *gpu = ctx->gpu;
    for (int u = 3; u >= 0; u--) {
        if (ctx->cur_tex[u] != 0) {
            GL_CALL(gpu, ActiveTexture)(GL_TEXTURE0 + (GLenum)u);
            GL_CALL(gpu, BindTexture)(GL_TEXTURE_2D, 0);
            ctx->cur_tex[u] = 0;
        }
    }
    restore_gl_state(gpu, &ctx->saved);
}

static inline void set_u_int(const AsimGpu *gpu, GLint loc, int v)
{
    if (loc >= 0) GL_CALL(gpu, Uniform1i)(loc, v);
}

static inline void set_u_float(const AsimGpu *gpu, GLint loc, float v)
{
    if (loc >= 0) GL_CALL(gpu, Uniform1f)(loc, v);
}

static inline void set_u_vec2(const AsimGpu *gpu, GLint loc, const float v[2])
{
    if (loc >= 0) GL_CALL(gpu, Uniform2fv)(loc, 1, v);
}

static inline void set_u_vec3(const AsimGpu *gpu, GLint loc, const float v[3])
{
    if (loc >= 0) GL_CALL(gpu, Uniform3fv)(loc, 1, v);
}

static inline void set_u_vec4(const AsimGpu *gpu, GLint loc, const float v[4])
{
    if (loc >= 0) GL_CALL(gpu, Uniform4fv)(loc, 1, v);
}

static inline void set_u_vec2_arr(const AsimGpu *gpu, GLint loc, const float *v, int count)
{
    if (loc >= 0 && count > 0) GL_CALL(gpu, Uniform2fv)(loc, count, v);
}

static inline void set_u_vec4_arr(const AsimGpu *gpu, GLint loc, const float *v, int count)
{
    if (loc >= 0 && count > 0) GL_CALL(gpu, Uniform4fv)(loc, count, v);
}

static void bind_static_sampler_units(const AsimGpu *gpu, GLuint prog,
                                      GLint loc1, GLint loc2, GLint loc3)
{
    GL_CALL(gpu, UseProgram)(prog);
    const GLint loc0 = GL_CALL(gpu, GetUniformLocation)(prog, "texture0");
    if (loc0 >= 0) GL_CALL(gpu, Uniform1i)(loc0, 0);
    if (loc1 >= 0) GL_CALL(gpu, Uniform1i)(loc1, 1);
    if (loc2 >= 0) GL_CALL(gpu, Uniform1i)(loc2, 2);
    if (loc3 >= 0) GL_CALL(gpu, Uniform1i)(loc3, 3);
}

static void sync_sim_size_uniforms(const AsimGpu *gpu)
{
    const float sim_v[2] = { (float)gpu->nx, (float)gpu->ny };
    const struct { GLuint id; GLint loc; } k_list[] = {
        { gpu->sh_inject,      gpu->loc_inject.sim_size      },
        { gpu->sh_forces,      gpu->loc_forces.sim_size      },
        { gpu->sh_extrap,      gpu->loc_extrap.sim_size      },
        { gpu->sh_advect_vel,  gpu->loc_advect_vel.sim_size  },
        { gpu->sh_advect_dens, gpu->loc_advect_dens.sim_size },
        { gpu->sh_sharpen,     gpu->loc_sharpen.sim_size     },
        { gpu->sh_div,         gpu->loc_div.sim_size         },
        { gpu->sh_project,     gpu->loc_project.sim_size     },
        { gpu->sh_pack,        gpu->loc_pack.sim_size        },
    };
    for (size_t i = 0; i < sizeof(k_list) / sizeof(k_list[0]); i++) {
        if (k_list[i].id != 0 && k_list[i].loc >= 0) {
            GL_CALL(gpu, UseProgram)(k_list[i].id);
            GL_CALL(gpu, Uniform2fv)(k_list[i].loc, 1, sim_v);
        }
    }
}

static void unload_grid_resources(AsimGpu *gpu)
{
    for (int s = 0; s < 2; s++) {
        destroy_custom_rt(gpu, &gpu->vel_rt[s]);
        destroy_custom_rt(gpu, &gpu->dens_rt[s]);
    }
    for (int l = 0; l < ASIM_GPU_MAX_MG; l++) {
        destroy_custom_rt(gpu, &gpu->mg_p_rt[l][0]);
        destroy_custom_rt(gpu, &gpu->mg_p_rt[l][1]);
        destroy_custom_rt(gpu, &gpu->mg_rhs_rt[l]);
        gpu->mg_w[l] = 0;
        gpu->mg_h[l] = 0;
    }
    destroy_custom_rt(gpu, &gpu->out_raw_rt);
    if (gpu->solid_tex != 0) {
        GL_CALL(gpu, DeleteTextures)(1, &gpu->solid_tex);
        gpu->solid_tex = 0;
    }
    gpu->nx = 0;
    gpu->ny = 0;
    gpu->mg_levels = 0;
    gpu->synced = false;
}

static bool ensure_grid_resources(AsimGpu *gpu, int nx, int ny)
{
    if (gpu->nx == nx && gpu->ny == ny && gpu->vel_rt[0].fbo != 0) {
        return true;
    }

    AsimGlSavedState st;
    save_gl_state(gpu, &st);

    unload_grid_resources(gpu);

    const AsimTexFmt fmt = gpu->float_format;
    const AsimTexFmt sfmt = gpu->scalar_format;
    for (int s = 0; s < 2; s++) {
        gpu->vel_rt[s] = create_custom_rt(gpu, nx, ny, fmt, GL_LINEAR);
        gpu->dens_rt[s] = create_custom_rt(gpu, nx, ny, sfmt, GL_NEAREST);
        if (gpu->vel_rt[s].fbo == 0 || gpu->dens_rt[s].fbo == 0) {
            set_error(gpu, "Failed to create GPU velocity/density FBOs");
            unload_grid_resources(gpu);
            restore_gl_state(gpu, &st);
            return false;
        }
    }

    int levels = 0;
    int lw = nx;
    int lh = ny;
    for (int l = 0; l < ASIM_GPU_MAX_MG; l++) {
        if (l > 0 && (lw < 16 || lh < 8)) break;
        gpu->mg_w[l] = lw;
        gpu->mg_h[l] = lh;
        gpu->mg_p_rt[l][0] = create_custom_rt(gpu, lw, lh, sfmt, GL_NEAREST);
        gpu->mg_p_rt[l][1] = create_custom_rt(gpu, lw, lh, sfmt, GL_NEAREST);
        gpu->mg_rhs_rt[l] = create_custom_rt(gpu, lw, lh, fmt, GL_NEAREST);
        if (gpu->mg_p_rt[l][0].fbo == 0 || gpu->mg_p_rt[l][1].fbo == 0 || gpu->mg_rhs_rt[l].fbo == 0) {
            set_error(gpu, "Failed to create GPU multigrid FBOs");
            unload_grid_resources(gpu);
            restore_gl_state(gpu, &st);
            return false;
        }
        clear_rt_zero(gpu, gpu->mg_p_rt[l][0]);
        clear_rt_zero(gpu, gpu->mg_p_rt[l][1]);
        clear_rt_zero(gpu, gpu->mg_rhs_rt[l]);
        gpu->mg_p_slot[l] = 0;
        levels++;
        lw = (lw + 1) / 2;
        lh = (lh + 1) / 2;
    }
    gpu->mg_levels = levels;

    if (gpu->enable_rgba8_pack || gpu->enable_buoyancy_probe) {
        gpu->out_raw_rt = create_custom_rt(gpu, nx, ny, ASIM_FMT_RGBA8, GL_LINEAR);
        if (gpu->out_raw_rt.fbo == 0) {
            set_error(gpu, "Failed to create GPU RGBA8 pack FBO");
            unload_grid_resources(gpu);
            restore_gl_state(gpu, &st);
            return false;
        }
    }

    const int n_cells = nx * ny;
    if (n_cells > gpu->solid_buf_cap) {
        uint8_t *nb = (uint8_t *)realloc(gpu->solid_buf, (size_t)n_cells * 4u);
        if (!nb) {
            set_error(gpu, "Out of memory allocating solid upload buffer");
            unload_grid_resources(gpu);
            restore_gl_state(gpu, &st);
            return false;
        }
        gpu->solid_buf = nb;
        gpu->solid_buf_cap = n_cells;
    }

    for (int i = 0; i < n_cells; i++) {
        gpu->solid_buf[i * 4 + 0] = 255u;
        gpu->solid_buf[i * 4 + 1] = 128u;
        gpu->solid_buf[i * 4 + 2] = 128u;
        gpu->solid_buf[i * 4 + 3] = 0u;
    }

    GL_CALL(gpu, GenTextures)(1, &gpu->solid_tex);
    GL_CALL(gpu, ActiveTexture)(GL_TEXTURE0);
    GL_CALL(gpu, BindTexture)(GL_TEXTURE_2D, gpu->solid_tex);
    GL_CALL(gpu, TexImage2D)(GL_TEXTURE_2D, 0, GL_RGBA8, nx, ny, 0,
                             GL_RGBA, GL_UNSIGNED_BYTE, gpu->solid_buf);
    GL_CALL(gpu, TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    GL_CALL(gpu, TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    GL_CALL(gpu, TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    GL_CALL(gpu, TexParameteri)(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    GL_CALL(gpu, BindTexture)(GL_TEXTURE_2D, 0);

    gpu->nx = nx;
    gpu->ny = ny;
    gpu->vel_slot = 0;
    gpu->dens_slot = 0;
    gpu->warmup_frames = 3;
    sync_sim_size_uniforms(gpu);

    restore_gl_state(gpu, &st);
    return true;
}

static void upload_solid_texture(AsimGpu *gpu, const AsimSim *sim)
{
    if (!gpu || !sim || gpu->solid_tex == 0) return;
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

    AsimGlSavedState st;
    save_gl_state(gpu, &st);
    GL_CALL(gpu, ActiveTexture)(GL_TEXTURE0);
    GL_CALL(gpu, BindTexture)(GL_TEXTURE_2D, gpu->solid_tex);
    GL_CALL(gpu, TexSubImage2D)(GL_TEXTURE_2D, 0, 0, 0, nx, ny,
                                GL_RGBA, GL_UNSIGNED_BYTE, gpu->solid_buf);
    GL_CALL(gpu, BindTexture)(GL_TEXTURE_2D, 0);
    restore_gl_state(gpu, &st);
}

static void pack_output_field_ctx(GpuPassCtx *ctx, AsimGpu *gpu, int viz_mode)
{
    if (gpu->out_raw_rt.fbo == 0 || gpu->sh_pack == 0) return;
    const float char_dim = fmaxf((float)gpu->nx, (float)gpu->ny);
    const float speed_scale = 1.0f / fmaxf(14.0f, char_dim * 0.26f);

    gpu_pass_shader(ctx, gpu->sh_pack);
    set_u_int(gpu, gpu->loc_pack.viz_mode, viz_mode);
    set_u_float(gpu, gpu->loc_pack.speed_scale, speed_scale);

    gpu_pass_draw(ctx, gpu->out_raw_rt,
                  gpu->dens_rt[gpu->dens_slot].tex,
                  gpu->vel_rt[gpu->vel_slot].tex,
                  gpu->mg_p_rt[0][gpu->mg_p_slot[0]].tex,
                  0);
}

static void pack_output_field(AsimGpu *gpu, int viz_mode)
{
    if (gpu->out_raw_rt.fbo == 0 || gpu->sh_pack == 0) return;
    GpuPassCtx ctx;
    gpu_begin_passes(&ctx, gpu);
    pack_output_field_ctx(&ctx, gpu, viz_mode);
    gpu_end_passes(&ctx);
}

static void refresh_buoyancy_probe_internal(AsimGpu *gpu, bool force_sync)
{
    if (!gpu || gpu->probe_rt.fbo == 0 || gpu->out_raw_rt.fbo == 0) return;

    AsimGlSavedState st;
    save_gl_state(gpu, &st);
    GL_CALL(gpu, Disable)(GL_SCISSOR_TEST);

    /* Hardware GL_LINEAR downsample of out_raw_rt into 64x32 probe_rt (preserving Y orientation) */
    GL_CALL(gpu, BindFramebuffer)(GL_READ_FRAMEBUFFER, gpu->out_raw_rt.fbo);
    GL_CALL(gpu, BindFramebuffer)(GL_DRAW_FRAMEBUFFER, gpu->probe_rt.fbo);
    GL_CALL(gpu, BlitFramebuffer)(0, 0, gpu->out_raw_rt.w, gpu->out_raw_rt.h,
                                  0, 0, ASIM_GPU_PROBE_W, ASIM_GPU_PROBE_H,
                                  GL_COLOR_BUFFER_BIT, GL_LINEAR);

#ifdef __EMSCRIPTEN__
    const size_t nbytes = (size_t)ASIM_GPU_PROBE_W * (size_t)ASIM_GPU_PROBE_H * 4u;
    if (force_sync) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, gpu->probe_rt.fbo);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glReadPixels(0, 0, ASIM_GPU_PROBE_W, ASIM_GPU_PROBE_H,
                     GL_RGBA, GL_UNSIGNED_BYTE, gpu->probe_rgba);
        gpu->probe_valid = true;
        restore_gl_state(gpu, &st);
        return;
    }

    if (gpu->pbo_ids[0] != 0) {
        const int read_idx = 1 - gpu->pbo_write_idx;
        if (gpu->pbo_fences[read_idx] != NULL) {
            const GLenum status = glClientWaitSync(gpu->pbo_fences[read_idx], 0, 0);
            if (status == GL_ALREADY_SIGNALED || status == GL_CONDITION_SATISFIED) {
                glBindBuffer(GL_PIXEL_PACK_BUFFER, gpu->pbo_ids[read_idx]);
                glGetBufferSubData(GL_PIXEL_PACK_BUFFER, 0, (GLsizeiptr)nbytes, gpu->probe_rgba);
                glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
                glDeleteSync(gpu->pbo_fences[read_idx]);
                gpu->pbo_fences[read_idx] = NULL;
                gpu->probe_valid = true;
            }
        }

        const int wr = gpu->pbo_write_idx;
        if (gpu->pbo_fences[wr] == NULL) {
            glBindFramebuffer(GL_READ_FRAMEBUFFER, gpu->probe_rt.fbo);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, gpu->pbo_ids[wr]);
            glReadPixels(0, 0, ASIM_GPU_PROBE_W, ASIM_GPU_PROBE_H,
                         GL_RGBA, GL_UNSIGNED_BYTE, 0);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
            gpu->pbo_fences[wr] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
            gpu->pbo_write_idx = 1 - wr;
        }
        restore_gl_state(gpu, &st);
        return;
    }
#else
    (void)force_sync;
#endif

    GL_CALL(gpu, BindFramebuffer)(GL_READ_FRAMEBUFFER, gpu->probe_rt.fbo);
    GL_CALL(gpu, ReadPixels)(0, 0, ASIM_GPU_PROBE_W, ASIM_GPU_PROBE_H,
                             GL_RGBA, GL_UNSIGNED_BYTE, gpu->probe_rgba);
    gpu->probe_valid = true;
    restore_gl_state(gpu, &st);
}

/* ============================================================================
 * Public Lifecycle & Queries
 * ============================================================================ */

AsimGpuConfig asim_gpu_config_default(void)
{
    AsimGpuConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.get_proc_address = NULL;
    cfg.enable_rgba8_pack = true;
    cfg.enable_buoyancy_probe = true;
    return cfg;
}

AsimGpu *asim_gpu_create(const AsimGpuConfig *cfg)
{
    const AsimGpuConfig c = cfg ? *cfg : asim_gpu_config_default();
    AsimGpu *gpu = (AsimGpu *)calloc(1, sizeof(*gpu));
    if (!gpu) return NULL;

    gpu->enable_rgba8_pack = c.enable_rgba8_pack;
    gpu->enable_buoyancy_probe = c.enable_buoyancy_probe;

#ifdef __EMSCRIPTEN__
    {
        EMSCRIPTEN_WEBGL_CONTEXT_HANDLE wctx = emscripten_webgl_get_current_context();
        if (wctx > 0) {
            emscripten_webgl_enable_extension(wctx, "EXT_color_buffer_float");
            emscripten_webgl_enable_extension(wctx, "EXT_color_buffer_half_float");
            emscripten_webgl_enable_extension(wctx, "OES_texture_float_linear");
        }
    }
#else
    if (!load_gl_funcs(&gpu->gl, c.get_proc_address)) {
        set_error(gpu, "Failed to load required OpenGL 3.3 Core functions");
        return gpu;
    }
#endif

    AsimGlSavedState st;
    save_gl_state(gpu, &st);

    /* Probe renderable float FBO format: prefer RGBA16F (2x less VRAM & linearly filterable) */
    AsimTexFmt chosen_fmt = ASIM_FMT_NONE;
    AsimGpuRt probe_f16 = create_custom_rt(gpu, 16, 16, ASIM_FMT_RGBA16F, GL_LINEAR);
    if (probe_f16.fbo != 0) {
        destroy_custom_rt(gpu, &probe_f16);
        chosen_fmt = ASIM_FMT_RGBA16F;
    } else {
        AsimGpuRt probe_f32 = create_custom_rt(gpu, 16, 16, ASIM_FMT_RGBA32F, GL_LINEAR);
        if (probe_f32.fbo != 0) {
            destroy_custom_rt(gpu, &probe_f32);
            chosen_fmt = ASIM_FMT_RGBA32F;
        }
    }

    if (chosen_fmt == ASIM_FMT_NONE) {
        set_error(gpu, "No renderable RGBA16F/RGBA32F framebuffer format available");
        restore_gl_state(gpu, &st);
        return gpu;
    }
    gpu->float_format = chosen_fmt;

    /* Prefer R32F (24-bit mantissa) for dens_rt & mg_p_rt */
    AsimTexFmt chosen_sfmt = ASIM_FMT_NONE;
    AsimGpuRt probe_r32 = create_custom_rt(gpu, 16, 16, ASIM_FMT_R32F, GL_NEAREST);
    if (probe_r32.fbo != 0) {
        destroy_custom_rt(gpu, &probe_r32);
        chosen_sfmt = ASIM_FMT_R32F;
    } else {
        AsimGpuRt probe_f32s = create_custom_rt(gpu, 16, 16, ASIM_FMT_RGBA32F, GL_NEAREST);
        if (probe_f32s.fbo != 0) {
            destroy_custom_rt(gpu, &probe_f32s);
            chosen_sfmt = ASIM_FMT_RGBA32F;
        } else {
            chosen_sfmt = chosen_fmt;
        }
    }
    gpu->scalar_format = chosen_sfmt;

    gpu->sh_inject      = load_gpu_frag_program(gpu, k_gpu_fluid_inject_frag_src,      sizeof(k_gpu_fluid_inject_frag_src) - 1,      "inject");
    gpu->sh_forces      = load_gpu_frag_program(gpu, k_gpu_fluid_forces_frag_src,      sizeof(k_gpu_fluid_forces_frag_src) - 1,      "forces");
    gpu->sh_extrap      = load_gpu_frag_program(gpu, k_gpu_fluid_extrap_frag_src,      sizeof(k_gpu_fluid_extrap_frag_src) - 1,      "extrap");
    gpu->sh_advect_vel  = load_gpu_frag_program(gpu, k_gpu_fluid_advect_vel_frag_src,  sizeof(k_gpu_fluid_advect_vel_frag_src) - 1,  "advect_vel");
    gpu->sh_advect_dens = load_gpu_frag_program(gpu, k_gpu_fluid_advect_dens_frag_src, sizeof(k_gpu_fluid_advect_dens_frag_src) - 1, "advect_dens");
    gpu->sh_sharpen     = load_gpu_frag_program(gpu, k_gpu_fluid_sharpen_frag_src,     sizeof(k_gpu_fluid_sharpen_frag_src) - 1,     "sharpen");
    gpu->sh_div         = load_gpu_frag_program(gpu, k_gpu_fluid_div_frag_src,         sizeof(k_gpu_fluid_div_frag_src) - 1,         "div");
    gpu->sh_mg_smooth   = load_gpu_frag_program(gpu, k_gpu_fluid_mg_smooth_frag_src,   sizeof(k_gpu_fluid_mg_smooth_frag_src) - 1,   "mg_smooth");
    gpu->sh_mg_restrict = load_gpu_frag_program(gpu, k_gpu_fluid_mg_restrict_frag_src, sizeof(k_gpu_fluid_mg_restrict_frag_src) - 1, "mg_restrict");
    gpu->sh_mg_prolong  = load_gpu_frag_program(gpu, k_gpu_fluid_mg_prolong_frag_src,  sizeof(k_gpu_fluid_mg_prolong_frag_src) - 1,  "mg_prolong");
    gpu->sh_project     = load_gpu_frag_program(gpu, k_gpu_fluid_project_frag_src,     sizeof(k_gpu_fluid_project_frag_src) - 1,     "project");
    if (gpu->enable_rgba8_pack || gpu->enable_buoyancy_probe) {
        gpu->sh_pack = load_gpu_frag_program(gpu, k_gpu_fluid_pack_frag_src, sizeof(k_gpu_fluid_pack_frag_src) - 1, "pack");
    }

    if (gpu->sh_inject == 0 || gpu->sh_forces == 0 || gpu->sh_extrap == 0 ||
        gpu->sh_advect_vel == 0 || gpu->sh_advect_dens == 0 || gpu->sh_sharpen == 0 ||
        gpu->sh_div == 0 || gpu->sh_mg_smooth == 0 || gpu->sh_mg_restrict == 0 ||
        gpu->sh_mg_prolong == 0 || gpu->sh_project == 0 ||
        ((gpu->enable_rgba8_pack || gpu->enable_buoyancy_probe) && gpu->sh_pack == 0)) {
        restore_gl_state(gpu, &st);
        return gpu;
    }

    if (gpu->enable_buoyancy_probe) {
        gpu->probe_rt = create_custom_rt(gpu, ASIM_GPU_PROBE_W, ASIM_GPU_PROBE_H,
                                         ASIM_FMT_RGBA8, GL_LINEAR);
        if (gpu->probe_rt.fbo == 0) {
            set_error(gpu, "Failed to create GPU buoyancy probe FBO");
            restore_gl_state(gpu, &st);
            return gpu;
        }
    }

    /* Static fullscreen-triangle VAO/VBO (24 bytes) */
    static const float k_fs_tri[6] = { -1.0f, -1.0f, 3.0f, -1.0f, -1.0f, 3.0f };
    GL_CALL(gpu, GenVertexArrays)(1, &gpu->fs_vao);
    GL_CALL(gpu, GenBuffers)(1, &gpu->fs_vbo);
    if (gpu->fs_vao == 0 || gpu->fs_vbo == 0) {
        set_error(gpu, "Failed to create fullscreen-triangle VAO/VBO");
        restore_gl_state(gpu, &st);
        return gpu;
    }
    GL_CALL(gpu, BindVertexArray)(gpu->fs_vao);
    GL_CALL(gpu, BindBuffer)(GL_ARRAY_BUFFER, gpu->fs_vbo);
    GL_CALL(gpu, BufferData)(GL_ARRAY_BUFFER, (GLsizeiptr)sizeof(k_fs_tri), k_fs_tri, GL_STATIC_DRAW);
    GL_CALL(gpu, VertexAttribPointer)(0, 2, GL_FLOAT, GL_FALSE, 0, NULL);
    GL_CALL(gpu, EnableVertexAttribArray)(0);
    GL_CALL(gpu, BindBuffer)(GL_ARRAY_BUFFER, 0);
    GL_CALL(gpu, BindVertexArray)(0);

#ifdef __EMSCRIPTEN__
    if (gpu->enable_buoyancy_probe) {
        glGenBuffers(2, gpu->pbo_ids);
        const size_t nbytes = (size_t)ASIM_GPU_PROBE_W * (size_t)ASIM_GPU_PROBE_H * 4u;
        for (int i = 0; i < 2; i++) {
            glBindBuffer(GL_PIXEL_PACK_BUFFER, gpu->pbo_ids[i]);
            glBufferData(GL_PIXEL_PACK_BUFFER, (GLsizeiptr)nbytes, NULL, GL_STREAM_READ);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    }
#endif

    /* Cache all uniform locations */
    gpu->loc_inject.tex_solid    = GL_CALL(gpu, GetUniformLocation)(gpu->sh_inject, "u_tex_solid");
    gpu->loc_inject.sim_size     = GL_CALL(gpu, GetUniformLocation)(gpu->sh_inject, "u_sim_size");
    gpu->loc_inject.dt           = GL_CALL(gpu, GetUniformLocation)(gpu->sh_inject, "u_dt");
    gpu->loc_inject.grav_dir     = GL_CALL(gpu, GetUniformLocation)(gpu->sh_inject, "u_grav_dir");
    gpu->loc_inject.num_emitters = GL_CALL(gpu, GetUniformLocation)(gpu->sh_inject, "u_num_emitters");
    gpu->loc_inject.emitters     = get_array_loc(gpu, gpu->sh_inject, "u_emitters", "u_emitters[0]");
    gpu->loc_inject.num_drains   = GL_CALL(gpu, GetUniformLocation)(gpu->sh_inject, "u_num_drains");
    gpu->loc_inject.drains       = get_array_loc(gpu, gpu->sh_inject, "u_drains", "u_drains[0]");
    gpu->loc_inject.pour         = GL_CALL(gpu, GetUniformLocation)(gpu->sh_inject, "u_pour");

    gpu->loc_forces.tex_dens        = GL_CALL(gpu, GetUniformLocation)(gpu->sh_forces, "u_tex_dens");
    gpu->loc_forces.tex_solid       = GL_CALL(gpu, GetUniformLocation)(gpu->sh_forces, "u_tex_solid");
    gpu->loc_forces.sim_size        = GL_CALL(gpu, GetUniformLocation)(gpu->sh_forces, "u_sim_size");
    gpu->loc_forces.dt              = GL_CALL(gpu, GetUniformLocation)(gpu->sh_forces, "u_dt");
    gpu->loc_forces.gravity         = GL_CALL(gpu, GetUniformLocation)(gpu->sh_forces, "u_gravity");
    gpu->loc_forces.grav_point      = GL_CALL(gpu, GetUniformLocation)(gpu->sh_forces, "u_grav_point");
    gpu->loc_forces.visc_damp       = GL_CALL(gpu, GetUniformLocation)(gpu->sh_forces, "u_visc_damp");
    gpu->loc_forces.max_speed       = GL_CALL(gpu, GetUniformLocation)(gpu->sh_forces, "u_max_speed");
    gpu->loc_forces.solid_vel_scale = GL_CALL(gpu, GetUniformLocation)(gpu->sh_forces, "u_solid_vel_scale");
    gpu->loc_forces.num_stirs       = GL_CALL(gpu, GetUniformLocation)(gpu->sh_forces, "u_num_stirs");
    gpu->loc_forces.stir_pos        = get_array_loc(gpu, gpu->sh_forces, "u_stir_pos", "u_stir_pos[0]");
    gpu->loc_forces.stir_vel        = get_array_loc(gpu, gpu->sh_forces, "u_stir_vel", "u_stir_vel[0]");
    gpu->loc_forces.pour_pos        = GL_CALL(gpu, GetUniformLocation)(gpu->sh_forces, "u_pour_pos");
    gpu->loc_forces.pour_vel        = GL_CALL(gpu, GetUniformLocation)(gpu->sh_forces, "u_pour_vel");
    gpu->loc_forces.num_emitters    = GL_CALL(gpu, GetUniformLocation)(gpu->sh_forces, "u_num_emitters");
    gpu->loc_forces.emit_pos        = get_array_loc(gpu, gpu->sh_forces, "u_emit_pos", "u_emit_pos[0]");
    gpu->loc_forces.emit_vel        = get_array_loc(gpu, gpu->sh_forces, "u_emit_vel", "u_emit_vel[0]");
    gpu->loc_forces.num_drains      = GL_CALL(gpu, GetUniformLocation)(gpu->sh_forces, "u_num_drains");
    gpu->loc_forces.drains          = get_array_loc(gpu, gpu->sh_forces, "u_drains", "u_drains[0]");

    gpu->loc_extrap.tex_dens  = GL_CALL(gpu, GetUniformLocation)(gpu->sh_extrap, "u_tex_dens");
    gpu->loc_extrap.tex_solid = GL_CALL(gpu, GetUniformLocation)(gpu->sh_extrap, "u_tex_solid");
    gpu->loc_extrap.sim_size  = GL_CALL(gpu, GetUniformLocation)(gpu->sh_extrap, "u_sim_size");
    gpu->loc_extrap.pass      = GL_CALL(gpu, GetUniformLocation)(gpu->sh_extrap, "u_pass");

    gpu->loc_advect_vel.tex_dens        = GL_CALL(gpu, GetUniformLocation)(gpu->sh_advect_vel, "u_tex_dens");
    gpu->loc_advect_vel.tex_solid       = GL_CALL(gpu, GetUniformLocation)(gpu->sh_advect_vel, "u_tex_solid");
    gpu->loc_advect_vel.sim_size        = GL_CALL(gpu, GetUniformLocation)(gpu->sh_advect_vel, "u_sim_size");
    gpu->loc_advect_vel.dt              = GL_CALL(gpu, GetUniformLocation)(gpu->sh_advect_vel, "u_dt");
    gpu->loc_advect_vel.max_speed       = GL_CALL(gpu, GetUniformLocation)(gpu->sh_advect_vel, "u_max_speed");
    gpu->loc_advect_vel.solid_vel_scale = GL_CALL(gpu, GetUniformLocation)(gpu->sh_advect_vel, "u_solid_vel_scale");

    gpu->loc_advect_dens.tex_vel   = GL_CALL(gpu, GetUniformLocation)(gpu->sh_advect_dens, "u_tex_vel");
    gpu->loc_advect_dens.tex_solid = GL_CALL(gpu, GetUniformLocation)(gpu->sh_advect_dens, "u_tex_solid");
    gpu->loc_advect_dens.sim_size  = GL_CALL(gpu, GetUniformLocation)(gpu->sh_advect_dens, "u_sim_size");
    gpu->loc_advect_dens.dt        = GL_CALL(gpu, GetUniformLocation)(gpu->sh_advect_dens, "u_dt");
    gpu->loc_advect_dens.axis      = GL_CALL(gpu, GetUniformLocation)(gpu->sh_advect_dens, "u_axis");

    gpu->loc_sharpen.tex_solid = GL_CALL(gpu, GetUniformLocation)(gpu->sh_sharpen, "u_tex_solid");
    gpu->loc_sharpen.sim_size  = GL_CALL(gpu, GetUniformLocation)(gpu->sh_sharpen, "u_sim_size");
    gpu->loc_sharpen.gamma     = GL_CALL(gpu, GetUniformLocation)(gpu->sh_sharpen, "u_gamma");
    gpu->loc_sharpen.eps       = GL_CALL(gpu, GetUniformLocation)(gpu->sh_sharpen, "u_eps");

    gpu->loc_div.tex_dens        = GL_CALL(gpu, GetUniformLocation)(gpu->sh_div, "u_tex_dens");
    gpu->loc_div.tex_solid       = GL_CALL(gpu, GetUniformLocation)(gpu->sh_div, "u_tex_solid");
    gpu->loc_div.sim_size        = GL_CALL(gpu, GetUniformLocation)(gpu->sh_div, "u_sim_size");
    gpu->loc_div.dt              = GL_CALL(gpu, GetUniformLocation)(gpu->sh_div, "u_dt");
    gpu->loc_div.solid_vel_scale = GL_CALL(gpu, GetUniformLocation)(gpu->sh_div, "u_solid_vel_scale");

    gpu->loc_mg_smooth.tex_rhs    = GL_CALL(gpu, GetUniformLocation)(gpu->sh_mg_smooth, "u_tex_rhs");
    gpu->loc_mg_smooth.level_size = GL_CALL(gpu, GetUniformLocation)(gpu->sh_mg_smooth, "u_level_size");
    gpu->loc_mg_smooth.omega      = GL_CALL(gpu, GetUniformLocation)(gpu->sh_mg_smooth, "u_omega");
    gpu->loc_mg_smooth.lcp        = GL_CALL(gpu, GetUniformLocation)(gpu->sh_mg_smooth, "u_lcp");

    gpu->loc_mg_restrict.tex_rhs     = GL_CALL(gpu, GetUniformLocation)(gpu->sh_mg_restrict, "u_tex_rhs");
    gpu->loc_mg_restrict.fine_size   = GL_CALL(gpu, GetUniformLocation)(gpu->sh_mg_restrict, "u_fine_size");
    gpu->loc_mg_restrict.coarse_size = GL_CALL(gpu, GetUniformLocation)(gpu->sh_mg_restrict, "u_coarse_size");

    gpu->loc_mg_prolong.tex_coarse  = GL_CALL(gpu, GetUniformLocation)(gpu->sh_mg_prolong, "u_tex_coarse");
    gpu->loc_mg_prolong.tex_rhs     = GL_CALL(gpu, GetUniformLocation)(gpu->sh_mg_prolong, "u_tex_rhs");
    gpu->loc_mg_prolong.fine_size   = GL_CALL(gpu, GetUniformLocation)(gpu->sh_mg_prolong, "u_fine_size");
    gpu->loc_mg_prolong.coarse_size = GL_CALL(gpu, GetUniformLocation)(gpu->sh_mg_prolong, "u_coarse_size");

    gpu->loc_project.tex_press       = GL_CALL(gpu, GetUniformLocation)(gpu->sh_project, "u_tex_press");
    gpu->loc_project.tex_dens        = GL_CALL(gpu, GetUniformLocation)(gpu->sh_project, "u_tex_dens");
    gpu->loc_project.tex_solid       = GL_CALL(gpu, GetUniformLocation)(gpu->sh_project, "u_tex_solid");
    gpu->loc_project.sim_size        = GL_CALL(gpu, GetUniformLocation)(gpu->sh_project, "u_sim_size");
    gpu->loc_project.max_speed       = GL_CALL(gpu, GetUniformLocation)(gpu->sh_project, "u_max_speed");
    gpu->loc_project.solid_vel_scale = GL_CALL(gpu, GetUniformLocation)(gpu->sh_project, "u_solid_vel_scale");

    if (gpu->sh_pack != 0) {
        gpu->loc_pack.tex_vel     = GL_CALL(gpu, GetUniformLocation)(gpu->sh_pack, "u_tex_vel");
        gpu->loc_pack.tex_press   = GL_CALL(gpu, GetUniformLocation)(gpu->sh_pack, "u_tex_press");
        gpu->loc_pack.sim_size    = GL_CALL(gpu, GetUniformLocation)(gpu->sh_pack, "u_sim_size");
        gpu->loc_pack.viz_mode    = GL_CALL(gpu, GetUniformLocation)(gpu->sh_pack, "u_viz_mode");
        gpu->loc_pack.speed_scale = GL_CALL(gpu, GetUniformLocation)(gpu->sh_pack, "u_speed_scale");
    }

    bind_static_sampler_units(gpu, gpu->sh_inject,      gpu->loc_inject.tex_solid, -1, -1);
    bind_static_sampler_units(gpu, gpu->sh_forces,      gpu->loc_forces.tex_dens, gpu->loc_forces.tex_solid, -1);
    bind_static_sampler_units(gpu, gpu->sh_extrap,      gpu->loc_extrap.tex_dens, gpu->loc_extrap.tex_solid, -1);
    bind_static_sampler_units(gpu, gpu->sh_advect_vel,  gpu->loc_advect_vel.tex_dens, gpu->loc_advect_vel.tex_solid, -1);
    bind_static_sampler_units(gpu, gpu->sh_advect_dens, gpu->loc_advect_dens.tex_vel, gpu->loc_advect_dens.tex_solid, -1);
    bind_static_sampler_units(gpu, gpu->sh_sharpen,     gpu->loc_sharpen.tex_solid, -1, -1);
    bind_static_sampler_units(gpu, gpu->sh_div,         gpu->loc_div.tex_dens, gpu->loc_div.tex_solid, -1);
    bind_static_sampler_units(gpu, gpu->sh_mg_smooth,   gpu->loc_mg_smooth.tex_rhs, -1, -1);
    bind_static_sampler_units(gpu, gpu->sh_mg_restrict, gpu->loc_mg_restrict.tex_rhs, -1, -1);
    bind_static_sampler_units(gpu, gpu->sh_mg_prolong,  gpu->loc_mg_prolong.tex_coarse, gpu->loc_mg_prolong.tex_rhs, -1);
    bind_static_sampler_units(gpu, gpu->sh_project,     gpu->loc_project.tex_press, gpu->loc_project.tex_dens, gpu->loc_project.tex_solid);
    if (gpu->sh_pack != 0) {
        bind_static_sampler_units(gpu, gpu->sh_pack,    gpu->loc_pack.tex_vel, gpu->loc_pack.tex_press, -1);
    }

    restore_gl_state(gpu, &st);
    gpu->ready = true;
    return gpu;
}

void asim_gpu_destroy(AsimGpu *gpu)
{
    if (!gpu) return;

#ifndef __EMSCRIPTEN__
    const bool has_gl = (gpu->gl.DeleteTextures != NULL);
#else
    const bool has_gl = true;
#endif

    if (has_gl) {
        unload_grid_resources(gpu);
        destroy_custom_rt(gpu, &gpu->probe_rt);
        if (gpu->fs_vao != 0) GL_CALL(gpu, DeleteVertexArrays)(1, &gpu->fs_vao);
        if (gpu->fs_vbo != 0) GL_CALL(gpu, DeleteBuffers)(1, &gpu->fs_vbo);

#ifdef __EMSCRIPTEN__
        for (int i = 0; i < 2; i++) {
            if (gpu->pbo_fences[i] != NULL) {
                glDeleteSync(gpu->pbo_fences[i]);
                gpu->pbo_fences[i] = NULL;
            }
        }
        if (gpu->pbo_ids[0] != 0 || gpu->pbo_ids[1] != 0) {
            glDeleteBuffers(2, gpu->pbo_ids);
        }
#endif

        if (gpu->sh_inject)      GL_CALL(gpu, DeleteProgram)(gpu->sh_inject);
        if (gpu->sh_forces)      GL_CALL(gpu, DeleteProgram)(gpu->sh_forces);
        if (gpu->sh_extrap)      GL_CALL(gpu, DeleteProgram)(gpu->sh_extrap);
        if (gpu->sh_advect_vel)  GL_CALL(gpu, DeleteProgram)(gpu->sh_advect_vel);
        if (gpu->sh_advect_dens) GL_CALL(gpu, DeleteProgram)(gpu->sh_advect_dens);
        if (gpu->sh_sharpen)     GL_CALL(gpu, DeleteProgram)(gpu->sh_sharpen);
        if (gpu->sh_div)         GL_CALL(gpu, DeleteProgram)(gpu->sh_div);
        if (gpu->sh_mg_smooth)   GL_CALL(gpu, DeleteProgram)(gpu->sh_mg_smooth);
        if (gpu->sh_mg_restrict) GL_CALL(gpu, DeleteProgram)(gpu->sh_mg_restrict);
        if (gpu->sh_mg_prolong)  GL_CALL(gpu, DeleteProgram)(gpu->sh_mg_prolong);
        if (gpu->sh_project)     GL_CALL(gpu, DeleteProgram)(gpu->sh_project);
        if (gpu->sh_pack)        GL_CALL(gpu, DeleteProgram)(gpu->sh_pack);
    }

    free(gpu->solid_buf);
    free(gpu);
}

bool asim_gpu_is_ready(const AsimGpu *gpu)
{
    return gpu && gpu->ready;
}

bool asim_gpu_is_synced(const AsimGpu *gpu)
{
    return gpu && gpu->ready && gpu->synced;
}

const char *asim_gpu_last_error(const AsimGpu *gpu)
{
    if (!gpu) return "NULL AsimGpu handle";
    return gpu->last_error;
}

void asim_gpu_invalidate_sync(AsimGpu *gpu)
{
    if (gpu) gpu->synced = false;
}

/* ============================================================================
 * Sync, Step, Pack, and Probe
 * ============================================================================ */

bool asim_gpu_sync_from_sim(AsimGpu *gpu, AsimSim *sim, AsimGpuVizMode viz_mode)
{
    if (!gpu || !gpu->ready || !sim || sim->nx < 16 || sim->ny < 8) return false;

    if (!ensure_grid_resources(gpu, sim->nx, sim->ny)) {
        gpu->ready = false;
        return false;
    }

    asim_sync_solids(sim);
    asim_rasterize_to_grid(sim);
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
        set_error(gpu, "Out of memory allocating initial GPU sync buffers");
        return false;
    }

    for (int j = 0; j < ny; j++) {
        const int row = j * nx;
        const int u_row = j * nxp;
        for (int i = 0; i < nx; i++) {
            const int idx = row + i;
            float d = sim->density[idx];
            if (sim->solid_sdf[idx] > 0.0f && d < 0.85f) {
                if (j == ny - 2 && sim->density[(j - 1) * nx + i] > 0.5f) d = 1.0f;
                if (i == 1 && sim->density[row + 2] > 0.5f) d = 1.0f;
                if (i == nx - 2 && sim->density[row + nx - 3] > 0.5f) d = 1.0f;
            }
            if (d > 0.65f) d = 1.0f;
            init_dens[idx]        = d;
            init_vel[idx * 4 + 0] = sim->u[u_row + i];
            init_vel[idx * 4 + 1] = sim->v[idx];
            init_vel[idx * 4 + 2] = sim->impact_foam ? sim->impact_foam[idx] : 0.0f;
            init_vel[idx * 4 + 3] = sim->vorticity ? sim->vorticity[idx] : 0.0f;
        }
    }

    AsimGlSavedState st;
    save_gl_state(gpu, &st);
    gpu->dens_slot = 0;
    gpu->vel_slot = 0;
    upload_scalar_tex(gpu, gpu->dens_rt[0], init_dens);
    upload_float_tex(gpu, gpu->vel_rt[0], init_vel);
    free(init_dens);
    free(init_vel);

    for (int l = 0; l < gpu->mg_levels; l++) {
        clear_rt_zero(gpu, gpu->mg_p_rt[l][0]);
        clear_rt_zero(gpu, gpu->mg_p_rt[l][1]);
        gpu->mg_p_slot[l] = 0;
    }
    restore_gl_state(gpu, &st);

    sim->gpu_stir_count = 0;
    sim->gpu_pour_pending = false;
    gpu->warmup_frames = 3;
    gpu->synced = true;
    gpu->probe_valid = false;
    gpu->probe_timer = 0.0f;
    gpu->has_last_grav = false;

    if (gpu->out_raw_rt.fbo != 0) {
        pack_output_field(gpu, (int)viz_mode);
    }
    return true;
}

static void run_mg_smooth(GpuPassCtx *ctx, AsimGpu *gpu, int level, int iters,
                          float omega, int lcp, bool zero_init)
{
    const float sz[2] = { (float)gpu->mg_w[level], (float)gpu->mg_h[level] };
    gpu_pass_shader(ctx, gpu->sh_mg_smooth);
    set_u_vec2(gpu, gpu->loc_mg_smooth.level_size, sz);
    set_u_float(gpu, gpu->loc_mg_smooth.omega, omega);

    int last_mode = -1;
    const GLuint rhs_tex = gpu->mg_rhs_rt[level].tex;
    for (int it = 0; it < iters; it++) {
        int mode = 0;
        if (zero_init && it == 0) {
            mode = 2;
        } else if (lcp != 0 && it == iters - 1) {
            mode = 1;
        }
        if (mode != last_mode) {
            set_u_int(gpu, gpu->loc_mg_smooth.lcp, mode);
            last_mode = mode;
        }
        const int src = gpu->mg_p_slot[level];
        const int dst = 1 - src;
        gpu_pass_draw(ctx, gpu->mg_p_rt[level][dst],
                      gpu->mg_p_rt[level][src].tex, rhs_tex, 0, 0);
        gpu->mg_p_slot[level] = dst;
    }
}

static void run_mg_vcycle(GpuPassCtx *ctx, AsimGpu *gpu, bool warmup)
{
    const int n_lvls = gpu->mg_levels;
    if (n_lvls <= 0) return;

    const int pre_iters = warmup ? 2 : 1;

    for (int l = 0; l < n_lvls - 1; l++) {
        run_mg_smooth(ctx, gpu, l, pre_iters, 0.75f, 0, l > 0);

        const float f_sz[2] = { (float)gpu->mg_w[l], (float)gpu->mg_h[l] };
        const float c_sz[2] = { (float)gpu->mg_w[l + 1], (float)gpu->mg_h[l + 1] };
        gpu_pass_shader(ctx, gpu->sh_mg_restrict);
        set_u_vec2(gpu, gpu->loc_mg_restrict.fine_size, f_sz);
        set_u_vec2(gpu, gpu->loc_mg_restrict.coarse_size, c_sz);

        gpu_pass_draw(ctx, gpu->mg_rhs_rt[l + 1],
                      gpu->mg_p_rt[l][gpu->mg_p_slot[l]].tex,
                      gpu->mg_rhs_rt[l].tex, 0, 0);
    }

    run_mg_smooth(ctx, gpu, n_lvls - 1, warmup ? 8 : 5, 0.85f, 0, true);

    for (int l = n_lvls - 2; l >= 0; l--) {
        const float f_sz[2] = { (float)gpu->mg_w[l], (float)gpu->mg_h[l] };
        const float c_sz[2] = { (float)gpu->mg_w[l + 1], (float)gpu->mg_h[l + 1] };
        gpu_pass_shader(ctx, gpu->sh_mg_prolong);
        set_u_vec2(gpu, gpu->loc_mg_prolong.fine_size, f_sz);
        set_u_vec2(gpu, gpu->loc_mg_prolong.coarse_size, c_sz);

        const int src = gpu->mg_p_slot[l];
        const int dst = 1 - src;
        gpu_pass_draw(ctx, gpu->mg_p_rt[l][dst],
                      gpu->mg_p_rt[l][src].tex,
                      gpu->mg_p_rt[l + 1][gpu->mg_p_slot[l + 1]].tex,
                      gpu->mg_rhs_rt[l].tex, 0);
        gpu->mg_p_slot[l] = dst;

        run_mg_smooth(ctx, gpu, l, (l == 0 || warmup) ? 2 : 1, 0.75f, 0, false);
    }
}

static int infer_gpu_grav_dir(const AsimGravityField *g)
{
    if (g->is_point) return 4;
    if (fabsf(g->gx) < 1e-3f && g->gy < -0.1f) return 1; /* top */
    if (fabsf(g->gy) < 1e-3f && g->gx < -0.1f) return 2; /* left */
    if (fabsf(g->gy) < 1e-3f && g->gx > 0.1f)  return 3; /* right */
    if (fabsf(g->gx) < 1e-3f && g->gy >= 0.0f) return 0; /* bottom / zero */
    return 5; /* tilted */
}

void asim_gpu_step(AsimGpu *gpu, AsimSim *sim, const AsimStepParams *params, float dt)
{
    if (!gpu || !gpu->ready || !sim || dt <= 0.0f) return;
    if (dt > 1.0f / 60.0f) dt = 1.0f / 60.0f;

    const AsimStepParams p = params ? *params : asim_step_params_default(sim->ny);
    const AsimGravityField gfield = p.gravity;

    const double t0 = asim_now_ms();

    if (!gpu->synced || gpu->nx != sim->nx || gpu->ny != sim->ny) {
        if (!asim_gpu_sync_from_sim(gpu, sim, ASIM_GPU_VIZ_SURFACE_FOAM)) return;
    }

    const int nx = gpu->nx;
    const int ny = gpu->ny;
    const float char_dim = fmaxf((float)nx, (float)ny);
    const float res_scale = char_dim / 192.0f;
    const float max_speed = char_dim * 1.45f;
    const float max_solid_v = fmaxf(14.0f, char_dim * 0.85f);

    /* Reset pressure warm-start if gravity vector/mode changed */
    if (!gpu->has_last_grav ||
        gfield.is_point != gpu->last_grav_is_point ||
        fabsf(gfield.gx - gpu->last_grav_gx) > 0.5f ||
        fabsf(gfield.gy - gpu->last_grav_gy) > 0.5f ||
        fabsf(gfield.mag - gpu->last_grav_mag) > 0.5f) {
        gpu->has_last_grav = true;
        gpu->last_grav_is_point = gfield.is_point;
        gpu->last_grav_gx = gfield.gx;
        gpu->last_grav_gy = gfield.gy;
        gpu->last_grav_mag = gfield.mag;
        AsimGlSavedState st;
        save_gl_state(gpu, &st);
        clear_rt_zero(gpu, gpu->mg_p_rt[0][0]);
        clear_rt_zero(gpu, gpu->mg_p_rt[0][1]);
        restore_gl_state(gpu, &st);
        gpu->mg_p_slot[0] = 0;
        gpu->warmup_frames = 3;
    }

    const bool solid_changed = asim_sync_solids(sim);
    if (solid_changed) {
        upload_solid_texture(gpu, sim);
    }

    /* Pack active emitters & drains into compact uniform arrays */
    float emit_pos_rate[ASIM_MAX_EMITTERS * 4];
    float emit_vel[ASIM_MAX_EMITTERS * 2];
    int num_emitters = 0;

    const float global_flow = asim_clampf(p.emitter_flow, 0.0f, 1.0f);
    for (int e = 0; e < ASIM_MAX_EMITTERS && num_emitters < 6; e++) {
        const AsimFlowNode *em = &sim->emitters[e];
        if (!em->active) continue;
        const float eff_flow = fmaxf(em->min_flow, global_flow);
        if (eff_flow <= 0.0f) continue;
        const float spawn_y = (em->tag == 0) ? (em->gy + 1.2f * res_scale) : em->gy;
        emit_pos_rate[num_emitters * 4 + 0] = em->gx;
        emit_pos_rate[num_emitters * 4 + 1] = spawn_y;
        emit_pos_rate[num_emitters * 4 + 2] = fmaxf(em->radius, 1.5f);
        emit_pos_rate[num_emitters * 4 + 3] = 14.0f * eff_flow * em->rate_scale;
        emit_vel[num_emitters * 2 + 0] = em->vx;
        emit_vel[num_emitters * 2 + 1] = em->vy;
        num_emitters++;
    }

    float drains_dens[ASIM_MAX_DRAINS * 4];
    float drains_vel[ASIM_MAX_DRAINS * 4];
    int num_drains = 0;
    for (int d = 0; d < ASIM_MAX_DRAINS && num_drains < 4; d++) {
        const AsimFlowNode *dr = &sim->drains[d];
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
    const int num_stirs = (sim->gpu_stir_count > ASIM_MAX_STIRS) ? ASIM_MAX_STIRS : sim->gpu_stir_count;
    float stir_pos[ASIM_MAX_STIRS * 4];
    float stir_vel[ASIM_MAX_STIRS * 4];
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

    const GLuint solid_id = gpu->solid_tex;
    const int grav_dir = infer_gpu_grav_dir(&gfield);

    GpuPassCtx ctx;
    gpu_begin_passes(&ctx, gpu);

    /* 1. Inject emitters, pour brush, drains, and solid exclusion into dens_rt */
    if (num_emitters > 0 || num_drains > 0 || sim->gpu_pour_pending || solid_changed) {
        gpu_pass_shader(&ctx, gpu->sh_inject);
        set_u_float(gpu, gpu->loc_inject.dt, dt);
        set_u_int(gpu, gpu->loc_inject.grav_dir, grav_dir);
        set_u_int(gpu, gpu->loc_inject.num_emitters, num_emitters);
        set_u_vec4_arr(gpu, gpu->loc_inject.emitters, emit_pos_rate, num_emitters);
        set_u_int(gpu, gpu->loc_inject.num_drains, num_drains);
        set_u_vec4_arr(gpu, gpu->loc_inject.drains, drains_dens, num_drains);
        set_u_vec4(gpu, gpu->loc_inject.pour, pour_pos);

        const int src = gpu->dens_slot;
        const int dst = 1 - src;
        gpu_pass_draw(&ctx, gpu->dens_rt[dst], gpu->dens_rt[src].tex, solid_id, 0, 0);
        gpu->dens_slot = dst;
    }

    /* 2. Apply gravity, viscosity, stir, pour, jets, drains, foam & solid velocity */
    {
        const float grav_v[4] = { gfield.gx, gfield.gy, gfield.mag, gfield.soft_r };
        const float gpoint_v[3] = { gfield.point_x, gfield.point_y, gfield.is_point ? 1.0f : 0.0f };
        const float visc_pct = asim_clampf(p.viscosity, 0.0f, 1.0f) * 100.0f;
        const float visc_damp = fmaxf(0.5f, expf(-(visc_pct * 0.045f) * dt));

        gpu_pass_shader(&ctx, gpu->sh_forces);
        set_u_float(gpu, gpu->loc_forces.dt, dt);
        set_u_vec4(gpu, gpu->loc_forces.gravity, grav_v);
        set_u_vec3(gpu, gpu->loc_forces.grav_point, gpoint_v);
        set_u_float(gpu, gpu->loc_forces.visc_damp, visc_damp);
        set_u_float(gpu, gpu->loc_forces.max_speed, max_speed);
        set_u_float(gpu, gpu->loc_forces.solid_vel_scale, max_solid_v);
        set_u_int(gpu, gpu->loc_forces.num_stirs, num_stirs);
        set_u_vec4_arr(gpu, gpu->loc_forces.stir_pos, stir_pos, num_stirs);
        set_u_vec4_arr(gpu, gpu->loc_forces.stir_vel, stir_vel, num_stirs);
        set_u_vec4(gpu, gpu->loc_forces.pour_pos, pour_pos);
        if (sim->gpu_pour_pending) set_u_vec2(gpu, gpu->loc_forces.pour_vel, pour_vel);
        set_u_int(gpu, gpu->loc_forces.num_emitters, num_emitters);
        set_u_vec4_arr(gpu, gpu->loc_forces.emit_pos, emit_pos_rate, num_emitters);
        set_u_vec2_arr(gpu, gpu->loc_forces.emit_vel, emit_vel, num_emitters);
        set_u_int(gpu, gpu->loc_forces.num_drains, num_drains);
        set_u_vec4_arr(gpu, gpu->loc_forces.drains, drains_vel, num_drains);

        const int src = gpu->vel_slot;
        const int dst = 1 - src;
        gpu_pass_draw(&ctx, gpu->vel_rt[dst],
                      gpu->vel_rt[src].tex, gpu->dens_rt[gpu->dens_slot].tex, solid_id, 0);
        gpu->vel_slot = dst;
    }

    /* 3. Compute staggered MAC divergence + volume-preservation RHS */
    {
        gpu_pass_shader(&ctx, gpu->sh_div);
        set_u_float(gpu, gpu->loc_div.dt, dt);
        set_u_float(gpu, gpu->loc_div.solid_vel_scale, max_solid_v);

        gpu_pass_draw(&ctx, gpu->mg_rhs_rt[0],
                      gpu->vel_rt[gpu->vel_slot].tex,
                      gpu->dens_rt[gpu->dens_slot].tex, solid_id, 0);
    }

    /* 4. GPU Geometric Multigrid V-Cycle Pressure Solve */
    const bool is_warmup = (gpu->warmup_frames > 0);
    const int n_vcycles = is_warmup ? 2 : 1;
    if (gpu->warmup_frames > 0) gpu->warmup_frames--;
    for (int vc = 0; vc < n_vcycles; vc++) {
        run_mg_vcycle(&ctx, gpu, is_warmup);
    }

    /* 5. Staggered MAC pressure projection + vorticity */
    {
        gpu_pass_shader(&ctx, gpu->sh_project);
        set_u_float(gpu, gpu->loc_project.max_speed, max_speed);
        set_u_float(gpu, gpu->loc_project.solid_vel_scale, max_solid_v);

        const int src = gpu->vel_slot;
        const int dst = 1 - src;
        gpu_pass_draw(&ctx, gpu->vel_rt[dst],
                      gpu->vel_rt[src].tex,
                      gpu->mg_p_rt[0][gpu->mg_p_slot[0]].tex,
                      gpu->dens_rt[gpu->dens_slot].tex,
                      solid_id);
        gpu->vel_slot = dst;
    }

    /* 6. 2-pass velocity extrapolation into air */
    {
        gpu_pass_shader(&ctx, gpu->sh_extrap);
        const GLuint dens_id = gpu->dens_rt[gpu->dens_slot].tex;
        for (int pass = 0; pass < 2; pass++) {
            set_u_int(gpu, gpu->loc_extrap.pass, pass);
            const int src = gpu->vel_slot;
            const int dst = 1 - src;
            gpu_pass_draw(&ctx, gpu->vel_rt[dst], gpu->vel_rt[src].tex, dens_id, solid_id, 0);
            gpu->vel_slot = dst;
        }
    }

    /* 7. Conservative 1D TVD Superbee Flux-Form density advection (CFL-scaled substeps) */
    {
        int substeps = (int)ceilf((max_speed * 0.55f * dt) / 0.75f);
        if (substeps < 2 && dt > 0.006f) substeps = 2;
        if (substeps < 1) substeps = 1;
        if (substeps > 4) substeps = 4;
        const float sub_dt = dt / (float)substeps;
        gpu_pass_shader(&ctx, gpu->sh_advect_dens);
        set_u_float(gpu, gpu->loc_advect_dens.dt, sub_dt);

        const GLuint vel_id = gpu->vel_rt[gpu->vel_slot].tex;
        const int first_axis = gpu->frame_index & 1;
        for (int s = 0; s < substeps; s++) {
            const int a0 = (s == 0) ? first_axis : (1 - first_axis);
            const int a1 = 1 - a0;

            set_u_int(gpu, gpu->loc_advect_dens.axis, a0);
            {
                const int src = gpu->dens_slot;
                const int dst = 1 - src;
                gpu_pass_draw(&ctx, gpu->dens_rt[dst], gpu->dens_rt[src].tex, vel_id, solid_id, 0);
                gpu->dens_slot = dst;
            }

            set_u_int(gpu, gpu->loc_advect_dens.axis, a1);
            {
                const int src = gpu->dens_slot;
                const int dst = 1 - src;
                gpu_pass_draw(&ctx, gpu->dens_rt[dst], gpu->dens_rt[src].tex, vel_id, solid_id, 0);
                gpu->dens_slot = dst;
            }
        }
    }

    /* 8. Conservative Olsson-Kreiss interface sharpening (u_eps = 0.62 prevents bulk anti-diffusion) */
    {
        gpu_pass_shader(&ctx, gpu->sh_sharpen);
        set_u_float(gpu, gpu->loc_sharpen.gamma, 0.14f);
        set_u_float(gpu, gpu->loc_sharpen.eps, 0.62f);

        const int src = gpu->dens_slot;
        const int dst = 1 - src;
        gpu_pass_draw(&ctx, gpu->dens_rt[dst], gpu->dens_rt[src].tex, solid_id, 0, 0);
        gpu->dens_slot = dst;
    }

    /* 9. Staggered MAC RK2 Semi-Lagrangian velocity + foam advection */
    {
        gpu_pass_shader(&ctx, gpu->sh_advect_vel);
        set_u_float(gpu, gpu->loc_advect_vel.dt, dt);
        set_u_float(gpu, gpu->loc_advect_vel.max_speed, max_speed);
        set_u_float(gpu, gpu->loc_advect_vel.solid_vel_scale, max_solid_v);

        const int src = gpu->vel_slot;
        const int dst = 1 - src;
        gpu_pass_draw(&ctx, gpu->vel_rt[dst],
                      gpu->vel_rt[src].tex, gpu->dens_rt[gpu->dens_slot].tex, solid_id, 0);
        gpu->vel_slot = dst;
    }

    gpu_end_passes(&ctx);

    gpu->frame_index++;
    gpu->last_step_ms = asim_now_ms() - t0;
    sim->last_step_ms = gpu->last_step_ms;
    sim->last_mg_iters = n_vcycles;
}

void asim_gpu_pack(AsimGpu *gpu, AsimGpuVizMode viz_mode)
{
    if (!gpu || !gpu->ready || !gpu->synced || gpu->out_raw_rt.fbo == 0) return;
    pack_output_field(gpu, (int)viz_mode);
}

void asim_gpu_refresh_probe(AsimGpu *gpu, AsimGpuVizMode current_viz_mode, bool force_sync)
{
    if (!gpu || !gpu->ready || !gpu->synced || !gpu->enable_buoyancy_probe) return;
    if (current_viz_mode == ASIM_GPU_VIZ_VORTICITY_PRESS) {
        pack_output_field(gpu, (int)ASIM_GPU_VIZ_SURFACE_FOAM);
        refresh_buoyancy_probe_internal(gpu, force_sync);
        pack_output_field(gpu, (int)current_viz_mode);
    } else {
        pack_output_field(gpu, (int)current_viz_mode);
        refresh_buoyancy_probe_internal(gpu, force_sync);
    }
}

void asim_gpu_finish_frame(AsimGpu *gpu, AsimSim *sim, AsimGpuVizMode viz_mode,
                           bool need_probe, float frame_dt)
{
    if (!gpu || !gpu->ready || !gpu->synced) return;

    const double t0 = asim_now_ms();
    bool do_probe = false;
    if (need_probe && gpu->enable_buoyancy_probe) {
        gpu->probe_timer -= (frame_dt > 0.0f) ? frame_dt : (1.0f / 60.0f);
        if (gpu->probe_timer <= 0.0f || !gpu->probe_valid) {
            do_probe = true;
            gpu->probe_timer = 0.025f; /* ~40 Hz throttle */
        }
    }

    if (do_probe && viz_mode == ASIM_GPU_VIZ_VORTICITY_PRESS) {
        pack_output_field(gpu, (int)ASIM_GPU_VIZ_SURFACE_FOAM);
        refresh_buoyancy_probe_internal(gpu, false);
        pack_output_field(gpu, (int)viz_mode);
    } else {
        pack_output_field(gpu, (int)viz_mode);
        if (do_probe) {
            refresh_buoyancy_probe_internal(gpu, false);
        }
    }

    const double finish_ms = asim_now_ms() - t0;
    gpu->last_step_ms += finish_ms;
    if (sim) sim->last_step_ms += finish_ms;
}

AsimGpuTextures asim_gpu_textures(const AsimGpu *gpu)
{
    AsimGpuTextures t;
    memset(&t, 0, sizeof(t));
    if (!gpu || !gpu->ready || !gpu->synced) return t;
    t.density_tex = gpu->dens_rt[gpu->dens_slot].tex;
    t.velocity_tex = gpu->vel_rt[gpu->vel_slot].tex;
    t.pressure_tex = gpu->mg_p_rt[0][gpu->mg_p_slot[0]].tex;
    t.solid_tex = gpu->solid_tex;
    t.packed_rgba8_tex = gpu->out_raw_rt.tex;
    t.width = gpu->nx;
    t.height = gpu->ny;
    return t;
}

AsimFluidProbe asim_gpu_probe(const AsimGpu *gpu)
{
    AsimFluidProbe p;
    memset(&p, 0, sizeof(p));
    if (!gpu || !gpu->ready || !gpu->probe_valid) return p;
    p.rgba = gpu->probe_rgba;
    p.width = ASIM_GPU_PROBE_W;
    p.height = ASIM_GPU_PROBE_H;
    p.valid = true;
    return p;
}

double asim_gpu_last_step_ms(const AsimGpu *gpu)
{
    return gpu ? gpu->last_step_ms : 0.0;
}
