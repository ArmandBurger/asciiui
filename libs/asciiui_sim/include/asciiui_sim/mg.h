#ifndef ASCIIUI_SIM_MG_H
#define ASCIIUI_SIM_MG_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Standalone 2D Matrix-Free Geometric Multigrid Poisson / SPD Solver
 *
 * Solves symmetric 5-point linear systems A * x = b on an nx * ny grid:
 *   a_diag[i,j] * x[i,j]
 *     + a_px[i,j]   * x[i+1,j] + a_px[i-1,j] * x[i-1,j]
 *     + a_py[i,j]   * x[i,j+1] + a_py[i,j-1] * x[i,j-1] = b[i,j]
 *
 * Features Galerkin coarsening, fused residual-restriction, zero-init RBGS
 * sweeps, and optional projected RBGS (x >= 0 on masked cells for wall LCP).
 * Usable for fluid pressure projection, heat/diffusion, electrostatics, or
 * game potential fields.
 * ============================================================================ */

#define ASIM_MG_MAX_LEVELS 8

typedef struct AsimMgLevel {
    int nx;
    int ny;
    float *a_diag;   /* Diagonal entries (> 0 on active cells) */
    float *inv_diag; /* Precomputed 1.0f / a_diag (0.0f on inactive cells) */
    float *a_px;     /* Symmetric coupling to (i+1, j), <= 0 */
    float *a_py;     /* Symmetric coupling to (i, j+1), <= 0 */
    float *x;        /* Working solution buffer (coarse levels) */
    float *b;        /* Working RHS buffer (coarse levels) */
    uint8_t *active; /* 1 if cell is part of the linear system, 0 otherwise */
} AsimMgLevel;

typedef struct AsimMgSolver {
    int nx;
    int ny;
    int num_levels;
    int max_threads; /* 0 = auto safe OpenMP heuristic, 1 = single-threaded */
    AsimMgLevel levels[ASIM_MG_MAX_LEVELS];
} AsimMgSolver;

bool asim_mg_init(AsimMgSolver *mg, int nx, int ny, int max_threads);
void asim_mg_free(AsimMgSolver *mg);

/* Returns finest level (level 0) so callers can directly assemble A */
AsimMgLevel *asim_mg_finest(AsimMgSolver *mg);

/* Convenience builder for standard 2D variable-coefficient Poisson:
 *   -div(k * grad(x)) = b
 * - active[nx*ny]:     1 = unknown cell, 0 = solid/inactive (NULL = all interior active)
 * - dirichlet[nx*ny]:  1 = fixed x=0 boundary neighbor (NULL = outer ring Dirichlet)
 * - kx[(nx+1)*ny]:     optional positive face weights on u-faces (NULL = 1.0)
 * - ky[nx*(ny+1)]:     optional positive face weights on v-faces (NULL = 1.0)
 * Automatically builds the Galerkin coarse hierarchy. */
int asim_mg_assemble_poisson(AsimMgSolver *mg,
                             const uint8_t *active,
                             const uint8_t *dirichlet,
                             const float *kx,
                             const float *ky);

/* Builds Galerkin coarse operators from a caller-assembled level 0 */
void asim_mg_build_hierarchy(AsimMgSolver *mg);

/* Runs one warm-started Geometric Multigrid V-cycle on A * x = rhs.
 * If lcp_mask != NULL, enforces x[i] >= 0 where lcp_mask[i] != 0 on level 0. */
void asim_mg_vcycle(AsimMgSolver *mg,
                    const float *rhs,
                    float *x_inout,
                    const uint8_t *lcp_mask);

/* Runs `vcycles` V-cycles on A * x = rhs */
void asim_mg_solve(AsimMgSolver *mg,
                   const float *rhs,
                   float *x_inout,
                   int vcycles,
                   const uint8_t *lcp_mask);

/* Solves A * x = rhs to high accuracy using Multigrid-Preconditioned Conjugate
 * Gradient (MGPCG). Returns iterations performed (<= max_iters). */
int asim_mg_solve_pcg(AsimMgSolver *mg,
                      const float *rhs,
                      float *x_inout,
                      int max_iters,
                      float rel_tol,
                      float *out_residual_l2);

/* Computes L2 norm ||rhs - A*x||_2 over active level-0 cells */
float asim_mg_residual_l2(const AsimMgSolver *mg,
                          const float *rhs,
                          const float *x);

#ifdef __cplusplus
}
#endif

#endif /* ASCIIUI_SIM_MG_H */
