#ifndef ASCIIUI_UTIL_H
#define ASCIIUI_UTIL_H

#include "raylib.h"
#include <stdbool.h>

typedef struct {
    int x;
    int y;
    int w;
    int h;
} CellRect;

static inline int util_clamp_int(int val, int lo, int hi)
{
    if (val < lo) return lo;
    if (val > hi) return hi;
    return val;
}

static inline int util_wrap_int(int val, int delta, int count)
{
    int next = (val + delta) % count;
    if (next < 0) next += count;
    return next;
}

static inline float util_clampf(float val, float lo, float hi)
{
    if (val < lo) return lo;
    if (val > hi) return hi;
    return val;
}

static inline float util_clamp01(float val)
{
    return util_clampf(val, 0.0f, 1.0f);
}

static inline bool util_cell_in_rect(int col, int row, CellRect r)
{
    return col >= r.x && col < r.x + r.w && row >= r.y && row < r.y + r.h;
}

static inline Color util_lerp_color(Color a, Color b, float t)
{
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    Color out;
    out.r = (unsigned char)((float)a.r + ((float)b.r - (float)a.r) * t);
    out.g = (unsigned char)((float)a.g + ((float)b.g - (float)a.g) * t);
    out.b = (unsigned char)((float)a.b + ((float)b.b - (float)a.b) * t);
    out.a = (unsigned char)((float)a.a + ((float)b.a - (float)a.a) * t);
    return out;
}

static inline Color util_scale_alpha(Color c, float factor)
{
    c.a = (unsigned char)((float)c.a * util_clamp01(factor));
    return c;
}

static inline float util_ease_out_cubic(float t)
{
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    const float inv = 1.0f - t;
    return 1.0f - inv * inv * inv;
}

#endif /* ASCIIUI_UTIL_H */
