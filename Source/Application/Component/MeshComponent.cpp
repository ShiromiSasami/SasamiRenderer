#include "Component/MeshComponent.h"

#include "ApplicationResourcePaths.h"
#include "Component/CpuTextureLoader.h"
import Sasami.Common;
#include "Loader/AssetMeta.h"
#include "Loader/ModelLoader.h"

#include <algorithm>
#include <cstring>

namespace SasamiEngine::inline Application
{
    using Math::Mul4x4;

    bool MeshComponent::LoadStaticMeshSources(const std::string& assetPath, ModelFormat format,
                                              float uniformScale, std::vector<StaticMeshSource>& outMeshes)
    {
        const std::string fullPath = ApplicationResourcePaths::ResolveAssetPathString(assetPath);

        StaticModelFormat loaderFormat = StaticModelFormat::Obj;
        switch (format) {
        case ModelFormat::Obj:
            loaderFormat = StaticModelFormat::Obj;
            break;
        case ModelFormat::Gltf:
            loaderFormat = StaticModelFormat::Gltf;
            break;
        case ModelFormat::Fbx:
            loaderFormat = StaticModelFormat::Fbx;
            break;
        default:
            return false;
        }

        std::vector<LoadedStaticMesh> loadedMeshes;
        if (!LoadStaticModel(fullPath, loaderFormat, uniformScale, loadedMeshes)) {
            return false;
        }

        outMeshes.reserve(outMeshes.size() + loadedMeshes.size());
        for (auto& loaded : loadedMeshes) {
            StaticMeshSource src;
            src.mesh = std::make_shared<const Mesh>(std::move(loaded.mesh));
            src.albedoTexture = LoadCpuTextureFromPath(loaded.texturePath);
            src.occlusionTexture = LoadCpuTextureFromPath(loaded.occlusionTexturePath);
            src.normalTexture = LoadCpuTextureFromPath(loaded.normalTexturePath);
            src.emissiveTexture = LoadCpuTextureFromPath(loaded.emissiveTexturePath);
            src.material = loaded.material;
            if (!loaded.metallicRoughnessTexturePath.empty()) {
                src.usesMetallicRoughnessTexture = true;
                if (loaded.metallicRoughnessTexturePath == loaded.occlusionTexturePath && src.occlusionTexture) {
                    // glTF commonly packs occlusion(R), roughness(G), metallic(B) in one texture.
                } else {
                    src.occlusionTexture = LoadCpuTextureFromPath(loaded.metallicRoughnessTexturePath);
                    // The current raster material root layout has one material texture slot.
                    // Prefer roughness/metallic and disable AO if glTF uses separate images.
                    src.material.occlusionStrength = 0.0f;
                }
            }
            for (int i = 0; i < 16; ++i) {
                src.localTransform[i] = loaded.localTransform[i];
            }
            outMeshes.push_back(std::move(src));
        }

        return !loadedMeshes.empty();
    }

    void MeshComponent::AdoptLoadedMeshes(std::vector<StaticMeshSource>&& meshes, const std::string& assetPath,
                                          ModelFormat format, float uniformScale)
    {
        Clear();
        m_staticMeshes = std::move(meshes);
        m_debugAssetPath = assetPath;
        m_loadedFormat = format;
        m_loadedUniformScale = uniformScale;
        m_loadState = MeshLoadState::Ready;
        AssetMeta::EnsureModelMeta(assetPath, FormatName(format), uniformScale);
    }

    const char* MeshComponent::FormatName(ModelFormat format)
    {
        switch (format) {
        case ModelFormat::Obj: return "obj";
        case ModelFormat::Fbx: return "fbx";
        default:               return "gltf";
        }
    }

    MeshComponent::ModelFormat MeshComponent::ParseFormatName(const std::string& name)
    {
        if (name == "obj") return ModelFormat::Obj;
        if (name == "fbx") return ModelFormat::Fbx;
        return ModelFormat::Gltf;
    }

    void MeshComponent::AdoptGeneratedMeshes(std::vector<StaticMeshSource>&& meshes)
    {
        m_staticMeshes = std::move(meshes);
        m_instanceTransforms.clear();
        m_debugAssetPath.clear();
        m_loadedUniformScale = 1.0f;
        m_loadState = m_staticMeshes.empty() ? MeshLoadState::Empty : MeshLoadState::Ready;
    }

    bool MeshComponent::LoadModel(const std::string& assetPath, ModelFormat format, float uniformScale)
    {
        std::vector<StaticMeshSource> loadedMeshes;
        if (!LoadStaticMeshSources(assetPath, format, uniformScale, loadedMeshes)) {
            m_loadState = MeshLoadState::Failed;
            return false;
        }

        AdoptLoadedMeshes(std::move(loadedMeshes), assetPath, format, uniformScale);
        return true;
    }

