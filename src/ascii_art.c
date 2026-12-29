#include "ascii_art.h"

#include <math.h>
#include <stddef.h>

static Color blend_color(Color a, Color b, float t)
{
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    Color out;
    out.r = (unsigned char)((float)a.r + ((float)b.r - (float)a.r) * t);
    out.g = (unsigned char)((float)a.g + ((float)b.g - (float)a.g) * t);
    out.b = (unsigned char)((float)a.b + ((float)b.b - (float)a.b) * t);
    out.a = (unsigned char)((float)a.a + ((float)b.a - (float)a.a) * t);
    return out;
}

static Color scale_alpha(Color c, float factor)
{
    if (factor < 0.0f) factor = 0.0f;
    if (factor > 1.0f) factor = 1.0f;
    c.a = (unsigned char)((float)c.a * factor);
    return c;
}

float ascii_ease_out_cubic(float t)
{
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    const float inv = 1.0f - t;
    return 1.0f - inv * inv * inv;
}

static const char *const k_wordmark_ascii[6] = {
    "  ___    _____   _____  _____  _____  _   _  _____ ",
    " / _ \\  /  ___| /  __ \\|_   _||_   _|| | | ||_   _|",
    "/ /_\\ \\ \\ `--.  | /  \\/  | |    | |  | | | |  | |  ",
    "|  _  |  `--. \\ | |      | |    | |  | | | |  | |  ",
    "| | | | /\\__/ / | \\__/\\ _| |_  _| |_ | |_| | _| |_ ",
    "\\_| |_/ \\____/   \\____/ \\___/  \\___/  \\___/  \\___/ "
};

static const char *const k_wordmark_unicode[6] = {
    " █████╗ ███████╗ ██████╗██╗██╗██╗   ██╗██╗",
    "██╔══██╗██╔════╝██╔════╝██║██║██║   ██║██║",
    "███████║███████╗██║     ██║██║██║   ██║██║",
    "██╔══██║╚════██║██║     ██║██║██║   ██║██║",
    "██║  ██║███████║╚██████╗██║██║╚██████╔╝██║",
    "╚═╝  ╚═╝╚══════╝ ╚═════╝╚═╝╚═╝ ╚═════╝ ╚═╝"
};

static const char *const k_emblem_ascii[3] = {
    "====\\   /====",
    "===  <*>  ===",
    "====/   \\===="
};

static const char *const k_emblem_unicode[3] = {
    "════╗   ╔════",
    "═══   ◆   ═══",
    "════╝   ╚════"
};

void ascii_art_draw_backdrop_dots(AsciiGrid *grid, const AppSettings *settings,
                                  const ThemePalette *palette, float opacity_factor)
{
    if (!grid || !settings || !palette || opacity_factor <= 0.01f) return;

    const Color dot_fg = scale_alpha(palette->stipple, 0.24f * opacity_factor);
    const int dot_cp = (settings->charset == CHARSET_UNICODE) ? 0x00B7 : '.'; /* · or . */

    for (int r = 0; r < grid->rows; r += 2) {
        const int col_offset = ((r / 2) % 2) * 2;
        for (int c = col_offset; c < grid->cols; c += 4) {
            ascii_grid_set(grid, c, r, dot_cp, dot_fg, grid->cells[r * grid->cols + c].bg, CELL_FLAG_NONE);
        }
    }
}

