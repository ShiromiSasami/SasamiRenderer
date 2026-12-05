#include "SurfFoamParticles.h"

import Sasami.Common;

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include "Application/RenderTypes/Ocean.h"

namespace SasamiEngine::Sample::Cinema
{
    namespace
    {
        constexpr float kGravity = 9.81f;
        constexpr float kDerivativeStep = 1.0f / 120.0f;   // s, central differences of the sea
        constexpr float kSprayDrag = 0.6f;                  // 1/s, air drag of spray droplets
        constexpr float kBubbleBuoyancy = 4.0f;             // m/s^2 net upward
        constexpr float kBubbleDrag = 4.0f;                 // 1/s toward the water velocity
        constexpr float kFoamFollow = 2.0f;                 // 1/s, foam relaxes to the surface velocity
        constexpr float kSprayLevel = 0.12f;                // m above the surface -> spray
        constexpr float kBubbleLevel = -0.10f;              // m below the surface -> bubble
        // Base grain radius per kind (m); each grain gets r / ((id mod 5) + 1) as in Akinci et al. 2013.
        constexpr float kRadius[3] = { 0.05f, 0.09f, 0.06f };   // keep equal to SurfFoamMesh
        // Lifetime range per kind (s); all below the 16 s loop so the set repeats after a warm-up loop.
        constexpr float kLifeMin[3] = { 1.0f, 3.0f, 0.8f };
        constexpr float kLifeMax[3] = { 2.0f, 7.0f, 1.6f };
        constexpr float kFadeTime = 1.0f;
        constexpr uint32_t kChunk = 512;   // grains / emitters per ParallelFor job
        constexpr uint8_t kDie = 0;
        constexpr uint8_t kKeep = 1;
        constexpr uint8_t kBurst = 2;
        // Jet drops of a bursting bubble: lifespans below kLifeMin[Spray], which is how a landing drop is told
        // apart from landing spray (it vanishes instead of turning into foam).
        constexpr float kJetLifeMin = 0.35f;
        constexpr float kJetLifeMax = 0.7f;

        // fn(begin, end) over [0, count) in kChunk pieces, in parallel or serially.
        template <typename Fn>
        void ForChunks(bool parallel, uint32_t count, Fn&& fn)
        {
            const uint32_t chunks = (count + kChunk - 1) / kChunk;
            auto body = [&](uint32_t chunk) {
                const uint32_t begin = chunk * kChunk;
                fn(begin, (std::min)(begin + kChunk, count));
            };
            if (parallel && chunks > 1)
            {
                Common::JobSystem::ParallelFor(chunks, [&](uint32_t chunk) { body(chunk); });
            }
            else
            {
                for (uint32_t chunk = 0; chunk < chunks; ++chunk)
                {
                    body(chunk);
                }
            }
        }

        float MsSince(std::chrono::steady_clock::time_point start)
        {
            return float(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        }

        // Ihmsen et al. 2012 eq.1.
        float ClampPotential(float value, float minValue, float maxValue)
        {
            return std::clamp((value - minValue) / (std::max)(maxValue - minValue, 1e-6f), 0.0f, 1.0f);
        }

        // PCG hash, so a spawn depends only on (frame within the loop, emitter, index).
        uint32_t Hash(uint32_t v)
        {
            uint32_t state = v * 747796405u + 2891336453u;
            uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
            return (word >> 22u) ^ word;
        }

        struct Random
        {
            uint32_t state;
            float Next()
            {
                state = Hash(state);
                return float(state >> 8) * (1.0f / 16777216.0f);
            }
            float Range(float a, float b) { return a + (b - a) * Next(); }
        };

        int64_t CellKey(float x, float z, float cell)
        {
            const int64_t ix = int64_t(std::floor(x / cell));
            const int64_t iz = int64_t(std::floor(z / cell));
            return (ix << 32) ^ (iz & 0xffffffff);
        }
    }

