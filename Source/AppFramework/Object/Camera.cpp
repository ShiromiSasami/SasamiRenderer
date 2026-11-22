#include "Object/Camera.h"
#include <windows.h>
#include <cmath>
#include <cstring>
#include "Foundation/Math/MathUtil.h"
#include "Foundation/Math/ViewProjection.h"

namespace SasamiEngine::App
{
    using Math::Cross;
    using Math::Deg;
    using Math::Mul4x4;
    using Math::Normalize;

    namespace {
        // Vertical field of view of every camera (the only place it is set).
        constexpr float kFovYDegrees = 60.0f;

        static Vector3 ComputeForward(float yaw, float pitch)
        {
            // Delegates to Math::DirectionFromYawPitch so the camera and every
            // light (directional/spot) share a single yaw/pitch -> direction
            // convention. (Sign convention is engine-specific: +pitch looks
            // downward here.)
            float dir[3] = {};
            Math::DirectionFromYawPitch(yaw, pitch, dir);
            return Vector3(dir[0], dir[1], dir[2]);
        }

        // View basis, view matrix and projection of one camera pose (row vectors, LH, reverse-Z; see
        // Foundation/Math/ViewProjection.h).
        struct CameraMatrices
        {
            Vector3 right;
            Vector3 up;
            Vector3 forward;
            float view[16] = {};
            float projection[16] = {};
            float aspect = 1.0f;
            float fovY = 0.0f;
        };

        CameraMatrices BuildCameraMatrices(const Vector3& position, float yaw, float pitch, float nearClip,
                                           float farClip, float viewportWidth, float viewportHeight)
        {
            CameraMatrices m;
            m.forward = ComputeForward(yaw, pitch);
            Normalize(m.forward);
            // right = normalize(upWorld x forward), up = normalize(forward x right)
            const Vector3 upWorld(0.0f, 1.0f, 0.0f);
            m.right = Cross(upWorld, m.forward);
            Normalize(m.right);
            m.up = Cross(m.forward, m.right);
            Normalize(m.up);

            const float eye[3] = { position.x, position.y, position.z };
            const float right[3] = { m.right.x, m.right.y, m.right.z };
            const float up[3] = { m.up.x, m.up.y, m.up.z };
            const float forward[3] = { m.forward.x, m.forward.y, m.forward.z };
            Math::BuildLookToView(eye, right, up, forward, m.view);

            const float safeHeight = (viewportHeight > 0.0f) ? viewportHeight : 1.0f;
            m.aspect = viewportWidth / safeHeight;
            m.fovY = Deg(kFovYDegrees);
            Math::BuildPerspectiveReverseZFov(m.fovY, m.aspect, nearClip, farClip, m.projection);
            return m;
        }
    }

    std::array<float, 16> Camera::ComputeMVP(float viewportWidth, float viewportHeight) const {
        const CameraMatrices m = BuildCameraMatrices(Transform().position, m_yaw, m_pitch, m_nearClip, m_farClip,
                                                     viewportWidth, viewportHeight);
        // MVP = View * Projection (world is identity for camera-space computation here).
        std::array<float, 16> out{};
        Mul4x4(m.view, m.projection, out.data());
        return out;
    }

    RenderCameraProxy Camera::BuildRenderCameraProxy(float viewportWidth, float viewportHeight) const
    {
        return BuildRenderCameraProxy(viewportWidth, viewportHeight, m_cameraMode);
    }

    RenderCameraProxy Camera::BuildRenderCameraProxy(float viewportWidth,
                                                     float viewportHeight,
                                                     CameraMode mode) const
    {
        const TransformComponent& transform = Transform();
        const CameraMatrices m = BuildCameraMatrices(transform.position, m_yaw, m_pitch, m_nearClip, m_farClip,
                                                     viewportWidth, viewportHeight);
        RenderCameraProxy proxy{};
        proxy.cameraMode = mode;
        Mul4x4(m.view, m.projection, proxy.viewProjection);
        // The projection alone is needed too (SSAO hemisphere sampling, the editor gizmo).
        std::memcpy(proxy.projection, m.projection, sizeof(proxy.projection));
        proxy.cameraPosition[0] = transform.position.x;
        proxy.cameraPosition[1] = transform.position.y;
        proxy.cameraPosition[2] = transform.position.z;
        proxy.nearClip = m_nearClip;
        proxy.farClip = m_farClip;
        proxy.cameraRight[0] = m.right.x;
        proxy.cameraRight[1] = m.right.y;
        proxy.cameraRight[2] = m.right.z;
        proxy.cameraUp[0] = m.up.x;
        proxy.cameraUp[1] = m.up.y;
        proxy.cameraUp[2] = m.up.z;
        proxy.cameraForward[0] = m.forward.x;
        proxy.cameraForward[1] = m.forward.y;
        proxy.cameraForward[2] = m.forward.z;
        proxy.tanHalfFovY = std::tan(m.fovY * 0.5f);
        proxy.aspectRatio = m.aspect;

        return proxy;
    }
    // Input handling
    void Camera::OnKeyDown(WPARAM key)
    {
        const float step = 0.05f;       // radians
        switch (key) {
        case VK_LEFT:  AddYawPitch(-step, 0.0f); break;
        case VK_RIGHT: AddYawPitch(+step, 0.0f); break;
        case VK_UP:    AddYawPitch(0.0f, +step); break;
        case VK_DOWN:  AddYawPitch(0.0f, -step); break;
        case 'W':
        case 'w': m_moveForward = true; break;
        case 'S':
        case 's': m_moveBackward = true; break;
        case 'A':
        case 'a': m_moveLeft = true; break;
        case 'D':
        case 'd': m_moveRight = true; break;
        default: break;
        }
    }

