#pragma once

namespace SasamiEngine::Renderer
{
    class SmokeVolumeSim;
}

namespace SasamiEngine::Application::Debug
{
    // Size and density of the grid smoke (SmokeVolumeSim): render opacity, emitter strength and
    // radius, dissipation, and the simulation box (edge length + cells per axis). Shared by the
    // FluidApp Smoke tab and the smoke.look command so both apply the same rules.
    struct SmokeLookDefaults
    {
        static constexpr float OPACITY = 1.0f;
        static constexpr float EMITTER_DENSITY = 8.0f;
        static constexpr float EMITTER_VELOCITY = 2.0f;
        static constexpr float EMITTER_RADIUS = 0.25f;
        static constexpr float DISSIPATION = 0.35f;
        static constexpr float BUOYANCY = 6.0f;
        static constexpr float BOX_SIZE = 4.0f;     // 64 cells x 0.0625 m
        static constexpr unsigned CELLS = 64u;
    };

    // Edge length of the box along x (cells * cellSize), in metres.
    float GetSmokeBoxSize(const Renderer::SmokeVolumeSim& sim);

    // Resizes the box to `size` metres with `cells` cells per axis (cubic grid), keeping the
    // box's xz centre and its bottom y. Changing either clears the smoke (SmokeVolumeSim rule).
    void SetSmokeBox(Renderer::SmokeVolumeSim& sim, float size, unsigned cells);

    // Puts every value this file controls back to the SmokeVolumeSim defaults (box size, too).
    void ResetSmokeLook(Renderer::SmokeVolumeSim& sim);
}
