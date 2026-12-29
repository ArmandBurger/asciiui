in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

uniform sampler2D texture0;
uniform sampler2D u_tex_fg;
uniform sampler2D u_tex_bg;
uniform sampler2D u_tex_meta;
uniform sampler2D u_tex_atlas;

uniform vec2 u_grid_origin;
uniform vec2 u_cell_size;
uniform vec2 u_grid_size;
uniform vec2 u_tex_size;
uniform vec2 u_screen_size;
uniform vec2 u_render_size;
uniform vec2 u_atlas_grid;
uniform vec2 u_tile_size;
uniform int u_shadow_px;
uniform vec4 u_shadow_color;

float sample_glyph_at(vec2 px, out vec4 out_fg, out vec4 out_bg, out float out_raised)
{
    vec2 rel = (px - u_grid_origin) / u_cell_size;
    if (rel.x < 0.0 || rel.y < 0.0 || rel.x >= u_grid_size.x || rel.y >= u_grid_size.y) {
        out_fg = vec4(0.0);
        out_bg = vec4(0.0);
        out_raised = 0.0;
        return 0.0;
    }
    vec2 cell_idx = floor(rel);
    vec2 cell_uv = (cell_idx + vec2(0.5)) / u_tex_size;
    out_fg = texture(u_tex_fg, cell_uv);
    out_bg = texture(u_tex_bg, cell_uv);
    vec4 meta = texture(u_tex_meta, cell_uv);
    out_raised = meta.b;
    if (meta.a < 0.5) return 0.0;
    vec2 f = fract(rel);
    vec2 half_texel = vec2(0.5) / u_tile_size;
    f = clamp(f, half_texel, vec2(1.0) - half_texel);
    float tx = floor(meta.r * 255.0 + 0.5);
    float ty = floor(meta.g * 255.0 + 0.5);
    float au = (tx + f.x) / u_atlas_grid.x;
    float av = 1.0 - (ty + f.y) / u_atlas_grid.y;
    return texture(u_tex_atlas, vec2(au, av)).a;
}

void main()
{
    vec2 uv_screen = vec2(gl_FragCoord.x / u_render_size.x, 1.0 - gl_FragCoord.y / u_render_size.y);
    vec2 screen_px = uv_screen * u_screen_size;
    vec4 fg;
    vec4 bg;
    float raised_hint;
    float glyph_a = sample_glyph_at(screen_px, fg, bg, raised_hint);

    if (bg.a < 0.002 && (glyph_a < 0.002 || fg.a < 0.002) && raised_hint < 0.25) {
        discard;
    }

    float shadow_a = 0.0;
    if (u_shadow_px > 0 && raised_hint > 0.25) {
        for (int s = 1; s <= 5; s++) {
            if (s > u_shadow_px) break;
            vec4 s_fg;
            vec4 s_bg;
            float s_raised;
            float ga = sample_glyph_at(screen_px - vec2(float(s)), s_fg, s_bg, s_raised);
            if (s_raised > 0.75) {
                shadow_a = max(shadow_a, ga * s_fg.a);
            }
        }
    }

    vec4 col = bg;
    if (shadow_a > 0.002) {
        float sa = shadow_a * u_shadow_color.a;
        float oa = sa + col.a * (1.0 - sa);
        vec3 orgb = (oa > 0.0001)
            ? (u_shadow_color.rgb * sa + col.rgb * col.a * (1.0 - sa)) / oa
            : vec3(0.0);
        col = vec4(orgb, oa);
    }
    if (glyph_a > 0.002 && fg.a > 0.002) {
        float fa = glyph_a * fg.a;
        float oa = fa + col.a * (1.0 - fa);
        vec3 orgb = (oa > 0.0001)
            ? (fg.rgb * fa + col.rgb * col.a * (1.0 - fa)) / oa
            : vec3(0.0);
        col = vec4(orgb, oa);
    }

    if (col.a < 0.002) discard;
    finalColor = col;
}
