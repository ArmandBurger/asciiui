#include "theme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef PLATFORM_WEB
#include <emscripten/emscripten.h>
#endif

static int clamp_int(int value, int min_val, int max_val)
{
    if (value < min_val) return min_val;
    if (value > max_val) return max_val;
    return value;
}

static const ThemePalette k_palettes[THEME_COUNT] = {
    /* THEME_KERNEL_BLUEPRINT */
    {
        .name = "KERNEL BLUEPRINT",
        .panel_bg = { 20, 20, 22, 255 },
        .scrim_bg = { 16, 17, 20, 255 },
        .text_primary = { 236, 236, 232, 255 },
        .text_muted = { 130, 138, 148, 255 },
        .border = { 196, 202, 210, 255 },
        .accent = { 138, 196, 255, 255 },
        .accent_text = { 18, 20, 24, 255 },
        .hero_fg = { 255, 255, 255, 255 },
        .hero_highlight = { 138, 196, 255, 255 },
        .shadow = { 0, 0, 0, 255 },
        .stipple = { 138, 196, 255, 210 },
        .water_deep = { 34, 98, 178, 255 },
        .water_mid = { 82, 162, 245, 255 },
        .water_crest = { 154, 212, 255, 255 },
        .water_foam = { 246, 250, 255, 255 },
        .wall_fg = { 216, 218, 214, 255 }
    },
    /* THEME_MONOCHROME_RAISED */
    {
        .name = "MONOCHROME RAISED",
        .panel_bg = { 18, 18, 18, 255 },
        .scrim_bg = { 14, 14, 14, 255 },
        .text_primary = { 250, 250, 248, 255 },
        .text_muted = { 140, 140, 136, 255 },
        .border = { 224, 224, 220, 255 },
        .accent = { 242, 242, 238, 255 },
        .accent_text = { 16, 16, 16, 255 },
        .hero_fg = { 255, 255, 255, 255 },
        .hero_highlight = { 210, 210, 210, 255 },
        .shadow = { 0, 0, 0, 255 },
        .stipple = { 216, 216, 212, 200 },
        .water_deep = { 112, 112, 112, 255 },
        .water_mid = { 174, 174, 172, 255 },
        .water_crest = { 224, 224, 220, 255 },
        .water_foam = { 255, 255, 255, 255 },
        .wall_fg = { 235, 235, 230, 255 }
    },
    /* THEME_WARM_PAPER */
    {
        .name = "WARM PAPER",
        .panel_bg = { 216, 216, 212, 255 },
        .scrim_bg = { 212, 212, 208, 255 },
        .text_primary = { 20, 20, 22, 255 },
        .text_muted = { 96, 98, 102, 255 },
        .border = { 28, 28, 30, 255 },
        .accent = { 20, 20, 22, 255 },
        .accent_text = { 238, 238, 234, 255 },
        .hero_fg = { 255, 255, 255, 255 },
        .hero_highlight = { 138, 196, 255, 255 },
        .shadow = { 12, 12, 14, 255 },
        .stipple = { 34, 34, 38, 200 },
        .water_deep = { 28, 88, 164, 255 },
        .water_mid = { 66, 138, 220, 255 },
        .water_crest = { 128, 188, 248, 255 },
        .water_foam = { 248, 252, 255, 255 },
        .wall_fg = { 42, 42, 46, 255 }
    },
    /* THEME_PHOSPHOR_GREEN */
    {
        .name = "PHOSPHOR GREEN",
        .panel_bg = { 10, 18, 12, 255 },
        .scrim_bg = { 8, 14, 10, 255 },
        .text_primary = { 112, 245, 152, 255 },
        .text_muted = { 56, 134, 82, 255 },
        .border = { 84, 210, 124, 255 },
        .accent = { 92, 242, 142, 255 },
        .accent_text = { 8, 16, 10, 255 },
        .hero_fg = { 142, 255, 174, 255 },
        .hero_highlight = { 230, 255, 236, 255 },
        .shadow = { 0, 0, 0, 255 },
        .stipple = { 82, 214, 124, 190 },
        .water_deep = { 28, 118, 62, 255 },
        .water_mid = { 64, 194, 112, 255 },
        .water_crest = { 126, 248, 168, 255 },
        .water_foam = { 224, 255, 234, 255 },
        .wall_fg = { 188, 244, 204, 255 }
    },
    /* THEME_AMBER_CRT */
    {
        .name = "AMBER CRT",
        .panel_bg = { 20, 16, 10, 255 },
        .scrim_bg = { 16, 12, 8, 255 },
        .text_primary = { 255, 190, 92, 255 },
        .text_muted = { 150, 108, 48, 255 },
        .border = { 228, 160, 68, 255 },
        .accent = { 255, 179, 71, 255 },
        .accent_text = { 20, 14, 8, 255 },
        .hero_fg = { 255, 214, 132, 255 },
        .hero_highlight = { 255, 244, 214, 255 },
        .shadow = { 0, 0, 0, 255 },
        .stipple = { 232, 164, 68, 190 },
        .water_deep = { 148, 86, 22, 255 },
        .water_mid = { 218, 142, 48, 255 },
        .water_crest = { 255, 194, 96, 255 },
        .water_foam = { 255, 242, 208, 255 },
        .wall_fg = { 244, 214, 164, 255 }
    }
};

