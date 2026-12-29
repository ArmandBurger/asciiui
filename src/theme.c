#include "theme.h"
#include "util.h"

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

const ThemePalette *theme_get_palette(ThemeId id)
{
    return &k_palettes[util_clamp_int((int)id, 0, THEME_COUNT - 1)];
}

const GlyphSet *theme_get_glyphs(CharsetMode mode)
{
    return &k_glyphs[util_clamp_int((int)mode, 0, CHARSET_COUNT - 1)];
}
