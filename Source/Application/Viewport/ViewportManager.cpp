#include "Application/Viewport/ViewportManager.h"

#include "Application/Input/CameraInputBinding.h"
#include "Application/Object/Camera.h"

namespace SasamiEngine::inline Application::Viewport
{
    ViewportManager::ViewportManager() : m_editorCamera(std::make_unique<Camera>())
    {
    }

    ViewportManager::~ViewportManager()
    {
        SetCameraInputRedirect(nullptr);
    }

    void ViewportManager::CopyPose(const Camera& from)
    {
        const auto& p = from.Transform().position;
        m_editorCamera->SetTarget(p.x, p.y, p.z);
        m_editorCamera->SetYawPitch(from.Yaw(), from.Pitch());
        m_editorCamera->SetDistance(from.Distance());
        m_editorCamera->SetClipPlanes(from.NearClip(), from.FarClip());
        m_editorCamera->SetMoveSpeed(from.MoveSpeed());
    }

    void ViewportManager::Update(EditorMode mode, Camera* gameCamera)
    {
        if (mode != m_lastMode)
        {
            if (mode == EditorMode::Edit)
            {
                m_selectedKind = EngineViewKind::Scene;
            }
            else if (mode == EditorMode::Play)
            {
                m_selectedKind = EngineViewKind::Game;
            }
            m_lastMode = mode;
        }
        const EngineViewKind kind = mode == EditorMode::Game ? EngineViewKind::Game : m_selectedKind;
        if (kind == EngineViewKind::Scene && !m_editorPoseValid && gameCamera != nullptr)
        {
            CopyPose(*gameCamera);
            m_editorPoseValid = true;
        }
        if (gameCamera != nullptr)
        {
            // Pbr / Toon decides the proxy's shading inputs; the editor view follows the app.
            m_editorCamera->SetCameraMode(gameCamera->GetCameraMode());
        }
        m_activeKind = kind;
        // Split: the two halves take turns, one per frame.
        m_renderKind = m_renderKind == EngineViewKind::Scene ? EngineViewKind::Game : EngineViewKind::Scene;

        Camera* inputCamera = kind == EngineViewKind::Scene ? m_editorCamera.get() : gameCamera;
        if (inputCamera == m_inputCamera)
        {
            return;
        }
        // A key or button held across the switch would keep the camera that loses the input flying.
        // gameCamera is this frame's pointer, so it is safe to touch even after a scene load.
        if (kind == EngineViewKind::Scene)
        {
            if (gameCamera != nullptr)
            {
                gameCamera->ReleaseInput();
            }
        }
        else
        {
            m_editorCamera->ReleaseInput();
        }
        SetCameraInputRedirect(kind == EngineViewKind::Scene ? m_editorCamera.get() : nullptr);
        m_inputCamera = inputCamera;
    }

    void ViewportManager::TickEditorCamera(float deltaTime)
    {
        if (m_activeKind == EngineViewKind::Scene)
        {
            m_editorCamera->Update(deltaTime);
        }
    }

    EngineViewport ViewportManager::View(EngineViewKind kind, Camera* gameCamera, float width, float height) const
    {
        EngineViewport view;
        view.kind = kind;
        view.camera = kind == EngineViewKind::Scene ? m_editorCamera.get() : gameCamera;
        view.width = width;
        view.height = height;
        if (IsSplit())
        {
            const float* rect = m_splitRects[kind == EngineViewKind::Scene ? 0 : 1];
            view.x = rect[0];
            view.y = rect[1];
            view.width = rect[2];
            view.height = rect[3];
        }
        else if (m_hasViewRect)
        {
            view.x = m_viewRect[0];
            view.y = m_viewRect[1];
            view.width = m_viewRect[2];
            view.height = m_viewRect[3];
        }
        return view;
    }

    void ViewportManager::SetSplitRects(const float sceneRect[4], const float gameRect[4])
    {
        for (int i = 0; i < 4; ++i)
        {
            m_splitRects[0][i] = sceneRect[i];
            m_splitRects[1][i] = gameRect[i];
        }
        m_hasSplitRects = sceneRect[2] > 0.0f && sceneRect[3] > 0.0f;
        m_hasViewRect = false;
    }

    void ViewportManager::SetViewRect(float x, float y, float width, float height)
    {
        m_hasSplitRects = false;
        m_viewRect[0] = x;
        m_viewRect[1] = y;
        m_viewRect[2] = width;
        m_viewRect[3] = height;
        m_hasViewRect = width > 0.0f && height > 0.0f;
    }
}
