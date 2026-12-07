cmake_minimum_required(VERSION 3.13)

find_package(Python3 REQUIRED)

if(NOT EMSCRIPTEN)
    # GENERATED source files declared in dawn/'s directory scope (its generated
    # webgpu_cpp.h etc.) must be visible in THIS directory's scope too when this
    # backend links webgpu_cpp -- CMP0118 is directory-scoped, so this needs to
    # run here even if Dawn itself was already built by another backend (e.g.
    # ggml-staticwebgpu, if it's processed first).
    cmake_policy(SET CMP0118 NEW)
endif()

if(NOT EMSCRIPTEN AND NOT TARGET webgpu_cpp)
    # Build Dawn from source, from the webgpu-dynamic-loader checkout's dawn/
    # submodule, instead of requiring an installed Dawn package. This lets
    # the WebGPU backends share one Dawn build.
    # Must run before ggml_add_backend_library() below: Dawn's generated
    # headers are registered as public sources of the webgpu_cpp target, and
    # ggml-webgpu needs that registration in place when it links webgpu_cpp.
    set(WEBGPU_DYNAMIC_LOADER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." CACHE PATH
        "Path to the webgpu-dynamic-loader checkout")
    set(DAWN_FETCH_DEPENDENCIES  OFF CACHE BOOL "" FORCE)
    set(DAWN_BUILD_SAMPLES       OFF CACHE BOOL "" FORCE)
    set(DAWN_BUILD_TESTS         OFF CACHE BOOL "" FORCE)
    set(DAWN_BUILD_BENCHMARKS    OFF CACHE BOOL "" FORCE)
    set(DAWN_BUILD_NODE_BINDINGS OFF CACHE BOOL "" FORCE)
    set(DAWN_ENABLE_INSTALL      OFF CACHE BOOL "" FORCE)
    set(DAWN_USE_GLFW            OFF CACHE BOOL "" FORCE)
    set(DAWN_ENABLE_D3D11        OFF CACHE BOOL "" FORCE)
    set(DAWN_ENABLE_D3D12        OFF CACHE BOOL "" FORCE)
    set(DAWN_ENABLE_METAL        OFF CACHE BOOL "" FORCE)
    set(DAWN_ENABLE_OPENGLES     OFF CACHE BOOL "" FORCE)
    # ggml-webgpu is compute-only; skip the X11 surface support Dawn's native
    # library otherwise pulls in on Linux (avoids needing libx11-xcb-dev).
    set(DAWN_USE_X11             OFF CACHE BOOL "" FORCE)
    # We link the individual webgpu_cpp/dawn_proc/dawn_native targets, not
    # Dawn's monolithic bundle, which conflicts with llama.cpp's default
    # BUILD_SHARED_LIBS=ON.
    set(DAWN_BUILD_MONOLITHIC_LIBRARY OFF CACHE STRING "" FORCE)
    # GENERATED source files declared in dawn/'s directory scope (its
    # generated webgpu_cpp.h etc.) must be visible where ggml-webgpu links
    # against them, across the add_subdirectory boundary.
    cmake_policy(SET CMP0118 NEW)
    add_subdirectory("${WEBGPU_DYNAMIC_LOADER_DIR}/dawn" "${CMAKE_BINARY_DIR}/_deps/dawn-build")
endif()


