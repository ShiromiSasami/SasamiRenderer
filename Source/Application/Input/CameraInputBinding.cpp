#include "CameraInputBinding.h"
#include "InputSystem.h"
#include "Object/Camera.h"

namespace SasamiEngine::inline Application::Input
{
    namespace
    {
        // Main thread only, like the InputSystem signals that read it.
        Camera* g_redirectCamera = nullptr;

        Camera* ResolveCamera(const std::function<Camera*()>& getCamera)
        {
            return g_redirectCamera != nullptr ? g_redirectCamera : getCamera();
        }
    }

    void SetCameraInputRedirect(Camera* camera)
    {
        g_redirectCamera = camera;
    }

    std::vector<boost::signals2::scoped_connection> ConnectCameraInput(std::function<Camera*()> getCamera)
    {
        std::vector<boost::signals2::scoped_connection> connections;
        auto& input = InputSystem::Instance();

        connections.emplace_back(input.ConnectOnKeyDown([getCamera](WPARAM k) {
            if (Camera* camera = ResolveCamera(getCamera)) camera->OnKeyDown(k);
        }));
        connections.emplace_back(input.ConnectOnKeyUp([getCamera](WPARAM k) {
            if (Camera* camera = ResolveCamera(getCamera)) camera->OnKeyUp(k);
        }));
        connections.emplace_back(input.ConnectOnMouseDown([getCamera](int x, int y) {
            if (Camera* camera = ResolveCamera(getCamera)) camera->OnMouseDown(x, y);
        }));
        connections.emplace_back(input.ConnectOnMouseUp([getCamera]() {
            if (Camera* camera = ResolveCamera(getCamera)) camera->OnMouseUp();
        }));
        connections.emplace_back(input.ConnectOnMouseMove([getCamera](int x, int y, bool held) {
            if (Camera* camera = ResolveCamera(getCamera)) camera->OnMouseMove(x, y, held);
        }));
        connections.emplace_back(input.ConnectOnMouseWheel([getCamera](int d) {
            if (Camera* camera = ResolveCamera(getCamera)) camera->OnMouseWheel(d);
        }));
        return connections;
    }
}
