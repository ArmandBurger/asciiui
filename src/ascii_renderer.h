#ifndef ASCIIUI_RENDERER_H
#define ASCIIUI_RENDERER_H

#include "ascii_grid.h"
#include "config.h"
#include "fluid_world.h"
#include "raylib.h"
#include "theme.h"

#include <stdbool.h>
#include <stdint.h>

/* 2 passes/frame (canvas + UI) x 3 frames in flight */
#define ASCII_RENDERER_TEX_SLOTS   6
#define ASCII_RENDERER_FLUID_SLOTS 3

typedef struct {
    Font font;
    bool custom_font_loaded;
    float glyph_aspect;

    bool gpu_ready;
    bool fluid_gpu_ready;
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

    /* Tier 3: GPU Fluid-to-ASCII pipeline (raw sim upload + 16-bit EMA + MRT cell resolve + thin draw) */
    Shader fluid_ema_shader;
    Shader fluid_cell_shader;
    Shader fluid_draw_shader;
    unsigned int fs_vao;
    unsigned int fs_vbo;

    Texture2D tex_fluid_raw[ASCII_RENDERER_FLUID_SLOTS];
    Texture2D active_fluid_raw_tex;
    int fluid_raw_w;
    int fluid_raw_h;
    int fluid_raw_slot;
    uint8_t *buf_fluid_raw;
    int buf_fluid_cap;

    RenderTexture2D fluid_ema_rt[2];
    unsigned int fluid_cell_fbo;
    Texture2D fluid_cell_fg_tex;
    Texture2D fluid_cell_meta_tex;
    int ema_cap_cols;
    int ema_cap_rows;
    int ema_prev_cols;
    int ema_prev_rows;
    int ema_slot;
    bool ema_valid;

    /* fluid_ema.frag uniform locations */
    int ema_loc_tex_raw;
    int ema_loc_tex_prev;
    int ema_loc_grid_size;
    int ema_loc_prev_grid_size;
    int ema_loc_sim_size;
    int ema_loc_alpha;
    int ema_loc_has_prev;
    int ema_loc_resized;
    int ema_loc_viz_mode;

    /* fluid_cell.frag (cell-resolution MRT resolve) uniform locations */
    int fcell_loc_tex_raw;
    int fcell_loc_tex_ema;
    int fcell_loc_tex_overlay_meta;
    int fcell_loc_grid_size;
    int fcell_loc_atlas_grid;
    int fcell_loc_viz_mode;
    int fcell_loc_palette_mode;
    int fcell_loc_gravity_dir;
    int fcell_loc_braille_base;
    int fcell_loc_palette_count;
    int fcell_loc_palette_tiles;
    int fcell_loc_extra_tiles;
    int fcell_loc_dot_tile;
    int fcell_loc_dot_color;
    int fcell_loc_water_deep;
    int fcell_loc_water_mid;
    int fcell_loc_water_crest;
    int fcell_loc_water_foam;
    int fcell_loc_accent;
    int fcell_loc_text_muted;

    /* fluid_draw.frag (ultra-thin fullscreen pass) uniform locations */
    int fdraw_loc_tex_cell_fg;
    int fdraw_loc_tex_cell_meta;
    int fdraw_loc_grid_origin;
    int fdraw_loc_cell_size;
    int fdraw_loc_grid_size;
    int fdraw_loc_screen_size;
    int fdraw_loc_render_size;
    int fdraw_loc_atlas_grid;
    int fdraw_loc_tile_size;
    int fdraw_loc_grid_bg;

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
void ascii_renderer_reset_fluid_ema(AsciiRenderer *renderer);

/* Upload raw CPU sim field and update GPU 16-bit temporal EMA FBO (call BEFORE BeginDrawing) */
void ascii_renderer_prepare_fluid(AsciiRenderer *renderer, const FluidWorld *sim,
                                  int grid_cols, int grid_rows,
                                  const AppSettings *settings, float dt);

/* Feed a GPU-resident RGBA8 fluid texture directly into the 16-bit EMA FBO (zero CPU upload) */
void ascii_renderer_prepare_fluid_tex(AsciiRenderer *renderer, Texture2D raw_tex,
                                      int sim_nx, int sim_ny,
                                      int grid_cols, int grid_rows,
                                      const AppSettings *settings, float dt);

/* Render GPU Fluid-to-ASCII pass + sparse overlay canvas grid (call INSIDE BeginDrawing) */
void ascii_renderer_draw_fluid_canvas(AsciiRenderer *renderer, const AsciiGrid *overlay_grid,
                                      const AppSettings *settings, const ThemePalette *palette,
                                      const GlyphSet *glyphs, Color grid_bg, float dot_opacity,
                                      float font_size, int shadow_px, Color shadow_color);

void ascii_renderer_draw(AsciiRenderer *renderer, const AsciiGrid *grid,
                         float font_size, int shadow_px, Color shadow_color);

#endif /* ASCIIUI_RENDERER_H */
