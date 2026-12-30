#ifndef ASCIIUI_GRID_H
#define ASCIIUI_GRID_H

#include "raylib.h"
#include "theme.h"

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    CELL_FLAG_NONE = 0,
    CELL_FLAG_RAISED = 1 << 0
} CellFlags;

typedef struct {
    int codepoint;
    Color fg;
    Color bg;
    uint8_t flags;
} AsciiCell;

typedef struct {
    int cols;
    int rows;
    float cell_w;
    float cell_h;
    float origin_x;
    float origin_y;
    AsciiCell *cells;
    int capacity;
} AsciiGrid;

void ascii_grid_init(AsciiGrid *grid);
void ascii_grid_free(AsciiGrid *grid);
bool ascii_grid_resize(AsciiGrid *grid, int screen_w, int screen_h, float cell_w, float cell_h);
bool ascii_grid_resize_rect(AsciiGrid *grid, float area_x, float area_y,
                            float area_w, float area_h, float cell_w, float cell_h);
void ascii_grid_clear(AsciiGrid *grid, Color bg);

void ascii_grid_set(AsciiGrid *grid, int col, int row, int codepoint, Color fg, Color bg, uint8_t flags);
void ascii_grid_fill_rect(AsciiGrid *grid, int x, int y, int w, int h,
                          int codepoint, Color fg, Color bg, uint8_t flags);
void ascii_grid_put_str(AsciiGrid *grid, int col, int row, const char *utf8,
                        Color fg, Color bg, uint8_t flags);
void ascii_grid_put_str_clipped(AsciiGrid *grid, int col, int row, int max_cols,
                                const char *utf8, Color fg, Color bg, uint8_t flags);
void ascii_grid_put_str_decoded(AsciiGrid *grid, int col, int row, int max_cols,
                                const char *utf8, float reveal, unsigned int seed,
                                Color fg, Color bg, uint8_t flags);

void ascii_grid_draw_hline(AsciiGrid *grid, int x, int y, int w,
                           int codepoint, Color fg, Color bg, uint8_t flags);
void ascii_grid_draw_box(AsciiGrid *grid, int x, int y, int w, int h,
                         const GlyphSet *g, bool double_line,
                         Color fg, Color bg, uint8_t flags);
void ascii_grid_draw_stipple_band(AsciiGrid *grid, int x, int y, int w,
                                  const GlyphSet *g, Color fg, Color bg);
void ascii_grid_draw_stipple_shadow(AsciiGrid *grid, int x, int y, int w, int h,
                                    const GlyphSet *g, Color stipple_fg, Color shadow_bg);
void ascii_grid_draw_marquee(AsciiGrid *grid, int x, int y, int w,
                             const char *phrase, double time_sec, float speed_cps,
                             Color fg, Color bg);
void ascii_grid_draw_slider(AsciiGrid *grid, int x, int y, int bar_w, float t,
                            const GlyphSet *g, Color fg, Color accent_fg, Color bg);

bool ascii_grid_screen_to_cell(const AsciiGrid *grid, Vector2 pos, int *out_col, int *out_row);

#endif /* ASCIIUI_GRID_H */
