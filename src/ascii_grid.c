#include "ascii_grid.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char *const k_grid_fragment_shader =
#ifdef PLATFORM_WEB
    "#version 300 es\n"
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "precision highp float;\n"
    "#else\n"
    "precision mediump float;\n"
    "#endif\n"
#else
    "#version 330\n"
#endif
    "in vec2 fragTexCoord;\n"
    "in vec4 fragColor;\n"
    "out vec4 finalColor;\n"
    "\n"
    "uniform sampler2D texture0;\n"
    "uniform sampler2D u_tex_fg;\n"
    "uniform sampler2D u_tex_bg;\n"
    "uniform sampler2D u_tex_meta;\n"
    "uniform sampler2D u_tex_atlas;\n"
    "\n"
    "uniform vec2 u_grid_origin;\n"
    "uniform vec2 u_cell_size;\n"
    "uniform vec2 u_grid_size;\n"
    "uniform vec2 u_tex_size;\n"
    "uniform vec2 u_screen_size;\n"
    "uniform vec2 u_render_size;\n"
    "uniform vec2 u_atlas_grid;\n"
    "uniform vec2 u_tile_size;\n"
    "uniform int u_shadow_px;\n"
    "uniform vec4 u_shadow_color;\n"
    "\n"
    "float sample_glyph_at(vec2 px, out vec4 out_fg, out vec4 out_bg, out float out_raised)\n"
    "{\n"
    "    vec2 rel = (px - u_grid_origin) / u_cell_size;\n"
    "    if (rel.x < 0.0 || rel.y < 0.0 || rel.x >= u_grid_size.x || rel.y >= u_grid_size.y) {\n"
    "        out_fg = vec4(0.0);\n"
    "        out_bg = vec4(0.0);\n"
    "        out_raised = 0.0;\n"
    "        return 0.0;\n"
    "    }\n"
    "    vec2 cell_idx = floor(rel);\n"
    "    vec2 cell_uv = (cell_idx + vec2(0.5)) / u_tex_size;\n"
    "    out_fg = texture(u_tex_fg, cell_uv);\n"
    "    out_bg = texture(u_tex_bg, cell_uv);\n"
    "    vec4 meta = texture(u_tex_meta, cell_uv);\n"
    "    out_raised = meta.b;\n"
    "    if (meta.a < 0.5) return 0.0;\n"
    "    vec2 f = fract(rel);\n"
    "    vec2 half_texel = vec2(0.5) / u_tile_size;\n"
    "    f = clamp(f, half_texel, vec2(1.0) - half_texel);\n"
    "    float tx = floor(meta.r * 255.0 + 0.5);\n"
    "    float ty = floor(meta.g * 255.0 + 0.5);\n"
    "    float au = (tx + f.x) / u_atlas_grid.x;\n"
    "    float av = 1.0 - (ty + f.y) / u_atlas_grid.y;\n"
    "    return texture(u_tex_atlas, vec2(au, av)).a;\n"
    "}\n"
    "\n"
    "void main()\n"
    "{\n"
    "    vec2 uv_screen = vec2(gl_FragCoord.x / u_render_size.x, 1.0 - gl_FragCoord.y / u_render_size.y);\n"
    "    vec2 screen_px = uv_screen * u_screen_size;\n"
    "    vec4 fg;\n"
    "    vec4 bg;\n"
    "    float raised_hint;\n"
    "    float glyph_a = sample_glyph_at(screen_px, fg, bg, raised_hint);\n"
    "\n"
    "    if (bg.a < 0.002 && (glyph_a < 0.002 || fg.a < 0.002) && raised_hint < 0.25) {\n"
    "        discard;\n"
    "    }\n"
    "\n"
    "    float shadow_a = 0.0;\n"
    "    if (u_shadow_px > 0 && raised_hint > 0.25) {\n"
    "        for (int s = 1; s <= 5; s++) {\n"
    "            if (s > u_shadow_px) break;\n"
    "            vec4 s_fg;\n"
    "            vec4 s_bg;\n"
    "            float s_raised;\n"
    "            float ga = sample_glyph_at(screen_px - vec2(float(s)), s_fg, s_bg, s_raised);\n"
    "            if (s_raised > 0.75) {\n"
    "                shadow_a = max(shadow_a, ga * s_fg.a);\n"
    "            }\n"
    "        }\n"
    "    }\n"
    "\n"
    "    vec4 col = bg;\n"
    "    if (shadow_a > 0.002) {\n"
    "        float sa = shadow_a * u_shadow_color.a;\n"
    "        float oa = sa + col.a * (1.0 - sa);\n"
    "        vec3 orgb = (oa > 0.0001)\n"
    "            ? (u_shadow_color.rgb * sa + col.rgb * col.a * (1.0 - sa)) / oa\n"
    "            : vec3(0.0);\n"
    "        col = vec4(orgb, oa);\n"
    "    }\n"
    "    if (glyph_a > 0.002 && fg.a > 0.002) {\n"
    "        float fa = glyph_a * fg.a;\n"
    "        float oa = fa + col.a * (1.0 - fa);\n"
    "        vec3 orgb = (oa > 0.0001)\n"
    "            ? (fg.rgb * fa + col.rgb * col.a * (1.0 - fa)) / oa\n"
    "            : vec3(0.0);\n"
    "        col = vec4(orgb, oa);\n"
    "    }\n"
    "\n"
    "    if (col.a < 0.002) discard;\n"
    "    finalColor = col;\n"
    "}\n";

