#ifndef ASCIIUI_FLUID_SIM_INTERNAL_H
#define ASCIIUI_FLUID_SIM_INTERNAL_H

#include "fluid_sim.h"

#ifdef _OPENMP
#include <omp.h>
#endif

/* Pick a bounded worker count that always leaves physical cores free for the
 * OS scheduler, desktop compositor, and GPU driver (prevents barrier convoys). */
static inline int fluid_omp_threads(int cap)
{
#ifdef _OPENMP
    const int avail = omp_get_max_threads();
    int safe = (avail >= 8) ? (avail / 2 - 2) : (avail > 2 ? avail - 1 : 1);
    if (safe < 2 && avail >= 2) safe = 2;
    if (safe > cap) safe = cap;
    return safe;
#else
    (void)cap;
    return 1;
#endif
}

bool fluid_mg_alloc_level(MgLevel *lvl, int nx, int ny);
void fluid_mg_free_level(MgLevel *lvl);
void fluid_mg_solve_pressure(FluidSim *sim, float dt);

#endif /* ASCIIUI_FLUID_SIM_INTERNAL_H */
