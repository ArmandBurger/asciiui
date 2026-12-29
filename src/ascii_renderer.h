#ifndef ASCIIUI_RENDERER_H
#define ASCIIUI_RENDERER_H

#include "ascii_grid.h"
#include "raylib.h"

#include <stdbool.h>
#include <stdint.h>

/* 2 passes/frame (canvas + UI) x 3 frames in flight */
#define ASCII_RENDERER_TEX_SLOTS 6

typedef struct {
    Font font;
    bool custom_font_loaded;
    float glyph_aspect;

    bool gpu_ready;
    int tex_cap_cols;
    int tex_cap_rows;
    int tex_slot;
    int atlas_cols;
    int atlas_rows;
    int tile_w;
    int tile_h;

    RenderTexture2D atlas_rt;
    Texture2D white_tex;
    Texture2D tex_fg[ASCII_RENDERER_TEX_SLOTS];
    Texture2D tex_bg[ASCII_RENDERER_TEX_SLOTS];
    Texture2D tex_meta[ASCII_RENDERER_TEX_SLOTS];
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
} AsciiRenderer;

bool ascii_renderer_init(AsciiRenderer *renderer);
void ascii_renderer_free(AsciiRenderer *renderer);

void ascii_renderer_draw(AsciiRenderer *renderer, const AsciiGrid *grid,
                         float font_size, int shadow_px, Color shadow_color);

#endif /* ASCIIUI_RENDERER_H */
