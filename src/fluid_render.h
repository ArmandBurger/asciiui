#ifndef ASCIIUI_FLUID_RENDER_H
#define ASCIIUI_FLUID_RENDER_H

#include "ascii_grid.h"
#include "fluid_sim.h"
#include "theme.h"

typedef struct {
    /* Temporal EMA smoothing buffers sized to the ASCII grid (zero 280Hz flicker) */
    float *smooth_dens;
    float *smooth_speed;
    int smooth_cols;
    int smooth_rows;
    int smooth_cap;
} FluidRenderState;

void fluid_render_init(FluidRenderState *state);
void fluid_render_free(FluidRenderState *state);
void fluid_render_reset_smoothing(FluidRenderState *state);

/* Projects the decoupled MAC-APIC fluid state & user walls onto the 2D ASCII cell grid */
void fluid_render_to_grid(FluidRenderState *state, AsciiGrid *grid, const FluidSim *sim,
                          const AppSettings *settings, const ThemePalette *palette,
                          const GlyphSet *glyphs, float dt);

#endif /* ASCIIUI_FLUID_RENDER_H */
