#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

#include "Renderer/Scene/RenderProxy.h"

namespace SasamiEngine::Application
{
    // Process-wide dedup of CPU-decoded textures keyed by resolved absolute path.
    // Same path => same CpuTextureRgba8 instance (and id), so SceneSubmitter's
    // id-based GPU texture dedup collapses shared textures to one GPU resource.
    // Thread-safe: a per-path in-flight guard prevents concurrent duplicate decodes.
    class CpuTexturePathCache
    {
    public:
        static CpuTexturePathCache& Instance();

        // resolvedPath: absolute path from ApplicationResourcePaths::ResolveAssetPathWide.
        // Returns nullptr on decode failure (failures are cached to avoid repeated attempts).
        std::shared_ptr<const CpuTextureRgba8> GetOrLoad(const std::wstring& resolvedPath);

        // Drops the decoded images so the next GetOrLoad decodes again (PerfLab load timing).
        // A path keeps its id, so the GPU texture SceneSubmitter cached for it is reused instead
        // of uploading a duplicate; a file changed on disk since is therefore not re-uploaded.
        // A decode in flight finishes into its own slot, which is no longer in the map; textures
        // still held elsewhere stay alive.
        void Clear();

    private:
        struct Slot;

        std::mutex m_mutex;
        std::unordered_map<std::wstring, std::shared_ptr<Slot>> m_slots;
        std::unordered_map<std::wstring, uint64_t> m_ids;
        std::atomic<uint64_t> m_nextId{ 1 };
        std::atomic<uint32_t> m_trimmedTextures{ 0 };
    };
}
namespace SasamiEngine { using namespace Application; }
