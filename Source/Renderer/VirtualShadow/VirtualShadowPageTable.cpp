#include "Renderer/VirtualShadow/VirtualShadowPageTable.h"

#include <algorithm>

namespace SasamiEngine::inline Renderer::VirtualShadow
{
    void VirtualShadowPageTable::Reset(int levelCount, uint32_t poolPageCount)
    {
        m_levelCount = (std::max)(levelCount, 0);
        m_poolPageCount = poolPageCount;
        const size_t entries = static_cast<size_t>(m_levelCount) * PAGES_PER_LEVEL;
        m_requested.assign(entries, 0);
        m_physical.assign(entries, UNMAPPED_PAGE);
        m_requestedCount = 0;
        m_mappedCount = 0;
    }

    void VirtualShadowPageTable::Request(int levelIndex, uint32_t pageX, uint32_t pageY)
    {
        if (levelIndex < 0 || levelIndex >= m_levelCount || pageX >= PAGES_PER_AXIS || pageY >= PAGES_PER_AXIS) {
            return;
        }
        uint8_t& flag = m_requested[Index(levelIndex, pageX, pageY)];
        if (!flag) {
            flag = 1;
            ++m_requestedCount;
        }
    }

    bool VirtualShadowPageTable::IsRequested(int levelIndex, uint32_t pageX, uint32_t pageY) const
    {
        if (levelIndex < 0 || levelIndex >= m_levelCount || pageX >= PAGES_PER_AXIS || pageY >= PAGES_PER_AXIS) {
            return false;
        }
        return m_requested[Index(levelIndex, pageX, pageY)] != 0;
    }

    void VirtualShadowPageTable::Allocate()
    {
        std::fill(m_physical.begin(), m_physical.end(), UNMAPPED_PAGE);
        m_mappedCount = 0;
        for (size_t i = 0; i < m_requested.size() && m_mappedCount < m_poolPageCount; ++i) {
            if (m_requested[i]) {
                m_physical[i] = m_mappedCount++;
            }
        }
    }

    uint32_t VirtualShadowPageTable::Lookup(int levelIndex, uint32_t pageX, uint32_t pageY) const
    {
        if (levelIndex < 0 || levelIndex >= m_levelCount || pageX >= PAGES_PER_AXIS || pageY >= PAGES_PER_AXIS) {
            return UNMAPPED_PAGE;
        }
        return m_physical[Index(levelIndex, pageX, pageY)];
    }

    uint32_t VirtualShadowPageTable::RequestedCount(int levelIndex) const
    {
        if (levelIndex < 0 || levelIndex >= m_levelCount) {
            return 0;
        }
        const auto begin = m_requested.begin() + static_cast<ptrdiff_t>(levelIndex) * PAGES_PER_LEVEL;
        return static_cast<uint32_t>(std::count(begin, begin + PAGES_PER_LEVEL, uint8_t(1)));
    }
}
