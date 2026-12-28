# GeneralsX @feature dhaap 27/12/2026 ModernEffekseer stage 1: the Effekseer particle runtime (MIT) with its Direct3D 9
# renderer, drawn through the D3D9 bridge of the GeneralsX DXVK fork (Core/Libraries/Source/WWVegas/WW3D2/d3d9bridge.h).
#
# Only three source folders of the upstream runtime package are compiled, as one static library with our own source
# list:
#   src/Effekseer               runtime (the network client / server is left out)
#   src/EffekseerRendererCommon shared renderer code (PNG through the bundled stb_image, no libpng)
#   src/EffekseerRendererDX9    Direct3D 9 renderer; its shaders are precompiled byte code headers
# Left out: EffekseerRendererDX9.MaterialLoader.cpp. It pulls in EffekseerMaterialCompilerDX9, which needs d3dcompiler
# (not available with DXVK native). gxeffekseer.cpp provides a loader that refuses material files instead, so effects
# must use the standard (file-less) materials.
#
# Compiled out (GX_EFFEKSEER=OFF) where the bridge cannot exist: the WebGPU / Emscripten build.

if(SAGE_USE_WEBGPU OR EMSCRIPTEN)
    set(GX_EFFEKSEER_DEFAULT OFF)
else()
    set(GX_EFFEKSEER_DEFAULT ON)
endif()
option(GX_EFFEKSEER "Build the Effekseer particle runtime (ModernEffekseer, needs the D3D9 bridge)" ${GX_EFFEKSEER_DEFAULT})
add_feature_info(Effekseer GX_EFFEKSEER "Effekseer particle effects through the D3D9 bridge")

# Always there, so targets can link it unconditionally; carries the GX_EFFEKSEER define only when the feature is built.
add_library(gx_effekseer_iface INTERFACE)
target_include_directories(gx_effekseer_iface INTERFACE ${CMAKE_SOURCE_DIR}/Core/Libraries/Source/GXEffekseer)

if(GX_EFFEKSEER AND (SAGE_USE_WEBGPU OR EMSCRIPTEN))
    message(WARNING "GX_EFFEKSEER needs the D3D9 bridge, which the WebGPU build does not have: switched off")
    set(GX_EFFEKSEER OFF)
endif()

