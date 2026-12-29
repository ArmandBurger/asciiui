cmake_minimum_required(VERSION 3.22)
project(asciiui VERSION 0.2.0 LANGUAGES C)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Build vendored raylib 6.2 without examples
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory(vendor/raylib)

find_package(OpenMP)

add_executable(asciiui
    src/main.c
    src/theme.c
    src/ascii_grid.c
    src/ascii_art.c
    src/fluid_sim.c
    src/fluid_render.c
    src/menu_ui.c
)

target_link_libraries(asciiui PRIVATE raylib)

if(OpenMP_C_FOUND)
    target_link_libraries(asciiui PRIVATE OpenMP::OpenMP_C)
endif()

if(UNIX AND NOT APPLE)
    target_link_libraries(asciiui PRIVATE m)
endif()

if(MSVC)
    target_compile_options(asciiui PRIVATE /W4)
else()
    target_compile_options(asciiui PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
    target_compile_options(asciiui PRIVATE $<$<CONFIG:Release>:-O3 -march=native -ffast-math>)
endif()
