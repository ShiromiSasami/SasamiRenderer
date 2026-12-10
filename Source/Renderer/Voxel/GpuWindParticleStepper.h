#pragma once

#include "Renderer/RHI/RhiDevice.h"
#include "Renderer/Voxel/CpuSurfaceVoxelizer.h"
#include "Renderer/Voxel/GpuWindFieldBuffers.h"
#include "Renderer/Voxel/WindDrivenParticles.h"
#include "Renderer/Voxel/WindGustParamsGpu.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::Simulation { class StaggeredVelocityGrid; }

namespace SasamiEngine::inline Renderer::Voxel
{
    class SignedDistanceGrid;
    using Renderer::Simulation::StaggeredVelocityGrid;

    // The HLSL StepParams of WindParticleStep_CS.hlsl (416 bytes).
    struct WindParticleStepParamsGpu
    {
        float origin[3];
        float voxelSize;
        float invVoxelSize;
        uint32_t dimX;
        uint32_t dimY;
        uint32_t dimZ;
        float dt;
        float tau;
        float decay;
        float buoyancy;
        float acceleration[3];
        float flutterAcceleration;
        float flutterFrequency;
        float wallFriction;
        uint32_t flutter;
        uint32_t particleCount;
        // 6c-7: 1 = add the gust noise (WindGustNoise.hlsli, SdfWindField with laminar = false) to the
        // projected wind inside the grid, like GustedWindField. Copied from SdfWindSettings.
        uint32_t useGusts;
        WindGustParamsGpu gust;
        uint32_t gustPad[3];
        // WindParticleStepParams::keepOutside .. sources, copied as is.
        uint32_t keepOutside;
        float outsideWind[3];
        uint32_t sourcesInside;
        uint32_t sourceCount;
        uint32_t sourcePad[2];
        Simulation::DynamicWindSourceGpu sources[Simulation::DynamicWindSources::MAX_SOURCES];
    };
    static_assert(sizeof(WindParticleStepParamsGpu) == 416, "WindParticleStepParamsGpu must match the HLSL StepParams layout");

    // GPU twin of StepWindParticle (Shaders/Compute/Voxel/WindParticleStep_CS.hlsl): one thread per
    // particle, reading the SDF and the staggered (MAC) velocity of a ProjectedWindField from
    // structured float buffers. Gusts (turb > 0) are evaluated in the shader from SdfWindSettings
    // (6c-7); run-time wind sources (DynamicWindSources, W-4) come packed in the params.
    //
    // 6c-1 validation path: Run submits, waits for the GPU and reads the particles back. The shader
    // is DXIL, so only the DX12 backend is supported for now and Initialize fails elsewhere.
    class GpuWindParticleStepper
    {
    public:
        ~GpuWindParticleStepper();

        bool Initialize(IRhiDevice& device, std::string& outError);
        bool IsInitialized() const { return m_device != nullptr; }

        // Copies the field into persistent GPU buffers (replacing any earlier upload). `sdf` is in
        // voxel units, on the same grid as `velocity` (ProjectedWindField::Grid()).
        // `sparse` non-null stores it as NanoVDB grids instead (GpuWindFieldBuffers::UploadSparse) and steps
        // with WindParticleStepNano_CS, compiled on the first such upload. `outStats` (optional,
        // GpuWindFieldBuffers::BUFFER_COUNT entries) is filled only then.
        bool UploadField(const SignedDistanceGrid& sdf, const StaggeredVelocityGrid& velocity,
                         const VoxelGridDesc& desc, std::string& outError,
                         const SparseWindFieldOptions* sparse = nullptr, SparseLatticeStats* outStats = nullptr);
        bool HasField() const { return m_field.IsValid(); }
        bool IsFieldSparse() const { return m_field.IsSparse(); }

        // Steps every particle `steps` times with the same params (one dispatch per step, UAV barrier
        // in between), then reads them back into `states`.
        // `gusts` (null = none) is frozen at its time for all steps.
        bool Run(std::vector<WindParticleState>& states, const WindParticleStepParams& params, uint32_t steps,
                 std::string& outError, const SdfWindSettings* gusts = nullptr);

        // StepParams for the uploaded field (origin, dims, voxel size) plus `params`; `gusts` non-null
        // with turbulence != 0 turns the gust noise on (its time included).
        WindParticleStepParamsGpu MakeGpuParams(const WindParticleStepParams& params, uint32_t particleCount,
                                                const SdfWindSettings* gusts = nullptr) const;

        // 6c-2: records one step into a caller's encoder (no submit, no wait) through inline root
        // descriptors: root 0-3 the field buffers, root 4 the StepParams at `paramsAddress` (an
        // upload-heap slot the caller keeps alive until the GPU is done), root 5 `particles` as a UAV.
        // `particles` must be in the UnorderedAccess state; a UAV barrier on it follows the dispatch.
        bool RecordStep(IRhiCommandEncoder& encoder, RhiGpuAddress paramsAddress, RhiBufferHandle particles,
                        uint32_t particleCount, std::string& outError) const;

        void ReleaseField();

    private:
        // One shader's descriptor-table and inline-root-descriptor pipelines.
        struct Pipelines
        {
            RhiPipelineLayoutHandle bindableLayout{};
            RhiPipelineHandle bindablePipeline{};
            RhiPipelineLayoutHandle inlineLayout{};
            RhiPipelineHandle inlinePipeline{};
        };
        static bool CreatePipelines(IRhiDevice& device, const wchar_t* shaderPath, Pipelines& out, std::string& outError);
        const Pipelines& ActivePipelines() const { return m_field.IsSparse() ? m_nano : m_dense; }

        IRhiDevice* m_device = nullptr;
        Pipelines m_dense;
        Pipelines m_nano;   // WindParticleStepNano_CS, created by the first sparse UploadField
        // t0 sdf, t1 u, t2 v, t3 w, t4 params, u0 particles -- one descriptor per root table slot.
        RhiDescriptorAllocation m_descriptors{};

        GpuWindFieldBuffers m_field;   // t0 sdf, t1 u, t2 v, t3 w
    };
}
