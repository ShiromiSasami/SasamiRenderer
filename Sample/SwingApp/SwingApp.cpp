#include "SwingApp.h"
#include "ApplicationCore.h"
#include "ApplicationEntryPoint.h"
#include "Light/DefaultSunLight.h"
#include "Input/InputSystem.h"
#include "Application/Tools/AppTools.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/WindOverlayProjection.h"
#include "Application/Viewport/EngineViewport.h"
#include "Application/RenderTypes/Graphics.h"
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

namespace SasamiEngine::Sample::Swing
{
    using namespace Anim;

    namespace
    {
        constexpr float FIXED_DT = 1.0f / 120.0f;
        constexpr int MAX_STEPS_PER_FRAME = 8;
        constexpr float MAX_STEP_SECONDS = 10.0f;   // swing.step: 1200 fixed steps, far below the 5 s pipe timeout
        constexpr float ORBIT_RADIANS_PER_PIXEL = 0.005f;
        constexpr float HAND_HEIGHT = 0.5f;         // the wire leaves the body this far above the centre

        // "x,y,z" (or "x,z" when count is 2).
        bool ParseFloats(const std::string& text, float* out, int count)
        {
            std::stringstream stream(text);
            std::string part;
            int i = 0;
            while (std::getline(stream, part, ',')) {
                if (i >= count) {
                    return false;
                }
                const std::optional<float> value = Application::Debug::ParseFiniteFloat(part);
                if (!value) {
                    return false;
                }
                out[i++] = *value;
            }
            return i == count;
        }

        ImU32 Rgba(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }
    }

    void SwingApp::OnInit(ApplicationCore& app)
    {
        m_app = &app;
        m_camera = app.CreateCameraObject();
        if (!m_camera || !app.SetMainCamera(m_camera)) {
            DebugLog("SwingApp: camera setup failed.\n");
            app.RequestQuit();
            return;
        }
        m_sceneGeneration = app.GetSceneGeneration();
        app.UseDefaultRenderNodePreset();
        app.SetDirectionalLight(MakeDefaultSunLight());

        m_stage.BuildLayout();
        const bool spawned = m_stage.Spawn(app);
        char line[160];
        std::snprintf(line, sizeof(line), "SwingApp: stage built, %zu boxes, %zu rings, %u collision triangles%s.\n",
                      m_stage.Boxes().size(), m_stage.Checkpoints().size(), m_stage.Collision().Stats().triangles,
                      spawned ? "" : " (some models could not be created)");
        DebugLog(line);
        m_avatar.Spawn(app);

        Application::Gameplay::FollowCameraSettings follow;
        follow.distance = 5.0f;
        follow.maxDistance = 12.0f;
        follow.pivotHeight = 1.4f;
        follow.shoulderOffset = 0.5f;
        m_follow.SetSettings(follow);
        m_follow.SetCollisionQuery([this](const Vec3& from, const Vec3& to, float radius) {
            const Vec3 d = to - from;
            const float length = Length(d);
            float t = 0.0f;
            Vec3 normal{};
            if (length < 1e-4f || !m_stage.Raycast(from, d * (1.0f / length), length, t, normal, radius)) {
                return 1.0f;
            }
            return t / length;
        });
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
        ImGuiCoordinator::Instance().RegisterTab("Swing", "Swing", "Swing", [this]() { DrawSettingsTab(); });
        RegisterCommands(app);
    }

    void SwingApp::Restart(bool paused)
    {
        m_player.Reset(m_stage.StartPosition(), m_stage.StartYaw());
        m_ringPassed.assign(m_stage.Checkpoints().size(), false);
        m_courseTime = 0.0f;
        m_finished = false;
        m_paused = paused;
        m_follow.SetOrbit(m_stage.StartYaw(), 0.25f);
        UpdateCamera(0.0f, true);
    }

