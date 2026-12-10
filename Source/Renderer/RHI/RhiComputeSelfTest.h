#pragma once

#include "Renderer/RHI/RhiDevice.h"

#include <string>

namespace SasamiEngine::inline Renderer::RHI
{
    // rhi.compute selftest: runs Shaders/Compute/RhiComputeSelfTest_CS.hlsl through the RHI on the
    // current backend (shader from LoadRhiComputeShader, buffers bound by descriptor tables), reads
    // the result back and compares it with the CPU. Blocks until the GPU is idle.
    // Returns "OK ..." or "ERR ...".
    std::string RunRhiComputeSelfTest(IRhiDevice& device);
}
