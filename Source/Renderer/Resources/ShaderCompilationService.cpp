#include "Renderer/Resources/ShaderCompilationService.h"

#include <d3d12.h>
#include <string>

import Sasami.Common;
#include "Renderer/Resources/RenderPipelineStateCacheLog.h"

namespace
{
    struct ShaderModelInfo
    {
        const char* text = nullptr;
        int major = 0;
        int minor = 0;
        D3D_SHADER_MODEL model = D3D_SHADER_MODEL_6_0;
    };

    // D3D_SHADER_MODEL_6_x are ENUMERATORS (d3d12.h: D3D_SHADER_MODEL_6_9 = 0x69), not
    // preprocessor macros, so the `#ifdef D3D_SHADER_MODEL_6_9` guards this table used to
    // carry were ALWAYS false. The table collapsed to the single unguarded 6_0 entry, and
    // ResolveEffectiveShaderModel could therefore only ever return "6_0" -- on every
    // machine, no matter the hardware. Every shader in the renderer was being compiled at
    // vs_6_0/ps_6_0/cs_6_0, and the mesh shader PSO (which needs 6_5) failed to create.
    //
    // The values are part of the stable D3D ABI, so spell them out and cast rather than
    // depending on which Windows SDK this translation unit happens to see. Listing a model
    // the *runtime* does not know is safe and is exactly what the descending loop in
    // ResolveEffectiveShaderModel exists for: CheckFeatureSupport returns E_INVALIDARG for
    // an unrecognised HighestShaderModel, and the loop then tries the next one down.
    static constexpr ShaderModelInfo kKnownShaderModels[] = {
        { "6_9", 6, 9, static_cast<D3D_SHADER_MODEL>(0x69) },
        { "6_8", 6, 8, static_cast<D3D_SHADER_MODEL>(0x68) },
        { "6_7", 6, 7, static_cast<D3D_SHADER_MODEL>(0x67) },
        { "6_6", 6, 6, static_cast<D3D_SHADER_MODEL>(0x66) },
        { "6_5", 6, 5, static_cast<D3D_SHADER_MODEL>(0x65) },
        { "6_4", 6, 4, static_cast<D3D_SHADER_MODEL>(0x64) },
        { "6_3", 6, 3, static_cast<D3D_SHADER_MODEL>(0x63) },
        { "6_2", 6, 2, static_cast<D3D_SHADER_MODEL>(0x62) },
        { "6_1", 6, 1, static_cast<D3D_SHADER_MODEL>(0x61) },
        { "6_0", 6, 0, D3D_SHADER_MODEL_6_0 },
    };
    static_assert(std::size(kKnownShaderModels) > 1,
                  "kKnownShaderModels must list more than 6_0; if this fires the entries "
                  "have been made conditional again and shader model detection is dead.");
    static_assert(kKnownShaderModels[std::size(kKnownShaderModels) - 1].model == D3D_SHADER_MODEL_6_0,
                  "The descending search relies on 6_0 being the last entry.");

    static bool TryParseShaderModelVersion(const std::string& text, int& major, int& minor)
    {
        const std::size_t separator = text.find('_');
        if (separator == std::string::npos || separator == 0 || separator + 1 >= text.size()) {
            return false;
        }

        try {
            major = std::stoi(text.substr(0, separator));
            minor = std::stoi(text.substr(separator + 1));
            return true;
        } catch (...) {
            return false;
        }
    }

    static const ShaderModelInfo* FindShaderModelInfo(D3D_SHADER_MODEL model)
    {
        for (const ShaderModelInfo& info : kKnownShaderModels) {
            if (info.model == model) {
                return &info;
            }
        }

        return nullptr;
    }

    static std::size_t FindRequestedShaderModelIndex(const std::string& requestedShaderModel)
    {
        int requestedMajor = 0;
        int requestedMinor = 0;
        if (!TryParseShaderModelVersion(requestedShaderModel, requestedMajor, requestedMinor)) {
            return 0;
        }

        for (std::size_t index = 0; index < std::size(kKnownShaderModels); ++index) {
            const ShaderModelInfo& info = kKnownShaderModels[index];
            if (info.major < requestedMajor ||
                (info.major == requestedMajor && info.minor <= requestedMinor)) {
                return index;
            }
        }

        return std::size(kKnownShaderModels) - 1;
    }

} // anonymous namespace

namespace SasamiEngine::inline Renderer::Resources::ShaderCompilationService
{
    std::string ResolveEffectiveShaderModel(ID3D12Device* device, const std::string& requestedShaderModel)
    {
        if (!device) {
            return requestedShaderModel;
        }

        HRESULT lastHr = S_OK;
        const std::size_t startIndex = FindRequestedShaderModelIndex(requestedShaderModel);
        for (std::size_t index = startIndex; index < std::size(kKnownShaderModels); ++index) {
            D3D12_FEATURE_DATA_SHADER_MODEL featureData{};
            featureData.HighestShaderModel = kKnownShaderModels[index].model;

            const HRESULT hr = device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL,
                                                           &featureData,
                                                           sizeof(featureData));
            if (SUCCEEDED(hr)) {
                if (const ShaderModelInfo* supported = FindShaderModelInfo(featureData.HighestShaderModel)) {
                    if (requestedShaderModel != supported->text) {
                        std::string message =
                            "RenderPipelineStateCache::Initialize: requested shader model ";
                        message += requestedShaderModel;
                        message += ", runtime/device supports up to ";
                        message += supported->text;
                        message += ". Falling back.\n";
                        DebugLog(message.c_str());
                    }

                    return supported->text;
                }

                return kKnownShaderModels[index].text;
            }

            lastHr = hr;
        }

        std::string message =
            "RenderPipelineStateCache::Initialize: D3D12_FEATURE_SHADER_MODEL query failed for all known models. ";
        message += "Falling back to ";
        message += kKnownShaderModels[std::size(kKnownShaderModels) - 1].text;
        message += ". lastHr=";
        message += FmtHr(lastHr);
        message += "\n";
        DebugLog(message.c_str());

        return kKnownShaderModels[std::size(kKnownShaderModels) - 1].text;
    }

    std::wstring ResolveEffectiveComputeShaderTarget(ID3D12Device* device, const std::string& requestedModel)
    {
        const std::string smStr = ResolveEffectiveShaderModel(device, requestedModel);
        return L"cs_" + std::wstring(smStr.begin(), smStr.end());
    }

    void ResolveEffectiveVsPsTargets(ID3D12Device* device, const std::string& requestedModel,
                                     std::string& outVsTarget, std::string& outPsTarget)
    {
        const std::string smStr = ResolveEffectiveShaderModel(device, requestedModel);
        outVsTarget = "vs_" + smStr;
        outPsTarget = "ps_" + smStr;
    }

} // namespace SasamiEngine::Renderer::Resources::ShaderCompilationService
