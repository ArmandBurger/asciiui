#include "asim_internal.h"

#if !defined(_OPENMP) && (defined(__GNUC__) || defined(__clang__))
#pragma GCC diagnostic ignored "-Wunknown-pragmas"
#endif

#include <math.h>
#include <stdlib.h>
#include <string.h>

static bool mg_alloc_level(AsimMgLevel *lvl, int nx, int ny)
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

static void mg_free_level(AsimMgLevel *lvl)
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

bool asim_mg_init(AsimMgSolver *mg, int nx, int ny, int max_threads)
{
    if (!mg || nx < 4 || ny < 4) return false;
    memset(mg, 0, sizeof(*mg));
    mg->nx = nx;
    mg->ny = ny;
    mg->max_threads = max_threads;

    int lnx = nx;
    int lny = ny;
    mg->num_levels = 0;
    while (mg->num_levels < ASIM_MG_MAX_LEVELS && lnx >= 8 && lny >= 4) {
        if (!mg_alloc_level(&mg->levels[mg->num_levels], lnx, lny)) {
            asim_mg_free(mg);
            return false;
        }
        mg->num_levels++;
        if ((lnx % 2) != 0 || (lny % 2) != 0) break;
        lnx /= 2;
        lny /= 2;
    }

    if (mg->num_levels == 0) {
        if (!mg_alloc_level(&mg->levels[0], nx, ny)) {
            asim_mg_free(mg);
            return false;
        }
        mg->num_levels = 1;
    }
    return true;
}

void asim_mg_free(AsimMgSolver *mg)
{
    if (!mg) return;
    for (int l = 0; l < mg->num_levels; l++) {
        mg_free_level(&mg->levels[l]);
    }
    memset(mg, 0, sizeof(*mg));
}

AsimMgLevel *asim_mg_finest(AsimMgSolver *mg)
{
    if (!mg || mg->num_levels <= 0) return NULL;
    return &mg->levels[0];
}

int asim_mg_assemble_poisson(AsimMgSolver *mg,
                             const uint8_t *active,
                             const uint8_t *dirichlet,
                             const float *kx,
                             const float *ky)
{
    AsimMgLevel *lvl0 = asim_mg_finest(mg);
    if (!lvl0) return 0;

    const int nx = lvl0->nx;
    const int ny = lvl0->ny;
    const int nxp = nx + 1;
    int active_count = 0;

    for (int j = 0; j < ny; j++) {
        const int row = j * nx;
        for (int i = 0; i < nx; i++) {
            const int idx = row + i;
            lvl0->a_diag[idx] = 0.0f;
            lvl0->inv_diag[idx] = 0.0f;
            lvl0->a_px[idx] = 0.0f;
            lvl0->a_py[idx] = 0.0f;
            lvl0->active[idx] = 0;

            const bool is_border = (i == 0 || i == nx - 1 || j == 0 || j == ny - 1);
            const bool is_act = active ? (active[idx] != 0) : !is_border;
            if (!is_act) continue;

            const float kl = kx ? kx[j * nxp + i] : 1.0f;
            const float kr = kx ? kx[j * nxp + (i + 1)] : 1.0f;
            const float kt = ky ? ky[j * nx + i] : 1.0f;
            const float kb = ky ? ky[(j + 1) * nx + i] : 1.0f;

            float diag = 0.0f;

            if (i + 1 < nx && kr > 1e-6f) {
                const int nidx = idx + 1;
                const bool nb_act = active ? (active[nidx] != 0) : (i + 1 < nx - 1 && j > 0 && j < ny - 1);
                const bool nb_dir = dirichlet ? (dirichlet[nidx] != 0) : !nb_act;
                if (nb_act) {
                    lvl0->a_px[idx] = -kr;
                    diag += kr;
                } else if (nb_dir) {
                    diag += kr;
                }
            }
            if (i > 0 && kl > 1e-6f) {
                const int nidx = idx - 1;
                const bool nb_act = active ? (active[nidx] != 0) : (i - 1 > 0 && j > 0 && j < ny - 1);
                const bool nb_dir = dirichlet ? (dirichlet[nidx] != 0) : !nb_act;
                if (nb_act || nb_dir) {
                    diag += kl;
                }
            }
            if (j + 1 < ny && kb > 1e-6f) {
                const int nidx = idx + nx;
                const bool nb_act = active ? (active[nidx] != 0) : (j + 1 < ny - 1 && i > 0 && i < nx - 1);
                const bool nb_dir = dirichlet ? (dirichlet[nidx] != 0) : !nb_act;
                if (nb_act) {
                    lvl0->a_py[idx] = -kb;
                    diag += kb;
                } else if (nb_dir) {
                    diag += kb;
                }
            }
            if (j > 0 && kt > 1e-6f) {
                const int nidx = idx - nx;
                const bool nb_act = active ? (active[nidx] != 0) : (j - 1 > 0 && i > 0 && i < nx - 1);
                const bool nb_dir = dirichlet ? (dirichlet[nidx] != 0) : !nb_act;
                if (nb_act || nb_dir) {
                    diag += kt;
                }
            }

            if (diag > 1e-6f) {
                lvl0->a_diag[idx] = diag;
                lvl0->inv_diag[idx] = 1.0f / diag;
                lvl0->active[idx] = 1;
                active_count++;
            } else {
                lvl0->a_px[idx] = 0.0f;
                lvl0->a_py[idx] = 0.0f;
            }
        }
    }

    if (active_count > 0) {
        asim_mg_build_hierarchy(mg);
    }
    return active_count;
}

