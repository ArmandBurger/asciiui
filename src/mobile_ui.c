#include "mobile_ui.h"
#include "platform.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Stable Hit Zone Identifiers ---- */
enum {
    MHIT_NONE = 0,
    MHIT_TOP_MENU,
    MHIT_TOP_RESET,
    MHIT_TOP_PAUSE,
    MHIT_DOCK_TOOL,
    MHIT_DOCK_LPREV,
    MHIT_DOCK_LCHAR,
    MHIT_DOCK_LNEXT,
    MHIT_DOCK_LSCALE,
    MHIT_DOCK_LMODE,
    MHIT_DOCK_FKIND,
    MHIT_DOCK_FCLR,
    MHIT_DOCK_GDIR_L,
    MHIT_DOCK_GDIR_R,
    MHIT_DOCK_GTILT,
    MHIT_DOCK_G0,
    MHIT_DOCK_PRESET_L,
    MHIT_DOCK_PRESET_R,
    MHIT_DOCK_GRAVQ,
    MHIT_SCRIM,
    MHIT_SHEET_CLOSE,
    MHIT_TAB_BASE = 100,        /* + 0..3 */
    MHIT_TOOL_TILE_BASE = 200,  /* + 0..7 */
    MHIT_SCENE_TILE_BASE = 300, /* + 0..7 */
    MHIT_CARD_L_BASE = 400,     /* + card_idx */
    MHIT_CARD_R_BASE = 500,     /* + card_idx */
    MHIT_CARD_SLIDER_BASE = 600,/* + card_idx */
    MHIT_CARD_TOGGLE_BASE = 700,/* + card_idx */
    MHIT_CARD_ACTION_BASE = 800 /* + card_idx */
};

typedef enum {
    MCARD_CYCLE = 0,
    MCARD_SLIDER = 1,
    MCARD_TOGGLE = 2,
    MCARD_ACTION = 3
} MobileCardKind;

typedef enum {
    MCID_SIM_SOLVER = 0,
    MCID_SIM_VIZ,
    MCID_SIM_PALETTE,
    MCID_SIM_QUALITY,
    MCID_SIM_SPIGOT,
    MCID_SIM_GRAV,
    MCID_SIM_GDIR,
    MCID_SIM_VISC,
    MCID_SIM_HERO,
    MCID_SIM_PAUSE,

    MCID_STY_THEME = 20,
    MCID_STY_CHARSET,
    MCID_STY_SCALE,
    MCID_STY_SHADOW,
    MCID_STY_BACKDROP,
    MCID_STY_OPACITY,
    MCID_STY_ANIMS,
    MCID_STY_ON_TOP,
    MCID_STY_FRAME,
    MCID_STY_FULLSCREEN,
    MCID_STY_RESET_DEF
} MobileCardId;

typedef struct {
    MobileCardId id;
    const char *label;
    MobileCardKind kind;
    int min_val;
    int max_val;
    int step;
    const char *fmt;
    const char *on_txt;
    const char *off_txt;
    bool desktop_only;
    bool web_only;
} MobileCardSpec;

static const MobileCardSpec k_sim_cards[] = {
    { MCID_SIM_SOLVER,  "SOLVER ENGINE", MCARD_CYCLE,  0,   0, 1, NULL,   NULL,      NULL,     false, false },
    { MCID_SIM_VIZ,     "VISUALIZER",    MCARD_CYCLE,  0,   0, 1, NULL,   NULL,      NULL,     false, false },
    { MCID_SIM_PALETTE, "WATER PALETTE", MCARD_CYCLE,  0,   0, 1, NULL,   NULL,      NULL,     false, false },
    { MCID_SIM_QUALITY, "GRID QUALITY",  MCARD_CYCLE,  0,   0, 1, NULL,   NULL,      NULL,     false, false },
    { MCID_SIM_SPIGOT,  "SPIGOT FLOW",   MCARD_SLIDER, 0, 100, 5, "%d%%", NULL,      NULL,     false, false },
    { MCID_SIM_GRAV,    "GRAVITY SCALE", MCARD_CYCLE,  0,   0, 1, NULL,   NULL,      NULL,     false, false },
    { MCID_SIM_GDIR,    "GRAVITY DIR",   MCARD_CYCLE,  0,   0, 1, NULL,   NULL,      NULL,     false, false },
    { MCID_SIM_VISC,    "VISCOSITY",     MCARD_SLIDER, 0, 100, 4, "%d%%", NULL,      NULL,     false, false },
    { MCID_SIM_HERO,    "HERO LETTERS",  MCARD_TOGGLE, 0,   1, 1, NULL,   "ON",      "OFF",    false, false },
    { MCID_SIM_PAUSE,   "SIMULATION",    MCARD_TOGGLE, 0,   1, 1, NULL,   "RUNNING", "PAUSED", false, false }
};

static const MobileCardSpec k_style_cards[] = {
    { MCID_STY_THEME,      "COLOR THEME",    MCARD_CYCLE,  0,   0, 1, NULL,   NULL, NULL,  false, false },
    { MCID_STY_CHARSET,    "CHARSET MODE",   MCARD_CYCLE,  0,   0, 1, NULL,   NULL, NULL,  false, false },
    { MCID_STY_SCALE,      "CELL SCALE",     MCARD_SLIDER, 12, 30, 1, "%dpx", NULL, NULL,  false, false },
    { MCID_STY_SHADOW,     "SHADOW DEPTH",   MCARD_CYCLE,  0,   0, 1, NULL,   NULL, NULL,  false, false },
    { MCID_STY_BACKDROP,   "BACKDROP",       MCARD_CYCLE,  0,   0, 1, NULL,   NULL, NULL,  false, false },
    { MCID_STY_OPACITY,    "PANEL OPACITY",  MCARD_SLIDER, 30,100, 5, "%d%%", NULL, NULL,  false, false },
    { MCID_STY_ANIMS,      "ANIMATIONS",     MCARD_TOGGLE, 0,   1, 1, NULL,   "ON", "OFF", false, false },
    { MCID_STY_ON_TOP,     "ALWAYS ON TOP",  MCARD_TOGGLE, 0,   1, 1, NULL,   "ON", "OFF", true,  false },
    { MCID_STY_FRAME,      "WINDOW FRAME",   MCARD_TOGGLE, 0,   1, 1, NULL,   "ON", "OFF", true,  false },
    { MCID_STY_FULLSCREEN, "FULLSCREEN",     MCARD_ACTION, 0,   0, 1, NULL,   NULL, NULL,  false, true  },
    { MCID_STY_RESET_DEF,  "RESET DEFAULTS", MCARD_ACTION, 0,   0, 1, NULL,   NULL, NULL,  false, false }
};

static const char *const k_tab_names[MOBILE_TAB_COUNT] = {
    "TOOLS", "SCENE", "SIM", "STYLE"
};

static const char *const k_tool_tile_labels[8] = {
    "STIR WATER", "ADD LETTER", "FLOW NODES", "GRAVITY",
    "DRAW WALL",  "POUR WATER", "ERASE",      "CLEAR ALL"
};

static const char *const k_preset_short[SIM_PRESET_COUNT] = {
    "FLOAT", "DROP", "PACHINKO", "DAM BREAK", "WATERFALL", "TWIN JETS", "SLOSH"
};

static const char *const k_grav_short[SIM_GRAV_DIR_COUNT] = {
    "BOT", "TOP", "LFT", "RGT", "PNT", "TLT"
};

/* ---- Verified Atlas Glyphs (100% present in src/ascii_renderer.c) ---- */
static const int k_frac_uni[9] = {
    ' ', 0x258F, 0x258E, 0x258D, 0x258C, 0x258B, 0x258A, 0x2589, 0x2588
};
static const int k_braille_spin[8] = {
    0x280B, 0x2819, 0x2839, 0x2838, 0x283C, 0x2834, 0x2826, 0x2827
};
static const int k_ascii_spin[8] = {
    '|', '/', '-', '\\', '|', '/', '-', '\\'
};
static const int k_reset_spin_uni[8] = {
    'R', 0x2571, 0x2500, 0x2572, 0x2502, 0x2571, 0x2500, 0x2572
};
static const int k_reset_spin_asc[8] = {
    'R', '/', '-', '\\', '|', '/', '-', '\\'
};

typedef struct {
    int bar_x;
    int bar_w;
    int top_y;
    int bot_y;
    int bot_margin;
    int sheet_x;
    int sheet_w;
    int sheet_top_open;
    int sheet_y;
    int content_y;
    int content_h;
} MobileLayout;

/* ---- Small Helpers ---- */

bool mobile_ui_is_active(int win_w, const AsciiGrid *ui_grid)
{
    if (win_w < 780) return true;
    if (ui_grid && ui_grid->cols > 0 && ui_grid->cols < 70) return true;
    if (platform_is_touch()) return true;
    return false;
}

static char mobile_cycle_letter_char(char cur, int delta)
{
    static const char k_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+-*/";
    const int len = (int)(sizeof(k_chars) - 1);
    int idx = 0;
    for (int i = 0; i < len; i++) {
        if (k_chars[i] == cur) {
            idx = i;
            break;
        }
    }
    return k_chars[util_wrap_int(idx, delta, len)];
}

static int collect_cards(MobileSheetTab tab, const MobileCardSpec **out, int max_out)
{
    const bool is_web = platform_is_web();
    const MobileCardSpec *src = (tab == MOBILE_TAB_SIM) ? k_sim_cards : k_style_cards;
    const int src_n = (tab == MOBILE_TAB_SIM)
        ? (int)(sizeof(k_sim_cards) / sizeof(k_sim_cards[0]))
        : (int)(sizeof(k_style_cards) / sizeof(k_style_cards[0]));
    int n = 0;
    for (int i = 0; i < src_n && n < max_out; i++) {
        if (is_web && src[i].desktop_only) continue;
        if (!is_web && src[i].web_only) continue;
        out[n++] = &src[i];
    }
    return n;
}

static void trigger_pulse(MobileUiState *ui, const AppSettings *settings, int id)
{
    if (!ui || !settings || !settings->animations || id == MHIT_NONE) return;
    for (int i = 0; i < MOBILE_MAX_PULSES; i++) {
        if (ui->pulses[i].id == id) {
            ui->pulses[i].ttl = 1.0f;
            return;
        }
    }
    int slot = 0;
    float lowest = 2.0f;
    for (int i = 0; i < MOBILE_MAX_PULSES; i++) {
        if (ui->pulses[i].ttl <= 0.0f) {
            slot = i;
            break;
        }
        if (ui->pulses[i].ttl < lowest) {
            lowest = ui->pulses[i].ttl;
            slot = i;
        }
    }
    ui->pulses[slot].id = id;
    ui->pulses[slot].ttl = 1.0f;
}

static float get_pulse(const MobileUiState *ui, int id)
{
    if (!ui || id == MHIT_NONE) return 0.0f;
    for (int i = 0; i < MOBILE_MAX_PULSES; i++) {
        if (ui->pulses[i].id == id && ui->pulses[i].ttl > 0.0f) {
            return ui->pulses[i].ttl;
        }
    }
    return 0.0f;
}

static void show_toast(MobileUiState *ui, const char *msg)
{
    if (!ui || !msg) return;
    snprintf(ui->toast_text, sizeof(ui->toast_text), "%s", msg);
    ui->toast_timer = 1.25f;
}

static void set_sheet_open(MobileUiState *ui, const AppSettings *settings,
                           bool open, MobileSheetTab tab, bool switch_tab)
{
    if (switch_tab && ui->active_tab != tab) {
        ui->active_tab = tab;
        ui->tab_open_time = 0.0f;
        ui->header_decode = 0.0f;
    }
    if (open && !ui->sheet_open) {
        ui->sheet_open = true;
        ui->pending_close_timer = 0.0f;
        ui->tab_open_time = 0.0f;
        ui->header_decode = 0.0f;
        if (!settings->animations) {
            ui->sheet_progress = 1.0f;
            ui->sheet_vel = 0.0f;
            ui->tab_index_anim = (float)ui->active_tab;
            ui->header_decode = 1.0f;
        }
    } else if (!open && ui->sheet_open) {
        ui->sheet_open = false;
        ui->pending_close_timer = 0.0f;
        if (!settings->animations) {
            ui->sheet_progress = 0.0f;
            ui->sheet_vel = 0.0f;
        }
    }
}

static Color blend_color(Color a, Color b, float t)
{
    t = util_clamp01(t);
    Color out;
    out.r = (unsigned char)util_clamp_int((int)roundf((float)a.r + ((float)b.r - (float)a.r) * t), 0, 255);
    out.g = (unsigned char)util_clamp_int((int)roundf((float)a.g + ((float)b.g - (float)a.g) * t), 0, 255);
    out.b = (unsigned char)util_clamp_int((int)roundf((float)a.b + ((float)b.b - (float)a.b) * t), 0, 255);
    out.a = (unsigned char)util_clamp_int((int)roundf((float)a.a + ((float)b.a - (float)a.a) * t), 0, 255);
    return out;
}

static Color panel_bg_with_opacity(const ThemePalette *palette, const AppSettings *settings)
{
    Color bg = palette->panel_bg;
    const float op = util_clamp01(((float)settings->panel_opacity + 8.0f) / 100.0f);
    bg.a = (unsigned char)util_clamp_int((int)roundf(255.0f * fmaxf(0.42f, op)), 108, 255);
    return bg;
}