static bool in_bounds(const AsciiGrid *grid, int col, int row)
{
    return grid != NULL &&
           col >= 0 && col < grid->cols &&
           row >= 0 && row < grid->rows;
}

static int scramble_glyph(unsigned int hash)
{
    static const char k_pool[] = "+-*:/=#01<>[]|.";
    const unsigned int count = (unsigned int)(sizeof(k_pool) - 1);
    return (int)k_pool[hash % count];
}

static uint16_t lookup_tile(const AsciiGridGpu *gpu, int cp)
{
    if (cp >= 0 && cp < 128) return gpu->lut_ascii[cp];
    if (cp >= 0x2500 && cp <= 0x25FF) return gpu->lut_box[cp - 0x2500];
    if (cp >= 0x2800 && cp <= 0x28FF) return gpu->lut_braille[cp - 0x2800];
    for (int i = 0; i < gpu->extra_count; i++) {
        if (gpu->extra_cp[i] == cp) return gpu->extra_tile[i];
    }
    return gpu->lut_ascii['?'];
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

static void unload_gpu_cell_textures(AsciiGridGpu *gpu)
{
    for (int s = 0; s < ASCII_GRID_TEX_SLOTS; s++) {
        if (gpu->tex_fg[s].id != 0) {
            UnloadTexture(gpu->tex_fg[s]);
            gpu->tex_fg[s].id = 0;
        }
        if (gpu->tex_bg[s].id != 0) {
            UnloadTexture(gpu->tex_bg[s]);
            gpu->tex_bg[s].id = 0;
        }
        if (gpu->tex_meta[s].id != 0) {
            UnloadTexture(gpu->tex_meta[s]);
            gpu->tex_meta[s].id = 0;
        }
    }
    gpu->tex_cap_cols = 0;
    gpu->tex_cap_rows = 0;
    gpu->tex_slot = 0;
}

static int round_up_64(int v, int min_v)
{
    if (v < min_v) v = min_v;
    return ((v + 63) / 64) * 64;
}

static bool ensure_gpu_cell_textures(AsciiGrid *grid)
{
    AsciiGridGpu *gpu = &grid->gpu;
    const int needed = grid->cols * grid->rows;
    if (needed > gpu->buf_capacity) {
        const size_t bytes = (size_t)needed * 4u;
        uint8_t *nf = (uint8_t *)realloc(gpu->buf_fg, bytes);
        uint8_t *nb = (uint8_t *)realloc(gpu->buf_bg, bytes);
        uint8_t *nm = (uint8_t *)realloc(gpu->buf_meta, bytes);
        if (!nf || !nb || !nm) {
            if (nf) gpu->buf_fg = nf;
            if (nb) gpu->buf_bg = nb;
            if (nm) gpu->buf_meta = nm;
            return false;
        }
        gpu->buf_fg = nf;
        gpu->buf_bg = nb;
        gpu->buf_meta = nm;
        gpu->buf_capacity = needed;
    }

    if (!gpu->textures_dirty &&
        grid->cols <= gpu->tex_cap_cols &&
        grid->rows <= gpu->tex_cap_rows) {
        return true;
    }

    const int new_cap_cols = round_up_64(grid->cols, 256);
    const int new_cap_rows = round_up_64(grid->rows, 128);
    if (gpu->tex_cap_cols >= new_cap_cols && gpu->tex_cap_rows >= new_cap_rows &&
        gpu->tex_fg[0].id != 0) {
        gpu->textures_dirty = false;
        return true;
    }

    unload_gpu_cell_textures(gpu);

    Image blank_img = GenImageColor(new_cap_cols, new_cap_rows, BLANK);
    for (int s = 0; s < ASCII_GRID_TEX_SLOTS; s++) {
        gpu->tex_fg[s] = LoadTextureFromImage(blank_img);
        gpu->tex_bg[s] = LoadTextureFromImage(blank_img);
        gpu->tex_meta[s] = LoadTextureFromImage(blank_img);

        SetTextureFilter(gpu->tex_fg[s], TEXTURE_FILTER_POINT);
        SetTextureFilter(gpu->tex_bg[s], TEXTURE_FILTER_POINT);
        SetTextureFilter(gpu->tex_meta[s], TEXTURE_FILTER_POINT);
        SetTextureWrap(gpu->tex_fg[s], TEXTURE_WRAP_CLAMP);
        SetTextureWrap(gpu->tex_bg[s], TEXTURE_WRAP_CLAMP);
        SetTextureWrap(gpu->tex_meta[s], TEXTURE_WRAP_CLAMP);
    }
    UnloadImage(blank_img);

    gpu->tex_cap_cols = new_cap_cols;
    gpu->tex_cap_rows = new_cap_rows;
    gpu->textures_dirty = false;
    return true;
}

void ascii_grid_init(AsciiGrid *grid)
{
    if (!grid) return;
    memset(grid, 0, sizeof(*grid));
}

bool ascii_grid_init_gpu(AsciiGrid *grid, Font font, const int *codepoints, int cp_count)
{
    if (!grid || !codepoints || cp_count <= 0) return false;

    AsciiGridGpu *gpu = &grid->gpu;
    gpu->shader = LoadShaderFromMemory(NULL, k_grid_fragment_shader);
    if (gpu->shader.id == 0) {
        gpu->ready = false;
        return false;
    }

    const int tile_h = 44;
    const float measured_w = MeasureTextEx(font, "M", (float)tile_h, 0.0f).x;
    const int tile_w = (measured_w > 4.0f) ? (int)ceilf(measured_w) : 27;

    const int atlas_cols = 32;
    const int atlas_rows = (cp_count + atlas_cols - 1) / atlas_cols;

    gpu->atlas_cols = atlas_cols;
    gpu->atlas_rows = atlas_rows;
    gpu->tile_w = tile_w;
    gpu->tile_h = tile_h;

    gpu->atlas_rt = LoadRenderTexture(atlas_cols * tile_w, atlas_rows * tile_h);
    if (gpu->atlas_rt.id == 0) {
        UnloadShader(gpu->shader);
        gpu->shader.id = 0;
        gpu->ready = false;
        return false;
    }

    SetTextureFilter(gpu->atlas_rt.texture, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(gpu->atlas_rt.texture, TEXTURE_WRAP_CLAMP);

    memset(gpu->lut_ascii, 0, sizeof(gpu->lut_ascii));
    memset(gpu->lut_box, 0, sizeof(gpu->lut_box));
    memset(gpu->lut_braille, 0, sizeof(gpu->lut_braille));
    gpu->extra_count = 0;

    BeginTextureMode(gpu->atlas_rt);
    ClearBackground(BLANK);
    for (int i = 0; i < cp_count; i++) {
        const int cp = codepoints[i];
        const int tx = i % atlas_cols;
        const int ty = i / atlas_cols;
        const Vector2 pos = { (float)(tx * tile_w), (float)(ty * tile_h) };

        if (cp >= 0x2800 && cp <= 0x28FF) {
            draw_braille_glyph(cp - 0x2800, pos.x, pos.y, (float)tile_w, (float)tile_h, WHITE);
            gpu->lut_braille[cp - 0x2800] = (uint16_t)i;
        } else {
            DrawTextCodepoint(font, cp, pos, (float)tile_h, WHITE);
            if (cp >= 0 && cp < 128) {
                gpu->lut_ascii[cp] = (uint16_t)i;
            } else if (cp >= 0x2500 && cp <= 0x25FF) {
                gpu->lut_box[cp - 0x2500] = (uint16_t)i;
            } else if (gpu->extra_count < 32) {
                gpu->extra_cp[gpu->extra_count] = cp;
                gpu->extra_tile[gpu->extra_count] = (uint16_t)i;
                gpu->extra_count++;
            }
        }
    }
    EndTextureMode();

    Image white_img = GenImageColor(1, 1, WHITE);
    gpu->white_tex = LoadTextureFromImage(white_img);
    UnloadImage(white_img);

    gpu->loc_tex_fg = GetShaderLocation(gpu->shader, "u_tex_fg");
    gpu->loc_tex_bg = GetShaderLocation(gpu->shader, "u_tex_bg");
    gpu->loc_tex_meta = GetShaderLocation(gpu->shader, "u_tex_meta");
    gpu->loc_tex_atlas = GetShaderLocation(gpu->shader, "u_tex_atlas");
    gpu->loc_grid_origin = GetShaderLocation(gpu->shader, "u_grid_origin");
    gpu->loc_cell_size = GetShaderLocation(gpu->shader, "u_cell_size");
    gpu->loc_grid_size = GetShaderLocation(gpu->shader, "u_grid_size");
    gpu->loc_tex_size = GetShaderLocation(gpu->shader, "u_tex_size");
    gpu->loc_screen_size = GetShaderLocation(gpu->shader, "u_screen_size");
    gpu->loc_render_size = GetShaderLocation(gpu->shader, "u_render_size");
    gpu->loc_atlas_grid = GetShaderLocation(gpu->shader, "u_atlas_grid");
    gpu->loc_tile_size = GetShaderLocation(gpu->shader, "u_tile_size");
    gpu->loc_shadow_px = GetShaderLocation(gpu->shader, "u_shadow_px");
    gpu->loc_shadow_color = GetShaderLocation(gpu->shader, "u_shadow_color");

    gpu->textures_dirty = true;
    gpu->ready = true;
    return true;
}

void ascii_grid_free(AsciiGrid *grid)
{
    if (!grid) return;

    AsciiGridGpu *gpu = &grid->gpu;
    unload_gpu_cell_textures(gpu);
    if (gpu->white_tex.id != 0) UnloadTexture(gpu->white_tex);
    if (gpu->atlas_rt.id != 0) UnloadRenderTexture(gpu->atlas_rt);
    if (gpu->shader.id != 0) UnloadShader(gpu->shader);
    free(gpu->buf_fg);
    free(gpu->buf_bg);
    free(gpu->buf_meta);

    free(grid->cells);
    memset(grid, 0, sizeof(*grid));
}

bool ascii_grid_resize(AsciiGrid *grid, int screen_w, int screen_h, float cell_w, float cell_h)
{
    if (!grid || cell_w < 1.0f || cell_h < 1.0f) return false;

    int cols = (int)floorf((float)screen_w / cell_w);
    int rows = (int)floorf((float)screen_h / cell_h);
    if (cols < 1) cols = 1;
    if (rows < 1) rows = 1;

    const int needed = cols * rows;
    if (needed > grid->capacity) {
        AsciiCell *resized = (AsciiCell *)realloc(grid->cells, (size_t)needed * sizeof(AsciiCell));
        if (!resized) return false;
        grid->cells = resized;
        grid->capacity = needed;
    }

    if (cols > grid->gpu.tex_cap_cols || rows > grid->gpu.tex_cap_rows) {
        grid->gpu.textures_dirty = true;
    }

    grid->cols = cols;
    grid->rows = rows;
    grid->cell_w = cell_w;
    grid->cell_h = cell_h;
    grid->origin_x = floorf(((float)screen_w - (float)cols * cell_w) * 0.5f);
    grid->origin_y = floorf(((float)screen_h - (float)rows * cell_h) * 0.5f);
    return true;
}

void ascii_grid_clear(AsciiGrid *grid, Color bg)
{
    if (!grid || !grid->cells) return;
    const int total = grid->cols * grid->rows;
    for (int i = 0; i < total; i++) {
        grid->cells[i].codepoint = ' ';
        grid->cells[i].fg = BLANK;
        grid->cells[i].bg = bg;
        grid->cells[i].flags = CELL_FLAG_NONE;
    }
}

void ascii_grid_set(AsciiGrid *grid, int col, int row, int codepoint, Color fg, Color bg, uint8_t flags)
{
    if (!in_bounds(grid, col, row)) return;
    AsciiCell *cell = &grid->cells[row * grid->cols + col];
    cell->codepoint = codepoint;
    cell->fg = fg;
    cell->bg = bg;
    cell->flags = flags;
}

void ascii_grid_fill_rect(AsciiGrid *grid, int x, int y, int w, int h,
                          int codepoint, Color fg, Color bg, uint8_t flags)
{
    if (!grid || w <= 0 || h <= 0) return;
    for (int r = y; r < y + h; r++) {
        for (int c = x; c < x + w; c++) {
            ascii_grid_set(grid, c, r, codepoint, fg, bg, flags);
        }
    }
}

void ascii_grid_put_str(AsciiGrid *grid, int col, int row, const char *utf8,
                        Color fg, Color bg, uint8_t flags)
{
    if (!grid || !utf8) return;
    int c = col;
    const char *ptr = utf8;
    while (*ptr != '\0') {
        int cp_size = 0;
        const int cp = GetCodepointNext(ptr, &cp_size);
        if (cp_size <= 0) break;
        ascii_grid_set(grid, c, row, cp, fg, bg, flags);
        c++;
        ptr += cp_size;
    }
}

void ascii_grid_put_str_clipped(AsciiGrid *grid, int col, int row, int max_cols,
                                const char *utf8, Color fg, Color bg, uint8_t flags)
{
    if (!grid || !utf8 || max_cols <= 0) return;
    int drawn = 0;
    const char *ptr = utf8;
    while (*ptr != '\0' && drawn < max_cols) {
        int cp_size = 0;
        const int cp = GetCodepointNext(ptr, &cp_size);
        if (cp_size <= 0) break;
        ascii_grid_set(grid, col + drawn, row, cp, fg, bg, flags);
        drawn++;
        ptr += cp_size;
    }
}

void ascii_grid_put_str_decoded(AsciiGrid *grid, int col, int row, int max_cols,
                                const char *utf8, float reveal, unsigned int seed,
                                Color fg, Color bg, uint8_t flags)
{
    if (!grid || !utf8 || max_cols <= 0) return;
    if (reveal >= 0.999f) {
        ascii_grid_put_str_clipped(grid, col, row, max_cols, utf8, fg, bg, flags);
        return;
    }

    int total_cp = GetCodepointCount(utf8);
    if (total_cp > max_cols) total_cp = max_cols;
    if (total_cp <= 0) return;

    const float sweep = reveal * (float)total_cp;
    int drawn = 0;
    const char *ptr = utf8;
    while (*ptr != '\0' && drawn < max_cols) {
        int cp_size = 0;
        int cp = GetCodepointNext(ptr, &cp_size);
        if (cp_size <= 0) break;

        if (cp != ' ') {
            if ((float)drawn > sweep + 2.5f) {
                cp = ' ';
            } else if ((float)drawn > sweep) {
                const unsigned int h = seed * 2654435761u + (unsigned int)drawn * 37u;
                cp = scramble_glyph(h);
            }
        }

        ascii_grid_set(grid, col + drawn, row, cp, fg, bg, flags);
        drawn++;
        ptr += cp_size;
    }
}

void ascii_grid_draw_hline(AsciiGrid *grid, int x, int y, int w,
                           int codepoint, Color fg, Color bg, uint8_t flags)
{
    if (!grid || w <= 0) return;
    for (int c = x; c < x + w; c++) {
        ascii_grid_set(grid, c, y, codepoint, fg, bg, flags);
    }
}

void ascii_grid_draw_box(AsciiGrid *grid, int x, int y, int w, int h,
                         const GlyphSet *g, bool double_line,
                         Color fg, Color bg, uint8_t flags)
{
    if (!grid || !g || w < 2 || h < 2) return;

    const int tl = double_line ? g->d_tl : g->tl;
    const int tr = double_line ? g->d_tr : g->tr;
    const int bl = double_line ? g->d_bl : g->bl;
    const int br = double_line ? g->d_br : g->br;
    const int hz = double_line ? g->d_h  : g->h;
    const int vt = double_line ? g->d_v  : g->v;

    ascii_grid_set(grid, x, y, tl, fg, bg, flags);
    ascii_grid_set(grid, x + w - 1, y, tr, fg, bg, flags);
    ascii_grid_set(grid, x, y + h - 1, bl, fg, bg, flags);
    ascii_grid_set(grid, x + w - 1, y + h - 1, br, fg, bg, flags);

    for (int c = x + 1; c < x + w - 1; c++) {
        ascii_grid_set(grid, c, y, hz, fg, bg, flags);
        ascii_grid_set(grid, c, y + h - 1, hz, fg, bg, flags);
    }
    for (int r = y + 1; r < y + h - 1; r++) {
        ascii_grid_set(grid, x, r, vt, fg, bg, flags);
        ascii_grid_set(grid, x + w - 1, r, vt, fg, bg, flags);
    }
}

void ascii_grid_draw_stipple_band(AsciiGrid *grid, int x, int y, int w,
                                  const GlyphSet *g, Color fg, Color bg)
{
    if (!grid || !g || w <= 0) return;
    for (int i = 0; i < w; i++) {
        const int block = (i / 6) % 2;
        const int cp = (block == 0) ? g->shade_med : g->shade_light;
        ascii_grid_set(grid, x + i, y, cp, fg, bg, CELL_FLAG_NONE);
    }
}

void ascii_grid_draw_stipple_shadow(AsciiGrid *grid, int x, int y, int w, int h,
                                    const GlyphSet *g, Color stipple_fg, Color shadow_bg)
{
    if (!grid || !g || w <= 0 || h <= 0) return;

    for (int r = y + 1; r <= y + h; r++) {
        ascii_grid_set(grid, x + w, r, g->shade_med, stipple_fg, shadow_bg, CELL_FLAG_NONE);
        ascii_grid_set(grid, x + w + 1, r, g->shade_light, stipple_fg, BLANK, CELL_FLAG_NONE);
    }

    for (int c = x + 2; c < x + w; c++) {
        ascii_grid_set(grid, c, y + h, g->shade_med, stipple_fg, shadow_bg, CELL_FLAG_NONE);
    }
}

void ascii_grid_draw_marquee(AsciiGrid *grid, int x, int y, int w,
                             const char *phrase, double time_sec, float speed_cps,
                             Color fg, Color bg)
{
    if (!grid || !phrase || w <= 0) return;
    const int len = (int)strlen(phrase);
    if (len <= 0) return;

    int offset = 0;
    if (speed_cps > 0.0f) {
        offset = (int)floor(time_sec * (double)speed_cps) % len;
        if (offset < 0) offset += len;
    }

    for (int i = 0; i < w; i++) {
        const unsigned char ch = (unsigned char)phrase[(offset + i) % len];
        ascii_grid_set(grid, x + i, y, (int)ch, fg, bg, CELL_FLAG_NONE);
    }
}

void ascii_grid_draw_slider(AsciiGrid *grid, int x, int y, int bar_w, float t,
                            const GlyphSet *g, Color fg, Color accent_fg, Color bg)
{
    if (!grid || !g || bar_w < 3) return;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;

    ascii_grid_set(grid, x, y, '[', fg, bg, CELL_FLAG_NONE);
    ascii_grid_set(grid, x + bar_w - 1, y, ']', fg, bg, CELL_FLAG_NONE);

    const int inner = bar_w - 2;
    const int filled = (int)roundf(t * (float)inner);
    for (int i = 0; i < inner; i++) {
        int cp = g->slider_empty;
        Color cell_fg = fg;
        if (i < filled - 1) {
            cp = g->slider_fill;
            cell_fg = accent_fg;
        } else if (i == filled - 1 && filled > 0) {
            cp = g->slider_knob;
            cell_fg = accent_fg;
        }
        ascii_grid_set(grid, x + 1 + i, y, cp, cell_fg, bg, CELL_FLAG_NONE);
    }
}

bool ascii_grid_screen_to_cell(const AsciiGrid *grid, Vector2 pos, int *out_col, int *out_row)
{
    if (!grid || grid->cell_w < 1.0f || grid->cell_h < 1.0f) return false;

    const int col = (int)floorf((pos.x - grid->origin_x) / grid->cell_w);
    const int row = (int)floorf((pos.y - grid->origin_y) / grid->cell_h);
    if (!in_bounds(grid, col, row)) return false;

    if (out_col) *out_col = col;
    if (out_row) *out_row = row;
    return true;
}

static void ascii_grid_render_cpu(const AsciiGrid *grid, Font font, float font_size,
                                  int shadow_px, Color shadow_color)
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
                    DrawTextCodepoint(font, cell->codepoint, spos, font_size, shadow_color);
                }
            }

            if (cell->codepoint >= 0x2800 && cell->codepoint <= 0x28FF) {
                draw_braille_glyph(cell->codepoint - 0x2800, pos.x, pos.y,
                                   grid->cell_w, grid->cell_h, cell->fg);
            } else {
                DrawTextCodepoint(font, cell->codepoint, pos, font_size, cell->fg);
            }
        }
    }
}

