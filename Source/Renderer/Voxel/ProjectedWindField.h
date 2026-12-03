#pragma once

#include "Renderer/Voxel/PressureProjector.h"
#include "Renderer/Voxel/StaggeredVelocityGrid.h"
#include "Renderer/Voxel/WindVelocityField.h"

namespace SasamiEngine::Renderer::Voxel
{
    class OccupancyBitGrid;
    class SignedDistanceGrid;

    struct ProjectedWindSettings
    {
        float wind[3] = { 3.0f, 0.0f, 0.0f };  // m/s, the uniform wind before projection
        PressureProjectionSettings projection;
    };

    // The three unit-wind solutions of one occupancy grid (2026-11-21). The projection is linear in its
    // input velocity: the cell classes, the zeroed faces and the Poisson matrix depend on the occupancy
    // and settings only (ProjectDivergenceFree), so the projected uniform wind w equals
    // w.x * B_x + w.y * B_y + w.z * B_z, each B solved once with a unit wind along one axis. Each basis
    // solve stops at its own relative tolerance (relative to the unit wind's divergence), so the composed
    // faces carry about sum |w_a| * (truncation error of B_a); a direct solve has its own. Three solves up front pay off once the wind
    // direction changes more than twice on the same grid. Gusts (GustedWindField) are not part of it.
    class ProjectedWindBasis
    {
    public:
        // warmStartPressure[a], when given and non-null, is the initial pressure guess of axis a
        // (e.g. AxisPressure(a) of a basis on an overlapping window, shifted by ShiftWindowPressure).
        ProjectedWindBasis(const OccupancyBitGrid& occupancy, const PressureProjectionSettings& settings,
                           const std::vector<float>* const* warmStartPressure = nullptr);

        bool Valid() const { return m_stats[0].valid && m_stats[1].valid && m_stats[2].valid; }
        bool Converged() const { return m_stats[0].converged && m_stats[1].converged && m_stats[2].converged; }
        // axis 0..2 = x, y, z.
        const PressureProjectionStats& AxisStats(int axis) const { return m_stats[axis]; }
        const StaggeredVelocityGrid& AxisGrid(int axis) const { return m_grids[axis]; }
        const std::vector<float>& AxisPressure(int axis) const { return m_pressure[axis]; }

        // Wall time of the three solves in the constructor.
        double BuildMs() const { return m_buildMs; }

        // outVelocity = sum_a wind[a] * AxisGrid(a), outPressure (optional) likewise. z slices run in
        // ParallelFor; every face is one independent expression, so the result does not depend on it.
        void Compose(const float wind[3], StaggeredVelocityGrid& outVelocity, std::vector<float>* outPressure = nullptr) const;

    private:
        StaggeredVelocityGrid m_grids[3];
        PressureProjectionStats m_stats[3];
        std::vector<float> m_pressure[3];
        double m_buildMs = 0.0;
    };

    // Steady inviscid wind that goes around the solids (6a-3): the uniform wind is put on a MAC grid
    // matching the voxel grid and made divergence-free by one pressure projection, so flow blocked by
    // a building is pushed over and around it instead of only bending inside SdfWindField's ramp band.
    // No turbulence and no time dependence (it is a potential-flow-like steady state, not a simulation).
    class ProjectedWindField final : public IWindVelocityField
    {
    public:
        // occupancy, field and desc must have the same dims. Keeps a reference to field, which must
        // outlive this object; builds and projects the velocity in the constructor. warmStartPressure, when
        // given, is the initial pressure guess (e.g. Pressure() of an earlier field on the same grid).
        ProjectedWindField(const OccupancyBitGrid& occupancy, const SignedDistanceGrid& field, const VoxelGridDesc& desc,
                           const ProjectedWindSettings& settings, const std::vector<float>* warmStartPressure = nullptr);
        // Composes the field for `wind` from a basis of the same grid instead of solving (no PCG). basis, field
        // and desc must have the same dims (valid = false otherwise). Stats():
        // valid / cell counts of the basis, converged and iterations over the axes with wind[a] != 0,
        // initial/finalMaxDivergence = sum_a |wind[a]| * axis value (upper bounds, not recomputed),
        // solveMs = the time of the composition only.
        ProjectedWindField(const ProjectedWindBasis& basis, const SignedDistanceGrid& field, const VoxelGridDesc& desc,
                           const float wind[3]);

        const VoxelGridDesc& Desc() const override { return m_desc; }
        // Same as SdfWindField::Distance: trilinear SDF, world units.
        float Distance(const float position[3]) const override;
        // Trilinear MAC sample (StaggeredVelocityGrid::Sample), m/s.
        void Velocity(const float position[3], float outVelocity[3]) const override;
        bool Contains(const float position[3]) const override;

        const PressureProjectionStats& Stats() const { return m_stats; }
        const StaggeredVelocityGrid& Grid() const { return m_velocity; }
        // Solved pressure, one float per cell (dt / (rho * dx) folded in).
        const std::vector<float>& Pressure() const { return m_pressure; }

    private:
        const SignedDistanceGrid& m_field;
        VoxelGridDesc m_desc;
        StaggeredVelocityGrid m_velocity;
        PressureProjectionStats m_stats;
        std::vector<float> m_pressure;
    };
}

namespace SasamiEngine { using namespace Renderer; }
