#include "menu_ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

enum {
    MAIN_ITEM_RESUME = 0,
    MAIN_ITEM_SIMULATION = 1,
    MAIN_ITEM_SETTINGS = 2,
    MAIN_ITEM_EXIT = 3,
    MAIN_ITEM_COUNT = 4
};

enum {
    SIM_ITEM_PRESET = 0,
    SIM_ITEM_VIZ = 1,
    SIM_ITEM_PALETTE = 2,
    SIM_ITEM_QUALITY = 3,
    SIM_ITEM_SPIGOT = 4,
    SIM_ITEM_GRAVITY = 5,
    SIM_ITEM_VISCOSITY = 6,
    SIM_ITEM_LOGO_OBS = 7,
    SIM_ITEM_HUD = 8,
    SIM_ITEM_PAUSE = 9,
    SIM_ACTION_CLEAR_WALLS = 10,
    SIM_ACTION_RESET = 11,
    SIM_ACTION_BACK = 12,
    SIM_ITEM_COUNT = 13
};

#ifdef PLATFORM_WEB
enum {
    SET_CHARSET = 0,
    SET_THEME = 1,
    SET_CELL_SCALE = 2,
    SET_SHADOW_DEPTH = 3,
    SET_BACKDROP = 4,
    SET_PANEL_OPACITY = 5,
    SET_ANIMATIONS = 6,
    SET_ROW_COUNT = 7,
    SET_ACTION_RESET = 7,
    SET_ACTION_BACK = 8,
    SET_ITEM_COUNT = 9
};
#define SUB_PANEL_H      19
#else
enum {
    SET_CHARSET = 0,
    SET_THEME = 1,
    SET_CELL_SCALE = 2,
    SET_SHADOW_DEPTH = 3,
    SET_BACKDROP = 4,
    SET_PANEL_OPACITY = 5,
    SET_ALWAYS_ON_TOP = 6,
    SET_DECORATIONS = 7,
    SET_ANIMATIONS = 8,
    SET_ROW_COUNT = 9,
    SET_ACTION_RESET = 9,
    SET_ACTION_BACK = 10,
    SET_ITEM_COUNT = 11
};
#define SUB_PANEL_H      21
#endif

#define MAIN_PANEL_W     58
#define MAIN_PANEL_H     22
#define SUB_PANEL_W      68
#define SIM_PANEL_H      22
#define SLIDER_BAR_W     14

typedef struct {
    int x;
    int y;
    int w;
    int h;
} PanelRect;

static bool cell_in_rect(int c, int r, int x, int y, int w, int h)
{
    return c >= x && c < x + w && r >= y && r < y + h;
}

static PanelRect compute_panel_rect(const AsciiGrid *grid, MenuScreen screen)
{
    PanelRect pr;
    const int target_w = (screen == MENU_MAIN) ? MAIN_PANEL_W : SUB_PANEL_W;
    const int target_h = (screen == MENU_MAIN) ? MAIN_PANEL_H
                       : ((screen == MENU_SIMULATION) ? SIM_PANEL_H : SUB_PANEL_H);

    pr.w = (grid->cols - 4 < target_w) ? (grid->cols - 4) : target_w;
    pr.h = (grid->rows - 2 < target_h) ? (grid->rows - 2) : target_h;
    if (pr.w < 24) pr.w = (grid->cols > 4) ? grid->cols - 2 : grid->cols;
    if (pr.h < 12) pr.h = (grid->rows > 2) ? grid->rows - 2 : grid->rows;

    pr.x = (grid->cols - pr.w) / 2;
    pr.y = (grid->rows - pr.h) / 2;
    return pr;
}

static int wrap_int(int val, int delta, int count)
{
    int next = (val + delta) % count;
    if (next < 0) next += count;
    return next;
}

