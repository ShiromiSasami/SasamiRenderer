#include "CinemaApp.h"
#include "Application/Tools/AppTools.h"
#include "Application/Debug/DebugOverlays.h"

#include "ApplicationCore.h"
#include "ApplicationEntryPoint.h"
#include "Application/Debug/FrameRecorder.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "CinemaBeach.h"
#include "CausticEstimate.h"
#include "CinemaRocks.h"
#include "Application/Debug/KimodoMotionGenerator.h"
import Sasami.Common;
#include "Input/CameraInputBinding.h"
#include "Input/InputSystem.h"
#include "LoopedWaves.h"
#include "OceanShadingVertices.h"
#include "Object/StaticModel.h"
#include "Application/RenderTypes/Graphics.h"
#include "Application/RenderTypes/Materials.h"
#include "UI/ImGuiCoordinator.h"
#include "Application/RenderTypes/Ocean.h"
#include "imgui.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <string>
#include <vector>
#include "Application/UI/UIParts.h"
#include "Application/UI/UIButton.h"
#include "Application/UI/UIText.h"

namespace SasamiEngine::Sample::Cinema
{
    namespace
    {
        constexpr float kWorldSize = 160.0f;
        constexpr uint32_t kBeachResolution = 160;
        constexpr uint32_t kOceanResolution = 192;
        constexpr const char* kCausticUsage =
            "cinema.caustic 0|1|status|check [d=M] | [strength=S] [gain=G] [depth=M] [absorb=0|1]";
        constexpr float kPi = 3.14159265358979f;
        constexpr const char* kUnderwaterUsage =
            "cinema.underwater 0|1|status | [scatter=PER_M] [dist=M]";
        constexpr const char* kWavesUsage =
            "cinema.waves status|selftest | [0|1] [bins=N] [dirs=N] [steep=S] [chop=L] [seed=N]";
        constexpr const char* kRippleUsage =
            "cinema.ripple 0|1|status|check | [strength=S] [patch=M] [wind=V] [dir=DEG] [slope=R] [cut=M] [second=K] [weight=W] [res=N]";

        double NowMs()
        {
            using Clock = std::chrono::steady_clock;
            return std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count();
        }
    }

    void CinemaApp::OnInit(ApplicationCore& app)
    {
        m_camera = app.CreateCameraObject();
        if (!m_camera || !app.SetMainCamera(m_camera))
        {
            DebugLog("CinemaApp: Camera setup failed.\n");
            app.RequestQuit();
            return;
        }
        ApplyShotCamera();
        m_camera->SetMoveSpeed(5.0f);
        m_camera->SetClipPlanes(0.05f, 1000.0f);

        app.UseDefaultRenderNodePreset();
        m_sky.Init(app);
        app.SetUseMeshShader(false);
        app.SetBloomEnabled(true);
        app.SetBloomIntensity(0.6f);

        m_beachModel = app.CreateStaticModel();
        m_waterModel = app.CreateStaticModel();
        m_seatModel = app.CreateStaticModel();
        if (!m_beachModel || !m_waterModel || !m_seatModel)
        {
            DebugLog("CinemaApp: Model creation failed.\n");
            app.RequestQuit();
            return;
        }

        m_beachModel->AddStaticMesh(BuildCinemaBeachMesh(kWorldSize, kBeachResolution),
                                    MakeOpaqueSurfaceMaterial(0.76f, 0.68f, 0.50f, 0.95f, 0.0f));

        StaticModel::BoxDesc seat;
        // Long side along z, so a person sitting on it faces the sea (-x, downhill).
        seat.width = 0.6f;
        seat.height = 0.45f;
        seat.depth = 1.2f;
        seat.material = MakeOpaqueSurfaceMaterial(0.35f, 0.25f, 0.18f, 0.8f, 0.0f);
        m_seatModel->AddBox(seat);
        const float seatX = m_shot.seatPosition[0];
        const float seatZ = m_shot.seatPosition[2];
        m_seatModel->SetTranslation(seatX, CinemaSeaBedHeight(seatX, seatZ) + 0.225f, seatZ);
        if (m_characterOn && !BuildCharacter(app, m_characterError))
        {
            DebugLog(("CinemaApp: character: " + m_characterError + "\n").c_str());
        }

        std::vector<CinemaRock> rocks = MakeCinemaRocks();
        m_rockModel = app.CreateStaticModel();
        if (m_rockModel)
        {
            m_rockModel->AddStaticMesh(BuildCinemaRockMesh(rocks), MakeOpaqueSurfaceMaterial(1.0f, 1.0f, 1.0f, 0.7f, 0.0f));
        }

        RebuildWaves();
        ConfigureRipples(app);

        Application::Ocean::OceanSurfaceSettings oceanSettings;
        oceanSettings.size = kWorldSize;
        oceanSettings.resolution = kOceanResolution;
        m_ocean.Configure(oceanSettings, &CinemaSeaBedHeight);
        m_ocean.Update(m_waves, 0.0f, 0.0f, nullptr);
        PushWaterMesh(app);

        m_surfFoam.Init(app, oceanSettings, &CinemaSeaBedHeight, std::move(rocks));

        m_inputConnections = ConnectCameraInput([this]() { return m_camera; });
        RegisterCommands(app);
        m_sky.LoadStarCatalog(app);
        ImGuiCoordinator::Instance().RegisterTab("Cinema", "Cinema", "Shot", [this, &app]() { DrawCinemaTab(app); });
        ImGuiCoordinator::Instance().RegisterOverlay([this, &app]() { m_cameraPath.DrawOverlay(app, m_time, m_shot.loopSeconds); });
    }

    void CinemaApp::OnUpdate(ApplicationCore& app, float deltaTime)
    {
        if (m_camera)
        {
            m_camera->Update(deltaTime);
        }
        m_sky.Tick(app, deltaTime, SkyClock());
        m_cameraPath.Follow(app, m_camera, m_time, m_shot.loopSeconds);
        m_motion.Update(app, deltaTime);
        if (!m_waterModel)
        {
            return;
        }
        if (app.GetEditorMode() == EditorMode::Edit)
        {
            // Edit holds the game time; the timeline slider moves it (waves only: the surf foam is a
            // simulation and keeps its state).
            if (m_editScrubbed)
            {
                m_ocean.Update(m_waves, m_time, 0.0f, nullptr);
                m_editScrubbed = false;
            }
        }
        else if (!m_paused)
        {
            StepOcean(deltaTime);
        }
        m_character.Update(app, m_time, m_shot.loopSeconds);
        m_surfFoam.WriteVertices(app);
        if (m_forwardWater)
        {
            if (!WriteWaterVertices(app) && !m_forwardWaterFailed)
            {
                PushWaterMesh(app);
            }
            PushRipples(app);
            return;
        }
        const bool known = m_waterMeshIndex != SIZE_MAX;
        if (!WriteWaterVertices(app) && known)
        {
            PushWaterMesh(app);
        }
    }

    void CinemaApp::OnEditorModeChanged(ApplicationCore& app, EditorMode from, EditorMode to)
    {
        (void)app;
        if (to == EditorMode::Play)
        {
            // Play starts at the head of the shot: loop time 0 and the day cycle's start hour. The edit
            // timeline is kept and comes back on Stop.
            m_editTime = m_time;
            m_sky.OnPlayStart();
            m_time = 0.0f;
            m_paused = false;
        }
        else if (from == EditorMode::Play)
        {
            m_time = m_editTime;
            m_sky.OnPlayStop();
            m_editScrubbed = true;
        }
    }