static MobileLayout compute_layout(const MobileUiState *ui, const AsciiGrid *grid,
                                   const AppSettings *settings)
{
    MobileLayout L;
    memset(&L, 0, sizeof(L));
    const int cols = (grid && grid->cols > 0) ? grid->cols : 44;
    const int rows = (grid && grid->rows > 0) ? grid->rows : 46;

    int safe_top_px = 0, safe_bot_px = 0;
    platform_get_safe_insets(&safe_top_px, &safe_bot_px, NULL, NULL);
    const int safe_top_r = (grid && grid->cell_h > 1.0f) ? (int)ceilf((float)safe_top_px / grid->cell_h) : 0;
    const int safe_bot_r = (grid && grid->cell_h > 1.0f) ? (int)ceilf((float)safe_bot_px / grid->cell_h) : 0;

    L.sheet_w = (cols < 54) ? cols : 54;
    if (L.sheet_w < 34) L.sheet_w = cols;
    L.sheet_x = (cols - L.sheet_w) / 2;
    L.bar_x = L.sheet_x;
    L.bar_w = L.sheet_w;

    const int base_top = (rows >= 14) ? (1 + util_clamp_int(safe_top_r, 0, 4)) : 0;
    const int top_intro = (settings && settings->animations)
        ? (int)roundf((1.0f - util_ease_out_cubic(util_clamp01(ui->intro_time / 0.25f))) * -4.0f)
        : 0;
    L.top_y = base_top + top_intro;

    L.bot_margin = (rows >= 14) ? (1 + util_clamp_int(safe_bot_r, 0, 4)) : 0;
    const int bot_intro = (settings && settings->animations)
        ? (int)roundf((1.0f - util_ease_out_cubic(util_clamp01((ui->intro_time - 0.05f) / 0.25f))) * 4.0f)
        : 0;
    const int dock_hide = (int)roundf(util_clamp01(ui->sheet_progress) * 5.0f);
    L.bot_y = rows - L.bot_margin - 3 + bot_intro + dock_hide;

    /* Top ~30% remains live open water; clamp cleanly for landscape phones */
    int want_top = (int)roundf((float)rows * 0.30f);
    const int min_top = base_top + 4;
    int max_top = rows - 19;
    if (max_top < min_top) max_top = min_top;
    L.sheet_top_open = util_clamp_int(want_top, min_top, max_top);

    L.sheet_y = (int)roundf((float)(rows + 1) + ((float)L.sheet_top_open - (float)(rows + 1)) * ui->sheet_progress);
    L.content_y = L.sheet_y + 6;
    L.content_h = rows - L.content_y - 2 - util_clamp_int(safe_bot_r, 0, 2);
    if (L.content_h < 0) L.content_h = 0;
    return L;
}

static void add_hit(MobileUiState *ui, int id, int x, int y, int w, int h,
                    int extra_a, int extra_b, bool is_slider)
{
    if (!ui || ui->hit_count >= MOBILE_MAX_HITS || w <= 0 || h <= 0) return;
    MobileHitZone *hz = &ui->hits[ui->hit_count++];
    hz->id = id;
    hz->x = x;
    hz->y = y;
    hz->w = w;
    hz->h = h;
    hz->extra_a = extra_a;
    hz->extra_b = extra_b;
    hz->is_slider = is_slider;
}

static const MobileHitZone *find_hit(const MobileUiState *ui, int col, int row)
{
    for (int i = ui->hit_count - 1; i >= 0; i--) {
        const MobileHitZone *h = &ui->hits[i];
        if (col >= h->x && col < h->x + h->w && row >= h->y && row < h->y + h->h) {
            return h;
        }
    }
    return NULL;
}

/* ---- Card Value Getters / Setters ---- */

static int get_card_int(const AppSettings *s, MobileCardId id)
{
    switch (id) {
        case MCID_SIM_SPIGOT:  return s->sim_spigot_flow;
        case MCID_SIM_VISC:    return s->sim_viscosity;
        case MCID_SIM_HERO:    return s->sim_logo_obstacle ? 1 : 0;
        case MCID_SIM_PAUSE:   return s->sim_paused ? 0 : 1; /* 1=RUNNING */
        case MCID_STY_SCALE:   return s->cell_scale;
        case MCID_STY_OPACITY: return s->panel_opacity;
        case MCID_STY_ANIMS:   return s->animations ? 1 : 0;
        case MCID_STY_ON_TOP:  return s->always_on_top ? 1 : 0;
        case MCID_STY_FRAME:   return s->decorated ? 1 : 0;
        default:               return 0;
    }
}

static const char *get_card_cycle_str(const MenuState *menu, const AppSettings *s,
                                      const ThemePalette *palette, MobileCardId id)
{
    switch (id) {
        case MCID_SIM_SOLVER:
            if (menu && !menu->gpu_solver_available) return "CPU (NO FBO)";
            return (s->sim_solver == SIM_SOLVER_GPU) ? "GPU FBO" : "CPU FLIP";
        case MCID_SIM_VIZ:     return sim_viz_name(s->sim_viz);
        case MCID_SIM_PALETTE: return sim_palette_name(s->sim_palette);
        case MCID_SIM_QUALITY: return sim_quality_name(s->sim_quality);
        case MCID_SIM_GRAV:    return sim_gravity_name(s->sim_gravity);
        case MCID_SIM_GDIR:    return sim_gravity_dir_name(s->sim_gravity_dir);
        case MCID_STY_THEME:   return palette ? palette->name : "THEME";
        case MCID_STY_CHARSET: return (s->charset == CHARSET_UNICODE) ? "UNICODE" : "ASCII 7B";
        case MCID_STY_SHADOW:  return shadow_depth_name(s->shadow_depth);
        case MCID_STY_BACKDROP:return backdrop_mode_name(s->backdrop_mode);
        default:               return "";
    }
}

static void apply_card_slider(MenuState *menu, AppSettings *s, MobileUiState *ui,
                              const MobileCardSpec *card, MobileCardAnim *anim, float t)
{
    if (!card || card->kind != MCARD_SLIDER) return;
    const int steps = (card->max_val - card->min_val) / card->step;
    const int next = util_clamp_int(card->min_val + (int)roundf(util_clamp01(t) * (float)steps) * card->step,
                                    card->min_val, card->max_val);
    int *target = NULL;
    switch (card->id) {
        case MCID_SIM_SPIGOT:  target = &s->sim_spigot_flow; break;
        case MCID_SIM_VISC:    target = &s->sim_viscosity; break;
        case MCID_STY_SCALE:   target = &s->cell_scale; break;
        case MCID_STY_OPACITY: target = &s->panel_opacity; break;
        default: return;
    }
    if (*target != next) {
        *target = next;
        menu->settings_dirty = true;
    }
    if (anim) anim->flash = 1.0f;
    (void)ui;
}

static void apply_card_delta(MobileUiState *ui, MenuState *menu, AppSettings *s,
                             const MobileCardSpec *card, MobileCardAnim *anim, int delta)
{
    if (!card) return;
    if (anim) {
        anim->flash = 1.0f;
        if (card->kind == MCARD_CYCLE) {
            anim->cycle_anim = s->animations ? 0.0f : 1.0f;
            anim->cycle_dir = (delta < 0) ? -1 : 1;
        }
    }

    switch (card->id) {
        case MCID_SIM_SOLVER:
            if (menu->gpu_solver_available) {
                s->sim_solver = (SimSolverMode)util_wrap_int((int)s->sim_solver, delta, SIM_SOLVER_COUNT);
                menu->settings_dirty = true;
                show_toast(ui, (s->sim_solver == SIM_SOLVER_GPU) ? "GPU FBO" : "CPU FLIP");
            }
            break;
        case MCID_SIM_VIZ:
            s->sim_viz = (SimVizMode)util_wrap_int((int)s->sim_viz, delta, SIM_VIZ_COUNT);
            menu->settings_dirty = true;
            break;
        case MCID_SIM_PALETTE:
            s->sim_palette = (SimWaterPalette)util_wrap_int((int)s->sim_palette, delta, SIM_PALETTE_COUNT);
            menu->settings_dirty = true;
            show_toast(ui, sim_palette_name(s->sim_palette));
            break;
        case MCID_SIM_QUALITY:
            s->sim_quality = (SimQuality)util_wrap_int((int)s->sim_quality, delta, SIM_QUALITY_COUNT);
            menu->request_sim_reconfigure = true;
            menu->settings_dirty = true;
            show_toast(ui, sim_quality_name(s->sim_quality));
            break;
        case MCID_SIM_GRAV:
            s->sim_gravity = (SimGravityMode)util_wrap_int((int)s->sim_gravity, delta, SIM_GRAV_COUNT);
            menu->settings_dirty = true;
            break;
        case MCID_SIM_GDIR: {
            const int dir_count = platform_is_web() ? SIM_GRAV_DIR_COUNT : (SIM_GRAV_DIR_COUNT - 1);
            s->sim_gravity_dir = (SimGravityDir)util_wrap_int((int)s->sim_gravity_dir, delta, dir_count);
            if (s->sim_gravity == SIM_GRAV_ZERO) s->sim_gravity = SIM_GRAV_EARTH;
            if (s->sim_gravity_dir == SIM_GRAV_DIR_TILT) platform_request_tilt_gravity();
            menu->settings_dirty = true;
            break;
        }
        case MCID_SIM_HERO:
            s->sim_logo_obstacle = !s->sim_logo_obstacle;
            menu->settings_dirty = true;
            break;
        case MCID_SIM_PAUSE:
            s->sim_paused = !s->sim_paused;
            show_toast(ui, s->sim_paused ? "PAUSED" : "RESUMED");
            break;
        case MCID_STY_THEME:
            s->theme = (ThemeId)util_wrap_int((int)s->theme, delta, THEME_COUNT);
            menu->settings_dirty = true;
            show_toast(ui, theme_get_palette(s->theme)->name);
            break;
        case MCID_STY_CHARSET:
            s->charset = (CharsetMode)util_wrap_int((int)s->charset, delta, CHARSET_COUNT);
            menu->settings_dirty = true;
            show_toast(ui, (s->charset == CHARSET_UNICODE) ? "UNICODE BOX" : "ASCII 7-BIT");
            break;
        case MCID_STY_SHADOW:
            s->shadow_depth = (ShadowDepth)util_wrap_int((int)s->shadow_depth, delta, SHADOW_COUNT);
            menu->settings_dirty = true;
            break;
        case MCID_STY_BACKDROP:
            s->backdrop_mode = (BackdropMode)util_wrap_int((int)s->backdrop_mode, delta, BACKDROP_COUNT);
            menu->settings_dirty = true;
            break;
        case MCID_STY_ANIMS:
            s->animations = !s->animations;
            menu->settings_dirty = true;
            show_toast(ui, s->animations ? "ANIMATIONS ON" : "ANIMATIONS OFF");
            break;
        case MCID_STY_ON_TOP:
            s->always_on_top = !s->always_on_top;
            menu->settings_dirty = true;
            break;
        case MCID_STY_FRAME:
            s->decorated = !s->decorated;
            menu->settings_dirty = true;
            break;
        case MCID_STY_FULLSCREEN:
            menu->request_web_fullscreen = true;
            show_toast(ui, "FULLSCREEN");
            break;
        case MCID_STY_RESET_DEF: {
            const SimQuality prev_q = s->sim_quality;
            settings_set_defaults(s);
            s->sim_quality = platform_recommended_quality();
            menu->settings_dirty = true;
            if (s->sim_quality != prev_q) menu->request_sim_reconfigure = true;
            else menu->request_sim_preset_reload = true;
            show_toast(ui, "DEFAULTS SET");
            break;
        }
        default:
            break;
    }
}

/* ---- Build Frame Hit Zones (Single Source of Truth) ---- */