if(GX_EFFEKSEER)
    include(FetchContent)
    # Release 1.80.8 (tag 1808): the project's own C++ runtime source package, pinned by the SHA-256 that the release
    # publishes in its SHA256SUMS. 6 MB, against 160 MB for a clone of the repository (editor, tools, samples).
    set(GX_EFFEKSEER_VERSION 1.80.8)
    FetchContent_Declare(
        effekseer
        URL      https://github.com/effekseer/Effekseer/releases/download/1808/EffekseerForCpp${GX_EFFEKSEER_VERSION}.zip
        URL_HASH SHA256=4206c2b3704fee9f84331e18c7f80d061f7989910b1fada82c7857b2b5efc035
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE
    )
    # Populate only: upstream's CMakeLists (examples, other renderers, the material compiler) is never run.
    FetchContent_GetProperties(effekseer)
    if(NOT effekseer_POPULATED)
        if(POLICY CMP0169)
            cmake_policy(PUSH)
            cmake_policy(SET CMP0169 OLD)
        endif()
        FetchContent_Populate(effekseer)
        if(POLICY CMP0169)
            cmake_policy(POP)
        endif()
    endif()
    set(EFK_ROOT ${effekseer_SOURCE_DIR}/src)
    if(NOT EXISTS "${EFK_ROOT}/EffekseerRendererDX9/EffekseerRendererDX9/EffekseerRendererDX9.Renderer.cpp")
        message(FATAL_ERROR "Effekseer source package has an unexpected layout: ${effekseer_SOURCE_DIR}")
    endif()

    # The disk is tight: drop what is not compiled (examples, other renderers, sound, help; about 24 of 27 MB).
    file(REMOVE_RECURSE "${effekseer_SOURCE_DIR}/Examples" "${effekseer_SOURCE_DIR}/Help_Cpp_Ja.html" "${effekseer_SOURCE_DIR}/Help_Cpp_En.html")
    file(GLOB EFK_CPP_DIRS LIST_DIRECTORIES TRUE "${EFK_ROOT}/*")
    foreach(dir ${EFK_CPP_DIRS})
        get_filename_component(name "${dir}" NAME)
        if(IS_DIRECTORY "${dir}" AND NOT name MATCHES "^(Effekseer|EffekseerRendererCommon|EffekseerRendererDX9|3rdParty)$")
            file(REMOVE_RECURSE "${dir}")
        endif()
    endforeach()
    file(GLOB EFK_3RD_DIRS LIST_DIRECTORIES TRUE "${EFK_ROOT}/3rdParty/*")
    foreach(dir ${EFK_3RD_DIRS})
        get_filename_component(name "${dir}" NAME)
        if(IS_DIRECTORY "${dir}" AND NOT name STREQUAL "stb_effekseer")
            file(REMOVE_RECURSE "${dir}")
        endif()
    endforeach()

    file(GLOB EFK_SOURCES CONFIGURE_DEPENDS
        ${EFK_ROOT}/Effekseer/Effekseer/*.cpp
        ${EFK_ROOT}/Effekseer/Effekseer/Material/*.cpp
        ${EFK_ROOT}/Effekseer/Effekseer/IO/*.cpp
        ${EFK_ROOT}/Effekseer/Effekseer/Parameter/*.cpp
        ${EFK_ROOT}/Effekseer/Effekseer/Utils/*.cpp
        ${EFK_ROOT}/Effekseer/Effekseer/SIMD/*.cpp
        ${EFK_ROOT}/Effekseer/Effekseer/Noise/*.cpp
        ${EFK_ROOT}/Effekseer/Effekseer/ForceField/*.cpp
        ${EFK_ROOT}/Effekseer/Effekseer/Model/*.cpp
        ${EFK_ROOT}/Effekseer/Effekseer/VectorField/*.cpp
        ${EFK_ROOT}/EffekseerRendererCommon/EffekseerRendererCommon/*.cpp
        ${EFK_ROOT}/EffekseerRendererDX9/EffekseerRendererDX9/*.cpp
    )
    list(FILTER EFK_SOURCES EXCLUDE REGEX "EffekseerRendererDX9\\.MaterialLoader\\.cpp$")

    add_library(gx_effekseer STATIC
        ${EFK_SOURCES}
        ${CMAKE_SOURCE_DIR}/Core/Libraries/Source/GXEffekseer/gxeffekseer.cpp
        ${CMAKE_SOURCE_DIR}/Core/Libraries/Source/GXEffekseer/gxeffekseer.h
    )
    set_target_properties(gx_effekseer PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        POSITION_INDEPENDENT_CODE ON
        UNITY_BUILD OFF
        DISABLE_PRECOMPILE_HEADERS ON
    )
    # Not the directory-wide include paths: they put the game's own windows.h (CompatLib) in front of the DXVK one that
    # d3d9.h needs, and the library must not see engine headers at all.
    set_target_properties(gx_effekseer PROPERTIES INCLUDE_DIRECTORIES "")
    # SYSTEM: third-party code, no warnings from it in our build
    target_include_directories(gx_effekseer SYSTEM PRIVATE
        ${EFK_ROOT}/Effekseer
        ${EFK_ROOT}/EffekseerRendererCommon
        ${EFK_ROOT}/EffekseerRendererDX9
        ${EFK_ROOT}/EffekseerRendererDX9/EffekseerRendererDX9
        ${EFK_ROOT}
    )
    target_include_directories(gx_effekseer PUBLIC ${CMAKE_SOURCE_DIR}/Core/Libraries/Source/GXEffekseer)
    if(UNIX)
        # Direct3D 9 + the Windows base types from the DXVK headers, as the game's own D3D code
        if(APPLE)
            target_include_directories(gx_effekseer SYSTEM PRIVATE
                ${dxvk_SOURCE_DIR}/include/native
                ${dxvk_SOURCE_DIR}/include/native/windows
                ${dxvk_SOURCE_DIR}/include/native/directx)
        else()
            target_include_directories(gx_effekseer SYSTEM PRIVATE ${dxvk_SOURCE_DIR}/include/dxvk)
        endif()
        if(TARGET dxvk_macos_build)
            add_dependencies(gx_effekseer dxvk_macos_build)	# the headers come with the DXVK source
        endif()
    endif()
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(gx_effekseer PRIVATE -w)
    endif()
    if(NOT WIN32)
        # Sleep() for the renderer's GPU timer (see the header)
        set_source_files_properties(${EFK_ROOT}/EffekseerRendererDX9/EffekseerRendererDX9/EffekseerRendererDX9.GpuTimer.cpp
            PROPERTIES COMPILE_OPTIONS "-include;${CMAKE_SOURCE_DIR}/Core/Libraries/Source/GXEffekseer/gxeffekseer_compat.h")
    endif()
    find_package(Threads REQUIRED)
    target_link_libraries(gx_effekseer PUBLIC Threads::Threads)

    target_link_libraries(gx_effekseer_iface INTERFACE gx_effekseer)
    target_compile_definitions(gx_effekseer_iface INTERFACE GX_EFFEKSEER=1)
    message(STATUS "Effekseer ${GX_EFFEKSEER_VERSION}: Direct3D 9 renderer, ${EFK_ROOT}")
else()
    message(STATUS "Effekseer: off (GX_EFFEKSEER)")
endif()
