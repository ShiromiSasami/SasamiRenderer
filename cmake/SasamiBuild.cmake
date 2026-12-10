# Settings shared by every target: the CMake side of RhiBuild.props, SasamiPaths.props and the
# ItemDefinitionGroups the vcxproj files repeat per configuration. Include it once from the root
# CMakeLists.txt; targets pick the settings up by linking SasamiBuildSettings.

# One graphics backend per build tree, like the _Vulkan / _DX11 / _OpenGL configuration suffixes.
set(SASAMI_RHI "DX12" CACHE STRING "Graphics backend: DX12, DX11, VULKAN or OPENGL")
set_property(CACHE SASAMI_RHI PROPERTY STRINGS DX12 DX11 VULKAN OPENGL)
if(NOT SASAMI_RHI MATCHES "^(DX12|DX11|VULKAN|OPENGL)$")
    message(FATAL_ERROR "SASAMI_RHI must be DX12, DX11, VULKAN or OPENGL (got '${SASAMI_RHI}')")
endif()

# Boost is header-only here. BOOST_ROOT wins; otherwise the historical C:\local path.
if(DEFINED ENV{BOOST_ROOT} AND NOT "$ENV{BOOST_ROOT}" STREQUAL "")
    set(_sasami_boost_default "$ENV{BOOST_ROOT}")
else()
    set(_sasami_boost_default "C:/local/boost_1_89_0")
endif()
set(SASAMI_BOOST_DIR "${_sasami_boost_default}" CACHE PATH "Boost include directory")

if(WIN32)
    set(SASAMI_AGILITY_DIR "${SASAMI_ROOT}/Libraries/packages/Microsoft.Direct3D.D3D12.1.620.2/build/native")
    if(NOT EXISTS "${SASAMI_AGILITY_DIR}/include/d3d12.h")
        message(FATAL_ERROR "D3D12 Agility SDK package is missing: ${SASAMI_AGILITY_DIR}. Restore NuGet packages (Libraries/packages.config).")
    endif()
elseif(NOT SASAMI_RHI STREQUAL "VULKAN")
    message(FATAL_ERROR "Only SASAMI_RHI=VULKAN is available outside Windows (got '${SASAMI_RHI}')")
endif()

# The NDK sysroot carries the Vulkan headers and libvulkan.so; Windows uses the Vulkan SDK.
if(SASAMI_RHI STREQUAL "VULKAN" AND NOT ANDROID)
    find_package(Vulkan REQUIRED)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

# ProgramDatabase (/Zi) in every configuration and /DEBUG on Release links, like the vcxproj files.
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "ProgramDatabase")
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
if(MSVC)
    string(APPEND CMAKE_EXE_LINKER_FLAGS_RELEASE " /DEBUG /OPT:REF /OPT:ICF")
endif()

add_library(SasamiBuildSettings INTERFACE)
target_compile_definitions(SasamiBuildSettings INTERFACE
    UNICODE _UNICODE _CONSOLE
    PLATFORM_WINDOWS=$<BOOL:${WIN32}> PLATFORM_LINUX=0 PLATFORM_MACOS=0 PLATFORM_ANDROID=$<BOOL:${ANDROID}>
    RHI_DIRECTX12=$<IF:$<STREQUAL:${SASAMI_RHI},DX12>,1,0>
    RHI_DIRECTX11=$<IF:$<STREQUAL:${SASAMI_RHI},DX11>,1,0>
    RHI_VULKAN=$<IF:$<STREQUAL:${SASAMI_RHI},VULKAN>,1,0>
    RHI_OPENGL=$<IF:$<STREQUAL:${SASAMI_RHI},OPENGL>,1,0>
    $<$<CONFIG:Debug>:_DEBUG>)
if(MSVC)
    target_compile_options(SasamiBuildSettings INTERFACE
        /W3 /sdl /utf-8 /FS
        $<$<COMPILE_LANGUAGE:CXX>:/permissive->
        $<$<NOT:$<CONFIG:Debug>>:/Gy /Oi>)
endif()
target_include_directories(SasamiBuildSettings INTERFACE
    "${SASAMI_ROOT}/Source"
    "${SASAMI_ROOT}/Libraries"
    "${SASAMI_ROOT}/Libraries/rapidjson/include"
    "${SASAMI_BOOST_DIR}")
if(WIN32)
    # Microsoft.Direct3D.D3D12.targets adds these three ahead of the Windows SDK headers.
    target_include_directories(SasamiBuildSettings INTERFACE
        "${SASAMI_AGILITY_DIR}/include"
        "${SASAMI_AGILITY_DIR}/include/d3dx12"
        "${SASAMI_AGILITY_DIR}")
endif()
if(ANDROID)
    # vulkan joins when the Renderer is built for Android (todo104 step 4).
    target_link_libraries(SasamiBuildSettings INTERFACE log)
elseif(SASAMI_RHI STREQUAL "VULKAN")
    target_link_libraries(SasamiBuildSettings INTERFACE Vulkan::Vulkan)
elseif(SASAMI_RHI STREQUAL "DX11")
    target_link_libraries(SasamiBuildSettings INTERFACE d3d11)
elseif(SASAMI_RHI STREQUAL "OPENGL")
    target_link_libraries(SasamiBuildSettings INTERFACE opengl32 gdi32)
endif()

# Force-include of Source/StdFirst.h for sources that skip the PCH (/FI on MSVC, -include on clang).
if(MSVC)
    set(SASAMI_FORCE_STD_FIRST "/FI${SASAMI_ROOT}/Source/StdFirst.h")
else()
    set(SASAMI_FORCE_STD_FIRST "SHELL:-include \"${SASAMI_ROOT}/Source/StdFirst.h\"")
endif()

# A sample app: Sample/<name>/*.cpp linked against AppFramework, no PCH.
function(sasami_add_app name)
    file(GLOB_RECURSE sources CONFIGURE_DEPENDS "${SASAMI_ROOT}/Sample/${name}/*.cpp")
    add_executable(${name} ${sources})
    target_link_libraries(${name} PRIVATE AppFramework)
    target_include_directories(${name} PRIVATE "${SASAMI_ROOT}/Sample/${name}")
    target_compile_options(${name} PRIVATE "${SASAMI_FORCE_STD_FIRST}")
    # ufbx parses deeply nested FBX node graphs and needs more than the 1 MB default on JobSystem
    # worker threads (CreateThread inherits this reserve).
    if(MSVC)
        target_link_options(${name} PRIVATE /STACK:16777216)
    endif()
endfunction()

option(SASAMI_PCH "Use Source/SasamiPch.h as the precompiled header of SasamiRenderer and AppFramework" ON)

# Sources that skip the precompiled header get StdFirst.h forced in instead, as in the vcxproj files.
function(sasami_force_std_first)
    set_source_files_properties(${ARGN} PROPERTIES
        SKIP_PRECOMPILE_HEADERS ON
        COMPILE_OPTIONS "${SASAMI_FORCE_STD_FIRST}")
endfunction()
