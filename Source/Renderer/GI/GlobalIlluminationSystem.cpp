// GlobalIlluminationSystem.cpp
// The irradiance probe bake: request / status / log, the probe cache on disk, fitting the grid to the
// scene, and the per-frame bake step (moved from RendererGI.cpp and RendererGIBakeStep.cpp). The step is
// a state machine advanced once per frame from the frame tail: it decides what the bake does next from
// the bake's own state, not from the frame being drawn. The surface cache half is in
// GlobalIlluminationSurfaceCache.cpp.
#include "Renderer/GI/GlobalIlluminationSystem.h"

import Sasami.Common;
#include "Renderer/Scene/LightSystem.h"
#include "Renderer/SurfaceCache/GpuSurfaceCacheSunLighter.h"
#include "Renderer/SurfaceCache/SurfaceCacheScene.h"

// The Windows headers define min and max as macros, which break every std::min / std::max below.
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <system_error>
#include <vector>

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        bool NearlyEqual(float a, float b)
        {
            return std::fabs(a - b) <= 1.0e-4f;
        }

        constexpr uint32_t kGIProbeCacheMagic = 0x43504753u; // "SGPC", little endian
        // v3: probe bake writes at full weight (see IrradianceProbeGrid::FillUpdateCB)
        // v4 (2026-11-08): DDGI visibility moments after the SH block (IrradianceProbeGrid::kElementsPerProbe)
        // v5 (2026-11-08): SH coefficient 0 .w holds the back-face share (probe classification)
        // v6 (2026-11-18): miss rays see the sky x giSkyRadianceScale (default 4, SA-3c)
        // v7 (2026-12-04): hit-point flat ambient = sky ambient average instead of 0.1 grey (todo185)
        // v8 (2026-12-05): sparse probe layout, index maps after the visibility block (todo111)
        // v9 (2026-12-05): SH coefficients 1..3 .w hold the probe relocation offset (todo114)
        // v10 (2026-12-05): SH coefficient 0 .w = 0 for probes that see open space (gi-classify-open-sky)
        // v11 (2026-12-09): SH coefficients 4..7 .w hold the L1 SH of the sky visibility (GI_ProbeSkyVisibility)
        constexpr uint32_t kGIProbeCacheVersion = 11u;

        constexpr uint32_t kGIProbeCacheCoeffCount = 9u;

        struct GIProbeCacheFileHeader
        {
            uint32_t magic = kGIProbeCacheMagic;
            uint32_t version = kGIProbeCacheVersion;
            uint32_t headerSize = 0u;
            uint32_t coeffCount = kGIProbeCacheCoeffCount;
            uint32_t countX = 0u;
            uint32_t countY = 0u;
            uint32_t countZ = 0u;
            uint32_t reserved = 0u;
            float origin[3] = {};
            float spacing[3] = {};
            uint64_t stateHash = 0u;
            uint64_t dataSizeBytes = 0u;
        };

        // Sparse probe mask (todo111): marks every grid point of every cell that a scene triangle,
        // grown by one spacing (or by the normal bias when that is larger), touches. The cell lookup
        // clamps like GI_SampleProbeGrid, so geometry outside the grid marks the boundary probes the
        // shader would read for it. A biased shading point on or near geometry then has all 8 corners
        // stored and the result matches the dense grid; only cells farther than that from every RT
        // triangle lose their probes. Empty when the scene has no triangles or the grid is too large
        // for the index maps (the grid then stays dense).
        std::vector<uint8_t> BuildGeometryProbeMask(const RayTracingScene& scene, const IrradianceProbeGrid& grid)
        {
            if (!grid.IsGridAddressable()) {
                return {};
            }
            // The normal bias is a share of the smallest spacing, so a share of each axis' spacing covers it.
            const float growCells = std::max(1.0f, grid.GetNormalBias());
            const float origin[3] = { grid.GetOriginX(), grid.GetOriginY(), grid.GetOriginZ() };
            const float spacing[3] = { grid.GetSpacingX(), grid.GetSpacingY(), grid.GetSpacingZ() };
            const int count[3] = { static_cast<int>(grid.GetCountX()), static_cast<int>(grid.GetCountY()),
                                   static_cast<int>(grid.GetCountZ()) };
            std::vector<uint8_t> mask(grid.GetGridProbeCount(), 0u);
            bool any = false;

            for (const RayTracingInstance& instance : scene.instances) {
                if (instance.meshIndex >= scene.meshes.size()) {
                    continue;
                }
                const auto& mesh = scene.meshes[instance.meshIndex].mesh;
                const float* m = instance.model;
                std::vector<float> world(mesh.vertices.size() * 3u);
                for (size_t v = 0; v < mesh.vertices.size(); ++v) {
                    const float* p = mesh.vertices[v].position;
                    for (int axis = 0; axis < 3; ++axis) {
                        world[v * 3u + axis] = p[0] * m[axis] + p[1] * m[4 + axis] + p[2] * m[8 + axis] + m[12 + axis];
                    }
                }

                for (size_t i = 0; i + 2u < mesh.indices.size(); i += 3u) {
                    const uint32_t tri[3] = { mesh.indices[i], mesh.indices[i + 1u], mesh.indices[i + 2u] };
                    if (tri[0] >= mesh.vertices.size() || tri[1] >= mesh.vertices.size() || tri[2] >= mesh.vertices.size()) {
                        continue;
                    }
                    int lo[3];
                    int hi[3];
                    for (int axis = 0; axis < 3; ++axis) {
                        const float a = world[tri[0] * 3u + axis];
                        const float b = world[tri[1] * 3u + axis];
                        const float c = world[tri[2] * 3u + axis];
                        const float s = std::max(spacing[axis], 1.0e-6f);
                        // Grown by growCells spacings; local coordinates in cells, as in the shader.
                        const float minLocal = (std::min({ a, b, c }) - origin[axis]) / s - growCells;
                        const float maxLocal = (std::max({ a, b, c }) - origin[axis]) / s + growCells;
                        const float last = static_cast<float>(count[axis] - 1);
                        lo[axis] = static_cast<int>(std::clamp(std::floor(minLocal), 0.0f, last));
                        hi[axis] = static_cast<int>(std::clamp(std::floor(maxLocal) + 1.0f, 0.0f, last));
                    }
                    for (int z = lo[2]; z <= hi[2]; ++z) {
                        for (int y = lo[1]; y <= hi[1]; ++y) {
                            const size_t row = (static_cast<size_t>(z) * count[1] + y) * count[0];
                            std::memset(mask.data() + row + lo[0], 1, static_cast<size_t>(hi[0] - lo[0] + 1));
                        }
                    }
                    any = true;
                }
            }
            if (!any) {
                mask.clear();
            }
            return mask;
        }

        std::string FormatGIBvhMissingMask(uint32_t mask)
        {
            if (mask == 0u) {
                return "none";
            }

            std::string result;
            auto append = [&result](const char* name) {
                if (!result.empty()) {
                    result += ", ";
                }
                result += name;
            };

            if ((mask & Renderer::Graphics::GI_BVH_MISSING_SWRT_NOT_INITIALIZED) != 0u) append("SWRT not initialized");
            if ((mask & Renderer::Graphics::GI_BVH_MISSING_BVH_NODES) != 0u) append("bvhNodes");
            if ((mask & Renderer::Graphics::GI_BVH_MISSING_TRIANGLES) != 0u) append("triangles");
            if ((mask & Renderer::Graphics::GI_BVH_MISSING_MESH_INFO) != 0u) append("meshInfo");
            if ((mask & Renderer::Graphics::GI_BVH_MISSING_INSTANCES) != 0u) append("instances");
            if ((mask & Renderer::Graphics::GI_BVH_MISSING_TLAS_NODES) != 0u) append("tlasNodes");
            if ((mask & Renderer::Graphics::GI_BVH_MISSING_MATERIALS) != 0u) append("materials");
            return result;
        }
    }

    GlobalIlluminationSystem::GlobalIlluminationSystem(RayTracingSystem& rayTracing)
        : m_rayTracing(rayTracing)
    {
    }

    // Here, where GpuSurfaceCacheSunLighter is complete.
    GlobalIlluminationSystem::~GlobalIlluminationSystem() = default;

    void GlobalIlluminationSystem::RefreshBakeStatus(GIBakeState state, uint32_t bvhMissingMask)
    {
        const uint32_t total = m_probeGrid.GetTotalProbeCount();
        const uint32_t completed = m_probeGrid.GetBakedProbeCount();
        const uint32_t probesPerStep = IrradianceProbeGrid::GetProbesPerBakeStep();
        const uint32_t remaining = (total > completed) ? (total - completed) : 0u;

        m_bakeStatus.state = state;
        m_bakeStatus.requested = m_bakeRequested;
        m_bakeStatus.progress = (total > 0u)
            ? std::min(1.0f, static_cast<float>(completed) / static_cast<float>(total))
            : 0.0f;
        m_bakeStatus.completedProbes = completed;
        m_bakeStatus.totalProbes = total;
        m_bakeStatus.probesPerStep = probesPerStep;
        m_bakeStatus.estimatedFramesRemaining = (probesPerStep > 0u)
            ? ((remaining + probesPerStep - 1u) / probesPerStep)
            : 0u;
        m_bakeStatus.bvhMissingMask = (state == GIBakeState::WaitingForBvh)
            ? bvhMissingMask
            : 0u;
        m_bakeStatus.sceneInstances = static_cast<uint32_t>(m_rayTracing.Scene().instances.size());
        m_bakeStatus.sceneTriangles = m_rayTracing.Scene().TriangleCount();
        m_bakeStatus.sceneGeometryVersion = m_rayTracing.Scene().geometryVersion;
        m_bakeStatus.sceneMaterialVersion = m_rayTracing.Scene().materialVersion;
        m_bakeStatus.sceneInstanceVersion = m_rayTracing.Scene().instanceVersion;

        if (state == GIBakeState::WaitingForProbeGrid ||
            state == GIBakeState::WaitingForBvh) {
            ++m_bakeStatus.stalledFrames;
        } else {
            m_bakeStatus.stalledFrames = 0u;
        }
    }

    void GlobalIlluminationSystem::SetBakePhase(const char* phase)
    {
        std::snprintf(m_bakeStatus.currentPhase,
                      sizeof(m_bakeStatus.currentPhase),
                      "%s",
                      phase ? phase : "");
    }

    void GlobalIlluminationSystem::AddBakeLog(const char* phase, const char* format, ...)
    {
        GIBakeStatus::LogEntry entry{};
        entry.sequence = ++m_bakeLogSequence;
        entry.bakeFrame = m_bakeFrameIndex;
        entry.state = m_bakeStatus.state;
        std::snprintf(entry.phase, sizeof(entry.phase), "%s", phase ? phase : "");

        va_list args;
        va_start(args, format);
        std::vsnprintf(entry.message, sizeof(entry.message), format ? format : "", args);
        va_end(args);

        if (m_bakeStatus.logCount < GIBakeStatus::kLogCapacity) {
            m_bakeStatus.logEntries[m_bakeStatus.logCount++] = entry;
            return;
        }

        for (uint32_t i = 1u; i < GIBakeStatus::kLogCapacity; ++i) {
            m_bakeStatus.logEntries[i - 1u] = m_bakeStatus.logEntries[i];
        }
        m_bakeStatus.logEntries[GIBakeStatus::kLogCapacity - 1u] = entry;
    }

    GlobalIlluminationSystem::GIBakeStatus GlobalIlluminationSystem::GetBakeStatus() const
    {
        GIBakeStatus status = m_bakeStatus;
        const uint32_t total = m_probeGrid.GetTotalProbeCount();
        const uint32_t completed = m_probeGrid.GetBakedProbeCount();
        const uint32_t probesPerStep = IrradianceProbeGrid::GetProbesPerBakeStep();
        const uint32_t remaining = (total > completed) ? (total - completed) : 0u;

        status.requested = m_bakeRequested;
        status.progress = (total > 0u)
            ? std::min(1.0f, static_cast<float>(completed) / static_cast<float>(total))
            : 0.0f;
        status.completedProbes = completed;
        status.totalProbes = total;
        status.probesPerStep = probesPerStep;
        status.estimatedFramesRemaining = (probesPerStep > 0u)
            ? ((remaining + probesPerStep - 1u) / probesPerStep)
            : 0u;
        status.sceneInstances = static_cast<uint32_t>(m_rayTracing.Scene().instances.size());
        status.sceneTriangles = m_rayTracing.Scene().TriangleCount();
        status.sceneGeometryVersion = m_rayTracing.Scene().geometryVersion;
        status.sceneMaterialVersion = m_rayTracing.Scene().materialVersion;
        status.sceneInstanceVersion = m_rayTracing.Scene().instanceVersion;
        if (!m_bakeRequested && m_probeGrid.IsBaked()) {
            status.state = GIBakeState::Completed;
        } else if (!m_bakeRequested && status.state != GIBakeState::Failed) {
            status.state = GIBakeState::Idle;
        }

        return status;
    }

    void GlobalIlluminationSystem::RequestBake()
    {
        m_probeGrid.ResetBakeState();
        m_bakeFrameIndex = 0u;
        m_bakeJitterPass = 0u;
        m_bakePass = 0u;
        m_relocatePass = 0u;
        m_bakeRelocationPasses = m_relocationPasses;
        m_lastLoggedMissingMask = 0xFFFFFFFFu;
        m_lastLoggedCompletedProbes = 0xFFFFFFFFu;
        SetBakePhase("Request queued");
        m_bakeRequested = true;
        m_probeGrid.SetExplicitBakeActive(true);
        AddBakeLog("Request", "Bake requested. scene=%u instances / %u triangles",
                   static_cast<uint32_t>(m_rayTracing.Scene().instances.size()),
                   m_rayTracing.Scene().TriangleCount());
        RefreshBakeStatus(m_probeGrid.IsInitialized()
            ? GIBakeState::Baking
            : GIBakeState::WaitingForProbeGrid);
    }

    void GlobalIlluminationSystem::ResetAndRebake()
    {
        m_probeGrid.ResetBakeState();
        m_bakeFrameIndex   = 0u;
        m_bakeJitterPass   = 0u;
        m_bakePass         = 0u;
        m_relocatePass     = 0u;
        m_bakeRelocationPasses = m_relocationPasses;
        m_lastLoggedMissingMask = 0xFFFFFFFFu;
        m_lastLoggedCompletedProbes = 0xFFFFFFFFu;
        // Do not reallocate the probe buffer here. The current frame may already
        // have recorded lighting commands that read the existing buffer.
        m_bakeClearPending = false;
        m_bakeRequested    = true;
        m_probeGrid.SetExplicitBakeActive(true);
        SetBakePhase("Rebuild queued");
        AddBakeLog("Request", "Rebuild queued. scene=%u instances / %u triangles, versions=%llu/%llu/%llu",
                   static_cast<uint32_t>(m_rayTracing.Scene().instances.size()),
                   m_rayTracing.Scene().TriangleCount(),
                   static_cast<unsigned long long>(m_rayTracing.Scene().geometryVersion),
                   static_cast<unsigned long long>(m_rayTracing.Scene().materialVersion),
                   static_cast<unsigned long long>(m_rayTracing.Scene().instanceVersion));
        RefreshBakeStatus(m_probeGrid.IsInitialized()
            ? GIBakeState::Baking
            : GIBakeState::WaitingForProbeGrid);
    }

    void GlobalIlluminationSystem::CancelBake()
    {
        m_bakeRequested = false;
        SetBakePhase("Canceled");
        AddBakeLog("Cancel", "Bake canceled at %u/%u probes.",
                   m_probeGrid.GetBakedProbeCount(),
                   m_probeGrid.GetTotalProbeCount());
        RefreshBakeStatus(m_probeGrid.HasEverBaked()
            ? GIBakeState::Completed
            : GIBakeState::Idle);
    }

    bool GlobalIlluminationSystem::SaveProbeCache(IRHIDevice* device, const std::string& path, uint64_t stateHash)
    {
        if (!device || path.empty() || !m_probeGrid.IsInitialized() || !m_probeGrid.HasEverBaked()) {
            return false;
        }

        std::vector<uint8_t> probeData;
        if (!m_probeGrid.ExportProbeData(*device, probeData) || probeData.empty()) {
            return false;
        }

        GIProbeCacheFileHeader header{};
        header.headerSize = sizeof(GIProbeCacheFileHeader);
        header.countX = m_probeGrid.GetCountX();
        header.countY = m_probeGrid.GetCountY();
        header.countZ = m_probeGrid.GetCountZ();
        header.origin[0] = m_probeGrid.GetOriginX();
        header.origin[1] = m_probeGrid.GetOriginY();
        header.origin[2] = m_probeGrid.GetOriginZ();
        header.spacing[0] = m_probeGrid.GetSpacingX();
        header.spacing[1] = m_probeGrid.GetSpacingY();
        header.spacing[2] = m_probeGrid.GetSpacingZ();
        header.stateHash = stateHash;
        header.dataSizeBytes = static_cast<uint64_t>(probeData.size());

        // Write to a temporary and rename, matching StaticMeshCache::Save: an interrupted
        // save must never destroy the previously baked cache or leave a half-written file
        // in its place.
        const std::filesystem::path finalPath(path);
        std::error_code ec;
        if (finalPath.has_parent_path()) {
            std::filesystem::create_directories(finalPath.parent_path(), ec);
            if (ec) {
                return false;
            }
        }

        std::filesystem::path tempPath = finalPath;
        tempPath += ".tmp";

        {
            std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
            if (!out.is_open()) {
                return false;
            }

            out.write(reinterpret_cast<const char*>(&header), sizeof(header));
            out.write(reinterpret_cast<const char*>(probeData.data()),
                      static_cast<std::streamsize>(probeData.size()));
            // Flush explicitly: a failure inside the destructor's flush would otherwise go
            // unnoticed and rename a short cache into place.
            out.flush();
            if (!out.good()) {
                out.close();
                std::error_code cleanupEc;
                std::filesystem::remove(tempPath, cleanupEc);
                return false;
            }
        }

        ec.clear();
        std::filesystem::remove(finalPath, ec);
        ec.clear();
        std::filesystem::rename(tempPath, finalPath, ec);
        if (ec) {
            std::error_code cleanupEc;
            std::filesystem::remove(tempPath, cleanupEc);
            return false;
        }
        return true;
    }

    bool GlobalIlluminationSystem::LoadProbeCache(IRHIDevice* device, const std::string& path, uint64_t stateHash)
    {
        if (!device || path.empty() || !m_probeGrid.IsInitialized()) {
            return false;
        }

        std::ifstream in(path, std::ios::binary);
        if (!in.is_open()) {
            return false;
        }

        GIProbeCacheFileHeader header{};
        in.read(reinterpret_cast<char*>(&header), sizeof(header));
        if (!in.good() ||
            header.magic != kGIProbeCacheMagic ||
            header.version != kGIProbeCacheVersion ||
            header.headerSize != sizeof(GIProbeCacheFileHeader) ||
            header.coeffCount != kGIProbeCacheCoeffCount ||
            header.stateHash != stateHash ||
            header.countX != m_probeGrid.GetCountX() ||
            header.countY != m_probeGrid.GetCountY() ||
            header.countZ != m_probeGrid.GetCountZ() ||
            !NearlyEqual(header.origin[0], m_probeGrid.GetOriginX()) ||
            !NearlyEqual(header.origin[1], m_probeGrid.GetOriginY()) ||
            !NearlyEqual(header.origin[2], m_probeGrid.GetOriginZ()) ||
            !NearlyEqual(header.spacing[0], m_probeGrid.GetSpacingX()) ||
            !NearlyEqual(header.spacing[1], m_probeGrid.GetSpacingY()) ||
            !NearlyEqual(header.spacing[2], m_probeGrid.GetSpacingZ()) ||
            header.dataSizeBytes != m_probeGrid.GetProbeDataSizeBytes()) {
            return false;
        }

        std::vector<uint8_t> probeData(static_cast<size_t>(header.dataSizeBytes));
        in.read(reinterpret_cast<char*>(probeData.data()),
                static_cast<std::streamsize>(probeData.size()));
        if (!in.good()) {
            return false;
        }

        if (!m_probeGrid.ImportProbeData(*device, probeData.data(), header.dataSizeBytes)) {
            return false;
        }

        m_bakeRequested = false;
        m_bakeFrameIndex = 0u;
        m_bakeJitterPass = 0u;
        m_bakePass = 0u;
        m_relocatePass = 0u;
        SetBakePhase("Loaded GI probe cache");
        RefreshBakeStatus(GIBakeState::Completed);
        AddBakeLog("Cache", "Loaded GI probe cache. probes=%u/%u",
                   m_probeGrid.GetBakedProbeCount(),
                   m_probeGrid.GetTotalProbeCount());
        return true;
    }

    void GlobalIlluminationSystem::FitProbeGridToScene(IRHIDevice* device,
                                                       float bMinX, float bMinY, float bMinZ,
                                                       float bMaxX, float bMaxY, float bMaxZ,
                                                       float margin)
    {
        m_probeGrid.FitToSceneBounds(bMinX, bMinY, bMinZ, bMaxX, bMaxY, bMaxZ, margin);
        ReallocProbeLayout(device);
        RefreshBakeStatus(m_bakeRequested
            ? GIBakeState::Baking
            : GIBakeState::Idle);
    }

    void GlobalIlluminationSystem::ReallocProbeLayout(IRHIDevice* device)
    {
        if (m_sparseProbes) {
            const auto start = std::chrono::steady_clock::now();
            m_probeGrid.SetProbeMask(BuildGeometryProbeMask(m_rayTracing.Scene(), m_probeGrid));
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            AddBakeLog("ProbeMask", "kept %u of %u grid probes (%.1f ms)",
                       m_probeGrid.GetTotalProbeCount(), m_probeGrid.GetGridProbeCount(), ms);
            char line[128];
            std::snprintf(line, sizeof(line), "[GI] probe mask: kept %u of %u grid probes (%.1f ms)\n",
                          m_probeGrid.GetTotalProbeCount(), m_probeGrid.GetGridProbeCount(), ms);
            DebugLog(line);
        } else {
            m_probeGrid.SetProbeMask({});
        }
        if (m_probeGrid.IsInitialized() && device) {
            if (!m_probeGrid.ReallocAndClearProbeBuffer(*device)) {
                // UpdateProbes retries the allocation (the capacity no longer matches) and fails the bake if it can't.
                AddBakeLog("ProbeMask", "probe buffer reallocation failed");
                DebugLog("[GI] probe mask: probe buffer reallocation failed\n");
            }
        } else {
            m_probeGrid.ResetBakeState();
        }
    }

    void GlobalIlluminationSystem::SetSparseProbes(IRHIDevice* device, bool enabled)
    {
        m_sparseProbes = enabled;
        ReallocProbeLayout(device);
        ResetAndRebake();
    }

    bool GlobalIlluminationSystem::GetSceneWorldBounds(float outMin[3], float outMax[3]) const
    {
        if (m_rayTracing.Scene().instances.empty()) {
            return false;
        }

        float minB[3] = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };
        float maxB[3] = { -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max() };
        for (const auto& instance : m_rayTracing.Scene().instances) {
            for (int axis = 0; axis < 3; ++axis) {
                minB[axis] = std::min(minB[axis], instance.worldBoundsMin[axis]);
                maxB[axis] = std::max(maxB[axis], instance.worldBoundsMax[axis]);
            }
        }

        if (minB[0] > maxB[0] || minB[1] > maxB[1] || minB[2] > maxB[2]) {
            return false;
        }

        outMin[0] = minB[0]; outMin[1] = minB[1]; outMin[2] = minB[2];
        outMax[0] = maxB[0]; outMax[1] = maxB[1]; outMax[2] = maxB[2];
        return true;
    }

    bool GlobalIlluminationSystem::FitProbeGridToSceneAuto(IRHIDevice* device, float margin, std::uint32_t probeBudget)
    {
        float sceneMin[3];
        float sceneMax[3];
        if (!GetSceneWorldBounds(sceneMin, sceneMax)) {
            return false;
        }

        m_probeGrid.FitToSceneBoundsWithBudget(sceneMin[0], sceneMin[1], sceneMin[2],
                                                sceneMax[0], sceneMax[1], sceneMax[2],
                                                margin, probeBudget);
        ReallocProbeLayout(device);
        RefreshBakeStatus(m_bakeRequested
            ? GIBakeState::Baking
            : GIBakeState::Idle);
        return true;
    }

    float GlobalIlluminationSystem::SetProbeGridSpacingInBox(IRHIDevice* device, float targetSpacing, const float boxMin[3],
                                                         const float boxMax[3], float margin, std::uint32_t probeBudget)
    {
        const float requested = (targetSpacing > 0.01f) ? targetSpacing : 0.01f;
        m_probeGrid.SetGridSpacing(requested, requested, requested);
        m_probeGrid.FitToSceneBoundsWithBudget(boxMin[0], boxMin[1], boxMin[2],
                                               boxMax[0], boxMax[1], boxMax[2], margin, probeBudget);
        ReallocProbeLayout(device);
        ResetAndRebake();
        return m_probeGrid.GetSpacingX();
    }

    float GlobalIlluminationSystem::SetProbeGridSpacing(IRHIDevice* device, float targetSpacing, std::uint32_t probeBudget)
    {
        // A zero or negative spacing would divide by zero when the grid counts are derived.
        const float requested = (targetSpacing > 0.01f) ? targetSpacing : 0.01f;
        m_probeGrid.SetGridSpacing(requested, requested, requested);

        // Reuses the existing fit path, which also reallocates and clears the probe buffer.
        // With the base spacing already set, the budget can only coarsen from here.
        if (!FitProbeGridToSceneAuto(device, 2.0f, probeBudget)) {
            // No scene bounds yet: the spacing is stored and will take effect at the next fit.
            return m_probeGrid.GetSpacingX();
        }

        // The old probe data describes a different grid, so it cannot be reused.
        ResetAndRebake();
        return m_probeGrid.GetSpacingX();
    }

    void GlobalIlluminationSystem::StepBake(const BakeStepInputs& inputs, const LightSystem& lights, IRHIDevice* device, CommandList* cmdList)
    {
        // GI probe bake in Raster mode (or explicit bake request in any mode).
        if (m_bakeRequested) {
            if (!inputs.giReady || !m_probeGrid.IsInitialized()) {
                SetBakePhase("Render tail: waiting for probe grid");
                if (m_bakeStatus.stalledFrames == 0u ||
                    ((m_bakeStatus.stalledFrames + 1u) % 60u) == 0u) {
                    AddBakeLog("ProbeGrid", "Waiting for GI probe grid initialization. stalledFrames=%u",
                               m_bakeStatus.stalledFrames + 1u);
                }
                RefreshBakeStatus(GIBakeState::WaitingForProbeGrid);
            } else if (m_probeGrid.IsBaked()) {
                if (m_continuousMode) {
                    const uint32_t total = m_probeGrid.GetTotalProbeCount();
                    m_probeGrid.ResetBakeState();
                    m_probeGrid.FlushGridCB();
                    SetBakePhase("Render tail: continuous refresh");
                    RefreshBakeStatus(GIBakeState::Continuous);
                    AddBakeLog("Continuous", "Full pass complete (%u probes); restarting for continuous refresh.", total);
                } else {
                    m_bakeRequested = false;
                    SetBakePhase("Render tail: completed");
                    m_probeGrid.FlushGridCB();
                    RefreshBakeStatus(GIBakeState::Completed);
                    AddBakeLog("Completed", "Bake already completed before dispatch. probes=%u/%u",
                               m_probeGrid.GetBakedProbeCount(),
                               m_probeGrid.GetTotalProbeCount());
                }
            } else {
                if (m_bakeClearPending) {
                    m_bakeClearPending = false;
                }

                if (m_bakeRequested) {
                    SetBakePhase("Render tail: updating SWRT BVH");
                    if (m_bakeFrameIndex == 0u && m_probeGrid.GetBakedProbeCount() == 0u) {
                        AddBakeLog("BVH Update", "Begin SWRT BVH update. scene=%u instances / %u triangles, versions=%llu/%llu/%llu",
                                   static_cast<uint32_t>(m_rayTracing.Scene().instances.size()),
                                   m_rayTracing.Scene().TriangleCount(),
                                   static_cast<unsigned long long>(m_rayTracing.Scene().geometryVersion),
                                   static_cast<unsigned long long>(m_rayTracing.Scene().materialVersion),
                                   static_cast<unsigned long long>(m_rayTracing.Scene().instanceVersion));
                    }
                    const bool swrtReadyForBvhUpdate = inputs.swrtReady;
                    if (swrtReadyForBvhUpdate) {
                        m_rayTracing.SoftwareTracer().UpdateScene(m_rayTracing.Scene(), *device, *cmdList);
                    }
                    const auto bvhAddrs = swrtReadyForBvhUpdate
                        ? m_rayTracing.SoftwareTracer().GetBvhGpuAddresses()
                        : GpuSoftwareRayTracer::BvhGpuAddresses{};
                    if (bvhAddrs.valid) {
                        SetBakePhase("Render tail: dispatching GI probes");
                        const auto& bvhDiag = m_rayTracing.SoftwareTracer().GetBvhBuildDiagnostics();
                        if (m_lastLoggedMissingMask != 0u) {
                            AddBakeLog("BVH Ready", "SWRT BVH buffers ready. phase=%s, scene=%u instances / %u triangles, meshBVH=%u, tlasNodes=%u",
                                       bvhDiag.lastPhase,
                                       static_cast<uint32_t>(m_rayTracing.Scene().instances.size()),
                                       m_rayTracing.Scene().TriangleCount(),
                                       bvhDiag.meshBvhCount,
                                       bvhDiag.tlasNodeCount);
                        }
                        m_lastLoggedMissingMask = 0u;
                        const auto dirLight = lights.GetDirectionalLightSettings();
                        float fwd[3];
                        Math::DirectionFromYawPitch(dirLight.yaw, dirLight.pitch, fwd);
                        IrradianceProbeGrid::UpdateDesc giDesc{};
                        giDesc.dirLightDir[0]     = -fwd[0];
                        giDesc.dirLightDir[1]     = -fwd[1];
                        giDesc.dirLightDir[2]     = -fwd[2];
                        giDesc.dirLightIntensity  = dirLight.intensity;
                        // Probe rays evaluate point/spot lights too, so indirect light
                        // picks up local sources instead of only the sun. Null here means
                        // zero lights, which is exactly the previous behaviour.
                        giDesc.pointLights        = &lights.GetPointLights();
                        giDesc.spotLights         = &lights.GetSpotLights();
                        giDesc.dirLightColor[0]   = dirLight.color[0];
                        giDesc.dirLightColor[1]   = dirLight.color[1];
                        giDesc.dirLightColor[2]   = dirLight.color[2];
                        lights.GetSkyAmbientFlatColor(giDesc.ambientColor);
                        giDesc.ambientIntensity   = 1.0f;
                        giDesc.skyRadianceScale   = inputs.skyRadianceScale;
                        giDesc.shadowBias         = 0.005f;
                        giDesc.punctualLightFalloff = inputs.punctualLightFalloff;
                        giDesc.blendWithHistory   = m_continuousMode && m_probeGrid.HasEverBaked();
                        giDesc.bounceGain         = m_bounceGain;
                        giDesc.backfaceMode       = m_backfaceMode;
                        // Visibility moments describe geometry: a new bake starts them over, its
                        // bounce passes keep adding rays, continuous refreshes blend at the EMA alpha.
                        // Probe relocation passes come first and only move probes; the first of them,
                        // or the first bake pass when relocation is off, puts the probes back on the grid.
                        const bool newBake = m_bakePass == 0u && !giDesc.blendWithHistory;
                        giDesc.relocatePass       = newBake && m_relocatePass < m_bakeRelocationPasses;
                        giDesc.resetProbeOffset   = newBake && m_relocatePass == 0u;
                        giDesc.resetVisibility    = newBake && !giDesc.relocatePass;
                        // The ray jitter advances once per finished bake pass, not per dispatch: a probe's
                        // dispatch frame depends on how many probes come before it, so a per-dispatch seed
                        // gave the sparse and the dense layout different rays (todo111: start view 12 %
                        // apart). Relocation passes do not advance it, so the bake passes trace the same
                        // rays with relocation on or off (an A/B differs by the probe offsets only).
                        giDesc.frameIndex         = m_bakeJitterPass;
                        if (!giDesc.relocatePass) {
                            ++m_bakeFrameIndex;
                        }

                        const uint32_t beforeProbes = m_probeGrid.GetBakedProbeCount();
                        if (!m_probeGrid.UpdateProbes(giDesc, bvhAddrs, *device, *cmdList)) {
                            m_bakeRequested = false;
                            SetBakePhase("Render tail: probe dispatch failed");
                            RefreshBakeStatus(GIBakeState::Failed);
                            AddBakeLog("ProbeDispatch", "UpdateProbes failed after BVH was ready. probes=%u/%u",
                                       beforeProbes,
                                       m_probeGrid.GetTotalProbeCount());
                        } else if (m_probeGrid.IsBaked()) {
                            if (!giDesc.relocatePass) {
                                ++m_bakeJitterPass;
                            }
                            if (giDesc.relocatePass) {
                                ++m_relocatePass;
                                m_probeGrid.ResetBakeState();
                                SetBakePhase("Render tail: probe relocation");
                                RefreshBakeStatus(GIBakeState::Baking);
                                AddBakeLog("Relocate", "Relocation pass %u/%u complete.",
                                           m_relocatePass, m_bakeRelocationPasses);
                            } else if (m_continuousMode) {
                                const uint32_t total = m_probeGrid.GetTotalProbeCount();
                                m_probeGrid.ResetBakeState();
                                SetBakePhase("Render tail: continuous refresh");
                                RefreshBakeStatus(GIBakeState::Continuous);
                                AddBakeLog("Continuous", "Full pass complete (%u probes); restarting for continuous refresh.", total);
                            } else if (m_bounceGain > 0.0f && ++m_bakePass < m_bouncePasses) {
                                // Multi-bounce: the next full pass reads this one's probes at
                                // every ray hit, adding one more bounce. Overwrites (no EMA).
                                m_probeGrid.ResetBakeState();
                                SetBakePhase("Render tail: next bounce pass");
                                RefreshBakeStatus(GIBakeState::Baking);
                                AddBakeLog("Bounce", "Pass %u/%u complete; next pass adds a bounce.",
                                           m_bakePass, m_bouncePasses);
                            } else {
                                m_bakeRequested = false;
                                SetBakePhase("Render tail: completed");
                                RefreshBakeStatus(GIBakeState::Completed);
                                AddBakeLog("Completed", "Final probe dispatch succeeded. probes=%u/%u",
                                           m_probeGrid.GetBakedProbeCount(),
                                           m_probeGrid.GetTotalProbeCount());
                            }
                        } else {
                            const uint32_t afterProbes = m_probeGrid.GetBakedProbeCount();
                            if (afterProbes != m_lastLoggedCompletedProbes) {
                                AddBakeLog("ProbeDispatch", "Dispatched probes %u-%u. progress=%u/%u",
                                           beforeProbes,
                                           afterProbes > 0u ? afterProbes - 1u : 0u,
                                           afterProbes,
                                           m_probeGrid.GetTotalProbeCount());
                                m_lastLoggedCompletedProbes = afterProbes;

                                if (afterProbes == 0u && !m_probeGrid.GetLastPipelineError().empty()) {
                                    AddBakeLog("PipelineError", "%s",
                                               m_probeGrid.GetLastPipelineError().c_str());
                                }
                            }
                            RefreshBakeStatus(GIBakeState::Baking);
                        }
                    } else {
                        SetBakePhase("Render tail: waiting for SWRT BVH");
                        const auto& bvhDiag = m_rayTracing.SoftwareTracer().GetBvhBuildDiagnostics();
                        const std::string missing = FormatGIBvhMissingMask(bvhAddrs.missingMask);
                        if (bvhAddrs.missingMask & Renderer::Graphics::GI_BVH_MISSING_SWRT_NOT_INITIALIZED) {
                            m_bakeRequested = false;
                            SetBakePhase("Render tail: SWRT unavailable");
                            RefreshBakeStatus(GIBakeState::Failed);
                            AddBakeLog("BVH Failed", "SWRT is not initialized; BakeGI cannot build BVH.");
                        } else {
                            const bool shouldLogWait =
                                bvhAddrs.missingMask != m_lastLoggedMissingMask ||
                                m_bakeStatus.stalledFrames == 0u ||
                                ((m_bakeStatus.stalledFrames + 1u) % 60u) == 0u;
                            if (shouldLogWait) {
                                AddBakeLog("WaitingForBvh", "Retrying SWRT BVH upload; missing=%s, phase=%s, lastFailure=%s, stalledFrames=%u, scene=%u instances / %u triangles",
                                           missing.c_str(),
                                           bvhDiag.lastPhase,
                                           bvhDiag.lastFailure[0] ? bvhDiag.lastFailure : "none",
                                           m_bakeStatus.stalledFrames + 1u,
                                           static_cast<uint32_t>(m_rayTracing.Scene().instances.size()),
                                           m_rayTracing.Scene().TriangleCount());
                                m_lastLoggedMissingMask = bvhAddrs.missingMask;
                            }
                            RefreshBakeStatus(GIBakeState::WaitingForBvh, bvhAddrs.missingMask);
                        }
                    }
                }
            }
        }
        // Hand the probe dispatches back to the SWRT executor's implicit bake once this one
        // finished or was canceled.
        m_probeGrid.SetExplicitBakeActive(m_bakeRequested);
    }
}
