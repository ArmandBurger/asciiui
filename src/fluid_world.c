#include "fluid_world.h"

#include <math.h>
#include <string.h>

void fluid_world_compute_dims(SimQuality quality, float aspect,
                              int *out_nx, int *out_ny, int *out_max_particles)
{
    int base_nx = 192, base_ny = 96, max_p = 28000;
    sim_quality_dims(quality, &base_nx, &base_ny, &max_p);

    int nx = base_nx, ny = base_ny;
    asim_compute_dims_for_aspect(base_nx, base_ny, aspect, &nx, &ny);

    if (out_nx) *out_nx = nx;
    if (out_ny) *out_ny = ny;
    if (out_max_particles) *out_max_particles = max_p;
}

bool fluid_world_init_aspect(FluidWorld *w, SimQuality quality, float aspect)
{
    if (!w) return false;
    memset(w, 0, sizeof(*w));

    int nx = 0, ny = 0, max_p = 0;
    fluid_world_compute_dims(quality, aspect, &nx, &ny, &max_p);

    AsimConfig cfg = asim_config_default(nx, ny);
    cfg.max_particles = max_p;
    w->sim = asim_create(&cfg);
    if (!w->sim) return false;

    w->nx = nx;
    w->ny = ny;
    w->logo_obstacle_enabled = true;
    w->gravity_tilt_x = 0.0f;
    w->gravity_tilt_y = 1.0f;
    w->grav_point_x = (float)nx * 0.5f;
    w->grav_point_y = (float)ny * 0.5f;
    w->grav_letter_idx = -1;
    rigid_world_init(&w->letters);
    return true;
}

bool fluid_world_init(FluidWorld *w, SimQuality quality)
{
    return fluid_world_init_aspect(w, quality, 2.0f);
}

void fluid_world_free(FluidWorld *w)
{
    if (!w) return;
    asim_destroy(w->sim);
    memset(w, 0, sizeof(*w));
}

bool fluid_world_reconfigure_aspect(FluidWorld *w, SimQuality quality, SimPreset preset, float aspect)
{
    const bool logo_en = w->logo_obstacle_enabled;
    fluid_world_free(w);
    if (!fluid_world_init_aspect(w, quality, aspect)) return false;
    w->logo_obstacle_enabled = logo_en;
    fluid_world_load_preset(w, preset);
    return true;
}

void fluid_world_set_logo_enabled(FluidWorld *w, bool enabled)
{
    if (!w) return;
    if (w->logo_obstacle_enabled != enabled) {
        w->logo_obstacle_enabled = enabled;
        asim_mark_solids_dirty(w->sim);
    }
}

void fluid_world_mark_solids_dirty(FluidWorld *w)
{
    if (!w) return;
    w->letters.geometry_dirty = true;
    asim_mark_solids_dirty(w->sim);
}

bool fluid_world_sync_letters(FluidWorld *w)
{
    if (!w || !w->sim) return false;
    bool changed = false;
    if (w->letters.geometry_dirty) {
        AsimDynamicSolids ds = asim_begin_dynamic_solids(w->sim, false);
        rigid_world_rasterize_sdf(&w->letters, ds.nx, ds.ny, ds.sdf, ds.vx, ds.vy);
        asim_end_dynamic_solids(w->sim, true);
        w->letters.geometry_dirty = false;
        changed = true;
    }
    if (asim_sync_solids(w->sim)) {
        changed = true;
    }
    return changed;
}

void fluid_world_clear_all_objects(FluidWorld *w)
{
    if (!w || !w->sim) return;
    asim_clear_walls(w->sim);
    asim_clear_flow_nodes(w->sim, -1);
    rigid_world_clear(&w->letters);
    w->grav_letter_idx = -1;
    asim_begin_dynamic_solids(w->sim, true);
    asim_end_dynamic_solids(w->sim, true);
    asim_wake_all(w->sim);
}

int fluid_world_user_emitter_count(const FluidWorld *w)
{
    return (w && w->sim) ? asim_emitter_count(w->sim, 0) : 0;
}

int fluid_world_user_drain_count(const FluidWorld *w)
{
    return (w && w->sim) ? asim_drain_count(w->sim) : 0;
}