    void SwingApp::OnKey(WPARAM key, bool down)
    {
        switch (key) {
        case 'W': m_keys.forward = down; break;
        case 'S': m_keys.back = down; break;
        case 'A': m_keys.left = down; break;
        case 'D': m_keys.right = down; break;
        case VK_SHIFT: m_keys.sprint = down; break;
        case VK_CONTROL: m_keys.ctrl = down; break;
        case VK_SPACE:
            m_keys.jumpEdge |= down && !m_keys.space;
            m_keys.space = down;
            break;
        case 'E':
            m_keys.wireEdge |= down && !m_keys.wire;
            m_keys.releaseEdge |= !down && m_keys.wire;
            m_keys.wire = down;
            break;
        case 'R':
            if (down) {
                Restart(false);
                DebugLog("SwingApp: restarted.\n");
            }
            break;
        default: break;
        }
    }

    Vec3 SwingApp::StickToWorld(float x, float z) const
    {
        const float yaw = m_follow.Yaw();
        const Vec3 forward{ std::sin(yaw), 0.0f, std::cos(yaw) };
        const Vec3 right{ std::cos(yaw), 0.0f, -std::sin(yaw) };
        Vec3 stick = right * x + forward * z;
        const float length = Length(stick);
        return length > 1.0f ? stick * (1.0f / length) : stick;
    }

    SwingInput SwingApp::InputFromKeys()
    {
        SwingInput input;
        const float x = (m_keys.right ? 1.0f : 0.0f) - (m_keys.left ? 1.0f : 0.0f);
        const float z = (m_keys.forward ? 1.0f : 0.0f) - (m_keys.back ? 1.0f : 0.0f);
        input.stickWorld = StickToWorld(x, z);
        input.sprint = m_keys.sprint;
        input.jumpPressed = m_keys.jumpEdge;
        input.reelIn = m_keys.space;
        input.reelOut = m_keys.ctrl;
        m_keys.jumpEdge = false;
        return input;
    }

    void SwingApp::FixedStep(const SwingInput& input, float dt)
    {
        const Vec3 before = m_player.Center();
        m_player.Step(m_stage, input, dt);
        const Vec3 after = m_player.Center();

        const std::vector<Checkpoint>& rings = m_stage.Checkpoints();
        for (size_t i = 0; i < rings.size(); ++i) {
            if (m_ringPassed[i]) {
                continue;
            }
            const float s0 = Dot(before - rings[i].center, rings[i].normal);
            const float s1 = Dot(after - rings[i].center, rings[i].normal);
            if (s0 < 0.0f && s1 >= 0.0f) {
                const Vec3 crossing = Lerp(before, after, s0 / (s0 - s1));
                m_ringPassed[i] = Length(crossing - rings[i].center) <= rings[i].radius;
            }
        }
        // The clock starts on the first move, so standing at the start after a restart costs nothing.
        if (!m_finished && (m_courseTime > 0.0f || Length(m_player.Velocity()) > 0.1f)) {
            m_courseTime += dt;
            if (m_player.Feet().z >= m_stage.FinishZ()) {
                m_finished = true;
                const int passed = static_cast<int>(std::count(m_ringPassed.begin(), m_ringPassed.end(), true));
                char line[128];
                std::snprintf(line, sizeof(line), "SwingApp: course finished time=%.2f rings=%d/%zu.\n", m_courseTime,
                              passed, rings.size());
                DebugLog(line);
            }
        }
        if (m_player.Feet().y < m_stage.KillHeight()) {
            DebugLog("SwingApp: fell off the course, restarting.\n");
            Restart(m_paused);
        }
    }

    void SwingApp::RefreshCamera()
    {
        if (m_app && m_app->GetSceneGeneration() != m_sceneGeneration) {
            // scene.load replaced every object: the camera pointer is gone.
            m_sceneGeneration = m_app->GetSceneGeneration();
            m_camera = m_app->GetMainCamera();
        }
    }

    void SwingApp::UpdateCamera(float dt, bool snap)
    {
        // Also from Restart: R can come in after scene.load and before the next OnUpdate.
        RefreshCamera();
        if (snap) {
            m_follow.Snap(m_player.Feet());
        }
        else {
            m_follow.Update(dt, m_player.Feet());
        }
        if (!m_camera) {
            return;
        }
        const Vec3 position = m_follow.Position();
        const Vec3 forward = m_follow.Forward();
        m_camera->SetTarget(position.x, position.y, position.z);
        m_camera->SetYawPitch(std::atan2(forward.x, forward.z), -std::asin(std::clamp(forward.y, -1.0f, 1.0f)));
    }

