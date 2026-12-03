#include "Application/Debug/ParticleCharacterSceneMesh.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Application/Object/StaticModel.h"
#include "Common/Tools/ScopedPerfTimer.h"
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Scene/SurfaceMaterialFactory.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <sstream>
#include <vector>

namespace SasamiEngine::Application::Debug
{
    namespace
    {
        constexpr uint32_t VERTICES_PER_PARTICLE = 6;
        constexpr uint32_t INDICES_PER_PARTICLE = 24;
        constexpr uint32_t BOUNDS_VERTICES = 2;
        constexpr float DIRECTIONS[VERTICES_PER_PARTICLE][3] = {
            { 1.0f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f },
            { 0.0f, 1.0f, 0.0f }, { 0.0f, -1.0f, 0.0f },
            { 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, -1.0f },
        };
        // Clockwise seen from outside (this engine's front face). SurfFoamMesh / FlipDiffuseMesh use the
        // opposite order, which the both-faces GBuffer turned into downward normals (black under the sun).
        constexpr uint32_t FACES[8][3] = {
            { 2, 4, 0 }, { 2, 1, 4 }, { 2, 5, 1 }, { 2, 0, 5 },
            { 3, 0, 4 }, { 3, 4, 1 }, { 3, 1, 5 }, { 3, 5, 0 },
        };

        const std::array<float, 256>& SrgbToLinearTable()
        {
            static const std::array<float, 256> table = [] {
                std::array<float, 256> t{};
                for (int i = 0; i < 256; ++i) {
                    const float c = static_cast<float>(i) / 255.0f;
                    t[i] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
                }
                return t;
            }();
            return table;
        }
    }

    std::string ParticleCharacterSceneMesh::Enable(ApplicationCore& app, uint32_t capacity, const float boundsMin[3],
                                                   const float boundsMax[3])
    {
        Disable(app);
        if (capacity == 0) {
            return "ERR particle mesh capacity is 0";
        }
        m_capacity = capacity;
        m_mesh = {};
        m_mesh.vertices.assign(static_cast<size_t>(capacity) * VERTICES_PER_PARTICLE + BOUNDS_VERTICES, Renderer::Vertex{});
        m_mesh.indices.reserve(static_cast<size_t>(capacity) * INDICES_PER_PARTICLE);
        for (uint32_t p = 0; p < capacity; ++p) {
            const uint32_t base = p * VERTICES_PER_PARTICLE;
            for (const auto& f : FACES) {
                m_mesh.indices.insert(m_mesh.indices.end(), { base + f[0], base + f[1], base + f[2] });
            }
        }
        for (int c = 0; c < 3; ++c) {
            m_hidden[c] = boundsMin[c];
        }
        for (size_t i = 0; i < m_mesh.vertices.size(); ++i) {
            Renderer::Vertex& v = m_mesh.vertices[i];
            const float* d = DIRECTIONS[i % VERTICES_PER_PARTICLE];
            for (int c = 0; c < 3; ++c) {
                v.position[c] = m_hidden[c];
                v.normal[c] = d[c];
            }
            v.color[0] = v.color[1] = v.color[2] = v.color[3] = 1.0f;
        }
        Renderer::Vertex* anchor = &m_mesh.vertices[static_cast<size_t>(capacity) * VERTICES_PER_PARTICLE];
        for (int c = 0; c < 3; ++c) {
            anchor[0].position[c] = boundsMin[c];
            anchor[1].position[c] = boundsMax[c];
        }

        m_model = app.CreateStaticModel();
        if (!m_model) {
            return "ERR could not create the particle model";
        }
        m_model->AddStaticMesh(m_mesh, MakeOpaqueSurfaceMaterial(1.0f, 1.0f, 1.0f, 0.7f, 0.0f));
        // Out of the cluster (mesh-shader) path, which never sees vertex updates.
        m_model->SetDynamicVertices(0, true);
        app.InvalidateRenderObjects();
        m_meshIndex = SIZE_MAX;
        m_previousCount = 0;
        m_pendingFrames = 0;

        std::ostringstream out;
        out << "OK particle mesh capacity=" << capacity << " bounds=" << boundsMin[0] << "," << boundsMin[1] << ","
            << boundsMin[2] << ".." << boundsMax[0] << "," << boundsMax[1] << "," << boundsMax[2];
        return out.str();
    }

    void ParticleCharacterSceneMesh::Disable(ApplicationCore& app)
    {
        DetachGpuGeometry(app);
        if (IsEnabled(app)) {
            app.DeleteObject(m_model);
            app.InvalidateRenderObjects();
        }
        m_model = nullptr;
        m_meshIndex = SIZE_MAX;
        m_gpuAttached = false;
        m_capacity = 0;
    }

