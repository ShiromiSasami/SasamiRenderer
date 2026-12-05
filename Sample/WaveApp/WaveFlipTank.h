#pragma once

#include "Application/RenderTypes/Ocean.h"
#include "FlipDiffuseMesh.h"
#include "FlipDiffuseParticles.h"
#include "FlipHeightFieldMesh.h"
#include "FlipWaterSolver.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::Sample::Wave
{
    // WaveApp stage 2: the FLIP tank -- solver, its height-field surface, the diffuse spray/foam/bubbles
    // (foam b) and their octahedron mesh (foam c), the Gerstner-driven paddle (stage 5a), the `wave.flip` /
    // `wave.diffuse` settings and the tank part of the Wave tab. WaveApp keeps the models, the in-place
    // vertex writes and the switch between the tank and the ocean.
    class WaveFlipTank
    {
    public:
        // Tint of the tank surface (vertex colour); WaveApp derives the water emission from it.
        static constexpr float kWaterColor[3] = { 0.03f, 0.18f, 0.24f };

        void Init(SeaBedHeightFunction seaBed);
        // Rebuilds the tank from the current settings and drops a pending reset.
        void Reset();
        void ResetIfPending();
        // Paddle drive from the sea, one solver step (clamped dt) and the diffuse particles.
        void Step(const Application::Ocean::GerstnerWaveSet& waves, float time, float deltaTime);
        void UpdateDiffuseMesh();

        const Mesh& SurfaceMesh() const { return m_surface.GetMesh(); }
        const Mesh& DiffuseMesh() const { return m_diffuseMesh.GetMesh(); }
        const std::vector<FlipRock>& Rocks() const { return m_settings.rocks; }

        // `wave.flip` key=value (or "key value") pairs from args[first]; "" or an ERR line. changed is set when a
        // key was applied, rocksChanged when the rock list was replaced (the rock model needs a rebuild).
        std::string ApplySettings(const std::vector<std::string>& args, size_t first, bool& changed, bool& rocksChanged);
        std::string StatusLine(bool flipMode, float pushMs, size_t waterMeshIndex, uint32_t fullPushes) const;
        // `wave.diffuse` without selftest: status | reset | key=value ...
        std::string DiffuseCommand(const std::vector<std::string>& args, float meshPushMs, size_t meshIndex);
        std::string DiffuseStatusLine(float meshPushMs, size_t meshIndex) const;
        void DrawUi(float pushMs, bool& paused);

    private:
        SeaBedHeightFunction m_seaBed = nullptr;
        bool m_resetPending = false;   // settings changed from the UI; reset before the next step
        FlipWaterSettings m_settings;
        FlipWaterSolver m_solver;
        FlipHeightFieldMesh m_surface;
        FlipDiffuseParticles m_diffuse;   // foam b: spray/foam/bubbles from the tank (Ihmsen 2012)
        FlipDiffuseMesh m_diffuseMesh;    // foam c: octahedron per drawn diffuse particle
        float m_diffuseMeshMs = 0.0f;     // CPU: diffuse mesh vertex update
        float m_oceanGain = 1.0f;         // stage 5a: paddle u = gain * Gerstner inlet velocity
        float m_oceanDecay = 0.0f;        // 1/m, last depth decay passed to SetPaddleDrive
        float m_stepMs = 0.0f;            // CPU: solver Step + height-field mesh update
    };
}
