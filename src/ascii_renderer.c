#include "ascii_renderer.h"
#include "ascii_grid_shader.h"
#include "fluid_cell_shader.h"
#include "fluid_draw_shader.h"
#include "fluid_ema_shader.h"
#include "fluid_render.h"
#include "rlgl.h"
#include "util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int build_font_codepoints(int *out, int max_count, int *out_ttf_count)
{
    int count = 0;

    /* Printable 7-bit ASCII */
    for (int cp = 0x0020; cp <= 0x007E && count < max_count; cp++) {
        out[count++] = cp;
    }

    /* Degree, middle dot, almost-equal wave crest */
    if (count < max_count) out[count++] = 0x00B0;
    if (count < max_count) out[count++] = 0x00B7;
    if (count < max_count) out[count++] = 0x2248;

    /* Box Drawing (U+2500..U+257F) */
    for (int cp = 0x2500; cp <= 0x257F && count < max_count; cp++) {
        out[count++] = cp;
    }

    /* Block Elements (U+2580..U+259F) */
    for (int cp = 0x2580; cp <= 0x259F && count < max_count; cp++) {
        out[count++] = cp;
    }

    /* Arrows & geometric UI markers */
    static const int k_extra[] = {
        0x2190, 0x2191, 0x2192, 0x2193,
        0x25B2, 0x25BA, 0x25BC, 0x25C4, 0x25C6
    };
    const int extra_count = (int)(sizeof(k_extra) / sizeof(k_extra[0]));
    for (int i = 0; i < extra_count && count < max_count; i++) {
        out[count++] = k_extra[i];
    }

    if (out_ttf_count) *out_ttf_count = count;

    /* Braille 2x4 patterns (U+2800..U+28FF, procedurally baked into GPU atlas) */
    for (int cp = 0x2800; cp <= 0x28FF && count < max_count; cp++) {
        out[count++] = cp;
    }

    return count;
}

static Font load_ui_font(const int *codepoints, int cp_count, bool *out_custom)
{
    static const char *const k_candidates[] = {
        "assets/fonts/JetBrainsMono-Web.ttf",
        "assets/fonts/JetBrainsMono-Regular.ttf",
        "../assets/fonts/JetBrainsMono-Regular.ttf",
        "../../assets/fonts/JetBrainsMono-Regular.ttf"
    };

    for (size_t i = 0; i < sizeof(k_candidates) / sizeof(k_candidates[0]); i++) {
        if (FileExists(k_candidates[i])) {
            Font font = LoadFontEx(k_candidates[i], 48, codepoints, cp_count);
            if (font.texture.id != 0) {
                SetTextureFilter(font.texture, TEXTURE_FILTER_BILINEAR);
                if (out_custom) *out_custom = true;
                return font;
            }
        }
    }

#ifndef PLATFORM_WEB
    const char *app_dir = GetApplicationDirectory();
    if (app_dir && app_dir[0] != '\0') {
        static const char *const k_rel_paths[] = {
            "assets/fonts/JetBrainsMono-Regular.ttf",
            "../assets/fonts/JetBrainsMono-Regular.ttf",
            "../../assets/fonts/JetBrainsMono-Regular.ttf"
        };
        for (size_t i = 0; i < sizeof(k_rel_paths) / sizeof(k_rel_paths[0]); i++) {
            char full_path[1024];
            snprintf(full_path, sizeof(full_path), "%s%s", app_dir, k_rel_paths[i]);
            if (FileExists(full_path)) {
                Font font = LoadFontEx(full_path, 48, codepoints, cp_count);
                if (font.texture.id != 0) {
                    SetTextureFilter(font.texture, TEXTURE_FILTER_BILINEAR);
                    if (out_custom) *out_custom = true;
                    return font;
                }
            }
        }
    }
#endif

    if (out_custom) *out_custom = false;
    return GetFontDefault();
}

static Shader load_frag_shader(const char *body_src, size_t body_len)
{
#ifdef PLATFORM_WEB
    static const char k_header[] =
        "#version 300 es\n"
        "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
        "precision highp float;\n"
        "#else\n"
        "precision mediump float;\n"
        "#endif\n";
#else
    static const char k_header[] = "#version 330\n";
#endif

    const size_t hdr_len = sizeof(k_header) - 1;
    char *full_src = (char *)malloc(hdr_len + body_len + 1);
    if (!full_src) return (Shader){ 0 };

    memcpy(full_src, k_header, hdr_len);
    memcpy(full_src + hdr_len, body_src, body_len + 1);

    Shader shader = LoadShaderFromMemory(NULL, full_src);
    free(full_src);
    return shader;
}

static Shader load_fs_frag_shader(const char *body_src, size_t body_len)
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

    Shader shader = LoadShaderFromMemory(k_vs, full_src);
    free(full_src);
    return shader;
}

static int get_array_uniform_loc(Shader shader, const char *base_name, const char *elem0_name)
{
    int loc = GetShaderLocation(shader, base_name);
    if (loc < 0) loc = GetShaderLocation(shader, elem0_name);
    return loc;
}

static inline void color_to_vec4(Color c, float out[4])
{
    out[0] = (float)c.r / 255.0f;
    out[1] = (float)c.g / 255.0f;
    out[2] = (float)c.b / 255.0f;
    out[3] = (float)c.a / 255.0f;
}

static uint16_t lookup_tile(const AsciiRenderer *r, int cp)
{
    if (cp >= 0 && cp < 128) return r->lut_ascii[cp];
    if (cp >= 0x2500 && cp <= 0x25FF) return r->lut_box[cp - 0x2500];
    if (cp >= 0x2800 && cp <= 0x28FF) return r->lut_braille[cp - 0x2800];
    for (int i = 0; i < r->extra_count; i++) {
        if (r->extra_cp[i] == cp) return r->extra_tile[i];
    }
    return r->lut_ascii['?'];
}

static void draw_braille_glyph(int bits, float x, float y, float w, float h, Color color)
{
    static const int k_dot_col[8] = { 0, 0, 0, 1, 1, 1, 0, 1 };
    static const int k_dot_row[8] = { 0, 1, 2, 0, 1, 2, 3, 3 };
    const float step_x = w * 0.5f;
    const float step_y = h * 0.25f;
    const float radius = fmaxf(1.0f, fminf(step_x, step_y) * 0.36f);

    for (int b = 0; b < 8; b++) {
        if ((bits & (1 << b)) == 0) continue;
        const Vector2 center = {
            x + ((float)k_dot_col[b] + 0.5f) * step_x,
            y + ((float)k_dot_row[b] + 0.5f) * step_y
        };
        DrawCircleV(center, radius, color);
    }
}

static void unload_cell_textures(AsciiRenderer *r)
{
    for (int s = 0; s < ASCII_RENDERER_TEX_SLOTS; s++) {
        if (r->tex_fg[s].id != 0) {
            UnloadTexture(r->tex_fg[s]);
            r->tex_fg[s].id = 0;
        }
        if (r->tex_bg[s].id != 0) {
            UnloadTexture(r->tex_bg[s]);
            r->tex_bg[s].id = 0;
        }
        if (r->tex_meta[s].id != 0) {
            UnloadTexture(r->tex_meta[s]);
            r->tex_meta[s].id = 0;
        }
    }
    r->tex_cap_cols = 0;
    r->tex_cap_rows = 0;
    r->tex_slot = 0;
}

static void unload_fluid_raw_textures(AsciiRenderer *r)
{
    for (int s = 0; s < ASCII_RENDERER_FLUID_SLOTS; s++) {
        if (r->tex_fluid_raw[s].id != 0) {
            UnloadTexture(r->tex_fluid_raw[s]);
            r->tex_fluid_raw[s].id = 0;
        }
    }
    r->fluid_raw_w = 0;
    r->fluid_raw_h = 0;
    r->fluid_raw_slot = 0;
}

