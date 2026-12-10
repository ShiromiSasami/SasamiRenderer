#pragma once

#include "Renderer/Voxel/CpuSurfaceVoxelizer.h"
#include "Renderer/Voxel/DrawItemSnapshot.h"
#include "Renderer/Voxel/OccupancyBitGrid.h"
#include "Renderer/Voxel/SignedDistanceGrid.h"
#include "Renderer/Voxel/VoxelRegion.h"
#include "Renderer/Voxel/WorldTriangleGather.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

import Sasami.Common;

namespace SasamiEngine::inline Renderer::Voxel
{
    // Which chunks Tick keeps around the camera.
    enum class VoxelChunkSelection : uint8_t
    {
        Cube,   // every chunk within loadRadius (Chebyshev) of the camera chunk: (2R+1)^3
        Pair,   // per axis the two chunks whose shared face is nearest the camera: 2x2x2 (stage 2b)
    };

    struct VoxelChunkStreamerSettings
    {
        float voxelSize = 0.5f;          // world units per voxel
        uint32_t chunkVoxels = 32;       // C: a chunk is C^3 voxels (edge chunks are clamped to the grid)
        uint32_t loadRadius = 3;         // chunks within this Chebyshev chunk distance of the camera are loaded
        uint32_t unloadSlack = 1;        // unloaded once farther than loadRadius + unloadSlack (hysteresis)
        VoxelChunkSelection selection = VoxelChunkSelection::Cube;
        // Pair only (loadRadius and unloadSlack are ignored). The pair of an axis is kept while the
        // camera stays within pairHysteresis chunks past the pair's middle half ([lo+0.5-h, lo+1.5+h]
        // in chunk units); clamped to [0, 0.45], so the camera is always inside the pair.
        float pairHysteresis = 0.25f;
        // Pair only: once the camera is in the half of the pair it is moving toward, the next chunk
        // layer on that side is loaded too (after the pair itself) and kept, so the switch finds it ready.
        bool pairPrefetch = true;
        uint32_t maxJobsInFlight = 2;    // concurrent background voxelization jobs
        uint32_t padVoxels = 1;          // margin around the scene bounds when the anchor grid is built
        uint32_t sdfApronVoxels = 0;     // A > 0: each chunk also gets an SDF clamped to +-(A - 0.5) voxels (stage 2)
        // When set, the anchor grid also covers this world box (union with the scene bounds), so a window
        // around a camera away from the geometry still exists, empty. Start then works without triangles.
        bool hasExtraBounds = false;
        float extraBoundsMin[3] = { 0.0f, 0.0f, 0.0f };
        float extraBoundsMax[3] = { 0.0f, 0.0f, 0.0f };
    };

    enum class VoxelChunkState : uint8_t
    {
        Loading,
        Loaded,
    };

    // One triangle's padded voxel box (inclusive), kept so the job gather does not recompute it.
    struct VoxelTriangleBox
    {
        uint16_t min[3] = {};
        uint16_t max[3] = {};
    };

    struct VoxelChunkStreamerStats
    {
        uint32_t chunkCountX = 0, chunkCountY = 0, chunkCountZ = 0;
        uint32_t loaded = 0;             // chunks resident now
        uint32_t loading = 0;            // jobs in flight
        uint32_t wanted = 0;             // chunks of the window box at the last Tick (cube: loadRadius, pair: 2x2x2)
        uint32_t wantedLoaded = 0;       // of those, Loaded now
        uint32_t reserved = 0;           // pair prefetch chunks outside the window box at the last Tick
        uint32_t windowLo[3] = { 0, 0, 0 };   // window box in chunks, inclusive (clamped to the chunk range)
        uint32_t windowHi[3] = { 0, 0, 0 };
        uint64_t loadsCompleted = 0;     // cumulative
        uint64_t unloadsCompleted = 0;   // cumulative
        uint64_t discardedResults = 0;   // jobs that finished after their chunk was dropped
        uint64_t residentBytes = 0;      // occupancy + SDF bytes over loaded chunks
        uint64_t residentSdfBytes = 0;   // the SDF part of residentBytes
        double lastJobMs = 0.0;          // wall time of the last finished job (on its worker)
        double maxJobMs = 0.0;
        // Cumulative over loadsCompleted (PerfLab 5c): gather runs on the Tick thread, the rest on the job.
        double sumGatherMs = 0.0;        // GatherRegionTriangles inside the jobs (filter + sort)
        double sumVoxelizeMs = 0.0;      // VoxelizeChunk of the chunk (plus apron)
        double sumSdfMs = 0.0;           // BuildChunkSignedDistance (EDT + core copy), 0 when sdfApronVoxels = 0
        double sumJobMs = 0.0;
        uint64_t sumJobTriangles = 0;    // triangles handed to the jobs (a triangle counts once per job)
        uint64_t sumRegionVoxels = 0;    // voxels of the voxelized regions (chunk plus apron)
        uint64_t triangles = 0;          // in the shared soup (scene mode: of the opaque items at Start)
        // Scene mode (Start from draw items) only.
        uint32_t sceneItems = 0;         // opaque items with bounds at Start
        double sumKickGatherMs = 0.0;    // main-thread item gathers at kick time (counted when kicked)
        uint64_t sumKickItems = 0;       // items gathered at kick time
        uint32_t lastMovedItems = 0;     // items whose model or bounds changed at the last Tick that saw a change
        uint64_t movedTicks = 0;         // Ticks that saw moved items
        uint64_t structuralChanges = 0;  // Ticks whose item list could not be matched (every chunk reloaded)
        uint64_t invalidatedChunks = 0;  // chunks marked for reload by moved items or structural changes
        uint32_t reloading = 0;          // Loaded chunks whose grid is outdated (reload queued or in flight)
        int32_t cameraChunk[3] = { 0, 0, 0 };
    };

