#include "Application/Editor/EditorGizmo.h"
#include "Application/Viewport/EngineViewport.h"

#include "Application/ApplicationCore.h"
#include "Application/Editor/EditorPicking.h"
#include "Application/Editor/EditorSelection.h"
#include "Application/Editor/EditorTransformMath.h"
import Sasami.Common;
#include "Application/Light/DirectionalLight.h"
#include "Application/Object/Camera.h"
#include "Application/Object/PointLight.h"
#include "Application/Object/SkinnedModel.h"
#include "Application/Object/SpotLight.h"
#include "Application/Object/StaticModel.h"
#include "Renderer/Scene/RenderCameraProxy.h"
#include "Renderer/Simulation/DynamicWindSources.h"

#include "imgui.h"
#include "ImGuizmo/ImGuizmo.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace SasamiEngine::inline Application::Editor
{
    namespace
    {
        constexpr float MAX_PITCH = 89.9f * 0.01745329252f;
        constexpr float DIRECTIONAL_GIZMO_DISTANCE = 5.0f;

        using Common::Math::Dot3;

        ImGuizmo::OPERATION ToImGuizmo(EditorGizmoOperation operation)
        {
            switch (operation)
            {
            case EditorGizmoOperation::Rotate: return ImGuizmo::ROTATE;
            case EditorGizmoOperation::Scale: return ImGuizmo::SCALE;
            default: return ImGuizmo::TRANSLATE;
            }
        }
    }

    const char* EditorGizmoOperationName(EditorGizmoOperation operation)
    {
        switch (operation)
        {
        case EditorGizmoOperation::Rotate: return "rotate";
        case EditorGizmoOperation::Scale: return "scale";
        default: return "translate";
        }
    }

    const char* EditorGizmoSpaceName(EditorGizmoSpace space)
    {
        return space == EditorGizmoSpace::World ? "world" : "local";
    }

    void BuildEditorGizmoProjection(const Renderer::RenderCameraProxy& proxy, float out[16])
    {
        // The engine projects reverse-Z (near -> 1, far -> 0), so a point in front of the camera has a
        // negative clip z. ImGuizmo culls on clip z < 0.001 ("behind camera"), so it gets the same
        // projection with forward-Z depth terms instead; x, y and w are unchanged.
        Math::PerspectiveReverseZToForwardZ(proxy.projection, proxy.nearClip, proxy.farClip, out);
    }

    void BuildEditorViewMatrix(const Renderer::RenderCameraProxy& proxy, float out[16])
    {
        Math::BuildLookToView(proxy.cameraPosition, proxy.cameraRight, proxy.cameraUp, proxy.cameraForward, out);
    }

    void GizmoMatrixFromYawPitch(const float position[3], float yaw, float pitch, float out[16])
    {
        EditorTrs trs;
        trs.translation = Vector3(position[0], position[1], position[2]);
        trs.rotation = Rotation3(pitch, yaw, 0.0f);
        ComposeTrs(trs, out);
    }

    void YawPitchFromGizmoMatrix(const float m[16], float& yaw, float& pitch)
    {
        float f[3] = { m[8], m[9], m[10] };
        const float len = std::sqrt(Dot3(f, f));
        if (len <= 1e-8f)
        {
            return;
        }
        for (float& c : f)
        {
            c /= len;
        }
        pitch = std::asin((std::min)((std::max)(-f[1], -1.0f), 1.0f));
        pitch = (std::min)((std::max)(pitch, -MAX_PITCH), MAX_PITCH);
        if (f[0] * f[0] + f[2] * f[2] > 1e-12f)
        {
            yaw = std::atan2(f[0], f[2]);
        }
    }

    bool EditorGizmo::IsUsing() const
    {
        return ImGuizmo::IsUsingAny();
    }

    void EditorGizmo::Draw(ApplicationCore& app, EditorSelection& selection, bool enabled)
    {
        const ImGuiIO& io = ImGui::GetIO();
        const bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        if (clicked)
        {
            m_clickGrabbed = false;
        }

        ImGuizmo::BeginFrame();
        const EngineViewport activeView = app.GetActiveView();
        Camera* camera = activeView.camera;
        const ImVec2 viewPos(activeView.x, activeView.y);
        const ImVec2 viewSize(activeView.width, activeView.height);
        if (!enabled || camera == nullptr || viewSize.x <= 0.0f || viewSize.y <= 0.0f
            || selection.IsEmpty() || selection.object == camera)
        {
            m_lastInputEnabled = false;
            ImGuizmo::Enable(false);
            return;
        }

        if (!io.WantCaptureKeyboard && !io.KeyShift && !ImGuizmo::IsUsingAny() && ImGui::IsKeyPressed(ImGuiKey_Space, false))
        {
            m_operation = static_cast<EditorGizmoOperation>((static_cast<int>(m_operation) + 1) % 3);
        }

        const Renderer::RenderCameraProxy proxy = camera->BuildRenderCameraProxy(viewSize.x, viewSize.y);
        float view[16];
        BuildEditorViewMatrix(proxy, view);
        float projection[16];
        BuildEditorGizmoProjection(proxy, projection);

        ImGuizmo::SetOrthographic(false);
        ImDrawList* drawList = ImGui::GetBackgroundDrawList();
        ImGuizmo::SetDrawlist(drawList);
        ImGuizmo::SetRect(viewPos.x, viewPos.y, viewSize.x, viewSize.y);
        // Keep the gizmo inside its view (V3-1 split: the other half shows another camera).
        drawList->PushClipRect(viewPos, ImVec2(viewPos.x + viewSize.x, viewPos.y + viewSize.y), true);
        struct ClipPop { ImDrawList* list; ~ClipPop() { list->PopClipRect(); } } clipPop{ drawList };
        // Not io.WantCaptureMouse: ImGuizmo requests it for the next frame while a handle is hovered, which
        // disabled the gizmo every other frame (the highlight flickered and clicks fell through to picking).
        // These are the conditions ImGui derives WantCaptureMouse from, without that request.
        bool uiOwnsMouse = ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow | ImGuiHoveredFlags_AllowWhenBlockedByPopup
                                                  | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)
            || ImGui::IsAnyItemActive() || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
        for (int i = 0; i < IM_ARRAYSIZE(io.MouseDown); ++i)
        {
            uiOwnsMouse |= io.MouseDown[i] && io.MouseDownOwned[i];  // pressed over a panel, still held
        }
        m_lastInputEnabled = !uiOwnsMouse || ImGuizmo::IsUsingAny();
        ImGuizmo::Enable(m_lastInputEnabled);

        const ImGuizmo::MODE mode = m_space == EditorGizmoSpace::World ? ImGuizmo::WORLD : ImGuizmo::LOCAL;
        float matrix[16];
        bool changed = false;
        switch (selection.kind)
        {
        case EditorObjectKind::StaticModel:
        case EditorObjectKind::SkinnedModel:
        {
            const float* model = GetSelectionModelMatrix(selection);
            if (model == nullptr)
            {
                return;
            }
            std::memcpy(matrix, model, sizeof(matrix));
            if (ImGuizmo::Manipulate(view, projection, ToImGuizmo(m_operation), mode, matrix))
            {
                if (selection.kind == EditorObjectKind::StaticModel)
                {
                    static_cast<StaticModel*>(selection.object)->MeshComponentRef().SetModelMatrix(matrix);
                }
                else
                {
                    static_cast<SkinnedModel*>(selection.object)->SkinnedMeshComponentRef().SetModelMatrix(matrix);
                }
                app.InvalidateRenderObjects();
                changed = true;
            }
            break;
        }
        case EditorObjectKind::PointLight:
        {
            TransformComponent& transform = static_cast<PointLight*>(selection.object)->Transform();
            const float position[3] = { transform.position.x, transform.position.y, transform.position.z };
            GizmoMatrixFromYawPitch(position, 0.0f, 0.0f, matrix);
            if (ImGuizmo::Manipulate(view, projection, ImGuizmo::TRANSLATE, ImGuizmo::WORLD, matrix))
            {
                transform.position = Vector3(matrix[12], matrix[13], matrix[14]);
                changed = true;
            }
            break;
        }
        case EditorObjectKind::SpotLight:
        {
            TransformComponent& transform = static_cast<SpotLight*>(selection.object)->Transform();
            const float position[3] = { transform.position.x, transform.position.y, transform.position.z };
            GizmoMatrixFromYawPitch(position, transform.rotation.yaw, transform.rotation.pitch, matrix);
            const ImGuizmo::OPERATION op = m_operation == EditorGizmoOperation::Rotate ? ImGuizmo::ROTATE : ImGuizmo::TRANSLATE;
            if (ImGuizmo::Manipulate(view, projection, op, mode, matrix))
            {
                transform.position = Vector3(matrix[12], matrix[13], matrix[14]);
                YawPitchFromGizmoMatrix(matrix, transform.rotation.yaw, transform.rotation.pitch);
                changed = true;
            }
            break;
        }
        case EditorObjectKind::Camera:
        {
            // Same yaw/pitch convention as a spot light. The camera that renders the view is skipped above.
            Camera* target = static_cast<Camera*>(selection.object);
            const Vector3& p = target->Transform().position;
            const float position[3] = { p.x, p.y, p.z };
            GizmoMatrixFromYawPitch(position, target->Yaw(), target->Pitch(), matrix);
            const ImGuizmo::OPERATION op = m_operation == EditorGizmoOperation::Rotate ? ImGuizmo::ROTATE : ImGuizmo::TRANSLATE;
            if (ImGuizmo::Manipulate(view, projection, op, mode, matrix))
            {
                float yaw = target->Yaw();
                float pitch = target->Pitch();
                YawPitchFromGizmoMatrix(matrix, yaw, pitch);
                target->SetTarget(matrix[12], matrix[13], matrix[14]);
                target->SetYawPitch(yaw, pitch);
                changed = true;
            }
            break;
        }
        case EditorObjectKind::DirectionalLight:
        {
            DirectionalLight light = app.GetDirectionalLight();
            float position[3];
            for (int i = 0; i < 3; ++i)
            {
                position[i] = proxy.cameraPosition[i] + proxy.cameraForward[i] * DIRECTIONAL_GIZMO_DISTANCE;
            }
            GizmoMatrixFromYawPitch(position, light.yaw, light.pitch, matrix);
            if (ImGuizmo::Manipulate(view, projection, ImGuizmo::ROTATE, mode, matrix))
            {
                YawPitchFromGizmoMatrix(matrix, light.yaw, light.pitch);
                app.SetDirectionalLight(light);
                changed = true;
            }
            break;
        }
        case EditorObjectKind::WindSource:
        {
            Renderer::Simulation::DynamicWindSource* source = app.GetDynamicWind().Find(selection.index);
            if (source == nullptr)
            {
                return;
            }
            GizmoMatrixFromYawPitch(source->position, 0.0f, 0.0f, matrix);
            if (ImGuizmo::Manipulate(view, projection, ImGuizmo::TRANSLATE, ImGuizmo::WORLD, matrix))
            {
                std::memcpy(source->position, &matrix[12], sizeof(source->position));
                changed = true;
            }
            break;
        }
        case EditorObjectKind::SmokeSource:
        {
            float position[3];
            float radius = 0.0f;
            app.GetSmokeEmitter(position, radius);
            GizmoMatrixFromYawPitch(position, 0.0f, 0.0f, matrix);
            if (ImGuizmo::Manipulate(view, projection, ImGuizmo::TRANSLATE, ImGuizmo::WORLD, matrix))
            {
                app.SetSmokeEmitter(matrix[12], matrix[13], matrix[14], radius);
                changed = true;
            }
            break;
        }
        default:
            return;
        }

        if (clicked)
        {
            m_clickGrabbed = ImGuizmo::IsUsingAny();
        }
        if (changed)
        {
            ++selection.revision;
            ++m_editCount;
        }
    }

    int RunEditorGizmoSelfTest(int& checks)
    {
        int failures = 0;
        auto check = [&](bool ok) { ++checks; if (!ok) { ++failures; } };
        auto approx = [](float a, float b, float eps) { return std::fabs(a - b) <= eps; };

        // View matrix: the camera position maps to the origin, a point 3 m ahead to (0, 0, 3).
        Renderer::RenderCameraProxy proxy;
        const float yaw = 0.6f;
        const float pitch = -0.3f;
        Math::DirectionFromYawPitch(yaw, pitch, proxy.cameraForward);
        const float worldUp[3] = { 0.0f, 1.0f, 0.0f };
        const float* f = proxy.cameraForward;
        float r[3] = { worldUp[1] * f[2] - worldUp[2] * f[1], worldUp[2] * f[0] - worldUp[0] * f[2],
                       worldUp[0] * f[1] - worldUp[1] * f[0] };
        const float rl = std::sqrt(Dot3(r, r));
        for (float& c : r)
        {
            c /= rl;
        }
        std::memcpy(proxy.cameraRight, r, sizeof(r));
        proxy.cameraUp[0] = f[1] * r[2] - f[2] * r[1];
        proxy.cameraUp[1] = f[2] * r[0] - f[0] * r[2];
        proxy.cameraUp[2] = f[0] * r[1] - f[1] * r[0];
        proxy.cameraPosition[0] = 2.0f;
        proxy.cameraPosition[1] = 1.5f;
        proxy.cameraPosition[2] = -4.0f;
        float view[16];
        BuildEditorViewMatrix(proxy, view);
        auto transform = [&](const float p[3], float out[3])
        {
            for (int c = 0; c < 3; ++c)
            {
                out[c] = p[0] * view[c] + p[1] * view[4 + c] + p[2] * view[8 + c] + view[12 + c];
            }
        };
        float v[3];
        transform(proxy.cameraPosition, v);
        check(approx(v[0], 0.0f, 1e-5f) && approx(v[1], 0.0f, 1e-5f) && approx(v[2], 0.0f, 1e-5f));
        const float ahead[3] = { proxy.cameraPosition[0] + f[0] * 3.0f, proxy.cameraPosition[1] + f[1] * 3.0f,
                                 proxy.cameraPosition[2] + f[2] * 3.0f };
        transform(ahead, v);
        check(approx(v[0], 0.0f, 1e-5f) && approx(v[1], 0.0f, 1e-5f) && approx(v[2], 3.0f, 1e-5f));
        const float above[3] = { proxy.cameraPosition[0] + proxy.cameraUp[0], proxy.cameraPosition[1] + proxy.cameraUp[1],
                                 proxy.cameraPosition[2] + proxy.cameraUp[2] };
        transform(above, v);
        check(approx(v[1], 1.0f, 1e-5f));

        // Yaw/pitch round trip; row 2 equals DirectionFromYawPitch.
        const float position[3] = { 1.0f, 2.0f, 3.0f };
        const float cases[][2] = { { 0.0f, 0.0f }, { 0.7f, 1.0f }, { -2.5f, -0.8f }, { 3.0f, 1.5f } };
        for (const auto& c : cases)
        {
            float m[16];
            GizmoMatrixFromYawPitch(position, c[0], c[1], m);
            float dir[3];
            Math::DirectionFromYawPitch(c[0], c[1], dir);
            check(approx(m[8], dir[0], 1e-5f) && approx(m[9], dir[1], 1e-5f) && approx(m[10], dir[2], 1e-5f));
            check(m[12] == position[0] && m[13] == position[1] && m[14] == position[2]);
            float outYaw = 99.0f;
            float outPitch = 99.0f;
            YawPitchFromGizmoMatrix(m, outYaw, outPitch);
            check(approx(outYaw, c[0], 1e-4f) && approx(outPitch, c[1], 1e-4f));
        }

        // A scaled row 2 still decodes, and pitch is clamped short of the pole.
        float m[16];
        GizmoMatrixFromYawPitch(position, 0.4f, 0.2f, m);
        m[8] *= 3.0f;
        m[9] *= 3.0f;
        m[10] *= 3.0f;
        float outYaw = 0.0f;
        float outPitch = 0.0f;
        YawPitchFromGizmoMatrix(m, outYaw, outPitch);
        check(approx(outYaw, 0.4f, 1e-4f) && approx(outPitch, 0.2f, 1e-4f));
        m[8] = 0.0f;
        m[9] = -1.0f;
        m[10] = 0.0f;
        outYaw = 0.4f;
        YawPitchFromGizmoMatrix(m, outYaw, outPitch);
        check(approx(outPitch, MAX_PITCH, 1e-6f) && outYaw == 0.4f);
        // Gizmo projection: view-space depth near -> 0, far -> 1, midway inside (0, 1) (forward-Z).
        {
            Renderer::RenderCameraProxy cam;
            cam.nearClip = 0.1f;
            cam.farClip = 1000.0f;
            std::memset(cam.projection, 0, sizeof(cam.projection));
            cam.projection[11] = 1.0f;
            float proj[16];
            BuildEditorGizmoProjection(cam, proj);
            auto depthAt = [&](float z) { return (z * proj[10] + proj[14]) / (z * proj[11]); };
            check(approx(depthAt(cam.nearClip), 0.0f, 1e-5f));
            check(approx(depthAt(cam.farClip), 1.0f, 1e-5f));
            const float mid = depthAt(5.0f);
            check(mid > 0.001f && mid < 1.0f);
        }
        return failures;
    }
}
