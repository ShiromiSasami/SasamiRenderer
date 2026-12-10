#include "Application/Debug/SmokeSolidLink.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Voxel/ParityLeakCount.h"
#include "Renderer/Voxel/WorldTriangleGather.h"
import Sasami.Common;

#include <chrono>
#include <cstdio>
#include <sstream>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        using SasamiEngine::Common::Performance::MillisecondsSince;

        Renderer::Voxel::SimGridDesc ReadSimDesc(const Renderer::RenderEngine& renderer)
        {
            Renderer::Voxel::SimGridDesc sim;
            sim.origin[0] = renderer.GetSmokeOriginX();
            sim.origin[1] = renderer.GetSmokeOriginY();
            sim.origin[2] = renderer.GetSmokeOriginZ();
            sim.cellSize = renderer.GetSmokeCellSize();
            sim.countX = renderer.GetSmokeCountX();
            sim.countY = renderer.GetSmokeCountY();
            sim.countZ = renderer.GetSmokeCountZ();
            return sim;
        }

        bool SameSim(const Renderer::Voxel::SimGridDesc& a, const Renderer::Voxel::SimGridDesc& b)
        {
            return a.origin[0] == b.origin[0] && a.origin[1] == b.origin[1] && a.origin[2] == b.origin[2]
                && a.cellSize == b.cellSize && a.countX == b.countX && a.countY == b.countY && a.countZ == b.countZ;
        }

        // One voxel per smoke cell: cell i is centred at origin + i * cellSize (SimGridDesc), voxel i
        // covers [origin + i * size, origin + (i + 1) * size), so the voxel grid starts half a cell lower.
        Renderer::Voxel::VoxelGridDesc LocalVoxelDesc(const Renderer::Voxel::SimGridDesc& sim)
        {
            Renderer::Voxel::VoxelGridDesc desc{};
            for (int axis = 0; axis < 3; ++axis) {
                desc.origin[axis] = sim.origin[axis] - 0.5f * sim.cellSize;
            }
            desc.voxelSize = sim.cellSize;
            desc.dimX = sim.countX;
            desc.dimY = sim.countY;
            desc.dimZ = sim.countZ;
            return desc;
        }

        // Whether an AABB can change the local grid: it overlaps the box in Y and Z and starts before
        // its +X end. Parity rows count crossings left of the box too, so -X is left open.
        bool ReachesBox(const Renderer::Voxel::VoxelGridDesc& desc, const float boundsMin[3], const float boundsMax[3])
        {
            const uint32_t dims[3] = { desc.dimX, desc.dimY, desc.dimZ };
            for (int axis = 0; axis < 3; ++axis) {
                const float lo = desc.origin[axis];
                const float hi = lo + static_cast<float>(dims[axis]) * desc.voxelSize;
                if (boundsMin[axis] > hi) {
                    return false;
                }
                if (axis != 0 && boundsMax[axis] < lo) {
                    return false;
                }
            }
            return true;
        }

        void Log(const std::string& line)
        {
            SasamiEngine::Common::Logging::DebugLog(("[SmokeSolid] " + line + "\n").c_str());
        }
    }

    void SmokeSolidLink::Enable(Source source, Renderer::Voxel::VoxelFillMode localFill, bool clearField)
    {
        m_enabled = true;
        m_source = source;
        m_localFill = localFill;
        m_clearOnPush = clearField;
        // Force a fresh build for the new settings.
        m_hasWords = false;
        m_pushPending = false;
        m_buildFailed = false;
        m_lastError.clear();
        m_snapshot.Clear();
    }

    void SmokeSolidLink::Disable(ApplicationCore& app)
    {
        m_enabled = false;
        m_hasWords = false;
        m_pushPending = false;
        m_buildFailed = false;
        m_words.clear();
        m_snapshot.Clear();
        Internal::RendererAccess::Get(app).ClearSmokeSolidMask();
    }

    void SmokeSolidLink::Tick(ApplicationCore& app)
    {
        if (!m_enabled) {
            return;
        }
        Renderer::RenderEngine& renderer = Internal::RendererAccess::Get(app);
        const Renderer::Voxel::SimGridDesc sim = ReadSimDesc(renderer);
        const bool simChanged = !SameSim(sim, m_builtSim);

        const char* reason = nullptr;
        if (m_source == Source::Scene) {
            const Renderer::Voxel::SceneVoxelization& vox = Internal::RendererAccess::GetSceneVoxelization(app);
            if (!vox.HasResult()) {
                m_lastError = "no voxel.scene result (run voxel.scene first)";
                return;
            }
            if (!m_hasWords) {
                reason = "enable";
            } else if (simChanged) {
                reason = "smoke grid changed";
            } else if (vox.Generation() != m_builtGeneration) {
                reason = "voxel.scene changed";
            }
        } else {
            if (!m_hasWords && !(m_buildFailed && !simChanged)) {
                reason = "enable";
            } else if (simChanged) {
                reason = "smoke grid changed";
            } else if (NeedsLocalRebuild(app)) {
                reason = "scene moved";
            }
        }
        if (reason) {
            Build(app, sim, reason);
        }

        if (!m_hasWords || (!m_pushPending && renderer.IsSmokeSolidActive())) {
            return;
        }
        // Fails until the sim's buffers match the grid (a frame after a resize) or while smoke is off.
        if (renderer.SetSmokeSolidMask(m_words.data(), m_words.size(), m_clearOnPush)) {
            ++m_pushes;
            m_pushPending = false;
            m_clearOnPush = false;
            Log("mask pushed cells=" + std::to_string(m_solidCells) + " pushes=" + std::to_string(m_pushes));
        }
    }

    bool SmokeSolidLink::NeedsLocalRebuild(ApplicationCore& app) const
    {
        const Renderer::RenderEngine& renderer = Internal::RendererAccess::Get(app);
        const Renderer::SceneSubmitter& submitter = renderer.GetSceneSubmitter();
        const Renderer::Voxel::DrawItemDiff diff = m_snapshot.Compare(submitter.GetDrawItems(), submitter.GetMeshes());
        if (diff.structural) {
            return true;
        }
        const Renderer::Voxel::VoxelGridDesc desc = LocalVoxelDesc(m_builtSim);
        for (size_t i = 0; i < diff.changedItems.size(); ++i) {
            if (ReachesBox(desc, &diff.dirtyBounds[i * 6], &diff.dirtyBounds[i * 6 + 3])) {
                return true;
            }
        }
        return false;
    }

    void SmokeSolidLink::Build(ApplicationCore& app, const Renderer::Voxel::SimGridDesc& sim, const char* reason)
    {
        Log(std::string("build start source=") + (m_source == Source::Local ? "local" : "scene") + " reason=" + reason
            + " grid=" + std::to_string(sim.countX) + "x" + std::to_string(sim.countY) + "x" + std::to_string(sim.countZ));
        const auto start = std::chrono::steady_clock::now();
        std::string error;
        bool ok = false;
        m_builtSim = sim;
        if (m_source == Source::Scene) {
            const Renderer::Voxel::SceneVoxelization& vox = Internal::RendererAccess::GetSceneVoxelization(app);
            m_builtGeneration = vox.Generation();
            m_solidCells = Renderer::Voxel::BuildSimGridSolidMask(vox.Desc(), vox.Grid(), sim, m_words);
            m_builtVoxelSize = vox.Desc().voxelSize;
            m_leakRows = 0;
            ok = true;
        } else {
            ok = BuildLocal(app, sim, error);
        }
        m_buildMs = MillisecondsSince(start);
        ++m_builds;

        if (!ok) {
            // The previous mask (if any) stays in the sim; it is replaced once a build succeeds.
            m_hasWords = false;
            m_buildFailed = true;
            m_lastError = error;
            Log("build failed: " + error);
            return;
        }
        m_hasWords = true;
        m_pushPending = true;
        m_buildFailed = false;
        m_lastError.clear();
        char line[160];
        snprintf(line, sizeof(line), "build ok cells=%llu leakRows=%llu ms=%.1f",
                 static_cast<unsigned long long>(m_solidCells), static_cast<unsigned long long>(m_leakRows), m_buildMs);
        Log(line);
    }

    bool SmokeSolidLink::BuildLocal(ApplicationCore& app, const Renderer::Voxel::SimGridDesc& sim, std::string& outError)
    {
        Renderer::RenderEngine& renderer = Internal::RendererAccess::Get(app);
        Renderer::RHI::IRHIDevice* device = renderer.GetRhiDevice();
        if (!device) {
            outError = "no RHI device";
            return false;
        }
        if (sim.countX == 0 || sim.countY == 0 || sim.countZ == 0 || !(sim.cellSize > 0.0f)) {
            outError = "empty smoke grid";
            return false;
        }
        if (m_voxelizerDevice != device) {
            m_surfaceVoxelizer = {};
            m_solidVoxelizer = {};
            m_voxelizerDevice = device;
        }

        const Renderer::SceneSubmitter& submitter = renderer.GetSceneSubmitter();
        const auto& drawItems = submitter.GetDrawItems();
        const auto& meshes = submitter.GetMeshes();
        const Renderer::Voxel::VoxelGridDesc desc = LocalVoxelDesc(sim);

        // Taken before voxelizing so a failed build is retried only once the scene moves again.
        m_snapshot.Capture(drawItems, meshes);

        // Only items that can touch the box (or, for parity, cross its rows further -X).
        std::vector<uint32_t> itemIndices;
        for (size_t i = 0; i < drawItems.size(); ++i) {
            const auto& item = drawItems[i];
            if (!item.hasWorldBounds || ReachesBox(desc, item.worldBoundsMin, item.worldBoundsMax)) {
                itemIndices.push_back(static_cast<uint32_t>(i));
            }
        }
        const Renderer::Voxel::WorldTriangleSoup soup = Renderer::Voxel::GatherOpaqueWorldTriangles(drawItems, meshes, itemIndices);

        Renderer::Voxel::OccupancyBitGrid grid(desc.dimX, desc.dimY, desc.dimZ);
        m_leakRows = 0;
        if (!soup.indices.empty()) {
            Renderer::Voxel::VoxelizerMeshInput mesh;
            mesh.positions = soup.positions.data();
            mesh.vertexCount = static_cast<uint32_t>(soup.positions.size() / 3);
            mesh.positionStrideInFloats = 3;
            mesh.indices = soup.indices.data();
            mesh.indexCount = static_cast<uint32_t>(soup.indices.size());

            if (!m_surfaceVoxelizer.IsInitialized() && !m_surfaceVoxelizer.Initialize(*device, outError)) {
                return false;
            }
            if (!m_surfaceVoxelizer.Voxelize(desc, mesh, grid, outError)) {
                return false;
            }
            if (m_localFill == Renderer::Voxel::VoxelFillMode::Solid) {
                if (!m_solidVoxelizer.IsInitialized() && !m_solidVoxelizer.Initialize(*device, outError)) {
                    return false;
                }
                Renderer::Voxel::OccupancyBitGrid interior;
                if (!m_solidVoxelizer.Voxelize(desc, mesh, interior, outError)) {
                    return false;
                }
                m_leakRows = Renderer::Voxel::CountParityLeakRows(interior);
                if (!grid.OrWith(interior)) {
                    outError = "surface/interior grid size mismatch";
                    return false;
                }
            }
        }

        // The grid is aligned cell for cell, and OccupancyBitGrid's word layout is the mask's.
        m_words = grid.Words();
        m_solidCells = grid.CountOccupied();
        m_builtVoxelSize = desc.voxelSize;
        return true;
    }

    std::string SmokeSolidLink::Status(ApplicationCore& app) const
    {
        const Renderer::RenderEngine& renderer = Internal::RendererAccess::Get(app);
        const uint64_t totalCells = static_cast<uint64_t>(m_builtSim.countX) * m_builtSim.countY * m_builtSim.countZ;
        std::ostringstream out;
        out << "OK enabled=" << (m_enabled ? 1 : 0)
            << " source=" << (m_source == Source::Local ? "local" : "scene")
            << " fill=" << (m_source == Source::Scene ? "voxel.scene"
                            : (m_localFill == Renderer::Voxel::VoxelFillMode::Solid ? "solid" : "surface"))
            << " active=" << (renderer.IsSmokeSolidActive() ? 1 : 0)
            << " pending=" << (m_pushPending ? 1 : 0)
            << " grid=" << m_builtSim.countX << "x" << m_builtSim.countY << "x" << m_builtSim.countZ
            << " cell=" << FormatFloat(m_builtSim.cellSize)
            << " voxel=" << FormatFloat(m_builtVoxelSize)
            << " cells=" << (m_hasWords ? m_solidCells : 0) << "/" << totalCells
            << " builds=" << m_builds
            << " pushes=" << m_pushes
            << " buildMs=" << FormatFloat(static_cast<float>(m_buildMs))
            << " leakRows=" << m_leakRows
            << " error=" << (m_lastError.empty() ? "none" : m_lastError);
        return out.str();
    }
}
