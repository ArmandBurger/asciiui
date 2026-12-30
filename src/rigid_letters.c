#include "rigid_letters.h"

#include <ctype.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

/* ============================================================================
 * Compact 5x7 Pixel Bitmap Font (MSB = left column bit 4, LSB = right bit 0)
 * ============================================================================ */

typedef struct {
    char ch;
    uint8_t rows[7];
} GlyphBitmap5x7;

static const GlyphBitmap5x7 k_font_5x7[] = {
    { 'A', { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
    { 'B', { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E } },
    { 'C', { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E } },
    { 'D', { 0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C } },
    { 'E', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F } },
    { 'F', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 } },
    { 'G', { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0E } },
    { 'H', { 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
    { 'I', { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E } },
    { 'J', { 0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C } },
    { 'K', { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 } },
    { 'L', { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F } },
    { 'M', { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 } },
    { 'N', { 0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11 } },
    { 'O', { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } },
    { 'P', { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 } },
    { 'Q', { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D } },
    { 'R', { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 } },
    { 'S', { 0x0E, 0x11, 0x10, 0x0E, 0x01, 0x11, 0x0E } },
    { 'T', { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 } },
    { 'U', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } },
    { 'V', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04 } },
    { 'W', { 0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11 } },
    { 'X', { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 } },
    { 'Y', { 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04 } },
    { 'Z', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F } },

    { '0', { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E } },
    { '1', { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E } },
    { '2', { 0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F } },
    { '3', { 0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E } },
    { '4', { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 } },
    { '5', { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E } },
    { '6', { 0x0E, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x0E } },
    { '7', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 } },
    { '8', { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E } },
    { '9', { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x0E } },

    { '+', { 0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00 } },
    { '-', { 0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00 } },
    { '/', { 0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10 } },
    { '\\',{ 0x10, 0x10, 0x08, 0x04, 0x02, 0x01, 0x01 } },
    { '!', { 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04 } },
    { '?', { 0x0E, 0x11, 0x01, 0x06, 0x04, 0x00, 0x04 } },
    { '#', { 0x0A, 0x0A, 0x1F, 0x0A, 0x1F, 0x0A, 0x0A } },
    { '@', { 0x0E, 0x11, 0x17, 0x15, 0x17, 0x10, 0x0E } },
    { '*', { 0x00, 0x15, 0x0E, 0x1F, 0x0E, 0x15, 0x00 } },
    { '=', { 0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00 } },
    { '<', { 0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02 } },
    { '>', { 0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08 } }
};

static inline float fast_hypot_r(float x, float y)
{
    return sqrtf(x * x + y * y);
}

