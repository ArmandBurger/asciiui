in vec2 fragTexCoord;
in vec4 fragColor;
out vec4 finalColor;

uniform sampler2D texture0;    /* dens_rt[src] (RGBA16F) */
uniform sampler2D u_tex_solid; /* solid_tex (RGBA8) */

uniform vec2 u_sim_size;
uniform float u_gamma;         /* Compression strength (~0.16) */
uniform float u_eps;           /* Target interface half-width (~0.60 cells) */

bool cell_is_solid(ivec2 q, ivec2 lim)
{
    if (q.x <= 0 || q.y <= 0 || q.x >= lim.x || q.y >= lim.y) return true;
    return texelFetch(u_tex_solid, q, 0).a >= 0.5;
}

float fetch_phi01_neumann(ivec2 q, ivec2 lim, float fallback_phi)
{
    q = clamp(q, ivec2(0), lim);
    if (cell_is_solid(q, lim)) return fallback_phi;
    return clamp(texelFetch(texture0, q, 0).r, 0.0, 1.0);
}

vec2 cell_normal(ivec2 q, ivec2 lim)
{
    float pc = clamp(texelFetch(texture0, clamp(q, ivec2(0), lim), 0).r, 0.0, 1.0);
    float gx = fetch_phi01_neumann(q + ivec2(1, 0), lim, pc) - fetch_phi01_neumann(q - ivec2(1, 0), lim, pc);
    float gy = fetch_phi01_neumann(q + ivec2(0, 1), lim, pc) - fetch_phi01_neumann(q - ivec2(0, 1), lim, pc);
    float len = length(vec2(gx, gy));
    return (len > 1e-4) ? (vec2(gx, gy) / len) : vec2(0.0);
}

/* Strictly antisymmetric conservative Olsson-Kreiss flux INTO pA from pB */
float face_flux_into_a(ivec2 pA, ivec2 pB, vec2 axis_ab, ivec2 lim)
{
    if (cell_is_solid(pA, lim) || cell_is_solid(pB, lim)) return 0.0;

    float phiA = texelFetch(texture0, pA, 0).r;
    float phiB = texelFetch(texture0, pB, 0).r;
    float cA = clamp(phiA, 0.0, 1.0);
    float cB = clamp(phiB, 0.0, 1.0);
    float phi_f = 0.5 * (cA + cB);
    float sharp_w = phi_f * (1.0 - phi_f);

    if (sharp_w < 1e-4 && abs(cB - cA) < 1e-4) return 0.0;

    vec2 nSum = cell_normal(pA, lim) + cell_normal(pB, lim);
    float nLen = length(nSum);
    float n_dot = (nLen > 1e-4) ? dot(nSum / nLen, axis_ab) : 0.0;

    /* Positive flux moves water from B into A; exactly negated when (A, B, axis) swapped */
    float flux = u_gamma * (u_eps * (cB - cA) - sharp_w * n_dot);

    /* Positivity-preserving antisymmetric clamp (sum of 4 outgoing <= 0.72 * phi) */
    if (flux > 0.0) {
        flux = min(flux, 0.18 * max(phiB, 0.0));
    } else {
        flux = max(flux, -0.18 * max(phiA, 0.0));
    }
    return flux;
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

    float phi = texelFetch(texture0, p, 0).r;
    float df = 0.0;
    df += face_flux_into_a(p, p + ivec2( 1,  0), vec2( 1.0,  0.0), lim);
    df += face_flux_into_a(p, p + ivec2(-1,  0), vec2(-1.0,  0.0), lim);
    df += face_flux_into_a(p, p + ivec2( 0,  1), vec2( 0.0,  1.0), lim);
    df += face_flux_into_a(p, p + ivec2( 0, -1), vec2( 0.0, -1.0), lim);

    finalColor = vec4(max(0.0, phi + df), 0.0, 0.0, 0.0);
}