static int clamp_int(int val, int lo, int hi)
{
    if (val < lo) return lo;
    if (val > hi) return hi;
    return val;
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

static int sub_slider_x(PanelRect pr)
{
    return pr.x + pr.w - 3 - 5 - SLIDER_BAR_W;
}

static void apply_sim_delta(MenuState *state, AppSettings *settings, int item, int delta)
{
    if (delta == 0) return;

    switch (item) {
        case SIM_ITEM_PRESET:
            settings->sim_preset = (SimPreset)wrap_int((int)settings->sim_preset, delta, SIM_PRESET_COUNT);
            state->request_sim_preset_reload = true;
            state->settings_dirty = true;
            break;
        case SIM_ITEM_VIZ:
            settings->sim_viz = (SimVizMode)wrap_int((int)settings->sim_viz, delta, SIM_VIZ_COUNT);
            state->settings_dirty = true;
            break;
        case SIM_ITEM_PALETTE:
            settings->sim_palette = (SimWaterPalette)wrap_int((int)settings->sim_palette, delta, SIM_PALETTE_COUNT);
            state->settings_dirty = true;
            break;
        case SIM_ITEM_QUALITY:
            settings->sim_quality = (SimQuality)wrap_int((int)settings->sim_quality, delta, SIM_QUALITY_COUNT);
            state->request_sim_reconfigure = true;
            state->settings_dirty = true;
            break;
        case SIM_ITEM_SPIGOT:
            settings->sim_spigot_flow = clamp_int(settings->sim_spigot_flow + delta * 5, 0, 100);
            state->settings_dirty = true;
            break;
        case SIM_ITEM_GRAVITY:
            settings->sim_gravity = (SimGravityMode)wrap_int((int)settings->sim_gravity, delta, SIM_GRAV_COUNT);
            state->settings_dirty = true;
            break;
        case SIM_ITEM_VISCOSITY:
            settings->sim_viscosity = clamp_int(settings->sim_viscosity + delta * 4, 0, 100);
            state->settings_dirty = true;
            break;
        case SIM_ITEM_LOGO_OBS:
            settings->sim_logo_obstacle = !settings->sim_logo_obstacle;
            state->settings_dirty = true;
            break;
        case SIM_ITEM_HUD:
            settings->sim_hud_toolbar = !settings->sim_hud_toolbar;
            state->settings_dirty = true;
            break;
        case SIM_ITEM_PAUSE:
            settings->sim_paused = !settings->sim_paused;
            break;
        default:
            break;
    }
}

static void apply_setting_delta(MenuState *state, AppSettings *settings, int item, int delta)
{
    if (delta == 0) return;

    switch (item) {
        case SET_CHARSET:
            settings->charset = (CharsetMode)wrap_int((int)settings->charset, delta, CHARSET_COUNT);
            state->settings_dirty = true;
            break;
        case SET_THEME:
            settings->theme = (ThemeId)wrap_int((int)settings->theme, delta, THEME_COUNT);
            state->settings_dirty = true;
            break;
        case SET_CELL_SCALE:
            settings->cell_scale = clamp_int(settings->cell_scale + delta, 12, 30);
            state->settings_dirty = true;
            break;
        case SET_SHADOW_DEPTH:
            settings->shadow_depth = (ShadowDepth)wrap_int((int)settings->shadow_depth, delta, SHADOW_COUNT);
            state->settings_dirty = true;
            break;
        case SET_BACKDROP:
            settings->backdrop_mode = (BackdropMode)wrap_int((int)settings->backdrop_mode, delta, BACKDROP_COUNT);
            state->settings_dirty = true;
            break;
        case SET_PANEL_OPACITY:
            settings->panel_opacity = clamp_int(settings->panel_opacity + delta * 5, 30, 100);
            state->settings_dirty = true;
            break;
#ifndef PLATFORM_WEB
        case SET_ALWAYS_ON_TOP:
            settings->always_on_top = !settings->always_on_top;
            state->settings_dirty = true;
            break;
        case SET_DECORATIONS:
            settings->decorated = !settings->decorated;
            state->settings_dirty = true;
            break;
#endif
        case SET_ANIMATIONS:
            settings->animations = !settings->animations;
            if (!settings->animations) {
                state->open_progress = (state->screen != MENU_CLOSED) ? 1.0f : 0.0f;
                state->view_decode = 1.0f;
            }
            state->settings_dirty = true;
            break;
        default:
            break;
    }
}

static void begin_slider_drag(MenuState *state, const AsciiGrid *grid, PanelRect pr, int item)
{
    const int sx = sub_slider_x(pr) + 1;
    const int inner = SLIDER_BAR_W - 2;
    state->dragging_slider = item;
    state->drag_slider_x0 = grid->origin_x + ((float)sx + 0.5f) * grid->cell_w;
    state->drag_slider_x1 = grid->origin_x + ((float)(sx + inner - 1) + 0.5f) * grid->cell_w;
}

static float slider_drag_t(const MenuState *state, float mouse_x)
{
    const float span = state->drag_slider_x1 - state->drag_slider_x0;
    if (span <= 1.0f) return 0.0f;
    float t = (mouse_x - state->drag_slider_x0) / span;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return t;
}

static void apply_sim_slider_t(MenuState *state, AppSettings *settings, int item, float t)
{
    if (item == SIM_ITEM_SPIGOT) {
        const int next = clamp_int((int)roundf(t * 20.0f) * 5, 0, 100);
        if (next != settings->sim_spigot_flow) {
            settings->sim_spigot_flow = next;
            state->settings_dirty = true;
        }
    } else if (item == SIM_ITEM_VISCOSITY) {
        const int next = clamp_int((int)roundf(t * 25.0f) * 4, 0, 100);
        if (next != settings->sim_viscosity) {
            settings->sim_viscosity = next;
            state->settings_dirty = true;
        }
    }
}

static void apply_settings_slider_t(MenuState *state, AppSettings *settings, int item, float t)
{
    if (item == SET_CELL_SCALE) {
        const int next = clamp_int(12 + (int)roundf(t * (float)(30 - 12)), 12, 30);
        if (next != settings->cell_scale) {
            settings->cell_scale = next;
            state->settings_dirty = true;
        }
    } else if (item == SET_PANEL_OPACITY) {
        const int steps = (100 - 30) / 5;
        const int next = 30 + (int)roundf(t * (float)steps) * 5;
        if (next != settings->panel_opacity) {
            settings->panel_opacity = clamp_int(next, 30, 100);
            state->settings_dirty = true;
        }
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
#ifdef PLATFORM_WEB
            state->request_web_fullscreen = true;
            open_screen(state, MENU_CLOSED, settings->animations);
#else
            state->should_exit = true;
#endif
            break;
        default:
            break;
    }
}

static void activate_sim_item(MenuState *state, AppSettings *settings, int item)
{
    if (item == SIM_ACTION_CLEAR_WALLS) {
        state->request_sim_clear_walls = true;
    } else if (item == SIM_ACTION_RESET) {
        state->request_sim_preset_reload = true;
    } else if (item == SIM_ACTION_BACK) {
        open_screen(state, MENU_MAIN, settings->animations);
    } else {
        apply_sim_delta(state, settings, item, 1);
    }
}

static void activate_settings_item(MenuState *state, AppSettings *settings, int item)
{
    if (item == SET_ACTION_RESET) {
        const SimQuality prev_q = settings->sim_quality;
        settings_set_defaults(settings);
        state->settings_dirty = true;
        if (settings->sim_quality != prev_q) {
            state->request_sim_reconfigure = true;
        } else {
            state->request_sim_preset_reload = true;
        }
        if (settings->animations) state->view_decode = 0.0f;
    } else if (item == SET_ACTION_BACK) {
        open_screen(state, MENU_MAIN, settings->animations);
    } else {
        apply_setting_delta(state, settings, item, 1);
    }
}

void menu_ui_init(MenuState *state)
{
    if (!state) return;
    memset(state, 0, sizeof(*state));
    state->screen = MENU_CLOSED;
    state->last_open_screen = MENU_MAIN;
    state->dragging_slider = -1;
}

void menu_ui_update(MenuState *state, AppSettings *settings,
                    const AsciiGrid *grid, float dt)
{
    if (!state || !settings || !grid) return;

    /* 1. Toggle shortcuts: Tab & Escape */
    if (IsKeyPressed(KEY_TAB)) {
        if (state->screen == MENU_CLOSED) {
            open_screen(state, MENU_MAIN, settings->animations);
        } else {
            open_screen(state, MENU_CLOSED, settings->animations);
        }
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
            state->open_progress += dt * speed;
            if (state->open_progress > target) state->open_progress = target;
        } else if (state->open_progress > target) {
            state->open_progress -= dt * speed;
            if (state->open_progress < target) state->open_progress = target;
        }

        if (state->screen != MENU_CLOSED && state->view_decode < 1.0f) {
            state->view_decode += dt * 4.5f;
            if (state->view_decode > 1.0f) state->view_decode = 1.0f;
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

    /* 4. Hero screen prompt hover/click when closed */
    if (state->screen == MENU_CLOSED) {
        state->hero_prompt_hovered = mouse_on_grid &&
            cell_in_rect(mc, mr,
                         state->last_hero_prompt.x, state->last_hero_prompt.y,
                         state->last_hero_prompt.w, state->last_hero_prompt.h);
        if (state->hero_prompt_hovered && left_pressed) {
            open_screen(state, MENU_MAIN, settings->animations);
        }
        return;
    }

    state->hero_prompt_hovered = false;
    const PanelRect pr = compute_panel_rect(grid, state->screen);

    /* 5. Click outside floating panel closes overlay */
    if (left_pressed && mouse_on_grid && !cell_in_rect(mc, mr, pr.x, pr.y, pr.w, pr.h)) {
        open_screen(state, MENU_CLOSED, settings->animations);
        return;
    }

    /* 6. Main Overlay Input */
    if (state->screen == MENU_MAIN) {
        if (key_nav_pressed(KEY_DOWN) || key_nav_pressed(KEY_S)) {
            state->main_selected = wrap_int(state->main_selected, 1, MAIN_ITEM_COUNT);
        }
        if (key_nav_pressed(KEY_UP) || key_nav_pressed(KEY_W)) {
            state->main_selected = wrap_int(state->main_selected, -1, MAIN_ITEM_COUNT);
        }
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE)) {
            activate_main_item(state, settings, state->main_selected);
            return;
        }

        if (mouse_on_grid) {
            const int card_x = pr.x + 5;
            const int card_w = pr.w - 8;
            for (int i = 0; i < MAIN_ITEM_COUNT; i++) {
                const int card_y = pr.y + 6 + i * 3;
                if (cell_in_rect(mc, mr, card_x, card_y, card_w, 2)) {
                    state->main_selected = i;
                    if (left_pressed) {
                        activate_main_item(state, settings, i);
                        return;
                    }
                }
            }
        }
        return;
    }

    /* 7. Simulation Overlay Input */
    if (state->screen == MENU_SIMULATION) {
        if (key_nav_pressed(KEY_DOWN) || key_nav_pressed(KEY_S)) {
            state->sim_selected = wrap_int(state->sim_selected, 1, SIM_ITEM_COUNT);
        }
        if (key_nav_pressed(KEY_UP) || key_nav_pressed(KEY_W)) {
            state->sim_selected = wrap_int(state->sim_selected, -1, SIM_ITEM_COUNT);
        }
        if (key_nav_pressed(KEY_LEFT) || key_nav_pressed(KEY_A)) {
            if (state->sim_selected == SIM_ACTION_RESET) state->sim_selected = SIM_ACTION_CLEAR_WALLS;
            else if (state->sim_selected == SIM_ACTION_BACK) state->sim_selected = SIM_ACTION_RESET;
            else apply_sim_delta(state, settings, state->sim_selected, -1);
        }
        if (key_nav_pressed(KEY_RIGHT) || key_nav_pressed(KEY_D)) {
            if (state->sim_selected == SIM_ACTION_CLEAR_WALLS) state->sim_selected = SIM_ACTION_RESET;
            else if (state->sim_selected == SIM_ACTION_RESET) state->sim_selected = SIM_ACTION_BACK;
            else apply_sim_delta(state, settings, state->sim_selected, 1);
        }
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE)) {
            activate_sim_item(state, settings, state->sim_selected);
            return;
        }

        if (state->dragging_slider >= 0 && left_down) {
            apply_sim_slider_t(state, settings, state->dragging_slider,
                               slider_drag_t(state, GetMousePosition().x));
            return;
        }

        if (mouse_on_grid) {
            const int row_x = pr.x + 4;
            const int row_w = pr.w - 6;
            const int sx = sub_slider_x(pr);

            for (int i = 0; i < 10; i++) {
                const int ry = pr.y + 5 + i;
                if (cell_in_rect(mc, mr, row_x, ry, row_w, 1)) {
                    state->sim_selected = i;
                    if (left_pressed) {
                        if ((i == SIM_ITEM_SPIGOT || i == SIM_ITEM_VISCOSITY) &&
                            mc >= sx && mc < sx + SLIDER_BAR_W) {
                            begin_slider_drag(state, grid, pr, i);
                            apply_sim_slider_t(state, settings, i,
                                               slider_drag_t(state, GetMousePosition().x));
                        } else if (i == SIM_ITEM_PRESET || i == SIM_ITEM_VIZ ||
                                   i == SIM_ITEM_PALETTE || i == SIM_ITEM_QUALITY ||
                                   i == SIM_ITEM_GRAVITY) {
                            const int split_x = pr.x + pr.w - 16;
                            const int delta = (mc >= pr.x + pr.w - 28 && mc < split_x) ? -1 : 1;
                            apply_sim_delta(state, settings, i, delta);
                        } else {
                            apply_sim_delta(state, settings, i, 1);
                        }
                        return;
                    }
                }
            }

            /* 3-column action row: Clear Walls | Reset Scene | Back */
            const int btn_y = pr.y + 16;
            const int inner_w = pr.w - 8;
            const int col_w = (inner_w - 2) / 3;
            const int bx0 = pr.x + 4;
            const int bx1 = bx0 + col_w + 1;
            const int bx2 = bx1 + col_w + 1;
            const int w2 = inner_w - (col_w + 1) * 2;

            if (cell_in_rect(mc, mr, bx0, btn_y, col_w, 3)) {
                state->sim_selected = SIM_ACTION_CLEAR_WALLS;
                if (left_pressed) { activate_sim_item(state, settings, SIM_ACTION_CLEAR_WALLS); return; }
            } else if (cell_in_rect(mc, mr, bx1, btn_y, col_w, 3)) {
                state->sim_selected = SIM_ACTION_RESET;
                if (left_pressed) { activate_sim_item(state, settings, SIM_ACTION_RESET); return; }
            } else if (cell_in_rect(mc, mr, bx2, btn_y, w2, 3)) {
                state->sim_selected = SIM_ACTION_BACK;
                if (left_pressed) { activate_sim_item(state, settings, SIM_ACTION_BACK); return; }
            }
        }
        return;
    }

    /* 8. Settings Overlay Input */
    if (state->screen == MENU_SETTINGS) {
        if (key_nav_pressed(KEY_DOWN) || key_nav_pressed(KEY_S)) {
            state->settings_selected = wrap_int(state->settings_selected, 1, SET_ITEM_COUNT);
        }
        if (key_nav_pressed(KEY_UP) || key_nav_pressed(KEY_W)) {
            state->settings_selected = wrap_int(state->settings_selected, -1, SET_ITEM_COUNT);
        }
        if (key_nav_pressed(KEY_LEFT) || key_nav_pressed(KEY_A)) {
            if (state->settings_selected == SET_ACTION_BACK) {
                state->settings_selected = SET_ACTION_RESET;
            } else {
                apply_setting_delta(state, settings, state->settings_selected, -1);
            }
        }
        if (key_nav_pressed(KEY_RIGHT) || key_nav_pressed(KEY_D)) {
            if (state->settings_selected == SET_ACTION_RESET) {
                state->settings_selected = SET_ACTION_BACK;
            } else {
                apply_setting_delta(state, settings, state->settings_selected, 1);
            }
        }
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE)) {
            activate_settings_item(state, settings, state->settings_selected);
            return;
        }

        if (state->dragging_slider >= 0 && left_down) {
            apply_settings_slider_t(state, settings, state->dragging_slider,
                                    slider_drag_t(state, GetMousePosition().x));
            return;
        }

        if (mouse_on_grid) {
            const int row_x = pr.x + 4;
            const int row_w = pr.w - 6;
            const int sx = sub_slider_x(pr);

            for (int i = 0; i < SET_ROW_COUNT; i++) {
                const int ry = pr.y + 5 + i;
                if (cell_in_rect(mc, mr, row_x, ry, row_w, 1)) {
                    state->settings_selected = i;
                    if (left_pressed) {
                        if ((i == SET_CELL_SCALE || i == SET_PANEL_OPACITY) &&
                            mc >= sx && mc < sx + SLIDER_BAR_W) {
                            begin_slider_drag(state, grid, pr, i);
                            apply_settings_slider_t(state, settings, i,
                                                    slider_drag_t(state, GetMousePosition().x));
                        } else if (i == SET_CHARSET || i == SET_THEME ||
                                   i == SET_SHADOW_DEPTH || i == SET_BACKDROP) {
                            const int split_x = pr.x + pr.w - 16;
                            const int delta = (mc >= pr.x + pr.w - 28 && mc < split_x) ? -1 : 1;
                            apply_setting_delta(state, settings, i, delta);
                        } else {
                            apply_setting_delta(state, settings, i, 1);
                        }
                        return;
                    }
                }
            }

            const int btn_y = pr.y + 6 + SET_ROW_COUNT;
            const int inner_w = pr.w - 8;
            const int half_w = (inner_w - 2) / 2;
            const int left_bx = pr.x + 4;
            const int right_bx = left_bx + half_w + 2;

            if (cell_in_rect(mc, mr, left_bx, btn_y, half_w, 3)) {
                state->settings_selected = SET_ACTION_RESET;
                if (left_pressed) {
                    activate_settings_item(state, settings, SET_ACTION_RESET);
                    return;
                }
            } else if (cell_in_rect(mc, mr, right_bx, btn_y, inner_w - half_w - 2, 3)) {
                state->settings_selected = SET_ACTION_BACK;
                if (left_pressed) {
                    activate_settings_item(state, settings, SET_ACTION_BACK);
                    return;
                }
            }
        }
    }
}