    void SurfFoamParticles::Configure(const SurfFoamSettings& settings, const Application::Ocean::OceanSurfaceSettings& ocean,
                                      Application::Ocean::SeaBedFunction seaBed, std::vector<CinemaRock> rocks)
    {
        m_settings = settings;
        m_ocean = ocean;
        m_seaBed = seaBed;
        m_rocks = std::move(rocks);
        m_emitters.clear();
        // Emitters sit on the ocean mesh's rest grid, so they sample the same sea the mesh shows.
        const uint32_t side = ocean.resolution + 1;
        const float step = ocean.size / float(ocean.resolution);
        const float origin = -0.5f * ocean.size;
        for (uint32_t zi = 0; zi < side; ++zi)
        {
            for (uint32_t xi = 0; xi < side; ++xi)
            {
                const float x = origin + step * float(xi);
                const float z = origin + step * float(zi);
                const float depth = seaBed ? -seaBed(x, z) : 100.0f;
                if (depth <= 0.02f)
                {
                    continue;
                }
                const float p[3] = { x, 0.0f, z };
                float normal[3];
                const bool nearRock = RockDistance(m_rocks, p, normal) < settings.rockBand + 0.5f;
                if (!nearRock && depth > settings.shoreDepth)
                {
                    continue;
                }
                const float shoal = std::clamp(depth / (std::max)(ocean.shoalDepth, 1e-3f), 0.15f, 1.0f);
                m_emitters.push_back({ x, z, shoal, depth, nearRock });
            }
        }
        Clear();
    }

    void SurfFoamParticles::Clear()
    {
        m_position.clear();
        m_velocity.clear();
        m_life.clear();
        m_lifeSpan.clear();
        m_radius.clear();
        m_fade.clear();
        m_seed.clear();
        m_stuck.clear();
        m_kind.clear();
        m_stats = {};
        m_stats.candidates = uint32_t(m_emitters.size());
    }

    float SurfFoamParticles::SurfaceHeight(const Application::Ocean::GerstnerWaveSet& waves, float x, float z, float time) const
    {
        const float depth = m_seaBed ? -m_seaBed(x, z) : 100.0f;
        const float shoal = std::clamp(depth / (std::max)(m_ocean.shoalDepth, 1e-3f), 0.15f, 1.0f);
        return waves.Evaluate(x, z, time, shoal).position[1];
    }

    void SurfFoamParticles::SurfaceVelocity(const Application::Ocean::GerstnerWaveSet& waves, float x, float z, float time,
                                            float out[3]) const
    {
        const float depth = m_seaBed ? -m_seaBed(x, z) : 100.0f;
        const float shoal = std::clamp(depth / (std::max)(m_ocean.shoalDepth, 1e-3f), 0.15f, 1.0f);
        const Application::Ocean::GerstnerSample a = waves.Evaluate(x, z, time - kDerivativeStep, shoal);
        const Application::Ocean::GerstnerSample b = waves.Evaluate(x, z, time + kDerivativeStep, shoal);
        for (int c = 0; c < 3; ++c)
        {
            out[c] = (b.position[c] - a.position[c]) / (2.0f * kDerivativeStep);
        }
    }

    void SurfFoamParticles::Step(const Application::Ocean::GerstnerWaveSet& waves, float time, float dt, uint32_t frameInLoop)
    {
        const auto start = std::chrono::steady_clock::now();
        if (dt > 0.0f)
        {
            auto t = std::chrono::steady_clock::now();
            Move(waves, time, dt);
            m_stats.moveMs = MsSince(t);
            t = std::chrono::steady_clock::now();
            ApplyCohesion(dt);
            m_stats.cohesionMs = MsSince(t);
            t = std::chrono::steady_clock::now();
            Spawn(waves, time, dt, frameInLoop);
            m_stats.spawnMs = MsSince(t);
        }
        m_stats.alive = Count();
        m_stats.spray = m_stats.foam = m_stats.bubble = 0;
        m_stats.stuck = 0;
        for (uint8_t stuck : m_stuck)
        {
            m_stats.stuck += stuck;
        }
        for (uint8_t k : m_kind)
        {
            (k == uint8_t(SurfFoamKind::Spray) ? m_stats.spray : k == uint8_t(SurfFoamKind::Foam) ? m_stats.foam : m_stats.bubble)++;
        }
        m_stats.stepMs = MsSince(start);
    }