static inline float clampf_r(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline int clampi_r(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

char rigid_letter_normalize_char(char ch)
{
    if (ch >= 'a' && ch <= 'z') ch = (char)toupper((unsigned char)ch);
    const int n = (int)(sizeof(k_font_5x7) / sizeof(k_font_5x7[0]));
    for (int i = 0; i < n; i++) {
        if (k_font_5x7[i].ch == ch) return ch;
    }
    return 'A';
}

bool rigid_letter_char_supported(char ch)
{
    if (ch >= 'a' && ch <= 'z') ch = (char)toupper((unsigned char)ch);
    const int n = (int)(sizeof(k_font_5x7) / sizeof(k_font_5x7[0]));
    for (int i = 0; i < n; i++) {
        if (k_font_5x7[i].ch == ch) return true;
    }
    return false;
}

const uint8_t *rigid_letter_glyph_rows(char ch)
{
    const char norm = rigid_letter_normalize_char(ch);
    const int n = (int)(sizeof(k_font_5x7) / sizeof(k_font_5x7[0]));
    for (int i = 0; i < n; i++) {
        if (k_font_5x7[i].ch == norm) return k_font_5x7[i].rows;
    }
    return k_font_5x7[0].rows;
}

const char *letter_body_mode_name(LetterBodyMode mode)
{
    switch (mode) {
        case LETTER_BODY_FLOAT: return "FLOAT (BUOYANT)";
        case LETTER_BODY_SINK:  return "SINK (HEAVY)";
        case LETTER_BODY_PIN:   return "PINNED (STATIC)";
        default:                return "FLOAT (BUOYANT)";
    }
}

const char *letter_body_mode_short(LetterBodyMode mode)
{
    switch (mode) {
        case LETTER_BODY_FLOAT: return "FLT";
        case LETTER_BODY_SINK:  return "SNK";
        case LETTER_BODY_PIN:   return "PIN";
        default:                return "FLT";
    }
}

static void configure_letter_mass(RigidLetter *b)
{
    const float pix_area = b->pixel_size * b->pixel_size;
    if (b->mode == LETTER_BODY_PIN) {
        b->density_ratio = 100.0f;
        b->mass = 0.0f;
        b->inv_mass = 0.0f;
        b->inertia = 0.0f;
        b->inv_inertia = 0.0f;
        b->vx = 0.0f;
        b->vy = 0.0f;
        b->omega = 0.0f;
        return;
    }

    b->density_ratio = (b->mode == LETTER_BODY_FLOAT) ? 0.42f : 2.10f;
    const float cell_mass = b->density_ratio * pix_area;
    b->mass = fmaxf(0.1f, (float)b->cell_count * cell_mass);
    b->inv_mass = 1.0f / b->mass;

    float I = 0.0f;
    const float cell_I = cell_mass * (pix_area / 6.0f);
    for (int k = 0; k < b->cell_count; k++) {
        const float r2 = b->cell_lx[k] * b->cell_lx[k] + b->cell_ly[k] * b->cell_ly[k];
        I += cell_mass * r2 + cell_I;
    }
    b->inertia = fmaxf(I, b->mass * pix_area * 0.5f);
    b->inv_inertia = 1.0f / b->inertia;
}

static inline float letter_base_unit(int sim_nx, int sim_ny)
{
    /* Keep identical desktop proportions at ~2:1 aspect while keeping portrait
     * letters bold, wide enough for full 5-col detail, and crisp on mobile. */
    const float by_h = (float)sim_ny / 68.0f;
    const float by_w = (float)sim_nx / 54.0f;
    return fmaxf(0.65f, fminf(by_h, by_w));
}

static void build_letter_geometry(RigidLetter *b, int sim_nx, int sim_ny)
{
    const uint8_t *rows = rigid_letter_glyph_rows(b->ch);
    const float base_unit = letter_base_unit(sim_nx, sim_ny);
    const float px = base_unit * (0.62f + 0.44f * (float)b->scale);
    b->pixel_size = px;

    float raw_x[FLUID_LETTER_MAX_CELLS];
    float raw_y[FLUID_LETTER_MAX_CELLS];
    int cnt = 0;
    float sum_x = 0.0f, sum_y = 0.0f;

    for (int r = 0; r < 7; r++) {
        const uint8_t bits = rows[r];
        for (int c = 0; c < 5; c++) {
            if ((bits & (1u << (4 - c))) == 0) continue;
            const float lx = ((float)c - 2.0f) * px;
            const float ly = ((float)r - 3.0f) * px;
            raw_x[cnt] = lx;
            raw_y[cnt] = ly;
            sum_x += lx;
            sum_y += ly;
            cnt++;
        }
    }

    if (cnt == 0) {
        raw_x[0] = 0.0f;
        raw_y[0] = 0.0f;
        cnt = 1;
    }

    const float cx = sum_x / (float)cnt;
    const float cy = sum_y / (float)cnt;

    float max_x = 0.0f, max_y = 0.0f, max_r = 0.0f;
    for (int k = 0; k < cnt; k++) {
        const float lx = raw_x[k] - cx;
        const float ly = raw_y[k] - cy;
        b->cell_lx[k] = lx;
        b->cell_ly[k] = ly;
        max_x = fmaxf(max_x, fabsf(lx) + 0.5f * px);
        max_y = fmaxf(max_y, fabsf(ly) + 0.5f * px);
        max_r = fmaxf(max_r, fast_hypot_r(lx, ly) + 0.72f * px);
    }

    b->cell_count = cnt;
    b->half_w = max_x;
    b->half_h = max_y;
    b->bound_r = max_r;
    configure_letter_mass(b);
}

void rigid_world_init(RigidLetterWorld *world)
{
    if (!world) return;
    memset(world, 0, sizeof(*world));
    world->grabbed_idx = -1;
    world->geometry_dirty = true;
}

void rigid_world_clear(RigidLetterWorld *world)
{
    if (!world) return;
    memset(world, 0, sizeof(*world));
    world->grabbed_idx = -1;
    world->geometry_dirty = true;
}

int rigid_world_count(const RigidLetterWorld *world)
{
    if (!world) return 0;
    int c = 0;
    for (int i = 0; i < FLUID_MAX_RIGID_LETTERS; i++) {
        if (world->items[i].active) c++;
    }
    return c;
}

bool rigid_world_has_dynamic(const RigidLetterWorld *world)
{
    if (!world || world->count == 0) return false;
    for (int i = 0; i < FLUID_MAX_RIGID_LETTERS; i++) {
        const RigidLetter *b = &world->items[i];
        if (b->active && b->mode != LETTER_BODY_PIN) return true;
    }
    return false;
}

int rigid_world_spawn(RigidLetterWorld *world, char ch, int scale, LetterBodyMode mode,
                      float gx, float gy, int sim_nx, int sim_ny,
                      bool is_hero, bool float_tethered)
{
    if (!world || sim_nx <= 4 || sim_ny <= 4) return -1;

    int slot = -1;
    for (int i = 0; i < FLUID_MAX_RIGID_LETTERS; i++) {
        if (!world->items[i].active) {
            slot = i;
            break;
        }
    }
    if (slot < 0) return -1;

    RigidLetter *b = &world->items[slot];
    memset(b, 0, sizeof(*b));
    b->active = true;
    b->ch = rigid_letter_normalize_char(ch);
    b->scale = clampi_r(scale, FLUID_LETTER_MIN_SCALE, FLUID_LETTER_MAX_SCALE);
    b->mode = mode;
    b->is_hero_letter = is_hero;
    b->float_tethered = float_tethered && (mode == LETTER_BODY_FLOAT);

    build_letter_geometry(b, sim_nx, sim_ny);

    const float pad_x = fminf(b->half_w + 2.0f, (float)sim_nx * 0.45f);
    const float pad_y = fminf(b->half_h + 2.0f, (float)sim_ny * 0.45f);
    b->x = clampf_r(gx, pad_x, (float)sim_nx - pad_x);
    b->y = clampf_r(gy, pad_y, (float)sim_ny - pad_y);
    b->home_x = b->x;
    b->home_y = b->y;

    world->count = rigid_world_count(world);
    world->geometry_dirty = true;
    return slot;
}

static void spawn_single_word_row(RigidLetterWorld *world, const char *word, int scale,
                                  LetterBodyMode mode, float center_x, float center_y,
                                  int sim_nx, int sim_ny, bool is_hero, bool float_tethered)
{
    const int len = (int)strlen(word);
    if (len <= 0) return;

    int use_scale = clampi_r(scale, FLUID_LETTER_MIN_SCALE, FLUID_LETTER_MAX_SCALE);
    const float base_unit = letter_base_unit(sim_nx, sim_ny);
    while (use_scale > FLUID_LETTER_MIN_SCALE) {
        const float px = base_unit * (0.62f + 0.44f * (float)use_scale);
        const float total_w = ((float)len * 6.2f - 1.2f) * px;
        if (total_w <= (float)sim_nx * 0.82f) break;
        use_scale--;
    }

    const float px = base_unit * (0.62f + 0.44f * (float)use_scale);
    float pitch = 6.2f * px;
    const float max_span = fmaxf(4.0f, (float)sim_nx * 0.88f - 5.0f * px);
    if (len > 1 && pitch * (float)(len - 1) > max_span) {
        pitch = max_span / (float)(len - 1);
    }
    const float start_x = center_x - 0.5f * (float)(len - 1) * pitch;

    for (int i = 0; i < len; i++) {
        if (word[i] == ' ') continue;
        rigid_world_spawn(world, word[i], use_scale, mode,
                          start_x + (float)i * pitch, center_y,
                          sim_nx, sim_ny, is_hero, float_tethered);
    }
}

void rigid_world_spawn_word(RigidLetterWorld *world, const char *word, int scale,
                            LetterBodyMode mode, float center_x, float center_y,
                            int sim_nx, int sim_ny, bool is_hero, bool float_tethered)
{
    if (!world || !word || word[0] == '\0') return;
    /* Always keep the wordmark on a single horizontal line (never wrap/stack);
     * spawn_single_word_row automatically fits letter scale and pitch to sim_nx. */
    spawn_single_word_row(world, word, scale, mode, center_x, center_y,
                          sim_nx, sim_ny, is_hero, float_tethered);
}

bool rigid_world_remove(RigidLetterWorld *world, int idx)
{
    if (!world || idx < 0 || idx >= FLUID_MAX_RIGID_LETTERS) return false;
    if (!world->items[idx].active) return false;
    world->items[idx].active = false;
    if (world->grabbed_idx == idx) {
        world->grabbed_idx = -1;
        world->grab_active = false;
    }
    world->count = rigid_world_count(world);
    world->geometry_dirty = true;
    return true;
}

bool rigid_world_remove_last(RigidLetterWorld *world)
{
    if (!world) return false;
    for (int i = FLUID_MAX_RIGID_LETTERS - 1; i >= 0; i--) {
        if (world->items[i].active) {
            return rigid_world_remove(world, i);
        }
    }
    return false;
}

bool rigid_world_toggle_pin(RigidLetterWorld *world, int idx)
{
    if (!world || idx < 0 || idx >= FLUID_MAX_RIGID_LETTERS) return false;
    RigidLetter *b = &world->items[idx];
    if (!b->active) return false;
    b->mode = (b->mode == LETTER_BODY_PIN) ? LETTER_BODY_FLOAT : LETTER_BODY_PIN;
    b->float_tethered = false;
    configure_letter_mass(b);
    if (b->mode == LETTER_BODY_PIN && world->grabbed_idx == idx) {
        world->grab_active = false;
        world->grabbed_idx = -1;
    }
    world->geometry_dirty = true;
    return true;
}

bool rigid_world_move_pinned(RigidLetterWorld *world, int idx, float gx, float gy,
                             int sim_nx, int sim_ny)
{
    if (!world || idx < 0 || idx >= FLUID_MAX_RIGID_LETTERS) return false;
    RigidLetter *b = &world->items[idx];
    if (!b->active) return false;
    const float pad_x = fminf(b->half_w + 1.8f, (float)sim_nx * 0.45f);
    const float pad_y = fminf(b->half_h + 1.8f, (float)sim_ny * 0.45f);
    b->x = clampf_r(gx, pad_x, (float)sim_nx - pad_x);
    b->y = clampf_r(gy, pad_y, (float)sim_ny - pad_y);
    b->home_x = b->x;
    b->home_y = b->y;
    b->vx = 0.0f;
    b->vy = 0.0f;
    b->omega = 0.0f;
    world->geometry_dirty = true;
    return true;
}

int rigid_world_pick(const RigidLetterWorld *world, float gx, float gy, float extra_radius)
{
    if (!world) return -1;

    int best = -1;
    float best_d2 = 1e12f;

    for (int i = FLUID_MAX_RIGID_LETTERS - 1; i >= 0; i--) {
        const RigidLetter *b = &world->items[i];
        if (!b->active) continue;

        const float dx = gx - b->x;
        const float dy = gy - b->y;
        const float br = b->bound_r + extra_radius;
        if (dx * dx + dy * dy > br * br) continue;

        const float ca = cosf(-b->angle);
        const float sa = sinf(-b->angle);
        const float lx = dx * ca - dy * sa;
        const float ly = dx * sa + dy * ca;

        /* Generous grab hit against bounding box OR exact pixel proximity */
        const float pix_hit = 0.85f * b->pixel_size + extra_radius;
        const float ph2 = pix_hit * pix_hit;
        for (int k = 0; k < b->cell_count; k++) {
            const float ex = lx - b->cell_lx[k];
            const float ey = ly - b->cell_ly[k];
            const float d2 = ex * ex + ey * ey;
            if (d2 <= ph2 && d2 < best_d2) {
                best_d2 = d2;
                best = i;
            }
        }
    }

    return best;
}

bool rigid_world_grab_begin_ex(RigidLetterWorld *world, float gx, float gy, float extra_radius)
{
    if (!world) return false;
    const int idx = rigid_world_pick(world, gx, gy, extra_radius);
    if (idx < 0) return false;

    RigidLetter *b = &world->items[idx];
    if (b->mode == LETTER_BODY_PIN) {
        if (b->is_hero_letter) {
            /* Hero ASCIIUI letters start static and become dynamic floating bodies
             * as soon as the user clicks or drags them. */
            b->mode = LETTER_BODY_FLOAT;
            b->float_tethered = false;
            configure_letter_mass(b);
        } else {
            /* Keep user-pinned dams and pachinko pegs static on click (right-click unpins). */
            return false;
        }
    }

    b->float_tethered = false;
    const float dx = gx - b->x;
    const float dy = gy - b->y;
    const float ca = cosf(-b->angle);
    const float sa = sinf(-b->angle);

    world->grabbed_idx = idx;
    world->grab_lx = dx * ca - dy * sa;
    world->grab_ly = dx * sa + dy * ca;
    world->grab_target_x = gx;
    world->grab_target_y = gy;
    world->grab_active = true;
    return true;
}

bool rigid_world_grab_begin(RigidLetterWorld *world, float gx, float gy)
{
    return rigid_world_grab_begin_ex(world, gx, gy, 1.2f);
}

void rigid_world_grab_move(RigidLetterWorld *world, float gx, float gy)
{
    if (!world || !world->grab_active) return;
    world->grab_target_x = gx;
    world->grab_target_y = gy;
}

void rigid_world_grab_end(RigidLetterWorld *world)
{
    if (!world) return;
    world->grab_active = false;
    world->grabbed_idx = -1;
}

/* ============================================================================
 * Rasterize Active Letters into Simulation Solid SDF & Rigid Surface Velocity
 * ============================================================================ */

void rigid_world_rasterize_sdf(const RigidLetterWorld *world, int nx, int ny,
                               float *rigid_sdf, float *rigid_vx, float *rigid_vy)
{
    const int n = nx * ny;
    for (int i = 0; i < n; i++) {
        rigid_sdf[i] = 1000.0f;
        rigid_vx[i] = 0.0f;
        rigid_vy[i] = 0.0f;
    }

    if (!world || world->count == 0) return;

    for (int bi = 0; bi < FLUID_MAX_RIGID_LETTERS; bi++) {
        const RigidLetter *b = &world->items[bi];
        if (!b->active) continue;

        const float ca = cosf(b->angle);
        const float sa = sinf(b->angle);
        const float half_p = 0.54f * b->pixel_size;
        const float influence = half_p + 2.2f;

        for (int k = 0; k < b->cell_count; k++) {
            const float rx = b->cell_lx[k] * ca - b->cell_ly[k] * sa;
            const float ry = b->cell_lx[k] * sa + b->cell_ly[k] * ca;
            const float wx = b->x + rx;
            const float wy = b->y + ry;

            const float svx = b->vx - b->omega * ry;
            const float svy = b->vy + b->omega * rx;

            const int x0 = clampi_r((int)floorf(wx - influence), 1, nx - 2);
            const int x1 = clampi_r((int)ceilf(wx + influence), 1, nx - 2);
            const int y0 = clampi_r((int)floorf(wy - influence), 1, ny - 2);
            const int y1 = clampi_r((int)ceilf(wy + influence), 1, ny - 2);

            for (int j = y0; j <= y1; j++) {
                const float dy = ((float)j + 0.5f) - wy;
                const int row = j * nx;
                for (int i = x0; i <= x1; i++) {
                    const float dx = ((float)i + 0.5f) - wx;
                    /* Oriented rounded-square SDF in pixel frame */
                    const float lx = fabsf(dx * ca + dy * sa) - half_p;
                    const float ly = fabsf(-dx * sa + dy * ca) - half_p;
                    const float ox = fmaxf(lx, 0.0f);
                    const float oy = fmaxf(ly, 0.0f);
                    const float dist = fast_hypot_r(ox, oy) + fminf(fmaxf(lx, ly), 0.0f);
                    const int idx = row + i;
                    if (dist < rigid_sdf[idx]) {
                        rigid_sdf[idx] = dist;
                        rigid_vx[idx] = svx;
                        rigid_vy[idx] = svy;
                    }
                }
            }
        }
    }
}

/* ============================================================================
 * Two-Way Fluid Forces + Rigid-Rigid & Wall Collision Solver
 * ============================================================================ */

static inline float sample_grid(const float *f, int nx, int ny, float x, float y)
{
    const int i = clampi_r((int)x, 0, nx - 1);
    const int j = clampi_r((int)y, 0, ny - 1);
    return f[j * nx + i];
}

static void apply_impulse(RigidLetter *b, float jx, float jy, float rx, float ry)
{
    if (b->inv_mass <= 0.0f) return;
    b->vx += jx * b->inv_mass;
    b->vy += jy * b->inv_mass;
    b->omega += (rx * jy - ry * jx) * b->inv_inertia;
}

static void resolve_wall_contact(RigidLetter *b, float wx, float wy,
                                 float nx_n, float ny_n, float pen,
                                 float *impact_foam, int nx, int ny)
{
    if (b->inv_mass <= 0.0f || pen <= 0.0f) return;

    const float rx = wx - b->x;
    const float ry = wy - b->y;
    const float vpx = b->vx - b->omega * ry;
    const float vpy = b->vy + b->omega * rx;
    const float vn = vpx * nx_n + vpy * ny_n;

    /* Position separation */
    b->x += nx_n * pen * 0.65f;
    b->y += ny_n * pen * 0.65f;

    if (vn < 0.0f) {
        const float r_cross_n = rx * ny_n - ry * nx_n;
        const float k_n = b->inv_mass + r_cross_n * r_cross_n * b->inv_inertia;
        const float rest = (vn < -8.0f) ? 0.20f : 0.0f;
        const float jn = -(1.0f + rest) * vn / fmaxf(k_n, 1e-6f);
        apply_impulse(b, nx_n * jn, ny_n * jn, rx, ry);

        /* Tangential Coulomb friction */
        const float tx = -ny_n;
        const float ty = nx_n;
        const float vt = vpx * tx + vpy * ty;
        const float r_cross_t = rx * ty - ry * tx;
        const float k_t = b->inv_mass + r_cross_t * r_cross_t * b->inv_inertia;
        float jt = -vt / fmaxf(k_t, 1e-6f);
        const float max_f = 0.35f * jn;
        jt = clampf_r(jt, -max_f, max_f);
        apply_impulse(b, tx * jt, ty * jt, rx, ry);

        if (fabsf(vn) > 12.0f && impact_foam) {
            const int ci = clampi_r((int)wx, 1, nx - 2);
            const int cj = clampi_r((int)wy, 1, ny - 2);
            const float fval = clampf_r(fabsf(vn) * 0.03f, 0.0f, 1.0f);
            if (fval > impact_foam[cj * nx + ci]) impact_foam[cj * nx + ci] = fval;
            if (fval > b->splash_flash) b->splash_flash = fval;
        }
    }
}

static inline void eval_gravity_at(const RigidGravityField *grav, float wx, float wy,
                                   float *out_gx, float *out_gy, float *out_dist)
{
    if (!grav->is_point) {
        *out_gx = grav->gx;
        *out_gy = grav->gy;
        if (out_dist) *out_dist = 1e6f;
        return;
    }
    const float dx = grav->point_x - wx;
    const float dy = grav->point_y - wy;
    const float d2 = dx * dx + dy * dy;
    const float soft2 = grav->soft_r * grav->soft_r;
    const float denom = sqrtf(d2 + soft2);
    if (denom > 1e-5f && grav->mag > 0.0f) {
        const float scale = grav->mag / denom;
        *out_gx = dx * scale;
        *out_gy = dy * scale;
    } else {
        *out_gx = 0.0f;
        *out_gy = 0.0f;
    }
    if (out_dist) *out_dist = sqrtf(d2);
}

static inline void sample_probe_rgba(const uint8_t *probe, int pw, int ph,
                                     int nx, int ny, float wx, float wy,
                                     float vel_scale,
                                     float *out_d, float *out_u, float *out_v)
{
    if (!probe || pw <= 0 || ph <= 0) {
        *out_d = 0.0f;
        *out_u = 0.0f;
        *out_v = 0.0f;
        return;
    }
    const int pi = clampi_r((int)(wx * (float)pw / (float)nx), 0, pw - 1);
    const int pj = clampi_r((int)(wy * (float)ph / (float)ny), 0, ph - 1);
    const uint8_t *px = probe + (pj * pw + pi) * 4;
    *out_d = (float)px[0] * (1.6f / 255.0f);
    *out_u = ((float)px[1] - 128.0f) * (vel_scale / 127.0f);
    *out_v = ((float)px[2] - 128.0f) * (vel_scale / 127.0f);
}

static bool rigid_world_step_impl(RigidLetterWorld *world,
                                  int nx, int ny,
                                  const float *density,
                                  const float *u,
                                  const float *v,
                                  const uint8_t *probe_rgba,
                                  int probe_w, int probe_h,
                                  const float *solid_sdf,
                                  const float *user_wall_sdf,
                                  float *impact_foam,
                                  const RigidGravityField *grav,
                                  float dt)
{
    if (!world || !grav || world->count == 0 || dt <= 0.0f) return false;

    const int nxp = nx + 1;
    const bool use_probe = (probe_rgba != NULL && probe_w > 0 && probe_h > 0);
    const float char_dim = fmaxf((float)nx, (float)ny);
    const float probe_vel_scale = fmaxf(14.0f, char_dim * 0.26f);
    const float max_lin_v = char_dim * 0.70f;
    const float max_omega = 10.0f;
    const float unif_g_mag = fast_hypot_r(grav->gx, grav->gy);
    const float unif_g_dir_x = (unif_g_mag > 1e-4f) ? (grav->gx / unif_g_mag) : 0.0f;
    const float unif_g_dir_y = (unif_g_mag > 1e-4f) ? (grav->gy / unif_g_mag) : 1.0f;
    bool any_dynamic_moved = false;

    /* 1. Fluid buoyancy, hydrodynamic drag/torque, gravity, tether, and grab spring */
    for (int i = 0; i < FLUID_MAX_RIGID_LETTERS; i++) {
        RigidLetter *b = &world->items[i];
        if (!b->active) continue;

        b->splash_flash *= expf(-dt * 5.0f);
        if (b->splash_flash < 0.01f) b->splash_flash = 0.0f;

        if (b->mode == LETTER_BODY_PIN) continue;
        any_dynamic_moved = true;

        const bool is_grav_anchor = (grav->is_point && grav->anchor_letter_idx == i);

        float body_gx = 0.0f, body_gy = 0.0f;
        if (!is_grav_anchor) {
            eval_gravity_at(grav, b->x, b->y, &body_gx, &body_gy, NULL);
        }

        float fx = b->mass * body_gx;
        float fy = b->mass * body_gy;
        float torque = 0.0f;

        const float ca = cosf(b->angle);
        const float sa = sinf(b->angle);
        const float pix_area = b->pixel_size * b->pixel_size;
        float sub_sum = 0.0f;
        float max_rel_spd = 0.0f;

        /* 8-direction ring just outside the glyph stroke + downward hydrostatic check.
         * When sampling the coarse GPU probe, ensure the ring clears at least one full
         * probe texel so the letter's own zero-density solid shadow doesn't dilute buoyancy. */
        const float pr = 0.72f * b->pixel_size + 0.90f;
        const float probe_cx = use_probe ? ((float)nx / (float)probe_w) : 0.0f;
        const float probe_cy = use_probe ? ((float)ny / (float)probe_h) : 0.0f;
        const float pr_x = fmaxf(pr, probe_cx * 1.10f);
        const float pr_y = fmaxf(pr, probe_cy * 1.10f);
        const float prd_x = pr_x * 0.70710678f;
        const float prd_y = pr_y * 0.70710678f;
        const float off_x[8] = {  pr_x, -pr_x,  0.0f,  0.0f,  prd_x, -prd_x,  prd_x, -prd_x };
        const float off_y[8] = {  0.0f,  0.0f,  pr_y, -pr_y,  prd_y,  prd_y, -prd_y, -prd_y };
        const float support_dist = fmaxf(b->pixel_size + 2.2f, fmaxf(probe_cx, probe_cy) * 1.25f);

        for (int k = 0; k < b->cell_count; k++) {
            const float rx = b->cell_lx[k] * ca - b->cell_ly[k] * sa;
            const float ry = b->cell_lx[k] * sa + b->cell_ly[k] * ca;
            const float wx = b->x + rx;
            const float wy = b->y + ry;

            /* Average water fill over surrounding NON-SOLID cells so a single trapped
             * droplet inside a letter notch cannot spoof full submersion in mid-air. */
            float fill_sum = 0.0f;
            int open_cnt = 0;
            int wet_cnt = 0;
            float fu_sum = 0.0f;
            float fv_sum = 0.0f;
            float w_sum = 0.0f;

            for (int s = 0; s < 8; s++) {
                const float sx = wx + off_x[s];
                const float sy = wy + off_y[s];
                const int si = clampi_r((int)sx, 0, nx - 1);
                const int sj = clampi_r((int)sy, 0, ny - 1);
                const int sidx = sj * nx + si;
                if (solid_sdf && solid_sdf[sidx] <= 0.0f) continue;

                open_cnt++;
                float ds = 0.0f, su = 0.0f, sv = 0.0f;
                if (use_probe) {
                    sample_probe_rgba(probe_rgba, probe_w, probe_h, nx, ny, sx, sy,
                                      probe_vel_scale, &ds, &su, &sv);
                } else if (density && u && v) {
                    ds = density[sidx];
                    if (ds > 0.25f) {
                        su = 0.5f * (u[sj * nxp + si] + u[sj * nxp + si + 1]);
                        sv = 0.5f * (v[sj * nx + si] + v[(sj + 1) * nx + si]);
                    }
                }
                const float f_cell = clampf_r(ds / 0.90f, 0.0f, 1.0f);
                fill_sum += f_cell;
                if (ds > 0.25f) {
                    wet_cnt++;
                    fu_sum += su * f_cell;
                    fv_sum += sv * f_cell;
                    w_sum += f_cell;
                }
            }

            /* Require at least 2 open & wet neighbors and normalize by at least 4 samples
             * so a tiny droplet trapped in the seam between two touching letters cannot
             * spoof full submersion or water drag in mid-air. */
            if (open_cnt < 2 || wet_cnt < 2) continue;

            const float avg_fill = fill_sum / fmaxf((float)open_cnt, 4.0f);
            if (avg_fill < 0.22f) continue;

            float loc_gx = 0.0f, loc_gy = 0.0f, g_dist = 1e6f;
            float loc_g_mag = 0.0f;
            float g_dir_x = unif_g_dir_x;
            float g_dir_y = unif_g_dir_y;

            if (!is_grav_anchor) {
                if (grav->is_point) {
                    eval_gravity_at(grav, wx, wy, &loc_gx, &loc_gy, &g_dist);
                    loc_g_mag = fast_hypot_r(loc_gx, loc_gy);
                    if (loc_g_mag > 1e-4f) {
                        g_dir_x = loc_gx / loc_g_mag;
                        g_dir_y = loc_gy / loc_g_mag;
                    }
                } else {
                    loc_gx = grav->gx;
                    loc_gy = grav->gy;
                    loc_g_mag = unif_g_mag;
                }
            }

            /* Hydrostatic support check: free-falling droplets in mid-air are weightless
             * and cannot exert buoyancy. Require connected fluid, floor, or gravity core along +g. */
            float buoy_gate = 0.0f;
            if (loc_g_mag > 1e-4f) {
                const float bx1 = wx + g_dir_x * support_dist;
                const float by1 = wy + g_dir_y * support_dist;
                const float bx2 = wx + g_dir_x * (support_dist * 1.85f);
                const float by2 = wy + g_dir_y * (support_dist * 1.85f);
                const bool near_floor = (bx1 < 2.2f || bx1 > (float)nx - 2.2f ||
                                         by1 < 2.2f || by1 > (float)ny - 2.2f ||
                                         bx2 < 2.2f || bx2 > (float)nx - 2.2f ||
                                         by2 < 2.2f || by2 > (float)ny - 2.2f);
                const bool near_core = (grav->is_point && g_dist <= support_dist + 2.0f);
                float d_b1 = 0.0f, d_b2 = 0.0f, dummy_u = 0.0f, dummy_v = 0.0f;
                if (use_probe) {
                    sample_probe_rgba(probe_rgba, probe_w, probe_h, nx, ny, bx1, by1,
                                      probe_vel_scale, &d_b1, &dummy_u, &dummy_v);
                    sample_probe_rgba(probe_rgba, probe_w, probe_h, nx, ny, bx2, by2,
                                      probe_vel_scale, &d_b2, &dummy_u, &dummy_v);
                } else if (density) {
                    d_b1 = sample_grid(density, nx, ny, bx1, by1);
                    d_b2 = sample_grid(density, nx, ny, bx2, by2);
                }
                /* Only static painted walls (user_wall_sdf), tank boundaries, gravity core,
                 * or connected water provide hydrostatic support—never another falling letter. */
                const float uw_b1 = user_wall_sdf ? sample_grid(user_wall_sdf, nx, ny, bx1, by1) : 1.0f;
                const float d_sup = fmaxf(d_b1, d_b2);
                if (near_floor || near_core || uw_b1 <= 0.0f) {
                    buoy_gate = 1.0f;
                } else if (d_sup > 0.22f) {
                    buoy_gate = clampf_r((d_sup - 0.18f) / 0.55f, 0.0f, 1.0f);
                }
            }

            const float sub = clampf_r((avg_fill - 0.12f) / 0.78f, 0.0f, 1.0f);
            sub_sum += sub;

            /* Buoyancy: strictly bounded <= 1.0 * water weight, gated by hydrostatic support */
            const float b_sub = sub * buoy_gate;
            const float bfx = -b_sub * pix_area * loc_gx;
            const float bfy = -b_sub * pix_area * loc_gy;

            const float fu = (w_sum > 1e-4f) ? (fu_sum / w_sum) : 0.0f;
            const float fv = (w_sum > 1e-4f) ? (fv_sum / w_sum) : 0.0f;

            const float vpx = b->vx - b->omega * ry;
            const float vpy = b->vy + b->omega * rx;
            const float rvx = fu - vpx;
            const float rvy = fv - vpy;
            const float rspd = fast_hypot_r(rvx, rvy);
            if (rspd > max_rel_spd) max_rel_spd = rspd;

            /* Stable hydrodynamic drag force (active when immersed, even for zero-g/anchor bodies) */
            const float drag_sub = (is_grav_anchor || loc_g_mag <= 1e-4f) ? sub : b_sub;
            const float drag_k = fminf(3.0f * drag_sub * pix_area,
                                       (0.28f * b->density_ratio * pix_area) / fmaxf(dt, 1e-4f));
            const float dfx = drag_k * rvx;
            const float dfy = drag_k * rvy;

            const float tfx = bfx + dfx;
            const float tfy = bfy + dfy;
            fx += tfx;
            fy += tfy;
            torque += rx * tfy - ry * tfx;

            /* Impact foam on fast splash entry */
            if (rspd > (float)ny * 0.24f) {
                const float intensity = clampf_r((rspd - (float)ny * 0.24f) / ((float)ny * 0.45f), 0.0f, 1.0f);
                if (impact_foam) {
                    const int ci = clampi_r((int)wx, 1, nx - 2);
                    const int cj = clampi_r((int)wy, 1, ny - 2);
                    if (intensity > impact_foam[cj * nx + ci]) {
                        impact_foam[cj * nx + ci] = intensity;
                    }
                }
                if (intensity > b->splash_flash) {
                    b->splash_flash = intensity;
                }
            }
        }

        /* Release gentle float-in-place tether if slammed hard by a wave */
        if (b->float_tethered && max_rel_spd > (float)ny * 0.55f) {
            b->float_tethered = false;
        }

        /* Gentle float-in-place stabilizer for the initial floating ASCIIUI wordmark:
         * vertical buoyancy & wave bobbing stay 100% physical while horizontal drift
         * and orientation softly stay readable until the user grabs & throws a letter. */
        if (b->float_tethered) {
            fx += b->mass * ((b->home_x - b->x) * 2.4f - b->vx * 1.6f);
            torque += b->inertia * (-b->angle * 8.5f - b->omega * 3.6f);
        }

        /* Interactive mouse grab & throw spring */
        if (world->grab_active && world->grabbed_idx == i) {
            const float rx = world->grab_lx * ca - world->grab_ly * sa;
            const float ry = world->grab_lx * sa + world->grab_ly * ca;
            const float gx_pt = b->x + rx;
            const float gy_pt = b->y + ry;
            const float vpx = b->vx - b->omega * ry;
            const float vpy = b->vy + b->omega * rx;

            const float err_x = world->grab_target_x - gx_pt;
            const float err_y = world->grab_target_y - gy_pt;

            /* Critically damped spring scaled to mass, capped to prevent tunneling */
            const float kp = 260.0f;
            const float kd = 24.0f;
            float sfx = b->mass * (err_x * kp - vpx * kd);
            float sfy = b->mass * (err_y * kp - vpy * kd);
            const float max_f = b->mass * char_dim * 24.0f;
            const float smag2 = sfx * sfx + sfy * sfy;
            if (smag2 > max_f * max_f) {
                const float inv_s = max_f / sqrtf(smag2);
                sfx *= inv_s;
                sfy *= inv_s;
            }
            fx += sfx;
            fy += sfy;
            torque += (rx * sfy - ry * sfx) * 0.45f;
        }

        /* Semi-implicit Euler integration + calm water/air damping */
        b->vx += (fx * b->inv_mass) * dt;
        b->vy += (fy * b->inv_mass) * dt;
        b->omega += (torque * b->inv_inertia) * dt;

        const float avg_sub = sub_sum / (float)b->cell_count;
        const float lin_damp = expf(-dt * (0.28f + 1.85f * avg_sub));
        const float ang_damp = expf(-dt * (0.55f + 3.20f * avg_sub));
        b->vx *= lin_damp;
        b->vy *= lin_damp;
        b->omega *= ang_damp;

        const float spd2 = b->vx * b->vx + b->vy * b->vy;
        if (spd2 > max_lin_v * max_lin_v) {
            const float inv_s = max_lin_v / sqrtf(spd2);
            b->vx *= inv_s;
            b->vy *= inv_s;
        }
        b->omega = clampf_r(b->omega, -max_omega, max_omega);

        b->x += b->vx * dt;
        b->y += b->vy * dt;
        b->angle += b->omega * dt;

        /* Keep angle wrapped in [-pi, pi] */
        if (b->angle > 3.14159265f) b->angle -= 6.28318530f;
        if (b->angle < -3.14159265f) b->angle += 6.28318530f;
    }

    if (!any_dynamic_moved) {
        return false;
    }

    /* 2. Sequential-impulse collision passes (tank boundaries, painted walls, letter-letter) */
    for (int iter = 0; iter < 3; iter++) {
        /* 2a. Tank walls & user-painted walls */
        for (int i = 0; i < FLUID_MAX_RIGID_LETTERS; i++) {
            RigidLetter *b = &world->items[i];
            if (!b->active || b->inv_mass <= 0.0f) continue;

            const float ca = cosf(b->angle);
            const float sa = sinf(b->angle);
            const float r_pix = 0.52f * b->pixel_size;
            const float min_x = 1.6f + r_pix;
            const float max_x = (float)nx - 1.6f - r_pix;
            const float min_y = 1.6f + r_pix;
            const float max_y = (float)ny - 1.6f - r_pix;

            for (int k = 0; k < b->cell_count; k++) {
                const float wx = b->x + (b->cell_lx[k] * ca - b->cell_ly[k] * sa);
                const float wy = b->y + (b->cell_lx[k] * sa + b->cell_ly[k] * ca);

                if (wx < min_x)      resolve_wall_contact(b, wx, wy,  1.0f,  0.0f, min_x - wx, impact_foam, nx, ny);
                else if (wx > max_x) resolve_wall_contact(b, wx, wy, -1.0f,  0.0f, wx - max_x, impact_foam, nx, ny);

                if (wy < min_y)      resolve_wall_contact(b, wx, wy,  0.0f,  1.0f, min_y - wy, impact_foam, nx, ny);
                else if (wy > max_y) resolve_wall_contact(b, wx, wy,  0.0f, -1.0f, wy - max_y, impact_foam, nx, ny);

                /* Painted user walls */
                if (user_wall_sdf) {
                    const int ci = clampi_r((int)wx, 1, nx - 2);
                    const int cj = clampi_r((int)wy, 1, ny - 2);
                    const int idx = cj * nx + ci;
                    const float sd = user_wall_sdf[idx];
                    if (sd < r_pix) {
                        float gx = user_wall_sdf[idx + 1] - user_wall_sdf[idx - 1];
                        float gy = user_wall_sdf[idx + nx] - user_wall_sdf[idx - nx];
                        const float gl = fast_hypot_r(gx, gy);
                        if (gl > 1e-4f) {
                            resolve_wall_contact(b, wx, wy, gx / gl, gy / gl,
                                                 r_pix - sd, impact_foam, nx, ny);
                        }
                    }
                }
            }
        }

        /* 2b. Letter <-> Letter collisions (bounded O(N^2), N <= 24) */
        for (int i = 0; i < FLUID_MAX_RIGID_LETTERS; i++) {
            RigidLetter *a = &world->items[i];
            if (!a->active) continue;

            for (int j = i + 1; j < FLUID_MAX_RIGID_LETTERS; j++) {
                RigidLetter *b = &world->items[j];
                if (!b->active) continue;
                if (a->inv_mass <= 0.0f && b->inv_mass <= 0.0f) continue;

                const float bdx = b->x - a->x;
                const float bdy = b->y - a->y;
                const float rsum = a->bound_r + b->bound_r;
                if (bdx * bdx + bdy * bdy > rsum * rsum) continue;

                const float ca_a = cosf(a->angle), sa_a = sinf(a->angle);
                const float ca_b = cosf(b->angle), sa_b = sinf(b->angle);
                const float rad = 0.50f * (a->pixel_size + b->pixel_size);
                const float rad2 = rad * rad;

                /* Compute penetration-weighted average normal & contact point across all
                 * overlapping pixel pairs so flat letter edges slide smoothly instead of
                 * snagging on individual circle-pixel "gear teeth". */
                float max_pen = 0.0f;
                float sum_w = 0.0f;
                float sum_nx = 0.0f, sum_ny = 0.0f;
                float sum_cx = 0.0f, sum_cy = 0.0f;

                for (int ka = 0; ka < a->cell_count; ka++) {
                    const float ax = a->x + (a->cell_lx[ka] * ca_a - a->cell_ly[ka] * sa_a);
                    const float ay = a->y + (a->cell_lx[ka] * sa_a + a->cell_ly[ka] * ca_a);
                    for (int kb = 0; kb < b->cell_count; kb++) {
                        const float bx = b->x + (b->cell_lx[kb] * ca_b - b->cell_ly[kb] * sa_b);
                        const float by = b->y + (b->cell_lx[kb] * sa_b + b->cell_ly[kb] * ca_b);
                        const float dx = bx - ax;
                        const float dy = by - ay;
                        const float d2 = dx * dx + dy * dy;
                        if (d2 < rad2) {
                            if (d2 > 1e-8f) {
                                const float d = sqrtf(d2);
                                const float pen = rad - d;
                                if (pen > max_pen) max_pen = pen;
                                const float inv_d = 1.0f / d;
                                sum_nx += (dx * inv_d) * pen;
                                sum_ny += (dy * inv_d) * pen;
                                sum_cx += 0.5f * (ax + bx) * pen;
                                sum_cy += 0.5f * (ay + by) * pen;
                                sum_w += pen;
                            } else {
                                /* Exact pixel overlap (e.g. identical letters spawned at same spot) */
                                const float pen = rad;
                                if (pen > max_pen) max_pen = pen;
                                sum_cx += ax * pen;
                                sum_cy += ay * pen;
                                sum_w += pen;
                            }
                        }
                    }
                }

                if (max_pen <= 0.0f || sum_w <= 1e-6f) continue;

                float best_nx, best_ny;
                const float nlen = fast_hypot_r(sum_nx, sum_ny);
                if (nlen > 1e-5f) {
                    best_nx = sum_nx / nlen;
                    best_ny = sum_ny / nlen;
                } else {
                    /* Deterministic tie-break normal so coincident symmetric letters separate cleanly */
                    const float tie_ang = (float)((i * 7 + j * 13) & 15) * (6.2831853f / 16.0f);
                    best_nx = cosf(tie_ang);
                    best_ny = sinf(tie_ang);
                }
                const float best_cx = sum_cx / sum_w;
                const float best_cy = sum_cy / sum_w;

                const float inv_m_sum = a->inv_mass + b->inv_mass;
                const float slop = 0.04f * rad;
                const float eff_pen = fmaxf(0.0f, max_pen - slop);
                const float corr = eff_pen * 0.50f / inv_m_sum;
                a->x -= best_nx * corr * a->inv_mass;
                a->y -= best_ny * corr * a->inv_mass;
                b->x += best_nx * corr * b->inv_mass;
                b->y += best_ny * corr * b->inv_mass;

                const float rax = best_cx - a->x;
                const float ray = best_cy - a->y;
                const float rbx = best_cx - b->x;
                const float rby = best_cy - b->y;

                const float vax = a->vx - a->omega * ray;
                const float vay = a->vy + a->omega * rax;
                const float vbx = b->vx - b->omega * rby;
                const float vby = b->vy + b->omega * rbx;

                const float rvx = vbx - vax;
                const float rvy = vby - vay;
                const float vn = rvx * best_nx + rvy * best_ny;

                /* A strong collision breaks the gentle float-in-place tether */
                if (fabsf(vn) > 6.0f) {
                    a->float_tethered = false;
                    b->float_tethered = false;
                }

                if (vn < 0.0f) {
                    const float ran = rax * best_ny - ray * best_nx;
                    const float rbn = rbx * best_ny - rby * best_nx;
                    const float kn = inv_m_sum +
                        ran * ran * a->inv_inertia +
                        rbn * rbn * b->inv_inertia;
                    const float rest = (vn < -6.0f) ? 0.24f : 0.0f;
                    const float jn = -(1.0f + rest) * vn / fmaxf(kn, 1e-6f);

                    apply_impulse(a, -best_nx * jn, -best_ny * jn, rax, ray);
                    apply_impulse(b,  best_nx * jn,  best_ny * jn, rbx, rby);

                    /* Light sliding friction so touching falling letters don't brake each other */
                    const float tx = -best_ny;
                    const float ty = best_nx;
                    const float vt = rvx * tx + rvy * ty;
                    const float rat = rax * ty - ray * tx;
                    const float rbt = rbx * ty - rby * tx;
                    const float kt = inv_m_sum +
                        rat * rat * a->inv_inertia +
                        rbt * rbt * b->inv_inertia;
                    float jt = -vt / fmaxf(kt, 1e-6f);
                    const float max_f = 0.10f * jn;
                    jt = clampf_r(jt, -max_f, max_f);

                    apply_impulse(a, -tx * jt, -ty * jt, rax, ray);
                    apply_impulse(b,  tx * jt,  ty * jt, rbx, rby);
                }
            }
        }
    }

    return true;
}

bool rigid_world_step(RigidLetterWorld *world,
                      int nx, int ny,
                      const float *density,
                      const float *u,
                      const float *v,
                      const float *solid_sdf,
                      const float *user_wall_sdf,
                      float *impact_foam,
                      const RigidGravityField *grav,
                      float dt)
{
    return rigid_world_step_impl(world, nx, ny, density, u, v,
                                 NULL, 0, 0,
                                 solid_sdf, user_wall_sdf, impact_foam, grav, dt);
}

bool rigid_world_step_probe(RigidLetterWorld *world,
                            int nx, int ny,
                            const uint8_t *probe_rgba,
                            int probe_w, int probe_h,
                            const float *solid_sdf,
                            const float *user_wall_sdf,
                            const RigidGravityField *grav,
                            float dt)
{
    return rigid_world_step_impl(world, nx, ny, NULL, NULL, NULL,
                                 probe_rgba, probe_w, probe_h,
                                 solid_sdf, user_wall_sdf, NULL, grav, dt);
}