CellRect ascii_art_draw_hero(AsciiGrid *grid, const AppSettings *settings,
                             const ThemePalette *palette, const GlyphSet *glyphs,
                             double time_sec, bool prompt_hovered, float dim_factor)
{
    CellRect prompt_rect = { 0, 0, 0, 0 };
    if (!grid || !settings || !palette || !glyphs) return prompt_rect;

    const bool use_unicode = (settings->charset == CHARSET_UNICODE);
    const char *const *wordmark = use_unicode ? k_wordmark_unicode : k_wordmark_ascii;
    const char *const *emblem = use_unicode ? k_emblem_unicode : k_emblem_ascii;

    const int logo_rows = 6;
    const int logo_cols = GetCodepointCount(wordmark[0]);
    const int emblem_rows = 3;
    const int emblem_cols = GetCodepointCount(emblem[0]);

    /* Total vertical block: emblem (3) + gap (1) + wordmark (6) + gap (2) + prompt (1) = 13 rows */
    const int total_h = 13;
    const int start_y = (grid->rows - total_h) / 2;
    const int logo_x = (grid->cols - logo_cols) / 2;
    const int logo_y = start_y + emblem_rows + 1;
    const int emblem_x = (grid->cols - emblem_cols) / 2;

    const float alpha_scale = 1.0f - (dim_factor * 0.55f);

    /* 1. Draw geometric diamond-bar emblem */
    const Color emblem_fg = scale_alpha(palette->accent, alpha_scale);
    for (int r = 0; r < emblem_rows; r++) {
        const char *ptr = emblem[r];
        int c = 0;
        while (*ptr != '\0') {
            int cp_size = 0;
            const int cp = GetCodepointNext(ptr, &cp_size);
            if (cp_size <= 0) break;
            if (cp != ' ') {
                ascii_grid_set(grid, emblem_x + c, start_y + r, cp,
                               emblem_fg, BLANK, CELL_FLAG_RAISED);
            }
            c++;
            ptr += cp_size;
        }
    }

    /* 2. Draw raised ASCIIUI wordmark with subtle diagonal shimmer sweep */
    const float cycle = (float)fmod(time_sec, 4.5);
    const float sweep_pos = -10.0f + (cycle / 2.2f) * (float)(logo_cols + 24);

    for (int r = 0; r < logo_rows; r++) {
        const char *ptr = wordmark[r];
        int c = 0;
        while (*ptr != '\0') {
            int cp_size = 0;
            const int cp = GetCodepointNext(ptr, &cp_size);
            if (cp_size <= 0) break;

            if (cp != ' ') {
                Color fg = palette->hero_fg;
                if (settings->animations && cycle < 2.2f) {
                    const float diag = (float)c + (float)r * 2.2f;
                    const float dist = fabsf(diag - sweep_pos);
                    if (dist < 6.0f) {
                        const float k = 0.5f * (1.0f + cosf((dist / 6.0f) * 3.14159265f));
                        fg = blend_color(palette->hero_fg, palette->hero_highlight, k * 0.85f);
                    }
                }
                fg = scale_alpha(fg, alpha_scale);
                ascii_grid_set(grid, logo_x + c, logo_y + r, cp, fg, BLANK, CELL_FLAG_RAISED);
            }
            c++;
            ptr += cp_size;
        }
    }

    /* 3. Draw quiet inverted [ TAB / ESC ]  MENU prompt pill below the wordmark */
    const char *prompt_label = use_unicode
        ? "  [ TAB / ESC ]  ──►  MENU  "
        : "  [ TAB / ESC ]  -->  MENU  ";
    const int prompt_w = GetCodepointCount(prompt_label);
    const int prompt_x = (grid->cols - prompt_w) / 2;
    const int prompt_y = logo_y + logo_rows + 2;

    Color pill_bg = prompt_hovered ? palette->accent : palette->panel_bg;
    Color pill_fg = prompt_hovered ? palette->accent_text : palette->text_primary;
    pill_bg.a = (unsigned char)((prompt_hovered ? 245.0f : 220.0f) * alpha_scale);
    pill_fg = scale_alpha(pill_fg, alpha_scale);

    ascii_grid_put_str(grid, prompt_x, prompt_y, prompt_label, pill_fg, pill_bg, CELL_FLAG_NONE);

    /* Subtle 1-cell stipple drop edge under the prompt pill */
    if (alpha_scale > 0.5f) {
        const Color tip_fg = scale_alpha(palette->stipple, 0.7f * alpha_scale);
        ascii_grid_set(grid, prompt_x + prompt_w, prompt_y, glyphs->shade_med, tip_fg, BLANK, CELL_FLAG_NONE);
    }

    prompt_rect.x = prompt_x;
    prompt_rect.y = prompt_y;
    prompt_rect.w = prompt_w;
    prompt_rect.h = 1;
    return prompt_rect;
}

void ascii_art_fill_logo_mask(uint8_t *mask, int cols, int rows, CharsetMode charset)
{
    if (!mask || cols <= 0 || rows <= 0) return;
    for (int i = 0; i < cols * rows; i++) mask[i] = 0;

    const bool use_unicode = (charset == CHARSET_UNICODE);
    const char *const *wordmark = use_unicode ? k_wordmark_unicode : k_wordmark_ascii;
    const int logo_rows = 6;
    const int logo_cols = GetCodepointCount(wordmark[0]);

    const int total_h = 13;
    const int start_y = (rows - total_h) / 2;
    const int logo_x = (cols - logo_cols) / 2;
    const int logo_y = start_y + 4;

    for (int r = 0; r < logo_rows; r++) {
        const int gr = logo_y + r;
        if (gr < 0 || gr >= rows) continue;
        const char *ptr = wordmark[r];
        int c = 0;
        while (*ptr != '\0') {
            int cp_size = 0;
            const int cp = GetCodepointNext(ptr, &cp_size);
            if (cp_size <= 0) break;
            if (cp != ' ') {
                const int gc = logo_x + c;
                if (gc >= 0 && gc < cols) {
                    mask[gr * cols + gc] = 1;
                }
            }
            c++;
            ptr += cp_size;
        }
    }
}
