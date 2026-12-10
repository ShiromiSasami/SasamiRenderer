#include "Application/Editor/EditorViewMode.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Renderer/Runtime/Renderer.h"

#include <cstring>

namespace SasamiEngine::inline Application::Editor
{
    namespace
    {
        using GBufferDebugView = Renderer::RendererEnums::GBufferDebugView;
    }

    const char* EditorViewModeName(EditorViewMode mode)
    {
        switch (mode)
        {
        case EditorViewMode::Lit:       return "lit";
        case EditorViewMode::Unlit:     return "unlit";
        case EditorViewMode::Wireframe: return "wireframe";
        }
        return "lit";
    }

    bool ParseEditorViewMode(const char* text, EditorViewMode& mode)
    {
        for (EditorViewMode candidate : { EditorViewMode::Lit, EditorViewMode::Unlit, EditorViewMode::Wireframe })
        {
            if (std::strcmp(text, EditorViewModeName(candidate)) == 0)
            {
                mode = candidate;
                return true;
            }
        }
        return false;
    }

    void ApplyEditorViewMode(ApplicationCore& app, EditorViewMode mode)
    {
        const GBufferDebugView view = mode == EditorViewMode::Unlit ? GBufferDebugView::Albedo : GBufferDebugView::FinalLit;
        app.SetGBufferDebugViewIndex(static_cast<int>(view));
        Internal::RendererAccess::Get(app).SetWireframeOverlayEnabled(mode == EditorViewMode::Wireframe);
    }

    EditorViewMode CurrentEditorViewMode(ApplicationCore& app)
    {
        if (Internal::RendererAccess::Get(app).GetWireframeOverlayEnabled())
        {
            return EditorViewMode::Wireframe;
        }
        if (app.GetGBufferDebugViewIndex() == static_cast<int>(GBufferDebugView::Albedo))
        {
            return EditorViewMode::Unlit;
        }
        return EditorViewMode::Lit;
    }

    int RunEditorViewModeSelfTest(int& checks)
    {
        int failures = 0;
        for (EditorViewMode mode : { EditorViewMode::Lit, EditorViewMode::Unlit, EditorViewMode::Wireframe })
        {
            EditorViewMode parsed = EditorViewMode::Lit;
            ++checks;
            if (!ParseEditorViewMode(EditorViewModeName(mode), parsed) || parsed != mode)
            {
                ++failures;
            }
        }
        EditorViewMode untouched = EditorViewMode::Unlit;
        ++checks;
        if (ParseEditorViewMode("shaded", untouched) || untouched != EditorViewMode::Unlit)
        {
            ++failures;
        }
        return failures;
    }
}
