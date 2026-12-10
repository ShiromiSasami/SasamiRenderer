#include "Application/Editor/ObjectInspectorPanel.h"
#include "Application/Tools/AppTools.h"

#include "Application/ApplicationCore.h"
#include "Application/Editor/CameraLensDetails.h"
#include "Application/Editor/DirectionalLightDetails.h"
#include "Application/Editor/EditorWindows.h"
#include "Application/Object/StaticModelSlicer.h"
#include "Application/Light/DirectionalLight.h"
#include "Application/Object/Camera.h"
#include "Application/Object/PointLight.h"
#include "Application/Object/SkinnedModel.h"
#include "Application/Object/SpotLight.h"
#include "Application/Object/StaticModel.h"
#include "Application/Internal/RendererAccess.h"
#include "Renderer/Runtime/Renderer.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include "Application/UI/UIParts.h"
#include "Application/UI/UIButton.h"
#include "Application/UI/UIText.h"
#include "Application/UI/UILayout.h"

namespace SasamiEngine::inline Application::Editor
{
    namespace
    {
        constexpr float DEG_TO_RAD = 0.01745329252f;
        constexpr float RAD_TO_DEG = 57.2957795131f;

        bool DragDegrees(const char* label, float& radians, float minDegrees, float maxDegrees, float speed = 0.5f)
        {
            float degrees = radians * RAD_TO_DEG;
            if (!UI::DragFloat(label, &degrees, speed, minDegrees, maxDegrees, "%.1f"))
            {
                return false;
            }
            radians = degrees * DEG_TO_RAD;
            return true;
        }

        bool DragPosition(const char* label, Vector3& position)
        {
            float values[3] = { position.x, position.y, position.z };
            if (!UI::DragFloat3(label, values, 0.05f))
            {
                return false;
            }
            position = Vector3(values[0], values[1], values[2]);
            return true;
        }

        bool DrawLightCommon(TransformComponent& transform, float* color, float& intensity, float& range)
        {
            bool changed = false;
            changed |= DragPosition("Position", transform.position);
            changed |= UI::ColorEdit3("Color", color);
            changed |= UI::DragFloat("Intensity", &intensity, 0.05f, 0.0f, 1000.0f);
            changed |= UI::DragFloat("Range", &range, 0.05f, 0.01f, 1000.0f);
            return changed;
        }

        // Visible and Update are independent (SObject): hiding keeps updates running, pausing keeps it drawn.
        void DrawActiveFlags(ApplicationCore& app, SObject& object)
        {
            bool visible = object.IsVisible();
            if (UI::Checkbox("Visible", &visible))
            {
                object.SetVisible(visible);
                app.InvalidateRenderObjects();
            }
            ImGui::SameLine();
            bool update = object.IsUpdateEnabled();
            if (UI::Checkbox("Update", &update))
            {
                object.SetUpdateEnabled(update);
            }
            ImGui::SetItemTooltip("Per-frame update (skinned animation). Off keeps the object drawn as it is.");
            UI::Separator();
        }
    }

