#include "menu_ui.h"
#include "platform.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef ASCIIUI_VERSION
#define ASCIIUI_VERSION "2.0.0"
#endif

enum {
    MAIN_ITEM_RESUME = 0,
    MAIN_ITEM_SIMULATION = 1,
    MAIN_ITEM_SETTINGS = 2,
    MAIN_ITEM_EXIT = 3,
    MAIN_ITEM_COUNT = 4
};

typedef enum {
    ROW_CYCLE = 0,
    ROW_SLIDER = 1,
    ROW_TOGGLE = 2
} RowKind;

typedef enum {
    /* Simulation rows */
    ID_SIM_SOLVER = 0,
    ID_SIM_PRESET,
    ID_SIM_VIZ,
    ID_SIM_PALETTE,
    ID_SIM_QUALITY,
    ID_SIM_SPIGOT,
    ID_SIM_GRAVITY,
    ID_SIM_GRAV_DIR,
    ID_SIM_VISCOSITY,
    ID_SIM_LOGO_OBS,
    ID_SIM_HUD,
    ID_SIM_PAUSE,
    /* Settings rows */
    ID_SET_CHARSET,
    ID_SET_THEME,
    ID_SET_CELL_SCALE,
    ID_SET_SHADOW_DEPTH,
    ID_SET_BACKDROP,
    ID_SET_PANEL_OPACITY,
    ID_SET_ALWAYS_ON_TOP,
    ID_SET_DECORATIONS,
    ID_SET_ANIMATIONS
} RowId;

typedef enum {
    ACT_SIM_CLEAR_WALLS = 0,
    ACT_SIM_RESET,
    ACT_SET_RESET,
    ACT_BACK
} ActionId;

typedef struct {
    RowId id;
    const char *label;
    RowKind kind;
    int min_val;
    int max_val;
    int step;
    const char *slider_fmt;
    const char *on_text;
    const char *off_text;
    bool desktop_only;
} SubmenuRowSpec;

typedef struct {
    ActionId id;
    const char *label_ascii;
    const char *label_unicode;
} ActionSpec;

typedef struct {
    const char *footer;
    const char *heading;
    const char *badge;
    const SubmenuRowSpec *rows;
    int row_count;
    const ActionSpec *actions;
    int action_count;
    unsigned int decode_seed_base;
} SubmenuLayout;

#define MAIN_PANEL_W   58
#define MAIN_PANEL_H   22
#define SUB_PANEL_W    68
#define SLIDER_BAR_W   14
#define CYCLE_ARROW_W  3
#define CYCLE_TEXT_W   19
#define CYCLE_TOTAL_W  (CYCLE_ARROW_W + CYCLE_TEXT_W + CYCLE_ARROW_W)
#define MAX_SUB_ROWS   14

static const SubmenuRowSpec k_sim_rows[] = {
    { ID_SIM_SOLVER,    "SOLVER ENGINE", ROW_CYCLE,  0, 0,   1, NULL,   NULL,        NULL,        false },
    { ID_SIM_PRESET,    "PRESET SCENE",  ROW_CYCLE,  0, 0,   1, NULL,   NULL,        NULL,        false },
    { ID_SIM_VIZ,       "VISUALIZER",    ROW_CYCLE,  0, 0,   1, NULL,   NULL,        NULL,        false },
    { ID_SIM_PALETTE,   "WATER PALETTE", ROW_CYCLE,  0, 0,   1, NULL,   NULL,        NULL,        false },
    { ID_SIM_QUALITY,   "GRID QUALITY",  ROW_CYCLE,  0, 0,   1, NULL,   NULL,        NULL,        false },
    { ID_SIM_SPIGOT,    "SPIGOT FLOW",   ROW_SLIDER, 0, 100, 5, "%3d%%",NULL,        NULL,        false },
    { ID_SIM_GRAVITY,   "GRAVITY",       ROW_CYCLE,  0, 0,   1, NULL,   NULL,        NULL,        false },
    { ID_SIM_GRAV_DIR,  "GRAVITY DIR",   ROW_CYCLE,  0, 0,   1, NULL,   NULL,        NULL,        false },
    { ID_SIM_VISCOSITY, "VISCOSITY",     ROW_SLIDER, 0, 100, 4, "%3d%%",NULL,        NULL,        false },
    { ID_SIM_LOGO_OBS,  "HERO LETTERS",  ROW_TOGGLE, 0, 1,   1, NULL,   "[1]  ON ",  "[0]  OFF",  false },
    { ID_SIM_HUD,       "HUD TOOLBAR",   ROW_TOGGLE, 0, 1,   1, NULL,   "[1]  ON ",  "[0]  OFF",  false },
    { ID_SIM_PAUSE,     "SIM STATE",     ROW_TOGGLE, 0, 1,   1, NULL,   "[1] RUN  ", "[0] PAUSE", false }
};

static const ActionSpec k_sim_actions[] = {
    { ACT_SIM_CLEAR_WALLS, "[ CLEAR OBJECTS ]", "[ CLEAR OBJECTS ]" },
    { ACT_SIM_RESET,       "[ RESET SCENE ]",   "[ RESET SCENE ]"   },
    { ACT_BACK,            "[ < BACK ]",        "[ ◄ BACK ]"        }
};

static const SubmenuRowSpec k_settings_rows[] = {
    { ID_SET_CHARSET,       "CHARSET MODE",  ROW_CYCLE,  0,  0,   1, NULL,    NULL,       NULL,      false },
    { ID_SET_THEME,         "COLOR THEME",   ROW_CYCLE,  0,  0,   1, NULL,    NULL,       NULL,      false },
    { ID_SET_CELL_SCALE,    "CELL SCALE",    ROW_SLIDER, 12, 30,  1, "%2dpx", NULL,       NULL,      false },
    { ID_SET_SHADOW_DEPTH,  "SHADOW DEPTH",  ROW_CYCLE,  0,  0,   1, NULL,    NULL,       NULL,      false },
    { ID_SET_BACKDROP,      "BACKDROP MODE", ROW_CYCLE,  0,  0,   1, NULL,    NULL,       NULL,      false },
    { ID_SET_PANEL_OPACITY, "PANEL OPACITY", ROW_SLIDER, 30, 100, 5, "%3d%%", NULL,       NULL,      false },
    { ID_SET_ALWAYS_ON_TOP, "ALWAYS ON TOP", ROW_TOGGLE, 0,  1,   1, NULL,    "[1]  ON ", "[0]  OFF", true  },
    { ID_SET_DECORATIONS,   "WINDOW FRAME",  ROW_TOGGLE, 0,  1,   1, NULL,    "[1]  ON ", "[0]  OFF", true  },
    { ID_SET_ANIMATIONS,    "ANIMATIONS",    ROW_TOGGLE, 0,  1,   1, NULL,    "[1]  ON ", "[0]  OFF", false }
};

