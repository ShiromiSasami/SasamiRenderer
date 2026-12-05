#pragma once

#include "CinemaRocks.h"
#include "Application/RenderTypes/Ocean.h"

#include <cstdint>
#include <vector>

namespace SasamiEngine::Sample::Cinema
{
    enum class SurfFoamKind : uint8_t
    {
        Spray = 0,   // thrown clear of the water: gravity + air drag
        Foam = 1,    // riding the surface
        Bubble = 2,  // under the surface: rises
    };

    struct SurfFoamSettings
    {
        // Ihmsen et al. 2012 eq.1 clamp ranges (the paper gives none for our terms; these are fitted to the ~1 m
        // cinema swell, whose surface moves at ~0.3-1 m/s), with the paper's trapped-air / wave-crest terms replaced by
        // terms a height field can evaluate (see SurfFoamParticles):
        float impactMin = 0.05f, impactMax = 0.8f;   // m/s, closing speed toward a rock, max(0, -v.n)
        float accelMin = 0.3f, accelMax = 1.5f;     // m/s^2, |dv/dt| of the surface (Houdini Whitewater's criterion)
        float energyMin = 0.01f, energyMax = 0.4f;  // J/kg, 0.5 |v|^2
        float rockImpactRate = 2500.0f;    // k for the impact term (particles/s per candidate at I = 1)
        float shoreBreakRate = 120.0f;     // k for the shore-break term
        float rockBand = 0.7f;            // m; candidates within this distance of a rock feel it
        float shoreDepth = 1.2f;          // m; shallower candidates can break on the beach
        float cohesionRadius = 0.35f;     // m; foam grains within it pull together (our deviation)
        float cohesionStrength = 2.5f;    // 1/s^2
        uint32_t maxParticles = 24000;
        // Fizz (2026-10-29, ours): rock impacts put more of their grains under water as small bubbles; a
        // bubble that reaches the surface bursts (dies) and throws 1-2 jet drops up (Lhuissier & Villermaux
        // 2012 describe film and jet drops of bursting bubbles; counts and speeds here are by eye). Fresh foam
        // sits as a low heap above the surface and settles as it ages. Off = the 4b-2 behaviour.
        bool fizz = true;
        float fizzBubbleShare = 0.6f;   // share of non-spray rock grains born as bubbles (4b-2: 0.25)
        float burstShare = 0.75f;       // share of surfacing bubbles that burst instead of turning into foam
        float heapHeight = 0.07f;       // m, extra lift of a just-born foam grain
        // Rock contact with fizz (2026-10-29, ours, by eye; user: drops should splat and cling, not roll off):
        // a spray drop or foam grain that touches a rock sticks where it hit (velocity 0), creeps down at
        // most dripSpeed, and fades within stickLifeMin..stickLifeMax s; a wave covering it washes it off.
        // Spray born at a rock leaves along the reflected incoming water direction and the rock normal
        // instead of mostly straight up. Foam follows the surface water more loosely (foamFollow, 4b-2: 2).
        float stickLifeMin = 0.3f;      // s
        float stickLifeMax = 0.8f;      // s
        float dripSpeed = 0.03f;        // m/s down the rock face while stuck
        float foamFollow = 0.8f;        // 1/s
        float rockSplashUp = 0.45f;     // weight of world up in the rock splash direction (normal = 1)
        // Move / cohesion / spawn evaluation runs in ParallelFor chunks; the result equals the serial run bit for
        // bit (per-item work is independent, removals and appends are applied serially in index order).
        bool parallel = true;
    };

    struct SurfFoamStats
    {
        uint32_t candidates = 0;
        uint32_t alive = 0;
        uint32_t spray = 0;
        uint32_t foam = 0;
        uint32_t bubble = 0;
        uint32_t spawnedLastStep = 0;
        uint32_t burstLastStep = 0;     // bubbles that burst at the surface this step
        uint32_t jetDropsLastStep = 0;
        uint32_t stuck = 0;             // grains clinging to a rock
        float stepMs = 0.0f;
        float moveMs = 0.0f;
        float cohesionMs = 0.0f;
        float spawnMs = 0.0f;
    };