    void SurfFoamParticles::Spawn(const Application::Ocean::GerstnerWaveSet& waves, float time, float dt, uint32_t frameInLoop)
    {
        const SurfFoamSettings& s = m_settings;
        // Grains each emitter wants this step, evaluated in parallel; appended below in emitter order so the cap
        // cuts the same grains as a serial loop would.
        struct NewGrain
        {
            float p[3];
            float vel[3];
            float life;
            float radius;
            float seed;
            uint8_t kind;
        };
        const uint32_t emitterCount = uint32_t(m_emitters.size());
        std::vector<std::vector<NewGrain>> pending(emitterCount);
        ForChunks(s.parallel, emitterCount, [&](uint32_t begin, uint32_t end) {
            for (uint32_t e = begin; e < end; ++e)
            {
                const Emitter& em = m_emitters[e];
                const Application::Ocean::GerstnerSample prev = waves.Evaluate(em.x, em.z, time - kDerivativeStep, em.shoal);
                const Application::Ocean::GerstnerSample now = waves.Evaluate(em.x, em.z, time, em.shoal);
                const Application::Ocean::GerstnerSample next = waves.Evaluate(em.x, em.z, time + kDerivativeStep, em.shoal);
                float v[3];
                float a[3];
                for (int c = 0; c < 3; ++c)
                {
                    v[c] = (next.position[c] - prev.position[c]) / (2.0f * kDerivativeStep);
                    a[c] = (next.position[c] - 2.0f * now.position[c] + prev.position[c]) / (kDerivativeStep * kDerivativeStep);
                }
                const float speed2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
                const float energy = ClampPotential(0.5f * speed2, s.energyMin, s.energyMax);
                if (energy <= 0.0f)
                {
                    continue;
                }

                float rockNormal[3] = { 0.0f, 1.0f, 0.0f };
                float impact = 0.0f;
                if (em.nearRock)
                {
                    const float distance = RockDistance(m_rocks, now.position, rockNormal);
                    if (distance < s.rockBand)
                    {
                        const float closing = -(v[0] * rockNormal[0] + v[1] * rockNormal[1] + v[2] * rockNormal[2]);
                        const float proximity = 1.0f - std::clamp(distance / s.rockBand, 0.0f, 1.0f);
                        impact = ClampPotential(closing, s.impactMin, s.impactMax) * proximity;
                    }
                }
                float shore = 0.0f;
                if (em.depth < s.shoreDepth && v[1] > 0.0f)
                {
                    // The surface turning hard while rising: a crest steepening as it runs onto the beach.
                    const float accel = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
                    shore = ClampPotential(accel, s.accelMin, s.accelMax) * (1.0f - em.depth / s.shoreDepth);
                }
                // Ihmsen et al. 2012 eq.8.
                const float expected = energy * (s.rockImpactRate * impact + s.shoreBreakRate * shore) * dt;
                if (expected <= 0.0f)
                {
                    continue;
                }
                Random rng{ Hash(frameInLoop * 7919u + e * 104729u + 17u) };
                uint32_t n = uint32_t(expected);
                if (rng.Next() < expected - float(n))
                {
                    ++n;
                }
                for (uint32_t k = 0; k < n && k < s.maxParticles; ++k)
                {
                    const uint32_t id = Hash(frameInLoop * 31u + e * 131u + k);
                    // Cylinder around the emitter (the paper puts it along the fluid velocity).
                    const float angle = rng.Range(0.0f, 6.2831853f);
                    const float r = 0.45f * std::sqrt(rng.Next());
                    float p[3] = { now.position[0] + r * std::cos(angle), now.position[1] + rng.Range(-0.05f, 0.15f),
                                   now.position[2] + r * std::sin(angle) };
                    float vel[3];
                    const bool fromRock = impact > shore;
                    if (fromRock && s.fizz)
                    {
                        // Splash back off the rock: the incoming water reflected about the rock normal, pushed
                        // out along the normal and lifted a little, at a speed that grows with the impact.
                        const float vn = v[0] * rockNormal[0] + v[1] * rockNormal[1] + v[2] * rockNormal[2];
                        float dir[3];
                        float reflected[3];
                        float reflectedLength = 0.0f;
                        for (int c = 0; c < 3; ++c)
                        {
                            reflected[c] = v[c] - 2.0f * vn * rockNormal[c];
                            reflectedLength += reflected[c] * reflected[c];
                        }
                        reflectedLength = std::sqrt(reflectedLength);
                        float dirLength = 0.0f;
                        for (int c = 0; c < 3; ++c)
                        {
                            const float r = reflectedLength > 1e-4f ? reflected[c] / reflectedLength : 0.0f;
                            dir[c] = 0.6f * r + rockNormal[c] + rng.Range(-0.35f, 0.35f);
                        }
                        dir[1] += s.rockSplashUp;
                        for (int c = 0; c < 3; ++c)
                        {
                            dirLength += dir[c] * dir[c];
                        }
                        dirLength = (std::max)(std::sqrt(dirLength), 1e-4f);
                        const float speed = rng.Range(1.5f, 4.5f) * (0.4f + impact);
                        for (int c = 0; c < 3; ++c)
                        {
                            vel[c] = dir[c] / dirLength * speed;
                            p[c] += rockNormal[c] * 0.15f;
                        }
                    }
                    else if (fromRock)
                    {
                        // Bounce off the rock and up: the sheet of water that climbs the face and bursts.
                        const float vn = v[0] * rockNormal[0] + v[1] * rockNormal[1] + v[2] * rockNormal[2];
                        const float up = rng.Range(1.5f, 4.5f) * (0.4f + impact);
                        for (int c = 0; c < 3; ++c)
                        {
                            vel[c] = v[c] - 1.6f * vn * rockNormal[c] + rng.Range(-0.8f, 0.8f);
                        }
                        vel[1] += up;
                        for (int c = 0; c < 3; ++c)
                        {
                            p[c] += rockNormal[c] * 0.15f;
                        }
                    }
                    else
                    {
                        for (int c = 0; c < 3; ++c)
                        {
                            vel[c] = v[c] + rng.Range(-0.4f, 0.4f);
                        }
                        vel[1] += rng.Range(0.3f, 1.6f) * shore;
                    }
                    const float bubbleShare = (s.fizz && fromRock) ? s.fizzBubbleShare : 0.25f;
                    const bool thrown = (fromRock && s.fizz)
                        ? vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2] > 1.6f * 1.6f && vel[1] > 0.4f
                        : vel[1] > 1.2f;
                    const SurfFoamKind kind = thrown ? SurfFoamKind::Spray
                                            : (rng.Next() < bubbleShare ? SurfFoamKind::Bubble : SurfFoamKind::Foam);
                    if (kind == SurfFoamKind::Bubble)
                    {
                        p[1] = now.position[1] - rng.Range(0.1f, 0.5f);
                    }
                    const float seed = float(Hash(id ^ 0x9e3779b9u) >> 8) * (1.0f / 16777216.0f);
                    const uint32_t ki = uint32_t(kind);
                    const float life = rng.Range(kLifeMin[ki], kLifeMax[ki]);
                    // Size jitter of Akinci et al. 2013: r / ((id mod 5) + 1).
                    pending[e].push_back({ { p[0], p[1], p[2] }, { vel[0], vel[1], vel[2] }, life,
                                           1.0f / float(id % 5u + 1u), seed, uint8_t(kind) });
                }
            }
        });
        uint32_t spawned = 0;
        for (const std::vector<NewGrain>& grains : pending)
        {
            for (const NewGrain& g : grains)
            {
                if (Count() >= s.maxParticles)
                {
                    break;
                }
                AppendGrain(g.p, g.vel, g.life, g.radius, g.seed, SurfFoamKind(g.kind));
                ++spawned;
            }
        }
        m_stats.spawnedLastStep = spawned;
    }

