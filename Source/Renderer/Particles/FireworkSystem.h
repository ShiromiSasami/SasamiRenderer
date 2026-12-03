#pragma once

#include "Renderer/Scene/RenderLightProxy.h"
#include "Renderer/Structures/Vertex.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::Renderer
{
    // Fireworks, kept apart from ParticleSystem (GPU emitter) on purpose: a CPU simulation whose stars are drawn
    // one by one as additive sprites (FireworkSpriteRenderPass), while their light reaches the scene and the GI
    // probes through a few representative point lights per shell instead of one light per star.
    //
    // Simulation: a shell rises ballistically (no drag) from its launch point and bursts at its apex into `starCount` stars thrown
    // evenly over the sphere (Fibonacci sphere, randomly rotated per shell); stars fall under gravity with linear
    // drag and fade out over `starLife` seconds (brightness (1 - age)^2, by eye).
    // Light aggregation, after Lightcuts (Walter et al. 2005): a cluster of emitters is replaced by one light
    // carrying the cluster's total intensity. Per shell, the stars are split into `lightsPerShell` clusters by
    // brightness-weighted k-means (Lloyd, a few iterations warm-started from the previous frame's centres so the
    // lights do not jump) on where the stars head (pos + vel * 0.3 s; at the burst they all share one position);
    // each light sits at its members' brightness-weighted position with the shell's colour, and intensity = sum of star brightness * shellIntensity / starCount, so the lights of a fresh burst
    // add up to shellIntensity and fade with the stars. range = lightRange + the cluster's spread.
    // The rising shell itself is one star with brightness kShellBrightness and one light.
    class FireworkSystem
    {
    public:
        struct Settings
        {
            uint32_t starCount = 160;       // stars per shell
            float starSpeed = 9.0f;         // m/s at the burst
            float starLife = 2.2f;          // s
            float gravity = 9.8f;           // m/s^2
            float drag = 0.9f;              // 1/s, linear
            uint32_t lightsPerShell = 4;    // representative point lights per shell (1..8)
            float shellIntensity = 200.0f;  // sum of a fresh burst's light intensities
            float lightRange = 25.0f;       // m, plus the cluster spread
            float spriteSize = 0.12f;       // m, star sprite radius
            float spriteGain = 30.0f;       // HDR emission of a star sprite at full brightness
            uint32_t maxStars = 8192;       // stars alive over all shells; new bursts are trimmed to fit
        };

        struct Stats
        {
            uint32_t shells = 0;       // shells still rising or burning
            uint32_t stars = 0;        // live stars (a rising shell counts as one)
            uint32_t lights = 0;       // representative lights
            float lightIntensity = 0;  // sum of their intensities
            float starBrightness = 0;  // sum of live star brightness weighted like the lights (same total)
        };

        // Launches a shell from `origin` that bursts `height` metres above it (clamped to 0..1000), coloured `color`.
        // The rise uses the gravity setting clamped to 0.1..100, fixed at launch.
        void Launch(const float origin[3], float height, const float color[3]);
        // Auto mode: launches a shell every `interval` seconds (0 = off, else at least 0.05) from a random point in the box
        // centre +- halfExtent on x / z, bursting at height +- 20 %, with a random hue.
        void SetAuto(float interval, const float centre[3], float halfExtent, float height);
        float AutoInterval() const { return m_autoInterval; }
        void Clear();

        void Update(float dt);

        // Appends the representative lights of every live shell.
        void AppendLights(std::vector<RenderPointLight>& out) const;
        // Writes 4 vertices per live star into `vertices` (resized to capacity * 4; FireworkSprite_VS layout) and
        // returns the number of stars written (<= capacity).
        uint32_t BuildSpriteVertices(std::vector<Vertex>& vertices, uint32_t capacity) const;

        Settings& GetSettings() { return m_settings; }
        const Settings& GetSettings() const { return m_settings; }
        Stats GetStats() const;
        bool HasLiveShells() const { return !m_shells.empty(); }

        // CPU checks of the aggregation (energy conservation, cluster count, determinism). Fills `report` with one
        // "name=OK|NG ..." item per check; returns true when every check passed.
        static bool SelfTest(std::string& report);

    private:
        static constexpr float kShellBrightness = 0.15f;

        struct Star
        {
            float pos[3];
            float vel[3];
            float age = 0.0f;   // s
        };

        struct Shell
        {
            float color[3];
            float burstAt = 0.0f;   // s of flight before the burst
            float gravity = 0.0f;   // m/s^2 of the rise, fixed at launch
            float time = 0.0f;      // s since launch
            uint32_t seed = 0;
            bool burst = false;
            Star rocket{};
            std::vector<Star> stars;
            std::vector<RenderPointLight> lights;
            std::vector<float> centres; // k-means centres, 3 floats each (warm start)
        };

        float StarBrightness(const Star& star) const;
        void Burst(Shell& shell);
        void Aggregate(Shell& shell) const;
        uint32_t LiveStarCount() const;

        Settings m_settings;
        std::vector<Shell> m_shells;
        uint32_t m_launchCount = 0;

        float m_autoInterval = 0.0f;
        float m_autoCentre[3] = {};
        float m_autoHalfExtent = 0.0f;
        float m_autoHeight = 0.0f;
        float m_autoTimer = 0.0f;
    };
}

namespace SasamiEngine { using namespace Renderer; }