static void rebuild_hit_zones(MobileUiState *ui, const AsciiGrid *grid,
                              const FluidHudState *hud, const AppSettings *settings,
                              const MobileLayout *L)
{
    ui->hit_count = 0;
    const int rows = grid->rows;
    const int cols = grid->cols;

    const int menu_w = (L->bar_w >= 40) ? 12 : 10;
    add_hit(ui, MHIT_TOP_MENU,  L->bar_x + 1,          L->top_y, menu_w, 3, 0, 0, false);
    add_hit(ui, MHIT_TOP_RESET, L->bar_x + L->bar_w - 12, L->top_y, 5, 3, 0, 0, false);
    add_hit(ui, MHIT_TOP_PAUSE, L->bar_x + L->bar_w - 6,  L->top_y, 5, 3, 0, 0, false);

    ui->top_bar_rect = (CellRect){ L->bar_x, L->top_y, L->bar_w, 3 };
    ui->bot_bar_rect = settings->sim_hud_toolbar
        ? (CellRect){ L->bar_x, L->bot_y, L->bar_w, 3 }
        : (CellRect){ 0, 0, 0, 0 };
    ui->sheet_top_row = L->sheet_y;

    /* Bottom Floating Pill Bar hits (when enabled, visible, and not obscured by open sheet) */
    if (settings->sim_hud_toolbar && L->bot_y < rows && ui->sheet_progress < 0.35f) {
        const int tool_w = (L->bar_w >= 40) ? 12 : 10;
        const int rx = L->bar_x + 1 + tool_w + 1;
        const int rw = (L->bar_x + L->bar_w - 1) - rx;
        add_hit(ui, MHIT_DOCK_TOOL, L->bar_x + 1, L->bot_y, tool_w, 3, 0, 0, false);

        if (hud->active_tool == SIM_TOOL_LETTER) {
            const int arrow_w = (rw >= 28) ? 5 : 4;
            const int char_w = (rw >= 28) ? 5 : 4;
            const int scale_w = 6;
            int cx = rx;
            add_hit(ui, MHIT_DOCK_LPREV, cx, L->bot_y, arrow_w, 3, -1, 0, false); cx += arrow_w;
            add_hit(ui, MHIT_DOCK_LCHAR, cx, L->bot_y, char_w,  3,  1, 0, false); cx += char_w;
            add_hit(ui, MHIT_DOCK_LNEXT, cx, L->bot_y, arrow_w, 3,  1, 0, false); cx += arrow_w + 1;
            add_hit(ui, MHIT_DOCK_LSCALE, cx, L->bot_y, scale_w, 3, 0, 0, false); cx += scale_w + 1;
            const int rem = (L->bar_x + L->bar_w - 1) - cx;
            if (rem >= 4) add_hit(ui, MHIT_DOCK_LMODE, cx, L->bot_y, rem, 3, 0, 0, false);
        } else if (hud->active_tool == SIM_TOOL_FLOW) {
            const int clr_w = 9;
            const int kind_w = rw - clr_w - 1;
            if (kind_w >= 6) add_hit(ui, MHIT_DOCK_FKIND, rx, L->bot_y, kind_w, 3, 0, 0, false);
            add_hit(ui, MHIT_DOCK_FCLR, rx + kind_w + 1, L->bot_y, clr_w, 3, 0, 0, false);
        } else if (hud->active_tool == SIM_TOOL_GRAV) {
            const int g0_w = 6;
            const int tilt_w = platform_is_web() ? 8 : 0;
            const int gdir_w = rw - g0_w - (tilt_w > 0 ? (tilt_w + 2) : 1);
            if (gdir_w >= 6) {
                const int half = gdir_w / 2;
                add_hit(ui, MHIT_DOCK_GDIR_L, rx, L->bot_y, half, 3, -1, 0, false);
                add_hit(ui, MHIT_DOCK_GDIR_R, rx + half, L->bot_y, gdir_w - half, 3, 1, 0, false);
            }
            int gx = rx + gdir_w + 1;
            if (tilt_w > 0) {
                add_hit(ui, MHIT_DOCK_GTILT, gx, L->bot_y, tilt_w, 3, 0, 0, false);
                gx += tilt_w + 1;
            }
            add_hit(ui, MHIT_DOCK_G0, gx, L->bot_y, g0_w, 3, 0, 0, false);
        } else {
            const int grav_w = 9;
            const int pre_w = rw - grav_w - 1;
            if (pre_w >= 8) {
                const int half = pre_w / 2;
                add_hit(ui, MHIT_DOCK_PRESET_L, rx, L->bot_y, half, 3, -1, 0, false);
                add_hit(ui, MHIT_DOCK_PRESET_R, rx + half, L->bot_y, pre_w - half, 3, 1, 0, false);
            }
            add_hit(ui, MHIT_DOCK_GRAVQ, rx + pre_w + 1, L->bot_y, grav_w, 3, 0, 0, false);
        }
    }

    /* Slide-Up Sheet hits */
    if (ui->sheet_progress > 0.05f && ui->sheet_open) {
        if (L->sheet_y > L->top_y + 3) {
            add_hit(ui, MHIT_SCRIM, 0, L->top_y + 3, cols, L->sheet_y - (L->top_y + 3), 0, 0, false);
        }

        /* Close [X] button (generous 8x3 thumb target) */
        add_hit(ui, MHIT_SHEET_CLOSE, L->sheet_x + L->sheet_w - 8, L->sheet_y, 8, 3, 0, 0, false);

        /* 4 Chunky 3-row Tabs */
        const int inner_w = L->sheet_w - 4;
        const int tab_w = inner_w / MOBILE_TAB_COUNT;
        for (int i = 0; i < MOBILE_TAB_COUNT; i++) {
            const int tw = (i == MOBILE_TAB_COUNT - 1) ? (inner_w - tab_w * 3) : tab_w;
            add_hit(ui, MHIT_TAB_BASE + i, L->sheet_x + 2 + i * tab_w, L->sheet_y + 2, tw, 3, i, 0, false);
        }

        if (L->content_h > 2) {
            const int pitch_y = (L->content_h >= 15) ? 4 : 3;
            const int col_gap = 1;
            const int tile_w = (L->sheet_w - 4 - col_gap) / 2;
            const int col1_x = L->sheet_x + 2;
            const int col2_x = col1_x + tile_w + col_gap;

            if (ui->active_tab == MOBILE_TAB_TOOLS) {
                for (int i = 0; i < 8; i++) {
                    const int bx = (i % 2 == 0) ? col1_x : col2_x;
                    const int by = L->content_y + (i / 2) * pitch_y;
                    if (by + 2 < rows - 1) {
                        add_hit(ui, MHIT_TOOL_TILE_BASE + i, bx, by, tile_w, 3, i, 0, false);
                    }
                }
            } else if (ui->active_tab == MOBILE_TAB_SCENE) {
                for (int i = 0; i < 8; i++) {
                    const int bx = (i % 2 == 0) ? col1_x : col2_x;
                    const int by = L->content_y + (i / 2) * pitch_y;
                    if (by + 2 < rows - 1) {
                        add_hit(ui, MHIT_SCENE_TILE_BASE + i, bx, by, tile_w, 3, i, 0, false);
                    }
                }
            } else {
                const int sidx = (ui->active_tab == MOBILE_TAB_SIM) ? 0 : 1;
                const MobileCardSpec *cards[MOBILE_MAX_CARDS];
                const int card_n = collect_cards(ui->active_tab, cards, MOBILE_MAX_CARDS);
                const int row_h = 3;
                const int list_h = (L->content_h > 1) ? (L->content_h - 1) : 0;
                const int max_vis = (list_h > 0) ? (list_h / row_h) : 1;
                const float max_s = (float)((card_n > max_vis) ? (card_n - max_vis) : 0);
                const float sf = fmaxf(0.0f, fminf(max_s, ui->scroll_pos[sidx]));
                const int first = (int)floorf(sf);
                const int sub_off = (int)roundf((sf - (float)first) * (float)row_h);

                const int cx = L->sheet_x + 2;
                const int cw = L->sheet_w - 5;

                for (int vi = 0; vi <= max_vis && first + vi < card_n; vi++) {
                    const int ci = first + vi;
                    const int ry = L->content_y + vi * row_h - sub_off;
                    if (ry + 1 < L->content_y || ry + 1 >= L->content_y + list_h) continue;
                    const int hit_y = (ry < L->content_y) ? L->content_y : ry;
                    const int hit_h = (ry < L->content_y) ? 1 : 2;

                    if (cards[ci]->kind == MCARD_CYCLE) {
                        const int half = cw / 2;
                        add_hit(ui, MHIT_CARD_L_BASE + ci, cx, hit_y, half, hit_h, ci, -1, false);
                        add_hit(ui, MHIT_CARD_R_BASE + ci, cx + half, hit_y, cw - half, hit_h, ci, 1, false);
                    } else if (cards[ci]->kind == MCARD_SLIDER) {
                        const int bar_w = cw - 7;
                        add_hit(ui, MHIT_CARD_SLIDER_BASE + ci, cx, hit_y, cw, hit_h, ci, bar_w, true);
                    } else if (cards[ci]->kind == MCARD_TOGGLE) {
                        add_hit(ui, MHIT_CARD_TOGGLE_BASE + ci, cx, hit_y, cw, hit_h, ci, 0, false);
                    } else {
                        add_hit(ui, MHIT_CARD_ACTION_BASE + ci, cx, hit_y, cw, hit_h, ci, 0, false);
                    }
                }
            }
        }
    }
    (void)settings;
}

/* ---- Dispatch Tap / Click Action ---- */