    void SurfFoamParticles::AppendGrain(const float p[3], const float v[3], float life, float radius, float seed,
                                        SurfFoamKind kind)
    {
        m_position.insert(m_position.end(), p, p + 3);
        m_velocity.insert(m_velocity.end(), v, v + 3);
        m_life.push_back(life);
        m_lifeSpan.push_back(life);
        m_radius.push_back(radius);
        m_fade.push_back(1.0f);
        m_seed.push_back(seed);
        m_kind.push_back(uint8_t(kind));
        m_stuck.push_back(0);
    }

    void SurfFoamParticles::Move(const Application::Ocean::GerstnerWaveSet& waves, float time, float dt)
    {
        const uint32_t count = Count();
        std::vector<uint8_t> keep(count, 0);
        ForChunks(m_settings.parallel, count, [&](uint32_t begin, uint32_t end) {
            for (uint32_t i = begin; i < end; ++i)
            {
                keep[i] = MoveOne(waves, time, dt, i);
            }
        });
        // Jet drops of the burst bubbles, gathered serially in index order (so serial and parallel runs agree)
        // before the compaction moves the grains.
        struct Drop
        {
            float p[3];
            float v[3];
            float life;
            float radius;
            float seed;
        };
        std::vector<Drop> drops;
        uint32_t bursts = 0;
        for (uint32_t i = 0; i < count; ++i)
        {
            if (keep[i] != kBurst)
            {
                continue;
            }
            ++bursts;
            Random rng{ Hash(uint32_t(m_seed[i] * 16777216.0f) ^ Hash(uint32_t(time * 1000.0f) + i)) };
            const uint32_t n = rng.Next() < 0.5f ? 1u : 2u;
            for (uint32_t k = 0; k < n; ++k)
            {
                Drop d;
                for (int c = 0; c < 3; ++c)
                {
                    d.p[c] = m_position[size_t(i) * 3 + c];
                }
                d.v[0] = m_velocity[size_t(i) * 3] + rng.Range(-0.35f, 0.35f);
                d.v[1] = rng.Range(1.0f, 2.2f);
                d.v[2] = m_velocity[size_t(i) * 3 + 2] + rng.Range(-0.35f, 0.35f);
                d.life = rng.Range(kJetLifeMin, kJetLifeMax);
                d.radius = rng.Range(0.2f, 0.4f);
                d.seed = rng.Next();
                drops.push_back(d);
            }
        }
        for (uint8_t& k : keep)
        {
            k = k == kKeep ? 1 : 0;
        }
        Compact(keep);
        for (const Drop& d : drops)
        {
            if (Count() >= m_settings.maxParticles)
            {
                break;
            }
            AppendGrain(d.p, d.v, d.life, d.radius, d.seed, SurfFoamKind::Spray);
        }
        m_stats.burstLastStep = bursts;
        m_stats.jetDropsLastStep = uint32_t(drops.size());
    }