    void CinemaApp::OnRender(ApplicationCore& app)
    {
        if (!app.IsRendererReady())
        {
            return;
        }
        app.RenderFrame();
    }

    void CinemaApp::OnShutdown(ApplicationCore& app)
    {
        m_inputConnections.clear();
        m_sky.Shutdown();
        app.ClearOceanSurfaceMesh();
        app.ClearFoamSprites();
        app.ClearObjects();
        m_character.Forget();
        m_motion.Forget();
        m_camera = nullptr;
        m_beachModel = nullptr;
        m_waterModel = nullptr;
        m_seatModel = nullptr;
        m_rockModel = nullptr;
        m_surfFoam.Forget();
    }

    void CinemaApp::ApplyShotCamera()
    {
        if (!m_camera)
        {
            return;
        }
        m_camera->SetTarget(m_shot.cameraPosition[0], m_shot.cameraPosition[1], m_shot.cameraPosition[2]);
        m_camera->SetYawPitch(m_shot.cameraYaw, m_shot.cameraPitch);
    }

    void CinemaApp::RebuildWaves()
    {
        Application::Ocean::WindWaveSpectrumSettings spec;
        // ~1 m swell (JONSWAP growth law: Hs 0.97 m, peak 29 m / 4.3 s); at 7 m/s and the default
        // 5 km fetch the sea was 0.25 m and read as flat across the 160 m shot (Discord 2026-10-28).
        spec.windSpeed = 11.0f;
        spec.fetch = 30000.0f;
        spec.windDirectionDeg = 0.0f;
        if (m_naturalWaves)
        {
            spec.swellWaves = m_waveBins;
            spec.directionalSamples = m_waveDirections;
            spec.spreadSteepness = m_waveSteepness;
            spec.seed = m_waveSeed;
        }
        Application::Ocean::WindWaveSpectrumInfo info;
        m_waves.SetWaves(QuantizeWavesToLoop(Application::Ocean::BuildWindWaves(spec, &info), m_shot.loopSeconds));
        m_waves.SetChoppiness(m_naturalWaves ? m_waveChop : 0.0f);
        m_loopError = MeasureLoopHeightError(m_waves, m_shot.loopSeconds);
    }

    void CinemaApp::StepOcean(float dt)
    {
        const double start = NowMs();
        if (m_shot.loopSeconds > 0.0f)
        {
            m_time = std::fmod(m_time + dt, m_shot.loopSeconds);
        }
        m_ocean.Update(m_waves, m_time, dt, nullptr);
        m_oceanMs = float(NowMs() - start);
        m_surfFoam.Step(m_waves, m_time, dt, m_shot.loopSeconds, m_shot.fps);
        m_updateMs = float(NowMs() - start);
    }

    void CinemaApp::PushWaterMesh(ApplicationCore& app)
    {
        const double start = NowMs();
        m_waterModel->ClearModel();
        if (m_forwardWater)
        {
            // The deferred mesh is gone (ClearModel above); the forward pass draws the sea.
            app.InvalidateRenderObjects();
            m_waterMeshIndex = SIZE_MAX;
            const Mesh& mesh = m_ocean.GetMesh();
            PackOceanShadingVertices(mesh, m_ocean.Foam(), &CinemaSeaBedHeight, 0.0f, m_shadingVertices);
            m_forwardWaterFailed = !app.SetOceanSurfaceMesh(
                m_shadingVertices.data(), m_shadingVertices.size(), mesh.indices.data(), mesh.indices.size());
            if (m_forwardWaterFailed)
            {
                DebugLog("CinemaApp: SetOceanSurfaceMesh failed; the sea is not drawn.\n");
            }
            if (!m_forwardWaterFailed && !UploadWaterHeights(app))
            {
                DebugLog("CinemaApp: UpdateOceanSurfaceHeights failed; no caustics under the water.\n");
            }
            ++m_fullPushes;
            m_pushMs = float(NowMs() - start);
            return;
        }
        app.ClearOceanSurfaceMesh();
        const float color[3] = { 0.03f, 0.18f, 0.24f };
        SurfaceMaterial water = MakeOpaqueSurfaceMaterial(1.0f, 1.0f, 1.0f, 0.12f, 0.0f);
        for (int c = 0; c < 3; ++c)
        {
            water.emissive[c] = color[c] * 0.6f;
        }
        m_waterModel->AddStaticMesh(m_ocean.GetMesh(), water);
        // Rewritten in place by UpdateStaticMeshVertices, so its vertex buffer must stay CpuToGpu.
        m_waterModel->SetDynamicVertices(0, true);
        app.InvalidateRenderObjects();
        m_waterMeshIndex = SIZE_MAX;
        ++m_fullPushes;
        m_pushMs = float(NowMs() - start);
    }

    bool CinemaApp::WriteWaterVertices(ApplicationCore& app)
    {
        const double start = NowMs();
        const Mesh& mesh = m_ocean.GetMesh();
        if (m_forwardWater)
        {
            if (!app.HasOceanSurfaceMesh())
            {
                return false;
            }
            PackOceanShadingVertices(mesh, m_ocean.Foam(), &CinemaSeaBedHeight, 0.0f, m_shadingVertices);
            const bool ok = app.UpdateOceanSurfaceVertices(m_shadingVertices.data(), m_shadingVertices.size()) &&
                            UploadWaterHeights(app);
            m_pushMs = float(NowMs() - start);
            return ok;
        }
        if (m_waterMeshIndex == SIZE_MAX)
        {
            m_waterMeshIndex = app.FindSubmittedMesh(mesh);
            if (m_waterMeshIndex == SIZE_MAX)
            {
                return false;
            }
        }
        const bool ok = app.UpdateSubmittedMeshVertices(m_waterMeshIndex, mesh);
        if (!ok)
        {
            m_waterMeshIndex = SIZE_MAX;
        }
        m_pushMs = float(NowMs() - start);
        return ok;
    }

    bool CinemaApp::BuildCharacter(ApplicationCore& app, std::string& error)
    {
        if (m_motion.IsShown())
        {
            // Same meshes: FindSubmittedMesh could not tell the two avatars apart.
            error = "cinema.motion is shown; cinema.motion off first";
            return false;
        }
        const float seatX = m_characterOnGround ? m_characterGround[0] : m_shot.seatPosition[0];
        const float seatZ = m_characterOnGround ? m_characterGround[1] : m_shot.seatPosition[2];
        CinemaCharacter::Placement placement;
        placement.seatTop[0] = seatX;
        // On the sand the hip joints sit ~0.1 m above it (the buttocks below them touch the ground).
        placement.seatTop[1] = CinemaSeaBedHeight(seatX, seatZ) + (m_characterOnGround ? 0.0f : 0.45f);
        placement.seatTop[2] = seatZ;
        placement.thighClearance = m_characterOnGround ? 0.10f : 0.07f;
        // Seaward = downhill of the sand at the seat (central differences), turned by the user yaw.
        const float h = 0.5f;
        float dx = -(CinemaSeaBedHeight(seatX + h, seatZ) - CinemaSeaBedHeight(seatX - h, seatZ));
        float dz = -(CinemaSeaBedHeight(seatX, seatZ + h) - CinemaSeaBedHeight(seatX, seatZ - h));
        const float yaw = m_characterYawDeg * kPi / 180.0f;
        placement.facing[0] = std::cos(yaw) * dx - std::sin(yaw) * dz;
        placement.facing[1] = std::sin(yaw) * dx + std::cos(yaw) * dz;
        error.clear();
        return m_character.Build(app, placement, m_sitPose, error);
    }

