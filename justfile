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
			--enable-multivalue --enable-reference-types \
			--strip-debug --strip-producers --converge \
			dist/wasm/asciiui.wasm -o dist/wasm/asciiui.wasm; \
	fi; \
	echo "=== WASM Bundle (dist/wasm/) ==="; \
	ls -lh dist/wasm/; \
	echo "=== Gzipped Sizes ==="; \
	for f in dist/wasm/index.html dist/wasm/asciiui.js dist/wasm/asciiui.wasm; do \
		printf "%-28s %6d B gzip\n" "$f" "$(gzip -9 -c "$f" | wc -c)"; \
	done

# Build and run native speed-optimized binary
run: build-release
	GOMP_SPINCOUNT=20000 ./build/release/asciiui

# Build and run native Debug binary
run-debug: build-debug
	./build/debug/asciiui

# Serve the built WASM web app locally
serve-wasm port="8080": build-wasm
	@echo "Serving dist/wasm at http://localhost:{{port}}"
	python3 -m http.server {{port}} --directory dist/wasm

# Run 5-tier 280Hz fluid physics benchmark
bench:
	mkdir -p build/bench
	gcc -std=c17 -O3 -march=native -ffast-math -fopenmp -Isrc \
		tools/bench_fluid.c src/fluid_sim.c src/fluid_mgpcg.c src/config.c -lm -o build/bench/bench_fluid
	./build/bench/bench_fluid

# Remove all build artifacts and dist output
clean:
	rm -rf build build-tiny dist assets/fonts/JetBrainsMono-Web.ttf