    // Camera-centred chunk streaming of surface occupancy (stage 1 of the 6b camera window).
    // Start() gathers the opaque scene triangles once into an immutable soup, fixes an anchor grid
    // (origin = scene min floored to voxelSize minus padVoxels, tight dims; edge chunks are clamped) and buckets the triangles
    // per chunk. Tick() loads the chunks within loadRadius of the camera, nearest first, on the
    // JobSystem (each job runs VoxelizeSurfaceRegion on its own chunk's triangles), and unloads the
    // ones past loadRadius + unloadSlack. Chunks use the anchor grid's global voxel placement, so
    // the union of all chunks equals a full VoxelizeSurface of the same desc bit for bit.
    // With sdfApronVoxels = A > 0 a job voxelizes the chunk plus an A-voxel apron and keeps the
    // chunk's SDF clamped to +-(A - 0.5) (ChunkSignedDistance.h); that equals the clamped SDF of
    // the whole anchor grid bit for bit.
    // selection = Pair keeps 8 chunks instead of 27 (radius 1): see VoxelChunkSelection and the pair*
    // settings. The window box (Stats().windowLo/Hi) is what AssembleStreamedVoxelWindowBox copies.
    // Scene mode (Start from draw items, S3): no soup is kept. The anchor grid comes from the opaque
    // items' world AABBs, and each load gathers on the main thread only the items whose AABB comes
    // within two voxels of the chunk plus apron (the same per-item transform as a full gather, so the
    // result stays bit-identical). Tick with the draw items compares them with the list seen last
    // (DrawItemSnapshot): chunks whose region (with apron) touches a moved item's old or new AABB
    // are reloaded, an unmatched list reloads every chunk. A reloaded chunk keeps its old grid and
    // stays Loaded until the new result lands. The anchor grid is not refitted: geometry moved past
    // it is clipped. Vertex-animated (dynamicVertices) items are not tracked.
    // Main thread only; workers write only into their own job record.
    class VoxelChunkStreamer
    {
    public:
        VoxelChunkStreamer();
        ~VoxelChunkStreamer();
        VoxelChunkStreamer(const VoxelChunkStreamer&) = delete;
        VoxelChunkStreamer& operator=(const VoxelChunkStreamer&) = delete;

        // Scene mode: builds the anchor grid from the opaque items' bounds and remembers the item list;
        // triangles are gathered per chunk load. Drops any previous state (waits for its jobs).
        bool Start(const std::vector<SceneSubmitter::DrawItem>& drawItems, const std::vector<Mesh>& meshes,
                   const VoxelChunkStreamerSettings& settings, std::string& outError);
        // Same as Start, from an already gathered soup (selftest / perf cases).
        bool StartFromSoup(std::shared_ptr<const WorldTriangleSoup> soup, const VoxelChunkStreamerSettings& settings,
                           std::string& outError);
        // Waits for in-flight jobs, then frees everything.
        void Stop();
        bool IsRunning() const { return m_running; }

        // Collects finished jobs, unloads far chunks, kicks loads for near ones. Soup mode only; in
        // scene mode it kicks no load (use the overload below).
        void Tick(const float cameraPosition[3]);
        // Scene mode: also reloads chunks touched by items moved since the last Tick, and gathers
        // the triangles of each new load from these lists (the ones Start saw, as they are now).
        void Tick(const float cameraPosition[3], const std::vector<SceneSubmitter::DrawItem>& drawItems,
                  const std::vector<Mesh>& meshes);
        bool IsSceneMode() const { return m_sceneMode; }
        // Blocks until no job is in flight and collects them (selftest / shutdown).
        void WaitIdle();

        const VoxelGridDesc& AnchorDesc() const { return m_desc; }
        const VoxelChunkStreamerSettings& Settings() const { return m_settings; }
        const VoxelChunkStreamerStats& Stats() const { return m_stats; }

