<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/readme/hero-dark.svg" />
    <source media="(prefers-color-scheme: light)" srcset="assets/readme/hero-light.svg" />
    <img alt="ASCIIUI — Interactive 2D ASCII Fluid and Rigid-Typography Sandbox" src="assets/readme/hero-dark.svg" width="100%" />
  </picture>
</p>

<p align="center">
  <strong>An interactive 2D ASCII fluid &amp; rigid-typography sandbox written in C + raylib</strong>,<br />
  powered by <a href="libs/asciiui_sim/README.md"><code>asciiui_sim</code></a> — a standalone, zero-dependency 2D fluid &amp; multigrid math library for desktop and WebGL2.
</p>

<p align="center">
  <a href="https://github.com/ArmandBurger/asciiui/releases/latest"><strong>Download v2.0.0</strong></a>
  &nbsp;·&nbsp;
  <a href="#quick-start">Quick Start</a>
  &nbsp;·&nbsp;
  <a href="#controls--scenes">Controls &amp; Scenes</a>
  &nbsp;·&nbsp;
  <a href="#performance">Performance</a>
  &nbsp;·&nbsp;
  <a href="#reusable-library-libsasciiui_sim"><code>asciiui_sim</code> Library</a>
  &nbsp;·&nbsp;
  <a href="LICENSE">MIT License</a>
</p>

---

## Two Projects in One

<table>
  <tr>
    <td width="50%" valign="top">
      <h3>Part I · Playable Sandbox (<code>asciiui</code>)</h3>
      <ul>
        <li><strong>Dual Solvers</strong> — Toggle live between the OpenGL 3.3 / WebGL2 Ping-Pong FBO GPU solver and the OpenMP / Wasm-SIMD CPU FLIP/PIC solver.</li>
        <li><strong>Two-Way Rigid Typography</strong> — Spawn floating, sinking, or pinned 5×7 ASCII letters (scales 1–4); grab, drag, and throw them through the water.</li>
        <li><strong>Controllable Gravity &amp; Flow</strong> — Flip gravity (<code>↓ ↑ ← →</code>), use mobile tilt sensors, bind a radial gravity well to any letter, and place spigots, drains, and walls.</li>
        <li><strong>5 Themes × 4 Water Palettes</strong> — Braille 2×4 sub-cell rendering, Halftone, Contour, and Tonal ASCII across Monochrome Raised, Kernel Blueprint, Warm Paper, Phosphor Green, and Amber CRT.</li>
        <li><strong>Desktop &amp; Mobile Touch UI</strong> — Full keyboard/mouse HUD on desktop; responsive touch bars, animated 4-tab bottom sheet, and 4-finger multi-touch stir on narrow/mobile viewports.</li>
      </ul>
    </td>
    <td width="50%" valign="top">
      <h3>Part II · Reusable C Library (<code>libs/asciiui_sim</code>)</h3>
      <ul>
        <li><strong>Zero-Dependency CPU Core</strong> (<code>asciiui_sim::sim</code>) — 2-PPC MAC FLIP/PIC + variational cut-cell Ghost-Fluid Geometric Multigrid + 8×8 calm-water sleep tiles.</li>
        <li><strong>Pure OpenGL 3.3 / WebGL2 Module</strong> (<code>asciiui_sim::gpu</code>) — Zero raylib/SDL/GLFW dependency; exposes raw physical GL texture handles (<code>density</code>, <code>velocity</code>, <code>pressure</code>, <code>solid</code>), optional RGBA8 packing, and a 64×32 buoyancy probe.</li>
        <li><strong>Low-Level Math Primitives</strong> — Standalone 2D Geometric Multigrid Poisson/MGPCG solver (<code>AsimMgSolver</code>), staggered MAC samplers, 2D SDFs, variational apertures, and gravity fields.</li>
        <li><strong>Engine-Agnostic FFI</strong> — Plain C API with <code>extern "C"</code> guards for C, C++, Zig, Rust, and Emscripten/WASM.</li>
      </ul>
    </td>
  </tr>
</table>

---

## Controls & Scenes

### Interactive Tools

