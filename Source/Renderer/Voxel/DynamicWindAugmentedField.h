#pragma once

#include "Renderer/Fluid/DynamicWindSources.h"
#include "Renderer/Voxel/WindVelocityField.h"

namespace SasamiEngine::inline Renderer::Voxel
{
    // A voxel wind field plus the run-time wind sources (W-4): Velocity = base + sum of
    // Kernel * Envelope * source velocity. Grid, SDF and Contains come from the base unchanged.
    // The sum is not projected, so near a source the field is no longer divergence-free and a source
    // pointing at a wall can push particles into it (the particle step still collides with the SDF).
    // Holds pointers only; whoever owns it re-points it when the base field or the list changes.
    class DynamicWindAugmentedField final : public IWindVelocityField
    {
    public:
        void Set(const IWindVelocityField* base, const DynamicWindSources* winds)
        {
            m_base = base;
            m_winds = winds;
        }
        const IWindVelocityField* Base() const { return m_base; }

        const VoxelGridDesc& Desc() const override { return m_base->Desc(); }
        float Distance(const float position[3]) const override { return m_base->Distance(position); }
        bool Contains(const float position[3]) const override { return m_base->Contains(position); }
        void Velocity(const float position[3], float outVelocity[3]) const override
        {
            m_base->Velocity(position, outVelocity);
            if (!m_winds || m_winds->Empty()) {
                return;
            }
            float local[3];
            float weight = 0.0f;
            m_winds->Sample(position, local, weight);
            outVelocity[0] += local[0];
            outVelocity[1] += local[1];
            outVelocity[2] += local[2];
        }

    private:
        const IWindVelocityField* m_base = nullptr;
        const DynamicWindSources* m_winds = nullptr;
    };
}
