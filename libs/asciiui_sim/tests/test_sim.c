#include "asciiui_sim/asciiui_sim.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond, msg)                                                   \
    do {                                                                   \
        if (!(cond)) {                                                     \
            fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, msg);\
            g_failures++;                                                  \
        }                                                                  \
    } while (0)

static void test_math_primitives(void)
{
    /* IEEE-754 finiteness under -ffast-math */
    CHECK(asim_isfinite_f32(0.0f), "0.0f should be finite");
    CHECK(asim_isfinite_f32(-12345.678f), "normal float should be finite");
    uint32_t nan_bits = 0x7FC00000u;
    uint32_t inf_bits = 0x7F800000u;
    float nan_v = 0.0f, inf_v = 0.0f;
    memcpy(&nan_v, &nan_bits, sizeof(nan_v));
    memcpy(&inf_v, &inf_bits, sizeof(inf_v));
    CHECK(!asim_isfinite_f32(nan_v), "NaN should not be finite");
    CHECK(!asim_isfinite_f32(inf_v), "Inf should not be finite");

    /* SDF primitives */
    CHECK(fabsf(asim_sdf_circle(3.0f, 4.0f, 0.0f, 0.0f, 5.0f)) < 1e-5f, "circle boundary");
    CHECK(asim_sdf_circle(1.0f, 1.0f, 0.0f, 0.0f, 5.0f) < 0.0f, "circle interior");
    CHECK(asim_sdf_box(0.0f, 0.0f, 0.0f, 0.0f, 2.0f, 3.0f) < 0.0f, "box interior");
    CHECK(fabsf(asim_sdf_box(5.0f, 0.0f, 0.0f, 0.0f, 2.0f, 3.0f) - 3.0f) < 1e-5f, "box exterior");
    CHECK(fabsf(asim_sdf_segment(5.0f, 3.0f, 0.0f, 0.0f, 10.0f, 0.0f, 1.0f) - 2.0f) < 1e-5f, "segment distance");

    /* Open aperture fraction */
    CHECK(asim_open_aperture(1.0f, 2.0f) == 1.0f, "both open");
    CHECK(asim_open_aperture(-1.0f, -2.0f) == 0.0f, "both closed");
    CHECK(fabsf(asim_open_aperture(-1.0f, 3.0f) - 0.75f) < 1e-5f, "partial open aperture");

    /* Gravity evaluator */
    AsimGravityField ug = asim_gravity_uniform(0.0f, 50.0f);
    float ax = 0.0f, ay = 0.0f;
    asim_gravity_eval(&ug, 10.0f, 20.0f, &ax, &ay);
    CHECK(fabsf(ax) < 1e-6f && fabsf(ay - 50.0f) < 1e-6f, "uniform gravity eval");

    AsimGravityField pg = asim_gravity_point(20.0f, 10.0f, 40.0f, 0.0f);
    pg.soft_r = 1e-3f;
    asim_gravity_eval(&pg, 10.0f, 10.0f, &ax, &ay);
    CHECK(ax > 39.9f && fabsf(ay) < 1e-4f, "point gravity pulls toward center");

    /* MAC samplers on linear ramp */
    const int nx = 8, ny = 8;
    float u[(8 + 1) * 8];
    float v[8 * (8 + 1)];
    float c[8 * 8];
    for (int j = 0; j < ny; j++) {
        for (int i = 0; i <= nx; i++) u[j * (nx + 1) + i] = (float)i * 2.0f;
    }
    for (int j = 0; j <= ny; j++) {
        for (int i = 0; i < nx; i++) v[j * nx + i] = (float)j * 3.0f;
    }
    for (int j = 0; j < ny; j++) {
        for (int i = 0; i < nx; i++) c[j * nx + i] = (float)i + (float)j;
    }
    float svx = 0.0f, svy = 0.0f;
    asim_mac_sample_vel(u, v, nx, ny, 3.5f, 4.5f, &svx, &svy);
    CHECK(fabsf(svx - 7.0f) < 1e-4f, "MAC u sampler linear exactness");
    CHECK(fabsf(svy - 13.5f) < 1e-4f, "MAC v sampler linear exactness");
    float sc = asim_mac_sample_cell(c, nx, ny, 3.5f, 4.5f);
    CHECK(fabsf(sc - 7.0f) < 1e-4f, "MAC cell sampler linear exactness");
}