    void ObjectInspectorPanel::Draw(ApplicationCore& app, const EditorSelection& selection, bool* open)
    {
        ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x - 328.0f, 40.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(320.0f, 420.0f), ImGuiCond_FirstUseEver);
        m_editing = false;
        if (ImGui::Begin(WINDOW_NAME, open))
        {
            DrawContents(app, selection);
        }
        ImGui::End();
    }

    void ObjectInspectorPanel::DrawContents(ApplicationCore& app, const EditorSelection& selection)
    {
        m_editing = false;
        UI::Text("%s", EditorObjectKindName(selection.kind));
        UI::Separator();
        const bool hasFlags = selection.object != nullptr && selection.kind != EditorObjectKind::Camera
            && selection.kind != EditorObjectKind::DirectionalLight;
        if (hasFlags)
        {
            DrawActiveFlags(app, *selection.object);
        }
        switch (selection.kind)
        {
        case EditorObjectKind::StaticModel:
        case EditorObjectKind::SkinnedModel:
            DrawModel(app, selection);
            break;
        case EditorObjectKind::PointLight:
            DrawPointLight(selection);
            break;
        case EditorObjectKind::SpotLight:
            DrawSpotLight(selection);
            break;
        case EditorObjectKind::DirectionalLight:
            DrawDirectionalLight(app);
            break;
        case EditorObjectKind::Camera:
            DrawCamera(app, selection);
            break;
        case EditorObjectKind::GIProbe:
            DrawGIProbe(app, selection);
            break;
        case EditorObjectKind::WindSource:
            DrawWindSource(app, selection);
            break;
        case EditorObjectKind::SmokeSource:
            DrawSmokeSource(app);
            break;
        case EditorObjectKind::None:
        default:
            UI::TextDisabled("Select an object in WorldObjects.");
            break;
        }
        // A drag / text edit in progress on one of this window's widgets (undo groups it into one entry).
        m_editing = ImGui::IsAnyItemActive() && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    }

    void ObjectInspectorPanel::DrawModel(ApplicationCore& app, const EditorSelection& selection)
    {
        const bool isStatic = selection.kind == EditorObjectKind::StaticModel;
        StaticModel* staticModel = isStatic ? static_cast<StaticModel*>(selection.object) : nullptr;
        SkinnedModel* skinnedModel = isStatic ? nullptr : static_cast<SkinnedModel*>(selection.object);
        if (!staticModel && !skinnedModel)
        {
            return;
        }

        const float* matrix = isStatic ? staticModel->MeshComponentRef().GetModelMatrix()
                                       : skinnedModel->SkinnedMeshComponentRef().GetModelMatrix();
        if (m_cachedRevision != selection.revision)
        {
            m_cachedTrs = DecomposeTrs(matrix);
            m_cachedRevision = selection.revision;
        }

        bool changed = false;
        changed |= DragPosition("Position", m_cachedTrs.translation);

        float rotation[3] = {
            m_cachedTrs.rotation.pitch * RAD_TO_DEG,
            m_cachedTrs.rotation.yaw * RAD_TO_DEG,
            m_cachedTrs.rotation.roll * RAD_TO_DEG };
        if (UI::DragFloat3("Rotation", rotation, 0.5f))
        {
            m_cachedTrs.rotation.pitch = rotation[0] * DEG_TO_RAD;
            m_cachedTrs.rotation.yaw = rotation[1] * DEG_TO_RAD;
            m_cachedTrs.rotation.roll = rotation[2] * DEG_TO_RAD;
            changed = true;
        }

        float scale[3] = { m_cachedTrs.scale.x, m_cachedTrs.scale.y, m_cachedTrs.scale.z };
        if (UI::DragFloat3("Scale", scale, 0.01f, 0.001f, 1000000.0f))
        {
            m_cachedTrs.scale = Vector3(scale[0], scale[1], scale[2]);
            changed = true;
        }

        if (UI::Button("Reset rotation/scale"))
        {
            m_cachedTrs.rotation = Rotation3{};
            m_cachedTrs.scale = Vector3(1.0f, 1.0f, 1.0f);
            changed = true;
        }

        if (changed)
        {
            float composed[16];
            ComposeTrs(m_cachedTrs, composed);
            if (isStatic)
            {
                staticModel->MeshComponentRef().SetModelMatrix(composed);
                app.InvalidateRenderObjects();
            }
            else
            {
                skinnedModel->SkinnedMeshComponentRef().SetModelMatrix(composed);
            }
        }

        const std::string& assetPath = isStatic ? staticModel->GetModelPath()
                                                : skinnedModel->SkinnedMeshComponentRef().GetAssetPath();
        UI::TextDisabled("%s", assetPath.c_str());
        if (isStatic)
        {
            DrawSlice(app, *staticModel);
        }
    }

    void ObjectInspectorPanel::DrawSlice(ApplicationCore& app, StaticModel& model)
    {
        if (!UI::CollapsingHeader("Slice / Fracture"))
        {
            return;
        }
        std::string reason;
        if (!CanSliceStaticModel(model, &reason))
        {
            UI::TextDisabled("Cannot slice: %s", reason.c_str());
            return;
        }
        UI::DragFloat3("Plane normal (world)", m_sliceNormal, 0.01f, -1.0f, 1.0f);
        UI::DragFloat("Offset from centre", &m_sliceOffset, 0.01f);
        UI::DragFloat("Gap", &m_sliceGap, 0.005f, 0.0f, 100.0f);
        UI::Checkbox("Cap the cut", &m_sliceCaps);
        if (m_sliceCaps)
        {
            UI::Checkbox("Solid cap colour", &m_sliceSolidCaps);
            if (m_sliceSolidCaps)
            {
                UI::ColorEdit3("Cap colour", m_sliceCapColor);
            }
        }

        StaticModelSliceOptions options;
        options.caps = m_sliceCaps;
        options.capMaterial = m_sliceSolidCaps ? SliceCapMaterial::Solid : SliceCapMaterial::Same;
        std::copy(m_sliceCapColor, m_sliceCapColor + 3, options.capColor);
        options.gap = m_sliceGap;

        EditorWindows& editor = Tools::GetEditorWindows(app);
        StaticModelSliceReport report;
        std::string result;
        if (UI::Button("Slice"))
        {
            float centre[3];
            if (StaticModelWorldCentre(model, centre))
            {
                float length = std::sqrt(m_sliceNormal[0] * m_sliceNormal[0] + m_sliceNormal[1] * m_sliceNormal[1]
                                         + m_sliceNormal[2] * m_sliceNormal[2]);
                length = length > 0.0f ? length : 1.0f;
                const float point[3] = { centre[0] + m_sliceNormal[0] / length * m_sliceOffset,
                                         centre[1] + m_sliceNormal[1] / length * m_sliceOffset,
                                         centre[2] + m_sliceNormal[2] / length * m_sliceOffset };
                result = editor.SliceModel(app, &model, point, m_sliceNormal, options, report);
            }
        }

        UI::Separator();
        UI::SliderInt("Pieces", &m_fracturePieces, 2, 64);
        UI::InputInt("Seed", &m_fractureSeed);
        UI::DragFloat("Explode", &m_fractureExplode, 0.005f, 0.0f, 100.0f);
        if (UI::Button("Fracture"))
        {
            StaticModelFractureOptions fracture;
            fracture.pieces = static_cast<uint32_t>((std::max)(2, m_fracturePieces));
            fracture.seed = static_cast<uint32_t>(m_fractureSeed);
            fracture.explode = m_fractureExplode;
            fracture.slice = options;
            fracture.slice.gap = 0.0f;
            result = editor.FractureModel(app, &model, fracture, report);
        }

        UI::Separator();
        // Stroke cut: drawn in the 3D view with the left mouse button, extruded away from the view camera.
        UI::Combo("Stroke", &m_strokeClosing, "Auto (end near start = cut out)\0Closed (cut out)\0Open (split along)\0");
        EditorStrokeCutTool& strokeTool = editor.StrokeCutTool();
        if (!strokeTool.IsArmed())
        {
            if (UI::Button("Draw cut in view"))
            {
                strokeTool.Arm(options, static_cast<EditorStrokeCutTool::Closing>(m_strokeClosing));
            }
        }
        else if (UI::Button("Cancel drawing"))
        {
            strokeTool.Disarm();
        }
        if (!strokeTool.LastResult().empty())
        {
            UI::TextDisabled("Stroke: %s", strokeTool.LastResult().c_str());
        }

        if (!result.empty())
        {
            m_sliceResult = result;
            if (!report.pieces.empty())
            {
                m_sliceResult += " tris=" + std::to_string(report.triangles) + " openChains="
                               + std::to_string(report.stats.openChains);
            }
        }
        if (!m_sliceResult.empty())
        {
            UI::TextDisabled("%s", m_sliceResult.c_str());
        }
        UI::TextDisabled("Pieces become separate models; not undoable, and scene save drops the model and its pieces.");
    }

    void ObjectInspectorPanel::DrawPointLight(const EditorSelection& selection)
    {
        PointLight* light = static_cast<PointLight*>(selection.object);
        if (!light)
        {
            return;
        }
        float intensity = light->Intensity();
        float range = light->Range();
        DrawLightCommon(light->Transform(), light->ColorData(), intensity, range);
        light->SetIntensity(intensity);
        light->SetRange(range);
    }

    void ObjectInspectorPanel::DrawSpotLight(const EditorSelection& selection)
    {
        SpotLight* light = static_cast<SpotLight*>(selection.object);
        if (!light)
        {
            return;
        }
        float intensity = light->Intensity();
        float range = light->Range();
        DrawLightCommon(light->Transform(), light->ColorData(), intensity, range);
        light->SetIntensity(intensity);
        light->SetRange(range);

        DragDegrees("Yaw", light->Transform().rotation.yaw, -360.0f, 360.0f);
        DragDegrees("Pitch", light->Transform().rotation.pitch, -89.9f, 89.9f);

        float inner = light->InnerAngle();
        float outer = light->OuterAngle();
        if (DragDegrees("Inner angle", inner, 0.0f, 89.9f, 0.1f))
        {
            outer = (std::max)(outer, inner);
        }
        if (DragDegrees("Outer angle", outer, 0.1f, 89.9f, 0.1f))
        {
            inner = (std::min)(inner, outer);
        }
        light->SetInnerAngle(inner);
        light->SetOuterAngle(outer);
    }

    void ObjectInspectorPanel::DrawDirectionalLight(ApplicationCore& app)
    {
        DirectionalLightDetails::Draw(app);
    }

    void ObjectInspectorPanel::DrawWindSource(ApplicationCore& app, const EditorSelection& selection)
    {
        Renderer::Simulation::DynamicWindSource* source = app.GetDynamicWind().Find(selection.index);
        if (source == nullptr)
        {
            return;
        }
        UI::Text("Wind #%u", source->id);
        UI::DragFloat3("Position", source->position, 0.05f);
        UI::DragFloat("Radius", &source->radius, 0.05f, 0.05f, 100.0f);
        UI::DragFloat3("Velocity (m/s)", source->velocity, 0.05f);
        UI::DragFloat("Lifetime (s)", &source->lifetime, 0.05f, 0.0f, 600.0f);
        ImGui::SetItemTooltip("0 = stays until removed. At or below Age it expires next frame (undo cannot bring it back).");
        UI::TextDisabled("Age %.2f s", source->age);
    }

    void ObjectInspectorPanel::DrawSmokeSource(ApplicationCore& app)
    {
        float position[3];
        float radius = 0.0f;
        app.GetSmokeEmitter(position, radius);
        bool changed = UI::DragFloat3("Position", position, 0.05f);
        changed |= UI::DragFloat("Radius", &radius, 0.01f, 0.0f, 20.0f);
        if (changed)
        {
            app.SetSmokeEmitter(position[0], position[1], position[2], radius);
        }
        bool active = app.GetSmokeEmitterActive();
        if (UI::Checkbox("Emitting", &active))
        {
            app.SetSmokeEmitterActive(active);
        }
    }

    void ObjectInspectorPanel::DrawCamera(ApplicationCore& app, const EditorSelection& selection)
    {
        Camera* camera = static_cast<Camera*>(selection.object);
        if (!camera)
        {
            return;
        }

        Vector3 target = camera->Transform().position;
        if (DragPosition("Position", target))
        {
            camera->SetTarget(target.x, target.y, target.z);
        }

        float yaw = camera->Yaw();
        float pitch = camera->Pitch();
        bool angleChanged = false;
        angleChanged |= DragDegrees("Yaw", yaw, -360.0f, 360.0f);
        angleChanged |= DragDegrees("Pitch", pitch, -89.9f, 89.9f);
        if (angleChanged)
        {
            camera->SetYawPitch(yaw, pitch);
        }

        float distance = camera->Distance();
        if (UI::DragFloat("Distance", &distance, 0.05f, 0.05f, 200.0f))
        {
            camera->SetDistance(distance);
        }

        float clip[2] = { camera->NearClip(), camera->FarClip() };
        if (UI::DragFloat2("Near/Far", clip, 0.05f, 0.001f, 100000.0f))
        {
            camera->SetClipPlanes(clip[0], clip[1]);
        }

        float moveSpeed = camera->MoveSpeed();
        if (UI::DragFloat("Move speed", &moveSpeed, 0.05f, 0.0f, 1000.0f))
        {
            camera->SetMoveSpeed(moveSpeed);
        }

        // Read-only basis (was PBRApp's Camera tab).
        const Renderer::RenderCameraProxy proxy = camera->BuildRenderCameraProxy(1.0f, 1.0f);
        UI::TextDisabled("Forward %.3f %.3f %.3f", proxy.cameraForward[0], proxy.cameraForward[1], proxy.cameraForward[2]);
        UI::TextDisabled("Right   %.3f %.3f %.3f", proxy.cameraRight[0], proxy.cameraRight[1], proxy.cameraRight[2]);
        UI::TextDisabled("Up      %.3f %.3f %.3f", proxy.cameraUp[0], proxy.cameraUp[1], proxy.cameraUp[2]);

        // Exposure and lens flare are renderer-wide. The main camera always shows them (user decision
        // 2026-11-18), so they stay reachable while the Scene view shows the editor camera, which is not
        // listed in WorldObjects. "Look at the sun" turns the camera on screen.
        if (camera == app.GetMainCamera() || camera == app.GetViewCamera())
        {
            Camera* viewCamera = app.GetViewCamera();
            CameraLensDetails::Draw(app, viewCamera != nullptr ? *viewCamera : *camera);
        }
        else
        {
            UI::TextDisabled("Exposure / lens flare: select the main camera.");
        }
    }

    void ObjectInspectorPanel::DrawGIProbe(ApplicationCore& app, const EditorSelection& selection)
    {
        auto& renderer = Internal::RendererAccess::Get(app);
        const IrradianceProbeGrid& grid = renderer.GetProbeGrid();
        const int32_t stored = grid.FindStoredProbe(selection.index);
        if (stored < 0)
        {
            UI::TextDisabled("The probe layout no longer keeps this grid point.");
            return;
        }

        const uint32_t countX = grid.GetCountX();
        const uint32_t countY = grid.GetCountY();
        float position[3];
        grid.GetGridPointPosition(selection.index, position);
        UI::Text("Grid %u (%u, %u, %u)  stored %d", selection.index, selection.index % countX,
            (selection.index / countX) % countY, selection.index / (countX * countY), stored);
        UI::Text("Position %.3f %.3f %.3f", position[0], position[1], position[2]);

        // Read back on a new selection, when a bake starts or ends (a layout change rebakes, and may keep the grid index
        // while the buffer is rebuilt), when the probe moved or was renumbered, and on request.
        const bool baking = renderer.IsGIBaking();
        bool read = m_probeShRevision != selection.revision || baking != m_probeWasBaking || stored != m_probeShStored
            || position[0] != m_probeShPosition[0] || position[1] != m_probeShPosition[1] || position[2] != m_probeShPosition[2];
        m_probeWasBaking = baking;
        m_probeShStored = stored;
        std::copy(position, position + 3, m_probeShPosition);
        if (UI::Button("Read again"))
        {
            read = true;
        }
        if (read)
        {
            m_probeShRevision = selection.revision;
            Renderer::RHI::IRHIDevice* device = renderer.GetRhiDevice();
            m_probeShValid = device != nullptr && grid.ReadProbeSh(*device, static_cast<uint32_t>(stored), m_probeSh);
        }
        if (!grid.HasEverBaked())
        {
            UI::TextDisabled("Not baked yet: the buffer holds zeros.");
        }
        if (!m_probeShValid)
        {
            UI::TextDisabled("Readback failed (D3D12 only; or a layout change is pending).");
            return;
        }

        // Equirect unwrap of the irradiance: +Y up, +Z in the middle, longitude across, gamma 1/2.2 as DebugProbeGrid_PS.
        constexpr int CELLS_X = 64;
        constexpr int CELLS_Y = 32;
        constexpr float PI = 3.14159265f;
        const float width = std::max(64.0f, ImGui::GetContentRegionAvail().x);
        const float cell = width / CELLS_X;
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        for (int y = 0; y < CELLS_Y; ++y)
        {
            const float theta = (y + 0.5f) / CELLS_Y * PI;
            for (int x = 0; x < CELLS_X; ++x)
            {
                const float phi = ((x + 0.5f) / CELLS_X - 0.5f) * 2.0f * PI;
                const float n[3] = { std::sin(theta) * std::sin(phi), std::cos(theta), std::sin(theta) * std::cos(phi) };
                float rgb[3];
                IrradianceProbeGrid::EvaluateIrradianceSh(m_probeSh, n, rgb);
                // A NaN from a corrupt probe cache would reach ImGui's float -> int8 conversion: draw it black.
                const auto encode = [](float v) { return std::isfinite(v) ? std::pow(std::min(v, 1.0f), 1.0f / 2.2f) : 0.0f; };
                const ImU32 color = ImGui::ColorConvertFloat4ToU32(ImVec4(encode(rgb[0]), encode(rgb[1]), encode(rgb[2]), 1.0f));
                const ImVec2 cellMin(origin.x + x * cell, origin.y + y * cell);
                drawList->AddRectFilled(cellMin, ImVec2(cellMin.x + cell, cellMin.y + cell), color);
            }
        }
        ImGui::Dummy(ImVec2(width, cell * CELLS_Y));
        UI::TextDisabled("-Z      -X      +Z      +X      -Z");

        // .w: back-face share on coefficient 0, relocation offset on 1..3 (GI_Common.hlsli).
        UI::Text("Back-face %.3f  offset %.3f %.3f %.3f", m_probeSh[0][3], m_probeSh[1][3], m_probeSh[2][3], m_probeSh[3][3]);
        if (ImGui::BeginTable("ProbeSh", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchSame))
        {
            ImGui::TableSetupColumn("SH");
            ImGui::TableSetupColumn("R");
            ImGui::TableSetupColumn("G");
            ImGui::TableSetupColumn("B");
            ImGui::TableHeadersRow();
            for (uint32_t i = 0; i < IrradianceProbeGrid::kShCoefficientCount; ++i)
            {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                UI::Text("%u", i);
                for (int c = 0; c < 3; ++c)
                {
                    ImGui::TableNextColumn();
                    UI::Text("%.4f", m_probeSh[i][c]);
                }
            }
            ImGui::EndTable();
        }
    }
}
