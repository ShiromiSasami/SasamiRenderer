#include "Application/Debug/WindParticleGpuCheck.h"
#include "Application/Tools/AppTools.h"
#include "Application/Debug/DebugOverlays.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Application/Debug/WindFlowOverlay.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Voxel/GpuWindParticleStepper.h"
#include "Renderer/Voxel/GustedWindField.h"
#include "Renderer/Voxel/ProjectedWindField.h"
#include "Renderer/Voxel/SdfWindField.h"
#include "Renderer/Voxel/SignedDistanceGrid.h"
#include "Renderer/Voxel/WindDrivenParticles.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        // Rebuilt when the device changes; the field is re-uploaded when the overlay generation changes.
        std::unique_ptr<Renderer::Voxel::GpuWindParticleStepper> g_stepper;
        Renderer::RHI::IRHIDevice* g_stepperDevice = nullptr;
        uint64_t g_uploadedGeneration = 0;
        bool g_hasUploadedGeneration = false;
        // What the uploaded field was built with (a different request re-uploads).
        bool g_uploadedSparse = false;
        Renderer::Voxel::SparseWindFieldOptions g_uploadedSparseOptions;
        Renderer::Voxel::SparseLatticeStats g_sparseStats[Renderer::Voxel::GpuWindFieldBuffers::BUFFER_COUNT];
        // GPU result of the last dense run without gusts; a sparse run from the same start compares against it
        // particle by particle (vsDenseMismatch), since its exact / maxPosErr only compare each side with the CPU.
        struct DenseGpuRun
        {
            bool petals = false;
            uint32_t steps = 0;
            uint64_t generation = 0;
            std::vector<Renderer::Voxel::WindParticleState> initial;
            std::vector<Renderer::Voxel::WindParticleState> gpu;
        };
        DenseGpuRun g_lastDense;

        class XorShift32
        {
        public:
            float Next01()
            {
                m_state ^= m_state << 13;
                m_state ^= m_state >> 17;
                m_state ^= m_state << 5;
                return static_cast<float>(m_state >> 8) / 16777216.0f;
            }

        private:
            uint32_t m_state = 0x9E3779B9u;
        };
    }

    std::string RunWindParticleGpuCheck(ApplicationCore& app, bool petals, uint32_t count, uint32_t steps,
                                        const Renderer::Voxel::SparseWindFieldOptions* sparse)
    {
        using namespace Renderer::Voxel;

        WindFlowOverlay& overlay = Tools::GetDebugOverlays(app).GetWindFlowOverlay();
        const ProjectedWindField* field = overlay.ProjectedField();
        const SignedDistanceGrid* sdf = overlay.Sdf();
        if (!field || !sdf) {
            return "ERR needs voxel.wind.overlay on mode=project";
        }
        if (count == 0 || count > 200000 || steps == 0 || steps > 2000) {
            return "ERR count must be 1..200000 and steps 1..2000";
        }
        Renderer::RHI::IRHIDevice* device = Internal::RendererAccess::Get(app).GetRhiDevice();
        if (!device) {
            return "ERR no RHI device";
        }

        const VoxelGridDesc& desc = overlay.Desc();
        constexpr float DT = 1.0f / 30.0f;
        constexpr float TWO_PI = 6.28318530718f;

        WindDrivenParticleSettings settings;
        if (petals) {
            settings.kind = WindParticleKind::Petal;
            settings.dragTime = 0.3f;
            settings.acceleration[0] = 0.0f;
            settings.acceleration[1] = -1.5f;
            settings.acceleration[2] = 0.0f;
            settings.flutterAcceleration = 4.0f;
            settings.flutterFrequency = 1.5f;
        } else {
            settings.kind = WindParticleKind::Smoke;
            settings.dragTime = 0.5f;
            settings.buoyancy = 2.0f;
            settings.acceleration[0] = 0.0f;
            settings.acceleration[1] = 0.0f;
            settings.acceleration[2] = 0.0f;
        }
        settings.wallFriction = 0.5f;
        const WindParticleStepParams params = MakeWindParticleStepParams(settings, desc.voxelSize, DT);

        XorShift32 rng;
        const float extent[3] = { desc.dimX * desc.voxelSize, desc.dimY * desc.voxelSize, desc.dimZ * desc.voxelSize };
        std::vector<WindParticleState> initial;
        initial.reserve(count);
        const uint64_t maxTries = static_cast<uint64_t>(count) * 50;
        for (uint64_t tries = 0; tries < maxTries && initial.size() < count; ++tries) {
            float p[3];
            for (int axis = 0; axis < 3; ++axis) {
                p[axis] = desc.origin[axis] + rng.Next01() * extent[axis];
            }
            if (!(field->Distance(p) > desc.voxelSize)) {
                continue;
            }
            WindParticleState s{};
            std::memcpy(s.position, p, sizeof(p));
            field->Velocity(p, s.velocity);
            s.age = rng.Next01() * 1.0f;
            s.lifetime = 4.0f + rng.Next01() * 4.0f;
            s.angle = 0.0f;
            s.spin = (rng.Next01() - 0.5f) * 12.0f;
            s.phase = rng.Next01() * TWO_PI;
            s.alive = 1;
            const float t = rng.Next01() * TWO_PI;
            s.flutterAxisX = std::cos(t);
            s.flutterAxisZ = std::sin(t);
            s.wallHits = 0;
            s.pad = 0;
            initial.push_back(s);
        }
        if (initial.empty()) {
            return "ERR no free-space particles found";
        }

        // 6c-7: with turb > 0 both sides add the overlay's gusts, frozen at the current time.
        const SdfWindSettings* gustSettings = overlay.GustSettings();
        std::unique_ptr<SdfWindField> gustNoise;
        std::unique_ptr<GustedWindField> gusted;
        if (gustSettings != nullptr) {
            gustNoise = std::make_unique<SdfWindField>(*sdf, desc, *gustSettings);
            gusted = std::make_unique<GustedWindField>(*field, *gustNoise);
        }
        const IWindVelocityField& cpuField = gusted ? static_cast<const IWindVelocityField&>(*gusted)
                                                    : static_cast<const IWindVelocityField&>(*field);

        std::vector<WindParticleState> cpu = initial;
        const auto cpuStart = std::chrono::steady_clock::now();
        for (uint32_t s = 0; s < steps; ++s) {
            for (WindParticleState& state : cpu) {
                if (state.alive != 0) {
                    StepWindParticle(state, cpuField, params);
                }
            }
        }
        const double cpuMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - cpuStart).count();

        std::string error;
        if (!g_stepper || g_stepperDevice != device) {
            g_stepper = std::make_unique<GpuWindParticleStepper>();
            g_stepperDevice = device;
            g_hasUploadedGeneration = false;
        }
        if (!g_stepper->Initialize(*device, error)) {
            return "ERR " + error;
        }
        const bool sameSparse = (sparse != nullptr) == g_uploadedSparse
            && (sparse == nullptr || (sparse->velocityTolerance == g_uploadedSparseOptions.velocityTolerance
                                      && sparse->sdfTolerance == g_uploadedSparseOptions.sdfTolerance));
        if (!g_stepper->HasField() || !g_hasUploadedGeneration || g_uploadedGeneration != overlay.Generation()
            || !sameSparse) {
            g_hasUploadedGeneration = false;
            if (!g_stepper->UploadField(*sdf, field->Grid(), desc, error, sparse, g_sparseStats)) {
                return "ERR " + error;
            }
            g_uploadedGeneration = overlay.Generation();
            g_hasUploadedGeneration = true;
            g_uploadedSparse = sparse != nullptr;
            g_uploadedSparseOptions = sparse != nullptr ? *sparse : SparseWindFieldOptions{};
        }

        std::vector<WindParticleState> gpu = initial;
        const auto gpuStart = std::chrono::steady_clock::now();
        if (!g_stepper->Run(gpu, params, steps, error, gustSettings)) {
            return "ERR " + error;
        }
        const double gpuMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - gpuStart).count();

        int64_t vsDenseMismatch = -1;
        if (gustSettings == nullptr) {
            if (sparse == nullptr) {
                g_lastDense = { petals, steps, overlay.Generation(), initial, gpu };
            } else if (g_lastDense.petals == petals && g_lastDense.steps == steps
                       && g_lastDense.generation == overlay.Generation() && g_lastDense.initial.size() == initial.size()
                       && g_lastDense.gpu.size() == gpu.size()
                       && std::memcmp(g_lastDense.initial.data(), initial.data(),
                                      initial.size() * sizeof(WindParticleState)) == 0) {
                vsDenseMismatch = 0;
                for (size_t i = 0; i < gpu.size(); ++i) {
                    vsDenseMismatch += std::memcmp(&g_lastDense.gpu[i], &gpu[i], sizeof(WindParticleState)) != 0 ? 1 : 0;
                }
            }
        }

        const size_t n = (std::min)(cpu.size(), gpu.size());
        uint32_t cpuAlive = 0;
        uint32_t gpuAlive = 0;
        uint32_t aliveMismatch = 0;
        uint32_t exact = 0;
        uint32_t posOver = 0;
        uint64_t cpuWallHits = 0;
        uint64_t gpuWallHits = 0;
        uint32_t wallHitMismatch = 0;
        size_t worst = n;
        float maxPosErr = 0.0f;
        float maxVelErr = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const WindParticleState& c = cpu[i];
            const WindParticleState& g = gpu[i];
            const bool ca = c.alive != 0;
            const bool ga = g.alive != 0;
            cpuAlive += ca ? 1u : 0u;
            gpuAlive += ga ? 1u : 0u;
            cpuWallHits += c.wallHits;
            gpuWallHits += g.wallHits;
            if (std::memcmp(&c, &g, sizeof(WindParticleState)) == 0) {
                ++exact;
            }
            // Counted over every particle (dead ones keep their hit count), like cpu/gpuWallHits.
            wallHitMismatch += c.wallHits != g.wallHits ? 1u : 0u;
            if (ca != ga) {
                ++aliveMismatch;
                continue;
            }
            if (!ca) {
                continue;
            }
            bool over = false;
            for (int axis = 0; axis < 3; ++axis) {
                const float dp = std::fabs(c.position[axis] - g.position[axis]);
                if (dp > maxPosErr) {
                    maxPosErr = dp;
                    worst = i;
                }
                maxVelErr = (std::max)(maxVelErr, std::fabs(c.velocity[axis] - g.velocity[axis]));
                over = over || dp > 1e-3f;
            }
            posOver += over ? 1u : 0u;
        }

        // Re-steps the worst live particle alone, one GPU dispatch (submit + wait) per step, and logs the
        // step at which its position error first reaches each decade, with the wall hits of that step.
        // Particles live at most 8 s + dt (240 steps at 1/30 s); the cap keeps the replay well inside the
        // 5 s debug-command timeout even if that changes.
        constexpr uint32_t MAX_TRACE_STEPS = 240;
        std::ostringstream trace;
        trace << std::setprecision(4);
        if (worst < n && maxPosErr > 1e-3f) {
            std::vector<WindParticleState> one(1, initial[worst]);
            WindParticleState c = initial[worst];
            // Control: the same particle on the CPU, started one float ulp off in x. If it drifts as far
            // as the GPU copy, the trajectory itself amplifies.
            WindParticleState ctrl = initial[worst];
            ctrl.position[0] = std::nextafter(ctrl.position[0], HUGE_VALF);
            float ctrlErr = 0.0f;
            // Second control: a CPU copy whose position moves one ulp per axis after EVERY step (sign from a
            // hash of step and axis). The first control's single offset can be erased by a wall push-back,
            // while the GPU adds a fresh rounding difference on every step (2026-11-19 verify: smoke worst
            // particle reached 9 cm against GPU but ctrlMaxErr=0).
            WindParticleState ctrlStep = initial[worst];
            float ctrlStepErr = 0.0f;
            // One-step defect: the CPU stepped once from the GPU's own input state, compared with the GPU's
            // result of that step. Stays at rounding level unless the shader computes something different.
            // Velocity is kept separately: a wind difference du moves the position by only
            // (dt - tau (1 - decay)) du per step but the velocity by (1 - decay) du (~60x more).
            // Steps where that one step's wall hit splits (push-back + friction on one side only) are kept
            // apart so they do not hide the largest defect of the ordinary steps.
            float localErr = 0.0f;
            float localVelErr = 0.0f;
            uint32_t localErrStep = 0;
            float splitLocalErr = 0.0f;
            uint32_t localSplitSteps = 0;
            float nextDecade = 1e-6f;
            uint32_t firstWallSplit = 0;
            uint32_t traced = 0;
            trace << " worst=" << worst << " worstWallHits=" << cpu[worst].wallHits << "/" << gpu[worst].wallHits
                  << " trace=";
            for (uint32_t s = 0; s < steps && s < MAX_TRACE_STEPS && c.alive != 0 && one[0].alive != 0; ++s) {
                traced = s + 1;
                const uint32_t cWall = c.wallHits;
                const uint32_t gWall = one[0].wallHits;
                StepWindParticle(c, cpuField, params);
                if (ctrl.alive != 0) {
                    StepWindParticle(ctrl, cpuField, params);
                    for (int axis = 0; axis < 3; ++axis) {
                        ctrlErr = (std::max)(ctrlErr, std::fabs(c.position[axis] - ctrl.position[axis]));
                    }
                }
                if (ctrlStep.alive != 0) {
                    StepWindParticle(ctrlStep, cpuField, params);
                    for (int axis = 0; axis < 3; ++axis) {
                        const uint32_t h = (s * 3u + static_cast<uint32_t>(axis)) * 2654435761u;
                        ctrlStep.position[axis] = std::nextafter(ctrlStep.position[axis], (h >> 31) != 0 ? HUGE_VALF : -HUGE_VALF);
                        ctrlStepErr = (std::max)(ctrlStepErr, std::fabs(c.position[axis] - ctrlStep.position[axis]));
                    }
                }
                WindParticleState local = one[0];
                StepWindParticle(local, cpuField, params);
                if (!g_stepper->Run(one, params, 1, error, gustSettings)) {
                    trace << "ERR(" << error << ")";
                    break;
                }
                const WindParticleState& g = one[0];
                float stepDefect = 0.0f;
                float stepVelDefect = 0.0f;
                for (int axis = 0; axis < 3; ++axis) {
                    stepDefect = (std::max)(stepDefect, std::fabs(local.position[axis] - g.position[axis]));
                    stepVelDefect = (std::max)(stepVelDefect, std::fabs(local.velocity[axis] - g.velocity[axis]));
                }
                if (local.wallHits != g.wallHits) {
                    ++localSplitSteps;
                    splitLocalErr = (std::max)(splitLocalErr, stepDefect);
                } else {
                    if (stepDefect > localErr) {
                        localErr = stepDefect;
                        localErrStep = s + 1;
                    }
                    localVelErr = (std::max)(localVelErr, stepVelDefect);
                }
                float err = 0.0f;
                for (int axis = 0; axis < 3; ++axis) {
                    err = (std::max)(err, std::fabs(c.position[axis] - g.position[axis]));
                }
                if (firstWallSplit == 0 && c.wallHits != g.wallHits) {
                    firstWallSplit = s + 1;
                }
                if (err >= nextDecade) {
                    trace << (s + 1) << ":" << err << ":" << (c.wallHits - cWall) << "/" << (g.wallHits - gWall)
                          << ":d=" << cpuField.Distance(c.position) << ",";
                    while (err >= nextDecade) {
                        nextDecade *= 10.0f;
                    }
                }
            }
            // replayMatch=1: the one-particle replay ended bit-identical to the batched GPU run (expected
            // unless the replay stopped at MAX_TRACE_STEPS or on an error).
            const bool replayMatch = std::memcmp(&one[0], &gpu[worst], sizeof(WindParticleState)) == 0;
            trace << " tracedSteps=" << traced << " replayMatch=" << (replayMatch ? 1 : 0)
                  << " firstWallSplit=" << firstWallSplit << " ctrlMaxErr=" << ctrlErr
                  << " ctrlStepMaxErr=" << ctrlStepErr << " localMaxErr=" << localErr << " localMaxErrStep=" << localErrStep
                  << " localMaxVelErr=" << localVelErr << " localSplitSteps=" << localSplitSteps
                  << " splitLocalMaxErr=" << splitLocalErr;
        }

        std::ostringstream out;
        out << std::setprecision(4);
        out << "OK gpucheck kind=" << (petals ? "petals" : "smoke") << " count=" << n << " steps=" << steps
            << " cpuAlive=" << cpuAlive << " gpuAlive=" << gpuAlive << " aliveMismatch=" << aliveMismatch
            << " exact=" << exact << " maxPosErr=" << maxPosErr << " maxVelErr=" << maxVelErr
            << " posOver1mm=" << posOver << " cpuWallHits=" << cpuWallHits << " gpuWallHits=" << gpuWallHits
            << " cpuMs=" << cpuMs << " gpuMs=" << gpuMs << " gusts=" << (gustSettings != nullptr ? 1 : 0)
            << " wallHitMismatch=" << wallHitMismatch;
        if (g_uploadedSparse) {
            uint64_t denseBytes = 0;
            uint64_t sparseBytes = 0;
            uint64_t leaves = 0;
            uint64_t tiles = 0;
            float latticeMaxErr = 0.0f;
            double buildMs = 0.0;
            for (const SparseLatticeStats& s : g_sparseStats) {
                denseBytes += s.denseBytes;
                sparseBytes += s.sparseBytes;
                leaves += s.leafCount;
                tiles += s.tileCount;
                latticeMaxErr = (std::max)(latticeMaxErr, s.maxAbsError);
                buildMs += s.buildMs;
            }
            out << " sparse=1 tol=" << g_uploadedSparseOptions.velocityTolerance
                << " sdftol=" << g_uploadedSparseOptions.sdfTolerance << " denseKB=" << denseBytes / 1024
                << " sparseKB=" << sparseBytes / 1024 << " leaves=" << leaves << " tiles=" << tiles
                << " latticeMaxErr=" << latticeMaxErr << " sparseBuildMs=" << buildMs
                << " vsDenseMismatch=" << vsDenseMismatch;
        }
        out << trace.str();
        return out.str();
    }
}
