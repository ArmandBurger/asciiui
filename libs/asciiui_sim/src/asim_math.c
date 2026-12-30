#include "asciiui_sim/math.h"

void asim_build_nodal_sdf(const float *cell_sdf, int nx, int ny, float *out_node_sdf)
{
    if (!cell_sdf || !out_node_sdf || nx < 2 || ny < 2) return;
    const int nxp = nx + 1;
    const int nyp = ny + 1;
    for (int j = 0; j < nyp; j++) {
        const int j0 = asim_clampi(j - 1, 0, ny - 1);
        const int j1 = asim_clampi(j, 0, ny - 1);
        const int r0 = j0 * nx;
        const int r1 = j1 * nx;
        const int nr = j * nxp;
        for (int i = 0; i < nxp; i++) {
            const int i0 = asim_clampi(i - 1, 0, nx - 1);
            const int i1 = asim_clampi(i, 0, nx - 1);
            out_node_sdf[nr + i] = 0.25f * (
                cell_sdf[r0 + i0] +
                cell_sdf[r0 + i1] +
                cell_sdf[r1 + i0] +
                cell_sdf[r1 + i1]
            );
        }
    }
}

void asim_build_face_apertures(const float *node_sdf, int nx, int ny,
                               float *out_u_theta, float *out_v_theta)
{
    if (!node_sdf || nx < 2 || ny < 2) return;
    const int nxp = nx + 1;

    if (out_u_theta) {
        for (int j = 0; j < ny; j++) {
            for (int i = 0; i <= nx; i++) {
                const int u_idx = j * nxp + i;
                if (i <= 1 || i >= nx - 1 || j == 0 || j == ny - 1) {
                    out_u_theta[u_idx] = 0.0f;
                } else {
                    const float pa = node_sdf[j * nxp + i];
                    const float pb = node_sdf[(j + 1) * nxp + i];
                    const float th = asim_open_aperture(pa, pb);
                    out_u_theta[u_idx] = (th < 0.05f) ? 0.0f : th;
                }
            }
        }
    }

    if (out_v_theta) {
        for (int j = 0; j <= ny; j++) {
            for (int i = 0; i < nx; i++) {
                const int v_idx = j * nx + i;
                if (j <= 1 || j >= ny - 1 || i == 0 || i == nx - 1) {
                    out_v_theta[v_idx] = 0.0f;
                } else {
                    const float pa = node_sdf[j * nxp + i];
                    const float pb = node_sdf[j * nxp + (i + 1)];
                    const float th = asim_open_aperture(pa, pb);
                    out_v_theta[v_idx] = (th < 0.05f) ? 0.0f : th;
                }
            }
        }
    }
}

float asim_mac_sample_u(const float *u, int nx, int ny, float gx, float gy)
{
    if (!u || nx < 2 || ny < 2) return 0.0f;
    const int nxp = nx + 1;
    const float qx = asim_clampf(gx, 0.0f, (float)nx - 1e-4f);
    const float qy = asim_clampf(gy - 0.5f, 0.0f, (float)(ny - 1) - 1e-4f);
    const int bx = asim_clampi((int)qx, 0, nx - 1);
    const int by = asim_clampi((int)qy, 0, ny - 2);
    const float fx = asim_clampf(qx - (float)bx, 0.0f, 1.0f);
    const float fy = asim_clampf(qy - (float)by, 0.0f, 1.0f);
    const int idx0 = by * nxp + bx;
    const int idx1 = idx0 + nxp;
    const float u0 = u[idx0] * (1.0f - fx) + u[idx0 + 1] * fx;
    const float u1 = u[idx1] * (1.0f - fx) + u[idx1 + 1] * fx;
    return u0 * (1.0f - fy) + u1 * fy;
}

float asim_mac_sample_v(const float *v, int nx, int ny, float gx, float gy)
{
    if (!v || nx < 2 || ny < 2) return 0.0f;
    const float qx = asim_clampf(gx - 0.5f, 0.0f, (float)(nx - 1) - 1e-4f);
    const float qy = asim_clampf(gy, 0.0f, (float)ny - 1e-4f);
    const int bx = asim_clampi((int)qx, 0, nx - 2);
    const int by = asim_clampi((int)qy, 0, ny - 1);
    const float fx = asim_clampf(qx - (float)bx, 0.0f, 1.0f);
    const float fy = asim_clampf(qy - (float)by, 0.0f, 1.0f);
    const int idx0 = by * nx + bx;
    const int idx1 = idx0 + nx;
    const float v0 = v[idx0] * (1.0f - fx) + v[idx0 + 1] * fx;
    const float v1 = v[idx1] * (1.0f - fx) + v[idx1 + 1] * fx;
    return v0 * (1.0f - fy) + v1 * fy;
}

float asim_mac_sample_cell(const float *field, int nx, int ny, float gx, float gy)
{
    if (!field || nx < 2 || ny < 2) return 0.0f;
    const float sx = asim_clampf(gx - 0.5f, 0.0f, (float)(nx - 1) - 1e-4f);
    const float sy = asim_clampf(gy - 0.5f, 0.0f, (float)(ny - 1) - 1e-4f);
    const int i0 = asim_clampi((int)sx, 0, nx - 2);
    const int j0 = asim_clampi((int)sy, 0, ny - 2);
    const float fx = asim_clampf(sx - (float)i0, 0.0f, 1.0f);
    const float fy = asim_clampf(sy - (float)j0, 0.0f, 1.0f);
    const int r0 = j0 * nx + i0;
    const int r1 = r0 + nx;
    const float c0 = field[r0] * (1.0f - fx) + field[r0 + 1] * fx;
    const float c1 = field[r1] * (1.0f - fx) + field[r1 + 1] * fx;
    return c0 * (1.0f - fy) + c1 * fy;
}

void asim_mac_sample_vel(const float *u, const float *v, int nx, int ny,
                         float gx, float gy, float *out_vx, float *out_vy)
{
    if (out_vx) *out_vx = asim_mac_sample_u(u, nx, ny, gx, gy);
    if (out_vy) *out_vy = asim_mac_sample_v(v, nx, ny, gx, gy);
}

float asim_mac_vorticity_at(const float *u, const float *v, int nx, int ny, int i, int j)
{
    if (!u || !v || i <= 0 || i >= nx - 1 || j <= 0 || j >= ny - 1) return 0.0f;
    const int nxp = nx + 1;
    const int row = j * nx;
    const float dv_dx = 0.25f * (
        (v[row + (i + 1)] + v[row + nx + (i + 1)]) -
        (v[row + (i - 1)] + v[row + nx + (i - 1)])
    );
    const float du_dy = 0.25f * (
        (u[(j + 1) * nxp + i] + u[(j + 1) * nxp + (i + 1)]) -
        (u[(j - 1) * nxp + i] + u[(j - 1) * nxp + (i + 1)])
    );
    return dv_dx - du_dy;
}
