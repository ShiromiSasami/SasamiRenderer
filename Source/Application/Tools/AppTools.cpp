#include "Application/Tools/AppTools.h"

#include "Application/AppModule.h"
#include "Application/ApplicationCore.h"
#include "Application/Debug/DebugOverlays.h"
#include "Application/Debug/RemoteControl/DebugRemoteControlServer.h"
#include "Application/Debug/RemoteControl/DebugNamedPipeTransport.h"
#include "Application/Debug/RemoteControl/DebugSceneCommands.h"
#include "Application/Debug/RemoteControl/DebugCaptureCommands.h"
#include "Application/Debug/RemoteControl/DebugAppCommands.h"
#include "Application/Debug/RemoteControl/DebugRenderCommands.h"
#include "Application/Debug/RemoteControl/DebugReflectionProbeCommands.h"
#include "Application/Debug/RemoteControl/DebugDecalCommands.h"
#include "Application/Debug/RemoteControl/DebugSplatCommands.h"
#include "Application/Debug/RemoteControl/DebugLightCommands.h"
#include "Application/Debug/RemoteControl/DebugVoxelCommands.h"
#include "Application/Debug/RemoteControl/DebugVoxelWindFluidCommands.h"
#include "Application/Debug/RemoteControl/DebugCrowdCommands.h"
#include "Application/Debug/RemoteControl/DebugParticleCharacterCommands.h"
#include "Application/Debug/RemoteControl/DebugAnimCommands.h"
#include "Application/Debug/RemoteControl/DebugToonCommands.h"
#include "Application/Debug/RemoteControl/DebugStylizedPbrCommands.h"
#include "Application/Debug/RemoteControl/DebugSubsurfaceCommands.h"
#include "Application/Debug/RemoteControl/DebugClearCoatCommands.h"
#include "Application/Debug/RemoteControl/DebugFluidCommands.h"
#include "Application/Debug/RemoteControl/DebugSmokeMeshCommands.h"
#include "Application/Debug/RemoteControl/DebugCullingCommands.h"
#include "Application/Debug/RemoteControl/DebugLightmapCommands.h"
#include "Application/Debug/RemoteControl/DebugSurfaceCacheCommands.h"
#include "Application/Debug/RemoteControl/DebugEditorCommands.h"
#include "Application/Debug/RemoteControl/DebugMeshSliceCommands.h"
#include "Application/Debug/RemoteControl/DebugRagdollCommands.h"
#include "Application/Editor/DirectionalLightGizmo.h"
#include "Application/Editor/EditorStartupSettings.h"
#include "Application/Editor/EditorWindows.h"
#include "Application/UI/ImGuiCoordinator.h"
import Sasami.Common;

#include <stdexcept>
#include <string>

namespace SasamiEngine::inline Application::Tools
{
    namespace
    {
        // Registered top to bottom, in the order of the fixed calls this table replaced.
        constexpr AppModule BUILT_IN_APP_MODULES[] = {
            { "Scene", Debug::RegisterSceneCommands },
            { "Capture", Debug::RegisterCaptureCommands },
            { "Render", Debug::RegisterRenderCommands },
            { "ReflectionProbe", Debug::RegisterReflectionProbeCommands },
            { "Decal", Debug::RegisterDecalCommands },
            { "Splat", Debug::RegisterSplatCommands },
            { "Light", Debug::RegisterLightCommands },
            { "Voxel", Debug::RegisterVoxelCommands },
            { "VoxelWindFluid", Debug::RegisterVoxelWindFluidCommands },
            { "Crowd", Debug::RegisterCrowdCommands },
            { "ParticleCharacter", Debug::RegisterParticleCharacterCommands },
            { "Anim", Debug::RegisterAnimCommands },
            { "Toon", Debug::RegisterToonCommands },
            { "StylizedPbr", Debug::RegisterStylizedPbrCommands },
            { "Subsurface", Debug::RegisterSubsurfaceCommands },
            { "ClearCoat", Debug::RegisterClearCoatCommands },
            { "Fluid", Debug::RegisterFluidCommands },
            { "SmokeMesh", Debug::RegisterSmokeMeshCommands },
            { "Culling", Debug::RegisterCullingCommands },
            { "Lightmap", Debug::RegisterLightmapCommands },
            { "SurfaceCache", Debug::RegisterSurfaceCacheCommands },
            { "Editor", Debug::RegisterEditorCommands },
            { "MeshSlice", Debug::RegisterMeshSliceCommands },
            { "Ragdoll", Debug::RegisterRagdollCommands },
            { "App", Debug::RegisterAppCommands },
        };
    }

