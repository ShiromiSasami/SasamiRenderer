# Shaders the build compiles with DXC ahead of time (the CustomBuild items of SasamiRenderer.vcxproj).
# Each entry is "<path under Shaders/>|<entry>:<stage>[,<entry>:<stage>...]"; the output is
# bin/Shaders/<dir>/<name>.<entry>.<stage>_<model>.cso, the name the renderer loads. The app also
# recompiles any HLSL newer than its .cso at runtime, so shaders missing here still work.
set(SASAMI_PREBUILT_SHADERS
    "Raster/Lighting/PBR/CookTorranceGGX_VS.hlsl|VSMain:vs"
    "Raster/Lighting/PBR/CookTorranceGGX_PS.hlsl|PSMain:ps"
    "Raster/Geometry/OpaqueGBuffer/OpaqueGBuffer_PS.hlsl|PSMain:ps"
    "Raster/Geometry/MeshShader/MeshShaderGBuffer_PS.hlsl|PSMain:ps"
    "Raster/Lighting/Deferred/DeferredLighting_PS.hlsl|PSMain:ps,PSMainSubsurface:ps"
    "Debug/GBuffer/GBufferDebug_PS.hlsl|PSMain:ps"
    "Raster/Transparency/TransparentBackfaceDistance_PS.hlsl|PSMain:ps"
    "Raster/Transparency/TransparentOIT_PS.hlsl|PSMain:ps"
    "Raster/Transparency/TransparentOITComposite_PS.hlsl|PSMain:ps"
    "Effects/Sky/Skybox/Skybox_VS.hlsl|VSMain:vs"
    "Effects/Sky/Skybox/Skybox_HDR_PS.hlsl|PSMain:ps"
    "Effects/Sky/Skybox/Skybox_PS.hlsl|PSMain:ps"
    "Raster/Geometry/Tessellation/Tessellation_VS.hlsl|VSMain:vs"
    "Raster/Geometry/Tessellation/Tessellation_HS.hlsl|HSMain:hs"
    "Raster/Geometry/Tessellation/Tessellation_DS.hlsl|DSMain:ds"
    "Raster/Geometry/Tessellation/Tessellation_GS.hlsl|GSMain:gs"
    "Effects/AmbientOcclusion/SSAO/SSAO_VS.hlsl|VSMain:vs"
    "Effects/AmbientOcclusion/SSAO/SSAO_PS.hlsl|PSMain:ps"
    "Effects/AmbientOcclusion/SSAO/SSAO_Blur_PS.hlsl|PSMain:ps"
    "Effects/AmbientOcclusion/SSAO/SSAO_Temporal_PS.hlsl|PSMain:ps"
    "Raster/Lighting/ContactShadow/ContactShadowMask_PS.hlsl|PSMain:ps"
    "Raster/Lighting/ContactShadow/ContactShadowBlur_PS.hlsl|PSBlurH:ps,PSBlurV:ps"
    "Raster/Lighting/Subsurface/SubsurfaceBlur_PS.hlsl|PSBlurH:ps,PSBlurV:ps"
    "RayTracing/SWRT/SWRT_ReflectionComposite_PS.hlsl|PSMain:ps"
    "Compute/Sky/SkyCubemapFromEquirect_CS.hlsl|CSMain:cs"
    "Compute/Sky/SkyCubemapDownsample_CS.hlsl|CSMain:cs"
    "Compute/Sky/AtmosphereTransmittance_CS.hlsl|CSMain:cs"
    "Compute/Sky/AtmosphereMultiScattering_CS.hlsl|CSMain:cs"
    "Compute/Sky/AtmosphereSkyView_CS.hlsl|CSMain:cs"
    "Compute/Sky/AtmosphereSkyCube_CS.hlsl|CSMain:cs"
    "Compute/Sky/AtmosphereCubeDownsample_CS.hlsl|CSMain:cs"
    "Compute/Sky/AtmosphereIrradiance_CS.hlsl|CSMain:cs"
    "Compute/Sky/AtmospherePrefilter_CS.hlsl|CSMain:cs"
    "Compute/Sky/AtmosphereSkyMean_CS.hlsl|CSMain:cs"
    "Compute/Sky/AtmosphereAerialPerspective_CS.hlsl|CSMain:cs"
    "Effects/Reflections/SSR/ScreenSpaceReflection_CS.hlsl|CSMain:cs"
    "Effects/PostProcess/FXAA_PS.hlsl|PSMain:ps"
    "Effects/PostProcess/LightShaft_PS.hlsl|PSMain:ps"
    "Effects/PostProcess/Watercolor_PS.hlsl|PSMain:ps"
    "Effects/PostProcess/DepthSplit_PS.hlsl|PSMain:ps"
    "Effects/PostProcess/MotionVector_PS.hlsl|PSMain:ps"
    "Effects/PostProcess/LensFlare_PS.hlsl|PSMain:ps"
    "Effects/PostProcess/LensFlareRayTraced_VS.hlsl|VSMain:vs"
    "Effects/PostProcess/LensFlareRayTraced_PS.hlsl|PSMain:ps"
    "Effects/PostProcess/ToneMap_PS.hlsl|PSMain:ps"
    "Effects/PostProcess/AutoExposureMeter_PS.hlsl|PSMain:ps"
    "Effects/PostProcess/BloomDownsample_PS.hlsl|PSMain:ps"
    "Effects/PostProcess/BloomUpsample_PS.hlsl|PSMain:ps"
    "Effects/RayMarch/RayMarch_VS.hlsl|VSMain:vs"
    "Effects/RayMarch/RayMarch_PS.hlsl|PSMain:ps"
    "Effects/Sky/ProceduralSky/ProceduralSky_PS.hlsl|PSMain:ps"
)

