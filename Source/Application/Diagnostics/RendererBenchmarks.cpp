#include "BrickGridCase.h"
#include "CrowdCase.h"
#include "GBufferDrawCase.h"
#include "StreamCase.h"
#include "TextureUploadCase.h"
#include "RendererBenchmarks.h"
#include <utility>

namespace SasamiEngine::Application::Diagnostics
{
    std::unique_ptr<IPerfCase> MakeBrickGridCase(std::string name, std::string assetPath, uint32_t maxDim, bool solid)
    {
        return std::make_unique<BrickGridCase>(std::move(name), std::move(assetPath), maxDim, solid);
    }

    std::unique_ptr<IPerfCase> MakeCrowdCase(std::string name, Runtime::ApplicationCore& app, CrowdCaseKind kind)
    {
        return std::make_unique<CrowdCase>(std::move(name), app, kind);
    }

    std::unique_ptr<IPerfCase> MakeGBufferDrawCase(std::string name, Runtime::ApplicationCore& app, std::string assetPath,
                                                 bool inside, MeshReorderMode mode)
    {
        return std::make_unique<GBufferDrawCase>(std::move(name), app, std::move(assetPath), inside, mode);
    }

    std::unique_ptr<IPerfCase> MakeStreamCase(std::string name, std::string assetPath, uint32_t divisions,
                                            uint32_t chunkVoxels, uint32_t radius, uint32_t sdfApron)
    {
        return std::make_unique<StreamCase>(std::move(name), std::move(assetPath), divisions, chunkVoxels, radius, sdfApron);
    }

    std::unique_ptr<IPerfCase> MakeTextureUploadCase(std::string name, Runtime::ApplicationCore& app, std::string textureDir)
    {
        return std::make_unique<TextureUploadCase>(std::move(name), app, std::move(textureDir));
    }
}
