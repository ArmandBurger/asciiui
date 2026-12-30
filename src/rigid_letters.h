#ifndef ASCIIUI_RIGID_LETTERS_H
#define ASCIIUI_RIGID_LETTERS_H

#include <stdbool.h>
#include <stdint.h>

/* Hard performance guardrails so users cannot overload the simulation */
#define FLUID_MAX_RIGID_LETTERS  24
#define FLUID_MAX_FLOW_EMITTERS   4
#define FLUID_MAX_FLOW_DRAINS     4
#define FLUID_LETTER_MIN_SCALE    1
#define FLUID_LETTER_MAX_SCALE    4
#define FLUID_LETTER_MAX_CELLS   35 /* 5x7 bitmap */

typedef enum {
    LETTER_BODY_FLOAT = 0, /* Buoyant cork-like body (floats & rides waves) */
    LETTER_BODY_SINK  = 1, /* Heavy stone-like body (sinks & splashes hard) */
    LETTER_BODY_PIN   = 2, /* Static pinned obstacle (custom dams/ramps/pegs) */
    LETTER_BODY_COUNT
} LetterBodyMode;

typedef struct {
    bool active;
    char ch;
    int scale;                 /* 1..4 */
    LetterBodyMode mode;
    bool is_hero_letter;
    bool float_tethered;       /* Gentle float-in-place anchor until grabbed/thrown */
    float home_x;
    float home_y;

    /* Rigid-body state in simulation grid coordinates (0..nx, 0..ny) */
    float x, y;
    float angle;
    float vx, vy;
    float omega;

    /* Precomputed geometry & mass properties */
    float pixel_size;
    float half_w, half_h;
    float bound_r;
    float mass;
    float inv_mass;
    float inertia;
    float inv_inertia;
    float density_ratio;

    /* Occupied 5x7 glyph pixel centers in local space relative to CoM */
    int cell_count;
    float cell_lx[FLUID_LETTER_MAX_CELLS];
    float cell_ly[FLUID_LETTER_MAX_CELLS];

    /* Visual impact feedback [0..1] */
    float splash_flash;
} RigidLetter;

typedef struct {
    RigidLetter items[FLUID_MAX_RIGID_LETTERS];
    int count;
    bool geometry_dirty;

    /* Active mouse grab / throw state */
    int grabbed_idx;
    float grab_lx;
    float grab_ly;
    float grab_target_x;
    float grab_target_y;
    bool grab_active;
} RigidLetterWorld;

/* Glyph bitmap helpers (5x7 font covering A-Z, 0-9, and symbols) */
bool rigid_letter_char_supported(char ch);
char rigid_letter_normalize_char(char ch);
const uint8_t *rigid_letter_glyph_rows(char ch);
const char *letter_body_mode_name(LetterBodyMode mode);
const char *letter_body_mode_short(LetterBodyMode mode);

/* World management */
void rigid_world_init(RigidLetterWorld *world);
void rigid_world_clear(RigidLetterWorld *world);
int rigid_world_count(const RigidLetterWorld *world);
bool rigid_world_has_dynamic(const RigidLetterWorld *world);

/* Returns spawned slot index [0..FLUID_MAX_RIGID_LETTERS-1], or -1 if at hard cap */
int rigid_world_spawn(RigidLetterWorld *world, char ch, int scale, LetterBodyMode mode,
                      float gx, float gy, int sim_nx, int sim_ny,
                      bool is_hero, bool float_tethered);
void rigid_world_spawn_word(RigidLetterWorld *world, const char *word, int scale,
                            LetterBodyMode mode, float center_x, float center_y,
                            int sim_nx, int sim_ny, bool is_hero, bool float_tethered);
bool rigid_world_remove(RigidLetterWorld *world, int idx);
bool rigid_world_remove_last(RigidLetterWorld *world);
bool rigid_world_toggle_pin(RigidLetterWorld *world, int idx);
bool rigid_world_move_pinned(RigidLetterWorld *world, int idx, float gx, float gy,
                             int sim_nx, int sim_ny);

/* Gravity field descriptor supporting both directional (top/bottom/left/right)
 * and radial point gravity (free point or anchored to a rigid letter). */
typedef struct {
    bool is_point;
    float gx, gy;          /* Uniform acceleration vector when !is_point */
    float point_x, point_y;/* Attractor center in sim grid coords when is_point */
    float mag;             /* Radial pull magnitude when is_point */
    float soft_r;          /* Core softening radius to prevent center singularity */
    int anchor_letter_idx; /* >= 0 if bound to items[idx] (skips self-gravity) */
} RigidGravityField;

/* Hit testing & grab/throw interaction */
int rigid_world_pick(const RigidLetterWorld *world, float gx, float gy, float extra_radius);
bool rigid_world_grab_begin(RigidLetterWorld *world, float gx, float gy);
bool rigid_world_grab_begin_ex(RigidLetterWorld *world, float gx, float gy, float extra_radius);
void rigid_world_grab_move(RigidLetterWorld *world, float gx, float gy);
void rigid_world_grab_end(RigidLetterWorld *world);

/* Fluid coupling & physics integration */
void rigid_world_rasterize_sdf(const RigidLetterWorld *world, int nx, int ny,
                               float *rigid_sdf, float *rigid_vx, float *rigid_vy);

/* Returns true if any dynamic letter moved (or is moving) so the caller knows
 * whether rigid_sdf and variational face apertures need to be rebuilt. */
bool rigid_world_step(RigidLetterWorld *world,
                      int nx, int ny,
                      const float *density,
                      const float *u,
                      const float *v,
                      const float *solid_sdf,
                      const float *user_wall_sdf,
                      float *impact_foam,
                      const RigidGravityField *grav,
                      float dt);

/* Variant for GPU fluid solver: samples fluid (dens, vx, vy) from a compact
 * downsampled RGBA8 probe buffer instead of full-resolution CPU MAC arrays. */
bool rigid_world_step_probe(RigidLetterWorld *world,
                            int nx, int ny,
                            const uint8_t *probe_rgba,
                            int probe_w, int probe_h,
                            const float *solid_sdf,
                            const float *user_wall_sdf,
                            const RigidGravityField *grav,
                            float dt);

#endif /* ASCIIUI_RIGID_LETTERS_H */
