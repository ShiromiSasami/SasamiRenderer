#include "Application/Debug/SmokeSurfaceOverlay.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Renderer/Fluid/GpuIsoSurfaceExtractor.h"
#include "Renderer/Fluid/IsoSurfaceMesh.h"
#include "Renderer/Fluid/ParticleSplatGrid.h"
#include "Renderer/Runtime/Renderer.h"

#include <chrono>
#include <iomanip>
#include <sstream>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        // The material carries the colour; the vertex colour only multiplies it.
        void WhiteVertex(float, float outRgba[4])
        {
            outRgba[0] = outRgba[1] = outRgba[2] = outRgba[3] = 1.0f;
        }
    }

    std::string SmokeSurfaceOverlay::Enable(ApplicationCore& app, float iso, bool gpu)
    {
        Disable(app);
        Renderer::Fluid::GpuIsoSurfaceExtractor* extractor = nullptr;
        if (gpu) {
            std::string error;
            extractor = Internal::RendererAccess::Get(app).GetSmokeSurfaceExtractor(&error);
            if (!extractor) {
                return "ERR GPU iso-surface extractor unavailable: " + error;
            }
        }
        SmokeVolumeSim& sim = Internal::RendererAccess::Get(app).GetSmokeSimMutable();
        const float cell = sim.GetCellSize();
        const float boundsMin[3] = { sim.GetOriginX(), sim.GetOriginY(), sim.GetOriginZ() };
        const float boundsMax[3] = { boundsMin[0] + cell * float(sim.GetCountX()),
                                     boundsMin[1] + cell * float(sim.GetCountY()),
                                     boundsMin[2] + cell * float(sim.GetCountZ()) };
        const std::string result = m_meshes.Enable(app, boundsMin, boundsMax);
        if (result.rfind("OK", 0) != 0) {
            return result;
        }
        m_gpu = gpu;
        m_extractor = extractor;
        m_attachedIndex = SIZE_MAX;
        m_attachedCount = 0;
        if (gpu) {
            extractor->SetIso(iso);
            extractor->SetEnabled(true);
        }
        else {
            sim.SetDensityStreaming(true);
        }
        m_enabled = true;
        m_iso = iso;
        m_lastRecord = UINT64_MAX;
        m_meshedFrames = 0;
        m_triangles = 0;
        return std::string("OK live=1 ") + (gpu ? "gpu=1 " : "") + result.substr(3);
    }

    void SmokeSurfaceOverlay::Disable(ApplicationCore& app)
    {
        if (!m_enabled) {
            return;
        }
        if (m_gpu) {
            if (m_attachedIndex != SIZE_MAX) {
                Internal::RendererAccess::Get(app).ClearStaticMeshGpuGeometry(m_attachedIndex);
            }
            m_extractor->SetEnabled(false);
        }
        m_meshes.Disable(app);
        if (!m_gpu) {
            Internal::RendererAccess::Get(app).GetSmokeSimMutable().SetDensityStreaming(false);
        }
        m_enabled = false;
        m_gpu = false;
        m_extractor = nullptr;
        m_attachedIndex = SIZE_MAX;
    }

    void SmokeSurfaceOverlay::Tick(ApplicationCore& app)
    {
        if (!m_enabled) {
            return;
        }
        if (!m_meshes.IsEnabled(app)) {
            // The model was deleted (scene load, editor): stop streaming too.
            if (m_gpu) {
                m_extractor->SetEnabled(false);
                m_gpu = false;
                m_extractor = nullptr;
                m_attachedIndex = SIZE_MAX;
            }
            else {
                Internal::RendererAccess::Get(app).GetSmokeSimMutable().SetDensityStreaming(false);
            }
            m_enabled = false;
            return;
        }
        if (m_gpu) {
            RenderEngine& renderer = Internal::RendererAccess::Get(app);
            // A scene change re-uploads the meshes and drops the GPU geometry override.
            if (m_attachedIndex != SIZE_MAX && renderer.GetSceneSubmitter().GetMeshes().size() != m_attachedCount) {
                m_attachedIndex = SIZE_MAX;
            }
            if (m_attachedIndex != SIZE_MAX) {
                return;
            }
            // Push both meshes empty first: it cuts their draws to one collapsed slot (IsoSurfaceSceneMeshes::Push).
            // Without it the flame mesh, which GPU mode never writes, draws its full capacity of collapsed slots in
            // every view (measured Shadow +6 ms, GBuffer +2 ms).
            const Renderer::Fluid::IsoSurfaceMesh none;
            m_meshes.Update(app, none, WhiteVertex, none, WhiteVertex);
            size_t index = SIZE_MAX;
            if (m_meshes.FindSmokeMeshIndex(app, index)
                && renderer.SetStaticMeshGpuGeometry(index, m_extractor->VertexBuffer(), m_extractor->ArgsBuffer())) {
                m_attachedIndex = index;
                m_attachedCount = renderer.GetSceneSubmitter().GetMeshes().size();
            }
            return;
        }
        SmokeVolumeSim& sim = Internal::RendererAccess::Get(app).GetSmokeSimMutable();
        uint64_t record = 0;
        if (!sim.ReadStreamedDensity(m_density, record) || record == m_lastRecord) {
            return;
        }
        m_lastRecord = record;

        const auto start = std::chrono::steady_clock::now();
        Renderer::Fluid::SplatGridDesc desc;
        desc.origin[0] = sim.GetOriginX();
        desc.origin[1] = sim.GetOriginY();
        desc.origin[2] = sim.GetOriginZ();
        desc.cellSize = sim.GetCellSize();
        desc.dims[0] = sim.GetCountX();
        desc.dims[1] = sim.GetCountY();
        desc.dims[2] = sim.GetCountZ();
        Renderer::Fluid::IsoSurfaceMesh mesh;
        Renderer::Fluid::ExtractIsoSurface(desc, m_density.data(), m_iso, 0.0f, mesh);
        m_meshMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        m_triangles = mesh.TriangleCount();
        m_openEdges = Renderer::Fluid::CountOpenEdges(mesh);

        const Renderer::Fluid::IsoSurfaceMesh none;
        m_meshes.Update(app, none, WhiteVertex, mesh, WhiteVertex);
        ++m_meshedFrames;
    }

    std::string SmokeSurfaceOverlay::Status() const
    {
        std::ostringstream out;
        out << std::fixed << std::setprecision(3);
        if (m_enabled && m_gpu) {
            uint32_t written = 0;
            uint32_t requested = 0;
            std::string error;
            if (!m_extractor->ReadCounts(written, requested, error)) {
                return "ERR GPU iso-surface counter readback failed: " + error;
            }
            out << "OK live=1 gpu=1 iso=" << m_iso << " attached=" << (m_attachedIndex != SIZE_MAX ? 1 : 0)
                << " meshIndex=" << (m_attachedIndex == SIZE_MAX ? -1 : static_cast<int64_t>(m_attachedIndex))
                << " records=" << m_extractor->RecordCount() << " tris=" << written << " requested=" << requested
                << " dropped=" << (requested - written);
            return out.str();
        }
        out << "OK live=" << (m_enabled ? 1 : 0) << " iso=" << m_iso
            << " record=" << (m_lastRecord == UINT64_MAX ? -1 : static_cast<int64_t>(m_lastRecord))
            << " meshedFrames=" << m_meshedFrames << " tris=" << m_triangles
            << " drawnTris=" << m_meshes.SmokeTriangles() << " dropped=" << m_meshes.DroppedTriangles()
            << " openEdges=" << m_openEdges << " meshMs=" << m_meshMs
            << " pushMs=" << m_meshes.LastPushMs() << " pendingFrames=" << m_meshes.PendingFrames();
        return out.str();
    }
}