static void execute_hit(MobileUiState *ui, MenuState *menu, FluidHudState *hud,
                        AppSettings *settings, const MobileHitZone *h, int click_col)
{
    if (!h) return;

    if (h->id == MHIT_TOP_MENU) {
        trigger_pulse(ui, settings, h->id);
        if (ui->sheet_open) set_sheet_open(ui, settings, false, ui->active_tab, false);
        else set_sheet_open(ui, settings, true, MOBILE_TAB_SIM, true);
        return;
    }
    if (h->id == MHIT_TOP_RESET) {
        trigger_pulse(ui, settings, h->id);
        ui->reset_spin_timer = 0.45f;
        hud->request_preset_reload = true;
        show_toast(ui, "SCENE RESET");
        return;
    }
    if (h->id == MHIT_TOP_PAUSE) {
        trigger_pulse(ui, settings, h->id);
        settings->sim_paused = !settings->sim_paused;
        show_toast(ui, settings->sim_paused ? "PAUSED" : "RESUMED");
        return;
    }
    if (h->id == MHIT_DOCK_TOOL) {
        trigger_pulse(ui, settings, h->id);
        set_sheet_open(ui, settings, true, MOBILE_TAB_TOOLS, true);
        return;
    }
    if (h->id == MHIT_DOCK_LPREV || h->id == MHIT_DOCK_LCHAR || h->id == MHIT_DOCK_LNEXT) {
        trigger_pulse(ui, settings, h->id);
        hud->letter_char = mobile_cycle_letter_char(hud->letter_char, h->extra_a);
        return;
    }
    if (h->id == MHIT_DOCK_LSCALE) {
        trigger_pulse(ui, settings, h->id);
        hud->letter_scale = (hud->letter_scale >= FLUID_LETTER_MAX_SCALE)
            ? FLUID_LETTER_MIN_SCALE : (hud->letter_scale + 1);
        char msg[24];
        snprintf(msg, sizeof(msg), "SIZE %dX", hud->letter_scale);
        show_toast(ui, msg);
        return;
    }
    if (h->id == MHIT_DOCK_LMODE) {
        trigger_pulse(ui, settings, h->id);
        hud->letter_mode = (LetterBodyMode)(((int)hud->letter_mode + 1) % LETTER_BODY_COUNT);
        char msg[24];
        snprintf(msg, sizeof(msg), "MODE: %s", letter_body_mode_short(hud->letter_mode));
        show_toast(ui, msg);
        return;
    }
    if (h->id == MHIT_DOCK_FKIND) {
        trigger_pulse(ui, settings, h->id);
        hud->flow_kind = (hud->flow_kind == ASIM_FLOW_EMITTER) ? ASIM_FLOW_DRAIN : ASIM_FLOW_EMITTER;
        show_toast(ui, (hud->flow_kind == ASIM_FLOW_EMITTER) ? "SPIGOT MODE" : "DRAIN MODE");
        return;
    }
    if (h->id == MHIT_DOCK_FCLR) {
        trigger_pulse(ui, settings, h->id);
        hud->request_clear_walls = true;
        show_toast(ui, "OBJECTS CLEARED");
        return;
    }
    if (h->id == MHIT_DOCK_GDIR_L || h->id == MHIT_DOCK_GDIR_R) {
        trigger_pulse(ui, settings, MHIT_DOCK_GDIR_L);
        const int dir_count = platform_is_web() ? SIM_GRAV_DIR_COUNT : (SIM_GRAV_DIR_COUNT - 1);
        settings->sim_gravity_dir = (SimGravityDir)util_wrap_int((int)settings->sim_gravity_dir, h->extra_a, dir_count);
        if (settings->sim_gravity == SIM_GRAV_ZERO) settings->sim_gravity = SIM_GRAV_EARTH;
        if (settings->sim_gravity_dir == SIM_GRAV_DIR_TILT) platform_request_tilt_gravity();
        hud->settings_changed = true;
        char msg[24];
        snprintf(msg, sizeof(msg), "GRAV: %s", k_grav_short[settings->sim_gravity_dir]);
        show_toast(ui, msg);
        return;
    }
    if (h->id == MHIT_DOCK_GTILT) {
        trigger_pulse(ui, settings, h->id);
        settings->sim_gravity = SIM_GRAV_EARTH;
        settings->sim_gravity_dir = SIM_GRAV_DIR_TILT;
        platform_request_tilt_gravity();
        hud->settings_changed = true;
        show_toast(ui, "TILT GRAVITY");
        return;
    }
    if (h->id == MHIT_DOCK_G0) {
        trigger_pulse(ui, settings, h->id);
        settings->sim_gravity = (settings->sim_gravity == SIM_GRAV_ZERO) ? SIM_GRAV_EARTH : SIM_GRAV_ZERO;
        hud->settings_changed = true;
        show_toast(ui, (settings->sim_gravity == SIM_GRAV_ZERO) ? "ZERO-G ON" : "GRAVITY ON");
        return;
    }
    if (h->id == MHIT_DOCK_PRESET_L || h->id == MHIT_DOCK_PRESET_R) {
        trigger_pulse(ui, settings, MHIT_DOCK_PRESET_L);
        settings->sim_preset = (SimPreset)util_wrap_int((int)settings->sim_preset, h->extra_a, SIM_PRESET_COUNT);
        hud->request_preset_reload = true;
        hud->settings_changed = true;
        show_toast(ui, k_preset_short[settings->sim_preset]);
        return;
    }
    if (h->id == MHIT_DOCK_GRAVQ) {
        trigger_pulse(ui, settings, h->id);
        const int dir_count = platform_is_web() ? SIM_GRAV_DIR_COUNT : (SIM_GRAV_DIR_COUNT - 1);
        if (settings->sim_gravity == SIM_GRAV_ZERO) {
            settings->sim_gravity = SIM_GRAV_EARTH;
            settings->sim_gravity_dir = SIM_GRAV_DIR_BOTTOM;
        } else if ((int)settings->sim_gravity_dir >= dir_count - 1) {
            settings->sim_gravity = SIM_GRAV_ZERO;
        } else {
            settings->sim_gravity_dir = (SimGravityDir)((int)settings->sim_gravity_dir + 1);
            if (settings->sim_gravity_dir == SIM_GRAV_DIR_TILT) platform_request_tilt_gravity();
        }
        hud->settings_changed = true;
        if (settings->sim_gravity == SIM_GRAV_ZERO) {
            show_toast(ui, "ZERO-G ON");
        } else {
            char msg[24];
            snprintf(msg, sizeof(msg), "GRAV: %s", k_grav_short[settings->sim_gravity_dir]);
            show_toast(ui, msg);
        }
        return;
    }
    if (h->id == MHIT_SCRIM || h->id == MHIT_SHEET_CLOSE) {
        trigger_pulse(ui, settings, h->id);
        set_sheet_open(ui, settings, false, ui->active_tab, false);
        return;
    }
    if (h->id >= MHIT_TAB_BASE && h->id < MHIT_TAB_BASE + MOBILE_TAB_COUNT) {
        const MobileSheetTab next = (MobileSheetTab)(h->id - MHIT_TAB_BASE);
        trigger_pulse(ui, settings, h->id);
        ui->pending_close_timer = 0.0f;
        if (ui->active_tab != next) {
            ui->active_tab = next;
            ui->tab_open_time = 0.0f;
            ui->header_decode = 0.0f;
        }
        return;
    }
    if (h->id >= MHIT_TOOL_TILE_BASE && h->id < MHIT_TOOL_TILE_BASE + 8) {
        const int idx = h->id - MHIT_TOOL_TILE_BASE;
        trigger_pulse(ui, settings, h->id);
        if (idx == 7) {
            hud->request_clear_walls = true;
            show_toast(ui, "ALL CLEARED");
        } else {
            const SimTool next_tool = (SimTool)idx;
            if (hud->active_tool != next_tool) {
                hud->active_tool = next_tool;
                ui->last_synced_tool = next_tool;
                ui->dock_morph = settings->animations ? 0.0f : 1.0f;
            }
            char msg[24];
            snprintf(msg, sizeof(msg), "TOOL: %s", sim_tool_name(next_tool));
            show_toast(ui, msg);
        }
        if (settings->animations) ui->pending_close_timer = 0.14f;
        else set_sheet_open(ui, settings, false, ui->active_tab, false);
        return;
    }
    if (h->id >= MHIT_SCENE_TILE_BASE && h->id < MHIT_SCENE_TILE_BASE + 8) {
        const int idx = h->id - MHIT_SCENE_TILE_BASE;
        trigger_pulse(ui, settings, h->id);
        if (idx == 7) {
            ui->reset_spin_timer = 0.45f;
            hud->request_preset_reload = true;
            show_toast(ui, "SCENE RESET");
        } else {
            settings->sim_preset = (SimPreset)idx;
            hud->request_preset_reload = true;
            hud->settings_changed = true;
            show_toast(ui, k_preset_short[idx]);
        }
        if (settings->animations) ui->pending_close_timer = 0.14f;
        else set_sheet_open(ui, settings, false, ui->active_tab, false);
        return;
    }

    /* SIM / STYLE scrollable card hits */
    if (ui->active_tab == MOBILE_TAB_SIM || ui->active_tab == MOBILE_TAB_STYLE) {
        const MobileCardSpec *cards[MOBILE_MAX_CARDS];
        const int card_n = collect_cards(ui->active_tab, cards, MOBILE_MAX_CARDS);
        MobileCardAnim *anims = (ui->active_tab == MOBILE_TAB_SIM) ? ui->sim_anim : ui->style_anim;
        const int ci = h->extra_a;
        if (ci < 0 || ci >= card_n) return;

        if (h->id >= MHIT_CARD_L_BASE && h->id < MHIT_CARD_R_BASE + MOBILE_MAX_CARDS) {
            apply_card_delta(ui, menu, settings, cards[ci], &anims[ci], h->extra_b);
        } else if (h->id >= MHIT_CARD_SLIDER_BASE && h->id < MHIT_CARD_SLIDER_BASE + MOBILE_MAX_CARDS) {
            const float denom = (h->extra_b > 1) ? (float)(h->extra_b - 1) : 1.0f;
            const float t = util_clamp01((float)(click_col - h->x) / denom);
            apply_card_slider(menu, settings, ui, cards[ci], &anims[ci], t);
        } else if (h->id >= MHIT_CARD_TOGGLE_BASE && h->id < MHIT_CARD_TOGGLE_BASE + MOBILE_MAX_CARDS) {
            apply_card_delta(ui, menu, settings, cards[ci], &anims[ci], 1);
        } else if (h->id >= MHIT_CARD_ACTION_BASE && h->id < MHIT_CARD_ACTION_BASE + MOBILE_MAX_CARDS) {
            trigger_pulse(ui, settings, h->id);
            apply_card_delta(ui, menu, settings, cards[ci], &anims[ci], 1);
        }
    }
}

/* ---- Public Lifecycle & Update ---- */

void mobile_ui_init(MobileUiState *ui)
{
    if (!ui) return;
    memset(ui, 0, sizeof(*ui));
    ui->active_tab = MOBILE_TAB_TOOLS;
    ui->header_decode = 1.0f;
    ui->dock_morph = 1.0f;
    ui->active_slider_card = -1;
    ui->drag_slider_card = -1;
    ui->last_synced_tool = SIM_TOOL_STIR;
    ui->initialized = true;
}

void mobile_ui_get_canvas_rect(const AsciiGrid *ui_grid, const AppSettings *settings,
                               int win_w, int win_h,
                               float *out_x, float *out_y, float *out_w, float *out_h)
{
    float x = 0.0f;
    float y = 0.0f;
    float w = (float)win_w;
    float h = (float)win_h;

    if (ui_grid && ui_grid->rows > 10 && ui_grid->cell_h > 1.0f) {
        int safe_top_px = 0, safe_bot_px = 0;
        platform_get_safe_insets(&safe_top_px, &safe_bot_px, NULL, NULL);
        const int safe_top_r = (int)ceilf((float)safe_top_px / ui_grid->cell_h);
        const int safe_bot_r = (int)ceilf((float)safe_bot_px / ui_grid->cell_h);

        const int base_top = (ui_grid->rows >= 14) ? (1 + util_clamp_int(safe_top_r, 0, 4)) : 0;
        const int bot_margin = (ui_grid->rows >= 14) ? (1 + util_clamp_int(safe_bot_r, 0, 4)) : 0;
        const bool show_bot = (!settings || settings->sim_hud_toolbar);
        const int base_bot = show_bot ? (ui_grid->rows - bot_margin - 3) : ui_grid->rows;

        const bool use_rails = ((base_bot - (base_top + 3)) >= 10);
        const int tank_top_r = base_top + 3 + (use_rails ? 1 : 0);
        const int tank_bot_r = base_bot - ((show_bot && use_rails) ? 1 : 0);

        if (tank_bot_r > tank_top_r + 4) {
            y = ui_grid->origin_y + (float)tank_top_r * ui_grid->cell_h;
            const float y1 = ui_grid->origin_y + (float)tank_bot_r * ui_grid->cell_h;
            h = fmaxf(ui_grid->cell_h * 4.0f, y1 - y);
        }
    }

    if (out_x) *out_x = x;
    if (out_y) *out_y = y;
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
}

bool mobile_ui_point_in_chrome(const MobileUiState *ui, const AsciiGrid *grid, Vector2 pos)
{
    if (!ui || !grid) return false;
    if (ui->sheet_open || ui->sheet_progress > 0.05f) return true;
    int col = -1, row = -1;
    if (!ascii_grid_screen_to_cell(grid, pos, &col, &row)) return false;
    if (util_cell_in_rect(col, row, ui->top_bar_rect)) return true;
    if (util_cell_in_rect(col, row, ui->bot_bar_rect)) return true;
    return false;
}

static void sync_card_animations(MobileUiState *ui, const AppSettings *settings, float dt)
{
    for (int t = 0; t < 2; t++) {
        const MobileSheetTab tab = (t == 0) ? MOBILE_TAB_SIM : MOBILE_TAB_STYLE;
        const MobileCardSpec *cards[MOBILE_MAX_CARDS];
        const int n = collect_cards(tab, cards, MOBILE_MAX_CARDS);
        MobileCardAnim *anims = (t == 0) ? ui->sim_anim : ui->style_anim;
        for (int i = 0; i < n; i++) {
            const int cur = get_card_int(settings, cards[i]->id);
            if (!anims[i].initialized) {
                anims[i].cycle_anim = 1.0f;
                anims[i].cycle_dir = 1;
                anims[i].flash = 0.0f;
                anims[i].slider_disp = (float)cur;
                anims[i].toggle_pos = (cur != 0) ? 0.0f : 1.0f;
                anims[i].initialized = true;
            }
            if (!settings->animations) {
                anims[i].cycle_anim = 1.0f;
                anims[i].flash = 0.0f;
                anims[i].slider_disp = (float)cur;
                anims[i].toggle_pos = (cur != 0) ? 0.0f : 1.0f;
            } else {
                const float ease_s = 1.0f - expf(-dt * 22.0f);
                const float ease_t = 1.0f - expf(-dt * 19.0f);
                anims[i].slider_disp += ((float)cur - anims[i].slider_disp) * ease_s;
                const float target_pos = (cur != 0) ? 0.0f : 1.0f;
                anims[i].toggle_pos += (target_pos - anims[i].toggle_pos) * ease_t;
                anims[i].cycle_anim = fminf(1.0f, anims[i].cycle_anim + dt * 5.0f);
                anims[i].flash = fmaxf(0.0f, anims[i].flash - dt * 4.0f);
            }
        }
    }
}

