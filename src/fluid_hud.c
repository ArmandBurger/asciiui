#include "fluid_hud.h"
#include "platform.h"
#include "util.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    char label[20];
    int id;
    /* kind: 0=tool, 1=zero-g, 2=preset, 3=letter_scale, 4=letter_mode, 5=flow_kind,
     * 6=grav_dir, 7=grav_cycle, 8=letter_char_delta, 9=reset, 10=pause,
     * 11=del_last_letter, 12=palette_cycle, 13=clear_objects */
    int kind;
    bool sep_before;
} HudButton;

static inline bool hud_is_compact(const AsciiGrid *grid)
{
    return grid && grid->cols < 96;
}

static int hud_base_row(const AsciiGrid *grid)
{
    if (!grid || grid->rows < 2) return 0;
    int safe_bottom = 0;
    platform_get_safe_insets(NULL, &safe_bottom, NULL, NULL);
    int bot_rows = (grid->cell_h > 1.0f) ? (int)ceilf((float)safe_bottom / grid->cell_h) : 0;
    if (bot_rows < 0) bot_rows = 0;
    if (bot_rows > grid->rows - 3) bot_rows = 0;
    return grid->rows - 1 - bot_rows;
}

static int hud_top_row(const AsciiGrid *grid)
{
    const int base_y = hud_base_row(grid);
    if (hud_is_compact(grid) && base_y >= 1) return base_y - 1;
    return base_y;
}

static char cycle_letter_char(char cur, int delta)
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

static int build_compact_row1(const FluidHudState *hud, const AppSettings *settings,
                              int grid_cols, HudButton *out, int max_count)
{
    (void)hud;
    int n = 0;
    const bool tiny = (grid_cols < 58);

    static const struct { const char *full; const char *tiny; SimTool tool; } k_tools[] = {
        { "[STIR]",  "[STR]", SIM_TOOL_STIR   },
        { "[LTR]",   "[LTR]", SIM_TOOL_LETTER },
        { "[FLOW]",  "[FLW]", SIM_TOOL_FLOW   },
        { "[GRAV]",  "[GRV]", SIM_TOOL_GRAV   },
        { "[WALL]",  "[WLL]", SIM_TOOL_WALL   },
        { "[POUR]",  "[PUR]", SIM_TOOL_POUR   },
        { "[ERASE]", "[ERS]", SIM_TOOL_ERASE  }
    };
    for (int i = 0; i < (int)(sizeof(k_tools) / sizeof(k_tools[0])) && n < max_count; i++) {
        snprintf(out[n].label, sizeof(out[n].label), "%s", tiny ? k_tools[i].tiny : k_tools[i].full);
        out[n].id = (int)k_tools[i].tool;
        out[n].kind = 0;
        out[n].sep_before = false;
        n++;
    }

    if (n < max_count) {
        snprintf(out[n].label, sizeof(out[n].label), "%s", tiny ? "[R]" : "[RST]");
        out[n].id = 0;
        out[n].kind = 9;
        out[n].sep_before = !tiny;
        n++;
    }
    if (n < max_count) {
        snprintf(out[n].label, sizeof(out[n].label), "%s",
                 settings->sim_paused ? (tiny ? "[>]" : "[RUN]") : (tiny ? "[P]" : "[||]"));
        out[n].id = 0;
        out[n].kind = 10;
        out[n].sep_before = false;
        n++;
    }
    return n;
}

static int build_compact_row2(const FluidHudState *hud, const FluidWorld *sim,
                              const AppSettings *settings, int grid_cols,
                              HudButton *out, int max_count)
{
    int n = 0;
    const bool use_unicode = (settings->charset == CHARSET_UNICODE);
    const bool tiny = (grid_cols < 58);

    const bool bound_letter = (sim && sim->grav_letter_idx >= 0 &&
                               sim->grav_letter_idx < FLUID_MAX_RIGID_LETTERS &&
                               sim->letters.items[sim->grav_letter_idx].active);
    const char bound_ch = bound_letter ? sim->letters.items[sim->grav_letter_idx].ch : 'A';

    if (hud->active_tool == SIM_TOOL_LETTER) {
        if (n + 6 <= max_count) {
            snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[◄]" : "[<]");
            out[n].id = -1; out[n].kind = 8; out[n].sep_before = false; n++;

            snprintf(out[n].label, sizeof(out[n].label), "['%c']", hud->letter_char);
            out[n].id = 1; out[n].kind = 8; out[n].sep_before = false; n++;

            snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[►]" : "[>]");
            out[n].id = 1; out[n].kind = 8; out[n].sep_before = false; n++;

            snprintf(out[n].label, sizeof(out[n].label), "[%dx]", hud->letter_scale);
            out[n].id = 0; out[n].kind = 3; out[n].sep_before = false; n++;

            snprintf(out[n].label, sizeof(out[n].label), "[%s]", letter_body_mode_short(hud->letter_mode));
            out[n].id = 0; out[n].kind = 4; out[n].sep_before = false; n++;

            snprintf(out[n].label, sizeof(out[n].label), "[DEL]");
            out[n].id = 0; out[n].kind = 11; out[n].sep_before = false; n++;
        }
    } else if (hud->active_tool == SIM_TOOL_FLOW) {
        if (n + 2 <= max_count) {
            if (hud->flow_kind == ASIM_FLOW_EMITTER) {
                snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[▼ SPIGOT]" : "[v SPIGOT]");
            } else {
                snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[◆ DRAIN]" : "[o DRAIN]");
            }
            out[n].id = 0; out[n].kind = 5; out[n].sep_before = false; n++;

            snprintf(out[n].label, sizeof(out[n].label), "[CLR]");
            out[n].id = 0; out[n].kind = 13; out[n].sep_before = false; n++;
        }
    } else if (hud->active_tool == SIM_TOOL_GRAV) {
        static const struct { const char *u; const char *a; SimGravityDir dir; } k_dirs[4] = {
            { "[↓]", "[v]", SIM_GRAV_DIR_BOTTOM },
            { "[↑]", "[^]", SIM_GRAV_DIR_TOP    },
            { "[←]", "[<]", SIM_GRAV_DIR_LEFT   },
            { "[→]", "[>]", SIM_GRAV_DIR_RIGHT  }
        };
        for (int i = 0; i < 4 && n < max_count; i++) {
            snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? k_dirs[i].u : k_dirs[i].a);
            out[n].id = (int)k_dirs[i].dir; out[n].kind = 6; out[n].sep_before = false; n++;
        }
        if (n < max_count) {
            if (bound_letter) {
                snprintf(out[n].label, sizeof(out[n].label), use_unicode ? "[╬'%c']" : "[@'%c']", bound_ch);
            } else {
                snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[╬]" : "[@]");
            }
            out[n].id = (int)SIM_GRAV_DIR_POINT; out[n].kind = 6; out[n].sep_before = false; n++;
        }
        if (platform_is_web() && n < max_count) {
            snprintf(out[n].label, sizeof(out[n].label), "%s", tiny ? "[TLT]" : "[TILT]");
            out[n].id = (int)SIM_GRAV_DIR_TILT; out[n].kind = 6; out[n].sep_before = false; n++;
        }
        if (n < max_count) {
            snprintf(out[n].label, sizeof(out[n].label), "[0G]");
            out[n].id = 0; out[n].kind = 1; out[n].sep_before = false; n++;
        }
    } else {
        static const struct { const char *full; const char *tiny; SimPreset preset; } k_presets[] = {
            { "[1:FLT]", "[1]", SIM_PRESET_FLOATING_LOGO  },
            { "[2:DRP]", "[2]", SIM_PRESET_LOGO_COLLAPSE  },
            { "[3:PEG]", "[3]", SIM_PRESET_GLYPH_PACHINKO },
            { "[4:DAM]", "[4]", SIM_PRESET_DAM_BREAK      },
            { "[5:FLL]", "[5]", SIM_PRESET_LOGO_WATERFALL }
        };
        for (int i = 0; i < 5 && n < max_count; i++) {
            snprintf(out[n].label, sizeof(out[n].label), "%s", tiny ? k_presets[i].tiny : k_presets[i].full);
            out[n].id = (int)k_presets[i].preset; out[n].kind = 2; out[n].sep_before = false; n++;
        }
        if (n < max_count) {
            if (settings->sim_gravity == SIM_GRAV_ZERO) {
                snprintf(out[n].label, sizeof(out[n].label), "[0G]");
            } else if (settings->sim_gravity_dir == SIM_GRAV_DIR_TILT) {
                snprintf(out[n].label, sizeof(out[n].label), "[TLT]");
            } else if (settings->sim_gravity_dir == SIM_GRAV_DIR_TOP) {
                snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[↑G]" : "[^G]");
            } else if (settings->sim_gravity_dir == SIM_GRAV_DIR_LEFT) {
                snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[←G]" : "[<G]");
            } else if (settings->sim_gravity_dir == SIM_GRAV_DIR_RIGHT) {
                snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[→G]" : "[>G]");
            } else if (settings->sim_gravity_dir == SIM_GRAV_DIR_POINT) {
                snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[╬G]" : "[@G]");
            } else {
                snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[↓G]" : "[vG]");
            }
            out[n].id = 0; out[n].kind = 7; out[n].sep_before = !tiny; n++;
        }
        if (n < max_count) {
            snprintf(out[n].label, sizeof(out[n].label), "[PAL]");
            out[n].id = 0; out[n].kind = 12; out[n].sep_before = false; n++;
        }
    }

    return n;
}

