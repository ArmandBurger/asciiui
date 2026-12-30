#ifndef ASCIIUI_FLUID_RENDER_H
#define ASCIIUI_FLUID_RENDER_H

#include "ascii_grid.h"
#include "fluid_world.h"
#include "theme.h"

typedef struct {
    int i0_c, i0_l, i0_r;
    int i0_br0, i0_br1;
    int cell_i0;
    float fx_c, fx_l, fx_r;
    float fx_br0, fx_br1;
} FluidColLut;

typedef struct {
    /* Temporal EMA smoothing buffers sized to the ASCII grid (zero 280Hz flicker) */
    float *smooth_dens;
    float *smooth_speed;
    int smooth_cols;
    int smooth_rows;
    int smooth_cap;

    /* Precomputed per-column bilinear lookup table (rebuilt only on grid/sim resize) */
    FluidColLut *col_lut;
    int lut_cols;
    int lut_snx;
} FluidRenderState;

void fluid_render_init(FluidRenderState *state);
void fluid_render_free(FluidRenderState *state);
void fluid_render_reset_smoothing(FluidRenderState *state);

typedef struct {
    bool active;
    SimTool tool;
    float gx, gy;
    char letter_char;
    int letter_scale;
    LetterBodyMode letter_mode;
    AsimFlowNodeKind flow_kind;
    bool grav_hover_letter;
    char grav_hover_char;
    bool at_limit;
} FluidCursorPreview;

/* Packs raw MAC-APIC fluid fields (density, velocity/vorticity, foam/pressure) into an snx*sny RGBA8 GPU texture */
void fluid_render_pack_gpu_field(const FluidWorld *sim, const AppSettings *settings, uint8_t *out_rgba);

/* Draws only sparse overlays (user walls, nozzles, flow nodes, rigid letters, gravity well, cursor ghost) */
void fluid_render_overlays_to_grid(AsciiGrid *grid, const FluidWorld *sim,
                                   const AppSettings *settings, const ThemePalette *palette,
                                   const GlyphSet *glyphs, const FluidCursorPreview *preview);

/* Full CPU fallback: projects the decoupled MAC-APIC fluid state, walls, physics letters & flow nodes onto canvas_grid */
void fluid_render_to_grid(FluidRenderState *state, AsciiGrid *grid, const FluidWorld *sim,
                          const AppSettings *settings, const ThemePalette *palette,
                          const GlyphSet *glyphs, const FluidCursorPreview *preview, float dt);

#endif /* ASCIIUI_FLUID_RENDER_H */
