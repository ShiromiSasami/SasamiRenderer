#include "CinemaSurfFoam.h"

#include "ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/RenderTypes/Graphics.h"
#include "Application/RenderTypes/Materials.h"
#include "Object/StaticModel.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include "Application/RenderTypes/Ocean.h"

namespace SasamiEngine::Sample::Cinema
{
    namespace
    {
        double NowMs()
        {
            using Clock = std::chrono::steady_clock;
            return std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count();
        }
    }

    void CinemaSurfFoam::Init(ApplicationCore& app, const Application::Ocean::OceanSurfaceSettings& ocean,
                              Application::Ocean::SeaBedFunction seaBed, std::vector<CinemaRock> rocks)
    {
        m_particles.Configure(SurfFoamSettings{}, ocean, seaBed, std::move(rocks));
        {
            // Bounds of every grain: the rock / surf strip plus spray headroom.
            const float boundsMin[3] = { 0.0f, -7.0f, -0.5f * ocean.size };
            const float boundsMax[3] = { 30.0f, 8.0f, 0.5f * ocean.size };
            m_mesh.Configure(boundsMin, boundsMax);
        }
        m_sprites.Configure(SurfFoamMesh::kMaxDrawn);
        m_spritesReady = app.SetFoamSpriteCapacity(m_sprites.Capacity());
        m_model = app.CreateStaticModel();
        if (m_model)
        {
            // Lit white grains; a little emission keeps the sun-facing-away side from going black (no ambient).
            SurfaceMaterial foam = MakeOpaqueSurfaceMaterial(1.0f, 1.0f, 1.0f, 0.6f, 0.0f);
            foam.emissive[0] = foam.emissive[1] = foam.emissive[2] = 0.25f;
            m_model->AddStaticMesh(m_mesh.GetMesh(), foam);
            m_model->SetDynamicVertices(0, true);
        }
    }

    void CinemaSurfFoam::Step(const Application::Ocean::GerstnerWaveSet& waves, float time, float dt, float loopSeconds,
                              float fps)
    {
        if (!m_enabled)
        {
            return;
        }
        const uint32_t loopFrames = (std::max)(1u, uint32_t(std::lround(loopSeconds * fps)));
        const uint32_t frameInLoop = uint32_t(std::lround(time * fps)) % loopFrames;
        m_particles.Step(waves, time, dt, frameInLoop);
    }

    void CinemaSurfFoam::WriteVertices(ApplicationCore& app)
    {
        if (!m_model)
        {
            return;
        }
        const double start = NowMs();
        const bool sprites = m_useSprites && m_spritesReady;
        if (m_enabled && !sprites)
        {
            m_mesh.Update(m_particles);
        }
        else
        {
            m_mesh.Update(SurfFoamParticles{});
        }
        if (m_spritesReady)
        {
            m_sprites.Update(m_enabled && sprites ? m_particles : SurfFoamParticles{});
            app.UpdateFoamSprites(m_sprites.Vertices().data(), m_sprites.Vertices().size(), m_sprites.Live());
        }
        const Mesh& mesh = m_mesh.GetMesh();
        if (!app.SubmittedMeshHasVertexCount(m_meshIndex, mesh.vertices.size()))
        {
            m_meshIndex = app.FindSubmittedMesh(mesh);
        }
        if (m_meshIndex == SIZE_MAX)
        {
            return;
        }
        if (m_mesh.DirtyVertexCount() > 0)
        {
            app.UpdateStaticMeshDynamicVertices(m_meshIndex, mesh.vertices.data(), mesh.vertices.size(), 0,
                                                m_mesh.DirtyVertexCount());
        }
        // Only the live grains are drawn (8 triangles each).
        app.SetStaticMeshDrawIndexCount(m_meshIndex, size_t((std::max)(m_mesh.Drawn(), 1u)) * 24);
        m_pushMs = float(NowMs() - start);
    }