void ascii_grid_render(AsciiGrid *grid, Font font, float font_size,
                       int shadow_px, Color shadow_color)
{
    if (!grid || !grid->cells) return;

    if (!grid->gpu.ready || !ensure_gpu_cell_textures(grid)) {
        ascii_grid_render_cpu(grid, font, font_size, shadow_px, shadow_color);
        return;
    }

    AsciiGridGpu *gpu = &grid->gpu;
    const int atlas_cols = gpu->atlas_cols;

    uint8_t *dst_fg = gpu->buf_fg;
    uint8_t *dst_bg = gpu->buf_bg;
    uint8_t *dst_meta = gpu->buf_meta;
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
                const uint16_t tile = lookup_tile(gpu, cell->codepoint);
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

    const int slot = gpu->tex_slot;
    gpu->tex_slot = (gpu->tex_slot + 1) % ASCII_GRID_TEX_SLOTS;

    const Rectangle upload_rect = { 0.0f, 0.0f, (float)grid->cols, (float)grid->rows };
    UpdateTextureRec(gpu->tex_fg[slot], upload_rect, gpu->buf_fg);
    UpdateTextureRec(gpu->tex_bg[slot], upload_rect, gpu->buf_bg);
    UpdateTextureRec(gpu->tex_meta[slot], upload_rect, gpu->buf_meta);

    const float origin_v[2] = { grid->origin_x, grid->origin_y };
    const float cell_v[2] = { grid->cell_w, grid->cell_h };
    const float grid_v[2] = { (float)grid->cols, (float)grid->rows };
    const float tex_v[2] = { (float)gpu->tex_cap_cols, (float)gpu->tex_cap_rows };
    const float screen_v[2] = { (float)GetScreenWidth(), (float)GetScreenHeight() };
    const float render_v[2] = { (float)GetRenderWidth(), (float)GetRenderHeight() };
    const float atlas_v[2] = { (float)gpu->atlas_cols, (float)gpu->atlas_rows };
    const float tile_v[2] = { (float)gpu->tile_w, (float)gpu->tile_h };
    const float shadow_col_v[4] = {
        (float)shadow_color.r / 255.0f,
        (float)shadow_color.g / 255.0f,
        (float)shadow_color.b / 255.0f,
        (float)shadow_color.a / 255.0f
    };

    SetShaderValue(gpu->shader, gpu->loc_grid_origin, origin_v, SHADER_UNIFORM_VEC2);
    SetShaderValue(gpu->shader, gpu->loc_cell_size, cell_v, SHADER_UNIFORM_VEC2);
    SetShaderValue(gpu->shader, gpu->loc_grid_size, grid_v, SHADER_UNIFORM_VEC2);
    SetShaderValue(gpu->shader, gpu->loc_tex_size, tex_v, SHADER_UNIFORM_VEC2);
    SetShaderValue(gpu->shader, gpu->loc_screen_size, screen_v, SHADER_UNIFORM_VEC2);
    SetShaderValue(gpu->shader, gpu->loc_render_size, render_v, SHADER_UNIFORM_VEC2);
    SetShaderValue(gpu->shader, gpu->loc_atlas_grid, atlas_v, SHADER_UNIFORM_VEC2);
    SetShaderValue(gpu->shader, gpu->loc_tile_size, tile_v, SHADER_UNIFORM_VEC2);
    SetShaderValue(gpu->shader, gpu->loc_shadow_px, &shadow_px, SHADER_UNIFORM_INT);
    SetShaderValue(gpu->shader, gpu->loc_shadow_color, shadow_col_v, SHADER_UNIFORM_VEC4);

    BeginShaderMode(gpu->shader);
    SetShaderValueTexture(gpu->shader, gpu->loc_tex_fg, gpu->tex_fg[slot]);
    SetShaderValueTexture(gpu->shader, gpu->loc_tex_bg, gpu->tex_bg[slot]);
    SetShaderValueTexture(gpu->shader, gpu->loc_tex_meta, gpu->tex_meta[slot]);
    SetShaderValueTexture(gpu->shader, gpu->loc_tex_atlas, gpu->atlas_rt.texture);

    DrawTexturePro(gpu->white_tex,
                   (Rectangle){ 0.0f, 0.0f, 1.0f, 1.0f },
                   (Rectangle){ 0.0f, 0.0f, screen_v[0], screen_v[1] },
                   (Vector2){ 0.0f, 0.0f }, 0.0f, WHITE);
    EndShaderMode();
}
