in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

uniform sampler2D texture0;    /* dens_rt[src] (RGBA16F) */
uniform sampler2D u_tex_vel;   /* vel_rt (RGBA16F: .r=u, .g=v) */
uniform sampler2D u_tex_solid; /* solid_tex (RGBA8) */

uniform vec2 u_sim_size;
uniform float u_dt;
uniform int u_axis;            /* 0 = X-sweep, 1 = Y-sweep */

bool cell_is_solid(ivec2 q, ivec2 lim)
{
    if (q.x <= 0 || q.y <= 0 || q.x >= lim.x || q.y >= lim.y) return true;
    return texelFetch(u_tex_solid, q, 0).a >= 0.5;
}

float tvd_flux_1d(ivec2 p_neg, ivec2 p_pos, ivec2 step_dir, ivec2 lim, float vel_face)
{
    if (cell_is_solid(p_neg, lim) || cell_is_solid(p_pos, lim)) {
        return 0.0;
    }

    float c = clamp(vel_face * u_dt, -0.82, 0.82);
    if (abs(c) < 1e-6) return 0.0;

    float phi_U, phi_D, phi_UU;
    if (c > 0.0) {
        phi_U = texelFetch(texture0, p_neg, 0).r;
        phi_D = texelFetch(texture0, p_pos, 0).r;
        ivec2 p_uu = p_neg - step_dir;
        phi_UU = cell_is_solid(p_uu, lim) ? phi_U : texelFetch(texture0, p_uu, 0).r;
    } else {
        phi_U = texelFetch(texture0, p_pos, 0).r;
        phi_D = texelFetch(texture0, p_neg, 0).r;
        ivec2 p_uu = p_pos + step_dir;
        phi_UU = cell_is_solid(p_uu, lim) ? phi_U : texelFetch(texture0, p_uu, 0).r;
    }

    /* Superbee TVD limiter: 2nd-order smooth waves + razor-sharp compressive free surfaces */
    float d_up = phi_U - phi_UU;
    float d_dn = phi_D - phi_U;
    float psi = 0.0;
    if (abs(d_dn) > 1e-5) {
        float r = d_up / d_dn;
        psi = max(0.0, max(min(2.0 * r, 1.0), min(r, 2.0)));
    }
    float phi_face = phi_U + 0.5 * (1.0 - abs(c)) * psi * d_dn;
    phi_face = clamp(phi_face, min(phi_U, phi_D), max(phi_U, phi_D));
    return c * phi_face;
}

void main()
{
    ivec2 p = ivec2(floor(gl_FragCoord.xy));
    ivec2 lim = ivec2(u_sim_size) - ivec2(1);
    p = clamp(p, ivec2(0), lim);

    if (cell_is_solid(p, lim)) {
        finalColor = vec4(0.0);
        return;
    }

    ivec2 step_dir = (u_axis == 0) ? ivec2(1, 0) : ivec2(0, 1);
    ivec2 p_neg = p - step_dir;
    ivec2 p_pos = p + step_dir;

    float v_neg = (u_axis == 0)
        ? texelFetch(u_tex_vel, p, 0).r
        : texelFetch(u_tex_vel, p, 0).g;
    float v_pos = (u_axis == 0)
        ? texelFetch(u_tex_vel, p_pos, 0).r
        : texelFetch(u_tex_vel, p_pos, 0).g;

    float f_neg = tvd_flux_1d(p_neg, p, step_dir, lim, v_neg);
    float f_pos = tvd_flux_1d(p, p_pos, step_dir, lim, v_pos);

    float phi = texelFetch(texture0, p, 0).r - (f_pos - f_neg);
    finalColor = vec4(max(0.0, phi), 0.0, 0.0, 0.0);
}
