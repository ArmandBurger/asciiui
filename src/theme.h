#ifndef ASCIIUI_THEME_H
#define ASCIIUI_THEME_H

#include "config.h"
#include "raylib.h"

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

const ThemePalette *theme_get_palette(ThemeId id);
const GlyphSet *theme_get_glyphs(CharsetMode mode);

#endif /* ASCIIUI_THEME_H */
