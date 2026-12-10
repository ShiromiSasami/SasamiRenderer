#pragma once

namespace SasamiEngine::inline Application::Input
{
    // One pointer's press -> move -> release, classified the way Web pointer handlers do it: the
    // gesture is a tap while the pointer has never left a slop circle around the press point, and a
    // drag from the moment it does (coming back does not make it a tap again). It knows nothing about
    // the input source or what the gesture does: feed Press / Move / Release / Cancel as events
    // arrive (client pixels), call NextFrame once per frame, and read Frame() for that frame.
    class TapGesture
    {
    public:
        struct State
        {
            bool pressed = false; // held at the end of the frame
            bool began = false;   // pressed during the frame
            bool ended = false;   // released during the frame (cleared by a cancel or a new press)
            bool tap = true;      // the current or just-ended gesture stayed inside the slop circle
            float startX = 0.0f;
            float startY = 0.0f;
            float x = 0.0f;
            float y = 0.0f;
        };

        explicit TapGesture(float slopPixels = 6.0f) : m_slopPixels(slopPixels) {}

        void Press(float x, float y);
        void Move(float x, float y);
        void Release(float x, float y);
        // Drops a held gesture without ending it (focus loss): readers see neither pressed nor ended.
        void Cancel();

        // Publishes the events fed since the last call as Frame().
        void NextFrame();
        const State& Frame() const { return m_frame; }

    private:
        float m_slopPixels;
        State m_live;
        State m_frame;
    };
}
