#include "Application/Debug/WindFlowOverlay.h"
#include "Application/Tools/AppTools.h"
#include "Application/Debug/DebugOverlays.h"
#include "Application/Internal/RendererAccess.h"
#include "Application/Viewport/EngineViewport.h"

#include "Application/ApplicationCore.h"
#include "Application/Object/Camera.h"
#include "Application/Debug/WindOverlayProjection.h"
#include "Application/Debug/VoxelStreamOverlay.h"
#include "Renderer/Voxel/ChunkSignedDistance.h"
#include "Renderer/Voxel/SceneVoxelization.h"
#include "Renderer/Voxel/WindowPressureShift.h"
import Sasami.Common;
#include "Renderer/Voxel/VoxelDistanceTransform.h"
#include "Application/UI/UIParts.h"
#include "imgui.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <sstream>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        constexpr float MAX_TRAIL_FADE = 0.85f;
        // Integer widths take ImGui's baked-texture AA path (2 vertices per point); a fractional
        // width such as 1.5 takes the geometric AA path, 4 vertices per point.
        constexpr float LINE_THICKNESS = 2.0f;
        constexpr float DASH_ON = 4.0f;       // px
        constexpr float DASH_PERIOD = 7.0f;   // px
        constexpr uint32_t PROJECT_CHUNK = 256;
        // Box around the camera the auto-started voxel.stream anchor grid also covers (metres). Past it
        // the window stops following and stays clamped to the grid edge.
        constexpr float STREAM_EXTRA_HALF_XZ = 256.0f;
        constexpr float STREAM_EXTRA_BELOW = 4.0f;
        constexpr float STREAM_EXTRA_ABOVE = 64.0f;
        constexpr uint32_t STREAM_JOBS = 4;

        using Common::Math::Dot3;

        // Draws a -> b as dashes of DASH_ON px every DASH_PERIOD px, starting arcLength px into the pattern.
        // Returns the arc length at b.
        float AddDashedLine(ImDrawList* drawList, const ImVec2& a, const ImVec2& b, float arcLength, ImU32 color)
        {
            const float dx = b.x - a.x;
            const float dy = b.y - a.y;
            const float length = std::sqrt(dx * dx + dy * dy);
            if (length <= 0.0f) {
                return arcLength;
            }
            float s = 0.0f;
            while (s < length) {
                const float phase = std::fmod(arcLength + s, DASH_PERIOD);
                if (phase < DASH_ON) {
                    const float e = (std::min)(length, s + (DASH_ON - phase));
                    drawList->AddLine(ImVec2(a.x + dx * (s / length), a.y + dy * (s / length)),
                                      ImVec2(a.x + dx * (e / length), a.y + dy * (e / length)), color, LINE_THICKNESS);
                    s = e;
                } else {
                    s += DASH_PERIOD - phase;
                }
            }
            return arcLength + length;
        }

        // Blue -> white -> yellow with speed / referenceSpeed in [0, 2], as DrawWindParticleTrails.
        void SpeedColor(float speed, float referenceSpeed, float outRgb[3])
        {
            const float s = referenceSpeed > 0.0f ? std::clamp(speed / referenceSpeed, 0.0f, 2.0f) : 1.0f;
            static const float BLUE[3] = { 40.0f, 110.0f, 255.0f };
            static const float WHITE[3] = { 255.0f, 255.0f, 255.0f };
            static const float YELLOW[3] = { 255.0f, 230.0f, 40.0f };
            const float* from = s <= 1.0f ? BLUE : WHITE;
            const float* to = s <= 1.0f ? WHITE : YELLOW;
            const float t = s <= 1.0f ? s : s - 1.0f;
            for (int c = 0; c < 3; ++c) {
                outRgb[c] = from[c] + (to[c] - from[c]) * t;
            }
        }
    }

    double WindFlowOverlay::NowSeconds()
    {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    std::string WindFlowOverlay::Enable(ApplicationCore& app, const WindFlowOverlaySettings& settings)
    {
        const Renderer::Voxel::SceneVoxelization& vox = Internal::RendererAccess::GetSceneVoxelization(app);
        VoxelStreamOverlay& streamOverlay = Tools::GetDebugOverlays(app).GetVoxelStreamOverlay();
        // Checks and the streamer start come before ResetState, so a failure keeps the old overlay.
        bool startedStream = false;
        double streamStartMs = 0.0;
        if (settings.streamWindow) {
            if (!settings.projectMode) {
                return "ERR source=stream needs mode=project (curl runs on source=scene)";
            }
            const Renderer::Voxel::VoxelChunkStreamer* running = streamOverlay.Streamer();
            if (running != nullptr && m_ownedStream != nullptr) {
                // Our own streamer from an earlier Enable: restart it when the window settings changed.
                const Renderer::Voxel::VoxelChunkStreamerSettings& rs = running->Settings();
                if (rs.voxelSize != settings.streamVoxelSize || rs.chunkVoxels != settings.streamChunkVoxels
                    || rs.loadRadius != settings.streamRadius || rs.sdfApronVoxels != StreamApron(settings)) {
                    running = nullptr;
                }
            }
            if (running != nullptr && running->Settings().selection != Renderer::Voxel::VoxelChunkSelection::Cube) {
                // The wind window is the radius cube around the camera chunk; a pair streamer never loads it.
                return "ERR voxel.stream runs with select=pair (voxel.stream off, or voxel.stream on select=cube sdf=4)";
            }
            if (running != nullptr && running->Settings().sdfApronVoxels == 0) {
                return "ERR voxel.stream runs without an SDF (voxel.stream off, or voxel.stream on sdf=4)";
            }
            if (running == nullptr) {
                if (app.GetViewCamera() == nullptr) {
                    return "ERR no view camera";
                }
                if (!(settings.streamVoxelSize > 0.0f) || settings.streamChunkVoxels < 4 || settings.streamRadius > 16
                    || settings.streamSdfApron == 0) {
                    return "ERR stream window needs voxel > 0, chunk >= 4, radius <= 16, sdf >= 1";
                }
                Renderer::Voxel::VoxelChunkStreamerSettings s;
                s.voxelSize = settings.streamVoxelSize;
                s.chunkVoxels = settings.streamChunkVoxels;
                s.loadRadius = settings.streamRadius;
                s.sdfApronVoxels = StreamApron(settings);
                s.maxJobsInFlight = STREAM_JOBS;
                // The window must exist around the camera even where there is no geometry (an empty
                // window carries the plain wind), so the anchor grid also covers a box around it.
                const float* cam = app.GetViewCameraProxy().cameraPosition;
                s.hasExtraBounds = true;
                s.extraBoundsMin[0] = cam[0] - STREAM_EXTRA_HALF_XZ;
                s.extraBoundsMin[1] = cam[1] - STREAM_EXTRA_BELOW;
                s.extraBoundsMin[2] = cam[2] - STREAM_EXTRA_HALF_XZ;
                s.extraBoundsMax[0] = cam[0] + STREAM_EXTRA_HALF_XZ;
                s.extraBoundsMax[1] = cam[1] + STREAM_EXTRA_ABOVE;
                s.extraBoundsMax[2] = cam[2] + STREAM_EXTRA_HALF_XZ;
                const auto begin = std::chrono::steady_clock::now();
                const std::string started = streamOverlay.Start(app, s);
                if (started.rfind("ERR", 0) == 0) {
                    return started;
                }
                streamOverlay.SetDrawBoxes(false);
                startedStream = true;
                streamStartMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
            }
        } else if (!vox.HasResult()) {
            return "ERR no voxel.scene result (run voxel.scene first, or use source=stream)";
        }
        ResetState();
        if (startedStream) {
            m_ownedStream = &streamOverlay;
        } else if (!settings.streamWindow && m_ownedStream != nullptr) {
            m_ownedStream->Stop();
            m_ownedStream = nullptr;
        }
        m_settings = settings;
        const Renderer::Voxel::VoxelChunkStreamer* streamer = settings.streamWindow ? streamOverlay.Streamer() : nullptr;
        float extent = 0.0f;
        if (streamer != nullptr) {
            // The dims arrive with the first window; only the voxel size is known now.
            const Renderer::Voxel::VoxelChunkStreamerSettings& ss = streamer->Settings();
            m_desc = Renderer::Voxel::VoxelGridDesc{};
            m_desc.voxelSize = streamer->AnchorDesc().voxelSize;
            extent = m_desc.voxelSize * static_cast<float>(ss.chunkVoxels * (2 * ss.loadRadius + 1));
        } else {
            m_desc = vox.Desc();
            extent = m_desc.voxelSize * static_cast<float>((std::max)({ m_desc.dimX, m_desc.dimY, m_desc.dimZ }));
        }
        float wind[3] = { settings.wind[0], settings.wind[1], settings.wind[2] };
        m_windSpeed = std::sqrt(Dot3(wind, wind));
        if (m_windSpeed <= 0.0f) {
            wind[0] = extent / 10.0f;
            wind[1] = 0.0f;
            wind[2] = 0.0f;
            m_windSpeed = wind[0];
        }
        for (int i = 0; i < 3; ++i) {
            m_settings.wind[i] = wind[i];
        }
        if (m_settings.turbulence < 0.0f) {
            m_settings.turbulence = settings.projectMode ? 0.0f : 0.3f;
        }

        const auto start = std::chrono::steady_clock::now();
        if (streamer == nullptr) {
            m_sceneGrid = std::make_unique<Renderer::Voxel::OccupancyBitGrid>(vox.Grid());
            m_field = std::make_unique<Renderer::Voxel::SignedDistanceGrid>();
            Renderer::Voxel::BuildSignedDistanceField(*m_sceneGrid, *m_field);
        }

        // Same field setup as `voxel.wind run`.
        Renderer::Voxel::SdfWindSettings curl;
        for (int i = 0; i < 3; ++i) {
            curl.wind[i] = wind[i];
        }
        curl.turbulence = m_settings.turbulence;
        curl.rampWidth = 4.0f * m_desc.voxelSize;
        if (streamer != nullptr) {
            // The window SDF is clamped to +-(A - 0.5) voxels; a wider ramp would never reach full speed.
            curl.rampWidth = (std::min)(4.0f, Renderer::Voxel::ChunkSdfLimit(streamer->Settings().sdfApronVoxels)) * m_desc.voxelSize;
        }
        curl.noiseScale = 16.0f * m_desc.voxelSize;
        m_gustSettings = curl;
        m_gustSettings.laminar = false;
        if (settings.projectMode) {
            for (int i = 0; i < 3; ++i) {
                m_projectSettings.wind[i] = wind[i];
            }
            m_projectSettings.projection.micSlabs = m_settings.micSlabs;
            m_projectSettings.projection.preconditioner = m_settings.preconditioner;
            if (streamer == nullptr) {
                if (m_settings.windBasis) {
                    m_basis = std::make_unique<Renderer::Voxel::ProjectedWindBasis>(*m_sceneGrid, m_projectSettings.projection);
                    m_basisBuildMs = m_basis->BuildMs();
                    m_projected = std::make_unique<Renderer::Voxel::ProjectedWindField>(*m_basis, *m_field, m_desc, wind);
                } else {
                    m_projected = std::make_unique<Renderer::Voxel::ProjectedWindField>(*m_sceneGrid, *m_field, m_desc, m_projectSettings);
                }
                BuildGusts();
            }
        } else {
            m_curl = std::make_unique<Renderer::Voxel::SdfWindField>(*m_field, m_desc, curl);
        }
        const double buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

        // One step of `voxel.wind run` at vps=2 bounds the per-frame step, so a hitch cannot tunnel through walls.
        m_maxStep = 2.0f * m_desc.voxelSize / m_windSpeed;
        m_time = 0.0f;
        m_lastDt = 0.0f;
        m_frames = 0;
        ++m_generation;
        ++m_session;
        m_enabled = true;
        m_enableSeconds = NowSeconds();
        if (streamer == nullptr) {
            ResetParticles();
        } else {
            // The first window is assembled once its chunks are loaded and projected on the JobSystem;
            // with a voxel.stream that already runs this may kick it right away.
            UpdateStreamWindow(app);
        }

        std::ostringstream out;
        out << "OK overlay=1 mode=" << (settings.projectMode ? "project" : "curl")
            << " source=" << (settings.streamWindow ? "stream" : "scene") << " count=" << m_settings.count
            << " wind=" << wind[0] << "," << wind[1] << "," << wind[2] << " turb=" << m_settings.turbulence
            << " speed=" << m_settings.timeScale << " occlude=" << (m_settings.occlude ? 1 : 0)
            << " dash=" << (m_settings.dashed ? 1 : 0) << " tracers=" << (m_settings.tracers ? 1 : 0) << " buildMs=" << buildMs;
        if (m_projected) {
            const Renderer::Voxel::PressureProjectionStats& ps = m_projected->Stats();
            out << " iters=" << ps.iterations << " converged=" << (ps.converged ? 1 : 0) << " slabs=" << ps.micSlabs
                << " precon=" << Renderer::Voxel::PressurePreconditionerName(ps.preconditioner) << " projMs=" << ps.solveMs << " preconMs=" << ps.preconditionerMs;
            if (m_basis) {
                // iters is the sum of the axis solves with a nonzero wind component; projMs is the composition.
                out << " basis=1 basisBuildMs=" << m_basisBuildMs;
            }
        }
        if (streamer != nullptr) {
            const Renderer::Voxel::VoxelChunkStreamerSettings& ss = streamer->Settings();
            out << " stream=" << (startedStream ? "started" : "shared") << " voxel=" << ss.voxelSize << " chunk=" << ss.chunkVoxels
                << " radius=" << ss.loadRadius << " sdf=" << ss.sdfApronVoxels << " streamStartMs=" << streamStartMs
                << " pending=" << (m_async.IsBusy() ? 1 : 0) << " (the field arrives in the background; see status)";
        }
        return out.str();
    }

    uint32_t WindFlowOverlay::StreamApron(const WindFlowOverlaySettings& settings)
    {
        // The apron may reach at most one neighbouring chunk on each side (as voxel.stream on).
        return (std::min)(settings.streamSdfApron, settings.streamChunkVoxels);
    }

    void WindFlowOverlay::ResetParticles()
    {
        m_particles.Reset(ActiveField(), m_settings.count, 1u, 40.0f * m_maxStep, 120.0f * m_maxStep, m_desc.voxelSize);
        // Per-frame steps are tiny; one trail entry per voxel of travel keeps streaks ~TRAIL_LENGTH voxels long.
        m_particles.SetTrailSpacing(m_desc.voxelSize);
    }

    void WindFlowOverlay::SetTracerCount(uint32_t count)
    {
        m_settings.count = count;
        if (HasField()) {
            ResetParticles();
        }
    }

    void WindFlowOverlay::DrawTracerControls()
    {
        static const char* const STYLES[] = { "Lines", "Dashed (heavier)" };
        int style = m_settings.dashed ? 1 : 0;
        ImGui::SetNextItemWidth(140.0f);
        if (UI::Combo("Tracer style", &style, STYLES, 2)) {
            SetDashed(style == 1);
        }
        ImGui::SameLine();
        static const char* const COUNTS[] = { "250", "500", "1000", "2000", "4000" };
        static const uint32_t COUNT_VALUES[] = { 250, 500, 1000, 2000, 4000 };
        int countIndex = -1;   // a CLI count= outside the list shows an empty preview
        for (int i = 0; i < 5; ++i) {
            if (COUNT_VALUES[i] == m_settings.count) {
                countIndex = i;
            }
        }
        ImGui::SetNextItemWidth(80.0f);
        if (UI::Combo("Tracers", &countIndex, COUNTS, 5) && countIndex >= 0) {
            SetTracerCount(COUNT_VALUES[countIndex]);
        }
        ImGui::SameLine();
        UI::Checkbox("Occlusion", &m_settings.occlude);
    }

    const Renderer::Voxel::OccupancyBitGrid* WindFlowOverlay::Occupancy() const
    {
        if (!HasField()) {
            return nullptr;
        }
        return m_streamWindow ? &m_streamWindow->occupancy : m_sceneGrid.get();
    }

    void WindFlowOverlay::BuildGusts()
    {
        m_gusted.reset();
        m_gustNoise.reset();
        if (!m_projected || m_settings.turbulence <= 0.0f) {
            return;
        }
        m_gustNoise = std::make_unique<Renderer::Voxel::SdfWindField>(ActiveSdf(), m_desc, m_gustSettings);
        m_gustNoise->SetTime(m_time);
        m_gusted = std::make_unique<Renderer::Voxel::GustedWindField>(*m_projected, *m_gustNoise);
    }

    void WindFlowOverlay::ReplaceProjectedField(std::unique_ptr<Renderer::Voxel::ProjectedWindField> field)
    {
        m_gusted.reset();
        m_gustNoise.reset();
        m_projected = std::move(field);
        BuildGusts();
        ++m_generation;
    }

    void WindFlowOverlay::InstallStreamWindow(Renderer::Voxel::ProjectedWindowField&& result)
    {
        // Gusts reference the old field and SDF, so they go first; the field goes before its window.
        m_gusted.reset();
        m_gustNoise.reset();
        m_projected = std::move(result.field);
        m_streamWindow = std::move(result.window);
        m_basis = std::move(result.basis);
        if (m_basis) {
            m_basisBuildMs = m_basis->BuildMs();
        }
        m_desc = m_streamWindow->desc;
        for (int a = 0; a < 3; ++a) {
            m_streamCentre[a] = result.centreChunk[a];
        }
        m_streamWarmCells = result.warmCells;
        m_streamProjectMs = result.projectMs;
        // SetWind ran while the job was in flight: compose the current wind, or re-project once more.
        const float* wind = m_projectSettings.wind;
        if (wind[0] != m_jobWind[0] || wind[1] != m_jobWind[1] || wind[2] != m_jobWind[2]) {
            if (m_basis) {
                m_projected = std::make_unique<Renderer::Voxel::ProjectedWindField>(*m_basis, m_streamWindow->sdf, m_desc, wind);
            } else {
                m_reprojectPending = true;
            }
        }
        BuildGusts();
        ++m_generation;
    }

    void WindFlowOverlay::UpdateStreamWindow(ApplicationCore& app)
    {
        Renderer::Voxel::ProjectedWindowField result;
        if (m_async.TryTake(result)) {
            const bool first = !m_projected;
            InstallStreamWindow(std::move(result));
            if (first) {
                ResetParticles();
                m_firstFieldMs = (NowSeconds() - m_enableSeconds) * 1000.0;
            } else {
                ++m_streamRebuilds;
            }
            return;
        }
        const Renderer::Voxel::VoxelChunkStreamer* streamer = Tools::GetDebugOverlays(app).GetVoxelStreamOverlay().Streamer();
        if (m_async.IsBusy() || streamer == nullptr) {
            return;
        }
        int32_t centre[3] = { 0, 0, 0 };
        streamer->WorldToChunk(app.GetViewCameraProxy().cameraPosition, centre);
        if (m_projected && !m_reprojectPending && centre[0] == m_streamCentre[0] && centre[1] == m_streamCentre[1]
            && centre[2] == m_streamCentre[2]) {
            m_streamMissing = 0;
            return;
        }
        // Chunks still loading make the assembly fail; it is retried next frame.
        auto window = std::make_unique<Renderer::Voxel::StreamedVoxelWindow>();
        uint32_t missing = 0;
        std::string error;
        const auto begin = std::chrono::steady_clock::now();
        if (!Renderer::Voxel::AssembleStreamedVoxelWindow(*streamer, centre, streamer->Settings().loadRadius, *window, missing, error)) {
            m_streamMissing = missing;
            return;
        }
        m_streamMissing = 0;
        std::vector<float> warm;
        uint64_t warmCells = 0;
        Renderer::Voxel::WindowBasisRequest basisRequest;
        basisRequest.build = m_settings.windBasis;
        if (m_projected && m_streamWindow) {
            if (basisRequest.build && m_basis) {
                // Each axis solve starts from the same axis of the previous window's basis.
                for (int a = 0; a < 3; ++a) {
                    warmCells = Renderer::Voxel::ShiftWindowPressure(m_basis->AxisPressure(a), m_streamWindow->region, window->region,
                                                                   basisRequest.warm[a]);
                }
            } else if (!basisRequest.build) {
                warmCells = Renderer::Voxel::ShiftWindowPressure(m_projected->Pressure(), m_streamWindow->region, window->region, warm);
            }
        }
        m_streamAssembleMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        for (int a = 0; a < 3; ++a) {
            m_jobWind[a] = m_projectSettings.wind[a];
        }
        if (m_async.Kick(std::move(window), centre, m_projectSettings, std::move(warm), warmCells, std::move(basisRequest))) {
            m_reprojectPending = false;
        }
    }

    void WindFlowOverlay::Disable()
    {
        ResetState();
        if (m_ownedStream != nullptr) {
            m_ownedStream->Stop();
            m_ownedStream = nullptr;
        }
    }

    std::string WindFlowOverlay::SetWind(const float wind[3])
    {
        if (!m_enabled) {
            return "ERR overlay is off";
        }
        if (!m_settings.projectMode) {
            return "ERR curl mode: use voxel.wind.overlay on wind=x,y,z";
        }
        const float speed = std::sqrt(Dot3(wind, wind));
        if (!(speed > 0.0f)) {
            return "ERR wind must be nonzero";
        }
        for (int a = 0; a < 3; ++a) {
            m_settings.wind[a] = wind[a];
            m_projectSettings.wind[a] = wind[a];
            m_gustSettings.wind[a] = wind[a];
        }
        m_windSpeed = speed;
        if (m_desc.voxelSize > 0.0f) {
            m_maxStep = 2.0f * m_desc.voxelSize / m_windSpeed;
        }
        ++m_windChanges;

        std::ostringstream out;
        out << "OK wind=" << wind[0] << "," << wind[1] << "," << wind[2];
        if (!m_projected) {
            // The first field is still being projected; InstallStreamWindow sees the new wind.
            m_lastWindChange = "async";
            m_lastWindChangeMs = 0.0;
            m_lastWindChangeIters = 0;
            out << " change=async pending=1 (first field not ready)";
            return out.str();
        }
        if (m_basis) {
            const auto start = std::chrono::steady_clock::now();
            ReplaceProjectedField(std::make_unique<Renderer::Voxel::ProjectedWindField>(*m_basis, ActiveSdf(), m_desc, wind));
            m_lastWindChange = "compose";
            m_lastWindChangeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            m_lastWindChangeIters = 0;
            out << " change=compose pcgIters=0 composeMs=" << m_projected->Stats().solveMs << " totalMs=" << m_lastWindChangeMs;
            return out.str();
        }
        if (m_sceneGrid) {
            const auto start = std::chrono::steady_clock::now();
            ReplaceProjectedField(std::make_unique<Renderer::Voxel::ProjectedWindField>(*m_sceneGrid, *m_field, m_desc,
                                                                                       m_projectSettings, &m_projected->Pressure()));
            m_lastWindChange = "solve";
            m_lastWindChangeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            m_lastWindChangeIters = m_projected->Stats().iterations;
            out << " change=solve pcgIters=" << m_lastWindChangeIters << " converged=" << (m_projected->Stats().converged ? 1 : 0)
                << " solveMs=" << m_lastWindChangeMs;
            return out.str();
        }
        // source=stream without the basis: Draw re-projects the current window in the background.
        m_reprojectPending = true;
        m_lastWindChange = "async";
        m_lastWindChangeMs = 0.0;
        m_lastWindChangeIters = 0;
        out << " change=async pending=1 (the current window is re-projected; see status)";
        return out.str();
    }

    void WindFlowOverlay::ResetState()
    {
        if (m_enabled) {
            ++m_generation;
            ++m_session;
        }
        m_enabled = false;
        m_lastDt = 0.0f;
        m_async.Cancel();
        m_gusted.reset();
        m_gustNoise.reset();
        m_projected.reset();
        m_basis.reset();
        m_basisBuildMs = 0.0;
        m_reprojectPending = false;
        m_windChanges = 0;
        m_lastWindChange = "none";
        m_lastWindChangeMs = 0.0;
        m_lastWindChangeIters = 0;
        m_curl.reset();
        m_field.reset();
        m_sceneGrid.reset();
        m_streamWindow.reset();
        m_streamMissing = 0;
        m_streamWarmCells = 0;
        m_streamRebuilds = 0;
        m_streamAssembleMs = 0.0;
        m_streamProjectMs = 0.0;
        m_firstFieldMs = -1.0;
        m_particles = Renderer::Voxel::WindParticleSystem();
    }

    std::string WindFlowOverlay::Status() const
    {
        std::ostringstream out;
        out << "OK overlay=" << (m_enabled ? 1 : 0);
        if (m_enabled) {
            out << " mode=" << (m_settings.projectMode ? "project" : "curl") << " source=" << (m_settings.streamWindow ? "stream" : "scene")
                << " ready=" << (HasField() ? 1 : 0) << " count=" << m_particles.Count()
                << " frames=" << m_frames << " simTime=" << m_time << " visible=" << m_lastVisible
                << " stepMs=" << m_lastStepMs << " drawMs=" << m_lastDrawMs << " vertices=" << m_lastVertices;
            if (m_settings.streamWindow) {
                out << " ownStream=" << (m_ownedStream != nullptr ? 1 : 0) << " firstFieldMs=" << m_firstFieldMs
                    << " rebuilds=" << m_streamRebuilds << " pending=" << (m_async.IsBusy() ? 1 : 0)
                    << " missing=" << m_streamMissing << " assembleMs=" << m_streamAssembleMs << " projectMs=" << m_streamProjectMs;
            }
            if (m_streamWindow && m_projected) {
                const Renderer::Voxel::PressureProjectionStats& ps = m_projected->Stats();
                out << " centre=" << m_streamCentre[0] << "," << m_streamCentre[1] << "," << m_streamCentre[2]
                    << " dims=" << m_desc.dimX << "," << m_desc.dimY << "," << m_desc.dimZ << " iters=" << ps.iterations
                    << " converged=" << (ps.converged ? 1 : 0) << " precon=" << Renderer::Voxel::PressurePreconditionerName(ps.preconditioner)
                    << " solveMs=" << ps.solveMs << " solid=" << ps.solidCells << " warmCells=" << m_streamWarmCells;
            }
            if (m_settings.projectMode) {
                // solveMs above is the composition when basis=1 (iters = sum of the axis solves used).
                out << " wind=" << m_settings.wind[0] << "," << m_settings.wind[1] << "," << m_settings.wind[2]
                    << " basis=" << (m_basis ? 1 : 0) << " basisBuildMs=" << m_basisBuildMs << " windChanges=" << m_windChanges
                    << " lastWindChange=" << m_lastWindChange << " lastWindChangeMs=" << m_lastWindChangeMs
                    << " lastWindChangeIters=" << m_lastWindChangeIters << " reprojectPending=" << (m_reprojectPending ? 1 : 0);
            }
        }
        return out.str();
    }

    const Renderer::Voxel::SignedDistanceGrid& WindFlowOverlay::ActiveSdf() const
    {
        return m_streamWindow ? m_streamWindow->sdf : *m_field;
    }

    const Renderer::Voxel::IWindVelocityField& WindFlowOverlay::ActiveField() const
    {
        if (m_gusted) {
            return *m_gusted;
        }
        if (m_projected) {
            return *m_projected;
        }
        return *m_curl;
    }

    const Renderer::Voxel::IWindVelocityField& WindFlowOverlay::SteppingField() const
    {
        if (!m_dynamicWind) {
            return ActiveField();
        }
        m_augmented.Set(&ActiveField(), m_dynamicWind);
        return m_augmented;
    }

    void WindFlowOverlay::Draw(ApplicationCore& app)
    {
        if (!m_enabled) {
            return;
        }
        const EngineViewport view = app.GetActiveView();
        Camera* camera = view.camera;
        const ImVec2 viewPos(view.x, view.y);
        const ImVec2 viewSize(view.width, view.height);
        if (!camera || viewSize.x <= 0.0f || viewSize.y <= 0.0f) {
            return;
        }

        if (m_settings.streamWindow) {
            UpdateStreamWindow(app);
        }
        if (!HasField()) {
            m_lastDt = 0.0f;
            return;
        }
        const auto stepStart = std::chrono::steady_clock::now();
        const float dt = (std::min)(ImGui::GetIO().DeltaTime * m_settings.timeScale, m_maxStep);
        if (dt > 0.0f) {
            m_time += dt;
            if (m_gustNoise) {
                m_gustNoise->SetTime(m_time);
            } else if (m_curl) {
                m_curl->SetTime(m_time);
            }
            if (m_settings.tracers) {
                m_particles.Step(SteppingField(), dt);
            }
        }
        m_lastDt = (std::max)(dt, 0.0f);
        const auto drawStart = std::chrono::steady_clock::now();

        const Renderer::RenderCameraProxy proxy = camera->BuildRenderCameraProxy(viewSize.x, viewSize.y);
        if (!m_settings.tracers) {
            m_lastVisible = 0;
            m_lastVertices = 0;
            m_lastStepMs = std::chrono::duration<double, std::milli>(drawStart - stepStart).count();
            m_lastDrawMs = 0.0;
            ++m_frames;
            return;
        }
        // Projection and the occlusion rays (the expensive part) run in parallel; ImGui only takes
        // draw calls from one thread, so the lines are emitted afterwards in particle order.
        constexpr uint32_t trailLength = Renderer::Voxel::WindParticleSystem::TRAIL_LENGTH;
        const uint32_t count = m_particles.Count();
        m_screenXy.resize(static_cast<size_t>(count) * trailLength * 2);
        m_screenPoints.assign(count, 0);
        Common::JobSystem::ParallelFor((count + PROJECT_CHUNK - 1) / PROJECT_CHUNK, [&](uint32_t chunk) {
            const uint32_t begin = chunk * PROJECT_CHUNK;
            const uint32_t chunkEnd = (std::min)(begin + PROJECT_CHUNK, count);
            for (uint32_t i = begin; i < chunkEnd; ++i) {
                const uint32_t trailCount = m_particles.TrailCount(i);
                if (trailCount < 2) {
                    continue;
                }
                float* xy = &m_screenXy[static_cast<size_t>(i) * trailLength * 2];
                const float* head = m_particles.TrailPosition(i, 0);
                ImVec2 a;
                if (!ProjectToOverlay(proxy, viewPos, viewSize, head, a)) {
                    continue;
                }
                if (m_settings.occlude && IsOccludedBySdf(ActiveSdf(), m_desc, proxy.cameraPosition, head)) {
                    continue;
                }
                xy[0] = a.x;
                xy[1] = a.y;
                uint32_t points = 1;
                for (; points < trailCount; ++points) {
                    ImVec2 b;
                    if (!ProjectToOverlay(proxy, viewPos, viewSize, m_particles.TrailPosition(i, points), b)) {
                        break;
                    }
                    xy[points * 2] = b.x;
                    xy[points * 2 + 1] = b.y;
                }
                m_screenPoints[i] = static_cast<uint8_t>(points);
            }
        });

        ImDrawList* drawList = ImGui::GetBackgroundDrawList();
        const int vertexStart = drawList->VtxBuffer.Size;
        uint32_t visible = 0;
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t points = m_screenPoints[i];
            if (points == 0) {
                continue;
            }
            ++visible;
            const float* xy = &m_screenXy[static_cast<size_t>(i) * trailLength * 2];
            float rgb[3];
            SpeedColor(m_particles.Speed(i), m_windSpeed, rgb);
            // Screen-space distance from the head; the dash pattern is anchored to the particle, so it moves with it.
            float arcLength = 0.0f;
            ImVec2 a(xy[0], xy[1]);
            for (uint32_t k = 0; k + 1 < points; ++k) {
                const ImVec2 b(xy[(k + 1) * 2], xy[(k + 1) * 2 + 1]);
                const float alpha = 1.0f - (static_cast<float>(k) / static_cast<float>(trailLength)) * MAX_TRAIL_FADE;
                const ImU32 color = IM_COL32(static_cast<int>(rgb[0]), static_cast<int>(rgb[1]), static_cast<int>(rgb[2]),
                                             static_cast<int>(alpha * 255.0f));
                if (m_settings.dashed) {
                    arcLength = AddDashedLine(drawList, a, b, arcLength, color);
                } else {
                    drawList->AddLine(a, b, color, LINE_THICKNESS);
                }
                a = b;
            }
        }
        m_lastVertices = static_cast<uint32_t>(drawList->VtxBuffer.Size - vertexStart);
        const auto end = std::chrono::steady_clock::now();
        m_lastVisible = visible;
        m_lastStepMs = std::chrono::duration<double, std::milli>(drawStart - stepStart).count();
        m_lastDrawMs = std::chrono::duration<double, std::milli>(end - drawStart).count();
        ++m_frames;
    }
}
