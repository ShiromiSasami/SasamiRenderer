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

    // Global (model-space) matrix of every node after the rotations, same layout as GltfRigNode::local.
    void ComputePosedGlobals(const GltfSkinRig& rig, const std::vector<JointRotation>& rotations,
                             std::vector<std::array<float, 16>>& outGlobals);

    // Linear-blend skins one primitive's bind-pose mesh (positions and normals replaced in place).
    // Fails when the primitive is unknown or its vertex count differs from mesh.vertices.size().
    bool SkinPrimitiveToPose(const GltfSkinRig& rig, size_t primitiveIndex,
                             const std::vector<std::array<float, 16>>& globals, Mesh& mesh, std::string& error);
}