static const GlyphSet k_glyphs[CHARSET_COUNT] = {
    /* CHARSET_ASCII: Pure 7-bit printable ASCII */
    {
        .tl = '+',
        .tr = '+',
        .bl = '+',
        .br = '+',
        .h = '-',
        .v = '|',
        .t_left = '+',
        .t_right = '+',
        .d_tl = '+',
        .d_tr = '+',
        .d_bl = '+',
        .d_br = '+',
        .d_h = '=',
        .d_v = '|',
        .branch = '+',
        .last_branch = '+',
        .arrow_r = '>',
        .arrow_l = '<',
        .bullet = '*',
        .gutter = '*',
        .shade_light = '.',
        .shade_med = ':',
        .shade_heavy = '#',
        .block_full = '@',
        .slider_fill = '=',
        .slider_knob = '>',
        .slider_empty = '-'
    },
    /* CHARSET_UNICODE: Box-drawing, block shading, geometric arrows */
    {
        .tl = 0x250C,          /* ┌ */
        .tr = 0x2510,          /* ┐ */
        .bl = 0x2514,          /* └ */
        .br = 0x2518,          /* ┘ */
        .h = 0x2500,           /* ─ */
        .v = 0x2502,           /* │ */
        .t_left = 0x251C,      /* ├ */
        .t_right = 0x2524,     /* ┤ */
        .d_tl = 0x2554,        /* ╔ */
        .d_tr = 0x2557,        /* ╗ */
        .d_bl = 0x255A,        /* ╚ */
        .d_br = 0x255D,        /* ╝ */
        .d_h = 0x2550,         /* ═ */
        .d_v = 0x2551,         /* ║ */
        .branch = 0x251C,      /* ├ */
        .last_branch = 0x2514, /* └ */
        .arrow_r = 0x25BA,     /* ► */
        .arrow_l = 0x25C4,     /* ◄ */
        .bullet = 0x25C6,      /* ◆ */
        .gutter = '*',
        .shade_light = 0x2591, /* ░ */
        .shade_med = 0x2592,   /* ▒ */
        .shade_heavy = 0x2593, /* ▓ */
        .block_full = 0x2588,  /* █ */
        .slider_fill = 0x2588, /* █ */
        .slider_knob = 0x2593, /* ▓ */
        .slider_empty = 0x2591 /* ░ */
    }
};