static void draw_panel_shell(AsciiGrid *grid, PanelRect pr, const char *marquee_phrase,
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

    for (int r = pr.y + 3; r < pr.y + pr.h - 2; r++) {
        ascii_grid_set(grid, pr.x + 2, r, g->gutter, palette->text_muted, panel_bg, CELL_FLAG_NONE);
    }

    const Color bar_bg = palette->accent;
    const Color bar_fg = palette->accent_text;
    ascii_grid_fill_rect(grid, pr.x + 1, pr.y + pr.h - 2, pr.w - 2, 1, ' ', bar_fg, bar_bg, CELL_FLAG_NONE);
    ascii_grid_put_str_clipped(grid, pr.x + 2, pr.y + pr.h - 2, pr.w - 4,
                               footer_text, bar_fg, bar_bg, CELL_FLAG_NONE);
}

static void draw_action_box(AsciiGrid *grid, int x, int y, int w,
                            const char *label, bool selected,
                            const ThemePalette *palette, const GlyphSet *g, Color panel_bg)
{
    const Color bg = selected ? palette->accent : panel_bg;
    const Color fg = selected ? palette->accent_text : palette->text_primary;
    ascii_grid_fill_rect(grid, x, y, w, 3, ' ', fg, bg, CELL_FLAG_NONE);
    ascii_grid_draw_box(grid, x, y, w, 3, g, false,
                        selected ? palette->accent_text : palette->border, bg, CELL_FLAG_NONE);
    const int lw = GetCodepointCount(label);
    ascii_grid_put_str_clipped(grid, x + (w - lw) / 2, y + 1, w - 2, label, fg, bg, CELL_FLAG_NONE);
}