static void test_mg_poisson_convergence(void)
{
    const int nx = 64, ny = 64, n = nx * ny;
    AsimMgSolver mg;
    CHECK(asim_mg_init(&mg, nx, ny, 1), "mg init");
    CHECK(mg.num_levels >= 3, "mg hierarchy built");

    uint8_t *active = (uint8_t *)calloc((size_t)n, 1);
    uint8_t *dirichlet = (uint8_t *)calloc((size_t)n, 1);
    float *rhs = (float *)calloc((size_t)n, sizeof(float));
    float *x = (float *)calloc((size_t)n, sizeof(float));

    for (int j = 0; j < ny; j++) {
        for (int i = 0; i < nx; i++) {
            const int idx = j * nx + i;
            if (i == 0 || i == nx - 1 || j == 0 || j == ny - 1) {
                dirichlet[idx] = 1;
            } else if (asim_sdf_circle((float)i + 0.5f, (float)j + 0.5f, 32.0f, 32.0f, 8.0f) > 0.0f) {
                active[idx] = 1;
                rhs[idx] = 1.0f;
            }
        }
    }

    const int unknowns = asim_mg_assemble_poisson(&mg, active, dirichlet, NULL, NULL);
    CHECK(unknowns > 3000, "mg Poisson unknowns count");
    const float r0 = asim_mg_residual_l2(&mg, rhs, x);
    float r_final = 0.0f;
    const int iters = asim_mg_solve_pcg(&mg, rhs, x, 32, 1e-4f, &r_final);
    CHECK(iters > 0 && iters <= 20, "MGPCG converges rapidly");
    CHECK(r0 > 1.0f && r_final < r0 * 1e-3f, "MGPCG residual drops by >1000x");

    free(active);
    free(dirichlet);
    free(rhs);
    free(x);
    asim_mg_free(&mg);
}

static float ring_sdf(float x, float y, void *ud)
{
    (void)ud;
    const float outer = asim_sdf_circle(x, y, 32.0f, 16.0f, 10.0f);
    const float inner = asim_sdf_circle(x, y, 32.0f, 16.0f, 4.0f);
    return asim_sdf_subtract(outer, inner);
}