int fluid_world_add_user_emitter(FluidWorld *w, float gx, float gy)
{
    if (!w || !w->sim) return -1;
    if (asim_emitter_count(w->sim, 0) >= FLUID_MAX_FLOW_EMITTERS) return -1;
    return asim_add_emitter(w->sim, gx, gy);
}

int fluid_world_add_user_drain(FluidWorld *w, float gx, float gy)
{
    if (!w || !w->sim) return -1;
    if (asim_drain_count(w->sim) >= FLUID_MAX_FLOW_DRAINS) return -1;
    return asim_add_drain(w->sim, gx, gy);
}

void fluid_world_set_gravity_point(FluidWorld *w, float gx, float gy)
{
    if (!w || !w->sim) return;
    w->grav_letter_idx = -1;
    w->grav_point_x = asim_clampf(gx, 2.0f, (float)w->nx - 2.0f);
    w->grav_point_y = asim_clampf(gy, 2.0f, (float)w->ny - 2.0f);
    asim_wake_all(w->sim);
}

void fluid_world_set_gravity_letter(FluidWorld *w, int letter_idx)
{
    if (!w || !w->sim) return;
    if (letter_idx >= 0 && letter_idx < FLUID_MAX_RIGID_LETTERS &&
        w->letters.items[letter_idx].active) {
        w->grav_letter_idx = letter_idx;
        w->grav_point_x = w->letters.items[letter_idx].x;
        w->grav_point_y = w->letters.items[letter_idx].y;
    } else {
        w->grav_letter_idx = -1;
    }
    asim_wake_all(w->sim);
}

void fluid_world_clear_gravity_letter(FluidWorld *w)
{
    if (!w || !w->sim) return;
    w->grav_letter_idx = -1;
    asim_wake_all(w->sim);
}

void fluid_world_build_step_params(FluidWorld *w, const AppSettings *settings,
                                   AsimStepParams *out_params)
{
    if (!w || !settings || !out_params) return;

    if (w->grav_letter_idx >= 0) {
        if (w->grav_letter_idx < FLUID_MAX_RIGID_LETTERS &&
            w->letters.items[w->grav_letter_idx].active) {
            w->grav_point_x = w->letters.items[w->grav_letter_idx].x;
            w->grav_point_y = w->letters.items[w->grav_letter_idx].y;
        } else {
            w->grav_letter_idx = -1;
        }
    }

    float g_mag = 56.0f * ((float)w->ny / 96.0f);
    if (settings->sim_gravity == SIM_GRAV_ZERO) g_mag = 0.0f;
    else if (settings->sim_gravity == SIM_GRAV_LOW) g_mag *= 0.4f;
    else if (settings->sim_gravity == SIM_GRAV_HIGH) g_mag *= 1.8f;

    memset(out_params, 0, sizeof(*out_params));
    out_params->viscosity = (float)settings->sim_viscosity / 100.0f;
    out_params->emitter_flow = (float)settings->sim_spigot_flow / 100.0f;
    out_params->compute_vorticity = (settings->sim_viz == SIM_VIZ_VORTICITY_PRESS);
    out_params->allow_sleep = (settings->sim_gravity != SIM_GRAV_ZERO &&
                               settings->sim_gravity_dir != SIM_GRAV_DIR_POINT &&
                               settings->sim_gravity_dir != SIM_GRAV_DIR_TILT);

    AsimGravityField *g = &out_params->gravity;
    g->anchor_id = -1;

    switch (settings->sim_gravity_dir) {
        case SIM_GRAV_DIR_TOP:
            w->gravity_tilt_x = 0.0f;
            w->gravity_tilt_y = -1.0f;
            g->gx = 0.0f;
            g->gy = -g_mag;
            break;
        case SIM_GRAV_DIR_LEFT:
            w->gravity_tilt_x = -1.0f;
            w->gravity_tilt_y = 0.0f;
            g->gx = -g_mag;
            g->gy = 0.0f;
            break;
        case SIM_GRAV_DIR_RIGHT:
            w->gravity_tilt_x = 1.0f;
            w->gravity_tilt_y = 0.0f;
            g->gx = g_mag;
            g->gy = 0.0f;
            break;
        case SIM_GRAV_DIR_TILT: {
            float tx = asim_clampf(w->gravity_tilt_x, -1.0f, 1.0f);
            float ty = asim_clampf(w->gravity_tilt_y, -1.0f, 1.0f);
            const float len = sqrtf(tx * tx + ty * ty);
            if (len < 0.05f) {
                tx = 0.0f;
                ty = 1.0f;
            } else if (len > 1.0f) {
                tx /= len;
                ty /= len;
            }
            g->gx = tx * g_mag;
            g->gy = ty * g_mag;
            break;
        }
        case SIM_GRAV_DIR_POINT: {
            g->is_point = true;
            g->point_x = w->grav_point_x;
            g->point_y = w->grav_point_y;
            g->mag = g_mag;
            float soft_r = fmaxf(2.5f, (float)w->ny * 0.045f);
            if (w->grav_letter_idx >= 0) {
                const RigidLetter *anchor = &w->letters.items[w->grav_letter_idx];
                soft_r = fmaxf(soft_r, anchor->bound_r * 0.55f);
                g->anchor_id = w->grav_letter_idx;
            }
            g->soft_r = soft_r;
            break;
        }
        case SIM_GRAV_DIR_BOTTOM:
        default:
            w->gravity_tilt_x = 0.0f;
            w->gravity_tilt_y = 1.0f;
            g->gx = 0.0f;
            g->gy = g_mag;
            break;
    }
}

