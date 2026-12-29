#include "ascii_renderer.h"
#include "ascii_grid_shader.h"
#include "rlgl.h"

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

static Shader load_grid_shader(void)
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
    const size_t body_len = sizeof(k_ascii_grid_frag_src) - 1;
    char *full_src = (char *)malloc(hdr_len + body_len + 1);
    if (!full_src) return (Shader){ 0 };

    memcpy(full_src, k_header, hdr_len);
    memcpy(full_src + hdr_len, k_ascii_grid_frag_src, body_len + 1);

    Shader shader = LoadShaderFromMemory(NULL, full_src);
    free(full_src);
    return shader;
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

static bool init_gpu_pipeline(AsciiRenderer *r, const int *codepoints, int cp_count)
{
    r->shader = load_grid_shader();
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
    if (renderer->white_tex.id != 0) UnloadTexture(renderer->white_tex);
    if (renderer->atlas_rt.id != 0) UnloadRenderTexture(renderer->atlas_rt);
    if (renderer->shader.id != 0) UnloadShader(renderer->shader);
    free(renderer->buf_fg);
    free(renderer->buf_bg);
    free(renderer->buf_meta);

    if (renderer->custom_font_loaded) {
        UnloadFont(renderer->font);
    }
    memset(renderer, 0, sizeof(*renderer));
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

    const int atlas_cols = renderer->atlas_cols;
    uint8_t *dst_fg = renderer->buf_fg;
    uint8_t *dst_bg = renderer->buf_bg;
    uint8_t *dst_meta = renderer->buf_meta;
    const AsciiCell *cells = grid->cells;

    const int cols = grid->cols;
    const int rows = grid->rows;

    for (int r = 0; r < rows; r++) {
        const int row_base = r * cols;
        for (int c = 0; c < cols; c++) {
            const int i = row_base + c;
            const AsciiCell *cell = &cells[i];
            const int o = i * 4;

            dst_fg[o + 0] = cell->fg.r;
            dst_fg[o + 1] = cell->fg.g;
            dst_fg[o + 2] = cell->fg.b;
            dst_fg[o + 3] = cell->fg.a;

            dst_bg[o + 0] = cell->bg.r;
            dst_bg[o + 1] = cell->bg.g;
            dst_bg[o + 2] = cell->bg.b;
            dst_bg[o + 3] = cell->bg.a;

            const bool has_glyph = (cell->codepoint != ' ' && cell->codepoint != 0 && cell->fg.a != 0);
            const bool self_raised = has_glyph && ((cell->flags & CELL_FLAG_RAISED) != 0);
            uint8_t raised_hint = self_raised ? 255u : 0u;
            if (!self_raised && shadow_px > 0) {
                if ((c > 0 && dst_meta[(i - 1) * 4 + 2] == 255u) ||
                    (r > 0 && dst_meta[(i - cols) * 4 + 2] == 255u) ||
                    (c > 0 && r > 0 && dst_meta[(i - cols - 1) * 4 + 2] == 255u)) {
                    raised_hint = 128u;
                }
            }

            if (has_glyph) {
                const uint16_t tile = lookup_tile(renderer, cell->codepoint);
                dst_meta[o + 0] = (uint8_t)(tile % atlas_cols);
                dst_meta[o + 1] = (uint8_t)(tile / atlas_cols);
                dst_meta[o + 2] = raised_hint;
                dst_meta[o + 3] = 255u;
            } else {
                dst_meta[o + 0] = 0u;
                dst_meta[o + 1] = 0u;
                dst_meta[o + 2] = raised_hint;
                dst_meta[o + 3] = 0u;
            }
        }
    }

    const int slot = renderer->tex_slot;
    renderer->tex_slot = (renderer->tex_slot + 1) % ASCII_RENDERER_TEX_SLOTS;

    const Rectangle upload_rect = { 0.0f, 0.0f, (float)grid->cols, (float)grid->rows };
    UpdateTextureRec(renderer->tex_fg[slot], upload_rect, renderer->buf_fg);
    UpdateTextureRec(renderer->tex_bg[slot], upload_rect, renderer->buf_bg);
    UpdateTextureRec(renderer->tex_meta[slot], upload_rect, renderer->buf_meta);

    const float origin_v[2] = { grid->origin_x, grid->origin_y };
    const float cell_v[2] = { grid->cell_w, grid->cell_h };
    const float grid_v[2] = { (float)grid->cols, (float)grid->rows };
    const float tex_v[2] = { (float)renderer->tex_cap_cols, (float)renderer->tex_cap_rows };
    const float screen_v[2] = { (float)GetScreenWidth(), (float)GetScreenHeight() };
    const float render_v[2] = { (float)GetRenderWidth(), (float)GetRenderHeight() };
    const float atlas_v[2] = { (float)renderer->atlas_cols, (float)renderer->atlas_rows };
    const float tile_v[2] = { (float)renderer->tile_w, (float)renderer->tile_h };
    const float shadow_col_v[4] = {
        (float)shadow_color.r / 255.0f,
        (float)shadow_color.g / 255.0f,
        (float)shadow_color.b / 255.0f,
        (float)shadow_color.a / 255.0f
    };

    SetShaderValue(renderer->shader, renderer->loc_grid_origin, origin_v, SHADER_UNIFORM_VEC2);
    SetShaderValue(renderer->shader, renderer->loc_cell_size, cell_v, SHADER_UNIFORM_VEC2);
    SetShaderValue(renderer->shader, renderer->loc_grid_size, grid_v, SHADER_UNIFORM_VEC2);
    SetShaderValue(renderer->shader, renderer->loc_tex_size, tex_v, SHADER_UNIFORM_VEC2);
    SetShaderValue(renderer->shader, renderer->loc_screen_size, screen_v, SHADER_UNIFORM_VEC2);
    SetShaderValue(renderer->shader, renderer->loc_render_size, render_v, SHADER_UNIFORM_VEC2);
    SetShaderValue(renderer->shader, renderer->loc_atlas_grid, atlas_v, SHADER_UNIFORM_VEC2);
    SetShaderValue(renderer->shader, renderer->loc_tile_size, tile_v, SHADER_UNIFORM_VEC2);
    SetShaderValue(renderer->shader, renderer->loc_shadow_px, &shadow_px, SHADER_UNIFORM_INT);
    SetShaderValue(renderer->shader, renderer->loc_shadow_color, shadow_col_v, SHADER_UNIFORM_VEC4);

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

    DrawTexturePro(renderer->white_tex,
                   (Rectangle){ 0.0f, 0.0f, 1.0f, 1.0f },
                   (Rectangle){ 0.0f, 0.0f, screen_v[0], screen_v[1] },
                   (Vector2){ 0.0f, 0.0f }, 0.0f, WHITE);
    EndShaderMode();
    EndBlendMode();
}