    // Whitewater for the looping cinema sea, after Ihmsen, Akinci, Akinci & Teschner 2012 ("Unified spray,
    // foam and air bubbles for particle-based fluids"): a per-point potential gives the number of diffuse
    // particles to spawn (eq.8 n = I_k (k_a I_a + k_b I_b) dt, each I clamped by eq.1), and particles are
    // spray / foam / bubble with the paper's three motion rules. Deviations, all ours:
    //   - The emitters are fixed sea points near the rocks and in the surf, not fluid particles. Their
    //     potentials come from the Gerstner sea itself: rock impact = closing speed of the surface toward the
    //     rock normal, shore break = |acceleration| of the surface (SideFX Houdini Whitewater: a sudden change
    //     of direction such as a wave hitting a rock), kinetic energy as in the paper.
    //   - Kind comes from the height above the local sea surface instead of the fluid-neighbour count.
    //   - Foam grains within cohesionRadius pull toward each other, so they gather into clumps and lace
    //     ("cohesion" in Ubisoft's description of the Black Flag Resynced foam; no published formula).
    //   - The surface height under a particle is the Gerstner height at its x,z (horizontal displacement
    //     ignored).
    // Looping: spawn randomness is seeded by (frame within the loop, emitter), and every lifetime is shorter
    // than the loop, so after one warm-up loop the particle set repeats with the loop (up to float order).
    class SurfFoamParticles
    {
    public:
        void Configure(const SurfFoamSettings& settings, const Application::Ocean::OceanSurfaceSettings& ocean,
                       Application::Ocean::SeaBedFunction seaBed, std::vector<CinemaRock> rocks);
        void Clear();
        // Runs `steps` steps from empty once serially and once in parallel and compares every array bit for bit.
        // Returns the number of differing values (0 = identical); `alive` gets the final grain count.
        static uint32_t CheckParallel(const SurfFoamParticles& source, const Application::Ocean::GerstnerWaveSet& waves, float fps,
                                      uint32_t steps, uint32_t& alive);
        // Advances by dt to `time` (seconds within the loop); frameInLoop seeds the spawns.
        void Step(const Application::Ocean::GerstnerWaveSet& waves, float time, float dt, uint32_t frameInLoop);

        uint32_t Count() const { return static_cast<uint32_t>(m_kind.size()); }
        const std::vector<float>& Positions() const { return m_position; }   // xyz per particle
        const std::vector<float>& Velocities() const { return m_velocity; }  // xyz per particle, m/s
        const std::vector<uint8_t>& Kinds() const { return m_kind; }         // SurfFoamKind
        const std::vector<float>& Radii() const { return m_radius; }
        const std::vector<float>& Fade() const { return m_fade; }            // 0..1, shrinks the grain at end of life
        const std::vector<float>& Seeds() const { return m_seed; }           // 0..1, fixed at spawn
        const std::vector<float>& Life() const { return m_life; }            // seconds left
        const std::vector<float>& LifeSpan() const { return m_lifeSpan; }
        const std::vector<uint8_t>& Stuck() const { return m_stuck; }       // 1 = clinging to a rock
        const SurfFoamStats& Stats() const { return m_stats; }
        SurfFoamSettings& MutableSettings() { return m_settings; }
        const SurfFoamSettings& Settings() const { return m_settings; }
        const std::vector<CinemaRock>& Rocks() const { return m_rocks; }

    private:
        struct Emitter
        {
            float x;
            float z;
            float shoal;      // Gerstner amplitude scale at this point (OceanSurfaceMesh's shoaling)
            float depth;
            bool nearRock;
        };

        float SurfaceHeight(const Application::Ocean::GerstnerWaveSet& waves, float x, float z, float time) const;
        void SurfaceVelocity(const Application::Ocean::GerstnerWaveSet& waves, float x, float z, float time, float out[3]) const;
        void Spawn(const Application::Ocean::GerstnerWaveSet& waves, float time, float dt, uint32_t frameInLoop);
        void Move(const Application::Ocean::GerstnerWaveSet& waves, float time, float dt);
        void ApplyCohesion(float dt);
        void Compact(const std::vector<uint8_t>& keep);
        // Simulates one step; touches only grain i. Returns kDie, kKeep or kBurst (dies and throws jet drops).
        uint8_t MoveOne(const Application::Ocean::GerstnerWaveSet& waves, float time, float dt, size_t i);
        void AppendGrain(const float p[3], const float v[3], float life, float radius, float seed, SurfFoamKind kind);

        SurfFoamSettings m_settings;
        Application::Ocean::OceanSurfaceSettings m_ocean;
        Application::Ocean::SeaBedFunction m_seaBed = nullptr;
        std::vector<CinemaRock> m_rocks;
        std::vector<Emitter> m_emitters;

        std::vector<float> m_position;
        std::vector<float> m_velocity;
        std::vector<float> m_life;       // seconds left
        std::vector<float> m_lifeSpan;   // seconds at spawn
        std::vector<float> m_radius;
        std::vector<float> m_fade;
        std::vector<float> m_seed;
        std::vector<uint8_t> m_kind;
        std::vector<uint8_t> m_stuck;
        SurfFoamStats m_stats;
    };
}
