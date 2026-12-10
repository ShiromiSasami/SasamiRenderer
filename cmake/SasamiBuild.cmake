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

set(SASAMI_AGILITY_DIR "${SASAMI_ROOT}/Libraries/packages/Microsoft.Direct3D.D3D12.1.620.2/build/native")
if(NOT EXISTS "${SASAMI_AGILITY_DIR}/include/d3d12.h")
    message(FATAL_ERROR "D3D12 Agility SDK package is missing: ${SASAMI_AGILITY_DIR}. Restore NuGet packages (Libraries/packages.config).")
endif()

if(SASAMI_RHI STREQUAL "VULKAN")
    find_package(Vulkan REQUIRED)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

# ProgramDatabase (/Zi) in every configuration and /DEBUG on Release links, like the vcxproj files.
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "ProgramDatabase")
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
string(APPEND CMAKE_EXE_LINKER_FLAGS_RELEASE " /DEBUG /OPT:REF /OPT:ICF")

add_library(SasamiBuildSettings INTERFACE)
target_compile_definitions(SasamiBuildSettings INTERFACE
    UNICODE _UNICODE _CONSOLE
    PLATFORM_WINDOWS=1 PLATFORM_LINUX=0 PLATFORM_MACOS=0 PLATFORM_ANDROID=0
    RHI_DIRECTX12=$<IF:$<STREQUAL:${SASAMI_RHI},DX12>,1,0>
    RHI_DIRECTX11=$<IF:$<STREQUAL:${SASAMI_RHI},DX11>,1,0>
    RHI_VULKAN=$<IF:$<STREQUAL:${SASAMI_RHI},VULKAN>,1,0>
    RHI_OPENGL=$<IF:$<STREQUAL:${SASAMI_RHI},OPENGL>,1,0>
    $<$<CONFIG:Debug>:_DEBUG>)
target_compile_options(SasamiBuildSettings INTERFACE
    /W3 /sdl /utf-8 /FS
    $<$<COMPILE_LANGUAGE:CXX>:/permissive->
    $<$<NOT:$<CONFIG:Debug>>:/Gy /Oi>)
target_include_directories(SasamiBuildSettings INTERFACE
    "${SASAMI_ROOT}/Source"
    "${SASAMI_ROOT}/Libraries"
    "${SASAMI_ROOT}/Libraries/rapidjson/include"
    "${SASAMI_BOOST_DIR}"
    # Microsoft.Direct3D.D3D12.targets adds these three ahead of the Windows SDK headers.
    "${SASAMI_AGILITY_DIR}/include"
    "${SASAMI_AGILITY_DIR}/include/d3dx12"
    "${SASAMI_AGILITY_DIR}")
if(SASAMI_RHI STREQUAL "VULKAN")
    target_link_libraries(SasamiBuildSettings INTERFACE Vulkan::Vulkan)
elseif(SASAMI_RHI STREQUAL "DX11")
    target_link_libraries(SasamiBuildSettings INTERFACE d3d11)
elseif(SASAMI_RHI STREQUAL "OPENGL")
    target_link_libraries(SasamiBuildSettings INTERFACE opengl32 gdi32)
endif()

# A sample app: Sample/<name>/*.cpp linked against AppFramework, no PCH.
function(sasami_add_app name)
    file(GLOB_RECURSE sources CONFIGURE_DEPENDS "${SASAMI_ROOT}/Sample/${name}/*.cpp")
    add_executable(${name} ${sources})
    target_link_libraries(${name} PRIVATE AppFramework)
    target_include_directories(${name} PRIVATE "${SASAMI_ROOT}/Sample/${name}")
    target_compile_options(${name} PRIVATE "/FI${SASAMI_ROOT}/Source/StdFirst.h")
    # ufbx parses deeply nested FBX node graphs and needs more than the 1 MB default on JobSystem
    # worker threads (CreateThread inherits this reserve).
    target_link_options(${name} PRIVATE /STACK:16777216)
endfunction()

option(SASAMI_PCH "Use Source/SasamiPch.h as the precompiled header of SasamiRenderer and AppFramework" ON)

# Sources that skip the precompiled header get StdFirst.h forced in instead, as in the vcxproj files.
function(sasami_force_std_first)
    set_source_files_properties(${ARGN} PROPERTIES
        SKIP_PRECOMPILE_HEADERS ON
        COMPILE_OPTIONS "/FI${SASAMI_ROOT}/Source/StdFirst.h")
endfunction()
