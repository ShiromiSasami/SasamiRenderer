#pragma once

#include "Renderer/GI/ReflectionProbeSettings.h"

#include <cstdint>
#include <deque>
#include <vector>

namespace SasamiEngine::Renderer
{
    // GPU layout of ReflectionProbeCB (b4, PBR_ReflectionProbe.hlsli). Probes are sorted by box volume,
    // smallest first, and only enabled + captured probes are listed.
    struct ReflectionProbeGpuProbe
    {
        float boxMin[4];    // .w = cube array slot
        float boxMax[4];    // .w = fade (m)
        float position[4];  // .w = intensity
    };

    struct ReflectionProbeGpuData
    {
        static constexpr uint32_t MAX_PROBES = 8;
        float header[4];    // x = probe count, y = prefilter max mip, zw = 0
        ReflectionProbeGpuProbe probes[MAX_PROBES];
    };

    struct ReflectionProbeEntry
    {
        ReflectionProbeSettings settings;
        uint32_t slot = 0;          // layer of the prefilter cube array (stable while the probe exists)
        bool captured = false;
    };

    // RP-2: the CPU side of the probe list. Owns the probes, their cube-array slots and the capture queue
    // (one capture at a time, oldest request first), and packs the lighting constants. No GPU work.
    class ReflectionProbeSet
    {
    public:
        static constexpr uint32_t MAX_PROBES = ReflectionProbeGpuData::MAX_PROBES;

        // Returns the new probe's index, or -1 when all MAX_PROBES slots are in use. Queues its capture.
        int Add(const ReflectionProbeSettings& settings);
        // Replaces the settings of probe `index`; recapture queues a new capture (else the old one stays).
        bool Update(size_t index, const ReflectionProbeSettings& settings, bool recapture);
        bool Remove(size_t index);     // later probes shift down one index; slots are kept
        void Clear();
        bool QueueCapture(size_t index);
        void QueueAll();
        // After a face-size change every capture is gone: clears `captured` and queues everything.
        void InvalidateAll();

        const std::vector<ReflectionProbeEntry>& Entries() const { return m_entries; }
        size_t Count() const { return m_entries.size(); }
        size_t PendingCount() const { return m_pending.size(); }

        // Pops the next queued capture whose probe still exists; false when the queue is empty.
        bool PopNextCapture(uint32_t& slot, ReflectionProbeSettings& settings);
        void MarkCaptured(uint32_t slot);

        uint32_t FaceSize() const { return m_faceSize; }
        void SetFaceSize(uint32_t faceSize) { m_faceSize = faceSize; }

        // globalEnable false (or no captured probe) gives count 0 = probes off.
        void Pack(bool globalEnable, uint32_t prefilterMipCount, ReflectionProbeGpuData& out) const;

    private:
        ReflectionProbeEntry* FindSlot(uint32_t slot);
        bool IsQueued(uint32_t slot) const;

        std::vector<ReflectionProbeEntry> m_entries;
        std::deque<uint32_t> m_pending;     // slots
        uint32_t m_faceSize = 128;
    };
}

namespace SasamiEngine { using namespace Renderer; }
