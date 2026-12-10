#pragma once

#include "IApplication.h"
#include "Object/Camera.h"
#include "Gameplay/CharacterMovement.h"
#include "Gameplay/FollowCamera.h"
#include "GameAvatar.h"
#include "Gameplay/ParticleBody.h"

#include <cstdint>
#include <string>
#include <vector>
#include <windows.h>
#include <boost/signals2/connection.hpp>

namespace SasamiEngine::Sample::Game
{
    // Game prototype (G-1): a VRoid avatar whose body is made of particles walks around a flat arena in third
    // person. The particles are sampled on the avatar's surface and follow its procedural walk through a
    // MolecularBody; energy E is shown on the HUD (G-2 ties the particle count to it).
    class GameApp : public IApplication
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
            bool sprint = false, space = false;
            bool jumpEdge = false;   // Space went down since the last tick
        };

        void SpawnArena(ApplicationCore& app);
        bool LoadPlayer(ApplicationCore& app, std::string& error);
        void Restart(bool paused);
        void Tick(const Application::Gameplay::MovementInput& input, float dt);
        bool PoseAvatar();
        Application::Gameplay::MovementInput InputFromKeys();
        void RefreshCamera();
        void UpdateCamera(float dt, bool snap);
        void OnKey(WPARAM key, bool down);
        void RegisterCommands(ApplicationCore& app);
        void DrawOverlay();
        void DrawSettingsTab();
        std::string StatusLine() const;
        std::string RunSelfTest() const;

        ApplicationCore* m_app = nullptr;
        Camera* m_camera = nullptr;
        uint64_t m_sceneGeneration = 0;
        std::vector<boost::signals2::scoped_connection> m_inputConnections;

        GameAvatar m_avatar;
        Application::Gameplay::ParticleBody m_body;
        Application::Gameplay::CharacterMovement m_movement;
        Application::Gameplay::FollowCamera m_follow;
        std::vector<float> m_posedPositions;   // GameAvatar::GatherPosed of the last pose
        std::vector<float> m_posedNormals;
        bool m_ready = false;                  // avatar and particles loaded
        std::string m_loadError;

        Keys m_keys;
        int m_mouseX = 0;
        int m_mouseY = 0;
        bool m_paused = false;     // game.reset pause=1: only game.step advances the game

        float m_phase = 0.0f;      // walk cycle, [0, 1)
        float m_walk = 0.0f;       // stride amount, eased toward the speed
        float m_energy = 0.0f;
    };
}
