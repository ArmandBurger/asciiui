in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

uniform sampler2D texture0;           /* Glyph atlas (atlas_rt.texture) */
uniform sampler2D u_tex_fluid_raw;    /* snx x sny RGBA8, GL_LINEAR */
uniform sampler2D u_tex_fluid_ema;    /* cap_cols x cap_rows RGBA8 (16-bit dens in RG, spd in BA) */
uniform sampler2D u_tex_overlay_meta; /* Sparse overlay grid meta texture */

uniform vec2 u_grid_origin;
uniform vec2 u_cell_size;
uniform vec2 u_grid_size;
uniform vec2 u_tex_size;
uniform vec2 u_screen_size;
uniform vec2 u_render_size;
uniform vec2 u_atlas_grid;
uniform vec2 u_tile_size;

uniform int u_viz_mode;          /* 0=surface, 1=velocity, 2=vorticity */
uniform int u_palette_mode;      /* 0=tonal, 1=halftone, 2=contour, 3=braille */
uniform int u_gravity_dir;       /* 0=bottom, 1=top, 2=left, 3=right, 4=point */
uniform int u_braille_base_tile; /* Atlas tile index of U+2800 */
uniform int u_palette_count;
uniform int u_palette_tiles[16];
uniform int u_extra_tiles[8];    /* [0]=*, [1]=deg/o, [2]=dot, [3]=/, [4]=\, [5]=wave, [6]=-, [7]=_ */
uniform int u_dot_tile;

uniform vec4 u_grid_bg;
uniform vec4 u_dot_color;
uniform vec4 u_water_deep;
uniform vec4 u_water_mid;
uniform vec4 u_water_crest;
uniform vec4 u_water_foam;
uniform vec4 u_accent;
uniform vec4 u_text_muted;

float decode16(vec2 rg)
{
    return (floor(rg.x * 255.0 + 0.5) * 256.0 + floor(rg.y * 255.0 + 0.5)) / 65535.0;
}

float fetch_smooth_dens(ivec2 p, ivec2 max_cell)
{
    vec4 t = texelFetch(u_tex_fluid_ema, clamp(p, ivec2(0), max_cell), 0);
    return decode16(t.rg) * 1.6;
}

bool cell_is_crest(ivec2 ic, ivec2 max_cell, float thresh)
{
    if (u_gravity_dir == 1) {
        return (ic.y < max_cell.y) ? (fetch_smooth_dens(ic + ivec2(0, 1), max_cell) < thresh) : true;
    } else if (u_gravity_dir == 2) {
        return (ic.x < max_cell.x) ? (fetch_smooth_dens(ic + ivec2(1, 0), max_cell) < thresh) : true;
    } else if (u_gravity_dir == 3) {
        return (ic.x > 0) ? (fetch_smooth_dens(ic - ivec2(1, 0), max_cell) < thresh) : true;
    } else if (u_gravity_dir >= 4) {
        float du = (ic.y > 0) ? fetch_smooth_dens(ic - ivec2(0, 1), max_cell) : 0.0;
        float dd = (ic.y < max_cell.y) ? fetch_smooth_dens(ic + ivec2(0, 1), max_cell) : 0.0;
        float dl = (ic.x > 0) ? fetch_smooth_dens(ic - ivec2(1, 0), max_cell) : 0.0;
        float dr = (ic.x < max_cell.x) ? fetch_smooth_dens(ic + ivec2(1, 0), max_cell) : 0.0;
        return (du < thresh || dd < thresh || dl < thresh || dr < thresh);
    }
    return (ic.y > 0) ? (fetch_smooth_dens(ic - ivec2(0, 1), max_cell) < thresh) : true;
}

vec4 water_gradient_color(float dens_n, float spd_n, bool is_crest)
{
    vec4 fg;
    if (dens_n < 0.45) {
        fg = mix(u_water_crest, u_water_mid, dens_n / 0.45);
    } else {
        fg = mix(u_water_mid, u_water_deep, (dens_n - 0.45) / 0.55);
    }
    if (is_crest && spd_n > 0.25) {
        float foam_t = clamp((spd_n - 0.25) * 0.9, 0.0, 1.0);
        fg = mix(fg, u_water_foam, foam_t * 0.75);
    }
    return fg;
}

