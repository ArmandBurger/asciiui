#ifndef ASCIIUI_THEME_H
#define ASCIIUI_THEME_H

#include "raylib.h"
#include <stdbool.h>

typedef enum {
    CHARSET_ASCII = 0,
    CHARSET_UNICODE = 1,
    CHARSET_COUNT
} CharsetMode;

typedef enum {
    THEME_KERNEL_BLUEPRINT = 0,
    THEME_MONOCHROME_RAISED = 1,
    THEME_WARM_PAPER = 2,
    THEME_PHOSPHOR_GREEN = 3,
    THEME_AMBER_CRT = 4,
    THEME_COUNT
} ThemeId;

typedef enum {
    SHADOW_OFF = 0,
    SHADOW_SUBTLE = 1,
    SHADOW_RAISED = 2,
    SHADOW_DEEP = 3,
    SHADOW_COUNT
} ShadowDepth;

typedef enum {
    BACKDROP_TRANSPARENT = 0,
    BACKDROP_DIMMED_SCRIM = 1,
    BACKDROP_SOLID = 2,
    BACKDROP_COUNT
} BackdropMode;

typedef enum {
    SIM_PRESET_DAM_BREAK = 0,
    SIM_PRESET_LOGO_WATERFALL = 1,
    SIM_PRESET_TWIN_JETS = 2,
    SIM_PRESET_SLOSHING_TANK = 3,
    SIM_PRESET_COUNT
} SimPreset;

typedef enum {
    SIM_VIZ_SURFACE_FOAM = 0,
    SIM_VIZ_VELOCITY_FLOW = 1,
    SIM_VIZ_VORTICITY_PRESS = 2,
    SIM_VIZ_COUNT
} SimVizMode;

typedef enum {
    SIM_PALETTE_TONAL_ASCII = 0,
    SIM_PALETTE_HALFTONE = 1,
    SIM_PALETTE_CONTOUR = 2,
    SIM_PALETTE_BRAILLE = 3,
    SIM_PALETTE_COUNT
} SimWaterPalette;

typedef enum {
    SIM_QUALITY_LOW = 0,     /* 128 x 64 */
    SIM_QUALITY_MED = 1,     /* 192 x 96 */
    SIM_QUALITY_HIGH = 2,    /* 256 x 128 */
    SIM_QUALITY_ULTRA = 3,   /* 384 x 192 */
    SIM_QUALITY_EXTREME = 4, /* 512 x 256 */
    SIM_QUALITY_COUNT
} SimQuality;

typedef enum {
    SIM_GRAV_EARTH = 0,
    SIM_GRAV_ZERO = 1,
    SIM_GRAV_LOW = 2,
    SIM_GRAV_HIGH = 3,
    SIM_GRAV_COUNT
} SimGravityMode;

typedef enum {
    SIM_TOOL_STIR = 0,
    SIM_TOOL_WALL = 1,
    SIM_TOOL_POUR = 2,
    SIM_TOOL_ERASE = 3,
    SIM_TOOL_COUNT
} SimTool;

typedef struct {
    const char *name;
    Color panel_bg;
    Color scrim_bg;
    Color text_primary;
    Color text_muted;
    Color border;
    Color accent;
    Color accent_text;
    Color hero_fg;
    Color hero_highlight;
    Color shadow;
    Color stipple;
    Color water_deep;
    Color water_mid;
    Color water_crest;
    Color water_foam;
    Color wall_fg;
} ThemePalette;

typedef struct {
    int tl;
    int tr;
    int bl;
    int br;
    int h;
    int v;
    int t_left;
    int t_right;
    int d_tl;
    int d_tr;
    int d_bl;
    int d_br;
    int d_h;
    int d_v;
    int branch;
    int last_branch;
    int arrow_r;
    int arrow_l;
    int bullet;
    int gutter;
    int shade_light;
    int shade_med;
    int shade_heavy;
    int block_full;
    int slider_fill;
    int slider_knob;
    int slider_empty;
} GlyphSet;

typedef struct {
    CharsetMode charset;
    ThemeId theme;
    int cell_scale;       /* Cell height in pixels: 12..30 */
    ShadowDepth shadow_depth;
    BackdropMode backdrop_mode;
    int panel_opacity;    /* Percentage: 30..100 */
    bool always_on_top;
    bool decorated;
    bool animations;

    /* Fluid simulation settings */
    SimPreset sim_preset;
    SimVizMode sim_viz;
    SimWaterPalette sim_palette;
    SimQuality sim_quality;
    SimGravityMode sim_gravity;
    int sim_spigot_flow;  /* Percentage: 0..100 */
    int sim_viscosity;    /* Percentage: 0..100 */
    bool sim_logo_obstacle;
    bool sim_hud_toolbar;
    bool sim_paused;
} AppSettings;

void settings_set_defaults(AppSettings *settings);
bool settings_load(AppSettings *settings, const char *path);
bool settings_save(const AppSettings *settings, const char *path);

const ThemePalette *theme_get_palette(ThemeId id);
const GlyphSet *theme_get_glyphs(CharsetMode mode);

const char *charset_mode_name(CharsetMode mode);
const char *shadow_depth_name(ShadowDepth depth);
const char *backdrop_mode_name(BackdropMode mode);
int shadow_depth_pixels(ShadowDepth depth);

const char *sim_preset_name(SimPreset preset);
const char *sim_viz_name(SimVizMode viz);
const char *sim_palette_name(SimWaterPalette pal);
const char *sim_quality_name(SimQuality quality);
const char *sim_gravity_name(SimGravityMode grav);
const char *sim_tool_name(SimTool tool);
void sim_quality_dims(SimQuality quality, int *out_nx, int *out_ny, int *out_max_particles);

#endif /* ASCIIUI_THEME_H */
