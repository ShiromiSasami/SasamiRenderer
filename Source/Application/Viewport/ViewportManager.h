#pragma once

#include <memory>
#include "Application/EditorMode.h"
#include "Application/Viewport/EngineViewport.h"

namespace SasamiEngine::inline Application
{
    class Camera;
}

namespace SasamiEngine::inline Application::Viewport
{
    // View framework V1: owns the Scene view's editor camera and decides which view is active.
    // The Game view is whatever main camera the app has; it is never moved by the editor, so Play
    // starts from where the game left it (EditorPlaySession restores it on Stop).
    //   EditorMode::Edit -> Scene view by default (editor camera, gets the camera input).
    //   EditorMode::Play -> Game view by default (the app's camera, input as before).
    //   EditorMode::Game -> Game view always. Edit / Play can switch tabs (SelectView).
    // The editor camera is a standalone Camera, not an ECS object, so scene loads (ClearObjects)
    // leave it alone. The first time Edit is entered it starts at the game camera's pose.
    class ViewportManager
    {
    public:
        ViewportManager();
        ~ViewportManager();
        ViewportManager(const ViewportManager&) = delete;
        ViewportManager& operator=(const ViewportManager&) = delete;

        // Once per frame, after the editor mode was derived. Moves the camera input to the camera of
        // the newly active view and releases the held keys/buttons of the one that lost it.
        void Update(EditorMode mode, Camera* gameCamera);
        // V2b-2: the Scene / Game tab of the editor view. Entering Edit selects Scene, entering Play
        // selects Game (like PIE taking over the viewport); in between either can be picked, e.g. to
        // look through the game camera while editing or to eject to the editor camera while playing.
        // EditorMode::Game (editor hidden) always shows the Game view.
        void SelectView(EngineViewKind kind) { m_selectedKind = kind; }
        EngineViewKind SelectedView() const { return m_selectedKind; }
        // Steps the editor camera's fly movement; does nothing while the Game view is active.
        void TickEditorCamera(float deltaTime);

        EngineViewKind ActiveKind() const { return m_activeKind; }
        EngineViewport View(EngineViewKind kind, Camera* gameCamera, float width, float height) const;
        EngineViewport ActiveView(Camera* gameCamera, float width, float height) const
        {
            return View(m_activeKind, gameCamera, width, height);
        }
        Camera& EditorCamera() { return *m_editorCamera; }

        // View framework V2: where the view is shown and its render size, in client pixels.
        // Unset = the whole client area (the V1 full-screen view).
        void SetViewRect(float x, float y, float width, float height);
        void ClearViewRect() { m_hasViewRect = false; m_hasSplitRects = false; }
        bool HasViewRect() const { return m_hasViewRect; }

        // V3-1: Scene and Game side by side. Both halves have the same size; the renderer draws one
        // of them per frame, alternating (RenderKind), while input, picking and overlays use the
        // selected tab's half (ActiveView). SetSplitRects is called by the presenter every frame.
        void SetSplit(bool split) { m_split = split; }
        bool IsSplitRequested() const { return m_split; }
        bool IsSplit() const { return m_split && m_hasSplitRects; }
        void SetSplitRects(const float sceneRect[4], const float gameRect[4]);
        // The view this frame renders: alternates in split mode, else the active one.
        EngineViewKind RenderKind() const { return IsSplit() ? m_renderKind : m_activeKind; }
        EngineViewport RenderView(Camera* gameCamera, float width, float height) const
        {
            return View(RenderKind(), gameCamera, width, height);
        }

    private:
        void CopyPose(const Camera& from);

        std::unique_ptr<Camera> m_editorCamera;
        EngineViewKind m_activeKind = EngineViewKind::Game;
        EngineViewKind m_selectedKind = EngineViewKind::Scene;
        EditorMode m_lastMode = EditorMode::Game;
        Camera* m_inputCamera = nullptr;
        bool m_editorPoseValid = false;
        bool m_hasViewRect = false;
        float m_viewRect[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        bool m_split = false;
        bool m_hasSplitRects = false;
        float m_splitRects[2][4] = {};
        EngineViewKind m_renderKind = EngineViewKind::Scene;
    };
}

namespace SasamiEngine::inline Application { using namespace Viewport; }
