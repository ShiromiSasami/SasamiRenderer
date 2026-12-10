#pragma once

#include "Application/Diagnostics/MeshReorder.h"
#include "Application/Diagnostics/PerfCase.h"

#include <memory>

namespace SasamiEngine::inline Application::Runtime { class ApplicationCore; }

namespace SasamiEngine::inline Application::Diagnostics
{
    enum class CrowdCaseKind : uint32_t
    {
        Update, // Baseline = CrowdUpdateMode::Cpu,  Optimized = Gpu (both culled)
        Cull,   // Baseline = Gpu with culling off,  Optimized = Gpu with culling on
    };

    std::unique_ptr<IPerfCase> MakeBrickGridCase(std::string name, std::string assetPath, uint32_t maxDim, bool solid);
    std::unique_ptr<IPerfCase> MakeCrowdCase(std::string name, Runtime::ApplicationCore& app, CrowdCaseKind kind);
    std::unique_ptr<IPerfCase> MakeGBufferDrawCase(std::string name, Runtime::ApplicationCore& app, std::string assetPath,
                                                 bool inside, MeshReorderMode mode = MeshReorderMode::Full);
    std::unique_ptr<IPerfCase> MakeStreamCase(std::string name, std::string assetPath, uint32_t divisions,
                                            uint32_t chunkVoxels, uint32_t radius, uint32_t sdfApron);
    std::unique_ptr<IPerfCase> MakeTextureUploadCase(std::string name, Runtime::ApplicationCore& app, std::string textureDir);
}