    std::string CinemaSurfFoam::Command(ApplicationCore& app, const std::vector<std::string>& args,
                                        const Application::Ocean::GerstnerWaveSet& waves, float fps)
    {
        Application::Graphics::FoamThicknessSettings thick = app.GetFoamThicknessComposite();
        if (args.size() >= 2 && args[0] == "thick")
        {
            // Stage 4b-2b-2: Akinci 2013 thickness -> sigmoid composite for the foam grains.
            for (size_t a = 1; a < args.size(); ++a)
            {
                if (args[a] == "0" || args[a] == "1")
                {
                    thick.enabled = (args[a] == "1");
                    continue;
                }
                std::map<std::string, std::string> values;
                if (!Debug::ParseKeyValues({ args[a] }, { "k", "t0" }, values))
                {
                    return "ERR usage: cinema.surf thick 0|1 [k=K] [t0=T]";
                }
                for (const auto& [key, text] : values)
                {
                    const std::optional<float> parsed = Debug::ParseFloat(text);
                    if (!parsed || *parsed <= 0.0f)
                    {
                        return "ERR bad " + key;
                    }
                    (key == "k" ? thick.sharpness : thick.midpoint) = *parsed;
                }
            }
            app.SetFoamThicknessComposite(thick);
            thick = app.GetFoamThicknessComposite();
        }
        else if (args.size() == 2 && args[0] == "draw" && (args[1] == "sprite" || args[1] == "mesh"))
        {
            m_useSprites = (args[1] == "sprite");
        }
        else if (args.size() == 2 && args[0] == "parallel" && (args[1] == "0" || args[1] == "1"))
        {
            m_particles.MutableSettings().parallel = (args[1] == "1");
        }
        else if (args.size() == 2 && args[0] == "fizz" && (args[1] == "0" || args[1] == "1"))
        {
            m_particles.MutableSettings().fizz = (args[1] == "1");
        }
        else if (args.size() == 1 && args[0] == "spritecheck")
        {
            // Stage 4b-2b: the flat cell table + ParallelFor density against the 4b-2 hash-map grid, on the
            // live grains (exact equality expected: same cells, same distance test, same float ops).
            SurfFoamSprites probe;
            probe.Configure(m_sprites.Capacity());
            probe.Update(m_particles);
            const auto start = std::chrono::steady_clock::now();
            const std::vector<float> reference = SurfFoamSprites::ReferenceDensity(m_particles, probe.Live());
            const float referenceMs = float(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            uint32_t mismatch = 0;
            for (size_t i = 0; i < reference.size(); ++i)
            {
                mismatch += reference[i] != probe.Density()[i] ? 1u : 0u;
            }
            char buffer[200];
            std::snprintf(buffer, sizeof(buffer), "%s grains=%u mismatch=%u densityMs=%.2f referenceMs=%.2f",
                mismatch == 0 ? "OK" : "FAIL", probe.Live(), mismatch, probe.LastDensityMs(), referenceMs);
            return buffer;
        }
        else if (!args.empty() && args[0] == "check")
        {
            // Serial vs parallel from empty over N steps (default 120, i.e. 4 s at 30 fps; keep it under the 5 s timeout).
            // At most 200: serial + parallel cost about 15-20 ms a step at 6-8k grains (Docs/Notes/cinemaapp.md).
            uint32_t steps = 120;
            if (args.size() >= 2)
            {
                const std::optional<uint32_t> parsed = args.size() == 2 ? Debug::ParseUintInRange(args[1], 1, 200) : std::nullopt;
                if (!parsed)
                {
                    return "ERR usage: cinema.surf check [steps 1..200]";
                }
                steps = *parsed;
            }
            const double start = NowMs();
            uint32_t alive = 0;
            const uint32_t mismatch = SurfFoamParticles::CheckParallel(m_particles, waves, fps, steps, alive);
            char buffer[160];
            std::snprintf(buffer, sizeof(buffer), "OK steps=%u alive=%u mismatch=%u ms=%.0f", steps, alive, mismatch,
                          NowMs() - start);
            return buffer;
        }
        else if (args.size() == 1 && (args[0] == "0" || args[0] == "1"))
        {
            m_enabled = (args[0] == "1");
            if (!m_enabled)
            {
                m_particles.Clear();
            }
        }
        else if (!args.empty() && args[0] != "status")
        {
            std::map<std::string, std::string> values;
            if (!Debug::ParseKeyValues(args, { "rock", "shore", "cohesion", "radius" }, values))
            {
                return "ERR usage: cinema.surf 0|1|status | draw sprite|mesh | [rock=K] [shore=K] [cohesion=S] [radius=R]";
            }
            SurfFoamSettings& s = m_particles.MutableSettings();
            const std::pair<const char*, float*> keys[] = {
                { "rock", &s.rockImpactRate }, { "shore", &s.shoreBreakRate },
                { "cohesion", &s.cohesionStrength }, { "radius", &s.cohesionRadius },
            };
            for (const auto& [key, target] : keys)
            {
                const auto it = values.find(key);
                if (it == values.end())
                {
                    continue;
                }
                const std::optional<float> parsed = Debug::ParseFloat(it->second);
                if (!parsed || *parsed < 0.0f)
                {
                    return std::string("ERR bad ") + key;
                }
                *target = *parsed;
            }
        }
        const SurfFoamStats& st = m_particles.Stats();
        const SurfFoamSettings& s = m_particles.MutableSettings();
        char buffer[512];
        std::snprintf(buffer, sizeof(buffer),
            "OK draw=%s spriteMs=%.2f (density %.2f) surf=%d emitters=%u alive=%u spray=%u foam=%u bubble=%u spawned=%u burst=%u jet=%u stuck=%u fizz=%d drawn=%u stepMs=%.2f (move %.2f cohesion %.2f spawn %.2f) parallel=%d pushMs=%.2f rock=%.0f shore=%.0f cohesion=%.2f radius=%.2f thick=%d k=%.2f t0=%.2f",
            (m_useSprites && m_spritesReady) ? "sprite" : "mesh", m_sprites.LastMs(), m_sprites.LastDensityMs(),
            m_enabled ? 1 : 0, st.candidates, st.alive, st.spray, st.foam, st.bubble, st.spawnedLastStep, st.burstLastStep, st.jetDropsLastStep, st.stuck, s.fizz ? 1 : 0,
            m_mesh.Drawn(), st.stepMs, st.moveMs, st.cohesionMs, st.spawnMs, s.parallel ? 1 : 0, m_pushMs, s.rockImpactRate, s.shoreBreakRate,
            s.cohesionStrength, s.cohesionRadius, thick.enabled ? 1 : 0, thick.sharpness, thick.midpoint);
        return buffer;
    }
}
