# asciiui_sim

A fast, modular, zero-dependency C17 2D fluid simulation and math library extracted from [asciiui](../../).

- **CPU Fluid Solver (`asciiui_sim`)**: Hybrid 2-PPC MAC FLIP/PIC + variational cut-cell Ghost-Fluid Geometric Multigrid pressure projection + 8×8 calm-water sleep tiles + optional OpenMP parallelism. Zero external dependencies (C17 + `libm`).
- **GPU Fluid Solver (`asciiui_sim_gpu`, optional)**: Pure OpenGL 3.3 Core / WebGL2 (ES 3.0) Ping-Pong FBO Eulerian solver with conservative TVD Superbee density advection, Olsson-Kreiss interface sharpening, and GPU Multigrid V-cycles. Zero raylib/SDL/GLFW dependency; works inside any active OpenGL 3.3 or WebGL2 context and exposes raw physical GL texture handles (`density`, `velocity`, `pressure`, `solid`) plus an optional RGBA8 visualization pack pass and 64×32 CPU buoyancy probe.
- **Reusable Math Building Blocks**: Standalone 2D variable-coefficient Geometric Multigrid Poisson/SPD solver (`AsimMgSolver`), staggered MAC grid bilinear samplers, 2D SDF primitives, variational open-aperture helpers, directional/radial `AsimGravityField`, deterministic RNG, and `-ffast-math`-safe IEEE-754 finiteness checks.
- **Engine-Agnostic**: `extern "C"` guarded for C, C++, Zig, Rust FFI, and Emscripten/WASM. MIT licensed.

---

## 5-Line CPU Quickstart

```c
#include <asciiui_sim/asciiui_sim.h>

AsimConfig cfg = asim_config_default(192, 96);
AsimSim *sim = asim_create(&cfg);
asim_load_preset(sim, ASIM_PRESET_DAM_BREAK);

AsimStepParams params = asim_step_params_default(96);
for (int i = 0; i < 120; i++) {
    asim_step(sim, &params, 1.0f / 120.0f);
}

AsimView v = asim_view(sim);
/* Read v.density[j * v.nx + i], v.u, v.v, v.pressure, v.px/py, or call asim_sample_fluid() */
asim_destroy(sim);
```

---

## Building & Integrating

### With CMake (`add_subdirectory` or `FetchContent`)

```cmake
add_subdirectory(libs/asciiui_sim)

# CPU fluid + math core only:
target_link_libraries(my_game PRIVATE asciiui_sim::sim)

# CPU + pure OpenGL 3.3 / WebGL2 GPU solver:
target_link_libraries(my_game PRIVATE asciiui_sim::gpu)
```

### Direct C Compilation (No CMake Required)

```bash
# CPU core + math (works out of the box):
cc -std=c17 -O3 -ffast-math -fopenmp -Ilibs/asciiui_sim/include \
    my_game.c \
    libs/asciiui_sim/src/asim_math.c \
    libs/asciiui_sim/src/asim_mg.c \
    libs/asciiui_sim/src/asim_sim.c \
    -lm -o my_game

# With pure-GL GPU solver (uses checked-in fallback embedded shaders):
cc -std=c17 -O3 -ffast-math -Ilibs/asciiui_sim/include \
    my_gl_game.c \
    libs/asciiui_sim/src/asim_math.c \
    libs/asciiui_sim/src/asim_mg.c \
    libs/asciiui_sim/src/asim_sim.c \
    libs/asciiui_sim/src/asim_gpu.c \
    -lm -ldl -o my_gl_game
```

---

## Optional GPU Solver Usage (OpenGL 3.3 / WebGL2)

```c
#include <asciiui_sim/asciiui_sim.h>
#include <asciiui_sim/gpu.h>

/* After creating an OpenGL 3.3 Core or WebGL2 context: */
AsimGpuConfig gcfg = asim_gpu_config_default();
gcfg.get_proc_address = NULL; /* Or pass glfwGetProcAddress / SDL_GL_GetProcAddress */
AsimGpu *gpu = asim_gpu_create(&gcfg);

asim_gpu_sync_from_sim(gpu, sim, ASIM_GPU_VIZ_SURFACE_FOAM);

/* Each frame: */
asim_gpu_step(gpu, sim, &params, 1.0f / 120.0f);
asim_gpu_finish_frame(gpu, sim, ASIM_GPU_VIZ_SURFACE_FOAM, false, 1.0f / 120.0f);

AsimGpuTextures tex = asim_gpu_textures(gpu);
/* Bind tex.density_tex / tex.velocity_tex / tex.pressure_tex in your own shaders,
 * or render tex.packed_rgba8_tex directly. */
```

---

## Coupling External Rigid Bodies (Box2D, Chipmunk, Custom Physics)

`asciiui_sim` stays decoupled from your physics engine via zero-copy dynamic obstacle buffers and fluid samplers:

```c
/* 1. Fluid -> Rigid Body (buoyancy / drag) */
float dens = 0.0f, vx = 0.0f, vy = 0.0f;
asim_sample_fluid(sim, body_x, body_y, &dens, &vx, &vy);
/* On GPU, read the throttled 64x32 probe via asim_gpu_probe(gpu). */

/* 2. Rigid Body -> Fluid (moving solid SDF + surface velocity) */
AsimDynamicSolids ds = asim_begin_dynamic_solids(sim, true);
asim_stamp_solid_circle(&ds, body_x, body_y, body_r, body_vx, body_vy);
asim_end_dynamic_solids(sim, true);
asim_wake_region(sim, body_x - body_r - 2.0f, body_y - body_r - 2.0f,
                      body_x + body_r + 2.0f, body_y + body_r + 2.0f);
```

---

## Standalone Low-Level Math API (`AsimMgSolver`)

Use `<asciiui_sim/mg.h>` and `<asciiui_sim/math.h>` independently for smoke, heat/diffusion, electrostatics, or potential-field pathfinding:

```c
AsimMgSolver mg;
asim_mg_init(&mg, 64, 64, 0);
asim_mg_assemble_poisson(&mg, active_mask, dirichlet_mask, NULL, NULL);
asim_mg_solve(&mg, rhs, x, 6, NULL);
float err = asim_mg_residual_l2(&mg, rhs, x);
asim_mg_free(&mg);
```

See [examples/cpu_quickstart.c](examples/cpu_quickstart.c) and [examples/math_poisson.c](examples/math_poisson.c) for runnable programs.

## Running Unit Tests & Examples

```bash
cmake -S libs/asciiui_sim -B build/sim-tests -DASIM_BUILD_TESTS=ON -DASIM_BUILD_EXAMPLES=ON
cmake --build build/sim-tests -j
ctest --test-dir build/sim-tests --output-on-failure
```