    std::string CinemaApp::CharacterCommand(ApplicationCore& app, const std::vector<std::string>& args)
    {
        const char* usage = "ERR usage: cinema.character on|off|status | ground|bench | idlecheck | [at=x,z] [yaw=DEG] [hip=DEG] [knee=DEG] [arm=DEG] [fwd=DEG] [elbow=DEG] [wrap=DEG] [lean=DEG] [head=DEG] [breath=DEG] [hair=DEG]";
        if (args.size() == 1 && args[0] == "idlecheck")
        {
            return m_character.IdleCheck(m_shot.loopSeconds);
        }
        bool rebuild = false;
        IdleMotionParams idle = m_character.Idle();
        bool idleChanged = false;
        for (const std::string& arg : args)
        {
            if (arg == "status")
            {
                continue;
            }
            if (arg == "on" || arg == "off")
            {
                if (arg == "on" && m_motion.IsShown())
                {
                    // Same meshes: FindSubmittedMesh could not tell the two avatars apart.
                    return "ERR cinema.motion is shown; cinema.motion off first";
                }
                m_characterOn = (arg == "on");
                rebuild = true;
                continue;
            }
            if (arg == "ground" || arg == "bench")
            {
                // Switching places also switches to that place's preset pose.
                m_characterOnGround = (arg == "ground");
                m_sitPose = m_characterOnGround ? SitPoseParams::HugKnees() : SitPoseParams{};
                rebuild = true;
                continue;
            }
            std::map<std::string, std::string> values;
            if (!Debug::ParseKeyValues({ arg }, { "at", "yaw", "hip", "knee", "arm", "fwd", "elbow", "wrap", "lean", "head", "breath", "hair" }, values))
            {
                return usage;
            }
            for (const auto& [key, text] : values)
            {
                if (key == "at")
                {
                    float x = 0.0f;
                    float z = 0.0f;
                    if (sscanf_s(text.c_str(), "%f,%f", &x, &z) != 2)
                    {
                        return "ERR bad at (x,z)";
                    }
                    m_characterGround[0] = x;
                    m_characterGround[1] = z;
                    rebuild = true;
                    continue;
                }
                const std::optional<float> parsed = Debug::ParseFloat(text);
                if (!parsed)
                {
                    return "ERR bad " + key;
                }
                if (key == "breath" || key == "hair")
                {
                    // Idle motion amplitude: re-posed in place, no rebuild. NaN would reach every vertex.
                    const std::optional<float> finite = Debug::ParseFiniteFloat(text);
                    if (!finite)
                    {
                        return "ERR bad " + key;
                    }
                    (key == "breath" ? idle.breathDeg : idle.hairDeg) = *finite;
                    idleChanged = true;
                    continue;
                }
                float& target = key == "yaw" ? m_characterYawDeg
                    : key == "hip" ? m_sitPose.hipFlex
                    : key == "knee" ? m_sitPose.kneeFlex
                    : key == "arm" ? m_sitPose.armDown
                    : key == "fwd" ? m_sitPose.armForward
                    : key == "wrap" ? m_sitPose.forearmWrap
                    : key == "elbow" ? m_sitPose.elbowFlex
                    : key == "lean" ? m_sitPose.spineLean
                    : m_sitPose.headTilt;
                target = *parsed;
                rebuild = true;
            }
        }
        if (idleChanged)
        {
            m_character.SetIdle(idle);
        }
        if (rebuild)
        {
            if (!m_characterOn)
            {
                m_character.Remove(app);
            }
            else if (!BuildCharacter(app, m_characterError))
            {
                return "ERR " + m_characterError;
            }
        }
        char line[256];
        std::snprintf(line, sizeof(line), " on=%d place=%s at=%.2f,%.2f yaw=%.0f hip=%.0f knee=%.0f arm=%.0f fwd=%.0f elbow=%.0f wrap=%.0f lean=%.0f head=%.0f",
            m_characterOn ? 1 : 0, m_characterOnGround ? "ground" : "bench", m_characterGround[0], m_characterGround[1],
            m_characterYawDeg, m_sitPose.hipFlex, m_sitPose.kneeFlex, m_sitPose.armDown, m_sitPose.armForward,
            m_sitPose.elbowFlex, m_sitPose.forearmWrap, m_sitPose.spineLean, m_sitPose.headTilt);
        return "OK " + m_character.Status() + line;
    }

    std::string CinemaApp::MotionCommand(ApplicationCore& app, const std::vector<std::string>& args)
    {
        const char* usage = "ERR usage: cinema.motion load <bvh> [at=x,z] [yaw=DEG] [root=0|1] | play | pause | time <s> | speed <x> | spring on|off|selftest | off | status | selftest";
        if (args.empty() || args[0] == "status")
        {
            return "OK " + m_motion.Status();
        }
        const std::string& verb = args[0];
        if (verb == "selftest")
        {
            return Gameplay::RunMotionRetargetSelfTest();
        }
        if (verb == "play" || verb == "pause")
        {
            m_motion.SetPlaying(verb == "play");
            return "OK " + m_motion.Status();
        }
        if (verb == "off")
        {
            m_motion.Remove(app);
            return "OK " + m_motion.Status();
        }
        if (verb == "spring")
        {
            if (args.size() == 2 && args[1] == "selftest")
            {
                return Gameplay::RunSpringBoneSelfTest();
            }
            if (args.size() != 2 || (args[1] != "on" && args[1] != "off"))
            {
                return usage;
            }
            m_motion.SetSprings(args[1] == "on");
            return "OK " + m_motion.Status();
        }
        if (verb == "time" || verb == "speed")
        {
            const std::optional<float> value = args.size() == 2 ? Debug::ParseFiniteFloat(args[1]) : std::nullopt;
            if (!value)
            {
                return usage;
            }
            if (verb == "time")
            {
                m_motion.SetTime(*value);
            }
            else
            {
                m_motion.SetSpeed(*value);
            }
            return "OK " + m_motion.Status();
        }
        if (verb != "load" || args.size() < 2)
        {
            return usage;
        }
        std::filesystem::path path(args[1]);
        if (path.is_relative())
        {
            path = Debug::KimodoMotionGenerator::FindRepoRoot() / path;
        }
        float x = m_characterGround[0];
        float z = m_characterGround[1];
        float yawDeg = 0.0f;
        bool rootMotion = false;   // in place by default: the clip loops on one spot
        std::map<std::string, std::string> values;
        if (!Debug::ParseKeyValues(std::vector<std::string>(args.begin() + 2, args.end()), { "at", "yaw", "root" }, values))
        {
            return usage;
        }
        for (const auto& [key, text] : values)
        {
            if (key == "at")
            {
                if (sscanf_s(text.c_str(), "%f,%f", &x, &z) != 2 || !std::isfinite(x) || !std::isfinite(z))
                {
                    return "ERR bad at (x,z)";
                }
                continue;
            }
            const std::optional<float> parsed = Debug::ParseFiniteFloat(text);
            if (!parsed)
            {
                return "ERR bad " + key;
            }
            if (key == "yaw")
            {
                yawDeg = *parsed;
            }
            else
            {
                rootMotion = *parsed != 0.0f;
            }
        }
        CinemaMotionActor::Placement placement;
        placement.position[0] = x;
        placement.position[1] = CinemaSeaBedHeight(x, z);
        placement.position[2] = z;
        placement.yawRad = yawDeg * kPi / 180.0f;
        std::string error;
        if (!m_motion.Load(app, path.string(), placement, rootMotion, error))
        {
            return "ERR " + error;
        }
        // The seated avatar shares the meshes (see CinemaMotionActor); it goes while the motion plays.
        // Removed only after a successful load, so a bad path keeps it; both reach the scene at the next sync.
        m_characterOn = false;
        m_character.Remove(app);
        return "OK " + m_motion.Status();
    }