void settings_set_defaults(AppSettings *settings)
{
    if (!settings) return;
    settings->charset = CHARSET_ASCII;
    settings->theme = THEME_KERNEL_BLUEPRINT;
    settings->cell_scale = 22;
    settings->shadow_depth = SHADOW_RAISED;
#ifdef PLATFORM_WEB
    settings->backdrop_mode = BACKDROP_SOLID;
#else
    settings->backdrop_mode = BACKDROP_TRANSPARENT;
#endif
    settings->panel_opacity = 88;
    settings->always_on_top = false;
    settings->decorated = false;
    settings->animations = true;

    settings->sim_preset = SIM_PRESET_LOGO_WATERFALL;
    settings->sim_viz = SIM_VIZ_SURFACE_FOAM;
    settings->sim_palette = SIM_PALETTE_BRAILLE;
    settings->sim_quality = SIM_QUALITY_MED;
    settings->sim_gravity = SIM_GRAV_EARTH;
    settings->sim_spigot_flow = 70;
    settings->sim_viscosity = 4;
    settings->sim_logo_obstacle = true;
    settings->sim_hud_toolbar = true;
    settings->sim_paused = false;
}

static void settings_parse_line(AppSettings *settings, char *line)
{
    if (line[0] == '#' || line[0] == '\n' || line[0] == '\r' || line[0] == '\0') return;

    char *eq = strchr(line, '=');
    if (!eq) return;
    *eq = '\0';

    const char *key = line;
    const int val = (int)strtol(eq + 1, NULL, 10);

    if (strcmp(key, "charset") == 0) {
        settings->charset = (CharsetMode)clamp_int(val, 0, CHARSET_COUNT - 1);
    } else if (strcmp(key, "theme") == 0) {
        settings->theme = (ThemeId)clamp_int(val, 0, THEME_COUNT - 1);
    } else if (strcmp(key, "cell_scale") == 0) {
        settings->cell_scale = clamp_int(val, 12, 30);
    } else if (strcmp(key, "shadow_depth") == 0) {
        settings->shadow_depth = (ShadowDepth)clamp_int(val, 0, SHADOW_COUNT - 1);
    } else if (strcmp(key, "backdrop_mode") == 0) {
        settings->backdrop_mode = (BackdropMode)clamp_int(val, 0, BACKDROP_COUNT - 1);
    } else if (strcmp(key, "panel_opacity") == 0) {
        settings->panel_opacity = clamp_int(val, 30, 100);
    } else if (strcmp(key, "always_on_top") == 0) {
        settings->always_on_top = (val != 0);
    } else if (strcmp(key, "decorated") == 0) {
        settings->decorated = (val != 0);
    } else if (strcmp(key, "animations") == 0) {
        settings->animations = (val != 0);
    } else if (strcmp(key, "sim_preset") == 0) {
        settings->sim_preset = (SimPreset)clamp_int(val, 0, SIM_PRESET_COUNT - 1);
    } else if (strcmp(key, "sim_viz") == 0) {
        settings->sim_viz = (SimVizMode)clamp_int(val, 0, SIM_VIZ_COUNT - 1);
    } else if (strcmp(key, "sim_palette") == 0) {
        settings->sim_palette = (SimWaterPalette)clamp_int(val, 0, SIM_PALETTE_COUNT - 1);
    } else if (strcmp(key, "sim_quality") == 0) {
        settings->sim_quality = (SimQuality)clamp_int(val, 0, SIM_QUALITY_COUNT - 1);
    } else if (strcmp(key, "sim_gravity") == 0) {
        settings->sim_gravity = (SimGravityMode)clamp_int(val, 0, SIM_GRAV_COUNT - 1);
    } else if (strcmp(key, "sim_spigot_flow") == 0) {
        settings->sim_spigot_flow = clamp_int(val, 0, 100);
    } else if (strcmp(key, "sim_viscosity") == 0) {
        settings->sim_viscosity = clamp_int(val, 0, 100);
    } else if (strcmp(key, "sim_logo_obstacle") == 0) {
        settings->sim_logo_obstacle = (val != 0);
    } else if (strcmp(key, "sim_hud_toolbar") == 0) {
        settings->sim_hud_toolbar = (val != 0);
    }
}

