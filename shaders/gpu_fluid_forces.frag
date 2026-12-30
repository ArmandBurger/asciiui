in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

uniform sampler2D texture0;    /* vel_rt[src] (RGBA16F: .r=u, .g=v, .b=foam, .a=vort) */
uniform sampler2D u_tex_dens;  /* dens_rt (RGBA16F: .r=phi) */
uniform sampler2D u_tex_solid; /* solid_tex (RGBA8) */

uniform vec2 u_sim_size;
uniform float u_dt;
uniform vec4 u_gravity;        /* (gx, gy, mag, soft_r) */
uniform vec3 u_grav_point;     /* (px, py, is_point) */
uniform float u_visc_damp;
uniform float u_max_speed;
uniform float u_solid_vel_scale;

uniform int u_num_stirs;
uniform vec4 u_stir_pos[4];    /* (x0, y0, x1, y1) swept stir capsule */
uniform vec4 u_stir_vel[4];    /* (target_vx, target_vy, radius, strength) */
uniform vec4 u_pour_pos;       /* (gx, gy, radius, active) */
uniform vec2 u_pour_vel;       /* (vx, vy) */

uniform int u_num_emitters;
uniform vec4 u_emit_pos[6];    /* (gx, gy, radius, 0) */
uniform vec2 u_emit_vel[6];    /* (vx, vy) */
uniform int u_num_drains;
uniform vec4 u_drains[4];      /* (gx, gy, pull_r, pull_strength) */

vec2 decode_solid_vel(vec4 s)
{
    return (s.gb - vec2(128.0 / 255.0)) * (255.0 / 127.0) * u_solid_vel_scale;
}

float seg_dist(vec2 p, vec2 a, vec2 b)
{
    vec2 ab = b - a;
    float l2 = dot(ab, ab);
    if (l2 < 1e-4) return length(p - a);
    float t = clamp(dot(p - a, ab) / l2, 0.0, 1.0);
    return length(p - (a + ab * t));
}