    void SwingApp::OnUpdate(ApplicationCore& app, float deltaTime)
    {
        if (!InputSystem::Instance().IsWindowFocused() && (m_keys.wire || m_keys.space || m_keys.ctrl || m_keys.sprint)) {
            // The key-ups went to the other window: let go of everything, the wire included.
            const bool release = m_keys.wire;
            m_keys = Keys{};
            m_keys.releaseEdge = release;
        }
        RefreshCamera();
        const float dt = std::min(deltaTime, FIXED_DT * MAX_STEPS_PER_FRAME);
        if (!m_paused) {
            if (m_keys.wireEdge && m_camera) {
                m_player.FireWire(m_stage, m_follow.Position(), m_follow.Forward());
            }
            if (m_keys.releaseEdge) {
                m_player.ReleaseWire();
            }
            m_accumulator += dt;
            while (m_accumulator >= FIXED_DT) {
                FixedStep(InputFromKeys(), FIXED_DT);
                m_accumulator -= FIXED_DT;
            }
        }
        m_keys.wireEdge = false;
        m_keys.releaseEdge = false;
        UpdateCamera(dt, false);
        m_avatar.Tick(app, m_player, dt);
    }

    void SwingApp::OnRender(ApplicationCore& app)
    {
        if (!app.IsRendererReady()) {
            return;
        }
        app.RenderFrame();
    }

    void SwingApp::OnShutdown(ApplicationCore& app)
    {
        m_inputConnections.clear();
        app.ClearObjects();
        m_camera = nullptr;
    }

    std::string SwingApp::StatusLine() const
    {
        const int passed = static_cast<int>(std::count(m_ringPassed.begin(), m_ringPassed.end(), true));
        Vec3 anchor{};
        const bool aim = m_player.Aim(m_stage, m_follow.Position(), m_follow.Forward(), anchor);
        char tail[192];
        std::snprintf(tail, sizeof(tail), " rings=%d/%zu time=%.3f finished=%d paused=%d avatar=%d aim=%d", passed,
                      m_ringPassed.size(), m_courseTime, m_finished ? 1 : 0, m_paused ? 1 : 0,
                      m_avatar.Loaded() ? 1 : 0, aim ? 1 : 0);
        return "OK " + m_player.Status() + tail;
    }

