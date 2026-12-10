#pragma once
#include "Renderer/VirtualGeometry/ClusterDag.h"

namespace SasamiEngine::inline Renderer::Meshes { struct Mesh; }

namespace SasamiEngine::inline Renderer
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
