#ifndef ASCIIUI_MOBILE_UI_H
#define ASCIIUI_MOBILE_UI_H

#include "ascii_grid.h"
#include "config.h"
#include "fluid_hud.h"
#include "fluid_world.h"
#include "menu_ui.h"
#include "theme.h"
#include "util.h"

#include <stdbool.h>

typedef enum {
    MOBILE_TAB_TOOLS = 0,
    MOBILE_TAB_SCENE = 1,
    MOBILE_TAB_SIM   = 2,
    MOBILE_TAB_STYLE = 3,
    MOBILE_TAB_COUNT = 4
} MobileSheetTab;

#define MOBILE_MAX_HITS    48
#define MOBILE_MAX_PULSES  12
#define MOBILE_MAX_CARDS   12

typedef struct {
    int id;
    int x, y, w, h;
    int extra_a;   /* e.g. card index, tool id, preset id, or slider x */
    int extra_b;   /* e.g. delta (-1/+1) or slider width */
    bool is_slider;
} MobileHitZone;

typedef struct {
    int id;
    float ttl;     /* 1.0 -> 0.0 release ripple */
} MobilePulse;

typedef struct {
    float cycle_anim;   /* 0..1 decode sweep */
    int cycle_dir;      /* -1 or +1 */
    float flash;        /* 0..1 highlight decay */
    float slider_disp;  /* smoothed display value */
    float toggle_pos;   /* 0.0 (ON) .. 1.0 (OFF) */
    bool initialized;
} MobileCardAnim;

typedef struct {
    bool sheet_open;
    MobileSheetTab active_tab;

    /* Core spring & transition state */
    float intro_time;
    float sheet_progress;      /* 0.0 (closed) .. 1.0 (open, springy overshoot) */
    float sheet_vel;
    float tab_index_anim;      /* 0.0 .. 3.0 sliding rail position */
    float tab_open_time;       /* seconds since current tab opened (stagger + decode) */
    float header_decode;       /* 0.0 .. 1.0 */
    float dock_morph;          /* 0.0 .. 1.0 left-to-right contextual wipe */
    float reset_spin_timer;    /* >0 while [R] spins */
    float pending_close_timer; /* brief confirm flash before closing on tile tap */

    /* Action toast in top center bar */
    char toast_text[28];
    float toast_timer;

    /* Scrollable settings state (continuous card units + momentum) */
    float scroll_pos[2];       /* [0]=SIM, [1]=STYLE */
    float scroll_vel[2];
    float edge_bounce[2];

    /* Per-card smooth control animations */
    MobileCardAnim sim_anim[MOBILE_MAX_CARDS];
    MobileCardAnim style_anim[MOBILE_MAX_CARDS];

    /* Pointer / touch interaction state */
    int hover_id;
    int pressed_id;
    int press_origin_id;
    int active_slider_card;
    bool drag_active;
    int drag_mode;             /* 0=none, 1=slider, 2=scroll */
    float drag_start_x;
    float drag_start_y;
    float drag_last_y;
    int drag_start_cr;
    int drag_slider_card;
    int drag_slider_x;
    int drag_slider_w;
    bool drag_moved;

    /* Release pulse ring */
    MobilePulse pulses[MOBILE_MAX_PULSES];

    /* Current frame hit zones & chrome bounds */
    MobileHitZone hits[MOBILE_MAX_HITS];
    int hit_count;
    CellRect top_bar_rect;
    CellRect bot_bar_rect;
    int sheet_top_row;

    /* Per-frame outputs to coordinate with FluidHud & App */
    bool pointer_over_ui;
    bool sheet_blocking;
    SimTool last_synced_tool;
    bool initialized;
} MobileUiState;

/* Returns true when the mobile/narrow touch-first ASCII UI should be active. */
bool mobile_ui_is_active(int win_w, const AsciiGrid *ui_grid);

/* Computes the unobstructed simulation tank rectangle cleanly between the top and bottom bars. */
void mobile_ui_get_canvas_rect(const AsciiGrid *ui_grid, const AppSettings *settings,
                               int win_w, int win_h,
                               float *out_x, float *out_y, float *out_w, float *out_h);

void mobile_ui_init(MobileUiState *ui);

/* Returns true if a screen-space point hits the top/bottom floating chrome or open sheet. */
bool mobile_ui_point_in_chrome(const MobileUiState *ui, const AsciiGrid *grid, Vector2 pos);

/* Updates all animations, hit-tests touch/mouse/wheel/keyboard, and mutates settings/hud/menu requests. */
void mobile_ui_update(MobileUiState *ui, MenuState *menu, FluidHudState *hud,
                      FluidWorld *sim, AppSettings *settings,
                      const AsciiGrid *grid, float dt);

/* Renders the animated floating bars, stipple scrim, and 4-tab slide-up bottom sheet into ui_grid. */
void mobile_ui_draw(MobileUiState *ui, AsciiGrid *grid, const MenuState *menu,
                    const FluidHudState *hud, const FluidWorld *sim,
                    const AppSettings *settings, const ThemePalette *palette,
                    const GlyphSet *glyphs, int current_fps, bool using_gpu,
                    double time_sec);

#endif /* ASCIIUI_MOBILE_UI_H */