    uint8_t SurfFoamParticles::MoveOne(const Application::Ocean::GerstnerWaveSet& waves, float time, float dt, size_t i)
    {
        m_life[i] -= dt;
        if (m_life[i] <= 0.0f)
        {
            return kDie;
        }
        float* p = &m_position[i * 3];
        float* v = &m_velocity[i * 3];
        if (m_stuck[i])
        {
            // Clinging to a rock: creep down the face, re-seat on it, and wash off once the water covers it.
            if (p[1] < SurfaceHeight(waves, p[0], p[2], time) - 0.02f)
            {
                return kDie;
            }
            float normal[3];
            RockDistance(m_rocks, p, normal);
            // Downhill tangent = -(up - (up.n) n).
            float down[3] = { normal[1] * normal[0], normal[1] * normal[1] - 1.0f, normal[1] * normal[2] };
            const float downLength = std::sqrt(down[0] * down[0] + down[1] * down[1] + down[2] * down[2]);
            if (downLength > 1e-4f)
            {
                for (int c = 0; c < 3; ++c)
                {
                    p[c] += down[c] / downLength * m_settings.dripSpeed * dt;
                }
            }
            const float distance = RockDistance(m_rocks, p, normal);
            for (int c = 0; c < 3; ++c)
            {
                p[c] -= normal[c] * distance;
            }
            // Fades over the whole cling time, not the last kFadeTime, so the grain does not shrink on contact.
            m_fade[i] = std::clamp(m_life[i] / (std::max)(m_settings.stickLifeMax, 1e-3f), 0.0f, 1.0f);
            return kKeep;
        }
        const float surface = SurfaceHeight(waves, p[0], p[2], time);
        const float bed = m_seaBed ? m_seaBed(p[0], p[2]) : -100.0f;
        if (surface <= bed + 0.02f && p[1] <= bed + 0.05f)
        {
            // Stranded on dry sand.
            return kDie;
        }
        const float above = p[1] - surface;
        SurfFoamKind kind = above > kSprayLevel ? SurfFoamKind::Spray
                          : above < kBubbleLevel ? SurfFoamKind::Bubble : SurfFoamKind::Foam;
        if (kind == SurfFoamKind::Foam && m_settings.fizz)
        {
            if (SurfFoamKind(m_kind[i]) == SurfFoamKind::Bubble && m_seed[i] < m_settings.burstShare)
            {
                return kBurst;
            }
            if (SurfFoamKind(m_kind[i]) == SurfFoamKind::Spray && m_lifeSpan[i] < kLifeMin[0])
            {
                // A landing jet drop just rejoins the water.
                return kDie;
            }
        }
        if (kind != SurfFoamKind(m_kind[i]) && kind == SurfFoamKind::Foam)
        {
            // Spray landing / a bubble surfacing becomes foam with a fresh foam lifetime.
            const float life = kLifeMin[1] + (kLifeMax[1] - kLifeMin[1]) * (m_radius[i]);
            m_life[i] = (std::max)(m_life[i], life);
            m_lifeSpan[i] = (std::max)(m_lifeSpan[i], m_life[i]);
        }
        m_kind[i] = uint8_t(kind);

        if (kind == SurfFoamKind::Spray)
        {
            const float drag = std::exp(-kSprayDrag * dt);
            v[0] *= drag;
            v[2] *= drag;
            v[1] = v[1] * drag - kGravity * dt;
        }
        else
        {
            float water[3];
            SurfaceVelocity(waves, p[0], p[2], time, water);
            if (kind == SurfFoamKind::Bubble)
            {
                const float k = 1.0f - std::exp(-kBubbleDrag * dt);
                for (int c = 0; c < 3; ++c)
                {
                    v[c] += (water[c] - v[c]) * k;
                }
                v[1] += kBubbleBuoyancy * dt;
            }
            else
            {
                const float follow = m_settings.fizz ? m_settings.foamFollow : kFoamFollow;
                const float k = 1.0f - std::exp(-follow * dt);
                v[0] += (water[0] - v[0]) * k;
                v[2] += (water[2] - v[2]) * k;
                v[1] = 0.0f;
            }
        }
        for (int c = 0; c < 3; ++c)
        {
            p[c] += v[c] * dt;
        }
        if (kind == SurfFoamKind::Foam)
        {
            // Riding the surface: half a grain above it so the water does not swallow it. With fizz a young
            // grain sits higher (a heap of fresh foam) and settles into the film as it ages.
            float heap = 0.0f;
            if (m_settings.fizz)
            {
                const float youth = std::clamp(m_life[i] / (std::max)(m_lifeSpan[i], 1e-3f), 0.0f, 1.0f);
                heap = m_settings.heapHeight * youth * youth * (0.5f + 0.5f * m_seed[i]);
            }
            p[1] = SurfaceHeight(waves, p[0], p[2], time) + 0.3f * kRadius[1] * m_radius[i] + heap;
        }
        // Rocks are solid: push out and drop the inward velocity.
        float normal[3];
        const float distance = RockDistance(m_rocks, p, normal);
        if (distance < 0.0f && m_settings.fizz && kind != SurfFoamKind::Bubble)
        {
            // Splat: stick on the surface where it hit and fade out.
            for (int c = 0; c < 3; ++c)
            {
                p[c] -= normal[c] * distance;
                v[c] = 0.0f;
            }
            m_stuck[i] = 1;   // keeps its kind: a drop becomes a water film, foam a foam patch (SurfFoamSprites)
            const float stickLife = m_settings.stickLifeMin + (m_settings.stickLifeMax - m_settings.stickLifeMin) * m_seed[i];
            m_life[i] = (std::min)(m_life[i], stickLife);
        }
        else if (distance < 0.0f)
        {
            const float vn = v[0] * normal[0] + v[1] * normal[1] + v[2] * normal[2];
            for (int c = 0; c < 3; ++c)
            {
                p[c] -= normal[c] * distance;
                if (vn < 0.0f)
                {
                    v[c] -= vn * normal[c];
                }
            }
        }
        if (p[1] < bed)
        {
            p[1] = bed;
            v[1] = (std::max)(v[1], 0.0f);
        }
        m_fade[i] = std::clamp(m_life[i] / kFadeTime, 0.0f, 1.0f);
        return kKeep;
    }