static const ActionSpec k_settings_actions[] = {
    { ACT_SET_RESET, "[ RESET DEFAULTS ]", "[ RESET DEFAULTS ]" },
    { ACT_BACK,      "[ < BACK TO MENU ]", "[ ◄ BACK TO MENU ]" }
};

static int collect_visible_rows(const SubmenuRowSpec *src, int src_count,
                                const SubmenuRowSpec **out_rows, int max_out)
{
    const bool is_web = platform_is_web();
    int n = 0;
    for (int i = 0; i < src_count && n < max_out; i++) {
        if (is_web && src[i].desktop_only) continue;
        out_rows[n++] = &src[i];
    }
    return n;
}

static SubmenuLayout get_submenu_layout(MenuScreen screen, const MenuState *state,
                                        const AppSettings *settings)
{
    SubmenuLayout layout;
    if (screen == MENU_SIMULATION) {
        layout.footer = "[UP/DN] MOVE  [L/R] ADJUST  [ESC] BACK  [TAB] CLOSE";
        layout.heading = "FLUID SIMULATION PARAMETERS";
        layout.badge = (state && state->gpu_solver_available &&
                        settings && settings->sim_solver == SIM_SOLVER_GPU)
            ? "GPU FBO " : "CPU FLIP";
        layout.rows = k_sim_rows;
        layout.row_count = (int)(sizeof(k_sim_rows) / sizeof(k_sim_rows[0]));
        layout.actions = k_sim_actions;
        layout.action_count = (int)(sizeof(k_sim_actions) / sizeof(k_sim_actions[0]));
        layout.decode_seed_base = 9u;
    } else {
        layout.footer = "[UP/DN] MOVE  [L/R] ADJUST  [ESC] BACK  [TAB] CLOSE";
        layout.heading = "SYSTEM CONFIGURATION";
        layout.badge = platform_storage_label();
        layout.rows = k_settings_rows;
        layout.row_count = (int)(sizeof(k_settings_rows) / sizeof(k_settings_rows[0]));
        layout.actions = k_settings_actions;
        layout.action_count = (int)(sizeof(k_settings_actions) / sizeof(k_settings_actions[0]));
        layout.decode_seed_base = 5u;
    }
    return layout;
}

static void format_marquee_text(MenuScreen screen, const MenuState *state, const AppSettings *s,
                                const ThemePalette *palette, char *out, size_t cap)
{
    const char *eng = (state && state->gpu_solver_available && s->sim_solver == SIM_SOLVER_GPU)
        ? "GPU-FBO" : "CPU-FLIP";
    if (screen == MENU_SIMULATION) {
        snprintf(out, cap,
                 " [%s] | ENG:%s | VIZ:%s | PAL:%s | GRID:%s | GRAV:%s (%s) | FLOW:%d%% | VISC:%d%% | %s |",
                 sim_preset_name(s->sim_preset),
                 eng,
                 sim_viz_name(s->sim_viz),
                 sim_palette_name(s->sim_palette),
                 sim_quality_name(s->sim_quality),
                 sim_gravity_name(s->sim_gravity),
                 sim_gravity_dir_name(s->sim_gravity_dir),
                 s->sim_spigot_flow,
                 s->sim_viscosity,
                 s->sim_paused ? "PAUSED" : "RUNNING");
    } else if (screen == MENU_SETTINGS) {
        snprintf(out, cap,
                 " [%s] | CHAR:%s | CELL:%dPX | SHADOW:%s | BG:%s | OPACITY:%d%% | SIM:%s |",
                 palette->name,
                 charset_mode_name(s->charset),
                 s->cell_scale,
                 shadow_depth_name(s->shadow_depth),
                 backdrop_mode_name(s->backdrop_mode),
                 s->panel_opacity,
                 sim_preset_name(s->sim_preset));
    } else {
        snprintf(out, cap,
                 " [%s] | ENG:%s | GRID:%s | PAL:%s | VIZ:%s | GRAV:%s (%s) | FLOW:%d%% | %s |",
                 sim_preset_name(s->sim_preset),
                 eng,
                 sim_quality_name(s->sim_quality),
                 sim_palette_name(s->sim_palette),
                 sim_viz_name(s->sim_viz),
                 sim_gravity_name(s->sim_gravity),
                 sim_gravity_dir_name(s->sim_gravity_dir),
                 s->sim_spigot_flow,
                 s->sim_paused ? "PAUSED" : "RUNNING");
    }
}

static inline bool menu_is_compact(CellRect pr)
{
    return pr.w < 58;
}

static const char *row_display_label(const SubmenuRowSpec *row, bool compact)
{
    if (!compact) return row->label;
    switch (row->id) {
        case ID_SIM_SOLVER:        return "SOLVER";
        case ID_SIM_PRESET:        return "PRESET";
        case ID_SIM_VIZ:           return "VISUALIZER";
        case ID_SIM_PALETTE:       return "PALETTE";
        case ID_SIM_QUALITY:       return "QUALITY";
        case ID_SIM_SPIGOT:        return "SPIGOT";
        case ID_SIM_GRAVITY:       return "GRAVITY";
        case ID_SIM_GRAV_DIR:      return "GRAV DIR";
        case ID_SIM_VISCOSITY:     return "VISCOSITY";
        case ID_SIM_LOGO_OBS:      return "HERO WORD";
        case ID_SIM_HUD:           return "HUD BAR";
        case ID_SIM_PAUSE:         return "SIM STATE";
        case ID_SET_CHARSET:       return "CHARSET";
        case ID_SET_THEME:         return "THEME";
        case ID_SET_CELL_SCALE:    return "CELL SCALE";
        case ID_SET_SHADOW_DEPTH:  return "SHADOW";
        case ID_SET_BACKDROP:      return "BACKDROP";
        case ID_SET_PANEL_OPACITY: return "OPACITY";
        case ID_SET_ALWAYS_ON_TOP: return "ON TOP";
        case ID_SET_DECORATIONS:   return "FRAME";
        case ID_SET_ANIMATIONS:    return "ANIMATIONS";
        default:                   return row->label;
    }
}

static const char *action_display_label(const ActionSpec *act, bool use_unicode, bool compact)
{
    if (!compact) return use_unicode ? act->label_unicode : act->label_ascii;
    switch (act->id) {
        case ACT_SIM_CLEAR_WALLS: return "[ CLEAR ]";
        case ACT_SIM_RESET:       return "[ RESET ]";
        case ACT_SET_RESET:       return "[ DEFAULTS ]";
        case ACT_BACK:            return use_unicode ? "[ ◄ BACK ]" : "[ < BACK ]";
        default:                  return act->label_ascii;
    }
}

