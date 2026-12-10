#include "GameApp.h"
#include "ApplicationCore.h"
#include "ApplicationEntryPoint.h"
#include "Light/DefaultSunLight.h"
#include "Input/InputSystem.h"
#include "Object/StaticModel.h"
#include "Application/RenderTypes/Materials.h"
#include "Application/Tools/AppTools.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Viewport/EngineViewport.h"
#include "UI/ImGuiCoordinator.h"
#include "Application/UI/UIText.h"
#include "Application/UI/UIParts.h"
import Sasami.Common;

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <sstream>

namespace SasamiEngine::Sample::Game
{
    using Application::Gameplay::MovementInput;

    namespace
    {
        constexpr float MAX_FRAME_DT = 1.0f / 20.0f;
        constexpr float STEP_DT = 1.0f / 30.0f;         // game.step tick
        constexpr float MAX_STEP_SECONDS = 3.0f;        // 90 ticks of skinning + particles, well under the 5 s pipe timeout
        constexpr float ORBIT_RADIANS_PER_PIXEL = 0.005f;
        constexpr float ARENA_HALF = 20.0f;             // square floor, top at y = 0
        constexpr float TILE = 5.0f;
        constexpr float KILL_HEIGHT = -10.0f;
        constexpr float ENERGY_MAX = 100.0f;
        constexpr uint32_t PARTICLES = 8000;
        constexpr uint32_t PARTICLE_SEED = 7;
        // Walk cycle length (m per cycle) grows with speed, so running takes longer strides, not only faster ones.
        constexpr float CYCLE_BASE = 1.2f;
        constexpr float CYCLE_PER_SPEED = 0.25f;
        constexpr float MAX_WALK = 1.4f;                // stride amount at a run
        constexpr float WALK_HALFLIFE = 0.08f;

        // "x,z".
        bool ParseFloat2(const std::string& text, float out[2])
        {
            const size_t comma = text.find(',');
            if (comma == std::string::npos) {
                return false;
            }
            const std::optional<float> x = Application::Debug::ParseFiniteFloat(text.substr(0, comma));
            const std::optional<float> z = Application::Debug::ParseFiniteFloat(text.substr(comma + 1));
            if (!x || !z) {
                return false;
            }
            out[0] = *x;
            out[1] = *z;
            return true;
        }

        ImU32 Rgba(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }
    }

    void GameApp::OnInit(ApplicationCore& app)
    {
        m_app = &app;
        m_camera = app.CreateCameraObject();
        if (!m_camera || !app.SetMainCamera(m_camera)) {
            DebugLog("GameApp: camera setup failed.\n");
            app.RequestQuit();
            return;
        }
        m_sceneGeneration = app.GetSceneGeneration();
        app.UseDefaultRenderNodePreset();
        app.SetDirectionalLight(MakeDefaultSunLight());
        SpawnArena(app);

        m_movement.SetGroundQuery([](float x, float z, float& height) {
            if (std::fabs(x) > ARENA_HALF || std::fabs(z) > ARENA_HALF) {
                return false;
            }
            height = 0.0f;
            return true;
        });
        Application::Gameplay::FollowCameraSettings follow;
        follow.distance = 4.0f;
        follow.pivotHeight = 1.2f;
        follow.shoulderOffset = 0.3f;
        m_follow.SetSettings(follow);

        m_ready = LoadPlayer(app, m_loadError);
        char line[256];
        if (m_ready) {
            std::snprintf(line, sizeof(line), "GameApp: ready particles=%u meshes=%zu skinMs=%.2f\n", m_body.Count(),
                          m_avatar.MeshCount(), m_avatar.SkinMs());
        }
        else {
            std::snprintf(line, sizeof(line), "GameApp: player load failed: %s\n", m_loadError.c_str());
        }
        DebugLog(line);
        Restart(false);

        InputSystem& input = InputSystem::Instance();
        m_inputConnections.emplace_back(input.ConnectOnKeyDown([this](WPARAM key) { OnKey(key, true); }));
        m_inputConnections.emplace_back(input.ConnectOnKeyUp([this](WPARAM key) { OnKey(key, false); }));
        m_inputConnections.emplace_back(input.ConnectOnMouseDown([this](int x, int y) {
            m_mouseX = x;
            m_mouseY = y;
        }));
        m_inputConnections.emplace_back(input.ConnectOnMouseMove([this](int x, int y, bool rightHeld) {
            if (rightHeld) {
                m_follow.AddOrbitInput(static_cast<float>(x - m_mouseX) * ORBIT_RADIANS_PER_PIXEL,
                                       static_cast<float>(y - m_mouseY) * ORBIT_RADIANS_PER_PIXEL);
            }
            m_mouseX = x;
            m_mouseY = y;
        }));
        m_inputConnections.emplace_back(input.ConnectOnMouseWheel([this](int delta) {
            m_follow.AddZoomInput(-static_cast<float>(delta) / 120.0f * 0.5f);
        }));

        ImGuiCoordinator::Instance().RegisterOverlay([this]() { DrawOverlay(); });
        ImGuiCoordinator::Instance().RegisterTab("Game", "Game", "Game", [this]() { DrawSettingsTab(); });
        RegisterCommands(app);
    }

