set shell := ["bash", "-euo", "pipefail", "-c"]

emsdk_dir := env_var_or_default("EMSDK", "/home/alpha/emsdk")

# Default target: speed-optimized native Release build
default: build

# Alias for speed-optimized Release build
build: build-release

# Speed-optimized native Release build (-O3 -march=native -ffast-math + OpenMP)
build-release:
	cmake -B build/release -DCMAKE_BUILD_TYPE=Release
	cmake --build build/release -j

# Native Debug build with symbols
build-debug:
	cmake -B build/debug -DCMAKE_BUILD_TYPE=Debug
	cmake --build build/debug -j

# Size-optimized native Release build (-Os -flto + strip)
build-size:
	cmake -B build/size -DCMAKE_BUILD_TYPE=MinSizeRel
	cmake --build build/size -j
	strip build/size/asciiui
	ls -lh build/size/asciiui

# Subset JetBrains Mono to our exact used codepoints for tiny WASM embeds (optional)
subset-web-font:
	@src="assets/fonts/JetBrainsMono-Regular.ttf"; \
	dst="assets/fonts/JetBrainsMono-Web.ttf"; \
	if command -v pyftsubset >/dev/null 2>&1; then \
		pyftsubset "$src" --output-file="$dst" \
			--unicodes="U+0020-007E,U+00B0,U+00B7,U+2248,U+2500-259F,U+2190-2193,U+25B2,U+25BA,U+25BC,U+25C4,U+25C6" \
			--no-hinting --desubroutinize; \
		echo "Subsetted font via pyftsubset:"; ls -lh "$dst"; \
	elif command -v hb-subset >/dev/null 2>&1; then \
		hb-subset "$src" --output-file="$dst" \
			--unicodes="U+0020-007E,U+00B0,U+00B7,U+2248,U+2500-259F,U+2190-2193,U+25B2,U+25BA,U+25BC,U+25C4,U+25C6" \
			--no-hinting; \
		echo "Subsetted font via hb-subset:"; ls -lh "$dst"; \
	else \
		echo "Note: pyftsubset/hb-subset not found; embedding full JetBrainsMono-Regular.ttf"; \
	fi

# Maximum size-optimized WebAssembly build -> dist/wasm/
build-wasm: subset-web-font
	@if [ -f "{{emsdk_dir}}/emsdk_env.sh" ]; then \
		EMSDK_QUIET=1 source "{{emsdk_dir}}/emsdk_env.sh"; \
	fi; \
	if ! command -v emcmake >/dev/null 2>&1; then \
		echo "Error: emcmake not found. Set EMSDK or install emsdk at {{emsdk_dir}}" >&2; \
		exit 1; \
	fi; \
	emcmake cmake -B build/wasm -DCMAKE_BUILD_TYPE=MinSizeRel; \
	cmake --build build/wasm -j; \
	mkdir -p dist/wasm; \
	cp build/wasm/asciiui.html dist/wasm/index.html; \
	cp build/wasm/asciiui.js dist/wasm/asciiui.js; \
	cp build/wasm/asciiui.wasm dist/wasm/asciiui.wasm; \
	if command -v wasm-opt >/dev/null 2>&1; then \
		wasm-opt -Oz \
			--enable-bulk-memory --enable-nontrapping-float-to-int \
			--enable-sign-ext --enable-mutable-globals \
			--enable-multivalue --enable-reference-types --enable-simd \
			--strip-debug --strip-producers --converge \
			dist/wasm/asciiui.wasm -o dist/wasm/asciiui.wasm; \
	fi; \
	echo "=== WASM Bundle (dist/wasm/) ==="; \
	ls -lh dist/wasm/; \
	echo "=== Gzipped Sizes ==="; \
	for f in dist/wasm/index.html dist/wasm/asciiui.js dist/wasm/asciiui.wasm; do \
		printf "%-28s %6d B gzip\n" "$f" "$(gzip -9 -c "$f" | wc -c)"; \
	done

# Portable x86_64 Linux Release build (no -march=native, stripped)
build-linux-portable:
	cmake -B build/linux-portable -DCMAKE_BUILD_TYPE=Release -DASCIIUI_PORTABLE=ON
	cmake --build build/linux-portable -j
	strip build/linux-portable/asciiui
	ls -lh build/linux-portable/asciiui

# Cross-compiled standalone Windows x86_64 Release build (MinGW-w64, static runtime)
build-windows:
	cmake -B build/windows -DCMAKE_BUILD_TYPE=Release -DASCIIUI_PORTABLE=ON \
		-DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-mingw64.cmake
	cmake --build build/windows -j
	x86_64-w64-mingw32-strip build/windows/asciiui.exe
	ls -lh build/windows/asciiui.exe

# Package self-contained Linux, Windows, and WASM release bundles -> dist/release/
package-release version="v2.0.0": build-linux-portable build-windows build-wasm
	just package-bundles {{version}}

