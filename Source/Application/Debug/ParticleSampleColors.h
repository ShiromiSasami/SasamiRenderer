#pragma once

#include "Application/Loader/ModelLoader.h"
#include "Renderer/ParticleCharacter/SurfaceSampleSet.h"

#include <cstdint>
#include <vector>

namespace SasamiEngine::Application::Debug
{
    struct ParticleSampleColorStats
    {
        uint32_t texturedMeshes = 0;   // meshes whose albedo texture loaded
        uint32_t untexturedMeshes = 0; // meshes coloured by baseColor only (no path or load failed)
        double   loadMs = 0.0;
    };

    // Colour of every surface sample (particle character stage 3a): the mesh's albedo texture at the
    // sample's interpolated uv (nearest texel, uv wrapped), times the material's baseColor factor.
    // The texture texel is sRGB, the factor linear (glTF), so the texel is decoded, multiplied and
    // encoded again. Textures load through WIC, once per distinct path. Output is RGBA8 sRGB packed
    // as IM_COL32 order (r | g << 8 | b << 16 | a << 24), one per sample.
    void BuildParticleSampleColors(const SkinnedModelData& model, const Renderer::ParticleCharacter::SurfaceSampleSet& set,
                                   std::vector<uint32_t>& outColors, ParticleSampleColorStats& outStats);
}

namespace SasamiEngine { using namespace Application; }