    void GameApp::SpawnArena(ApplicationCore& app)
    {
        // Checkered floor tiles, so the walk reads against the ground.
        const int tiles = static_cast<int>(2.0f * ARENA_HALF / TILE);
        for (int i = 0; i < tiles; ++i) {
            for (int k = 0; k < tiles; ++k) {
                StaticModel* model = app.CreateStaticModel();
                if (!model) {
                    DebugLog("GameApp: floor model creation failed.\n");
                    return;
                }
                const float shade = (i + k) % 2 == 0 ? 0.46f : 0.36f;
                StaticModel::BoxDesc desc{};
                desc.width = TILE;
                desc.height = 0.5f;
                desc.depth = TILE;
                desc.material = MakeOpaqueSurfaceMaterial(shade, shade * 1.05f, shade * 0.95f, 0.75f, 0.0f);
                model->AddBox(desc);
                model->SetTranslation(-ARENA_HALF + (static_cast<float>(i) + 0.5f) * TILE, -0.25f,
                                      -ARENA_HALF + (static_cast<float>(k) + 0.5f) * TILE);
            }
        }
        app.InvalidateRenderObjects();
    }

    bool GameApp::LoadPlayer(ApplicationCore& app, std::string& error)
    {
        if (!m_avatar.Load(error) || !m_body.Build(m_avatar.Bind(), PARTICLES, PARTICLE_SEED, WORLD_BOUNDS_MIN[1], error)) {
            return false;
        }
        m_movement.Teleport(Vec3{ 0.0f, 0.0f, 0.0f }, 0.0f);
        if (!PoseAvatar() || !m_body.Reset(m_posedPositions, m_posedNormals)) {
            error = "first pose failed";
            return false;
        }
        const std::string shown = m_body.Show(app, WORLD_BOUNDS_MIN, WORLD_BOUNDS_MAX);
        if (shown.rfind("OK", 0) != 0) {
            error = shown;
            return false;
        }
        return true;
    }

    void GameApp::Restart(bool paused)
    {
        m_movement.Teleport(Vec3{ 0.0f, 0.0f, 0.0f }, 0.0f);
        m_phase = 0.0f;
        m_walk = 0.0f;
        m_energy = ENERGY_MAX;
        m_paused = paused;
        m_keys.jumpEdge = false;
        if (m_ready && PoseAvatar()) {
            m_body.Reset(m_posedPositions, m_posedNormals);
        }
        m_follow.SetOrbit(0.0f, 0.3f);
        UpdateCamera(0.0f, true);
    }

