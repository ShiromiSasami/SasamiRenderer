#include "CinemaApp.h"
#include "AppFramework/Viewport/EngineViewport.h"

#include "ApplicationCore.h"
#include "ApplicationEntryPoint.h"
#include "AppFramework/Debug/FrameRecorder.h"
#include "AppFramework/Debug/RemoteControl/DebugCommandArgs.h"
#include "AppFramework/Debug/RemoteControl/DebugCommandRegistry.h"
#include "CameraPathKeyEditor.h"
#include "CinemaBeach.h"
#include "CausticEstimate.h"
#include "CinemaRocks.h"
#include "AppFramework/Debug/WindOverlayProjection.h"
#include "Foundation/Math/MathUtil.h"
#include "Foundation/Tools/DebugOutput.h"
#include "Input/CameraInputBinding.h"
#include "Input/InputSystem.h"
#include "LoopedWaves.h"
#include "OceanShadingVertices.h"
#include "Object/StaticModel.h"
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Scene/BrightStarCatalog.h"
#include "ApplicationResourcePaths.h"
#include "Renderer/Scene/SurfaceMaterial.h"
#include "Renderer/Scene/SurfaceMaterialFactory.h"
#include "UI/ImGuiCoordinator.h"
#include "../WaveApp/WindWaveSpectrum.h"
#include "imgui.h"

