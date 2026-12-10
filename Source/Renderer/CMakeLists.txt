# SasamiRenderer.lib: the engine and renderer, plus the prebuilt shaders and the runtime DLLs the
# apps load from their exe folder.
include("${SASAMI_ROOT}/cmake/SasamiShaders.cmake")

file(GLOB_RECURSE SASAMI_RENDERER_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
file(GLOB SASAMI_RENDERER_THIRD_PARTY CONFIGURE_DEPENDS "${SASAMI_ROOT}/Libraries/meshoptimizer/*.cpp")
list(APPEND SASAMI_RENDERER_THIRD_PARTY "${SASAMI_ROOT}/Libraries/xatlas/xatlas.cpp")
set(SASAMI_SPARSE_WIND_LATTICE "${CMAKE_CURRENT_SOURCE_DIR}/Voxel/SparseWindLattice.cpp")

add_library(SasamiRenderer STATIC
    ${SASAMI_RENDERER_SOURCES}
    "${SASAMI_ROOT}/Source/NativeTools/Compile/Shader/ShaderBlobCache.cpp"
    "${SASAMI_ROOT}/Source/NativeTools/Compile/Shader/ShaderCompiler.cpp"
    ${SASAMI_RENDERER_THIRD_PARTY})
target_link_libraries(SasamiRenderer PUBLIC SasamiCommon)
target_include_directories(SasamiRenderer PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${SASAMI_ROOT}/Source/NativeTools/Compile/DXC/inc"
    "${SASAMI_ROOT}/Libraries/NRD/_NRD_SDK/Include"
    "${SASAMI_ROOT}/Libraries/NRD/_NRD_SDK/Integration"
    "${SASAMI_ROOT}/Libraries/NRD/_Build/_deps/nri-src/Include"
    "${SASAMI_ROOT}/Libraries/NRD/_Build/_deps/nri-src/Include/Extensions")
set(SASAMI_NRD_BIN "${SASAMI_ROOT}/Libraries/NRD/_Bin/$<IF:$<CONFIG:Debug>,Debug,Release>")
target_link_libraries(SasamiRenderer PUBLIC
    dxgi d3d12 dxguid windowscodecs ole32
    "${SASAMI_NRD_BIN}/NRD.lib" "${SASAMI_NRD_BIN}/NRI.lib")

# SasamiPch.h includes StdFirst.h first. Third-party sources keep StdFirst.h without the PCH.
if(SASAMI_PCH)
    target_precompile_headers(SasamiRenderer PRIVATE "${SASAMI_ROOT}/Source/SasamiPch.h")
    sasami_force_std_first(${SASAMI_RENDERER_THIRD_PARTY} "${SASAMI_SPARSE_WIND_LATTICE}")
else()
    target_compile_options(SasamiRenderer PRIVATE "/FI${SASAMI_ROOT}/Source/StdFirst.h")
endif()
# NanoVDB's GridBuilder.h picks std::invoke_result only when __cplusplus reports C++17, and
# /Zc:__cplusplus cannot share the PCH, so this file builds like the Libraries/ sources.
set_property(SOURCE "${SASAMI_SPARSE_WIND_LATTICE}" APPEND PROPERTY COMPILE_OPTIONS /Zc:__cplusplus)

sasami_add_prebuilt_shaders()
add_dependencies(SasamiRenderer SasamiShaders)

# Runtime files copied next to the exe when they exist (FidelityFX comes from fetch-fidelityfx.ps1
# and is not committed). The Agility SDK runtime goes to bin/D3D12/, where the device factory in
# Backends/DirectX12/Dx12GraphicsDeviceInit.cpp looks for it.
set(runtimeFiles
    "${SASAMI_DXC_DIR}/dxcompiler.dll|"
    "${SASAMI_DXC_DIR}/dxil.dll|"
    "${SASAMI_ROOT}/Libraries/NRD/_Bin/${CMAKE_BUILD_TYPE}/NRD.dll|"
    "${SASAMI_ROOT}/Libraries/NRD/_Bin/${CMAKE_BUILD_TYPE}/NRI.dll|"
    "${SASAMI_ROOT}/Libraries/FidelityFX/bin/amd_fidelityfx_loader_dx12.dll|"
    "${SASAMI_ROOT}/Libraries/FidelityFX/bin/amd_fidelityfx_upscaler_dx12.dll|"
    "${SASAMI_AGILITY_DIR}/bin/x64/D3D12Core.dll|D3D12/"
    "${SASAMI_AGILITY_DIR}/bin/x64/D3D12Core.pdb|D3D12/"
    "${SASAMI_AGILITY_DIR}/bin/x64/D3D12SDKLayers.dll|D3D12/"
    "${SASAMI_AGILITY_DIR}/bin/x64/D3D12SDKLayers.pdb|D3D12/")
set(runtimeOutputs)
foreach(item IN LISTS runtimeFiles)
    string(REPLACE "|" ";" parts "${item}")
    list(GET parts 0 src)
    list(GET parts 1 subDir)
    if(NOT EXISTS "${src}")
        continue()
    endif()
    get_filename_component(fileName "${src}" NAME)
    set(dst "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${subDir}${fileName}")
    add_custom_command(OUTPUT "${dst}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${src}" "${dst}"
        DEPENDS "${src}" VERBATIM)
    list(APPEND runtimeOutputs "${dst}")
endforeach()
add_custom_target(SasamiRuntimeFiles DEPENDS ${runtimeOutputs})
add_dependencies(SasamiRenderer SasamiRuntimeFiles)