    bool GameApp::PoseAvatar()
    {
        std::string error;
        if (!m_avatar.Pose(m_movement.Position(), m_movement.Yaw(), m_phase, m_walk, error)) {
            DebugLog(("GameApp: pose failed: " + error + "\n").c_str());
            return false;
        }
        m_avatar.GatherPosed(m_posedPositions, m_posedNormals);
        return true;
    }

    void GameApp::Tick(const MovementInput& input, float dt)
    {
        m_movement.Update(dt, input);
        const float speed = m_movement.HorizontalSpeed();
        if (m_movement.Grounded()) {
            m_phase = std::fmod(m_phase + speed * dt / (CYCLE_BASE + CYCLE_PER_SPEED * speed), 1.0f);
        }
        const float targetWalk = std::clamp(speed / m_movement.Settings().walkSpeed, 0.0f, MAX_WALK);
        m_walk += (targetWalk - m_walk) * (1.0f - std::exp2(-dt / WALK_HALFLIFE));
        if (m_movement.Position().y < KILL_HEIGHT) {
            DebugLog("GameApp: fell off the arena, restarting.\n");
            Restart(m_paused);
            return;
        }
        if (m_ready && PoseAvatar()) {
            m_body.Step(m_posedPositions, m_posedNormals, dt);
        }
    }

    MovementInput GameApp::InputFromKeys()
    {
        MovementInput input;
        input.moveX = (m_keys.right ? 1.0f : 0.0f) - (m_keys.left ? 1.0f : 0.0f);
        input.moveY = (m_keys.forward ? 1.0f : 0.0f) - (m_keys.back ? 1.0f : 0.0f);
        input.cameraYaw = m_follow.Yaw();
        input.sprint = m_keys.sprint;
        input.jump = m_keys.jumpEdge;
        m_keys.jumpEdge = false;
        return input;
    }

    void GameApp::OnKey(WPARAM key, bool down)
    {
        switch (key) {
        case 'W': m_keys.forward = down; break;
        case 'S': m_keys.back = down; break;
        case 'A': m_keys.left = down; break;
        case 'D': m_keys.right = down; break;
        case VK_SHIFT: m_keys.sprint = down; break;
        case VK_SPACE:
            m_keys.jumpEdge |= down && !m_keys.space;
            m_keys.space = down;
            break;
        case 'R':
            if (down) {
                Restart(false);
                DebugLog("GameApp: restarted.\n");
            }
            break;
        default: break;
        }
    }

    void GameApp::RefreshCamera()
    {
        if (m_app && m_app->GetSceneGeneration() != m_sceneGeneration) {
            // scene.load replaced every object: the camera pointer is gone.
            m_sceneGeneration = m_app->GetSceneGeneration();
            m_camera = m_app->GetMainCamera();
        }
    }

    void GameApp::UpdateCamera(float dt, bool snap)
    {
        RefreshCamera();
        if (snap) {
            m_follow.Snap(m_movement.Position());
        }
        else {
            m_follow.Update(dt, m_movement.Position());
        }
        if (!m_camera) {
            return;
        }
        const Vec3 position = m_follow.Position();
        const Vec3 forward = m_follow.Forward();
        m_camera->SetTarget(position.x, position.y, position.z);
        m_camera->SetYawPitch(std::atan2(forward.x, forward.z), -std::asin(std::clamp(forward.y, -1.0f, 1.0f)));
    }

    void GameApp::OnUpdate(ApplicationCore& app, float deltaTime)
    {
        if (!InputSystem::Instance().IsWindowFocused() || ImGui::GetIO().WantTextInput) {
            // The key-ups went to the other window, or a text field holds the keyboard (InputSystem drops them).
            m_keys = Keys{};
        }
        RefreshCamera();
        const float dt = std::min(deltaTime, MAX_FRAME_DT);
        if (!m_paused && dt > 0.0f) {
            Tick(InputFromKeys(), dt);
        }
        UpdateCamera(dt, false);
        // Pushed every frame, as CinemaCharacter: InvalidateRenderObjects re-submits every model from the vertices
        // it was created with, and scene.load deletes the particle model.
        m_avatar.Push(app);
        if (m_ready) {
            if (!m_body.Shown(app)) {
                m_body.Show(app, WORLD_BOUNDS_MIN, WORLD_BOUNDS_MAX);
            }
            m_body.Push(app, m_body.Count());
        }
    }

