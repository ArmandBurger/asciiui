#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int clamp_int(int value, int min_val, int max_val)
{
    if (value < min_val) return min_val;
    if (value > max_val) return max_val;
    return value;
}

void settings_set_defaults(AppSettings *settings)
{
    if (!settings) return;
    settings->charset = CHARSET_UNICODE;
    settings->theme = THEME_MONOCHROME_RAISED;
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

    settings->sim_solver = SIM_SOLVER_GPU;
    settings->sim_preset = SIM_PRESET_FLOATING_LOGO;
    settings->sim_viz = SIM_VIZ_SURFACE_FOAM;
    settings->sim_palette = SIM_PALETTE_BRAILLE;
    settings->sim_quality = SIM_QUALITY_MED;
    settings->sim_gravity = SIM_GRAV_EARTH;
    settings->sim_gravity_dir = SIM_GRAV_DIR_BOTTOM;
    settings->sim_spigot_flow = 70;
    settings->sim_viscosity = 4;
    settings->sim_logo_obstacle = true;
    settings->sim_hud_toolbar = true;
    settings->sim_paused = false;
}

static void parse_line(AppSettings *settings, char *line)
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
    } else if (strcmp(key, "sim_solver") == 0) {
        settings->sim_solver = (SimSolverMode)clamp_int(val, 0, SIM_SOLVER_COUNT - 1);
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
    } else if (strcmp(key, "sim_gravity_dir") == 0) {
        settings->sim_gravity_dir = (SimGravityDir)clamp_int(val, 0, SIM_GRAV_DIR_COUNT - 1);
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

void settings_parse_text(AppSettings *settings, const char *text)
{
    if (!settings || !text) return;

    char line[128];
    const char *p = text;
    while (*p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = '\0';
        parse_line(settings, line);
        if (!nl) break;
        p = nl + 1;
    }
}

size_t settings_format_text(const AppSettings *settings, char *out, size_t out_cap)
{
    if (!settings || !out || out_cap == 0) return 0;

    const int n = snprintf(out, out_cap,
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
                           "sim_solver=%d\n"
                           "sim_preset=%d\n"
                           "sim_viz=%d\n"
                           "sim_palette=%d\n"
                           "sim_quality=%d\n"
                           "sim_gravity=%d\n"
                           "sim_gravity_dir=%d\n"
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
                           (int)settings->sim_solver,
                           (int)settings->sim_preset,
                           (int)settings->sim_viz,
                           (int)settings->sim_palette,
                           (int)settings->sim_quality,
                           (int)settings->sim_gravity,
                           (int)settings->sim_gravity_dir,
                           settings->sim_spigot_flow,
                           settings->sim_viscosity,
                           settings->sim_logo_obstacle ? 1 : 0,
                           settings->sim_hud_toolbar ? 1 : 0);
    if (n <= 0) return 0;
    return ((size_t)n >= out_cap) ? (out_cap - 1) : (size_t)n;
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

const char *sim_solver_name(SimSolverMode solver)
{
    switch (solver) {
        case SIM_SOLVER_GPU: return "GPU FBO";
        case SIM_SOLVER_CPU: return "CPU FLIP/PIC";
        default:             return "GPU FBO";
    }
}

const char *sim_preset_name(SimPreset preset)
{
    switch (preset) {
        case SIM_PRESET_FLOATING_LOGO:  return "FLOATING LOGO";
        case SIM_PRESET_LOGO_COLLAPSE:  return "LOGO COLLAPSE";
        case SIM_PRESET_GLYPH_PACHINKO: return "GLYPH PACHINKO";
        case SIM_PRESET_DAM_BREAK:      return "DAM BREAK";
        case SIM_PRESET_LOGO_WATERFALL: return "LOGO WATERFALL";
        case SIM_PRESET_TWIN_JETS:      return "TWIN JETS";
        case SIM_PRESET_SLOSHING_TANK:  return "SLOSHING TANK";
        default:                        return "FLOATING LOGO";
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

const char *sim_gravity_dir_name(SimGravityDir dir)
{
    switch (dir) {
        case SIM_GRAV_DIR_BOTTOM: return "BOTTOM";
        case SIM_GRAV_DIR_TOP:    return "TOP";
        case SIM_GRAV_DIR_LEFT:   return "LEFT";
        case SIM_GRAV_DIR_RIGHT:  return "RIGHT";
        case SIM_GRAV_DIR_POINT:  return "POINT";
        case SIM_GRAV_DIR_TILT:   return "DEVICE TILT";
        default:                  return "BOTTOM";
    }
}

const char *sim_tool_name(SimTool tool)
{
    switch (tool) {
        case SIM_TOOL_STIR:   return "STIR";
        case SIM_TOOL_LETTER: return "LETTER";
        case SIM_TOOL_FLOW:   return "FLOW";
        case SIM_TOOL_GRAV:   return "GRAV";
        case SIM_TOOL_WALL:   return "WALL";
        case SIM_TOOL_POUR:   return "POUR";
        case SIM_TOOL_ERASE:  return "ERASE";
        default:              return "STIR";
    }
}

void sim_quality_dims(SimQuality quality, int *out_nx, int *out_ny, int *out_max_particles)
{
    int nx = 192;
    int ny = 96;
    int max_p = 22000;
    if (quality == SIM_QUALITY_LOW) {
        nx = 128;
        ny = 64;
        max_p = 10000;
    } else if (quality == SIM_QUALITY_HIGH) {
        nx = 256;
        ny = 128;
        max_p = 38000;
    } else if (quality == SIM_QUALITY_ULTRA) {
        nx = 384;
        ny = 192;
        max_p = 80000;
    } else if (quality == SIM_QUALITY_EXTREME) {
        nx = 512;
        ny = 256;
        max_p = 130000;
    }
    if (out_nx) *out_nx = nx;
    if (out_ny) *out_ny = ny;
    if (out_max_particles) *out_max_particles = max_p;
}
