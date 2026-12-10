#pragma once

#include "Application/Object/Camera.h"
#include "Renderer/Scene/RenderCameraProxy.h"

namespace SasamiEngine::inline Application::Viewport
{
    // Which view a viewport shows (view framework V1, after UE's level editor viewport / PIE game viewport).
    //   Scene: the editor's own camera (ViewportManager owns it); shown in EditorMode::Edit.
    //   Game:  the app's main camera; shown in EditorMode::Game and EditorMode::Play.
    enum class EngineViewKind
    {
        Scene,
        Game,
    };

    inline const char* EngineViewKindName(EngineViewKind kind)
    {
        return kind == EngineViewKind::Scene ? "scene" : "game";
    }

    // One view: the camera it renders and its rectangle in window client pixels (the ImGui main
    // viewport space). Full screen when the editor is hidden; with the editor shown (V2) it is the
    // dock's central node, and the frame is rendered at exactly that size. A value type, rebuilt on every query, so the camera pointer
    // is never kept across a scene load.
    struct EngineViewport
    {
        EngineViewKind kind = EngineViewKind::Game;
        Camera* camera = nullptr;
        float x = 0.0f;
        float y = 0.0f;
        float width = 0.0f;
        float height = 0.0f;

        bool IsValid() const { return camera != nullptr && width > 0.0f && height > 0.0f; }

        RenderCameraProxy BuildProxy() const { return camera->BuildRenderCameraProxy(width, height); }

        // Client pixel -> pixel inside the view (top-left origin).
        void ToViewPixels(float clientX, float clientY, float& outX, float& outY) const
        {
            outX = clientX - x;
            outY = clientY - y;
        }
    };
}

namespace SasamiEngine::inline Application { using namespace Viewport; }
