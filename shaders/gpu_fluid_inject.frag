in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

uniform sampler2D texture0;    /* dens_rt[src] (RGBA16F) */
uniform sampler2D u_tex_solid; /* solid_tex (RGBA8: .r=sdf, .gb=vel, .a=solid_flag) */

uniform vec2 u_sim_size;
uniform float u_dt;
uniform int u_grav_dir;
uniform int u_num_emitters;
uniform vec4 u_emitters[6];    /* (gx, gy, radius, rate) */
uniform int u_num_drains;
uniform vec4 u_drains[4];      /* (gx, gy, core_r, 0) */
uniform vec4 u_pour;           /* (gx, gy, radius, active) */

void main()
{
    ivec2 p = ivec2(floor(gl_FragCoord.xy));
    ivec2 lim = ivec2(u_sim_size) - ivec2(1);
    p = clamp(p, ivec2(0), lim);

    vec4 solid = texelFetch(u_tex_solid, p, 0);
    if (solid.a >= 0.5 || p.x == 0 || p.y == 0 || p.x >= lim.x || p.y >= lim.y) {
        finalColor = vec4(0.0);
        return;
    }

    float phi = texelFetch(texture0, p, 0).r;
    vec2 pos = vec2(p) + vec2(0.5);

    /* Preset nozzles + user mini-spigots */
    for (int e = 0; e < 6; e++) {
        if (e >= u_num_emitters) break;
        vec4 em = u_emitters[e];
        float d = length(pos - em.xy);
        if (d < em.z && em.w > 0.0) {
            float falloff = 1.0 - (d / em.z) * 0.35;
            phi = min(1.05, max(phi, phi + em.w * falloff * u_dt));
        }
    }

    /* Interactive POUR brush */
    if (u_pour.w > 0.5) {
        float d = length(pos - u_pour.xy);
        if (d < u_pour.z) {
            float w = 1.0 - (d / u_pour.z) * 0.3;
            phi = min(1.08, phi + 16.0 * w * u_dt);
        }
    }

    /* User-placed drains */
    for (int i = 0; i < 4; i++) {
        if (i >= u_num_drains) break;
        vec4 dr = u_drains[i];
        float d = length(pos - dr.xy);
        if (d < dr.z) {
            if (d < dr.z * 0.45) {
                phi = 0.0;
            } else {
                float w = 1.0 - d / dr.z;
                phi *= exp(-22.0 * w * u_dt);
            }
        }
    }

    /* Automatic overflow weir for continuous spigot presets when no manual drain is placed:
     * keeps steady pool depth below ~55% along whichever wall gravity pulls toward. */
    if (u_num_emitters > 0 && u_num_drains == 0) {
        if (u_grav_dir == 1 && p.y <= 2) {
            int cap_y = int(u_sim_size.y * 0.54);
            if (texelFetch(texture0, ivec2(p.x, cap_y), 0).r > 0.35) {
                phi *= exp(-10.0 * u_dt);
            }
        } else if (u_grav_dir == 2 && p.x <= 2) {
            int cap_x = int(u_sim_size.x * 0.54);
            if (texelFetch(texture0, ivec2(cap_x, p.y), 0).r > 0.35) {
                phi *= exp(-10.0 * u_dt);
            }
        } else if (u_grav_dir == 3 && p.x >= lim.x - 2) {
            int cap_x = int(u_sim_size.x * 0.46);
            if (texelFetch(texture0, ivec2(cap_x, p.y), 0).r > 0.35) {
                phi *= exp(-10.0 * u_dt);
            }
        } else if ((u_grav_dir == 0 || u_grav_dir >= 4) && p.y >= lim.y - 2) {
            int cap_y = int(u_sim_size.y * 0.46);
            if (texelFetch(texture0, ivec2(p.x, cap_y), 0).r > 0.35) {
                phi *= exp(-10.0 * u_dt);
            }
        }
    }

    finalColor = vec4(clamp(phi, 0.0, 1.55), 0.0, 0.0, 0.0);
}
