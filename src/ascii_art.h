#ifndef ASCIIUI_ART_H
#define ASCIIUI_ART_H

#include "ascii_grid.h"
#include "theme.h"
#include "util.h"

#include <stdbool.h>
#include <stdint.h>

/* Draws the subtle editorial dot-matrix pattern for Dimmed Scrim / Solid backdrops */
void ascii_art_draw_backdrop_dots(AsciiGrid *grid, const AppSettings *settings,
                                  const ThemePalette *palette, float opacity_factor);

/* Draws the centered floating ASCIIUI wordmark, emblem, and clickable [TAB / ESC] MENU tag */
CellRect ascii_art_draw_hero(AsciiGrid *grid, const AppSettings *settings,
                             const ThemePalette *palette, const GlyphSet *glyphs,
                             double time_sec, bool prompt_hovered, float dim_factor);

/* Draws the centered GPU/WebGL2 renderer failure notice and returns the [ RETRY ] button rect */
CellRect ascii_art_draw_render_error(AsciiGrid *grid, const AppSettings *settings,
                                     const ThemePalette *palette, const GlyphSet *glyphs,
                                     bool retry_hovered);

#endif /* ASCIIUI_ART_H */
