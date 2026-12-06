#include "Cases/ModelLoadCase.h"

#include "ApplicationCore.h"
#include "Component/CpuTexturePathCache.h"
import Sasami.Common;

#include <algorithm>
#include <cstdio>

namespace SasamiEngine::Sample::PerfLab
{
    namespace
    {
        using Common::Performance::ScopedPerfTimer;
        using LoadState = Application::MeshComponent::MeshLoadState;

        constexpr float kUniformScale = 1.0f;
        // A load that has not finished by then counts as failed, so a stuck job cannot hang the runner.
        constexpr double kTimeoutMs = 120000.0;
    }

    ModelLoadCase::ModelLoadCase(std::string name, Application::Runtime::ApplicationCore& app, std::string assetPath,
                                 Application::StaticModel::ModelFormat format)
        : m_name(std::move(name))
        , m_app(app)
        , m_assetPath(std::move(assetPath))
        , m_format(format)
    {
        m_description = m_assetPath + ": load call to the frame after Ready, LoadModel vs LoadModelAsync (textures decoded each run)";
    }

    bool ModelLoadCase::Prepare(std::string& error)
    {
        m_running = false;
        for (uint32_t v = 0; v < 2; ++v) {
            m_proxyCount[v] = 0;
            m_failed[v] = 0;
            m_runs[v] = 0;
        }
        // Warm-up load, drawn in this frame and deleted at the first StepVariant, so the GPU
        // textures exist before either variant's cold run and neither of them pays the upload.
        m_model = m_app.CreateStaticModel();
        if (!m_model || !m_model->LoadModel(m_assetPath, m_format, kUniformScale)) {
            DeleteModel();
            error = "could not load " + m_assetPath;
            return false;
        }
        m_warmupPending = true;
        return true;
    }

    PerfMetrics ModelLoadCase::RunVariant(PerfVariant variant)
    {
        // The async variant only finishes across frames (PumpCompletions runs once per frame), so
        // there is no single-call form; the runner uses StepVariant.
        return FinishRun(variant, false);
    }

    bool ModelLoadCase::StepVariant(PerfVariant variant, PerfMetrics& out)
    {
        const Timestamp now = ScopedPerfTimer::Now();
        if (m_warmupPending) {
            DeleteModel();
            m_warmupPending = false;
            return false;
        }
        if (!m_running) {
            Application::CpuTexturePathCache::Instance().Clear();
            m_model = m_app.CreateStaticModel();
            if (!m_model) {
                out = FinishRun(variant, false);
                return true;
            }
            m_running = true;
            m_lastStep = now;
            m_maxFrameMs = 0.0;
            m_frames = 0;
            m_maxFrameAt = 0;
            m_readyFrame = -1;
            // The load time starts at the request; the frame gap above also counts the Clear.
            m_start = ScopedPerfTimer::Now();
            const bool requested = (variant == PerfVariant::Baseline)
                ? m_model->LoadModel(m_assetPath, m_format, kUniformScale)
                : m_model->LoadModelAsync(m_app, m_assetPath, m_format, kUniformScale);
            if (!requested) {
                out = FinishRun(variant, false);
                return true;
            }
            // LoadModel is Ready here and is drawn in this frame; the async load is adopted in a
            // later frame's PumpCompletions, before OnUpdate, and drawn in that frame.
            if (m_model->GetLoadState() == LoadState::Ready) {
                m_readyFrame = 0;
            }
            return false;
        }

        ++m_frames;
        const double frameMs = ScopedPerfTimer::ElapsedMilliseconds(m_lastStep, now);
        if (frameMs > m_maxFrameMs) {
            m_maxFrameMs = frameMs;
            m_maxFrameAt = m_frames;
        }
        m_lastStep = now;
        if (m_readyFrame >= 0 && m_frames > m_readyFrame) {
            out = FinishRun(variant, true);
            return true;
        }
        const LoadState state = m_model->GetLoadState();
        if (state == LoadState::Failed || ScopedPerfTimer::ElapsedMilliseconds(m_start, now) > kTimeoutMs) {
            out = FinishRun(variant, false);
            return true;
        }
        if (state == LoadState::Ready) {
            m_readyFrame = m_frames;
        }
        return false;
    }

    PerfMetrics ModelLoadCase::FinishRun(PerfVariant variant, bool loaded)
    {
        const uint32_t v = static_cast<uint32_t>(variant);
        PerfMetrics metrics;
        ++m_runs[v];
        if (loaded) {
            const double ms = ScopedPerfTimer::ElapsedMilliseconds(m_start, m_lastStep);
            metrics.cpuMs = ms;
            metrics.loadSec = ms / 1000.0;
            m_proxyCount[v] = m_model->BuildRenderProxies().size();
            metrics.extras.push_back({ "maxFrameMs", m_maxFrameMs });
            metrics.extras.push_back({ "maxFrameAt", static_cast<double>(m_maxFrameAt) });
            metrics.extras.push_back({ "readyAt", static_cast<double>(m_readyFrame) });
            metrics.extras.push_back({ "frames", static_cast<double>(m_frames) });
            metrics.extras.push_back({ "proxies", static_cast<double>(m_proxyCount[v]) });
        } else {
            ++m_failed[v];
        }
        DeleteModel();
        m_running = false;
        return metrics;
    }

    bool ModelLoadCase::Check(std::string& detail)
    {
        char text[160];
        std::snprintf(text, sizeof(text), "proxies=%llu/%llu failed=%u/%u",
            static_cast<unsigned long long>(m_proxyCount[0]), static_cast<unsigned long long>(m_proxyCount[1]),
            m_failed[0], m_failed[1]);
        detail = text;
        return m_failed[0] == 0 && m_failed[1] == 0 && m_runs[0] > 0 && m_runs[1] > 0 &&
            m_proxyCount[0] > 0 && m_proxyCount[0] == m_proxyCount[1];
    }

    void ModelLoadCase::Release()
    {
        DeleteModel();
        m_running = false;
        m_warmupPending = false;
    }

    void ModelLoadCase::DeleteModel()
    {
        if (m_model) {
            // DeleteObject also detaches the model from a load still in flight (CancelFor).
            m_app.DeleteObject(m_model);
            m_model = nullptr;
        }
    }
}