bool settings_load(AppSettings *settings, const char *path)
{
    if (!settings) return false;

#ifdef PLATFORM_WEB
    (void)path;
    char buf[1024];
    const int found = EM_ASM_INT({
        try {
            var s = window.localStorage.getItem('asciiui_cfg');
            if (!s) return 0;
            Module['stringToUTF8'](s, $0, $1);
            return 1;
        } catch (e) {
            return 0;
        }
    }, buf, (int)sizeof(buf));
    if (!found) return false;

    char *p = buf;
    while (*p != '\0') {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        settings_parse_line(settings, p);
        if (!nl) break;
        p = nl + 1;
    }
    return true;
#else
    if (!path) return false;
    FILE *fp = fopen(path, "r");
    if (!fp) return false;

    char line[128];
    while (fgets(line, (int)sizeof(line), fp) != NULL) {
        settings_parse_line(settings, line);
    }

    fclose(fp);
    return true;
#endif
}

bool settings_save(const AppSettings *settings, const char *path)
{
    if (!settings) return false;

    char buf[1024];
    snprintf(buf, sizeof(buf),
             "# asciiui configuration\n"
             "charset=%d\n"
             "theme=%d\n"
             "cell_scale=%d\n"
             "shadow_depth=%d\n"
             "backdrop_mode=%d\n"
             "panel_opacity=%d\n"
             "always_on_top=%d\n"
             "decorated=%d\n"
             "animations=%d\n"
             "sim_preset=%d\n"
             "sim_viz=%d\n"
             "sim_palette=%d\n"
             "sim_quality=%d\n"
             "sim_gravity=%d\n"
             "sim_spigot_flow=%d\n"
             "sim_viscosity=%d\n"
             "sim_logo_obstacle=%d\n"
             "sim_hud_toolbar=%d\n",
             (int)settings->charset,
             (int)settings->theme,
             settings->cell_scale,
             (int)settings->shadow_depth,
             (int)settings->backdrop_mode,
             settings->panel_opacity,
             settings->always_on_top ? 1 : 0,
             settings->decorated ? 1 : 0,
             settings->animations ? 1 : 0,
             (int)settings->sim_preset,
             (int)settings->sim_viz,
             (int)settings->sim_palette,
             (int)settings->sim_quality,
             (int)settings->sim_gravity,
             settings->sim_spigot_flow,
             settings->sim_viscosity,
             settings->sim_logo_obstacle ? 1 : 0,
             settings->sim_hud_toolbar ? 1 : 0);

#ifdef PLATFORM_WEB
    (void)path;
    EM_ASM({
        try {
            window.localStorage.setItem('asciiui_cfg', Module['UTF8ToString']($0));
        } catch (e) {}
    }, buf);
    return true;
#else
    if (!path) return false;
    FILE *fp = fopen(path, "w");
    if (!fp) return false;
    fputs(buf, fp);
    fclose(fp);
    return true;
#endif
}

const ThemePalette *theme_get_palette(ThemeId id)
{
    const int idx = clamp_int((int)id, 0, THEME_COUNT - 1);
    return &k_palettes[idx];
}

const GlyphSet *theme_get_glyphs(CharsetMode mode)
{
    const int idx = clamp_int((int)mode, 0, CHARSET_COUNT - 1);
    return &k_glyphs[idx];
}

const char *charset_mode_name(CharsetMode mode)
{
    switch (mode) {
        case CHARSET_ASCII:   return "ASCII (7-BIT)";
        case CHARSET_UNICODE: return "UNICODE BOX";
        default:              return "ASCII (7-BIT)";
    }
}

const char *shadow_depth_name(ShadowDepth depth)
{
    switch (depth) {
        case SHADOW_OFF:    return "OFF";
        case SHADOW_SUBTLE: return "SUBTLE";
        case SHADOW_RAISED: return "RAISED";
        case SHADOW_DEEP:   return "DEEP";
        default:            return "RAISED";
    }
}

const char *backdrop_mode_name(BackdropMode mode)
{
    switch (mode) {
        case BACKDROP_TRANSPARENT:  return "TRANSPARENT";
        case BACKDROP_DIMMED_SCRIM: return "DIMMED SCRIM";
        case BACKDROP_SOLID:        return "SOLID";
        default:                    return "TRANSPARENT";
    }
}