static void draw_main_view(AsciiGrid *grid, PanelRect pr, const MenuState *state,
                           const AppSettings *settings, const ThemePalette *palette,
                           const GlyphSet *g, double time_sec, Color panel_bg)
{
    const char *marquee = "  ASCIIUI // CONTROL   MAC-APIC 280HZ   KERNEL OVERLAY ";
    const char *footer = (settings->charset == CHARSET_UNICODE)
        ? "[TAB/ESC] CLOSE  ──►  [UP/DN] MOVE  ──►  [ENTER] OPEN"
        : "[TAB/ESC] CLOSE  -->  [UP/DN] MOVE  -->  [ENTER] OPEN";

    draw_panel_shell(grid, pr, marquee, footer, settings, palette, g, time_sec, panel_bg);

    const unsigned int seed = (unsigned int)(time_sec * 24.0);
    ascii_grid_set(grid, pr.x + 4, pr.y + 3, g->bullet, palette->accent, panel_bg, CELL_FLAG_NONE);
    ascii_grid_put_str_decoded(grid, pr.x + 6, pr.y + 3, pr.w - 16,
                               "ASCIIUI :: COMMAND OVERLAY", state->view_decode, seed + 1u,
                               palette->text_primary, panel_bg, CELL_FLAG_NONE);
    ascii_grid_put_str(grid, pr.x + pr.w - 8, pr.y + 3, "v0.2.0",
                       palette->text_muted, panel_bg, CELL_FLAG_NONE);

    ascii_grid_draw_stipple_band(grid, pr.x + 4, pr.y + 4, pr.w - 6, g, palette->stipple, panel_bg);

    const int box_x = pr.x + 4;
    const int box_y = pr.y + 5;
    const int box_w = pr.w - 6;
    const int box_h = 14;
    ascii_grid_draw_box(grid, box_x, box_y, box_w, box_h, g, false, palette->text_muted, panel_bg, CELL_FLAG_NONE);

    static const char *const k_titles[MAIN_ITEM_COUNT] = {
        "[0]  RESUME",
        "[1]  SIMULATION",
        "[2]  SETTINGS",
#ifdef PLATFORM_WEB
        "[3]  FULLSCREEN"
#else
        "[3]  EXIT"
#endif
    };
    static const char *const k_descs[MAIN_ITEM_COUNT] = {
        "Return to floating ASCII water canvas",
        "Fluid presets, visualizer, quality & flow",
        "Theme, charset, scale, shadow & window",
#ifdef PLATFORM_WEB
        "Toggle browser fullscreen viewport"
#else
        "Terminate asciiui process cleanly"
#endif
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

        ascii_grid_put_str_decoded(grid, card_x + 6, row_y, card_w - 12,
                                   k_titles[i], state->view_decode, seed + (unsigned int)(i * 19 + 7),
                                   fg_title, bg, CELL_FLAG_NONE);
        ascii_grid_put_str_decoded(grid, card_x + 6, row_y + 1, card_w - 8,
                                   k_descs[i], state->view_decode, seed + (unsigned int)(i * 31 + 13),
                                   fg_desc, bg, CELL_FLAG_NONE);

        if (selected) {
            const int arrow_x = card_x + card_w - 4;
            ascii_grid_set(grid, arrow_x, row_y, pulse ? g->arrow_l : ' ', fg_title, bg, CELL_FLAG_NONE);
            ascii_grid_set(grid, arrow_x + 1, row_y, g->arrow_l, fg_title, bg, CELL_FLAG_NONE);
        }
    }
}

