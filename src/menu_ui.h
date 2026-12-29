#ifndef ASCIIUI_MENU_UI_H
#define ASCIIUI_MENU_UI_H

#include "ascii_grid.h"
#include "theme.h"
#include "util.h"

#include <stdbool.h>

typedef enum {
    MENU_CLOSED = 0,
    MENU_MAIN = 1,
    MENU_SIMULATION = 2,
    MENU_SETTINGS = 3
} MenuScreen;

typedef struct {
    MenuScreen screen;
    MenuScreen last_open_screen;
    int main_selected;
    int sim_selected;
    int settings_selected;
    int dragging_slider;     /* -1 = none */
    float drag_slider_x0;    /* Locked screen-pixel slider bounds while dragging */
    float drag_slider_x1;
    int hover_arrow_row;     /* -1 = none */
    int hover_arrow_dir;     /* -1 = left arrow, +1 = right arrow, 0 = none */
    float open_progress;     /* 0.0 (closed) .. 1.0 (open) */
    float view_decode;       /* 0.0 .. 1.0 text decode sweep */
    bool should_exit;
    bool request_web_fullscreen;
    bool settings_dirty;
    bool request_sim_reconfigure;
    bool request_sim_preset_reload;
    bool request_sim_clear_walls;
    bool gpu_solver_available;
    bool hero_prompt_hovered;
    CellRect last_hero_prompt;
} MenuState;

void menu_ui_init(MenuState *state);

/* Processes Tab/Esc, keyboard navigation, and mouse hover/click/drag */
void menu_ui_update(MenuState *state, AppSettings *settings,
                    const AsciiGrid *grid, float dt);

/* Renders the floating ASCII menu overlay into the cell grid when visible */
void menu_ui_draw(MenuState *state, AsciiGrid *grid,
                  const AppSettings *settings, const ThemePalette *palette,
                  const GlyphSet *glyphs, double time_sec);

#endif /* ASCIIUI_MENU_UI_H */