static int build_hud_buttons(const FluidHudState *hud, const FluidWorld *sim,
                             const AppSettings *settings,
                             HudButton *out, int max_count)
{
    int n = 0;
    const bool use_unicode = (settings->charset == CHARSET_UNICODE);

    static const struct { const char *lbl; SimTool tool; } k_tools[] = {
        { "[STIR]",   SIM_TOOL_STIR   },
        { "[LETTER]", SIM_TOOL_LETTER },
        { "[FLOW]",   SIM_TOOL_FLOW   },
        { "[GRAV]",   SIM_TOOL_GRAV   },
        { "[WALL]",   SIM_TOOL_WALL   },
        { "[POUR]",   SIM_TOOL_POUR   },
        { "[ERASE]",  SIM_TOOL_ERASE  }
    };
    for (int i = 0; i < (int)(sizeof(k_tools) / sizeof(k_tools[0])) && n < max_count; i++) {
        snprintf(out[n].label, sizeof(out[n].label), "%s", k_tools[i].lbl);
        out[n].id = (int)k_tools[i].tool;
        out[n].kind = 0;
        out[n].sep_before = false;
        n++;
    }

    const bool bound_letter = (sim && sim->grav_letter_idx >= 0 &&
                               sim->grav_letter_idx < FLUID_MAX_RIGID_LETTERS &&
                               sim->letters.items[sim->grav_letter_idx].active);
    const char bound_ch = bound_letter ? sim->letters.items[sim->grav_letter_idx].ch : 'A';

    if (hud->active_tool == SIM_TOOL_LETTER && n + 2 <= max_count) {
        snprintf(out[n].label, sizeof(out[n].label), "['%c' %dx]", hud->letter_char, hud->letter_scale);
        out[n].id = 0;
        out[n].kind = 3;
        out[n].sep_before = true;
        n++;

        snprintf(out[n].label, sizeof(out[n].label), "[%s]", letter_body_mode_short(hud->letter_mode));
        out[n].id = 0;
        out[n].kind = 4;
        out[n].sep_before = false;
        n++;
    } else if (hud->active_tool == SIM_TOOL_FLOW && n + 1 <= max_count) {
        if (hud->flow_kind == ASIM_FLOW_EMITTER) {
            snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[▼ SPIGOT]" : "[v SPIGOT]");
        } else {
            snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[◆ DRAIN]" : "[o DRAIN]");
        }
        out[n].id = 0;
        out[n].kind = 5;
        out[n].sep_before = true;
        n++;
    } else if (hud->active_tool == SIM_TOOL_GRAV && n + 7 <= max_count) {
        static const struct { const char *u; const char *a; SimGravityDir dir; } k_dirs[4] = {
            { "[↓]", "[v]", SIM_GRAV_DIR_BOTTOM },
            { "[↑]", "[^]", SIM_GRAV_DIR_TOP    },
            { "[←]", "[<]", SIM_GRAV_DIR_LEFT   },
            { "[→]", "[>]", SIM_GRAV_DIR_RIGHT  }
        };
        for (int i = 0; i < 4; i++) {
            snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? k_dirs[i].u : k_dirs[i].a);
            out[n].id = (int)k_dirs[i].dir;
            out[n].kind = 6;
            out[n].sep_before = (i == 0);
            n++;
        }
        if (bound_letter) {
            snprintf(out[n].label, sizeof(out[n].label), use_unicode ? "[╬'%c']" : "[@'%c']", bound_ch);
        } else {
            snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[╬]" : "[@]");
        }
        out[n].id = (int)SIM_GRAV_DIR_POINT;
        out[n].kind = 6;
        out[n].sep_before = false;
        n++;

        if (platform_is_web()) {
            snprintf(out[n].label, sizeof(out[n].label), "[TILT]");
            out[n].id = (int)SIM_GRAV_DIR_TILT;
            out[n].kind = 6;
            out[n].sep_before = false;
            n++;
        }

        snprintf(out[n].label, sizeof(out[n].label), "[0G]");
        out[n].id = 0;
        out[n].kind = 1;
        out[n].sep_before = false;
        n++;
    } else if (n < max_count) {
        if (settings->sim_gravity == SIM_GRAV_ZERO) {
            snprintf(out[n].label, sizeof(out[n].label), "[0G]");
        } else if (settings->sim_gravity_dir == SIM_GRAV_DIR_TILT) {
            snprintf(out[n].label, sizeof(out[n].label), "[TILT]");
        } else if (settings->sim_gravity_dir == SIM_GRAV_DIR_TOP) {
            snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[↑G]" : "[^G]");
        } else if (settings->sim_gravity_dir == SIM_GRAV_DIR_LEFT) {
            snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[←G]" : "[<G]");
        } else if (settings->sim_gravity_dir == SIM_GRAV_DIR_RIGHT) {
            snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[→G]" : "[>G]");
        } else if (settings->sim_gravity_dir == SIM_GRAV_DIR_POINT) {
            if (bound_letter) {
                snprintf(out[n].label, sizeof(out[n].label), use_unicode ? "[╬'%c']" : "[@'%c']", bound_ch);
            } else {
                snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[╬G]" : "[@G]");
            }
        } else {
            snprintf(out[n].label, sizeof(out[n].label), "%s", use_unicode ? "[↓G]" : "[vG]");
        }
        out[n].id = 0;
        out[n].kind = 7;
        out[n].sep_before = true;
        n++;
    }

    static const struct { const char *lbl; SimPreset preset; } k_presets[] = {
        { "[1:FLOAT]", SIM_PRESET_FLOATING_LOGO  },
        { "[2:DROP]",  SIM_PRESET_LOGO_COLLAPSE  },
        { "[3:PEGS]",  SIM_PRESET_GLYPH_PACHINKO },
        { "[4:DAM]",   SIM_PRESET_DAM_BREAK      },
        { "[5:FALL]",  SIM_PRESET_LOGO_WATERFALL }
    };
    for (int i = 0; i < (int)(sizeof(k_presets) / sizeof(k_presets[0])) && n < max_count; i++) {
        snprintf(out[n].label, sizeof(out[n].label), "%s", k_presets[i].lbl);
        out[n].id = (int)k_presets[i].preset;
        out[n].kind = 2;
        out[n].sep_before = (i == 0);
        n++;
    }

    return n;
}

void fluid_hud_init(FluidHudState *hud)
{
    if (!hud) return;
    memset(hud, 0, sizeof(*hud));
    hud->active_tool = SIM_TOOL_STIR;
    hud->letter_char = 'A';
    hud->letter_scale = 2;
    hud->letter_mode = LETTER_BODY_FLOAT;
    hud->flow_kind = ASIM_FLOW_EMITTER;
    hud->dragging_pinned_letter = -1;
    hud->frame_pace = platform_is_web() ? FRAME_PACE_VSYNC : FRAME_PACE_MATCH_HZ;
}

static void queue_pending_stir(FluidHudState *hud, int id,
                               float sx0, float sy0, float gx, float gy,
                               float dt, float radius, float gain,
                               float strength, bool is_touch)
{
    if (!hud) return;
    for (int i = 0; i < hud->pending_stir_count; i++) {
        if (hud->pending_stirs[i].id == id) {
            hud->pending_stirs[i].x1 = gx;
            hud->pending_stirs[i].y1 = gy;
            hud->pending_stirs[i].dt_accum += dt;
            hud->pending_stirs[i].radius = radius;
            hud->pending_stirs[i].gain = gain;
            hud->pending_stirs[i].strength = strength;
            hud->pending_stirs[i].is_touch = is_touch;
            return;
        }
    }
    if (hud->pending_stir_count < HUD_MAX_TOUCHES) {
        HudPendingStir *s = &hud->pending_stirs[hud->pending_stir_count++];
        s->id = id;
        s->x0 = sx0;
        s->y0 = sy0;
        s->x1 = gx;
        s->y1 = gy;
        s->dt_accum = dt;
        s->radius = radius;
        s->gain = gain;
        s->strength = strength;
        s->is_touch = is_touch;
    }
}

