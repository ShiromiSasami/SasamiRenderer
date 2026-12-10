#include "Renderer/Voxel/VoxelChunkStreamer.h"

#include "Renderer/Voxel/ChunkSignedDistance.h"
#include "Renderer/Voxel/VoxelDistanceTransform.h"

import Sasami.Common;

#include <algorithm>
#include <cstdio>

namespace SasamiEngine::inline Renderer::Voxel
{
    namespace
    {
        Mesh MakeMesh(const std::vector<float>& positions, const std::vector<uint32_t>& indices)
        {
            Mesh mesh;
            mesh.vertices.clear();
            for (size_t i = 0; i + 2 < positions.size(); i += 3)
            {
                auto& v = mesh.vertices.emplace_back();   // value-initialized: normal, colour and uv zero
                v.position[0] = positions[i];
                v.position[1] = positions[i + 1];
                v.position[2] = positions[i + 2];
            }
            mesh.indices = indices;
            return mesh;
        }

        // Row-vector model: uniform scale then translation.
        SceneSubmitter::DrawItem MakeItem(size_t meshIndex, float scale, float tx, float ty, float tz)
        {
            SceneSubmitter::DrawItem item;
            item.meshIndex = meshIndex;
            item.model[0] = item.model[5] = item.model[10] = scale;
            item.model[12] = tx;
            item.model[13] = ty;
            item.model[14] = tz;
            return item;
        }

        // World bounds from the gathered vertices (the renderer transforms the local AABB instead;
        // the streamer's two-voxel margin covers that difference).
        void SetBounds(SceneSubmitter::DrawItem& item, const std::vector<Mesh>& meshes)
        {
            SceneSubmitter::DrawItem opaque = item;
            opaque.transparent = false;
            const WorldTriangleSoup soup = GatherOpaqueWorldTriangles({ opaque }, meshes);
            item.hasWorldBounds = soup.hasBounds;
            for (int a = 0; a < 3; ++a)
            {
                item.worldBoundsMin[a] = soup.boundsMin[a];
                item.worldBoundsMax[a] = soup.boundsMax[a];
            }
        }

        // Every resident chunk (occupancy and clamped SDF) against a full voxelization of the items on
        // the streamer's anchor grid; a missing or not yet Loaded chunk counts as one mismatch.
        uint64_t CompareWithFullGrid(const VoxelChunkStreamer& streamer, const std::vector<SceneSubmitter::DrawItem>& items,
                                     const std::vector<Mesh>& meshes, uint32_t expectedChunks)
        {
            const VoxelGridDesc& desc = streamer.AnchorDesc();
            const WorldTriangleSoup soup = GatherOpaqueWorldTriangles(items, meshes);
            OccupancyBitGrid fullGrid(desc.dimX, desc.dimY, desc.dimZ);
            VoxelizerMeshInput input;
            input.positions = soup.positions.data();
            input.vertexCount = static_cast<uint32_t>(soup.positions.size() / 3);
            input.positionStrideInFloats = 3;
            input.indices = soup.indices.data();
            input.indexCount = static_cast<uint32_t>(soup.indices.size());
            VoxelizeSurface(desc, input, fullGrid);
            SignedDistanceGrid fullSdf;
            BuildSignedDistanceField(fullGrid, fullSdf);
            const float limit = ChunkSdfLimit(streamer.Settings().sdfApronVoxels);

            uint64_t mismatch = 0;
            uint32_t chunks = 0;
            streamer.ForEachChunk([&](const VoxelChunkStreamer::ChunkView& view)
            {
                ++chunks;
                const VoxelRegion region = streamer.ChunkRegion(view.coord[0], view.coord[1], view.coord[2]);
                if (view.grid == nullptr || view.sdf == nullptr)
                {
                    ++mismatch;
                    return;
                }
                for (uint32_t z = 0; z < region.size[2]; ++z)
                {
                    for (uint32_t y = 0; y < region.size[1]; ++y)
                    {
                        for (uint32_t x = 0; x < region.size[0]; ++x)
                        {
                            const uint32_t gx = region.min[0] + x;
                            const uint32_t gy = region.min[1] + y;
                            const uint32_t gz = region.min[2] + z;
                            const float expected = std::clamp(fullSdf.Get(gx, gy, gz), -limit, limit);
                            if (view.grid->Test(x, y, z) != fullGrid.Test(gx, gy, gz) || view.sdf->Get(x, y, z) != expected)
                            {
                                ++mismatch;
                            }
                        }
                    }
                }
            });
            if (chunks != expectedChunks)
            {
                ++mismatch;
            }
            return mismatch;
        }
    }

