#pragma once

#include "IApplication.h"
#include "Object/Camera.h"
#include "Gameplay/FollowCamera.h"
#include "SwingAvatar.h"
#include "SwingPlayer.h"
#include "SwingStage.h"

#include <cstdint>
#include <string>
#include <vector>
#include <windows.h>
#include <boost/signals2/connection.hpp>

namespace SasamiEngine::Sample::Swing
{
    // Third-person wire action: run on the ground, shoot the wire at the point under the crosshair (hold E),
    // swing, pump across the wire, reel in / out, release to fly on. Pass the rings between the gates and
    // reach the end of the course; the timer runs from the (re)start.
    class SwingApp : public IApplication
    {
    public:
        void OnInit(ApplicationCore& app) override;
        void OnUpdate(ApplicationCore& app, float deltaTime) override;
        void OnRender(ApplicationCore& app) override;
        void OnShutdown(ApplicationCore& app) override;

    private:
        struct Keys
        {
            bool forward = false, back = false, left = false, right = false;
            bool sprint = false, space = false, ctrl = false, wire = false;
            bool jumpEdge = false;   // Space went down since the last fixed step
            bool wireEdge = false;   // E went down since the last frame
            bool releaseEdge = false;   // E went up since the last frame
        };

        void Restart(bool paused);
        void FixedStep(const SwingInput& input, float dt);
        SwingInput InputFromKeys();
        Vec3 StickToWorld(float x, float z) const;
        void RefreshCamera();
        void UpdateCamera(float dt, bool snap);
        void OnKey(WPARAM key, bool down);
        void RegisterCommands(ApplicationCore& app);
        void DrawOverlay();
        void DrawSettingsTab();
        std::string StatusLine() const;

        ApplicationCore* m_app = nullptr;
        Camera* m_camera = nullptr;
        uint64_t m_sceneGeneration = 0;
        std::vector<boost::signals2::scoped_connection> m_inputConnections;

        SwingStage m_stage;
        SwingPlayer m_player;
        SwingAvatar m_avatar;
        Application::Gameplay::FollowCamera m_follow;

        Keys m_keys;
        int m_mouseX = 0;
        int m_mouseY = 0;
        float m_accumulator = 0.0f;
        bool m_paused = false;      // swing.reset pause=1: only swing.step advances the player

        std::vector<bool> m_ringPassed;
        float m_courseTime = 0.0f;
        bool m_finished = false;
    };
}
