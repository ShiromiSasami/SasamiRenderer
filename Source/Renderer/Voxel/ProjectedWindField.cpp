#include "Renderer/Voxel/ProjectedWindField.h"

#include "Renderer/Voxel/OccupancyBitGrid.h"
#include "Renderer/Voxel/SdfSphereTracer.h"
#include "Renderer/Voxel/SignedDistanceGrid.h"
#include "Common/Jobs/ParallelFor.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace SasamiEngine::Renderer::Voxel
{
    ProjectedWindBasis::ProjectedWindBasis(const OccupancyBitGrid& occupancy, const PressureProjectionSettings& settings,
                                           const std::vector<float>* const* warmStartPressure)
    {
        const auto start = std::chrono::steady_clock::now();
        for (int axis = 0; axis < 3; ++axis) {
            float unit[3] = { 0.0f, 0.0f, 0.0f };
            unit[axis] = 1.0f;
            m_grids[axis].Reset(occupancy.DimX(), occupancy.DimY(), occupancy.DimZ());
            m_grids[axis].Fill(unit);
            // ProjectDivergenceFree takes a pre-filled pressure vector as its initial guess.
            if (warmStartPressure && warmStartPressure[axis]) {
                m_pressure[axis] = *warmStartPressure[axis];
            }
            m_stats[axis] = ProjectDivergenceFree(occupancy, settings, m_grids[axis], &m_pressure[axis]);
        }
        m_buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    }

    void ProjectedWindBasis::Compose(const float wind[3], StaggeredVelocityGrid& outVelocity,
                                     std::vector<float>* outPressure) const
    {
        const StaggeredVelocityGrid& bx = m_grids[0];
        const StaggeredVelocityGrid& by = m_grids[1];
        const StaggeredVelocityGrid& bz = m_grids[2];
        const uint32_t dx = bx.DimX();
        const uint32_t dy = bx.DimY();
        const uint32_t dz = bx.DimZ();
        outVelocity.Reset(dx, dy, dz);
        const auto mix = [&](float a, float b, float c) { return wind[0] * a + wind[1] * b + wind[2] * c; };
        const size_t cells = static_cast<size_t>(dx) * dy * dz;
        const size_t sliceCells = static_cast<size_t>(dx) * dy;
        if (outPressure) {
            outPressure->assign(cells, 0.0f);
        }
        // Slice k writes U/V at z = k (k < dz), W at z = k and the pressure of cell slice k: disjoint per job.
        Common::JobSystem::ParallelFor(dz + 1, [&](uint32_t k) {
            if (k < dz) {
                for (uint32_t j = 0; j < dy; ++j)
                    for (uint32_t i = 0; i <= dx; ++i)
                        outVelocity.U(i, j, k) = mix(bx.U(i, j, k), by.U(i, j, k), bz.U(i, j, k));
                for (uint32_t j = 0; j <= dy; ++j)
                    for (uint32_t i = 0; i < dx; ++i)
                        outVelocity.V(i, j, k) = mix(bx.V(i, j, k), by.V(i, j, k), bz.V(i, j, k));
            }
            for (uint32_t j = 0; j < dy; ++j)
                for (uint32_t i = 0; i < dx; ++i)
                    outVelocity.W(i, j, k) = mix(bx.W(i, j, k), by.W(i, j, k), bz.W(i, j, k));
            if (!outPressure || k >= dz) {
                return;
            }
            const size_t begin = static_cast<size_t>(k) * sliceCells;
            for (int axis = 0; axis < 3; ++axis) {
                // An invalid solve leaves the pressure empty; a zero-divergence one fills it with zeros.
                if (m_pressure[axis].size() != cells) {
                    continue;
                }
                for (size_t c = begin; c < begin + sliceCells; ++c) {
                    (*outPressure)[c] += wind[axis] * m_pressure[axis][c];
                }
            }
        });
    }

    ProjectedWindField::ProjectedWindField(const ProjectedWindBasis& basis, const SignedDistanceGrid& field,
                                           const VoxelGridDesc& desc, const float wind[3])
        : m_field(field)
        , m_desc(desc)
    {
        const auto start = std::chrono::steady_clock::now();
        basis.Compose(wind, m_velocity, &m_pressure);
        const PressureProjectionStats& first = basis.AxisStats(0);
        const StaggeredVelocityGrid& basisGrid = basis.AxisGrid(0);
        const bool sameDims = basisGrid.DimX() == field.DimX() && basisGrid.DimY() == field.DimY()
                              && basisGrid.DimZ() == field.DimZ() && desc.dimX == field.DimX()
                              && desc.dimY == field.DimY() && desc.dimZ == field.DimZ();
        m_stats.valid = basis.Valid() && sameDims;
        m_stats.converged = true;
        m_stats.fluidCells = first.fluidCells;
        m_stats.solidCells = first.solidCells;
        m_stats.enclosedCells = first.enclosedCells;
        for (int axis = 0; axis < 3; ++axis) {
            const PressureProjectionStats& s = basis.AxisStats(axis);
            // An axis whose solve returned early (zero divergence) keeps default preconditioner stats.
            if (s.iterations > 0 || s.multigridLevels > 0) {
                m_stats.micSlabs = s.micSlabs;
                m_stats.preconditioner = s.preconditioner;
                m_stats.multigridLevels = std::max(m_stats.multigridLevels, s.multigridLevels);
            }
            // Axes with a zero wind component add nothing to the field, so their solves do not count.
            if (wind[axis] == 0.0f) {
                continue;
            }
            m_stats.converged = m_stats.converged && s.converged;
            m_stats.iterations += s.iterations;
            m_stats.initialMaxDivergence += std::fabs(wind[axis]) * s.initialMaxDivergence;
            m_stats.finalMaxDivergence += std::fabs(wind[axis]) * s.finalMaxDivergence;
        }
        m_stats.solveMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
    }

    ProjectedWindField::ProjectedWindField(const OccupancyBitGrid& occupancy, const SignedDistanceGrid& field,
                                           const VoxelGridDesc& desc, const ProjectedWindSettings& settings,
                                           const std::vector<float>* warmStartPressure)
        : m_field(field)
        , m_desc(desc)
    {
        m_velocity.Reset(field.DimX(), field.DimY(), field.DimZ());
        m_velocity.Fill(settings.wind);
        if (warmStartPressure) {
            m_pressure = *warmStartPressure;
        }
        m_stats = ProjectDivergenceFree(occupancy, settings.projection, m_velocity, &m_pressure);
    }

    float ProjectedWindField::Distance(const float position[3]) const
    {
        const float inv = 1.0f / m_desc.voxelSize;
        const float vx = (position[0] - m_desc.origin[0]) * inv;
        const float vy = (position[1] - m_desc.origin[1]) * inv;
        const float vz = (position[2] - m_desc.origin[2]) * inv;
        return SampleSdfTrilinear(m_field, vx, vy, vz) * m_desc.voxelSize;
    }

    void ProjectedWindField::Velocity(const float position[3], float outVelocity[3]) const
    {
        if (m_desc.voxelSize <= 0.0f) {
            outVelocity[0] = outVelocity[1] = outVelocity[2] = 0.0f;
            return;
        }
        const float inv = 1.0f / m_desc.voxelSize;
        m_velocity.Sample((position[0] - m_desc.origin[0]) * inv, (position[1] - m_desc.origin[1]) * inv,
                          (position[2] - m_desc.origin[2]) * inv, outVelocity);
    }

    bool ProjectedWindField::Contains(const float position[3]) const
    {
        const float dims[3] = { static_cast<float>(m_desc.dimX), static_cast<float>(m_desc.dimY),
                                static_cast<float>(m_desc.dimZ) };
        for (int axis = 0; axis < 3; ++axis) {
            const float low = m_desc.origin[axis];
            const float high = low + dims[axis] * m_desc.voxelSize;
            if (position[axis] < low || position[axis] > high) {
                return false;
            }
        }
        return true;
    }
}