static void test_sim_stability_and_features(void)
{
    AsimConfig cfg = asim_config_default(64, 32);
    cfg.max_threads = 1;
    AsimSim *sim = asim_create(&cfg);
    CHECK(sim != NULL, "asim_create");

    /* Fill via SDF + wall + dynamic solid + emitter + drain */
    asim_fill_sdf(sim, ring_sdf, NULL, 0.0f, 0.0f);
    AsimView v0 = asim_view(sim);
    CHECK(v0.num_particles > 100, "asim_fill_sdf spawned particles");

    asim_paint_wall_segment(sim, 10.0f, 24.0f, 26.0f, 24.0f, 1.5f, false);
    AsimDynamicSolids ds = asim_begin_dynamic_solids(sim, true);
    asim_stamp_solid_circle(&ds, 44.0f, 18.0f, 4.0f, -5.0f, 0.0f);
    asim_end_dynamic_solids(sim, true);

    const int em_id = asim_add_emitter(sim, 16.0f, 4.0f);
    const int dr_id = asim_add_drain(sim, 54.0f, 26.0f);
    CHECK(em_id >= 0 && dr_id >= 0, "emitter & drain added");
    CHECK(asim_emitter_count(sim, -1) == 1 && asim_drain_count(sim) == 1, "flow node counts");

    AsimStepParams params = asim_step_params_default(32);
    params.compute_vorticity = true;

    for (int i = 0; i < 80; i++) {
        if (i == 10) {
            asim_apply_stir_segment(sim, 24.0f, 16.0f, 36.0f, 14.0f, 18.0f, -6.0f, 4.0f, 0.7f);
        }
        asim_step(sim, &params, 1.0f / 120.0f);
    }

    AsimView v = asim_view(sim);
    int bad = 0;
    int oob = 0;
    for (int p = 0; p < v.num_particles; p++) {
        if (!asim_isfinite_f32(v.px[p]) || !asim_isfinite_f32(v.py[p]) ||
            !asim_isfinite_f32(v.vx[p]) || !asim_isfinite_f32(v.vy[p])) {
            bad++;
        }
        if (v.px[p] < 1.0f || v.px[p] > (float)v.nx - 1.0f ||
            v.py[p] < 1.0f || v.py[p] > (float)v.ny - 1.0f) {
            oob++;
        }
    }
    CHECK(bad == 0, "all particle states finite");
    CHECK(oob == 0, "all particles strictly inside tank");

    float dens = 0.0f, vx = 0.0f, vy = 0.0f;
    asim_sample_fluid(sim, 32.0f, 28.0f, &dens, &vx, &vy);
    CHECK(asim_isfinite_f32(dens) && asim_isfinite_f32(vx) && asim_isfinite_f32(vy), "sample_fluid finite");

    /* Verify presets */
    const AsimPreset presets[] = {
        ASIM_PRESET_DAM_BREAK, ASIM_PRESET_TWIN_JETS, ASIM_PRESET_SLOSHING_TANK
    };
    for (size_t k = 0; k < sizeof(presets) / sizeof(presets[0]); k++) {
        asim_clear_walls(sim);
        asim_load_preset(sim, presets[k]);
        for (int s = 0; s < 20; s++) {
            asim_step(sim, &params, 1.0f / 120.0f);
        }
        AsimView vp = asim_view(sim);
        CHECK(vp.num_particles > 100, "preset populated and survived 20 steps");
    }

    asim_destroy(sim);
}

static void test_deterministic_repeatability(void)
{
    AsimConfig cfg = asim_config_default(64, 32);
    cfg.max_threads = 1;
    cfg.seed = 0x12345678u;

    AsimSim *a = asim_create(&cfg);
    AsimSim *b = asim_create(&cfg);
    asim_load_preset(a, ASIM_PRESET_DAM_BREAK);
    asim_load_preset(b, ASIM_PRESET_DAM_BREAK);

    AsimStepParams params = asim_step_params_default(32);
    for (int i = 0; i < 30; i++) {
        asim_step(a, &params, 1.0f / 120.0f);
        asim_step(b, &params, 1.0f / 120.0f);
    }

    AsimView va = asim_view(a);
    AsimView vb = asim_view(b);
    CHECK(va.num_particles == vb.num_particles, "deterministic particle count");
    int diffs = 0;
    for (int p = 0; p < va.num_particles; p++) {
        if (va.px[p] != vb.px[p] || va.py[p] != vb.py[p] ||
            va.vx[p] != vb.vx[p] || va.vy[p] != vb.vy[p]) {
            diffs++;
        }
    }
    CHECK(diffs == 0, "deterministic single-thread bit-identical trajectory");

    asim_destroy(a);
    asim_destroy(b);
}

int main(void)
{
    test_math_primitives();
    test_mg_poisson_convergence();
    test_sim_stability_and_features();
    test_deterministic_repeatability();

    if (g_failures > 0) {
        fprintf(stderr, "asciiui_sim tests FAILED (%d failures)\n", g_failures);
        return 1;
    }
    printf("All asciiui_sim tests PASSED.\n");
    return 0;
}
