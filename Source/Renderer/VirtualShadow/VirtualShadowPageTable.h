#pragma once

#include "Renderer/VirtualShadow/VirtualShadowMapLayout.h"

#include <cstdint>
#include <vector>

namespace SasamiEngine::Renderer::VirtualShadow
{
    // CPU reference of the per-frame page bookkeeping: request flags per (level, page), then a
    // deterministic allocation (levels fine to coarse, pages in raster order) into the physical
    // pool. No caching yet: every frame starts from an empty table (UE keeps cached pages).
    class VirtualShadowPageTable
    {
    public:
        void Reset(int levelCount, uint32_t poolPageCount);

        void Request(int levelIndex, uint32_t pageX, uint32_t pageY);
        bool IsRequested(int levelIndex, uint32_t pageX, uint32_t pageY) const;

        // Gives every requested page a physical page until the pool runs out.
        void Allocate();
        // Physical page index or UNMAPPED_PAGE.
        uint32_t Lookup(int levelIndex, uint32_t pageX, uint32_t pageY) const;

        uint32_t RequestedCount() const { return m_requestedCount; }
        uint32_t MappedCount() const { return m_mappedCount; }
        uint32_t OverflowCount() const { return m_requestedCount - m_mappedCount; }
        uint32_t RequestedCount(int levelIndex) const;
        int LevelCount() const { return m_levelCount; }

    private:
        size_t Index(int levelIndex, uint32_t pageX, uint32_t pageY) const
        {
            return static_cast<size_t>(levelIndex) * PAGES_PER_LEVEL + pageY * PAGES_PER_AXIS + pageX;
        }

        int m_levelCount = 0;
        uint32_t m_poolPageCount = 0;
        std::vector<uint8_t> m_requested;
        std::vector<uint32_t> m_physical;
        uint32_t m_requestedCount = 0;
        uint32_t m_mappedCount = 0;
    };
}

namespace SasamiEngine { using namespace Renderer; }
