# MinGW-w64 specific compiler and linker configurations

if(MINGW)
    message(STATUS "Configuring MinGW-w64 build settings")

    # Detect if this is 32-bit or 64-bit MinGW
    if(CMAKE_SIZEOF_VOID_P EQUAL 4)
        set(IS_MINGW32 TRUE)
        message(STATUS "MinGW-w64 32-bit (i686) detected")
    else()
        # GeneralsX @build dhaap 26/12/2026 Allowed for the 64-bit port.
        set(IS_MINGW32 FALSE)
        message(WARNING "MinGW-w64 64-bit (x86_64): experimental, the 32-bit build is the supported one")
    endif()

    # Windows subsystem
    add_link_options(-mwindows)

    # Static linking of GCC runtime libraries
    # This embeds libgcc, libstdc++ and libwinpthread into the executable to avoid DLL dependencies
    add_link_options(-static -static-libgcc -static-libstdc++)

    # Compatibility flags for legacy code
    add_compile_options(
        -fno-strict-aliasing        # Avoid type-punning issues with DX8/COM
        -msse2                      # GameMath uses SSE intrinsics; some i686 toolchains default to no SSE
        # GeneralsX @bugfix dhaap 26/12/2026 i686 GCC does float math on the x87 by default, with extra precision that
        # rounds differently from every other build (SSE2 on MSVC, x86_64 and NEON): replays and network games desync.
        -mfpmath=sse
    )

    # MSVC compatibility macros for MinGW
    # Note: MinGW already defines _cdecl and _stdcall correctly, so we only add __forceinline
    # The escaped syntax below expands to: -D__forceinline="inline __attribute__((always_inline))"
    # Escaping rules: \( \) = literal parentheses, \ (backslash-space) = space in definition
    add_compile_definitions(
        __forceinline=inline\ __attribute__\(\(always_inline\)\)
        __int64=long\ long
        _int64=long\ long
    )

    # Enable math constants in MinGW's <math.h>
    # MinGW provides M_PI, M_E, etc. in <math.h>, but only when -std=c++XX is NOT used (strict ANSI mode),
    # or when _USE_MATH_DEFINES is defined. Since we compile with -std=c++20, we need this define.
    # The header mingw.h (included via always.h) provides the missing constants (M_1_SQRTPI, M_SQRT_2 alias).
    add_compile_definitions(
        _USE_MATH_DEFINES
    )

    # Ensure proper calling conventions are defined
    # MinGW-w64 should define these, but verify they exist
    include(CheckCXXSymbolExists)
    check_cxx_symbol_exists(STDMETHODCALLTYPE "windows.h" HAVE_STDMETHODCALLTYPE)
    if(NOT HAVE_STDMETHODCALLTYPE)
        add_compile_definitions(
            STDMETHODCALLTYPE=__stdcall
            STDMETHODIMP=HRESULT\ __stdcall
        )
    endif()

    # Required Windows libraries for DX8 + COM
    link_libraries(
        comctl32    # Common controls
        d3d8        # Direct3D 8
        dinput8     # DirectInput 8
        dsound      # DirectSound
        gdi32       # GDI
        imm32       # Input Method Manager (IME)
        ole32       # COM runtime
        oleaut32    # COM automation
        user32      # User interface
        uuid        # COM GUIDs
        vfw32       # Video for Windows (AVIFile functions)
        winmm       # Multimedia (timeGetTime, etc.)
    )

    # GeneralsX @bugfix dhaap 26/12/2026 MinGW-w64 only has an import library for d3dx8d.dll, the debug D3DX that no
    # Windows installation carries: an exe linked to it does not start. This target takes over the name that min-dx8-sdk
    # links, with the D3DX8 replacement of the macOS build (without GLM and GLI) in it.
    if(IS_MINGW32 AND NOT TARGET d3dx8d)
        add_library(d3dx8d STATIC
            ${CMAKE_SOURCE_DIR}/GeneralsMD/Code/CompatLib/Source/d3dx8_compat.cpp
            ${CMAKE_SOURCE_DIR}/GeneralsMD/Code/CompatLib/Source/d3dx8math.cpp
        )
        target_compile_definitions(d3dx8d PRIVATE D3DX8_NO_GLI)
        target_include_directories(d3dx8d PRIVATE $<TARGET_PROPERTY:d3d8lib,INTERFACE_INCLUDE_DIRECTORIES>)
        add_library(d3dx8 INTERFACE IMPORTED GLOBAL)
        set_target_properties(d3dx8 PROPERTIES INTERFACE_LINK_LIBRARIES "d3dx8d")
    endif()

    message(STATUS "MinGW-w64 configuration complete")
endif()
