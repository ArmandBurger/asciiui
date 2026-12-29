BUILD_DIR := build

.PHONY: all configure build debug run clean

all: build

configure:
	cmake -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=Release

build:
	cmake -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=Release
	cmake --build $(BUILD_DIR) -j

debug:
	cmake -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=Debug
	cmake --build $(BUILD_DIR) -j

run: build
	OMP_WAIT_POLICY=ACTIVE GOMP_SPINCOUNT=300000 ./$(BUILD_DIR)/asciiui

clean:
	rm -rf $(BUILD_DIR)
