#pragma once

#include "Renderer/RHI/RhiDevice.h"
#include "Renderer/Structures/Mesh.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    class StaticModel;

    namespace Debug
    {
        // Particle character stage 2b-1: draws the molecular body's particles in the frame (GBuffer, lit,
        // shadowed, depth-tested) instead of as ImGui squares. One opaque StaticModel holds a fixed-topology
        // mesh of `capacity` octahedra (6 vertices, 8 triangles, the layout of WaveApp's FlipDiffuseMesh /
        // CinemaApp's SurfFoamMesh); Update() rewrites the vertices through
        // Renderer::UpdateStaticMeshDynamicVertices and draws only the live slots
        // (SetStaticMeshDrawIndexCount). Two unindexed vertices hold the bounds the renderer culls the
        // model with; particles carried outside them are culled with it. Albedo = vertex colour (linear).
        // Stage 2b-2 (GPU mode, DX12 only): AttachGpuGeometry points the mesh at a GPU vertex buffer and
        // indirect args (GpuMolecularBodyStream), so the CPU writes no positions and reads nothing back.
        class ParticleCharacterSceneMesh
        {
        public:
            std::string Enable(ApplicationCore& app, uint32_t capacity, const float boundsMin[3], const float boundsMax[3]);
            void Disable(ApplicationCore& app);
            // False when the model is gone (disabled, or deleted by a scene load / the editor).
            bool IsEnabled(const ApplicationCore& app);
            uint32_t Capacity() const { return m_capacity; }

            // positions: count * 3 world floats; colors: count IM_COL32-packed sRGB (r | g<<8 | b<<16).
            // Returns false while the mesh is not submitted yet (a rebuild runs on a later frame).
            bool Update(ApplicationCore& app, const float* positions, const uint32_t* colors, uint32_t count, float radius);

            // GPU mode: draws from vertexBuffer with DrawIndexedIndirect(args). Returns true while attached;
            // false while the mesh is not submitted yet (retry next frame).
            bool AttachGpuGeometry(ApplicationCore& app, Renderer::RhiBufferHandle vertexBuffer, Renderer::RhiBufferHandle args);
            // Call after the GPU is idle and before the buffers are destroyed.
            void DetachGpuGeometry(ApplicationCore& app);
            bool GpuAttached() const { return m_gpuAttached; }

            double LastPushMs() const { return m_pushMs; }
            uint64_t PendingFrames() const { return m_pendingFrames; }

        private:
            bool FindMeshIndex(ApplicationCore& app);

            StaticModel* m_model = nullptr;   // trusted only while it is in the app's static model list
            Renderer::Mesh m_mesh;
            uint32_t m_capacity = 0;
            uint32_t m_previousCount = 0;
            size_t m_meshIndex = SIZE_MAX;     // index among SceneSubmitter::GetMeshes()
            size_t m_submittedCount = 0;
            bool m_gpuAttached = false;
            float m_hidden[3] = { 0.0f, 0.0f, 0.0f };
            double m_pushMs = 0.0;
            uint64_t m_pendingFrames = 0;
        };
    }
}
namespace SasamiEngine { using namespace Application; }
