# Embeds a GLSL shader file into a C header as a static string constant.
# Usage:
#   cmake -DINPUT_FILE=<path> -DOUTPUT_FILE=<path> -DSYMBOL_NAME=<name> -P cmake/embed_shader.cmake

if(NOT DEFINED INPUT_FILE OR NOT DEFINED OUTPUT_FILE OR NOT DEFINED SYMBOL_NAME)
    message(FATAL_ERROR "embed_shader.cmake requires INPUT_FILE, OUTPUT_FILE, and SYMBOL_NAME")
endif()

file(READ "${INPUT_FILE}" SHADER_RAW)

# Normalize CRLF to LF for deterministic cross-platform builds
string(REPLACE "\r\n" "\n" SHADER_RAW "${SHADER_RAW}")

# Split into lines and emit escaped C string literals
string(REPLACE "\\" "\\\\" SHADER_ESC "${SHADER_RAW}")
string(REPLACE "\"" "\\\"" SHADER_ESC "${SHADER_ESC}")
string(REPLACE "\n" "\\n\"\n    \"" SHADER_ESC "${SHADER_ESC}")

get_filename_component(OUT_DIR "${OUTPUT_FILE}" DIRECTORY)
file(MAKE_DIRECTORY "${OUT_DIR}")

set(GENERATED_HEADER
"/* Auto-generated from ${INPUT_FILE} by cmake/embed_shader.cmake. Do not edit. */
#ifndef ASCIIUI_EMBED_${SYMBOL_NAME}_H
#define ASCIIUI_EMBED_${SYMBOL_NAME}_H

static const char ${SYMBOL_NAME}[] =
    \"${SHADER_ESC}\";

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