# Shader locations: the built-in shaders are shared with the default WebGPU backend
set(SHADER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../ggml-webgpu/wgsl-shaders")
set(SHADER_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(SHADER_HEADER "${SHADER_OUTPUT_DIR}/ggml-wgsl-shaders.hpp")
file(MAKE_DIRECTORY ${SHADER_OUTPUT_DIR})

message(STATUS "Shader output dir: ${SHADER_OUTPUT_DIR}")

# Find all WGSL sources
file(GLOB WGSL_SHADER_FILES
    "${SHADER_DIR}/*.wgsl"
    "${SHADER_DIR}/*.tmpl"
)

# Generate the header using a Python script
add_custom_command(
    OUTPUT ${SHADER_HEADER}
    COMMAND ${CMAKE_COMMAND} -E echo "Embedding WGSL shaders to ggml-wgsl-shaders.hpp"
    COMMAND ${CMAKE_COMMAND} -E make_directory ${SHADER_OUTPUT_DIR}
    COMMAND ${CMAKE_COMMAND} -E env PYTHONIOENCODING=utf-8
        ${Python3_EXECUTABLE} ${SHADER_DIR}/embed_wgsl.py
            --input_dir "${SHADER_DIR}"
            --output_file "${SHADER_HEADER}"
    DEPENDS ${WGSL_SHADER_FILES} ${SHADER_DIR}/embed_wgsl.py
    VERBATIM
)

add_custom_target(generate_shaders_staticwebgpu DEPENDS ${SHADER_HEADER})

ggml_add_backend_library(ggml-staticwebgpu
    ggml-staticwebgpu.cpp
    ${SHADER_HEADER}
    ../../include/ggml-staticwebgpu.h
)

add_dependencies(ggml-staticwebgpu generate_shaders_staticwebgpu)

# Dawn needs C++20 (https://dawn.googlesource.com/dawn/+/refs/heads/main/docs/quickstart-cmake.md#prerequisites)
target_compile_features(ggml-staticwebgpu PRIVATE cxx_std_20)

# Disable C++20 module scanning since emscan-deps fails to find webgpu_cpp.h
set_target_properties(ggml-staticwebgpu PROPERTIES CXX_SCAN_FOR_MODULES OFF)
# Keep this backend's inline symbols to itself so two webgpu backends in one process do not share class code
set_target_properties(ggml-staticwebgpu PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

if(EMSCRIPTEN)
    set(EMDAWNWEBGPU_DIR "" CACHE PATH "Path to emdawnwebgpu_pkg")

    if(NOT EMDAWNWEBGPU_DIR)
        # default built-in port
        target_compile_options(ggml-staticwebgpu PRIVATE "--use-port=emdawnwebgpu")
        target_link_options(ggml-staticwebgpu INTERFACE "--use-port=emdawnwebgpu")
    else()
        # custom port
        target_compile_options(ggml-staticwebgpu PRIVATE "--use-port=${EMDAWNWEBGPU_DIR}/emdawnwebgpu.port.py")
        target_link_options(ggml-staticwebgpu INTERFACE "--use-port=${EMDAWNWEBGPU_DIR}/emdawnwebgpu.port.py")
    endif()

    if (GGML_WEBGPU_JSPI)
        target_compile_options(ggml-staticwebgpu PRIVATE "-fwasm-exceptions")
        target_link_options(ggml-staticwebgpu INTERFACE "-sJSPI" "-fwasm-exceptions")
    else()
        target_compile_options(ggml-staticwebgpu PRIVATE "-fexceptions")
        target_link_options(ggml-staticwebgpu INTERFACE "-sASYNCIFY" "-exceptions")
    endif()
else()
    # dawn_native provides dawn::native::GetProcs(), needed by the
    # dawnProcSetProcs() call added in ggml_backend_webgpu_reg().
    set(DawnWebGPU_TARGET webgpu_cpp dawn_proc dawn_native)
endif()

if (GGML_WEBGPU_DEBUG)
    target_compile_definitions(ggml-staticwebgpu PRIVATE GGML_WEBGPU_DEBUG=1)
    if(EMSCRIPTEN)
        target_link_options(ggml-staticwebgpu INTERFACE "-sASSERTIONS=2")
    endif()
endif()

if (GGML_WEBGPU_CPU_PROFILE)
    target_compile_definitions(ggml-staticwebgpu PRIVATE GGML_WEBGPU_CPU_PROFILE=1)
endif()

if (GGML_WEBGPU_GPU_PROFILE)
    target_compile_definitions(ggml-staticwebgpu PRIVATE GGML_WEBGPU_GPU_PROFILE=1)
endif()

target_include_directories(ggml-staticwebgpu PRIVATE ${SHADER_OUTPUT_DIR})
target_link_libraries(ggml-staticwebgpu PRIVATE ${DawnWebGPU_TARGET})