        // Voxel region of chunk (cx, cy, cz) in the anchor grid; empty when out of range.
        VoxelRegion ChunkRegion(uint32_t cx, uint32_t cy, uint32_t cz) const;
        // Chunk containing a world point, clamped to the chunk range.
        void WorldToChunk(const float position[3], int32_t outChunk[3]) const;

        struct ChunkView
        {
            uint32_t coord[3];
            VoxelChunkState state;
            const OccupancyBitGrid* grid;   // null while Loading
            const SignedDistanceGrid* sdf;  // null while Loading or when sdfApronVoxels == 0
        };
        // Every resident or loading chunk (for drawing / tests).
        void ForEachChunk(const std::function<void(const ChunkView&)>& fn) const;

        // Synchronously voxelizes every chunk and the full anchor grid and compares them.
        // Writes "OK ..." or "ERR ..." to outReport. Expensive; keep the grid small.
        static bool SelfTest(std::string& outReport);

    private:
        struct Chunk;
        struct Job;

        // Pass 6 of SelfTest (VoxelChunkStreamerSceneTest.cpp): scene mode against full grids, before and
        // after moving an item and after adding one. Appends " scene...=" fields; false on a mismatch.
        static bool SceneSelfTest(std::string& outFields);

        void TickImpl(const float cameraPosition[3], const std::vector<SceneSubmitter::DrawItem>* drawItems,
                      const std::vector<Mesh>* meshes);
        // Scene mode: opaque items (with bounds and a valid mesh) whose AABB comes within two voxels of region.
        void CollectRegionItems(const VoxelRegion& region, const std::vector<SceneSubmitter::DrawItem>& drawItems,
                                const std::vector<Mesh>& meshes, std::vector<uint32_t>& outItems) const;
        // Scene mode: marks the chunks whose expanded region touches the moved items for reload.
        void ApplySceneChanges(const std::vector<SceneSubmitter::DrawItem>& drawItems, const std::vector<Mesh>& meshes);
        void MarkStale(Chunk& chunk);
        // Loaded with no triangles, without a job (the empty grid, and the +limit SDF when sdf is on).
        void SetEmpty(Chunk& chunk);

        uint32_t ChunkKey(uint32_t cx, uint32_t cy, uint32_t cz) const;
        // Chunk region widened by sdfApronVoxels and clamped to the grid.
        VoxelRegion ExpandedChunkRegion(uint32_t cx, uint32_t cy, uint32_t cz) const;
        // Sorted, unique triangles of the chunks overlapping region whose padded AABB touches region.
        // Called from the worker jobs.
        void GatherRegionTriangles(const VoxelRegion& region, std::vector<uint32_t>& outTriangles) const;
        bool RegionHasTriangles(const VoxelRegion& region) const;
        void RefreshResidentStats();
        void CollectFinished();
        // jobSoup: scene mode, the triangles gathered for this load (the job filters them itself);
        // null in soup mode (the job gathers from the buckets of m_soup).
        void KickLoad(uint32_t cx, uint32_t cy, uint32_t cz, std::shared_ptr<const WorldTriangleSoup> jobSoup);
        // Chunks overlapping region, inclusive.
        void ChunkRange(const VoxelRegion& region, uint32_t outLo[3], uint32_t outHi[3]) const;
        // Window box and keep box (window plus prefetch) of this Tick, in chunks, inclusive.
        void SelectCube(const int32_t cam[3], int32_t outLo[3], int32_t outHi[3]) const;
        void SelectPair(const float cameraPosition[3], int32_t outLo[3], int32_t outHi[3], int32_t outKeepLo[3],
                        int32_t outKeepHi[3]);
        static void RunJob(void* userdata);

        VoxelChunkStreamerSettings m_settings{};
        VoxelGridDesc m_desc{};
        uint32_t m_chunkCount[3] = { 0, 0, 0 };
        std::shared_ptr<const WorldTriangleSoup> m_soup;
        std::vector<std::vector<uint32_t>> m_chunkTriangles;   // per chunk key: triangle indices into m_soup
        std::vector<VoxelTriangleBox> m_triangleBoxes;         // per triangle: padded voxel box (empty if dims > 65535)
        std::unordered_map<uint32_t, std::unique_ptr<Chunk>> m_chunks;
        std::vector<std::unique_ptr<Job>> m_jobs;              // in flight
        VoxelChunkStreamerStats m_stats{};
        bool m_running = false;
        bool m_sceneMode = false;
        DrawItemSnapshot m_sceneSnapshot;   // scene mode: the item list at Start / the last Tick that saw a change
        uint64_t m_nextLoadSerial = 0;      // a job's result lands only on a chunk whose grid is older
        // Pair selection state (reset by Start/Stop).
        bool m_pairValid = false;
        int32_t m_pairLo[3] = { 0, 0, 0 };
        double m_lastCameraChunkUnits[3] = { 0.0, 0.0, 0.0 };
        int8_t m_moveDir[3] = { 0, 0, 0 };   // last non-zero motion sign per axis
    };
}
