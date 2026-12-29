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
    lvl->a_px = (float *)calloc(n, sizeof(float));
    lvl->a_py = (float *)calloc(n, sizeof(float));
    lvl->x = (float *)calloc(n, sizeof(float));
    lvl->b = (float *)calloc(n, sizeof(float));
    lvl->r = (float *)calloc(n, sizeof(float));
    lvl->active = (uint8_t *)calloc(n, sizeof(uint8_t));
    return lvl->a_diag && lvl->a_px && lvl->a_py && lvl->x && lvl->b && lvl->r && lvl->active;
}

void fluid_mg_free_level(MgLevel *lvl)
{
    free(lvl->a_diag);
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

static void mg_apply_operator(const MgLevel *lvl, const float *x, float *ax)
{
    const int nx = lvl->nx;
    const int ny = lvl->ny;
    const float *a_diag = lvl->a_diag;
    const float *a_px = lvl->a_px;
    const float *a_py = lvl->a_py;
    const uint8_t *active = lvl->active;

    const int n_threads = fluid_omp_threads(4);
    (void)n_threads;
    #pragma omp parallel for schedule(static) num_threads(n_threads) if (nx * ny >= 65536)
    for (int j = 0; j < ny; j++) {
        const int row = j * nx;
        for (int i = 0; i < nx; i++) {
            const int idx = row + i;
            if (!active[idx]) {
                ax[idx] = 0.0f;
                continue;
            }
            float sum = a_diag[idx] * x[idx];
            if (i + 1 < nx) sum += a_px[idx] * x[idx + 1];
            if (i > 0)      sum += a_px[idx - 1] * x[idx - 1];
            if (j + 1 < ny) sum += a_py[idx] * x[idx + nx];
            if (j > 0)      sum += a_py[idx - nx] * x[idx - nx];
            ax[idx] = sum;
        }
    }
}

static void mg_smooth_rbgs(MgLevel *lvl, int sweeps, const uint8_t *lcp_wall_adj)
{
    const int nx = lvl->nx;
    const int ny = lvl->ny;
    const float *a_diag = lvl->a_diag;
    const float *a_px = lvl->a_px;
    const float *a_py = lvl->a_py;
    const float *b = lvl->b;
    const uint8_t *active = lvl->active;
    float *x = lvl->x;

    const int n_threads = fluid_omp_threads(4);
    (void)n_threads;
    if (nx * ny >= 65536) {
        #pragma omp parallel num_threads(n_threads)
        {
            for (int s = 0; s < sweeps; s++) {
                for (int color = 0; color < 2; color++) {
                    #pragma omp for schedule(static)
                    for (int j = 0; j < ny; j++) {
                        const int row = j * nx;
                        const int start_i = (j + color) & 1;
                        for (int i = start_i; i < nx; i += 2) {
                            const int idx = row + i;
                            if (!active[idx]) continue;

                            float rhs = b[idx];
                            if (i + 1 < nx) rhs -= a_px[idx] * x[idx + 1];
                            if (i > 0)      rhs -= a_px[idx - 1] * x[idx - 1];
                            if (j + 1 < ny) rhs -= a_py[idx] * x[idx + nx];
                            if (j > 0)      rhs -= a_py[idx - nx] * x[idx - nx];

                            float next_x = rhs / a_diag[idx];
                            if (lcp_wall_adj != NULL && lcp_wall_adj[idx] && next_x < 0.0f) {
                                next_x = 0.0f;
                            }
                            x[idx] = next_x;
                        }
                    }
                }
            }
        }
        return;
    }

    for (int s = 0; s < sweeps; s++) {
        for (int color = 0; color < 2; color++) {
            for (int j = 0; j < ny; j++) {
                const int row = j * nx;
                const int start_i = (j + color) & 1;
                for (int i = start_i; i < nx; i += 2) {
                    const int idx = row + i;
                    if (!active[idx]) continue;

                    float rhs = b[idx];
                    if (i + 1 < nx) rhs -= a_px[idx] * x[idx + 1];
                    if (i > 0)      rhs -= a_px[idx - 1] * x[idx - 1];
                    if (j + 1 < ny) rhs -= a_py[idx] * x[idx + nx];
                    if (j > 0)      rhs -= a_py[idx - nx] * x[idx - nx];

                    float next_x = rhs / a_diag[idx];
                    if (lcp_wall_adj != NULL && lcp_wall_adj[idx] && next_x < 0.0f) {
                        next_x = 0.0f;
                    }
                    x[idx] = next_x;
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

                coarse->a_diag[cidx] = (diag > 1e-6f) ? diag : 1.0f;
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
        #pragma omp parallel for schedule(static) num_threads(n_threads) if (n >= 65536)
        for (int i = 0; i < n; i++) {
            lvl->r[i] = lvl->active[i] ? (lvl->b[i] - lvl->r[i]) : 0.0f;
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
                lvl0->active[idx] = 1;
                fluid_count++;
            } else {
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

    /* 3. Matrix-Free MGPCG (warm-started from previous frame's pressure) */
    float *x = sim->pressure;
    float *r = sim->pcg_r;
    float *z = sim->pcg_z;
    float *p = sim->pcg_p;
    float *ap = sim->pcg_ap;

    mg_apply_operator(lvl0, x, ap);

    double r_norm2 = 0.0;
    double b_norm2 = 0.0;
    for (int i = 0; i < n; i++) {
        if (lvl0->active[i]) {
            const float ri = lvl0->b[i] - ap[i];
            r[i] = ri;
            r_norm2 += (double)ri * (double)ri;
            b_norm2 += (double)lvl0->b[i] * (double)lvl0->b[i];
        } else {
            x[i] = 0.0f;
            r[i] = 0.0f;
        }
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
        for (int i = 0; i < n; i++) {
            rz_old += (double)r[i] * (double)z[i];
        }

        for (iters = 1; iters <= max_pcg_iters; iters++) {
            mg_apply_operator(lvl0, p, ap);

            double pap = 0.0;
            for (int i = 0; i < n; i++) {
                pap += (double)p[i] * (double)ap[i];
            }
            if (pap <= 1e-12) break;

            const float alpha = (float)(rz_old / pap);
            double new_r2 = 0.0;
            for (int i = 0; i < n; i++) {
                if (lvl0->active[i]) {
                    x[i] += alpha * p[i];
                    r[i] -= alpha * ap[i];
                    new_r2 += (double)r[i] * (double)r[i];
                }
            }
            if (new_r2 <= tol2) break;

            memcpy(lvl0->b, r, (size_t)n * sizeof(float));
            memset(lvl0->x, 0, (size_t)n * sizeof(float));
            mg_vcycle(sim);
            memcpy(z, lvl0->x, (size_t)n * sizeof(float));

            double rz_new = 0.0;
            for (int i = 0; i < n; i++) {
                rz_new += (double)r[i] * (double)z[i];
            }
            if (fabs(rz_old) <= 1e-16) break;

            const float beta = (float)(rz_new / rz_old);
            for (int i = 0; i < n; i++) {
                if (lvl0->active[i]) {
                    p[i] = z[i] + beta * p[i];
                }
            }
            rz_old = rz_new;
        }
    }

    /* 4. Final Projected RBGS LCP sweeps on wall-adjacent cells so water peels off overhangs */
    memcpy(lvl0->x, x, (size_t)n * sizeof(float));

    #pragma omp parallel for schedule(static) num_threads(n_threads) if (n >= 65536)
    for (int j = 0; j < ny; j++) {
        const int row = j * nx;
        for (int i = 0; i < nx; i++) {
            const int idx = row + i;
            if (!lvl0->active[idx]) {
                lvl0->b[idx] = 0.0f;
                continue;
            }
            const float tu_l = sim->u_theta[j * nxp + i];
            const float tu_r = sim->u_theta[j * nxp + (i + 1)];
            const float tv_t = sim->v_theta[j * nx + i];
            const float tv_b = sim->v_theta[(j + 1) * nx + i];
            const float div =
                tu_r * sim->u[j * nxp + (i + 1)] - tu_l * sim->u[j * nxp + i] +
                tv_b * sim->v[(j + 1) * nx + i] - tv_t * sim->v[j * nx + i];
            const float vol_err = fmaxf(0.0f, sim->density[idx] - 1.05f);
            lvl0->b[idx] = -div / dt + 2.0f * vol_err / dt;
        }
    }
    mg_smooth_rbgs(lvl0, 1, sim->wall_adj);
    memcpy(x, lvl0->x, (size_t)n * sizeof(float));

    sim->last_pcg_iters = (iters > max_pcg_iters) ? max_pcg_iters : iters;
}
