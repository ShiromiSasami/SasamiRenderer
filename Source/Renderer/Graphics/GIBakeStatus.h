#pragma once

#include <array>
#include <cstdint>

namespace SasamiEngine::inline Renderer::Graphics
{
    enum class GIBakeState
    {
        Idle,
        Baking,
        Completed,
        Continuous,
        WaitingForProbeGrid,
        WaitingForBvh,
        Failed
    };

    struct GIBakeStatus
    {
        struct LogEntry
        {
            uint32_t sequence = 0u;
            uint32_t bakeFrame = 0u;
            GIBakeState state = GIBakeState::Idle;
            char phase[40] = {};
            char message[176] = {};
        };

        static constexpr uint32_t kLogCapacity = 24u;

        GIBakeState state = GIBakeState::Idle;
        bool requested = false;
        float progress = 0.0f;
        uint32_t completedProbes = 0u;
        uint32_t totalProbes = 0u;
        uint32_t probesPerStep = 0u;
        uint32_t estimatedFramesRemaining = 0u;
        uint32_t stalledFrames = 0u;
        uint32_t bvhMissingMask = 0u;
        uint32_t sceneInstances = 0u;
        uint32_t sceneTriangles = 0u;
        uint64_t sceneGeometryVersion = 0u;
        uint64_t sceneMaterialVersion = 0u;
        uint64_t sceneInstanceVersion = 0u;
        char currentPhase[80] = {};
        std::array<LogEntry, kLogCapacity> logEntries{};
        uint32_t logCount = 0u;
    };

    inline constexpr uint32_t GI_BVH_MISSING_SWRT_NOT_INITIALIZED = 1u << 0;
    inline constexpr uint32_t GI_BVH_MISSING_BVH_NODES = 1u << 1;
    inline constexpr uint32_t GI_BVH_MISSING_TRIANGLES = 1u << 2;
    inline constexpr uint32_t GI_BVH_MISSING_MESH_INFO = 1u << 3;
    inline constexpr uint32_t GI_BVH_MISSING_INSTANCES = 1u << 4;
    inline constexpr uint32_t GI_BVH_MISSING_TLAS_NODES = 1u << 5;
    inline constexpr uint32_t GI_BVH_MISSING_MATERIALS = 1u << 6;

}
