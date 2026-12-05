#pragma once

namespace SasamiEngine::Application::Input { class WindTapGesture; }

#include "Application/RenderTypes/Simulation.h"

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}
namespace SasamiEngine { using namespace Application; }

namespace SasamiEngine::Sample::Fluid
{

    // Draws the dynamic wind sources (circle + arrow along the velocity, faded by the envelope) and
    // the drag preview of WindTapGesture, as ImGui background lines (no depth test).
    class WindSourceOverlay
    {
    public:
        void Draw(ApplicationCore& app, const Application::Simulation::DynamicWindSources& winds, const Application::Input::WindTapGesture& gesture) const;
        // Arrows of the TARGET surface current (CPU twin of the water shader's target, not the relaxed
        // GPU field) on a coarse grid over the water; arrow length = current * `secondsShown`.
        void DrawTargetCurrent(ApplicationCore& app, const Application::Simulation::DynamicWindSources& winds, float secondsShown) const;
    };
}