    bool ParticleCharacterSceneMesh::IsEnabled(const ApplicationCore& app)
    {
        if (!m_model) {
            return false;
        }
        const std::vector<StaticModel*> models = app.GetStaticModels();
        if (std::find(models.begin(), models.end(), m_model) == models.end()) {
            m_model = nullptr;
        }
        return m_model != nullptr;
    }

    bool ParticleCharacterSceneMesh::Update(ApplicationCore& app, const float* positions, const uint32_t* colors,
                                            uint32_t count, float radius)
    {
        if (!IsEnabled(app)) {
            return false;
        }
        const auto start = std::chrono::steady_clock::now();
        count = (std::min)(count, m_capacity);
        const std::array<float, 256>& linear = SrgbToLinearTable();
        for (uint32_t p = 0; p < count; ++p) {
            Renderer::Vertex* v = &m_mesh.vertices[static_cast<size_t>(p) * VERTICES_PER_PARTICLE];
            const float* x = &positions[static_cast<size_t>(p) * 3];
            const uint32_t packed = colors != nullptr ? colors[p] : 0xFFFFFFFFu;
            const float rgb[3] = { linear[packed & 0xFF], linear[(packed >> 8) & 0xFF], linear[(packed >> 16) & 0xFF] };
            for (uint32_t i = 0; i < VERTICES_PER_PARTICLE; ++i) {
                for (int c = 0; c < 3; ++c) {
                    v[i].position[c] = x[c] + DIRECTIONS[i][c] * radius;
                    v[i].color[c] = rgb[c];
                }
            }
        }
        for (uint32_t p = count; p < m_previousCount; ++p) {
            Renderer::Vertex* v = &m_mesh.vertices[static_cast<size_t>(p) * VERTICES_PER_PARTICLE];
            for (uint32_t i = 0; i < VERTICES_PER_PARTICLE; ++i) {
                for (int c = 0; c < 3; ++c) {
                    v[i].position[c] = m_hidden[c];
                }
            }
        }
        const size_t dirty = static_cast<size_t>((std::max)(count, m_previousCount)) * VERTICES_PER_PARTICLE;
        m_previousCount = count;

        RenderEngine& renderer = Internal::RendererAccess::Get(app);
        bool ok = FindMeshIndex(app);
        if (ok) {
            ok = renderer.UpdateStaticMeshDynamicVertices(m_meshIndex, m_mesh.vertices.data(), m_mesh.vertices.size(), 0, dirty);
            // A count of 0 would make the draw paths fall back to Draw(vertexCount): keep one collapsed slot.
            ok = ok && renderer.SetStaticMeshDrawIndexCount(m_meshIndex,
                                                             static_cast<size_t>((std::max)(count, 1u)) * INDICES_PER_PARTICLE);
            if (!ok) {
                m_meshIndex = SIZE_MAX;
                m_gpuAttached = false;
            }
        }
        if (!ok) {
            ++m_pendingFrames;
            // Not uploaded yet: the next successful push must rewrite every slot.
            m_previousCount = m_capacity;
        }
        m_pushMs = Common::Performance::MillisecondsSince(start);
        return ok;
    }

    bool ParticleCharacterSceneMesh::FindMeshIndex(ApplicationCore& app)
    {
        const std::vector<Renderer::Mesh>& meshes = Internal::RendererAccess::Get(app).GetSceneSubmitter().GetMeshes();
        if (meshes.size() != m_submittedCount) {
            m_meshIndex = SIZE_MAX;   // a rebuild may have moved the mesh
            m_gpuAttached = false;
            m_submittedCount = meshes.size();
        }
        if (m_meshIndex == SIZE_MAX) {
            for (size_t i = 0; i < meshes.size(); ++i) {
                if (meshes[i].vertices.size() == m_mesh.vertices.size() && meshes[i].indices == m_mesh.indices) {
                    m_meshIndex = i;
                    break;
                }
            }
        }
        return m_meshIndex != SIZE_MAX;
    }

    bool ParticleCharacterSceneMesh::AttachGpuGeometry(ApplicationCore& app, Renderer::RhiBufferHandle vertexBuffer,
                                                       Renderer::RhiBufferHandle args)
    {
        if (!IsEnabled(app)) {
            return false;
        }
        if (!FindMeshIndex(app)) {
            ++m_pendingFrames;
            return false;
        }
        if (!m_gpuAttached) {
            m_gpuAttached = Internal::RendererAccess::Get(app).SetStaticMeshGpuGeometry(m_meshIndex, vertexBuffer, args);
        }
        if (!m_gpuAttached) {
            ++m_pendingFrames;
        }
        return m_gpuAttached;
    }

    void ParticleCharacterSceneMesh::DetachGpuGeometry(ApplicationCore& app)
    {
        if (m_gpuAttached && IsEnabled(app) && m_meshIndex != SIZE_MAX) {
            Internal::RendererAccess::Get(app).ClearStaticMeshGpuGeometry(m_meshIndex);
        }
        m_gpuAttached = false;
    }
}