    void CinemaApp::WarmUpOcean()
    {
        const float dt = 1.0f / (std::max)(m_shot.fps, 1.0f);
        const int steps = int(std::lround(m_shot.loopSeconds * m_shot.fps));
        m_time = 0.0f;
        m_surfFoam.Clear();
        for (int i = 0; i < steps; ++i)
        {
            StepOcean(dt);
        }
        m_time = 0.0f;
    }

    void CinemaApp::RegisterCommands(ApplicationCore& app)
    {
        Debug::DebugCommandRegistry* registry = Tools::GetDebugCommandRegistry(app);
        if (!registry)
        {
            return;
        }

        registry->Register("cinema.status", "cinema.status",
            [this, &app](const std::vector<std::string>&) -> std::string
            {
                char tail[64];
                std::snprintf(tail, sizeof(tail), " recording=%d paused=%d",
                    Tools::GetDebugOverlays(app).GetFrameRecorder().IsRecording() ? 1 : 0, m_paused ? 1 : 0);
                return StatusLine() + tail;
            });

        registry->Register("cinema.pause", "cinema.pause 0|1",
            [this](const std::vector<std::string>& args) -> std::string
            {
                if (args.size() != 1)
                {
                    return "ERR usage: cinema.pause 0|1";
                }
                const std::optional<int> value = Debug::ParseInt(args[0]);
                if (!value || (*value != 0 && *value != 1))
                {
                    return "ERR usage: cinema.pause 0|1";
                }
                m_paused = (*value == 1);
                return "OK";
            });

        registry->Register("cinema.record", "cinema.record <dir> [seconds=S] [fps=F] | stop | status",
            [this, &app](const std::vector<std::string>& args) -> std::string
            {
                return RecordCommand(app, args);
            });

        registry->Register("cinema.character",
            "cinema.character on|off|status | ground|bench | [at=x,z] [yaw=DEG] [hip=DEG] [knee=DEG] [arm=DEG] [fwd=DEG] [elbow=DEG] [wrap=DEG] [lean=DEG] [head=DEG]",
            [this, &app](const std::vector<std::string>& args) -> std::string
            {
                return CharacterCommand(app, args);
            });

        registry->Register("cinema.motion",
            "cinema.motion load <bvh> [at=x,z] [yaw=DEG] [root=0|1] | play | pause | time <s> | speed <x> | spring on|off|selftest | off | status | selftest",
            [this, &app](const std::vector<std::string>& args) -> std::string
            {
                return MotionCommand(app, args);
            });

        registry->Register("cinema.water",
            "cinema.water forward|deferred|status | [rough=R] [refract=S] [shore=D] [sss=K] [foam=B] [absorb=r,g,b] [scatter=r,g,b] [under=0|1]",
            [this, &app](const std::vector<std::string>& args) -> std::string
            {
                return WaterCommand(app, args);
            });

        registry->Register("cinema.surf", "cinema.surf 0|1|status | draw sprite|mesh | parallel 0|1 | fizz 0|1 | thick 0|1 [k=K] [t0=T] | check [steps] | spritecheck | [rock=K] [shore=K] [cohesion=S] [radius=R]",
            [this, &app](const std::vector<std::string>& args) -> std::string
            {
                return m_surfFoam.Command(app, args, m_waves, m_shot.fps);
            });

        registry->Register("cinema.ripple", kRippleUsage,
            [this, &app](const std::vector<std::string>& args) -> std::string
            {
                return RippleCommand(app, args);
            });

        registry->Register("cinema.caustic", kCausticUsage,
            [this, &app](const std::vector<std::string>& args) -> std::string
            {
                return CausticCommand(app, args);
            });

        registry->Register("cinema.time", CinemaSkyController::TimeUsage(),
            [this, &app](const std::vector<std::string>& args) -> std::string
            {
                return m_sky.TimeCommand(app, args, SkyClock());
            });

        registry->Register("cinema.ocean", "cinema.ocean status | parallel 0|1 | check",
            [this](const std::vector<std::string>& args) -> std::string
            {
                return OceanCommand(args);
            });

        registry->Register("cinema.waves", kWavesUsage,
            [this](const std::vector<std::string>& args) -> std::string
            {
                return WavesCommand(args);
            });

        registry->Register("cinema.underwater", kUnderwaterUsage,
            [&app](const std::vector<std::string>& args) -> std::string
            {
                return UnderwaterCommand(app, args);
            });

        registry->Register("cinema.sky", CinemaSkyController::SkyUsage(),
            [this, &app](const std::vector<std::string>& args) -> std::string
            {
                return m_sky.SkyCommand(app, args, SkyClock());
            });

        registry->Register("cinema.path", CinemaCameraPath::Usage(),
            [this, &app](const std::vector<std::string>& args) -> std::string
            {
                return m_cameraPath.Command(app, m_camera, args, m_shot.loopSeconds);
            });

        registry->Register("cinema.shot", "cinema.shot",
            [this](const std::vector<std::string>&) -> std::string
            {
                ApplyShotCamera();
                return "OK";
            });
    }

    std::string CinemaApp::StatusLine() const
    {
        const Application::Ocean::OceanSurfaceStats& stats = m_ocean.Stats();
        char buffer[256];
        std::snprintf(buffer, sizeof(buffer),
            "OK time=%.2f loop=%.1f fps=%.1f loopErr=%.5f verts=%u foamVerts=%u updateMs=%.2f pushMs=%.2f fullPushes=%u water=%s",
            m_time, m_shot.loopSeconds, ImGui::GetIO().Framerate, m_loopError,
            unsigned(stats.vertices), unsigned(stats.foamVertices), m_updateMs, m_pushMs, unsigned(m_fullPushes),
            m_forwardWater ? (m_forwardWaterFailed ? "forward(failed)" : "forward") : "deferred");
        return buffer;
    }

