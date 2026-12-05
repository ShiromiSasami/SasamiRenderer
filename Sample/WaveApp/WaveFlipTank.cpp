#include "WaveFlipTank.h"

#include "imgui.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/UI/UIButton.h"
#include "Application/UI/UIParts.h"
#include "UI/UIText.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include "Application/RenderTypes/Ocean.h"

namespace SasamiEngine::Sample::Wave
{
    using namespace Application::Ocean;
    namespace
    {
        double NowMs()
        {
            using Clock = std::chrono::steady_clock;
            return std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count();
        }

        constexpr float kFlipMaxFrameDt = 1.0f / 30.0f;   // a slow frame does not make the tank take a huge step
        constexpr uint32_t COUNT_LIMIT = 1u << 24;          // counts that had no upper bound: the largest ToCount accepts

        // Two rocks on the slope in front of the beach (foam b-rock). A breaks the surface by 0.8 m, B by 0.4 m.
        std::vector<FlipRock> MakeDefaultRocks()
        {
            FlipRock a;
            a.center[0] = 10.0f; a.center[1] = -2.0f; a.center[2] = 0.0f;
            a.radius[0] = 1.5f; a.radius[1] = 2.8f; a.radius[2] = 2.0f;
            FlipRock b;
            b.center[0] = 6.0f; b.center[1] = -3.0f; b.center[2] = -3.5f;
            b.radius[0] = 1.2f; b.radius[1] = 3.4f; b.radius[2] = 1.2f;
            return { a, b };
        }

        // The default tank: the FlipWaterSettings grid (x -12..20, the beach waterline near x = 18) with a
        // piston paddle on the x = -12 wall pushing waves up the slope.
        FlipWaterSettings MakeFlipSettings()
        {
            FlipWaterSettings settings;
            settings.paddleAmplitude = 0.8f;
            settings.paddlePeriod = 3.5f;
            settings.rocks = MakeDefaultRocks();
            return settings;
        }
    }

    void WaveFlipTank::Init(SeaBedHeightFunction seaBed)
    {
        m_seaBed = seaBed;
        m_settings = MakeFlipSettings();
        m_diffuseMesh.Configure();
        m_diffuseMesh.Update(m_solver, m_diffuse);
    }

    void WaveFlipTank::Reset()
    {
        m_solver.Reset(m_settings, m_seaBed);
        m_surface.Configure(m_solver, kWaterColor);
        m_diffuse.Reset();
        m_resetPending = false;
    }

    void WaveFlipTank::ResetIfPending()
    {
        if (m_resetPending) {
            Reset();
        }
    }

    // Stage 5a: the Gerstner sea outside the tank drives its wave maker. A Gerstner point is a
    // Lagrangian water particle (Finch 2004 eq.9), so the time derivative of its displaced x is the
    // surface orbital velocity; it is averaged over the inlet columns and decays with depth as
    // exp(k y) (Airy deep water), k the amplitude-weighted mean wavenumber. Swell heading away from
    // +x pulls the wall back as well, so the piston follows the sea instead of a fixed cosine.
    void WaveFlipTank::Step(const GerstnerWaveSet& waves, float time, float deltaTime)
    {
        const double start = NowMs();
        if (m_settings.paddleExternal) {
            const FlipWaterSettings& s = m_solver.Settings();
            const float x = s.origin[0];
            constexpr float kEps = 1.0e-3f;
            double sum = 0.0;
            for (uint32_t k = 0; k < s.nz; ++k) {
                const float z = s.origin[2] + (static_cast<float>(k) + 0.5f) * s.cellSize;
                const GerstnerSample a = waves.Evaluate(x, z, time + kEps, 1.0f);
                const GerstnerSample b = waves.Evaluate(x, z, time - kEps, 1.0f);
                sum += (a.position[0] - b.position[0]) / (2.0f * kEps);
            }
            float weighted = 0.0f;
            float amplitude = 0.0f;
            for (const GerstnerWave& wave : waves.Waves()) {
                if (wave.wavelength > 0.0f) {
                    weighted += wave.amplitude * (2.0f * 3.14159265f / wave.wavelength);
                    amplitude += wave.amplitude;
                }
            }
            m_oceanDecay = amplitude > 0.0f ? weighted / amplitude : 0.0f;
            const float u = s.nz > 0 ? static_cast<float>(sum / s.nz) : 0.0f;
            m_solver.SetPaddleDrive(m_oceanGain * u, m_oceanDecay);
        }
        const float flipDt = (std::min)(deltaTime, kFlipMaxFrameDt);
        m_solver.Step(flipDt);
        m_surface.Update(m_solver);
        m_stepMs = static_cast<float>(NowMs() - start);
        m_diffuse.Step(m_solver, flipDt);
    }

