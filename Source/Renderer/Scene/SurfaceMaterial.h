#pragma once

#include "Renderer/Materials/SurfaceMaterial.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace SasamiEngine::inline Renderer::Scene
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
    //   0.0 = Standard / metallic-roughness   (0.125 = StylizedPbr / metallic-roughness,
    //         0.0078125 = Iridescence, 0.03125 = Subsurface, 0.05 = ClearCoat, 0.078125 = Sheen,
    //         0.21875 = Anisotropic, metallic-roughness only)
    //   0.5 = Toon (0.625 = Toon hair; 0.375 = Toon face, written by OpaqueGBuffer_PS only)
    //   1.0 = Standard / specular-glossiness  (0.875 = StylizedPbr / specular-glossiness)
    // Readers must compare against the midpoints (< 0.25, < 0.75) rather than test equality,
    // because the value survives a UNORM round trip. Keep this in sync with the Is*Shading
    // helpers in PBR_BRDF.hlsli.
    inline float EncodeShadingSelector(const SurfaceMaterial& material)
    {
        if (material.shadingModel == ShadingModel::Toon) {
            return material.toonHair ? 0.625f : 0.5f;
        }
        if (material.shadingModel == ShadingModel::Subsurface) {
            // rgb holds the scattering radius, so the specular-glossiness colour has no room here.
            return 0.03125f;
        }
        if (material.shadingModel == ShadingModel::ClearCoat) {
            // rgb holds the coat strength and roughness, as Subsurface holds its radius.
            return 0.05f;
        }
        if (material.shadingModel == ShadingModel::Sheen) {
            return 0.078125f;
        }
        if (material.shadingModel == ShadingModel::Anisotropic) {
            return 0.21875f;
        }
        if (material.shadingModel == ShadingModel::Iridescence) {
            return 0.0078125f; // 2/255, the smallest bucket above Standard's 0
        }
        const bool specularGlossiness = material.workflow == MaterialWorkflow::SpecularGlossiness;
        if (material.shadingModel == ShadingModel::StylizedPbr) {
            return specularGlossiness ? 0.875f : 0.125f;
        }
        return specularGlossiness ? 1.0f : 0.0f;
    }

    // u_materialSpecularWorkflow.rgb / GBufferSpecularWorkflow.rgb: the specular colour, except on
    // Toon materials, whose selector never takes the specular-glossiness path and which put their
    // per-material highlight strength there instead (DeferredLighting_PS reads it), and on
    // Subsurface materials, which put the per-channel scattering radius there (SubsurfaceBlur_PS), and on
    // ClearCoat materials: r = coat strength, g = coat roughness, b unused; and on Sheen materials:
    // rg = RGB565 of sqrt(sheen colour), high byte in r (DecodeSheenColor in PBR_BRDF.hlsli), b = sheen roughness;
    // and on Anisotropic materials: r = strength, g = rotation / pi wrapped to 0..1 (the lobe repeats every pi), b unused.
    // The GBuffer pass replaces g and b of Anisotropic pixels with the world-space direction (GBufferEncode.hlsli).
    // Iridescence materials: r = film strength, g = thickness / 1000 nm, b = (film IOR - 1) / 2.
    inline float EncodeSpecularWorkflowChannel(const SurfaceMaterial& material, int channel)
    {
        if (material.shadingModel == ShadingModel::Iridescence) {
            const float value = channel == 0 ? material.iridescence
                : (channel == 1 ? material.iridescenceThickness / 1000.0f : (material.iridescenceIor - 1.0f) * 0.5f);
            return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.0f;
        }
        if (material.shadingModel == ShadingModel::Anisotropic) {
            if (channel == 0) {
                return std::clamp(material.anisotropy, 0.0f, 1.0f);
            }
            const float turns = material.anisotropyRotation / 3.14159265f;
            return channel == 1 && std::isfinite(turns) ? turns - std::floor(turns) : 0.0f;
        }
        if (material.shadingModel == ShadingModel::Sheen) {
            if (channel == 2) {
                return material.sheenRoughness;
            }
            auto quantize = [&](int c, float levels) {
                return static_cast<uint32_t>(std::lround(std::sqrt(std::clamp(material.sheenColor[c], 0.0f, 1.0f)) * levels));
            };
            const uint32_t bits = (quantize(0, 31.0f) << 11) | (quantize(1, 63.0f) << 5) | quantize(2, 31.0f);
            return static_cast<float>(channel == 0 ? bits >> 8 : bits & 0xFFu) / 255.0f;
        }
        if (material.shadingModel == ShadingModel::Subsurface) {
            return material.subsurfaceRadius[channel];
        }
        if (material.shadingModel == ShadingModel::ClearCoat) {
            return channel == 0 ? material.clearCoat : (channel == 1 ? material.clearCoatRoughness : 0.0f);
        }
        return material.shadingModel == ShadingModel::Toon ? material.toonSpecular : material.specularColor[channel];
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

namespace SasamiEngine::inline Renderer { using namespace Scene; }