void fluid_world_load_preset(FluidWorld *w, SimPreset preset)
{
    if (!w || !w->sim) return;

    asim_reset(w->sim);
    rigid_world_clear(&w->letters);
    w->gravity_tilt_x = 0.0f;
    w->gravity_tilt_y = 1.0f;
    w->grav_point_x = (float)w->nx * 0.5f;
    w->grav_point_y = (float)w->ny * 0.5f;
    w->grav_letter_idx = -1;

    const float nx = (float)w->nx;
    const float ny = (float)w->ny;
    const float res_scale = fmaxf(0.55f, fmaxf(nx, ny) / 192.0f);

    /* 1. Spawn ASCIIUI rigid letters & emitters BEFORE filling water */
    switch (preset) {
        case SIM_PRESET_FLOATING_LOGO:
            if (w->logo_obstacle_enabled) {
                rigid_world_spawn_word(&w->letters, "ASCIIUI", 2, LETTER_BODY_PIN,
                                       nx * 0.50f, ny * 0.49f, w->nx, w->ny, true, false);
            }
            break;

        case SIM_PRESET_LOGO_COLLAPSE:
            if (w->logo_obstacle_enabled) {
                rigid_world_spawn_word(&w->letters, "ASCIIUI", 2, LETTER_BODY_FLOAT,
                                       nx * 0.50f, ny * 0.19f, w->nx, w->ny, true, false);
            }
            break;

        case SIM_PRESET_GLYPH_PACHINKO: {
            const bool portrait = (nx < ny * 1.05f);
            if (portrait) {
                static const char k_pegs_top_p[3] = { '+', 'O', '+' };
                static const char k_pegs_mid_p[2] = { '/', '\\' };
                for (int i = 0; i < 3; i++) {
                    rigid_world_spawn(&w->letters, k_pegs_top_p[i], 1, LETTER_BODY_PIN,
                                      nx * (0.24f + 0.26f * (float)i), ny * 0.36f,
                                      w->nx, w->ny, false, false);
                }
                for (int i = 0; i < 2; i++) {
                    rigid_world_spawn(&w->letters, k_pegs_mid_p[i], 1, LETTER_BODY_PIN,
                                      nx * (0.34f + 0.32f * (float)i), ny * 0.56f,
                                      w->nx, w->ny, false, false);
                }
            } else {
                static const char k_pegs_top[4] = { '+', 'O', 'O', '+' };
                static const char k_pegs_mid[3] = { '/', '+', '\\' };
                for (int i = 0; i < 4; i++) {
                    rigid_world_spawn(&w->letters, k_pegs_top[i], 1, LETTER_BODY_PIN,
                                      nx * (0.20f + 0.20f * (float)i), ny * 0.34f,
                                      w->nx, w->ny, false, false);
                }
                for (int i = 0; i < 3; i++) {
                    rigid_world_spawn(&w->letters, k_pegs_mid[i], 1, LETTER_BODY_PIN,
                                      nx * (0.30f + 0.20f * (float)i), ny * 0.56f,
                                      w->nx, w->ny, false, false);
                }
            }
            fluid_world_add_user_emitter(w, nx * 0.34f, ny * 0.08f);
            fluid_world_add_user_emitter(w, nx * 0.66f, ny * 0.08f);
            rigid_world_spawn_word(&w->letters, portrait ? "UI" : "ASCII", 1, LETTER_BODY_FLOAT,
                                   nx * 0.50f, ny * 0.18f, w->nx, w->ny, false, false);
            break;
        }

        case SIM_PRESET_DAM_BREAK:
            if (w->logo_obstacle_enabled) {
                const bool portrait = (nx < ny * 1.05f);
                rigid_world_spawn_word(&w->letters, portrait ? "W" : "WAVE", 2, LETTER_BODY_FLOAT,
                                       nx * 0.68f, ny * 0.68f, w->nx, w->ny, false, false);
            }
            break;

        case SIM_PRESET_LOGO_WATERFALL:
            if (w->logo_obstacle_enabled) {
                rigid_world_spawn_word(&w->letters, "ASCIIUI", 2, LETTER_BODY_PIN,
                                       nx * 0.50f, ny * 0.48f, w->nx, w->ny, true, false);
            }
            asim_add_emitter_ex(w->sim, nx * 0.50f, 2.6f + 1.0f * res_scale,
                                0.0f, 30.0f * res_scale,
                                2.4f * res_scale, 1.50f, 0.0f, 1);
            break;

        case SIM_PRESET_TWIN_JETS: {
            if (w->logo_obstacle_enabled) {
                rigid_world_spawn_word(&w->letters, "XOX", 2, LETTER_BODY_FLOAT,
                                       nx * 0.50f, ny * 0.48f, w->nx, w->ny, false, false);
            }
            const float ey = ny * 0.38f;
            const float margin = 2.6f + 1.2f * res_scale;
            asim_add_emitter_ex(w->sim, margin, ey,
                                48.0f * res_scale, -4.0f * res_scale,
                                2.0f * res_scale, 0.90f, 0.0f, 1);
            asim_add_emitter_ex(w->sim, nx - margin, ey,
                                -48.0f * res_scale, -4.0f * res_scale,
                                2.0f * res_scale, 0.90f, 0.0f, 1);
            break;
        }

        case SIM_PRESET_SLOSHING_TANK:
            if (w->logo_obstacle_enabled) {
                rigid_world_spawn_word(&w->letters, "ASCIIUI", 2, LETTER_BODY_FLOAT,
                                       nx * 0.50f, ny * 0.52f, w->nx, w->ny, true, false);
            }
            break;

        default:
            break;
    }

    w->letters.geometry_dirty = true;
    fluid_world_sync_letters(w);

    /* 2. Fill water volumes using asciiui_sim composable primitives */
    switch (preset) {
        case SIM_PRESET_FLOATING_LOGO:
            asim_fill_rect(w->sim, 2.0f, ny * 0.51f, nx - 2.0f, ny - 2.0f, 0.0f, 0.0f);
            break;

        case SIM_PRESET_LOGO_COLLAPSE:
            asim_fill_rect(w->sim, 2.0f, ny * 0.54f, nx - 2.0f, ny - 2.0f, 0.0f, 0.0f);
            break;

        case SIM_PRESET_GLYPH_PACHINKO:
            asim_fill_rect(w->sim, 2.0f, ny * 0.84f, nx - 2.0f, ny - 2.0f, 0.0f, 0.0f);
            asim_fill_rect(w->sim, nx * 0.30f, ny * 0.10f, nx * 0.40f, ny * 0.20f, 0.0f, 14.0f);
            asim_fill_rect(w->sim, nx * 0.60f, ny * 0.10f, nx * 0.70f, ny * 0.20f, 0.0f, 14.0f);
            break;

        case SIM_PRESET_DAM_BREAK:
            asim_fill_rect(w->sim, 2.0f, ny * 0.22f, nx * 0.34f, ny - 2.0f, 6.0f, 0.0f);
            break;

        case SIM_PRESET_LOGO_WATERFALL:
            asim_fill_rect(w->sim, 2.0f, ny * 0.84f, nx - 2.0f, ny - 2.0f, 0.0f, 0.0f);
            asim_fill_rect(w->sim, nx * 0.44f, 3.0f, nx * 0.56f, ny * 0.22f, 0.0f, 18.0f);
            break;

        case SIM_PRESET_TWIN_JETS:
            asim_fill_rect(w->sim, 2.0f, ny * 0.84f, nx - 2.0f, ny - 2.0f, 0.0f, 0.0f);
            asim_fill_rect(w->sim, 4.0f, ny * 0.34f, nx * 0.16f, ny * 0.44f, 44.0f, -6.0f);
            asim_fill_rect(w->sim, nx * 0.84f, ny * 0.34f, nx - 4.0f, ny * 0.44f, -44.0f, -6.0f);
            break;

        case SIM_PRESET_SLOSHING_TANK: {
            const int j_start = asim_clampi((int)(ny * 0.38f), 2, w->ny - 2);
            for (int j = j_start; j < w->ny - 2; j++) {
                for (int i = 2; i < w->nx - 2; i++) {
                    const float t = (float)i / nx;
                    const float surface = ny * (0.56f + 0.16f * cosf(t * 3.14159265f));
                    if ((float)j + 0.5f >= surface) {
                        asim_fill_rect(w->sim, (float)i, (float)j, (float)(i + 1), (float)(j + 1),
                                       12.0f * sinf(t * 3.14159265f), 0.0f);
                    }
                }
            }
            break;
        }

        default:
            break;
    }
}