static void draw_simulation_view(AsciiGrid *grid, PanelRect pr, const MenuState *state,
                                 const AppSettings *settings, const ThemePalette *palette,
                                 const GlyphSet *g, double time_sec, Color panel_bg)
{
    const char *marquee = "  ASCIIUI // FLUID ENGINE   MAC-APIC + MGPCG + CUT-CELLS ";
    const char *footer = "[UP/DN] MOVE  [L/R] ADJUST  [1-4] PRESET  [ESC] BACK";

    draw_panel_shell(grid, pr, marquee, footer, settings, palette, g, time_sec, panel_bg);

    const unsigned int seed = (unsigned int)(time_sec * 24.0);
    ascii_grid_set(grid, pr.x + 4, pr.y + 3, g->bullet, palette->accent, panel_bg, CELL_FLAG_NONE);
    ascii_grid_put_str_decoded(grid, pr.x + 6, pr.y + 3, pr.w - 22,
                               "FLUID SIMULATION PARAMETERS", state->view_decode, seed + 5u,
                               palette->text_primary, panel_bg, CELL_FLAG_NONE);
    ascii_grid_put_str(grid, pr.x + pr.w - 12, pr.y + 3, "MAC-APIC",
                       palette->text_muted, panel_bg, CELL_FLAG_NONE);

    ascii_grid_draw_stipple_band(grid, pr.x + 4, pr.y + 4, pr.w - 6, g, palette->stipple, panel_bg);

    static const char *const k_labels[10] = {
        "PRESET SCENE",
        "VISUALIZER",
        "WATER PALETTE",
        "GRID QUALITY",
        "SPIGOT FLOW",
        "GRAVITY",
        "VISCOSITY",
        "LOGO OBSTACLE",
        "HUD TOOLBAR",
        "SIM STATE"
    };

    const int row_x = pr.x + 4;
    const int row_w = pr.w - 6;
    const int sx = sub_slider_x(pr);

    for (int i = 0; i < 10; i++) {
        const int ry = pr.y + 5 + i;
        const bool selected = (state->sim_selected == i);

        const Color bg = selected ? palette->accent : panel_bg;
        const Color fg = selected ? palette->accent_text : palette->text_primary;
        const Color fg_dim = selected ? palette->accent_text : palette->text_muted;
        const Color fg_acc = selected ? palette->accent_text : palette->accent;

        ascii_grid_fill_rect(grid, row_x, ry, row_w, 1, ' ', fg, bg, CELL_FLAG_NONE);

        const int br = (i == 9) ? g->last_branch : g->branch;
        ascii_grid_set(grid, row_x, ry, br, fg_dim, bg, CELL_FLAG_NONE);
        ascii_grid_set(grid, row_x + 1, ry, g->h, fg_dim, bg, CELL_FLAG_NONE);
        ascii_grid_set(grid, row_x + 2, ry, selected ? g->arrow_r : g->h, fg_acc, bg, CELL_FLAG_NONE);

        ascii_grid_put_str_decoded(grid, row_x + 4, ry, 20, k_labels[i],
                                   state->view_decode, seed + (unsigned int)(i * 19 + 9),
                                   fg, bg, CELL_FLAG_NONE);

        char val_buf[48];
        if (i == SIM_ITEM_SPIGOT || i == SIM_ITEM_VISCOSITY) {
            const int pct = (i == SIM_ITEM_SPIGOT) ? settings->sim_spigot_flow : settings->sim_viscosity;
            snprintf(val_buf, sizeof(val_buf), "%3d%%", pct);
            ascii_grid_draw_slider(grid, sx, ry, SLIDER_BAR_W, (float)pct / 100.0f, g, fg_dim, fg_acc, bg);
            ascii_grid_put_str(grid, sx + SLIDER_BAR_W + 1, ry, val_buf, fg, bg, CELL_FLAG_NONE);
        } else if (i == SIM_ITEM_LOGO_OBS || i == SIM_ITEM_HUD || i == SIM_ITEM_PAUSE) {
            const int vx = pr.x + pr.w - 13;
            if (i == SIM_ITEM_PAUSE) {
                ascii_grid_put_str(grid, vx, ry, settings->sim_paused ? "[0] PAUSE" : "[1] RUN  ",
                                   settings->sim_paused ? fg_dim : fg_acc, bg, CELL_FLAG_NONE);
            } else {
                const bool on = (i == SIM_ITEM_LOGO_OBS) ? settings->sim_logo_obstacle : settings->sim_hud_toolbar;
                ascii_grid_put_str(grid, vx, ry, on ? "[1]  ON " : "[0]  OFF",
                                   on ? fg_acc : fg_dim, bg, CELL_FLAG_NONE);
            }
        } else {
            const char *opt = "";
            if (i == SIM_ITEM_PRESET) opt = sim_preset_name(settings->sim_preset);
            else if (i == SIM_ITEM_VIZ) opt = sim_viz_name(settings->sim_viz);
            else if (i == SIM_ITEM_PALETTE) opt = sim_palette_name(settings->sim_palette);
            else if (i == SIM_ITEM_QUALITY) opt = sim_quality_name(settings->sim_quality);
            else if (i == SIM_ITEM_GRAVITY) opt = sim_gravity_name(settings->sim_gravity);

            const int opt_len = GetCodepointCount(opt);
            const int total_w = opt_len + 4;
            const int vx = pr.x + pr.w - 3 - total_w;
            ascii_grid_set(grid, vx, ry, g->arrow_l, fg_acc, bg, CELL_FLAG_NONE);
            ascii_grid_put_str(grid, vx + 2, ry, opt, fg, bg, CELL_FLAG_NONE);
            ascii_grid_set(grid, vx + 2 + opt_len + 1, ry, g->arrow_r, fg_acc, bg, CELL_FLAG_NONE);
        }
    }

    ascii_grid_draw_stipple_band(grid, pr.x + 4, pr.y + 15, pr.w - 6, g, palette->stipple, panel_bg);

    const int btn_y = pr.y + 16;
    const int inner_w = pr.w - 8;
    const int col_w = (inner_w - 2) / 3;
    const int bx0 = pr.x + 4;
    const int bx1 = bx0 + col_w + 1;
    const int bx2 = bx1 + col_w + 1;
    const int w2 = inner_w - (col_w + 1) * 2;

    draw_action_box(grid, bx0, btn_y, col_w, "[ CLEAR WALLS ]",
                    state->sim_selected == SIM_ACTION_CLEAR_WALLS, palette, g, panel_bg);
    draw_action_box(grid, bx1, btn_y, col_w, "[ RESET SCENE ]",
                    state->sim_selected == SIM_ACTION_RESET, palette, g, panel_bg);
    draw_action_box(grid, bx2, btn_y, w2,
                    (settings->charset == CHARSET_UNICODE) ? "[ ◄ BACK ]" : "[ < BACK ]",
                    state->sim_selected == SIM_ACTION_BACK, palette, g, panel_bg);
}

