#pragma once

#include "Renderer/Scene/SceneSubmitter.h"
#include "Renderer/Settings/RendererEnums.h"

namespace SasamiEngine::inline Renderer::Scene
{
    // The seven float4 "extra" slots of the per-draw CameraCB that carry a DrawItem's
    // SurfaceMaterial to the pixel shader (see OpaqueGBuffer_PS.hlsl u_material*).
    struct MaterialConstants
    {
        float extra[7][4] = {};
    };

    // Packs item.material into the same extra0..extra6 layout the OpaqueGBuffer draw loop has
    // always used, so any draw path that shares the CameraCB slot (VS GBuffer, mesh-shader
    // cluster path) reads identical material values.
    MaterialConstants PackMaterialConstants(const SceneSubmitter::DrawItem& item,
                                            RendererEnums::AmbientOcclusionMode effectiveAoMode);
}

namespace SasamiEngine::inline Renderer { using namespace Scene; }