    void GameApp::OnRender(ApplicationCore& app)
    {
        if (!app.IsRendererReady()) {
            return;
        }
        app.RenderFrame();
    }

    void GameApp::OnShutdown(ApplicationCore& app)
    {
        m_inputConnections.clear();
        app.ClearObjects();
        m_camera = nullptr;
    }

    std::string GameApp::StatusLine() const
    {
        const Vec3 p = m_movement.Position();
        const Vec3 v = m_movement.Velocity();
        char line[640];
        std::snprintf(line, sizeof(line),
                      "OK pos=%.3f,%.3f,%.3f vel=%.3f,%.3f,%.3f speed=%.3f grounded=%d yaw=%.3f phase=%.3f walk=%.3f "
                      "energy=%.1f/%.0f particles=%u meanBond=%.3f maxTargetDist=%.4f avatar=%d mesh=%d found=%zu/%zu "
                      "skinMs=%.2f stepMs=%.2f pushMs=%.2f paused=%d",
                      p.x, p.y, p.z, v.x, v.y, v.z, m_movement.HorizontalSpeed(), m_movement.Grounded() ? 1 : 0,
                      m_movement.Yaw(), m_phase, m_walk, m_energy, ENERGY_MAX, m_body.Count(), m_body.MeanBond(),
                      m_ready ? m_body.MaxTargetDistance() : 0.0f, m_ready ? 1 : 0, m_avatar.MeshVisible() ? 1 : 0,
                      m_avatar.Found(), m_avatar.MeshCount(), m_avatar.SkinMs(), m_body.StepMs(), m_body.PushMs(),
                      m_paused ? 1 : 0);
        return line;
    }

    std::string GameApp::RunSelfTest() const
    {
        if (!m_avatar.Loaded()) {
            return "ERR game.selftest: avatar not loaded (" + m_loadError + ")";
        }
        std::string failed;
        int checks = 0;
        const auto check = [&](bool ok, const char* name) {
            ++checks;
            if (!ok) {
                failed += std::string(" ") + name;
            }
        };
        const auto foot = [&](float phase, const char* name) {
            std::vector<std::array<float, 16>> globals;
            m_avatar.ComputeWalkGlobals(phase, 1.0f, globals);
            Vec3 p{};
            m_avatar.JointPosition(globals, name, p);
            return p;
        };

        // One cycle later the pose repeats.
        std::vector<std::array<float, 16>> a;
        std::vector<std::array<float, 16>> b;
        m_avatar.ComputeWalkGlobals(0.1f, 1.0f, a);
        m_avatar.ComputeWalkGlobals(1.1f, 1.0f, b);
        float diff = 0.0f;
        for (size_t n = 0; n < a.size() && n < b.size(); ++n) {
            for (int i = 0; i < 16; ++i) {
                diff = (std::max)(diff, std::fabs(a[n][i] - b[n][i]));
            }
        }
        check(!a.empty() && a.size() == b.size() && diff < 1e-4f, "periodic");

        // Half a cycle later the other leg is where this one was (mirrored in x), and at phase 0.25 the left foot
        // is ahead (the model faces -Z) by a visible stride.
        const Vec3 left = foot(0.25f, "J_Bip_L_Foot");
        const Vec3 right = foot(0.25f, "J_Bip_R_Foot");
        const Vec3 rightLater = foot(0.75f, "J_Bip_R_Foot");
        check(std::fabs(left.z - rightLater.z) < 1e-3f && std::fabs(left.y - rightLater.y) < 1e-3f
              && std::fabs(left.x + rightLater.x) < 1e-2f, "mirror");
        check(right.z - left.z > 0.2f, "stride");

        // The lowest foot joint stays on the bind height at every phase; standing is the bind pose's feet.
        bool grounded = true;
        for (int i = 0; i < 8; ++i) {
            std::vector<std::array<float, 16>> globals;
            m_avatar.ComputeWalkGlobals(static_cast<float>(i) / 8.0f, 1.0f, globals);
            float lowest = 1e9f;
            for (const char* name : { "J_Bip_L_Foot", "J_Bip_R_Foot", "J_Bip_L_ToeBase", "J_Bip_R_ToeBase" }) {
                Vec3 p{};
                if (m_avatar.JointPosition(globals, name, p)) {
                    lowest = (std::min)(lowest, p.y);
                }
            }
            grounded = grounded && std::fabs(lowest - m_avatar.BindFootHeight()) < 1e-4f;
        }
        check(grounded, "grounded");

        char line[160];
        std::snprintf(line, sizeof(line), " checks=%d periodicDiff=%.2e stride=%.3f", checks, diff, right.z - left.z);
        return failed.empty() ? std::string("OK game.selftest") + line : "ERR game.selftest failed:" + failed + line;
    }

