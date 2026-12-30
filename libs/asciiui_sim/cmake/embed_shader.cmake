# Embeds a GLSL shader file into a C header as a static null-terminated char array
# (avoids ISO C99 4095-char -Woverlength-strings limit on GCC/Clang/MSVC).
# Usage:
#   cmake -DINPUT_FILE=<path> -DOUTPUT_FILE=<path> -DSYMBOL_NAME=<name> -P cmake/embed_shader.cmake

if(NOT DEFINED INPUT_FILE OR NOT DEFINED OUTPUT_FILE OR NOT DEFINED SYMBOL_NAME)
    message(FATAL_ERROR "embed_shader.cmake requires INPUT_FILE, OUTPUT_FILE, and SYMBOL_NAME")
endif()

file(READ "${INPUT_FILE}" SHADER_HEX HEX)
# Strip CR (0x0d) bytes on byte boundaries for deterministic LF line endings
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," SHADER_BYTES "${SHADER_HEX}")
string(REPLACE "0x0d," "" SHADER_BYTES "${SHADER_BYTES}")
string(REGEX REPLACE "((0x[0-9a-f][0-9a-f],){16})" "    \\1\n" SHADER_LINES "${SHADER_BYTES}")

get_filename_component(OUT_DIR "${OUTPUT_FILE}" DIRECTORY)
file(MAKE_DIRECTORY "${OUT_DIR}")

set(GENERATED_HEADER
"/* Auto-generated from ${INPUT_FILE} by cmake/embed_shader.cmake. Do not edit. */
#ifndef ASCIIUI_EMBED_${SYMBOL_NAME}_H
#define ASCIIUI_EMBED_${SYMBOL_NAME}_H

static const char ${SYMBOL_NAME}[] = {
${SHADER_LINES}    0x00
};

#endif /* ASCIIUI_EMBED_${SYMBOL_NAME}_H */
")

# Avoid rewriting if identical so incremental builds do not recompile unnecessarily
set(SHOULD_WRITE TRUE)
if(EXISTS "${OUTPUT_FILE}")
    file(READ "${OUTPUT_FILE}" EXISTING_CONTENT)
    if(EXISTING_CONTENT STREQUAL GENERATED_HEADER)
        set(SHOULD_WRITE FALSE)
    endif()
endif()

if(SHOULD_WRITE)
    file(WRITE "${OUTPUT_FILE}" "${GENERATED_HEADER}")
endif()
