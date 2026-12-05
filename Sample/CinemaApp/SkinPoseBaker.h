#pragma once

#include "GltfSkinRig.h"
#include "Application/RenderTypes/Meshes.h"

#include <array>
#include <string>
#include <vector>

namespace SasamiEngine::Application
{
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
}
