#include "Application/Debug/WindEffectsOverlay.h"
#include "Application/Tools/AppTools.h"
#include "Application/Debug/DebugOverlays.h"
#include "Application/Viewport/EngineViewport.h"

#include "Application/ApplicationCore.h"
#include "Application/Debug/WindFlowOverlay.h"
#include "Application/Debug/WindOverlayProjection.h"
#include "Application/Object/Camera.h"
#include "Renderer/Voxel/FlameColor.h"
#include "Renderer/Voxel/SceneVoxelization.h"
#include "Renderer/Voxel/SdfSphereTracer.h"
#include "Renderer/Voxel/SignedDistanceGrid.h"
#include "Renderer/Voxel/WindFireReach.h"
#include "UI/UIButton.h"
#include "UI/UIText.h"
#include "imgui.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <sstream>
#include <vector>
#include "Application/UI/UIParts.h"

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        using Renderer::Voxel::WindDrivenParticles;
        using Renderer::Voxel::WindDrivenParticleSettings;
        using Renderer::Voxel::WindParticleKind;

        constexpr float SMOKE_MAX_ALPHA = 0.35f;
        constexpr float MIN_PETAL_SIZE = 0.08f;
        constexpr uint32_t FLAME_MAX_PARTICLES = 6000;
        constexpr uint32_t EMBER_MAX_PARTICLES = 800;
        constexpr float FLAMES_PER_CELL_PER_SECOND = 12.0f;
        constexpr float EMBERS_PER_CELL_PER_SECOND = 0.4f;

        // Set at the start of Draw, read by the draw helpers.
        WindEffectsFrameView g_view;

        uint32_t g_fireRng = 2463534242u;

        uint32_t NextRandom()
        {
            g_fireRng ^= g_fireRng << 13;
            g_fireRng ^= g_fireRng >> 17;
            g_fireRng ^= g_fireRng << 5;
            return g_fireRng;
        }

        const char* EffectName(WindEffect effect)
        {
            switch (effect) {
            case WindEffect::Smoke: return "smoke";
            case WindEffect::Fire: return "fire";
            default: return "petals";
            }
        }

        bool Occluded(const float point[3])
        {
            return g_view.sdf && IsOccludedBySdf(*g_view.sdf, g_view.desc, g_view.proxy.cameraPosition, point);
        }

        ImU32 Color(float r, float g, float b, float alpha)
        {
            return IM_COL32(static_cast<int>(r), static_cast<int>(g), static_cast<int>(b),
                            static_cast<int>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f));
        }

        // Projects a world point; radiusWorld becomes a pixel radius clamped to [minPx, maxPx].
        bool ProjectDisc(const float point[3], float radiusWorld, float minPx, float maxPx, ImVec2& center, float& radiusPx)
        {
            float depth = 0.0f;
            if (!ProjectToOverlay(g_view.proxy, g_view.origin, g_view.size, point, center, &depth)) {
                return false;
            }
            radiusPx = std::clamp(radiusWorld * OverlayPixelsPerUnit(g_view.proxy, g_view.size, depth), minPx, maxPx);
            return true;
        }

        uint32_t DrawSmokeParticles(const WindDrivenParticles& system, float r, float g, float b, float maxAlpha)
        {
            uint32_t drawn = 0;
            for (uint32_t i = 0; i < system.Count(); ++i) {
                const float* p = system.Position(i);
                ImVec2 center;
                float radius;
                if (!ProjectDisc(p, system.Size(i), 1.0f, 80.0f, center, radius) || Occluded(p)) {
                    continue;
                }
                const float age = system.Age01(i);
                const float fade = (std::min)(age / 0.1f, 1.0f) * (1.0f - age);
                g_view.drawList->AddCircleFilled(center, radius, Color(r, g, b, maxAlpha * fade), 12);
                ++drawn;
            }
            return drawn;
        }

        // Flame tongues: short-lived buoyant puffs, strongly coupled to the air (small drag time), shrinking
        // towards the tip. Emitted by EmitFire from burning surface cells, never by the system's own spawner.
        WindDrivenParticleSettings MakeFlameSettings(const float pos[3], float voxelSize)
        {
            WindDrivenParticleSettings s;
            s.kind = WindParticleKind::Smoke;
            s.maxParticles = FLAME_MAX_PARTICLES;
            s.emitterPosition[0] = pos[0];
            s.emitterPosition[1] = pos[1];
            s.emitterPosition[2] = pos[2];
            s.spawnRate = 0.0f;
            s.minLifetime = 0.35f;
            s.maxLifetime = 0.8f;
            s.dragTime = 0.2f;
            s.buoyancy = 25.0f;
            s.initialVelocity[1] = 2.0f;
            s.velocityJitter = 0.6f;
            s.startSize = 0.45f * voxelSize;
            s.endSize = 0.1f * voxelSize;
            s.wallFriction = 0.5f;
            return s;
        }

        // Embers: tiny sparks that keep rising longer than the flames and follow the wind further.
        WindDrivenParticleSettings MakeEmberSettings(const float pos[3], float voxelSize)
        {
            WindDrivenParticleSettings s = MakeFlameSettings(pos, voxelSize);
            s.maxParticles = EMBER_MAX_PARTICLES;
            s.minLifetime = 1.0f;
            s.maxLifetime = 2.5f;
            s.dragTime = 0.6f;
            s.buoyancy = 6.0f;
            s.initialVelocity[1] = 3.0f;
            s.velocityJitter = 1.5f;
            s.startSize = 0.04f * voxelSize;
            s.endSize = 0.02f * voxelSize;
            return s;
        }

        void FlameColor(float age01, float kelvinOffset, float rgb[3])
        {
            Renderer::Voxel::BlackbodySrgb(Renderer::Voxel::FlameTemperature(age01) + kelvinOffset, rgb);
        }

        // Teardrop in screen space: a half disc of radius r at `base`, closed by an apex `length` along `dir`
        // (unit), pushed sideways by `sway` (in units of r). Convex, so one AddConvexPolyFilled.
        void AddTeardrop(ImDrawList* dl, ImVec2 base, ImVec2 dir, float r, float length, float sway, ImU32 color)
        {
            constexpr int ARC_POINTS = 9;
            constexpr float PI = 3.14159265f;
            const ImVec2 n(-dir.y, dir.x);
            ImVec2 points[ARC_POINTS + 1];
            for (int k = 0; k < ARC_POINTS; ++k) {
                const float theta = -0.5f * PI + PI * static_cast<float>(k) / static_cast<float>(ARC_POINTS - 1);
                const float c = std::cos(theta);
                const float sn = std::sin(theta);
                points[k] = ImVec2(base.x + r * (-c * dir.x + sn * n.x), base.y + r * (-c * dir.y + sn * n.y));
            }
            points[ARC_POINTS] = ImVec2(base.x + dir.x * length + n.x * sway * r, base.y + dir.y * length + n.y * sway * r);
            dl->AddConvexPolyFilled(points, ARC_POINTS + 1, color);
        }

        WindDrivenParticleSettings MakeSmokeSettings(const float pos[3], float voxelSize, uint32_t count, float rate)
        {
            WindDrivenParticleSettings s;
            s.kind = WindParticleKind::Smoke;
            s.maxParticles = count ? count : 3000;
            s.emitterPosition[0] = pos[0];
            s.emitterPosition[1] = pos[1] + 0.5f * voxelSize;
            s.emitterPosition[2] = pos[2];
            s.emitterRadius = 0.5f * voxelSize;
            s.spawnRate = rate >= 0.0f ? rate : 300.0f;
            s.minLifetime = 3.0f;
            s.maxLifetime = 6.0f;
            s.dragTime = 0.4f;
            s.buoyancy = 4.0f;
            s.initialVelocity[1] = 1.0f;
            s.velocityJitter = 0.5f;
            s.startSize = 0.25f * voxelSize;
            s.endSize = 2.0f * voxelSize;
            s.wallFriction = 0.8f;
            return s;
        }
    }

    std::string WindEffectsOverlay::Start(ApplicationCore& app, WindEffect effect, const WindEffectSettings& settings)
    {
        Stop(effect);
        return Add(app, effect, settings);
    }

    std::string WindEffectsOverlay::Add(ApplicationCore& app, WindEffect effect, const WindEffectSettings& settings)
    {
        WindFlowOverlay& wind = Tools::GetDebugOverlays(app).GetWindFlowOverlay();
        if (!wind.Field()) {
            return wind.IsEnabled() ? "ERR the wind field is still being built (camera window loading; see voxel.wind.overlay status)"
                                    : "ERR wind overlay is off (voxel.wind.overlay on first)";
        }
        if (m_windSession != wind.Session()) {
            StopAll();
            m_windSession = wind.Session();
            m_windGeneration = wind.Generation();
            if (m_gpuStep.IsOn()) {
                m_gpuStep.Set(app, false);
            }
        } else if (m_windGeneration != wind.Generation()) {
            AdoptSwappedField(app);
        }
        float pos[3];
        std::string error;
        if (!ResolvePosition(app, settings, pos, error)) {
            return error;
        }
        const float vs = wind.Desc().voxelSize;
        m_voxelSize = vs;
        m_windSpeed = wind.WindSpeed();
        std::ostringstream out;
        out << "OK fx=" << EffectName(effect) << " at=" << pos[0] << "," << pos[1] << "," << pos[2];

        if (effect == WindEffect::Smoke) {
            if (!m_smokeOn) {
                // The system's own emitter stays off; every source emits through m_smokeSources.
                const WindDrivenParticleSettings s = MakeSmokeSettings(pos, vs, settings.count, 0.0f);
                m_smoke.Reset(s, 11);
                m_smokeSpawn.Reset(s, 11);
                m_smokeRate = settings.rate >= 0.0f ? settings.rate : 300.0f;
                m_smokeSources.Clear();
                m_smokeOn = true;
            }
            m_smokeSources.Add(pos);
            out << " sources=" << m_smokeSources.Count() << " count=" << m_smoke.Settings().maxParticles << " rate=" << m_smokeRate;
        } else if (effect == WindEffect::Petals) {
            if (!m_petalsOn) {
                WindDrivenParticleSettings s;
                s.kind = WindParticleKind::Petal;
                s.maxParticles = settings.count ? settings.count : 2500;
                s.emitterPosition[0] = pos[0];
                s.emitterPosition[1] = pos[1] + 6.0f * vs;
                s.emitterPosition[2] = pos[2];
                s.emitterRadius = 4.0f * vs;
                s.spawnRate = 0.0f;
                s.minLifetime = 6.0f;
                s.maxLifetime = 12.0f;
                s.dragTime = 0.12f;
                s.acceleration[1] = -9.8f;
                s.velocityJitter = 0.3f;
                s.startSize = (std::max)(0.12f * vs, MIN_PETAL_SIZE);
                s.endSize = s.startSize;
                s.flutterAcceleration = 12.0f;
                s.flutterFrequency = 1.2f;
                s.spinRate = 5.0f;
                s.wallFriction = 0.3f;
                m_petals.Reset(s, 23);
                m_petalSpawn.Reset(s, 23);
                m_petalRate = settings.rate >= 0.0f ? settings.rate : 250.0f;
                m_petalSources.Clear();
                m_petalsOn = true;
            }
            m_petalSources.Add(pos);
            out << " sources=" << m_petalSources.Count() << " count=" << m_petals.Settings().maxParticles << " rate=" << m_petalRate;
        } else {
            // The CA lives on the wind field's own grid (the camera window or the voxel.scene copy), so
            // its cells line up with the field and the SDF the flames are drawn against.
            const Renderer::Voxel::OccupancyBitGrid* occupancy = wind.Occupancy();
            if (occupancy == nullptr) {
                return "ERR the wind field has no occupancy grid";
            }
            if (!m_fireOn) {
                // Unlimited spread covered all of Bistro (~40k burnt cells, drawMs ~17, 55 fps); 12 voxels keeps
                // the fire, and the per-cell draw and occlusion work, around its sources.
                Renderer::Voxel::WindFireSettings fireSettings{};
                fireSettings.maxSpreadRadius = settings.radius >= 0.0f ? settings.radius : 12.0f;
                m_fire.Build(*occupancy, wind.Desc(), fireSettings, 5);
            }
            if (!m_fire.Ignite(pos, 6)) {
                if (!m_fireOn) {
                    m_fire = Renderer::Voxel::WindFireSpread();
                }
                return "ERR no surface voxel near the target";
            }
            if (!m_fireOn) {
                m_fireSmokeRate = settings.rate >= 0.0f ? settings.rate : 1.5f;
                m_fireSmokeCarry = 0.0f;
                WindDrivenParticleSettings s = MakeSmokeSettings(pos, vs, settings.count ? settings.count : 4000, 0.0f);
                s.minLifetime = 2.0f;
                s.maxLifetime = 4.0f;
                s.endSize = 1.5f * vs;
                m_fireSmoke.Reset(s, 31);
                m_flames.Reset(MakeFlameSettings(pos, vs), 37);
                m_embers.Reset(MakeEmberSettings(pos, vs), 41);
                m_flameCarry = 0.0f;
                m_emberCarry = 0.0f;
                m_flameTime = 0.0f;
                m_fireSources.Clear();
                m_fireOn = true;
            }
            m_fireSources.Add(pos);
            out << " sources=" << m_fireSources.Count() << " count=" << m_fireSmoke.Settings().maxParticles << " rate=" << m_fireSmokeRate
                << " radius=" << m_fire.Settings().maxSpreadRadius << " surfaceCells=" << m_fire.Stats().surfaceCells;
        }
        out << " wind=" << wind.WindSpeed();
        return out.str();
    }

    std::string WindEffectsOverlay::UndoLast(WindEffect effect)
    {
        Renderer::Voxel::WindEmitterSet& sources = Sources(effect);
        if (!IsActive(effect) || !sources.RemoveLast()) {
            return std::string("ERR fx=") + EffectName(effect) + " has no source";
        }
        if (sources.Count() == 0) {
            Stop(effect);
        }
        std::ostringstream out;
        out << "OK fx=" << EffectName(effect) << " sources=" << sources.Count();
        return out.str();
    }

    Renderer::Voxel::WindEmitterSet& WindEffectsOverlay::Sources(WindEffect effect)
    {
        switch (effect) {
        case WindEffect::Smoke: return m_smokeSources;
        case WindEffect::Fire: return m_fireSources;
        default: return m_petalSources;
        }
    }

    const Renderer::Voxel::WindEmitterSet& WindEffectsOverlay::Sources(WindEffect effect) const
    {
        return const_cast<WindEffectsOverlay*>(this)->Sources(effect);
    }

    void WindEffectsOverlay::EmitOffset(WindEffect effect, float outOffset[3]) const
    {
        const float vs = m_voxelSize;
        outOffset[0] = 0.0f;
        outOffset[1] = effect == WindEffect::Petals ? 6.0f * vs : effect == WindEffect::Smoke ? 0.5f * vs : 0.0f;
        outOffset[2] = 0.0f;
    }

    void WindEffectsOverlay::Stop(WindEffect effect)
    {
        switch (effect) {
        case WindEffect::Smoke:
            m_smokeOn = false;
            m_smoke.Reset(WindDrivenParticleSettings{}, 1);
            m_smokeSources.Clear();
            m_gpuStep.Release(WindEffectsGpuStep::Stream::Smoke);
            break;
        case WindEffect::Fire:
            m_fireOn = false;
            m_fire = Renderer::Voxel::WindFireSpread();
            m_fireSmoke.Reset(WindDrivenParticleSettings{}, 1);
            m_fireSmokeCarry = 0.0f;
            m_flames.Reset(WindDrivenParticleSettings{}, 1);
            m_embers.Reset(WindDrivenParticleSettings{}, 1);
            m_flameCarry = 0.0f;
            m_emberCarry = 0.0f;
            m_flameTime = 0.0f;
            m_fireSources.Clear();
            break;
        case WindEffect::Petals:
            m_petalsOn = false;
            m_petals.Reset(WindDrivenParticleSettings{}, 1);
            m_petalSources.Clear();
            m_gpuStep.Release(WindEffectsGpuStep::Stream::Petals);
            break;
        }
    }

    void WindEffectsOverlay::AdoptSwappedField(ApplicationCore& app)
    {
        WindFlowOverlay& wind = Tools::GetDebugOverlays(app).GetWindFlowOverlay();
        m_windGeneration = wind.Generation();
        ++m_fieldSwaps;
        m_lastSwapFireKept = 0;
        m_lastSwapFireDropped = 0;
        // Smoke and petals are world-space particles: they simply step on the new field from now on
        // (those outside the new window fly on in the uniform wind, see Draw). The fire CA lives on the
        // field's grid, so it moves onto the new window's lattice.
        if (m_fireOn) {
            const Renderer::Voxel::OccupancyBitGrid* occupancy = wind.Occupancy();
            if (occupancy == nullptr || !m_fire.Rebase(*occupancy, wind.Desc(), &m_lastSwapFireKept, &m_lastSwapFireDropped)) {
                m_lastMessage = "fire stopped: the new wind window is on another voxel lattice";
                Stop(WindEffect::Fire);
            }
        }
        m_gpuStep.AdoptSwappedField(app);
    }

    void WindEffectsOverlay::StopAll()
    {
        Stop(WindEffect::Smoke);
        Stop(WindEffect::Fire);
        Stop(WindEffect::Petals);
    }

    bool WindEffectsOverlay::IsActive(WindEffect effect) const
    {
        switch (effect) {
        case WindEffect::Smoke: return m_smokeOn;
        case WindEffect::Fire: return m_fireOn;
        default: return m_petalsOn;
        }
    }

    std::string WindEffectsOverlay::Status(ApplicationCore& app) const
    {
        std::ostringstream out;
        out << "OK smoke=" << (m_smokeOn ? 1 : 0) << " fire=" << (m_fireOn ? 1 : 0) << " petals=" << (m_petalsOn ? 1 : 0);
        if (m_smokeOn) {
            out << " smokeAlive=" << m_smoke.Count() << " smokeSources=" << m_smokeSources.Count();
        }
        if (m_petalsOn) {
            out << " petalsAlive=" << m_petals.Count() << " petalSources=" << m_petalSources.Count();
        }
        if (m_fireOn) {
            out << " fireBurning=" << m_fire.Stats().burning << " fireBurnt=" << m_fire.Stats().burnt
                << " fireTicks=" << m_fire.Stats().ticks << " fireSmokeAlive=" << m_fireSmoke.Count()
                << " flames=" << m_flames.Count() << " embers=" << m_embers.Count()
                << " fireSources=" << m_fireSources.Count();
        }
        out << " fieldSwaps=" << m_fieldSwaps;
        if (m_fieldSwaps > 0) {
            out << " lastSwapFireKept=" << m_lastSwapFireKept << " lastSwapFireDropped=" << m_lastSwapFireDropped;
        }
        m_gpuStep.AppendStatus(out);
        if (m_smokeOn || m_fireOn || m_petalsOn) {
            out << " frames=" << m_frames << " stepMs=" << m_lastStepMs << " drawMs=" << m_lastDrawMs << " drawn=" << m_lastDrawn;
            m_splat.AppendStatus(out);
        }
        const WindFlowOverlay& wind = Tools::GetDebugOverlays(app).GetWindFlowOverlay();
        if (wind.Field() && wind.Session() == m_windSession) {
            if (m_smokeOn) {
                AppendSourceReport(out, WindEffect::Smoke, *wind.Field());
            }
            if (m_fireOn) {
                AppendSourceReport(out, WindEffect::Fire, *wind.Field());
            }
            if (m_petalsOn) {
                AppendSourceReport(out, WindEffect::Petals, *wind.Field());
            }
        }
        return out.str();
    }

    void WindEffectsOverlay::AppendSourceReport(std::ostringstream& out, WindEffect effect,
                                                const Renderer::Voxel::IWindVelocityField& field) const
    {
        std::vector<float> points;
        if (effect == WindEffect::Smoke) {
            Renderer::Voxel::CollectParticlePositions(m_smoke, points);
        } else if (effect == WindEffect::Petals) {
            Renderer::Voxel::CollectParticlePositions(m_petals, points);
        } else {
            // Burnt and burning cells: where the fire front has been, not its smoke.
            for (const std::vector<uint32_t>* cells : { &m_fire.BurntCells(), &m_fire.BurningCells() }) {
                for (uint32_t cell : *cells) {
                    float p[3];
                    m_fire.SurfacePoint(cell, p);
                    points.insert(points.end(), p, p + 3);
                }
            }
        }
        float offset[3];
        EmitOffset(effect, offset);
        const std::vector<Renderer::Voxel::WindSourceDrift> drift =
            Renderer::Voxel::MeasureWindSourceDrift(Sources(effect), offset, points, field);
        for (size_t i = 0; i < drift.size(); ++i) {
            const Renderer::Voxel::WindSourceDrift& d = drift[i];
            out << " " << EffectName(effect) << i << "=(points=" << d.points << " drift=" << d.meanOffset[0] << ","
                << d.meanOffset[2] << " pathWind=" << d.pathWind[0] << "," << d.pathWind[2] << " cos=" << d.cosine
                << " sourceWind=" << d.sourceWind[0] << "," << d.sourceWind[2] << " sourceCos=" << d.sourceCosine << ")";
        }
    }

    std::string WindEffectsOverlay::FireReach(ApplicationCore& app, const float* wind) const
    {
        if (!m_fireOn || !m_fire.IsBuilt()) {
            return "ERR fire is off";
        }
        const WindFlowOverlay& flow = Tools::GetDebugOverlays(app).GetWindFlowOverlay();
        if (!flow.Field() || flow.Session() != m_windSession) {
            return "ERR no wind field";
        }
        const float* reference = wind ? wind : flow.WindVector();
        const std::vector<Renderer::Voxel::FireReachStats> reach =
            Renderer::Voxel::MeasureFireReach(m_fire, m_fireSources, reference, *flow.Field());
        const float voxel = m_fire.Desc().voxelSize;
        std::ostringstream out;
        // Same test as MeasureFireReach's +x fallback.
        const bool horizontal = std::sqrt(reference[0] * reference[0] + reference[2] * reference[2]) > 1e-4f;
        out << "OK ref=" << reference[0] << "," << reference[2] << (horizontal ? "" : " (no xz part, +x used)")
            << " voxel=" << voxel
            << " burning=" << m_fire.Stats().burning << " burnt=" << m_fire.Stats().burnt
            << " ticks=" << m_fire.Stats().ticks << " radius=" << m_fire.Settings().maxSpreadRadius;
        for (size_t i = 0; i < reach.size(); ++i) {
            const Renderer::Voxel::FireReachStats& r = reach[i];
            const float* p = m_fireSources.Position(static_cast<uint32_t>(i));
            out << " fire" << i << "=(at=" << p[0] << "," << p[1] << "," << p[2] << " cells=" << r.cells
                << " down=" << r.downwind << " up=" << r.upwind << " side=" << r.side
                << " rise=" << r.rise << " drop=" << r.drop
                << " cellsDown/Up/Side=" << r.downCells << "/" << r.upCells << "/" << r.sideCells
                << " sampled=" << r.sampled << " speedMean=" << r.speedMean << " speedMin=" << r.speedMin
                << " p10=" << r.speedP10 << " p50=" << r.speedP50 << " p90=" << r.speedP90 << " speedMax=" << r.speedMax
                << " calm=" << r.calmCells << " localCos=" << r.meanLocalCos << " against=" << r.againstCells << ")";
        }
        return out.str();
    }

    bool WindEffectsOverlay::ResolvePosition(ApplicationCore& app, const WindEffectSettings& settings, float outPosition[3],
                                             std::string& error) const
    {
        if (settings.hasPosition) {
            for (int i = 0; i < 3; ++i) {
                outPosition[i] = settings.position[i];
            }
            return true;
        }
        const EngineViewport view = app.GetActiveView();
        Camera* camera = view.camera;
        if (!camera) {
            error = "ERR no main camera";
            return false;
        }
        if (settings.hasScreen) {
            if (!PickSurface(app, settings.screen[0], settings.screen[1], outPosition)) {
                error = "ERR no surface under that pixel";
                return false;
            }
            return true;
        }
        const ImVec2 viewPos(view.x, view.y);
        const ImVec2 viewSize(view.width, view.height);
        const Renderer::RenderCameraProxy proxy = camera->BuildRenderCameraProxy(viewSize.x, viewSize.y);
        WindFlowOverlay& wind = Tools::GetDebugOverlays(app).GetWindFlowOverlay();
        float distance = 20.0f * wind.Desc().voxelSize;
        if (const Renderer::Voxel::SignedDistanceGrid* sdf = wind.Sdf()) {
            const Renderer::Voxel::SdfRayHit hit =
                Renderer::Voxel::TraceSdfRay(*sdf, wind.Desc(), proxy.cameraPosition, proxy.cameraForward, Renderer::Voxel::SdfTraceSettings{});
            if (hit.hit) {
                distance = hit.t;
            }
        }
        for (int i = 0; i < 3; ++i) {
            outPosition[i] = proxy.cameraPosition[i] + proxy.cameraForward[i] * distance;
        }
        return true;
    }

    bool WindEffectsOverlay::PickSurface(ApplicationCore& app, float screenX, float screenY, float outPosition[3]) const
    {
        const EngineViewport view = app.GetActiveView();
        Camera* camera = view.camera;
        WindFlowOverlay& wind = Tools::GetDebugOverlays(app).GetWindFlowOverlay();
        const Renderer::Voxel::SignedDistanceGrid* sdf = wind.Sdf();
        const ImVec2 viewPos(view.x, view.y);
        const ImVec2 viewSize(view.width, view.height);
        if (!camera || !sdf || viewSize.x <= 0.0f || viewSize.y <= 0.0f) {
            return false;
        }
        const Renderer::RenderCameraProxy proxy = camera->BuildRenderCameraProxy(viewSize.x, viewSize.y);
        float dir[3];
        OverlayPixelRay(proxy, viewSize, screenX, screenY, dir);
        // Generous step budget for rays that graze rooftops.
        Renderer::Voxel::SdfTraceSettings trace;
        trace.maxSteps = 2048;
        const Renderer::Voxel::SdfRayHit hit = Renderer::Voxel::TraceSdfRay(*sdf, wind.Desc(), proxy.cameraPosition, dir, trace);
        if (hit.hit) {
            for (int i = 0; i < 3; ++i) {
                outPosition[i] = proxy.cameraPosition[i] + dir[i] * hit.t;
            }
            return true;
        }
        // Thin ground (Bistro's streets) is often missing from the occupancy grid; the wind solver
        // treats the grid bottom as the floor, so a downward ray that misses lands there instead.
        const Renderer::Voxel::VoxelGridDesc& desc = wind.Desc();
        if (dir[1] >= -1e-4f) {
            return false;
        }
        const float t = (desc.origin[1] - proxy.cameraPosition[1]) / dir[1];
        if (t <= 0.0f) {
            return false;
        }
        const float floorPoint[3] = { proxy.cameraPosition[0] + dir[0] * t, desc.origin[1],
                                      proxy.cameraPosition[2] + dir[2] * t };
        const float extentX = static_cast<float>(desc.dimX) * desc.voxelSize;
        const float extentZ = static_cast<float>(desc.dimZ) * desc.voxelSize;
        if (floorPoint[0] < desc.origin[0] || floorPoint[0] > desc.origin[0] + extentX ||
            floorPoint[2] < desc.origin[2] || floorPoint[2] > desc.origin[2] + extentZ) {
            return false;
        }
        for (int i = 0; i < 3; ++i) {
            outPosition[i] = floorPoint[i];
        }
        return true;
    }

    void WindEffectsOverlay::HandlePlacementClick(ApplicationCore& app)
    {
        if (!m_placing || ImGui::GetIO().WantCaptureMouse || !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            return;
        }
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        WindEffectSettings settings;
        settings.hasScreen = true;
        app.GetActiveView().ToViewPixels(mouse.x, mouse.y, settings.screen[0], settings.screen[1]);
        m_lastMessage = Add(app, m_placeEffect, settings);
    }

    void WindEffectsOverlay::Draw(ApplicationCore& app)
    {
        HandlePlacementClick(app);
        if (!m_smokeOn && !m_fireOn && !m_petalsOn) {
            m_splat.Hide(app);
            return;
        }
        WindFlowOverlay& wind = Tools::GetDebugOverlays(app).GetWindFlowOverlay();
        if (wind.Field() && wind.Session() == m_windSession && wind.Generation() != m_windGeneration) {
            AdoptSwappedField(app);
        }
        if (!wind.Field() || wind.Session() != m_windSession) {
            StopAll();
            m_windSession = wind.Session();
            m_windGeneration = wind.Generation();
            m_splat.Hide(app);
            if (m_gpuStep.IsOn()) {
                m_gpuStep.Set(app, false);
            }
            return;
        }
        const EngineViewport view = app.GetActiveView();
        Camera* camera = view.camera;
        const ImVec2 viewPos(view.x, view.y);
        const ImVec2 viewSize(view.width, view.height);
        if (!camera || viewSize.x <= 0.0f || viewSize.y <= 0.0f) {
            return;
        }

        const auto stepStart = std::chrono::steady_clock::now();
        const Renderer::Voxel::IWindVelocityField& field = *wind.Field();
        const float dt = wind.FrameDt();
        const float vs = wind.Desc().voxelSize;
        // Stream window: smoke and petals outside it keep flying in the uniform wind plus the tap sources
        // (inside, `field` already includes the sources), so a window swap does not cut them off.
        const float* outsideWind = wind.IsStreamWindow() ? wind.WindVector() : nullptr;
        m_voxelSize = vs;
        m_windSpeed = wind.WindSpeed();
        if (dt > 0.0f) {
            if (m_smokeOn) {
                float offset[3];
                EmitOffset(WindEffect::Smoke, offset);
                if (m_gpuStep.IsOn()) {
                    m_gpuStep.Step(app, WindEffectsGpuStep::Stream::Smoke, m_smoke, m_smokeSpawn, m_smokeSources, m_smokeRate,
                                   0.5f * vs, offset, vs, dt);
                } else {
                    m_smokeSources.Emit(m_smoke, m_smokeRate, dt, offset, 0.5f * vs);
                    m_smoke.Step(field, dt, outsideWind, wind.DynamicWind());
                }
            }
            if (m_petalsOn) {
                float offset[3];
                EmitOffset(WindEffect::Petals, offset);
                if (m_gpuStep.IsOn()) {
                    m_gpuStep.Step(app, WindEffectsGpuStep::Stream::Petals, m_petals, m_petalSpawn, m_petalSources, m_petalRate,
                                   4.0f * vs, offset, vs, dt);
                } else {
                    m_petalSources.Emit(m_petals, m_petalRate, dt, offset, 4.0f * vs);
                    m_petals.Step(field, dt, outsideWind, wind.DynamicWind());
                }
            }
            if (m_fireOn) {
                m_fire.Step(field, dt);
                EmitFire(dt);
                m_fireSmoke.Step(field, dt);
                m_flames.Step(field, dt);
                m_embers.Step(field, dt);
            }
        }
        const auto drawStart = std::chrono::steady_clock::now();

        g_view.proxy = camera->BuildRenderCameraProxy(viewSize.x, viewSize.y);
        g_view.origin = viewPos;
        g_view.size = viewSize;
        g_view.drawList = ImGui::GetBackgroundDrawList();
        g_view.sdf = wind.Sdf();
        g_view.desc = wind.Desc();
        g_view.valid = true;

        m_lastDrawn = 0;
        WindEffectsSplatInput splatInput;
        splatInput.flames = m_fireOn ? &m_flames : nullptr;
        splatInput.smoke = m_smokeOn ? &m_smoke : nullptr;
        splatInput.fireSmoke = m_fireOn ? &m_fireSmoke : nullptr;
        splatInput.voxelSize = vs;
        const bool volumeDrawn = m_splat.UpdateVolume(app, splatInput);
        if (m_smokeOn && !m_splat.IsSurface() && !volumeDrawn) {
            DrawSmoke(app, m_smoke, 1.0f);
        }
        if (m_splat.IsSurface() && !volumeDrawn && (m_fireOn || m_smokeOn)) {
            m_lastDrawn += m_splat.DrawSurfaces(app, splatInput, g_view);
        } else {
            m_splat.ClearSceneSurfaces(app);
        }
        if (m_fireOn) {
            m_volumeDrawn = volumeDrawn;
            DrawFire(app);
        }
        if (m_petalsOn) {
            DrawPetals(app);
        }
        DrawSourceMarkers(field);
        g_view.valid = false;

        const auto end = std::chrono::steady_clock::now();
        m_lastStepMs = std::chrono::duration<double, std::milli>(drawStart - stepStart).count();
        m_lastDrawMs = std::chrono::duration<double, std::milli>(end - drawStart).count();
        ++m_frames;
    }

    void WindEffectsOverlay::DrawSmoke(ApplicationCore&, const Renderer::Voxel::WindDrivenParticles& smoke, float alphaScale)
    {
        m_lastDrawn += DrawSmokeParticles(smoke, 170.0f, 170.0f, 175.0f, SMOKE_MAX_ALPHA * alphaScale);
    }

    // Spreads `rate * dt * burning` emissions of `system` over random burning cells, carrying the fraction.
    // Smoke leaves from a voxel above the flames so it reads as rising out of them.
    void WindEffectsOverlay::EmitFire(float dt)
    {
        const std::vector<uint32_t>& burning = m_fire.BurningCells();
        if (burning.empty()) {
            return;
        }
        m_flameTime += dt;
        const float vs = m_voxelSize > 0.0f ? m_voxelSize : 1.0f;
        const float cells = static_cast<float>(burning.size());
        struct Emission
        {
            Renderer::Voxel::WindDrivenParticles* system;
            float* carry;
            float rate;
            float lift;
            float radius;
        };
        const Emission emissions[] = {
            { &m_flames, &m_flameCarry, FLAMES_PER_CELL_PER_SECOND, 0.1f * vs, 0.4f * vs },
            { &m_embers, &m_emberCarry, EMBERS_PER_CELL_PER_SECOND, 0.3f * vs, 0.4f * vs },
            { &m_fireSmoke, &m_fireSmokeCarry, m_fireSmokeRate, 1.0f * vs, 0.3f * vs },
        };
        for (const Emission& e : emissions) {
            *e.carry += e.rate * dt * cells;
            const uint32_t count = static_cast<uint32_t>(*e.carry);
            *e.carry -= static_cast<float>(count);
            for (uint32_t k = 0; k < count; ++k) {
                float point[3];
                m_fire.SurfacePoint(burning[NextRandom() % burning.size()], point);
                point[1] += e.lift;
                e.system->Emit(point, e.radius, 1);
            }
        }
    }

    // Stylised flames: each flame particle is a teardrop stretched along its screen-space velocity, in three
    // translucent layers (wide red glow, blackbody body, small hot core) since ImGui has no additive blend.
    // Burnt cells are scorch marks, burning cells a low ember glow under the flames, embers short streaks.
    void WindEffectsOverlay::DrawFire(ApplicationCore&)
    {
        const float vs = g_view.desc.voxelSize;
        ImDrawList* dl = g_view.drawList;
        // Volume mode: the ray-marched flames carry the glow; ImGui scorch marks, cell discs and sprites would sit
        // on top of the volume (no depth test against it), so only embers stay.
        static const std::vector<uint32_t> NO_CELLS;
        for (uint32_t cell : (m_volumeDrawn ? NO_CELLS : m_fire.BurntCells())) {
            float p[3];
            m_fire.SurfacePoint(cell, p);
            ImVec2 center;
            float radius;
            if (!ProjectDisc(p, 0.4f * vs, 1.0f, 40.0f, center, radius) || Occluded(p)) {
                continue;
            }
            dl->AddCircleFilled(center, radius, Color(25.0f, 18.0f, 15.0f, 0.3f), 8);
            ++m_lastDrawn;
        }
        for (uint32_t cell : (m_volumeDrawn ? NO_CELLS : m_fire.BurningCells())) {
            float p[3];
            m_fire.SurfacePoint(cell, p);
            ImVec2 center;
            float radius;
            if (!ProjectDisc(p, 0.55f * vs, 1.0f, 40.0f, center, radius) || Occluded(p)) {
                continue;
            }
            const float pulse = 0.5f + 0.5f * Renderer::Voxel::FlameNoise(m_flameTime * 3.0f, static_cast<float>(cell) * 0.37f);
            dl->AddCircleFilled(center, radius, Color(170.0f, 45.0f, 10.0f, 0.25f + 0.25f * pulse), 10);
            ++m_lastDrawn;
        }

        // Iso-surface mode draws the flames and the fire smoke as surfaces instead (WindEffectsSplatRenderer).
        if (!m_splat.IsSurface() && !m_volumeDrawn) {
            m_lastDrawn += DrawSmokeParticles(m_fireSmoke, 70.0f, 66.0f, 64.0f, SMOKE_MAX_ALPHA * 1.4f);

            // Project every visible flame once, then draw layer by layer so cores sit on top of all glows.
            struct FlameSprite
            {
                ImVec2 base;
                ImVec2 dir;
                float radius;
                float length;
                float sway;
                float age;
                float fade;
            };
            std::vector<FlameSprite> sprites;
            sprites.reserve(m_flames.Count());
            for (uint32_t i = 0; i < m_flames.Count(); ++i) {
                const float* p = m_flames.Position(i);
                ImVec2 base;
                float radius;
                if (!ProjectDisc(p, m_flames.Size(i), 1.5f, 60.0f, base, radius) || Occluded(p)) {
                    continue;
                }
                // Screen direction of travel; an almost head-on velocity falls back to screen up.
                const float* v = m_flames.Velocity(i);
                const float ahead[3] = { p[0] + v[0] * 0.05f, p[1] + v[1] * 0.05f, p[2] + v[2] * 0.05f };
                ImVec2 tip;
                ImVec2 dir(0.0f, -1.0f);
                if (ProjectToOverlay(g_view.proxy, g_view.origin, g_view.size, ahead, tip, nullptr)) {
                    const float dx = tip.x - base.x;
                    const float dy = tip.y - base.y;
                    const float len = std::sqrt(dx * dx + dy * dy);
                    if (len > 0.5f) {
                        dir = ImVec2(dx / len, dy / len);
                    }
                }
                const float age = m_flames.Age01(i);
                FlameSprite sprite;
                sprite.base = base;
                sprite.dir = dir;
                // Per-particle size variation so neighbouring tongues do not read as a stamped pattern.
                const float scale = 0.6f + 0.8f * Renderer::Voxel::ValueNoise2(static_cast<float>(i % 211) * 0.53f, 7.1f);
                sprite.radius = radius * 0.7f * scale;
                sprite.length = sprite.radius * (3.0f + 2.5f * age);
                sprite.sway = 0.9f * Renderer::Voxel::FlameNoise(m_flameTime * 6.0f + static_cast<float>(i % 97) * 0.61f,
                                                               static_cast<float>(i % 89) * 1.3f);
                sprite.age = age;
                sprite.fade = (std::min)(age / 0.08f, 1.0f) * (1.0f - age * age);
                sprites.push_back(sprite);
            }
            for (const FlameSprite& f : sprites) {
                float rgb[3];
                FlameColor(f.age, -300.0f, rgb);
                AddTeardrop(dl, f.base, f.dir, f.radius * 1.8f, f.length * 1.3f, f.sway, Color(rgb[0], rgb[1], rgb[2], 0.07f * f.fade));
            }
            for (const FlameSprite& f : sprites) {
                float rgb[3];
                FlameColor(f.age, 0.0f, rgb);
                AddTeardrop(dl, f.base, f.dir, f.radius, f.length, f.sway, Color(rgb[0], rgb[1], rgb[2], 0.38f * f.fade));
            }
            for (const FlameSprite& f : sprites) {
                if (f.age > 0.5f) {
                    continue;
                }
                float rgb[3];
                FlameColor(f.age, 1500.0f, rgb);
                AddTeardrop(dl, f.base, f.dir, f.radius * 0.45f, f.length * 0.5f, f.sway * 0.5f,
                            Color(rgb[0], rgb[1], rgb[2], 0.55f * (1.0f - 2.0f * f.age)));
            }
            m_lastDrawn += static_cast<uint32_t>(sprites.size()) * 3;
        }

        for (uint32_t i = 0; i < m_embers.Count(); ++i) {
            const float* p = m_embers.Position(i);
            const float* v = m_embers.Velocity(i);
            ImVec2 head;
            ImVec2 tail;
            const float back[3] = { p[0] - v[0] * 0.04f, p[1] - v[1] * 0.04f, p[2] - v[2] * 0.04f };
            if (!ProjectToOverlay(g_view.proxy, g_view.origin, g_view.size, p, head, nullptr)
                || !ProjectToOverlay(g_view.proxy, g_view.origin, g_view.size, back, tail, nullptr) || Occluded(p)) {
                continue;
            }
            const float age = m_embers.Age01(i);
            const float twinkle = 0.6f + 0.4f * Renderer::Voxel::FlameNoise(m_flameTime * 12.0f, static_cast<float>(i) * 0.71f);
            float rgb[3];
            Renderer::Voxel::BlackbodySrgb(2200.0f - 1000.0f * age, rgb);
            dl->AddLine(tail, head, Color(rgb[0], rgb[1], rgb[2], twinkle * (1.0f - age)), 1.5f);
            ++m_lastDrawn;
        }
    }

    void WindEffectsOverlay::DrawPetals(ApplicationCore&)
    {
        ImDrawList* dl = g_view.drawList;
        for (uint32_t i = 0; i < m_petals.Count(); ++i) {
            const float* p = m_petals.Position(i);
            ImVec2 center;
            float s;
            if (!ProjectDisc(p, m_petals.Size(i), 1.5f, 12.0f, center, s) || Occluded(p)) {
                continue;
            }
            const float facing = (std::max)(m_petals.Facing(i), 0.15f);
            const float a = m_petals.Angle(i);
            const float c = std::cos(a);
            const float sn = std::sin(a);
            const ImVec2 ax(c * s, sn * s);
            const ImVec2 ay(-sn * s * 0.55f * facing, c * s * 0.55f * facing);
            const ImU32 color = Color(255.0f, 150.0f + static_cast<float>((i * 37u) % 41u), 200.0f, 0.95f);
            dl->AddQuadFilled(ImVec2(center.x - ax.x - ay.x, center.y - ax.y - ay.y),
                              ImVec2(center.x + ax.x - ay.x, center.y + ax.y - ay.y),
                              ImVec2(center.x + ax.x + ay.x, center.y + ax.y + ay.y),
                              ImVec2(center.x - ax.x + ay.x, center.y - ax.y + ay.y), color);
            ++m_lastDrawn;
        }
    }

    void WindEffectsOverlay::DrawSourceMarkers(const Renderer::Voxel::IWindVelocityField& field)
    {
        ImDrawList* dl = g_view.drawList;
        const float vs = g_view.desc.voxelSize;
        for (WindEffect effect : { WindEffect::Smoke, WindEffect::Fire, WindEffect::Petals }) {
            if (!IsActive(effect)) {
                continue;
            }
            const ImU32 color = effect == WindEffect::Smoke ? Color(200.0f, 200.0f, 210.0f, 1.0f)
                              : effect == WindEffect::Fire  ? Color(255.0f, 140.0f, 40.0f, 1.0f)
                                                            : Color(255.0f, 150.0f, 200.0f, 1.0f);
            float offset[3];
            EmitOffset(effect, offset);
            const Renderer::Voxel::WindEmitterSet& sources = Sources(effect);
            for (uint32_t i = 0; i < sources.Count(); ++i) {
                const float* p = sources.Position(i);
                ImVec2 base;
                if (!ProjectToOverlay(g_view.proxy, g_view.origin, g_view.size, p, base)) {
                    continue;
                }
                dl->AddCircle(base, 7.0f, Color(0.0f, 0.0f, 0.0f, 0.8f), 16, 4.0f);
                dl->AddCircle(base, 7.0f, color, 16, 2.0f);
                // Arrow along the horizontal-plus-vertical wind at the emission point, 6 voxels at the overlay's wind speed.
                const float at[3] = { p[0] + offset[0], p[1] + offset[1], p[2] + offset[2] };
                float u[3];
                field.Velocity(at, u);
                const float speed = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
                if (speed < 1e-4f || m_windSpeed <= 0.0f) {
                    continue;
                }
                const float len = 6.0f * vs * (std::min)(speed / m_windSpeed, 2.0f);
                const float tip[3] = { at[0] + u[0] / speed * len, at[1] + u[1] / speed * len, at[2] + u[2] / speed * len };
                ImVec2 a;
                ImVec2 b;
                if (!ProjectToOverlay(g_view.proxy, g_view.origin, g_view.size, at, a) ||
                    !ProjectToOverlay(g_view.proxy, g_view.origin, g_view.size, tip, b)) {
                    continue;
                }
                const float dx = b.x - a.x;
                const float dy = b.y - a.y;
                const float l = std::sqrt(dx * dx + dy * dy);
                dl->AddLine(base, a, color, 1.0f);
                dl->AddLine(a, b, Color(0.0f, 0.0f, 0.0f, 0.8f), 5.0f);
                dl->AddLine(a, b, color, 3.0f);
                if (l > 4.0f) {
                    const float hx = dx / l * 10.0f;
                    const float hy = dy / l * 10.0f;
                    dl->AddTriangleFilled(b, ImVec2(b.x - hx - 0.5f * hy, b.y - hy + 0.5f * hx),
                                          ImVec2(b.x - hx + 0.5f * hy, b.y - hy - 0.5f * hx), color);
                }
            }
        }
    }

    void WindEffectsOverlay::DrawControls(ApplicationCore& app)
    {
        UI::SeparatorText("Wind effects");
        WindFlowOverlay& wind = Tools::GetDebugOverlays(app).GetWindFlowOverlay();
        if (!wind.IsEnabled()) {
            UI::TextDisabled("Turn on the wind overlay first.");
            return;
        }
        if (!wind.HasField()) {
            UI::TextDisabled("Building the wind field around the camera...");
            return;
        }
        bool tracers = wind.TracersVisible();
        if (UI::Checkbox("Show tracers", &tracers)) {
            wind.SetTracersVisible(tracers);
        }
        bool gpu = m_gpuStep.IsOn();
        ImGui::SameLine();
        if (UI::Checkbox("GPU step", &gpu)) {
            m_lastMessage = m_gpuStep.Set(app, gpu);
        }
        ImGui::SameLine();
        bool surface = m_splat.IsSurface();
        if (UI::Checkbox("Iso-surface", &surface)) {
            m_splat.SetSurface(app, surface);
        }
        ImGui::SameLine();
        bool surfaceScene = m_splat.IsSurfaceScene();
        if (UI::Checkbox("Scene mesh", &surfaceScene)) {
            m_lastMessage = m_splat.SetSurfaceScene(app, surfaceScene);
        }
        ImGui::SameLine();
        bool volume = m_splat.IsVolume();
        if (UI::Checkbox("Volume", &volume)) {
            m_splat.SetVolume(app, volume);
        }
        if (tracers) {
            wind.DrawTracerControls();
        }
        if (UI::Button("Smoke here")) {
            m_lastMessage = Add(app, WindEffect::Smoke, WindEffectSettings{});
        }
        ImGui::SameLine();
        if (UI::Button("Fire here")) {
            m_lastMessage = Add(app, WindEffect::Fire, WindEffectSettings{});
        }
        ImGui::SameLine();
        if (UI::Button("Petals here")) {
            m_lastMessage = Add(app, WindEffect::Petals, WindEffectSettings{});
        }
        ImGui::SameLine();
        if (UI::Button("Clear")) {
            StopAll();
            m_lastMessage.clear();
        }
        UI::TextDisabled("Buttons add a source where the camera looks.");

        int placeEffect = static_cast<int>(m_placeEffect);
        UI::Checkbox("Click to place", &m_placing);
        ImGui::SameLine();
        UI::RadioButton("Smoke##place", &placeEffect, static_cast<int>(WindEffect::Smoke));
        ImGui::SameLine();
        UI::RadioButton("Fire##place", &placeEffect, static_cast<int>(WindEffect::Fire));
        ImGui::SameLine();
        UI::RadioButton("Petals##place", &placeEffect, static_cast<int>(WindEffect::Petals));
        m_placeEffect = static_cast<WindEffect>(placeEffect);
        ImGui::SameLine();
        if (UI::Button("Undo")) {
            m_lastMessage = UndoLast(m_placeEffect);
        }
        if (m_placing) {
            UI::TextDisabled("Left-click the scene to add a source (right drag still moves the camera).");
        }
        if (m_lastMessage.rfind("ERR", 0) == 0) {
            UI::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", m_lastMessage.c_str());
        } else if (!m_lastMessage.empty()) {
            UI::TextDisabled("%s", m_lastMessage.c_str());
        }
        UI::TextDisabled("smoke %u  petals %u  burning %u  burnt %u", m_smoke.Count(), m_petals.Count(),
                         m_fire.Stats().burning, m_fire.Stats().burnt);
    }
}
