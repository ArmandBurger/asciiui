#ifndef ASCIIUI_FLUID_HUD_H
#define ASCIIUI_FLUID_HUD_H

#include "ascii_grid.h"
#include "fluid_render.h"
#include "fluid_sim.h"
#include "platform.h"
#include "theme.h"
#include "util.h"

#include <stdbool.h>

#define HUD_MAX_TOUCHES 4

typedef struct {
    SimTool active_tool;
    char letter_char;
    int letter_scale;
    LetterBodyMode letter_mode;
    FlowNodeKind flow_kind;

    bool prev_mouse_valid;
    float prev_gx;
    float prev_gy;
    float last_type_mouse_x;
    float last_type_mouse_y;
    float type_cursor_gx;
    float type_cursor_gy;
    bool type_cursor_valid;

    /* Multi-touch tracking for up to 4 simultaneous stir fingers */
    int touch_ids[HUD_MAX_TOUCHES];
    float touch_prev_gx[HUD_MAX_TOUCHES];
    float touch_prev_gy[HUD_MAX_TOUCHES];
    bool touch_active[HUD_MAX_TOUCHES];
    bool was_multi_touch;

    bool dragging_grav_point;
    int dragging_pinned_letter;

    float limit_flash_timer;
    float tilt_notice_timer;
    FluidCursorPreview preview;

    double smoothed_sim_ms;
    double smoothed_rend_ms;
    FramePaceMode frame_pace;
    bool request_pace_update;
    bool request_preset_reload;
    bool request_clear_walls;
    bool settings_changed;

    /* When mobile_ui owns the top/bottom floating chrome, skip legacy HUD bar hit-testing */
    bool external_chrome;
    CellRect external_top_bar;
    CellRect external_bot_bar;
    int last_bar_max_x;
} FluidHudState;

void fluid_hud_init(FluidHudState *hud);

/* Handles keyboard shortcuts, bottom toolbar clicks (ui_grid), and mouse stir/wall/pour (canvas_grid) */
void fluid_hud_handle_input(FluidHudState *hud, FluidSim *sim, AppSettings *settings,
                            const AsciiGrid *canvas_grid, const AsciiGrid *ui_grid,
                            bool menu_is_open, bool hero_prompt_hovered, float dt);

/* Renders the slim Kernel Blueprint bottom toolbar + live 280Hz telemetry strip */
void fluid_hud_draw(FluidHudState *hud, AsciiGrid *grid, const FluidSim *sim,
                    const AppSettings *settings, const ThemePalette *palette,
                    const GlyphSet *glyphs, int current_fps, double rend_ms,
                    bool using_gpu_solver);

#endif /* ASCIIUI_FLUID_HUD_H */
