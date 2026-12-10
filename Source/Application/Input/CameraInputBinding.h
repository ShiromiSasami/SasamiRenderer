#pragma once
#include <functional>
#include <vector>
#include <boost/signals2/connection.hpp>

namespace SasamiEngine::inline Application
{
    class Camera;
}

namespace SasamiEngine::inline Application::Input
{
    // Forwards InputSystem key/mouse events to whichever camera `getCamera` returns at event time
    // (null = ignored). The returned connections disconnect when destroyed.
    // While a redirect camera is set, every binding sends its events there instead (view framework V1:
    // the editor's Scene view takes the input away from the app's camera). nullptr restores the getters.
    std::vector<boost::signals2::scoped_connection> ConnectCameraInput(std::function<Camera*()> getCamera);
    void SetCameraInputRedirect(Camera* camera);
}

namespace SasamiEngine::inline Application { using namespace Input; }
