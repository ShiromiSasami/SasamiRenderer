#pragma once

#include <cstdint>

namespace SasamiEngine::inline Renderer::Materials
{
    enum class MaterialWorkflow : uint32_t
    {
        MetallicRoughness = 0,
        SpecularGlossiness = 1,
    };

    // Which lighting model the surface is shaded with. Deliberately a separate axis from
    // MaterialWorkflow: that enum picks how the PBR inputs are authored (metallic-roughness vs
    // specular-glossiness), whereas this picks whether PBR is used at all. Toon replaces the
    // Cook-Torrance evaluation with a banded ramp, so it is not a third "workflow".
    // StylizedPbr keeps the Cook-Torrance specular and indirect light and only stylizes the
    // directional diffuse (warped terminator, coloured shadow side, rim); see
    // Docs/Notes/stylized-pbr.md. With its settings zeroed it shades exactly like Standard.
    // Subsurface is Standard metallic-roughness whose diffuse lighting is blurred in screen space
    // by subsurfaceRadius (DX12 deferred only; elsewhere it shades as Standard). See
    // Docs/Notes/subsurface-scattering.md.
    // ClearCoat is Standard metallic-roughness under a second, dielectric GGX layer (clearCoat /
    // clearCoatRoughness; DX12 deferred and forward only). See Docs/Notes/clear-coat.md.
    // Sheen is Standard metallic-roughness under a cloth-like retro-reflective layer (sheenColor /
    // sheenRoughness; DX12 deferred and forward only). See Docs/Notes/sheen.md.
    // Anisotropic is Standard metallic-roughness with its GGX lobe stretched along the UV tangent rotated by
    // anisotropyRotation (anisotropy / anisotropyRotation; DX12 deferred and forward only). See
    // Docs/Notes/anisotropic-ggx.md.
    // Iridescence is Standard metallic-roughness under a thin dielectric film whose interference tints the
    // Fresnel term (iridescence / iridescenceIor / iridescenceThickness; DX12 deferred and forward only). See
    // Docs/Notes/thin-film-iridescence.md.
    enum class ShadingModel : uint32_t
    {
        Standard = 0,
        Toon = 1,
        StylizedPbr = 2,
        Subsurface = 3,
        ClearCoat = 4,
        Sheen = 5,
        Anisotropic = 6,
        Iridescence = 7,
    };

    // glTF 2.0 alpha coverage (spec 3.9.6 "Alpha Coverage"). Opaque keeps the legacy rule
    // (baseColor alpha < 1 still routes to the transparent pass, which OBJ/FBX rely on).
    // Mask discards texels whose alpha is below alphaCutoff in the GBuffer pass and stays opaque.
    // Blend always routes to the transparent (weighted blended OIT) pass.
    enum class AlphaMode : uint32_t
    {
        Opaque = 0,
        Mask = 1,
        Blend = 2,
    };

    struct SurfaceMaterial
    {
        MaterialWorkflow workflow = MaterialWorkflow::MetallicRoughness;
        // Standard by default, so nothing that does not ask for Toon changes appearance.
        ShadingModel shadingModel = ShadingModel::Standard;
        float baseColor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        float specularColor[3] = { 0.04f, 0.04f, 0.04f };
        float emissive[3] = { 0.0f, 0.0f, 0.0f };
        float roughness = 0.5f;
        float metallic = 0.0f;
        float reflectionStrength = 0.0f;
        float occlusionStrength = 1.0f;
        float transmission = 0.0f;
        float ior = 1.5f;
        float transparentShellStrength = 1.0f;
        float thickness = 0.0f;
        float attenuationColor[3] = { 1.0f, 1.0f, 1.0f };
        float attenuationDistance = 1.0f;
        // Thin geometry (awnings, foliage, curtains) opts in so back faces flip their
        // normal instead of shading black; front faces are unaffected either way.
        bool doubleSided = false;
        AlphaMode alphaMode = AlphaMode::Opaque;
        float alphaCutoff = 0.5f; // used only when alphaMode == Mask (glTF default 0.5)
        // Toon face: the GBuffer pass replaces N.L with the SDF face-shadow threshold map (t19).
        bool toonFaceShadow = false;
        // Toon hair: the lighting pass replaces the flat highlight with a binarized two-lobe
        // Kajiya-Kay band (angel ring). Carried by the shading selector (0.625), so every GBuffer
        // writer (static, skinned, mesh shader) passes it through unchanged.
        bool toonHair = false;
        // Toon flat highlight strength for this material (UTS HighColor_Power style), multiplied
        // with the global toon specular intensity; 0 for skin. Toon materials carry it in
        // specularWorkflow.rgb, which only the specular-glossiness workflow reads.
        float toonSpecular = 1.0f;
        // Subsurface: per-channel scattering radius as a fraction (0..1) of the global maximum
        // radius (render.sss radius=). Carried in specularWorkflow.rgb like toonSpecular.
        float subsurfaceRadius[3] = { 1.0f, 0.37f, 0.25f };
        // ClearCoat: layer strength and its perceptual roughness (KHR_materials_clearcoat clearcoatFactor /
        // clearcoatRoughnessFactor), both 0..1. Carried in specularWorkflow.rg like subsurfaceRadius.
        float clearCoat = 1.0f;
        float clearCoatRoughness = 0.0f;
        // Sheen: linear sheen colour and its perceptual roughness (KHR_materials_sheen sheenColorFactor /
        // sheenRoughnessFactor), 0..1. The colour is packed into specularWorkflow.rg, the roughness into .b.
        float sheenColor[3] = { 1.0f, 1.0f, 1.0f };
        float sheenRoughness = 0.5f;
        // Anisotropic: strength 0..1 and rotation in radians from the +u UV tangent (KHR_materials_anisotropy
        // anisotropyStrength / anisotropyRotation). Carried in specularWorkflow.r and .g (rotation / pi, wrapped).
        float anisotropy = 0.8f;
        float anisotropyRotation = 0.0f;
        // Iridescence: film strength 0..1, film IOR 1..3 and film thickness 0..1000 nm (KHR_materials_iridescence
        // iridescenceFactor / iridescenceIor / iridescenceThicknessMaximum). Carried in specularWorkflow.r,
        // .g (thickness / 1000) and .b ((IOR - 1) / 2).
        float iridescence = 1.0f;
        float iridescenceIor = 1.3f;
        float iridescenceThickness = 400.0f;
    };

}

namespace SasamiEngine { using namespace Renderer::Materials; }