static void queue_pending_pour(FluidHudState *hud, float sx0, float sy0,
                               float gx, float gy, float dt)
{
    if (!hud) return;
    if (!hud->pending_pour_active) {
        hud->pending_pour_x0 = sx0;
        hud->pending_pour_y0 = sy0;
        hud->pending_pour_x1 = gx;
        hud->pending_pour_y1 = gy;
        hud->pending_pour_dt = dt;
        hud->pending_pour_active = true;
    } else {
        hud->pending_pour_x1 = gx;
        hud->pending_pour_y1 = gy;
        hud->pending_pour_dt += dt;
    }
}

void fluid_hud_clear_pending_brushes(FluidHudState *hud)
{
    if (!hud) return;
    hud->pending_stir_count = 0;
    hud->pending_pour_active = false;
    hud->pending_pour_dt = 0.0f;
}

void fluid_hud_apply_pending_brushes(FluidHudState *hud, FluidWorld *sim)
{
    if (!hud || !sim || !sim->sim) return;

    const float min_dim = fminf((float)sim->nx, (float)sim->ny);
    const float char_dim = fmaxf((float)sim->nx, (float)sim->ny);
    const float max_imp = char_dim * 1.35f;

    for (int i = 0; i < hud->pending_stir_count; i++) {
        const HudPendingStir *s = &hud->pending_stirs[i];
        const float eff_dt = fmaxf(s->dt_accum, 1.0f / 240.0f);
        float tvx = ((s->x1 - s->x0) / eff_dt) * s->gain;
        float tvy = ((s->y1 - s->y0) / eff_dt) * s->gain;
        const float mag = hypotf(tvx, tvy);
        if (mag > max_imp) {
            tvx *= max_imp / mag;
            tvy *= max_imp / mag;
        } else if (mag < 6.0f) {
            tvy = -char_dim * (s->is_touch ? 0.45f : 0.25f);
        }
        asim_apply_stir_segment(sim->sim, s->x0, s->y0, s->x1, s->y1,
                                tvx, tvy, s->radius, s->strength);
    }

    if (hud->pending_pour_active) {
        const float eff_dt = fmaxf(hud->pending_pour_dt, 1.0f / 240.0f);
        const float vx = (hud->pending_pour_x1 - hud->pending_pour_x0) / eff_dt;
        const float vy = (hud->pending_pour_y1 - hud->pending_pour_y0) / eff_dt;
        const float res_scale = fmaxf(0.55f, min_dim / 96.0f);
        const int count = (int)fmaxf(2.0f, 180.0f * res_scale * res_scale * eff_dt);
        asim_emit_blob(sim->sim, hud->pending_pour_x1, hud->pending_pour_y1,
                       vx * 0.25f, vy * 0.25f + 16.0f * res_scale,
                       2.4f * res_scale, count);
    }

    fluid_hud_clear_pending_brushes(hud);
}

static void execute_hud_button(FluidHudState *hud, FluidWorld *sim,
                               AppSettings *settings, const HudButton *btn)
{
    const int kind = btn->kind;
    const int id = btn->id;
    if (kind == 0) {
        hud->active_tool = (SimTool)id;
        hud->type_cursor_valid = false;
    } else if (kind == 1) {
        settings->sim_gravity = (settings->sim_gravity == SIM_GRAV_ZERO)
            ? SIM_GRAV_EARTH : SIM_GRAV_ZERO;
        hud->settings_changed = true;
    } else if (kind == 2) {
        settings->sim_preset = (SimPreset)id;
        hud->request_preset_reload = true;
        hud->settings_changed = true;
    } else if (kind == 3) {
        hud->letter_scale = (hud->letter_scale % FLUID_LETTER_MAX_SCALE) + 1;
    } else if (kind == 4) {
        hud->letter_mode = (LetterBodyMode)(((int)hud->letter_mode + 1) % LETTER_BODY_COUNT);
    } else if (kind == 5) {
        hud->flow_kind = (hud->flow_kind == ASIM_FLOW_EMITTER)
            ? ASIM_FLOW_DRAIN : ASIM_FLOW_EMITTER;
    } else if (kind == 6) {
        const SimGravityDir next_dir = (SimGravityDir)id;
        if (next_dir == SIM_GRAV_DIR_POINT &&
            settings->sim_gravity_dir == SIM_GRAV_DIR_POINT &&
            sim->grav_letter_idx >= 0) {
            fluid_world_clear_gravity_letter(sim);
        }
        settings->sim_gravity_dir = next_dir;
        if (settings->sim_gravity == SIM_GRAV_ZERO) {
            settings->sim_gravity = SIM_GRAV_EARTH;
        }
        if (next_dir == SIM_GRAV_DIR_TILT) {
            platform_request_tilt_gravity();
            hud->tilt_notice_timer = 1.8f;
        }
        hud->settings_changed = true;
    } else if (kind == 7) {
        const int max_dir = platform_is_web() ? SIM_GRAV_DIR_TILT : SIM_GRAV_DIR_POINT;
        if (settings->sim_gravity == SIM_GRAV_ZERO) {
            settings->sim_gravity = SIM_GRAV_EARTH;
            settings->sim_gravity_dir = SIM_GRAV_DIR_BOTTOM;
        } else if ((int)settings->sim_gravity_dir >= max_dir) {
            settings->sim_gravity = SIM_GRAV_ZERO;
        } else {
            settings->sim_gravity_dir = (SimGravityDir)((int)settings->sim_gravity_dir + 1);
            if (settings->sim_gravity_dir == SIM_GRAV_DIR_TILT) {
                platform_request_tilt_gravity();
                hud->tilt_notice_timer = 1.8f;
            }
        }
        hud->settings_changed = true;
    } else if (kind == 8) {
        hud->letter_char = cycle_letter_char(hud->letter_char, (id < 0) ? -1 : 1);
    } else if (kind == 9) {
        hud->request_preset_reload = true;
    } else if (kind == 10) {
        settings->sim_paused = !settings->sim_paused;
    } else if (kind == 11) {
        if (rigid_world_remove_last(&sim->letters)) {
            fluid_world_mark_solids_dirty(sim);
        }
    } else if (kind == 12) {
        settings->sim_palette = (SimWaterPalette)(((int)settings->sim_palette + 1) % SIM_PALETTE_COUNT);
        hud->settings_changed = true;
    } else if (kind == 13) {
        hud->request_clear_walls = true;
    }
}

static bool hit_test_button_row(FluidHudState *hud, FluidWorld *sim, AppSettings *settings,
                                const HudButton *btns, int btn_count,
                                int start_x, int gap, int max_x, int mc)
{
    int x = start_x;
    for (int i = 0; i < btn_count; i++) {
        if (btns[i].sep_before) {
            if (x + 2 >= max_x) break;
            x += 2;
        }
        const int w = GetCodepointCount(btns[i].label);
        if (x + w > max_x) break;
        if (mc >= x && mc < x + w) {
            execute_hud_button(hud, sim, settings, &btns[i]);
            return true;
        }
        x += w + gap;
    }
    return false;
}

static bool handle_toolbar_click(FluidHudState *hud, FluidWorld *sim, AppSettings *settings,
                                 const AsciiGrid *grid, int mc, int mr)
{
    if (!settings->sim_hud_toolbar) return false;
    const int top_y = hud_top_row(grid);
    const int base_y = hud_base_row(grid);
    if (mr < top_y || mr > base_y) return false;

    const int max_x = (hud->last_bar_max_x > 0 && hud->last_bar_max_x <= grid->cols)
        ? hud->last_bar_max_x : grid->cols;

    HudButton btns[24];
    if (hud_is_compact(grid)) {
        const bool tiny = (grid->cols < 58);
        const int start_x = tiny ? 0 : 1;
        const int gap = tiny ? 0 : 1;
        if (mr == top_y && top_y != base_y) {
            const int cnt = build_compact_row1(hud, settings, grid->cols, btns, 24);
            hit_test_button_row(hud, sim, settings, btns, cnt, start_x, gap, grid->cols, mc);
        } else {
            const int cnt = build_compact_row2(hud, sim, settings, grid->cols, btns, 24);
            hit_test_button_row(hud, sim, settings, btns, cnt, start_x, gap, max_x, mc);
        }
        return true;
    }

    const int btn_count = build_hud_buttons(hud, sim, settings, btns, 24);
    hit_test_button_row(hud, sim, settings, btns, btn_count, 1, 1, max_x, mc);
    return true;
}