    void SurfFoamParticles::ApplyCohesion(float dt)
    {
        const float radius = m_settings.cohesionRadius;
        if (radius <= 0.0f || m_settings.cohesionStrength <= 0.0f)
        {
            return;
        }
        std::unordered_map<int64_t, std::vector<uint32_t>> cells;
        for (uint32_t i = 0; i < m_kind.size(); ++i)
        {
            if (m_kind[i] == uint8_t(SurfFoamKind::Foam))
            {
                cells[CellKey(m_position[i * 3], m_position[i * 3 + 2], radius)].push_back(i);
            }
        }
        const float radius2 = radius * radius;
        // Reads positions only and writes velocity i only, so chunks are independent.
        ForChunks(m_settings.parallel, Count(), [&](uint32_t begin, uint32_t end) {
            for (uint32_t i = begin; i < end; ++i)
            {
                if (m_kind[i] != uint8_t(SurfFoamKind::Foam) || m_stuck[i])
                {
                    continue;
                }
                const float x = m_position[i * 3];
                const float z = m_position[i * 3 + 2];
                float pull[2] = { 0.0f, 0.0f };
                uint32_t neighbours = 0;
                for (int dz = -1; dz <= 1; ++dz)
                {
                    for (int dx = -1; dx <= 1; ++dx)
                    {
                        const auto it = cells.find(CellKey(x + float(dx) * radius, z + float(dz) * radius, radius));
                        if (it == cells.end())
                        {
                            continue;
                        }
                        for (uint32_t j : it->second)
                        {
                            if (j == i)
                            {
                                continue;
                            }
                            const float ox = m_position[j * 3] - x;
                            const float oz = m_position[j * 3 + 2] - z;
                            const float d2 = ox * ox + oz * oz;
                            if (d2 < radius2 && d2 > 1e-8f)
                            {
                                // Pull toward the neighbour, fading to 0 at the radius.
                                const float w = 1.0f - std::sqrt(d2) / radius;
                                pull[0] += ox * w;
                                pull[1] += oz * w;
                                ++neighbours;
                            }
                        }
                    }
                }
                if (neighbours > 0)
                {
                    m_velocity[i * 3] += m_settings.cohesionStrength * pull[0] / float(neighbours) * dt;
                    m_velocity[i * 3 + 2] += m_settings.cohesionStrength * pull[1] / float(neighbours) * dt;
                }
            }
        });
    }

