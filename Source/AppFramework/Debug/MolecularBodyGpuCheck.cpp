#include "AppFramework/Debug/MolecularBodyGpuCheck.h"

#include "AppFramework/ApplicationCore.h"
#include "AppFramework/Debug/ParticleCharacterModel.h"
#include "AppFramework/Debug/WindFlowOverlay.h"
#include "Renderer/ParticleCharacter/GpuMolecularBodyStepper.h"
#include "Renderer/ParticleCharacter/MolecularBody.h"
#include "Renderer/Animation/SpringDamper.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Voxel/GpuWindFieldBuffers.h"
#include "Renderer/Voxel/ProjectedWindField.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace SasamiEngine::App::Debug
{
    namespace
    {
        // Rebuilt when the device changes.
        std::unique_ptr<Render::ParticleCharacter::GpuMolecularBodyStepper> g_stepper;
        Render::IRHIDevice* g_stepperDevice = nullptr;
    }

    std::string RunMolecularBodyGpuCheck(ApplicationCore& app, const std::string& model, const std::string& mode,
                                         uint32_t count, uint32_t steps, uint32_t oracle, bool useField)
    {
        using namespace Render::ParticleCharacter;

        if (count == 0 || steps < 3 || static_cast<uint64_t>(count) * steps > 4000000ull) {
            return "ERR count >= 1, steps >= 3 and count*steps <= 4000000";
        }
        Render::IRHIDevice* device = app.GetRenderer().GetRhiDevice();
        if (!device) {
            return "ERR no RHI device";
        }

        ParticleCharacterModel baked;
        std::string error;
        if (!LoadParticleCharacterModel(model, count, 1, 0, baked, error)) {
            return "ERR " + error;
        }

        // The targets of every step up front, laid out as the GPU reads them (step s at s * n * 3).
        constexpr float DT = 1.0f / 60.0f;
        const size_t n = baked.set.samples.size();
        const size_t stride = n * 3;
        std::vector<float> targets(stride * steps), normals(stride * steps);
        std::vector<float> poseP, poseN;
        for (uint32_t s = 0; s < steps; ++s) {
            if (!EvaluateParticleCharacterPose(baked, static_cast<float>(s) * DT, poseP, poseN)) {
                return "ERR pose evaluation failed";
            }
            InterpolateSamples(baked.set, poseP.data(), poseN.data(), 3, targets.data() + s * stride,
                               normals.data() + s * stride);
        }

        // useField: the projected field (+ gusts) of voxel.wind.overlay, and the targets moved to its centre.
        const WindFlowOverlay& windOverlay = app.GetWindFlowOverlay();
        const Render::Voxel::ProjectedWindField* projected = useField ? windOverlay.ProjectedField() : nullptr;
        if (useField && (mode != "wind" || projected == nullptr || windOverlay.Sdf() == nullptr || windOverlay.Field() == nullptr)) {
            return "ERR field=1 needs mode=wind and voxel.wind.overlay on mode=project";
        }

        float bmin[3], bmax[3];
        for (int k = 0; k < 3; ++k) {
            bmin[k] = (std::numeric_limits<float>::max)();
            bmax[k] = (std::numeric_limits<float>::lowest)();
        }
        for (size_t i = 0; i < n; ++i) {
            for (int k = 0; k < 3; ++k) {
                bmin[k] = (std::min)(bmin[k], targets[i * 3 + k]);
                bmax[k] = (std::max)(bmax[k], targets[i * 3 + k]);
            }
        }
        const float height = bmax[1] - bmin[1];
        if (!(height > 0.0f)) {
            return "ERR model has no height";
        }
        if (projected != nullptr) {
            const Render::Voxel::VoxelGridDesc& desc = windOverlay.Desc();
            const float centre[3] = {
                desc.origin[0] + 0.5f * desc.voxelSize * static_cast<float>(desc.dimX) - 0.5f * (bmin[0] + bmax[0]),
                desc.origin[1] + 0.5f * desc.voxelSize * static_cast<float>(desc.dimY) - 0.5f * (bmin[1] + bmax[1]),
                desc.origin[2] + 0.5f * desc.voxelSize * static_cast<float>(desc.dimZ) - 0.5f * (bmin[2] + bmax[2]),
            };
            for (size_t i = 0; i < targets.size(); ++i) {
                targets[i] += centre[i % 3];
            }
            for (int k = 0; k < 3; ++k) {
                bmin[k] += centre[k];
                bmax[k] += centre[k];
            }
        }

        // Same settings and schedule as pchar.sim.
        MolecularBodySettings settings;
        settings.force = mode == "swirl" ? MolecularForce::Swirl
                       : mode == "melt" ? MolecularForce::Melt
                       : mode == "wind" ? MolecularForce::Wind
                                        : MolecularForce::Scatter;
        // Wind (2b-3a): one uniform air velocity, the only kind the GPU step takes.
        const float uniformWind[3] = { 1.5f * height, 0.2f * height, 0.0f };
        std::vector<float> windPerParticle;
        settings.scatterSpeed = 1.5f * height;
        settings.gravity = 9.8f * height / 1.6f;
        settings.swirlRise = 0.5f * height;
        settings.floorY = bmin[1];
        settings.centre[0] = 0.5f * (bmin[0] + bmax[0]);
        settings.centre[1] = bmin[1];
        settings.centre[2] = 0.5f * (bmin[2] + bmax[2]);

        MolecularBody body;
        body.Reset(targets.data(), static_cast<uint32_t>(n), 1);

        std::vector<MolecularParticleGpu> particles(n);
        for (size_t i = 0; i < n; ++i) {
            MolecularParticleGpu& p = particles[i];
            std::memcpy(p.position, &body.Positions()[i * 3], sizeof(p.position));
            std::memcpy(p.velocity, &body.Velocities()[i * 3], sizeof(p.velocity));
            p.bond = body.Bonds()[i];
            p.delayHash = body.DelayHashes()[i];
            p.released = body.Released()[i];
            p.floorHits = 0;
            p.pad[0] = 0;
            p.pad[1] = 0;
        }

        // CPU run; each step's params capture the goal / timer exactly as that Step sees them.
        const uint32_t third = steps / 3;
        std::vector<MolecularStepParamsGpu> params(steps);
        // oracle=1 (2a-2): per particle and step, the results of every exp / sqrt / division the CPU
        // step evaluated, rebuilt here with the same expressions as MolecularBody::StepRange and
        // Anim::SimpleSpringDamper. With them the GPU only runs + - *, so a remaining mismatch
        // cannot come from transcendental or division precision.
        std::vector<float> oracleValues(oracle ? static_cast<size_t>(steps) * n * MOLECULAR_ORACLE_STRIDE : 0);
        std::vector<float> prePos;
        double cpuMs = 0.0;
        for (uint32_t s = 0; s < steps; ++s) {
            bool goalChanged = false;
            if (s == third) {
                body.SetBondGoal(0.0f);
                goalChanged = true;
            } else if (s == 2 * third) {
                body.SetBondGoal(1.0f);
                goalChanged = true;
            }
            params[s] = MakeMolecularStepParamsGpu(settings, DT, body.BondGoal(), body.SinceGoalChange(),
                                                   static_cast<uint32_t>(n), goalChanged,
                                                   settings.force == MolecularForce::Wind && projected == nullptr ? uniformWind : nullptr);
            params[s].useOracle = oracle;
            if (projected != nullptr) {
                const Render::Voxel::VoxelGridDesc& desc = windOverlay.Desc();
                params[s].useField = 1;
                for (int c = 0; c < 3; ++c) {
                    params[s].fieldOrigin[c] = desc.origin[c];
                }
                params[s].fieldVoxelSize = desc.voxelSize;
                params[s].fieldInvVoxelSize = 1.0f / desc.voxelSize;
                params[s].fieldDimX = desc.dimX;
                params[s].fieldDimY = desc.dimY;
                params[s].fieldDimZ = desc.dimZ;
                if (const Render::Voxel::SdfWindSettings* gusts = windOverlay.GustSettings()) {
                    params[s].useGusts = 1;
                    for (int c = 0; c < 3; ++c) {
                        params[s].gustWind[c] = gusts->wind[c];
                    }
                    params[s].gustRampWidth = gusts->rampWidth;
                    params[s].gustTurbulence = gusts->turbulence;
                    params[s].gustNoiseScale = gusts->noiseScale;
                    params[s].gustTime = gusts->time;
                    params[s].gustMaxSpeedScale = gusts->maxSpeedScale;
                }
            }
            if (oracle) {
                prePos = body.Positions();
            }
            const auto start = std::chrono::steady_clock::now();
            if (settings.force == MolecularForce::Wind && (projected != nullptr || windPerParticle.size() != n * 3)) {
                windPerParticle.resize(n * 3);
                const Render::Voxel::IWindVelocityField* field = projected != nullptr ? windOverlay.Field() : nullptr;
                for (size_t i = 0; i < n; ++i) {
                    float* air = &windPerParticle[i * 3];
                    const float* p = &body.Positions()[i * 3];
                    // As ParticleCharacterOverlay::SampleAir and MolecularBodyStep_CS.
                    if (field != nullptr && body.Bonds()[i] < 1.0f && field->Contains(p)) {
                        field->Velocity(p, air);
                    } else {
                        for (int c = 0; c < 3; ++c) {
                            air[c] = projected != nullptr ? 0.0f : uniformWind[c];
                        }
                    }
                }
            }
            body.Step(targets.data() + s * stride, normals.data() + s * stride, DT, settings, true,
                      windPerParticle.empty() ? nullptr : windPerParticle.data());
            cpuMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            if (oracle) {
                float* o = oracleValues.data() + static_cast<size_t>(s) * n * MOLECULAR_ORACLE_STRIDE;
                for (size_t i = 0; i < n; ++i, o += MOLECULAR_ORACLE_STRIDE) {
                    const float b = body.Bonds()[i];
                    const float free = 1.0f - b;
                    const float h = settings.halflife / b;
                    const float y = Render::Anim::HalflifeToDamping(h) / 2.0f;
                    o[0] = y;
                    o[1] = std::exp(-(y * DT));
                    o[2] = std::exp(-settings.drag * DT * free);
                    const float rx = prePos[i * 3 + 0] - settings.centre[0];
                    const float rz = prePos[i * 3 + 2] - settings.centre[2];
                    const float len = std::sqrt(rx * rx + rz * rz);
                    o[3] = len;
                    o[4] = len > 1e-6f ? -rz / len : 0.0f;
                    o[5] = len > 1e-6f ? rx / len : 0.0f;
                }
            }
        }

        if (!g_stepper || g_stepperDevice != device) {
            g_stepper = std::make_unique<GpuMolecularBodyStepper>();
            g_stepperDevice = device;
        }
        if (!g_stepper->Initialize(*device, error)) {
            return "ERR " + error;
        }
        Render::Voxel::GpuWindFieldBuffers fieldBuffers;
        RhiGpuAddress fieldAddresses[Render::Voxel::GpuWindFieldBuffers::BUFFER_COUNT]{};
        if (projected != nullptr) {
            if (!fieldBuffers.Upload(*device, *windOverlay.Sdf(), projected->Grid(), windOverlay.Desc(), error)) {
                return "ERR " + error;
            }
            for (uint32_t i = 0; i < Render::Voxel::GpuWindFieldBuffers::BUFFER_COUNT; ++i) {
                fieldAddresses[i] = fieldBuffers.Address(i);
            }
        }
        double gpuMs = 0.0;
        // Run submits and waits, so fieldBuffers can go when this returns.
        if (!g_stepper->Run(particles, targets.data(), normals.data(), params.data(), steps, gpuMs, error,
                            oracle ? oracleValues.data() : nullptr, projected != nullptr ? fieldAddresses : nullptr)) {
            return "ERR " + error;
        }

        const std::vector<float>& cpuPos = body.Positions();
        const std::vector<float>& cpuVel = body.Velocities();
        uint32_t posMismatch = 0;
        uint32_t bondMismatch = 0;
        uint32_t releasedMismatch = 0;
        float maxPosErr = 0.0f;
        float maxVelErr = 0.0f;
        float maxBondErr = 0.0f;
        uint64_t gpuFloorHits = 0;
        for (size_t i = 0; i < n; ++i) {
            const MolecularParticleGpu& p = particles[i];
            if (std::memcmp(p.position, &cpuPos[i * 3], sizeof(p.position)) != 0) {
                ++posMismatch;
            }
            for (int k = 0; k < 3; ++k) {
                maxPosErr = (std::max)(maxPosErr, std::fabs(p.position[k] - cpuPos[i * 3 + k]));
                maxVelErr = (std::max)(maxVelErr, std::fabs(p.velocity[k] - cpuVel[i * 3 + k]));
            }
            if (std::memcmp(&p.bond, &body.Bonds()[i], sizeof(float)) != 0) {
                ++bondMismatch;
            }
            maxBondErr = (std::max)(maxBondErr, std::fabs(p.bond - body.Bonds()[i]));
            if ((p.released != 0) != (body.Released()[i] != 0)) {
                ++releasedMismatch;
            }
            gpuFloorHits += p.floorHits;
        }

        std::ostringstream out;
        out << "OK model=" << model << " mode=" << mode << " oracle=" << oracle << " count=" << n << " steps=" << steps
            << " posMismatch=" << posMismatch << " bondMismatch=" << bondMismatch
            << " releasedMismatch=" << releasedMismatch
            << " floorHits cpu=" << body.FloorHits() << " gpu=" << gpuFloorHits
            << std::scientific << std::setprecision(2)
            << " maxPosErr=" << maxPosErr << " maxVelErr=" << maxVelErr << " maxBondErr=" << maxBondErr
            << std::fixed << std::setprecision(3)
            << " height=" << height << " cpuMs=" << cpuMs << " gpuMs=" << gpuMs << " field=" << (projected != nullptr ? 1 : 0) << " gusts=" << (projected != nullptr && windOverlay.GustSettings() != nullptr ? 1 : 0);
        return out.str();
    }
}