void mobile_ui_update(MobileUiState *ui, MenuState *menu, FluidHudState *hud,
                      FluidWorld *sim, AppSettings *settings,
                      const AsciiGrid *grid, float dt)
{
    if (!ui || !menu || !hud || !sim || !settings || !grid) return;
    if (!ui->initialized) mobile_ui_init(ui);

    /* Sync tool changes coming from keyboard shortcuts */
    if (hud->active_tool != ui->last_synced_tool) {
        ui->last_synced_tool = hud->active_tool;
        ui->dock_morph = settings->animations ? 0.0f : 1.0f;
    }

    /* Keyboard Tab / Esc toggles sheet seamlessly on narrow desktop */
    if (IsKeyPressed(KEY_TAB)) {
        if (ui->sheet_open) set_sheet_open(ui, settings, false, ui->active_tab, false);
        else set_sheet_open(ui, settings, true, MOBILE_TAB_SIM, true);
    } else if (IsKeyPressed(KEY_ESCAPE) && ui->sheet_open) {
        set_sheet_open(ui, settings, false, ui->active_tab, false);
    }

    /* Step animations */
    if (!settings->animations) {
        ui->intro_time = 10.0f;
        ui->sheet_progress = ui->sheet_open ? 1.0f : 0.0f;
        ui->sheet_vel = 0.0f;
        ui->tab_index_anim = (float)ui->active_tab;
        ui->tab_open_time = 10.0f;
        ui->header_decode = 1.0f;
        ui->dock_morph = 1.0f;
        ui->reset_spin_timer = 0.0f;
        ui->pending_close_timer = 0.0f;
        for (int i = 0; i < MOBILE_MAX_PULSES; i++) ui->pulses[i].ttl = 0.0f;
    } else {
        ui->intro_time += dt;
        ui->tab_open_time += dt;
        ui->header_decode = fminf(1.0f, ui->header_decode + dt * 4.4f);
        ui->dock_morph = fminf(1.0f, ui->dock_morph + dt * 4.6f);
        if (ui->reset_spin_timer > 0.0f) {
            ui->reset_spin_timer = fmaxf(0.0f, ui->reset_spin_timer - dt);
        }
        if (ui->pending_close_timer > 0.0f) {
            ui->pending_close_timer -= dt;
            if (ui->pending_close_timer <= 0.0f) {
                ui->pending_close_timer = 0.0f;
                ui->sheet_open = false;
            }
        }

        /* Damped spring for bottom sheet slide */
        const float target_p = ui->sheet_open ? 1.0f : 0.0f;
        const float stiffness = ui->sheet_open ? 235.0f : 280.0f;
        const float damping = ui->sheet_open ? 22.5f : 30.0f;
        const float force = (target_p - ui->sheet_progress) * stiffness - ui->sheet_vel * damping;
        ui->sheet_vel += force * dt;
        ui->sheet_progress += ui->sheet_vel * dt;
        if (fabsf(target_p - ui->sheet_progress) < 0.002f && fabsf(ui->sheet_vel) < 0.01f) {
            ui->sheet_progress = target_p;
            ui->sheet_vel = 0.0f;
        }

        const float tab_ease = 1.0f - expf(-dt * 18.0f);
        ui->tab_index_anim += ((float)ui->active_tab - ui->tab_index_anim) * tab_ease;

        for (int i = 0; i < MOBILE_MAX_PULSES; i++) {
            if (ui->pulses[i].ttl > 0.0f) {
                ui->pulses[i].ttl = fmaxf(0.0f, ui->pulses[i].ttl - dt * 5.2f);
            }
        }
    }

    if (ui->toast_timer > 0.0f) {
        ui->toast_timer = fmaxf(0.0f, ui->toast_timer - dt);
    }

    sync_card_animations(ui, settings, dt);

    /* Compute layout & rebuild hit zones for this exact frame */
    const MobileLayout L = compute_layout(ui, grid, settings);
    rebuild_hit_zones(ui, grid, hud, settings, &L);

    /* Inertia scroll physics for SIM & STYLE */
    for (int sidx = 0; sidx < 2; sidx++) {
        const MobileSheetTab tab = (sidx == 0) ? MOBILE_TAB_SIM : MOBILE_TAB_STYLE;
        const MobileCardSpec *cards[MOBILE_MAX_CARDS];
        const int card_n = collect_cards(tab, cards, MOBILE_MAX_CARDS);
        const int list_h = (L.content_h > 1) ? (L.content_h - 1) : 1;
        const int max_vis = (list_h / 3 > 0) ? (list_h / 3) : 1;
        const float max_s = (float)((card_n > max_vis) ? (card_n - max_vis) : 0);

        const bool scrolling_this = (ui->drag_active && ui->drag_mode == 2 &&
                                     ((sidx == 0 && ui->active_tab == MOBILE_TAB_SIM) ||
                                      (sidx == 1 && ui->active_tab == MOBILE_TAB_STYLE)));
        if (!scrolling_this) {
            if (fabsf(ui->scroll_vel[sidx]) > 0.02f) {
                ui->scroll_pos[sidx] += ui->scroll_vel[sidx] * dt;
                ui->scroll_vel[sidx] *= expf(-dt * 8.5f);
            } else {
                ui->scroll_vel[sidx] = 0.0f;
            }
            if (ui->scroll_pos[sidx] < 0.0f) {
                ui->scroll_pos[sidx] = 0.0f;
                if (ui->scroll_vel[sidx] < -0.5f) ui->edge_bounce[sidx] = -1.0f;
                ui->scroll_vel[sidx] = 0.0f;
            } else if (ui->scroll_pos[sidx] > max_s) {
                ui->scroll_pos[sidx] = max_s;
                if (ui->scroll_vel[sidx] > 0.5f) ui->edge_bounce[sidx] = 1.0f;
                ui->scroll_vel[sidx] = 0.0f;
            }
        }
        if (fabsf(ui->edge_bounce[sidx]) > 0.01f) {
            ui->edge_bounce[sidx] *= expf(-dt * 7.0f);
        } else {
            ui->edge_bounce[sidx] = 0.0f;
        }
    }

    /* Pointer / Touch interaction */
    const Vector2 mpos = GetMousePosition();
    int mc = -1, mr = -1;
    const bool on_grid = ascii_grid_screen_to_cell(grid, mpos, &mc, &mr);
    const MobileHitZone *hit = on_grid ? find_hit(ui, mc, mr) : NULL;

    const bool is_touch = platform_is_touch();
    const bool lpressed = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    const bool ldown = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    const bool lreleased = IsMouseButtonReleased(MOUSE_BUTTON_LEFT);

    /* Hover state (desktop narrow windows only, avoid sticky touch hover) */
    if (!is_touch && !ui->drag_active) {
        ui->hover_id = hit ? hit->id : MHIT_NONE;
    } else if (is_touch && !ldown) {
        ui->hover_id = MHIT_NONE;
    }

    /* Mouse wheel scrolling inside SIM / STYLE */
    if (ui->sheet_open && (ui->active_tab == MOBILE_TAB_SIM || ui->active_tab == MOBILE_TAB_STYLE)) {
        const float wheel = GetMouseWheelMove();
        if (wheel != 0.0f) {
            const int sidx = (ui->active_tab == MOBILE_TAB_SIM) ? 0 : 1;
            const MobileCardSpec *cards[MOBILE_MAX_CARDS];
            const int card_n = collect_cards(ui->active_tab, cards, MOBILE_MAX_CARDS);
            const int list_h = (L.content_h > 1) ? (L.content_h - 1) : 1;
            const int max_vis = (list_h / 3 > 0) ? (list_h / 3) : 1;
            const float max_s = (float)((card_n > max_vis) ? (card_n - max_vis) : 0);
            if (settings->animations) {
                ui->scroll_vel[sidx] += (wheel < 0.0f) ? 6.0f : -6.0f;
            } else {
                ui->scroll_pos[sidx] = fmaxf(0.0f, fminf(max_s, ui->scroll_pos[sidx] + ((wheel < 0.0f) ? 1.0f : -1.0f)));
            }
        }
    }

    if (lpressed && on_grid) {
        const bool in_sheet_scroll_area = (ui->sheet_open &&
            (ui->active_tab == MOBILE_TAB_SIM || ui->active_tab == MOBILE_TAB_STYLE) &&
            mr >= L.content_y && mc >= L.sheet_x && mc < L.sheet_x + L.sheet_w);

        if (hit || in_sheet_scroll_area) {
            ui->drag_active = true;
            ui->drag_mode = 0;
            ui->drag_moved = false;
            ui->drag_start_x = mpos.x;
            ui->drag_start_y = mpos.y;
            ui->drag_last_y = mpos.y;
            ui->drag_start_cr = mr;
            ui->pressed_id = hit ? hit->id : MHIT_NONE;
            ui->press_origin_id = ui->pressed_id;
            ui->active_slider_card = -1;
            ui->drag_slider_card = -1;

            if (hit && hit->is_slider) {
                ui->drag_slider_card = hit->extra_a;
                ui->drag_slider_x = hit->x;
                ui->drag_slider_w = hit->extra_b;
                ui->active_slider_card = hit->extra_a;
            }
            if (in_sheet_scroll_area) {
                const int sidx = (ui->active_tab == MOBILE_TAB_SIM) ? 0 : 1;
                ui->scroll_vel[sidx] = 0.0f;
            }
        }
    }

    if (ui->drag_active && ldown) {
        const float dx = mpos.x - ui->drag_start_x;
        const float dy = mpos.y - ui->drag_start_y;
        const bool is_scroll_tab = (ui->sheet_open &&
            (ui->active_tab == MOBILE_TAB_SIM || ui->active_tab == MOBILE_TAB_STYLE));

        if (ui->drag_mode == 0) {
            if (fabsf(dx) > 6.0f || fabsf(dy) > 6.0f) {
                if (ui->drag_slider_card >= 0 && fabsf(dx) >= fabsf(dy)) {
                    ui->drag_mode = 1; /* Axis-locked horizontal slider drag */
                    ui->pressed_id = MHIT_NONE;
                } else if (is_scroll_tab && ui->drag_start_cr >= L.content_y) {
                    ui->drag_mode = 2; /* Vertical inertia scroll */
                    ui->pressed_id = MHIT_NONE;
                    ui->active_slider_card = -1;
                }
            }
            if (ui->drag_mode == 0) {
                /* Visual un-press if finger slides off the originally pressed control */
                ui->pressed_id = (hit && hit->id == ui->press_origin_id) ? ui->press_origin_id : MHIT_NONE;
            }
        }

        if (ui->drag_mode == 1 && ui->drag_slider_card >= 0 && is_scroll_tab) {
            ui->drag_moved = true;
            const MobileCardSpec *cards[MOBILE_MAX_CARDS];
            const int card_n = collect_cards(ui->active_tab, cards, MOBILE_MAX_CARDS);
            MobileCardAnim *anims = (ui->active_tab == MOBILE_TAB_SIM) ? ui->sim_anim : ui->style_anim;
            if (ui->drag_slider_card < card_n) {
                const float x0 = grid->origin_x + ((float)ui->drag_slider_x + 0.5f) * grid->cell_w;
                const float span = fmaxf(1.0f, (float)(ui->drag_slider_w - 1) * grid->cell_w);
                const float t = util_clamp01((mpos.x - x0) / span);
                apply_card_slider(menu, settings, ui, cards[ui->drag_slider_card],
                                  &anims[ui->drag_slider_card], t);
            }
        } else if (ui->drag_mode == 2 && is_scroll_tab) {
            ui->drag_moved = true;
            const int sidx = (ui->active_tab == MOBILE_TAB_SIM) ? 0 : 1;
            const MobileCardSpec *cards[MOBILE_MAX_CARDS];
            const int card_n = collect_cards(ui->active_tab, cards, MOBILE_MAX_CARDS);
            const int list_h = (L.content_h > 1) ? (L.content_h - 1) : 1;
            const int max_vis = (list_h / 3 > 0) ? (list_h / 3) : 1;
            const float max_s = (float)((card_n > max_vis) ? (card_n - max_vis) : 0);

            const float card_px = fmaxf(24.0f, grid->cell_h * 3.0f);
            const float step_delta = -(mpos.y - ui->drag_last_y) / card_px;
            const float next_s = ui->scroll_pos[sidx] + step_delta;
            if (next_s < 0.0f) {
                ui->scroll_pos[sidx] = 0.0f;
                ui->edge_bounce[sidx] = -1.0f;
                ui->scroll_vel[sidx] = 0.0f;
            } else if (next_s > max_s) {
                ui->scroll_pos[sidx] = max_s;
                ui->edge_bounce[sidx] = 1.0f;
                ui->scroll_vel[sidx] = 0.0f;
            } else {
                ui->scroll_pos[sidx] = next_s;
                if (dt > 1e-4f) {
                    const float inst_v = (step_delta / dt) * 0.85f;
                    ui->scroll_vel[sidx] = ui->scroll_vel[sidx] * 0.45f + inst_v * 0.55f;
                }
            }
            ui->drag_last_y = mpos.y;
        }
    }

    if (lreleased || !ldown) {
        if (ui->drag_active) {
            const bool was_moved = ui->drag_moved;
            const int origin_id = ui->press_origin_id;
            ui->drag_active = false;
            ui->drag_mode = 0;
            ui->pressed_id = MHIT_NONE;
            ui->press_origin_id = MHIT_NONE;
            ui->active_slider_card = -1;
            ui->drag_slider_card = -1;
            if (!was_moved && hit && hit->id == origin_id) {
                execute_hit(ui, menu, hud, settings, hit, mc);
            }
        } else {
            ui->pressed_id = MHIT_NONE;
            ui->press_origin_id = MHIT_NONE;
            ui->active_slider_card = -1;
        }
    }

    /* Report whether water input should be blocked this frame */
    ui->sheet_blocking = (ui->sheet_open || ui->sheet_progress > 0.05f);
    ui->pointer_over_ui = ui->sheet_blocking || ui->drag_active ||
                          (hit != NULL) || mobile_ui_point_in_chrome(ui, grid, mpos);
}

/* ---- Pure-ASCII Drawing Primitives ---- */

static void draw_mobile_box(AsciiGrid *grid, int x, int y, int w, int h,
                            bool use_unicode, int style, Color fg, Color bg)
{
    /* style: 0=single, 1=bold, 2=double */
    int tl, tr, bl, br, hh, vv;
    if (use_unicode) {
        if (style == 2) {
            tl = 0x2554; tr = 0x2557; bl = 0x255A; br = 0x255D; hh = 0x2550; vv = 0x2551;
        } else if (style == 1) {
            tl = 0x250F; tr = 0x2513; bl = 0x2517; br = 0x251B; hh = 0x2501; vv = 0x2503;
        } else {
            tl = 0x250C; tr = 0x2510; bl = 0x2514; br = 0x2518; hh = 0x2500; vv = 0x2502;
        }
    } else {
        if (style == 2) {
            tl = '+'; tr = '+'; bl = '+'; br = '+'; hh = '='; vv = '|';
        } else if (style == 1) {
            tl = '#'; tr = '#'; bl = '#'; br = '#'; hh = '='; vv = '|';
        } else {
            tl = '+'; tr = '+'; bl = '+'; br = '+'; hh = '-'; vv = '|';
        }
    }

    ascii_grid_set(grid, x, y, tl, fg, bg, CELL_FLAG_NONE);
    ascii_grid_set(grid, x + w - 1, y, tr, fg, bg, CELL_FLAG_NONE);
    ascii_grid_set(grid, x, y + h - 1, bl, fg, bg, CELL_FLAG_NONE);
    ascii_grid_set(grid, x + w - 1, y + h - 1, br, fg, bg, CELL_FLAG_NONE);
    for (int c = x + 1; c < x + w - 1; c++) {
        ascii_grid_set(grid, c, y, hh, fg, bg, CELL_FLAG_NONE);
        ascii_grid_set(grid, c, y + h - 1, hh, fg, bg, CELL_FLAG_NONE);
    }
    for (int r = y + 1; r < y + h - 1; r++) {
        ascii_grid_set(grid, x, r, vv, fg, bg, CELL_FLAG_NONE);
        ascii_grid_set(grid, x + w - 1, r, vv, fg, bg, CELL_FLAG_NONE);
    }
}