int shadow_depth_pixels(ShadowDepth depth)
{
    switch (depth) {
        case SHADOW_OFF:    return 0;
        case SHADOW_SUBTLE: return 1;
        case SHADOW_RAISED: return 3;
        case SHADOW_DEEP:   return 5;
        default:            return 3;
    }
}

const char *sim_preset_name(SimPreset preset)
{
    switch (preset) {
        case SIM_PRESET_DAM_BREAK:      return "DAM BREAK";
        case SIM_PRESET_LOGO_WATERFALL: return "LOGO WATERFALL";
        case SIM_PRESET_TWIN_JETS:      return "TWIN JETS";
        case SIM_PRESET_SLOSHING_TANK:  return "SLOSHING TANK";
        default:                        return "LOGO WATERFALL";
    }
}

const char *sim_viz_name(SimVizMode viz)
{
    switch (viz) {
        case SIM_VIZ_SURFACE_FOAM:    return "SURFACE / FOAM";
        case SIM_VIZ_VELOCITY_FLOW:   return "VELOCITY FLOW";
        case SIM_VIZ_VORTICITY_PRESS: return "VORTICITY / PRESS";
        default:                      return "SURFACE / FOAM";
    }
}

const char *sim_palette_name(SimWaterPalette pal)
{
    switch (pal) {
        case SIM_PALETTE_TONAL_ASCII: return "TONAL ASCII (14)";
        case SIM_PALETTE_HALFTONE:    return "HALFTONE";
        case SIM_PALETTE_CONTOUR:     return "WAVE CONTOUR";
        case SIM_PALETTE_BRAILLE:     return "BRAILLE 2x4";
        default:                      return "TONAL ASCII (14)";
    }
}

const char *sim_quality_name(SimQuality quality)
{
    switch (quality) {
        case SIM_QUALITY_LOW:     return "LOW (128x64)";
        case SIM_QUALITY_MED:     return "MED (192x96)";
        case SIM_QUALITY_HIGH:    return "HIGH (256x128)";
        case SIM_QUALITY_ULTRA:   return "ULTRA (384x192)";
        case SIM_QUALITY_EXTREME: return "EXTREME (512x256)";
        default:                  return "MED (192x96)";
    }
}

const char *sim_gravity_name(SimGravityMode grav)
{
    switch (grav) {
        case SIM_GRAV_EARTH: return "EARTH 1.0G";
        case SIM_GRAV_ZERO:  return "ZERO-G";
        case SIM_GRAV_LOW:   return "LOW 0.4G";
        case SIM_GRAV_HIGH:  return "HIGH 1.8G";
        default:             return "EARTH 1.0G";
    }
}

const char *sim_tool_name(SimTool tool)
{
    switch (tool) {
        case SIM_TOOL_STIR:  return "STIR";
        case SIM_TOOL_WALL:  return "WALL";
        case SIM_TOOL_POUR:  return "POUR";
        case SIM_TOOL_ERASE: return "ERASE";
        default:             return "STIR";
    }
}

void sim_quality_dims(SimQuality quality, int *out_nx, int *out_ny, int *out_max_particles)
{
    int nx = 192;
    int ny = 96;
    int max_p = 28000;
    if (quality == SIM_QUALITY_LOW) {
        nx = 128;
        ny = 64;
        max_p = 14000;
    } else if (quality == SIM_QUALITY_HIGH) {
        nx = 256;
        ny = 128;
        max_p = 48000;
    } else if (quality == SIM_QUALITY_ULTRA) {
        nx = 384;
        ny = 192;
        max_p = 100000;
    } else if (quality == SIM_QUALITY_EXTREME) {
        nx = 512;
        ny = 256;
        max_p = 180000;
    }
    if (out_nx) *out_nx = nx;
    if (out_ny) *out_ny = ny;
    if (out_max_particles) *out_max_particles = max_p;
}
