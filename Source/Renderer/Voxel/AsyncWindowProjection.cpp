#include "Renderer/Voxel/AsyncWindowProjection.h"

#include "Common/Jobs/JobCounter.h"
#include "Common/Jobs/JobSystem.h"

#include <chrono>

namespace SasamiEngine::Renderer::Voxel
{
    ProjectedWindowField BuildProjectedWindowField(std::unique_ptr<StreamedVoxelWindow> window, const int32_t centreChunk[3],
                                                   const ProjectedWindSettings& settings,
                                                   const std::vector<float>* warmStartPressure, uint64_t warmCells,
                                                   const WindowBasisRequest* basisRequest)
    {
        ProjectedWindowField result;
        ProjectedWindSettings windowSettings = settings;
        // Only the bottom chunk row holds the scene floor; elsewhere the lower face is open air.
        windowSettings.projection.solidFloor = window->chunkLo[1] == 0;
        const auto begin = std::chrono::steady_clock::now();
        if (basisRequest && basisRequest->build) {
            const std::vector<float>* warm[3] = { nullptr, nullptr, nullptr };
            for (int a = 0; a < 3; ++a) {
                if (!basisRequest->warm[a].empty()) {
                    warm[a] = &basisRequest->warm[a];
                }
            }
            result.basis = std::make_unique<ProjectedWindBasis>(window->occupancy, windowSettings.projection, warm);
            result.field = std::make_unique<ProjectedWindField>(*result.basis, window->sdf, window->desc, windowSettings.wind);
        } else {
            result.field = std::make_unique<ProjectedWindField>(window->occupancy, window->sdf, window->desc, windowSettings,
                                                                warmStartPressure);
        }
        result.projectMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        result.window = std::move(window);
        for (int a = 0; a < 3; ++a) {
            result.centreChunk[a] = centreChunk[a];
        }
        result.warmCells = warmCells;
        return result;
    }

    struct AsyncWindowProjection::Job
    {
        std::unique_ptr<StreamedVoxelWindow> window;
        int32_t centreChunk[3] = { 0, 0, 0 };
        ProjectedWindSettings settings;
        std::vector<float> warm;
        uint64_t warmCells = 0;
        WindowBasisRequest basisRequest;
        ProjectedWindowField result;
        Common::JobSystem::JobCounter counter;
    };

    AsyncWindowProjection::AsyncWindowProjection() = default;

    AsyncWindowProjection::~AsyncWindowProjection()
    {
        Cancel();
    }

    bool AsyncWindowProjection::Kick(std::unique_ptr<StreamedVoxelWindow> window, const int32_t centreChunk[3],
                                     const ProjectedWindSettings& settings, std::vector<float> warmStartPressure,
                                     uint64_t warmCells, WindowBasisRequest basisRequest)
    {
        if (m_job || !window) {
            return false;
        }
        m_job = std::make_unique<Job>();
        m_job->window = std::move(window);
        for (int a = 0; a < 3; ++a) {
            m_job->centreChunk[a] = centreChunk[a];
        }
        m_job->settings = settings;
        m_job->warm = std::move(warmStartPressure);
        m_job->warmCells = warmCells;
        m_job->basisRequest = std::move(basisRequest);
        m_job->counter.Reset(1);
        Common::JobSystem::Kick(&AsyncWindowProjection::RunJob, m_job.get(), &m_job->counter);
        return true;
    }

    void AsyncWindowProjection::RunJob(void* userdata)
    {
        Job& job = *static_cast<Job*>(userdata);
        job.result = BuildProjectedWindowField(std::move(job.window), job.centreChunk, job.settings,
                                               job.warm.empty() ? nullptr : &job.warm, job.warmCells, &job.basisRequest);
    }

    bool AsyncWindowProjection::TryTake(ProjectedWindowField& out)
    {
        if (!m_job || m_job->counter.Get() != 0) {
            return false;
        }
        out = std::move(m_job->result);
        m_job.reset();
        return true;
    }

    void AsyncWindowProjection::Cancel()
    {
        if (m_job) {
            m_job->counter.Wait();
            m_job.reset();
        }
    }
}
