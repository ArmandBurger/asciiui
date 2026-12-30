#include "ascii_grid.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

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

void ascii_grid_init(AsciiGrid *grid)
{
    if (!grid) return;
    memset(grid, 0, sizeof(*grid));
}

void ascii_grid_free(AsciiGrid *grid)
{
    if (!grid) return;
    free(grid->cells);
    memset(grid, 0, sizeof(*grid));
}

bool ascii_grid_resize_rect(AsciiGrid *grid, float area_x, float area_y,
                            float area_w, float area_h, float cell_w, float cell_h)
{
    if (!grid || cell_w < 1.0f || cell_h < 1.0f) return false;
    if (area_w < cell_w) area_w = cell_w;
    if (area_h < cell_h) area_h = cell_h;

    int cols = (int)floorf(area_w / cell_w);
    int rows = (int)floorf(area_h / cell_h);
    if (cols < 1) cols = 1;
    if (rows < 1) rows = 1;

    const int needed = cols * rows;
    if (needed > grid->capacity) {
        AsciiCell *resized = (AsciiCell *)realloc(grid->cells, (size_t)needed * sizeof(AsciiCell));
        if (!resized) return false;
        grid->cells = resized;
        grid->capacity = needed;
    }

    grid->cols = cols;
    grid->rows = rows;
    grid->cell_w = cell_w;
    grid->cell_h = cell_h;
    grid->origin_x = area_x + floorf((area_w - (float)cols * cell_w) * 0.5f);
    grid->origin_y = area_y + floorf((area_h - (float)rows * cell_h) * 0.5f);
    return true;
}

bool ascii_grid_resize(AsciiGrid *grid, int screen_w, int screen_h, float cell_w, float cell_h)
{
    return ascii_grid_resize_rect(grid, 0.0f, 0.0f, (float)screen_w, (float)screen_h, cell_w, cell_h);
}

void ascii_grid_clear(AsciiGrid *grid, Color bg)
{
    if (!grid || !grid->cells) return;
    const int total = grid->cols * grid->rows;
    if (bg.a == 0 && bg.r == 0 && bg.g == 0 && bg.b == 0) {
        memset(grid->cells, 0, (size_t)total * sizeof(AsciiCell));
        return;
    }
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