| Tool | Mouse / Touch Action | Shortcut |
| :--- | :--- | :--- |
| **`[STIR]`** | Flick water (up to 4 simultaneous touch fingers) or grab &amp; throw physics letters | `LMB` / Touch · `RMB` pins letter |
| **`[LETTER]`** | Spawn floating, sinking, or pinned 5×7 physics glyphs (scale `1`–`4`) | Type `A`–`Z` / `0`–`9` · `Shift` pins |
| **`[FLOW]`** | Place continuous mini-spigots `[▼]` (up to 4) or vortex drains `[◆]` (up to 4) | `Shift` switches spigot / drain |
| **`[GRAV]`** | Drag a free radial gravity point or click any letter to make it a gravity attractor | `G` / HUD gravity toggles / Tilt |
| **`[WALL]` / `[POUR]` / `[ERASE]`** | Paint solid walls, pour fresh water streams, or erase walls, letters &amp; flow nodes | `RMB` paints walls · `Shift + RMB` erases |

> Press **`Tab`** or **`Esc`** to open the full settings overlay, **`Space`** to pause/resume, **`R`** to reset, and **`1`–`7`** to switch presets.

### 7 Built-in Presets

| Key | Preset | Description |
| :-: | :--- | :--- |
| `1` | **Floating Logo** | Half-filled calm basin with static `ASCIIUI` hero letters — click or drag any letter to wake it |
| `2` | **Logo Collapse** | The `ASCIIUI` title drops straight into a calm pool with two-way buoyancy and splashes |
| `3` | **Glyph Pachinko** | Staggered pinned glyph pegs, dual top spigots, and tumbling letters |
| `4` | **Dam Break** | Classic collapsing water column crashing into floating typography |
| `5` | **Logo Waterfall** | Overhead spigot pouring continuously over the `ASCIIUI` wordmark |
| `6` | **Twin Jets** | High-velocity opposing jets colliding across the tank |
| `7` | **Sloshing Tank** | Cosine wave surface oscillation carrying buoyant letters |

---

## Performance

Measured on **AMD Ryzen 7 7700X (8C/16T)** + **AMD Radeon RX 7800 XT** (Mesa 25.2.8, OpenGL 4.6 Core), `FLOATING_LOGO` scene with 7 rigid letters (`bad: 0` non-finite particles across all tiers):

| Grid Tier | Particles (CPU) | v1.0.0 CPU | v2.0.0 CPU (`just bench`) | v2.0.0 GPU (Pipelined) | GPU Speedup vs v1.0 |
| :--- | ---: | ---: | ---: | ---: | ---: |
| **LOW** (`128×64`) | 7,152 | 0.544 ms | 0.266 ms (3,760 FPS) | **0.095 ms** (10,579 FPS) | **5.7×** |
| **MED** (`192×96`) | 16,518 | 1.264 ms | 0.475 ms (2,105 FPS) | **0.095 ms** (10,483 FPS) | **13.3×** |
| **HIGH** (`256×128`) | 29,977 | 1.826 ms | 0.907 ms (1,103 FPS) | **0.101 ms** (9,860 FPS) | **18.1×** |
| **ULTRA** (`384×192`) | 68,438 | 2.516 ms | 1.206 ms (829 FPS) | **0.124 ms** (8,079 FPS) | **20.3×** |
| **EXTREME** (`512×256`) | 122,946 | 4.481 ms | 2.065 ms (484 FPS) | **0.133 ms** (7,538 FPS) | **33.7×** |

- **WebAssembly bundle**: `index.html` + `asciiui.js` + `asciiui.wasm` total **~285 KiB gzipped** (WebGL2 ES 3.0 + Wasm SIMD128).
- **Decoupled 120 Hz physics**: Simulation runs on a fixed 120 Hz accumulator so behavior is identical at 60 Hz, 144 Hz, 280 Hz, or uncapped desktop frame rates.

---

## Quick Start

### Option A · Prebuilt Releases (No Compiler Needed)

