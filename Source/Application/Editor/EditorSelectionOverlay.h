#pragma once

#include "Renderer/Graphics/RenderCameraProxy.h"

#include <cstdint>

struct ImDrawList;
struct ImVec2;

namespace SasamiEngine::inline Renderer { using Renderer::Graphics::RenderCameraProxy; }

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::inline Application::Editor
{
    struct EditorSelection;

    // Outlines the selection in the 3D view: the transformed local bounds of a model as 12 lines,
    // a circle for a point/spot light. Drawn into ImGui's background draw list, so it is not depth
    // tested and hides with the rest of ImGui. Local bounds are cached per selection revision; the
    // model matrix is read every frame so the box follows Inspector edits.
    class EditorSelectionOverlay
    {
    public:
        void Draw(ApplicationCore& app, const EditorSelection& selection);

    private:
        void DrawShapes(const EditorSelection& selection, const Renderer::RenderCameraProxy& proxy,
                        const ImVec2& viewPos, const ImVec2& viewSize, ImDrawList* drawList);

        uint32_t m_cachedRevision = UINT32_MAX;
        bool m_hasBox = false;
        float m_boxMin[3] = {};
        float m_boxMax[3] = {};
    };
}

namespace SasamiEngine::inline Application { using namespace Editor; }
