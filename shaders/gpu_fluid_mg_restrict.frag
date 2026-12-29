in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

uniform sampler2D texture0;  /* mg_p_rt[L] (RGBA16F: .r=pressure) */
uniform sampler2D u_tex_rhs; /* mg_rhs_rt[L] (RGBA16F: .r=rhs, .g=fluid, .b=solid, .a=inv_diag) */

uniform vec2 u_fine_size;
uniform vec2 u_coarse_size;

bool coarse_block_is_solid(ivec2 cp, ivec2 c_lim, ivec2 f_lim)
{
    if (cp.x < 0 || cp.y < 0 || cp.x > c_lim.x || cp.y > c_lim.y) return true;
    ivec2 b = cp * 2;
    ivec2 q00 = clamp(b + ivec2(0, 0), ivec2(0), f_lim);
    ivec2 q10 = clamp(b + ivec2(1, 0), ivec2(0), f_lim);
    ivec2 q01 = clamp(b + ivec2(0, 1), ivec2(0), f_lim);
    ivec2 q11 = clamp(b + ivec2(1, 1), ivec2(0), f_lim);
    return (texelFetch(u_tex_rhs, q00, 0).b >= 0.5 &&
            texelFetch(u_tex_rhs, q10, 0).b >= 0.5 &&
            texelFetch(u_tex_rhs, q01, 0).b >= 0.5 &&
            texelFetch(u_tex_rhs, q11, 0).b >= 0.5);
}

float fine_residual(ivec2 q, ivec2 f_lim, out bool is_fluid, out bool is_solid)
{
    vec4 info = texelFetch(u_tex_rhs, q, 0);
    is_solid = (info.b >= 0.5);
    is_fluid = (info.g >= 0.5 && info.a > 0.0);
    if (!is_fluid) return 0.0;

    float diag = 1.0 / info.a;
    float pc = texelFetch(texture0, q, 0).r;
    float sum_p = 0.0;
    if (q.x > 0)       sum_p += texelFetch(texture0, ivec2(q.x - 1, q.y), 0).r;
    if (q.x < f_lim.x) sum_p += texelFetch(texture0, ivec2(q.x + 1, q.y), 0).r;
    if (q.y > 0)       sum_p += texelFetch(texture0, ivec2(q.x, q.y - 1), 0).r;
    if (q.y < f_lim.y) sum_p += texelFetch(texture0, ivec2(q.x, q.y + 1), 0).r;
    return info.r - (diag * pc - sum_p);
}

void main()
{
    ivec2 cp = ivec2(floor(gl_FragCoord.xy));
    ivec2 c_lim = ivec2(u_coarse_size) - ivec2(1);
    ivec2 f_lim = ivec2(u_fine_size) - ivec2(1);
    cp = clamp(cp, ivec2(0), c_lim);

    ivec2 b = cp * 2;
    bool fl00, fl10, fl01, fl11;
    bool so00, so10, so01, so11;

    float r00 = fine_residual(clamp(b + ivec2(0, 0), ivec2(0), f_lim), f_lim, fl00, so00);
    float r10 = fine_residual(clamp(b + ivec2(1, 0), ivec2(0), f_lim), f_lim, fl10, so10);
    float r01 = fine_residual(clamp(b + ivec2(0, 1), ivec2(0), f_lim), f_lim, fl01, so01);
    float r11 = fine_residual(clamp(b + ivec2(1, 1), ivec2(0), f_lim), f_lim, fl11, so11);

    bool c_solid = (so00 && so10 && so01 && so11);
    bool any_air = (!fl00 && !so00) || (!fl10 && !so10) ||
                   (!fl01 && !so01) || (!fl11 && !so11);
    /* Strictly nested Dirichlet subspace: a coarse cell spanning the p=0 air interface
     * stays Dirichlet (p_c = 0) so coarse corrections can never overshoot the free surface! */
    bool c_fluid = (!c_solid && !any_air && (fl00 || fl10 || fl01 || fl11));

    if (c_solid) {
        finalColor = vec4(0.0, 0.0, 1.0, 0.0);
        return;
    }
    if (!c_fluid) {
        finalColor = vec4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    float diag = (coarse_block_is_solid(cp + ivec2(-1,  0), c_lim, f_lim) ? 0.0 : 1.0) +
                 (coarse_block_is_solid(cp + ivec2( 1,  0), c_lim, f_lim) ? 0.0 : 1.0) +
                 (coarse_block_is_solid(cp + ivec2( 0, -1), c_lim, f_lim) ? 0.0 : 1.0) +
                 (coarse_block_is_solid(cp + ivec2( 0,  1), c_lim, f_lim) ? 0.0 : 1.0);

    float inv_diag = (diag > 0.5) ? (1.0 / diag) : 0.0;
    float rhs_c = 0.5 * (r00 + r10 + r01 + r11);
    finalColor = vec4(rhs_c, (inv_diag > 0.0) ? 1.0 : 0.0, 0.0, inv_diag);
}