    void GameApp::RegisterCommands(ApplicationCore& app)
    {
        Debug::DebugCommandRegistry* registry = Tools::GetDebugCommandRegistry(app);
        if (!registry) {
            return;
        }
        registry->Register("game.selftest", "- walk pose checks (period, left/right mirror, stride, feet on the ground)",
                           [this](const std::vector<std::string>&) { return RunSelfTest(); });
        registry->Register("game.status", "- player, walk, energy, particle body and timings",
                           [this](const std::vector<std::string>&) { return StatusLine(); });
        registry->Register("game.reset", "[pause=0|1] - back to the start with full energy; pause=1 stops the live update",
                           [this](const std::vector<std::string>& args) {
                               bool pause = false;
                               for (const std::string& arg : args) {
                                   if (arg == "pause=1") pause = true;
                                   else if (arg != "pause=0") return std::string("ERR usage: game.reset [pause=0|1]");
                               }
                               Restart(pause);
                               return StatusLine();
                           });
        registry->Register("game.step",
                           "seconds=<s> [stick=x,z] [sprint=1] [jump=1] - advance in 1/30 s ticks (world-space stick, "
                           "max 3 s)",
                           [this](const std::vector<std::string>& args) {
                               constexpr const char* USAGE =
                                   "ERR usage: game.step seconds=<s> [stick=x,z] [sprint=1] [jump=1]";
                               float seconds = 0.0f;
                               MovementInput input;   // cameraYaw 0: the stick is in world x / z
                               for (const std::string& arg : args) {
                                   const size_t eq = arg.find('=');
                                   const std::string key = arg.substr(0, eq);
                                   const std::string value = eq == std::string::npos ? "" : arg.substr(eq + 1);
                                   if (key == "seconds") {
                                       const std::optional<float> s = Application::Debug::ParsePositiveFloat(value);
                                       if (!s || *s > MAX_STEP_SECONDS) return std::string(USAGE);
                                       seconds = *s;
                                   }
                                   else if (key == "stick") {
                                       float xz[2];
                                       if (!ParseFloat2(value, xz)) return std::string(USAGE);
                                       input.moveX = std::clamp(xz[0], -1.0f, 1.0f);
                                       input.moveY = std::clamp(xz[1], -1.0f, 1.0f);
                                   }
                                   else if (key == "sprint" && value == "1") input.sprint = true;
                                   else if (key == "jump" && value == "1") input.jump = true;
                                   else return std::string(USAGE);
                               }
                               if (seconds <= 0.0f) {
                                   return std::string(USAGE);
                               }
                               const int steps = std::max(1, static_cast<int>(std::lround(seconds / STEP_DT)));
                               for (int i = 0; i < steps; ++i) {
                                   Tick(input, STEP_DT);
                                   input.jump = false;
                               }
                               return StatusLine();
                           });
        registry->Register("game.energy", "<0..100> - set the energy E",
                           [this](const std::vector<std::string>& args) {
                               const std::optional<float> e =
                                   args.size() == 1 ? Application::Debug::ParseFiniteFloat(args[0]) : std::nullopt;
                               if (!e || *e < 0.0f || *e > ENERGY_MAX) {
                                   return std::string("ERR usage: game.energy <0..100>");
                               }
                               m_energy = *e;
                               return StatusLine();
                           });
        registry->Register("game.mesh", "0|1 - hide / show the skinned avatar mesh (the particles stay)",
                           [this](const std::vector<std::string>& args) {
                               if (args.size() != 1 || (args[0] != "0" && args[0] != "1")) {
                                   return std::string("ERR usage: game.mesh 0|1");
                               }
                               std::string error;
                               if (!m_app || !m_avatar.SetMeshVisible(*m_app, args[0] == "1", error)) {
                                   return "ERR " + error;
                               }
                               return StatusLine();
                           });
    }

