#include "RenderDocCapture.h"

#include "Common/Tools/DebugOutput.h"
#include "renderdoc/renderdoc_app.h"

#include <filesystem>
#include <vector>
#include <windows.h>

namespace SasamiEngine::Application::Diagnostics
{
    namespace
    {
        RENDERDOC_API_1_6_0* g_api = nullptr;

        std::string CapturePath(uint32_t index)
        {
            uint32_t length = 0;
            if (!g_api->GetCapture(index, nullptr, &length, nullptr) || length == 0) {
                return {};
            }
            std::vector<char> path(length);
            g_api->GetCapture(index, path.data(), &length, nullptr);
            return path.data();
        }
    }

    void LoadRenderDocFromEnvironment()
    {
        wchar_t dllPath[MAX_PATH]{};
        const DWORD length = GetEnvironmentVariableW(L"SASAMI_RENDERDOC", dllPath, MAX_PATH);
        if (length == 0) {
            return;
        }
        // Absolute paths only: a bare name would let LoadLibraryW pick a renderdoc.dll from the search path.
        if (length >= MAX_PATH || !std::filesystem::path(dllPath).is_absolute()) {
            DebugLog("[RenderDoc] SASAMI_RENDERDOC must be an absolute path shorter than MAX_PATH; not loaded\n");
            return;
        }
        HMODULE module = LoadLibraryW(dllPath);
        if (!module) {
            DebugLog("[RenderDoc] SASAMI_RENDERDOC is set but renderdoc.dll failed to load\n");
            return;
        }
        auto getApi = reinterpret_cast<pRENDERDOC_GetAPI>(GetProcAddress(module, "RENDERDOC_GetAPI"));
        void* api = nullptr;
        if (!getApi || getApi(eRENDERDOC_API_Version_1_6_0, &api) != 1 || !api) {
            DebugLog("[RenderDoc] RENDERDOC_GetAPI 1.6.0 failed\n");
            return;
        }
        g_api = static_cast<RENDERDOC_API_1_6_0*>(api);
        // The overlay would end up in every screenshot the pipe takes.
        g_api->MaskOverlayBits(eRENDERDOC_Overlay_None, eRENDERDOC_Overlay_None);
        int major = 0;
        int minor = 0;
        int patch = 0;
        g_api->GetAPIVersion(&major, &minor, &patch);
        char message[96];
        snprintf(message, sizeof(message), "[RenderDoc] loaded (API %d.%d.%d)\n", major, minor, patch);
        DebugLog(message);
    }

    std::string RenderDocStatus()
    {
        if (!g_api) {
            return "loaded=0 captures=0 last=";
        }
        const uint32_t count = g_api->GetNumCaptures();
        return "loaded=1 captures=" + std::to_string(count) + " last=" + (count > 0 ? CapturePath(count - 1) : std::string());
    }

    std::string RenderDocTriggerCapture(const std::string& pathTemplate)
    {
        if (!g_api) {
            return "RenderDoc is not loaded (launch with SASAMI_RENDERDOC=<renderdoc.dll>)";
        }
        const std::filesystem::path parent = std::filesystem::path(pathTemplate).parent_path();
        std::error_code error;
        if (!parent.empty()) {
            std::filesystem::create_directories(parent, error);
            if (error) {
                return "could not create " + parent.string();
            }
        }
        g_api->SetCaptureFilePathTemplate(pathTemplate.c_str());
        g_api->TriggerCapture();
        DebugLog(("[RenderDoc] capture triggered: " + pathTemplate + "\n").c_str());
        return {};
    }
}
