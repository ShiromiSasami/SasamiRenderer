#pragma once

#include "Renderer/Materials/SurfaceMaterial.h"

namespace SasamiEngine::Renderer::Scene
{
    using Renderer::Materials::MaterialWorkflow;
    using Renderer::Materials::ShadingModel;
    using Renderer::Materials::AlphaMode;
    using Renderer::Materials::SurfaceMaterial;

    // Packs "which workflow" and "which shading model" into the single float that reaches the
    // shader as u_materialSpecularWorkflow.w and is stored in GBufferSpecularWorkflow.a.
    //
    // That GBuffer target is R8G8B8A8_UNORM (RenderTargetPool.cpp), so the channel only carries
    // 0..1 -- a plain enum value would clamp. Three buckets fit comfortably in 8 bits:
    //   0.0 = Standard / metallic-roughness
    //   0.5 = Toon (0.625 = Toon hair; 0.375 = Toon face, written by OpaqueGBuffer_PS only)
    //   1.0 = Standard / specular-glossiness
    // Readers must compare against the midpoints (< 0.25, < 0.75) rather than test equality,
    // because the value survives a UNORM round trip. Keep this in sync with
    // DecodeShadingSelector in PBR_BRDF.hlsli.
    inline float EncodeShadingSelector(const SurfaceMaterial& material)
    {
        if (material.shadingModel == ShadingModel::Toon) {
            return material.toonHair ? 0.625f : 0.5f;
        }
        return (material.workflow == MaterialWorkflow::SpecularGlossiness) ? 1.0f : 0.0f;
    }

    // Value of transparencyParams.z: the GBuffer PS clips alpha below it. 0 disables the test,
    // so only MASK materials pay for it.
    inline float GetGBufferAlphaCutoff(const SurfaceMaterial& material)
    {
        return material.alphaMode == AlphaMode::Mask ? material.alphaCutoff : 0.0f;
    }

    // Faces of both orientations must be drawn (no back-face cull): glTF doubleSided, and alpha-mask
    // cut-outs (leaves, fences), which loaders rarely flag doubleSided although they are thin cards.
    inline bool IsTwoSidedMaterial(const SurfaceMaterial& material)
    {
        return material.doubleSided || material.alphaMode == AlphaMode::Mask;
    }

    inline bool IsTransparentMaterial(const SurfaceMaterial& material)
    {
        static constexpr float kOpaqueAlphaThreshold = 0.999f;
        static constexpr float kTransparentTransmissionThreshold = 0.01f;
        if (material.alphaMode == AlphaMode::Blend) {
            return true;
        }
        if (material.alphaMode == AlphaMode::Mask) {
            // In MASK mode alpha is a cutoff test, not a blend weight.
            return material.transmission > kTransparentTransmissionThreshold;
        }
        return material.baseColor[3] < kOpaqueAlphaThreshold ||
               material.transmission > kTransparentTransmissionThreshold;
    }
}

namespace SasamiEngine { using namespace Renderer; }

namespace SasamiEngine::Renderer { using namespace Scene; }