static CellRect compute_panel_rect(const AsciiGrid *grid, MenuScreen screen)
{
    const bool narrow = (grid->cols < 70);
    int target_w = narrow ? 44 : MAIN_PANEL_W;
    int target_h = MAIN_PANEL_H;

    if (screen == MENU_SIMULATION || screen == MENU_SETTINGS) {
        const SubmenuLayout layout = get_submenu_layout(screen, NULL, NULL);
        const SubmenuRowSpec *vis[MAX_SUB_ROWS];
        const int vis_count = collect_visible_rows(layout.rows, layout.row_count, vis, MAX_SUB_ROWS);
        target_w = narrow ? 44 : SUB_PANEL_W;
        target_h = vis_count + 12; /* header(5) + rows + stipple(1) + actions(3) + footer(2) + border(1) */
    }

    const int margin_x = narrow ? 2 : 4;
    CellRect pr;
    pr.w = (grid->cols - margin_x < target_w) ? (grid->cols - margin_x) : target_w;
    pr.h = (grid->rows - 2 < target_h) ? (grid->rows - 2) : target_h;
    if (pr.w < 30) pr.w = (grid->cols > 2) ? grid->cols - 2 : grid->cols;
    if (pr.h < 12) pr.h = (grid->rows > 2) ? grid->rows - 2 : grid->rows;

    pr.x = (grid->cols - pr.w) / 2;
    pr.y = (grid->rows - pr.h) / 2;
    return pr;
}

static bool key_nav_pressed(int key)
{
    return IsKeyPressed(key) || IsKeyPressedRepeat(key);
}

static void open_screen(MenuState *state, MenuScreen target, bool animated)
{
    state->screen = target;
    if (target != MENU_CLOSED) {
        state->last_open_screen = target;
        state->view_decode = animated ? 0.0f : 1.0f;
    }
    state->dragging_slider = -1;
}

static int sub_slider_bar_w(CellRect pr)
{
    return menu_is_compact(pr) ? 8 : SLIDER_BAR_W;
}

static int sub_slider_x(CellRect pr)
{
    const int r_pad = menu_is_compact(pr) ? 2 : 3;
    return pr.x + pr.w - r_pad - 5 - sub_slider_bar_w(pr);
}

static void cycle_widget_rects(CellRect pr, int ry, CellRect *out_left,
                               CellRect *out_text, CellRect *out_right)
{
    const bool compact = menu_is_compact(pr);
    const int text_w = compact ? 15 : CYCLE_TEXT_W;
    const int total_w = CYCLE_ARROW_W + text_w + CYCLE_ARROW_W;
    const int r_pad = compact ? 2 : 3;
    const int vx = pr.x + pr.w - r_pad - total_w;
    if (out_left)  *out_left  = (CellRect){ vx, ry, CYCLE_ARROW_W, 1 };
    if (out_text)  *out_text  = (CellRect){ vx + CYCLE_ARROW_W, ry, text_w, 1 };
    if (out_right) *out_right = (CellRect){ vx + CYCLE_ARROW_W + text_w, ry, CYCLE_ARROW_W, 1 };
}

static int get_row_int_value(const AppSettings *s, RowId id)
{
    switch (id) {
        case ID_SIM_SPIGOT:        return s->sim_spigot_flow;
        case ID_SIM_VISCOSITY:     return s->sim_viscosity;
        case ID_SIM_LOGO_OBS:      return s->sim_logo_obstacle ? 1 : 0;
        case ID_SIM_HUD:           return s->sim_hud_toolbar ? 1 : 0;
        case ID_SIM_PAUSE:         return s->sim_paused ? 0 : 1; /* 1 = RUN, 0 = PAUSE */
        case ID_SET_CELL_SCALE:    return s->cell_scale;
        case ID_SET_PANEL_OPACITY: return s->panel_opacity;
        case ID_SET_ALWAYS_ON_TOP: return s->always_on_top ? 1 : 0;
        case ID_SET_DECORATIONS:   return s->decorated ? 1 : 0;
        case ID_SET_ANIMATIONS:    return s->animations ? 1 : 0;
        default:                   return 0;
    }
}

static const char *get_row_cycle_label(const MenuState *state, const AppSettings *s,
                                       const ThemePalette *palette, RowId id)
{
    switch (id) {
        case ID_SIM_SOLVER:
            if (state && !state->gpu_solver_available) return "CPU (NO FBO)";
            return sim_solver_name(s->sim_solver);
        case ID_SIM_PRESET:       return sim_preset_name(s->sim_preset);
        case ID_SIM_VIZ:          return sim_viz_name(s->sim_viz);
        case ID_SIM_PALETTE:      return sim_palette_name(s->sim_palette);
        case ID_SIM_QUALITY:      return sim_quality_name(s->sim_quality);
        case ID_SIM_GRAVITY:      return sim_gravity_name(s->sim_gravity);
        case ID_SIM_GRAV_DIR:     return sim_gravity_dir_name(s->sim_gravity_dir);
        case ID_SET_CHARSET:      return charset_mode_name(s->charset);
        case ID_SET_THEME:        return palette->name;
        case ID_SET_SHADOW_DEPTH: return shadow_depth_name(s->shadow_depth);
        case ID_SET_BACKDROP:     return backdrop_mode_name(s->backdrop_mode);
        default:                  return "";
    }
}

static void set_slider_value(MenuState *state, AppSettings *s, const SubmenuRowSpec *row, int next)
{
    next = util_clamp_int(next, row->min_val, row->max_val);
    int *target = NULL;
    switch (row->id) {
        case ID_SIM_SPIGOT:        target = &s->sim_spigot_flow; break;
        case ID_SIM_VISCOSITY:     target = &s->sim_viscosity; break;
        case ID_SET_CELL_SCALE:    target = &s->cell_scale; break;
        case ID_SET_PANEL_OPACITY: target = &s->panel_opacity; break;
        default: return;
    }
    if (*target != next) {
        *target = next;
        state->settings_dirty = true;
    }
}

