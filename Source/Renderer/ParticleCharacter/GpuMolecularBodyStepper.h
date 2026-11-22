#pragma once

#include "Renderer/ParticleCharacter/MolecularBody.h"
#include "Renderer/RHI/RhiDevice.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::Render::ParticleCharacter
{
    // The HLSL StepParams of MolecularBodyStep_CS.hlsl (112 bytes). One entry per step: the CPU fills
    // bondGoal / sinceGoalChange exactly as MolecularBody would see them in that Step.
    struct MolecularStepParamsGpu
    {
        float halflife;
        float bondRate;
        float bondDelaySpread;
        float bondDelayPerHeight;
        uint32_t force;              // MolecularForce as uint
        float scatterSpeed;
        float swirlRate;
        float swirlRise;
        float gravity;
        float drag;
        float floorY;
        float restitution;
        float centre[3];
        float dt;
        float bondGoal;
        float sinceGoalChange;
        uint32_t count;
        float fourLn2;               // 4 ln 2, the constant of Anim::HalflifeToDamping
        uint32_t resetReleased;      // 1 on the step right after a SetBondGoal: clear `released` first
        uint32_t useOracle;          // 2a-2 diagnosis: read exp / sqrt / division results from t3
        float windResponse;          // Wind (2b-3a): settings.windResponse
        float windGravityScale;      // Wind: settings.windGravityScale
        float wind[3];               // Wind: air velocity where no field is sampled
        uint32_t useField;           // Wind (2b-3a-2): 1 = sample the field bound at t4-t7 (GpuWindFieldBuffers)
        float fieldOrigin[3];
        float fieldVoxelSize;
        float fieldInvVoxelSize;
        uint32_t fieldDimX;
        uint32_t fieldDimY;
        uint32_t fieldDimZ;
        uint32_t useGusts;           // Wind (2b-3a-3): 1 = add the gust noise of Voxel::SdfWindField (laminar off)
        float gustWind[3];
        float gustRampWidth;
        float gustTurbulence;
        float gustNoiseScale;
        float gustTime;
        float gustMaxSpeedScale;
        uint32_t gustPad[3];
    };
    static_assert(sizeof(MolecularStepParamsGpu) == 192, "MolecularStepParamsGpu must match the HLSL StepParams layout");

    // The HLSL MolecularParticle (48 bytes).
    struct MolecularParticleGpu
    {
        float position[3];
        float bond;
        float velocity[3];
        float delayHash;
        uint32_t released;
        uint32_t floorHits;          // per particle, summed on the CPU
        uint32_t pad[2];
    };
    static_assert(sizeof(MolecularParticleGpu) == 48, "MolecularParticleGpu must match the HLSL MolecularParticle layout");

    // Floats per particle and step of the oracle buffer: spring y, spring exp, drag exp, swirl len, tangent x, z.
    constexpr uint32_t MOLECULAR_ORACLE_STRIDE = 6;

    MolecularStepParamsGpu MakeMolecularStepParamsGpu(const MolecularBodySettings& settings, float dt, float bondGoal,
                                                      float sinceGoalChange, uint32_t count, bool resetReleased,
                                                      const float* uniformWind = nullptr);   // null = still air

    // GPU twin of MolecularBody::Step (Shaders/Compute/ParticleCharacter/MolecularBodyStep_CS.hlsl),
    // one thread per particle. Stage 2a validation path: Run records every step into one encoder
    // (inline root descriptors, offset per step), submits once, waits and reads back. DXIL, so only
    // the DX12 backend is supported for now and Initialize fails elsewhere.
    class GpuMolecularBodyStepper
    {
    public:
        ~GpuMolecularBodyStepper();

        bool Initialize(IRhiDevice& device, std::string& outError);
        bool IsInitialized() const { return m_device != nullptr; }

        // `particles`: the initial state (in/out). targets / normals: steps * count * 3 floats, step s at
        // s * count * 3. params: `steps` entries.
        // oracle (optional): steps * count * MOLECULAR_ORACLE_STRIDE floats, read by steps with useOracle != 0.
        // field (optional): the 4 wind field buffer addresses (Voxel::GpuWindFieldBuffers) for useField != 0.
        bool Run(std::vector<MolecularParticleGpu>& particles, const float* targets, const float* normals,
                 const MolecularStepParamsGpu* params, uint32_t steps, double& outGpuMs, std::string& outError,
                 const float* oracle = nullptr, const RhiGpuAddress* field = nullptr);

    private:
        IRhiDevice* m_device = nullptr;
        RhiPipelineLayoutHandle m_layout{};   // inline roots: 0 targets t0, 1 normals t1, 2 params t2, 3 particles u0, 4 oracle t3
        RhiPipelineHandle m_pipeline{};
    };
}
