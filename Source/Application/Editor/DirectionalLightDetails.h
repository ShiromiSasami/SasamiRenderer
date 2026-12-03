#pragma once

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::Application::Editor
{
    // Details body of the directional light: light (angles, colour, intensity), shadow (mode, VSM blur,
    // projection, cascades, biases, contact shadows), shading (directional BRDF approximation) and
    // display (sun gizmo, sun marker on the skybox). Moved from PBRApp's "PBR Controls > Lighting" tab
    // (2026-11-12). Stateless; every value lives in ApplicationCore / Renderer.
    class DirectionalLightDetails
    {
    public:
        static void Draw(ApplicationCore& app);
    };
}

namespace SasamiEngine::Application { using namespace Editor; }