static void apply_row_delta(MenuState *state, AppSettings *s, const SubmenuRowSpec *row, int delta)
{
    if (!row || delta == 0) return;

    if (row->kind == ROW_SLIDER) {
        set_slider_value(state, s, row, get_row_int_value(s, row->id) + delta * row->step);
        return;
    }

    switch (row->id) {
        case ID_SIM_SOLVER:
            if (state->gpu_solver_available) {
                s->sim_solver = (SimSolverMode)util_wrap_int((int)s->sim_solver, delta, SIM_SOLVER_COUNT);
                state->settings_dirty = true;
            }
            break;
        case ID_SIM_PRESET:
            s->sim_preset = (SimPreset)util_wrap_int((int)s->sim_preset, delta, SIM_PRESET_COUNT);
            state->request_sim_preset_reload = true;
            state->settings_dirty = true;
            break;
        case ID_SIM_VIZ:
            s->sim_viz = (SimVizMode)util_wrap_int((int)s->sim_viz, delta, SIM_VIZ_COUNT);
            state->settings_dirty = true;
            break;
        case ID_SIM_PALETTE:
            s->sim_palette = (SimWaterPalette)util_wrap_int((int)s->sim_palette, delta, SIM_PALETTE_COUNT);
            state->settings_dirty = true;
            break;
        case ID_SIM_QUALITY:
            s->sim_quality = (SimQuality)util_wrap_int((int)s->sim_quality, delta, SIM_QUALITY_COUNT);
            state->request_sim_reconfigure = true;
            state->settings_dirty = true;
            break;
        case ID_SIM_GRAVITY:
            s->sim_gravity = (SimGravityMode)util_wrap_int((int)s->sim_gravity, delta, SIM_GRAV_COUNT);
            state->settings_dirty = true;
            break;
        case ID_SIM_GRAV_DIR: {
            const int dir_count = platform_is_web() ? SIM_GRAV_DIR_COUNT : (SIM_GRAV_DIR_COUNT - 1);
            s->sim_gravity_dir = (SimGravityDir)util_wrap_int((int)s->sim_gravity_dir, delta, dir_count);
            if (s->sim_gravity == SIM_GRAV_ZERO) {
                s->sim_gravity = SIM_GRAV_EARTH;
            }
            if (s->sim_gravity_dir == SIM_GRAV_DIR_TILT) {
                platform_request_tilt_gravity();
            }
            state->settings_dirty = true;
            break;
        }
        case ID_SIM_LOGO_OBS:
            s->sim_logo_obstacle = !s->sim_logo_obstacle;
            state->settings_dirty = true;
            break;
        case ID_SIM_HUD:
            s->sim_hud_toolbar = !s->sim_hud_toolbar;
            state->settings_dirty = true;
            break;
        case ID_SIM_PAUSE:
            s->sim_paused = !s->sim_paused;
            break;
        case ID_SET_CHARSET:
            s->charset = (CharsetMode)util_wrap_int((int)s->charset, delta, CHARSET_COUNT);
            state->settings_dirty = true;
            break;
        case ID_SET_THEME:
            s->theme = (ThemeId)util_wrap_int((int)s->theme, delta, THEME_COUNT);
            state->settings_dirty = true;
            break;
        case ID_SET_SHADOW_DEPTH:
            s->shadow_depth = (ShadowDepth)util_wrap_int((int)s->shadow_depth, delta, SHADOW_COUNT);
            state->settings_dirty = true;
            break;
        case ID_SET_BACKDROP:
            s->backdrop_mode = (BackdropMode)util_wrap_int((int)s->backdrop_mode, delta, BACKDROP_COUNT);
            state->settings_dirty = true;
            break;
        case ID_SET_ALWAYS_ON_TOP:
            s->always_on_top = !s->always_on_top;
            state->settings_dirty = true;
            break;
        case ID_SET_DECORATIONS:
            s->decorated = !s->decorated;
            state->settings_dirty = true;
            break;
        case ID_SET_ANIMATIONS:
            s->animations = !s->animations;
            if (!s->animations) {
                state->open_progress = (state->screen != MENU_CLOSED) ? 1.0f : 0.0f;
                state->view_decode = 1.0f;
            }
            state->settings_dirty = true;
            break;
        default:
            break;
    }
}

static void apply_row_slider_t(MenuState *state, AppSettings *s, const SubmenuRowSpec *row, float t)
{
    if (!row || row->kind != ROW_SLIDER) return;
    const int steps = (row->max_val - row->min_val) / row->step;
    const int next = row->min_val + (int)roundf(util_clamp01(t) * (float)steps) * row->step;
    set_slider_value(state, s, row, next);
}

static void begin_slider_drag(MenuState *state, const AsciiGrid *grid, CellRect pr, int row_index)
{
    const int sx = sub_slider_x(pr) + 1;
    const int inner = sub_slider_bar_w(pr) - 2;
    state->dragging_slider = row_index;
    state->drag_slider_x0 = grid->origin_x + ((float)sx + 0.5f) * grid->cell_w;
    state->drag_slider_x1 = grid->origin_x + ((float)(sx + inner - 1) + 0.5f) * grid->cell_w;
}

static float slider_drag_t(const MenuState *state, float mouse_x)
{
    const float span = state->drag_slider_x1 - state->drag_slider_x0;
    if (span <= 1.0f) return 0.0f;
    return util_clamp01((mouse_x - state->drag_slider_x0) / span);
}

static void execute_action(MenuState *state, AppSettings *settings, ActionId action)
{
    switch (action) {
        case ACT_SIM_CLEAR_WALLS:
            state->request_sim_clear_walls = true;
            break;
        case ACT_SIM_RESET:
            state->request_sim_preset_reload = true;
            break;
        case ACT_SET_RESET: {
            const SimQuality prev_q = settings->sim_quality;
            settings_set_defaults(settings);
            settings->sim_quality = platform_recommended_quality();
            state->settings_dirty = true;
            if (settings->sim_quality != prev_q) {
                state->request_sim_reconfigure = true;
            } else {
                state->request_sim_preset_reload = true;
            }
            if (settings->animations) state->view_decode = 0.0f;
            break;
        }
        case ACT_BACK:
            open_screen(state, MENU_MAIN, settings->animations);
            break;
    }
}

static void activate_main_item(MenuState *state, const AppSettings *settings, int item)
{
    switch (item) {
        case MAIN_ITEM_RESUME:
            open_screen(state, MENU_CLOSED, settings->animations);
            break;
        case MAIN_ITEM_SIMULATION:
            open_screen(state, MENU_SIMULATION, settings->animations);
            break;
        case MAIN_ITEM_SETTINGS:
            open_screen(state, MENU_SETTINGS, settings->animations);
            break;
        case MAIN_ITEM_EXIT:
            if (platform_is_web()) {
                state->request_web_fullscreen = true;
                open_screen(state, MENU_CLOSED, settings->animations);
            } else {
                state->should_exit = true;
            }
            break;
        default:
            break;
    }
}

static CellRect action_button_rect(CellRect pr, int row_count, int action_count, int idx)
{
    const bool compact = menu_is_compact(pr);
    const int btn_y = pr.y + 6 + row_count;
    const int pad_x = compact ? 2 : 4;
    const int inner_w = pr.w - pad_x * 2;
    const int gap = (action_count == 2 && !compact) ? 2 : 1;
    const int base_w = (inner_w - gap * (action_count - 1)) / action_count;
    const int x = pr.x + pad_x + idx * (base_w + gap);
    const int w = (idx == action_count - 1)
        ? (inner_w - (base_w + gap) * (action_count - 1))
        : base_w;
    return (CellRect){ x, btn_y, w, 3 };
}