static void handle_letter_typing(FluidHudState *hud, FluidWorld *sim,
                                 float mouse_gx, float mouse_gy, bool mouse_on_canvas)
{
    /* Drain queued printable characters when LETTER tool is active */
    if (hud->active_tool != SIM_TOOL_LETTER) {
        while (GetCharPressed() != 0) {}
        return;
    }

    if (IsKeyPressed(KEY_LEFT_BRACKET)) {
        hud->letter_scale = util_clamp_int(hud->letter_scale - 1,
                                           FLUID_LETTER_MIN_SCALE, FLUID_LETTER_MAX_SCALE);
    }
    if (IsKeyPressed(KEY_RIGHT_BRACKET)) {
        hud->letter_scale = util_clamp_int(hud->letter_scale + 1,
                                           FLUID_LETTER_MIN_SCALE, FLUID_LETTER_MAX_SCALE);
    }
    if (IsKeyPressed(KEY_SPACE)) {
        hud->letter_mode = (LetterBodyMode)(((int)hud->letter_mode + 1) % LETTER_BODY_COUNT);
    }
    if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressed(KEY_DELETE)) {
        if (rigid_world_remove_last(&sim->letters)) {
            fluid_world_mark_solids_dirty(sim);
        }
    }

    int cp = GetCharPressed();
    while (cp != 0) {
        if (cp >= 32 && cp < 127 && rigid_letter_char_supported((char)cp)) {
            const char norm = rigid_letter_normalize_char((char)cp);
            hud->letter_char = norm;

            /* Spawn typed letter at cursor, auto-advancing horizontally for multi-letter words */
            const float base_unit = fmaxf(0.65f, fminf((float)sim->ny / 68.0f, (float)sim->nx / 54.0f));
            const float px = base_unit * (0.62f + 0.44f * (float)hud->letter_scale);
            const float pitch = 6.2f * px;

            float sx = mouse_on_canvas ? mouse_gx : ((float)sim->nx * 0.5f);
            float sy = mouse_on_canvas ? mouse_gy : ((float)sim->ny * 0.25f);

            if (hud->type_cursor_valid &&
                hypotf(mouse_gx - hud->last_type_mouse_x, mouse_gy - hud->last_type_mouse_y) < 3.0f) {
                sx = hud->type_cursor_gx + pitch;
                sy = hud->type_cursor_gy;
                if (sx > (float)sim->nx - 4.0f * px) {
                    sx = fmaxf(4.0f * px, mouse_gx);
                }
            }

            const bool pin = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
            const LetterBodyMode mode = pin ? LETTER_BODY_PIN : hud->letter_mode;
            if (rigid_world_spawn(&sim->letters, norm, hud->letter_scale, mode,
                                  sx, sy, sim->nx, sim->ny, false, false) >= 0) {
                hud->type_cursor_gx = sx;
                hud->type_cursor_gy = sy;
                hud->last_type_mouse_x = mouse_gx;
                hud->last_type_mouse_y = mouse_gy;
                hud->type_cursor_valid = true;
                fluid_world_mark_solids_dirty(sim);
            } else {
                hud->limit_flash_timer = 1.25f;
            }
        }
        cp = GetCharPressed();
    }
}

static void handle_keyboard_shortcuts(FluidHudState *hud, FluidWorld *sim,
                                      AppSettings *settings, float dt)
{
    const bool typing_letters = (hud->active_tool == SIM_TOOL_LETTER);

    if (!typing_letters) {
        if (IsKeyPressed(KEY_ONE)) {
            settings->sim_preset = SIM_PRESET_FLOATING_LOGO;
            hud->request_preset_reload = true;
            hud->settings_changed = true;
        } else if (IsKeyPressed(KEY_TWO)) {
            settings->sim_preset = SIM_PRESET_LOGO_COLLAPSE;
            hud->request_preset_reload = true;
            hud->settings_changed = true;
        } else if (IsKeyPressed(KEY_THREE)) {
            settings->sim_preset = SIM_PRESET_GLYPH_PACHINKO;
            hud->request_preset_reload = true;
            hud->settings_changed = true;
        } else if (IsKeyPressed(KEY_FOUR)) {
            settings->sim_preset = SIM_PRESET_DAM_BREAK;
            hud->request_preset_reload = true;
            hud->settings_changed = true;
        } else if (IsKeyPressed(KEY_FIVE)) {
            settings->sim_preset = SIM_PRESET_LOGO_WATERFALL;
            hud->request_preset_reload = true;
            hud->settings_changed = true;
        } else if (IsKeyPressed(KEY_SIX)) {
            settings->sim_preset = SIM_PRESET_TWIN_JETS;
            hud->request_preset_reload = true;
            hud->settings_changed = true;
        } else if (IsKeyPressed(KEY_SEVEN)) {
            settings->sim_preset = SIM_PRESET_SLOSHING_TANK;
            hud->request_preset_reload = true;
            hud->settings_changed = true;
        }

        if (IsKeyPressed(KEY_L)) {
            hud->active_tool = SIM_TOOL_LETTER;
            hud->type_cursor_valid = false;
        }
        if (IsKeyPressed(KEY_N)) {
            hud->active_tool = SIM_TOOL_FLOW;
        }
        if (IsKeyPressed(KEY_G)) {
            if (hud->active_tool != SIM_TOOL_GRAV) {
                hud->active_tool = SIM_TOOL_GRAV;
            } else {
                const int dir_count = platform_is_web() ? SIM_GRAV_DIR_COUNT : (SIM_GRAV_DIR_COUNT - 1);
                settings->sim_gravity_dir = (SimGravityDir)(((int)settings->sim_gravity_dir + 1) % dir_count);
                if (settings->sim_gravity == SIM_GRAV_ZERO) {
                    settings->sim_gravity = SIM_GRAV_EARTH;
                }
                if (settings->sim_gravity_dir == SIM_GRAV_DIR_TILT) {
                    platform_request_tilt_gravity();
                    hud->tilt_notice_timer = 1.8f;
                }
                hud->settings_changed = true;
            }
        }
        if (IsKeyPressed(KEY_ZERO)) {
            settings->sim_gravity = (settings->sim_gravity == SIM_GRAV_ZERO)
                ? SIM_GRAV_EARTH : SIM_GRAV_ZERO;
            hud->settings_changed = true;
        }
        if (IsKeyPressed(KEY_V)) {
            settings->sim_viz = (SimVizMode)(((int)settings->sim_viz + 1) % SIM_VIZ_COUNT);
            hud->settings_changed = true;
        }
        if (IsKeyPressed(KEY_B)) {
            settings->sim_palette = (SimWaterPalette)(((int)settings->sim_palette + 1) % SIM_PALETTE_COUNT);
            hud->settings_changed = true;
        }
        if (IsKeyPressed(KEY_P) || IsKeyPressed(KEY_SPACE)) {
            settings->sim_paused = !settings->sim_paused;
        }
        if (IsKeyPressed(KEY_R)) {
            hud->request_preset_reload = true;
        }
        if (IsKeyPressed(KEY_C)) {
            hud->request_clear_walls = true;
        }
        if (IsKeyPressed(KEY_H)) {
            settings->sim_hud_toolbar = !settings->sim_hud_toolbar;
            hud->settings_changed = true;
        }
        if (IsKeyPressed(KEY_F) && !platform_is_web()) {
            hud->frame_pace = (FramePaceMode)(((int)hud->frame_pace + 1) % FRAME_PACE_COUNT);
            hud->request_pace_update = true;
        }
    }

    /* Mouse wheel: Ctrl+Wheel adjusts cell scale; plain Wheel adjusts active LETTER/FLOW tool */
    int scale_delta = 0;
    if (!typing_letters) {
        if (IsKeyPressed(KEY_EQUAL) || IsKeyPressedRepeat(KEY_EQUAL) ||
            IsKeyPressed(KEY_KP_ADD) || IsKeyPressedRepeat(KEY_KP_ADD)) {
            scale_delta += 1;
        }
        if (IsKeyPressed(KEY_MINUS) || IsKeyPressedRepeat(KEY_MINUS) ||
            IsKeyPressed(KEY_KP_SUBTRACT) || IsKeyPressedRepeat(KEY_KP_SUBTRACT)) {
            scale_delta -= 1;
        }
    }

    const float wheel = GetMouseWheelMove();
    if (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) {
        if (wheel > 0.0f) scale_delta += 1;
        else if (wheel < 0.0f) scale_delta -= 1;
    } else if (wheel != 0.0f) {
        if (hud->active_tool == SIM_TOOL_LETTER) {
            const int delta = (wheel > 0.0f) ? 1 : -1;
            hud->letter_scale = util_clamp_int(hud->letter_scale + delta,
                                               FLUID_LETTER_MIN_SCALE, FLUID_LETTER_MAX_SCALE);
        } else if (hud->active_tool == SIM_TOOL_FLOW) {
            hud->flow_kind = (hud->flow_kind == ASIM_FLOW_EMITTER)
                ? ASIM_FLOW_DRAIN : ASIM_FLOW_EMITTER;
        } else if (hud->active_tool == SIM_TOOL_GRAV) {
            const int delta = (wheel > 0.0f) ? 1 : -1;
            settings->sim_gravity = (SimGravityMode)util_wrap_int((int)settings->sim_gravity, delta, SIM_GRAV_COUNT);
            hud->settings_changed = true;
        }
    }

    if (scale_delta != 0) {
        const int next_scale = util_clamp_int(settings->cell_scale + scale_delta, 12, 30);
        if (next_scale != settings->cell_scale) {
            settings->cell_scale = next_scale;
            hud->settings_changed = true;
        }
    }

    /* Arrow keys snap gravity cleanly to Top, Bottom, Left, or Right */
    (void)sim;
    (void)dt;
    if (IsKeyPressed(KEY_UP)) {
        settings->sim_gravity_dir = SIM_GRAV_DIR_TOP;
        if (settings->sim_gravity == SIM_GRAV_ZERO) settings->sim_gravity = SIM_GRAV_EARTH;
        hud->settings_changed = true;
    } else if (IsKeyPressed(KEY_DOWN)) {
        settings->sim_gravity_dir = SIM_GRAV_DIR_BOTTOM;
        if (settings->sim_gravity == SIM_GRAV_ZERO) settings->sim_gravity = SIM_GRAV_EARTH;
        hud->settings_changed = true;
    } else if (IsKeyPressed(KEY_LEFT)) {
        settings->sim_gravity_dir = SIM_GRAV_DIR_LEFT;
        if (settings->sim_gravity == SIM_GRAV_ZERO) settings->sim_gravity = SIM_GRAV_EARTH;
        hud->settings_changed = true;
    } else if (IsKeyPressed(KEY_RIGHT)) {
        settings->sim_gravity_dir = SIM_GRAV_DIR_RIGHT;
        if (settings->sim_gravity == SIM_GRAV_ZERO) settings->sim_gravity = SIM_GRAV_EARTH;
        hud->settings_changed = true;
    }
}

