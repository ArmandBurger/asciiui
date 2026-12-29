#include "fluid_sim_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef _OPENMP
#include <omp.h>
#endif

static inline float clampf_val(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

bool fluid_mg_alloc_level(MgLevel *lvl, int nx, int ny)
{
    const size_t n = (size_t)nx * (size_t)ny;
    lvl->nx = nx;
    lvl->ny = ny;
    lvl->a_diag = (float *)calloc(n, sizeof(float));
    lvl->inv_diag = (float *)calloc(n, sizeof(float));
    lvl->a_px = (float *)calloc(n, sizeof(float));
    lvl->a_py = (float *)calloc(n, sizeof(float));
    lvl->x = (float *)calloc(n, sizeof(float));
    lvl->b = (float *)calloc(n, sizeof(float));
    lvl->active = (uint8_t *)calloc(n, sizeof(uint8_t));
    return lvl->a_diag && lvl->inv_diag && lvl->a_px && lvl->a_py &&
           lvl->x && lvl->b && lvl->active;
}

void fluid_mg_free_level(MgLevel *lvl)
{
    free(lvl->a_diag);
    free(lvl->inv_diag);
    free(lvl->a_px);
    free(lvl->a_py);
    free(lvl->x);
    free(lvl->b);
    free(lvl->active);
    memset(lvl, 0, sizeof(*lvl));
}

/* ============================================================================
 * Matrix-Free Geometric Multigrid Preconditioned Conjugate Gradient (MGPCG)
 * with Galerkin Coarsening, Fused Residual-Restriction, Zero-Copy Level-0
 * Pointer Binding, and Projected Red-Black Gauss-Seidel (Wall LCP)
 * ============================================================================ */

static void mg_apply_operator(const MgLevel *lvl, const float *restrict x, float *restrict ax)
{
    const int nx = lvl->nx;
    const int ny = lvl->ny;
    const float *restrict a_diag = lvl->a_diag;
    const float *restrict a_px = lvl->a_px;
    const float *restrict a_py = lvl->a_py;
    const uint8_t *restrict active = lvl->active;

    /* Branchless interior: inactive cells have a_diag=a_px=a_py=0 and adjacent
     * off-diagonals=0, so the 5-point stencil naturally yields exact 0.0f and
     * auto-vectorizes across SIMD lanes without masking or bounds checks. */
    const int n_threads = fluid_omp_threads(4);
    (void)n_threads;
    #pragma omp parallel for schedule(static) num_threads(n_threads) if (nx * ny >= 65536)
    for (int j = 1; j < ny - 1; j++) {
        const int row = j * nx;
        for (int i = 1; i < nx - 1; i++) {
            const int idx = row + i;
            ax[idx] = a_diag[idx] * x[idx]
                    + a_px[idx] * x[idx + 1]
                    + a_px[idx - 1] * x[idx - 1]
                    + a_py[idx] * x[idx + nx]
                    + a_py[idx - nx] * x[idx - nx];
        }
    }

    /* Thin 1-cell border (needed on coarse MG levels where border cells can be active) */
    for (int i = 0; i < nx; i++) {
        if (active[i]) {
            float sum = a_diag[i] * x[i];
            if (i + 1 < nx) sum += a_px[i] * x[i + 1];
            if (i > 0)      sum += a_px[i - 1] * x[i - 1];
            if (ny > 1)     sum += a_py[i] * x[i + nx];
            ax[i] = sum;
        } else {
            ax[i] = 0.0f;
        }
        const int bi = (ny - 1) * nx + i;
        if (active[bi]) {
            float sum = a_diag[bi] * x[bi];
            if (i + 1 < nx) sum += a_px[bi] * x[bi + 1];
            if (i > 0)      sum += a_px[bi - 1] * x[bi - 1];
            if (ny > 1)     sum += a_py[bi - nx] * x[bi - nx];
            ax[bi] = sum;
        } else {
            ax[bi] = 0.0f;
        }
    }
    for (int j = 1; j < ny - 1; j++) {
        const int li = j * nx;
        if (active[li]) {
            float sum = a_diag[li] * x[li] + a_py[li] * x[li + nx] + a_py[li - nx] * x[li - nx];
            if (nx > 1) sum += a_px[li] * x[li + 1];
            ax[li] = sum;
        } else {
            ax[li] = 0.0f;
        }
        const int ri = li + (nx - 1);
        if (active[ri]) {
            float sum = a_diag[ri] * x[ri] + a_py[ri] * x[ri + nx] + a_py[ri - nx] * x[ri - nx];
            if (nx > 1) sum += a_px[ri - 1] * x[ri - 1];
            ax[ri] = sum;
        } else {
            ax[ri] = 0.0f;
        }
    }
}

static inline void rbgs_border_cell(int i, int j, int nx, int ny,
                                    const float *restrict inv_diag,
                                    const float *restrict a_px,
                                    const float *restrict a_py,
                                    const float *restrict b,
                                    const uint8_t *restrict active,
                                    const uint8_t *restrict lcp_wall_adj,
                                    float *restrict x)
{
    const int idx = j * nx + i;
    if (!active[idx]) {
        x[idx] = 0.0f;
        return;
    }
    float rhs = b[idx];
    if (i + 1 < nx) rhs -= a_px[idx] * x[idx + 1];
    if (i > 0)      rhs -= a_px[idx - 1] * x[idx - 1];
    if (j + 1 < ny) rhs -= a_py[idx] * x[idx + nx];
    if (j > 0)      rhs -= a_py[idx - nx] * x[idx - nx];
    float next_x = rhs * inv_diag[idx];
    if (lcp_wall_adj != NULL && lcp_wall_adj[idx] && next_x < 0.0f) {
        next_x = 0.0f;
    }
    x[idx] = next_x;
}

/* Specialized 1-sweep RBGS starting from x == 0:
 * Red pass needs zero neighbor reads (x[i] = b[i] * inv_diag[i]) and overwrites
 * all red cells; Black pass reads those fresh red neighbors and overwrites all
 * black cells, completely eliminating memset(x, 0) on every MG level! */
static void mg_smooth_rbgs_zero(const MgLevel *lvl, const float *restrict b, float *restrict x)
{
    const int nx = lvl->nx;
    const int ny = lvl->ny;
    const float *restrict inv_diag = lvl->inv_diag;
    const float *restrict a_px = lvl->a_px;
    const float *restrict a_py = lvl->a_py;
    const uint8_t *restrict active = lvl->active;

    const int n_threads = fluid_omp_threads(4);
    (void)n_threads;

    if (nx * ny >= 65536) {
        /* Level 0 border is strictly solid/inactive; zero border once */
        memset(x, 0, (size_t)nx * sizeof(float));
        memset(x + (ny - 1) * nx, 0, (size_t)nx * sizeof(float));
        for (int j = 1; j < ny - 1; j++) {
            x[j * nx] = 0.0f;
            x[j * nx + nx - 1] = 0.0f;
        }

        #pragma omp parallel num_threads(n_threads)
        {
            /* Red pass: no neighbor reads */
            #pragma omp for schedule(static)
            for (int j = 1; j < ny - 1; j++) {
                const int row = j * nx;
                const int start_i = 1 + ((j + 1) & 1);
                for (int i = start_i; i < nx - 1; i += 2) {
                    const int idx = row + i;
                    x[idx] = b[idx] * inv_diag[idx];
                }
            }
            /* Black pass: reads only freshly written red neighbors */
            #pragma omp for schedule(static)
            for (int j = 1; j < ny - 1; j++) {
                const int row = j * nx;
                const int start_i = 1 + (j & 1);
                for (int i = start_i; i < nx - 1; i += 2) {
                    const int idx = row + i;
                    const float rhs = b[idx]
                        - a_px[idx] * x[idx + 1]
                        - a_px[idx - 1] * x[idx - 1]
                        - a_py[idx] * x[idx + nx]
                        - a_py[idx - nx] * x[idx - nx];
                    x[idx] = rhs * inv_diag[idx];
                }
            }
        }
        return;
    }

    /* Red pass across entire grid (including border; inactive cells have inv_diag == 0) */
    for (int j = 0; j < ny; j++) {
        const int row = j * nx;
        for (int i = (j & 1); i < nx; i += 2) {
            const int idx = row + i;
            x[idx] = b[idx] * inv_diag[idx];
        }
    }

    /* Black pass: top & bottom border rows */
    for (int i = 1; i < nx; i += 2) {
        rbgs_border_cell(i, 0, nx, ny, inv_diag, a_px, a_py, b, active, NULL, x);
    }
    if (ny > 1) {
        for (int i = ((ny - 1 + 1) & 1); i < nx; i += 2) {
            rbgs_border_cell(i, ny - 1, nx, ny, inv_diag, a_px, a_py, b, active, NULL, x);
        }
    }

    /* Black pass: interior + left/right border */
    for (int j = 1; j < ny - 1; j++) {
        if ((j & 1) != 0) {
            rbgs_border_cell(0, j, nx, ny, inv_diag, a_px, a_py, b, active, NULL, x);
        }
        const int row = j * nx;
        const int start_i = 1 + (j & 1);
        for (int i = start_i; i < nx - 1; i += 2) {
            const int idx = row + i;
            const float rhs = b[idx]
                - a_px[idx] * x[idx + 1]
                - a_px[idx - 1] * x[idx - 1]
                - a_py[idx] * x[idx + nx]
                - a_py[idx - nx] * x[idx - nx];
            x[idx] = rhs * inv_diag[idx];
        }
        if (nx > 1 && (((j + nx) & 1) == 0)) {
            rbgs_border_cell(nx - 1, j, nx, ny, inv_diag, a_px, a_py, b, active, NULL, x);
        }
    }
}

static void mg_smooth_rbgs_ex(const MgLevel *lvl, const float *restrict b, float *restrict x,
                              int sweeps, const uint8_t *restrict lcp_wall_adj)
{
    const int nx = lvl->nx;
    const int ny = lvl->ny;
    const float *restrict inv_diag = lvl->inv_diag;
    const float *restrict a_px = lvl->a_px;
    const float *restrict a_py = lvl->a_py;
    const uint8_t *restrict active = lvl->active;

    const int n_threads = fluid_omp_threads(4);
    (void)n_threads;
    if (nx * ny >= 65536) {
        #pragma omp parallel num_threads(n_threads)
        {
            for (int s = 0; s < sweeps; s++) {
                for (int color = 0; color < 2; color++) {
                    if (lcp_wall_adj == NULL) {
                        #pragma omp for schedule(static)
                        for (int j = 1; j < ny - 1; j++) {
                            const int row = j * nx;
                            const int start_i = 1 + ((j + 1 + color) & 1);
                            for (int i = start_i; i < nx - 1; i += 2) {
                                const int idx = row + i;
                                const float rhs = b[idx]
                                    - a_px[idx] * x[idx + 1]
                                    - a_px[idx - 1] * x[idx - 1]
                                    - a_py[idx] * x[idx + nx]
                                    - a_py[idx - nx] * x[idx - nx];
                                x[idx] = rhs * inv_diag[idx];
                            }
                        }
                    } else {
                        #pragma omp for schedule(static)
                        for (int j = 1; j < ny - 1; j++) {
                            const int row = j * nx;
                            const int start_i = 1 + ((j + 1 + color) & 1);
                            for (int i = start_i; i < nx - 1; i += 2) {
                                const int idx = row + i;
                                const float rhs = b[idx]
                                    - a_px[idx] * x[idx + 1]
                                    - a_px[idx - 1] * x[idx - 1]
                                    - a_py[idx] * x[idx + nx]
                                    - a_py[idx - nx] * x[idx - nx];
                                float next_x = rhs * inv_diag[idx];
                                if (lcp_wall_adj[idx] && next_x < 0.0f) next_x = 0.0f;
                                x[idx] = next_x;
                            }
                        }
                    }
                }
            }
        }
        return;
    }

    for (int s = 0; s < sweeps; s++) {
        for (int color = 0; color < 2; color++) {
            for (int i = (color & 1); i < nx; i += 2) {
                rbgs_border_cell(i, 0, nx, ny, inv_diag, a_px, a_py, b, active, lcp_wall_adj, x);
            }
            if (ny > 1) {
                for (int i = ((ny - 1 + color) & 1); i < nx; i += 2) {
                    rbgs_border_cell(i, ny - 1, nx, ny, inv_diag, a_px, a_py, b, active, lcp_wall_adj, x);
                }
            }

            if (lcp_wall_adj == NULL) {
                for (int j = 1; j < ny - 1; j++) {
                    if (((j + color) & 1) == 0) {
                        rbgs_border_cell(0, j, nx, ny, inv_diag, a_px, a_py, b, active, NULL, x);
                    }
                    const int row = j * nx;
                    const int start_i = 1 + ((j + 1 + color) & 1);
                    for (int i = start_i; i < nx - 1; i += 2) {
                        const int idx = row + i;
                        const float rhs = b[idx]
                            - a_px[idx] * x[idx + 1]
                            - a_px[idx - 1] * x[idx - 1]
                            - a_py[idx] * x[idx + nx]
                            - a_py[idx - nx] * x[idx - nx];
                        x[idx] = rhs * inv_diag[idx];
                    }
                    if (nx > 1 && (((j + nx - 1 + color) & 1) == 0)) {
                        rbgs_border_cell(nx - 1, j, nx, ny, inv_diag, a_px, a_py, b, active, NULL, x);
                    }
                }
            } else {
                for (int j = 1; j < ny - 1; j++) {
                    if (((j + color) & 1) == 0) {
                        rbgs_border_cell(0, j, nx, ny, inv_diag, a_px, a_py, b, active, lcp_wall_adj, x);
                    }
                    const int row = j * nx;
                    const int start_i = 1 + ((j + 1 + color) & 1);
                    for (int i = start_i; i < nx - 1; i += 2) {
                        const int idx = row + i;
                        const float rhs = b[idx]
                            - a_px[idx] * x[idx + 1]
                            - a_px[idx - 1] * x[idx - 1]
                            - a_py[idx] * x[idx + nx]
                            - a_py[idx - nx] * x[idx - nx];
                        float next_x = rhs * inv_diag[idx];
                        if (lcp_wall_adj[idx] && next_x < 0.0f) next_x = 0.0f;
                        x[idx] = next_x;
                    }
                    if (nx > 1 && (((j + nx - 1 + color) & 1) == 0)) {
                        rbgs_border_cell(nx - 1, j, nx, ny, inv_diag, a_px, a_py, b, active, lcp_wall_adj, x);
                    }
                }
            }
        }
    }
}

/* Fused fine-grid residual + 2x2 restriction directly into coarse->b
 * without writing an intermediate fine residual array to memory. */
static inline float fine_cell_residual_guarded(int i, int j, int fnx, int fny,
                                               const float *restrict fd,
                                               const float *restrict fpx,
                                               const float *restrict fpy,
                                               const float *restrict fx,
                                               const float *restrict fb,
                                               const uint8_t *restrict fact)
{
    const int idx = j * fnx + i;
    if (!fact[idx]) return 0.0f;
    float ax = fd[idx] * fx[idx];
    if (i + 1 < fnx) ax += fpx[idx] * fx[idx + 1];
    if (i > 0)       ax += fpx[idx - 1] * fx[idx - 1];
    if (j + 1 < fny) ax += fpy[idx] * fx[idx + fnx];
    if (j > 0)       ax += fpy[idx - fnx] * fx[idx - fnx];
    return fb[idx] - ax;
}

static void mg_restrict_residual(const MgLevel *fine,
                                 const float *restrict fb,
                                 const float *restrict fx,
                                 MgLevel *coarse)
{
    const int fnx = fine->nx;
    const int fny = fine->ny;
    const int cnx = coarse->nx;
    const int cny = coarse->ny;

    const float *restrict fd = fine->a_diag;
    const float *restrict fpx = fine->a_px;
    const float *restrict fpy = fine->a_py;
    const uint8_t *restrict fact = fine->active;
    const uint8_t *restrict cact = coarse->active;
    float *restrict cb = coarse->b;

    /* Interior coarse cells: all 4 fine children are strictly inside [1..fnx-2, 1..fny-2],
     * allowing branchless 2x2 block evaluation with shared interior off-diagonals. */
    const int n_threads = fluid_omp_threads(4);
    (void)n_threads;
    #pragma omp parallel for schedule(static) num_threads(n_threads) if (fnx * fny >= 65536)
    for (int J = 1; J < cny - 1; J++) {
        const int j0 = J * 2;
        const int crow = J * cnx;
        const int frow0 = j0 * fnx;
        const int frow1 = frow0 + fnx;
        for (int I = 1; I < cnx - 1; I++) {
            const int cidx = crow + I;
            if (!cact[cidx]) {
                cb[cidx] = 0.0f;
                continue;
            }
            const int i0 = I * 2;
            const int f00 = frow0 + i0;
            const int f10 = f00 + 1;
            const int f01 = frow1 + i0;
            const int f11 = f01 + 1;

            const float x00 = fx[f00];
            const float x10 = fx[f10];
            const float x01 = fx[f01];
            const float x11 = fx[f11];

            const float ax_sum =
                (fd[f00] + fpx[f00] + fpy[f00]) * x00 +
                (fd[f10] + fpx[f00] + fpy[f10]) * x10 +
                (fd[f01] + fpx[f01] + fpy[f00]) * x01 +
                (fd[f11] + fpx[f01] + fpy[f10]) * x11 +
                fpx[f00 - 1] * fx[f00 - 1] + fpx[f01 - 1] * fx[f01 - 1] +
                fpx[f10]     * fx[f10 + 1] + fpx[f11]     * fx[f11 + 1] +
                fpy[f00 - fnx] * fx[f00 - fnx] + fpy[f10 - fnx] * fx[f10 - fnx] +
                fpy[f01]       * fx[f01 + fnx] + fpy[f11]       * fx[f11 + fnx];

            cb[cidx] = 0.25f * ((fb[f00] + fb[f10] + fb[f01] + fb[f11]) - ax_sum);
        }
    }

    /* Coarse border ring (top, bottom, left, right) */
    for (int I = 0; I < cnx; I++) {
        const int i0 = I * 2;
        const int i1 = i0 + 1;
        /* J = 0 */
        if (cact[I]) {
            cb[I] = 0.25f * (
                fine_cell_residual_guarded(i0, 0, fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                fine_cell_residual_guarded(i1, 0, fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                fine_cell_residual_guarded(i0, 1, fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                fine_cell_residual_guarded(i1, 1, fnx, fny, fd, fpx, fpy, fx, fb, fact));
        } else {
            cb[I] = 0.0f;
        }
        /* J = cny - 1 */
        if (cny > 1) {
            const int J = cny - 1;
            const int cidx = J * cnx + I;
            if (cact[cidx]) {
                const int j0 = J * 2;
                const int j1 = j0 + 1;
                cb[cidx] = 0.25f * (
                    fine_cell_residual_guarded(i0, j0, fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                    fine_cell_residual_guarded(i1, j0, fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                    fine_cell_residual_guarded(i0, j1, fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                    fine_cell_residual_guarded(i1, j1, fnx, fny, fd, fpx, fpy, fx, fb, fact));
            } else {
                cb[cidx] = 0.0f;
            }
        }
    }
    for (int J = 1; J < cny - 1; J++) {
        const int j0 = J * 2;
        const int j1 = j0 + 1;
        /* I = 0 */
        const int lidx = J * cnx;
        if (cact[lidx]) {
            cb[lidx] = 0.25f * (
                fine_cell_residual_guarded(0, j0, fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                fine_cell_residual_guarded(1, j0, fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                fine_cell_residual_guarded(0, j1, fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                fine_cell_residual_guarded(1, j1, fnx, fny, fd, fpx, fpy, fx, fb, fact));
        } else {
            cb[lidx] = 0.0f;
        }
        /* I = cnx - 1 */
        if (cnx > 1) {
            const int ridx = lidx + (cnx - 1);
            if (cact[ridx]) {
                const int i0 = (cnx - 1) * 2;
                const int i1 = i0 + 1;
                cb[ridx] = 0.25f * (
                    fine_cell_residual_guarded(i0, j0, fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                    fine_cell_residual_guarded(i1, j0, fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                    fine_cell_residual_guarded(i0, j1, fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                    fine_cell_residual_guarded(i1, j1, fnx, fny, fd, fpx, fpy, fx, fb, fact));
            } else {
                cb[ridx] = 0.0f;
            }
        }
    }
}

static void mg_build_coarse_operators(FluidSim *sim)
{
    for (int l = 1; l < sim->mg_levels; l++) {
        const MgLevel *fine = &sim->mg[l - 1];
        MgLevel *coarse = &sim->mg[l];
        const int fnx = fine->nx;
        const int fny = fine->ny;
        const int cnx = coarse->nx;
        const int cny = coarse->ny;

        const uint8_t *restrict fact = fine->active;
        const float *restrict fd = fine->a_diag;
        const float *restrict fpx = fine->a_px;
        const float *restrict fpy = fine->a_py;

        uint8_t *restrict cact = coarse->active;
        float *restrict cd = coarse->a_diag;
        float *restrict cinv = coarse->inv_diag;
        float *restrict cpx = coarse->a_px;
        float *restrict cpy = coarse->a_py;

        for (int J = 0; J < cny; J++) {
            const int j0 = J * 2;
            const int frow0 = j0 * fnx;
            const int frow1 = frow0 + fnx;
            const int crow = J * cnx;
            const bool has_bottom = (J + 1 < cny);
            for (int I = 0; I < cnx; I++) {
                const int i0 = I * 2;
                const int cidx = crow + I;

                const int f00 = frow0 + i0;
                const int f10 = f00 + 1;
                const int f01 = frow1 + i0;
                const int f11 = f01 + 1;

                const uint8_t act = (uint8_t)(fact[f00] | fact[f10] | fact[f01] | fact[f11]);
                cact[cidx] = act;
                cpx[cidx] = 0.0f;
                cpy[cidx] = 0.0f;
                cd[cidx] = 0.0f;
                cinv[cidx] = 0.0f;

                if (!act) continue;

                if (I + 1 < cnx) {
                    cpx[cidx] = 0.25f * (fpx[f10] + fpx[f11]);
                }
                if (has_bottom) {
                    cpy[cidx] = 0.25f * (fpy[f01] + fpy[f11]);
                }
            }
        }

        /* Compute Galerkin coarse diagonal = sum(|off_diag|) + 0.25 * sum(fine Dirichlet excess) */
        for (int J = 0; J < cny; J++) {
            const int j0 = J * 2;
            const int j1 = j0 + 1;
            const int frow0 = j0 * fnx;
            const int frow1 = frow0 + fnx;
            const int crow = J * cnx;
            for (int I = 0; I < cnx; I++) {
                const int cidx = crow + I;
                if (!cact[cidx]) continue;

                const int i0 = I * 2;
                const int i1 = i0 + 1;
                const int f00 = frow0 + i0;
                const int f10 = f00 + 1;
                const int f01 = frow1 + i0;
                const int f11 = f01 + 1;

                float dirichlet_sum = 0.0f;
                if (I > 0 && I + 1 < cnx && J > 0 && J + 1 < cny) {
                    /* Fast branchless interior 2x2 Dirichlet excess */
                    float e00 = fd[f00] + fpx[f00] + fpx[f00 - 1] + fpy[f00] + fpy[f00 - fnx];
                    float e10 = fd[f10] + fpx[f10] + fpx[f00]     + fpy[f10] + fpy[f10 - fnx];
                    float e01 = fd[f01] + fpx[f01] + fpx[f01 - 1] + fpy[f01] + fpy[f00];
                    float e11 = fd[f11] + fpx[f11] + fpx[f01]     + fpy[f11] + fpy[f10];
                    if (e00 > 0.0f) dirichlet_sum += e00;
                    if (e10 > 0.0f) dirichlet_sum += e10;
                    if (e01 > 0.0f) dirichlet_sum += e01;
                    if (e11 > 0.0f) dirichlet_sum += e11;

                    const float diag = 0.25f * dirichlet_sum
                        - cpx[cidx] - cpx[cidx - 1] - cpy[cidx] - cpy[cidx - cnx];
                    const float safe_diag = (diag > 1e-6f) ? diag : 1.0f;
                    cd[cidx] = safe_diag;
                    cinv[cidx] = 1.0f / safe_diag;
                } else {
                    const int kids[4] = { f00, f10, f01, f11 };
                    const int ki[4] = { i0, i1, i0, i1 };
                    const int kj[4] = { j0, j0, j1, j1 };
                    for (int k = 0; k < 4; k++) {
                        const int fidx = kids[k];
                        if (!fact[fidx]) continue;
                        float excess = fd[fidx];
                        if (ki[k] + 1 < fnx) excess += fpx[fidx];
                        if (ki[k] > 0)       excess += fpx[fidx - 1];
                        if (kj[k] + 1 < fny) excess += fpy[fidx];
                        if (kj[k] > 0)       excess += fpy[fidx - fnx];
                        if (excess > 0.0f) dirichlet_sum += excess;
                    }
                    float diag = 0.25f * dirichlet_sum;
                    if (I + 1 < cnx) diag -= cpx[cidx];
                    if (I > 0)       diag -= cpx[cidx - 1];
                    if (J + 1 < cny) diag -= cpy[cidx];
                    if (J > 0)       diag -= cpy[cidx - cnx];
                    const float safe_diag = (diag > 1e-6f) ? diag : 1.0f;
                    cd[cidx] = safe_diag;
                    cinv[cidx] = 1.0f / safe_diag;
                }
            }
        }
    }
}

static void mg_vcycle(FluidSim *sim, const float *restrict b0_in, float *restrict x0_out)
{
    int top = sim->mg_levels - 1;
    if (top >= FLUID_MAX_MG_LEVELS) top = FLUID_MAX_MG_LEVELS - 1;
    if (top < 0) return;

    /* Downward leg: zero-init pre-smooth + fused residual & restriction */
    for (int level = 0; level < top; level++) {
        MgLevel *lvl = &sim->mg[level];
        MgLevel *coarse = &sim->mg[level + 1];
        const float *lb = (level == 0) ? b0_in : lvl->b;
        float *lx = (level == 0) ? x0_out : lvl->x;

        mg_smooth_rbgs_zero(lvl, lb, lx);
        mg_restrict_residual(lvl, lb, lx, coarse);
    }

    /* Coarsest level solve (1 zero-init sweep + 5 regular sweeps = 6 total) */
    MgLevel *top_lvl = &sim->mg[top];
    const float *top_b = (top == 0) ? b0_in : top_lvl->b;
    float *top_x = (top == 0) ? x0_out : top_lvl->x;
    mg_smooth_rbgs_zero(top_lvl, top_b, top_x);
    mg_smooth_rbgs_ex(top_lvl, top_b, top_x, 5, NULL);

    /* Upward leg: prolongate + post-smooth */
    for (int level = top - 1; level >= 0; level--) {
        MgLevel *lvl = &sim->mg[level];
        const MgLevel *coarse = &sim->mg[level + 1];
        const float *lb = (level == 0) ? b0_in : lvl->b;
        float *restrict lx = (level == 0) ? x0_out : lvl->x;
        const float *restrict cx = coarse->x;
        const uint8_t *restrict lact = lvl->active;
        const int fnx = lvl->nx;
        const int fny = lvl->ny;
        const int cnx = coarse->nx;

        const int n_threads = fluid_omp_threads(4);
        (void)n_threads;
        #pragma omp parallel for schedule(static) num_threads(n_threads) if (fnx * fny >= 65536)
        for (int j = 0; j < fny; j++) {
            const int frow = j * fnx;
            const int crow = (j >> 1) * cnx;
            for (int i = 0; i < fnx; i++) {
                const int idx = frow + i;
                if (lact[idx]) {
                    lx[idx] += cx[crow + (i >> 1)];
                }
            }
        }

        mg_smooth_rbgs_ex(lvl, lb, lx, 1, NULL);
    }
}

void fluid_mg_solve_pressure(FluidSim *sim, float dt)
{
    const int nx = sim->nx;
    const int ny = sim->ny;
    const int n = nx * ny;
    const int nxp = nx + 1;
    MgLevel *lvl0 = &sim->mg[0];

    /* 1. Assemble level-0 variational cut-cell + ghost-fluid SPD Poisson system
     *    directly into sim->pcg_b0 (zero copy). */
    const int n_threads = fluid_omp_threads(4);
    (void)n_threads;
    float *restrict b0 = sim->pcg_b0;
    const float inv_dt = 1.0f / dt;
    int fluid_count = 0;

    #pragma omp parallel for schedule(static) reduction(+:fluid_count) num_threads(n_threads) if (n >= 65536)
    for (int j = 0; j < ny; j++) {
        const int row = j * nx;
        for (int i = 0; i < nx; i++) {
            const int idx = row + i;
            lvl0->a_diag[idx] = 0.0f;
            lvl0->inv_diag[idx] = 0.0f;
            lvl0->a_px[idx] = 0.0f;
            lvl0->a_py[idx] = 0.0f;
            b0[idx] = 0.0f;
            lvl0->active[idx] = 0;
            sim->wall_adj[idx] = 0;

            if (sim->cell_type[idx] != FLUID_CELL_FLUID) {
                sim->pressure[idx] = 0.0f;
                continue;
            }

            const float tu_l = sim->u_theta[j * nxp + i];
            const float tu_r = sim->u_theta[j * nxp + (i + 1)];
            const float tv_t = sim->v_theta[j * nx + i];
            const float tv_b = sim->v_theta[(j + 1) * nx + i];

            if (tu_l < 0.999f || tu_r < 0.999f || tv_t < 0.999f || tv_b < 0.999f) {
                sim->wall_adj[idx] = 1;
            }

            /* Divergence RHS with variational face apertures */
            const float div =
                tu_r * sim->u[j * nxp + (i + 1)] - tu_l * sim->u[j * nxp + i] +
                tv_b * sim->v[(j + 1) * nx + i] - tv_t * sim->v[j * nx + i];

            /* Mild volume-drift correction, scaled by open aperture & capped so
             * cells pinched by moving rigid letters never explode pressure. */
            const float open_frac = clampf_val(0.25f * (tu_l + tu_r + tv_t + tv_b), 0.0f, 1.0f);
            const float vol_err = clampf_val(sim->density[idx] - 1.08f, 0.0f, 0.75f);
            b0[idx] = (-div + 1.6f * open_frac * vol_err) * inv_dt;

            float diag = 0.0f;
            const float phi_c = sim->liquid_phi[idx];

            /* Right neighbor */
            if (i + 1 < nx && tu_r > 1e-4f) {
                const uint8_t rt = sim->cell_type[idx + 1];
                if (rt == FLUID_CELL_FLUID) {
                    lvl0->a_px[idx] = -tu_r;
                    diag += tu_r;
                } else if (rt == FLUID_CELL_AIR) {
                    const float phi_n = sim->liquid_phi[idx + 1];
                    const float theta_air = clampf_val(-phi_c / fmaxf(phi_n - phi_c, 1e-3f), 0.15f, 1.0f);
                    diag += tu_r / theta_air;
                }
            }
            /* Left neighbor */
            if (i > 0 && tu_l > 1e-4f) {
                const uint8_t lt = sim->cell_type[idx - 1];
                if (lt == FLUID_CELL_FLUID) {
                    diag += tu_l;
                } else if (lt == FLUID_CELL_AIR) {
                    const float phi_n = sim->liquid_phi[idx - 1];
                    const float theta_air = clampf_val(-phi_c / fmaxf(phi_n - phi_c, 1e-3f), 0.15f, 1.0f);
                    diag += tu_l / theta_air;
                }
            }
            /* Bottom neighbor */
            if (j + 1 < ny && tv_b > 1e-4f) {
                const uint8_t bt = sim->cell_type[idx + nx];
                if (bt == FLUID_CELL_FLUID) {
                    lvl0->a_py[idx] = -tv_b;
                    diag += tv_b;
                } else if (bt == FLUID_CELL_AIR) {
                    const float phi_n = sim->liquid_phi[idx + nx];
                    const float theta_air = clampf_val(-phi_c / fmaxf(phi_n - phi_c, 1e-3f), 0.15f, 1.0f);
                    diag += tv_b / theta_air;
                }
            }
            /* Top neighbor */
            if (j > 0 && tv_t > 1e-4f) {
                const uint8_t tt = sim->cell_type[idx - nx];
                if (tt == FLUID_CELL_FLUID) {
                    diag += tv_t;
                } else if (tt == FLUID_CELL_AIR) {
                    const float phi_n = sim->liquid_phi[idx - nx];
                    const float theta_air = clampf_val(-phi_c / fmaxf(phi_n - phi_c, 1e-3f), 0.15f, 1.0f);
                    diag += tv_t / theta_air;
                }
            }

            if (diag > 0.12f) {
                lvl0->a_diag[idx] = diag;
                lvl0->inv_diag[idx] = 1.0f / diag;
                lvl0->active[idx] = 1;
                fluid_count++;
            } else {
                b0[idx] = 0.0f;
                sim->pressure[idx] = 0.0f;
            }
        }
    }

    if (fluid_count == 0) {
        sim->last_pcg_iters = 0;
        return;
    }

    /* 2. Build Galerkin coarse MG levels */
    mg_build_coarse_operators(sim);

    /* 3. Matrix-Free MGPCG (warm-started from previous frame's pressure, zero-copy level 0) */
    float *restrict x = sim->pressure;
    float *restrict r = sim->pcg_r;
    float *restrict z = sim->pcg_z;
    float *restrict p = sim->pcg_p;
    float *restrict ap = sim->pcg_ap;

    mg_apply_operator(lvl0, x, ap);

    double r_norm2 = 0.0;
    double b_norm2 = 0.0;
    for (int j = 0; j < ny; j++) {
        const int row = j * nx;
        float row_r2 = 0.0f;
        float row_b2 = 0.0f;
        for (int i = 0; i < nx; i++) {
            const int idx = row + i;
            const float ri = b0[idx] - ap[idx];
            r[idx] = ri;
            row_r2 += ri * ri;
            row_b2 += b0[idx] * b0[idx];
        }
        r_norm2 += (double)row_r2;
        b_norm2 += (double)row_b2;
    }

    const double tol2 = fmax(1e-8, b_norm2 * 1e-5);
    int iters = 0;
    const int max_pcg_iters = (n >= 65536) ? 2 : 3;

    if (r_norm2 > tol2) {
        mg_vcycle(sim, r, z);

        double rz_old = 0.0;
        for (int j = 0; j < ny; j++) {
            const int row = j * nx;
            float row_rz = 0.0f;
            for (int i = 0; i < nx; i++) {
                const int idx = row + i;
                const float zi = z[idx];
                p[idx] = zi;
                row_rz += r[idx] * zi;
            }
            rz_old += (double)row_rz;
        }

        for (iters = 1; iters <= max_pcg_iters; iters++) {
            mg_apply_operator(lvl0, p, ap);

            double pap = 0.0;
            for (int j = 0; j < ny; j++) {
                const int row = j * nx;
                float row_pap = 0.0f;
                for (int i = 0; i < nx; i++) {
                    row_pap += p[row + i] * ap[row + i];
                }
                pap += (double)row_pap;
            }
            if (pap <= 1e-12) break;

            const float alpha = (float)(rz_old / pap);
            double new_r2 = 0.0;
            for (int j = 0; j < ny; j++) {
                const int row = j * nx;
                float row_r2 = 0.0f;
                for (int i = 0; i < nx; i++) {
                    const int idx = row + i;
                    x[idx] += alpha * p[idx];
                    const float ri = r[idx] - alpha * ap[idx];
                    r[idx] = ri;
                    row_r2 += ri * ri;
                }
                new_r2 += (double)row_r2;
            }
            if (new_r2 <= tol2 || iters == max_pcg_iters) break;

            mg_vcycle(sim, r, z);

            double rz_new = 0.0;
            for (int j = 0; j < ny; j++) {
                const int row = j * nx;
                float row_rz = 0.0f;
                for (int i = 0; i < nx; i++) {
                    row_rz += r[row + i] * z[row + i];
                }
                rz_new += (double)row_rz;
            }
            if (fabs(rz_old) <= 1e-16) break;

            const float beta = (float)(rz_new / rz_old);
            for (int i = 0; i < n; i++) {
                p[i] = z[i] + beta * p[i];
            }
            rz_old = rz_new;
        }
    }

    /* 4. Final Projected RBGS LCP sweep on wall-adjacent cells (zero-copy directly on x & b0) */
    mg_smooth_rbgs_ex(lvl0, b0, x, 1, sim->wall_adj);

    sim->last_pcg_iters = (iters > max_pcg_iters) ? max_pcg_iters : iters;
}