static void update_submenu_input(MenuState *state, AppSettings *settings,
                                 const AsciiGrid *grid, CellRect pr,
                                 int *selected, bool mouse_on_grid, int mc, int mr,
                                 bool left_pressed, bool left_down)
{
    const SubmenuLayout layout = get_submenu_layout(state->screen, state, settings);
    const SubmenuRowSpec *vis[MAX_SUB_ROWS];
    const int row_count = collect_visible_rows(layout.rows, layout.row_count, vis, MAX_SUB_ROWS);
    const int total_items = row_count + layout.action_count;

    if (*selected >= total_items) *selected = total_items - 1;
    if (*selected < 0) *selected = 0;

    if (key_nav_pressed(KEY_DOWN) || key_nav_pressed(KEY_S)) {
        *selected = util_wrap_int(*selected, 1, total_items);
    }
    if (key_nav_pressed(KEY_UP) || key_nav_pressed(KEY_W)) {
        *selected = util_wrap_int(*selected, -1, total_items);
    }
    if (key_nav_pressed(KEY_LEFT) || key_nav_pressed(KEY_A)) {
        if (*selected >= row_count) {
            if (*selected > row_count) (*selected)--;
        } else {
            apply_row_delta(state, settings, vis[*selected], -1);
        }
    }
    if (key_nav_pressed(KEY_RIGHT) || key_nav_pressed(KEY_D)) {
        if (*selected >= row_count) {
            if (*selected < total_items - 1) (*selected)++;
        } else {
            apply_row_delta(state, settings, vis[*selected], 1);
        }
    }
    if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE)) {
        if (*selected >= row_count) {
            execute_action(state, settings, layout.actions[*selected - row_count].id);
        } else {
            apply_row_delta(state, settings, vis[*selected], 1);
        }
        return;
    }

    if (state->dragging_slider >= 0 && state->dragging_slider < row_count && left_down) {
        apply_row_slider_t(state, settings, vis[state->dragging_slider],
                           slider_drag_t(state, GetMousePosition().x));
        return;
    }

    if (!mouse_on_grid) return;

    const bool compact = menu_is_compact(pr);
    const int row_x = pr.x + (compact ? 2 : 4);
    const int row_w = pr.w - (compact ? 4 : 6);
    const int sx = sub_slider_x(pr);
    const int sbw = sub_slider_bar_w(pr);

    for (int i = 0; i < row_count; i++) {
        const int ry = pr.y + 5 + i;
        const CellRect rrect = { row_x, ry, row_w, 1 };
        if (util_cell_in_rect(mc, mr, rrect)) {
            *selected = i;
            const SubmenuRowSpec *row = vis[i];

            if (row->kind == ROW_CYCLE) {
                CellRect left_btn, text_rect, right_btn;
                cycle_widget_rects(pr, ry, &left_btn, &text_rect, &right_btn);
                if (util_cell_in_rect(mc, mr, left_btn)) {
                    state->hover_arrow_row = i;
                    state->hover_arrow_dir = -1;
                    if (left_pressed) {
                        apply_row_delta(state, settings, row, -1);
                        return;
                    }
                } else if (util_cell_in_rect(mc, mr, right_btn)) {
                    state->hover_arrow_row = i;
                    state->hover_arrow_dir = 1;
                    if (left_pressed) {
                        apply_row_delta(state, settings, row, 1);
                        return;
                    }
                } else if (left_pressed && (compact || platform_is_touch())) {
                    /* Touch-friendly: tapping left/right half of value cycles smoothly */
                    const int mid_x = text_rect.x + text_rect.w / 2;
                    apply_row_delta(state, settings, row, (mc < mid_x) ? -1 : 1);
                    return;
                }
            } else if (left_pressed) {
                if (row->kind == ROW_SLIDER && mc >= sx && mc < sx + sbw) {
                    begin_slider_drag(state, grid, pr, i);
                    apply_row_slider_t(state, settings, row, slider_drag_t(state, GetMousePosition().x));
                } else {
                    apply_row_delta(state, settings, row, 1);
                }
                return;
            }
        }
    }

    for (int a = 0; a < layout.action_count; a++) {
        const CellRect brect = action_button_rect(pr, row_count, layout.action_count, a);
        if (util_cell_in_rect(mc, mr, brect)) {
            *selected = row_count + a;
            if (left_pressed) {
                execute_action(state, settings, layout.actions[a].id);
                return;
            }
        }
    }
}

void menu_ui_init(MenuState *state)
{
    if (!state) return;
    memset(state, 0, sizeof(*state));
    state->screen = MENU_CLOSED;
    state->last_open_screen = MENU_MAIN;
    state->dragging_slider = -1;
    state->hover_arrow_row = -1;
    state->hover_arrow_dir = 0;
}

void menu_ui_update(MenuState *state, AppSettings *settings,
                    const AsciiGrid *grid, float dt)
{
    if (!state || !settings || !grid) return;

    /* 1. Toggle shortcuts: Tab & Escape */
    if (IsKeyPressed(KEY_TAB)) {
        open_screen(state, (state->screen == MENU_CLOSED) ? MENU_MAIN : MENU_CLOSED,
                    settings->animations);
    } else if (IsKeyPressed(KEY_ESCAPE)) {
        if (state->screen == MENU_CLOSED) {
            open_screen(state, MENU_MAIN, settings->animations);
        } else if (state->screen == MENU_SETTINGS || state->screen == MENU_SIMULATION) {
            open_screen(state, MENU_MAIN, settings->animations);
        } else {
            open_screen(state, MENU_CLOSED, settings->animations);
        }
    }

    /* 2. Animate panel unfold & text decode */
    if (settings->animations) {
        const float target = (state->screen != MENU_CLOSED) ? 1.0f : 0.0f;
        const float speed = 5.5f;
        if (state->open_progress < target) {
            state->open_progress = fminf(target, state->open_progress + dt * speed);
        } else if (state->open_progress > target) {
            state->open_progress = fmaxf(target, state->open_progress - dt * speed);
        }
        if (state->screen != MENU_CLOSED && state->view_decode < 1.0f) {
            state->view_decode = fminf(1.0f, state->view_decode + dt * 4.5f);
        }
    } else {
        state->open_progress = (state->screen != MENU_CLOSED) ? 1.0f : 0.0f;
        state->view_decode = 1.0f;
    }

    /* 3. Mouse cell projection */
    int mc = -1;
    int mr = -1;
    const bool mouse_on_grid = ascii_grid_screen_to_cell(grid, GetMousePosition(), &mc, &mr);
    const bool left_pressed = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    const bool left_down = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    if (!left_down) {
        state->dragging_slider = -1;
    }

    /* 4. Hero screen prompt hover/click when closed (wider tap hitbox on touch/compact) */
    if (state->screen == MENU_CLOSED) {
        CellRect hit_rect = state->last_hero_prompt;
        if (platform_is_touch() || grid->cols < 56) {
            hit_rect.x -= 1;
            hit_rect.w += 2;
            hit_rect.y -= 1;
            hit_rect.h += 2;
        }
        const bool in_pill = mouse_on_grid && util_cell_in_rect(mc, mr, hit_rect);
        state->hero_prompt_hovered = in_pill && (!platform_is_touch() || left_down);
        if (in_pill && left_pressed) {
            open_screen(state, MENU_MAIN, settings->animations);
        }
        return;
    }

    state->hero_prompt_hovered = false;
    state->hover_arrow_row = -1;
    state->hover_arrow_dir = 0;
    const CellRect pr = compute_panel_rect(grid, state->screen);

    /* 5. Click outside floating panel closes overlay */
    if (left_pressed && mouse_on_grid && !util_cell_in_rect(mc, mr, pr)) {
        open_screen(state, MENU_CLOSED, settings->animations);
        return;
    }

    /* 6. Active screen input */
    if (state->screen == MENU_MAIN) {
        if (key_nav_pressed(KEY_DOWN) || key_nav_pressed(KEY_S)) {
            state->main_selected = util_wrap_int(state->main_selected, 1, MAIN_ITEM_COUNT);
        }
        if (key_nav_pressed(KEY_UP) || key_nav_pressed(KEY_W)) {
            state->main_selected = util_wrap_int(state->main_selected, -1, MAIN_ITEM_COUNT);
        }
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE)) {
            activate_main_item(state, settings, state->main_selected);
            return;
        }
        if (mouse_on_grid) {
            const bool compact = menu_is_compact(pr);
            const int card_x = pr.x + (compact ? 3 : 5);
            const int card_w = pr.w - (compact ? 6 : 8);
            for (int i = 0; i < MAIN_ITEM_COUNT; i++) {
                const CellRect crect = { card_x, pr.y + 6 + i * 3, card_w, 2 };
                if (util_cell_in_rect(mc, mr, crect)) {
                    state->main_selected = i;
                    if (left_pressed) {
                        activate_main_item(state, settings, i);
                        return;
                    }
                }
            }
        }
    } else if (state->screen == MENU_SIMULATION) {
        update_submenu_input(state, settings, grid, pr, &state->sim_selected,
                             mouse_on_grid, mc, mr, left_pressed, left_down);
    } else if (state->screen == MENU_SETTINGS) {
        update_submenu_input(state, settings, grid, pr, &state->settings_selected,
                             mouse_on_grid, mc, mr, left_pressed, left_down);
    }
}

