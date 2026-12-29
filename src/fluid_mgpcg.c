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
    lvl->r = (float *)calloc(n, sizeof(float));
    lvl->active = (uint8_t *)calloc(n, sizeof(uint8_t));
    return lvl->a_diag && lvl->inv_diag && lvl->a_px && lvl->a_py &&
           lvl->x && lvl->b && lvl->r && lvl->active;
}

void fluid_mg_free_level(MgLevel *lvl)
{
    free(lvl->a_diag);
    free(lvl->inv_diag);
    free(lvl->a_px);
    free(lvl->a_py);
    free(lvl->x);
    free(lvl->b);
    free(lvl->r);
    free(lvl->active);
    memset(lvl, 0, sizeof(*lvl));
}

/* ============================================================================
 * Matrix-Free Geometric Multigrid Preconditioned Conjugate Gradient (MGPCG)
 * with Galerkin Coarsening & Projected Red-Black Gauss-Seidel (Wall LCP)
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
        /* Top row j = 0 */
        if (active[i]) {
            float sum = a_diag[i] * x[i];
            if (i + 1 < nx) sum += a_px[i] * x[i + 1];
            if (i > 0)      sum += a_px[i - 1] * x[i - 1];
            if (ny > 1)     sum += a_py[i] * x[i + nx];
            ax[i] = sum;
        } else {
            ax[i] = 0.0f;
        }
        /* Bottom row j = ny - 1 */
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
    if (!active[idx]) return;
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