void fluid_hud_handle_input(FluidHudState *hud, FluidWorld *sim, AppSettings *settings,
                            const AsciiGrid *canvas_grid, const AsciiGrid *ui_grid,
                            bool menu_is_open, bool hero_prompt_hovered, float dt)
{
    if (!hud || !sim || !settings || !canvas_grid || !ui_grid) return;

    if (hud->limit_flash_timer > 0.0f) {
        hud->limit_flash_timer = fmaxf(0.0f, hud->limit_flash_timer - dt);
    }
    if (hud->tilt_notice_timer > 0.0f) {
        hud->tilt_notice_timer = fmaxf(0.0f, hud->tilt_notice_timer - dt);
    }

    hud->preview.active = false;

    if (menu_is_open) {
        hud->prev_mouse_valid = false;
        hud->was_multi_touch = false;
        memset(hud->touch_active, 0, sizeof(hud->touch_active));
        hud->dragging_grav_point = false;
        hud->dragging_pinned_letter = -1;
        fluid_hud_clear_pending_brushes(hud);
        rigid_world_grab_end(&sim->letters);
        while (GetCharPressed() != 0) {}
        return;
    }

    const int dock_top = hud_top_row(ui_grid);
    const int dock_bot = hud_base_row(ui_grid);

    /* Multi-touch stirring (2..4 simultaneous fingers in STIR mode) */
    const int touch_cnt = GetTouchPointCount();
    if (touch_cnt >= 2 && hud->active_tool == SIM_TOOL_STIR) {
        hud->prev_mouse_valid = false;
        hud->dragging_grav_point = false;
        hud->dragging_pinned_letter = -1;
        if (sim->letters.grab_active) rigid_world_grab_end(&sim->letters);

        int new_ids[HUD_MAX_TOUCHES];
        float new_gx[HUD_MAX_TOUCHES];
        float new_gy[HUD_MAX_TOUCHES];
        bool new_act[HUD_MAX_TOUCHES];
        memset(new_act, 0, sizeof(new_act));

        const int cnt = (touch_cnt > HUD_MAX_TOUCHES) ? HUD_MAX_TOUCHES : touch_cnt;
        const float min_dim = fminf((float)sim->nx, (float)sim->ny);
        const float stir_r = fmaxf(6.5f, min_dim * 0.145f);

        for (int t = 0; t < cnt; t++) {
            const int tid = GetTouchPointId(t);
            const Vector2 tp = GetTouchPosition(t);
            int tuc = -1, tur = -1;
            if (ascii_grid_screen_to_cell(ui_grid, tp, &tuc, &tur)) {
                if (hud->external_chrome) {
                    if (util_cell_in_rect(tuc, tur, hud->external_top_bar) ||
                        util_cell_in_rect(tuc, tur, hud->external_bot_bar)) {
                        continue;
                    }
                } else if (settings->sim_hud_toolbar && tur >= dock_top && tur <= dock_bot) {
                    continue;
                }
            }
            const float nx_t = (tp.x - canvas_grid->origin_x) / ((float)canvas_grid->cols * canvas_grid->cell_w);
            const float ny_t = (tp.y - canvas_grid->origin_y) / ((float)canvas_grid->rows * canvas_grid->cell_h);
            if (nx_t < 0.0f || nx_t > 1.0f || ny_t < 0.0f || ny_t > 1.0f) continue;

            const float tgx = nx_t * (float)sim->nx;
            const float tgy = ny_t * (float)sim->ny;
            new_ids[t] = tid;
            new_gx[t] = tgx;
            new_gy[t] = tgy;
            new_act[t] = true;

            float x0 = tgx, y0 = tgy;
            for (int prev = 0; prev < HUD_MAX_TOUCHES; prev++) {
                if (hud->touch_active[prev] && hud->touch_ids[prev] == tid) {
                    x0 = hud->touch_prev_gx[prev];
                    y0 = hud->touch_prev_gy[prev];
                    break;
                }
            }
            queue_pending_stir(hud, tid, x0, y0, tgx, tgy, dt, stir_r, 1.40f, 0.90f, true);
        }

        memcpy(hud->touch_ids, new_ids, sizeof(new_ids));
        memcpy(hud->touch_prev_gx, new_gx, sizeof(new_gx));
        memcpy(hud->touch_prev_gy, new_gy, sizeof(new_gy));
        memcpy(hud->touch_active, new_act, sizeof(new_act));
        hud->was_multi_touch = true;
        return;
    }

    if (hud->was_multi_touch) {
        memset(hud->touch_active, 0, sizeof(hud->touch_active));
        if (touch_cnt == 0 && !IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            hud->was_multi_touch = false;
        }
        hud->prev_mouse_valid = false;
        return;
    }

    const Vector2 mpos = GetMousePosition();
    int ui_mc = -1, ui_mr = -1;
    const bool on_ui_grid = ascii_grid_screen_to_cell(ui_grid, mpos, &ui_mc, &ui_mr);

    const float norm_x = (mpos.x - canvas_grid->origin_x) / ((float)canvas_grid->cols * canvas_grid->cell_w);
    const float norm_y = (mpos.y - canvas_grid->origin_y) / ((float)canvas_grid->rows * canvas_grid->cell_h);
    const float gx = norm_x * (float)sim->nx;
    const float gy = norm_y * (float)sim->ny;

    /* Extend top edge of compact touch dock slightly upward for forgiving thumb taps */
    const float dock_top_px = ui_grid->origin_y + ((float)dock_top - (hud_is_compact(ui_grid) ? 0.35f : 0.0f)) * ui_grid->cell_h;
    const bool in_dock_pad = (!hud->external_chrome && settings->sim_hud_toolbar && on_ui_grid &&
                              mpos.y >= dock_top_px && ui_mr <= dock_bot);
    const bool on_hud = (!hud->external_chrome && settings->sim_hud_toolbar && on_ui_grid &&
                         ((ui_mr >= dock_top && ui_mr <= dock_bot) || in_dock_pad));
    const bool mouse_on_canvas = (!on_hud && !hero_prompt_hovered &&
                                  norm_x >= 0.0f && norm_x <= 1.0f &&
                                  norm_y >= 0.0f && norm_y <= 1.0f);

    handle_letter_typing(hud, sim, gx, gy, mouse_on_canvas);
    handle_keyboard_shortcuts(hud, sim, settings, dt);

    if (!hud->external_chrome && on_ui_grid && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        const int click_row = (in_dock_pad && ui_mr < dock_top) ? dock_top : ui_mr;
        if (handle_toolbar_click(hud, sim, settings, ui_grid, ui_mc, click_row)) {
            hud->prev_mouse_valid = false;
            hud->dragging_grav_point = false;
            hud->dragging_pinned_letter = -1;
            rigid_world_grab_end(&sim->letters);
            return;
        }
    }

    if (on_hud || hero_prompt_hovered) {
        hud->prev_mouse_valid = false;
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            hud->dragging_grav_point = false;
            hud->dragging_pinned_letter = -1;
            rigid_world_grab_end(&sim->letters);
        }
        return;
    }

    const bool is_touch = platform_is_touch();
    const bool ldown_now = IsMouseButtonDown(MOUSE_BUTTON_LEFT);

    /* Update placement ghost preview (suppress stale hover ghosts on touch when finger is up) */
    if (mouse_on_canvas && (!is_touch || ldown_now) && !sim->letters.grab_active &&
        !hud->dragging_grav_point && hud->dragging_pinned_letter < 0) {
        if (hud->active_tool == SIM_TOOL_LETTER && rigid_world_pick(&sim->letters, gx, gy, 0.5f) < 0) {
            hud->preview.active = true;
            hud->preview.tool = SIM_TOOL_LETTER;
            hud->preview.gx = gx;
            hud->preview.gy = gy;
            hud->preview.letter_char = hud->letter_char;
            hud->preview.letter_scale = hud->letter_scale;
            hud->preview.letter_mode = hud->letter_mode;
            hud->preview.at_limit = (sim->letters.count >= FLUID_MAX_RIGID_LETTERS);
        } else if (hud->active_tool == SIM_TOOL_FLOW) {
            const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
            const AsimFlowNodeKind kind = shift
                ? ((hud->flow_kind == ASIM_FLOW_EMITTER) ? ASIM_FLOW_DRAIN : ASIM_FLOW_EMITTER)
                : hud->flow_kind;
            hud->preview.active = true;
            hud->preview.tool = SIM_TOOL_FLOW;
            hud->preview.gx = gx;
            hud->preview.gy = gy;
            hud->preview.flow_kind = kind;
            hud->preview.at_limit = (kind == ASIM_FLOW_EMITTER)
                ? (fluid_world_user_emitter_count(sim) >= FLUID_MAX_FLOW_EMITTERS)
                : (fluid_world_user_drain_count(sim) >= FLUID_MAX_FLOW_DRAINS);
        } else if (hud->active_tool == SIM_TOOL_GRAV) {
            const int hit = rigid_world_pick(&sim->letters, gx, gy, 1.2f);
            hud->preview.active = true;
            hud->preview.tool = SIM_TOOL_GRAV;
            hud->preview.gx = gx;
            hud->preview.gy = gy;
            hud->preview.grav_hover_letter = (hit >= 0);
            hud->preview.grav_hover_char = (hit >= 0) ? sim->letters.items[hit].ch : ' ';
            hud->preview.at_limit = false;
        }
    }

    const bool lpressed = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    const bool rpressed = IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
    const bool ldown = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    const bool rdown = IsMouseButtonDown(MOUSE_BUTTON_RIGHT);

    /* Release grabbed physics letter / gravity drag when LMB goes up */
    if (!ldown) {
        hud->dragging_grav_point = false;
        hud->dragging_pinned_letter = -1;
        if (sim->letters.grab_active) {
            rigid_world_grab_end(&sim->letters);
        }
    }

    /* Discrete press actions for grabbing, spawning letters, flow nodes & gravity point */
    const float touch_pad = (is_touch || hud->external_chrome) ? 2.4f : 0.0f;
    const float grab_rad = 1.2f + touch_pad;
    if (lpressed && mouse_on_canvas) {
        if (hud->active_tool == SIM_TOOL_STIR) {
            if (rigid_world_grab_begin_ex(&sim->letters, gx, gy, grab_rad)) {
                hud->prev_gx = gx;
                hud->prev_gy = gy;
                hud->prev_mouse_valid = true;
                return;
            }
        } else if (hud->active_tool == SIM_TOOL_LETTER) {
            const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
            if (!shift && rigid_world_grab_begin_ex(&sim->letters, gx, gy, grab_rad)) {
                hud->prev_gx = gx;
                hud->prev_gy = gy;
                hud->prev_mouse_valid = true;
                return;
            }
            const LetterBodyMode mode = shift ? LETTER_BODY_PIN : hud->letter_mode;
            if (rigid_world_spawn(&sim->letters, hud->letter_char, hud->letter_scale, mode,
                                  gx, gy, sim->nx, sim->ny, false, false) >= 0) {
                hud->type_cursor_valid = false;
                fluid_world_mark_solids_dirty(sim);
            } else {
                hud->limit_flash_timer = 1.25f;
            }
            return;
        } else if (hud->active_tool == SIM_TOOL_FLOW) {
            const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
            const AsimFlowNodeKind kind = shift
                ? ((hud->flow_kind == ASIM_FLOW_EMITTER) ? ASIM_FLOW_DRAIN : ASIM_FLOW_EMITTER)
                : hud->flow_kind;
            const int added = (kind == ASIM_FLOW_EMITTER)
                ? fluid_world_add_user_emitter(sim, gx, gy)
                : fluid_world_add_user_drain(sim, gx, gy);
            if (added < 0) {
                hud->limit_flash_timer = 1.25f;
            }
            return;
        } else if (hud->active_tool == SIM_TOOL_GRAV) {
            if (settings->sim_gravity == SIM_GRAV_ZERO) {
                settings->sim_gravity = SIM_GRAV_EARTH;
            }
            settings->sim_gravity_dir = SIM_GRAV_DIR_POINT;
            hud->settings_changed = true;

            const int hit = rigid_world_pick(&sim->letters, gx, gy, 1.2f + touch_pad);
            if (hit >= 0) {
                fluid_world_set_gravity_letter(sim, hit);
                if (sim->letters.items[hit].mode == LETTER_BODY_PIN) {
                    /* Drag pinned / static hero gravity letter smoothly without releasing it */
                    hud->dragging_pinned_letter = hit;
                } else {
                    rigid_world_grab_begin_ex(&sim->letters, gx, gy, grab_rad);
                }
            } else {
                fluid_world_set_gravity_point(sim, gx, gy);
                hud->dragging_grav_point = true;
            }
            hud->prev_gx = gx;
            hud->prev_gy = gy;
            hud->prev_mouse_valid = true;
            return;
        }
    }

    if (rpressed && mouse_on_canvas) {
        if (hud->active_tool == SIM_TOOL_LETTER) {
            const int hit = rigid_world_pick(&sim->letters, gx, gy, 1.4f);
            if (hit >= 0) {
                if (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)) {
                    rigid_world_toggle_pin(&sim->letters, hit);
                } else {
                    rigid_world_remove(&sim->letters, hit);
                }
                fluid_world_mark_solids_dirty(sim);
                return;
            }
        } else if (hud->active_tool == SIM_TOOL_FLOW) {
            if (asim_remove_flow_node_near(sim->sim, gx, gy, (float)sim->ny * 0.08f, 0)) {
                return;
            }
        } else if (hud->active_tool == SIM_TOOL_GRAV) {
            const int hit = rigid_world_pick(&sim->letters, gx, gy, 1.2f);
            if (hit >= 0) {
                rigid_world_toggle_pin(&sim->letters, hit);
                fluid_world_mark_solids_dirty(sim);
                return;
            }
            if (settings->sim_gravity_dir == SIM_GRAV_DIR_POINT) {
                settings->sim_gravity_dir = SIM_GRAV_DIR_BOTTOM;
                hud->settings_changed = true;
                return;
            }
        } else if (hud->active_tool == SIM_TOOL_STIR) {
            const int hit = rigid_world_pick(&sim->letters, gx, gy, 1.0f);
            if (hit >= 0) {
                rigid_world_toggle_pin(&sim->letters, hit);
                fluid_world_mark_solids_dirty(sim);
                return;
            }
        }
    }

    /* Continue dragging gravity point, pinned gravity letter, or grabbed dynamic letter */
    if (ldown && hud->dragging_grav_point) {
        fluid_world_set_gravity_point(sim, gx, gy);
        hud->prev_gx = gx;
        hud->prev_gy = gy;
        hud->prev_mouse_valid = true;
        return;
    }
    if (ldown && hud->dragging_pinned_letter >= 0) {
        if (rigid_world_move_pinned(&sim->letters, hud->dragging_pinned_letter,
                                    gx, gy, sim->nx, sim->ny)) {
            fluid_world_set_gravity_letter(sim, hud->dragging_pinned_letter);
            fluid_world_mark_solids_dirty(sim);
        }
        hud->prev_gx = gx;
        hud->prev_gy = gy;
        hud->prev_mouse_valid = true;
        return;
    }
    if (sim->letters.grab_active && ldown) {
        rigid_world_grab_move(&sim->letters, gx, gy);
        hud->prev_gx = gx;
        hud->prev_gy = gy;
        hud->prev_mouse_valid = true;
        return;
    }

    if (!mouse_on_canvas || (!ldown && !rdown)) {
        hud->prev_mouse_valid = false;
        return;
    }

    if (rdown && hud->active_tool != SIM_TOOL_LETTER &&
        hud->active_tool != SIM_TOOL_FLOW && hud->active_tool != SIM_TOOL_GRAV) {
        const bool erase = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        const float radius = (float)sim->ny * 0.032f;
        if (hud->prev_mouse_valid) {
            const float dist = hypotf(gx - hud->prev_gx, gy - hud->prev_gy);
            const int steps = util_clamp_int((int)ceilf(dist / fmaxf(radius * 0.4f, 0.5f)), 1, 24);
            for (int s = 1; s <= steps; s++) {
                const float t = (float)s / (float)steps;
                asim_paint_wall(sim->sim,
                                     hud->prev_gx + (gx - hud->prev_gx) * t,
                                     hud->prev_gy + (gy - hud->prev_gy) * t,
                                     radius, erase);
            }
        } else {
            asim_paint_wall(sim->sim, gx, gy, radius, erase);
        }
    } else if (ldown) {
        const float min_dim = fminf((float)sim->nx, (float)sim->ny);
        const bool touch_active = (is_touch || touch_cnt > 0);
        if (hud->active_tool == SIM_TOOL_STIR) {
            const float r = touch_active
                ? fmaxf(6.5f, min_dim * 0.145f)
                : fmaxf(5.0f, min_dim * 0.105f);
            const float gain = touch_active ? 1.40f : 1.00f;
            const float strength = touch_active ? 0.90f : 0.78f;
            const float sx0 = hud->prev_mouse_valid ? hud->prev_gx : gx;
            const float sy0 = hud->prev_mouse_valid ? hud->prev_gy : gy;
            queue_pending_stir(hud, -1, sx0, sy0, gx, gy, dt, r, gain, strength, touch_active);
        } else if (hud->active_tool == SIM_TOOL_WALL) {
            const float radius = fmaxf(1.8f, min_dim * 0.036f);
            if (hud->prev_mouse_valid) {
                const float dist = hypotf(gx - hud->prev_gx, gy - hud->prev_gy);
                const int steps = util_clamp_int((int)ceilf(dist / fmaxf(radius * 0.4f, 0.5f)), 1, 24);
                for (int s = 1; s <= steps; s++) {
                    const float t = (float)s / (float)steps;
                    asim_paint_wall(sim->sim,
                                         hud->prev_gx + (gx - hud->prev_gx) * t,
                                         hud->prev_gy + (gy - hud->prev_gy) * t,
                                         radius, false);
                }
            } else {
                asim_paint_wall(sim->sim, gx, gy, radius, false);
            }
        } else if (hud->active_tool == SIM_TOOL_ERASE) {
            const float radius = fmaxf(2.2f, min_dim * 0.044f);
            const float flow_r = fmaxf(4.0f, min_dim * 0.08f);
            if (hud->prev_mouse_valid) {
                const float dist = hypotf(gx - hud->prev_gx, gy - hud->prev_gy);
                const int steps = util_clamp_int((int)ceilf(dist / fmaxf(radius * 0.4f, 0.5f)), 1, 24);
                for (int s = 1; s <= steps; s++) {
                    const float t = (float)s / (float)steps;
                    const float sx = hud->prev_gx + (gx - hud->prev_gx) * t;
                    const float sy = hud->prev_gy + (gy - hud->prev_gy) * t;
                    asim_paint_wall(sim->sim, sx, sy, radius, true);
                    const int hit = rigid_world_pick(&sim->letters, sx, sy, 1.2f + touch_pad);
                    if (hit >= 0) {
                        rigid_world_remove(&sim->letters, hit);
                        fluid_world_mark_solids_dirty(sim);
                    }
                    asim_remove_flow_node_near(sim->sim, sx, sy, flow_r, 0);
                }
            } else {
                asim_paint_wall(sim->sim, gx, gy, radius, true);
                const int hit = rigid_world_pick(&sim->letters, gx, gy, 1.2f + touch_pad);
                if (hit >= 0) {
                    rigid_world_remove(&sim->letters, hit);
                    fluid_world_mark_solids_dirty(sim);
                }
                asim_remove_flow_node_near(sim->sim, gx, gy, flow_r, 0);
            }
        } else if (hud->active_tool == SIM_TOOL_POUR) {
            const float sx0 = hud->prev_mouse_valid ? hud->prev_gx : gx;
            const float sy0 = hud->prev_mouse_valid ? hud->prev_gy : gy;
            queue_pending_pour(hud, sx0, sy0, gx, gy, dt);
        }
    }

    hud->prev_gx = gx;
    hud->prev_gy = gy;
    hud->prev_mouse_valid = true;
}