static void draw_panel_shell(AsciiGrid *grid, CellRect pr, const char *marquee_phrase,
                             const char *footer_text, const AppSettings *settings,
                             const ThemePalette *palette, const GlyphSet *g,
                             double time_sec, Color panel_bg)
{
    Color shadow_bg = palette->shadow;
    shadow_bg.a = (unsigned char)((float)panel_bg.a * 0.45f);
    ascii_grid_draw_stipple_shadow(grid, pr.x, pr.y, pr.w, pr.h, g, palette->stipple, shadow_bg);

    ascii_grid_fill_rect(grid, pr.x, pr.y, pr.w, pr.h, ' ', palette->text_primary, panel_bg, CELL_FLAG_NONE);
    ascii_grid_draw_box(grid, pr.x, pr.y, pr.w, pr.h, g, true, palette->border, panel_bg, CELL_FLAG_NONE);

    const float marquee_speed = settings->animations ? 7.0f : 0.0f;
    ascii_grid_draw_marquee(grid, pr.x + 1, pr.y + 1, pr.w - 2,
                            marquee_phrase, time_sec, marquee_speed,
                            palette->accent_text, palette->accent);

    ascii_grid_set(grid, pr.x, pr.y + 2, g->t_left, palette->border, panel_bg, CELL_FLAG_NONE);
    ascii_grid_draw_hline(grid, pr.x + 1, pr.y + 2, pr.w - 2, g->h, palette->border, panel_bg, CELL_FLAG_NONE);
    ascii_grid_set(grid, pr.x + pr.w - 1, pr.y + 2, g->t_right, palette->border, panel_bg, CELL_FLAG_NONE);

    if (!menu_is_compact(pr)) {
        for (int r = pr.y + 3; r < pr.y + pr.h - 2; r++) {
            ascii_grid_set(grid, pr.x + 2, r, g->gutter, palette->text_muted, panel_bg, CELL_FLAG_NONE);
        }
    }

    const Color bar_bg = palette->accent;
    const Color bar_fg = palette->accent_text;
    ascii_grid_fill_rect(grid, pr.x + 1, pr.y + pr.h - 2, pr.w - 2, 1, ' ', bar_fg, bar_bg, CELL_FLAG_NONE);
    ascii_grid_put_str_clipped(grid, pr.x + 2, pr.y + pr.h - 2, pr.w - 4,
                               footer_text, bar_fg, bar_bg, CELL_FLAG_NONE);
}

static void draw_action_box(AsciiGrid *grid, CellRect r, const char *label, bool selected,
                            const ThemePalette *palette, const GlyphSet *g, Color panel_bg)
{
    const Color bg = selected ? palette->accent : panel_bg;
    const Color fg = selected ? palette->accent_text : palette->text_primary;
    ascii_grid_fill_rect(grid, r.x, r.y, r.w, r.h, ' ', fg, bg, CELL_FLAG_NONE);
    ascii_grid_draw_box(grid, r.x, r.y, r.w, r.h, g, false,
                        selected ? palette->accent_text : palette->border, bg, CELL_FLAG_NONE);
    const int lw = GetCodepointCount(label);
    ascii_grid_put_str_clipped(grid, r.x + (r.w - lw) / 2, r.y + 1, r.w - 2, label, fg, bg, CELL_FLAG_NONE);
}

