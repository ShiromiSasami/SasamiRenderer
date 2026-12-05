#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Renderer/RHI/RhiTypes.h"
#include "Renderer/Scene/AnimationController.h"
#include "Renderer/Scene/SurfaceMaterial.h"
#include "Renderer/Structures/Mesh.h"

namespace SasamiEngine::Renderer::Scene
{
    // One mip of a block-compressed chain; offset counts from CpuTextureRgba8::blocks[0].
    struct CpuTextureBlockMip
    {
        size_t offset = 0;
        size_t byteSize = 0;
        uint32_t rowPitch = 0; // bytes per row of 4x4 blocks
        uint32_t width = 0;
        uint32_t height = 0;
    };

    struct CpuTextureRgba8
    {
        uint64_t id = 0;
        // RGBA8 copy (DDS: decoded from a mip of at most 1024 px). Always filled; CPU readers
        // (SWRT mean albedo etc.) use it, and it is the upload fallback.
        std::vector<uint8_t> pixels;
        uint32_t width = 0;
        uint32_t height = 0;
        // Optional full BC mip chain from a DDS, uploaded as is where the backend supports it
        // (DX12 batched path). blockFormat is the UNORM variant; sRGB is chosen by the material.
        RhiFormat blockFormat = RhiFormat::Unknown;
        std::vector<uint8_t> blocks;
        std::vector<CpuTextureBlockMip> blockMips;
    };

    struct RenderProxy
    {
        // Shared, immutable geometry: every proxy built from one StaticMeshSource points at the same
        // Mesh, so rebuilding proxies copies no vertices and SceneSubmitter can dedupe by pointer.
        std::shared_ptr<const Mesh> mesh;
        std::shared_ptr<const CpuTextureRgba8> albedoTexture;
        std::shared_ptr<const CpuTextureRgba8> occlusionTexture;
        std::shared_ptr<const CpuTextureRgba8> normalTexture;
        std::shared_ptr<const CpuTextureRgba8> emissiveTexture; // sRGB, scales material.emissive
        bool usesMetallicRoughnessTexture = false;
        SurfaceMaterial material;
        bool transparent = false;
        // The app rewrites this mesh's vertices in place (Renderer::UpdateStaticMeshDynamicVertices or
        // UpdateStaticMeshVertices). Such a mesh gets its own m_meshes entry (never shared by geometry hash)
        // and no cluster DAG, is drawn by the vertex path even while the mesh-shader cluster path owns the
        // static opaque items, and keeps a CpuToGpu vertex buffer when the others are GpuOnly (MeshBuffer).
        bool dynamicVertices = false;
        std::string debugLabel;
        float model[16] = {
            1,0,0,0,
            0,1,0,0,
            0,0,1,0,
            0,0,0,1,
        };
    };

    // Proxy for a skinned (bone-animated) mesh. AnimationController is owned by the caller.
    struct SkinnedRenderProxy
    {
        // Shared with the owner: a VRoid model is ~54 MB of vertices, copied only when the mesh set changes.
        std::shared_ptr<const SkinnedMesh>      mesh;
        uint64_t                                meshId = 0; // stable identity; lets the submitter skip GPU re-upload
        AnimationController*                    animController = nullptr; // must remain alive
        // Skeleton::kMaxBones*16 floats in the GetBoneMatrices layout (e.g. Anim::CharacterAnimator::SkinMatrices()).
        // Wins over animController when set; must stay alive until the submit returns (proxies live one frame).
        const float*                            boneMatrices = nullptr;
        std::shared_ptr<const CpuTextureRgba8>  albedoTexture;
        std::shared_ptr<const CpuTextureRgba8>  occlusionTexture;
        std::shared_ptr<const CpuTextureRgba8>  normalTexture;
        std::shared_ptr<const CpuTextureRgba8>  emissiveTexture;
        SurfaceMaterial                         material;
        bool                                    transparent = false;
        float                                   model[16] = {
            1,0,0,0,
            0,1,0,0,
            0,0,1,0,
            0,0,0,1,
        };
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }

namespace SasamiEngine::Renderer { using namespace Scene; }