set(SASAMI_SHADER_MODEL "6_9" CACHE STRING "Shader model of the prebuilt shaders (RENDERER_SHADER_MODEL in MSBuild)")
if(DEFINED ENV{RENDERER_SHADER_MODEL} AND NOT "$ENV{RENDERER_SHADER_MODEL}" STREQUAL "")
    set(SASAMI_SHADER_MODEL "$ENV{RENDERER_SHADER_MODEL}" CACHE STRING "" FORCE)
endif()

# DXC: DXC_EXECUTABLE, then the bundled copy, then one on PATH (the Windows SDK's under vcvars).
set(SASAMI_DXC_DIR "${SASAMI_ROOT}/Source/NativeTools/Compile/DXC/bin/x64")
if(DEFINED ENV{DXC_EXECUTABLE} AND NOT "$ENV{DXC_EXECUTABLE}" STREQUAL "")
    set(SASAMI_DXC "$ENV{DXC_EXECUTABLE}")
elseif(EXISTS "${SASAMI_DXC_DIR}/dxc.exe")
    # Not find_program: a DXC cached or found earlier must not win over the bundled one (SM 6.9 retail).
    set(SASAMI_DXC "${SASAMI_DXC_DIR}/dxc.exe")
else()
    find_program(SASAMI_DXC dxc HINTS "${SASAMI_DXC_DIR}" REQUIRED)
endif()

# Adds target SasamiShaders, which compiles SASAMI_PREBUILT_SHADERS into ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}.
# Like the MSBuild items, every shader depends on every .hlsl / .hlsli so an include change recompiles;
# it also depends on dxc.exe, so replacing DXC in place rebuilds the .cso.
function(sasami_add_prebuilt_shaders)
    file(GLOB_RECURSE shaderDeps CONFIGURE_DEPENDS
        "${SASAMI_ROOT}/Shaders/*.hlsl" "${SASAMI_ROOT}/Shaders/*.hlsli")
    set(allOutputs)
    foreach(item IN LISTS SASAMI_PREBUILT_SHADERS)
        string(REPLACE "|" ";" parts "${item}")
        list(GET parts 0 relPath)
        list(GET parts 1 entries)
        get_filename_component(relDir "${relPath}" DIRECTORY)
        get_filename_component(name "${relPath}" NAME_WE)
        set(outDir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Shaders/${relDir}")
        set(outputs)
        set(commands COMMAND "${CMAKE_COMMAND}" -E make_directory "${outDir}")
        string(REPLACE "," ";" entries "${entries}")
        foreach(entry IN LISTS entries)
            string(REPLACE ":" ";" entryParts "${entry}")
            list(GET entryParts 0 entryPoint)
            list(GET entryParts 1 stage)
            set(profile "${stage}_${SASAMI_SHADER_MODEL}")
            set(output "${outDir}/${name}.${entryPoint}.${profile}.cso")
            list(APPEND outputs "${output}")
            list(APPEND commands COMMAND "${SASAMI_DXC}" -E ${entryPoint} -T ${profile}
                -I "${SASAMI_ROOT}/Shaders" -WX -Fo "${output}" "${SASAMI_ROOT}/Shaders/${relPath}")
        endforeach()
        add_custom_command(OUTPUT ${outputs} ${commands}
            DEPENDS "${SASAMI_ROOT}/Shaders/${relPath}" ${shaderDeps} "${SASAMI_DXC}"
            COMMENT "DXC ${relPath}" VERBATIM)
        list(APPEND allOutputs ${outputs})
    endforeach()
    add_custom_target(SasamiShaders DEPENDS ${allOutputs})
endfunction()
