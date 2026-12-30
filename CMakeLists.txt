cmake_minimum_required(VERSION 3.22)
project(asciiui VERSION 2.0.0 LANGUAGES C)

option(ASCIIUI_PORTABLE "Build portable x86_64 binary without -march=native" OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(EMSCRIPTEN)
    set(CMAKE_C_EXTENSIONS ON)
else()
    set(CMAKE_C_EXTENSIONS OFF)
endif()
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Build raylib 6.2 submodule without examples
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)

if(EMSCRIPTEN)
    set(PLATFORM "Web" CACHE STRING "" FORCE)
    set(OPENGL_VERSION "ES 3.0" CACHE STRING "" FORCE)

    # Aggressive raylib module stripping for minimal WASM bundle size
    set(CUSTOMIZE_BUILD ON CACHE BOOL "" FORCE)
    set(USE_AUDIO OFF CACHE BOOL "" FORCE)
    set(SUPPORT_MODULE_RAUDIO OFF CACHE BOOL "" FORCE)
    set(SUPPORT_MODULE_RMODELS OFF CACHE BOOL "" FORCE)
    set(SUPPORT_CAMERA_SYSTEM OFF CACHE BOOL "" FORCE)
    set(SUPPORT_GESTURES_SYSTEM OFF CACHE BOOL "" FORCE)
    set(SUPPORT_MOUSE_GESTURES OFF CACHE BOOL "" FORCE)
    set(SUPPORT_COMPRESSION_API OFF CACHE BOOL "" FORCE)
    set(SUPPORT_AUTOMATION_EVENTS OFF CACHE BOOL "" FORCE)
    set(SUPPORT_CLIPBOARD_IMAGE OFF CACHE BOOL "" FORCE)
    set(SUPPORT_IMAGE_EXPORT OFF CACHE BOOL "" FORCE)
    set(SUPPORT_FILEFORMAT_FNT OFF CACHE BOOL "" FORCE)
    set(SUPPORT_FILEFORMAT_PNG OFF CACHE BOOL "" FORCE)
    set(SUPPORT_FILEFORMAT_BMP OFF CACHE BOOL "" FORCE)
    set(SUPPORT_FILEFORMAT_TGA OFF CACHE BOOL "" FORCE)
    set(SUPPORT_FILEFORMAT_JPG OFF CACHE BOOL "" FORCE)
    set(SUPPORT_FILEFORMAT_GIF OFF CACHE BOOL "" FORCE)
    set(SUPPORT_FILEFORMAT_QOI OFF CACHE BOOL "" FORCE)
    set(SUPPORT_FILEFORMAT_PSD OFF CACHE BOOL "" FORCE)
    set(SUPPORT_FILEFORMAT_DDS OFF CACHE BOOL "" FORCE)
    set(SUPPORT_FILEFORMAT_HDR OFF CACHE BOOL "" FORCE)
    set(SUPPORT_FILEFORMAT_PIC OFF CACHE BOOL "" FORCE)
    set(SUPPORT_SCREEN_CAPTURE OFF CACHE BOOL "" FORCE)
    set(SUPPORT_GIF_RECORDING OFF CACHE BOOL "" FORCE)
    set(SUPPORT_TRACELOG OFF CACHE BOOL "" FORCE)

    add_compile_options(-Oz -flto)
endif()

add_subdirectory(raylib)

if(NOT EMSCRIPTEN)
    find_package(OpenMP)
endif()

