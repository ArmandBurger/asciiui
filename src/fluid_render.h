#ifndef ASCIIUI_FLUID_RENDER_H
#define ASCIIUI_FLUID_RENDER_H

#include "ascii_grid.h"
#include "fluid_sim.h"
#include "theme.h"

#include <stdbool.h>

typedef struct {
    SimTool active_tool;
    bool prev_mouse_valid;
    float prev_gx;
    float prev_gy;
    double smoothed_sim_ms;
    double smoothed_rend_ms;
    bool vsync_enabled;
    bool request_vsync_toggle;
    bool request_preset_reload;
    bool request_clear_walls;
    bool settings_changed;

    /* Temporal EMA smoothing buffers sized to the ASCII grid (zero 280Hz flicker) */
    float *smooth_dens;
    float *smooth_speed;
    int smooth_cols;
    int smooth_rows;
    int smooth_cap;
} FluidHudState;

void fluid_hud_init(FluidHudState *hud);
void fluid_hud_free(FluidHudState *hud);
void fluid_hud_reset_smoothing(FluidHudState *hud);

/* Handles keyboard shortcuts, bottom toolbar clicks, and direct mouse stir/wall/pour input */
void fluid_hud_handle_input(FluidHudState *hud, FluidSim *sim, AppSettings *settings,
                            const AsciiGrid *grid, bool menu_is_open,
                            bool hero_prompt_hovered, float dt);

/* Projects the decoupled MAC-APIC fluid state & user walls onto the 2D ASCII cell grid */
void fluid_render_to_grid(FluidHudState *hud, AsciiGrid *grid, const FluidSim *sim,
                          const AppSettings *settings, const ThemePalette *palette,
                          const GlyphSet *glyphs, float dt);

/* Renders the slim Kernel Blueprint bottom toolbar + live 280Hz telemetry strip */
void fluid_hud_draw(FluidHudState *hud, AsciiGrid *grid, const FluidSim *sim,
                    const AppSettings *settings, const ThemePalette *palette,
                    const GlyphSet *glyphs, int current_fps, double rend_ms);

#endif /* ASCIIUI_FLUID_RENDER_H */
