#include "Application/Debug/IsoSurfaceSceneMeshes.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Application/Object/StaticModel.h"
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Scene/SurfaceMaterialFactory.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <sstream>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        // Different capacities, so the two meshes can be told apart among the submitted ones by vertex count.
        // Bistro roof fires reached 140-160k triangles with the ImGui surface, mostly flames.
        constexpr uint32_t FLAME_MAX_TRIANGLES = 131072;
        constexpr uint32_t SMOKE_MAX_TRIANGLES = 65536;

        // CpuTexturePathCache hands out ids 1, 2, 3... for decoded files and has no allocator for generated
        // textures, so this one sits far above any count it can reach. SceneSubmitter dedups GPU textures by id.
        constexpr uint64_t FLAME_EMISSIVE_TEXTURE_ID = 0x7F1A3E0000000001ull;
        constexpr uint32_t FLAME_EMISSIVE_TEXTURE_WIDTH = 64;

        // Flame material constants. Without a texture the emissive is the constant; with it the factor is the peak
        // radiance and the texture (max channel 1) shapes it over the age.
        constexpr float FLAME_EMISSIVE_CONSTANT[3] = { 1.6f, 0.7f, 0.2f };
        constexpr float FLAME_EMISSIVE_PEAK[3] = { 2.5f, 1.4f, 0.6f };

        // Alpha of a flame vertex by age (0 = hot core, 1 = cool tip).
        float FlameAlpha(float age)
        {
            const float a = std::clamp(age, 0.0f, 1.0f);
            return std::clamp(0.85f * std::pow(1.0f - a, 0.7f) + 0.1f, 0.0f, 1.0f);
        }

        uint8_t LinearToSrgbByte(float linear)
        {
            const float c = std::clamp(linear, 0.0f, 1.0f);
            const float s = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
            return static_cast<uint8_t>(std::lround(s * 255.0f));
        }

        // Linear colour x heat per age, scaled so the brightest channel over the whole gradient is 1.
        std::shared_ptr<CpuTextureRgba8> BuildFlameEmissiveGradient()
        {
            constexpr float HOT[3] = { 1.0f, 0.75f, 0.35f };
            constexpr float COOL[3] = { 0.9f, 0.25f, 0.05f };
            std::vector<float> linear(size_t(FLAME_EMISSIVE_TEXTURE_WIDTH) * 3);
            float peak = 0.0f;
            for (uint32_t x = 0; x < FLAME_EMISSIVE_TEXTURE_WIDTH; ++x) {
                const float age = (float(x) + 0.5f) / float(FLAME_EMISSIVE_TEXTURE_WIDTH);
                const float heat = std::pow(1.0f + (0.15f - 1.0f) * age, 1.5f);
                for (int c = 0; c < 3; ++c) {
                    const float value = (HOT[c] + (COOL[c] - HOT[c]) * age) * heat;
                    linear[size_t(x) * 3 + c] = value;
                    peak = (std::max)(peak, value);
                }
            }
            auto texture = std::make_shared<CpuTextureRgba8>();
            texture->id = FLAME_EMISSIVE_TEXTURE_ID;
            texture->width = FLAME_EMISSIVE_TEXTURE_WIDTH;
            texture->height = 1;
            texture->pixels.resize(size_t(FLAME_EMISSIVE_TEXTURE_WIDTH) * 4);
            const float scale = peak > 0.0f ? 1.0f / peak : 1.0f;
            for (uint32_t x = 0; x < FLAME_EMISSIVE_TEXTURE_WIDTH; ++x) {
                for (int c = 0; c < 3; ++c) {
                    texture->pixels[size_t(x) * 4 + c] = LinearToSrgbByte(linear[size_t(x) * 3 + c] * scale);
                }
                texture->pixels[size_t(x) * 4 + 3] = 255;
            }
            return texture;
        }
    }

    SurfaceMaterial IsoSurfaceSceneMeshes::MakeFlameMaterial()
    {
        // Albedo is the vertex colour (baseColor 1). FluidApp has no IBL, so the flame gets emissive or
        // faces turned away from the sun go black; the orange glow is by eye.
        SurfaceMaterial flame = MakeOpaqueSurfaceMaterial(1.0f, 1.0f, 1.0f, 0.9f, 0.0f);
        const float* emissive = FLAME_EMISSIVE_CONSTANT;
        if (m_flameVertexEmissive) {
            if (!m_flameEmissiveTexture) {
                m_flameEmissiveTexture = BuildFlameEmissiveGradient();
            }
            emissive = FLAME_EMISSIVE_PEAK;
        }
        for (int c = 0; c < 3; ++c) {
            flame.emissive[c] = emissive[c];
        }
        if (m_flameTranslucent) {
            flame.alphaMode = AlphaMode::Blend;
        }
        return flame;
    }

    void IsoSurfaceSceneMeshes::SetFlameStyle(ApplicationCore& app, bool translucent, bool vertexEmissive)
    {
        m_flameTranslucent = translucent;
        m_flameVertexEmissive = vertexEmissive;
        if (!IsEnabled(app)) {
            return;
        }
        m_model->SetMaterial(0, MakeFlameMaterial());
        m_model->SetEmissiveTexture(0, vertexEmissive ? m_flameEmissiveTexture : nullptr);
        app.InvalidateRenderObjects();
        // The rebuild may reorder the submitted meshes (transparent items are listed apart).
        m_flameIndex = SIZE_MAX;
        m_smokeIndex = SIZE_MAX;
    }

    std::string IsoSurfaceSceneMeshes::Enable(ApplicationCore& app, const float boundsMin[3], const float boundsMax[3])
    {
        Disable(app);
        for (int c = 0; c < 3; ++c) {
            m_boundsMin[c] = boundsMin[c];
            m_boundsMax[c] = boundsMax[c];
        }
        if (m_flame.Capacity() != FLAME_MAX_TRIANGLES) {
            m_flame.Configure(FLAME_MAX_TRIANGLES);
        }
        if (m_smoke.Capacity() != SMOKE_MAX_TRIANGLES) {
            m_smoke.Configure(SMOKE_MAX_TRIANGLES);
        }
        const Renderer::Fluid::IsoSurfaceMesh empty;
        m_flame.Update(empty, nullptr, m_boundsMin, m_boundsMax);
        m_smoke.Update(empty, nullptr, m_boundsMin, m_boundsMax);

        const SurfaceMaterial flame = MakeFlameMaterial();
        // FluidApp has no IBL, so the smoke gets a little emissive or faces turned away from the sun go black.
        SurfaceMaterial smoke = MakeOpaqueSurfaceMaterial(1.0f, 1.0f, 1.0f, 1.0f, 0.0f);
        for (int c = 0; c < 3; ++c) {
            smoke.emissive[c] = 0.06f;
        }
        m_model = app.CreateStaticModel();
        m_model->AddStaticMesh(m_flame.GetMesh(), flame);
        m_model->AddStaticMesh(m_smoke.GetMesh(), smoke);
        if (m_flameVertexEmissive) {
            m_model->SetEmissiveTexture(0, m_flameEmissiveTexture);
        }
        // Kept out of the cluster (mesh-shader) path, which never sees vertex updates; the vertex path
        // draws them in either mode.
        m_model->SetDynamicVertices(0, true);
        m_model->SetDynamicVertices(1, true);
        app.InvalidateRenderObjects();
        m_flameIndex = SIZE_MAX;
        m_smokeIndex = SIZE_MAX;
        m_pendingFrames = 0;

        std::ostringstream out;
        out << "OK scene surfaces flameCapacity=" << FLAME_MAX_TRIANGLES << " smokeCapacity=" << SMOKE_MAX_TRIANGLES
            << " bounds=" << m_boundsMin[0] << "," << m_boundsMin[1] << "," << m_boundsMin[2]
            << ".." << m_boundsMax[0] << "," << m_boundsMax[1] << "," << m_boundsMax[2];
        return out.str();
    }

    void IsoSurfaceSceneMeshes::Disable(ApplicationCore& app)
    {
        if (IsEnabled(app)) {
            app.DeleteObject(m_model);
            app.InvalidateRenderObjects();
        }
        m_model = nullptr;
        m_flameIndex = SIZE_MAX;
        m_smokeIndex = SIZE_MAX;
    }

    bool IsoSurfaceSceneMeshes::IsEnabled(const ApplicationCore& app)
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

    bool IsoSurfaceSceneMeshes::FindSmokeMeshIndex(ApplicationCore& app, size_t& outIndex)
    {
        if (!IsEnabled(app)) {
            return false;
        }
        const size_t submitted = Internal::RendererAccess::Get(app).GetSceneSubmitter().GetMeshes().size();
        if (submitted != m_submittedCount) {
            m_flameIndex = SIZE_MAX;
            m_smokeIndex = SIZE_MAX;
            m_submittedCount = submitted;
        }
        if (m_smokeIndex == SIZE_MAX) {
            const std::vector<Renderer::Mesh>& meshes = Internal::RendererAccess::Get(app).GetSceneSubmitter().GetMeshes();
            const Renderer::Mesh& mesh = m_smoke.GetMesh();
            for (size_t i = 0; i < meshes.size(); ++i) {
                if (meshes[i].vertices.size() == mesh.vertices.size() && meshes[i].indices == mesh.indices) {
                    m_smokeIndex = i;
                    break;
                }
            }
        }
        outIndex = m_smokeIndex;
        return m_smokeIndex != SIZE_MAX;
    }

    bool IsoSurfaceSceneMeshes::Update(ApplicationCore& app, const Renderer::Fluid::IsoSurfaceMesh& flame,
                                       Renderer::Fluid::IsoSurfaceVertexColor flameColor,
                                       const Renderer::Fluid::IsoSurfaceMesh& smoke,
                                       Renderer::Fluid::IsoSurfaceVertexColor smokeColor)
    {
        if (!IsEnabled(app)) {
            return false;
        }
        const auto start = std::chrono::steady_clock::now();
        m_flame.Update(flame, flameColor, m_boundsMin, m_boundsMax, m_flameTranslucent ? &FlameAlpha : nullptr);
        m_smoke.Update(smoke, smokeColor, m_boundsMin, m_boundsMax);
        const auto uploadStart = std::chrono::steady_clock::now();
        m_uploadBytes = 0;
        const size_t submitted = Internal::RendererAccess::Get(app).GetSceneSubmitter().GetMeshes().size();
        if (submitted != m_submittedCount) {
            // A rebuild may have moved the meshes.
            m_flameIndex = SIZE_MAX;
            m_smokeIndex = SIZE_MAX;
            m_submittedCount = submitted;
        }
        const bool flameOk = Push(app, m_flame, m_flameIndex);
        const bool smokeOk = Push(app, m_smoke, m_smokeIndex);
        if (!flameOk || !smokeOk) {
            ++m_pendingFrames;
        }
        const auto end = std::chrono::steady_clock::now();
        m_pushMs = std::chrono::duration<double, std::milli>(end - start).count();
        m_uploadMs = std::chrono::duration<double, std::milli>(end - uploadStart).count();
        return true;
    }

    bool IsoSurfaceSceneMeshes::Push(ApplicationCore& app, const Renderer::Fluid::IsoSurfaceDynamicMesh& dynamic, size_t& meshIndex)
    {
        RenderEngine& renderer = Internal::RendererAccess::Get(app);
        const Renderer::Mesh& mesh = dynamic.GetMesh();
        if (meshIndex == SIZE_MAX) {
            // Only these meshes have exactly this vertex count and an identity index buffer of this length.
            const std::vector<Renderer::Mesh>& meshes = renderer.GetSceneSubmitter().GetMeshes();
            for (size_t i = 0; i < meshes.size(); ++i) {
                if (meshes[i].vertices.size() == mesh.vertices.size() && meshes[i].indices == mesh.indices) {
                    meshIndex = i;
                    break;
                }
            }
            if (meshIndex == SIZE_MAX) {
                return false;   // not submitted yet (the rebuild runs on a later frame)
            }
        }
        // Only the dirty slots: the ones past it still hold collapsed points, and the bounds vertices never move
        // after Enable (the ring copies start from the uploaded mesh, which has them). The ring also rewrites
        // whatever its next copy missed while other copies were current, so the bytes written can exceed this.
        const size_t dirty = dynamic.DirtyVertexCount();
        size_t written = 0;
        bool ok = renderer.UpdateStaticMeshDynamicVertices(meshIndex, mesh.vertices.data(), mesh.vertices.size(), 0,
                                                           dirty, &written);
        // Draw only the written slots: the collapsed tail still cost a full vertex pass per view (smoke.mesh
        // live with 0 triangles read Shadow 9.3 ms / GBuffer 3.2 ms). Slot 0 is a collapsed point when
        // nothing is written, and a count of 0 would make the draw paths fall back to Draw(vertexCount).
        const size_t drawSlots = dynamic.Written() > 0 ? dynamic.Written() : 1;
        ok = ok && renderer.SetStaticMeshDrawIndexCount(meshIndex, drawSlots * 3);
        if (!ok) {
            meshIndex = SIZE_MAX;
            return false;
        }
        m_uploadBytes += written * sizeof(Renderer::Vertex);
        return true;
    }
}