static void draw_tile_btn(AsciiGrid *grid, const MobileUiState *ui,
                          const AppSettings *settings, const ThemePalette *palette,
                          int id, int x, int y, int w, int h,
                          const char *label, bool active, float decode_p,
                          bool breathe)
{
    if (w < 3 || h < 1 || y >= grid->rows || y + h <= 0) return;

    const bool use_unicode = (settings->charset == CHARSET_UNICODE);
    const bool is_pressed = (ui->pressed_id == id);
    const bool is_hovered = (ui->hover_id == id);
    const float pulse = get_pulse(ui, id);

    const Color panel_bg = panel_bg_with_opacity(palette, settings);
    const Color hover_bg = blend_color(panel_bg, palette->accent, 0.14f);

    const bool inverted = active || is_pressed || (pulse > 0.58f);
    const Color bg = inverted ? palette->accent : (is_hovered ? hover_bg : panel_bg);
    const Color fg = inverted ? palette->accent_text : palette->text_primary;
    const Color bfg = inverted
        ? palette->accent_text
        : ((is_hovered || pulse > 0.10f || (breathe && settings->animations)) ? palette->accent : palette->border);
    const int box_style = (is_pressed || pulse > 0.35f || is_hovered) ? 1 : 0;

    ascii_grid_fill_rect(grid, x, y, w, h, ' ', fg, bg, CELL_FLAG_NONE);
    draw_mobile_box(grid, x, y, w, h, use_unicode, box_style, bfg, bg);

    const int mid_y = y + (h / 2);

    /* Tactile release ripple wipe across interior row */
    if (pulse > 0.02f && settings->animations && w > 2) {
        const int inner = w - 2;
        const int wipe = (int)((1.0f - pulse) * (float)inner);
        const int cp_med = use_unicode ? 0x2593 : '=';
        const int cp_stp = use_unicode ? 0x2592 : ':';
        const int cp_emp = use_unicode ? 0x2591 : '.';
        const Color r_fg = inverted ? palette->accent_text : palette->accent;
        const Color r_muted = inverted ? palette->accent_text : palette->text_muted;
        for (int dc = 0; dc < inner; dc++) {
            const int dist = abs(dc - wipe);
            if (dist == 0) ascii_grid_set(grid, x + 1 + dc, mid_y, cp_med, r_fg, bg, CELL_FLAG_NONE);
            else if (dist == 1) ascii_grid_set(grid, x + 1 + dc, mid_y, cp_stp, r_fg, bg, CELL_FLAG_NONE);
            else if (dist == 2) ascii_grid_set(grid, x + 1 + dc, mid_y, cp_emp, r_muted, bg, CELL_FLAG_NONE);
        }
    }

    /* Inner corner press pips on hold */
    if (is_pressed && settings->animations && w >= 5) {
        ascii_grid_set(grid, x + 1, mid_y, use_unicode ? 0x25BA : '>', fg, bg, CELL_FLAG_NONE);
        ascii_grid_set(grid, x + w - 2, mid_y, use_unicode ? 0x25C4 : '<', fg, bg, CELL_FLAG_NONE);
    }

    if (label && label[0] != '\0' && w > 2) {
        const int inner = w - 2;
        const int text_len = GetCodepointCount(label);
        const int clipped_len = (text_len < inner) ? text_len : inner;
        const int pad = (inner - clipped_len) / 2;
        if (settings->animations && decode_p < 0.999f) {
            ascii_grid_put_str_decoded(grid, x + 1 + pad, mid_y, inner - pad,
                                       label, util_clamp01(decode_p),
                                       (unsigned int)((x * 3 + y * 5) & 63),
                                       fg, bg, CELL_FLAG_NONE);
        } else {
            ascii_grid_put_str_clipped(grid, x + 1 + pad, mid_y, inner - pad,
                                       label, fg, bg, CELL_FLAG_NONE);
        }
    }
}

static void draw_scrollable_cards(AsciiGrid *grid, const MobileUiState *ui,
                                  const MenuState *menu, const AppSettings *settings,
                                  const ThemePalette *palette, const MobileLayout *L)
{
    const bool use_unicode = (settings->charset == CHARSET_UNICODE);
    const int sidx = (ui->active_tab == MOBILE_TAB_SIM) ? 0 : 1;
    const MobileCardSpec *cards[MOBILE_MAX_CARDS];
    const int card_n = collect_cards(ui->active_tab, cards, MOBILE_MAX_CARDS);
    const MobileCardAnim *anims = (ui->active_tab == MOBILE_TAB_SIM) ? ui->sim_anim : ui->style_anim;

    const Color panel_bg = panel_bg_with_opacity(palette, settings);
    const Color track_bg = palette->scrim_bg;
    const int sy = L->content_y;
    const int sh = (L->content_h > 1) ? (L->content_h - 1) : 0;
    if (sh <= 0) return;

    const int row_h = 3;
    const int max_vis = (sh / row_h > 0) ? (sh / row_h) : 1;
    const float max_s = (float)((card_n > max_vis) ? (card_n - max_vis) : 0);
    const float sf = fmaxf(0.0f, fminf(max_s, ui->scroll_pos[sidx]));
    const int first = (int)floorf(sf);
    const int sub_off = (int)roundf((sf - (float)first) * (float)row_h);

    const int x = L->sheet_x + 2;
    const int w = L->sheet_w - 5;

    for (int vi = 0; vi <= max_vis && first + vi < card_n; vi++) {
        const int ci = first + vi;
        const MobileCardSpec *card = cards[ci];
        const MobileCardAnim *anim = &anims[ci];

        const float delay = (float)vi * 0.028f;
        const float enter_p = settings->animations
            ? util_ease_out_cubic(util_clamp01((ui->tab_open_time - delay) / 0.16f))
            : 1.0f;
        const int enter_slide = (int)roundf((1.0f - enter_p) * 2.0f);

        const int ry = sy + vi * row_h - sub_off + enter_slide;
        if (ry + 1 < sy || ry + 1 >= sy + sh) continue;

        /* Label row */
        if (ry >= sy && ry < sy + sh) {
            char lbl[40];
            snprintf(lbl, sizeof(lbl), "%s %s", use_unicode ? "◆" : "*", card->label);
            const Color lbl_fg = (anim->flash > 0.15f) ? palette->accent : palette->text_muted;
            if (settings->animations && enter_p < 0.999f) {
                ascii_grid_put_str_decoded(grid, x, ry, w, lbl, enter_p,
                                           (unsigned int)(ci + 3), lbl_fg, panel_bg, CELL_FLAG_NONE);
            } else {
                ascii_grid_put_str_clipped(grid, x, ry, w, lbl, lbl_fg, panel_bg, CELL_FLAG_NONE);
            }
        }

        /* Interactive control row */
        const int cy = ry + 1;
        if (cy >= sy && cy < sy + sh) {
            if (card->kind == MCARD_CYCLE) {
                const bool left_hot = (ui->pressed_id == MHIT_CARD_L_BASE + ci) ||
                                      (anim->flash > 0.2f && anim->cycle_dir < 0);
                const bool right_hot = (ui->pressed_id == MHIT_CARD_R_BASE + ci) ||
                                       (anim->flash > 0.2f && anim->cycle_dir > 0);
                const Color l_bg = left_hot ? palette->text_primary : palette->accent;
                const Color r_bg = right_hot ? palette->text_primary : palette->accent;

                ascii_grid_fill_rect(grid, x, cy, 5, 1, ' ', palette->accent_text, l_bg, CELL_FLAG_NONE);
                ascii_grid_set(grid, x + (left_hot ? 1 : 2), cy,
                               use_unicode ? 0x25C4 : '<', palette->accent_text, l_bg, CELL_FLAG_NONE);

                const int mid_w = w - 10;
                ascii_grid_fill_rect(grid, x + 5, cy, mid_w, 1, ' ', palette->text_primary, track_bg, CELL_FLAG_NONE);
                const char *val = get_card_cycle_str(menu, settings, palette, card->id);
                const int val_len = GetCodepointCount(val);
                const int nudge = (anim->cycle_anim < 1.0f && settings->animations)
                    ? (int)roundf((1.0f - anim->cycle_anim) * 2.0f * (float)anim->cycle_dir) : 0;
                const int pad = util_clamp_int(((mid_w - val_len) / 2) + nudge,
                                               0, (mid_w > val_len) ? (mid_w - val_len) : 0);
                const Color v_fg = (anim->flash > 0.25f) ? palette->accent : palette->text_primary;
                if (settings->animations && anim->cycle_anim < 0.999f) {
                    ascii_grid_put_str_decoded(grid, x + 5 + pad, cy, mid_w - pad, val,
                                               anim->cycle_anim, (unsigned int)(ci * 5 + 1),
                                               v_fg, track_bg, CELL_FLAG_NONE);
                } else {
                    ascii_grid_put_str_clipped(grid, x + 5 + pad, cy, mid_w - pad, val,
                                               v_fg, track_bg, CELL_FLAG_NONE);
                }

                ascii_grid_fill_rect(grid, x + w - 5, cy, 5, 1, ' ', palette->accent_text, r_bg, CELL_FLAG_NONE);
                ascii_grid_set(grid, x + w - (right_hot ? 2 : 3), cy,
                               use_unicode ? 0x25BA : '>', palette->accent_text, r_bg, CELL_FLAG_NONE);
            } else if (card->kind == MCARD_SLIDER) {
                const int bar_w = w - 7;
                const float span = (float)(card->max_val - card->min_val);
                const float frac = (span > 0.0f) ? util_clamp01((anim->slider_disp - (float)card->min_val) / span) : 0.0f;
                const float exact = frac * (float)bar_w;
                const int full = (int)floorf(exact);
                const int part = util_clamp_int((int)roundf((exact - (float)full) * 8.0f), 0, 8);
                const bool dragging = (ui->active_slider_card == ci);

                const int cp_fill = use_unicode ? 0x2588 : '#';
                const int cp_thumb = use_unicode ? 0x2593 : '=';
                const int cp_empty = use_unicode ? 0x2591 : '.';

                for (int i = 0; i < bar_w; i++) {
                    if (i < full) {
                        const bool is_thumb = dragging && (i == ((full > 0) ? (full - 1) : 0));
                        ascii_grid_set(grid, x + i, cy, is_thumb ? cp_thumb : cp_fill,
                                       is_thumb ? palette->hero_highlight : palette->accent,
                                       track_bg, CELL_FLAG_NONE);
                    } else if (i == full && part > 0) {
                        const int cp = use_unicode ? k_frac_uni[part] : ((part >= 4) ? '=' : ':');
                        ascii_grid_set(grid, x + i, cy, cp,
                                       dragging ? palette->hero_highlight : palette->accent,
                                       track_bg, CELL_FLAG_NONE);
                    } else {
                        ascii_grid_set(grid, x + i, cy, cp_empty, palette->border, track_bg, CELL_FLAG_NONE);
                    }
                }
                char val_buf[16];
                snprintf(val_buf, sizeof(val_buf), card->fmt ? card->fmt : "%d",
                         get_card_int(settings, card->id));
                const Color txt_fg = (dragging || anim->flash > 0.15f) ? palette->accent : palette->text_primary;
                ascii_grid_put_str_clipped(grid, x + bar_w + 2, cy, 6, val_buf, txt_fg, panel_bg, CELL_FLAG_NONE);
            } else if (card->kind == MCARD_TOGGLE) {
                const char *on_lbl = card->on_txt ? card->on_txt : "ON";
                const char *off_lbl = card->off_txt ? card->off_txt : "OFF";
                const int half = w / 2;
                const int pill_w = half;
                const int pill_x = x + (int)roundf(anim->toggle_pos * (float)(w - pill_w));

                for (int c = x; c < x + w; c++) {
                    const bool in_pill = (c >= pill_x && c < pill_x + pill_w);
                    ascii_grid_set(grid, c, cy, ' ',
                                   in_pill ? palette->accent_text : palette->text_muted,
                                   in_pill ? palette->accent : track_bg, CELL_FLAG_NONE);
                }

                const int on_len = (int)strlen(on_lbl);
                const int on_sx = x + (half - on_len) / 2;
                for (int i = 0; i < on_len; i++) {
                    const int c = on_sx + i;
                    const bool in_pill = (c >= pill_x && c < pill_x + pill_w);
                    ascii_grid_set(grid, c, cy, (unsigned char)on_lbl[i],
                                   in_pill ? palette->accent_text : palette->text_muted,
                                   in_pill ? palette->accent : track_bg, CELL_FLAG_NONE);
                }

                const int off_len = (int)strlen(off_lbl);
                const int off_sx = x + half + ((w - half) - off_len) / 2;
                for (int i = 0; i < off_len; i++) {
                    const int c = off_sx + i;
                    const bool in_pill = (c >= pill_x && c < pill_x + pill_w);
                    ascii_grid_set(grid, c, cy, (unsigned char)off_lbl[i],
                                   in_pill ? palette->accent_text : palette->text_muted,
                                   in_pill ? palette->accent : track_bg, CELL_FLAG_NONE);
                }
            } else {
                const int act_id = MHIT_CARD_ACTION_BASE + ci;
                const bool hot = (ui->pressed_id == act_id) || (get_pulse(ui, act_id) > 0.25f);
                const Color abg = hot ? palette->accent : track_bg;
                const Color afg = hot ? palette->accent_text : palette->text_primary;
                ascii_grid_fill_rect(grid, x, cy, w, 1, ' ', afg, abg, CELL_FLAG_NONE);
                char act_lbl[32];
                snprintf(act_lbl, sizeof(act_lbl), "[ %s ]", card->label);
                const int alen = (int)strlen(act_lbl);
                const int apad = (w > alen) ? ((w - alen) / 2) : 0;
                ascii_grid_put_str_clipped(grid, x + apad, cy, w - apad, act_lbl, afg, abg, CELL_FLAG_NONE);
            }
        }

        /* Subtle divider row */
        if (ry + 2 >= sy && ry + 2 < sy + sh) {
            const int dot_cp = use_unicode ? 0x00B7 : '.';
            for (int c = x; c < x + w; c += 2) {
                ascii_grid_set(grid, c, ry + 2, dot_cp, palette->border, panel_bg, CELL_FLAG_NONE);
            }
        }
    }

    /* Animated ASCII Scrollbar on right edge */
    const int sb_x = L->sheet_x + L->sheet_w - 2;
    const int cp_emp = use_unicode ? 0x2591 : '.';
    const int cp_fil = use_unicode ? 0x2588 : '#';
    for (int r = sy; r < sy + sh; r++) {
        ascii_grid_set(grid, sb_x, r, cp_emp, palette->border, panel_bg, CELL_FLAG_NONE);
    }
    if (max_s > 0.0f && card_n > 0) {
        int thumb_h = (int)roundf(((float)max_vis / (float)card_n) * (float)sh);
        if (thumb_h < 3) thumb_h = 3;
        if (thumb_h > sh) thumb_h = sh;
        const int thumb_y = sy + (int)roundf((sf / max_s) * (float)(sh - thumb_h));
        for (int r = thumb_y; r < thumb_y + thumb_h && r < sy + sh; r++) {
            ascii_grid_set(grid, sb_x, r, cp_fil, palette->accent, panel_bg, CELL_FLAG_NONE);
        }
        if (ui->edge_bounce[sidx] < -0.15f) {
            ascii_grid_set(grid, sb_x, sy, use_unicode ? 0x25B2 : '^', palette->hero_highlight, panel_bg, CELL_FLAG_NONE);
        }
        if (ui->edge_bounce[sidx] > 0.15f) {
            ascii_grid_set(grid, sb_x, sy + sh - 1, use_unicode ? 0x25BC : 'v', palette->hero_highlight, panel_bg, CELL_FLAG_NONE);
        }
    } else {
        for (int r = sy; r < sy + sh; r++) {
            ascii_grid_set(grid, sb_x, r, cp_fil, palette->text_muted, panel_bg, CELL_FLAG_NONE);
        }
    }
}

