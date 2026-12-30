in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

uniform sampler2D texture0;  /* mg_p_rt[L][src] (RGBA16F: .r=pressure) */
uniform sampler2D u_tex_rhs; /* mg_rhs_rt[L] (RGBA16F: .r=rhs, .g=fluid, .b=solid, .a=inv_diag) */

uniform vec2 u_level_size;
uniform float u_omega;       /* Damped Jacobi relaxation (~0.80) */
uniform int u_lcp;           /* 0=normal, 1=Wall-Separation LCP, 2=zero-init sweep (skips FBO clear) */

void main()
{
    ivec2 p = ivec2(floor(gl_FragCoord.xy));
    ivec2 lim = ivec2(u_level_size) - ivec2(1);
    p = clamp(p, ivec2(0), lim);

    vec4 rhs_info = texelFetch(u_tex_rhs, p, 0);
    if (rhs_info.g < 0.5 || rhs_info.a <= 0.0) {
        finalColor = vec4(0.0);
        return;
    }

    if (u_lcp == 2) {
        /* First coarse-level sweep from zero initial guess: eliminates clear_rt_zero FBO pass */
        finalColor = vec4(u_omega * rhs_info.r * rhs_info.a, 0.0, 0.0, 0.0);
        return;
    }

    /* Air and solid cells always have pressure == 0 in mg_p_rt.
     * Guard out-of-bounds neighbors explicitly so coarse-level border fluid cells
     * never alias p_old onto themselves! */
    float sum_p = 0.0;
    if (p.x > 0)     sum_p += texelFetch(texture0, ivec2(p.x - 1, p.y), 0).r;
    if (p.x < lim.x) sum_p += texelFetch(texture0, ivec2(p.x + 1, p.y), 0).r;
    if (p.y > 0)     sum_p += texelFetch(texture0, ivec2(p.x, p.y - 1), 0).r;
    if (p.y < lim.y) sum_p += texelFetch(texture0, ivec2(p.x, p.y + 1), 0).r;

    float p_old = texelFetch(texture0, p, 0).r;
    float p_jac = (rhs_info.r + sum_p) * rhs_info.a;
    float p_new = mix(p_old, p_jac, u_omega);

    if (u_lcp != 0 && p_new < 0.0) {
        /* Wall-Separation LCP: never let negative suction stick splashing water to ceilings/walls */
        if (rhs_info.a > 0.26) {
            p_new = 0.0;
        }
    }

    finalColor = vec4(p_new, 0.0, 0.0, 0.0);
}