# Assemble release archives from already-built Linux, Windows, and WASM outputs
package-bundles version="v2.0.0":
	#!/usr/bin/env bash
	set -euo pipefail
	ver="{{version}}"
	out="dist/release"
	stage="build/release-stage"
	rm -rf "$stage" "$out"
	mkdir -p "$stage" "$out"

	# 1. Linux x86_64 tarball
	lin_dir="$stage/asciiui-${ver}-linux-x86_64"
	mkdir -p "$lin_dir/assets/fonts"
	cp build/linux-portable/asciiui "$lin_dir/asciiui"
	chmod +x "$lin_dir/asciiui"
	cp assets/fonts/JetBrainsMono-Regular.ttf "$lin_dir/assets/fonts/"
	cat > "$lin_dir/README.txt" <<'EOF'
	ASCIIUI — Linux x86_64 Release
	==============================

	Run:
	  GOMP_SPINCOUNT=20000 ./asciiui
	(or simply ./asciiui)

	Controls:
	  Tab / Esc       Open or close command overlay menu
	  Left-drag       Stir water / interact with active tool (switch tools on bottom HUD)
	  Right-drag      Paint solid walls (Shift + Right-drag erases)
	  Space           Pause / resume simulation
	  R               Reset current fluid scene
	  1-7             Switch fluid presets

	Requirements:
	  OpenGL 3.3 capable GPU + X11 (or XWayland) + libgomp1.
	EOF
	tar -C "$stage" -czf "$out/asciiui-${ver}-linux-x86_64.tar.gz" "asciiui-${ver}-linux-x86_64"

	# 2. Windows x86_64 zip
	win_dir="$stage/asciiui-${ver}-windows-x86_64"
	mkdir -p "$win_dir/assets/fonts"
	cp build/windows/asciiui.exe "$win_dir/asciiui.exe"
	cp assets/fonts/JetBrainsMono-Regular.ttf "$win_dir/assets/fonts/"
	cat > "$win_dir/README.txt" <<'EOF'
	ASCIIUI — Windows x86_64 Release
	================================

	Run:
	  Double-click asciiui.exe (keep the assets/ folder alongside asciiui.exe).

	Controls:
	  Tab / Esc       Open or close command overlay menu
	  Left-drag       Stir water / interact with active tool (switch tools on bottom HUD)
	  Right-drag      Paint solid walls (Shift + Right-drag erases)
	  Space           Pause / resume simulation
	  R               Reset current fluid scene
	  1-7             Switch fluid presets

	Requirements:
	  64-bit Windows with OpenGL 3.3 capable GPU drivers.
	EOF
	(cd "$stage" && zip -rq "../../$out/asciiui-${ver}-windows-x86_64.zip" "asciiui-${ver}-windows-x86_64")

	# 3. WebAssembly (WebGL2) zip
	wasm_dir="$stage/asciiui-${ver}-wasm"
	mkdir -p "$wasm_dir"
	cp dist/wasm/index.html dist/wasm/asciiui.js dist/wasm/asciiui.wasm "$wasm_dir/"
	cat > "$wasm_dir/README.txt" <<'EOF'
	ASCIIUI — WebAssembly (WebGL2) Release
	======================================

	Serve locally (browsers require HTTP for WebAssembly streaming):
	  python3 -m http.server 8080
	  # or: npx serve .

	Then open http://localhost:8080 in any WebGL2-capable browser.
	EOF
	(cd "$stage" && zip -rq "../../$out/asciiui-${ver}-wasm.zip" "asciiui-${ver}-wasm")

	# Checksums
	(cd "$out" && sha256sum \
		"asciiui-${ver}-linux-x86_64.tar.gz" \
		"asciiui-${ver}-windows-x86_64.zip" \
		"asciiui-${ver}-wasm.zip" > SHA256SUMS.txt)

	echo "=== Release Bundles ($out/) ==="
	ls -lh "$out/"
	cat "$out/SHA256SUMS.txt"

# Build and run native speed-optimized binary
run: build-release
	GOMP_SPINCOUNT=20000 ./build/release/asciiui

# Build and run native Debug binary
run-debug: build-debug
	./build/debug/asciiui

# Serve the built WASM web app locally
serve port="8080": build-wasm
	@echo "Serving dist/wasm at http://localhost:{{port}}"
	python3 -m http.server {{port}} --directory dist/wasm

# Run 5-tier 280Hz fluid physics benchmark
bench:
	mkdir -p build/bench
	gcc -std=c17 -O3 -march=native -ffast-math -fopenmp -Isrc -Ilibs/asciiui_sim/include \
		tools/bench_fluid.c src/fluid_world.c src/rigid_letters.c src/config.c \
		libs/asciiui_sim/src/asim_math.c libs/asciiui_sim/src/asim_mg.c libs/asciiui_sim/src/asim_sim.c \
		-lm -o build/bench/bench_fluid
	./build/bench/bench_fluid

# Run standalone asciiui_sim library unit tests & examples
test-sim:
	cmake -S libs/asciiui_sim -B build/sim-tests -DASIM_BUILD_TESTS=ON -DASIM_BUILD_EXAMPLES=ON
	cmake --build build/sim-tests -j
	ctest --test-dir build/sim-tests --output-on-failure

# Remove all build artifacts and dist output
clean:
	rm -rf build build-tiny dist assets/fonts/JetBrainsMono-Web.ttf