static void unload_fluid_ema_targets(AsciiRenderer *r)
{
    for (int s = 0; s < 2; s++) {
        if (r->fluid_ema_rt[s].id != 0) {
            UnloadRenderTexture(r->fluid_ema_rt[s]);
            r->fluid_ema_rt[s].id = 0;
        }
    }
    if (r->fluid_cell_fg_tex.id != 0) {
        rlUnloadTexture(r->fluid_cell_fg_tex.id);
        r->fluid_cell_fg_tex.id = 0;
    }
    if (r->fluid_cell_meta_tex.id != 0) {
        rlUnloadTexture(r->fluid_cell_meta_tex.id);
        r->fluid_cell_meta_tex.id = 0;
    }
    if (r->fluid_cell_fbo != 0) {
        rlUnloadFramebuffer(r->fluid_cell_fbo);
        r->fluid_cell_fbo = 0;
    }
    r->ema_cap_cols = 0;
    r->ema_cap_rows = 0;
    r->ema_prev_cols = 0;
    r->ema_prev_rows = 0;
    r->ema_slot = 0;
    r->ema_valid = false;
}

static int round_up_64(int v, int min_v)
{
    if (v < min_v) v = min_v;
    return ((v + 63) / 64) * 64;
}

static bool ensure_cell_textures(AsciiRenderer *r, int cols, int rows)
{
    const int needed = cols * rows;
    if (needed > r->buf_capacity) {
        const size_t bytes = (size_t)needed * 4u;
        uint8_t *nf = (uint8_t *)realloc(r->buf_fg, bytes);
        uint8_t *nb = (uint8_t *)realloc(r->buf_bg, bytes);
        uint8_t *nm = (uint8_t *)realloc(r->buf_meta, bytes);
        if (!nf || !nb || !nm) {
            if (nf) r->buf_fg = nf;
            if (nb) r->buf_bg = nb;
            if (nm) r->buf_meta = nm;
            return false;
        }
        r->buf_fg = nf;
        r->buf_bg = nb;
        r->buf_meta = nm;
        r->buf_capacity = needed;
    }

    if (cols <= r->tex_cap_cols && rows <= r->tex_cap_rows && r->tex_fg[0].id != 0) {
        return true;
    }

    const int want_cols = (cols > r->tex_cap_cols) ? cols : r->tex_cap_cols;
    const int want_rows = (rows > r->tex_cap_rows) ? rows : r->tex_cap_rows;
    const int new_cap_cols = round_up_64(want_cols, 256);
    const int new_cap_rows = round_up_64(want_rows, 128);
    if (r->tex_cap_cols >= new_cap_cols && r->tex_cap_rows >= new_cap_rows && r->tex_fg[0].id != 0) {
        return true;
    }

    unload_cell_textures(r);

    Image blank_img = GenImageColor(new_cap_cols, new_cap_rows, BLANK);
    for (int s = 0; s < ASCII_RENDERER_TEX_SLOTS; s++) {
        r->tex_fg[s] = LoadTextureFromImage(blank_img);
        r->tex_bg[s] = LoadTextureFromImage(blank_img);
        r->tex_meta[s] = LoadTextureFromImage(blank_img);

        SetTextureFilter(r->tex_fg[s], TEXTURE_FILTER_POINT);
        SetTextureFilter(r->tex_bg[s], TEXTURE_FILTER_POINT);
        SetTextureFilter(r->tex_meta[s], TEXTURE_FILTER_POINT);
        SetTextureWrap(r->tex_fg[s], TEXTURE_WRAP_CLAMP);
        SetTextureWrap(r->tex_bg[s], TEXTURE_WRAP_CLAMP);
        SetTextureWrap(r->tex_meta[s], TEXTURE_WRAP_CLAMP);
    }
    UnloadImage(blank_img);

    r->tex_cap_cols = new_cap_cols;
    r->tex_cap_rows = new_cap_rows;
    return true;
}

static bool ensure_fluid_raw_textures(AsciiRenderer *r, int snx, int sny)
{
    const int needed = snx * sny;
    if (needed > r->buf_fluid_cap) {
        uint8_t *nb = (uint8_t *)realloc(r->buf_fluid_raw, (size_t)needed * 4u);
        if (!nb) return false;
        r->buf_fluid_raw = nb;
        r->buf_fluid_cap = needed;
    }

    if (r->fluid_raw_w == snx && r->fluid_raw_h == sny && r->tex_fluid_raw[0].id != 0) {
        return true;
    }

    unload_fluid_raw_textures(r);

    /* Exact (snx x sny) dimensions ensure GL_CLAMP_TO_EDGE clamps cleanly at sim edges */
    Image blank_img = GenImageColor(snx, sny, (Color){ 0, 128, 128, 0 });
    for (int s = 0; s < ASCII_RENDERER_FLUID_SLOTS; s++) {
        r->tex_fluid_raw[s] = LoadTextureFromImage(blank_img);
        SetTextureFilter(r->tex_fluid_raw[s], TEXTURE_FILTER_BILINEAR);
        SetTextureWrap(r->tex_fluid_raw[s], TEXTURE_WRAP_CLAMP);
    }
    UnloadImage(blank_img);

    r->fluid_raw_w = snx;
    r->fluid_raw_h = sny;
    r->fluid_raw_slot = 0;
    return (r->tex_fluid_raw[0].id != 0);
}

