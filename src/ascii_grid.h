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

#define ASCII_GRID_TEX_SLOTS 3

typedef struct {
    bool ready;
    bool textures_dirty;
    int tex_cap_cols;
    int tex_cap_rows;
    int tex_slot;
    int atlas_cols;
    int atlas_rows;
    int tile_w;
    int tile_h;

    RenderTexture2D atlas_rt;
    Texture2D white_tex;
    Texture2D tex_fg[ASCII_GRID_TEX_SLOTS];
    Texture2D tex_bg[ASCII_GRID_TEX_SLOTS];
    Texture2D tex_meta[ASCII_GRID_TEX_SLOTS];
    Shader shader;

    int loc_tex_fg;
    int loc_tex_bg;
    int loc_tex_meta;
    int loc_tex_atlas;
    int loc_grid_origin;
    int loc_cell_size;
    int loc_grid_size;
    int loc_tex_size;
    int loc_screen_size;
    int loc_render_size;
    int loc_atlas_grid;
    int loc_tile_size;
    int loc_shadow_px;
    int loc_shadow_color;

    uint8_t *buf_fg;
    uint8_t *buf_bg;
    uint8_t *buf_meta;
    int buf_capacity;

    uint16_t lut_ascii[128];
    uint16_t lut_box[256];
    uint16_t lut_braille[256];
    int extra_cp[32];
    uint16_t extra_tile[32];
    int extra_count;
} AsciiGridGpu;

typedef struct {
    int cols;
    int rows;
    float cell_w;
    float cell_h;
    float origin_x;
    float origin_y;
    AsciiCell *cells;
    int capacity;
    AsciiGridGpu gpu;
} AsciiGrid;

void ascii_grid_init(AsciiGrid *grid);
bool ascii_grid_init_gpu(AsciiGrid *grid, Font font, const int *codepoints, int cp_count);
void ascii_grid_free(AsciiGrid *grid);
bool ascii_grid_resize(AsciiGrid *grid, int screen_w, int screen_h, float cell_w, float cell_h);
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
void ascii_grid_render(AsciiGrid *grid, Font font, float font_size,
                       int shadow_px, Color shadow_color);

#endif /* ASCIIUI_GRID_H */