    void MeshComponent::AddStaticMesh(Mesh mesh,
                                      const std::string& albedoTexturePath,
                                      const std::string& occlusionTexturePath,
                                      const std::string& normalTexturePath)
    {
        AddStaticMesh(std::move(mesh), SurfaceMaterial{}, albedoTexturePath, occlusionTexturePath, normalTexturePath);
    }

    void MeshComponent::AddStaticMesh(Mesh mesh,
                                      const SurfaceMaterial& material,
                                      const std::string& albedoTexturePath,
                                      const std::string& occlusionTexturePath,
                                      const std::string& normalTexturePath)
    {
        StaticMeshSource src;
        src.mesh = std::make_shared<const Mesh>(std::move(mesh));
        src.albedoTexture = LoadCpuTextureFromPath(albedoTexturePath);
        src.occlusionTexture = LoadCpuTextureFromPath(occlusionTexturePath);
        src.normalTexture = LoadCpuTextureFromPath(normalTexturePath);
        src.material = material;
        m_staticMeshes.push_back(std::move(src));
        m_loadState = MeshLoadState::Ready;
    }

    std::vector<RenderProxy> MeshComponent::BuildRenderProxies(const float* parentWorld) const
    {
        std::vector<RenderProxy> proxies;
        const size_t instanceCount = m_instanceTransforms.empty() ? 1 : m_instanceTransforms.size();
        proxies.reserve(m_staticMeshes.size() * instanceCount);

        float world[16];
        if (parentWorld) {
            Mul4x4(m_model, parentWorld, world);
        } else {
            std::memcpy(world, m_model, sizeof(world));
        }

        for (size_t instanceIndex = 0; instanceIndex < instanceCount; ++instanceIndex) {
            // Instance placement folded into the component transform once per instance, not per source.
            float placement[16];
            if (m_instanceTransforms.empty()) {
                std::memcpy(placement, world, sizeof(placement));
            } else {
                Mul4x4(m_instanceTransforms[instanceIndex].data(), world, placement);
            }

            for (const auto& src : m_staticMeshes) {
                RenderProxy proxy;
                proxy.mesh = src.mesh;
                proxy.albedoTexture = src.albedoTexture;
                proxy.occlusionTexture = src.occlusionTexture;
                proxy.normalTexture = src.normalTexture;
                proxy.emissiveTexture = src.emissiveTexture;
                proxy.usesMetallicRoughnessTexture = src.usesMetallicRoughnessTexture;
                proxy.material = src.material;
                proxy.transparent = IsTransparentMaterial(src.material);
                proxy.dynamicVertices = src.dynamicVertices;
                proxy.debugLabel = m_debugAssetPath;
                // Final model matrix for draw = local mesh transform * instance * component transform.
                Mul4x4(src.localTransform, placement, proxy.model);
                proxies.push_back(std::move(proxy));
            }
        }

        return proxies;
    }

    bool MeshComponent::SetMaterial(size_t meshIndex, const SurfaceMaterial& material)
    {
        if (meshIndex >= m_staticMeshes.size()) {
            return false;
        }

        m_staticMeshes[meshIndex].material = material;
        return true;
    }

    bool MeshComponent::SetDynamicVertices(size_t meshIndex, bool dynamic)
    {
        if (meshIndex >= m_staticMeshes.size()) {
            return false;
        }

        m_staticMeshes[meshIndex].dynamicVertices = dynamic;
        return true;
    }

    bool MeshComponent::SetEmissiveTexture(size_t meshIndex, std::shared_ptr<const CpuTextureRgba8> texture)
    {
        if (meshIndex >= m_staticMeshes.size()) {
            return false;
        }

        m_staticMeshes[meshIndex].emissiveTexture = std::move(texture);
        return true;
    }

    bool MeshComponent::SetNormalTexture(size_t meshIndex, std::shared_ptr<const CpuTextureRgba8> texture)
    {
        if (meshIndex >= m_staticMeshes.size()) {
            return false;
        }

        m_staticMeshes[meshIndex].normalTexture = std::move(texture);
        return true;
    }

    const SurfaceMaterial* MeshComponent::GetMaterial(size_t meshIndex) const
    {
        if (meshIndex >= m_staticMeshes.size()) {
            return nullptr;
        }

        return &m_staticMeshes[meshIndex].material;
    }

    void MeshComponent::Clear()
    {
        m_staticMeshes.clear();
        m_instanceTransforms.clear();
        m_debugAssetPath.clear();
        Math::Identity4x4(m_model);
        m_loadState = MeshLoadState::Empty;
    }

    void MeshComponent::SetTranslation(float x, float y, float z)
    {
        // Row-major affine translation slots (row-vector convention).
        m_model[12] = x;
        m_model[13] = y;
        m_model[14] = z;
    }