static void draw_settings_view(AsciiGrid *grid, PanelRect pr, const MenuState *state,
                               const AppSettings *settings, const ThemePalette *palette,
                               const GlyphSet *g, double time_sec, Color panel_bg)
{
    const char *marquee = "  ASCIIUI // SETTINGS   LIVE CONFIG   ASCIIUI // PARAMETERS ";
    const char *footer = "[UP/DN] MOVE  [L/R] ADJUST  [ESC] BACK  [TAB] CLOSE";

    draw_panel_shell(grid, pr, marquee, footer, settings, palette, g, time_sec, panel_bg);

    const unsigned int seed = (unsigned int)(time_sec * 24.0);
    ascii_grid_set(grid, pr.x + 4, pr.y + 3, g->bullet, palette->accent, panel_bg, CELL_FLAG_NONE);
    ascii_grid_put_str_decoded(grid, pr.x + 6, pr.y + 3, pr.w - 22,
                               "SYSTEM CONFIGURATION", state->view_decode, seed + 3u,
                               palette->text_primary, panel_bg, CELL_FLAG_NONE);
    ascii_grid_put_str(grid, pr.x + pr.w - 13, pr.y + 3,
#ifdef PLATFORM_WEB
                       "localStore ",
#else
                       "asciiui.cfg",
#endif
                       palette->text_muted, panel_bg, CELL_FLAG_NONE);

    ascii_grid_draw_stipple_band(grid, pr.x + 4, pr.y + 4, pr.w - 6, g, palette->stipple, panel_bg);

    static const char *const k_labels[SET_ROW_COUNT] = {
        "CHARSET MODE",
        "COLOR THEME",
        "CELL SCALE",
        "SHADOW DEPTH",
        "BACKDROP MODE",
        "PANEL OPACITY",
#ifndef PLATFORM_WEB
        "ALWAYS ON TOP",
        "WINDOW FRAME",
#endif
        "ANIMATIONS"
    };

    const int row_x = pr.x + 4;
    const int row_w = pr.w - 6;
    const int sx = sub_slider_x(pr);

    for (int i = 0; i < SET_ROW_COUNT; i++) {
        const int ry = pr.y + 5 + i;
        const bool selected = (state->settings_selected == i);

        const Color bg = selected ? palette->accent : panel_bg;
        const Color fg = selected ? palette->accent_text : palette->text_primary;
        const Color fg_dim = selected ? palette->accent_text : palette->text_muted;
        const Color fg_acc = selected ? palette->accent_text : palette->accent;

        ascii_grid_fill_rect(grid, row_x, ry, row_w, 1, ' ', fg, bg, CELL_FLAG_NONE);

        const int br = (i == SET_ROW_COUNT - 1) ? g->last_branch : g->branch;
        ascii_grid_set(grid, row_x, ry, br, fg_dim, bg, CELL_FLAG_NONE);
        ascii_grid_set(grid, row_x + 1, ry, g->h, fg_dim, bg, CELL_FLAG_NONE);
        ascii_grid_set(grid, row_x + 2, ry, selected ? g->arrow_r : g->h, fg_acc, bg, CELL_FLAG_NONE);

        ascii_grid_put_str_decoded(grid, row_x + 4, ry, 20, k_labels[i],
                                   state->view_decode, seed + (unsigned int)(i * 17 + 5),
                                   fg, bg, CELL_FLAG_NONE);

        char val_buf[48];
        if (i == SET_CELL_SCALE || i == SET_PANEL_OPACITY) {
            float t = 0.0f;
            if (i == SET_CELL_SCALE) {
                t = (float)(settings->cell_scale - 12) / (float)(30 - 12);
                snprintf(val_buf, sizeof(val_buf), "%2dpx", settings->cell_scale);
            } else {
                t = (float)(settings->panel_opacity - 30) / (float)(100 - 30);
                snprintf(val_buf, sizeof(val_buf), "%3d%%", settings->panel_opacity);
            }
            ascii_grid_draw_slider(grid, sx, ry, SLIDER_BAR_W, t, g, fg_dim, fg_acc, bg);
            ascii_grid_put_str(grid, sx + SLIDER_BAR_W + 1, ry, val_buf, fg, bg, CELL_FLAG_NONE);
#ifndef PLATFORM_WEB
        } else if (i == SET_ALWAYS_ON_TOP || i == SET_DECORATIONS || i == SET_ANIMATIONS) {
            bool on = false;
            if (i == SET_ALWAYS_ON_TOP) on = settings->always_on_top;
            else if (i == SET_DECORATIONS) on = settings->decorated;
            else on = settings->animations;

            const int vx = pr.x + pr.w - 13;
            ascii_grid_put_str(grid, vx, ry, on ? "[1]  ON " : "[0]  OFF",
                               on ? fg_acc : fg_dim, bg, CELL_FLAG_NONE);
#else
        } else if (i == SET_ANIMATIONS) {
            const bool on = settings->animations;
            const int vx = pr.x + pr.w - 13;
            ascii_grid_put_str(grid, vx, ry, on ? "[1]  ON " : "[0]  OFF",
                               on ? fg_acc : fg_dim, bg, CELL_FLAG_NONE);
#endif
        } else {
            const char *opt = "";
            if (i == SET_CHARSET) opt = charset_mode_name(settings->charset);
            else if (i == SET_THEME) opt = palette->name;
            else if (i == SET_SHADOW_DEPTH) opt = shadow_depth_name(settings->shadow_depth);
            else if (i == SET_BACKDROP) opt = backdrop_mode_name(settings->backdrop_mode);

            const int opt_len = GetCodepointCount(opt);
            const int total_w = opt_len + 4;
            const int vx = pr.x + pr.w - 3 - total_w;
            ascii_grid_set(grid, vx, ry, g->arrow_l, fg_acc, bg, CELL_FLAG_NONE);
            ascii_grid_put_str(grid, vx + 2, ry, opt, fg, bg, CELL_FLAG_NONE);
            ascii_grid_set(grid, vx + 2 + opt_len + 1, ry, g->arrow_r, fg_acc, bg, CELL_FLAG_NONE);
        }
    }

    ascii_grid_draw_stipple_band(grid, pr.x + 4, pr.y + 5 + SET_ROW_COUNT, pr.w - 6, g, palette->stipple, panel_bg);

    const int btn_y = pr.y + 6 + SET_ROW_COUNT;
    const int inner_w = pr.w - 8;
    const int half_w = (inner_w - 2) / 2;
    const int left_bx = pr.x + 4;
    const int right_bx = left_bx + half_w + 2;
    const int right_w = inner_w - half_w - 2;

    draw_action_box(grid, left_bx, btn_y, half_w, "[ RESET DEFAULTS ]",
                    state->settings_selected == SET_ACTION_RESET, palette, g, panel_bg);
    draw_action_box(grid, right_bx, btn_y, right_w,
                    (settings->charset == CHARSET_UNICODE) ? "[ ◄ BACK TO MENU ]" : "[ < BACK TO MENU ]",
                    state->settings_selected == SET_ACTION_BACK, palette, g, panel_bg);
}

void menu_ui_draw(MenuState *state, AsciiGrid *grid,
                  const AppSettings *settings, const ThemePalette *palette,
                  const GlyphSet *glyphs, double time_sec)
{
    if (!state || !grid || !settings || !palette || !glyphs) return;
    if (state->open_progress <= 0.01f) return;

    const MenuScreen active = (state->screen != MENU_CLOSED) ? state->screen : state->last_open_screen;
    const PanelRect full_pr = compute_panel_rect(grid, active);
    const float eased = ascii_ease_out_cubic(state->open_progress);

    Color panel_bg = palette->panel_bg;
    panel_bg.a = (unsigned char)((float)settings->panel_opacity * 2.55f * eased);

    if (eased < 0.96f) {
        PanelRect anim_pr = full_pr;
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
        draw_simulation_view(grid, full_pr, state, settings, palette, glyphs, time_sec, panel_bg);
    } else if (active == MENU_SETTINGS) {
        draw_settings_view(grid, full_pr, state, settings, palette, glyphs, time_sec, panel_bg);
    } else {
        draw_main_view(grid, full_pr, state, settings, palette, glyphs, time_sec, panel_bg);
    }
}
