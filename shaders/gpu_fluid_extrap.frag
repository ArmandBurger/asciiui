in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

uniform sampler2D texture0;    /* vel_rt[src] (RGBA16F) */
uniform sampler2D u_tex_dens;  /* dens_rt (RGBA16F) */
uniform sampler2D u_tex_solid; /* solid_tex (RGBA8) */

uniform vec2 u_sim_size;
uniform int u_pass;            /* 0 = wet neighbors only, 1 = wet or already extrapolated */

bool is_u_valid(ivec2 q, ivec2 lim, float val)
{
    if (q.x <= 1 || q.x >= lim.x || q.y <= 0 || q.y >= lim.y) return false;
    if (texelFetch(u_tex_solid, q, 0).a >= 0.5 ||
        texelFetch(u_tex_solid, ivec2(q.x - 1, q.y), 0).a >= 0.5) return false;
    float p0 = texelFetch(u_tex_dens, q, 0).r;
    float p1 = texelFetch(u_tex_dens, ivec2(q.x - 1, q.y), 0).r;
    if (p0 > 0.004 || p1 > 0.004) return true;
    return (u_pass > 0 && abs(val) > 1e-4);
}

bool is_v_valid(ivec2 q, ivec2 lim, float val)
{
    if (q.y <= 1 || q.y >= lim.y || q.x <= 0 || q.x >= lim.x) return false;
    if (texelFetch(u_tex_solid, q, 0).a >= 0.5 ||
        texelFetch(u_tex_solid, ivec2(q.x, q.y - 1), 0).a >= 0.5) return false;
    float p0 = texelFetch(u_tex_dens, q, 0).r;
    float p1 = texelFetch(u_tex_dens, ivec2(q.x, q.y - 1), 0).r;
    if (p0 > 0.004 || p1 > 0.004) return true;
    return (u_pass > 0 && abs(val) > 1e-4);
}

void main()
{
    ivec2 p = ivec2(floor(gl_FragCoord.xy));
    ivec2 lim = ivec2(u_sim_size) - ivec2(1);
    p = clamp(p, ivec2(0), lim);

    vec4 cur = texelFetch(texture0, p, 0);
    float u = cur.r;
    float v = cur.g;

    vec4 sC = texelFetch(u_tex_solid, p, 0);
    ivec2 pL = ivec2(max(p.x - 1, 0), p.y);
    ivec2 pR = ivec2(min(p.x + 1, lim.x), p.y);
    ivec2 pU = ivec2(p.x, max(p.y - 1, 0));
    ivec2 pD = ivec2(p.x, min(p.y + 1, lim.y));

    /* Extrapolate u-face into adjacent air */
    bool u_solid = (sC.a >= 0.5 || texelFetch(u_tex_solid, pL, 0).a >= 0.5 ||
                    p.x <= 1 || p.x >= lim.x || p.y == 0 || p.y >= lim.y);
    if (!u_solid && !is_u_valid(p, lim, u)) {
        float sum = 0.0;
        float cnt = 0.0;
        float v0 = texelFetch(texture0, pL, 0).r;
        if (is_u_valid(pL, lim, v0)) { sum += v0; cnt += 1.0; }
        float v1 = texelFetch(texture0, pR, 0).r;
        if (is_u_valid(pR, lim, v1)) { sum += v1; cnt += 1.0; }
        float v2 = texelFetch(texture0, pU, 0).r;
        if (is_u_valid(pU, lim, v2)) { sum += v2; cnt += 1.0; }
        float v3 = texelFetch(texture0, pD, 0).r;
        if (is_u_valid(pD, lim, v3)) { sum += v3; cnt += 1.0; }
        if (cnt > 0.5) u = sum / cnt;
    }

    /* Extrapolate v-face into adjacent air */
    bool v_solid = (sC.a >= 0.5 || texelFetch(u_tex_solid, pU, 0).a >= 0.5 ||
                    p.y <= 1 || p.y >= lim.y || p.x == 0 || p.x >= lim.x);
    if (!v_solid && !is_v_valid(p, lim, v)) {
        float sum = 0.0;
        float cnt = 0.0;
        float v0 = texelFetch(texture0, pL, 0).g;
        if (is_v_valid(pL, lim, v0)) { sum += v0; cnt += 1.0; }
        float v1 = texelFetch(texture0, pR, 0).g;
        if (is_v_valid(pR, lim, v1)) { sum += v1; cnt += 1.0; }
        float v2 = texelFetch(texture0, pU, 0).g;
        if (is_v_valid(pU, lim, v2)) { sum += v2; cnt += 1.0; }
        float v3 = texelFetch(texture0, pD, 0).g;
        if (is_v_valid(pD, lim, v3)) { sum += v3; cnt += 1.0; }
        if (cnt > 0.5) v = sum / cnt;
    }

    finalColor = vec4(u, v, cur.b, cur.a);
}