    AppTools::AppTools(ApplicationCore& app)
        : m_debugOverlays(std::make_unique<Debug::DebugOverlays>()),
          m_directionalLightGizmo(std::make_unique<Editor::DirectionalLightGizmo>()),
          m_editorWindows(std::make_unique<Editor::EditorWindows>())
    {
        StartRemoteControl(app);
    }

    AppTools::~AppTools() = default;

    Debug::DebugCommandRegistry* AppTools::GetDebugCommandRegistry()
    {
        // Null rather than a dangling reference when remote control is off, so callers are
        // forced to handle the (normal) case where SASAMI_DEBUG_REMOTE was never set.
        return m_debugRemoteControl ? &m_debugRemoteControl->Registry() : nullptr;
    }

    // Opt-in via SASAMI_DEBUG_REMOTE=1, matching the existing SASAMI_* toggles. Off by
    // default so a normal run never opens an endpoint, and so shipping builds are unaffected.
    void AppTools::StartRemoteControl(ApplicationCore& app)
    {
        // GetEnvironmentVariableA rather than std::getenv, matching SASAMI_GPU_VALIDATION
        // in Dx12GraphicsDeviceInit (getenv is rejected as deprecated by this build).
        char enabled[8]{};
        const DWORD length = GetEnvironmentVariableA("SASAMI_DEBUG_REMOTE", enabled, sizeof(enabled));
        if (length == 0 || enabled[0] != '1') {
            return;
        }

        auto server = std::make_unique<Debug::DebugRemoteControlServer>();
        for (const AppModule& module : BUILT_IN_APP_MODULES) {
            module.registerCommands(server->Registry(), app);
        }
        // SASAMI_DEBUG_PIPE=<name> picks another pipe (\\.\pipe\<name>), so a second app can be driven
        // while another instance holds the default one (the pipe allows a single instance).
        char pipeName[128]{};
        const DWORD pipeLength = GetEnvironmentVariableA("SASAMI_DEBUG_PIPE", pipeName, sizeof(pipeName));
        auto transport = (pipeLength > 0 && pipeLength < sizeof(pipeName))
            ? std::make_unique<Debug::DebugNamedPipeTransport>(std::string(R"(\\.\pipe\)") + pipeName)
            : std::make_unique<Debug::DebugNamedPipeTransport>();
        if (!server->Start(std::move(transport))) {
            return;
        }
        m_debugRemoteControl = std::move(server);
    }

    void AppTools::RegisterImGui(ApplicationCore& app)
    {
        // Before the first NewFrame, when ImGui reads imgui.ini; no saved entry = editor shown.
        // A renderer re-init makes a new ImGui context, which needs the handler again.
        if (!m_editorStartupApplied) {
            m_editorStartupApplied = true;
            m_editorWindows->SetVisible(true);
        }
        Editor::EditorStartupSettings::Register(*m_editorWindows);
        m_debugOverlays->RegisterDraws(app);
        ImGuiCoordinator::Instance().RegisterOverlay([this, &app]() { m_directionalLightGizmo->Draw(app); });
        ImGuiCoordinator::Instance().RegisterOverlay([this, &app]() { m_editorWindows->Draw(app); });
    }

    void AppTools::UpdateEditorMode(ApplicationCore& app)
    {
        m_editorModeController.Tick(app);
    }

    void AppTools::AfterGameUpdate(ApplicationCore& app, float deltaTime)
    {
        if (m_debugRemoteControl) {
            // Main thread only: the handlers touch the scene and camera.
            Profiler::ScopedCpuEvent commandEvent("DebugCommands");
            m_debugRemoteControl->DrainPendingCommands();
        }
        // After the commands, so debug.record start/stop take effect on this frame.
        Profiler::ScopedCpuEvent overlayEvent("DebugOverlays::Tick");
        m_debugOverlays->Tick(app, deltaTime);
    }

    bool AppTools::PresentsEditorView() const
    {
        return m_editorWindows->IsVisible() && !m_editorWindows->PlaySession().IsPlayingFullWindow();
    }

    void AppTools::StopRemoteControl()
    {
        m_debugRemoteControl.reset();
    }

    void AppTools::Shutdown(ApplicationCore& app)
    {
        m_debugOverlays->Stop(app);
    }

    AppTools& Get(ApplicationCore& app)
    {
        auto* tools = dynamic_cast<AppTools*>(app.GetTools());
        if (!tools) {
            throw std::logic_error("Tools::Get: no AppTools installed on the ApplicationCore");
        }
        return *tools;
    }

    Debug::DebugCommandRegistry* GetDebugCommandRegistry(ApplicationCore& app)
    {
        auto* tools = dynamic_cast<AppTools*>(app.GetTools());
        return tools ? tools->GetDebugCommandRegistry() : nullptr;
    }
}
