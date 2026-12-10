#pragma once
#ifndef SASAMI_COMMON_MODULE_INTERFACE
#error This header belongs to the Sasami.Common module; write "import Sasami.Common;" instead.
#endif

#include <cstdint>
#include <string>
#include <vector>

// In-process recorder for the CPU zones of Profiler::Begin/EndCpuEvent (ScopedCpuEvent).
// Off by default: while off, every zone costs one relaxed atomic load on top of the ETW write.
// While on, completed zones go into the current frame under one mutex (fine for the few
// hundred zones per frame this engine has; a per-thread lock-free buffer would be the next step).
// MarkCpuFrame closes the current frame; the last kMaxCpuFrames frames are kept.
// A zone belongs to the frame in which it ENDS, so a zone that straddles the mark starts
// before its frame's begin tick.
namespace SasamiEngine::inline Common::Profiler
{
    constexpr uint32_t kMaxCpuFrames = 300;
    constexpr uint32_t kMaxCpuZonesPerFrame = 32768;

    struct CpuZone
    {
        uint32_t nameId = 0;
        uint32_t threadIndex = 0;
        uint32_t depth = 0;
        int64_t beginTicks = 0;
        int64_t endTicks = 0;
    };

    struct CpuFrameCapture
    {
        uint64_t frameIndex = 0;
        int64_t beginTicks = 0;
        int64_t endTicks = 0;
        uint32_t droppedZones = 0;
        std::vector<CpuZone> zones;
    };

    struct CpuFrameSummary
    {
        uint64_t frameIndex = 0;
        double milliseconds = 0.0;
        uint32_t zoneCount = 0;
    };

    void SetCpuCaptureEnabled(bool enabled);
    bool IsCpuCaptureEnabled();

    // Call once per frame from the thread that drives the frame (ApplicationCore's main loop).
    void MarkCpuFrame();

    // Names the calling thread in captures ("Main" is set by MarkCpuFrame, workers by JobWorker).
    void SetCpuThreadName(const char* name);

    void RecordCpuZoneBegin(const char* name);
    void RecordCpuZoneEnd(const char* name);

    void GetCpuFrameHistory(std::vector<CpuFrameSummary>& out);
    bool CopyCpuFrame(uint64_t frameIndex, CpuFrameCapture& out);
    // The newest maxFrames finished frames, oldest first.
    void CopyCpuFrames(uint32_t maxFrames, std::vector<CpuFrameCapture>& out);
    void ClearCpuFrames();

    std::string GetCpuZoneName(uint32_t nameId);
    std::string GetCpuThreadName(uint32_t threadIndex);
    uint32_t GetCpuThreadCount();
    double CpuTicksToMs(int64_t ticks);
}
