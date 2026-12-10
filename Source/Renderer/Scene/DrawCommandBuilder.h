#pragma once
#include "Renderer/RHI/RhiDevice.h"
#include "Renderer/Scene/MeshBuffer.h"
#include "Renderer/Scene/SkinnedMeshBuffer.h"
#include "Renderer/Structures/Texture.h"

namespace SasamiEngine::inline Renderer::Scene
{
    // Records draw calls for all mesh items in MeshBuffer
    class DrawCommandBuilder
    {
    public:
        void RecordAll(IRhiCommandEncoder* enc, MeshBuffer& buffer) const;
    };
}

namespace SasamiEngine::inline Renderer { using namespace Scene; }
