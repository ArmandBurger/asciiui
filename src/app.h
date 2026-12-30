#ifndef ASCIIUI_APP_H
#define ASCIIUI_APP_H

#include "ascii_grid.h"
#include "ascii_renderer.h"
#include "config.h"
#include "fluid_gpu.h"
#include "fluid_hud.h"
#include "fluid_render.h"
#include "fluid_sim.h"
#include "menu_ui.h"
#include "mobile_ui.h"

#include <stdbool.h>

typedef struct {
    AppSettings settings;
    AsciiRenderer renderer;
    AsciiGrid canvas_grid; /* Fluid simulation & backdrop (scaled by settings.cell_scale) */
    AsciiGrid ui_grid;     /* Static-size UI layer: hero wordmark, HUD toolbar, menu overlay */
    FluidSim sim;
    FluidGpuSolver gpu_sim;
    FluidRenderState fluid_render;
    FluidHudState hud;
    MenuState menu;
    MobileUiState mobile_ui;

    int last_logo_cols;
    int last_logo_rows;
    CharsetMode last_logo_charset;
    int last_sim_nx;
    int last_sim_ny;
    bool preset_loaded;

    double last_rend_ms;
    double last_logo_sdf_time;
    float display_cell_scale;
    float ui_cell_scale;

    int last_win_w;
    int last_win_h;
    bool last_window_focused;
    int last_monitor_hz;
    double last_resize_time;
    bool pending_aspect_sync;
    ThemeId last_synced_theme;
    SimSolverMode last_solver_mode;
    SimVizMode last_viz_mode;

    bool render_error_retry_hovered;
    CellRect render_error_retry_rect;
} App;

bool app_init(App *app);
void app_frame(void *ctx);
bool app_should_exit(void *ctx);
void app_shutdown(App *app);

#endif /* ASCIIUI_APP_H */