static void draw_main_view(AsciiGrid *grid, CellRect pr, const MenuState *state,
                           const AppSettings *settings, const ThemePalette *palette,
                           const GlyphSet *g, double time_sec, Color panel_bg)
{
    const bool compact = menu_is_compact(pr);
    char marquee[256];
    format_marquee_text(MENU_MAIN, state, settings, palette, marquee, sizeof(marquee));
    const char *footer = (compact || platform_is_touch())
        ? "TAP ITEM TO OPEN | TAP OUTSIDE CLOSE"
        : ((settings->charset == CHARSET_UNICODE)
            ? "[TAB/ESC] CLOSE  ──►  [UP/DN] MOVE  ──►  [ENTER] OPEN"
            : "[TAB/ESC] CLOSE  -->  [UP/DN] MOVE  -->  [ENTER] OPEN");

    draw_panel_shell(grid, pr, marquee, footer, settings, palette, g, time_sec, panel_bg);

    const unsigned int seed = (unsigned int)(time_sec * 24.0);
    const int hdr_x = pr.x + (compact ? 2 : 4);
    ascii_grid_set(grid, hdr_x, pr.y + 3, g->bullet, palette->accent, panel_bg, CELL_FLAG_NONE);
    ascii_grid_put_str_decoded(grid, hdr_x + 2, pr.y + 3, pr.w - (compact ? 11 : 16),
                               compact ? "ASCIIUI :: MENU" : "ASCIIUI :: COMMAND OVERLAY",
                               state->view_decode, seed + 1u,
                               palette->text_primary, panel_bg, CELL_FLAG_NONE);
    ascii_grid_put_str(grid, pr.x + pr.w - 8, pr.y + 3, "v" ASCIIUI_VERSION,
                       palette->text_muted, panel_bg, CELL_FLAG_NONE);

    ascii_grid_draw_stipple_band(grid, hdr_x, pr.y + 4, pr.w - (compact ? 4 : 6), g, palette->stipple, panel_bg);

    const int box_x = pr.x + (compact ? 2 : 4);
    const int box_y = pr.y + 5;
    const int box_w = pr.w - (compact ? 4 : 6);
    const int box_h = 14;
    ascii_grid_draw_box(grid, box_x, box_y, box_w, box_h, g, false, palette->text_muted, panel_bg, CELL_FLAG_NONE);

    const bool is_web = platform_is_web();
    const char *const titles[MAIN_ITEM_COUNT] = {
        "[0]  RESUME",
        "[1]  SIMULATION",
        "[2]  SETTINGS",
        is_web ? "[3]  FULLSCREEN" : "[3]  EXIT"
    };
    const char *const descs[MAIN_ITEM_COUNT] = {
        compact ? "Back to ASCII water canvas" : "Return to floating ASCII water canvas",
        compact ? "Presets, palette, quality, flow" : "Fluid presets, visualizer, quality & flow",
        compact ? "Theme, charset, scale & backdrop" : "Theme, charset, scale, shadow & window",
        is_web ? "Toggle fullscreen viewport" : "Terminate asciiui process cleanly"
    };

    const bool pulse = !settings->animations || ((int)(time_sec * 3.0) % 2 == 0);

    for (int i = 0; i < MAIN_ITEM_COUNT; i++) {
        const bool selected = (state->main_selected == i);
        const int row_y = box_y + 1 + i * 3;
        const int card_x = box_x + 1;
        const int card_w = box_w - 2;

        const Color bg = selected ? palette->accent : panel_bg;
        const Color fg_title = selected ? palette->accent_text : palette->text_primary;
        const Color fg_desc = selected ? palette->accent_text : palette->text_muted;
        const Color fg_conn = selected ? palette->accent_text : palette->border;

        ascii_grid_fill_rect(grid, card_x, row_y, card_w, 2, ' ', fg_title, bg, CELL_FLAG_NONE);

        const int text_off = compact ? 3 : 6;
        if (compact) {
            ascii_grid_set(grid, card_x + 1, row_y, selected ? g->arrow_r : g->bullet, fg_conn, bg, CELL_FLAG_NONE);
        } else {
            const int branch_cp = (i == MAIN_ITEM_COUNT - 1) ? g->last_branch : g->branch;
            ascii_grid_set(grid, card_x + 1, row_y, branch_cp, fg_conn, bg, CELL_FLAG_NONE);
            ascii_grid_set(grid, card_x + 2, row_y, g->h, fg_conn, bg, CELL_FLAG_NONE);
            ascii_grid_set(grid, card_x + 3, row_y, g->h, fg_conn, bg, CELL_FLAG_NONE);
            ascii_grid_set(grid, card_x + 4, row_y, selected ? g->arrow_r : g->h,
                           fg_conn, bg, CELL_FLAG_NONE);

            if (i < MAIN_ITEM_COUNT - 1) {
                ascii_grid_set(grid, card_x + 1, row_y + 1, g->v, fg_conn, bg, CELL_FLAG_NONE);
                ascii_grid_set(grid, card_x + 1, row_y + 2, g->v, palette->text_muted, panel_bg, CELL_FLAG_NONE);
            }
        }

        ascii_grid_put_str_decoded(grid, card_x + text_off, row_y, card_w - text_off - 4,
                                   titles[i], state->view_decode, seed + (unsigned int)(i * 19 + 7),
                                   fg_title, bg, CELL_FLAG_NONE);
        ascii_grid_put_str_decoded(grid, card_x + text_off, row_y + 1, card_w - text_off - 1,
                                   descs[i], state->view_decode, seed + (unsigned int)(i * 31 + 13),
                                   fg_desc, bg, CELL_FLAG_NONE);

        if (selected) {
            const int arrow_x = card_x + card_w - 3;
            ascii_grid_set(grid, arrow_x, row_y, pulse ? g->arrow_l : ' ', fg_title, bg, CELL_FLAG_NONE);
            ascii_grid_set(grid, arrow_x + 1, row_y, g->arrow_l, fg_title, bg, CELL_FLAG_NONE);
        }
    }
}