    void WaveFlipTank::UpdateDiffuseMesh()
    {
        const double start = NowMs();
        m_diffuseMesh.Update(m_solver, m_diffuse);
        m_diffuseMeshMs = static_cast<float>(NowMs() - start);
    }

    std::string WaveFlipTank::ApplySettings(const std::vector<std::string>& args, size_t first, bool& changed,
                                            bool& rocksChanged)
    {
        // rock rebuilds the drawn rocks, so it is applied only after every key parsed.
        std::optional<bool> rockOn;
        for (size_t i = first; i < args.size(); ++i) {
            std::string key = args[i];
            std::string value;
            const size_t eq = key.find('=');
            if (eq != std::string::npos) {
                value = key.substr(eq + 1);
                key = key.substr(0, eq);
            } else if (i + 1 < args.size()) {
                value = args[++i];
            } else {
                return "ERR expected key=value, got " + key;
            }
            const std::optional<float> parsed = Application::Debug::ParseFiniteFloat(value);
            if (!parsed) {
                return "ERR bad " + key;
            }
            const float f = *parsed;
            if (key == "tall") {
                m_settings.tallCells = f != 0.0f;
            } else if (key == "quad") {
                m_settings.quadtree = f != 0.0f;
            } else if (key == "leaf") {
                if (!Application::Debug::ToCount(f, 0u, 6u, m_settings.sizing.maxLog2)) {
                    return "ERR bad " + key;
                }
            } else if (key == "vel") {
                m_settings.sizing.velocityThreshold = (std::max)(f, 0.0f);
            } else if (key == "curv") {
                m_settings.sizing.curvatureThreshold = (std::max)(f, 0.0f);
            } else if (key == "band") {
                if (!Application::Debug::ToCount(f, 1u, COUNT_LIMIT, m_settings.bandCells)) {
                    return "ERR bad " + key;
                }
            } else if (key == "aol") {
                m_settings.opticalLayers.enabled = f != 0.0f;
            } else if (key == "aola") {
                m_settings.opticalLayers.scale = (std::max)(f, 0.0f);
            } else if (key == "aolref") {
                m_settings.opticalLayers.referenceSpeed = (std::max)(f, 1e-3f);
            } else if (key == "aolmin") {
                if (!Application::Debug::ToCount(f, 1u, COUNT_LIMIT, m_settings.opticalLayers.minCells)) {
                    return "ERR bad " + key;
                }
            } else if (key == "aolmax") {
                if (!Application::Debug::ToCount(f, 1u, COUNT_LIMIT, m_settings.opticalLayers.maxCells)) {
                    return "ERR bad " + key;
                }
            } else if (key == "smooth") {
                if (!Application::Debug::ToCount(f, 0u, 8u, m_settings.opticalLayers.smoothIterations)) {
                    return "ERR bad " + key;
                }
            } else if (key == "paddle") {
                m_settings.paddleAmplitude = (std::max)(f, 0.0f);
            } else if (key == "period") {
                m_settings.paddlePeriod = (std::max)(f, 0.2f);
            } else if (key == "ocean") {
                m_settings.paddleExternal = f != 0.0f;
            } else if (key == "gain") {
                m_oceanGain = (std::max)(f, 0.0f);
            } else if (key == "ppa") {
                if (!Application::Debug::ToCount(f, 1u, 3u, m_settings.particlesPerAxis)) {
                    return "ERR bad " + key;
                }
            } else if (key == "flip") {
                m_settings.flipRatio = std::clamp(f, 0.0f, 1.0f);
            } else if (key == "parallel") {
                m_settings.parallel = f != 0.0f;
            } else if (key == "rock") {
                rockOn = f != 0.0f;
            } else {
                return "ERR unknown key " + key;
            }
            changed = true;
        }
        if (rockOn) {
            m_settings.rocks = *rockOn ? MakeDefaultRocks() : std::vector<FlipRock>{};
            rocksChanged = true;
        }
        return "";
    }

