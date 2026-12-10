#pragma once

#include "Renderer/Voxel/SparseWindLattice.h"

#include <cstdint>
#include <string>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        // `voxel.wind.fx gpucheck`: steps the same particles with StepWindParticle on the CPU and with
        // GpuWindParticleStepper on the GPU over the wind overlay's projected field, plus its gusts
        // frozen at the current time when turb > 0 (6c-7), then compares them. Needs `voxel.wind.overlay on mode=project`. DX12 only. Returns "OK ..." or "ERR ...".
        // wallHitMismatch = particles (dead ones included) whose wall-hit counts differ. When maxPosErr > 1 mm
        // the worst live particle is replayed alone: worst=, trace=step:err:cpuHits/gpuHits:d=dist,... (one entry
        // per error decade), tracedSteps=, replayMatch= (replay == batched GPU result), firstWallSplit=, and
        // ctrlMaxErr= (CPU vs a CPU copy started one ulp off in x), ctrlStepMaxErr= (CPU vs a CPU copy nudged one
        // ulp per axis after every step), and the one-step defect (CPU stepped once from the GPU's input state vs
        // the GPU's result of that step): localMaxErr= / localMaxErrStep= / localMaxVelErr= over the steps whose
        // wall hit agrees, localSplitSteps= and splitLocalMaxErr= over the steps whose wall hit splits. Small
        // position AND velocity defects = the shader computes the same step and the trajectory amplifies the
        // rounding differences.
        // `sparse` non-null uploads the field as NanoVDB grids (GpuWindFieldBuffers::UploadSparse) and adds
        // sparse=1 denseKB= sparseKB= leaves= tiles= latticeMaxErr= sparseBuildMs= to the reply; with both
        // tolerances 0 the GPU result must match the dense upload bit for bit.
        std::string RunWindParticleGpuCheck(ApplicationCore& app, bool petals, uint32_t count, uint32_t steps,
                                            const Renderer::Voxel::SparseWindFieldOptions* sparse = nullptr);
    }
}
