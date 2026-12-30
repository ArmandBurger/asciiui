in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

uniform sampler2D texture0;        /* Glyph atlas (atlas_rt.texture) */
uniform sampler2D u_tex_cell_fg;   /* Cell-resolved fluid foreground RGBA8 */
uniform sampler2D u_tex_cell_meta; /* Cell-resolved fluid tile (tx/255, ty/255, 0, valid) */

uniform vec2 u_grid_origin;
uniform vec2 u_cell_size;
uniform vec2 u_grid_size;
uniform vec2 u_screen_size;
uniform vec2 u_render_size;
uniform vec2 u_atlas_grid;
uniform vec2 u_tile_size;
uniform vec4 u_grid_bg;

void main()
{
    vec2 uv_screen = vec2(gl_FragCoord.x / u_render_size.x, 1.0 - gl_FragCoord.y / u_render_size.y);
    vec2 screen_px = uv_screen * u_screen_size;
    vec2 rel = (screen_px - u_grid_origin) / u_cell_size;

    if (rel.x < 0.0 || rel.y < 0.0 || rel.x >= u_grid_size.x || rel.y >= u_grid_size.y) {
        discard;
    }

    ivec2 ic = ivec2(floor(rel));
    vec4 meta = texelFetch(u_tex_cell_meta, ic, 0);
    if (meta.a < 0.5) {
        if (u_grid_bg.a < 0.002) discard;
        finalColor = u_grid_bg;
        return;
    }

    vec4 fg = texelFetch(u_tex_cell_fg, ic, 0);
    vec2 half_texel = vec2(0.5) / u_tile_size;
    vec2 f = clamp(fract(rel), half_texel, vec2(1.0) - half_texel);
    float tx = floor(meta.r * 255.0 + 0.5);
    float ty = floor(meta.g * 255.0 + 0.5);
    float au = (tx + f.x) / u_atlas_grid.x;
    float av = 1.0 - (ty + f.y) / u_atlas_grid.y;
    float ga = texture(texture0, vec2(au, av)).a;

    vec4 col = u_grid_bg;
    if (ga > 0.002 && fg.a > 0.002) {
        float fa = ga * fg.a;
        float oa = fa + col.a * (1.0 - fa);
        vec3 orgb = (oa > 0.0001)
            ? (fg.rgb * fa + col.rgb * col.a * (1.0 - fa)) / oa
            : vec3(0.0);
        col = vec4(orgb, oa);
    }

    if (col.a < 0.002) discard;
    finalColor = col;
}
