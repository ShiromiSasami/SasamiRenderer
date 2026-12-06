#pragma once

#include <coreclr_delegates.h>
#include <string>

namespace SasamiEngine::Sample::Script
{
    // Starts the .NET runtime inside the process through hostfxr (the official native hosting API:
    // https://learn.microsoft.com/dotnet/core/tutorials/netcore-hosting) and hands out pointers to
    // [UnmanagedCallersOnly] methods of managed assemblies. CoreCLR cannot be unloaded, so the runtime lives
    // until the process exits; there is no Shutdown.
    class DotNetHost
    {
    public:
        // runtimeConfigPath: <assembly>.runtimeconfig.json written by `dotnet build`; it names the framework
        // (net11.0) the runtime is resolved from. Returns false and fills error on any failure.
        bool Initialize(const std::wstring& runtimeConfigPath, std::string& error);

        // typeName is assembly-qualified ("Namespace.Type, Assembly"). Returns nullptr and fills error when the
        // method is missing or not [UnmanagedCallersOnly].
        void* GetFunction(const std::wstring& assemblyPath, const wchar_t* typeName, const wchar_t* methodName,
                          std::string& error) const;

    private:
        load_assembly_and_get_function_pointer_fn m_loadAssemblyAndGetFunctionPointer = nullptr;
    };
}
