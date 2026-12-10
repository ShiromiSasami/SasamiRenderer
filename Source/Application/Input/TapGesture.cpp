#include "Input/TapGesture.h"

namespace SasamiEngine::inline Application::Input
{
    void TapGesture::Press(float x, float y)
    {
        // A release still waiting for NextFrame is dropped: Frame() holds one gesture, and the
        // reader restarts on `began` with this press instead of ending at this press's position.
        m_live.ended = false;
        m_live.pressed = true;
        m_live.began = true;
        m_live.tap = true;
        m_live.startX = m_live.x = x;
        m_live.startY = m_live.y = y;
    }

    void TapGesture::Move(float x, float y)
    {
        if (!m_live.pressed) {
            return;
        }
        m_live.x = x;
        m_live.y = y;
        const float dx = x - m_live.startX;
        const float dy = y - m_live.startY;
        if (dx * dx + dy * dy > m_slopPixels * m_slopPixels) {
            m_live.tap = false;
        }
    }

    void TapGesture::Release(float x, float y)
    {
        if (!m_live.pressed) {
            return;
        }
        Move(x, y);
        m_live.pressed = false;
        m_live.ended = true;
    }

    void TapGesture::Cancel()
    {
        m_live.pressed = false;
        m_live.began = false;
        m_live.ended = false;
    }

    void TapGesture::NextFrame()
    {
        m_frame = m_live;
        m_live.began = false;
        m_live.ended = false;
    }
}