# Embed standalone GLSL shaders into generated C headers at build time
set(GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(ASCIIUI_SHADERS
    ascii_grid
    fluid_ema
    fluid_cell
    fluid_draw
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

set(ASCIIUI_SHADER_HDRS "")
foreach(sh_name IN LISTS ASCIIUI_SHADERS)
    set(sh_src "${CMAKE_SOURCE_DIR}/shaders/${sh_name}.frag")
    set(sh_hdr "${GENERATED_DIR}/${sh_name}_shader.h")
    add_custom_command(
        OUTPUT "${sh_hdr}"
        COMMAND "${CMAKE_COMMAND}"
            "-DINPUT_FILE=${sh_src}"
            "-DOUTPUT_FILE=${sh_hdr}"
            "-DSYMBOL_NAME=k_${sh_name}_frag_src"
            -P "${CMAKE_SOURCE_DIR}/cmake/embed_shader.cmake"
        DEPENDS "${sh_src}" "${CMAKE_SOURCE_DIR}/cmake/embed_shader.cmake"
        COMMENT "Embedding shader: shaders/${sh_name}.frag"
        VERBATIM
    )
    list(APPEND ASCIIUI_SHADER_HDRS "${sh_hdr}")
endforeach()

if(EMSCRIPTEN)
    set(ASCIIUI_PLATFORM_SRC src/platform_web.c)
else()
    set(ASCIIUI_PLATFORM_SRC src/platform_desktop.c)
endif()

add_executable(asciiui
    src/main.c
    src/app.c
    src/config.c
    src/theme.c
    src/ascii_grid.c
    src/ascii_renderer.c
    src/ascii_art.c
    src/fluid_sim.c
    src/fluid_mgpcg.c
    src/fluid_gpu.c
    src/rigid_letters.c
    src/fluid_render.c
    src/fluid_hud.c
    src/menu_ui.c
    src/mobile_ui.c
    ${ASCIIUI_PLATFORM_SRC}
    ${ASCIIUI_SHADER_HDRS}
)

target_include_directories(asciiui PRIVATE "${GENERATED_DIR}")
target_compile_definitions(asciiui PRIVATE ASCIIUI_VERSION="${PROJECT_VERSION}")
target_link_libraries(asciiui PRIVATE raylib)

if(EMSCRIPTEN)
    # Per-file speed optimization + WebAssembly 128-bit SIMD for hot simulation/render loops,
    # while keeping raylib & UI files at -Oz for minimal bundle size.
    set_source_files_properties(
        src/fluid_sim.c
        src/fluid_mgpcg.c
        src/rigid_letters.c
        src/fluid_render.c
        src/ascii_renderer.c
        src/fluid_gpu.c
        PROPERTIES COMPILE_OPTIONS "-O3;-ffast-math;-msimd128;-fno-lto"
    )

    target_compile_definitions(asciiui PRIVATE PLATFORM_WEB)
    target_compile_options(asciiui PRIVATE -Wall -Wextra -Wshadow -Oz -flto -ffast-math)

    set(CMAKE_EXECUTABLE_SUFFIX ".html")

    set(ASCIIUI_WEB_FONT "${CMAKE_SOURCE_DIR}/assets/fonts/JetBrainsMono-Web.ttf")
    if(NOT EXISTS "${ASCIIUI_WEB_FONT}")
        set(ASCIIUI_WEB_FONT "${CMAKE_SOURCE_DIR}/assets/fonts/JetBrainsMono-Regular.ttf")
    endif()

    target_link_options(asciiui PRIVATE
        -Oz
        -flto
        -msimd128
        --closure=1
        -sUSE_WEBGL2=1
        -sMIN_WEBGL_VERSION=2
        -sMAX_WEBGL_VERSION=2
        -sEXPORTED_RUNTIME_METHODS=ccall,UTF8ToString,stringToUTF8
        -sALLOW_MEMORY_GROWTH=1
        -sNO_EXIT_RUNTIME=1
        -sFILESYSTEM=1
        -sENVIRONMENT=web
        -sSUPPORT_LONGJMP=0
        -sMALLOC=emmalloc
        --shell-file "${CMAKE_SOURCE_DIR}/web/shell.html"
        --embed-file "${ASCIIUI_WEB_FONT}@assets/fonts/JetBrainsMono-Web.ttf"
    )
    set_target_properties(asciiui PROPERTIES
        LINK_DEPENDS "${CMAKE_SOURCE_DIR}/web/shell.html;${ASCIIUI_WEB_FONT}"
    )
else()
    if(OpenMP_C_FOUND)
        if(MINGW)
            # Link libgomp + winpthread statically (OpenMP::OpenMP_C pulls libgomp.dll.a)
            target_compile_options(asciiui PRIVATE ${OpenMP_C_FLAGS})
            target_link_options(asciiui PRIVATE -static -static-libgcc ${OpenMP_C_FLAGS})
        else()
            target_link_libraries(asciiui PRIVATE OpenMP::OpenMP_C)
        endif()
    elseif(MINGW)
        target_link_options(asciiui PRIVATE -static -static-libgcc)
    endif()

    if(UNIX AND NOT APPLE)
        target_link_libraries(asciiui PRIVATE m)
    endif()

    if(MSVC)
        target_compile_options(asciiui PRIVATE /W4)
    else()
        target_compile_options(asciiui PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
        if(ASCIIUI_PORTABLE OR CMAKE_CROSSCOMPILING)
            target_compile_options(asciiui PRIVATE $<$<CONFIG:Release>:-O3 -ffast-math>)
        else()
            target_compile_options(asciiui PRIVATE $<$<CONFIG:Release>:-O3 -march=native -ffast-math>)
        endif()
        target_compile_options(asciiui PRIVATE $<$<CONFIG:MinSizeRel>:-Os -flto -ffast-math>)
        target_link_options(asciiui PRIVATE $<$<CONFIG:MinSizeRel>:-Os -flto>)
        if(MINGW)
            target_link_options(asciiui PRIVATE $<$<NOT:$<CONFIG:Debug>>:-mwindows>)
        endif()
    endif()
endif()