void fluid_world_step_cpu(FluidWorld *w, const AppSettings *settings, float dt)
{
    if (!w || !w->sim || !settings || dt <= 0.0f) return;

    AsimStepParams params;
    fluid_world_build_step_params(w, settings, &params);

    /* Step dynamic rigid letters against current fluid fields */
    bool letters_moved = false;
    if (w->letters.count > 0) {
        AsimView v = asim_view(w->sim);
        AsimDynamicSolids ds = asim_begin_dynamic_solids(w->sim, false);
        letters_moved = rigid_world_step(&w->letters, v.nx, v.ny,
                                         v.density, v.u, v.v,
                                         v.solid_sdf, v.user_wall_sdf,
                                         ds.impact_foam,
                                         &params.gravity, dt);
        if (w->grav_letter_idx >= 0 && w->letters.items[w->grav_letter_idx].active) {
            w->grav_point_x = w->letters.items[w->grav_letter_idx].x;
            w->grav_point_y = w->letters.items[w->grav_letter_idx].y;
            params.gravity.point_x = w->grav_point_x;
            params.gravity.point_y = w->grav_point_y;
        }
    }

    if (letters_moved || w->letters.geometry_dirty) {
        AsimDynamicSolids ds = asim_begin_dynamic_solids(w->sim, false);
        rigid_world_rasterize_sdf(&w->letters, ds.nx, ds.ny, ds.sdf, ds.vx, ds.vy);
        asim_end_dynamic_solids(w->sim, true);
        w->letters.geometry_dirty = false;
        for (int bi = 0; bi < FLUID_MAX_RIGID_LETTERS; bi++) {
            const RigidLetter *b = &w->letters.items[bi];
            if (!b->active) continue;
            if (b->mode != LETTER_BODY_PIN ||
                (w->letters.grab_active && w->letters.grabbed_idx == bi)) {
                const float r = b->bound_r + 2.5f;
                asim_wake_region(w->sim, b->x - r, b->y - r, b->x + r, b->y + r);
            }
        }
    }

    asim_step(w->sim, &params, dt);
    w->last_step_ms = asim_view(w->sim).last_step_ms;
}
