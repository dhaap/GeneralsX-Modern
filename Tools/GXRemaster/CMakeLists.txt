# GeneralsX @feature dhaap 27/12/2026 gxremaster: standalone texture remaster tool for the installers.
# Builds on its own:
#   cmake -S Tools/GXRemaster -B build/remaster -DCMAKE_BUILD_TYPE=Release && cmake --build build/remaster
# or from the main build with add_subdirectory(Tools/GXRemaster) behind an option.
cmake_minimum_required(VERSION 3.16)
project(gxremaster LANGUAGES CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

add_executable(gxremaster
    src/main.cpp
    src/classify.cpp
    src/filters.cpp
    src/image.cpp
    src/maps.cpp
    src/upscale.cpp
    src/util.cpp
)
target_compile_features(gxremaster PRIVATE cxx_std_17)
set_target_properties(gxremaster PROPERTIES CXX_EXTENSIONS OFF)

if(MSVC)
    target_compile_options(gxremaster PRIVATE /W3 /utf-8 /fp:precise)
    target_compile_definitions(gxremaster PRIVATE _CRT_SECURE_NO_WARNINGS UNICODE _UNICODE)
else()
    # Reproducible results: no fused multiply-add, no fast-math, and SSE2 instead of x87 on 32-bit x86
    # (x87 keeps excess precision), so every float operation is plain IEEE on every platform.
    target_compile_options(gxremaster PRIVATE -Wall -Wextra -ffp-contract=off -fno-fast-math)
    if(CMAKE_SIZEOF_VOID_P EQUAL 4 AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86|i[3-6]86|AMD64|amd64")
        target_compile_options(gxremaster PRIVATE -msse2 -mfpmath=sse -mstackrealign)
    endif()
endif()

find_package(Threads)
if(Threads_FOUND)
    target_link_libraries(gxremaster PRIVATE Threads::Threads)
else()
    target_compile_definitions(gxremaster PRIVATE GXR_NO_THREADS)
endif()

if(WIN32)
    target_link_libraries(gxremaster PRIVATE shell32)
    if(MINGW)
        # One self-contained exe for the installer; large file offsets on i686.
        target_link_options(gxremaster PRIVATE -static)
        target_compile_definitions(gxremaster PRIVATE _FILE_OFFSET_BITS=64)
    endif()
elseif(CMAKE_SIZEOF_VOID_P EQUAL 4)
    target_compile_definitions(gxremaster PRIVATE _FILE_OFFSET_BITS=64)
endif()

install(TARGETS gxremaster RUNTIME DESTINATION .)