vec2 eval_gravity(vec2 pos)
{
    if (u_grav_point.z < 0.5) {
        return u_gravity.xy;
    }
    vec2 d = u_grav_point.xy - pos;
    float inv_l = inversesqrt(dot(d, d) + u_gravity.w * u_gravity.w);
    return d * (u_gravity.z * inv_l);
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

    float phiC = texelFetch(u_tex_dens, p, 0).r;
    float phiL = texelFetch(u_tex_dens, pL, 0).r;
    float phiU = texelFetch(u_tex_dens, pU, 0).r;

    float u = vC.r;
    float v = vC.g;

    /* 1. Left vertical face u(i, j) at world pos (i, j + 0.5) */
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
        vec2 pos_u = vec2(float(p.x), float(p.y) + 0.5);
        u = u * u_visc_damp + eval_gravity(pos_u).x * u_dt;

        for (int st = 0; st < 4; st++) {
            if (st >= u_num_stirs) break;
            float r = u_stir_vel[st].z;
            float d = seg_dist(pos_u, u_stir_pos[st].xy, u_stir_pos[st].zw);
            if (d < r) {
                float w = 1.0 - d / r;
                float w2 = w * w * (3.0 - 2.0 * w);
                u = mix(u, u_stir_vel[st].x, clamp(w2 * u_stir_vel[st].w, 0.0, 0.94));
            }
        }
        if (u_pour_pos.w > 0.5) {
            float d = length(pos_u - u_pour_pos.xy);
            if (d < u_pour_pos.z * 1.15) {
                u = mix(u, u_pour_vel.x, 0.55);
            }
        }
        for (int e = 0; e < 6; e++) {
            if (e >= u_num_emitters) break;
            float d = length(pos_u - u_emit_pos[e].xy);
            if (d < u_emit_pos[e].z * 1.15) {
                u = mix(u, u_emit_vel[e].x, 0.65);
            }
        }
        for (int k = 0; k < 4; k++) {
            if (k >= u_num_drains) break;
            vec2 dd = u_drains[k].xy - pos_u;
            float dist = length(dd);
            if (dist < u_drains[k].z && dist > 0.2) {
                u += (dd.x / dist) * (1.0 - dist / u_drains[k].z) * u_drains[k].w * u_dt;
            }
        }
        u = clamp(u, -u_max_speed, u_max_speed);
    } else if (phiL > 0.004 || phiC > 0.004) {
        /* Isolated mist/droplet face: only apply gentle gravity when NOT adjacent to a
         * pressure-active liquid cell (>0.25), preventing unprojected jets on calm surfaces. */
        float nMax = max(max(texelFetch(u_tex_dens, pR, 0).r,
                             texelFetch(u_tex_dens, ivec2(max(pL.x - 1, 0), p.y), 0).r),
                         max(max(phiU, texelFetch(u_tex_dens, pD, 0).r),
                             max(texelFetch(u_tex_dens, ivec2(pL.x, pU.y), 0).r,
                                 texelFetch(u_tex_dens, ivec2(pL.x, pD.y), 0).r)));
        if (nMax <= 0.25) {
            vec2 pos_u = vec2(float(p.x), float(p.y) + 0.5);
            float mist_cap = u_max_speed * 0.22;
            u = clamp(u * u_visc_damp + eval_gravity(pos_u).x * u_dt, -mist_cap, mist_cap);
        }
    } else {
        u = 0.0;
    }

    /* 2. Top horizontal face v(i, j) at world pos (i + 0.5, j) */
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
        vec2 pos_v = vec2(float(p.x) + 0.5, float(p.y));
        v = v * u_visc_damp + eval_gravity(pos_v).y * u_dt;

        for (int st = 0; st < 4; st++) {
            if (st >= u_num_stirs) break;
            float r = u_stir_vel[st].z;
            float d = seg_dist(pos_v, u_stir_pos[st].xy, u_stir_pos[st].zw);
            if (d < r) {
                float w = 1.0 - d / r;
                float w2 = w * w * (3.0 - 2.0 * w);
                v = mix(v, u_stir_vel[st].y, clamp(w2 * u_stir_vel[st].w, 0.0, 0.94));
            }
        }
        if (u_pour_pos.w > 0.5) {
            float d = length(pos_v - u_pour_pos.xy);
            if (d < u_pour_pos.z * 1.15) {
                v = mix(v, u_pour_vel.y, 0.55);
            }
        }
        for (int e = 0; e < 6; e++) {
            if (e >= u_num_emitters) break;
            float d = length(pos_v - u_emit_pos[e].xy);
            if (d < u_emit_pos[e].z * 1.15) {
                v = mix(v, u_emit_vel[e].y, 0.65);
            }
        }
        for (int k = 0; k < 4; k++) {
            if (k >= u_num_drains) break;
            vec2 dd = u_drains[k].xy - pos_v;
            float dist = length(dd);
            if (dist < u_drains[k].z && dist > 0.2) {
                v += (dd.y / dist) * (1.0 - dist / u_drains[k].z) * u_drains[k].w * u_dt;
            }
        }
        v = clamp(v, -u_max_speed, u_max_speed);
    } else if (phiU > 0.004 || phiC > 0.004) {
        /* Isolated mist/droplet face: only apply gentle gravity when NOT adjacent to a
         * pressure-active liquid cell (>0.25), preventing unprojected jets on calm surfaces. */
        float nMax = max(max(texelFetch(u_tex_dens, pD, 0).r,
                             texelFetch(u_tex_dens, ivec2(p.x, max(pU.y - 1, 0)), 0).r),
                         max(max(phiL, texelFetch(u_tex_dens, pR, 0).r),
                             max(texelFetch(u_tex_dens, ivec2(pL.x, pU.y), 0).r,
                                 texelFetch(u_tex_dens, ivec2(pR.x, pU.y), 0).r)));
        if (nMax <= 0.25) {
            vec2 pos_v = vec2(float(p.x) + 0.5, float(p.y));
            float mist_cap = u_max_speed * 0.22;
            v = clamp(v * u_visc_damp + eval_gravity(pos_v).y * u_dt, -mist_cap, mist_cap);
        }
    } else {
        v = 0.0;
    }

    /* 3. Impact foam decay + crest/splash spawning */
    float foam = vC.b * exp(-u_dt * 6.5);
    if (foam < 0.01) foam = 0.0;

    if (sC.a < 0.5 && phiC > 0.14) {
        float phiR = texelFetch(u_tex_dens, pR, 0).r;
        float phiD = texelFetch(u_tex_dens, pD, 0).r;
        bool near_air = (phiL < 0.22 || phiR < 0.22 || phiU < 0.22 || phiD < 0.22);
        float sdf = sC.r * 16.0 - 8.0;
        if (near_air || sdf < 1.8) {
            float uR = texelFetch(texture0, pR, 0).r;
            float vD = texelFetch(texture0, pD, 0).g;
            float cspd = length(vec2(0.5 * (u + uR), 0.5 * (v + vD)));
            float thresh = u_sim_size.y * 0.34;
            if (cspd > thresh) {
                float f = clamp((cspd - thresh) / (thresh * 1.15), 0.0, 1.0);
                foam = max(foam, f);
            }
        }
    }

    finalColor = vec4(u, v, foam, vC.a);
}
