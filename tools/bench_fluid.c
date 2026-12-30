#include "config.h"
#include "fluid_sim.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Bitwise IEEE-754 finiteness check immune to -ffast-math / -ffinite-math-only */
static bool f32_is_finite_bits(float v)
{
    uint32_t bits = 0;
    memcpy(&bits, &v, sizeof(bits));
    return (bits & 0x7F800000u) != 0x7F800000u;
}

static void bench_quality(SimQuality q)
{
    AppSettings s;
    settings_set_defaults(&s);
    s.sim_quality = q;
    s.sim_preset = SIM_PRESET_FLOATING_LOGO;

    FluidSim sim;
    if (!fluid_sim_init(&sim, q)) {
        fprintf(stderr, "init failed\n");
        exit(1);
    }

    fluid_sim_load_preset(&sim, s.sim_preset);

    const float dt = 1.0f / 280.0f;
    for (int i = 0; i < 60; i++) {
        fluid_sim_step(&sim, &s, dt);
    }

    double sum_ms = 0.0;
    double max_ms = 0.0;
    int sum_iters = 0;
    for (int i = 0; i < 280; i++) {
        fluid_sim_step(&sim, &s, dt);
        sum_ms += sim.last_step_ms;
        if (sim.last_step_ms > max_ms) max_ms = sim.last_step_ms;
        sum_iters += sim.last_pcg_iters;
    }

    int bad = 0;
    for (int p = 0; p < sim.num_particles; p++) {
        if (!f32_is_finite_bits(sim.px[p]) || !f32_is_finite_bits(sim.py[p]) ||
            !f32_is_finite_bits(sim.vx[p]) || !f32_is_finite_bits(sim.vy[p])) {
            bad++;
        }
    }

    printf("%-17s | %6d P | avg: %5.3f ms | max: %5.3f ms | equiv FPS: %6.0f | avg PCG: %.1f | bad: %d\n",
           sim_quality_name(q),
           sim.num_particles,
           sum_ms / 280.0,
           max_ms,
           1000.0 / (sum_ms / 280.0),
           (double)sum_iters / 280.0,
           bad);

    fluid_sim_free(&sim);
}

int main(void)
{
    printf("280 Hz frame budget = 3.571 ms\n");
    bench_quality(SIM_QUALITY_LOW);
    bench_quality(SIM_QUALITY_MED);
    bench_quality(SIM_QUALITY_HIGH);
    bench_quality(SIM_QUALITY_ULTRA);
    bench_quality(SIM_QUALITY_EXTREME);
    return 0;
}
