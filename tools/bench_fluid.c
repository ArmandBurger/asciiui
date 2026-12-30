#include "config.h"
#include "fluid_world.h"

#include <stdio.h>
#include <stdlib.h>

static void bench_quality(SimQuality q)
{
    AppSettings s;
    settings_set_defaults(&s);
    s.sim_quality = q;
    s.sim_preset = SIM_PRESET_FLOATING_LOGO;

    FluidWorld sim;
    if (!fluid_world_init(&sim, q)) {
        fprintf(stderr, "init failed\n");
        exit(1);
    }

    fluid_world_load_preset(&sim, s.sim_preset);

    const float dt = 1.0f / 280.0f;
    for (int i = 0; i < 60; i++) {
        fluid_world_step_cpu(&sim, &s, dt);
    }

    double sum_ms = 0.0;
    double max_ms = 0.0;
    int sum_iters = 0;
    for (int i = 0; i < 280; i++) {
        fluid_world_step_cpu(&sim, &s, dt);
        AsimView v = asim_view(sim.sim);
        sum_ms += sim.last_step_ms;
        if (sim.last_step_ms > max_ms) max_ms = sim.last_step_ms;
        sum_iters += v.last_mg_iters;
    }

    AsimView v = asim_view(sim.sim);
    int bad = 0;
    for (int p = 0; p < v.num_particles; p++) {
        if (!asim_isfinite_f32(v.px[p]) || !asim_isfinite_f32(v.py[p]) ||
            !asim_isfinite_f32(v.vx[p]) || !asim_isfinite_f32(v.vy[p])) {
            bad++;
        }
    }

    printf("%-17s | %6d P | avg: %5.3f ms | max: %5.3f ms | equiv FPS: %6.0f | avg PCG: %.1f | bad: %d\n",
           sim_quality_name(q),
           v.num_particles,
           sum_ms / 280.0,
           max_ms,
           1000.0 / (sum_ms / 280.0),
           (double)sum_iters / 280.0,
           bad);

    fluid_world_free(&sim);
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
