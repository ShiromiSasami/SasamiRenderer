#pragma once

#include "Common/Profiling/CpuZoneRecorder.h"
#include "Common/Graphics/GpuPassTiming.h"

#include <cstdint>
#include <deque>
#include <filesystem>
#include <string>
#include <vector>

namespace SasamiEngine::Application::Runtime { class ApplicationCore; }
namespace SasamiEngine::Application { using Runtime::ApplicationCore; }

namespace SasamiEngine::Sample::PerfLab
{
    // Live frame profiler for the "Profiler" tab and perf.profile: CPU zones from
    // Profiler::ScopedCpuEvent (CpuZoneRecorder) per thread and frame, plus the renderer's
    // per-pass GPU timestamps. Capture off keeps the last frames for inspection.
    // GPU samples are the newest resolved frame (GpuTimestampProfiler::kFrameLatency frames
    // late), taken once per CPU frame, so a GPU sample is not the same frame as the CPU zones
    // drawn next to it. The GPU profiler reports durations only, no start times.
    class FrameProfilerView
    {
    public:
        void Tick(Application::ApplicationCore& app);
        void Draw(const std::filesystem::path& dumpDir);
        std::string Command(const std::vector<std::string>& args, const std::filesystem::path& defaultDumpDir);

    private:
        struct GpuSample
        {
            double totalMs = 0.0;
            std::vector<Common::Graphics::GpuPassTiming> passes;
        };

        struct ZoneStat
        {
            uint32_t nameId = 0;
            uint32_t calls = 0;
            double totalMs = 0.0;
            double maxMs = 0.0;
        };

        struct PassStat
        {
            std::string name;
            double latestMs = 0.0;
            double avgMs = 0.0;
            double maxMs = 0.0;
        };

        const std::string& ZoneName(uint32_t nameId);
        void SetCapture(bool enabled);
        void RefreshSnapshot();
        void DrawHistoryGraph();
        void DrawTimeline();
        void DrawZoneTable();
        void DrawGpuTable();
        std::vector<ZoneStat> AggregateZones(const std::vector<Common::Profiler::CpuFrameCapture>& frames) const;
        std::vector<PassStat> AggregatePasses() const;
        bool WriteChromeTrace(const std::filesystem::path& path, uint32_t maxFrames, std::string& error);
        std::string StatusText(uint32_t top);

        uint32_t m_gpuLatencyFrames = 0;
        std::deque<GpuSample> m_gpu;
        std::vector<Common::Profiler::CpuFrameSummary> m_history;
        Common::Profiler::CpuFrameCapture m_frame;
        bool m_frameValid = false;
        bool m_follow = true;
        uint64_t m_selectedFrame = 0;
        float m_zoom = 1.0f;
        std::vector<std::string> m_names;
        std::string m_lastDump;
    };
}