Grab the ready-to-run bundles for **Linux x86_64**, **Windows x86_64**, or **WebAssembly (WebGL2)** from the [GitHub Releases](https://github.com/ArmandBurger/asciiui/releases/latest) page.

### Option B · Build from Source

Requires CMake 3.22+, a C17 compiler (`gcc` / `clang` / MinGW-w64 / Emscripten), and optionally [`just`](https://github.com/casey/just).

```bash
git clone --recursive https://github.com/ArmandBurger/asciiui.git
cd asciiui

just run            # Native Release (-O3 -march=native -ffast-math + OpenMP)
just serve          # Build & serve WebAssembly (WebGL2) at http://localhost:8080
just test-sim       # Run standalone asciiui_sim library unit tests & examples
just bench          # Run 5-tier 280 Hz CPU fluid benchmark
```

<details>
<summary><strong>More build &amp; packaging targets (CMake, Windows cross-compile, release bundles)</strong></summary>

```bash
# Direct CMake build without `just`:
cmake -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release -j
./build/release/asciiui

# Cross-compile standalone Windows x86_64 binary (requires mingw-w64):
just build-windows

# Build portable Linux x86_64 binary (no -march=native):
just build-linux-portable

# Package Linux, Windows, and WASM release archives with SHA256SUMS into dist/release/:
just package-release v2.0.0
```

</details>

---

## Reusable Library (`libs/asciiui_sim`)

The entire fluid simulation core and math engine lives in [`libs/asciiui_sim/`](libs/asciiui_sim/README.md) with **zero raylib dependency**.

### 5-Line CPU Quickstart

```c
#include <asciiui_sim/asciiui_sim.h>

AsimConfig cfg = asim_config_default(192, 96);
AsimSim *sim   = asim_create(&cfg);
asim_load_preset(sim, ASIM_PRESET_DAM_BREAK);

AsimStepParams params = asim_step_params_default(96);
asim_step(sim, &params, 1.0f / 120.0f);
```

<details>
<summary><strong>CMake integration, plain-C compilation, GPU module &amp; standalone MGPCG Poisson solver</strong></summary>

**CMake (`add_subdirectory` or `FetchContent`):**
```cmake
add_subdirectory(libs/asciiui_sim)
target_link_libraries(my_app PRIVATE asciiui_sim::sim) # CPU + math core
target_link_libraries(my_app PRIVATE asciiui_sim::gpu) # Optional pure OpenGL 3.3 / WebGL2 solver
```

**Direct C compilation (no CMake required):**
```bash
cc -std=c17 -O3 -ffast-math -fopenmp -Ilibs/asciiui_sim/include \
    my_game.c \
    libs/asciiui_sim/src/asim_math.c \
    libs/asciiui_sim/src/asim_mg.c \
    libs/asciiui_sim/src/asim_sim.c \
    -lm -o my_game
```

See [`libs/asciiui_sim/README.md`](libs/asciiui_sim/README.md), [`examples/cpu_quickstart.c`](libs/asciiui_sim/examples/cpu_quickstart.c), and [`examples/math_poisson.c`](libs/asciiui_sim/examples/math_poisson.c) for GPU setup, external rigid-body coupling (Box2D / Chipmunk / custom physics), and low-level `AsimMgSolver` usage.

</details>

---

## Project Layout

```text
asciiui/
├── libs/asciiui_sim/      # Self-contained C fluid + MG math + pure-GL GPU library
│   ├── include/asciiui_sim/  # asciiui_sim.h, sim.h, gpu.h, mg.h, math.h
│   ├── src/                  # asim_sim.c, asim_mg.c, asim_math.c, asim_gpu.c
│   ├── shaders/              # 12 GPU Ping-Pong FBO solver shaders (.frag)
│   ├── examples/             # cpu_quickstart.c, math_poisson.c
│   └── tests/                # Unit & regression test suite (ctest)
├── src/                   # ASCIIUI app, rigid_letters, GPU ASCII renderer, desktop & mobile UI
├── shaders/               # ASCII grid, 16-bit temporal EMA, MRT cell resolve, final draw
├── web/                   # Minimal Emscripten WebGL2 shell & ERR_RENDER_FAULT fallback
├── tools/                 # 5-tier CPU fluid benchmark harness
└── raylib/                # raylib 6.2 git submodule
```

---

## Requirements & License

- **Desktop**: OpenGL 3.3 capable GPU + X11/XWayland (Linux) or 64-bit Windows.
- **Web**: Any browser with WebGL2 and hardware acceleration enabled.
- **License**: Released under the [MIT License](LICENSE). Bundles [raylib](https://www.raylib.com/) (zlib/libpng) and [JetBrains Mono](https://www.jetbrains.com/lp/mono/) (OFL 1.1).