    std::string CinemaApp::RecordCommand(ApplicationCore& app, const std::vector<std::string>& args)
    {
        Debug::FrameRecorder& recorder = Tools::GetDebugOverlays(app).GetFrameRecorder();
        // The registry passes the arguments without the command name.
        if (args.empty())
        {
            return "ERR usage: cinema.record <dir> [seconds=S] [fps=F] | stop | status";
        }
        if (args[0] == "stop")
        {
            return recorder.Stop(app);
        }
        if (args[0] == "status")
        {
            return recorder.Status();
        }
        if (recorder.IsRecording())
        {
            return "ERR already recording";
        }

        std::vector<std::string> options(args.begin() + 1, args.end());
        std::map<std::string, std::string> values;
        if (!Debug::ParseKeyValues(options, { "seconds", "fps" }, values))
        {
            return "ERR usage: cinema.record <dir> [seconds=S] [fps=F]";
        }

        float seconds = m_shot.loopSeconds;
        float fps = m_shot.fps;
        const auto secondsIt = values.find("seconds");
        if (secondsIt != values.end())
        {
            const std::optional<float> parsed = Debug::ParsePositiveFloat(secondsIt->second);
            if (!parsed)
            {
                return "ERR bad seconds";
            }
            seconds = *parsed;
            m_shot.loopSeconds = seconds;
            RebuildWaves();
            ConfigureRipples(app);
        }
        const auto fpsIt = values.find("fps");
        if (fpsIt != values.end())
        {
            const std::optional<float> parsed = Debug::ParsePositiveFloat(fpsIt->second);
            if (!parsed)
            {
                return "ERR bad fps";
            }
            fps = *parsed;
        }
        m_shot.fps = fps;

        WarmUpOcean();
        m_paused = false;
        // Debug commands run after OnUpdate, so this frame (frame_000000) would otherwise show the vertices
        // written before the warm-up instead of t = 0 (measured: frame 0 -> 1 differed 5.2 vs ~0.3 between
        // neighbours).
        m_surfFoam.WriteVertices(app);
        // Same for the camera: OnUpdate placed it at the pre-warm-up loop time.
        m_cameraPath.Follow(app, m_camera, m_time, m_shot.loopSeconds);
        // And the seated character's idle pose.
        m_character.Update(app, m_time, m_shot.loopSeconds);
        WriteWaterVertices(app);
        if (m_forwardWater)
        {
            PushRipples(app);
        }

        Debug::FrameRecorderSettings settings;
        settings.directory = args[0];
        settings.fps = fps;
        settings.maxFrames = uint32_t(std::lround(seconds * fps));
        settings.hideUi = true;
        return recorder.Start(app, settings) + " loopErr=" + Debug::FormatFloat(m_loopError);
    }

    std::string CinemaApp::WaterCommand(ApplicationCore& app, const std::vector<std::string>& args)
    {
        if (args.size() == 1 && (args[0] == "forward" || args[0] == "deferred"))
        {
            m_forwardWater = (args[0] == "forward");
            m_forwardWaterFailed = false;
            PushWaterMesh(app);
            return std::string("OK water=") + args[0] + " inGraph=" + (app.IsOceanSurfaceInGraph() ? "1" : "0");
        }
        OceanSurfaceShading shading = app.GetOceanSurfaceShading();
        if (!args.empty() && args[0] != "status")
        {
            std::map<std::string, std::string> values;
            if (!Debug::ParseKeyValues(args, { "rough", "refract", "shore", "sss", "foam", "absorb", "scatter", "under",
                                               "depth", "sigmas", "g", "maxpath" }, values))
            {
                return "ERR usage: cinema.water forward|deferred|status | [rough=R] [refract=S] [shore=D] [sss=K] [foam=B] [absorb=r,g,b] [scatter=r,g,b] [under=0|1]"
                       " [depth=0|1] [sigmas=r,g,b] [g=G] [maxpath=M]";
            }
            const std::pair<const char*, float*> scalars[] = {
                { "rough", &shading.roughness }, { "refract", &shading.refractionStrength },
                { "shore", &shading.shoreFadeDepth }, { "sss", &shading.sssStrength }, { "foam", &shading.foamBrightness },
                { "maxpath", &shading.maxPath },
            };
            for (const auto& [key, target] : scalars)
            {
                const auto it = values.find(key);
                if (it == values.end())
                {
                    continue;
                }
                const std::optional<float> parsed = Debug::ParseFloat(it->second);
                if (!parsed || *parsed < 0.0f)
                {
                    return std::string("ERR bad ") + key;
                }
                *target = *parsed;
            }
            const std::pair<const char*, float*> triples[] = {
                { "absorb", shading.absorption }, { "scatter", shading.scatterColor }, { "sigmas", shading.scattering },
            };
            for (const auto& [key, target] : triples)
            {
                const auto it = values.find(key);
                if (it == values.end())
                {
                    continue;
                }
                float parsed[3];
                if (!Debug::ParseFloat3(it->second, parsed))
                {
                    return std::string("ERR bad ") + key;
                }
                std::copy(parsed, parsed + 3, target);
            }
            if (const auto it = values.find("under"); it != values.end())
            {
                if (it->second != "0" && it->second != "1")
                {
                    return "ERR bad under";
                }
                shading.undersideWindow = (it->second == "1");
            }
            if (const auto it = values.find("depth"); it != values.end())
            {
                if (it->second != "0" && it->second != "1")
                {
                    return "ERR bad depth";
                }
                shading.depthScattering = (it->second == "1");
            }
            if (const auto it = values.find("g"); it != values.end())
            {
                const std::optional<float> parsed = Debug::ParseFloat(it->second);
                if (!parsed || *parsed <= -0.99f || *parsed >= 0.99f)
                {
                    return "ERR bad g (-0.99..0.99)";
                }
                shading.phaseG = *parsed;
            }
            app.SetOceanSurfaceShading(shading);
        }
        char buffer[512];
        std::snprintf(buffer, sizeof(buffer),
            "OK water=%s inGraph=%d rough=%.3f refract=%.3f shore=%.2f sss=%.2f foam=%.2f absorb=%.3f,%.3f,%.3f scatter=%.3f,%.3f,%.3f under=%d"
            " depth=%d sigmas=%.4f,%.4f,%.4f g=%.2f maxpath=%.1f",
            m_forwardWater ? "forward" : "deferred", app.IsOceanSurfaceInGraph() ? 1 : 0, shading.roughness,
            shading.refractionStrength, shading.shoreFadeDepth, shading.sssStrength, shading.foamBrightness,
            shading.absorption[0], shading.absorption[1], shading.absorption[2],
            shading.scatterColor[0], shading.scatterColor[1], shading.scatterColor[2], shading.undersideWindow ? 1 : 0,
            shading.depthScattering ? 1 : 0, shading.scattering[0], shading.scattering[1], shading.scattering[2], shading.phaseG,
            shading.maxPath);
        return buffer;
    }

    void CinemaApp::ConfigureRipples(ApplicationCore& app)
    {
        m_rippleSettings.loopSeconds = m_shot.loopSeconds;
        m_ripples.Configure(m_rippleSettings);
        m_rippleParams.patchSize = m_rippleSettings.patchSize;
        m_rippleParams.slopeVariance = m_ripples.Stats().slopeVariance;
        app.SetOceanSurfaceRippleParams(m_rippleParams);
    }

