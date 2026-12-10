#pragma once
#include <cstdint>
#include <d3dcompiler.h>
#include <filesystem>
#include <string>
#include <vector>
#include <windows.h>
#include <wrl/client.h>

// The device-independent half of shader compilation: where HLSL sources and compiled .cso
// files live, whether a .cso is stale (it follows quoted #includes), and the DXC calls.
// The device-dependent shader model choice stays in Renderer/Resources/ShaderCompilationService.h,
// which re-exports these names, so callers keep writing ShaderCompilationService::X.
namespace SasamiEngine::NativeTools::Compile::ShaderCompiler
{
    // RENDERER_SHADER_MODEL, or the default the build precompiles with (see the .cpp).
    std::string GetConfiguredShaderModel();

    std::filesystem::path GetShaderSourceRoot();
    std::filesystem::path ResolveShaderPath(const wchar_t* relativeFileName);
    std::filesystem::path ResolveCompiledShaderPath(const std::filesystem::path& sourcePath,
                                                    const char* entry,
                                                    const char* target);

    bool IsCompiledShaderUpToDate(const std::filesystem::path& compiledPath,
                                  const std::filesystem::path& sourcePath);

    // DxcCreateInstance from one dxcompiler.dll for the whole process (DXC_DLL,
    // DXC_EXECUTABLE's folder, the bundled Compile/DXC, the exe folder, then the system).
    HRESULT CreateDxcInstance(REFCLSID clsid, REFIID iid, void** outObject);

    bool CompileShader(const std::filesystem::path& sourcePath,
                       const char* entry,
                       const char* target,
                       Microsoft::WRL::ComPtr<ID3DBlob>& outShader,
                       bool spirv = false);

    void LogShaderResolveMessage(const std::filesystem::path& sourcePath,
                                 const char* entry,
                                 const char* target,
                                 const char* action,
                                 const std::filesystem::path& compiledPath);

    // DXC-bytecode variant of the disk cache above, for the ad-hoc compile paths
    // (SWRT/GI/Fluid/Particles/DXR library) that bypass RenderPipelineStateCache.
    // entry may be empty for library targets (lib_6_x), which take no entry point.
    // Compiles with -HV 2021, which CompileShader does not pass.
    bool GetOrCompileShaderBytecodeDxc(const char* logTag,
                                       const wchar_t* relPath,
                                       const char* entry,
                                       const char* profile,
                                       std::vector<uint8_t>& outBytecode);
}
