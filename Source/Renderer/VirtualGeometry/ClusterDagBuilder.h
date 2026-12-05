#pragma once
#include "Renderer/VirtualGeometry/ClusterDag.h"

namespace SasamiEngine::Renderer::Meshes { struct Mesh; }

namespace SasamiEngine::Renderer
{
    using Renderer::Meshes::Mesh;

    // Builds the cluster LOD DAG of one static mesh (CPU only, deterministic, thread-safe:
    // may be called concurrently for different meshes).
    class ClusterDagBuilder
    {
    public:
        static ClusterDag Build(const Mesh& mesh, const ClusterDagBuildSettings& settings);
    };
}
namespace SasamiEngine { using namespace Renderer; }