    void GameApp::DrawOverlay()
    {
        if (!m_app) {
            return;
        }
        const EngineViewport view = m_app->GetActiveView();
        if (view.width <= 0.0f || view.height <= 0.0f) {
            return;
        }
        const ImVec2 origin(view.x + 16.0f, view.y + 12.0f);
        ImDrawList* draw = ImGui::GetBackgroundDrawList();

        // Energy bar.
        constexpr float BAR_WIDTH = 280.0f;
        constexpr float BAR_HEIGHT = 16.0f;
        const float fill = std::clamp(m_energy / ENERGY_MAX, 0.0f, 1.0f);
        const ImVec2 barMin(origin.x, origin.y + 26.0f);
        draw->AddRectFilled(barMin, ImVec2(barMin.x + BAR_WIDTH, barMin.y + BAR_HEIGHT), Rgba(20, 24, 36, 180), 3.0f);
        draw->AddRectFilled(barMin, ImVec2(barMin.x + BAR_WIDTH * fill, barMin.y + BAR_HEIGHT), Rgba(110, 220, 255), 3.0f);
        draw->AddRect(barMin, ImVec2(barMin.x + BAR_WIDTH, barMin.y + BAR_HEIGHT), Rgba(230, 240, 255, 200), 3.0f);

        char hud[160];
        std::snprintf(hud, sizeof(hud), "ENERGY %.0f / %.0f   particles %u   %.1f m/s", m_energy, ENERGY_MAX,
                      m_body.Count(), m_movement.HorizontalSpeed());
        draw->AddText(ImGui::GetFont(), 20.0f, origin, Rgba(255, 255, 255), hud);
        draw->AddText(ImVec2(origin.x, barMin.y + BAR_HEIGHT + 8.0f), Rgba(220, 220, 220, 200),
                      m_ready ? "WASD move  Shift run  Space jump  RMB drag look  wheel zoom  R restart"
                              : "player load failed (see the log)");
    }

    void GameApp::DrawSettingsTab()
    {
        UI::Text("%s", StatusLine().c_str() + 3);
        UI::SeparatorText("Energy");
        UI::SliderFloat("Energy", &m_energy, 0.0f, ENERGY_MAX);
        UI::SeparatorText("Particle body");
        UI::SliderFloat("Particle Radius (m)", &m_body.Radius(), 0.004f, 0.04f);
        UI::SliderFloat("Follow Halflife (s)", &m_body.Settings().halflife, 0.01f, 0.5f);
        bool mesh = m_avatar.MeshVisible();
        if (m_app && UI::Checkbox("Show Avatar Mesh", &mesh)) {
            std::string error;
            m_avatar.SetMeshVisible(*m_app, mesh, error);
        }
        if (UI::SmallButton("Restart (R)")) {
            Restart(false);
        }
    }
}

SASAMI_IMPLEMENT_APPLICATION(SasamiEngine::Sample::Game::GameApp, 1280, 720, L"Particle Body Game Prototype")
