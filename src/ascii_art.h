#ifndef ASCIIUI_ART_H
#define ASCIIUI_ART_H

#include "ascii_grid.h"
#include "theme.h"

#include <stdbool.h>

typedef struct {
    int x;
    int y;
    int w;
    int h;
} CellRect;

float ascii_ease_out_cubic(float t);

/* Draws the subtle editorial dot-matrix pattern for Dimmed Scrim / Solid backdrops */
void ascii_art_draw_backdrop_dots(AsciiGrid *grid, const AppSettings *settings,
                                  const ThemePalette *palette, float opacity_factor);

/* Draws the centered floating ASCIIUI wordmark, emblem, and clickable [TAB / ESC] MENU tag */
CellRect ascii_art_draw_hero(AsciiGrid *grid, const AppSettings *settings,
                             const ThemePalette *palette, const GlyphSet *glyphs,
                             double time_sec, bool prompt_hovered, float dim_factor);

/* Fills a cols x rows solid mask (1 = solid letter cell) matching the ASCIIUI hero wordmark */
void ascii_art_fill_logo_mask(uint8_t *mask, int cols, int rows, CharsetMode charset);

#endif /* ASCIIUI_ART_H */