    std::string WaveFlipTank::StatusLine(bool flipMode, float pushMs, size_t waterMeshIndex, uint32_t fullPushes) const
    {
        const FlipWaterStats& st = m_solver.Stats();
        const FlipWaterSettings& s = m_solver.Settings();
        char buf[1280];
        std::snprintf(buf, sizeof(buf),
            "OK flip=%d t=%.2f grid=%ux%ux%u h=%.2f particles=%u fluid=%u unknowns=%u tall=%d tallColumns=%u "
            "quad=%d leaves=%u fineColumns=%u marked=%u maxDivCoarse=%.2e merged=%u substeps=%u iters=%u residual=%.2e converged=%d maxDiv=%.2e maxDivTall=%.2e maxSpeed=%.2f "
            "aol=%d band=%u..%u mean=%.2f aolI=%.3f "
            "surface=%.2f..%.2f paddle=%.2f/%.2f ocean=%d gain=%.2f paddleU=%.3f decayK=%.3f p2gMs=%.2f solveMs=%.2f g2pMs=%.2f stepMs=%.2f flipMs=%.2f "
            "rocks=%u pushMs=%.2f wetVerts=%u meshIndex=%d fullPushes=%u fps=%.1f",
            flipMode ? 1 : 0, st.time, s.nx, s.ny, s.nz, s.cellSize, st.particles, st.fluidCells, st.unknowns,
            s.tallCells ? 1 : 0, st.tallColumns,
            s.quadtree ? 1 : 0, st.quadLeaves, st.quadFineColumns, st.quadMarked, st.maxDivergenceCoarse, st.mergedCells, st.substeps, st.iterations, st.residual,
            st.converged ? 1 : 0, st.maxDivergence, st.maxDivergenceTall, st.maxSpeed,
            s.opticalLayers.enabled ? 1 : 0, st.opticalMinBand, st.opticalMaxBand, st.opticalMeanBand, st.opticalMaxIndicator,
            st.surfaceMin, st.surfaceMax,
            s.paddleAmplitude, s.paddlePeriod, s.paddleExternal ? 1 : 0, m_oceanGain, m_solver.PaddleDriveVelocity(),
            m_oceanDecay, st.p2gMs, st.solveMs, st.g2pMs, st.stepMs, m_stepMs, static_cast<uint32_t>(s.rocks.size()), pushMs,
            m_surface.WetVertices(), waterMeshIndex == SIZE_MAX ? -1 : static_cast<int>(waterMeshIndex),
            fullPushes, ImGui::GetIO().Framerate);
        return buf;
    }

    std::string WaveFlipTank::DiffuseStatusLine(float meshPushMs, size_t meshIndex) const
    {
        const FlipDiffuseSettings& c = m_diffuse.Settings();
        const FlipDiffuseStats& st = m_diffuse.Stats();
        char buf[768];
        std::snprintf(buf, sizeof(buf),
            "OK diffuse=%d count=%u spray=%u foam=%u bubble=%u spawned=%u removed=%u surface=%u "
            "maxTa=%.3f maxWc=%.3f maxEk=%.3f dta=%.2f..%.2f dwc=%.2f..%.2f dek=%.2f..%.2f kta=%.1f kwc=%.1f "
            "life=%.1f..%.1f buoy=%.2f drag=%.2f max=%u diffMs=%.2f drawn=%u visible=%u size=%.2f meshMs=%.2f meshPushMs=%.2f meshIndex=%d",
            c.enabled ? 1 : 0, m_diffuse.Count(), st.spray, st.foam, st.bubble, st.spawned, st.removed,
            st.surfaceParticles, st.maxTrappedAir, st.maxCurvature, st.maxEnergy, c.trappedAirMin, c.trappedAirMax,
            c.waveCrestMin, c.waveCrestMax, c.energyMin, c.energyMax, c.trappedAirRate, c.waveCrestRate,
            c.lifetimeMin, c.lifetimeMax, c.buoyancy, c.drag, c.maxParticles, st.stepMs,
            m_diffuseMesh.Drawn(), m_diffuseMesh.Visible(), m_diffuseMesh.SizeScale(), m_diffuseMeshMs, meshPushMs,
            meshIndex == SIZE_MAX ? -1 : static_cast<int>(meshIndex));
        return buf;
    }

