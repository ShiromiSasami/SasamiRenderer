#pragma once

#include "Renderer/Fluid/IsoSurfaceDynamicMesh.h"
#include "Renderer/Scene/RenderProxy.h"
#include "Renderer/Scene/SurfaceMaterial.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    class StaticModel;

    namespace Debug
    {
        // Draws the wind effects' flame and smoke iso-surfaces as one StaticModel with two meshes in the frame
        // (lit, shadowed) instead of ImGui triangles. Each mesh holds one IsoSurfaceDynamicMesh
        // with a fixed capacity, and Update() writes its vertices every frame through
        // Renderer::UpdateStaticMeshDynamicVertices (a ring of vertex buffer copies, so a frame in flight never
        // reads a copy being rewritten), so the scene is not rebuilt per frame.
        // Debt: the submitter's bounds / RT BLAS keep the upload-time state (the meshes are marked
        // dynamicVertices, so the cluster path skips them). Smoke is an opaque solid grey hull. Flames get the
        // blackbody colour in the albedo and, per SetFlameStyle:
        //  - translucent: AlphaMode::Blend with the vertex alpha falling off with the flame age, so the flame
        //    goes through the transparent (weighted blended OIT) pass. Transparent items cast no shadow.
        //  - vertexEmissive: the vertex uv is (age, 0.5) into a 1D emissive gradient texture, so the emissive
        //    factor is the peak radiance and the texture holds the colour x heat per age. Off keeps one
        //    constant emissive and no texture.
        class IsoSurfaceSceneMeshes
        {
        public:
            // Takes effect on the next Enable, or immediately (material swap + render-object rebuild) while enabled.
            void SetFlameStyle(ApplicationCore& app, bool translucent, bool vertexEmissive);
            bool FlameTranslucent() const { return m_flameTranslucent; }
            bool FlameVertexEmissive() const { return m_flameVertexEmissive; }

            // Adds the two models with empty meshes. Surfaces must stay inside [boundsMin, boundsMax]: the
            // renderer culls the models by the box computed at upload. Returns "OK ..." or "ERR ...".
            std::string Enable(ApplicationCore& app, const float boundsMin[3], const float boundsMax[3]);
            void Disable(ApplicationCore& app);
            // False when the models are gone (disabled, or deleted by a scene load / the editor).
            bool IsEnabled(const ApplicationCore& app);
            // Index of the smoke mesh among SceneSubmitter::GetMeshes(); false while it is not uploaded yet.
            bool FindSmokeMeshIndex(ApplicationCore& app, size_t& outIndex);
            // Writes both surfaces into the models' vertex buffers. Returns false when not enabled.
            bool Update(ApplicationCore& app, const Renderer::Fluid::IsoSurfaceMesh& flame,
                        Renderer::Fluid::IsoSurfaceVertexColor flameColor,
                        const Renderer::Fluid::IsoSurfaceMesh& smoke,
                        Renderer::Fluid::IsoSurfaceVertexColor smokeColor);

            uint32_t FlameTriangles() const { return m_flame.Written(); }
            uint32_t SmokeTriangles() const { return m_smoke.Written(); }
            uint32_t DroppedTriangles() const { return m_flame.Dropped() + m_smoke.Dropped(); }
            double LastPushMs() const { return m_pushMs; }      // fill + upload
            double LastUploadMs() const { return m_uploadMs; }
            uint64_t LastUploadBytes() const { return m_uploadBytes; }
            // Frames whose push did not reach the GPU (mesh not submitted yet after a rebuild, or write failed).
            uint64_t PendingFrames() const { return m_pendingFrames; }

        private:
            // Uploads the dirty slot range of `mesh`.
            bool Push(ApplicationCore& app, const Renderer::Fluid::IsoSurfaceDynamicMesh& mesh, size_t& meshIndex);

            // The flame material for the current style; builds the emissive gradient on first use.
            SurfaceMaterial MakeFlameMaterial();

            StaticModel* m_model = nullptr;   // trusted only while it is in the app's static model list
            bool m_flameTranslucent = true;
            bool m_flameVertexEmissive = true;
            std::shared_ptr<CpuTextureRgba8> m_flameEmissiveTexture;   // 1D gradient over age, built lazily
            Renderer::Fluid::IsoSurfaceDynamicMesh m_flame;
            Renderer::Fluid::IsoSurfaceDynamicMesh m_smoke;
            size_t m_flameIndex = SIZE_MAX;   // index among SceneSubmitter::GetMeshes(), SIZE_MAX = look up
            size_t m_smokeIndex = SIZE_MAX;
            size_t m_submittedCount = 0;      // GetMeshes().size() when the indices were found
            float m_boundsMin[3] = { 0.0f, 0.0f, 0.0f };
            float m_boundsMax[3] = { 0.0f, 0.0f, 0.0f };
            double m_pushMs = 0.0;
            double m_uploadMs = 0.0;
            uint64_t m_uploadBytes = 0;
            uint64_t m_pendingFrames = 0;
        };
    }
}
namespace SasamiEngine { using namespace Application; }