#include <windows.h>
#include <fstream>
#include <iterator>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <cstring>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace SasamiEngine::Sample::Cinema
{
    namespace
    {
        constexpr float kWorldSize = 160.0f;
        constexpr uint32_t kBeachResolution = 160;
        constexpr uint32_t kOceanResolution = 192;
        constexpr const char* kCausticUsage =
            "cinema.caustic 0|1|status|check [d=M] | [strength=S] [gain=G] [depth=M] [absorb=0|1]";
        constexpr const char* kTimeUsage =
            "cinema.time on|off|play|pause|status | [hour=H] [start=H] [period=S] [adapt=K] [moon=I] [noon=RAD]";
        // Sky re-bake threshold: the sun moves 15 deg per hour, so 0.04 h is 0.6 deg.
        constexpr float kSkyRebakeHours = 0.04f;
        // GPU sky: the exposure's sky mean is re-estimated on the CPU after the sun moved this much (0.3 deg).
        constexpr float kGpuSkyMeanHours = 0.02f;
        constexpr float kPi = 3.14159265358979f;
        constexpr const char* kPathUsage =
            "cinema.path status|list|on|off|add|clear|selftest | show 0|1 | remove [i] | goto i | save [file] | load [file]"
            " | select i|none | pick x y | gizmo translate|rotate | set i x y z [yaw pitch] | time i T|auto | ease i E";
        constexpr const char* kSkyUsage =
            "cinema.sky status | gpu 0|1 | stars=K | moon 0|1|[phase=DEG size=DEG radiance=L] | twinkle=S | iblfaces=N | catalog 0|1|status|selftest | mean gpu|cpu | regen [elev=RAD] [mie=K] [scale=K] [disc=MAX]";
        constexpr const char* kUnderwaterUsage =
            "cinema.underwater 0|1|status | [scatter=PER_M] [dist=M]";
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
        app.SetDirectionalLight(MakeCinemaSunLight());
        m_sunElevation = MakeCinemaSunLight().pitch;
        m_atmosphere.Build(m_skySettings.mieScale);
        {
            DayCycleSettings day;
            day.referenceElevation = m_sunElevation;
            day.sunIrradiance = MakeCinemaSunLight().intensity;
            day.baseExposure = app.GetRenderer().GetExposure();
            m_dayCycle.Configure(day, &m_atmosphere);
            m_hour = m_dayCycle.EveningHourAtElevation(m_sunElevation);
        }
        ApplySky(app);
        app.SetUseMeshShader(false);
        app.GetRenderer().SetBloomEnabled(true);
        app.GetRenderer().SetBloomIntensity(0.6f);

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

        Wave::OceanSurfaceSettings oceanSettings;
        oceanSettings.size = kWorldSize;
        oceanSettings.resolution = kOceanResolution;
        m_ocean.Configure(oceanSettings, &CinemaSeaBedHeight);
        m_ocean.Update(m_waves, 0.0f, 0.0f, nullptr);
        PushWaterMesh(app);

        m_surfFoam.Configure(SurfFoamSettings{}, oceanSettings, &CinemaSeaBedHeight, rocks);
        {
            // Bounds of every grain: the rock / surf strip plus spray headroom.
            const float boundsMin[3] = { 0.0f, -7.0f, -0.5f * kWorldSize };
            const float boundsMax[3] = { 30.0f, 8.0f, 0.5f * kWorldSize };
            m_surfFoamMesh.Configure(boundsMin, boundsMax);
        }
        m_surfFoamSprites.Configure(SurfFoamMesh::kMaxDrawn);
        m_surfFoamSpritesReady = app.GetRenderer().SetFoamSpriteCapacity(m_surfFoamSprites.Capacity());
        m_surfFoamModel = app.CreateStaticModel();
        if (m_surfFoamModel)
        {
            // Lit white grains; a little emission keeps the sun-facing-away side from going black (no ambient).
            SurfaceMaterial foam = MakeOpaqueSurfaceMaterial(1.0f, 1.0f, 1.0f, 0.6f, 0.0f);
            foam.emissive[0] = foam.emissive[1] = foam.emissive[2] = 0.25f;
            m_surfFoamModel->AddStaticMesh(m_surfFoamMesh.GetMesh(), foam);
            m_surfFoamModel->SetDynamicVertices(0, true);
        }

        m_inputConnections = ConnectCameraInput([this]() { return m_camera; });
        RegisterCommands(app);
        LoadStarCatalog(app);
        ImGuiCoordinator::Instance().RegisterTab("Cinema", "Cinema", "Shot", [this, &app]() { DrawCinemaTab(app); });
        ImGuiCoordinator::Instance().RegisterOverlay([this, &app]()
        {
            DrawCameraPath(app);
            m_keyEditor.Draw(app, m_cameraPath);
        });
    }

    void CinemaApp::OnUpdate(ApplicationCore& app, float deltaTime)
    {
        if (m_camera)
        {
            m_camera->Update(deltaTime);
        }
        TickDayCycle(app, deltaTime);
        FollowCameraPath(app);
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
        WriteSurfFoamVertices(app);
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
            m_editHour = m_hour;
            m_time = 0.0f;
            if (m_dayCycleOn)
            {
                m_hour = m_dayStartHour;
            }
            m_paused = false;
        }
        else if (from == EditorMode::Play)
        {
            m_time = m_editTime;
            m_hour = m_editHour;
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
        m_skyBaker.Wait();
        app.GetRenderer().ClearOceanSurfaceMesh();
        app.GetRenderer().ClearFoamSprites();
        app.ClearObjects();
        m_character.Forget();
        m_camera = nullptr;
        m_beachModel = nullptr;
        m_waterModel = nullptr;
        m_seatModel = nullptr;
        m_rockModel = nullptr;
        m_surfFoamModel = nullptr;
    }

    namespace
    {
        // Relative path files live next to the exe (the working directory depends on how the app was started).
        std::string ResolveNextToExe(const std::string& file)
        {
            const std::filesystem::path path(file);
            if (path.is_absolute())
            {
                return file;
            }
            wchar_t exe[MAX_PATH] = {};
            if (GetModuleFileNameW(nullptr, exe, MAX_PATH) == 0)
            {
                return file;
            }
            return (std::filesystem::path(exe).parent_path() / path).string();
        }
    }

    void CinemaApp::LoadStarCatalog(ApplicationCore& app)
    {
        // Stage TD-3e: the BSC5 stars for the per-pixel night sky (Assets/Stars/BSC5, read once).
        m_starCatalogLoaded = false;
        const std::string path = ApplicationResourcePaths::ResolveAssetPathString("Stars/BSC5");
        std::ifstream file(path, std::ios::binary);
        if (!file)
        {
            m_starCatalogInfo = "missing " + path;
            return;
        }
        const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        std::vector<float> packed;
        BrightStarCatalogStats stats;
        std::string error;
        if (!BuildBrightStarGrid(bytes, packed, stats, error))
        {
            m_starCatalogInfo = "parse failed: " + error;
            return;
        }
        if (!app.GetRenderer().SetSkyStarCatalog(packed))
        {
            m_starCatalogInfo = "upload failed";
            return;
        }
        char text[160];
        std::snprintf(text, sizeof(text), "entries=%u stars=%u skipped=%u maxPerCell=%u brightest=%.2f kb=%zu",
                      stats.entries, stats.stars, stats.skipped, stats.maxPerCell, stats.brightestMagnitude,
                      packed.size() * sizeof(float) / 1024);
        m_starCatalogInfo = text;
        m_starCatalogLoaded = true;
    }

    CameraKey CinemaApp::CurrentCameraKey(const ApplicationCore& app) const
    {
        // The camera on screen: in Edit mode that is the editor's Scene view camera, which is the one
        // being flown around to place keys.
        CameraKey key;
        const Camera* camera = app.GetViewCamera();
        if (!camera)
        {
            return key;
        }
        const auto& p = camera->Transform().position;
        key.position[0] = p.x;
        key.position[1] = p.y;
        key.position[2] = p.z;
        key.yaw = camera->Yaw();
        key.pitch = camera->Pitch();
        return key;
    }

    void CinemaApp::FollowCameraPath(ApplicationCore& app)
    {
        // Edit mode belongs to the editor camera (keys are placed from it), so the path only drives Game/Play.
        if (!m_cameraPathOn || !m_camera || m_cameraPath.Keys().size() < 2 || app.GetEditorMode() == EditorMode::Edit)
        {
            return;
        }
        const float loop = (std::max)(m_shot.loopSeconds, 1e-3f);
        CameraKey key;
        if (m_cameraPath.Evaluate(m_time / loop, key))
        {
            m_camera->SetTarget(key.position[0], key.position[1], key.position[2]);
            m_camera->SetYawPitch(key.yaw, key.pitch);
        }
    }

    void CinemaApp::DrawCameraPath(ApplicationCore& app)
    {
        const bool edit = app.GetEditorMode() == EditorMode::Edit;
        const App::EngineViewport view = app.GetActiveView();
        Camera* camera = view.camera;
        const ImVec2 viewPos(view.x, view.y);
        const ImVec2 viewSize(view.width, view.height);
        if ((!edit && !m_cameraPathShow) || m_cameraPath.Keys().empty() || !camera ||
            viewSize.x <= 0.0f || viewSize.y <= 0.0f)
        {
            return;
        }
        const Render::RenderCameraProxy proxy = camera->BuildRenderCameraProxy(viewSize.x, viewSize.y);
        ImDrawList* drawList = ImGui::GetBackgroundDrawList();
        constexpr ImU32 kLine = IM_COL32(255, 200, 60, 220);
        constexpr ImU32 kKey = IM_COL32(255, 120, 40, 255);
        constexpr ImU32 kHead = IM_COL32(80, 220, 255, 255);
        const size_t keys = m_cameraPath.Keys().size();
        if (keys >= 2)
        {
            // Polyline in parameter space (16 points per segment): a segment behind the camera just breaks the line.
            constexpr int kSteps = 16;
            ImVec2 previous;
            bool previousVisible = false;
            for (size_t segment = 0; segment < keys; ++segment)
            {
                for (int k = 0; k <= kSteps; ++k)
                {
                    if (segment > 0 && k == 0)
                    {
                        continue;
                    }
                    const CameraKey p = m_cameraPath.EvaluateSegment(segment, float(k) / float(kSteps));
                    ImVec2 screen;
                    const bool visible = Debug::ProjectToOverlay(proxy, viewPos, viewSize, p.position, screen);
                    if (visible && previousVisible)
                    {
                        drawList->AddLine(previous, screen, kLine, 2.0f);
                    }
                    previous = screen;
                    previousVisible = visible;
                }
            }
        }
        for (size_t i = 0; i < keys; ++i)
        {
            const CameraKey& key = m_cameraPath.Keys()[i];
            ImVec2 screen;
            if (!Debug::ProjectToOverlay(proxy, viewPos, viewSize, key.position, screen))
            {
                continue;
            }
            drawList->AddCircleFilled(screen, 5.0f, kKey);
            if (int(i) == m_keyEditor.Selected())
            {
                drawList->AddCircle(screen, 10.0f, IM_COL32(255, 255, 255, 255), 16, 2.0f);
            }
            // Viewing direction: 1 m along the key's yaw/pitch (Camera convention: yaw 0 = +z, + pitch looks down).
            const float cp = std::cos(key.pitch);
            const float tip[3] = { key.position[0] + std::sin(key.yaw) * cp, key.position[1] - std::sin(key.pitch),
                                   key.position[2] + std::cos(key.yaw) * cp };
            ImVec2 tipScreen;
            if (Debug::ProjectToOverlay(proxy, viewPos, viewSize, tip, tipScreen))
            {
                drawList->AddLine(screen, tipScreen, kKey, 2.0f);
            }
            char label[8];
            std::snprintf(label, sizeof(label), "%zu", i);
            drawList->AddText(ImVec2(screen.x + 7.0f, screen.y - 7.0f), kKey, label);
        }
        // Where the camera would be now on the path.
        CameraKey now;
        const float loop = (std::max)(m_shot.loopSeconds, 1e-3f);
        ImVec2 nowScreen;
        if (keys >= 2 && m_cameraPath.Evaluate(m_time / loop, now) &&
            Debug::ProjectToOverlay(proxy, viewPos, viewSize, now.position, nowScreen))
        {
            drawList->AddCircle(nowScreen, 7.0f, kHead, 16, 2.0f);
        }
    }

    std::string CinemaApp::PathCommand(ApplicationCore& app, const std::vector<std::string>& args)
    {
        const std::string verb = args.empty() ? "status" : args[0];
        char buffer[256];
        if (verb == "on" || verb == "off")
        {
            m_cameraPathOn = verb == "on";
        }
        else if (verb == "show" && args.size() > 1 && (args[1] == "0" || args[1] == "1"))
        {
            m_cameraPathShow = args[1] == "1";
        }
        else if (verb == "add")
        {
            m_cameraPath.Add(CurrentCameraKey(app));
        }
        else if (verb == "remove")
        {
            size_t index = m_cameraPath.Keys().empty() ? 0 : m_cameraPath.Keys().size() - 1;
            if (args.size() > 1)
            {
                const std::optional<int> i = Debug::ParseInt(args[1]);
                if (!i || *i < 0)
                {
                    return "ERR bad index";
                }
                index = size_t(*i);
            }
            if (!m_cameraPath.Remove(index))
            {
                return "ERR no such key";
            }
        }
        else if (verb == "clear")
        {
            m_cameraPath.Clear();
        }
        else if (verb == "goto")
        {
            const std::optional<int> i = args.size() > 1 ? Debug::ParseInt(args[1]) : std::nullopt;
            if (!i || *i < 0 || size_t(*i) >= m_cameraPath.Keys().size() || !m_camera)
            {
                return "ERR usage: cinema.path goto <index>";
            }
            const CameraKey& key = m_cameraPath.Keys()[size_t(*i)];
            m_camera->SetTarget(key.position[0], key.position[1], key.position[2]);
            m_camera->SetYawPitch(key.yaw, key.pitch);
        }
        else if (verb == "save" || verb == "load")
        {
            if (args.size() > 1)
            {
                m_cameraPathFile = args[1];
            }
            const std::string file = ResolveNextToExe(m_cameraPathFile);
            const bool ok = verb == "save" ? m_cameraPath.Save(file) : m_cameraPath.Load(file);
            if (!ok)
            {
                return "ERR cannot " + verb + " " + file;
            }
        }
        else if (verb == "select" && args.size() > 1)
        {
            if (args[1] == "none")
            {
                m_keyEditor.Select(-1);
            }
            else
            {
                const std::optional<int> i = Debug::ParseInt(args[1]);
                if (!i || *i < 0 || size_t(*i) >= m_cameraPath.Keys().size())
                {
                    return "ERR no such key";
                }
                m_keyEditor.Select(*i);
            }
        }
        else if (verb == "pick" && args.size() > 2)
        {
            // Same hit test as a click (viewport pixels), without the click itself.
            const std::optional<float> x = Debug::ParseFloat(args[1]);
            const std::optional<float> y = Debug::ParseFloat(args[2]);
            const App::EngineViewport view = app.GetActiveView();
            Camera* camera = view.camera;
            const ImVec2 viewSize(view.width, view.height);
            if (!x || !y || !camera)
            {
                return "ERR usage: cinema.path pick x y";
            }
            const Render::RenderCameraProxy proxy = camera->BuildRenderCameraProxy(viewSize.x, viewSize.y);
            m_keyEditor.Select(PickCameraKey(proxy, viewSize.x, viewSize.y, m_cameraPath, *x, *y, 10.0f));
        }
        else if (verb == "gizmo" && args.size() > 1 && (args[1] == "translate" || args[1] == "rotate"))
        {
            m_keyEditor.SetOperation(args[1] == "rotate" ? CameraPathKeyEditor::Operation::Rotate
                                                         : CameraPathKeyEditor::Operation::Translate);
        }
        else if (verb == "set" && (args.size() == 5 || args.size() == 7))
        {
            const std::optional<int> i = Debug::ParseInt(args[1]);
            if (!i || *i < 0 || size_t(*i) >= m_cameraPath.Keys().size())
            {
                return "ERR no such key";
            }
            CameraKey key = m_cameraPath.Keys()[size_t(*i)];
            float values[5] = { key.position[0], key.position[1], key.position[2], key.yaw, key.pitch };
            for (size_t a = 2; a < args.size(); ++a)
            {
                const std::optional<float> v = Debug::ParseFloat(args[a]);
                if (!v)
                {
                    return "ERR bad number " + args[a];
                }
                values[a - 2] = *v;
            }
            key.position[0] = values[0];
            key.position[1] = values[1];
            key.position[2] = values[2];
            key.yaw = values[3];
            key.pitch = values[4];
            m_cameraPath.SetKey(size_t(*i), key);
        }
        else if ((verb == "time" || verb == "ease") && args.size() == 3)
        {
            // Stage E2-2c: when the camera passes key i (lap fraction, "auto" = by arc length) / its slow-down.
            const std::optional<int> i = Debug::ParseInt(args[1]);
            if (!i || *i < 0 || size_t(*i) >= m_cameraPath.Keys().size())
            {
                return "ERR no such key";
            }
            CameraKey key = m_cameraPath.Keys()[size_t(*i)];
            const std::optional<float> v = args[2] == "auto" ? std::optional<float>(-1.0f) : Debug::ParseFloat(args[2]);
            if (!v || (verb == "ease" && (*v < 0.0f || *v > 1.0f)) || (verb == "time" && *v >= 1.0f))
            {
                return verb == "ease" ? "ERR ease is 0..1" : "ERR time is 0..1 (exclusive) or auto";
            }
            (verb == "time" ? key.time : key.ease) = *v;
            m_cameraPath.SetKey(size_t(*i), key);
        }
        else if (verb == "selftest")
        {
            std::string failed;
            const int passed = CameraSpline::SelfTest(failed);
            std::snprintf(buffer, sizeof(buffer), "%s checks=%d failed=%s", failed.empty() ? "OK" : "ERR", passed,
                          failed.empty() ? "none" : failed.c_str());
            return buffer;
        }
        else if (verb == "list")
        {
            std::string out = "OK";
            if (m_cameraPath.IgnoredTimes() > 0)
            {
                out += " ignoredTimes=" + std::to_string(m_cameraPath.IgnoredTimes());
            }
            const auto& keys = m_cameraPath.Keys();
            for (size_t i = 0; i < keys.size(); ++i)
            {
                std::snprintf(buffer, sizeof(buffer), " [%zu]%.2f,%.2f,%.2f/%.3f,%.3f t=%.3f%s e=%.2f", i, keys[i].position[0],
                              keys[i].position[1], keys[i].position[2], keys[i].yaw, keys[i].pitch, m_cameraPath.KeyTime(i),
                              keys[i].time < 0.0f && i > 0 ? "(auto)" : "", keys[i].ease);
                out += buffer;
            }
            return out;
        }
        else if (verb != "status")
        {
            return std::string("ERR usage: ") + kPathUsage;
        }
        m_keyEditor.Validate(m_cameraPath);
        std::snprintf(buffer, sizeof(buffer),
                      "OK on=%d show=%d keys=%zu length=%.2f m loop=%.1f s speed=%.2f m/s file=%s selected=%d gizmo=%s edits=%u",
                      m_cameraPathOn ? 1 : 0, m_cameraPathShow ? 1 : 0, m_cameraPath.Keys().size(), m_cameraPath.Length(), m_shot.loopSeconds,
                      m_cameraPath.Length() / (std::max)(m_shot.loopSeconds, 1e-3f), m_cameraPathFile.c_str(),
                      m_keyEditor.Selected(), CameraPathKeyOperationName(m_keyEditor.GetOperation()), m_keyEditor.EditCount());
        return buffer;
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
        Wave::WindWaveSpectrumSettings spec;
        // ~1 m swell (JONSWAP growth law: Hs 0.97 m, peak 29 m / 4.3 s); at 7 m/s and the default
        // 5 km fetch the sea was 0.25 m and read as flat across the 160 m shot (Discord 2026-10-28).
        spec.windSpeed = 11.0f;
        spec.fetch = 30000.0f;
        spec.windDirectionDeg = 0.0f;
        Wave::WindWaveSpectrumInfo info;
        m_waves.SetWaves(QuantizeWavesToLoop(Wave::BuildWindWaves(spec, &info), m_shot.loopSeconds));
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
        if (m_surfFoamEnabled)
        {
            const uint32_t loopFrames = (std::max)(1u, uint32_t(std::lround(m_shot.loopSeconds * m_shot.fps)));
            const uint32_t frameInLoop = uint32_t(std::lround(m_time * m_shot.fps)) % loopFrames;
            m_surfFoam.Step(m_waves, m_time, dt, frameInLoop);
        }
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
            m_forwardWaterFailed = !app.GetRenderer().SetOceanSurfaceMesh(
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
        app.GetRenderer().ClearOceanSurfaceMesh();
        const float color[3] = { 0.03f, 0.18f, 0.24f };
        SurfaceMaterial water = MakeOpaqueSurfaceMaterial(1.0f, 1.0f, 1.0f, 0.12f, 0.0f);
        for (int c = 0; c < 3; ++c)
        {
            water.emissive[c] = color[c] * 0.6f;
        }
        m_waterModel->AddStaticMesh(m_ocean.GetMesh(), water);
        app.InvalidateRenderObjects();
        m_waterMeshIndex = SIZE_MAX;
        ++m_fullPushes;
        m_pushMs = float(NowMs() - start);
    }

    bool CinemaApp::WriteWaterVertices(ApplicationCore& app)
    {
        const double start = NowMs();
        Renderer& renderer = app.GetRenderer();
        const Mesh& mesh = m_ocean.GetMesh();
        if (m_forwardWater)
        {
            if (!renderer.HasOceanSurfaceMesh())
            {
                return false;
            }
            PackOceanShadingVertices(mesh, m_ocean.Foam(), &CinemaSeaBedHeight, 0.0f, m_shadingVertices);
            const bool ok = renderer.UpdateOceanSurfaceVertices(m_shadingVertices.data(), m_shadingVertices.size()) &&
                            UploadWaterHeights(app);
            m_pushMs = float(NowMs() - start);
            return ok;
        }
        if (m_waterMeshIndex == SIZE_MAX)
        {
            const std::vector<Mesh>& meshes = renderer.GetSceneSubmitter().GetMeshes();
            for (size_t i = 0; i < meshes.size(); ++i)
            {
                if (meshes[i].vertices.size() == mesh.vertices.size() && meshes[i].indices == mesh.indices)
                {
                    m_waterMeshIndex = i;
                    break;
                }
            }
            if (m_waterMeshIndex == SIZE_MAX)
            {
                return false;
            }
        }
        const bool ok = renderer.UpdateStaticMeshVertices(m_waterMeshIndex, mesh.vertices.data(), mesh.vertices.size());
        if (!ok)
        {
            m_waterMeshIndex = SIZE_MAX;
        }
        m_pushMs = float(NowMs() - start);
        return ok;
    }

    void CinemaApp::WriteSurfFoamVertices(ApplicationCore& app)
    {
        if (!m_surfFoamModel)
        {
            return;
        }
        const double start = NowMs();
        const bool sprites = m_surfFoamUseSprites && m_surfFoamSpritesReady;
        if (m_surfFoamEnabled && !sprites)
        {
            m_surfFoamMesh.Update(m_surfFoam);
        }
        else
        {
            m_surfFoamMesh.Update(SurfFoamParticles{});
        }
        if (m_surfFoamSpritesReady)
        {
            m_surfFoamSprites.Update(m_surfFoamEnabled && sprites ? m_surfFoam : SurfFoamParticles{});
            app.GetRenderer().UpdateFoamSprites(m_surfFoamSprites.Vertices().data(), m_surfFoamSprites.Vertices().size(),
                                                m_surfFoamSprites.Live());
        }
        Renderer& renderer = app.GetRenderer();
        const Mesh& mesh = m_surfFoamMesh.GetMesh();
        const std::vector<Mesh>& meshes = renderer.GetSceneSubmitter().GetMeshes();
        if (m_surfFoamMeshIndex >= meshes.size() || meshes[m_surfFoamMeshIndex].vertices.size() != mesh.vertices.size())
        {
            m_surfFoamMeshIndex = SIZE_MAX;
            for (size_t i = 0; i < meshes.size(); ++i)
            {
                if (meshes[i].vertices.size() == mesh.vertices.size() && meshes[i].indices == mesh.indices)
                {
                    m_surfFoamMeshIndex = i;
                    break;
                }
            }
        }
        if (m_surfFoamMeshIndex == SIZE_MAX)
        {
            return;
        }
        if (m_surfFoamMesh.DirtyVertexCount() > 0)
        {
            renderer.UpdateStaticMeshDynamicVertices(m_surfFoamMeshIndex, mesh.vertices.data(), mesh.vertices.size(), 0,
                                                     m_surfFoamMesh.DirtyVertexCount());
        }
        // Only the live grains are drawn (8 triangles each).
        renderer.SetStaticMeshDrawIndexCount(m_surfFoamMeshIndex, size_t((std::max)(m_surfFoamMesh.Drawn(), 1u)) * 24);
        m_surfFoamPushMs = float(NowMs() - start);
    }

    bool CinemaApp::BuildCharacter(ApplicationCore& app, std::string& error)
    {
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
        const char* usage = "ERR usage: cinema.character on|off|status | ground|bench | [at=x,z] [yaw=DEG] [hip=DEG] [knee=DEG] [arm=DEG] [fwd=DEG] [elbow=DEG] [wrap=DEG] [lean=DEG] [head=DEG]";
        bool rebuild = false;
        for (const std::string& arg : args)
        {
            if (arg == "status")
            {
                continue;
            }
            if (arg == "on" || arg == "off")
            {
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
            if (!Debug::ParseKeyValues({ arg }, { "at", "yaw", "hip", "knee", "arm", "fwd", "elbow", "wrap", "lean", "head" }, values))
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

    std::string CinemaApp::SurfCommand(ApplicationCore& app, const std::vector<std::string>& args)
    {
        Render::FoamThicknessSettings thick = app.GetRenderer().GetFoamThicknessComposite();
        if (args.size() >= 2 && args[0] == "thick")
        {
            // Stage 4b-2b-2: Akinci 2013 thickness -> sigmoid composite for the foam grains.
            for (size_t a = 1; a < args.size(); ++a)
            {
                if (args[a] == "0" || args[a] == "1")
                {
                    thick.enabled = (args[a] == "1");
                    continue;
                }
                std::map<std::string, std::string> values;
                if (!Debug::ParseKeyValues({ args[a] }, { "k", "t0" }, values))
                {
                    return "ERR usage: cinema.surf thick 0|1 [k=K] [t0=T]";
                }
                for (const auto& [key, text] : values)
                {
                    const std::optional<float> parsed = Debug::ParseFloat(text);
                    if (!parsed || *parsed <= 0.0f)
                    {
                        return "ERR bad " + key;
                    }
                    (key == "k" ? thick.sharpness : thick.midpoint) = *parsed;
                }
            }
            app.GetRenderer().SetFoamThicknessComposite(thick);
            thick = app.GetRenderer().GetFoamThicknessComposite();
        }
        else if (args.size() == 2 && args[0] == "draw" && (args[1] == "sprite" || args[1] == "mesh"))
        {
            m_surfFoamUseSprites = (args[1] == "sprite");
        }
        else if (args.size() == 2 && args[0] == "parallel" && (args[1] == "0" || args[1] == "1"))
        {
            m_surfFoam.MutableSettings().parallel = (args[1] == "1");
        }
        else if (args.size() == 2 && args[0] == "fizz" && (args[1] == "0" || args[1] == "1"))
        {
            m_surfFoam.MutableSettings().fizz = (args[1] == "1");
        }
        else if (args.size() == 1 && args[0] == "spritecheck")
        {
            // Stage 4b-2b: the flat cell table + ParallelFor density against the 4b-2 hash-map grid, on the
            // live grains (exact equality expected: same cells, same distance test, same float ops).
            SurfFoamSprites probe;
            probe.Configure(m_surfFoamSprites.Capacity());
            probe.Update(m_surfFoam);
            const auto start = std::chrono::steady_clock::now();
            const std::vector<float> reference = SurfFoamSprites::ReferenceDensity(m_surfFoam, probe.Live());
            const float referenceMs = float(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            uint32_t mismatch = 0;
            for (size_t i = 0; i < reference.size(); ++i)
            {
                mismatch += reference[i] != probe.Density()[i] ? 1u : 0u;
            }
            char buffer[200];
            std::snprintf(buffer, sizeof(buffer), "%s grains=%u mismatch=%u densityMs=%.2f referenceMs=%.2f",
                mismatch == 0 ? "OK" : "FAIL", probe.Live(), mismatch, probe.LastDensityMs(), referenceMs);
            return buffer;
        }
        else if (!args.empty() && args[0] == "check")
        {
            // Serial vs parallel from empty over N steps (default 120, i.e. 4 s at 30 fps; keep it under the 5 s timeout).
            uint32_t steps = 120;
            if (args.size() == 2)
            {
                const std::optional<int> parsed = Debug::ParseInt(args[1]);
                if (!parsed || *parsed <= 0)
                {
                    return "ERR usage: cinema.surf check [steps]";
                }
                steps = uint32_t(*parsed);
            }
            const double start = NowMs();
            uint32_t alive = 0;
            const uint32_t mismatch = SurfFoamParticles::CheckParallel(m_surfFoam, m_waves, m_shot.fps, steps, alive);
            char buffer[160];
            std::snprintf(buffer, sizeof(buffer), "OK steps=%u alive=%u mismatch=%u ms=%.0f", steps, alive, mismatch,
                          NowMs() - start);
            return buffer;
        }
        else if (args.size() == 1 && (args[0] == "0" || args[0] == "1"))
        {
            m_surfFoamEnabled = (args[0] == "1");
            if (!m_surfFoamEnabled)
            {
                m_surfFoam.Clear();
            }
        }
        else if (!args.empty() && args[0] != "status")
        {
            std::map<std::string, std::string> values;
            if (!Debug::ParseKeyValues(args, { "rock", "shore", "cohesion", "radius" }, values))
            {
                return "ERR usage: cinema.surf 0|1|status | draw sprite|mesh | [rock=K] [shore=K] [cohesion=S] [radius=R]";
            }
            SurfFoamSettings& s = m_surfFoam.MutableSettings();
            const std::pair<const char*, float*> keys[] = {
                { "rock", &s.rockImpactRate }, { "shore", &s.shoreBreakRate },
                { "cohesion", &s.cohesionStrength }, { "radius", &s.cohesionRadius },
            };
            for (const auto& [key, target] : keys)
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
        }
        const SurfFoamStats& st = m_surfFoam.Stats();
        const SurfFoamSettings& s = m_surfFoam.MutableSettings();
        char buffer[512];
        std::snprintf(buffer, sizeof(buffer),
            "OK draw=%s spriteMs=%.2f (density %.2f) surf=%d emitters=%u alive=%u spray=%u foam=%u bubble=%u spawned=%u burst=%u jet=%u stuck=%u fizz=%d drawn=%u stepMs=%.2f (move %.2f cohesion %.2f spawn %.2f) parallel=%d pushMs=%.2f rock=%.0f shore=%.0f cohesion=%.2f radius=%.2f thick=%d k=%.2f t0=%.2f",
            (m_surfFoamUseSprites && m_surfFoamSpritesReady) ? "sprite" : "mesh", m_surfFoamSprites.LastMs(), m_surfFoamSprites.LastDensityMs(),
            m_surfFoamEnabled ? 1 : 0, st.candidates, st.alive, st.spray, st.foam, st.bubble, st.spawnedLastStep, st.burstLastStep, st.jetDropsLastStep, st.stuck, s.fizz ? 1 : 0,
            m_surfFoamMesh.Drawn(), st.stepMs, st.moveMs, st.cohesionMs, st.spawnMs, s.parallel ? 1 : 0, m_surfFoamPushMs, s.rockImpactRate, s.shoreBreakRate,
            s.cohesionStrength, s.cohesionRadius, thick.enabled ? 1 : 0, thick.sharpness, thick.midpoint);
        return buffer;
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
        Debug::DebugCommandRegistry* registry = app.GetDebugCommandRegistry();
        if (!registry)
        {
            return;
        }

        registry->Register("cinema.status", "cinema.status",
            [this, &app](const std::vector<std::string>&) -> std::string
            {
                char tail[64];
                std::snprintf(tail, sizeof(tail), " recording=%d paused=%d",
                    app.GetFrameRecorder().IsRecording() ? 1 : 0, m_paused ? 1 : 0);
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

        registry->Register("cinema.water",
            "cinema.water forward|deferred|status | [rough=R] [refract=S] [shore=D] [sss=K] [foam=B] [absorb=r,g,b] [scatter=r,g,b] [under=0|1]",
            [this, &app](const std::vector<std::string>& args) -> std::string
            {
                return WaterCommand(app, args);
            });

        registry->Register("cinema.surf", "cinema.surf 0|1|status | draw sprite|mesh | parallel 0|1 | fizz 0|1 | thick 0|1 [k=K] [t0=T] | check [steps] | spritecheck | [rock=K] [shore=K] [cohesion=S] [radius=R]",
            [this, &app](const std::vector<std::string>& args) -> std::string
            {
                return SurfCommand(app, args);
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

        registry->Register("cinema.time", kTimeUsage,
            [this, &app](const std::vector<std::string>& args) -> std::string
            {
                return TimeCommand(app, args);
            });

        registry->Register("cinema.ocean", "cinema.ocean status | parallel 0|1 | check",
            [this](const std::vector<std::string>& args) -> std::string
            {
                return OceanCommand(args);
            });

        registry->Register("cinema.underwater", kUnderwaterUsage,
            [&app](const std::vector<std::string>& args) -> std::string
            {
                return UnderwaterCommand(app, args);
            });

        registry->Register("cinema.sky", kSkyUsage,
            [this, &app](const std::vector<std::string>& args) -> std::string
            {
                return SkyCommand(app, args);
            });

        registry->Register("cinema.path", kPathUsage,
            [this, &app](const std::vector<std::string>& args) -> std::string { return PathCommand(app, args); });

        registry->Register("cinema.shot", "cinema.shot",
            [this](const std::vector<std::string>&) -> std::string
            {
                ApplyShotCamera();
                return "OK";
            });
    }

    std::string CinemaApp::StatusLine() const
    {
        const Wave::OceanSurfaceStats& stats = m_ocean.Stats();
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
        Debug::FrameRecorder& recorder = app.GetFrameRecorder();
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
        WriteSurfFoamVertices(app);
        // Same for the camera: OnUpdate placed it at the pre-warm-up loop time.
        FollowCameraPath(app);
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
        Renderer& renderer = app.GetRenderer();
        if (args.size() == 1 && (args[0] == "forward" || args[0] == "deferred"))
        {
            m_forwardWater = (args[0] == "forward");
            m_forwardWaterFailed = false;
            PushWaterMesh(app);
            return std::string("OK water=") + args[0] + " inGraph=" + (renderer.IsOceanSurfaceInGraph() ? "1" : "0");
        }
        OceanSurfaceShading shading = renderer.GetOceanSurfaceShading();
        if (!args.empty() && args[0] != "status")
        {
            std::map<std::string, std::string> values;
            if (!Debug::ParseKeyValues(args, { "rough", "refract", "shore", "sss", "foam", "absorb", "scatter", "under" }, values))
            {
                return "ERR usage: cinema.water forward|deferred|status | [rough=R] [refract=S] [shore=D] [sss=K] [foam=B] [absorb=r,g,b] [scatter=r,g,b] [under=0|1]";
            }
            const std::pair<const char*, float*> scalars[] = {
                { "rough", &shading.roughness }, { "refract", &shading.refractionStrength },
                { "shore", &shading.shoreFadeDepth }, { "sss", &shading.sssStrength }, { "foam", &shading.foamBrightness },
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
                { "absorb", shading.absorption }, { "scatter", shading.scatterColor },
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
            renderer.SetOceanSurfaceShading(shading);
        }
        char buffer[360];
        std::snprintf(buffer, sizeof(buffer),
            "OK water=%s inGraph=%d rough=%.3f refract=%.3f shore=%.2f sss=%.2f foam=%.2f absorb=%.3f,%.3f,%.3f scatter=%.3f,%.3f,%.3f under=%d",
            m_forwardWater ? "forward" : "deferred", renderer.IsOceanSurfaceInGraph() ? 1 : 0, shading.roughness,
            shading.refractionStrength, shading.shoreFadeDepth, shading.sssStrength, shading.foamBrightness,
            shading.absorption[0], shading.absorption[1], shading.absorption[2],
            shading.scatterColor[0], shading.scatterColor[1], shading.scatterColor[2], shading.undersideWindow ? 1 : 0);
        return buffer;
    }

    void CinemaApp::ApplySky(ApplicationCore& app)
    {
        DirectionalLight sun = app.GetDirectionalLight();
        sun.pitch = m_sunElevation;
        float lightDir[3];
        Math::DirectionFromYawPitch(sun.yaw, sun.pitch, lightDir);
        const float toSun[3] = { -lightDir[0], -lightDir[1], -lightDir[2] };
        SunsetSky sky = BuildSunsetSky(m_skySettings, toSun, &m_atmosphere);
        if (std::fabs(m_sunElevation - m_dayCycle.Settings().referenceElevation) < 1e-6f)
        {
            m_dayCycle.SetReferenceSkyMean(sky.meanRadiance);
        }
        m_skyMean = sky.meanRadiance;
        std::copy(sky.sunTransmittance, sky.sunTransmittance + 3, m_skyTransmittance);
        m_skyMaxRadiance = sky.maxRadiance;
        m_skyBuildMs = sky.buildMs;

        // The sun keeps its intensity; only its hue follows the atmosphere so sky and light agree.
        const float peak = (std::max)(1e-6f, (std::max)(m_skyTransmittance[0], (std::max)(m_skyTransmittance[1], m_skyTransmittance[2])));
        sun.color.r = m_skyTransmittance[0] / peak;
        sun.color.g = m_skyTransmittance[1] / peak;
        sun.color.b = m_skyTransmittance[2] / peak;
        app.SetDirectionalLight(sun);

        Renderer& renderer = app.GetRenderer();
        const uint32_t width = sky.width;
        const uint32_t height = sky.height;
        renderer.SetSkyboxHdrEquirectData(std::move(sky.rgb), width, height);
        renderer.SetSkyboxLoadFormat(Renderer::SkyboxLoadFormat::HdrEquirect);
        renderer.RefreshEnvironmentAssets();
        m_skyApplied = true;
    }

    std::string CinemaApp::SkyCommand(ApplicationCore& app, const std::vector<std::string>& args)
    {
        if (!args.empty() && args[0] == "regen")
        {
            std::vector<std::string> options(args.begin() + 1, args.end());
            std::map<std::string, std::string> values;
            if (!Debug::ParseKeyValues(options, { "elev", "mie", "scale", "disc" }, values))
            {
                return std::string("ERR usage: ") + kSkyUsage;
            }
            const std::pair<const char*, float*> keys[] = {
                { "elev", &m_sunElevation }, { "mie", &m_skySettings.mieScale },
                { "scale", &m_skySettings.skyScale }, { "disc", &m_skySettings.sunDiscMax },
            };
            for (const auto& [key, target] : keys)
            {
                const auto it = values.find(key);
                if (it == values.end())
                {
                    continue;
                }
                const std::optional<float> parsed = Debug::ParseFloat(it->second);
                if (!parsed || (std::string(key) != "elev" && *parsed < 0.0f))
                {
                    return std::string("ERR bad ") + key;
                }
                *target = *parsed;
            }
            if (m_skySettings.mieScale != m_atmosphere.MieScale())
            {
                // The background bake reads the table; finish it before replacing the table.
                m_skyBaker.Wait();
                m_atmosphere.Build(m_skySettings.mieScale);
                m_dayCycle.Configure(m_dayCycle.Settings(), &m_atmosphere);
            }
            if (m_dayCycleOn)
            {
                return "ERR the day cycle owns the sun (cinema.time off first)";
            }
            if (m_gpuSky && m_atmosphere.MieScale() != m_skySettings.mieScale)
            {
                m_gpuSkyMeanHour = -100.0f;
            }
            ApplySky(app);
        }
        else if (args.size() == 2 && args[0] == "gpu" && (args[1] == "0" || args[1] == "1"))
        {
            SetGpuSky(app, args[1] == "1");
        }
        else if (args.size() == 2 && args[0] == "catalog")
        {
            if (args[1] == "selftest")
            {
                std::string failed;
                const int passed = RunBrightStarCatalogSelfTest(failed);
                return std::string(failed.empty() ? "OK" : "ERR") + " checks=" + std::to_string(passed) +
                       " failed=" + (failed.empty() ? "none" : failed);
            }
            if (args[1] == "status")
            {
                return std::string("OK catalog=") + (m_starCatalog ? "1" : "0") + " loaded=" +
                       (m_starCatalogLoaded ? "1 " : "0 ") + m_starCatalogInfo;
            }
            if (args[1] != "0" && args[1] != "1")
            {
                return "ERR usage: cinema.sky catalog 0|1|status|selftest";
            }
            m_starCatalog = args[1] == "1";
        }
        else if (args.size() == 1 && args[0].rfind("iblfaces=", 0) == 0)
        {
            const std::optional<int> v = Debug::ParseInt(args[0].substr(9));
            if (!v || *v < 1 || *v > 6)
            {
                return "ERR iblfaces is 1..6";
            }
            m_iblFacesPerFrame = uint32_t(*v);
        }
        else if (!args.empty() && args[0] == "moon")
        {
            if (args.size() == 2 && (args[1] == "0" || args[1] == "1"))
            {
                m_moonPerPixel = args[1] == "1";
            }
            else
            {
                std::map<std::string, std::string> values;
                const std::vector<std::string> options(args.begin() + 1, args.end());
                if (!Debug::ParseKeyValues(options, { "phase", "size", "radiance" }, values))
                {
                    return "ERR usage: cinema.sky moon 0|1 | [phase=DEG] [size=DEG] [radiance=L]";
                }
                for (const auto& [key, text] : values)
                {
                    const std::optional<float> v = Debug::ParseFloat(text);
                    if (!v || *v < 0.0f)
                    {
                        return "ERR bad " + key;
                    }
                    if (key == "phase")
                    {
                        m_dayCycle.SetMoonPhase((std::min)(*v, 180.0f) * kPi / 180.0f);
                    }
                    else if (key == "size")
                    {
                        m_moonRadius = 0.5f * *v * kPi / 180.0f;
                    }
                    else
                    {
                        m_moonRadiance = *v;
                    }
                }
            }
            char moonText[160];
            std::snprintf(moonText, sizeof(moonText), "OK moon=%d phase=%.1f size=%.2f radiance=%.2f",
                m_moonPerPixel ? 1 : 0, m_dayCycle.Settings().moonPhase * 180.0f / kPi, 2.0f * m_moonRadius * 180.0f / kPi,
                m_moonRadiance);
            return moonText;
        }
        else if (args.size() == 1 && args[0].rfind("twinkle=", 0) == 0)
        {
            const std::optional<float> v = Debug::ParseFloat(args[0].substr(8));
            if (!v || *v < 0.0f)
            {
                return "ERR bad twinkle";
            }
            m_starTwinkle = *v;
        }
        else if (args.size() == 2 && args[0] == "mean" && (args[1] == "gpu" || args[1] == "cpu"))
        {
            m_gpuSkyMeanCpu = args[1] == "cpu";
            m_gpuSkyMeanHour = -100.0f;
        }
        else if (args.size() == 1 && args[0].rfind("stars=", 0) == 0)
        {
            const std::optional<float> v = Debug::ParseFloat(args[0].substr(6));
            if (!v || *v < 0.0f)
            {
                return "ERR bad stars";
            }
            m_starBrightness = *v;
        }
        else if (!args.empty() && args[0] != "status")
        {
            return std::string("ERR usage: ") + kSkyUsage;
        }
        const DirectionalLight sun = app.GetDirectionalLight();
        const AtmosphereSkyStats gpuStats = app.GetRenderer().GetAtmosphereSkyStats();
        char gpuText[300];
        std::snprintf(gpuText, sizeof(gpuText),
            " gpu=%d gpuActive=%d gpuFrames=%u lutBuilds=%u skyFace=%u stars=%.2f twinkle=%.2f skyMean=%.4f mean=%s gpuMean=%s%.4f cpuMean=%.4f iblFaces=%u catalog=%d",
            m_gpuSky ? 1 : 0, gpuStats.active ? 1 : 0, unsigned(gpuStats.recordedFrames), unsigned(gpuStats.lutBuilds),
            unsigned(gpuStats.skyFaceSize), m_starBrightness, m_starTwinkle, m_skyMean, m_gpuSkyMeanCpu ? "cpu" : "gpu",
            gpuStats.meanValid ? "" : "(none)", gpuStats.meanLuminance, m_cpuSkyMean, unsigned(gpuStats.iblFacesPerFrame), gpuStats.starCatalogActive ? 1 : 0);
        char buffer[520];
        std::snprintf(buffer, sizeof(buffer),
            "OK applied=%d elev=%.3f mie=%.2f scale=%.2f disc=%.1f size=%ux%u buildMs=%.0f maxRadiance=%.3f sunT=%.3f,%.3f,%.3f sunColor=%.3f,%.3f,%.3f",
            m_skyApplied ? 1 : 0, m_sunElevation, m_skySettings.mieScale, m_skySettings.skyScale, m_skySettings.sunDiscMax,
            m_skySettings.width, m_skySettings.height, m_skyBuildMs, m_skyMaxRadiance,
            m_skyTransmittance[0], m_skyTransmittance[1], m_skyTransmittance[2], sun.color.r, sun.color.g, sun.color.b);
        return std::string(buffer) + gpuText;
    }

    void CinemaApp::ConfigureRipples(ApplicationCore& app)
    {
        m_rippleSettings.loopSeconds = m_shot.loopSeconds;
        m_ripples.Configure(m_rippleSettings);
        m_rippleParams.patchSize = m_rippleSettings.patchSize;
        m_rippleParams.slopeVariance = m_ripples.Stats().slopeVariance;
        app.GetRenderer().SetOceanSurfaceRippleParams(m_rippleParams);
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
        const bool ok = app.GetRenderer().UpdateOceanSurfaceRipples(m_ripples.Slopes().data(), m_rippleSettings.resolution);
        if (!ok && !m_rippleUploadFailed)
        {
            DebugLog("CinemaApp: UpdateOceanSurfaceRipples failed; the water has no ripples.\n");
        }
        m_rippleUploadFailed = !ok;
        m_ripplePushMs = float(NowMs() - start);
    }

    std::string CinemaApp::RippleCommand(ApplicationCore& app, const std::vector<std::string>& args)
    {
        Renderer& renderer = app.GetRenderer();
        if (!args.empty() && (args[0] == "0" || args[0] == "1"))
        {
            m_rippleParams.enabled = (args[0] == "1");
            renderer.SetOceanSurfaceRippleParams(m_rippleParams);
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
                renderer.SetOceanSurfaceRippleParams(m_rippleParams);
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
        return app.GetRenderer().UpdateOceanSurfaceHeights(m_surfaceHeights.data(), side, origin, origin,
                                                           kWorldSize / float(kOceanResolution));
    }

    SkyBakeRequest CinemaApp::MakeSkyRequest(float hour) const
    {
        const DayCycleLight light = m_dayCycle.Evaluate(hour);
        SkyBakeRequest request;
        std::copy(light.toSun, light.toSun + 3, request.toSun);
        std::copy(light.toMoon, light.toMoon + 3, request.toMoon);
        // The sky depends only on where the sun is, not on the light's fade: just after sunset the upper
        // air is still sunlit (twilight). Far below the horizon nothing is left, so the bake is skipped.
        request.sunWeight = light.sunElevation > -0.35f ? 1.0f : 0.0f;
        request.moonWeight = light.moonWeight;
        std::copy(m_dayCycle.Settings().moonColor, m_dayCycle.Settings().moonColor + 3, request.moonColor);
        request.hour = hour;
        return request;
    }

    void CinemaApp::ApplyDayLight(ApplicationCore& app, const DayCycleLight& light)
    {
        DirectionalLight sun = app.GetDirectionalLight();
        sun.yaw = light.yaw;
        sun.pitch = light.pitch;
        sun.color.r = light.color[0];
        sun.color.g = light.color[1];
        sun.color.b = light.color[2];
        sun.intensity = light.intensity;
        app.SetDirectionalLight(sun);
        m_sunElevation = light.sunElevation;
        app.GetRenderer().SetExposure(m_dayCycle.Exposure(light, m_skyMean));
    }

    void CinemaApp::ApplyGpuSky(ApplicationCore& app, float hour)
    {
        const DayCycleLight light = m_dayCycle.Evaluate(hour);
        const SkyBakeRequest request = MakeSkyRequest(hour);
        AtmosphereSkySettings gpu;
        gpu.enabled = true;
        std::copy(light.toSun, light.toSun + 3, gpu.toSun);
        std::copy(light.toMoon, light.toMoon + 3, gpu.toMoon);
        for (int c = 0; c < 3; ++c)
        {
            // Same units as the CPU bake: radiance per unit irradiance times the irradiance at the top.
            gpu.sunIlluminance[c] = m_skySettings.sunIrradiance;
            gpu.moonIlluminance[c] = request.moonWeight * request.moonColor[c];
        }
        gpu.mieScale = m_skySettings.mieScale;
        gpu.skyScale = m_skySettings.skyScale;
        gpu.groundAlbedo = m_skySettings.groundAlbedo;
        gpu.viewerAltitude = m_skySettings.viewerAltitude;
        gpu.discRadius = m_skySettings.sunDiscRadius;
        gpu.discMaxPerIlluminance = m_skySettings.sunDiscMax / (std::max)(m_skySettings.sunIrradiance, 1e-6f);
        // Stars come out as the sun goes below -2 deg and are full from -11 deg (nautical twilight, roughly).
        const float f = std::clamp((-light.sunElevation - 0.035f) / 0.16f, 0.0f, 1.0f);
        gpu.starIntensity = m_starBrightness * f * f * (3.0f - 2.0f * f);
        // The sun's own diurnal circle (CinemaDayCycle::SunDirection): x -> (0, cos tilt, sin tilt) about this
        // axis by the hour angle, so the stars turn with the sun and the moon.
        const float tilt = 0.5f * kPi - m_dayCycle.Settings().maxElevation;
        gpu.starAxis[0] = 0.0f;
        gpu.starAxis[1] = -std::sin(tilt);
        gpu.starAxis[2] = std::cos(tilt);
        gpu.starRotation = (hour - 6.0f) / 24.0f * 2.0f * kPi;
        // TD-3b: twinkle on the wave loop's clock, so a recorded loop repeats.
        gpu.starTwinkle = m_starTwinkle;
        gpu.moonPerPixel = m_moonPerPixel;
        gpu.moonDiscRadius = m_moonRadius;
        gpu.moonDiscRadiance = m_moonRadiance;
        gpu.iblFacesPerFrame = m_iblFacesPerFrame;
        gpu.starCatalog = m_starCatalog && m_starCatalogLoaded;
        gpu.starTime = m_time;
        gpu.starTwinklePeriod = m_shot.loopSeconds;
        Renderer& renderer = app.GetRenderer();
        renderer.SetAtmosphereSky(gpu);

        const auto hourGap = [](float a, float b)
        {
            const float d = std::fmod(std::fabs(a - b), 24.0f);
            return (std::min)(d, 24.0f - d);
        };
        // TD-3: the GPU cube's own mean (a few frames old); the CPU bake only for the A/B or until the first readback.
        const AtmosphereSkyStats gpuStats = renderer.GetAtmosphereSkyStats();
        const bool useGpuMean = !m_gpuSkyMeanCpu && gpuStats.meanValid;
        if (!useGpuMean && (hourGap(hour, m_gpuSkyMeanHour) > kGpuSkyMeanHours || m_gpuSkyMeanHour < 0.0f))
        {
            SunsetSkySettings meanSky = m_skySettings;
            meanSky.width = 64;
            meanSky.height = 32;
            meanSky.viewSteps = 16;
            meanSky.bakeThreads = 0;
            m_cpuSkyMean = CinemaSkyBaker::Bake(meanSky, m_atmosphere, request).meanRadiance;
            m_gpuSkyMeanHour = hour;
        }
        m_skyMean = useGpuMean ? gpuStats.meanLuminance : m_cpuSkyMean;
        m_skyHour = hour;
        m_skyApplied = true;
    }

    void CinemaApp::SetGpuSky(ApplicationCore& app, bool on)
    {
        if (on == m_gpuSky)
        {
            return;
        }
        m_gpuSky = on;
        m_skyBaker.Wait();
        if (!on)
        {
            DisableGpuSky(app);
            if (!m_dayCycleOn)
            {
                ApplySky(app);
            }
        }
        if (m_dayCycleOn)
        {
            TickDayCycle(app, 0.0f);
        }
    }

    void CinemaApp::DisableGpuSky(ApplicationCore& app)
    {
        Renderer& renderer = app.GetRenderer();
        if (renderer.GetAtmosphereSky().enabled)
        {
            AtmosphereSkySettings off = renderer.GetAtmosphereSky();
            off.enabled = false;
            renderer.SetAtmosphereSky(off);
        }
        m_gpuSkyMeanHour = -100.0f;
        m_skyHour = -100.0f;
    }

    void CinemaApp::ApplyBakedSky(ApplicationCore& app, SunsetSky&& sky, float hour)
    {
        const double start = NowMs();
        m_skyMean = sky.meanRadiance;
        m_skyMaxRadiance = sky.maxRadiance;
        m_skyBuildMs = sky.buildMs;
        Renderer& renderer = app.GetRenderer();
        const uint32_t width = sky.width;
        const uint32_t height = sky.height;
        renderer.SetSkyboxHdrEquirectData(std::move(sky.rgb), width, height);
        renderer.SetSkyboxLoadFormat(Renderer::SkyboxLoadFormat::HdrEquirect);
        renderer.RefreshEnvironmentAssets();
        m_skyHour = hour;
        m_skyApplied = true;
        ++m_skySwaps;
        m_skyApplyMs = float(NowMs() - start);
    }

    void CinemaApp::TickDayCycle(ApplicationCore& app, float deltaTime)
    {
        if (!m_dayCycleOn)
        {
            return;
        }
        const float period = (std::max)(m_dayCycle.Settings().periodSeconds, 1.0f);
        const float hoursPerSecond = 24.0f / period;
        const bool timeRuns = m_timePlaying && app.GetEditorMode() != EditorMode::Edit;
        if (timeRuns)
        {
            m_hour = std::fmod(m_hour + deltaTime * hoursPerSecond, 24.0f);
        }
        const auto hourGap = [](float a, float b)
        {
            const float d = std::fmod(std::fabs(a - b), 24.0f);   // m_skyHour < 0 = no sky yet: a large gap
            return (std::min)(d, 24.0f - d) + (b < 0.0f ? 24.0f : 0.0f);
        };
        if (m_gpuSky)
        {
            ApplyGpuSky(app, m_hour);
        }
        else if (app.GetFrameRecorder().IsRecording())
        {
            // Recording: the sky of exactly this frame, baked synchronously (slow, but no lag and no seam).
            m_skyBaker.Wait();
            if (hourGap(m_hour, m_skyHour) > 1e-5f)
            {
                SunsetSky sky = CinemaSkyBaker::Bake(m_skySettings, m_atmosphere, MakeSkyRequest(m_hour));
                ApplyBakedSky(app, std::move(sky), m_hour);
            }
        }
        else
        {
            if (std::optional<SkyBakeResult> done = m_skyBaker.Poll())
            {
                m_skyBakeLatencyMs = done->sky.buildMs + done->iblMs;
                m_skyIblMs = done->iblMs;
                ApplyBakedSky(app, std::move(done->sky), done->request.hour);
                if (done->iblValid)
                {
                    // After RefreshEnvironmentAssets (which resets the IBL): the next upload takes this one.
                    app.GetRenderer().AdoptPregeneratedIbl(std::move(done->ibl));
                }
            }
            if (!m_skyBaker.IsBusy() && hourGap(m_hour, m_skyHour) > (timeRuns ? kSkyRebakeHours : 1e-5f))
            {
                // Bake for where the sun will be when the bake lands, so the sky trails the light less.
                const float lead = timeRuns ? m_skyBakeLatencyMs * 1.0e-3f * hoursPerSecond : 0.0f;
                const float target = std::fmod(m_hour + lead, 24.0f);
                m_skyBaker.Start(m_skySettings, m_atmosphere, MakeSkyRequest(target));
            }
        }
        ApplyDayLight(app, m_dayCycle.Evaluate(m_hour));
    }

    void CinemaApp::SetDayCycle(ApplicationCore& app, bool on)
    {
        if (on == m_dayCycleOn)
        {
            return;
        }
        m_dayCycleOn = on;
        m_skyHour = -100.0f;
        if (!on)
        {
            m_timePlaying = false;
            m_skyBaker.Wait();
            DisableGpuSky(app);
            app.GetRenderer().SetExposure(m_dayCycle.Settings().baseExposure);
            DirectionalLight sun = MakeCinemaSunLight();
            m_sunElevation = sun.pitch;
            app.SetDirectionalLight(sun);
            ApplySky(app);
        }
    }

    std::string CinemaApp::TimeCommand(ApplicationCore& app, const std::vector<std::string>& args)
    {
        std::vector<std::string> options;
        for (const std::string& a : args)
        {
            if (a == "on" || a == "off")
            {
                SetDayCycle(app, a == "on");
            }
            else if (a == "play" || a == "pause")
            {
                if (a == "play")
                {
                    SetDayCycle(app, true);
                }
                m_timePlaying = (a == "play");
            }
            else if (a != "status")
            {
                options.push_back(a);
            }
        }
        std::map<std::string, std::string> values;
        if (!Debug::ParseKeyValues(options, { "hour", "start", "period", "adapt", "moon", "noon" }, values))
        {
            return std::string("ERR usage: ") + kTimeUsage;
        }
        DayCycleSettings settings = m_dayCycle.Settings();
        bool reconfigure = false;
        for (const auto& [key, text] : values)
        {
            const std::optional<float> v = Debug::ParseFloat(text);
            if (!v)
            {
                return "ERR bad " + key;
            }
            if (key == "hour")
            {
                if (*v < 0.0f || *v >= 24.0f)
                {
                    return "ERR hour must be in [0, 24)";
                }
                m_hour = *v;
                SetDayCycle(app, true);
            }
            else if (key == "start")
            {
                if (*v < 0.0f || *v >= 24.0f)
                {
                    return "ERR start must be in [0, 24)";
                }
                m_dayStartHour = *v;
            }
            else if (key == "period")
            {
                if (*v < 1.0f)
                {
                    return "ERR period must be >= 1 s";
                }
                settings.periodSeconds = *v;
            }
            else if (key == "adapt")
            {
                settings.adaptation = std::clamp(*v, 0.0f, 1.0f);
                reconfigure = true;
            }
            else if (key == "moon")
            {
                settings.moonIntensity = (std::max)(*v, 0.0f);
                reconfigure = true;
            }
            else if (key == "noon")
            {
                settings.maxElevation = std::clamp(*v, 0.2f, 1.55f);
                reconfigure = true;
            }
        }
        if (reconfigure || settings.periodSeconds != m_dayCycle.Settings().periodSeconds)
        {
            m_skyBaker.Wait();
            m_dayCycle.Configure(settings, &m_atmosphere);
            // Configure resets the reference key; its sky mean comes from a bake at the reference elevation.
            const float referenceHour = m_dayCycle.EveningHourAtElevation(settings.referenceElevation);
            const SunsetSky refSky = CinemaSkyBaker::Bake(m_skySettings, m_atmosphere, MakeSkyRequest(referenceHour));
            m_dayCycle.SetReferenceSkyMean(refSky.meanRadiance);
            m_skyHour = -100.0f;
        }
        if (m_dayCycleOn)
        {
            TickDayCycle(app, 0.0f);
        }
        const DayCycleLight light = m_dayCycle.Evaluate(m_hour);
        char buffer[400];
        std::snprintf(buffer, sizeof(buffer),
            "OK on=%d playing=%d hour=%.3f period=%.1f sunElev=%.3f moon=%d intensity=%.3f color=%.2f,%.2f,%.2f exposure=%.3f "
            "skyHour=%.3f skyMean=%.4f bakeMs=%.0f iblMs=%.0f applyMs=%.1f swaps=%u busy=%d",
            m_dayCycleOn ? 1 : 0, m_timePlaying ? 1 : 0, m_hour, m_dayCycle.Settings().periodSeconds, light.sunElevation,
            light.moonLight ? 1 : 0, light.intensity, light.color[0], light.color[1], light.color[2],
            app.GetRenderer().GetExposure(), m_skyHour, m_skyMean, m_skyBuildMs, m_skyIblMs, m_skyApplyMs, unsigned(m_skySwaps),
            m_skyBaker.IsBusy() ? 1 : 0);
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
            Wave::OceanSurfaceMesh serial = m_ocean;
            Wave::OceanSurfaceMesh parallel = m_ocean;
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
        Renderer& renderer = app.GetRenderer();
        UnderwaterSettings settings = renderer.GetUnderwaterSettings();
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
        if (!renderer.SetUnderwaterSettings(settings))
        {
            return "ERR underwater pass unavailable";
        }
        char buffer[200];
        std::snprintf(buffer, sizeof(buffer), "OK enabled=%d scatter=%.3f dist=%.1f inGraph=%d",
                      settings.enabled ? 1 : 0, settings.scattering, settings.maxDistance,
                      renderer.IsUnderwaterInGraph() ? 1 : 0);
        return buffer;
    }

    std::string CinemaApp::CausticCommand(ApplicationCore& app, const std::vector<std::string>& args)
    {
        Renderer& renderer = app.GetRenderer();
        OceanRippleParams& p = m_rippleParams;
        if (!args.empty() && (args[0] == "0" || args[0] == "1"))
        {
            p.causticEnabled = (args[0] == "1");
            renderer.SetOceanSurfaceRippleParams(p);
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
            renderer.SetOceanSurfaceRippleParams(p);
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
        ImGui::Checkbox("Pause", &m_paused);
        if (app.GetEditorMode() == EditorMode::Edit)
        {
            // Edit-mode timeline: the game time is held, this moves it.
            if (ImGui::SliderFloat("Timeline (s)", &m_time, 0.0f, m_shot.loopSeconds, "%.2f"))
            {
                m_editScrubbed = true;
            }
        }
        bool dayCycle = m_dayCycleOn;
        if (ImGui::Checkbox("Day cycle", &dayCycle))
        {
            SetDayCycle(app, dayCycle);
        }
        if (m_dayCycleOn)
        {
            ImGui::SameLine();
            ImGui::Checkbox("Play time", &m_timePlaying);
            ImGui::SliderFloat("Hour", &m_hour, 0.0f, 23.99f, "%.2f");
            bool gpuSky = m_gpuSky;
            if (ImGui::Checkbox("GPU sky", &gpuSky))
            {
                SetGpuSky(app, gpuSky);
            }
            if (m_gpuSky)
            {
                ImGui::SameLine();
                ImGui::SliderFloat("Stars", &m_starBrightness, 0.0f, 4.0f, "%.2f");
                ImGui::SliderFloat("Twinkle", &m_starTwinkle, 0.0f, 0.5f, "%.2f");
                ImGui::BeginDisabled(!m_starCatalogLoaded);
                ImGui::Checkbox("Real stars (BSC5)", &m_starCatalog);
                ImGui::EndDisabled();
                ImGui::Checkbox("Lit moon", &m_moonPerPixel);
                if (m_moonPerPixel)
                {
                    float phaseDeg = m_dayCycle.Settings().moonPhase * 180.0f / kPi;
                    if (ImGui::SliderFloat("Moon phase (deg, 0 = full)", &phaseDeg, 0.0f, 180.0f, "%.0f"))
                    {
                        m_dayCycle.SetMoonPhase(phaseDeg * kPi / 180.0f);
                    }
                    float sizeDeg = 2.0f * m_moonRadius * 180.0f / kPi;
                    if (ImGui::SliderFloat("Moon size (deg)", &sizeDeg, 0.3f, 4.0f, "%.2f"))
                    {
                        m_moonRadius = 0.5f * sizeDeg * kPi / 180.0f;
                    }
                    ImGui::SliderFloat("Moon radiance", &m_moonRadiance, 0.1f, 10.0f, "%.2f");
                }
                int iblFaces = int(m_iblFacesPerFrame);
                if (ImGui::SliderInt("IBL faces / frame", &iblFaces, 1, 6))
                {
                    m_iblFacesPerFrame = uint32_t(iblFaces);
                }
            }
        }
        if (ImGui::Button("Reset camera"))
        {
            ApplyShotCamera();
        }
        if (ImGui::CollapsingHeader("Character"))
        {
            bool changed = ImGui::Checkbox("Seated character", &m_characterOn);
            if (ImGui::Checkbox("On the sand (hug knees)", &m_characterOnGround))
            {
                m_sitPose = m_characterOnGround ? SitPoseParams::HugKnees() : SitPoseParams{};
                changed = true;
            }
            if (m_characterOnGround)
            {
                changed |= ImGui::DragFloat2("Position x,z", m_characterGround, 0.05f);
            }
            changed |= ImGui::SliderFloat("Yaw from seaward (deg)", &m_characterYawDeg, -180.0f, 180.0f, "%.0f");
            changed |= ImGui::SliderFloat("Hip flex", &m_sitPose.hipFlex, 0.0f, 160.0f, "%.0f");
            changed |= ImGui::SliderFloat("Knee flex", &m_sitPose.kneeFlex, 0.0f, 140.0f, "%.0f");
            changed |= ImGui::SliderFloat("Arms down", &m_sitPose.armDown, 0.0f, 90.0f, "%.0f");
            changed |= ImGui::SliderFloat("Arms forward", &m_sitPose.armForward, 0.0f, 120.0f, "%.0f");
            changed |= ImGui::SliderFloat("Elbow flex", &m_sitPose.elbowFlex, 0.0f, 120.0f, "%.0f");
            changed |= ImGui::SliderFloat("Forearm wrap", &m_sitPose.forearmWrap, -90.0f, 90.0f, "%.0f");
            changed |= ImGui::SliderFloat("Lean forward", &m_sitPose.spineLean, -20.0f, 40.0f, "%.0f");
            changed |= ImGui::SliderFloat("Head down", &m_sitPose.headTilt, -30.0f, 30.0f, "%.0f");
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
            if (ImGui::Button("Rebake character") && m_characterOn)
            {
                BuildCharacter(app, m_characterError);
            }
            ImGui::TextUnformatted(m_character.Status().c_str());
            if (!m_characterError.empty())
            {
                ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.3f, 1.0f), "%s", m_characterError.c_str());
            }
        }
        if (ImGui::CollapsingHeader("Camera path"))
        {
            ImGui::Checkbox("Follow path (Game / Play)", &m_cameraPathOn);
            ImGui::SameLine();
            ImGui::Checkbox("Show outside Edit", &m_cameraPathShow);
            ImGui::Text("keys %zu  length %.1f m  %.2f m/s", m_cameraPath.Keys().size(), m_cameraPath.Length(),
                        m_cameraPath.Length() / (std::max)(m_shot.loopSeconds, 1e-3f));
            if (ImGui::Button("Add key from camera"))
            {
                m_cameraPath.Add(CurrentCameraKey(app));
            }
            ImGui::SameLine();
            if (ImGui::Button("Remove last") && !m_cameraPath.Keys().empty())
            {
                m_cameraPath.Remove(m_cameraPath.Keys().size() - 1);
            }
            ImGui::SameLine();
            if (ImGui::Button("Clear"))
            {
                m_cameraPath.Clear();
            }
            if (ImGui::Button("Save"))
            {
                m_cameraPath.Save(ResolveNextToExe(m_cameraPathFile));
            }
            ImGui::SameLine();
            if (ImGui::Button("Load"))
            {
                m_cameraPath.Load(ResolveNextToExe(m_cameraPathFile));
            }
            ImGui::SameLine();
            ImGui::TextUnformatted(m_cameraPathFile.c_str());
            // Stage E2-2b: the key picked in the viewport (Edit mode); numbers here for precise values.
            m_keyEditor.Validate(m_cameraPath);
            const int selected = m_keyEditor.Selected();
            int op = m_keyEditor.GetOperation() == CameraPathKeyEditor::Operation::Rotate ? 1 : 0;
            ImGui::RadioButton("Move key", &op, 0);
            ImGui::SameLine();
            ImGui::RadioButton("Turn key", &op, 1);
            m_keyEditor.SetOperation(op == 1 ? CameraPathKeyEditor::Operation::Rotate : CameraPathKeyEditor::Operation::Translate);
            if (selected < 0)
            {
                ImGui::TextUnformatted("Click a key in the viewport (Edit mode) to edit it.");
            }
            else
            {
                CameraKey key = m_cameraPath.Keys()[size_t(selected)];
                ImGui::Text("Key %d", selected);
                bool edited = ImGui::DragFloat3("Position", key.position, 0.05f);
                edited |= ImGui::SliderAngle("Yaw", &key.yaw, -360.0f, 360.0f);
                edited |= ImGui::SliderAngle("Pitch", &key.pitch, -89.0f, 89.0f);
                // Stage E2-2c: timing. Key 0 is always passed at the start of the lap.
                if (selected > 0)
                {
                    bool autoTime = key.time < 0.0f;
                    if (ImGui::Checkbox("Auto time", &autoTime))
                    {
                        key.time = autoTime ? -1.0f : m_cameraPath.KeyTime(size_t(selected));
                        edited = true;
                    }
                    if (!autoTime)
                    {
                        edited |= ImGui::SliderFloat("Time (lap)", &key.time, 0.001f, 0.999f, "%.3f");
                    }
                    else
                    {
                        ImGui::Text("Time (lap) %.3f (by length)", m_cameraPath.KeyTime(size_t(selected)));
                    }
                }
                edited |= ImGui::SliderFloat("Ease", &key.ease, 0.0f, 1.0f, "%.2f");
                if (m_cameraPath.IgnoredTimes() > 0)
                {
                    ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f), "%u key time(s) not increasing, ignored",
                                       m_cameraPath.IgnoredTimes());
                }
                if (edited)
                {
                    m_cameraPath.SetKey(size_t(selected), key);
                }
                if (ImGui::Button("Key from camera"))
                {
                    CameraKey fromCamera = CurrentCameraKey(app);
                    fromCamera.time = key.time;
                    fromCamera.ease = key.ease;
                    m_cameraPath.SetKey(size_t(selected), fromCamera);
                }
                ImGui::SameLine();
                if (ImGui::Button("Deselect"))
                {
                    m_keyEditor.Select(-1);
                }
            }
        }
        if (ImGui::SliderFloat("Loop seconds", &m_shot.loopSeconds, 4.0f, 32.0f))
        {
            RebuildWaves();
            ConfigureRipples(app);
        }
        bool rippleChanged = ImGui::Checkbox("Ripples", &m_rippleParams.enabled);
        rippleChanged |= ImGui::SliderFloat("Ripple strength", &m_rippleParams.strength, 0.0f, 3.0f);
        rippleChanged |= ImGui::Checkbox("Caustics", &m_rippleParams.causticEnabled);
        rippleChanged |= ImGui::SliderFloat("Caustic strength", &m_rippleParams.causticStrength, 0.0f, 3.0f);
        if (rippleChanged)
        {
            app.GetRenderer().SetOceanSurfaceRippleParams(m_rippleParams);
        }
    }
}

SASAMI_IMPLEMENT_APPLICATION(SasamiEngine::Sample::Cinema::CinemaApp, 1920, 1080, L"Cinema Sample")