    void SurfFoamParticles::Compact(const std::vector<uint8_t>& keep)
    {
        // Stable: survivors keep their order, so serial and parallel runs stay equal.
        size_t out = 0;
        for (size_t i = 0; i < keep.size(); ++i)
        {
            if (!keep[i])
            {
                continue;
            }
            if (out != i)
            {
                for (int c = 0; c < 3; ++c)
                {
                    m_position[out * 3 + c] = m_position[i * 3 + c];
                    m_velocity[out * 3 + c] = m_velocity[i * 3 + c];
                }
                m_life[out] = m_life[i];
                m_lifeSpan[out] = m_lifeSpan[i];
                m_radius[out] = m_radius[i];
                m_fade[out] = m_fade[i];
                m_seed[out] = m_seed[i];
                m_kind[out] = m_kind[i];
                m_stuck[out] = m_stuck[i];
            }
            ++out;
        }
        m_position.resize(out * 3);
        m_velocity.resize(out * 3);
        m_life.resize(out);
        m_lifeSpan.resize(out);
        m_radius.resize(out);
        m_fade.resize(out);
        m_seed.resize(out);
        m_kind.resize(out);
        m_stuck.resize(out);
    }

    uint32_t SurfFoamParticles::CheckParallel(const SurfFoamParticles& source, const Application::Ocean::GerstnerWaveSet& waves,
                                              float fps, uint32_t steps, uint32_t& alive)
    {
        SurfFoamParticles serial = source;
        SurfFoamParticles parallel = source;
        serial.Clear();
        parallel.Clear();
        serial.m_settings.parallel = false;
        parallel.m_settings.parallel = true;
        const float dt = 1.0f / (std::max)(fps, 1.0f);
        for (uint32_t step = 0; step < steps; ++step)
        {
            const float time = dt * float(step + 1);
            serial.Step(waves, time, dt, step + 1);
            parallel.Step(waves, time, dt, step + 1);
        }
        alive = serial.Count();
        if (serial.Count() != parallel.Count())
        {
            return (std::max)(1u, uint32_t(std::abs(int64_t(serial.Count()) - int64_t(parallel.Count()))));
        }
        auto diff = [](const auto& a, const auto& b) {
            uint32_t n = 0;
            for (size_t i = 0; i < a.size(); ++i)
            {
                n += std::memcmp(&a[i], &b[i], sizeof(a[i])) != 0 ? 1u : 0u;
            }
            return n;
        };
        return diff(serial.m_position, parallel.m_position) + diff(serial.m_velocity, parallel.m_velocity)
             + diff(serial.m_life, parallel.m_life) + diff(serial.m_lifeSpan, parallel.m_lifeSpan)
             + diff(serial.m_radius, parallel.m_radius) + diff(serial.m_fade, parallel.m_fade)
             + diff(serial.m_seed, parallel.m_seed)
             + diff(serial.m_kind, parallel.m_kind) + diff(serial.m_stuck, parallel.m_stuck);
    }
}