    bool VoxelChunkStreamer::SceneSelfTest(std::string& outFields)
    {
        std::vector<Mesh> meshes;
        // 0: tilted quad (indexed), 1: small upright quad (indexed), 2: one triangle (not indexed).
        meshes.push_back(MakeMesh({ 0.0f, 0.0f, 0.0f, 4.0f, 2.5f, 0.5f, 4.5f, 3.0f, 4.5f, 0.5f, 0.5f, 4.0f }, { 0, 1, 2, 0, 2, 3 }));
        meshes.push_back(MakeMesh({ 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.2f, 1.0f, 1.2f, 0.2f, 0.0f, 1.2f, 0.0f }, { 0, 1, 2, 0, 2, 3 }));
        meshes.push_back(MakeMesh({ 0.0f, 0.0f, 0.0f, 2.0f, 0.3f, 0.2f, 0.0f, 0.4f, 2.0f }, {}));

        std::vector<SceneSubmitter::DrawItem> items;
        items.push_back(MakeItem(0, 1.0f, 1.0f, 0.5f, 1.0f));
        items.push_back(MakeItem(1, 1.0f, 3.0f, 1.0f, 3.0f));   // the one that moves
        items.push_back(MakeItem(0, 1.0f, 5.0f, 1.0f, 5.0f));   // transparent: never voxelized
        items.back().transparent = true;
        items.push_back(MakeItem(2, 1.5f, 5.0f, 0.3f, 1.0f));
        items.push_back(MakeItem(7, 1.0f, 0.0f, 0.0f, 0.0f));   // mesh index out of range: skipped
        for (SceneSubmitter::DrawItem& item : items)
        {
            if (item.meshIndex < meshes.size())
            {
                SetBounds(item, meshes);
            }
        }

        VoxelChunkStreamerSettings settings;
        settings.voxelSize = 0.25f;
        settings.chunkVoxels = 8;
        settings.loadRadius = 64;   // every chunk
        settings.unloadSlack = 0;
        settings.maxJobsInFlight = 4;
        settings.padVoxels = 1;
        settings.sdfApronVoxels = 3;
        // Room for the moved and the added item inside the anchor grid.
        settings.hasExtraBounds = true;
        const float extraMin[3] = { -1.0f, -1.0f, -1.0f };
        const float extraMax[3] = { 10.0f, 7.0f, 10.0f };
        std::copy(extraMin, extraMin + 3, settings.extraBoundsMin);
        std::copy(extraMax, extraMax + 3, settings.extraBoundsMax);

        VoxelChunkStreamer streamer;
        std::string error;
        if (!streamer.Start(items, meshes, settings, error))
        {
            outFields = " sceneStart=ERR(" + error + ")";
            return false;
        }
        const uint32_t chunkTotal = streamer.m_chunkCount[0] * streamer.m_chunkCount[1] * streamer.m_chunkCount[2];
        const float camera[3] = { 4.0f, 2.0f, 4.0f };
        const auto drain = [&]()
        {
            for (int i = 0; i < 512; ++i)
            {
                streamer.Tick(camera, items, meshes);
                streamer.WaitIdle();
                const VoxelChunkStreamerStats& s = streamer.Stats();
                if (s.loading == 0 && s.reloading == 0 && s.loaded == s.wanted)
                {
                    return;
                }
            }
        };

        drain();
        const uint64_t startMismatch = CompareWithFullGrid(streamer, items, meshes, chunkTotal);
        const uint32_t sceneItems = streamer.Stats().sceneItems;

        // Move item 1: only the chunks near its old and new place reload, the rest stay as they are.
        const uint64_t loadsBefore = streamer.Stats().loadsCompleted;
        items[1].model[12] += 2.0f;
        items[1].model[13] += 0.5f;
        items[1].model[14] += 2.5f;
        SetBounds(items[1], meshes);
        streamer.Tick(camera, items, meshes);
        const uint64_t invalidated = streamer.Stats().invalidatedChunks;
        // The outdated chunks keep their old grid until the reload lands.
        const bool keptLoaded = streamer.Stats().loaded == chunkTotal;
        drain();
        const uint64_t moveLoads = streamer.Stats().loadsCompleted - loadsBefore;
        const uint64_t moveMismatch = CompareWithFullGrid(streamer, items, meshes, chunkTotal);

        // Keep moving item 1 every Tick without waiting for the jobs: results still land (none is
        // discarded, every chunk stays resident) and the final state matches once it settles.
        for (int step = 0; step < 16; ++step)
        {
            items[1].model[12] -= 0.125f;
            items[1].model[14] -= 0.0625f;
            SetBounds(items[1], meshes);
            streamer.Tick(camera, items, meshes);
        }
        drain();
        const uint64_t slideMismatch = CompareWithFullGrid(streamer, items, meshes, chunkTotal);

        // Add an item: the lists no longer match, so every chunk reloads.
        items.push_back(MakeItem(2, 1.0f, 2.0f, 4.0f, 6.0f));
        SetBounds(items.back(), meshes);
        drain();
        const uint64_t structural = streamer.Stats().structuralChanges;
        const uint64_t addMismatch = CompareWithFullGrid(streamer, items, meshes, chunkTotal);
        const uint64_t discarded = streamer.Stats().discardedResults;

        char buffer[384];
        std::snprintf(buffer, sizeof(buffer),
                      " sceneItems=%u sceneChunks=%u sceneMismatch=%llu sceneMoveInvalidated=%llu sceneMoveLoads=%llu"
                      " sceneKeptLoaded=%d sceneMoveMismatch=%llu sceneSlideMismatch=%llu sceneDiscarded=%llu"
                      " sceneStructural=%llu sceneAddMismatch=%llu",
                      sceneItems, chunkTotal, static_cast<unsigned long long>(startMismatch),
                      static_cast<unsigned long long>(invalidated), static_cast<unsigned long long>(moveLoads),
                      keptLoaded ? 1 : 0, static_cast<unsigned long long>(moveMismatch),
                      static_cast<unsigned long long>(slideMismatch), static_cast<unsigned long long>(discarded),
                      static_cast<unsigned long long>(structural), static_cast<unsigned long long>(addMismatch));
        outFields = buffer;
        return sceneItems == 3 && startMismatch == 0 && invalidated > 0 && invalidated < chunkTotal && keptLoaded
            && moveMismatch == 0 && slideMismatch == 0 && discarded == 0 && structural == 1 && addMismatch == 0;
    }
}
