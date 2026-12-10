#pragma once

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    class Camera;
}

namespace SasamiEngine::inline Application::Editor
{
    // Details sections for exposure and lens flare. Both are renderer-wide settings, not per camera;
    // ObjectInspectorPanel draws this for the main camera (in any view) and for the camera on screen,
    // and passes the camera on screen (ApplicationCore::GetViewCamera) as viewCamera ("Look at the sun").
    // Moved from PBRApp's Rendering (Exposure) and Lens Flare tabs (2026-11-12).
    class CameraLensDetails
    {
    public:
        static void Draw(ApplicationCore& app, Camera& viewCamera);
    };
}

namespace SasamiEngine::inline Application { using namespace Editor; }
