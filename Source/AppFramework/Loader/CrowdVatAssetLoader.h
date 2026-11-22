#pragma once

#include "Renderer/Crowd/VatAnimation.h"

#include <string>

namespace SasamiEngine::Render::Crowd
{
    class CrowdSystem;
}

namespace SasamiEngine::App
{
    // Assets/-relative path of the animated Fox the crowd samples draw.
    constexpr const char* CROWD_FOX_MODEL_PATH = "Models/Fox/Fox.gltf";

    // Loads a skinned glTF, bakes its clips into a VAT table (BakeVat) and hands both to the crowd
    // system (which waits for the GPU). outError is filled on failure.
    bool LoadCrowdVatAsset(Render::Crowd::CrowdSystem& crowd, const std::string& assetPath,
                           Render::Crowd::VatMode mode, float sampleRate, std::string& outError);
}
