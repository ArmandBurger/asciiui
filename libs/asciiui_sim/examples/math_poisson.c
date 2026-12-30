#include "asciiui_sim/math.h"
#include "asciiui_sim/mg.h"

#include <stdio.h>
#include <stdlib.h>

/* Standalone low-level math example: solve -Laplacian(u) = 1 on a 64x64 grid
 * with Dirichlet outer borders and a circular Neumann obstacle via AsimMgSolver. */
int main(void)
{
    const int nx = 64;
    const int ny = 64;
    const int n = nx * ny;

    AsimMgSolver mg;
    if (!asim_mg_init(&mg, nx, ny, 1)) {
        fprintf(stderr, "Failed to initialize AsimMgSolver\n");
        return 1;
    }

    uint8_t *active = (uint8_t *)calloc((size_t)n, 1);
    uint8_t *dirichlet = (uint8_t *)calloc((size_t)n, 1);
    float *rhs = (float *)calloc((size_t)n, sizeof(float));
    float *x = (float *)calloc((size_t)n, sizeof(float));

    for (int j = 0; j < ny; j++) {
        for (int i = 0; i < nx; i++) {
            const int idx = j * nx + i;
            const bool border = (i == 0 || i == nx - 1 || j == 0 || j == ny - 1);
            const float obs = asim_sdf_circle((float)i + 0.5f, (float)j + 0.5f, 32.0f, 32.0f, 10.0f);
            if (border) {
                dirichlet[idx] = 1;
            } else if (obs > 0.0f) {
                active[idx] = 1;
                rhs[idx] = 1.0f;
            }
        }
    }

    const int unknowns = asim_mg_assemble_poisson(&mg, active, dirichlet, NULL, NULL);
    const float r0 = asim_mg_residual_l2(&mg, rhs, x);
    printf("AsimMgSolver 64x64 Poisson (%d unknowns, %d MG levels)\n", unknowns, mg.num_levels);
    printf("  initial L2 residual = %.6f\n", r0);

    float final_r = 0.0f;
    const int iters = asim_mg_solve_pcg(&mg, rhs, x, 32, 1e-5f, &final_r);
    printf("  MGPCG converged in %d iterations: final L2 residual = %.6f\n", iters, final_r);

    free(active);
    free(dirichlet);
    free(rhs);
    free(x);
    asim_mg_free(&mg);
    return 0;
}
