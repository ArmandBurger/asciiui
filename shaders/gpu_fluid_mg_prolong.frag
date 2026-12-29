in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

uniform sampler2D texture0;     /* mg_p_rt[L][src] (fine pressure) */
uniform sampler2D u_tex_coarse; /* mg_p_rt[L+1] (coarse error correction) */
uniform sampler2D u_tex_rhs;    /* mg_rhs_rt[L] (fine fluid mask) */

uniform vec2 u_fine_size;
uniform vec2 u_coarse_size;

void main()
{
    ivec2 fp = ivec2(floor(gl_FragCoord.xy));
    ivec2 f_lim = ivec2(u_fine_size) - ivec2(1);
    ivec2 c_lim = ivec2(u_coarse_size) - ivec2(1);
    fp = clamp(fp, ivec2(0), f_lim);

    vec4 info = texelFetch(u_tex_rhs, fp, 0);
    if (info.g < 0.5 || info.a <= 0.0) {
        finalColor = vec4(0.0);
        return;
    }

    float p_fine = texelFetch(texture0, fp, 0).r;

    /* 2x2 bilinear prolongation from coarse level (handles cell-centered offset) */
    vec2 cc = (vec2(fp) + vec2(0.5)) * 0.5 - vec2(0.5);
    ivec2 c0 = ivec2(floor(cc));
    vec2 fr = clamp(cc - vec2(c0), 0.0, 1.0);

    ivec2 q00 = clamp(c0 + ivec2(0, 0), ivec2(0), c_lim);
    ivec2 q10 = clamp(c0 + ivec2(1, 0), ivec2(0), c_lim);
    ivec2 q01 = clamp(c0 + ivec2(0, 1), ivec2(0), c_lim);
    ivec2 q11 = clamp(c0 + ivec2(1, 1), ivec2(0), c_lim);

    float e00 = texelFetch(u_tex_coarse, q00, 0).r;
    float e10 = texelFetch(u_tex_coarse, q10, 0).r;
    float e01 = texelFetch(u_tex_coarse, q01, 0).r;
    float e11 = texelFetch(u_tex_coarse, q11, 0).r;

    float e_x0 = mix(e00, e10, fr.x);
    float e_x1 = mix(e01, e11, fr.x);
    float corr = mix(e_x0, e_x1, fr.y);

    finalColor = vec4(p_fine + corr, 0.0, 0.0, 0.0);
}
