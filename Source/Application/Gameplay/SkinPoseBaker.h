#pragma once

#include "Loader/GltfSkinRig.h"
#include "Application/RenderTypes/Meshes.h"
#include "Loader/ModelLoader.h"

#include <array>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    // A rotation added at one joint, about an axis given in the model's bind space and around the
    // joint's current (posed) position. Every descendant inherits it; rotations are applied
    // parent first.
    struct JointRotation
    {
        int node = -1;
        float axis[3] = { 1.0f, 0.0f, 0.0f };
        float angleRad = 0.0f;
    };

    // Node indices with parents before children. A parent index out of range or a cycle makes the node a root.
    std::vector<int> BuildParentFirstOrder(const GltfSkinRig& rig);

    // Global (model-space) matrix of every node after the rotations, same layout as GltfRigNode::local.
    void ComputePosedGlobals(const GltfSkinRig& rig, const std::vector<JointRotation>& rotations,
                             std::vector<std::array<float, 16>>& outGlobals);

    // Linear-blend skins one primitive's bind-pose mesh (positions and normals replaced in place).
    // Fails when the primitive is unknown or mesh.vertices is shorter than its vertex count; vertices
    // past that count (e.g. appended bounds corners) are left as they are.
    bool SkinPrimitiveToPose(const GltfSkinRig& rig, size_t primitiveIndex,
                             const std::vector<std::array<float, 16>>& globals, Mesh& mesh, std::string& error);

    // Copies each bind mesh's vertices over the front of skinned[i] and skins it (ParallelFor over primitives).
    // skinned[i] may be longer than bind[i] (bounds corners); those extra vertices are kept.
    bool SkinAllPrimitives(const GltfSkinRig& rig, const std::vector<LoadedStaticMesh>& bind,
                           const std::vector<std::array<float, 16>>& globals, std::vector<Mesh>& skinned,
                           std::string& error);

    // Writes every skinned mesh through UpdateStaticMeshDynamicVertices, finding the submitted mesh by
    // topology (meshIndex[i], SIZE_MAX until found). Returns true when all were written.
    bool PushDynamicMeshes(ApplicationCore& app, const std::vector<Mesh>& skinned, std::vector<size_t>& meshIndex,
                           size_t& found, size_t& duplicates);
}
