#pragma once

#include "Renderer/Crowd/VatAnimation.h"

#include <string>

namespace SasamiEngine::Renderer::Crowd
{
    class CrowdSystem;
}

namespace SasamiEngine::Application::Loader
{
    // Assets/-relative path of the animated Fox the crowd samples draw.
    constexpr const char* CROWD_FOX_MODEL_PATH = "Models/Fox/Fox.gltf";

    // Loads a skinned glTF, bakes its clips into a VAT table (BakeVat) and hands both to the crowd
    // system (which waits for the GPU). outError is filled on failure.
    bool LoadCrowdVatAsset(Renderer::Crowd::CrowdSystem& crowd, const std::string& assetPath,
                           Renderer::Crowd::VatMode mode, float sampleRate, std::string& outError);
}

namespace SasamiEngine::Application { using namespace Loader; }
