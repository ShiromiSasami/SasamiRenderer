module;

#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#else
#include <chrono>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

module Sasami.Common;

namespace SasamiEngine::inline Common::Profiler
{
    namespace
    {
        constexpr uint32_t kNoThread = 0xffffffffu;

        struct OpenZone
        {
            const char* name = nullptr;
            int64_t beginTicks = 0;
        };

        struct ThreadState
        {
            uint32_t threadIndex = kNoThread;
            std::vector<OpenZone> stack;
        };

        thread_local ThreadState t_state;

        std::atomic_bool g_enabled{ false };
        std::mutex g_mutex;
        std::unordered_map<std::string, uint32_t> g_nameIds;
        std::vector<std::string> g_names;
        std::vector<std::string> g_threadNames;
        CpuFrameCapture g_current;
        uint64_t g_nextFrameIndex = 0;
        std::deque<CpuFrameCapture> g_frames;

#if defined(_WIN32)
        int64_t NowTicks()
        {
            LARGE_INTEGER value{};
            QueryPerformanceCounter(&value);
            return value.QuadPart;
        }

        double TicksPerMs()
        {
            static const double ticksPerMs = [] {
                LARGE_INTEGER frequency{};
                QueryPerformanceFrequency(&frequency);
                return static_cast<double>(frequency.QuadPart) / 1000.0;
            }();
            return ticksPerMs;
        }

        unsigned long CurrentThreadId() { return GetCurrentThreadId(); }
#else
        int64_t NowTicks()
        {
            return std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        double TicksPerMs() { return 1.0e6; }

        long CurrentThreadId() { return static_cast<long>(gettid()); }
#endif

        // Caller holds g_mutex.
        uint32_t ThreadIndexLocked()
        {
            if (t_state.threadIndex == kNoThread) {
                t_state.threadIndex = static_cast<uint32_t>(g_threadNames.size());
                g_threadNames.push_back("Thread " + std::to_string(CurrentThreadId()));
            }
            return t_state.threadIndex;
        }

        // Caller holds g_mutex.
        uint32_t NameIdLocked(const char* name)
        {
            const std::string key = (name && *name) ? name : "Unnamed";
            const auto it = g_nameIds.find(key);
            if (it != g_nameIds.end()) {
                return it->second;
            }
            const uint32_t id = static_cast<uint32_t>(g_names.size());
            g_names.push_back(key);
            g_nameIds.emplace(key, id);
            return id;
        }
    }

    void SetCpuCaptureEnabled(bool enabled)
    {
        std::lock_guard lock(g_mutex);
        if (enabled && !g_enabled.load(std::memory_order_relaxed)) {
            // Start a clean frame so the first capture does not span the whole off period.
            g_current = {};
            g_current.frameIndex = g_nextFrameIndex;
            g_current.beginTicks = NowTicks();
        }
        g_enabled.store(enabled, std::memory_order_relaxed);
    }

    bool IsCpuCaptureEnabled()
    {
        return g_enabled.load(std::memory_order_relaxed);
    }

    void MarkCpuFrame()
    {
        const int64_t now = NowTicks();
        std::lock_guard lock(g_mutex);
        if (t_state.threadIndex == kNoThread) {
            t_state.threadIndex = static_cast<uint32_t>(g_threadNames.size());
            g_threadNames.push_back("Main");
        }
        ++g_nextFrameIndex;
        if (!g_enabled.load(std::memory_order_relaxed)) {
            return;
        }
        g_current.endTicks = now;
        g_frames.push_back(std::move(g_current));
        while (g_frames.size() > kMaxCpuFrames) {
            g_frames.pop_front();
        }
        g_current = {};
        g_current.frameIndex = g_nextFrameIndex;
        g_current.beginTicks = now;
    }

    void SetCpuThreadName(const char* name)
    {
        std::lock_guard lock(g_mutex);
        const uint32_t index = ThreadIndexLocked();
        g_threadNames[index] = (name && *name) ? name : "Unnamed";
    }

    void RecordCpuZoneBegin(const char* name)
    {
        if (!g_enabled.load(std::memory_order_relaxed)) {
            return;
        }
        t_state.stack.push_back({ name, NowTicks() });
    }

    void RecordCpuZoneEnd(const char* name)
    {
        // Popped even while off, so a zone opened before capture was turned off still closes.
        // A zone opened while off was never pushed; the name check keeps its End from popping
        // an unrelated outer zone.
        std::vector<OpenZone>& stack = t_state.stack;
        if (stack.empty()) {
            return;
        }
        const OpenZone open = stack.back();
        const bool same = open.name == name || (open.name && name && std::strcmp(open.name, name) == 0);
        if (!same) {
            return;
        }
        stack.pop_back();
        if (!g_enabled.load(std::memory_order_relaxed)) {
            return;
        }
        const int64_t end = NowTicks();
        std::lock_guard lock(g_mutex);
        if (g_current.zones.size() >= kMaxCpuZonesPerFrame) {
            ++g_current.droppedZones;
            return;
        }
        CpuZone zone;
        zone.nameId = NameIdLocked(open.name);
        zone.threadIndex = ThreadIndexLocked();
        zone.depth = static_cast<uint32_t>(stack.size());
        zone.beginTicks = open.beginTicks;
        zone.endTicks = end;
        g_current.zones.push_back(zone);
    }

    void GetCpuFrameHistory(std::vector<CpuFrameSummary>& out)
    {
        std::lock_guard lock(g_mutex);
        out.clear();
        out.reserve(g_frames.size());
        for (const CpuFrameCapture& frame : g_frames) {
            out.push_back({ frame.frameIndex, CpuTicksToMs(frame.endTicks - frame.beginTicks),
                            static_cast<uint32_t>(frame.zones.size()) });
        }
    }

    bool CopyCpuFrame(uint64_t frameIndex, CpuFrameCapture& out)
    {
        std::lock_guard lock(g_mutex);
        for (const CpuFrameCapture& frame : g_frames) {
            if (frame.frameIndex == frameIndex) {
                out = frame;
                return true;
            }
        }
        return false;
    }

    void CopyCpuFrames(uint32_t maxFrames, std::vector<CpuFrameCapture>& out)
    {
        std::lock_guard lock(g_mutex);
        const size_t count = (std::min)(static_cast<size_t>(maxFrames), g_frames.size());
        out.assign(g_frames.end() - static_cast<std::ptrdiff_t>(count), g_frames.end());
    }

    void ClearCpuFrames()
    {
        std::lock_guard lock(g_mutex);
        g_frames.clear();
    }

    std::string GetCpuZoneName(uint32_t nameId)
    {
        std::lock_guard lock(g_mutex);
        return nameId < g_names.size() ? g_names[nameId] : std::string("?");
    }

    std::string GetCpuThreadName(uint32_t threadIndex)
    {
        std::lock_guard lock(g_mutex);
        return threadIndex < g_threadNames.size() ? g_threadNames[threadIndex] : std::string("?");
    }

    uint32_t GetCpuThreadCount()
    {
        std::lock_guard lock(g_mutex);
        return static_cast<uint32_t>(g_threadNames.size());
    }

    double CpuTicksToMs(int64_t ticks)
    {
        return static_cast<double>(ticks) / TicksPerMs();
    }
}