    void SwingApp::RegisterCommands(ApplicationCore& app)
    {
        Debug::DebugCommandRegistry* registry = Tools::GetDebugCommandRegistry(app);
        if (!registry) {
            return;
        }
        registry->Register("swing.selftest", "- wire physics checks (pendulum period, energy, release, reel, ray/box)",
                           [](const std::vector<std::string>&) { return RunSwingSelfTest(); });
        registry->Register("swing.status", "- player state, wire, rings, course time",
                           [this](const std::vector<std::string>&) { return StatusLine(); });
        registry->Register("swing.reset", "[pause=0|1] - back to the start; pause=1 stops the live update (use swing.step)",
                           [this](const std::vector<std::string>& args) {
                               bool pause = false;
                               for (const std::string& arg : args) {
                                   if (arg == "pause=1") pause = true;
                                   else if (arg != "pause=0") return std::string("ERR usage: swing.reset [pause=0|1]");
                               }
                               Restart(pause);
                               return StatusLine();
                           });
        registry->Register("swing.fire", "[at=x,y,z] - hang the wire on a point, or shoot it at the crosshair",
                           [this](const std::vector<std::string>& args) {
                               bool ok = false;
                               if (args.empty()) {
                                   ok = m_player.FireWire(m_stage, m_follow.Position(), m_follow.Forward());
                               }
                               else if (args.size() == 1 && args[0].rfind("at=", 0) == 0) {
                                   float p[3];
                                   if (!Application::Debug::ParseFloat3(args[0].substr(3), p)) {
                                       return std::string("ERR usage: swing.fire [at=x,y,z]");
                                   }
                                   ok = m_player.AttachAt(m_stage, Vec3{ p[0], p[1], p[2] });
                               }
                               else {
                                   return std::string("ERR usage: swing.fire [at=x,y,z]");
                               }
                               return ok ? StatusLine() : std::string("ERR no target within the wire length");
                           });
        registry->Register("swing.release", "- let go of the wire",
                           [this](const std::vector<std::string>&) {
                               m_player.ReleaseWire();
                               return StatusLine();
                           });
        registry->Register("swing.step",
                           "seconds=<s> [stick=x,z] [reel=in|out] [sprint=1] [jump=1] - advance the player now "
                           "(world-space stick, max 10 s)",
                           [this](const std::vector<std::string>& args) {
                               constexpr const char* USAGE =
                                   "ERR usage: swing.step seconds=<s> [stick=x,z] [reel=in|out] [sprint=1] [jump=1]";
                               float seconds = 0.0f;
                               SwingInput input;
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
                                       if (!ParseFloats(value, xz, 2)) return std::string(USAGE);
                                       input.stickWorld = Vec3{ xz[0], 0.0f, xz[1] };
                                       if (Length(input.stickWorld) > 1.0f) input.stickWorld = Normalize(input.stickWorld);
                                   }
                                   else if (key == "reel" && (value == "in" || value == "out")) {
                                       input.reelIn = value == "in";
                                       input.reelOut = value == "out";
                                   }
                                   else if (key == "sprint" && value == "1") input.sprint = true;
                                   else if (key == "jump" && value == "1") input.jumpPressed = true;
                                   else return std::string(USAGE);
                               }
                               if (seconds <= 0.0f) {
                                   return std::string(USAGE);
                               }
                               const int steps = std::max(1, static_cast<int>(std::lround(seconds / FIXED_DT)));
                               for (int i = 0; i < steps; ++i) {
                                   FixedStep(input, FIXED_DT);
                                   input.jumpPressed = false;
                               }
                               return StatusLine();
                           });
    }

    void SwingApp::DrawOverlay()
    {
        if (!m_app) {
            return;
        }
        const EngineViewport view = m_app->GetActiveView();
        if (!view.camera || view.width <= 0.0f || view.height <= 0.0f) {
            return;
        }
        const ImVec2 viewPos(view.x, view.y);
        const ImVec2 viewSize(view.width, view.height);
        const Application::Graphics::RenderCameraProxy proxy = view.camera->BuildRenderCameraProxy(viewSize.x, viewSize.y);
        auto project = [&](const Vec3& p, ImVec2& out) {
            const float world[3] = { p.x, p.y, p.z };
            return Application::Debug::ProjectToOverlay(proxy, viewPos, viewSize, world, out);
        };
        ImDrawList* draw = ImGui::GetBackgroundDrawList();
        draw->PushClipRect(viewPos, ImVec2(viewPos.x + viewSize.x, viewPos.y + viewSize.y), true);

        // Rings: yellow until passed, then green.
        const std::vector<Checkpoint>& rings = m_stage.Checkpoints();
        for (size_t i = 0; i < rings.size(); ++i) {
            const Vec3 a = Normalize(Cross(rings[i].normal, Vec3{ 0.0f, 1.0f, 0.0f }), Vec3{ 1.0f, 0.0f, 0.0f });
            const Vec3 b = Cross(a, rings[i].normal);
            constexpr int SEGMENTS = 32;
            ImVec2 previous{};
            bool previousVisible = false;
            for (int s = 0; s <= SEGMENTS; ++s) {
                const float angle = 6.2831853f * static_cast<float>(s) / SEGMENTS;
                ImVec2 screen{};
                const bool visible =
                    project(rings[i].center + (a * std::cos(angle) + b * std::sin(angle)) * rings[i].radius, screen);
                if (visible && previousVisible) {
                    draw->AddLine(previous, screen, m_ringPassed[i] ? Rgba(80, 220, 110) : Rgba(255, 210, 60), 3.0f);
                }
                previous = screen;
                previousVisible = visible;
            }
        }

        // Wire.
        const Vec3 hand = m_player.Center() + Vec3{ 0.0f, HAND_HEIGHT, 0.0f };
        if (m_player.Wire().attached) {
            ImVec2 from{};
            ImVec2 to{};
            if (project(hand, from) && project(m_player.Wire().anchor, to)) {
                draw->AddLine(from, to, m_player.WireTaut() ? Rgba(240, 240, 255) : Rgba(160, 160, 180), 2.0f);
                draw->AddCircleFilled(to, 4.0f, Rgba(255, 120, 60));
            }
        }
        if (!m_avatar.Loaded()) {
            ImVec2 body{};
            if (project(m_player.Center(), body)) {
                draw->AddCircleFilled(body, 10.0f, Rgba(90, 160, 255));
            }
        }

        // Crosshair: orange when a shot would hit within the wire length.
        Vec3 anchor{};
        const bool canFire = m_player.Aim(m_stage, m_follow.Position(), m_follow.Forward(), anchor);
        const ImVec2 c(viewPos.x + viewSize.x * 0.5f, viewPos.y + viewSize.y * 0.5f);
        const ImU32 crossColor = canFire ? Rgba(255, 150, 40) : Rgba(255, 255, 255, 160);
        draw->AddLine(ImVec2(c.x - 10.0f, c.y), ImVec2(c.x - 3.0f, c.y), crossColor, 2.0f);
        draw->AddLine(ImVec2(c.x + 3.0f, c.y), ImVec2(c.x + 10.0f, c.y), crossColor, 2.0f);
        draw->AddLine(ImVec2(c.x, c.y - 10.0f), ImVec2(c.x, c.y - 3.0f), crossColor, 2.0f);
        draw->AddLine(ImVec2(c.x, c.y + 3.0f), ImVec2(c.x, c.y + 10.0f), crossColor, 2.0f);

        // HUD.
        const int passed = static_cast<int>(std::count(m_ringPassed.begin(), m_ringPassed.end(), true));
        char hud[160];
        std::snprintf(hud, sizeof(hud), "%s  %.2f s  rings %d/%zu  %s  %.1f m/s", m_finished ? "FINISH" : "TIME",
                      m_courseTime, passed, rings.size(), m_player.StateName(), Length(m_player.Velocity()));
        draw->AddText(ImGui::GetFont(), 22.0f, ImVec2(viewPos.x + 16.0f, viewPos.y + 12.0f), Rgba(255, 255, 255), hud);
        draw->AddText(ImVec2(viewPos.x + 16.0f, viewPos.y + 40.0f), Rgba(220, 220, 220, 200),
                      "WASD move  Shift sprint  Space jump / reel in  Ctrl reel out  E (hold) wire  RMB drag look  R restart");
        draw->PopClipRect();
    }

    void SwingApp::DrawSettingsTab()
    {
        UI::Text("%s", StatusLine().c_str() + 3);
        UI::SeparatorText("Wire / air");
        SwingSettings& swing = m_player.Settings();
        UI::SliderFloat("Gravity", &swing.gravity, -30.0f, -1.0f);
        UI::SliderFloat("Air Drag (1/s)", &swing.airDrag, 0.0f, 1.0f);
        UI::SliderFloat("Air Steering (m/s^2)", &swing.airAccel, 0.0f, 20.0f);
        UI::SliderFloat("Pump (m/s^2)", &swing.pumpAccel, 0.0f, 30.0f);
        UI::SliderFloat("Reel Speed (m/s)", &swing.reelSpeed, 0.5f, 30.0f);
        UI::SliderFloat("Max Wire Length (m)", &swing.maxWireLength, 5.0f, 100.0f);
        UI::SeparatorText("Ground");
        GroundSettings& ground = m_player.Ground();
        UI::SliderFloat("Run Speed", &ground.runSpeed, 1.0f, 20.0f);
        UI::SliderFloat("Sprint Speed", &ground.sprintSpeed, 1.0f, 30.0f);
        UI::SliderFloat("Jump Speed", &ground.jumpSpeed, 1.0f, 20.0f);
        UI::SliderFloat("Landing Halflife (s)", &ground.landingHalflife, 0.05f, 2.0f);
        UI::SliderFloat("Swing Ground Clearance (m)", &ground.swingClearance, 0.0f, 5.0f);
        if (UI::SmallButton("Restart (R)")) {
            Restart(false);
        }
    }
}

SASAMI_IMPLEMENT_APPLICATION(SasamiEngine::Sample::Swing::SwingApp, 1280, 720, L"Swing Wire Action Sample")
