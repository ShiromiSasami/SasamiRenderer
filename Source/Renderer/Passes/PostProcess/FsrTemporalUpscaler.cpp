// FsrTemporalUpscaler.cpp
// AMD FSR (FidelityFX SDK v2 "ffx-api") behind ITemporalUpscalerBackend. The SDK is fetched by
// Source/NativeTools/Compile/Build/fetch-fidelityfx.ps1 into Libraries/FidelityFX (binary-only license, not
// committed); without its headers this file builds a backend that only reports them missing.
#include "Renderer/Passes/PostProcess/TemporalUpscaler.h"

#if __has_include("FidelityFX/api/include/ffx_api.h")
#define SASAMI_HAS_FIDELITYFX 1
#include "FidelityFX/api/include/ffx_api.h"
#include "FidelityFX/api/include/ffx_api_loader.h"
#include "FidelityFX/api/include/dx12/ffx_api_dx12.h"
#include "FidelityFX/upscalers/include/ffx_upscale.h"
#else
#define SASAMI_HAS_FIDELITYFX 0
#endif

#include <string>

namespace SasamiEngine::inline Renderer
{
    namespace
    {
#if SASAMI_HAS_FIDELITYFX
        class FsrTemporalUpscalerBackend final : public ITemporalUpscalerBackend
        {
        public:
            ~FsrTemporalUpscalerBackend() override
            {
                DestroyContext();
                if (m_module) {
                    FreeLibrary(m_module);
                }
            }

            bool CreateContext(ID3D12Device* device, UINT renderWidth, UINT renderHeight, UINT outputWidth,
                               UINT outputHeight, std::string& error) override
            {
                DestroyContext();
                if (!m_module) {
                    // Exe folder (and System32) only, so a DLL of the same name in the working directory
                    // is never picked up. The loader finds amd_fidelityfx_upscaler_dx12.dll beside itself.
                    m_module = LoadLibraryExW(L"amd_fidelityfx_loader_dx12.dll", nullptr,
                                              LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
                    if (!m_module) {
                        error = "amd_fidelityfx_loader_dx12.dll not found next to the exe "
                                "(run Source/NativeTools/Compile/Build/fetch-fidelityfx.ps1 and rebuild)";
                        return false;
                    }
                    ffxLoadFunctions(&m_ffx, m_module);
                }
                if (!m_ffx.CreateContext || !m_ffx.DestroyContext || !m_ffx.Dispatch) {
                    error = "amd_fidelityfx_loader_dx12.dll lacks the ffx-api entry points";
                    return false;
                }

                ffxCreateBackendDX12Desc backend{};
                backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
                backend.device = device;
                ffxCreateContextDescUpscale desc{};
                desc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
                desc.header.pNext = &backend.header;
                // SceneColor is linear HDR, depth is reverse-Z with a finite far plane, and there is no
                // exposure texture to hand over, so FSR meters its own.
                desc.flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE | FFX_UPSCALE_ENABLE_DEPTH_INVERTED |
                             FFX_UPSCALE_ENABLE_AUTO_EXPOSURE;
                desc.maxRenderSize = { renderWidth, renderHeight };
                desc.maxUpscaleSize = { outputWidth, outputHeight };
                const ffxReturnCode_t result = m_ffx.CreateContext(&m_context, &desc.header, nullptr);
                if (result != FFX_API_RETURN_OK) {
                    m_context = nullptr;
                    error = "ffxCreateContext failed (code " + std::to_string(result) + ")";
                    return false;
                }
                return true;
            }

            bool Dispatch(const TemporalUpscalerDispatch& inputs, std::string& error) override
            {
                if (!m_context) {
                    error = "no FSR context";
                    return false;
                }
                ffxDispatchDescUpscale desc{};
                desc.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
                desc.commandList = inputs.cmdList;
                desc.color = ffxApiGetResourceDX12(inputs.color, FFX_API_RESOURCE_STATE_PIXEL_READ);
                desc.depth = ffxApiGetResourceDX12(inputs.depth, FFX_API_RESOURCE_STATE_PIXEL_READ);
                desc.motionVectors = ffxApiGetResourceDX12(inputs.motionVectors, FFX_API_RESOURCE_STATE_PIXEL_READ);
                desc.output = ffxApiGetResourceDX12(inputs.output, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
                // Same sign as the translation ApplyJitter puts on the projection (2 * x / w, -2 * y / h).
                desc.jitterOffset = { inputs.jitterPixels[0], inputs.jitterPixels[1] };
                // Motion vectors are in UV units, previous minus current, which FSR scales by the render size.
                desc.motionVectorScale = { static_cast<float>(inputs.renderWidth),
                                           static_cast<float>(inputs.renderHeight) };
                desc.renderSize = { inputs.renderWidth, inputs.renderHeight };
                desc.upscaleSize = { inputs.outputWidth, inputs.outputHeight };
                desc.enableSharpening = false;
                desc.frameTimeDelta = inputs.frameTimeMs;
                desc.preExposure = 1.0f;
                desc.reset = inputs.reset;
                desc.cameraNear = inputs.nearClip;
                desc.cameraFar = inputs.farClip;
                desc.cameraFovAngleVertical = inputs.fovY;
                desc.viewSpaceToMetersFactor = 1.0f;
                const ffxReturnCode_t result = m_ffx.Dispatch(&m_context, &desc.header);
                if (result != FFX_API_RETURN_OK) {
                    error = "ffxDispatch failed (code " + std::to_string(result) + ")";
                    return false;
                }
                return true;
            }

        private:
            void DestroyContext()
            {
                if (m_context && m_ffx.DestroyContext) {
                    m_ffx.DestroyContext(&m_context, nullptr);
                }
                m_context = nullptr;
            }

            HMODULE m_module = nullptr;
            ffxFunctions m_ffx{};
            ffxContext m_context = nullptr;
        };
#else
        class FsrTemporalUpscalerBackend final : public ITemporalUpscalerBackend
        {
        public:
            bool CreateContext(ID3D12Device*, UINT, UINT, UINT, UINT, std::string& error) override
            {
                error = "built without the FidelityFX SDK headers "
                        "(run Source/NativeTools/Compile/Build/fetch-fidelityfx.ps1 and rebuild)";
                return false;
            }
            bool Dispatch(const TemporalUpscalerDispatch&, std::string& error) override
            {
                error = "built without the FidelityFX SDK";
                return false;
            }
        };
#endif
    }

    std::unique_ptr<ITemporalUpscalerBackend> CreateFsrTemporalUpscalerBackend()
    {
        return std::make_unique<FsrTemporalUpscalerBackend>();
    }
}