/* ---- Main Draw Entry ---- */

void mobile_ui_draw(MobileUiState *ui, AsciiGrid *grid, const MenuState *menu,
                    const FluidHudState *hud, const FluidWorld *sim,
                    const AppSettings *settings, const ThemePalette *palette,
                    const GlyphSet *glyphs, int current_fps, bool using_gpu,
                    double time_sec)
{
    if (!ui || !grid || !menu || !hud || !sim || !settings || !palette || !glyphs) return;

    const bool use_unicode = (settings->charset == CHARSET_UNICODE);
    const MobileLayout L = compute_layout(ui, grid, settings);
    const Color panel_bg = panel_bg_with_opacity(palette, settings);

    /* Subtle live stipple scrim over open water above the rising sheet */
    const float sp = util_clamp01(ui->sheet_progress);
    if (sp > 0.04f) {
        const int step = (sp > 0.65f) ? 2 : ((sp > 0.30f) ? 3 : 4);
        const int dot_cp = use_unicode ? 0x00B7 : '.';
        Color dot_fg = util_scale_alpha(palette->border, 0.55f * sp);
        Color scrim_tint = util_scale_alpha(palette->scrim_bg, 0.35f * sp);
        const int lim_r = (L.sheet_y < grid->rows) ? L.sheet_y : grid->rows;
        for (int r = L.top_y + 3; r < lim_r; r++) {
            if (r < 0) continue;
            for (int c = (r & 1); c < grid->cols; c += step) {
                ascii_grid_set(grid, c, r, dot_cp, dot_fg, scrim_tint, CELL_FLAG_NONE);
            }
        }
    }

    /* 1. Top Floating 3-Row Bar */
    const int menu_w = (L.bar_w >= 40) ? 12 : 10;
    const bool menu_blink = (ui->sheet_open && settings->animations && sin(time_sec * 4.5) > 0.2);
    const char *menu_lbl = use_unicode
        ? (menu_blink ? "▼ MENU" : "◆ MENU")
        : (menu_blink ? "v MENU" : "* MENU");
    draw_tile_btn(grid, ui, settings, palette, MHIT_TOP_MENU,
                  L.bar_x + 1, L.top_y, menu_w, 3, menu_lbl, ui->sheet_open, 1.0f, false);

    /* Center living Braille telemetry or decoded action toast */
    const int stat_x_min = L.bar_x + 1 + menu_w + 1;
    const int stat_x_max = L.bar_x + L.bar_w - 13;
    const int stat_avail = stat_x_max - stat_x_min;
    if (stat_avail >= 6 && L.top_y + 1 >= 0 && L.top_y + 1 < grid->rows) {
        Color pill_bg = util_scale_alpha(palette->scrim_bg, 0.65f);
        if (ui->toast_timer > 0.0f) {
            const float tp = util_clamp01((1.25f - ui->toast_timer) / 0.18f);
            const int tlen = GetCodepointCount(ui->toast_text);
            const int clen = (tlen < stat_avail) ? tlen : stat_avail;
            const int sx = stat_x_min + (stat_avail - clen) / 2;
            ascii_grid_fill_rect(grid, sx - 1, L.top_y + 1, clen + 2, 1, ' ', palette->accent, pill_bg, CELL_FLAG_NONE);
            if (settings->animations && tp < 0.999f) {
                ascii_grid_put_str_decoded(grid, sx, L.top_y + 1, clen, ui->toast_text,
                                           tp, 11u, palette->accent, pill_bg, CELL_FLAG_NONE);
            } else {
                ascii_grid_put_str_clipped(grid, sx, L.top_y + 1, clen, ui->toast_text,
                                           palette->accent, pill_bg, CELL_FLAG_NONE);
            }
        } else {
            char stat_buf[24];
            if (settings->sim_paused) {
                snprintf(stat_buf, sizeof(stat_buf), "PAUSED");
            } else {
                snprintf(stat_buf, sizeof(stat_buf), "%dF %s", current_fps, using_gpu ? "GPU" : "CPU");
            }
            const int slen = (int)strlen(stat_buf);
            const int total_len = slen + 2;
            if (total_len <= stat_avail) {
                const int sx = stat_x_min + (stat_avail - total_len) / 2;
                const int spin_idx = (int)(time_sec * 9.0) & 7;
                const int spin_cp = settings->sim_paused
                    ? (use_unicode ? 0x00B7 : '.')
                    : (use_unicode ? k_braille_spin[spin_idx] : k_ascii_spin[spin_idx]);
                const Color sfg = settings->sim_paused ? palette->accent : palette->text_muted;
                ascii_grid_fill_rect(grid, sx - 1, L.top_y + 1, total_len + 2, 1, ' ', sfg, pill_bg, CELL_FLAG_NONE);
                ascii_grid_set(grid, sx, L.top_y + 1, spin_cp, sfg, pill_bg, CELL_FLAG_NONE);
                ascii_grid_put_str_clipped(grid, sx + 2, L.top_y + 1, slen, stat_buf, sfg, pill_bg, CELL_FLAG_NONE);
            }
        }
    }

    /* Reset button with atlas-verified ╱ ─ ╲ spin animation */
    char reset_lbl[8];
    if (ui->reset_spin_timer > 0.0f && settings->animations) {
        const int fidx = ((int)((0.45f - ui->reset_spin_timer) * 20.0f)) & 7;
        const int cp = use_unicode ? k_reset_spin_uni[fidx] : k_reset_spin_asc[fidx];
        int bytes = 0;
        const char *utf = CodepointToUTF8(cp, &bytes);
        if (bytes > 0 && bytes < (int)sizeof(reset_lbl)) {
            memcpy(reset_lbl, utf, (size_t)bytes);
            reset_lbl[bytes] = '\0';
        } else {
            snprintf(reset_lbl, sizeof(reset_lbl), "R");
        }
    } else {
        snprintf(reset_lbl, sizeof(reset_lbl), "R");
    }
    draw_tile_btn(grid, ui, settings, palette, MHIT_TOP_RESET,
                  L.bar_x + L.bar_w - 12, L.top_y, 5, 3, reset_lbl, false, 1.0f, false);

    const bool pause_breathe = settings->sim_paused && (sin(time_sec * 5.0) > 0.0);
    const char *pause_lbl = settings->sim_paused ? (use_unicode ? "►" : ">") : "||";
    draw_tile_btn(grid, ui, settings, palette, MHIT_TOP_PAUSE,
                  L.bar_x + L.bar_w - 6, L.top_y, 5, 3, pause_lbl,
                  settings->sim_paused, 1.0f, pause_breathe);

    /* Subtle tank boundary rails separating chrome bars from the unobstructed play area */
    {
        const int base_bot = settings->sim_hud_toolbar ? (grid->rows - L.bot_margin - 3) : grid->rows;
        const int top_rail_y = L.top_y + 3;
        const int bot_rail_y = base_bot - 1;
        if (base_bot - top_rail_y >= 10) {
            const int rail_cp = use_unicode ? 0x2500 : '-';
            const Color rail_fg = util_scale_alpha(palette->border, 0.55f);
            if (top_rail_y >= 0 && top_rail_y < grid->rows) {
                ascii_grid_draw_hline(grid, 0, top_rail_y, grid->cols, rail_cp, rail_fg, BLANK, CELL_FLAG_NONE);
            }
            if (settings->sim_hud_toolbar && bot_rail_y > top_rail_y &&
                bot_rail_y < grid->rows && ui->sheet_progress < 0.05f) {
                ascii_grid_draw_hline(grid, 0, bot_rail_y, grid->cols, rail_cp, rail_fg, BLANK, CELL_FLAG_NONE);
            }
        }
    }

    /* 2. Bottom Floating 3-Row Pill Bar (slides smoothly down as sheet opens) */
    if (L.bot_y < grid->rows && settings->sim_hud_toolbar) {
        const int tool_w = (L.bar_w >= 40) ? 12 : 10;
        const int rx = L.bar_x + 1 + tool_w + 1;
        const int rw = (L.bar_x + L.bar_w - 1) - rx;

        const bool arrow_bob = (ui->hover_id == MHIT_DOCK_TOOL && settings->animations && sin(time_sec * 10.0) > 0.0);
        const char *up_sym = use_unicode ? (arrow_bob ? "▀" : "▲") : (arrow_bob ? "'" : "^");
        char tool_lbl[24];
        snprintf(tool_lbl, sizeof(tool_lbl), "%s %s", sim_tool_name(hud->active_tool), up_sym);
        draw_tile_btn(grid, ui, settings, palette, MHIT_DOCK_TOOL,
                      L.bar_x + 1, L.bot_y, tool_w, 3, tool_lbl, true, 1.0f, false);

        const float dm = ui->dock_morph;
        if (hud->active_tool == SIM_TOOL_LETTER) {
            const int arrow_w = (rw >= 28) ? 5 : 4;
            const int char_w = (rw >= 28) ? 5 : 4;
            const int scale_w = 6;
            int cx = rx;
            char ch_buf[4] = { hud->letter_char, '\0', '\0', '\0' };
            char sc_buf[8];
            snprintf(sc_buf, sizeof(sc_buf), "%dx", hud->letter_scale);

            draw_tile_btn(grid, ui, settings, palette, MHIT_DOCK_LPREV, cx, L.bot_y, arrow_w, 3,
                          use_unicode ? "◄" : "<", false, dm, false);
            cx += arrow_w;
            draw_tile_btn(grid, ui, settings, palette, MHIT_DOCK_LCHAR, cx, L.bot_y, char_w, 3,
                          ch_buf, true, dm, false);
            cx += char_w;
            draw_tile_btn(grid, ui, settings, palette, MHIT_DOCK_LNEXT, cx, L.bot_y, arrow_w, 3,
                          use_unicode ? "►" : ">", false, dm, false);
            cx += arrow_w + 1;
            draw_tile_btn(grid, ui, settings, palette, MHIT_DOCK_LSCALE, cx, L.bot_y, scale_w, 3,
                          sc_buf, false, dm, false);
            cx += scale_w + 1;
            const int rem = (L.bar_x + L.bar_w - 1) - cx;
            if (rem >= 4) {
                draw_tile_btn(grid, ui, settings, palette, MHIT_DOCK_LMODE, cx, L.bot_y, rem, 3,
                              letter_body_mode_short(hud->letter_mode), false, dm, false);
            }
        } else if (hud->active_tool == SIM_TOOL_FLOW) {
            const int clr_w = 9;
            const int kind_w = rw - clr_w - 1;
            const char *flbl = (hud->flow_kind == ASIM_FLOW_EMITTER)
                ? (use_unicode ? "▼ SPIGOT" : "v SPIGOT")
                : (use_unicode ? "◆ DRAIN"  : "* DRAIN");
            if (kind_w >= 6) {
                draw_tile_btn(grid, ui, settings, palette, MHIT_DOCK_FKIND, rx, L.bot_y, kind_w, 3,
                              flbl, true, dm, false);
            }
            draw_tile_btn(grid, ui, settings, palette, MHIT_DOCK_FCLR, rx + kind_w + 1, L.bot_y, clr_w, 3,
                          "CLEAR", false, dm, false);
        } else if (hud->active_tool == SIM_TOOL_GRAV) {
            const int g0_w = 6;
            const int tilt_w = platform_is_web() ? 8 : 0;
            const int gdir_w = rw - g0_w - (tilt_w > 0 ? (tilt_w + 2) : 1);
            const bool is_zero = (settings->sim_gravity == SIM_GRAV_ZERO);
            if (gdir_w >= 6) {
                char glbl[24];
                snprintf(glbl, sizeof(glbl), "%s %s %s",
                         use_unicode ? "◄" : "<",
                         k_grav_short[settings->sim_gravity_dir],
                         use_unicode ? "►" : ">");
                const bool g_right = (ui->pressed_id == MHIT_DOCK_GDIR_R || ui->hover_id == MHIT_DOCK_GDIR_R);
                draw_tile_btn(grid, ui, settings, palette, g_right ? MHIT_DOCK_GDIR_R : MHIT_DOCK_GDIR_L,
                              rx, L.bot_y, gdir_w, 3, glbl, !is_zero, dm, false);
            }
            int gx = rx + gdir_w + 1;
            if (tilt_w > 0) {
                const bool tilt_on = (!is_zero && settings->sim_gravity_dir == SIM_GRAV_DIR_TILT);
                draw_tile_btn(grid, ui, settings, palette, MHIT_DOCK_GTILT, gx, L.bot_y, tilt_w, 3,
                              "TILT", tilt_on, dm, false);
                gx += tilt_w + 1;
            }
            draw_tile_btn(grid, ui, settings, palette, MHIT_DOCK_G0, gx, L.bot_y, g0_w, 3,
                          "0G", is_zero, dm, false);
        } else {
            const int grav_w = 9;
            const int pre_w = rw - grav_w - 1;
            if (pre_w >= 8) {
                char plbl[28];
                snprintf(plbl, sizeof(plbl), "%s %s %s",
                         use_unicode ? "◄" : "<",
                         k_preset_short[settings->sim_preset],
                         use_unicode ? "►" : ">");
                const bool p_right = (ui->pressed_id == MHIT_DOCK_PRESET_R || ui->hover_id == MHIT_DOCK_PRESET_R);
                draw_tile_btn(grid, ui, settings, palette, p_right ? MHIT_DOCK_PRESET_R : MHIT_DOCK_PRESET_L,
                              rx, L.bot_y, pre_w, 3, plbl, false, dm, false);
            }
            char qlbl[16];
            const bool is_zero = (settings->sim_gravity == SIM_GRAV_ZERO);
            if (is_zero) {
                snprintf(qlbl, sizeof(qlbl), "0G");
            } else {
                snprintf(qlbl, sizeof(qlbl), "%s G", k_grav_short[settings->sim_gravity_dir]);
            }
            draw_tile_btn(grid, ui, settings, palette, MHIT_DOCK_GRAVQ,
                          rx + pre_w + 1, L.bot_y, grav_w, 3, qlbl,
                          is_zero || settings->sim_gravity_dir != SIM_GRAV_DIR_BOTTOM, dm, false);
        }

        /* Left-to-right scanline wipe during contextual dock tool morph */
        if (dm < 0.98f && settings->animations && rw > 2) {
            const int mx = rx + (int)(dm * (float)rw);
            const int cp_med = use_unicode ? 0x2593 : '=';
            const int cp_stp = use_unicode ? 0x2592 : ':';
            for (int r = L.bot_y; r < L.bot_y + 3 && r < grid->rows; r++) {
                if (mx >= rx && mx < rx + rw) {
                    ascii_grid_set(grid, mx, r, cp_med, palette->accent, panel_bg, CELL_FLAG_NONE);
                }
                if (mx - 1 >= rx && mx - 1 < rx + rw) {
                    ascii_grid_set(grid, mx - 1, r, cp_stp, palette->accent, panel_bg, CELL_FLAG_NONE);
                }
            }
        }
    }

    /* 3. Unified 4-Tab Slide-Up Bottom Sheet */
    if (ui->sheet_progress > 0.015f) {
        const int top_y = L.sheet_y;
        const int sheet_h = grid->rows - top_y;
        if (sheet_h > 1) {
            ascii_grid_fill_rect(grid, L.sheet_x, top_y, L.sheet_w, sheet_h,
                                 ' ', palette->text_primary, panel_bg, CELL_FLAG_NONE);
            draw_mobile_box(grid, L.sheet_x, top_y, L.sheet_w, sheet_h,
                            use_unicode, 2, palette->accent, panel_bg);

            /* Header row with sweeping double rail + decoded title + [X] close */
            if (top_y + 1 < grid->rows) {
                const int h_cp = use_unicode ? 0x2550 : '=';
                const int hdr_w = L.sheet_w - 10;
                for (int c = 0; c < hdr_w; c++) {
                    ascii_grid_set(grid, L.sheet_x + 2 + c, top_y + 1, h_cp, palette->accent, panel_bg, CELL_FLAG_NONE);
                }
                char title_buf[24];
                snprintf(title_buf, sizeof(title_buf), " %s ", k_tab_names[ui->active_tab]);
                const int title_x = L.sheet_x + 5;
                if (settings->animations && ui->header_decode < 0.999f) {
                    ascii_grid_put_str_decoded(grid, title_x, top_y + 1, hdr_w - 4,
                                               title_buf, ui->header_decode, 7u,
                                               palette->accent, panel_bg, CELL_FLAG_NONE);
                } else {
                    ascii_grid_put_str_clipped(grid, title_x, top_y + 1, hdr_w - 4,
                                               title_buf, palette->accent, panel_bg, CELL_FLAG_NONE);
                }

                const bool close_hot = (ui->pressed_id == MHIT_SHEET_CLOSE) ||
                                       (ui->hover_id == MHIT_SHEET_CLOSE);
                const Color cbg = close_hot ? palette->text_primary : palette->accent;
                const Color cfg = palette->accent_text;
                ascii_grid_fill_rect(grid, L.sheet_x + L.sheet_w - 7, top_y + 1, 5, 1, ' ', cfg, cbg, CELL_FLAG_NONE);
                ascii_grid_put_str(grid, L.sheet_x + L.sheet_w - 6, top_y + 1, "[X]", cfg, cbg, CELL_FLAG_NONE);
            }

            /* 4 Chunky 3-Row Tabs */
            const int inner_w = L.sheet_w - 4;
            const int tab_w = inner_w / MOBILE_TAB_COUNT;
            if (top_y + 4 < grid->rows) {
                for (int i = 0; i < MOBILE_TAB_COUNT; i++) {
                    const int tw = (i == MOBILE_TAB_COUNT - 1) ? (inner_w - tab_w * 3) : tab_w;
                    draw_tile_btn(grid, ui, settings, palette, MHIT_TAB_BASE + i,
                                  L.sheet_x + 2 + i * tab_w, top_y + 2, tw, 3,
                                  k_tab_names[i], ui->active_tab == (MobileSheetTab)i, 1.0f, false);
                }
            }

            /* Divider with smooth sliding active-tab rail (━━━) */
            if (top_y + 5 < grid->rows) {
                const int div_cp = use_unicode ? 0x2500 : '-';
                const int rail_cp = use_unicode ? 0x2501 : '=';
                for (int c = L.sheet_x + 1; c < L.sheet_x + L.sheet_w - 1; c++) {
                    ascii_grid_set(grid, c, top_y + 5, div_cp, palette->border, panel_bg, CELL_FLAG_NONE);
                }
                const int rail_x = L.sheet_x + 2 + (int)roundf(ui->tab_index_anim * (float)tab_w);
                for (int c = rail_x; c < rail_x + tab_w && c < L.sheet_x + L.sheet_w - 1; c++) {
                    ascii_grid_set(grid, c, top_y + 5, rail_cp, palette->accent, panel_bg, CELL_FLAG_NONE);
                }
            }

            /* Tab Content */
            if (L.content_h > 2) {
                const int pitch_y = (L.content_h >= 15) ? 4 : 3;
                const int col_gap = 1;
                const int tile_w = (L.sheet_w - 4 - col_gap) / 2;
                const int col1_x = L.sheet_x + 2;
                const int col2_x = col1_x + tile_w + col_gap;
                const int hint_y = grid->rows - 2;

                if (ui->active_tab == MOBILE_TAB_TOOLS) {
                    for (int i = 0; i < 8; i++) {
                        const int col = i % 2;
                        const int row = i / 2;
                        const float delay = (float)(row * 2 + col) * 0.022f;
                        const float p = settings->animations
                            ? util_ease_out_cubic(util_clamp01((ui->tab_open_time - delay) / 0.14f))
                            : 1.0f;
                        const int slide_off = (int)roundf((1.0f - p) * 2.0f);
                        const int bx = (col == 0) ? col1_x : col2_x;
                        const int ty = L.content_y + row * pitch_y + slide_off;
                        if (ty + 2 >= grid->rows - 1) continue;

                        const bool is_active = (i < 7 && (int)hud->active_tool == i);
                        char lbl[28];
                        if (is_active) {
                            snprintf(lbl, sizeof(lbl), "%s %s", use_unicode ? "◆" : "*", k_tool_tile_labels[i]);
                        } else {
                            snprintf(lbl, sizeof(lbl), "%s", k_tool_tile_labels[i]);
                        }
                        draw_tile_btn(grid, ui, settings, palette, MHIT_TOOL_TILE_BASE + i,
                                      bx, ty, tile_w, 3, lbl, is_active, p, false);
                    }
                    if (hint_y > L.content_y) {
                        ascii_grid_put_str_clipped(grid, L.sheet_x + 2, hint_y, L.sheet_w - 4,
                                                   use_unicode ? "TAP A TOOL TO SELECT · MULTI-TOUCH IN STIR"
                                                               : "TAP A TOOL TO SELECT - MULTI-TOUCH IN STIR",
                                                   palette->text_muted, panel_bg, CELL_FLAG_NONE);
                    }
                } else if (ui->active_tab == MOBILE_TAB_SCENE) {
                    for (int i = 0; i < 8; i++) {
                        const int col = i % 2;
                        const int row = i / 2;
                        const float delay = (float)(row * 2 + col) * 0.022f;
                        const float p = settings->animations
                            ? util_ease_out_cubic(util_clamp01((ui->tab_open_time - delay) / 0.14f))
                            : 1.0f;
                        const int slide_off = (int)roundf((1.0f - p) * 2.0f);
                        const int bx = (col == 0) ? col1_x : col2_x;
                        const int ty = L.content_y + row * pitch_y + slide_off;
                        if (ty + 2 >= grid->rows - 1) continue;

                        char lbl[28];
                        bool is_active = false;
                        if (i < SIM_PRESET_COUNT) {
                            snprintf(lbl, sizeof(lbl), "%d. %s", i + 1, k_preset_short[i]);
                            is_active = ((int)settings->sim_preset == i);
                        } else {
                            snprintf(lbl, sizeof(lbl), "[R] RESET SCENE");
                        }
                        draw_tile_btn(grid, ui, settings, palette, MHIT_SCENE_TILE_BASE + i,
                                      bx, ty, tile_w, 3, lbl, is_active, p, false);
                    }
                    if (hint_y > L.content_y) {
                        ascii_grid_put_str_clipped(grid, L.sheet_x + 2, hint_y, L.sheet_w - 4,
                                                   "TAP ANY PRESET TO LOAD IMMEDIATELY",
                                                   palette->text_muted, panel_bg, CELL_FLAG_NONE);
                    }
                } else {
                    draw_scrollable_cards(grid, ui, menu, settings, palette, &L);
                    if (hint_y > L.content_y) {
                        const char *hint = (ui->active_tab == MOBILE_TAB_SIM)
                            ? (use_unicode ? "FLICK TO SCROLL · TAP L/R OR SLIDE VALUE"
                                           : "FLICK TO SCROLL - TAP L/R OR SLIDE VALUE")
                            : "LIVE THEME PREVIEW VISIBLE ABOVE SHEET";
                        ascii_grid_put_str_clipped(grid, L.sheet_x + 2, hint_y, L.sheet_w - 4,
                                                   hint, palette->text_muted, panel_bg, CELL_FLAG_NONE);
                    }
                }
            }
        }
    }
}
