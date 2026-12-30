cmake_minimum_required(VERSION 3.22)
project(asciiui_sim VERSION 2.0.0 LANGUAGES C)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(ASIM_IS_TOP_LEVEL ON)
else()
    set(ASIM_IS_TOP_LEVEL OFF)
endif()

option(ASIM_BUILD_GPU "Build optional pure OpenGL 3.3 / WebGL2 GPU fluid solver" ON)
option(ASIM_ENABLE_OPENMP "Enable OpenMP multithreading in CPU fluid solver" ON)
option(ASIM_PORTABLE "Build portable binary without -march=native" OFF)
option(ASIM_BUILD_TESTS "Build asciiui_sim unit tests" ${ASIM_IS_TOP_LEVEL})
option(ASIM_BUILD_EXAMPLES "Build asciiui_sim standalone examples" ${ASIM_IS_TOP_LEVEL})

if(ASIM_IS_TOP_LEVEL AND NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

if(ASIM_ENABLE_OPENMP AND NOT EMSCRIPTEN)
    find_package(OpenMP)
endif()

# ----------------------------------------------------------------------------
# Target 1: asciiui_sim (Zero-dependency C17 CPU Fluid + Math + Multigrid Core)
# ----------------------------------------------------------------------------
add_library(asciiui_sim STATIC
    src/asim_math.c
    src/asim_mg.c
    src/asim_sim.c
)
add_library(asciiui_sim::sim ALIAS asciiui_sim)

target_compile_features(asciiui_sim PUBLIC c_std_11)
target_include_directories(asciiui_sim
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if(EMSCRIPTEN)
    target_compile_options(asciiui_sim PRIVATE -Wall -Wextra -Wshadow -O3 -ffast-math -msimd128 -fno-lto)
else()
    if(OpenMP_C_FOUND)
        if(MINGW)
            target_compile_options(asciiui_sim PRIVATE ${OpenMP_C_FLAGS})
            target_link_options(asciiui_sim INTERFACE ${OpenMP_C_FLAGS})
        else()
            target_link_libraries(asciiui_sim PUBLIC OpenMP::OpenMP_C)
        endif()
    endif()

    if(UNIX AND NOT APPLE)
        target_link_libraries(asciiui_sim PUBLIC m)
    endif()

    if(MSVC)
        target_compile_options(asciiui_sim PRIVATE /W4)
    else()
        target_compile_options(asciiui_sim PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
        if(ASIM_PORTABLE OR CMAKE_CROSSCOMPILING)
            target_compile_options(asciiui_sim PRIVATE $<$<CONFIG:Release>:-O3 -ffast-math>)
        else()
            target_compile_options(asciiui_sim PRIVATE $<$<CONFIG:Release>:-O3 -march=native -ffast-math>)
        endif()
        target_compile_options(asciiui_sim PRIVATE $<$<CONFIG:MinSizeRel>:-Os -flto -ffast-math>)
    endif()
endif()

# ----------------------------------------------------------------------------
# Target 2: asciiui_sim_gpu (Optional Pure OpenGL 3.3 Core / WebGL2 FBO Solver)
# ----------------------------------------------------------------------------
if(ASIM_BUILD_GPU)
    set(ASIM_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
    set(ASIM_GPU_SHADERS
        gpu_fluid_inject
        gpu_fluid_forces
        gpu_fluid_extrap
        gpu_fluid_advect_vel
        gpu_fluid_advect_dens
        gpu_fluid_sharpen
        gpu_fluid_div
        gpu_fluid_mg_smooth
        gpu_fluid_mg_restrict
        gpu_fluid_mg_prolong
        gpu_fluid_project
        gpu_fluid_pack
    )

    set(ASIM_GPU_SHADER_HDRS "")
    foreach(sh_name IN LISTS ASIM_GPU_SHADERS)
        set(sh_src "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${sh_name}.frag")
        set(sh_hdr "${ASIM_GEN_DIR}/${sh_name}_shader.h")
        add_custom_command(
            OUTPUT "${sh_hdr}"
            COMMAND "${CMAKE_COMMAND}"
                "-DINPUT_FILE=${sh_src}"
                "-DOUTPUT_FILE=${sh_hdr}"
                "-DSYMBOL_NAME=k_${sh_name}_frag_src"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_shader.cmake"
            DEPENDS "${sh_src}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_shader.cmake"
            COMMENT "Embedding asciiui_sim shader: ${sh_name}.frag"
            VERBATIM
        )
        list(APPEND ASIM_GPU_SHADER_HDRS "${sh_hdr}")
    endforeach()

    add_library(asciiui_sim_gpu STATIC
        src/asim_gpu.c
        ${ASIM_GPU_SHADER_HDRS}
    )
    add_library(asciiui_sim::gpu ALIAS asciiui_sim_gpu)

    target_compile_features(asciiui_sim_gpu PUBLIC c_std_11)
    target_compile_definitions(asciiui_sim_gpu PRIVATE ASIM_GPU_USE_CMAKE_SHADERS=1)
    target_include_directories(asciiui_sim_gpu
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
            ${ASIM_GEN_DIR}
    )
    target_link_libraries(asciiui_sim_gpu PUBLIC asciiui_sim)

    if(EMSCRIPTEN)
        target_compile_options(asciiui_sim_gpu PRIVATE -Wall -Wextra -Wshadow -O3 -ffast-math -msimd128 -fno-lto)
    else()
        if(UNIX AND NOT APPLE)
            target_link_libraries(asciiui_sim_gpu PUBLIC ${CMAKE_DL_LIBS})
        endif()
        if(MSVC)
            target_compile_options(asciiui_sim_gpu PRIVATE /W4)
        else()
            target_compile_options(asciiui_sim_gpu PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
            if(ASIM_PORTABLE OR CMAKE_CROSSCOMPILING)
                target_compile_options(asciiui_sim_gpu PRIVATE $<$<CONFIG:Release>:-O3 -ffast-math>)
            else()
                target_compile_options(asciiui_sim_gpu PRIVATE $<$<CONFIG:Release>:-O3 -march=native -ffast-math>)
            endif()
            target_compile_options(asciiui_sim_gpu PRIVATE $<$<CONFIG:MinSizeRel>:-Os -flto -ffast-math>)
        endif()
    endif()
endif()

# ----------------------------------------------------------------------------
# Unit Tests & Standalone Examples
# ----------------------------------------------------------------------------
if(ASIM_BUILD_TESTS)
    enable_testing()
    add_executable(asim_test_sim tests/test_sim.c)
    target_link_libraries(asim_test_sim PRIVATE asciiui_sim)
    if(NOT MSVC)
        target_compile_options(asim_test_sim PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
    endif()
    add_test(NAME asim_test_sim COMMAND asim_test_sim)
endif()

if(ASIM_BUILD_EXAMPLES)
    add_executable(asim_example_cpu_quickstart examples/cpu_quickstart.c)
    target_link_libraries(asim_example_cpu_quickstart PRIVATE asciiui_sim)

    add_executable(asim_example_math_poisson examples/math_poisson.c)
    target_link_libraries(asim_example_math_poisson PRIVATE asciiui_sim)
endif()