    void CinemaApp::PushRipples(ApplicationCore& app)
    {
        if (!m_rippleParams.enabled || !m_ripples.IsConfigured())
        {
            return;
        }
        const double start = NowMs();
        // Same clock as the vertices, so the ripples loop with the swell.
        m_ripples.Evaluate(m_time);
        const bool ok = app.UpdateOceanSurfaceRipples(m_ripples.Slopes().data(), m_rippleSettings.resolution);
        if (!ok && !m_rippleUploadFailed)
        {
            DebugLog("CinemaApp: UpdateOceanSurfaceRipples failed; the water has no ripples.\n");
        }
        m_rippleUploadFailed = !ok;
        m_ripplePushMs = float(NowMs() - start);
    }

    std::string CinemaApp::RippleCommand(ApplicationCore& app, const std::vector<std::string>& args)
    {
        if (!args.empty() && (args[0] == "0" || args[0] == "1"))
        {
            m_rippleParams.enabled = (args[0] == "1");
            app.SetOceanSurfaceRippleParams(m_rippleParams);
        }
        else if (!args.empty() && args[0] == "check")
        {
            const LoopedRippleCheck check = CheckLoopedRipples(m_rippleSettings, m_time);
            const bool pass = check.fftMaxError <= 1e-3f && check.loopMaxError <= 1e-3f && check.parallelMaxError == 0.0f;
            char buffer[160];
            std::snprintf(buffer, sizeof(buffer), "%s fftErr=%.3g loopErr=%.3g parallelErr=%.3g",
                pass ? "OK" : "FAIL", check.fftMaxError, check.loopMaxError, check.parallelMaxError);
            return buffer;
        }
        else if (!args.empty() && args[0] != "status")
        {
            std::map<std::string, std::string> values;
            if (!Debug::ParseKeyValues(args, { "strength", "patch", "wind", "dir", "slope", "cut", "second", "weight", "res" }, values))
            {
                return std::string("ERR usage: ") + kRippleUsage;
            }
            LoopedRippleSettings settings = m_rippleSettings;
            OceanRippleParams params = m_rippleParams;
            struct Key { const char* name; float* target; float minValue; float maxValue; };
            const Key keys[] = {
                { "strength", &params.strength, 0.0f, 100.0f },
                { "second", &params.secondScale, 1e-3f, 100.0f },
                { "weight", &params.secondWeight, 0.0f, 1.0f },
                { "patch", &settings.patchSize, 1e-2f, 1e4f },
                { "wind", &settings.windSpeed, 1e-2f, 100.0f },
                { "dir", &settings.windDirectionDeg, -360.0f, 360.0f },
                { "slope", &settings.rmsSlope, 1e-4f, 10.0f },
                { "cut", &settings.maxWavelength, 1e-2f, 1e4f },
            };
            for (const Key& key : keys)
            {
                const auto it = values.find(key.name);
                if (it == values.end())
                {
                    continue;
                }
                const std::optional<float> parsed = Debug::ParseFloat(it->second);
                if (!parsed || *parsed < key.minValue || *parsed > key.maxValue)
                {
                    return std::string("ERR bad ") + key.name;
                }
                *key.target = *parsed;
            }
            const auto resIt = values.find("res");
            if (resIt != values.end())
            {
                const std::optional<int> parsed = Debug::ParseInt(resIt->second);
                if (!parsed || *parsed < 16 || *parsed > 1024 || (*parsed & (*parsed - 1)) != 0)
                {
                    return "ERR bad res";
                }
                settings.resolution = uint32_t(*parsed);
            }
            m_rippleParams = params;
            const bool rebuild = settings.patchSize != m_rippleSettings.patchSize || settings.windSpeed != m_rippleSettings.windSpeed ||
                                 settings.windDirectionDeg != m_rippleSettings.windDirectionDeg ||
                                 settings.rmsSlope != m_rippleSettings.rmsSlope ||
                                 settings.maxWavelength != m_rippleSettings.maxWavelength ||
                                 settings.resolution != m_rippleSettings.resolution;
            m_rippleSettings = settings;
            if (rebuild)
            {
                ConfigureRipples(app);
            }
            else
            {
                app.SetOceanSurfaceRippleParams(m_rippleParams);
            }
        }
        const LoopedRippleStats& st = m_ripples.Stats();
        char buffer[400];
        std::snprintf(buffer, sizeof(buffer),
            "OK enabled=%d res=%u patch=%.1f wind=%.1f dir=%.0f slope=%.3f cut=%.1f strength=%.2f second=%.2f weight=%.2f "
            "waves=%u ampScale=%.3g var=%.4f evalMs=%.2f pushMs=%.2f uploadFailed=%d",
            m_rippleParams.enabled ? 1 : 0, m_rippleSettings.resolution, m_rippleSettings.patchSize, m_rippleSettings.windSpeed,
            m_rippleSettings.windDirectionDeg, m_rippleSettings.rmsSlope, m_rippleSettings.maxWavelength,
            m_rippleParams.strength, m_rippleParams.secondScale, m_rippleParams.secondWeight,
            st.activeWaves, st.amplitudeScale, st.slopeVariance, st.evaluateMs, m_ripplePushMs, m_rippleUploadFailed ? 1 : 0);
        return buffer;
    }

    bool CinemaApp::UploadWaterHeights(ApplicationCore& app)
    {
        // The grid OceanSurfaceMesh::Update fills: side = resolution + 1 points from -size/2 in x and z.
        // Dry points already sit under the bed, so the GPU sees "no water" there.
        const Mesh& mesh = m_ocean.GetMesh();
        const uint32_t side = kOceanResolution + 1;
        if (mesh.vertices.size() != size_t(side) * side)
        {
            return false;
        }
        m_surfaceHeights.resize(mesh.vertices.size());
        for (size_t i = 0; i < mesh.vertices.size(); ++i)
        {
            m_surfaceHeights[i] = mesh.vertices[i].position[1];
        }
        const float origin = -0.5f * kWorldSize;
        return app.UpdateOceanSurfaceHeights(m_surfaceHeights.data(), side, origin, origin,
                                                           kWorldSize / float(kOceanResolution));
    }

