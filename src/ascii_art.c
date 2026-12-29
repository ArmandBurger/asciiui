#include "ascii_art.h"

#include <math.h>
#include <stddef.h>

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

    const Color dot_fg = util_scale_alpha(palette->stipple, 0.24f * opacity_factor);
    const int dot_cp = (settings->charset == CHARSET_UNICODE) ? 0x00B7 : '.';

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

    /* 1. Geometric diamond-bar emblem */
    const Color emblem_fg = util_scale_alpha(palette->accent, alpha_scale);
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

    /* 2. Raised ASCIIUI wordmark with subtle diagonal shimmer sweep */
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
                        fg = util_lerp_color(palette->hero_fg, palette->hero_highlight, k * 0.85f);
                    }
                }
                fg = util_scale_alpha(fg, alpha_scale);
                ascii_grid_set(grid, logo_x + c, logo_y + r, cp, fg, BLANK, CELL_FLAG_RAISED);
            }
            c++;
            ptr += cp_size;
        }
    }

    /* 3. Quiet inverted [ TAB / ESC ] MENU prompt pill below the wordmark */
    const char *prompt_label = use_unicode
        ? "  [ TAB / ESC ]  ──►  MENU  "
        : "  [ TAB / ESC ]  -->  MENU  ";
    const int prompt_w = GetCodepointCount(prompt_label);
    const int prompt_x = (grid->cols - prompt_w) / 2;
    const int prompt_y = logo_y + logo_rows + 2;

    Color pill_bg = prompt_hovered ? palette->accent : palette->panel_bg;
    Color pill_fg = prompt_hovered ? palette->accent_text : palette->text_primary;
    pill_bg.a = (unsigned char)((prompt_hovered ? 245.0f : 220.0f) * alpha_scale);
    pill_fg = util_scale_alpha(pill_fg, alpha_scale);

    ascii_grid_put_str(grid, prompt_x, prompt_y, prompt_label, pill_fg, pill_bg, CELL_FLAG_NONE);

    if (alpha_scale > 0.5f) {
        const Color tip_fg = util_scale_alpha(palette->stipple, 0.7f * alpha_scale);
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

CellRect ascii_art_draw_render_error(AsciiGrid *grid, const AppSettings *settings,
                                     const ThemePalette *palette, const GlyphSet *glyphs,
                                     bool retry_hovered)
{
    CellRect retry_rect = { 0, 0, 0, 0 };
    if (!grid || !settings || !palette || !glyphs) return retry_rect;

    const int target_w = 64;
    const int target_h = 18;
    int pw = (grid->cols - 2 < target_w) ? (grid->cols - 2) : target_w;
    int ph = (grid->rows - 2 < target_h) ? (grid->rows - 2) : target_h;
    if (pw < 28) pw = grid->cols;
    if (ph < 12) ph = grid->rows;

    const int px = (grid->cols - pw) / 2;
    const int py = (grid->rows - ph) / 2;
    const Color bg = palette->panel_bg;
    const int inner_w = pw - 4;

    Color shadow_bg = palette->shadow;
    shadow_bg.a = 180;
    ascii_grid_draw_stipple_shadow(grid, px, py, pw, ph, glyphs, palette->stipple, shadow_bg);

    ascii_grid_fill_rect(grid, px, py, pw, ph, ' ', palette->text_primary, bg, CELL_FLAG_NONE);
    ascii_grid_draw_box(grid, px, py, pw, ph, glyphs, true, palette->border, bg, CELL_FLAG_NONE);

    /* Title bar */
    ascii_grid_fill_rect(grid, px + 1, py + 1, pw - 2, 1, ' ',
                         palette->accent_text, palette->accent, CELL_FLAG_NONE);
    ascii_grid_put_str_clipped(grid, px + 3, py + 1, pw - 6,
                               "ASCIIUI // GPU RENDERER FAILED TO INITIALIZE",
                               palette->accent_text, palette->accent, CELL_FLAG_NONE);

    const bool use_unicode = (settings->charset == CHARSET_UNICODE);
    const int d_tl = use_unicode ? 0x2560 : glyphs->t_left;
    const int d_tr = use_unicode ? 0x2563 : glyphs->t_right;
    ascii_grid_set(grid, px, py + 2, d_tl, palette->border, bg, CELL_FLAG_NONE);
    ascii_grid_draw_hline(grid, px + 1, py + 2, pw - 2, glyphs->d_h, palette->border, bg, CELL_FLAG_NONE);
    ascii_grid_set(grid, px + pw - 1, py + 2, d_tr, palette->border, bg, CELL_FLAG_NONE);

    static const char *const k_body[] = {
        "STATUS : ERR_RENDER_FAULT",
        "",
        "This program is fine. GPU / WebGL2 is unavailable on your",
        "system.",
        "",
        "Probable causes:",
        "  Hardware acceleration is disabled in your browser",
        "  WebGL2 / OpenGL 3.3 is blocked by an extension or OS",
        "  Missing, outdated, or broken GPU drivers",
        "  You are trying to run this on a potato",
        "",
        "Enable GPU acceleration or update your drivers and retry."
    };
    const int line_count = (int)(sizeof(k_body) / sizeof(k_body[0]));
    const int max_body_rows = ph - 6;

    for (int i = 0; i < line_count && i < max_body_rows; i++) {
        const int ry = py + 3 + i;
        if (i == 0 || i == 2 || i == 5 || i == 11) {
            ascii_grid_set(grid, px + 2, ry, glyphs->gutter, palette->text_muted, bg, CELL_FLAG_NONE);
            ascii_grid_put_str_clipped(grid, px + 4, ry, inner_w - 2,
                                       k_body[i], palette->text_primary, bg, CELL_FLAG_NONE);
        } else if (i == 3) {
            ascii_grid_put_str_clipped(grid, px + 4, ry, inner_w - 2,
                                       k_body[i], palette->text_primary, bg, CELL_FLAG_NONE);
        } else if (i >= 6 && i <= 9) {
            const int branch = (i == 9) ? glyphs->last_branch : glyphs->branch;
            ascii_grid_set(grid, px + 4, ry, branch, palette->text_muted, bg, CELL_FLAG_NONE);
            ascii_grid_set(grid, px + 5, ry, glyphs->h, palette->text_muted, bg, CELL_FLAG_NONE);
            ascii_grid_set(grid, px + 6, ry, glyphs->h, palette->text_muted, bg, CELL_FLAG_NONE);
            ascii_grid_put_str_clipped(grid, px + 8, ry, inner_w - 6,
                                       k_body[i] + 2, palette->text_primary, bg, CELL_FLAG_NONE);
        }
    }

    /* Footer divider & bar */
    const int div_y = py + ph - 3;
    const int foot_y = py + ph - 2;
    ascii_grid_set(grid, px, div_y, d_tl, palette->border, bg, CELL_FLAG_NONE);
    ascii_grid_draw_hline(grid, px + 1, div_y, pw - 2, glyphs->d_h, palette->border, bg, CELL_FLAG_NONE);
    ascii_grid_set(grid, px + pw - 1, div_y, d_tr, palette->border, bg, CELL_FLAG_NONE);

    ascii_grid_fill_rect(grid, px + 1, foot_y, pw - 2, 1, ' ',
                         palette->accent_text, palette->accent, CELL_FLAG_NONE);

    const char *retry_label = "[ RETRY ]";
    const int retry_w = 9;
    const Color r_fg = retry_hovered ? palette->accent : palette->accent_text;
    const Color r_bg = retry_hovered ? palette->panel_bg : palette->accent;
    ascii_grid_put_str(grid, px + 3, foot_y, retry_label, r_fg, r_bg, CELL_FLAG_NONE);

    const char *tag = "ERR_RENDER_FAULT";
    const int tag_w = 16;
    if (pw - 5 - tag_w > retry_w + 2) {
        ascii_grid_put_str(grid, px + pw - 3 - tag_w, foot_y, tag,
                           palette->accent_text, palette->accent, CELL_FLAG_NONE);
    }

    retry_rect.x = px + 3;
    retry_rect.y = foot_y;
    retry_rect.w = retry_w;
    retry_rect.h = 1;
    return retry_rect;
}
