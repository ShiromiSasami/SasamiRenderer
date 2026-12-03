#pragma once

#include "Application/Editor/EditorSelection.h"
#include "Application/Editor/EditorTransformMath.h"

#include <cstdint>
#include <string>

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    class StaticModel;
}

namespace SasamiEngine::Application::Editor
{
    // "Details" window (UE's name for Unity's Inspector): edits the selected object in place (transform, light colour / intensity /
    // range / cone, directional light angles, camera target / orbit / clip planes).
    class ObjectInspectorPanel
    {
    public:
        static constexpr const char* WINDOW_NAME = "Details";

        void Draw(ApplicationCore& app, const EditorSelection& selection, bool* open);
        // The window body only, for a window begun elsewhere (the maximized panel).
        void DrawContents(ApplicationCore& app, const EditorSelection& selection);
        // True while one of the panel's widgets is held (dragged, typed into) this frame.
        bool IsEditing() const { return m_editing; }

    private:
        void DrawModel(ApplicationCore& app, const EditorSelection& selection);
        void DrawPointLight(const EditorSelection& selection);
        void DrawSpotLight(const EditorSelection& selection);
        void DrawDirectionalLight(ApplicationCore& app);
        void DrawCamera(ApplicationCore& app, const EditorSelection& selection);
        // "Slice / Fracture" section of a static model (EditorWindows::SliceModel / FractureModel).
        void DrawSlice(ApplicationCore& app, StaticModel& model);

        // Euler angles are cached per selection: decomposing every frame would make the sliders jump
        // between equivalent angle triples.
        uint32_t m_cachedRevision = UINT32_MAX;
        bool m_editing = false;
        EditorTrs m_cachedTrs{};

        // Slice settings (kept across selections). The plane passes through the model's world box centre
        // moved m_sliceOffset along the normal.
        float m_sliceNormal[3] = { 0.0f, 1.0f, 0.0f };
        float m_sliceOffset = 0.0f;
        float m_sliceGap = 0.05f;
        bool m_sliceCaps = true;
        bool m_sliceSolidCaps = false;
        float m_sliceCapColor[3] = { 0.75f, 0.32f, 0.22f };
        int m_fracturePieces = 8;
        int m_fractureSeed = 1;
        float m_fractureExplode = 0.05f;
        int m_strokeClosing = 0;  // EditorStrokeCutTool::Closing
        std::string m_sliceResult;
    };
}

namespace SasamiEngine::Application { using namespace Editor; }
