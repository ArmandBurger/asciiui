#include "asciiui_sim/asciiui_sim.h"

#include <stdio.h>

/* Minimal standalone example: create a 64x32 dam-break tank, stir it, step
 * 60 frames at 120 Hz, and print an ASCII density map to stdout. */
int main(void)
{
    AsimConfig cfg = asim_config_default(64, 32);
    cfg.max_threads = 1;

    AsimSim *sim = asim_create(&cfg);
    if (!sim) {
        fprintf(stderr, "Failed to create AsimSim\n");
        return 1;
    }

    /* Build a scene from composable primitives (or call asim_load_preset) */
    asim_paint_wall(sim, 40.0f, 24.0f, 3.5f, false);
    asim_fill_rect(sim, 2.0f, 6.0f, 22.0f, 30.0f, 6.0f, 0.0f);

    AsimStepParams params = asim_step_params_default(32);
    for (int frame = 0; frame < 60; frame++) {
        if (frame == 20) {
            asim_apply_stir_segment(sim, 16.0f, 20.0f, 32.0f, 16.0f, 24.0f, -8.0f, 4.0f, 0.7f);
        }
        asim_step(sim, &params, 1.0f / 120.0f);
    }

    AsimView v = asim_view(sim);
    printf("asciiui_sim quickstart (%dx%d, %d particles, last step %.3f ms):\n",
           v.nx, v.ny, v.num_particles, v.last_step_ms);

    static const char k_ramp[] = " .:-=+*#%@";
    for (int j = 0; j < v.ny; j += 2) {
        for (int i = 0; i < v.nx; i++) {
            const int idx = j * v.nx + i;
            if (v.solid_sdf[idx] <= 0.0f) {
                putchar('#');
            } else {
                float d = v.density[idx];
                int lvl = (int)(d * 8.0f);
                if (lvl < 0) lvl = 0;
                if (lvl > 9) lvl = 9;
                putchar(k_ramp[lvl]);
            }
        }
        putchar('\n');
    }

    asim_destroy(sim);
    return 0;
}
