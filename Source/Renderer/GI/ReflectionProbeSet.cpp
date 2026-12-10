// ReflectionProbeSet.cpp
// RP-2: probe list, cube-array slot allocation, capture queue and constant packing.
#include "Renderer/GI/ReflectionProbeSet.h"

#include <algorithm>
#include <cstring>

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        float BoxVolume(const ReflectionProbeSettings& s)
        {
            return (s.boxMax[0] - s.boxMin[0]) * (s.boxMax[1] - s.boxMin[1]) * (s.boxMax[2] - s.boxMin[2]);
        }
    }

    int ReflectionProbeSet::Add(const ReflectionProbeSettings& settings)
    {
        if (m_entries.size() >= MAX_PROBES) {
            return -1;
        }
        uint32_t slot = 0;
        while (FindSlot(slot)) {
            ++slot;
        }
        ReflectionProbeEntry entry;
        entry.settings = settings;
        entry.slot = slot;
        m_entries.push_back(entry);
        m_pending.push_back(slot);
        return static_cast<int>(m_entries.size() - 1);
    }

    bool ReflectionProbeSet::Update(size_t index, const ReflectionProbeSettings& settings, bool recapture)
    {
        if (index >= m_entries.size()) {
            return false;
        }
        m_entries[index].settings = settings;
        return !recapture || QueueCapture(index);
    }

    bool ReflectionProbeSet::Remove(size_t index)
    {
        if (index >= m_entries.size()) {
            return false;
        }
        const uint32_t slot = m_entries[index].slot;
        m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(index));
        m_pending.erase(std::remove(m_pending.begin(), m_pending.end(), slot), m_pending.end());
        return true;
    }

    void ReflectionProbeSet::Clear()
    {
        m_entries.clear();
        m_pending.clear();
    }

    bool ReflectionProbeSet::QueueCapture(size_t index)
    {
        if (index >= m_entries.size()) {
            return false;
        }
        if (!IsQueued(m_entries[index].slot)) {
            m_pending.push_back(m_entries[index].slot);
        }
        return true;
    }

    void ReflectionProbeSet::QueueAll()
    {
        for (size_t i = 0; i < m_entries.size(); ++i) {
            QueueCapture(i);
        }
    }

    void ReflectionProbeSet::InvalidateAll()
    {
        for (ReflectionProbeEntry& entry : m_entries) {
            entry.captured = false;
        }
        QueueAll();
    }

    bool ReflectionProbeSet::PopNextCapture(uint32_t& slot, ReflectionProbeSettings& settings)
    {
        while (!m_pending.empty()) {
            const uint32_t next = m_pending.front();
            m_pending.pop_front();
            if (const ReflectionProbeEntry* entry = FindSlot(next)) {
                slot = next;
                settings = entry->settings;
                return true;
            }
        }
        return false;
    }

    void ReflectionProbeSet::MarkCaptured(uint32_t slot)
    {
        if (ReflectionProbeEntry* entry = FindSlot(slot)) {
            entry->captured = true;
        }
    }

    void ReflectionProbeSet::Pack(bool globalEnable, uint32_t prefilterMipCount, ReflectionProbeGpuData& out) const
    {
        std::memset(&out, 0, sizeof(out));
        out.header[1] = static_cast<float>(prefilterMipCount > 0 ? prefilterMipCount - 1 : 0);
        if (!globalEnable) {
            return;
        }
        std::vector<const ReflectionProbeEntry*> live;
        for (const ReflectionProbeEntry& entry : m_entries) {
            if (entry.settings.enabled && entry.captured) {
                live.push_back(&entry);
            }
        }
        // Smallest box first: the shader composites front to back, so a small room probe inside a large
        // outdoor one wins where both cover the pixel (UE's reflection capture sort, by influence size).
        std::stable_sort(live.begin(), live.end(), [](const ReflectionProbeEntry* a, const ReflectionProbeEntry* b) {
            return BoxVolume(a->settings) < BoxVolume(b->settings);
        });
        const size_t count = (std::min)(live.size(), static_cast<size_t>(MAX_PROBES));
        for (size_t i = 0; i < count; ++i) {
            const ReflectionProbeSettings& s = live[i]->settings;
            ReflectionProbeGpuProbe& dst = out.probes[i];
            for (int a = 0; a < 3; ++a) {
                dst.boxMin[a] = s.boxMin[a];
                dst.boxMax[a] = s.boxMax[a];
                dst.position[a] = s.position[a];
            }
            dst.boxMin[3] = static_cast<float>(live[i]->slot);
            dst.boxMax[3] = s.fade;
            dst.position[3] = s.intensity;
        }
        out.header[0] = static_cast<float>(count);
    }

    ReflectionProbeEntry* ReflectionProbeSet::FindSlot(uint32_t slot)
    {
        for (ReflectionProbeEntry& entry : m_entries) {
            if (entry.slot == slot) {
                return &entry;
            }
        }
        return nullptr;
    }

    bool ReflectionProbeSet::IsQueued(uint32_t slot) const
    {
        return std::find(m_pending.begin(), m_pending.end(), slot) != m_pending.end();
    }
}