    bool MeshComponent::ComputeLocalBounds(float outMin[3], float outMax[3]) const
    {
        bool any = false;
        const size_t instanceCount = m_instanceTransforms.empty() ? 1 : m_instanceTransforms.size();
        for (size_t instanceIndex = 0; instanceIndex < instanceCount; ++instanceIndex) {
            for (const auto& src : m_staticMeshes) {
                if (!src.mesh) {
                    continue;
                }
                // Same order as BuildRenderProxies, without the component transform: local * instance.
                float local[16];
                if (m_instanceTransforms.empty()) {
                    std::memcpy(local, src.localTransform, sizeof(local));
                } else {
                    Mul4x4(src.localTransform, m_instanceTransforms[instanceIndex].data(), local);
                }
                for (const auto& vertex : src.mesh->vertices) {
                    const float* p = vertex.position;
                    for (int axis = 0; axis < 3; ++axis) {
                        // Row vectors: p' = p * M.
                        const float value = p[0] * local[axis] + p[1] * local[4 + axis] + p[2] * local[8 + axis] + local[12 + axis];
                        outMin[axis] = any ? (std::min)(outMin[axis], value) : value;
                        outMax[axis] = any ? (std::max)(outMax[axis], value) : value;
                    }
                    any = true;
                }
            }
        }
        return any;
    }

    bool MeshComponent::IntersectRay(const float origin[3], const float direction[3], float maxT, float& outT) const
    {
        constexpr float EPS = 1e-9f;
        bool hit = false;
        float best = maxT;
        std::vector<float> world;
        const size_t instanceCount = m_instanceTransforms.empty() ? 1 : m_instanceTransforms.size();
        for (size_t instanceIndex = 0; instanceIndex < instanceCount; ++instanceIndex) {
            for (const auto& src : m_staticMeshes) {
                if (!src.mesh || src.dynamicVertices || src.mesh->indices.size() < 3) {
                    continue;
                }
                // Same order as BuildRenderProxies: local * instance * component.
                float local[16];
                if (m_instanceTransforms.empty()) {
                    std::memcpy(local, src.localTransform, sizeof(local));
                } else {
                    Mul4x4(src.localTransform, m_instanceTransforms[instanceIndex].data(), local);
                }
                float full[16];
                Mul4x4(local, m_model, full);
                const std::vector<Vertex>& vertices = src.mesh->vertices;
                world.resize(vertices.size() * 3);
                for (size_t v = 0; v < vertices.size(); ++v) {
                    const float* p = vertices[v].position;
                    for (int axis = 0; axis < 3; ++axis) {
                        world[v * 3 + axis] = p[0] * full[axis] + p[1] * full[4 + axis] + p[2] * full[8 + axis] + full[12 + axis];
                    }
                }
                const std::vector<uint32_t>& indices = src.mesh->indices;
                for (size_t i = 0; i + 2 < indices.size(); i += 3) {
                    if (indices[i] >= vertices.size() || indices[i + 1] >= vertices.size() || indices[i + 2] >= vertices.size()) {
                        continue;
                    }
                    const float* a = &world[indices[i] * 3];
                    const float* b = &world[indices[i + 1] * 3];
                    const float* c = &world[indices[i + 2] * 3];
                    const float e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
                    const float e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
                    const float pv[3] = { direction[1] * e2[2] - direction[2] * e2[1],
                                          direction[2] * e2[0] - direction[0] * e2[2],
                                          direction[0] * e2[1] - direction[1] * e2[0] };
                    const float det = e1[0] * pv[0] + e1[1] * pv[1] + e1[2] * pv[2];
                    if (det > -EPS && det < EPS) {
                        continue;
                    }
                    const float invDet = 1.0f / det;
                    const float tv[3] = { origin[0] - a[0], origin[1] - a[1], origin[2] - a[2] };
                    const float u = (tv[0] * pv[0] + tv[1] * pv[1] + tv[2] * pv[2]) * invDet;
                    if (u < 0.0f || u > 1.0f) {
                        continue;
                    }
                    const float qv[3] = { tv[1] * e1[2] - tv[2] * e1[1],
                                          tv[2] * e1[0] - tv[0] * e1[2],
                                          tv[0] * e1[1] - tv[1] * e1[0] };
                    const float w = (direction[0] * qv[0] + direction[1] * qv[1] + direction[2] * qv[2]) * invDet;
                    if (w < 0.0f || u + w > 1.0f) {
                        continue;
                    }
                    const float t = (e2[0] * qv[0] + e2[1] * qv[1] + e2[2] * qv[2]) * invDet;
                    if (t > 0.0f && t < best) {
                        best = t;
                        hit = true;
                    }
                }
            }
        }
        if (hit) {
            outT = best;
        }
        return hit;
    }
}