float sample_atlas_tile(int tile, vec2 f)
{
    float ft = float(tile);
    float ty = floor(ft / u_atlas_grid.x);
    float tx = ft - ty * u_atlas_grid.x;
    vec2 half_texel = vec2(0.5) / u_tile_size;
    vec2 cf = clamp(f, half_texel, vec2(1.0) - half_texel);
    float au = (tx + cf.x) / u_atlas_grid.x;
    float av = 1.0 - (ty + cf.y) / u_atlas_grid.y;
    return texture(texture0, vec2(au, av)).a;
}

void main()
{
    vec2 uv_screen = vec2(gl_FragCoord.x / u_render_size.x, 1.0 - gl_FragCoord.y / u_render_size.y);
    vec2 screen_px = uv_screen * u_screen_size;
    vec2 rel = (screen_px - u_grid_origin) / u_cell_size;

    if (rel.x < 0.0 || rel.y < 0.0 || rel.x >= u_grid_size.x || rel.y >= u_grid_size.y) {
        discard;
    }

    vec2 cell_idx = floor(rel);
    vec2 f = fract(rel);
    ivec2 ic = ivec2(cell_idx);
    ivec2 max_cell = max(ivec2(u_grid_size) - ivec2(1), ivec2(0));

    /* If a sparse overlay (rigid letter, user wall, nozzle, drain, cursor) owns this cell,
     * emit only u_grid_bg so water glyphs never bleed through overlay characters. */
    vec2 ov_uv = (cell_idx + vec2(0.5)) / u_tex_size;
    if (texture(u_tex_overlay_meta, ov_uv).a >= 0.5) {
        if (u_grid_bg.a < 0.002) discard;
        finalColor = u_grid_bg;
        return;
    }

    vec2 sim_uv = (cell_idx + vec2(0.5)) / u_grid_size;
    vec4 ema = texelFetch(u_tex_fluid_ema, clamp(ic, ivec2(0), max_cell), 0);
    float dens = decode16(ema.rg) * 1.6;
    float spd_n = decode16(ema.ba);
    vec4 raw = texture(u_tex_fluid_raw, sim_uv);

    int tile = -1;
    vec4 fg = vec4(0.0);

    if (u_viz_mode == 0) {
        float foam = raw.a;
        if (foam > 0.36 && dens < 0.72) {
            tile = (foam > 0.74) ? u_extra_tiles[0]
                 : ((foam > 0.54) ? u_extra_tiles[1] : u_extra_tiles[2]);
            fg = mix(u_water_crest, u_water_foam, clamp((foam - 0.30) * 1.4, 0.0, 1.0));
        } else if (u_palette_mode == 3) {
            if (dens >= 0.03) {
                float thresh = (0.24 - 0.45 * dens) * (1.0 / (0.55 * 1.6));
                vec2 base_uv = cell_idx / u_grid_size;
                vec2 step_uv = vec2(1.0) / u_grid_size;
                float u0 = base_uv.x + step_uv.x * 0.25;
                float u1 = base_uv.x + step_uv.x * 0.75;
                float v0 = base_uv.y + step_uv.y * 0.125;
                float v1 = base_uv.y + step_uv.y * 0.375;
                float v2 = base_uv.y + step_uv.y * 0.625;
                float v3 = base_uv.y + step_uv.y * 0.875;

                int bits = 0;
                if (texture(u_tex_fluid_raw, vec2(u0, v0)).r >= thresh) bits |= 0x01;
                if (texture(u_tex_fluid_raw, vec2(u0, v1)).r >= thresh) bits |= 0x02;
                if (texture(u_tex_fluid_raw, vec2(u0, v2)).r >= thresh) bits |= 0x04;
                if (texture(u_tex_fluid_raw, vec2(u0, v3)).r >= thresh) bits |= 0x40;
                if (texture(u_tex_fluid_raw, vec2(u1, v0)).r >= thresh) bits |= 0x08;
                if (texture(u_tex_fluid_raw, vec2(u1, v1)).r >= thresh) bits |= 0x10;
                if (texture(u_tex_fluid_raw, vec2(u1, v2)).r >= thresh) bits |= 0x20;
                if (texture(u_tex_fluid_raw, vec2(u1, v3)).r >= thresh) bits |= 0x80;

                if (bits != 0) {
                    bool crest = cell_is_crest(ic, max_cell, 0.22);
                    float dens_n = clamp((dens - 0.06) / 1.05, 0.0, 1.0);
                    fg = water_gradient_color(dens_n, spd_n, crest);
                    tile = u_braille_base_tile + bits;
                }
            }
        } else if (dens >= 0.07) {
            bool crest = cell_is_crest(ic, max_cell, 0.20);
            float dens_n = clamp((dens - 0.07) / 1.08, 0.0, 1.0);
            fg = water_gradient_color(dens_n, spd_n, crest);

            if (u_palette_mode == 0 || u_palette_mode == 1) {
                int idx = clamp(int(dens_n * (float(u_palette_count) - 0.01)), 0, u_palette_count - 1);
                tile = u_palette_tiles[idx];
            } else {
                if (crest) {
                    float d_l = fetch_smooth_dens(ic - ivec2(1, 0), max_cell);
                    float d_r = fetch_smooth_dens(ic + ivec2(1, 0), max_cell);
                    float d_u = fetch_smooth_dens(ic - ivec2(0, 1), max_cell);
                    float d_d = fetch_smooth_dens(ic + ivec2(0, 1), max_cell);
                    float ddx = d_r - d_l;
                    float ddy = d_d - d_u;
                    if (ddx > 0.14 && ddy > 0.05) {
                        tile = u_extra_tiles[3];
                    } else if (ddx < -0.14 && ddy > 0.05) {
                        tile = u_extra_tiles[4];
                    } else if (dens < 0.22) {
                        tile = u_extra_tiles[2];
                    } else if (spd_n > 0.35) {
                        tile = u_extra_tiles[5];
                    } else {
                        tile = (dens < 0.45) ? u_extra_tiles[6] : u_extra_tiles[7];
                    }
                } else {
                    if (u_palette_count == 3) {
                        int idx = (dens_n < 0.35) ? 0 : ((dens_n < 0.70) ? 1 : 2);
                        tile = u_palette_tiles[idx];
                    } else {
                        int idx = (dens_n < 0.30) ? 0 : ((dens_n < 0.60) ? 1 : ((dens_n < 0.85) ? 2 : 3));
                        tile = u_palette_tiles[idx];
                    }
                }
            }
        }
    } else if (u_viz_mode == 1) {
        if (dens >= 0.08) {
            vec2 vel = (raw.gb - vec2(128.0 / 255.0)) * (255.0 / 127.0);
            if (spd_n < 0.08) {
                tile = u_extra_tiles[2];
            } else {
                float angle = atan(vel.y, vel.x);
                int oct = int(floor((angle + 3.14159265 + 0.392699) / 0.785398)) & 7;
                tile = u_palette_tiles[oct];
            }
            fg = mix(u_water_deep, u_water_crest, clamp(spd_n * 1.3, 0.0, 1.0));
            if (spd_n > 0.7) {
                fg = mix(fg, u_water_foam, (spd_n - 0.7) / 0.3);
            }
        }
    } else {
        if (dens >= 0.08) {
            float vort_signed = (raw.g - (128.0 / 255.0)) * (255.0 / 127.0);
            float av = abs(vort_signed);
            float ap = raw.b;
            if (av > 0.18) {
                vec4 cw_col = vec4(1.0, 138.0 / 255.0, 102.0 / 255.0, 1.0);
                vec4 ccw_col = u_accent;
                fg = mix(u_text_muted, (vort_signed > 0.0) ? cw_col : ccw_col, clamp(av, 0.0, 1.0));
                tile = (av > 0.65) ? u_palette_tiles[0] : ((vort_signed > 0.0) ? u_palette_tiles[1] : u_palette_tiles[2]);
            } else {
                fg = mix(u_water_deep, u_water_foam, ap);
                tile = (ap > 0.55) ? u_palette_tiles[3] : u_palette_tiles[4];
            }
        }
    }

    /* Procedural backdrop stipple dots on empty cells behind fluid */
    if (tile < 0 && u_dot_color.a > 0.002) {
        if ((ic.y & 1) == 0 && (ic.x & 3) == (((ic.y >> 1) & 1) * 2)) {
            tile = u_dot_tile;
            fg = u_dot_color;
        }
    }

    vec4 col = u_grid_bg;
    if (tile >= 0 && fg.a > 0.002) {
        float ga = sample_atlas_tile(tile, f);
        if (ga > 0.002) {
            float fa = ga * fg.a;
            float oa = fa + col.a * (1.0 - fa);
            vec3 orgb = (oa > 0.0001)
                ? (fg.rgb * fa + col.rgb * col.a * (1.0 - fa)) / oa
                : vec3(0.0);
            col = vec4(orgb, oa);
        }
    }

    if (col.a < 0.002) discard;
    finalColor = col;
}
