#include "DotNetHost.h"

#include <windows.h>
#include <hostfxr.h>
#include <nethost.h>
#include <cstdio>

namespace SasamiEngine::Sample::Script
{
    namespace
    {
        std::string FormatHResult(const char* what, int rc)
        {
            char buffer[96];
            std::snprintf(buffer, sizeof(buffer), "%s failed (0x%08X)", what, static_cast<unsigned>(rc));
            return buffer;
        }
    }

    bool DotNetHost::Initialize(const std::wstring& runtimeConfigPath, std::string& error)
    {
        if (m_loadAssemblyAndGetFunctionPointer) {
            return true;
        }

        // nethost finds hostfxr.dll of the installed .NET (DOTNET_ROOT, then the registered install location).
        wchar_t hostfxrPath[MAX_PATH];
        size_t hostfxrPathSize = MAX_PATH;
        int rc = get_hostfxr_path(hostfxrPath, &hostfxrPathSize, nullptr);
        if (rc != 0) {
            error = FormatHResult("get_hostfxr_path (is the .NET runtime installed?)", rc);
            return false;
        }

        HMODULE hostfxr = LoadLibraryW(hostfxrPath);
        if (!hostfxr) {
            error = "LoadLibrary(hostfxr.dll) failed";
            return false;
        }
        auto initForConfig = reinterpret_cast<hostfxr_initialize_for_runtime_config_fn>(
            GetProcAddress(hostfxr, "hostfxr_initialize_for_runtime_config"));
        auto getDelegate = reinterpret_cast<hostfxr_get_runtime_delegate_fn>(
            GetProcAddress(hostfxr, "hostfxr_get_runtime_delegate"));
        auto close = reinterpret_cast<hostfxr_close_fn>(GetProcAddress(hostfxr, "hostfxr_close"));
        if (!initForConfig || !getDelegate || !close) {
            error = "hostfxr.dll lacks the hosting exports";
            return false;
        }

        // 0 = started, 1 / 2 = a runtime already runs in this process (success codes); errors are negative.
        hostfxr_handle context = nullptr;
        rc = initForConfig(runtimeConfigPath.c_str(), nullptr, &context);
        if (rc < 0 || !context) {
            if (context) {
                close(context);
            }
            error = FormatHResult("hostfxr_initialize_for_runtime_config (missing runtimeconfig.json or .NET 11 runtime?)", rc);
            return false;
        }

        void* loadFn = nullptr;
        rc = getDelegate(context, hdt_load_assembly_and_get_function_pointer, &loadFn);
        // The delegate stays valid after the context is closed; the runtime itself keeps running.
        close(context);
        if (rc < 0 || !loadFn) {
            error = FormatHResult("hostfxr_get_runtime_delegate", rc);
            return false;
        }
        m_loadAssemblyAndGetFunctionPointer = reinterpret_cast<load_assembly_and_get_function_pointer_fn>(loadFn);
        return true;
    }

    void* DotNetHost::GetFunction(const std::wstring& assemblyPath, const wchar_t* typeName,
                                  const wchar_t* methodName, std::string& error) const
    {
        if (!m_loadAssemblyAndGetFunctionPointer) {
            error = ".NET runtime not initialized";
            return nullptr;
        }
        void* function = nullptr;
        const int rc = m_loadAssemblyAndGetFunctionPointer(assemblyPath.c_str(), typeName, methodName,
                                                           UNMANAGEDCALLERSONLY_METHOD, nullptr, &function);
        if (rc < 0 || !function) {
            error = FormatHResult("load_assembly_and_get_function_pointer", rc);
            return nullptr;
        }
        return function;
    }
}
