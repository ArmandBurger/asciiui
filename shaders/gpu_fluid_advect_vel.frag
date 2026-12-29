in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

uniform sampler2D texture0;    /* vel_rt[src] (RGBA16F, GL_LINEAR) */
uniform sampler2D u_tex_dens;  /* dens_rt (RGBA16F) */
uniform sampler2D u_tex_solid; /* solid_tex (RGBA8) */

uniform vec2 u_sim_size;
uniform float u_dt;
uniform float u_max_speed;
uniform float u_solid_vel_scale;

vec2 decode_solid_vel(vec4 s)
{
    return (s.gb - vec2(128.0 / 255.0)) * (255.0 / 127.0) * u_solid_vel_scale;
}

float sample_u(vec2 world_pos)
{
    vec2 tc = clamp(world_pos + vec2(0.5, 0.0), vec2(0.5), u_sim_size - vec2(0.5));
    return texture(texture0, tc / u_sim_size).r;
}

float sample_v(vec2 world_pos)
{
    vec2 tc = clamp(world_pos + vec2(0.0, 0.5), vec2(0.5), u_sim_size - vec2(0.5));
    return texture(texture0, tc / u_sim_size).g;
}

vec2 sample_vel(vec2 world_pos)
{
    return vec2(sample_u(world_pos), sample_v(world_pos));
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

    vec4 sC = texelFetch(u_tex_solid, p, 0);
    vec4 sL = texelFetch(u_tex_solid, pL, 0);
    vec4 sU = texelFetch(u_tex_solid, pU, 0);

    float u_out;
    bool u_solid = (sL.a >= 0.5 || sC.a >= 0.5 || p.x <= 1 || p.x >= lim.x || p.y == 0 || p.y >= lim.y);
    if (u_solid) {
        if (sC.a >= 0.5 && sL.a >= 0.5) {
            u_out = 0.5 * (decode_solid_vel(sC).x + decode_solid_vel(sL).x);
        } else if (sC.a >= 0.5) {
            u_out = decode_solid_vel(sC).x;
        } else if (sL.a >= 0.5) {
            u_out = decode_solid_vel(sL).x;
        } else {
            u_out = 0.0;
        }
    } else {
        vec2 pos_u = vec2(float(p.x), float(p.y) + 0.5);
        vec2 vel0 = sample_vel(pos_u);
        vec2 mid = pos_u - 0.5 * u_dt * vel0;
        vec2 vel_m = sample_vel(mid);
        vec2 back = pos_u - u_dt * vel_m;
        u_out = clamp(sample_u(back), -u_max_speed, u_max_speed);
    }

    float v_out;
    bool v_solid = (sU.a >= 0.5 || sC.a >= 0.5 || p.y <= 1 || p.y >= lim.y || p.x == 0 || p.x >= lim.x);
    if (v_solid) {
        if (sC.a >= 0.5 && sU.a >= 0.5) {
            v_out = 0.5 * (decode_solid_vel(sC).y + decode_solid_vel(sU).y);
        } else if (sC.a >= 0.5) {
            v_out = decode_solid_vel(sC).y;
        } else if (sU.a >= 0.5) {
            v_out = decode_solid_vel(sU).y;
        } else {
            v_out = 0.0;
        }
    } else {
        vec2 pos_v = vec2(float(p.x) + 0.5, float(p.y));
        vec2 vel0 = sample_vel(pos_v);
        vec2 mid = pos_v - 0.5 * u_dt * vel0;
        vec2 vel_m = sample_vel(mid);
        vec2 back = pos_v - u_dt * vel_m;
        v_out = clamp(sample_v(back), -u_max_speed, u_max_speed);
    }

    /* Advect cell-centered impact foam */
    float foam_out = 0.0;
    if (sC.a < 0.5) {
        vec2 pos_c = vec2(p) + vec2(0.5);
        float uc = 0.5 * (texelFetch(texture0, p, 0).r + texelFetch(texture0, pR, 0).r);
        float vc = 0.5 * (texelFetch(texture0, p, 0).g + texelFetch(texture0, pD, 0).g);
        vec2 back_c = clamp(pos_c - u_dt * vec2(uc, vc), vec2(0.5), u_sim_size - vec2(0.5));
        foam_out = texture(texture0, back_c / u_sim_size).b;
    }

    finalColor = vec4(u_out, v_out, foam_out, texelFetch(texture0, p, 0).a);
}