static bool is_hud_button_active(const FluidHudState *hud, const AppSettings *settings,
                                 const HudButton *btn)
{
    if (btn->kind == 0) return ((int)hud->active_tool == btn->id);
    if (btn->kind == 1) return (settings->sim_gravity == SIM_GRAV_ZERO);
    if (btn->kind == 2) return ((int)settings->sim_preset == btn->id);
    if (btn->kind == 6) {
        return (settings->sim_gravity != SIM_GRAV_ZERO &&
                (int)settings->sim_gravity_dir == btn->id);
    }
    if (btn->kind == 7) {
        return (settings->sim_gravity == SIM_GRAV_ZERO ||
                settings->sim_gravity_dir != SIM_GRAV_DIR_BOTTOM);
    }
    if (btn->kind == 10) return settings->sim_paused;
    if (btn->kind == 3 || btn->kind == 4 || btn->kind == 5) return true;
    return false;
}

static int draw_button_row(AsciiGrid *grid, int y, int start_x, int gap, int max_x,
                           const HudButton *btns, int btn_count,
                           const FluidHudState *hud, const AppSettings *settings,
                           const ThemePalette *palette, const GlyphSet *glyphs, Color bar_bg)
{
    int x = start_x;
    for (int i = 0; i < btn_count; i++) {
        if (btns[i].sep_before) {
            if (x + 2 >= max_x) break;
            ascii_grid_set(grid, x, y, glyphs->v, palette->text_muted, bar_bg, CELL_FLAG_NONE);
            x += 2;
        }
        const int w = GetCodepointCount(btns[i].label);
        if (x + w > max_x) break;

        const bool active = is_hud_button_active(hud, settings, &btns[i]);
        const Color fg = active ? palette->accent_text : palette->text_primary;
        const Color bg = active ? palette->accent : bar_bg;
        ascii_grid_put_str(grid, x, y, btns[i].label, fg, bg, CELL_FLAG_NONE);
        x += w + gap;
    }
    return x;
}

