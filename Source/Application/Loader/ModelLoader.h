#pragma once
#include <string>
#include <vector>
#include "Renderer/Scene/SurfaceMaterial.h"
#include "Renderer/Structures/Vertex.h"
#include "Renderer/Structures/Mesh.h"
#include "Renderer/Structures/Skeleton.h"
#include "Renderer/Structures/SkeletonAnimation.h"

namespace SasamiEngine::inline Application::Loader
{
	// Minimal OBJ loader: supports v / vt / f (triangulated or polygons -> fan)
	// Ignores materials and normals. Generates a vertex per index (non-indexed).
	bool LoadOBJ(const std::string& path, std::vector<SasamiEngine::Renderer::Vertex>& outVertices);

    enum class StaticModelFormat
    {
        Obj,
        Gltf,
        Fbx,
        GltfStatic = Gltf, // Backward compatibility alias
    };

    struct LoadedStaticMesh
    {
        Mesh mesh;
        std::string texturePath;
        std::string occlusionTexturePath;
        std::string normalTexturePath;
        std::string metallicRoughnessTexturePath;
        std::string emissiveTexturePath; // sRGB; multiplied by SurfaceMaterial::emissive (glTF 2.0 3.9.3)
        SurfaceMaterial material;
        float localTransform[16] = {
            1,0,0,0,
            0,1,0,0,
            0,0,1,0,
            0,0,0,1,
        };
    };

    struct GltfImage {
        std::string uri;
    };

    struct GltfMaterial {
        int baseColorTexture = -1; // index into textures array
        int occlusionTexture = -1; // index into textures array
        int normalTexture = -1; // index into textures array
        int metallicRoughnessTexture = -1; // index into textures array
        int emissiveTexture = -1; // index into textures array
        float baseColorFactor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        float emissiveFactor[3] = { 0.0f, 0.0f, 0.0f };
        float metallicFactor = 1.0f;
        float roughnessFactor = 1.0f;
        float occlusionStrength = 1.0f;
        bool alphaBlend = false;
        bool alphaMask = false;
        float alphaCutoff = 0.5f;
        float transmissionFactor = 0.0f;
        float ior = 1.5f;
        float thicknessFactor = 0.0f;
        float attenuationColor[3] = { 1.0f, 1.0f, 1.0f };
        float attenuationDistance = 1.0f;
        // KHR_materials_clearcoat factors (the clearcoat textures are not read).
        float clearcoatFactor = 0.0f;
        float clearcoatRoughnessFactor = 0.0f;
        // KHR_materials_sheen factors (the sheen textures are not read).
        float sheenColorFactor[3] = { 0.0f, 0.0f, 0.0f };
        float sheenRoughnessFactor = 0.0f;
        // KHR_materials_anisotropy factors (anisotropyTexture is not read).
        float anisotropyStrength = 0.0f;
        float anisotropyRotation = 0.0f;
        // KHR_materials_iridescence factors (the iridescence textures are not read, so the film is
        // iridescenceThicknessMaximum thick everywhere, as the spec says when there is no thickness texture).
        float iridescenceFactor = 0.0f;
        float iridescenceIor = 1.3f;
        float iridescenceThicknessMaximum = 400.0f;
        bool doubleSided = false; // glTF "doubleSided" material property
    };

    struct GltfPrimitiveInstance {
        Mesh mesh;
        int materialIndex = -1;
        float transform[16] = {
            1,0,0,0,
            0,1,0,0,
            0,0,1,0,
            0,0,0,1,
        };
    };

    struct GltfTexture {
        int imageIndex = -1;
    };

    struct GltfScene {
        std::vector<GltfPrimitiveInstance> primitives;
        std::vector<GltfMaterial> materials;
        std::vector<GltfImage> images;
        std::vector<GltfTexture> textures;
    };

    struct SkinnedModelData
    {
        std::vector<SkinnedMesh>       meshes;
        Skeleton                       skeleton;
        std::vector<SkeletonAnimation> animations;

        // Per-mesh texture paths (parallel to meshes)
        std::vector<std::string>       albedoTexturePaths;
        std::vector<std::string>       occlusionTexturePaths;
        std::vector<std::string>       normalTexturePaths;
        std::vector<std::string>       emissiveTexturePaths;
        std::vector<SurfaceMaterial>   materials;
    };

    // Minimal glTF 2.0 loader for static meshes with baseColor/occlusion textures.
    bool LoadGLTFStatic(const std::string& path, GltfScene& outScene);
    bool LoadStaticModel(const std::string& path,
                         StaticModelFormat format,
                         float uniformScale,
                         std::vector<LoadedStaticMesh>& outMeshes);
    // The parse + convert step of LoadStaticModel, without StaticMeshCache, the vertex-cache
    // reorder or the triangle stats. Use LoadStaticModel; this is for load-time measurements.
    bool LoadStaticModelUncached(const std::string& path,
                                 StaticModelFormat format,
                                 float uniformScale,
                                 std::vector<LoadedStaticMesh>& outMeshes);

    // glTF 2.0 loader for skinned meshes with skeleton and animations.
    bool LoadGLTFSkinned(const std::string& path, SkinnedModelData& outData);
}

namespace SasamiEngine::inline Application { using namespace Loader; }