    std::string CinemaApp::WavesCommand(const std::vector<std::string>& args)
    {
        if (args.size() == 1 && args[0] == "selftest")
        {
            std::vector<std::string> failures;
            uint32_t total = 0;
            const uint32_t passed = Application::Ocean::RunWindWaveSpectrumSelfTest(&failures, &total);
            std::string out = (passed == total ? "OK" : "FAIL") + std::string(" checks=") + std::to_string(passed) + "/" +
                              std::to_string(total);
            for (const std::string& f : failures)
            {
                out += " | " + f;
            }
            return out;
        }
        if (!args.empty() && args[0] != "status")
        {
            std::vector<std::string> options = args;
            bool natural = m_naturalWaves;
            if (options[0] == "0" || options[0] == "1")
            {
                natural = (options[0] == "1");
                options.erase(options.begin());
            }
            std::map<std::string, std::string> values;
            if (!Debug::ParseKeyValues(options, { "bins", "dirs", "steep", "chop", "seed" }, values))
            {
                return std::string("ERR usage: ") + kWavesUsage;
            }
            uint32_t bins = m_waveBins;
            uint32_t dirs = m_waveDirections;
            uint32_t seed = m_waveSeed;
            float steep = m_waveSteepness;
            const std::pair<const char*, uint32_t*> ints[] = { { "bins", &bins }, { "dirs", &dirs }, { "seed", &seed } };
            for (const auto& [key, target] : ints)
            {
                if (const auto it = values.find(key); it != values.end())
                {
                    const std::optional<int> parsed = Debug::ParseInt(it->second);
                    if (!parsed || *parsed < 1 || *parsed > 64)
                    {
                        return std::string("ERR bad ") + key + " (1..64)";
                    }
                    *target = uint32_t(*parsed);
                }
            }
            if (const auto it = values.find("steep"); it != values.end())
            {
                const std::optional<float> parsed = Debug::ParseFloat(it->second);
                if (!parsed || *parsed < 0.0f || *parsed > 1.0f)
                {
                    return "ERR bad steep (0..1)";
                }
                steep = *parsed;
            }
            float chop = m_waveChop;
            if (const auto it = values.find("chop"); it != values.end())
            {
                const std::optional<float> parsed = Debug::ParseFloat(it->second);
                if (!parsed || *parsed < 0.0f || *parsed > 4.0f)
                {
                    return "ERR bad chop (0..4)";
                }
                chop = *parsed;
            }
            m_naturalWaves = natural;
            m_waveChop = chop;
            m_waveBins = bins;
            m_waveDirections = dirs;
            m_waveSeed = seed;
            m_waveSteepness = steep;
            RebuildWaves();
        }
        char buffer[256];
        std::snprintf(buffer, sizeof(buffer),
                      "OK natural=%d bins=%u dirs=%u steep=%.2f chop=%.2f seed=%u waves=%zu loopErr=%.5f oceanMs=%.2f maxHeight=%.3f minJacobian=%.3f",
                      m_naturalWaves ? 1 : 0, m_waveBins, m_waveDirections, m_waveSteepness, m_waves.Choppiness(), m_waveSeed, m_waves.Waves().size(),
                      m_loopError, m_oceanMs, m_ocean.Stats().maxHeight, m_ocean.Stats().minJacobian);
        return buffer;
    }

    std::string CinemaApp::OceanCommand(const std::vector<std::string>& args)
    {
        if (args.size() == 2 && args[0] == "parallel" && (args[1] == "0" || args[1] == "1"))
        {
            m_ocean.SetParallel(args[1] == "1");
        }
        else if (args.size() == 1 && args[0] == "check")
        {
            // Same state and inputs through both paths; vertices, foam and stats must match bit for bit.
            Application::Ocean::OceanSurfaceMesh serial = m_ocean;
            Application::Ocean::OceanSurfaceMesh parallel = m_ocean;
            serial.SetParallel(false);
            parallel.SetParallel(true);
            const float dt = 1.0f / 60.0f;
            const double t0 = NowMs();
            serial.Update(m_waves, m_time, dt, nullptr);
            const double t1 = NowMs();
            parallel.Update(m_waves, m_time, dt, nullptr);
            const double t2 = NowMs();
            const auto& a = serial.GetMesh().vertices;
            const auto& b = parallel.GetMesh().vertices;
            size_t mismatch = 0;
            for (size_t i = 0; i < a.size(); ++i)
            {
                if (std::memcmp(a[i].position, b[i].position, sizeof(a[i].position)) != 0 ||
                    std::memcmp(a[i].normal, b[i].normal, sizeof(a[i].normal)) != 0 ||
                    std::memcmp(a[i].color, b[i].color, sizeof(a[i].color)) != 0 ||
                    std::memcmp(a[i].uv, b[i].uv, sizeof(a[i].uv)) != 0 ||
                    std::memcmp(&serial.Foam()[i], &parallel.Foam()[i], sizeof(float)) != 0)
                {
                    ++mismatch;
                }
            }
            const auto& sa = serial.Stats();
            const auto& sb = parallel.Stats();
            const bool statsEqual = sa.foamVertices == sb.foamVertices && sa.minJacobian == sb.minJacobian &&
                                    sa.maxHeight == sb.maxHeight && sa.meanGust == sb.meanGust;
            char buffer[200];
            std::snprintf(buffer, sizeof(buffer), "%s vertices=%zu mismatch=%zu stats=%s serialMs=%.2f parallelMs=%.2f",
                          (mismatch == 0 && statsEqual) ? "OK" : "FAIL", a.size(), mismatch, statsEqual ? "equal" : "differ",
                          t1 - t0, t2 - t1);
            return buffer;
        }
        else if (!(args.empty() || (args.size() == 1 && args[0] == "status")))
        {
            return "ERR usage: cinema.ocean status | parallel 0|1 | check";
        }
        char buffer[160];
        std::snprintf(buffer, sizeof(buffer), "OK parallel=%d oceanMs=%.2f updateMs=%.2f vertices=%u",
                      m_ocean.IsParallel() ? 1 : 0, m_oceanMs, m_updateMs, unsigned(m_ocean.Stats().vertices));
        return buffer;
    }

    std::string CinemaApp::UnderwaterCommand(ApplicationCore& app, const std::vector<std::string>& args)
    {
        UnderwaterSettings settings = app.GetUnderwaterSettings();
        if (!args.empty() && (args[0] == "0" || args[0] == "1"))
        {
            settings.enabled = (args[0] == "1");
        }
        else if (!args.empty() && args[0] != "status")
        {
            std::map<std::string, std::string> values;
            if (!Debug::ParseKeyValues(args, { "scatter", "dist" }, values))
            {
                return std::string("ERR usage: ") + kUnderwaterUsage;
            }
            if (values.count("scatter"))
            {
                const std::optional<float> v = Debug::ParseFloat(values["scatter"]);
                if (!v || *v < 0.0f || *v > 10.0f)
                {
                    return "ERR bad scatter";
                }
                settings.scattering = *v;
            }
            if (values.count("dist"))
            {
                const std::optional<float> v = Debug::ParsePositiveFloat(values["dist"]);
                if (!v)
                {
                    return "ERR bad dist";
                }
                settings.maxDistance = *v;
            }
        }
        if (!app.SetUnderwaterSettings(settings))
        {
            return "ERR underwater pass unavailable";
        }
        char buffer[200];
        std::snprintf(buffer, sizeof(buffer), "OK enabled=%d scatter=%.3f dist=%.1f inGraph=%d",
                      settings.enabled ? 1 : 0, settings.scattering, settings.maxDistance,
                      app.IsUnderwaterInGraph() ? 1 : 0);
        return buffer;
    }