void fluid_hud_draw(FluidHudState *hud, AsciiGrid *grid, const FluidWorld *sim,
                    const AppSettings *settings, const ThemePalette *palette,
                    const GlyphSet *glyphs, int current_fps, double rend_ms,
                    bool using_gpu_solver)
{
    if (!hud || !grid || !sim || !settings || !palette || !glyphs) return;
    if (!settings->sim_hud_toolbar || grid->rows < 2) return;

    if (hud->smoothed_sim_ms <= 0.001) {
        hud->smoothed_sim_ms = sim->last_step_ms;
    } else {
        hud->smoothed_sim_ms = hud->smoothed_sim_ms * 0.90 + sim->last_step_ms * 0.10;
    }
    if (hud->smoothed_rend_ms <= 0.001) {
        hud->smoothed_rend_ms = rend_ms;
    } else {
        hud->smoothed_rend_ms = hud->smoothed_rend_ms * 0.90 + rend_ms * 0.10;
    }

    const int top_y = hud_top_row(grid);
    const int base_y = hud_base_row(grid);
    Color bar_bg = palette->panel_bg;
    bar_bg.a = 240;

    const int obj_cnt = sim->letters.count;
    const int em_cnt = fluid_world_user_emitter_count(sim);
    const int dr_cnt = fluid_world_user_drain_count(sim);

    const TiltSensorState tilt_st = (settings->sim_gravity_dir == SIM_GRAV_DIR_TILT)
        ? platform_get_tilt_gravity(NULL, NULL) : TILT_SENSOR_OFF;

    /* Compact 2-row touch dock for mobile / narrow viewports (< 96 cols) */
    if (hud_is_compact(grid) && top_y != base_y) {
        ascii_grid_fill_rect(grid, 0, top_y, grid->cols, 2, ' ', palette->text_muted, bar_bg, CELL_FLAG_NONE);

        const bool tiny = (grid->cols < 58);
        const int start_x = tiny ? 0 : 1;
        const int gap = tiny ? 0 : 1;

        HudButton row1[24];
        const int r1_cnt = build_compact_row1(hud, settings, grid->cols, row1, 24);
        draw_button_row(grid, top_y, start_x, gap, grid->cols, row1, r1_cnt,
                        hud, settings, palette, glyphs, bar_bg);

        char stats[64];
        bool alert = false;
        if (hud->limit_flash_timer > 0.0f) {
            snprintf(stats, sizeof(stats), " LIMIT %d/%d ", obj_cnt, FLUID_MAX_RIGID_LETTERS);
            alert = true;
        } else if (settings->sim_gravity_dir == SIM_GRAV_DIR_TILT &&
                   (tilt_st == TILT_SENSOR_UNAVAILABLE || tilt_st == TILT_SENSOR_DENIED) &&
                   hud->tilt_notice_timer > 0.0f) {
            snprintf(stats, sizeof(stats), "%s",
                     (tilt_st == TILT_SENSOR_DENIED) ? " TILT DEN " : " TILT N/A ");
            alert = true;
        } else if (tiny) {
            snprintf(stats, sizeof(stats), " %2dF %s ", current_fps, using_gpu_solver ? "GPU" : "CPU");
        } else {
            snprintf(stats, sizeof(stats), " %3d FPS | %s ", current_fps, using_gpu_solver ? "GPU" : "CPU");
        }

        const int sw = GetCodepointCount(stats);
        const int max_left_x = grid->cols - sw;
        hud->last_bar_max_x = max_left_x;
        HudButton row2[24];
        const int r2_cnt = build_compact_row2(hud, sim, settings, grid->cols, row2, 24);
        const int end_x = draw_button_row(grid, base_y, start_x, gap, max_left_x, row2, r2_cnt,
                                          hud, settings, palette, glyphs, bar_bg);

        const int sx = grid->cols - sw;
        if (sx >= end_x) {
            const Color s_bg = alert ? (Color){ 210, 65, 65, 255 } : palette->accent;
            const Color s_fg = alert ? (Color){ 255, 255, 255, 255 } : palette->accent_text;
            ascii_grid_put_str(grid, sx, base_y, stats, s_fg, s_bg, CELL_FLAG_NONE);
        }
        return;
    }

    /* Full single-row desktop toolbar (>= 96 cols) */
    const int y = base_y;
    ascii_grid_fill_rect(grid, 0, y, grid->cols, 1, ' ', palette->text_muted, bar_bg, CELL_FLAG_NONE);

    char stats[160];
    bool alert = false;
    if (hud->limit_flash_timer > 0.0f) {
        snprintf(stats, sizeof(stats), " LIMIT REACHED | OBJ:%d/%d | FLOW:%d/%d+%d/%d ",
                 obj_cnt, FLUID_MAX_RIGID_LETTERS,
                 em_cnt, FLUID_MAX_FLOW_EMITTERS,
                 dr_cnt, FLUID_MAX_FLOW_DRAINS);
        alert = true;
    } else if (settings->sim_gravity_dir == SIM_GRAV_DIR_TILT &&
               (tilt_st == TILT_SENSOR_UNAVAILABLE || tilt_st == TILT_SENSOR_DENIED) &&
               hud->tilt_notice_timer > 0.0f) {
        snprintf(stats, sizeof(stats), "%s",
                 (tilt_st == TILT_SENSOR_DENIED) ? " TILT PERMISSION DENIED " : " TILT SENSOR UNAVAILABLE ");
        alert = true;
    } else if (platform_is_web()) {
        if (using_gpu_solver) {
            snprintf(stats, sizeof(stats), " %3d FPS | %.1fms | GPU %dx%d | OBJ:%d/%d | [B:%s]%s ",
                     current_fps,
                     hud->smoothed_sim_ms,
                     sim->nx, sim->ny,
                     obj_cnt, FLUID_MAX_RIGID_LETTERS,
                     sim_palette_name(settings->sim_palette),
                     settings->sim_paused ? " [PAUSED]" : "");
        } else {
            snprintf(stats, sizeof(stats), " %3d FPS | %.1fms | %.1fk P | OBJ:%d/%d | [B:%s]%s ",
                     current_fps,
                     hud->smoothed_sim_ms,
                     (double)asim_view(sim->sim).num_particles / 1000.0,
                     obj_cnt, FLUID_MAX_RIGID_LETTERS,
                     sim_palette_name(settings->sim_palette),
                     settings->sim_paused ? " [PAUSED]" : "");
        }
    } else {
        char pace_lbl[16];
        if (!IsWindowFocused() && hud->frame_pace != FRAME_PACE_UNCAP) {
            snprintf(pace_lbl, sizeof(pace_lbl), "BG:30");
        } else if (hud->frame_pace == FRAME_PACE_MATCH_HZ) {
            snprintf(pace_lbl, sizeof(pace_lbl), "%dHZ", platform_get_monitor_hz());
        } else if (hud->frame_pace == FRAME_PACE_UNCAP) {
            snprintf(pace_lbl, sizeof(pace_lbl), "UNCAP");
        } else {
            snprintf(pace_lbl, sizeof(pace_lbl), "VSYNC");
        }
        if (using_gpu_solver) {
            snprintf(stats, sizeof(stats), " %3d FPS | %.1fms | GPU %dx%d | OBJ:%d/%d | [F:%s]%s ",
                     current_fps,
                     hud->smoothed_sim_ms,
                     sim->nx, sim->ny,
                     obj_cnt, FLUID_MAX_RIGID_LETTERS,
                     pace_lbl,
                     settings->sim_paused ? " [PAUSED]" : "");
        } else {
            snprintf(stats, sizeof(stats), " %3d FPS | %.1fms | %.1fk P | OBJ:%d/%d | [F:%s]%s ",
                     current_fps,
                     hud->smoothed_sim_ms,
                     (double)asim_view(sim->sim).num_particles / 1000.0,
                     obj_cnt, FLUID_MAX_RIGID_LETTERS,
                     pace_lbl,
                     settings->sim_paused ? " [PAUSED]" : "");
        }
    }

    const int sw = GetCodepointCount(stats);
    const int max_left_x = grid->cols - sw - 2;
    hud->last_bar_max_x = max_left_x;

    HudButton btns[24];
    const int btn_count = build_hud_buttons(hud, sim, settings, btns, 24);
    const int x = draw_button_row(grid, y, 1, 1, max_left_x, btns, btn_count,
                                  hud, settings, palette, glyphs, bar_bg);

    const int sx = grid->cols - sw;
    if (sx > x) {
        const Color s_bg = alert ? (Color){ 210, 65, 65, 255 } : palette->accent;
        const Color s_fg = alert ? (Color){ 255, 255, 255, 255 } : palette->accent_text;
        ascii_grid_put_str(grid, sx, y, stats, s_fg, s_bg, CELL_FLAG_NONE);
    }
}