static void draw_submenu_view(AsciiGrid *grid, CellRect pr, MenuScreen screen, int selected_idx,
                              const MenuState *state, const AppSettings *settings,
                              const ThemePalette *palette, const GlyphSet *g,
                              double time_sec, Color panel_bg)
{
    const bool compact = menu_is_compact(pr);
    const SubmenuLayout layout = get_submenu_layout(screen, state, settings);
    const SubmenuRowSpec *vis[MAX_SUB_ROWS];
    const int row_count = collect_visible_rows(layout.rows, layout.row_count, vis, MAX_SUB_ROWS);

    char marquee[256];
    format_marquee_text(screen, state, settings, palette, marquee, sizeof(marquee));
    const char *footer = (compact || platform_is_touch())
        ? "TAP ARROWS/SLIDER | TAP OUTSIDE CLOSE"
        : layout.footer;
    draw_panel_shell(grid, pr, marquee, footer, settings, palette, g, time_sec, panel_bg);

    const unsigned int seed = (unsigned int)(time_sec * 24.0);
    const int hdr_x = pr.x + (compact ? 2 : 4);
    const char *heading = compact
        ? ((screen == MENU_SIMULATION) ? "SIMULATION" : "SETTINGS")
        : layout.heading;
    ascii_grid_set(grid, hdr_x, pr.y + 3, g->bullet, palette->accent, panel_bg, CELL_FLAG_NONE);
    ascii_grid_put_str_decoded(grid, hdr_x + 2, pr.y + 3, pr.w - (compact ? 14 : 22),
                               heading, state->view_decode, seed + layout.decode_seed_base,
                               palette->text_primary, panel_bg, CELL_FLAG_NONE);
    const int badge_len = (int)strlen(layout.badge);
    ascii_grid_put_str(grid, pr.x + pr.w - 2 - badge_len, pr.y + 3, layout.badge,
                       palette->text_muted, panel_bg, CELL_FLAG_NONE);

    ascii_grid_draw_stipple_band(grid, hdr_x, pr.y + 4, pr.w - (compact ? 4 : 6), g, palette->stipple, panel_bg);

    const int row_x = pr.x + (compact ? 2 : 4);
    const int row_w = pr.w - (compact ? 4 : 6);
    const int sx = sub_slider_x(pr);
    const int sbw = sub_slider_bar_w(pr);

    for (int i = 0; i < row_count; i++) {
        const SubmenuRowSpec *row = vis[i];
        const int ry = pr.y + 5 + i;
        const bool selected = (selected_idx == i);

        const Color bg = selected ? palette->accent : panel_bg;
        const Color fg = selected ? palette->accent_text : palette->text_primary;
        const Color fg_dim = selected ? palette->accent_text : palette->text_muted;
        const Color fg_acc = selected ? palette->accent_text : palette->accent;

        ascii_grid_fill_rect(grid, row_x, ry, row_w, 1, ' ', fg, bg, CELL_FLAG_NONE);

        if (compact) {
            ascii_grid_set(grid, row_x, ry, selected ? g->arrow_r : g->bullet, fg_acc, bg, CELL_FLAG_NONE);
            ascii_grid_put_str_decoded(grid, row_x + 2, ry, 11, row_display_label(row, true),
                                       state->view_decode, seed + (unsigned int)(i * 17 + layout.decode_seed_base),
                                       fg, bg, CELL_FLAG_NONE);
        } else {
            const int br = (i == row_count - 1) ? g->last_branch : g->branch;
            ascii_grid_set(grid, row_x, ry, br, fg_dim, bg, CELL_FLAG_NONE);
            ascii_grid_set(grid, row_x + 1, ry, g->h, fg_dim, bg, CELL_FLAG_NONE);
            ascii_grid_set(grid, row_x + 2, ry, selected ? g->arrow_r : g->h, fg_acc, bg, CELL_FLAG_NONE);
            ascii_grid_put_str_decoded(grid, row_x + 4, ry, 20, row->label,
                                       state->view_decode, seed + (unsigned int)(i * 17 + layout.decode_seed_base),
                                       fg, bg, CELL_FLAG_NONE);
        }

        if (row->kind == ROW_SLIDER) {
            const int val = get_row_int_value(settings, row->id);
            const float t = (float)(val - row->min_val) / (float)(row->max_val - row->min_val);
            char val_buf[32];
            snprintf(val_buf, sizeof(val_buf), row->slider_fmt, val);
            ascii_grid_draw_slider(grid, sx, ry, sbw, t, g, fg_dim, fg_acc, bg);
            ascii_grid_put_str(grid, sx + sbw + 1, ry, val_buf, fg, bg, CELL_FLAG_NONE);
        } else if (row->kind == ROW_TOGGLE) {
            const bool on = (get_row_int_value(settings, row->id) != 0);
            const int vx = pr.x + pr.w - (compact ? 11 : 13);
            ascii_grid_put_str(grid, vx, ry, on ? row->on_text : row->off_text,
                               on ? fg_acc : fg_dim, bg, CELL_FLAG_NONE);
        } else {
            CellRect left_btn, text_rect, right_btn;
            cycle_widget_rects(pr, ry, &left_btn, &text_rect, &right_btn);

            const bool hover_l = (state->hover_arrow_row == i && state->hover_arrow_dir == -1);
            const bool hover_r = (state->hover_arrow_row == i && state->hover_arrow_dir == 1);

            const Color btn_hover_bg = selected ? panel_bg : palette->accent;
            const Color btn_hover_fg = selected ? palette->accent : palette->accent_text;

            const Color l_bg = hover_l ? btn_hover_bg : bg;
            const Color l_fg = hover_l ? btn_hover_fg : fg_acc;
            const Color r_bg = hover_r ? btn_hover_bg : bg;
            const Color r_fg = hover_r ? btn_hover_fg : fg_acc;

            ascii_grid_set(grid, left_btn.x + 0, ry, '[', hover_l ? l_fg : fg_dim, l_bg, CELL_FLAG_NONE);
            ascii_grid_set(grid, left_btn.x + 1, ry, g->arrow_l, l_fg, l_bg, CELL_FLAG_NONE);
            ascii_grid_set(grid, left_btn.x + 2, ry, ']', hover_l ? l_fg : fg_dim, l_bg, CELL_FLAG_NONE);

            const char *opt = get_row_cycle_label(state, settings, palette, row->id);
            const int opt_len = GetCodepointCount(opt);
            const int pad = (opt_len < text_rect.w) ? (text_rect.w - opt_len) / 2 : 0;
            ascii_grid_put_str_clipped(grid, text_rect.x + pad, ry, text_rect.w - pad,
                                       opt, fg, bg, CELL_FLAG_NONE);

            ascii_grid_set(grid, right_btn.x + 0, ry, '[', hover_r ? r_fg : fg_dim, r_bg, CELL_FLAG_NONE);
            ascii_grid_set(grid, right_btn.x + 1, ry, g->arrow_r, r_fg, r_bg, CELL_FLAG_NONE);
            ascii_grid_set(grid, right_btn.x + 2, ry, ']', hover_r ? r_fg : fg_dim, r_bg, CELL_FLAG_NONE);
        }
    }

    ascii_grid_draw_stipple_band(grid, hdr_x, pr.y + 5 + row_count, pr.w - (compact ? 4 : 6), g, palette->stipple, panel_bg);

    const bool use_unicode = (settings->charset == CHARSET_UNICODE);
    for (int a = 0; a < layout.action_count; a++) {
        const CellRect brect = action_button_rect(pr, row_count, layout.action_count, a);
        const char *label = action_display_label(&layout.actions[a], use_unicode, compact);
        draw_action_box(grid, brect, label, selected_idx == row_count + a, palette, g, panel_bg);
    }
}

void menu_ui_draw(MenuState *state, AsciiGrid *grid,
                  const AppSettings *settings, const ThemePalette *palette,
                  const GlyphSet *glyphs, double time_sec)
{
    if (!state || !grid || !settings || !palette || !glyphs) return;
    if (state->open_progress <= 0.01f) return;

    const MenuScreen active = (state->screen != MENU_CLOSED) ? state->screen : state->last_open_screen;
    const CellRect full_pr = compute_panel_rect(grid, active);
    const float eased = util_ease_out_cubic(state->open_progress);

    Color panel_bg = palette->panel_bg;
    panel_bg.a = (unsigned char)((float)settings->panel_opacity * 2.55f * eased);

    if (eased < 0.96f) {
        CellRect anim_pr = full_pr;
        anim_pr.h = (int)roundf((float)full_pr.h * eased);
        if (anim_pr.h < 3) anim_pr.h = 3;
        anim_pr.y = full_pr.y + (full_pr.h - anim_pr.h) / 2;

        ascii_grid_fill_rect(grid, anim_pr.x, anim_pr.y, anim_pr.w, anim_pr.h,
                             ' ', palette->text_primary, panel_bg, CELL_FLAG_NONE);
        ascii_grid_draw_box(grid, anim_pr.x, anim_pr.y, anim_pr.w, anim_pr.h,
                            glyphs, true, palette->accent, panel_bg, CELL_FLAG_NONE);
        if (anim_pr.h >= 3) {
            ascii_grid_draw_stipple_band(grid, anim_pr.x + 1, anim_pr.y + anim_pr.h / 2,
                                         anim_pr.w - 2, glyphs, palette->stipple, panel_bg);
        }
        return;
    }

    if (active == MENU_SIMULATION) {
        draw_submenu_view(grid, full_pr, MENU_SIMULATION, state->sim_selected,
                          state, settings, palette, glyphs, time_sec, panel_bg);
    } else if (active == MENU_SETTINGS) {
        draw_submenu_view(grid, full_pr, MENU_SETTINGS, state->settings_selected,
                          state, settings, palette, glyphs, time_sec, panel_bg);
    } else {
        draw_main_view(grid, full_pr, state, settings, palette, glyphs, time_sec, panel_bg);
    }
}
