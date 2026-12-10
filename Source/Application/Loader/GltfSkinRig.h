#pragma once

#include "Application/Gameplay/SpringBone.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application
{
    // The skinning data of a glTF 2.0 file (nodes, skins, per-vertex JOINTS_0 / WEIGHTS_0), read
    // without the Skeleton::kMaxBones (128) limit of LoadGLTFSkinned. Matrices are 16 floats in
    // the bytes order glTF stores them (column-major, column vectors), which is the engine's
    // row-major row-vector layout: p' = p * M, translation in [12..14].
    struct GltfRigNode
    {
        std::string name;
        int parent = -1;
        float local[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    };

    struct GltfRigSkin
    {
        std::vector<int> joints;                          // node index per joint
        std::vector<std::array<float, 16>> inverseBind;   // one per joint (identity if absent)
    };

    // One entry per primitive, in the order LoadGLTFStatic / LoadStaticModelUncached emit them.
    struct GltfPrimitiveInfluences
    {
        int skin = -1;              // index into GltfSkinRig::skins; -1 = not skinned
        size_t vertexCount = 0;
        std::vector<uint16_t> joints;  // 4 per vertex, index into the skin's joints
        std::vector<float> weights;    // 4 per vertex, summing to 1 (all 0 when skin == -1)
    };

    struct GltfSkinRig
    {
        std::vector<GltfRigNode> nodes;
        std::vector<GltfRigSkin> skins;
        std::vector<GltfPrimitiveInfluences> primitives;
        // VRM 0.x extensions.VRM.secondaryAnimation (node indices, glTF space); empty when the file has none.
        Gameplay::SpringBoneSetup springs;

        int FindNode(const std::string& name) const;
    };

    bool ReadGltfSkinRig(const std::string& path, GltfSkinRig& out, std::string& error);
}
