#pragma once

#include "CameraPathKeyEditor.h"
#include "CameraSpline.h"

#include <string>
#include <vector>

namespace SasamiEngine::inline Application
{
    class Camera;
    namespace Runtime { class ApplicationCore; }
}

namespace SasamiEngine::Sample::Cinema
{
    // Stage E2-1: closed camera path, one lap per wave loop, so a recording of one loop is a seamless camera
    // loop too. Saved next to the exe by default. Holds the key editor (E2-2b), the `cinema.path` command, the
    // overlay and the Camera path section of the Cinema tab. loopTime / loopSeconds are the shot's.
    class CinemaCameraPath
    {
    public:
        static const char* Usage();

        // Moves the camera along the path at the loop time (outside Edit mode, while the path is on).
        void Follow(Application::Runtime::ApplicationCore& app, Application::Camera* camera, float loopTime,
                    float loopSeconds) const;
        // Stage E2-2a: the path as ImGui background lines + key markers (Edit mode, or always with show), then the gizmo.
        void DrawOverlay(Application::Runtime::ApplicationCore& app, float loopTime, float loopSeconds);
        std::string Command(Application::Runtime::ApplicationCore& app, Application::Camera* camera,
                            const std::vector<std::string>& args, float loopSeconds);
        void DrawUi(Application::Runtime::ApplicationCore& app, float loopSeconds);

    private:
        // The current camera as a path key.
        CameraKey CurrentCameraKey(const Application::Runtime::ApplicationCore& app) const;

        CameraSpline m_path;
        bool m_on = false;
        bool m_show = false;   // also outside Edit mode (hidden in recordings unless set)
        std::string m_file = "CinemaCameraPath.txt";
        // Stage E2-2b: click a key marker in Edit mode, then move/turn it with a gizmo.
        CameraPathKeyEditor m_keyEditor;
    };
}