static void mg_smooth_rbgs(MgLevel *lvl, int sweeps, const uint8_t *restrict lcp_wall_adj)
{
    const int nx = lvl->nx;
    const int ny = lvl->ny;
    const float *restrict inv_diag = lvl->inv_diag;
    const float *restrict a_px = lvl->a_px;
    const float *restrict a_py = lvl->a_py;
    const float *restrict b = lvl->b;
    const uint8_t *restrict active = lvl->active;
    float *restrict x = lvl->x;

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
            /* Top & bottom border rows (for coarse levels where border cells can be active) */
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

static void mg_build_coarse_operators(FluidSim *sim)
{
    for (int l = 1; l < sim->mg_levels; l++) {
        const MgLevel *fine = &sim->mg[l - 1];
        MgLevel *coarse = &sim->mg[l];
        const int fnx = fine->nx;
        const int cnx = coarse->nx;
        const int cny = coarse->ny;

        for (int J = 0; J < cny; J++) {
            const int j0 = J * 2;
            const int j1 = j0 + 1;
            for (int I = 0; I < cnx; I++) {
                const int i0 = I * 2;
                const int i1 = i0 + 1;
                const int cidx = J * cnx + I;

                const int f00 = j0 * fnx + i0;
                const int f10 = j0 * fnx + i1;
                const int f01 = j1 * fnx + i0;
                const int f11 = j1 * fnx + i1;

                const uint8_t act = (uint8_t)(fine->active[f00] | fine->active[f10] |
                                              fine->active[f01] | fine->active[f11]);
                coarse->active[cidx] = act;
                coarse->a_px[cidx] = 0.0f;
                coarse->a_py[cidx] = 0.0f;
                coarse->a_diag[cidx] = 0.0f;
                coarse->inv_diag[cidx] = 0.0f;

                if (!act) continue;

                /* Galerkin face conductance across right boundary (i1 -> i1+1) */
                if (I + 1 < cnx) {
                    coarse->a_px[cidx] = 0.25f * (fine->a_px[f10] + fine->a_px[f11]);
                }
                /* Galerkin face conductance across bottom boundary (j1 -> j1+1) */
                if (J + 1 < cny) {
                    coarse->a_py[cidx] = 0.25f * (fine->a_py[f01] + fine->a_py[f11]);
                }
            }
        }

        /* Compute Galerkin coarse diagonal = sum(|off_diag|) + 0.25 * sum(fine Dirichlet excess) */
        for (int J = 0; J < cny; J++) {
            const int j0 = J * 2;
            const int j1 = j0 + 1;
            for (int I = 0; I < cnx; I++) {
                const int cidx = J * cnx + I;
                if (!coarse->active[cidx]) continue;

                const int i0 = I * 2;
                const int i1 = i0 + 1;
                const int kids[4] = {
                    j0 * fnx + i0, j0 * fnx + i1,
                    j1 * fnx + i0, j1 * fnx + i1
                };
                const int ki[4] = { i0, i1, i0, i1 };
                const int kj[4] = { j0, j0, j1, j1 };

                float dirichlet_sum = 0.0f;
                for (int k = 0; k < 4; k++) {
                    const int fidx = kids[k];
                    if (!fine->active[fidx]) continue;
                    float excess = fine->a_diag[fidx];
                    if (ki[k] + 1 < fnx)      excess += fine->a_px[fidx];
                    if (ki[k] > 0)            excess += fine->a_px[fidx - 1];
                    if (kj[k] + 1 < fine->ny) excess += fine->a_py[fidx];
                    if (kj[k] > 0)            excess += fine->a_py[fidx - fnx];
                    if (excess > 0.0f) dirichlet_sum += excess;
                }

                float diag = 0.25f * dirichlet_sum;
                if (I + 1 < cnx) diag -= coarse->a_px[cidx];
                if (I > 0)       diag -= coarse->a_px[cidx - 1];
                if (J + 1 < cny) diag -= coarse->a_py[cidx];
                if (J > 0)       diag -= coarse->a_py[cidx - cnx];

                const float safe_diag = (diag > 1e-6f) ? diag : 1.0f;
                coarse->a_diag[cidx] = safe_diag;
                coarse->inv_diag[cidx] = 1.0f / safe_diag;
            }
        }
    }
}

static void mg_vcycle(FluidSim *sim)
{
    int top = sim->mg_levels - 1;
    if (top >= FLUID_MAX_MG_LEVELS) top = FLUID_MAX_MG_LEVELS - 1;
    if (top < 0) return;

    /* Downward leg: pre-smooth + residual + restrict */
    for (int level = 0; level < top; level++) {
        MgLevel *lvl = &sim->mg[level];
        MgLevel *coarse = &sim->mg[level + 1];
        const int n = lvl->nx * lvl->ny;

        mg_smooth_rbgs(lvl, 1, NULL);
        mg_apply_operator(lvl, lvl->x, lvl->r);

        const int n_threads = fluid_omp_threads(4);
        (void)n_threads;
        float *restrict lr = lvl->r;
        const float *restrict lb = lvl->b;
        const uint8_t *restrict lact = lvl->active;
        #pragma omp parallel for schedule(static) num_threads(n_threads) if (n >= 65536)
        for (int i = 0; i < n; i++) {
            lr[i] = lact[i] ? (lb[i] - lr[i]) : 0.0f;
        }

        const int fnx = lvl->nx;
        const int cnx = coarse->nx;
        const int cny = coarse->ny;
        for (int J = 0; J < cny; J++) {
            const int j0 = J * 2;
            const int j1 = j0 + 1;
            for (int I = 0; I < cnx; I++) {
                const int i0 = I * 2;
                const int i1 = i0 + 1;
                const int cidx = J * cnx + I;
                coarse->x[cidx] = 0.0f;
                if (!coarse->active[cidx]) {
                    coarse->b[cidx] = 0.0f;
                    continue;
                }
                coarse->b[cidx] = 0.25f * (
                    lvl->r[j0 * fnx + i0] + lvl->r[j0 * fnx + i1] +
                    lvl->r[j1 * fnx + i0] + lvl->r[j1 * fnx + i1]
                );
            }
        }
    }

    /* Coarsest level solve */
    mg_smooth_rbgs(&sim->mg[top], 6, NULL);

    /* Upward leg: prolongate + post-smooth */
    for (int level = top - 1; level >= 0; level--) {
        MgLevel *lvl = &sim->mg[level];
        const MgLevel *coarse = &sim->mg[level + 1];
        const int fnx = lvl->nx;
        const int cnx = coarse->nx;

        const int n_threads = fluid_omp_threads(4);
        (void)n_threads;
        #pragma omp parallel for schedule(static) num_threads(n_threads) if (fnx * lvl->ny >= 65536)
        for (int j = 0; j < lvl->ny; j++) {
            const int J = j / 2;
            const int frow = j * fnx;
            const int crow = J * cnx;
            for (int i = 0; i < fnx; i++) {
                const int idx = frow + i;
                if (lvl->active[idx]) {
                    lvl->x[idx] += coarse->x[crow + (i >> 1)];
                }
            }
        }

        mg_smooth_rbgs(lvl, 1, NULL);
    }
}

void fluid_mg_solve_pressure(FluidSim *sim, float dt)
{
    const int nx = sim->nx;
    const int ny = sim->ny;
    const int n = nx * ny;
    const int nxp = nx + 1;
    MgLevel *lvl0 = &sim->mg[0];

    /* 1. Assemble level-0 variational cut-cell + ghost-fluid SPD Poisson system */
    const int n_threads = fluid_omp_threads(4);
    (void)n_threads;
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
            lvl0->b[idx] = 0.0f;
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
            lvl0->b[idx] = -div / dt + (1.6f * open_frac * vol_err) / dt;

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
                lvl0->b[idx] = 0.0f;
                sim->pressure[idx] = 0.0f;
            }
        }
    }

    if (fluid_count == 0) {
        sim->last_pcg_iters = 0;
        return;
    }

    /* Cache original level-0 RHS for the final Wall-Separation LCP pass */
    memcpy(sim->pcg_b0, lvl0->b, (size_t)n * sizeof(float));

    /* 2. Build Galerkin coarse MG levels */
    mg_build_coarse_operators(sim);

    /* 3. Matrix-Free MGPCG (warm-started from previous frame's pressure) */
    float *restrict x = sim->pressure;
    float *restrict r = sim->pcg_r;
    float *restrict z = sim->pcg_z;
    float *restrict p = sim->pcg_p;
    float *restrict ap = sim->pcg_ap;
    const float *restrict b0 = sim->pcg_b0;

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
        memcpy(lvl0->b, r, (size_t)n * sizeof(float));
        memset(lvl0->x, 0, (size_t)n * sizeof(float));
        mg_vcycle(sim);
        memcpy(z, lvl0->x, (size_t)n * sizeof(float));
        memcpy(p, z, (size_t)n * sizeof(float));

        double rz_old = 0.0;
        for (int j = 0; j < ny; j++) {
            const int row = j * nx;
            float row_rz = 0.0f;
            for (int i = 0; i < nx; i++) {
                row_rz += r[row + i] * z[row + i];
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
            if (new_r2 <= tol2) break;

            memcpy(lvl0->b, r, (size_t)n * sizeof(float));
            memset(lvl0->x, 0, (size_t)n * sizeof(float));
            mg_vcycle(sim);
            memcpy(z, lvl0->x, (size_t)n * sizeof(float));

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

    /* 4. Final Projected RBGS LCP sweep on wall-adjacent cells (reuses cached RHS b0) */
    memcpy(lvl0->x, x, (size_t)n * sizeof(float));
    memcpy(lvl0->b, b0, (size_t)n * sizeof(float));
    mg_smooth_rbgs(lvl0, 1, sim->wall_adj);
    memcpy(x, lvl0->x, (size_t)n * sizeof(float));

    sim->last_pcg_iters = (iters > max_pcg_iters) ? max_pcg_iters : iters;
}