    std::string CinemaApp::CausticCommand(ApplicationCore& app, const std::vector<std::string>& args)
    {
        OceanRippleParams& p = m_rippleParams;
        if (!args.empty() && (args[0] == "0" || args[0] == "1"))
        {
            p.causticEnabled = (args[0] == "1");
            app.SetOceanSurfaceRippleParams(p);
        }
        else if (!args.empty() && args[0] == "check")
        {
            std::map<std::string, std::string> values;
            std::vector<std::string> options(args.begin() + 1, args.end());
            if (!Debug::ParseKeyValues(options, { "d" }, values))
            {
                return std::string("ERR usage: ") + kCausticUsage;
            }
            float depth = 1.0f;
            if (values.count("d"))
            {
                const std::optional<float> parsed = Debug::ParsePositiveFloat(values["d"]);
                if (!parsed)
                {
                    return "ERR bad d";
                }
                depth = *parsed;
            }
            if (!m_ripples.IsConfigured())
            {
                return "ERR ripples not configured";
            }
            m_ripples.Evaluate(m_time);
            // Same strength scaling as the shader's first tap (fade 1, wet 1, second tap left out).
            std::vector<float> slopes = m_ripples.Slopes();
            for (float& v : slopes)
            {
                v *= p.strength;
            }
            const CausticEstimate e = EstimateCaustics(slopes, m_rippleSettings.resolution, m_rippleSettings.patchSize,
                                                       depth, p.causticMaxGain);
            const bool pass = std::fabs(e.meanDetJ - 1.0) < 1e-3;
            char buffer[200];
            std::snprintf(buffer, sizeof(buffer), "%s d=%.2f meanDetJ=%.6f pastFocus=%.4f meanGain=%.3f p99Gain=%.3f",
                pass ? "OK" : "FAIL", depth, e.meanDetJ, e.pastFocus, e.meanGain, e.p99Gain);
            return buffer;
        }
        else if (!args.empty() && args[0] != "status")
        {
            std::map<std::string, std::string> values;
            if (!Debug::ParseKeyValues(args, { "strength", "gain", "depth", "absorb" }, values))
            {
                return std::string("ERR usage: ") + kCausticUsage;
            }
            OceanRippleParams next = p;
            if (values.count("absorb"))
            {
                const std::optional<bool> on = Debug::ParseOnOff(values["absorb"]);
                if (!on)
                {
                    return "ERR bad absorb";
                }
                next.causticSunAbsorption = *on;
            }
            struct Key { const char* name; float* target; float minValue; float maxValue; };
            const Key keys[] = {
                { "strength", &next.causticStrength, 0.0f, 10.0f },
                { "gain", &next.causticMaxGain, 1.0f, 100.0f },
                { "depth", &next.causticDepthFade, 1e-3f, 100.0f },
            };
            for (const Key& key : keys)
            {
                const auto it = values.find(key.name);
                if (it == values.end())
                {
                    continue;
                }
                const std::optional<float> parsed = Debug::ParseFloat(it->second);
                if (!parsed || *parsed < key.minValue || *parsed > key.maxValue)
                {
                    return std::string("ERR bad ") + key.name;
                }
                *key.target = *parsed;
            }
            p = next;
            app.SetOceanSurfaceRippleParams(p);
        }
        char buffer[200];
        std::snprintf(buffer, sizeof(buffer), "OK caustic=%d ripples=%d strength=%.2f gain=%.1f depth=%.2f absorb=%d heights=%d",
            p.causticEnabled ? 1 : 0, p.enabled ? 1 : 0, p.causticStrength, p.causticMaxGain, p.causticDepthFade,
            p.causticSunAbsorption ? 1 : 0, m_surfaceHeights.empty() ? 0 : 1);
        return buffer;
    }

    void CinemaApp::DrawCinemaTab(ApplicationCore& app)
    {
        ImGui::TextUnformatted(StatusLine().c_str());
        UI::Checkbox("Pause", &m_paused);
        if (app.GetEditorMode() == EditorMode::Edit)
        {
            // Edit-mode timeline: the game time is held, this moves it.
            if (UI::SliderFloat("Timeline (s)", &m_time, 0.0f, m_shot.loopSeconds, "%.2f"))
            {
                m_editScrubbed = true;
            }
        }
        m_sky.DrawUi(app, SkyClock());
        if (UI::Button("Reset camera"))
        {
            ApplyShotCamera();
        }
        if (UI::CollapsingHeader("Character"))
        {
            bool changed = UI::Checkbox("Seated character", &m_characterOn);
            if (UI::Checkbox("On the sand (hug knees)", &m_characterOnGround))
            {
                m_sitPose = m_characterOnGround ? SitPoseParams::HugKnees() : SitPoseParams{};
                changed = true;
            }
            if (m_characterOnGround)
            {
                changed |= UI::DragFloat2("Position x,z", m_characterGround, 0.05f);
            }
            changed |= UI::SliderFloat("Yaw from seaward (deg)", &m_characterYawDeg, -180.0f, 180.0f, "%.0f");
            changed |= UI::SliderFloat("Hip flex", &m_sitPose.hipFlex, 0.0f, 160.0f, "%.0f");
            changed |= UI::SliderFloat("Knee flex", &m_sitPose.kneeFlex, 0.0f, 140.0f, "%.0f");
            changed |= UI::SliderFloat("Arms down", &m_sitPose.armDown, 0.0f, 90.0f, "%.0f");
            changed |= UI::SliderFloat("Arms forward", &m_sitPose.armForward, 0.0f, 120.0f, "%.0f");
            changed |= UI::SliderFloat("Elbow flex", &m_sitPose.elbowFlex, 0.0f, 120.0f, "%.0f");
            changed |= UI::SliderFloat("Forearm wrap", &m_sitPose.forearmWrap, -90.0f, 90.0f, "%.0f");
            changed |= UI::SliderFloat("Lean forward", &m_sitPose.spineLean, -20.0f, 40.0f, "%.0f");
            changed |= UI::SliderFloat("Head down", &m_sitPose.headTilt, -30.0f, 30.0f, "%.0f");
            // Rebaking takes a moment, so wait for the slider to be released.
            if (changed && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
                if (m_characterOn)
                {
                    BuildCharacter(app, m_characterError);
                }
                else
                {
                    m_character.Remove(app);
                }
            }
            if (UI::Button("Rebake character") && m_characterOn)
            {
                BuildCharacter(app, m_characterError);
            }
            IdleMotionParams idle = m_character.Idle();
            bool idleChanged = UI::SliderFloat("Breath (deg)", &idle.breathDeg, 0.0f, 6.0f, "%.1f");
            idleChanged |= UI::SliderFloat("Hair sway (deg/joint)", &idle.hairDeg, 0.0f, 8.0f, "%.1f");
            if (idleChanged)
            {
                m_character.SetIdle(idle);
            }
            ImGui::TextUnformatted(m_character.Status().c_str());
            if (!m_characterError.empty())
            {
                UI::TextColored(ImVec4(1.0f, 0.4f, 0.3f, 1.0f), "%s", m_characterError.c_str());
            }
        }
        m_cameraPath.DrawUi(app, m_shot.loopSeconds);
        if (UI::SliderFloat("Loop seconds", &m_shot.loopSeconds, 4.0f, 32.0f))
        {
            RebuildWaves();
            ConfigureRipples(app);
        }
        bool rippleChanged = UI::Checkbox("Ripples", &m_rippleParams.enabled);
        rippleChanged |= UI::SliderFloat("Ripple strength", &m_rippleParams.strength, 0.0f, 3.0f);
        rippleChanged |= UI::Checkbox("Caustics", &m_rippleParams.causticEnabled);
        rippleChanged |= UI::SliderFloat("Caustic strength", &m_rippleParams.causticStrength, 0.0f, 3.0f);
        if (rippleChanged)
        {
            app.SetOceanSurfaceRippleParams(m_rippleParams);
        }
    }
}

SASAMI_IMPLEMENT_APPLICATION(SasamiEngine::Sample::Cinema::CinemaApp, 1920, 1080, L"Cinema Sample")
