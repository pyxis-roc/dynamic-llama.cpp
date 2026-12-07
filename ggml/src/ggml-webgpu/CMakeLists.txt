cmake_minimum_required(VERSION 3.13)

find_package(Python3 REQUIRED)

if(NOT EMSCRIPTEN)
    # GENERATED source files declared in dawn/'s directory scope (its generated
    # webgpu_cpp.h etc.) must be visible in THIS directory's scope too when this
    # backend links webgpu_cpp -- CMP0118 is directory-scoped, so this needs to
    # run here even if Dawn itself was already built by another backend (e.g.
    # ggml-dynamicwebgpu, if it's processed first).
    cmake_policy(SET CMP0118 NEW)
endif()

if(NOT EMSCRIPTEN AND NOT TARGET webgpu_cpp)
    # Build Dawn from source, from the webgpu-dynamic-loader checkout's dawn/
    # submodule, instead of requiring an installed Dawn package. This lets
    # ggml-webgpu share one Dawn build with webgpu-dynamic-loader's kernel_loader
    # library. See LLAMA-INTEGRATION.md in the webgpu-dynamic-loader checkout.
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

if(NOT EMSCRIPTEN AND NOT TARGET kernel_loader)
    # webgpu-dynamic-loader's kernel_loader library, built from its own sources
    # rather than via its own CMakeLists.txt (which also declares unrelated
    # example executables we don't want in this build). See LLAMA-INTEGRATION.md.
    add_subdirectory("${WEBGPU_DYNAMIC_LOADER_DIR}/livlibgen/cpp" "${CMAKE_BINARY_DIR}/_deps/livlibgen-dispatch-build")

    include(FetchContent)
    FetchContent_Declare(
        nlohmann_json
        GIT_REPOSITORY https://github.com/nlohmann/json.git
        GIT_TAG        v3.11.3
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(nlohmann_json)

    add_library(kernel_loader STATIC
        "${WEBGPU_DYNAMIC_LOADER_DIR}/src/KernelLoader.cpp"
        "${WEBGPU_DYNAMIC_LOADER_DIR}/src/BundleDispatch.cpp"
        "${WEBGPU_DYNAMIC_LOADER_DIR}/src/LibraryClient.cpp"
    )
    target_include_directories(kernel_loader PUBLIC "${WEBGPU_DYNAMIC_LOADER_DIR}/src")
    find_library(UUID_LIBRARY uuid REQUIRED)  # request file names
    target_link_libraries(kernel_loader
        PUBLIC
            webgpu_cpp
            dawn_proc
            livlibgen_dispatch
        PRIVATE
            dawn_native
            dawn_wgpu_utils
            dawn_internal_config
            nlohmann_json::nlohmann_json
            ${UUID_LIBRARY}
    )
    target_compile_features(kernel_loader PUBLIC cxx_std_20)
    # ggml-webgpu builds as a shared library under llama.cpp's default
    # BUILD_SHARED_LIBS=ON; a static lib linked into it needs PIC.
    set_target_properties(kernel_loader PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()

# Shader locations
set(SHADER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/wgsl-shaders")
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
        ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/wgsl-shaders/embed_wgsl.py
            --input_dir "${SHADER_DIR}"
            --output_file "${SHADER_HEADER}"
    DEPENDS ${WGSL_SHADER_FILES} ${CMAKE_CURRENT_SOURCE_DIR}/wgsl-shaders/embed_wgsl.py
    VERBATIM
)

add_custom_target(generate_shaders DEPENDS ${SHADER_HEADER})

ggml_add_backend_library(ggml-webgpu
    ggml-webgpu.cpp
    ${SHADER_HEADER}
    ../../include/ggml-webgpu.h
)

add_dependencies(ggml-webgpu generate_shaders)

# Dawn needs C++20 (https://dawn.googlesource.com/dawn/+/refs/heads/main/docs/quickstart-cmake.md#prerequisites)
target_compile_features(ggml-webgpu PRIVATE cxx_std_20)

# Disable C++20 module scanning since emscan-deps fails to find webgpu_cpp.h
set_target_properties(ggml-webgpu PROPERTIES CXX_SCAN_FOR_MODULES OFF)
# Keep this backend's inline symbols to itself so two webgpu backends in one process do not share class code
set_target_properties(ggml-webgpu PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

if(EMSCRIPTEN)
    set(EMDAWNWEBGPU_DIR "" CACHE PATH "Path to emdawnwebgpu_pkg")

    if(NOT EMDAWNWEBGPU_DIR)
        # default built-in port
        target_compile_options(ggml-webgpu PRIVATE "--use-port=emdawnwebgpu")
        target_link_options(ggml-webgpu INTERFACE "--use-port=emdawnwebgpu")
    else()
        # custom port
        target_compile_options(ggml-webgpu PRIVATE "--use-port=${EMDAWNWEBGPU_DIR}/emdawnwebgpu.port.py")
        target_link_options(ggml-webgpu INTERFACE "--use-port=${EMDAWNWEBGPU_DIR}/emdawnwebgpu.port.py")
    endif()

    if (GGML_WEBGPU_JSPI)
        target_compile_options(ggml-webgpu PRIVATE "-fwasm-exceptions")
        target_link_options(ggml-webgpu INTERFACE "-sJSPI" "-fwasm-exceptions")
    else()
        target_compile_options(ggml-webgpu PRIVATE "-fexceptions")
        target_link_options(ggml-webgpu INTERFACE "-sASYNCIFY" "-exceptions")
    endif()
else()
    # dawn_native provides dawn::native::GetProcs(), needed by the
    # dawnProcSetProcs() call added in ggml_backend_webgpu_reg().
    set(DawnWebGPU_TARGET webgpu_cpp dawn_proc dawn_native kernel_loader)
    # See the mul_mat_vec_f32_dispatcher wiring in ggml_backend_webgpu_reg()
    # and ggml_webgpu_mul_mat(); LLAMA-INTEGRATION.md has the full context.
    target_compile_definitions(ggml-webgpu PRIVATE
        KERNEL_LOADER_MUL_MAT_VEC_BUNDLE_DIR="${WEBGPU_DYNAMIC_LOADER_DIR}/examples/bundles/ggml-mul-mat-vec")
endif()

if (GGML_WEBGPU_DEBUG)
    target_compile_definitions(ggml-webgpu PRIVATE GGML_WEBGPU_DEBUG=1)
    if(EMSCRIPTEN)
        target_link_options(ggml-webgpu INTERFACE "-sASSERTIONS=2")
    endif()
endif()

if (GGML_WEBGPU_CPU_PROFILE)
    target_compile_definitions(ggml-webgpu PRIVATE GGML_WEBGPU_CPU_PROFILE=1)
endif()

if (GGML_WEBGPU_GPU_PROFILE)
    target_compile_definitions(ggml-webgpu PRIVATE GGML_WEBGPU_GPU_PROFILE=1)
endif()

target_include_directories(ggml-webgpu PRIVATE ${SHADER_OUTPUT_DIR})
target_link_libraries(ggml-webgpu PRIVATE ${DawnWebGPU_TARGET})
