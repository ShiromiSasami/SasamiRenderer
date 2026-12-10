#pragma once

#include "PerfCase.h"

#include "Object/StaticModel.h"

#include <chrono>
#include <cstdint>
#include <string>

namespace SasamiEngine::inline Application::Runtime { class ApplicationCore; }

namespace SasamiEngine::Sample::PerfLab
{
    // Time until a loaded model is first drawn: StaticModel::LoadModel on the main thread
    // (Baseline) vs LoadModelAsync (Optimized, parse + texture decode on a JobSystem worker,
    // adopted by AsyncAssetLoadService::PumpCompletions). Every run clears CpuTexturePathCache
    // first, so both variants decode their textures. Prepare loads the model once and lets it draw
    // for a frame, so the GPU textures exist before either cold run (a path keeps its id across
    // Clear) and no run includes the GPU texture upload. The mesh comes from StaticMeshCache when
    // it is up to date (written by the warm-up load at the latest).
    // A run starts in one frame (create the model, load or queue it) and ends at the first
    // StepVariant after the frame in which the model became Ready, i.e. that frame was rendered
    // (CPU side; the GPU is not waited for).
    // Ready is CPU-side adoption; whether the model is in view is not checked.
    // loadSec = the load call to that point, cpuMs = the same in ms; extras maxFrameMs (longest gap between
    // two StepVariant calls = the worst main-thread hitch, which includes a blocking LoadModel) and
    // frames (frames until drawn). maxFrameAt / readyAt say where that gap was: gap k ends at the k-th
    // StepVariant, and the model is first seen Ready at step readyAt. Gap readyAt holds the adoption
    // (PumpCompletions runs before Game::OnUpdate); gap readyAt + 1 holds that frame's render, the
    // first one with the model, plus the next frame's update up to StepVariant; gaps below readyAt
    // ran while the worker was still loading.
    // Check: both variants load and produce the same number of render proxies.
    class ModelLoadCase : public IPerfCase
    {
    public:
        ModelLoadCase(std::string name, Application::Runtime::ApplicationCore& app, std::string assetPath,
                      Application::StaticModel::ModelFormat format);

        const char* Name() const override { return m_name.c_str(); }
        const char* Description() const override { return m_description.c_str(); }

        bool Prepare(std::string& error) override;
        PerfMetrics RunVariant(PerfVariant variant) override;
        bool StepVariant(PerfVariant variant, PerfMetrics& out) override;
        bool Check(std::string& detail) override;
        void Release() override;

    private:
        using Timestamp = std::chrono::steady_clock::time_point; // ScopedPerfTimer::Timestamp

        PerfMetrics FinishRun(PerfVariant variant, bool loaded);
        void DeleteModel();

        std::string m_name;
        Application::Runtime::ApplicationCore& m_app;
        std::string m_assetPath;
        Application::StaticModel::ModelFormat m_format;
        std::string m_description;

        Application::StaticModel* m_model = nullptr;
        bool m_running = false;
        bool m_warmupPending = false;
        Timestamp m_start{};
        Timestamp m_lastStep{};
        double m_maxFrameMs = 0.0;
        uint32_t m_frames = 0;
        uint32_t m_maxFrameAt = 0;
        int64_t m_readyFrame = -1;

        uint64_t m_proxyCount[2] = {};
        uint32_t m_failed[2] = {};
        uint32_t m_runs[2] = {};
    };
}
