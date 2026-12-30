in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

uniform sampler2D texture0;
uniform sampler2D u_tex_fluid_raw;
uniform sampler2D u_tex_ema_prev;

uniform vec2 u_grid_size;
uniform vec2 u_prev_grid_size;
uniform vec2 u_sim_size;
uniform vec2 u_alpha;
uniform int u_has_prev;
uniform int u_resized;
uniform int u_viz_mode;

vec2 encode16(float v)
{
    float q = floor(clamp(v, 0.0, 1.0) * 65535.0 + 0.5);
    float hi = floor(q / 256.0);
    float lo = q - hi * 256.0;
    return vec2(hi / 255.0, lo / 255.0);
}

float decode16(vec2 rg)
{
    return (floor(rg.x * 255.0 + 0.5) * 256.0 + floor(rg.y * 255.0 + 0.5)) / 65535.0;
}

vec2 fetch_prev_ema(vec2 uv)
{
    if (u_has_prev == 0) return vec2(0.0);
    ivec2 mx = max(ivec2(u_prev_grid_size) - ivec2(1), ivec2(0));
    if (u_resized == 0) {
        ivec2 p = clamp(ivec2(floor(gl_FragCoord.xy)), ivec2(0), mx);
        vec4 t = texelFetch(u_tex_ema_prev, p, 0);
        return vec2(decode16(t.rg), decode16(t.ba));
    }
    vec2 sc = uv * u_prev_grid_size - vec2(0.5);
    vec2 fl = floor(sc);
    vec2 fr = clamp(sc - fl, 0.0, 1.0);
    ivec2 p0 = clamp(ivec2(fl), ivec2(0), mx);
    ivec2 p1 = clamp(ivec2(fl) + ivec2(1), ivec2(0), mx);
    vec4 t00 = texelFetch(u_tex_ema_prev, ivec2(p0.x, p0.y), 0);
    vec4 t10 = texelFetch(u_tex_ema_prev, ivec2(p1.x, p0.y), 0);
    vec4 t01 = texelFetch(u_tex_ema_prev, ivec2(p0.x, p1.y), 0);
    vec4 t11 = texelFetch(u_tex_ema_prev, ivec2(p1.x, p1.y), 0);
    float d0 = mix(decode16(t00.rg), decode16(t10.rg), fr.x);
    float d1 = mix(decode16(t01.rg), decode16(t11.rg), fr.x);
    float s0 = mix(decode16(t00.ba), decode16(t10.ba), fr.x);
    float s1 = mix(decode16(t01.ba), decode16(t11.ba), fr.x);
    return vec2(mix(d0, d1, fr.y), mix(s0, s1, fr.y));
}

void main()
{
    vec2 uv = gl_FragCoord.xy / u_grid_size;
    vec2 dxy = vec2(0.65) / u_sim_size;

    vec4 raw_c = texture(u_tex_fluid_raw, uv);
    float d_l = texture(u_tex_fluid_raw, uv - vec2(dxy.x, 0.0)).r;
    float d_r = texture(u_tex_fluid_raw, uv + vec2(dxy.x, 0.0)).r;
    float d_u = texture(u_tex_fluid_raw, uv - vec2(0.0, dxy.y)).r;
    float d_d = texture(u_tex_fluid_raw, uv + vec2(0.0, dxy.y)).r;
    float target_d = 0.50 * raw_c.r + 0.125 * (d_l + d_r + d_u + d_d);

    vec2 prev = fetch_prev_ema(uv);
    float prev_d = prev.x;
    float prev_s = prev.y;

    if (target_d <= 0.0001 && prev_d <= 0.0001) {
        finalColor = vec4(0.0);
        return;
    }

    float a = (target_d > prev_d) ? u_alpha.x : u_alpha.y;
    float next_d = prev_d + (target_d - prev_d) * a;
    if (target_d < (0.015 / 1.6) && next_d < (0.015 / 1.6)) next_d = 0.0;

    float target_spd = 0.0;
    if (u_viz_mode != 2) {
        vec2 vel = (raw_c.gb - vec2(128.0 / 255.0)) * (255.0 / 127.0);
        target_spd = clamp(length(vel), 0.0, 1.0);
    }
    float next_s = prev_s + (target_spd - prev_s) * u_alpha.y;

    finalColor = vec4(encode16(next_d), encode16(next_s));
}