    void Camera::OnKeyUp(WPARAM key)
    {
        switch (key) {
        case 'W':
        case 'w': m_moveForward = false; break;
        case 'S':
        case 's': m_moveBackward = false; break;
        case 'A':
        case 'a': m_moveLeft = false; break;
        case 'D':
        case 'd': m_moveRight = false; break;
        default: break;
        }
    }

    void Camera::OnMouseDown(int x, int y)
    {
        m_rotating = true;
        m_lastX = x; 
        m_lastY = y;
    }

    void Camera::ReleaseInput()
    {
        m_moveForward = false;
        m_moveBackward = false;
        m_moveLeft = false;
        m_moveRight = false;
        m_rotating = false;
    }

    void Camera::OnMouseUp()
    {
        m_rotating = false;
    }

    void Camera::OnMouseMove(int x, int y, bool rotateButtonHeld)
    {
        if (!rotateButtonHeld || !m_rotating) {
            m_lastX = x;
            m_lastY = y;
            return;
        }
        int dx = x - m_lastX; 
        int dy = y - m_lastY;
        m_lastX = x;
        m_lastY = y;
        const bool pan = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (pan) {
            Vector3 forward = ComputeForward(m_yaw, m_pitch);
            const Vector3 upWorld(0.0f, 1.0f, 0.0f);
            // Pan axes built from current view basis.
            Vector3 right = Cross(upWorld, forward);
            Normalize(right);
            Vector3 up = Cross(right, forward);
            Normalize(up);
            // Scale by camera distance so farther camera pans faster in world units.
            float panSpeed = m_distance * 0.002f;
            AddTarget(-right.x * dx * panSpeed - up.x * dy * panSpeed,
                      -right.y * dx * panSpeed - up.y * dy * panSpeed,
                      -right.z * dx * panSpeed - up.z * dy * panSpeed);
        } else {
            const float sens = 0.005f;
            AddYawPitch(dx * sens, -dy * sens);
        }
    }

    void Camera::OnMouseWheel(int delta)
    {
        const Vector3 forward = ComputeForward(m_yaw, m_pitch);
        const float zoomStep = 0.2f;
        float dir = (delta > 0) ? 1.0f : -1.0f;
        AddTarget(forward.x * zoomStep * dir,
                  forward.y * zoomStep * dir,
                  forward.z * zoomStep * dir);
    }

    void Camera::Update(float deltaTime)
    {
        if (!m_moveForward && !m_moveBackward && !m_moveLeft && !m_moveRight) return;

        const Vector3 forward = ComputeForward(m_yaw, m_pitch);
        const Vector3 upWorld(0.0f, 1.0f, 0.0f);
        Vector3 right = Cross(upWorld, forward);
        Normalize(right);

        const float speed = m_moveSpeed;
        float forwardDir = (m_moveForward ? 1.0f : 0.0f) + (m_moveBackward ? -1.0f : 0.0f);
        float rightDir = (m_moveRight ? 1.0f : 0.0f) + (m_moveLeft ? -1.0f : 0.0f);
        if (forwardDir == 0.0f && rightDir == 0.0f) return;

        Vector3 move(
            forward.x * forwardDir + right.x * rightDir,
            forward.y * forwardDir + right.y * rightDir,
            forward.z * forwardDir + right.z * rightDir);
        // Normalize so diagonal movement speed equals axis-aligned movement speed.
        Normalize(move);
        AddTarget(move.x * speed * deltaTime,
                  move.y * speed * deltaTime,
                  move.z * speed * deltaTime);
    }
}