    std::string WaveFlipTank::DiffuseCommand(const std::vector<std::string>& args, float meshPushMs, size_t meshIndex)
    {
        const std::string sub = args.empty() ? "status" : args[0];
        if (sub == "status") {
            return DiffuseStatusLine(meshPushMs, meshIndex);
        }
        if (sub == "reset") {
            m_diffuse.Reset();
            return DiffuseStatusLine(meshPushMs, meshIndex);
        }
        FlipDiffuseSettings& c = m_diffuse.MutableSettings();
        for (const std::string& arg : args) {
            const size_t eq = arg.find('=');
            if (eq == std::string::npos) {
                return "ERR expected key=value, got " + arg;
            }
            const std::string key = arg.substr(0, eq);
            const std::optional<float> parsed = Application::Debug::ParseFiniteFloat(arg.substr(eq + 1));
            if (!parsed) {
                return "ERR bad " + key;
            }
            const float f = *parsed;
            if (key == "on") {
                c.enabled = f != 0.0f;
            } else if (key == "dta") {
                c.trappedAirMin = (std::max)(f, 0.0f);
            } else if (key == "dtamax") {
                c.trappedAirMax = (std::max)(f, 0.0f);
            } else if (key == "dwc") {
                c.waveCrestMin = (std::max)(f, 0.0f);
            } else if (key == "dwcmax") {
                c.waveCrestMax = (std::max)(f, 0.0f);
            } else if (key == "dek") {
                c.energyMin = (std::max)(f, 0.0f);
            } else if (key == "dekmax") {
                c.energyMax = (std::max)(f, 0.0f);
            } else if (key == "kta") {
                c.trappedAirRate = (std::max)(f, 0.0f);
            } else if (key == "kwc") {
                c.waveCrestRate = (std::max)(f, 0.0f);
            } else if (key == "max") {
                if (!Application::Debug::ToCount(f, 0u, COUNT_LIMIT, c.maxParticles)) {
                    return "ERR bad " + key;
                }
            } else if (key == "life") {
                c.lifetimeMin = (std::max)(f, 0.0f);
            } else if (key == "lifemax") {
                c.lifetimeMax = (std::max)(f, 0.0f);
            } else if (key == "buoy") {
                c.buoyancy = f;
            } else if (key == "drag") {
                c.drag = std::clamp(f, 0.0f, 1.0f);
            } else if (key == "size") {
                m_diffuseMesh.SetSizeScale(std::clamp(f, 0.1f, 10.0f));
            } else {
                return "ERR unknown key " + key;
            }
        }
        return DiffuseStatusLine(meshPushMs, meshIndex);
    }

    void WaveFlipTank::DrawUi(float pushMs, bool& paused)
    {
        const FlipWaterStats& st = m_solver.Stats();
        UI::Text("FPS: %.1f  step %.2f ms (solve %.2f)  push %.2f ms", ImGui::GetIO().Framerate, m_stepMs,
            st.solveMs, pushMs);
        UI::Text("particles %u  unknowns %u  iters %u  substeps %u", st.particles, st.unknowns, st.iterations,
            st.substeps);
        UI::Text("tall columns %u  merged cells %u  max |div| %.1e", st.tallColumns, st.mergedCells,
            st.maxDivergence);
        if (m_settings.quadtree) {
            UI::Text("quad leaves %u  fine columns %u  marked %u  coarse |div| %.1e", st.quadLeaves,
                st.quadFineColumns, st.quadMarked, st.maxDivergenceCoarse);
        }
        if (m_settings.opticalLayers.enabled) {
            UI::Text("optical band %u..%u  mean %.2f  max I %.3f", st.opticalMinBand, st.opticalMaxBand,
                st.opticalMeanBand, st.opticalMaxIndicator);
        }
        UI::Checkbox("Pause", &paused);
        m_resetPending |= UI::Checkbox("Tall cells", &m_settings.tallCells);
        ImGui::SameLine();
        m_resetPending |= UI::Checkbox("Quadtree columns", &m_settings.quadtree);
        ImGui::SameLine();
        m_resetPending |= UI::Checkbox("Optical layers", &m_settings.opticalLayers.enabled);
        m_resetPending |= UI::SliderFloat("Paddle (m/s)", &m_settings.paddleAmplitude, 0.0f, 2.0f);
        m_resetPending |= UI::SliderFloat("Paddle period (s)", &m_settings.paddlePeriod, 1.0f, 8.0f);
        m_resetPending |= UI::Checkbox("Ocean drives paddle", &m_settings.paddleExternal);
        if (m_settings.paddleExternal) {
            ImGui::SameLine();
            UI::SliderFloat("Gain", &m_oceanGain, 0.0f, 3.0f);
            UI::Text("paddle u %.2f m/s  decay k %.3f /m", m_solver.PaddleDriveVelocity(), m_oceanDecay);
        }
        if (UI::Button("Reset tank")) {
            m_resetPending = true;
        }
        UI::Checkbox("Spray/foam/bubbles (Ihmsen 2012)", &m_diffuse.MutableSettings().enabled);
        {
            const FlipDiffuseStats& ds = m_diffuse.Stats();
            UI::Text("diffuse %u: spray %u foam %u bubble %u  +%u -%u  %.2f ms", m_diffuse.Count(), ds.spray,
                ds.foam, ds.bubble, ds.spawned, ds.removed, ds.stepMs);
        }
        UI::TextDisabled("CPU FLIP, height-field surface. Diffuse particles are simulated, not drawn yet. Changes reset the tank.");
    }
}
