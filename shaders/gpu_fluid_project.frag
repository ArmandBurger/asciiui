in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

uniform sampler2D texture0;    /* vel_rt[src] (RGBA16F: .r=u, .g=v, .b=foam) */
uniform sampler2D u_tex_press; /* mg_p_rt[0] (RGBA16F: .r=pressure) */
uniform sampler2D u_tex_dens;  /* dens_rt (RGBA16F: .r=phi) */
uniform sampler2D u_tex_solid; /* solid_tex (RGBA8) */

uniform vec2 u_sim_size;
uniform float u_max_speed;
uniform float u_solid_vel_scale;

vec2 decode_solid_vel(vec4 s)
{
    return (s.gb - vec2(128.0 / 255.0)) * (255.0 / 127.0) * u_solid_vel_scale;
}

void main()
{
    ivec2 p = ivec2(floor(gl_FragCoord.xy));
    ivec2 lim = ivec2(u_sim_size) - ivec2(1);
    p = clamp(p, ivec2(0), lim);

    ivec2 pL = ivec2(max(p.x - 1, 0), p.y);
    ivec2 pR = ivec2(min(p.x + 1, lim.x), p.y);
    ivec2 pU = ivec2(p.x, max(p.y - 1, 0));
    ivec2 pD = ivec2(p.x, min(p.y + 1, lim.y));

    vec4 vC = texelFetch(texture0, p, 0);
    vec4 sC = texelFetch(u_tex_solid, p, 0);
    vec4 sL = texelFetch(u_tex_solid, pL, 0);
    vec4 sU = texelFetch(u_tex_solid, pU, 0);

    float pC = texelFetch(u_tex_press, p, 0).r;
    float pL_val = texelFetch(u_tex_press, pL, 0).r;
    float pU_val = texelFetch(u_tex_press, pU, 0).r;

    float phiC = texelFetch(u_tex_dens, p, 0).r;
    float phiL = texelFetch(u_tex_dens, pL, 0).r;
    float phiU = texelFetch(u_tex_dens, pU, 0).r;

    /* 1. Project u(i, j) on left vertical face */
    float u = vC.r;
    bool u_solid = (sL.a >= 0.5 || sC.a >= 0.5 || p.x <= 1 || p.x >= lim.x || p.y == 0 || p.y >= lim.y);
    if (u_solid) {
        if (sC.a >= 0.5 && sL.a >= 0.5) {
            u = 0.5 * (decode_solid_vel(sC).x + decode_solid_vel(sL).x);
        } else if (sC.a >= 0.5) {
            u = decode_solid_vel(sC).x;
        } else if (sL.a >= 0.5) {
            u = decode_solid_vel(sL).x;
        } else {
            u = 0.0;
        }
    } else if (phiL > 0.25 || phiC > 0.25) {
        u = clamp(u - (pC - pL_val), -u_max_speed, u_max_speed);
    }

    /* 2. Project v(i, j) on top horizontal face */
    float v = vC.g;
    bool v_solid = (sU.a >= 0.5 || sC.a >= 0.5 || p.y <= 1 || p.y >= lim.y || p.x == 0 || p.x >= lim.x);
    if (v_solid) {
        if (sC.a >= 0.5 && sU.a >= 0.5) {
            v = 0.5 * (decode_solid_vel(sC).y + decode_solid_vel(sU).y);
        } else if (sC.a >= 0.5) {
            v = decode_solid_vel(sC).y;
        } else if (sU.a >= 0.5) {
            v = decode_solid_vel(sU).y;
        } else {
            v = 0.0;
        }
    } else if (phiU > 0.25 || phiC > 0.25) {
        v = clamp(v - (pC - pU_val), -u_max_speed, u_max_speed);
    }

    /* 3. Compute cell-centered vorticity curl (dv/dx - du/dy) for VORTICITY_PRESS mode */
    float vort = 0.0;
    if (sC.a < 0.5 && phiC > 0.25) {
        float vR = 0.5 * (texelFetch(texture0, pR, 0).g +
                          texelFetch(texture0, ivec2(pR.x, pD.y), 0).g);
        float vL = 0.5 * (texelFetch(texture0, pL, 0).g +
                          texelFetch(texture0, ivec2(pL.x, pD.y), 0).g);
        float uD = 0.5 * (texelFetch(texture0, pD, 0).r +
                          texelFetch(texture0, ivec2(pR.x, pD.y), 0).r);
        float uU = 0.5 * (texelFetch(texture0, pU, 0).r +
                          texelFetch(texture0, ivec2(pR.x, pU.y), 0).r);
        vort = 0.5 * ((vR - vL) - (uD - uU));
    }

    finalColor = vec4(u, v, vC.b, vort);
}