static bool ensure_fluid_ema_targets(AsciiRenderer *r, int cols, int rows)
{
    if (cols <= r->ema_cap_cols && rows <= r->ema_cap_rows &&
        r->fluid_ema_rt[0].id != 0 && r->fluid_cell_fbo != 0) {
        return true;
    }

    const int want_cols = (cols > r->ema_cap_cols) ? cols : r->ema_cap_cols;
    const int want_rows = (rows > r->ema_cap_rows) ? rows : r->ema_cap_rows;
    const int new_cap_cols = round_up_64(want_cols, 320);
    const int new_cap_rows = round_up_64(want_rows, 128);

    unload_fluid_ema_targets(r);

    for (int s = 0; s < 2; s++) {
        r->fluid_ema_rt[s] = LoadRenderTexture(new_cap_cols, new_cap_rows);
        if (r->fluid_ema_rt[s].id == 0) {
            unload_fluid_ema_targets(r);
            return false;
        }
        SetTextureFilter(r->fluid_ema_rt[s].texture, TEXTURE_FILTER_POINT);
        SetTextureWrap(r->fluid_ema_rt[s].texture, TEXTURE_WRAP_CLAMP);
        BeginTextureMode(r->fluid_ema_rt[s]);
        ClearBackground(BLANK);
        EndTextureMode();
    }

    /* Cell-resolution MRT FBO: attachment 0 = resolved fg RGBA8, attachment 1 = atlas tile meta RGBA8 */
    r->fluid_cell_fbo = rlLoadFramebuffer();
    if (r->fluid_cell_fbo == 0) {
        unload_fluid_ema_targets(r);
        return false;
    }
    unsigned int fg_id = rlLoadTexture(NULL, new_cap_cols, new_cap_rows,
                                       RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    unsigned int meta_id = rlLoadTexture(NULL, new_cap_cols, new_cap_rows,
                                         RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    if (fg_id == 0 || meta_id == 0) {
        if (fg_id != 0) rlUnloadTexture(fg_id);
        if (meta_id != 0) rlUnloadTexture(meta_id);
        unload_fluid_ema_targets(r);
        return false;
    }
    rlTextureParameters(fg_id, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_NEAREST);
    rlTextureParameters(fg_id, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_NEAREST);
    rlTextureParameters(fg_id, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
    rlTextureParameters(fg_id, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);
    rlTextureParameters(meta_id, RL_TEXTURE_MIN_FILTER, RL_TEXTURE_FILTER_NEAREST);
    rlTextureParameters(meta_id, RL_TEXTURE_MAG_FILTER, RL_TEXTURE_FILTER_NEAREST);
    rlTextureParameters(meta_id, RL_TEXTURE_WRAP_S, RL_TEXTURE_WRAP_CLAMP);
    rlTextureParameters(meta_id, RL_TEXTURE_WRAP_T, RL_TEXTURE_WRAP_CLAMP);

    rlFramebufferAttach(r->fluid_cell_fbo, fg_id, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    rlFramebufferAttach(r->fluid_cell_fbo, meta_id, RL_ATTACHMENT_COLOR_CHANNEL1, RL_ATTACHMENT_TEXTURE2D, 0);
    rlEnableFramebuffer(r->fluid_cell_fbo);
    rlActiveDrawBuffers(2);
    const bool complete = rlFramebufferComplete(r->fluid_cell_fbo);
    rlDisableFramebuffer();

    r->fluid_cell_fg_tex = (Texture2D){ fg_id, new_cap_cols, new_cap_rows, 1, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
    r->fluid_cell_meta_tex = (Texture2D){ meta_id, new_cap_cols, new_cap_rows, 1, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
    if (!complete) {
        unload_fluid_ema_targets(r);
        return false;
    }

    r->ema_cap_cols = new_cap_cols;
    r->ema_cap_rows = new_cap_rows;
    r->ema_valid = false;
    return true;
}

static bool init_fluid_gpu_pipeline(AsciiRenderer *r)
{
    r->fluid_ema_shader = load_fs_frag_shader(k_fluid_ema_frag_src, sizeof(k_fluid_ema_frag_src) - 1);
    r->fluid_cell_shader = load_fs_frag_shader(k_fluid_cell_frag_src, sizeof(k_fluid_cell_frag_src) - 1);
    r->fluid_draw_shader = load_frag_shader(k_fluid_draw_frag_src, sizeof(k_fluid_draw_frag_src) - 1);

    static const float k_fs_tri[6] = { -1.0f, -1.0f, 3.0f, -1.0f, -1.0f, 3.0f };
    r->fs_vao = rlLoadVertexArray();
    if (r->fs_vao != 0) {
        rlEnableVertexArray(r->fs_vao);
        r->fs_vbo = rlLoadVertexBuffer(k_fs_tri, (int)sizeof(k_fs_tri), false);
        rlSetVertexAttribute(0, 2, RL_FLOAT, false, 0, 0);
        rlEnableVertexAttribute(0);
        rlDisableVertexArray();
    }

    if (r->fluid_ema_shader.id == 0 || r->fluid_cell_shader.id == 0 ||
        r->fluid_draw_shader.id == 0 || r->fs_vao == 0 || r->fs_vbo == 0) {
        if (r->fluid_ema_shader.id != 0) { UnloadShader(r->fluid_ema_shader); r->fluid_ema_shader.id = 0; }
        if (r->fluid_cell_shader.id != 0) { UnloadShader(r->fluid_cell_shader); r->fluid_cell_shader.id = 0; }
        if (r->fluid_draw_shader.id != 0) { UnloadShader(r->fluid_draw_shader); r->fluid_draw_shader.id = 0; }
        if (r->fs_vao != 0) { rlUnloadVertexArray(r->fs_vao); r->fs_vao = 0; }
        if (r->fs_vbo != 0) { rlUnloadVertexBuffer(r->fs_vbo); r->fs_vbo = 0; }
        r->fluid_gpu_ready = false;
        return false;
    }

    r->ema_loc_tex_raw = GetShaderLocation(r->fluid_ema_shader, "u_tex_fluid_raw");
    r->ema_loc_tex_prev = GetShaderLocation(r->fluid_ema_shader, "u_tex_ema_prev");
    r->ema_loc_grid_size = GetShaderLocation(r->fluid_ema_shader, "u_grid_size");
    r->ema_loc_prev_grid_size = GetShaderLocation(r->fluid_ema_shader, "u_prev_grid_size");
    r->ema_loc_sim_size = GetShaderLocation(r->fluid_ema_shader, "u_sim_size");
    r->ema_loc_alpha = GetShaderLocation(r->fluid_ema_shader, "u_alpha");
    r->ema_loc_has_prev = GetShaderLocation(r->fluid_ema_shader, "u_has_prev");
    r->ema_loc_resized = GetShaderLocation(r->fluid_ema_shader, "u_resized");
    r->ema_loc_viz_mode = GetShaderLocation(r->fluid_ema_shader, "u_viz_mode");

    /* Bind fixed texture unit indices ONCE for direct VAO passes */
    {
        int u0 = 0, u1 = 1;
        rlEnableShader(r->fluid_ema_shader.id);
        if (r->ema_loc_tex_raw >= 0) rlSetUniform(r->ema_loc_tex_raw, &u0, SHADER_UNIFORM_INT, 1);
        if (r->ema_loc_tex_prev >= 0) rlSetUniform(r->ema_loc_tex_prev, &u1, SHADER_UNIFORM_INT, 1);
        rlDisableShader();
    }

    r->fcell_loc_tex_raw = GetShaderLocation(r->fluid_cell_shader, "u_tex_fluid_raw");
    r->fcell_loc_tex_ema = GetShaderLocation(r->fluid_cell_shader, "u_tex_fluid_ema");
    r->fcell_loc_tex_overlay_meta = GetShaderLocation(r->fluid_cell_shader, "u_tex_overlay_meta");
    r->fcell_loc_grid_size = GetShaderLocation(r->fluid_cell_shader, "u_grid_size");
    r->fcell_loc_atlas_grid = GetShaderLocation(r->fluid_cell_shader, "u_atlas_grid");
    r->fcell_loc_viz_mode = GetShaderLocation(r->fluid_cell_shader, "u_viz_mode");
    r->fcell_loc_palette_mode = GetShaderLocation(r->fluid_cell_shader, "u_palette_mode");
    r->fcell_loc_gravity_dir = GetShaderLocation(r->fluid_cell_shader, "u_gravity_dir");
    r->fcell_loc_braille_base = GetShaderLocation(r->fluid_cell_shader, "u_braille_base_tile");
    r->fcell_loc_palette_count = GetShaderLocation(r->fluid_cell_shader, "u_palette_count");
    r->fcell_loc_palette_tiles = get_array_uniform_loc(r->fluid_cell_shader, "u_palette_tiles", "u_palette_tiles[0]");
    r->fcell_loc_extra_tiles = get_array_uniform_loc(r->fluid_cell_shader, "u_extra_tiles", "u_extra_tiles[0]");
    r->fcell_loc_dot_tile = GetShaderLocation(r->fluid_cell_shader, "u_dot_tile");
    r->fcell_loc_dot_color = GetShaderLocation(r->fluid_cell_shader, "u_dot_color");
    r->fcell_loc_water_deep = GetShaderLocation(r->fluid_cell_shader, "u_water_deep");
    r->fcell_loc_water_mid = GetShaderLocation(r->fluid_cell_shader, "u_water_mid");
    r->fcell_loc_water_crest = GetShaderLocation(r->fluid_cell_shader, "u_water_crest");
    r->fcell_loc_water_foam = GetShaderLocation(r->fluid_cell_shader, "u_water_foam");
    r->fcell_loc_accent = GetShaderLocation(r->fluid_cell_shader, "u_accent");
    r->fcell_loc_text_muted = GetShaderLocation(r->fluid_cell_shader, "u_text_muted");

    {
        int u0 = 0, u1 = 1, u2 = 2;
        rlEnableShader(r->fluid_cell_shader.id);
        if (r->fcell_loc_tex_raw >= 0) rlSetUniform(r->fcell_loc_tex_raw, &u0, SHADER_UNIFORM_INT, 1);
        if (r->fcell_loc_tex_ema >= 0) rlSetUniform(r->fcell_loc_tex_ema, &u1, SHADER_UNIFORM_INT, 1);
        if (r->fcell_loc_tex_overlay_meta >= 0) rlSetUniform(r->fcell_loc_tex_overlay_meta, &u2, SHADER_UNIFORM_INT, 1);
        rlDisableShader();
    }

    r->fdraw_loc_tex_cell_fg = GetShaderLocation(r->fluid_draw_shader, "u_tex_cell_fg");
    r->fdraw_loc_tex_cell_meta = GetShaderLocation(r->fluid_draw_shader, "u_tex_cell_meta");
    r->fdraw_loc_grid_origin = GetShaderLocation(r->fluid_draw_shader, "u_grid_origin");
    r->fdraw_loc_cell_size = GetShaderLocation(r->fluid_draw_shader, "u_cell_size");
    r->fdraw_loc_grid_size = GetShaderLocation(r->fluid_draw_shader, "u_grid_size");
    r->fdraw_loc_screen_size = GetShaderLocation(r->fluid_draw_shader, "u_screen_size");
    r->fdraw_loc_render_size = GetShaderLocation(r->fluid_draw_shader, "u_render_size");
    r->fdraw_loc_atlas_grid = GetShaderLocation(r->fluid_draw_shader, "u_atlas_grid");
    r->fdraw_loc_tile_size = GetShaderLocation(r->fluid_draw_shader, "u_tile_size");
    r->fdraw_loc_grid_bg = GetShaderLocation(r->fluid_draw_shader, "u_grid_bg");

    r->fluid_gpu_ready = true;
    return true;
}

static bool init_gpu_pipeline(AsciiRenderer *r, const int *codepoints, int cp_count)
{
    r->shader = load_frag_shader(k_ascii_grid_frag_src, sizeof(k_ascii_grid_frag_src) - 1);
    if (r->shader.id == 0) {
        r->gpu_ready = false;
        return false;
    }

    const int tile_h = 44;
    const float measured_w = MeasureTextEx(r->font, "M", (float)tile_h, 0.0f).x;
    const int tile_w = (measured_w > 4.0f) ? (int)ceilf(measured_w) : 27;

    const int atlas_cols = 32;
    const int atlas_rows = (cp_count + atlas_cols - 1) / atlas_cols;

    r->atlas_cols = atlas_cols;
    r->atlas_rows = atlas_rows;
    r->tile_w = tile_w;
    r->tile_h = tile_h;

    r->atlas_rt = LoadRenderTexture(atlas_cols * tile_w, atlas_rows * tile_h);
    if (r->atlas_rt.id == 0) {
        UnloadShader(r->shader);
        r->shader.id = 0;
        r->gpu_ready = false;
        return false;
    }

    SetTextureFilter(r->atlas_rt.texture, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(r->atlas_rt.texture, TEXTURE_WRAP_CLAMP);

    BeginTextureMode(r->atlas_rt);
    ClearBackground(BLANK);
    for (int i = 0; i < cp_count; i++) {
        const int cp = codepoints[i];
        const int tx = i % atlas_cols;
        const int ty = i / atlas_cols;
        const Vector2 pos = { (float)(tx * tile_w), (float)(ty * tile_h) };

        if (cp >= 0x2800 && cp <= 0x28FF) {
            draw_braille_glyph(cp - 0x2800, pos.x, pos.y, (float)tile_w, (float)tile_h, WHITE);
            r->lut_braille[cp - 0x2800] = (uint16_t)i;
        } else {
            DrawTextCodepoint(r->font, cp, pos, (float)tile_h, WHITE);
            if (cp >= 0 && cp < 128) {
                r->lut_ascii[cp] = (uint16_t)i;
            } else if (cp >= 0x2500 && cp <= 0x25FF) {
                r->lut_box[cp - 0x2500] = (uint16_t)i;
            } else if (r->extra_count < 32) {
                r->extra_cp[r->extra_count] = cp;
                r->extra_tile[r->extra_count] = (uint16_t)i;
                r->extra_count++;
            }
        }
    }
    EndTextureMode();

    Image white_img = GenImageColor(1, 1, WHITE);
    r->white_tex = LoadTextureFromImage(white_img);
    UnloadImage(white_img);

    r->loc_tex_fg = GetShaderLocation(r->shader, "u_tex_fg");
    r->loc_tex_bg = GetShaderLocation(r->shader, "u_tex_bg");
    r->loc_tex_meta = GetShaderLocation(r->shader, "u_tex_meta");
    r->loc_tex_atlas = GetShaderLocation(r->shader, "u_tex_atlas");
    r->loc_grid_origin = GetShaderLocation(r->shader, "u_grid_origin");
    r->loc_cell_size = GetShaderLocation(r->shader, "u_cell_size");
    r->loc_grid_size = GetShaderLocation(r->shader, "u_grid_size");
    r->loc_tex_size = GetShaderLocation(r->shader, "u_tex_size");
    r->loc_screen_size = GetShaderLocation(r->shader, "u_screen_size");
    r->loc_render_size = GetShaderLocation(r->shader, "u_render_size");
    r->loc_atlas_grid = GetShaderLocation(r->shader, "u_atlas_grid");
    r->loc_tile_size = GetShaderLocation(r->shader, "u_tile_size");
    r->loc_shadow_px = GetShaderLocation(r->shader, "u_shadow_px");
    r->loc_shadow_color = GetShaderLocation(r->shader, "u_shadow_color");

    r->gpu_ready = true;
    init_fluid_gpu_pipeline(r);
    return true;
}

bool ascii_renderer_init(AsciiRenderer *renderer)
{
    if (!renderer) return false;
    memset(renderer, 0, sizeof(*renderer));

    int codepoints[640];
    int ttf_cp_count = 0;
    const int cp_count = build_font_codepoints(codepoints,
                                               (int)(sizeof(codepoints) / sizeof(codepoints[0])),
                                               &ttf_cp_count);

    renderer->font = load_ui_font(codepoints, ttf_cp_count, &renderer->custom_font_loaded);

    const float ref_w = MeasureTextEx(renderer->font, "M", 48.0f, 0.0f).x;
    renderer->glyph_aspect = (ref_w > 4.0f) ? (ref_w / 48.0f) : 0.6f;

    init_gpu_pipeline(renderer, codepoints, cp_count);
    return true;
}

void ascii_renderer_free(AsciiRenderer *renderer)
{
    if (!renderer) return;

    unload_cell_textures(renderer);
    unload_fluid_raw_textures(renderer);
    unload_fluid_ema_targets(renderer);
    if (renderer->fs_vao != 0) rlUnloadVertexArray(renderer->fs_vao);
    if (renderer->fs_vbo != 0) rlUnloadVertexBuffer(renderer->fs_vbo);
    if (renderer->white_tex.id != 0) UnloadTexture(renderer->white_tex);
    if (renderer->atlas_rt.id != 0) UnloadRenderTexture(renderer->atlas_rt);
    if (renderer->fluid_ema_shader.id != 0) UnloadShader(renderer->fluid_ema_shader);
    if (renderer->fluid_cell_shader.id != 0) UnloadShader(renderer->fluid_cell_shader);
    if (renderer->fluid_draw_shader.id != 0) UnloadShader(renderer->fluid_draw_shader);
    if (renderer->shader.id != 0) UnloadShader(renderer->shader);
    free(renderer->buf_fluid_raw);
    free(renderer->buf_fg);
    free(renderer->buf_bg);
    free(renderer->buf_meta);

    if (renderer->custom_font_loaded) {
        UnloadFont(renderer->font);
    }
    memset(renderer, 0, sizeof(*renderer));
}

void ascii_renderer_reset_fluid_ema(AsciiRenderer *renderer)
{
    if (!renderer) return;
    renderer->ema_valid = false;
}

typedef struct {
    int r0;
    int r1; /* inclusive */
} AsciiRowBand;

static int pack_ascii_grid(const AsciiRenderer *renderer, const AsciiGrid *grid,
                           int shadow_px, uint8_t *restrict dst_fg,
                           uint8_t *restrict dst_bg, uint8_t *restrict dst_meta,
                           AsciiRowBand out_bands[2])
{
    const int cols = grid->cols;
    const int rows = grid->rows;
    const AsciiCell *restrict cells = grid->cells;
    uint32_t *restrict fg32 = (uint32_t *)(void *)dst_fg;
    uint32_t *restrict bg32 = (uint32_t *)(void *)dst_bg;
    uint32_t *restrict meta32 = (uint32_t *)(void *)dst_meta;

    int band_count = 0;
    bool prev_row_raised = false;

    for (int r = 0; r < rows; r++) {
        const int row_base = r * cols;
        bool row_visible = false;
        bool cur_row_raised = false;
        bool prev_cell_raised = false;

        for (int c = 0; c < cols; c++) {
            const int i = row_base + c;
            const AsciiCell *cell = &cells[i];
            const uint32_t bg_u32 = (uint32_t)cell->bg.r | ((uint32_t)cell->bg.g << 8) |
                                    ((uint32_t)cell->bg.b << 16) | ((uint32_t)cell->bg.a << 24);
            const int cp = cell->codepoint;
            const bool has_glyph = (cp != 0 && cp != ' ' && cell->fg.a != 0);

            if (!has_glyph) {
                fg32[i] = 0u;
                bg32[i] = bg_u32;
                if (cell->bg.a != 0) row_visible = true;

                if (shadow_px > 0 && (prev_cell_raised || prev_row_raised)) {
                    uint8_t hint = 0u;
                    if (prev_cell_raised ||
                        (r > 0 && dst_meta[(i - cols) * 4 + 2] == 255u) ||
                        (c > 0 && r > 0 && dst_meta[(i - cols - 1) * 4 + 2] == 255u)) {
                        hint = 128u;
                        row_visible = true;
                    }
                    meta32[i] = (uint32_t)hint << 16;
                } else {
                    meta32[i] = 0u;
                }
                prev_cell_raised = false;
                continue;
            }

            row_visible = true;
            fg32[i] = (uint32_t)cell->fg.r | ((uint32_t)cell->fg.g << 8) |
                      ((uint32_t)cell->fg.b << 16) | ((uint32_t)cell->fg.a << 24);
            bg32[i] = bg_u32;

            const bool self_raised = ((cell->flags & CELL_FLAG_RAISED) != 0);
            uint8_t raised_hint = self_raised ? 255u : 0u;
            if (self_raised) {
                cur_row_raised = true;
            } else if (shadow_px > 0 && (prev_cell_raised || prev_row_raised)) {
                if (prev_cell_raised ||
                    (r > 0 && dst_meta[(i - cols) * 4 + 2] == 255u) ||
                    (c > 0 && r > 0 && dst_meta[(i - cols - 1) * 4 + 2] == 255u)) {
                    raised_hint = 128u;
                }
            }
            prev_cell_raised = self_raised;

            const uint16_t tile = lookup_tile(renderer, cp);
            /* atlas_cols is 32 */
            meta32[i] = (uint32_t)(tile & 31u) | ((uint32_t)(tile >> 5) << 8) |
                        ((uint32_t)raised_hint << 16) | (255u << 24);
        }
        prev_row_raised = cur_row_raised;

        if (row_visible) {
            if (band_count == 0) {
                out_bands[0].r0 = r;
                out_bands[0].r1 = r;
                band_count = 1;
            } else if (r <= out_bands[band_count - 1].r1 + 2) {
                out_bands[band_count - 1].r1 = r;
            } else if (band_count < 2) {
                out_bands[1].r0 = r;
                out_bands[1].r1 = r;
                band_count = 2;
            } else {
                /* Keep the largest gap split (typically top hero bar vs bottom HUD/content) */
                const int gap01 = out_bands[1].r0 - out_bands[0].r1;
                const int gap12 = r - out_bands[1].r1;
                if (gap01 <= gap12) {
                    out_bands[0].r1 = out_bands[1].r1;
                    out_bands[1].r0 = r;
                    out_bands[1].r1 = r;
                } else {
                    out_bands[1].r1 = r;
                }
            }
        }
    }
    return band_count;
}

static void draw_grid_slot(AsciiRenderer *renderer, const AsciiGrid *grid, int slot,
                           int shadow_px, Color shadow_color,
                           const AsciiRowBand *bands, int band_count)
{
    if (band_count <= 0) return;

    const float origin_v[2] = { grid->origin_x, grid->origin_y };
    const float cell_v[2] = { grid->cell_w, grid->cell_h };
    const float grid_v[2] = { (float)grid->cols, (float)grid->rows };
    const float tex_v[2] = { (float)renderer->tex_cap_cols, (float)renderer->tex_cap_rows };
    const float screen_v[2] = { (float)GetScreenWidth(), (float)GetScreenHeight() };
    const float render_v[2] = { (float)GetRenderWidth(), (float)GetRenderHeight() };
    const float atlas_v[2] = { (float)renderer->atlas_cols, (float)renderer->atlas_rows };
    const float tile_v[2] = { (float)renderer->tile_w, (float)renderer->tile_h };
    float shadow_col_v[4];
    color_to_vec4(shadow_color, shadow_col_v);

    rlEnableShader(renderer->shader.id);
    if (renderer->loc_grid_origin >= 0) rlSetUniform(renderer->loc_grid_origin, origin_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->loc_cell_size >= 0) rlSetUniform(renderer->loc_cell_size, cell_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->loc_grid_size >= 0) rlSetUniform(renderer->loc_grid_size, grid_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->loc_tex_size >= 0) rlSetUniform(renderer->loc_tex_size, tex_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->loc_screen_size >= 0) rlSetUniform(renderer->loc_screen_size, screen_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->loc_render_size >= 0) rlSetUniform(renderer->loc_render_size, render_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->loc_atlas_grid >= 0) rlSetUniform(renderer->loc_atlas_grid, atlas_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->loc_tile_size >= 0) rlSetUniform(renderer->loc_tile_size, tile_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->loc_shadow_px >= 0) rlSetUniform(renderer->loc_shadow_px, &shadow_px, SHADER_UNIFORM_INT, 1);
    if (renderer->loc_shadow_color >= 0) rlSetUniform(renderer->loc_shadow_color, shadow_col_v, SHADER_UNIFORM_VEC4, 1);
    rlDisableShader();

    /* Exact Porter-Duff source-over compositing so multi-pass UI + canvas layers
     * preserve destination alpha cleanly on transparent desktop windows */
    rlSetBlendFactorsSeparate(RL_SRC_ALPHA, RL_ONE_MINUS_SRC_ALPHA,
                              RL_ONE, RL_ONE_MINUS_SRC_ALPHA,
                              RL_FUNC_ADD, RL_FUNC_ADD);
    BeginBlendMode(BLEND_CUSTOM_SEPARATE);
    BeginShaderMode(renderer->shader);
    SetShaderValueTexture(renderer->shader, renderer->loc_tex_fg, renderer->tex_fg[slot]);
    SetShaderValueTexture(renderer->shader, renderer->loc_tex_bg, renderer->tex_bg[slot]);
    SetShaderValueTexture(renderer->shader, renderer->loc_tex_meta, renderer->tex_meta[slot]);
    SetShaderValueTexture(renderer->shader, renderer->loc_tex_atlas, renderer->atlas_rt.texture);

    const float qx0 = fmaxf(0.0f, floorf(grid->origin_x));
    const float qx1 = fminf(screen_v[0], ceilf(grid->origin_x + (float)grid->cols * grid->cell_w));
    const float qw = fmaxf(0.0f, qx1 - qx0);
    const float max_y = fminf(screen_v[1], ceilf(grid->origin_y + (float)grid->rows * grid->cell_h));

    for (int b = 0; b < band_count; b++) {
        const float qy0 = fmaxf(0.0f, floorf(grid->origin_y + (float)bands[b].r0 * grid->cell_h));
        const float qy1 = fminf(max_y, ceilf(grid->origin_y + (float)(bands[b].r1 + 1) * grid->cell_h));
        const float qh = fmaxf(0.0f, qy1 - qy0);
        if (qw > 0.0f && qh > 0.0f) {
            DrawTexturePro(renderer->white_tex,
                           (Rectangle){ 0.0f, 0.0f, 1.0f, 1.0f },
                           (Rectangle){ qx0, qy0, qw, qh },
                           (Vector2){ 0.0f, 0.0f }, 0.0f, WHITE);
        }
    }
    EndShaderMode();
    EndBlendMode();
}

static void update_fluid_ema_pass(AsciiRenderer *renderer, Texture2D raw_tex,
                                  int sim_nx, int sim_ny,
                                  int grid_cols, int grid_rows,
                                  const AppSettings *settings, float dt)
{
    if (!renderer || !renderer->fluid_gpu_ready || raw_tex.id == 0 || !settings) return;
    if (grid_cols < 1 || grid_rows < 1 || sim_nx < 2 || sim_ny < 2) return;

    if (!ensure_fluid_ema_targets(renderer, grid_cols, grid_rows)) {
        renderer->fluid_gpu_ready = false;
        return;
    }

    renderer->active_fluid_raw_tex = raw_tex;

    const float safe_dt = (dt <= 0.0f) ? (1.0f / 60.0f) : fminf(dt, 0.1f);
    const float alpha_rise = !renderer->ema_valid ? 1.0f
        : (settings->sim_paused ? 0.0f : (1.0f - expf(-safe_dt * 20.0f)));
    const float alpha_fall = !renderer->ema_valid ? 1.0f
        : (settings->sim_paused ? 0.0f : (1.0f - expf(-safe_dt * 11.0f)));

    const int src_ema = renderer->ema_slot;
    const int dst_ema = 1 - src_ema;
    const int has_prev = renderer->ema_valid ? 1 : 0;
    const int resized = (renderer->ema_valid &&
                         (renderer->ema_prev_cols != grid_cols ||
                          renderer->ema_prev_rows != grid_rows)) ? 1 : 0;
    const int prev_c = renderer->ema_valid ? renderer->ema_prev_cols : grid_cols;
    const int prev_r = renderer->ema_valid ? renderer->ema_prev_rows : grid_rows;
    const int viz_mode = (int)settings->sim_viz;

    const float grid_v[2] = { (float)grid_cols, (float)grid_rows };
    const float prev_v[2] = { (float)prev_c, (float)prev_r };
    const float sim_v[2] = { (float)sim_nx, (float)sim_ny };
    const float alpha_v[2] = { alpha_rise, alpha_fall };

    /* Direct static VAO pass into bottom-left (0..grid_cols, 0..grid_rows) of ping-pong EMA FBO */
    rlDrawRenderBatchActive();
    rlDisableColorBlend();
    rlDisableDepthTest();
    rlEnableVertexArray(renderer->fs_vao);
    rlEnableShader(renderer->fluid_ema_shader.id);

    if (renderer->ema_loc_grid_size >= 0) rlSetUniform(renderer->ema_loc_grid_size, grid_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->ema_loc_prev_grid_size >= 0) rlSetUniform(renderer->ema_loc_prev_grid_size, prev_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->ema_loc_sim_size >= 0) rlSetUniform(renderer->ema_loc_sim_size, sim_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->ema_loc_alpha >= 0) rlSetUniform(renderer->ema_loc_alpha, alpha_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->ema_loc_has_prev >= 0) rlSetUniform(renderer->ema_loc_has_prev, &has_prev, SHADER_UNIFORM_INT, 1);
    if (renderer->ema_loc_resized >= 0) rlSetUniform(renderer->ema_loc_resized, &resized, SHADER_UNIFORM_INT, 1);
    if (renderer->ema_loc_viz_mode >= 0) rlSetUniform(renderer->ema_loc_viz_mode, &viz_mode, SHADER_UNIFORM_INT, 1);

    rlActiveTextureSlot(0);
    rlEnableTexture(raw_tex.id);
    rlActiveTextureSlot(1);
    rlEnableTexture(renderer->fluid_ema_rt[src_ema].texture.id);

    rlEnableFramebuffer(renderer->fluid_ema_rt[dst_ema].id);
    rlViewport(0, 0, grid_cols, grid_rows);
    rlDrawVertexArray(0, 3);

    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlDisableTexture();
    rlDisableVertexArray();
    rlDisableShader();
    rlDisableFramebuffer();
    rlViewport(0, 0, GetRenderWidth(), GetRenderHeight());
    rlEnableColorBlend();

    renderer->ema_slot = dst_ema;
    renderer->ema_prev_cols = grid_cols;
    renderer->ema_prev_rows = grid_rows;
    renderer->ema_valid = true;
}

void ascii_renderer_prepare_fluid(AsciiRenderer *renderer, const FluidWorld *sim,
                                  int grid_cols, int grid_rows,
                                  const AppSettings *settings, float dt)
{
    if (!renderer || !renderer->fluid_gpu_ready || !sim || !settings) return;
    if (grid_cols < 1 || grid_rows < 1 || sim->nx < 2 || sim->ny < 2) return;

    if (!ensure_fluid_raw_textures(renderer, sim->nx, sim->ny)) {
        renderer->fluid_gpu_ready = false;
        return;
    }

    fluid_render_pack_gpu_field(sim, settings, renderer->buf_fluid_raw);

    const int raw_slot = (renderer->fluid_raw_slot + 1) % ASCII_RENDERER_FLUID_SLOTS;
    renderer->fluid_raw_slot = raw_slot;
    const Rectangle raw_rect = { 0.0f, 0.0f, (float)sim->nx, (float)sim->ny };
    UpdateTextureRec(renderer->tex_fluid_raw[raw_slot], raw_rect, renderer->buf_fluid_raw);

    update_fluid_ema_pass(renderer, renderer->tex_fluid_raw[raw_slot],
                          sim->nx, sim->ny, grid_cols, grid_rows, settings, dt);
}

void ascii_renderer_prepare_fluid_tex(AsciiRenderer *renderer, Texture2D raw_tex,
                                      int sim_nx, int sim_ny,
                                      int grid_cols, int grid_rows,
                                      const AppSettings *settings, float dt)
{
    update_fluid_ema_pass(renderer, raw_tex, sim_nx, sim_ny, grid_cols, grid_rows, settings, dt);
}

void ascii_renderer_draw_fluid_canvas(AsciiRenderer *renderer, const AsciiGrid *overlay_grid,
                                      const AppSettings *settings, const ThemePalette *palette,
                                      const GlyphSet *glyphs, Color grid_bg, float dot_opacity,
                                      float font_size, int shadow_px, Color shadow_color)
{
    if (!renderer || !overlay_grid || !overlay_grid->cells || !settings || !palette || !glyphs) return;

    if (!renderer->fluid_gpu_ready || !renderer->ema_valid ||
        !ensure_cell_textures(renderer, overlay_grid->cols, overlay_grid->rows)) {
        ascii_renderer_draw(renderer, overlay_grid, font_size, shadow_px, shadow_color);
        return;
    }

    /* Pack sparse overlay grid once into dirty row bands; share tex_meta[slot] with fluid cell resolve */
    AsciiRowBand ov_bands[2];
    const int ov_band_count = pack_ascii_grid(renderer, overlay_grid, shadow_px,
                                              renderer->buf_fg, renderer->buf_bg,
                                              renderer->buf_meta, ov_bands);
    const int slot = renderer->tex_slot;
    renderer->tex_slot = (renderer->tex_slot + 1) % ASCII_RENDERER_TEX_SLOTS;

    const int cols = overlay_grid->cols;
    const int rows = overlay_grid->rows;
    const Rectangle full_rect = { 0.0f, 0.0f, (float)cols, (float)rows };
    UpdateTextureRec(renderer->tex_meta[slot], full_rect, renderer->buf_meta);
    for (int b = 0; b < ov_band_count; b++) {
        const int bh = ov_bands[b].r1 - ov_bands[b].r0 + 1;
        const size_t byte_off = (size_t)ov_bands[b].r0 * (size_t)cols * 4u;
        const Rectangle band_rect = { 0.0f, (float)ov_bands[b].r0, (float)cols, (float)bh };
        UpdateTextureRec(renderer->tex_fg[slot], band_rect, renderer->buf_fg + byte_off);
        UpdateTextureRec(renderer->tex_bg[slot], band_rect, renderer->buf_bg + byte_off);
    }

    /* Resolve palette & extra glyph tile indices on CPU so fragment shader does zero LUT work */
    const bool use_unicode = (settings->charset == CHARSET_UNICODE);
    int palette_tiles[16];
    memset(palette_tiles, 0, sizeof(palette_tiles));
    int palette_count = 0;

    if (settings->sim_viz == SIM_VIZ_SURFACE_FOAM) {
        if (settings->sim_palette == SIM_PALETTE_TONAL_ASCII) {
            static const char k_tonal[14] = {
                '.', ',', ':', ';', '-', '~', '=', '+', '*', 'o', 'O', '#', '%', '@'
            };
            palette_count = 14;
            for (int i = 0; i < 14; i++) palette_tiles[i] = (int)lookup_tile(renderer, (int)k_tonal[i]);
        } else if (settings->sim_palette == SIM_PALETTE_HALFTONE) {
            if (use_unicode) {
                static const int k_hu[5] = { 0x00B7, 0x2591, 0x2592, 0x2593, 0x2588 };
                palette_count = 5;
                for (int i = 0; i < 5; i++) palette_tiles[i] = (int)lookup_tile(renderer, k_hu[i]);
            } else {
                static const char k_ha[6] = { '.', ':', '-', '=', '+', '#' };
                palette_count = 6;
                for (int i = 0; i < 6; i++) palette_tiles[i] = (int)lookup_tile(renderer, (int)k_ha[i]);
            }
        } else if (settings->sim_palette == SIM_PALETTE_CONTOUR) {
            if (use_unicode) {
                palette_count = 3;
                palette_tiles[0] = (int)lookup_tile(renderer, glyphs->shade_light);
                palette_tiles[1] = (int)lookup_tile(renderer, glyphs->shade_med);
                palette_tiles[2] = (int)lookup_tile(renderer, glyphs->shade_heavy);
            } else {
                palette_count = 4;
                palette_tiles[0] = (int)lookup_tile(renderer, ':');
                palette_tiles[1] = (int)lookup_tile(renderer, '-');
                palette_tiles[2] = (int)lookup_tile(renderer, '=');
                palette_tiles[3] = (int)lookup_tile(renderer, '#');
            }
        }
    } else if (settings->sim_viz == SIM_VIZ_VELOCITY_FLOW) {
        palette_count = 8;
        if (use_unicode) {
            static const int k_u[8] = { 0x2190, '\\', 0x2191, '/', 0x2192, '\\', 0x2193, '/' };
            for (int i = 0; i < 8; i++) palette_tiles[i] = (int)lookup_tile(renderer, k_u[i]);
        } else {
            static const int k_a[8] = { '<', '\\', '^', '/', '>', '\\', 'v', '/' };
            for (int i = 0; i < 8; i++) palette_tiles[i] = (int)lookup_tile(renderer, k_a[i]);
        }
    } else {
        palette_count = 5;
        palette_tiles[0] = (int)lookup_tile(renderer, use_unicode ? glyphs->shade_heavy : '@');
        palette_tiles[1] = (int)lookup_tile(renderer, '+');
        palette_tiles[2] = (int)lookup_tile(renderer, '-');
        palette_tiles[3] = (int)lookup_tile(renderer, use_unicode ? glyphs->block_full : '#');
        palette_tiles[4] = (int)lookup_tile(renderer, use_unicode ? glyphs->shade_light : ':');
    }

    int extra_tiles[8];
    extra_tiles[0] = (int)lookup_tile(renderer, '*');
    extra_tiles[1] = (int)lookup_tile(renderer, use_unicode ? 0x00B0 : 'o');
    extra_tiles[2] = (int)lookup_tile(renderer, use_unicode ? 0x00B7 : '.');
    extra_tiles[3] = (int)lookup_tile(renderer, '/');
    extra_tiles[4] = (int)lookup_tile(renderer, '\\');
    extra_tiles[5] = (int)lookup_tile(renderer, use_unicode ? 0x2248 : '~');
    extra_tiles[6] = (int)lookup_tile(renderer, '-');
    extra_tiles[7] = (int)lookup_tile(renderer, '_');

    const int dot_tile = extra_tiles[2];
    const int braille_base = (int)renderer->lut_braille[0];
    const int viz_mode = (int)settings->sim_viz;
    const int palette_mode = (int)settings->sim_palette;
    const int grav_dir = (int)settings->sim_gravity_dir;

    const Color dot_col = (dot_opacity > 0.01f)
        ? util_scale_alpha(palette->stipple, 0.24f * dot_opacity)
        : BLANK;

    const float origin_v[2] = { overlay_grid->origin_x, overlay_grid->origin_y };
    const float cell_v[2] = { overlay_grid->cell_w, overlay_grid->cell_h };
    const float grid_v[2] = { (float)cols, (float)rows };
    const float screen_v[2] = { (float)GetScreenWidth(), (float)GetScreenHeight() };
    const float render_v[2] = { (float)GetRenderWidth(), (float)GetRenderHeight() };
    const float atlas_v[2] = { (float)renderer->atlas_cols, (float)renderer->atlas_rows };
    const float tile_v[2] = { (float)renderer->tile_w, (float)renderer->tile_h };

    float grid_bg_v[4], dot_col_v[4], w_deep_v[4], w_mid_v[4], w_crest_v[4], w_foam_v[4], acc_v[4], mut_v[4];
    color_to_vec4(grid_bg, grid_bg_v);
    color_to_vec4(dot_col, dot_col_v);
    color_to_vec4(palette->water_deep, w_deep_v);
    color_to_vec4(palette->water_mid, w_mid_v);
    color_to_vec4(palette->water_crest, w_crest_v);
    color_to_vec4(palette->water_foam, w_foam_v);
    color_to_vec4(palette->accent, acc_v);
    color_to_vec4(palette->text_muted, mut_v);

    /* Pass 1A: Cell-resolution MRT resolve (cols x rows — ~300x fewer pixels than screen!).
     * Computes Braille 8-dot mask, crest neighbors, viz mode & color gradient ONCE per cell. */
    rlDrawRenderBatchActive();
    rlDisableColorBlend();
    rlDisableDepthTest();
    rlEnableVertexArray(renderer->fs_vao);
    rlEnableShader(renderer->fluid_cell_shader.id);

    if (renderer->fcell_loc_grid_size >= 0) rlSetUniform(renderer->fcell_loc_grid_size, grid_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->fcell_loc_atlas_grid >= 0) rlSetUniform(renderer->fcell_loc_atlas_grid, atlas_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->fcell_loc_viz_mode >= 0) rlSetUniform(renderer->fcell_loc_viz_mode, &viz_mode, SHADER_UNIFORM_INT, 1);
    if (renderer->fcell_loc_palette_mode >= 0) rlSetUniform(renderer->fcell_loc_palette_mode, &palette_mode, SHADER_UNIFORM_INT, 1);
    if (renderer->fcell_loc_gravity_dir >= 0) rlSetUniform(renderer->fcell_loc_gravity_dir, &grav_dir, SHADER_UNIFORM_INT, 1);
    if (renderer->fcell_loc_braille_base >= 0) rlSetUniform(renderer->fcell_loc_braille_base, &braille_base, SHADER_UNIFORM_INT, 1);
    if (renderer->fcell_loc_palette_count >= 0) rlSetUniform(renderer->fcell_loc_palette_count, &palette_count, SHADER_UNIFORM_INT, 1);
    if (renderer->fcell_loc_palette_tiles >= 0) rlSetUniform(renderer->fcell_loc_palette_tiles, palette_tiles, SHADER_UNIFORM_INT, 16);
    if (renderer->fcell_loc_extra_tiles >= 0) rlSetUniform(renderer->fcell_loc_extra_tiles, extra_tiles, SHADER_UNIFORM_INT, 8);
    if (renderer->fcell_loc_dot_tile >= 0) rlSetUniform(renderer->fcell_loc_dot_tile, &dot_tile, SHADER_UNIFORM_INT, 1);
    if (renderer->fcell_loc_dot_color >= 0) rlSetUniform(renderer->fcell_loc_dot_color, dot_col_v, SHADER_UNIFORM_VEC4, 1);
    if (renderer->fcell_loc_water_deep >= 0) rlSetUniform(renderer->fcell_loc_water_deep, w_deep_v, SHADER_UNIFORM_VEC4, 1);
    if (renderer->fcell_loc_water_mid >= 0) rlSetUniform(renderer->fcell_loc_water_mid, w_mid_v, SHADER_UNIFORM_VEC4, 1);
    if (renderer->fcell_loc_water_crest >= 0) rlSetUniform(renderer->fcell_loc_water_crest, w_crest_v, SHADER_UNIFORM_VEC4, 1);
    if (renderer->fcell_loc_water_foam >= 0) rlSetUniform(renderer->fcell_loc_water_foam, w_foam_v, SHADER_UNIFORM_VEC4, 1);
    if (renderer->fcell_loc_accent >= 0) rlSetUniform(renderer->fcell_loc_accent, acc_v, SHADER_UNIFORM_VEC4, 1);
    if (renderer->fcell_loc_text_muted >= 0) rlSetUniform(renderer->fcell_loc_text_muted, mut_v, SHADER_UNIFORM_VEC4, 1);

    rlActiveTextureSlot(0);
    rlEnableTexture(renderer->active_fluid_raw_tex.id);
    rlActiveTextureSlot(1);
    rlEnableTexture(renderer->fluid_ema_rt[renderer->ema_slot].texture.id);
    rlActiveTextureSlot(2);
    rlEnableTexture(renderer->tex_meta[slot].id);

    rlEnableFramebuffer(renderer->fluid_cell_fbo);
    rlViewport(0, 0, cols, rows);
    rlDrawVertexArray(0, 3);

    rlActiveTextureSlot(2);
    rlDisableTexture();
    rlActiveTextureSlot(1);
    rlDisableTexture();
    rlActiveTextureSlot(0);
    rlDisableTexture();
    rlDisableVertexArray();
    rlDisableShader();
    rlDisableFramebuffer();
    rlViewport(0, 0, GetRenderWidth(), GetRenderHeight());
    rlEnableColorBlend();

    /* Pass 1B: Ultra-thin screen draw (1 fetch on empty air, 3 fetches on wet pixels) */
    Shader fs = renderer->fluid_draw_shader;
    rlEnableShader(fs.id);
    if (renderer->fdraw_loc_grid_origin >= 0) rlSetUniform(renderer->fdraw_loc_grid_origin, origin_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->fdraw_loc_cell_size >= 0) rlSetUniform(renderer->fdraw_loc_cell_size, cell_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->fdraw_loc_grid_size >= 0) rlSetUniform(renderer->fdraw_loc_grid_size, grid_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->fdraw_loc_screen_size >= 0) rlSetUniform(renderer->fdraw_loc_screen_size, screen_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->fdraw_loc_render_size >= 0) rlSetUniform(renderer->fdraw_loc_render_size, render_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->fdraw_loc_atlas_grid >= 0) rlSetUniform(renderer->fdraw_loc_atlas_grid, atlas_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->fdraw_loc_tile_size >= 0) rlSetUniform(renderer->fdraw_loc_tile_size, tile_v, SHADER_UNIFORM_VEC2, 1);
    if (renderer->fdraw_loc_grid_bg >= 0) rlSetUniform(renderer->fdraw_loc_grid_bg, grid_bg_v, SHADER_UNIFORM_VEC4, 1);
    rlDisableShader();

    rlSetBlendFactorsSeparate(RL_SRC_ALPHA, RL_ONE_MINUS_SRC_ALPHA,
                              RL_ONE, RL_ONE_MINUS_SRC_ALPHA,
                              RL_FUNC_ADD, RL_FUNC_ADD);
    BeginBlendMode(BLEND_CUSTOM_SEPARATE);
    BeginShaderMode(fs);
    SetShaderValueTexture(fs, renderer->fdraw_loc_tex_cell_fg, renderer->fluid_cell_fg_tex);
    SetShaderValueTexture(fs, renderer->fdraw_loc_tex_cell_meta, renderer->fluid_cell_meta_tex);

    const float fx0 = fmaxf(0.0f, floorf(overlay_grid->origin_x));
    const float fy0 = fmaxf(0.0f, floorf(overlay_grid->origin_y));
    const float fx1 = fminf(screen_v[0], ceilf(overlay_grid->origin_x + (float)cols * overlay_grid->cell_w));
    const float fy1 = fminf(screen_v[1], ceilf(overlay_grid->origin_y + (float)rows * overlay_grid->cell_h));
    if (fx1 > fx0 && fy1 > fy0) {
        DrawTexturePro(renderer->atlas_rt.texture,
                       (Rectangle){ 0.0f, 0.0f, 1.0f, 1.0f },
                       (Rectangle){ fx0, fy0, fx1 - fx0, fy1 - fy0 },
                       (Vector2){ 0.0f, 0.0f }, 0.0f, WHITE);
    }
    EndShaderMode();
    EndBlendMode();

    /* Pass 2: Sparse overlay glyphs + raised drop shadows (dirty row bands only) */
    if (ov_band_count > 0) {
        draw_grid_slot(renderer, overlay_grid, slot, shadow_px, shadow_color, ov_bands, ov_band_count);
    }
}

static void render_cpu_fallback(const AsciiRenderer *renderer, const AsciiGrid *grid,
                                float font_size, int shadow_px, Color shadow_color)
{
    for (int r = 0; r < grid->rows; r++) {
        const float py = grid->origin_y + (float)r * grid->cell_h;
        const int row_base = r * grid->cols;
        for (int c = 0; c < grid->cols; c++) {
            const AsciiCell *cell = &grid->cells[row_base + c];
            if (cell->bg.a == 0) continue;

            const float px = grid->origin_x + (float)c * grid->cell_w;
            DrawRectangle((int)px, (int)py, (int)ceilf(grid->cell_w), (int)ceilf(grid->cell_h), cell->bg);
        }
    }

    for (int r = 0; r < grid->rows; r++) {
        const float py = grid->origin_y + (float)r * grid->cell_h;
        const int row_base = r * grid->cols;
        for (int c = 0; c < grid->cols; c++) {
            const AsciiCell *cell = &grid->cells[row_base + c];
            if (cell->codepoint == ' ' || cell->codepoint == 0 || cell->fg.a == 0) continue;

            const Vector2 pos = {
                grid->origin_x + (float)c * grid->cell_w,
                py
            };

            if ((cell->flags & CELL_FLAG_RAISED) != 0 && shadow_px > 0) {
                for (int offset = shadow_px; offset >= 1; offset--) {
                    const Vector2 spos = { pos.x + (float)offset, pos.y + (float)offset };
                    DrawTextCodepoint(renderer->font, cell->codepoint, spos, font_size, shadow_color);
                }
            }

            if (cell->codepoint >= 0x2800 && cell->codepoint <= 0x28FF) {
                draw_braille_glyph(cell->codepoint - 0x2800, pos.x, pos.y,
                                   grid->cell_w, grid->cell_h, cell->fg);
            } else {
                DrawTextCodepoint(renderer->font, cell->codepoint, pos, font_size, cell->fg);
            }
        }
    }
}

void ascii_renderer_draw(AsciiRenderer *renderer, const AsciiGrid *grid,
                         float font_size, int shadow_px, Color shadow_color)
{
    if (!renderer || !grid || !grid->cells) return;

    if (!renderer->gpu_ready || !ensure_cell_textures(renderer, grid->cols, grid->rows)) {
        render_cpu_fallback(renderer, grid, font_size, shadow_px, shadow_color);
        return;
    }

    AsciiRowBand bands[2];
    const int band_count = pack_ascii_grid(renderer, grid, shadow_px,
                                           renderer->buf_fg, renderer->buf_bg,
                                           renderer->buf_meta, bands);
    if (band_count <= 0) {
        return;
    }

    const int slot = renderer->tex_slot;
    renderer->tex_slot = (renderer->tex_slot + 1) % ASCII_RENDERER_TEX_SLOTS;

    const int cols = grid->cols;
    for (int b = 0; b < band_count; b++) {
        const int bh = bands[b].r1 - bands[b].r0 + 1;
        const size_t byte_off = (size_t)bands[b].r0 * (size_t)cols * 4u;
        const Rectangle band_rect = { 0.0f, (float)bands[b].r0, (float)cols, (float)bh };
        UpdateTextureRec(renderer->tex_fg[slot], band_rect, renderer->buf_fg + byte_off);
        UpdateTextureRec(renderer->tex_bg[slot], band_rect, renderer->buf_bg + byte_off);
        UpdateTextureRec(renderer->tex_meta[slot], band_rect, renderer->buf_meta + byte_off);
    }

    draw_grid_slot(renderer, grid, slot, shadow_px, shadow_color, bands, band_count);
}
