#pragma once

#include <cstdint>
#include <string>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        // `pchar.gpucheck`: runs the pchar.sim hold / release / re-form schedule on MolecularBody (CPU) and on
        // GpuMolecularBodyStepper (GPU, every step in one submit) over the same per-step targets, then compares
        // the final state. mode: scatter|swirl|melt. oracle (bits, 15 = all): the GPU takes these results
        // from the CPU: 1 spring exp, 2 drag exp, 4 swirl sqrt + divisions, 8 spring damping divisions. DX12 only. Returns "OK ..." or "ERR ...".
        // useField (mode=wind, 2b-3a-3): the model is moved to the centre of voxel.wind.overlay's projected field
        // and both sides sample it (+ its gusts, frozen at the current time) instead of the uniform wind.
        std::string RunMolecularBodyGpuCheck(ApplicationCore& app, const std::string& model, const std::string& mode,
                                             uint32_t count, uint32_t steps, uint32_t oracle = 0, bool useField = false);
    }
}
