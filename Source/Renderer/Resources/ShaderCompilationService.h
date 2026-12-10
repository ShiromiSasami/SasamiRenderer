#pragma once
#include <string>

#include "NativeTools/Compile/Shader/ShaderCompiler.h"

struct ID3D12Device;

namespace SasamiEngine::inline Renderer::Resources::ShaderCompilationService
{
    // Device-dependent: clamp the requested shader model to what the D3D12 device supports.
    std::string ResolveEffectiveShaderModel(ID3D12Device* device, const std::string& requestedModel);
    std::wstring ResolveEffectiveComputeShaderTarget(ID3D12Device* device, const std::string& requestedModel);
    void ResolveEffectiveVsPsTargets(ID3D12Device* device, const std::string& requestedModel,
                                     std::string& outVsTarget, std::string& outPsTarget);

    // Device-independent: paths, .cso staleness and the DXC calls (NativeTools/Compile/Shader).
    using NativeTools::Compile::ShaderCompiler::GetConfiguredShaderModel;
    using NativeTools::Compile::ShaderCompiler::GetShaderSourceRoot;
    using NativeTools::Compile::ShaderCompiler::ResolveShaderPath;
    using NativeTools::Compile::ShaderCompiler::ResolveCompiledShaderPath;
    using NativeTools::Compile::ShaderCompiler::IsCompiledShaderUpToDate;
    using NativeTools::Compile::ShaderCompiler::CreateDxcInstance;
    using NativeTools::Compile::ShaderCompiler::CompileShader;
    using NativeTools::Compile::ShaderCompiler::LogShaderResolveMessage;
    using NativeTools::Compile::ShaderCompiler::GetOrCompileShaderBytecodeDxc;
}

namespace SasamiEngine::inline Renderer { namespace ShaderCompilationService = Resources::ShaderCompilationService; }
