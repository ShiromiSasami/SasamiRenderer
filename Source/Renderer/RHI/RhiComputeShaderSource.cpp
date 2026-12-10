#include "Renderer/RHI/RhiComputeShaderSource.h"

#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/RHI/GraphicsDevice.h"
#if RHI_DIRECTX11
#include "Renderer/Backends/DirectX11/Dx11ConversionUtils.h"
#endif

#include <filesystem>
#include <fstream>
#include <iterator>

namespace SasamiEngine::inline Renderer::RHI
{
    namespace
    {
        std::string Narrow(const wchar_t* text)
        {
            return std::filesystem::path(text).string();
        }

        bool CopyBlob(ID3DBlob* blob, std::vector<uint8_t>& outCode)
        {
            if (blob == nullptr || blob->GetBufferSize() == 0) {
                return false;
            }
            const auto* bytes = static_cast<const uint8_t*>(blob->GetBufferPointer());
            outCode.assign(bytes, bytes + blob->GetBufferSize());
            return true;
        }
    }

    bool LoadRhiComputeShader(RhiBackendApi api,
                              const wchar_t* relPath,
                              const char* entry,
                              std::vector<uint8_t>& outCode,
                              std::string& outError)
    {
        outCode.clear();
        const std::string name = Narrow(relPath) + " (" + entry + ")";
        switch (api) {
        case RhiBackendApi::DirectX12:
            if (ShaderCompilationService::GetOrCompileShaderBytecodeDxc("RhiCompute", relPath, entry, "cs_6_0", outCode)
                && !outCode.empty()) {
                return true;
            }
            outError = "DXIL compile failed: " + name;
            return false;
        case RhiBackendApi::Vulkan: {
            Microsoft::WRL::ComPtr<ID3DBlob> blob;
            if (ShaderCompilationService::CompileShader(ShaderCompilationService::ResolveShaderPath(relPath),
                                                        entry, "cs_6_0", blob, true)
                && CopyBlob(blob.Get(), outCode)) {
                return true;
            }
            outError = "SPIR-V compile failed: " + name;
            return false;
        }
        case RhiBackendApi::DirectX11: {
#if RHI_DIRECTX11
            Microsoft::WRL::ComPtr<ID3DBlob> blob;
            if (Backends::DirectX11::CompileDx11Shader(relPath, entry, "cs_5_0", blob) && CopyBlob(blob.Get(), outCode)) {
                return true;
            }
#endif
            outError = "DXBC compile failed: " + name;
            return false;
        }
        case RhiBackendApi::OpenGL: {
            const std::filesystem::path source = ShaderCompilationService::ResolveShaderPath(relPath);
            const std::filesystem::path glsl = source.parent_path() / "Generated"
                / (source.stem().wstring() + L"." + std::filesystem::path(entry).wstring() + L".glsl");
            std::ifstream file(glsl, std::ios::binary);
            if (file) {
                outCode.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
            }
            if (!outCode.empty()) {
                return true;
            }
            outError = "generated GLSL not found: " + glsl.string()
                + " (run Source/NativeTools/Compile/ShaderGen/compute_glsl_gen.py)";
            return false;
        }
        default:
            outError = "no compute shader path for this backend: " + name;
            return false;
        }
    }
}
