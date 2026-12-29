in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

uniform sampler2D texture0;    /* dens_rt (RGBA16F: .r=phi) */
uniform sampler2D u_tex_vel;   /* vel_rt (RGBA16F: .r=u, .g=v, .b=foam, .a=vort) */
uniform sampler2D u_tex_press; /* mg_p_rt[0] (RGBA16F: .r=pressure) */

uniform vec2 u_sim_size;
uniform int u_viz_mode;        /* 0=surface, 1=velocity, 2=vorticity/press */
uniform float u_speed_scale;

void main()
{
    ivec2 p = ivec2(floor(gl_FragCoord.xy));
    ivec2 lim = ivec2(u_sim_size) - ivec2(1);
    p = clamp(p, ivec2(0), lim);

    float d = texelFetch(texture0, p, 0).r;
    vec4 vC = texelFetch(u_tex_vel, p, 0);

    if (u_viz_mode != 2) {
        float rf = clamp(d / 1.6, 0.0, 1.0);
        float af = clamp(vC.b, 0.0, 1.0);
        if (d <= 0.001) {
            finalColor = vec4(0.0, 128.0 / 255.0, 128.0 / 255.0, af);
            return;
        }
        ivec2 pR = ivec2(min(p.x + 1, lim.x), p.y);
        ivec2 pD = ivec2(p.x, min(p.y + 1, lim.y));
        float vx = 0.5 * (vC.r + texelFetch(u_tex_vel, pR, 0).r);
        float vy = 0.5 * (vC.g + texelFetch(u_tex_vel, pD, 0).g);

        float gf = clamp((128.0 + vx * 127.0 * u_speed_scale) / 255.0, 1.0 / 255.0, 1.0);
        float bf = clamp((128.0 + vy * 127.0 * u_speed_scale) / 255.0, 1.0 / 255.0, 1.0);
        finalColor = vec4(rf, gf, bf, af);
    } else {
        if (d <= 0.001) {
            finalColor = vec4(0.0, 128.0 / 255.0, 0.0, 0.0);
            return;
        }
        float rf = clamp(d / 1.6, 0.0, 1.0);
        float gf = clamp((128.0 + vC.a * 127.0 * 0.08) / 255.0, 1.0 / 255.0, 1.0);
        float pr = abs(texelFetch(u_tex_press, p, 0).r);
        float bf = clamp(pr * 0.45, 0.0, 1.0);
        finalColor = vec4(rf, gf, bf, 0.0);
    }
}