static inline void rbgs_border_cell(int i, int j, int nx, int ny,
                                    const float *restrict inv_diag,
                                    const float *restrict a_px,
                                    const float *restrict a_py,
                                    const float *restrict b,
                                    const uint8_t *restrict active,
                                    const uint8_t *restrict lcp_mask,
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
    if (lcp_mask != NULL && lcp_mask[idx] && next_x < 0.0f) {
        next_x = 0.0f;
    }
    x[idx] = next_x;
}

static void mg_smooth_rbgs_zero(const AsimMgLevel *lvl, const float *restrict b,
                                float *restrict x, int max_threads)
{
    const int nx = lvl->nx;
    const int ny = lvl->ny;
    const float *restrict inv_diag = lvl->inv_diag;
    const float *restrict a_px = lvl->a_px;
    const float *restrict a_py = lvl->a_py;
    const uint8_t *restrict active = lvl->active;

    const int n_threads = asim_resolve_threads(max_threads, 4);
    (void)n_threads;

    if (nx * ny >= 65536) {
        memset(x, 0, (size_t)nx * sizeof(float));
        memset(x + (ny - 1) * nx, 0, (size_t)nx * sizeof(float));
        for (int j = 1; j < ny - 1; j++) {
            x[j * nx] = 0.0f;
            x[j * nx + nx - 1] = 0.0f;
        }

        #pragma omp parallel num_threads(n_threads)
        {
            #pragma omp for schedule(static)
            for (int j = 1; j < ny - 1; j++) {
                const int row = j * nx;
                const int start_i = 1 + ((j + 1) & 1);
                for (int i = start_i; i < nx - 1; i += 2) {
                    const int idx = row + i;
                    x[idx] = b[idx] * inv_diag[idx];
                }
            }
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

    for (int j = 0; j < ny; j++) {
        const int row = j * nx;
        for (int i = (j & 1); i < nx; i += 2) {
            const int idx = row + i;
            x[idx] = b[idx] * inv_diag[idx];
        }
    }

    for (int i = 1; i < nx; i += 2) {
        rbgs_border_cell(i, 0, nx, ny, inv_diag, a_px, a_py, b, active, NULL, x);
    }
    if (ny > 1) {
        for (int i = ((ny - 1 + 1) & 1); i < nx; i += 2) {
            rbgs_border_cell(i, ny - 1, nx, ny, inv_diag, a_px, a_py, b, active, NULL, x);
        }
    }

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

static void mg_smooth_rbgs_ex(const AsimMgLevel *lvl, const float *restrict b, float *restrict x,
                              int sweeps, const uint8_t *restrict lcp_mask, int max_threads)
{
    const int nx = lvl->nx;
    const int ny = lvl->ny;
    const float *restrict inv_diag = lvl->inv_diag;
    const float *restrict a_px = lvl->a_px;
    const float *restrict a_py = lvl->a_py;
    const uint8_t *restrict active = lvl->active;

    const int n_threads = asim_resolve_threads(max_threads, 4);
    (void)n_threads;

    if (nx * ny >= 65536) {
        #pragma omp parallel num_threads(n_threads)
        {
            for (int s = 0; s < sweeps; s++) {
                for (int color = 0; color < 2; color++) {
                    if (lcp_mask == NULL) {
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
                                if (lcp_mask[idx] && next_x < 0.0f) next_x = 0.0f;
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
                rbgs_border_cell(i, 0, nx, ny, inv_diag, a_px, a_py, b, active, lcp_mask, x);
            }
            if (ny > 1) {
                for (int i = ((ny - 1 + color) & 1); i < nx; i += 2) {
                    rbgs_border_cell(i, ny - 1, nx, ny, inv_diag, a_px, a_py, b, active, lcp_mask, x);
                }
            }

            if (lcp_mask == NULL) {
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
                        rbgs_border_cell(0, j, nx, ny, inv_diag, a_px, a_py, b, active, lcp_mask, x);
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
                        if (lcp_mask[idx] && next_x < 0.0f) next_x = 0.0f;
                        x[idx] = next_x;
                    }
                    if (nx > 1 && (((j + nx - 1 + color) & 1) == 0)) {
                        rbgs_border_cell(nx - 1, j, nx, ny, inv_diag, a_px, a_py, b, active, lcp_mask, x);
                    }
                }
            }
        }
    }
}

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

static void mg_restrict_residual(const AsimMgLevel *fine,
                                 const float *restrict fb,
                                 const float *restrict fx,
                                 AsimMgLevel *coarse,
                                 int max_threads)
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

    const int n_threads = asim_resolve_threads(max_threads, 4);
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

            if (!(fact[f00] & fact[f10] & fact[f01] & fact[f11])) {
                cb[cidx] = 0.25f * (
                    fine_cell_residual_guarded(i0,     j0,     fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                    fine_cell_residual_guarded(i0 + 1, j0,     fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                    fine_cell_residual_guarded(i0,     j0 + 1, fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                    fine_cell_residual_guarded(i0 + 1, j0 + 1, fnx, fny, fd, fpx, fpy, fx, fb, fact));
                continue;
            }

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

    for (int I = 0; I < cnx; I++) {
        const int i0 = I * 2;
        const int i1 = i0 + 1;
        if (cact[I]) {
            cb[I] = 0.25f * (
                fine_cell_residual_guarded(i0, 0, fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                fine_cell_residual_guarded(i1, 0, fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                fine_cell_residual_guarded(i0, 1, fnx, fny, fd, fpx, fpy, fx, fb, fact) +
                fine_cell_residual_guarded(i1, 1, fnx, fny, fd, fpx, fpy, fx, fb, fact));
        } else {
            cb[I] = 0.0f;
        }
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

void asim_mg_build_hierarchy(AsimMgSolver *mg)
{
    if (!mg || mg->num_levels <= 1) return;

    for (int l = 1; l < mg->num_levels; l++) {
        const AsimMgLevel *fine = &mg->levels[l - 1];
        AsimMgLevel *coarse = &mg->levels[l];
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

void asim_mg_vcycle(AsimMgSolver *mg,
                    const float *rhs,
                    float *x_inout,
                    const uint8_t *lcp_mask)
{
    if (!mg || !rhs || !x_inout || mg->num_levels <= 0) return;

    int top = mg->num_levels - 1;
    if (top >= ASIM_MG_MAX_LEVELS) top = ASIM_MG_MAX_LEVELS - 1;

    if (top == 0) {
        mg_smooth_rbgs_ex(&mg->levels[0], rhs, x_inout, 6, lcp_mask, mg->max_threads);
        return;
    }

    mg_smooth_rbgs_ex(&mg->levels[0], rhs, x_inout, 1, NULL, mg->max_threads);
    mg_restrict_residual(&mg->levels[0], rhs, x_inout, &mg->levels[1], mg->max_threads);

    for (int level = 1; level < top; level++) {
        AsimMgLevel *lvl = &mg->levels[level];
        AsimMgLevel *coarse = &mg->levels[level + 1];
        mg_smooth_rbgs_zero(lvl, lvl->b, lvl->x, mg->max_threads);
        mg_restrict_residual(lvl, lvl->b, lvl->x, coarse, mg->max_threads);
    }

    AsimMgLevel *top_lvl = &mg->levels[top];
    mg_smooth_rbgs_zero(top_lvl, top_lvl->b, top_lvl->x, mg->max_threads);
    mg_smooth_rbgs_ex(top_lvl, top_lvl->b, top_lvl->x, 5, NULL, mg->max_threads);

    for (int level = top - 1; level >= 0; level--) {
        AsimMgLevel *lvl = &mg->levels[level];
        const AsimMgLevel *coarse = &mg->levels[level + 1];
        const float *lb = (level == 0) ? rhs : lvl->b;
        float *restrict lx = (level == 0) ? x_inout : lvl->x;
        const float *restrict cx = coarse->x;
        const uint8_t *restrict lact = lvl->active;
        const int fnx = lvl->nx;
        const int fny = lvl->ny;
        const int cnx = coarse->nx;

        const int n_threads = asim_resolve_threads(mg->max_threads, 4);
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

        const uint8_t *lcp = (level == 0) ? lcp_mask : NULL;
        mg_smooth_rbgs_ex(lvl, lb, lx, 1, lcp, mg->max_threads);
    }
}

void asim_mg_solve(AsimMgSolver *mg,
                   const float *rhs,
                   float *x_inout,
                   int vcycles,
                   const uint8_t *lcp_mask)
{
    if (!mg || !rhs || !x_inout || vcycles <= 0) return;
    for (int c = 0; c < vcycles; c++) {
        asim_mg_vcycle(mg, rhs, x_inout, lcp_mask);
    }
}

static void mg_apply_a(const AsimMgLevel *lvl, const float *restrict x, float *restrict out)
{
    const int nx = lvl->nx;
    const int ny = lvl->ny;
    const float *restrict d = lvl->a_diag;
    const float *restrict px = lvl->a_px;
    const float *restrict py = lvl->a_py;
    const uint8_t *restrict act = lvl->active;

    for (int j = 0; j < ny; j++) {
        const int row = j * nx;
        for (int i = 0; i < nx; i++) {
            const int idx = row + i;
            if (!act[idx]) {
                out[idx] = 0.0f;
                continue;
            }
            float ax = d[idx] * x[idx];
            if (i + 1 < nx) ax += px[idx] * x[idx + 1];
            if (i > 0)      ax += px[idx - 1] * x[idx - 1];
            if (j + 1 < ny) ax += py[idx] * x[idx + nx];
            if (j > 0)      ax += py[idx - nx] * x[idx - nx];
            out[idx] = ax;
        }
    }
}

int asim_mg_solve_pcg(AsimMgSolver *mg,
                      const float *rhs,
                      float *x_inout,
                      int max_iters,
                      float rel_tol,
                      float *out_residual_l2)
{
    if (!mg || !rhs || !x_inout || mg->num_levels <= 0 || max_iters <= 0) return 0;
    const AsimMgLevel *lvl0 = &mg->levels[0];
    const int n = lvl0->nx * lvl0->ny;
    const uint8_t *act = lvl0->active;

    float *r = (float *)calloc((size_t)n, sizeof(float));
    float *z = (float *)calloc((size_t)n, sizeof(float));
    float *p = (float *)calloc((size_t)n, sizeof(float));
    float *ap = (float *)calloc((size_t)n, sizeof(float));
    if (!r || !z || !p || !ap) {
        free(r); free(z); free(p); free(ap);
        return 0;
    }

    mg_apply_a(lvl0, x_inout, ap);
    double r2 = 0.0;
    double b2 = 0.0;
    for (int i = 0; i < n; i++) {
        if (!act[i]) {
            x_inout[i] = 0.0f;
            continue;
        }
        r[i] = rhs[i] - ap[i];
        r2 += (double)r[i] * (double)r[i];
        b2 += (double)rhs[i] * (double)rhs[i];
    }

    const double tol_abs = (double)rel_tol * sqrt(b2 > 1e-30 ? b2 : 1.0);
    if (sqrt(r2) <= tol_abs) {
        if (out_residual_l2) *out_residual_l2 = (float)sqrt(r2);
        free(r); free(z); free(p); free(ap);
        return 0;
    }

    asim_mg_vcycle(mg, r, z, NULL);
    double rz = 0.0;
    for (int i = 0; i < n; i++) {
        p[i] = z[i];
        rz += (double)r[i] * (double)z[i];
    }

    int it = 0;
    for (it = 1; it <= max_iters; it++) {
        mg_apply_a(lvl0, p, ap);
        double pap = 0.0;
        for (int i = 0; i < n; i++) {
            pap += (double)p[i] * (double)ap[i];
        }
        if (pap <= 1e-30) break;

        const double alpha = rz / pap;
        r2 = 0.0;
        for (int i = 0; i < n; i++) {
            if (!act[i]) continue;
            x_inout[i] += (float)(alpha * (double)p[i]);
            r[i] -= (float)(alpha * (double)ap[i]);
            r2 += (double)r[i] * (double)r[i];
        }
        if (sqrt(r2) <= tol_abs) break;

        memset(z, 0, (size_t)n * sizeof(float));
        asim_mg_vcycle(mg, r, z, NULL);
        double rz_new = 0.0;
        for (int i = 0; i < n; i++) {
            rz_new += (double)r[i] * (double)z[i];
        }
        if (fabs(rz) <= 1e-30) break;
        const double beta = rz_new / rz;
        for (int i = 0; i < n; i++) {
            p[i] = z[i] + (float)(beta * (double)p[i]);
        }
        rz = rz_new;
    }

    if (out_residual_l2) *out_residual_l2 = (float)sqrt(r2);
    free(r); free(z); free(p); free(ap);
    return it;
}

float asim_mg_residual_l2(const AsimMgSolver *mg,
                          const float *rhs,
                          const float *x)
{
    if (!mg || !rhs || !x || mg->num_levels <= 0) return 0.0f;
    const AsimMgLevel *lvl = &mg->levels[0];
    const int nx = lvl->nx;
    const int ny = lvl->ny;
    double sum2 = 0.0;
    for (int j = 0; j < ny; j++) {
        for (int i = 0; i < nx; i++) {
            const float r = fine_cell_residual_guarded(
                i, j, nx, ny, lvl->a_diag, lvl->a_px, lvl->a_py, x, rhs, lvl->active);
            sum2 += (double)r * (double)r;
        }
    }
    return (float)sqrt(sum2);
}
