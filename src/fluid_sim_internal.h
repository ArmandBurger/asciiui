#ifndef ASCIIUI_FLUID_SIM_INTERNAL_H
#define ASCIIUI_FLUID_SIM_INTERNAL_H

#include "fluid_sim.h"

bool fluid_mg_alloc_level(MgLevel *lvl, int nx, int ny);
void fluid_mg_free_level(MgLevel *lvl);
void fluid_mg_solve_pressure(FluidSim *sim, float dt);

#endif /* ASCIIUI_FLUID_SIM_INTERNAL_H */
