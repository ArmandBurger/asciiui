in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

uniform sampler2D texture0;    /* vel_rt (RGBA16F: .r=u, .g=v) */
uniform sampler2D u_tex_dens;  /* dens_rt (RGBA16F: .r=phi) */
uniform sampler2D u_tex_solid; /* solid_tex (RGBA8) */

uniform vec2 u_sim_size;
uniform float u_dt;
uniform float u_solid_vel_scale;

bool cell_is_solid(ivec2 q, ivec2 lim)
{
    if (q.x <= 0 || q.y <= 0 || q.x >= lim.x || q.y >= lim.y) return true;
    return texelFetch(u_tex_solid, q, 0).a >= 0.5;
}

vec2 decode_solid_vel(ivec2 q)
{
    vec4 s = texelFetch(u_tex_solid, q, 0);
    return (s.gb - vec2(128.0 / 255.0)) * (255.0 / 127.0) * u_solid_vel_scale;
}

void main()
{
    ivec2 p = ivec2(floor(gl_FragCoord.xy));
    ivec2 lim = ivec2(u_sim_size) - ivec2(1);
    p = clamp(p, ivec2(0), lim);

    if (cell_is_solid(p, lim)) {
        finalColor = vec4(0.0, 0.0, 1.0, 0.0);
        return;
    }

    float phi = texelFetch(u_tex_dens, p, 0).r;
    if (phi <= 0.25) {
        finalColor = vec4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    ivec2 pL = ivec2(p.x - 1, p.y);
    ivec2 pR = ivec2(p.x + 1, p.y);
    ivec2 pU = ivec2(p.x, p.y - 1);
    ivec2 pD = ivec2(p.x, p.y + 1);

    bool sL = cell_is_solid(pL, lim);
    bool sR = cell_is_solid(pR, lim);
    bool sU = cell_is_solid(pU, lim);
    bool sD = cell_is_solid(pD, lim);

    float diag = (sL ? 0.0 : 1.0) + (sR ? 0.0 : 1.0) + (sU ? 0.0 : 1.0) + (sD ? 0.0 : 1.0);
    if (diag < 0.5) {
        finalColor = vec4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    /* Exact staggered MAC face divergence with moving-solid face velocities */
    float uL = sL ? decode_solid_vel(pL).x : texelFetch(texture0, p, 0).r;
    float uR = sR ? decode_solid_vel(pR).x : texelFetch(texture0, pR, 0).r;
    float vU = sU ? decode_solid_vel(pU).y : texelFetch(texture0, p, 0).g;
    float vD = sD ? decode_solid_vel(pD).y : texelFetch(texture0, pD, 0).g;

    float div = (uR - uL) + (vD - vU);

    /* Gentle volume-preservation push only when compressed above 1.02.
     * Kept in velocity units (no 1/dt amplification) so large pools never oscillate. */
    if (phi > 1.02) {
        float vol_err = clamp(phi - 1.02, 0.0, 0.50);
        div -= 2.8 * vol_err;
    }

    /* Poisson system for pressure impulse q = dt * p:
     * diag * q_c - sum_{nbr} q_nbr = -div */
    finalColor = vec4(-div, 1.0, 0.0, 1.0 / diag);
}
