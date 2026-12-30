#ifndef ASCIIUI_SIM_MATH_H
#define ASCIIUI_SIM_MATH_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Scalar Utilities & IEEE-754 Finiteness (safe under -ffast-math)
 * ============================================================================ */

static inline float asim_clampf(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline int asim_clampi(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* Bitwise IEEE-754 finiteness check immune to -ffast-math / -ffinite-math-only */
static inline bool asim_isfinite_f32(float v)
{
    uint32_t bits = 0;
    memcpy(&bits, &v, sizeof(bits));
    return (bits & 0x7F800000u) != 0x7F800000u;
}

/* ============================================================================
 * Deterministic Fast Xorshift32 RNG
 * ============================================================================ */

typedef struct AsimRng {
    uint32_t state;
} AsimRng;

static inline void asim_rng_seed(AsimRng *rng, uint32_t seed)
{
    if (!rng) return;
    rng->state = (seed != 0u) ? seed : 0x51A7C0DEu;
}

static inline uint32_t asim_rng_next_u32(AsimRng *rng)
{
    uint32_t x = rng->state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng->state = x;
    return x;
}

/* Returns uniform float in [0, 1) */
static inline float asim_rng_next_f32(AsimRng *rng)
{
    return (float)(asim_rng_next_u32(rng) & 0x00FFFFFFu) / 16777216.0f;
}

/* ============================================================================
 * 2D Signed Distance Field (SDF) Primitives & CSG Operations
 * Positive values are open fluid/air space; <= 0 is inside solid.
 * ============================================================================ */

typedef float (*AsimSdfFn)(float x, float y, void *userdata);

static inline float asim_sdf_circle(float px, float py, float cx, float cy, float radius)
{
    const float dx = px - cx;
    const float dy = py - cy;
    return sqrtf(dx * dx + dy * dy) - radius;
}

static inline float asim_sdf_box(float px, float py, float cx, float cy,
                                 float half_w, float half_h)
{
    const float dx = fabsf(px - cx) - half_w;
    const float dy = fabsf(py - cy) - half_h;
    const float ox = (dx > 0.0f) ? dx : 0.0f;
    const float oy = (dy > 0.0f) ? dy : 0.0f;
    const float inside = (dx > dy) ? dx : dy;
    return sqrtf(ox * ox + oy * oy) + ((inside < 0.0f) ? inside : 0.0f);
}

static inline float asim_sdf_segment(float px, float py,
                                     float x0, float y0, float x1, float y1,
                                     float radius)
{
    const float abx = x1 - x0;
    const float aby = y1 - y0;
    const float l2 = abx * abx + aby * aby;
    float t = 0.0f;
    if (l2 > 1e-6f) {
        t = asim_clampf(((px - x0) * abx + (py - y0) * aby) / l2, 0.0f, 1.0f);
    }
    const float dx = px - (x0 + abx * t);
    const float dy = py - (y0 + aby * t);
    return sqrtf(dx * dx + dy * dy) - radius;
}

static inline float asim_sdf_union(float a, float b)
{
    return (a < b) ? a : b;
}

static inline float asim_sdf_intersect(float a, float b)
{
    return (a > b) ? a : b;
}

static inline float asim_sdf_subtract(float a, float b)
{
    const float nb = -b;
    return (a > nb) ? a : nb;
}

/* ============================================================================
 * Variational Cut-Cell Open-Aperture & Solid Geometry Helpers
 * ============================================================================ */

/* Computes exact open face fraction theta in [0, 1] between two corner SDF values */
static inline float asim_open_aperture(float phi_a, float phi_b)
{
    if (phi_a >= 0.0f && phi_b >= 0.0f) return 1.0f;
    if (phi_a <= 0.0f && phi_b <= 0.0f) return 0.0f;
    const float denom = fabsf(phi_a) + fabsf(phi_b);
    if (denom < 1e-6f) return 0.0f;
    const float hi = (phi_a > phi_b) ? phi_a : phi_b;
    return asim_clampf(hi / denom, 0.0f, 1.0f);
}

/* Interpolates cell-centered SDF (nx * ny) to grid corner nodes ((nx+1) * (ny+1)) */
void asim_build_nodal_sdf(const float *cell_sdf, int nx, int ny, float *out_node_sdf);

/* Computes staggered variational face apertures u_theta ((nx+1)*ny) and v_theta (nx*(ny+1)) */
void asim_build_face_apertures(const float *node_sdf, int nx, int ny,
                               float *out_u_theta, float *out_v_theta);

/* ============================================================================
 * Staggered MAC Grid Samplers & Operators
 * Coordinates (gx, gy) are in grid cell space [0..nx, 0..ny]:
 *   - Cell centers at (i + 0.5, j + 0.5)
 *   - u-faces at (i, j + 0.5), stride (nx + 1)
 *   - v-faces at (i + 0.5, j), stride nx
 * ============================================================================ */

float asim_mac_sample_u(const float *u, int nx, int ny, float gx, float gy);
float asim_mac_sample_v(const float *v, int nx, int ny, float gx, float gy);
float asim_mac_sample_cell(const float *field, int nx, int ny, float gx, float gy);
void asim_mac_sample_vel(const float *u, const float *v, int nx, int ny,
                         float gx, float gy, float *out_vx, float *out_vy);
float asim_mac_vorticity_at(const float *u, const float *v, int nx, int ny, int i, int j);

/* ============================================================================
 * Gravity Field (Uniform Directional, Tilt, or Softened Radial Point)
 * Directly reusable by fluid solvers and external rigid-body engines.
 * ============================================================================ */

typedef struct AsimGravityField {
    bool is_point;
    float gx;         /* Uniform acceleration X (grid cells / s^2) when !is_point */
    float gy;         /* Uniform acceleration Y (grid cells / s^2) when !is_point */
    float point_x;    /* Attractor X in grid coords when is_point */
    float point_y;    /* Attractor Y in grid coords when is_point */
    float mag;        /* Radial pull magnitude when is_point */
    float soft_r;     /* Core softening radius to prevent center singularity */
    int anchor_id;    /* Optional user-defined body ID to skip self-gravity (-1 = none) */
} AsimGravityField;

static inline AsimGravityField asim_gravity_uniform(float gx, float gy)
{
    AsimGravityField g;
    memset(&g, 0, sizeof(g));
    g.is_point = false;
    g.gx = gx;
    g.gy = gy;
    g.anchor_id = -1;
    return g;
}

static inline AsimGravityField asim_gravity_point(float px, float py, float mag, float soft_r)
{
    AsimGravityField g;
    memset(&g, 0, sizeof(g));
    g.is_point = true;
    g.point_x = px;
    g.point_y = py;
    g.mag = mag;
    g.soft_r = (soft_r > 0.1f) ? soft_r : 2.5f;
    g.anchor_id = -1;
    return g;
}

static inline void asim_gravity_eval(const AsimGravityField *field, float x, float y,
                                     float *out_ax, float *out_ay)
{
    if (!field) {
        if (out_ax) *out_ax = 0.0f;
        if (out_ay) *out_ay = 0.0f;
        return;
    }
    if (!field->is_point) {
        if (out_ax) *out_ax = field->gx;
        if (out_ay) *out_ay = field->gy;
        return;
    }
    const float dx = field->point_x - x;
    const float dy = field->point_y - y;
    const float inv_d = 1.0f / sqrtf(dx * dx + dy * dy + field->soft_r * field->soft_r);
    if (out_ax) *out_ax = dx * inv_d * field->mag;
    if (out_ay) *out_ay = dy * inv_d * field->mag;
}

#ifdef __cplusplus
}
#endif

#endif /* ASCIIUI_SIM_MATH_H */
