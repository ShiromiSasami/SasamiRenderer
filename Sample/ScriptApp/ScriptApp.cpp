#include "ScriptApp.h"
#include "Application/Tools/AppTools.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "ApplicationCore.h"
#include "Application/RenderTypes/Materials.h"
#include "Object/SampleFloorBox.h"
#include "Light/DefaultSunLight.h"
#include "ApplicationEntryPoint.h"
#include "Input/CameraInputBinding.h"
#include "Object/StaticModel.h"
#include "UI/ImGuiCoordinator.h"
import Sasami.Common;

#include <windows.h>
#include <string>
#include "Application/UI/UIText.h"

namespace SasamiEngine::Sample::Script
{
    namespace
    {
        constexpr const wchar_t* SCRIPT_TYPE = L"SasamiScript.ScriptHost, ScriptApp.Managed";

        // Last line C# logged; the selftest compares it after Ping. C# only calls back on the thread that called
        // into it (the main thread), so no lock.
        std::string g_lastScriptLog;

        void OnScriptLog(const char* utf8)
        {
            g_lastScriptLog = utf8 ? utf8 : "";
            DebugLog(("[Script] " + g_lastScriptLog + "\n").c_str());
        }

        // <exe dir>\ScriptApp.Managed\ScriptApp.Managed.dll, where ScriptApp.vcxproj's dotnet build puts it.
        std::wstring ManagedDirectory()
        {
            wchar_t exePath[MAX_PATH];
            const DWORD length = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
            std::wstring dir(exePath, length);
            dir.resize(dir.find_last_of(L"\\/") + 1);
            return dir + L"ScriptApp.Managed\\";
        }
    }

    bool ScriptApp::StartScripting(std::string& error)
    {
        const std::wstring dir = ManagedDirectory();
        if (!m_dotnet.Initialize(dir + L"ScriptApp.Managed.runtimeconfig.json", error)) {
            return false;
        }
        const std::wstring assembly = dir + L"ScriptApp.Managed.dll";
        auto initialize = reinterpret_cast<InitializeFn>(m_dotnet.GetFunction(assembly, SCRIPT_TYPE, L"Initialize", error));
        m_add = reinterpret_cast<AddFn>(m_dotnet.GetFunction(assembly, SCRIPT_TYPE, L"Add", error));
        m_ping = reinterpret_cast<PingFn>(m_dotnet.GetFunction(assembly, SCRIPT_TYPE, L"Ping", error));
        if (!initialize || !m_add || !m_ping) {
            m_add = nullptr;
            m_ping = nullptr;
            return false;
        }
        return initialize(reinterpret_cast<void*>(&OnScriptLog)) == 0;
    }

    std::string ScriptApp::RunSelfTest() const
    {
        if (!m_add || !m_ping) {
            return "ERR script not started: " + m_scriptError;
        }
        const int sum = m_add(2, 3);
        g_lastScriptLog.clear();
        m_ping(7);
        const bool ok = sum == 5 && g_lastScriptLog == "ping 7";
        return std::string(ok ? "OK" : "ERR") + " script add(2,3)=" + std::to_string(sum) + " ping log=\"" +
               g_lastScriptLog + "\"";
    }

    void ScriptApp::OnInit(ApplicationCore& app)
    {
        m_camera = app.CreateCameraObject();
        if (!m_camera || !app.SetMainCamera(m_camera)) {
            DebugLog("ScriptApp: camera setup failed.\n");
            app.RequestQuit();
            return;
        }
        m_camera->SetTarget(0.0f, 2.4f, -3.6f);
        m_camera->SetYawPitch(0.0f, 0.4f);
        m_camera->SetMoveSpeed(4.0f);

        app.UseDefaultRenderNodePreset();
        app.SetDirectionalLight(MakeDefaultSunLight());

        StaticModel* floorModel = app.CreateStaticModel();
        if (!floorModel) {
            DebugLog("ScriptApp: Floor object creation failed.\n");
            app.RequestQuit();
            return;
        }
        AddSampleFloorBox(*floorModel, MakeOpaqueSurfaceMaterial(0.52f, 0.54f, 0.58f, 0.9f, 0.0f));

        // A missing .NET 11 runtime or managed build only disables scripting; the app keeps rendering.
        DebugLog("ScriptApp: .NET runtime start\n");
        if (StartScripting(m_scriptError)) {
            DebugLog("ScriptApp: .NET runtime ready\n");
        } else {
            DebugLog(("ScriptApp: .NET runtime failed: " + m_scriptError + "\n").c_str());
        }

        if (Debug::DebugCommandRegistry* registry = Tools::GetDebugCommandRegistry(app)) {
            // The lambda captures this; ScriptApp outlives the registry (ApplicationEntryPoint.h declares the
            // application before ApplicationCore).
            registry->Register("script.selftest",
                "- call C# Add(2,3) and Ping(7) (C# logs back through the C++ callback); OK when both directions work",
                [this](const std::vector<std::string>&) -> std::string { return RunSelfTest(); });
        }

        m_inputConnections = ConnectCameraInput([this]() { return m_camera; });

        ImGuiCoordinator::Instance().RegisterTab("Script", "Script", "C# Script", [this]() {
            if (m_add) {
                UI::Text("C# runtime: ready");
                UI::Text("Last C# log: %s", g_lastScriptLog.c_str());
            } else {
                UI::Text("C# runtime: unavailable");
                UI::TextDisabled("%s", m_scriptError.c_str());
            }
        });
    }

    void ScriptApp::OnUpdate(ApplicationCore& app, float deltaTime)
    {
        (void)app;
        if (m_camera) {
            m_camera->Update(deltaTime);
        }
    }

    void ScriptApp::OnRender(ApplicationCore& app)
    {
        if (!app.IsRendererReady()) {
            return;
        }
        app.RenderFrame();
    }

    void ScriptApp::OnShutdown(ApplicationCore& app)
    {
        m_inputConnections.clear();
        app.ClearObjects();
        m_camera = nullptr;
    }
}

SASAMI_IMPLEMENT_APPLICATION(SasamiEngine::Sample::Script::ScriptApp, 1280, 720, L"C# Script Sample")
