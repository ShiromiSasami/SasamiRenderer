#include "Application/Debug/RemoteControl/DebugEditorCommands.h"
#include "Application/Tools/AppTools.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Renderer/Runtime/Renderer.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/Editor/ContentAssetCatalog.h"
#include "Application/Editor/EditorGizmo.h"
#include "Application/Editor/EditorPicking.h"
#include "Application/Editor/EditorPlaySession.h"
#include "Application/Editor/EditorTransformMath.h"
#include "Application/Editor/EditorViewMode.h"
#include "Application/Editor/EditorViewportIcons.h"
#include "Application/Editor/EditorWindows.h"
#include "Application/Object/Camera.h"
#include "Application/Object/PointLight.h"
#include "Application/Object/SkinnedModel.h"
#include "Application/Object/SpotLight.h"
#include "Application/Object/StaticModel.h"
#include "Application/UI/ImGuiCoordinator.h"
#include "Application/UI/UIPanelRegistry.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        template <typename T>
        SObject* PickObject(const std::vector<T*>& list, size_t index)
        {
            return index < list.size() ? static_cast<SObject*>(list[index]) : nullptr;
        }

        bool ParseKind(const std::string& text, EditorObjectKind& kind)
        {
            const EditorObjectKind kinds[] = { EditorObjectKind::StaticModel, EditorObjectKind::SkinnedModel,
                EditorObjectKind::PointLight, EditorObjectKind::SpotLight, EditorObjectKind::Camera,
                EditorObjectKind::DirectionalLight, EditorObjectKind::GIProbe, EditorObjectKind::WindSource,
                EditorObjectKind::SmokeSource };
            for (EditorObjectKind k : kinds)
            {
                if (text == EditorObjectKindName(k))
                {
                    kind = k;
                    return true;
                }
            }
            return false;
        }

        std::string Select(ApplicationCore& app, const std::string& kindText, const std::string& indexText)
        {
            EditorObjectKind kind = EditorObjectKind::None;
            if (!ParseKind(kindText, kind))
                return "ERR kind must be static|skinned|point|spot|camera|directional|probe|wind|smoke";

            size_t index = 0;
            try {
                index = std::stoul(indexText);
            }
            catch (...) {
                return "ERR index must be an integer";
            }

            SObject* object = nullptr;
            switch (kind)
            {
            case EditorObjectKind::StaticModel: object = PickObject(app.GetStaticModels(), index); break;
            case EditorObjectKind::SkinnedModel: object = PickObject(app.GetSkinnedModels(), index); break;
            case EditorObjectKind::PointLight: object = PickObject(app.GetPointLightObjects(), index); break;
            case EditorObjectKind::SpotLight: object = PickObject(app.GetSpotLightObjects(), index); break;
            case EditorObjectKind::Camera: object = PickObject(app.GetCameraObjects(), index); break;
            default: break;
            }
            // A probe is addressed by its grid index (x fastest) and has no object.
            if (kind == EditorObjectKind::GIProbe)
            {
                if (index > UINT32_MAX || Internal::RendererAccess::Get(app).GetProbeGrid().FindStoredProbe(static_cast<uint32_t>(index)) < 0)
                    return "ERR no stored probe at that grid index (see editor probe)";
            }
            // A wind source is addressed by its id (fluid.wind list); the smoke emitter by 0.
            else if (kind == EditorObjectKind::WindSource)
            {
                if (index > UINT32_MAX || app.GetDynamicWind().Find(static_cast<uint32_t>(index)) == nullptr)
                    return "ERR no wind source with that id (see fluid.wind list)";
            }
            else if (kind == EditorObjectKind::SmokeSource)
            {
                if (!app.GetSmokeEnabled())
                    return "ERR smoke is off (smoke 1)";
                index = 0;
            }
            else if (kind == EditorObjectKind::DirectionalLight)
                index = 0;  // WorldObjects matches object-less entries by index
            else if (object == nullptr)
                return "ERR index out of range";

            Tools::GetEditorWindows(app).Selection().Select(kind, object, app.GetSceneGeneration(), static_cast<uint32_t>(index));
            return std::string("OK selected=") + kindText + " index=" + std::to_string(index);
        }

        template <typename T>
        long long IndexOf(const std::vector<T*>& list, const SObject* object)
        {
            for (size_t i = 0; i < list.size(); ++i)
            {
                if (static_cast<const SObject*>(list[i]) == object)
                    return static_cast<long long>(i);
            }
            return -1;
        }

        // Same path as a left click in the 3D view; x, y are main-viewport pixels.
        std::string Pick(ApplicationCore& app, const std::string& xText, const std::string& yText)
        {
            float x = 0.0f;
            float y = 0.0f;
            try {
                x = std::stof(xText);
                y = std::stof(yText);
            }
            catch (...) {
                return "ERR x y must be numbers";
            }

            EditorWindows& editor = Tools::GetEditorWindows(app);
            const EditorObjectKind kind = editor.PickAt(app, x, y);
            const SObject* object = editor.Selection().object;
            long long index = -1;
            switch (kind)
            {
            case EditorObjectKind::StaticModel: index = IndexOf(app.GetStaticModels(), object); break;
            case EditorObjectKind::SkinnedModel: index = IndexOf(app.GetSkinnedModels(), object); break;
            case EditorObjectKind::PointLight: index = IndexOf(app.GetPointLightObjects(), object); break;
            case EditorObjectKind::SpotLight: index = IndexOf(app.GetSpotLightObjects(), object); break;
            case EditorObjectKind::GIProbe:
            case EditorObjectKind::WindSource:
            case EditorObjectKind::SmokeSource: index = editor.Selection().index; break;
            default: break;
            }

            std::ostringstream out;
            out << "OK hit=" << EditorObjectKindName(kind) << " index=" << index;
            float boxMin[3], boxMax[3];
            const float* model = nullptr;
            if (GetSelectionBox(editor.Selection(), boxMin, boxMax, model))
            {
                out << " localMin=" << boxMin[0] << "," << boxMin[1] << "," << boxMin[2]
                    << " localMax=" << boxMax[0] << "," << boxMax[1] << "," << boxMax[2];
            }
            return out.str();
        }

        // The selected probe's SH, read back from the GPU as the Details panel does (D3D12 only).
        std::string ProbeInfo(ApplicationCore& app)
        {
            EditorWindows& editor = Tools::GetEditorWindows(app);
            SceneHierarchyPanel::ValidateSelection(app, editor.Selection());
            auto& renderer = Internal::RendererAccess::Get(app);
            const IrradianceProbeGrid& grid = renderer.GetProbeGrid();
            const std::vector<uint32_t>& gridIndices = grid.GetStoredGridIndices();
            if (editor.Selection().kind != EditorObjectKind::GIProbe)
            {
                return "ERR select a probe first: editor select probe <grid> (stored=" + std::to_string(gridIndices.size())
                    + " first=" + (gridIndices.empty() ? std::string("-1") : std::to_string(gridIndices.front())) + ")";
            }

            const uint32_t gridIndex = editor.Selection().index;
            const int32_t stored = grid.FindStoredProbe(gridIndex);
            float position[3];
            grid.GetGridPointPosition(gridIndex, position);
            float sh[IrradianceProbeGrid::kShCoefficientCount][4];
            Renderer::RHI::IRHIDevice* device = renderer.GetRhiDevice();
            if (stored < 0 || device == nullptr || !grid.ReadProbeSh(*device, static_cast<uint32_t>(stored), sh))
                return "ERR readback failed (D3D12 only, or a layout change is pending)";

            std::ostringstream out;
            out << "OK grid=" << gridIndex << " stored=" << stored << " baked=" << (grid.HasEverBaked() ? 1 : 0)
                << " pos=" << position[0] << "," << position[1] << "," << position[2]
                << " backface=" << sh[0][3] << " offset=" << sh[1][3] << "," << sh[2][3] << "," << sh[3][3];
            for (uint32_t i = 0; i < IrradianceProbeGrid::kShCoefficientCount; ++i)
                out << " sh" << i << "=" << sh[i][0] << "," << sh[i][1] << "," << sh[i][2];
            // Irradiance straight up and down, as the Details preview draws it.
            const float up[3] = { 0.0f, 1.0f, 0.0f };
            const float down[3] = { 0.0f, -1.0f, 0.0f };
            float rgbUp[3], rgbDown[3];
            IrradianceProbeGrid::EvaluateIrradianceSh(sh, up, rgbUp);
            IrradianceProbeGrid::EvaluateIrradianceSh(sh, down, rgbDown);
            out << " up=" << rgbUp[0] << "," << rgbUp[1] << "," << rgbUp[2]
                << " down=" << rgbDown[0] << "," << rgbDown[1] << "," << rgbDown[2];
            return out.str();
        }

        std::string ListPanels(ApplicationCore& app)
        {
            std::ostringstream out;
            EditorWindows& editor = Tools::GetEditorWindows(app);
            std::vector<UI::PanelInfo> infos;
            for (const char* name : { SceneHierarchyPanel::WINDOW_NAME, ObjectInspectorPanel::WINDOW_NAME, ContentBrowserPanel::WINDOW_NAME })
            {
                UI::PanelInfo info;
                info.category = "Editor";
                info.name = name;
                info.tabCount = 1;
                info.open = *editor.EditorPanelOpenFlag(name);
                infos.push_back(info);
            }
            const std::vector<UI::PanelInfo> registered = ImGuiCoordinator::Instance().Panels().List();
            infos.insert(infos.end(), registered.begin(), registered.end());
            out << "OK panels=" << infos.size();
            for (const UI::PanelInfo& info : infos)
            {
                const ImGuiWindow* window = ImGui::FindWindowByName(info.name.c_str());
                out << " [" << info.category << "/" << info.name << " tabs=" << info.tabCount
                    << " open=" << (info.open ? 1 : 0) << " dock=0x" << std::hex
                    << (window != nullptr ? window->DockId : 0u) << std::dec << "]";
            }
            return out.str();
        }

        // args: panel <name words...> on|off (names such as "PBR Controls" contain spaces).
        std::string SetPanelOpen(ApplicationCore& app, const std::vector<std::string>& args)
        {
            std::string name;
            for (size_t i = 1; i + 1 < args.size(); ++i)
            {
                name += (i > 1 ? " " : "") + args[i];
            }
            const std::string& state = args.back();
            if (state != "on" && state != "off")
                return "ERR last argument must be on or off";
            if (bool* editorPanelOpen = Tools::GetEditorWindows(app).EditorPanelOpenFlag(name))
                *editorPanelOpen = state == "on";
            else if (!ImGuiCoordinator::Instance().Panels().SetOpen(name, state == "on"))
                return "ERR no panel named '" + name + "' (see editor panels)";
            // A maximized panel is drawn regardless of its open flag, so closing it also restores.
            UI::MaximizeState& maximize = ImGuiCoordinator::Instance().Maximize();
            if (state == "off" && (maximize.Pending() == name || maximize.IsPanel(name)))
                maximize.Restore();
            return "OK panel=" + name + " open=" + (state == "on" ? "1" : "0");
        }

        std::string Status(ApplicationCore& app)
        {
            EditorWindows& editor = Tools::GetEditorWindows(app);
            SceneHierarchyPanel::ValidateSelection(app, editor.Selection());
            const EditorSelection& selection = editor.Selection();

            std::ostringstream out;
            out << "OK visible=" << (editor.IsVisible() ? 1 : 0)
                << " selected=" << EditorObjectKindName(selection.kind)
                << " static=" << app.GetStaticModels().size() << " skinned=" << app.GetSkinnedModels().size()
                << " point=" << app.GetPointLightObjects().size() << " spot=" << app.GetSpotLightObjects().size()
                << " cameras=" << app.GetCameraObjects().size();

            const float* matrix = nullptr;
            if (selection.kind == EditorObjectKind::StaticModel)
                matrix = static_cast<StaticModel*>(selection.object)->MeshComponentRef().GetModelMatrix();
            else if (selection.kind == EditorObjectKind::SkinnedModel)
                matrix = static_cast<SkinnedModel*>(selection.object)->SkinnedMeshComponentRef().GetModelMatrix();
            if (matrix != nullptr)
            {
                const EditorTrs trs = DecomposeTrs(matrix);
                out << " pos=" << trs.translation.x << "," << trs.translation.y << "," << trs.translation.z
                    << " scale=" << trs.scale.x << "," << trs.scale.y << "," << trs.scale.z;
            }
            if (selection.kind == EditorObjectKind::WindSource)
            {
                const Renderer::Simulation::DynamicWindSource* source = app.GetDynamicWind().Find(selection.index);
                out << " id=" << selection.index << " pos=" << source->position[0] << "," << source->position[1] << ","
                    << source->position[2] << " radius=" << source->radius;
            }
            else if (selection.kind == EditorObjectKind::SmokeSource)
            {
                float position[3];
                float radius = 0.0f;
                app.GetSmokeEmitter(position, radius);
                out << " pos=" << position[0] << "," << position[1] << "," << position[2] << " radius=" << radius;
            }
            if (selection.object != nullptr)
            {
                out << " objVisible=" << (selection.object->IsVisible() ? 1 : 0)
                    << " objUpdate=" << (selection.object->IsUpdateEnabled() ? 1 : 0);
            }
            return out.str();
        }

        // args: visible|update on|off, applied to the selected object (same as the Details checkboxes).
        std::string SetSelectionFlag(ApplicationCore& app, const std::string& flag, const std::string& state)
        {
            if (state != "on" && state != "off")
                return "ERR usage: editor visible|update on|off";
            EditorWindows& editor = Tools::GetEditorWindows(app);
            SceneHierarchyPanel::ValidateSelection(app, editor.Selection());
            SObject* object = editor.Selection().object;
            if (object == nullptr || editor.Selection().kind == EditorObjectKind::Camera)
                return "ERR select a model or a point / spot light first";
            if (flag == "visible")
            {
                object->SetVisible(state == "on");
                app.InvalidateRenderObjects();
            }
            else
            {
                object->SetUpdateEnabled(state == "on");
            }
            return std::string("OK objVisible=") + (object->IsVisible() ? "1" : "0")
                 + " objUpdate=" + (object->IsUpdateEnabled() ? "1" : "0");
        }

        // args: content list | refresh | open on|off | add <relpath>
        // Every value the snapshot is meant to restore, flattened in a fixed order (compared bit for bit).
        std::vector<float> SceneFingerprint(const ApplicationCore& app)
        {
            std::vector<float> values;
            for (StaticModel* model : app.GetStaticModels())
            {
                const float* m = model->MeshComponentRef().GetModelMatrix();
                values.insert(values.end(), m, m + 16);
            }
            for (SkinnedModel* model : app.GetSkinnedModels())
            {
                const float* m = model->SkinnedMeshComponentRef().GetModelMatrix();
                values.insert(values.end(), m, m + 16);
            }
            for (PointLight* light : app.GetPointLightObjects())
            {
                const Vector3& p = light->Transform().position;
                values.insert(values.end(), { p.x, p.y, p.z, light->Intensity(), light->Range() });
                values.insert(values.end(), light->ColorData(), light->ColorData() + 4);
            }
            for (SpotLight* light : app.GetSpotLightObjects())
            {
                const Vector3& p = light->Transform().position;
                values.insert(values.end(), { p.x, p.y, p.z, light->Intensity(), light->Range(),
                                              light->InnerAngle(), light->OuterAngle() });
            }
            for (Camera* camera : app.GetCameraObjects())
            {
                const Vector3& t = camera->Transform().position;
                values.insert(values.end(), { t.x, t.y, t.z, camera->Yaw(), camera->Pitch(), camera->Distance() });
            }
            const DirectionalLight& sun = app.GetDirectionalLight();
            values.insert(values.end(), { sun.yaw, sun.pitch, sun.intensity, sun.distance });
            for (const Renderer::Simulation::DynamicWindSource& source : app.GetDynamicWind().Sources())
            {
                values.insert(values.end(), source.position, source.position + 3);
                values.insert(values.end(), source.velocity, source.velocity + 3);
                values.insert(values.end(), { source.radius, source.lifetime });
            }
            float smoke[3];
            float smokeRadius = 0.0f;
            app.GetSmokeEmitter(smoke, smokeRadius);
            values.insert(values.end(), { smoke[0], smoke[1], smoke[2], smokeRadius, app.GetSmokeEmitterActive() ? 1.0f : 0.0f });
            return values;
        }

        // Play, disturb every kind of object the snapshot covers, Stop, and compare against the state before Play.
        std::string PlayCheck(ApplicationCore& app)
        {
            EditorPlaySession& session = Tools::GetEditorWindows(app).PlaySession();
            if (session.IsPlaying())
            {
                return "ERR already playing (editor stop first)";
            }
            const std::vector<float> before = SceneFingerprint(app);
            session.Play(app);

            uint32_t disturbed = 0;
            for (StaticModel* model : app.GetStaticModels())
            {
                float m[16];
                std::memcpy(m, model->MeshComponentRef().GetModelMatrix(), sizeof(m));
                m[12] += 1.0f;
                model->MeshComponentRef().SetModelMatrix(m);
                ++disturbed;
            }
            for (SkinnedModel* model : app.GetSkinnedModels())
            {
                float m[16];
                std::memcpy(m, model->SkinnedMeshComponentRef().GetModelMatrix(), sizeof(m));
                m[12] += 1.0f;
                model->SkinnedMeshComponentRef().SetModelMatrix(m);
                ++disturbed;
            }
            for (PointLight* light : app.GetPointLightObjects())
            {
                light->Transform().position.y += 1.0f;
                light->SetIntensity(light->Intensity() * 2.0f + 1.0f);
                ++disturbed;
            }
            for (SpotLight* light : app.GetSpotLightObjects())
            {
                light->Transform().position.y += 1.0f;
                ++disturbed;
            }
            for (Camera* camera : app.GetCameraObjects())
            {
                camera->SetDistance(camera->Distance() + 1.0f);
                camera->SetYawPitch(camera->Yaw() + 0.5f, camera->Pitch());
                ++disturbed;
            }
            DirectionalLight sun = app.GetDirectionalLight();
            sun.yaw += 0.5f;
            sun.intensity += 1.0f;
            app.SetDirectionalLight(sun);
            for (const Renderer::Simulation::DynamicWindSource& source : app.GetDynamicWind().Sources())
            {
                Renderer::Simulation::DynamicWindSource* edited = app.GetDynamicWind().Find(source.id);
                edited->position[1] += 1.0f;
                edited->velocity[0] += 1.0f;
                ++disturbed;
            }
            float smoke[3];
            float smokeRadius = 0.0f;
            app.GetSmokeEmitter(smoke, smokeRadius);
            app.SetSmokeEmitter(smoke[0] + 0.5f, smoke[1], smoke[2], smokeRadius + 0.1f);
            app.InvalidateRenderObjects();
            const bool changed = SceneFingerprint(app) != before;

            EditorSceneRestoreReport report;
            session.Stop(app, &report);
            const std::vector<float> after = SceneFingerprint(app);
            uint32_t mismatch = after.size() == before.size() ? 0u : 1u;
            for (size_t i = 0; after.size() == before.size() && i < before.size(); ++i)
            {
                mismatch += std::memcmp(&before[i], &after[i], sizeof(float)) != 0 ? 1u : 0u;
            }
            std::ostringstream out;
            out << (mismatch == 0 && changed ? "OK" : "FAIL") << " values=" << before.size()
                << " disturbed=" << disturbed << " changed=" << (changed ? 1 : 0) << " mismatch=" << mismatch
                << " restored=" << report.restored << " missing=" << report.missing << " added=" << report.added;
            return out.str();
        }

        bool ParseAddKind(const std::string& text, EditorObjectKind& kind)
        {
            if (text == "point") { kind = EditorObjectKind::PointLight; return true; }
            if (text == "spot") { kind = EditorObjectKind::SpotLight; return true; }
            if (text == "camera") { kind = EditorObjectKind::Camera; return true; }
            return false;
        }

        std::string CountLine(const ApplicationCore& app)
        {
            return " points=" + std::to_string(app.GetPointLightObjects().size()) + " spots="
                 + std::to_string(app.GetSpotLightObjects().size()) + " cameras="
                 + std::to_string(app.GetCameraObjects().size()) + " statics="
                 + std::to_string(app.GetStaticModels().size());
        }

        // ED-0 round trip: add one of each kind, edit them, delete them, then undo everything step by
        // step (objects come back with their edited state) and redo it all. Compares object counts and
        // the scene fingerprint at each end. Leaves the scene as it started and clears the history.
        std::string AddDeleteCheck(ApplicationCore& app)
        {
            EditorWindows& editor = Tools::GetEditorWindows(app);
            if (editor.PlaySession().IsPlaying())
            {
                return "ERR stop playing first";
            }
            EditorUndoHistory& history = editor.UndoHistory();
            history.Clear();
            const std::string startCounts = CountLine(app);
            const std::vector<float> start = SceneFingerprint(app);
            const EditorObjectKind kinds[] = { EditorObjectKind::PointLight, EditorObjectKind::SpotLight,
                                               EditorObjectKind::Camera };
            uint32_t steps = 0;
            for (EditorObjectKind kind : kinds)
            {
                if (editor.AddObject(app, kind).rfind("OK", 0) != 0)
                {
                    return std::string("FAIL add ") + EditorObjectKindName(kind);
                }
                ++steps;
                // An edit through the snapshot path, so undo has to bring the edited value back.
                EditorSceneSnapshot before;
                before.CaptureObject(app, kind, editor.Selection().object);
                if (kind == EditorObjectKind::Camera)
                {
                    Camera* camera = static_cast<Camera*>(editor.Selection().object);
                    camera->SetDistance(camera->Distance() + 0.75f);
                }
                else
                {
                    TransformComponent& t = kind == EditorObjectKind::PointLight
                        ? static_cast<PointLight*>(editor.Selection().object)->Transform()
                        : static_cast<SpotLight*>(editor.Selection().object)->Transform();
                    t.position.y += 0.75f;
                }
                EditorSceneSnapshot after;
                after.CaptureObject(app, kind, editor.Selection().object);
                history.Record(before, after);
                ++steps;
            }
            const std::string addedCounts = CountLine(app);
            const std::vector<float> added = SceneFingerprint(app);
            // Delete the three new objects (the last added is selected; select the others by list order).
            for (EditorObjectKind kind : kinds)
            {
                SObject* last = nullptr;
                if (kind == EditorObjectKind::PointLight) last = app.GetPointLightObjects().back();
                if (kind == EditorObjectKind::SpotLight) last = app.GetSpotLightObjects().back();
                if (kind == EditorObjectKind::Camera) last = app.GetCameraObjects().back();
                editor.Selection().Select(kind, last, app.GetSceneGeneration());
                if (editor.DeleteSelection(app).rfind("OK", 0) != 0)
                {
                    return std::string("FAIL delete ") + EditorObjectKindName(kind);
                }
                ++steps;
            }
            const bool deletedOk = CountLine(app) == startCounts;
            uint32_t undone = 0;
            while (editor.Undo(app)) { ++undone; }
            const bool undoOk = CountLine(app) == startCounts && SceneFingerprint(app) == start;
            // Redo up to (not including) the deletes: adds + edits.
            for (uint32_t i = 0; i < 6; ++i) { editor.Redo(app); }
            const bool redoOk = CountLine(app) == addedCounts && SceneFingerprint(app) == added;
            while (editor.Redo(app)) {}
            const bool redoAllOk = CountLine(app) == startCounts;
            history.Clear();
            editor.Selection().Clear();
            const bool ok = deletedOk && undone == steps && undoOk && redoOk && redoAllOk;
            std::ostringstream out;
            out << (ok ? "OK" : "FAIL") << " steps=" << steps << " undone=" << undone << " deleted=" << deletedOk
                << " undo=" << undoOk << " redoAdd=" << redoOk << " redoAll=" << redoAllOk << " start:" << startCounts
                << " added:" << addedCounts;
            return out.str();
        }

        // Records one edit per kind of object through the same path the panels use (before/after of the
        // selected object), undoes them all, compares with the start, redoes them all, compares with the
        // edited state. The history is cleared before and after.
        std::string UndoCheck(ApplicationCore& app)
        {
            EditorWindows& editor = Tools::GetEditorWindows(app);
            if (editor.PlaySession().IsPlaying())
            {
                return "ERR stop playing first";
            }
            EditorUndoHistory& history = editor.UndoHistory();
            history.Clear();
            const std::vector<float> start = SceneFingerprint(app);

            uint32_t recorded = 0;
            const auto edit = [&](EditorObjectKind kind, const void* object, uint32_t index, const auto& mutate) {
                EditorSceneSnapshot before;
                before.CaptureObject(app, kind, object, index);
                mutate();
                EditorSceneSnapshot after;
                after.CaptureObject(app, kind, object, index);
                history.Record(before, after);
                ++recorded;
            };
            for (StaticModel* model : app.GetStaticModels())
            {
                edit(EditorObjectKind::StaticModel, model, 0, [model]() {
                    float m[16];
                    std::memcpy(m, model->MeshComponentRef().GetModelMatrix(), sizeof(m));
                    m[13] += 0.5f;
                    model->MeshComponentRef().SetModelMatrix(m);
                });
            }
            for (PointLight* light : app.GetPointLightObjects())
            {
                edit(EditorObjectKind::PointLight, light, 0, [light]() { light->Transform().position.x += 0.5f; });
            }
            for (Camera* camera : app.GetCameraObjects())
            {
                edit(EditorObjectKind::Camera, camera, 0, [camera]() { camera->SetDistance(camera->Distance() + 0.5f); });
            }
            edit(EditorObjectKind::DirectionalLight, nullptr, 0, [&app]() {
                DirectionalLight sun = app.GetDirectionalLight();
                sun.pitch *= 0.5f;
                app.SetDirectionalLight(sun);
            });
            std::vector<uint32_t> windIds;
            for (const Renderer::Simulation::DynamicWindSource& source : app.GetDynamicWind().Sources())
            {
                windIds.push_back(source.id);
            }
            for (uint32_t id : windIds)
            {
                edit(EditorObjectKind::WindSource, nullptr, id, [&app, id]() {
                    Renderer::Simulation::DynamicWindSource* source = app.GetDynamicWind().Find(id);
                    source->position[2] += 0.5f;
                    source->radius += 0.25f;
                });
            }
            if (app.GetSmokeEnabled())
            {
                edit(EditorObjectKind::SmokeSource, nullptr, 0, [&app]() {
                    float position[3];
                    float radius = 0.0f;
                    app.GetSmokeEmitter(position, radius);
                    app.SetSmokeEmitter(position[0], position[1] + 0.5f, position[2], radius);
                });
            }
            // A no-op edit must not add an entry.
            EditorSceneSnapshot same;
            same.CaptureObject(app, EditorObjectKind::DirectionalLight, nullptr);
            history.Record(same, same);
            const size_t entries = history.UndoCount();
            const std::vector<float> edited = SceneFingerprint(app);

            while (editor.Undo(app)) {}
            const std::vector<float> undone = SceneFingerprint(app);
            while (editor.Redo(app)) {}
            const std::vector<float> redone = SceneFingerprint(app);
            while (editor.Undo(app)) {}
            history.Clear();

            const auto diff = [](const std::vector<float>& a, const std::vector<float>& b) {
                if (a.size() != b.size()) return static_cast<uint32_t>(1u + a.size());
                uint32_t n = 0;
                for (size_t i = 0; i < a.size(); ++i) n += std::memcmp(&a[i], &b[i], sizeof(float)) != 0 ? 1u : 0u;
                return n;
            };
            const uint32_t undoMismatch = diff(start, undone);
            const uint32_t redoMismatch = diff(edited, redone);
            const bool ok = entries == recorded && undoMismatch == 0 && redoMismatch == 0 && edited != start;
            std::ostringstream out;
            out << (ok ? "OK" : "FAIL") << " recorded=" << recorded << " entries=" << entries
                << " undoMismatch=" << undoMismatch << " redoMismatch=" << redoMismatch
                << " values=" << start.size();
            return out.str();
        }

        std::string Play(ApplicationCore& app, const std::vector<std::string>& args)
        {
            EditorPlaySession& session = Tools::GetEditorWindows(app).PlaySession();
            if (args[0] == "play" && args.size() == 2 && args[1] == "check")
            {
                return PlayCheck(app);
            }
            if (args[0] == "play" && args.size() == 2 && (args[1] == "full" || args[1] == "view"))
            {
                // Sets where the next Play shows the game (also while playing: applies at once).
                session.SetFullWindow(args[1] == "full");
                return std::string("OK playIn=") + (session.IsFullWindow() ? "full" : "view");
            }
            if (args[0] == "play")
            {
                return session.Play(app) ? "OK playing=1" : "ERR already playing";
            }
            if (args[0] == "stop")
            {
                EditorSceneRestoreReport report;
                if (!session.Stop(app, &report))
                {
                    return "ERR not playing";
                }
                return "OK playing=0 restored=" + std::to_string(report.restored) + " missing="
                     + std::to_string(report.missing) + " added=" + std::to_string(report.added);
            }
            return std::string("OK playing=") + (session.IsPlaying() ? "1" : "0") + " mode=" + EditorModeName(app.GetEditorMode())
                   + " view=" + EngineViewKindName(app.GetActiveView().kind)
                   + " playIn=" + (session.IsFullWindow() ? "full" : "view");
        }

        std::string Content(ApplicationCore& app, const std::vector<std::string>& args)
        {
            EditorWindows& editor = Tools::GetEditorWindows(app);
            ContentBrowserPanel& browser = editor.ContentBrowser();
            if (args.size() == 2 && (args[1] == "list" || args[1] == "refresh"))
            {
                if (args[1] == "refresh" || !browser.Catalog().HasScanned())
                    browser.Catalog().Scan();
                std::ostringstream out;
                out << "OK models=" << browser.Catalog().Entries().size();
                for (const ContentAssetEntry& entry : browser.Catalog().Entries())
                    out << " " << entry.relPath;
                return out.str();
            }
            if (args.size() == 3 && args[1] == "open" && (args[2] == "on" || args[2] == "off"))
            {
                editor.SetContentBrowserOpen(args[2] == "on");
                return std::string("OK content=") + (args[2] == "on" ? "1" : "0");
            }
            if (args.size() == 3 && args[1] == "add")
                return browser.AddToScene(app, editor.Selection(), args[2]);
            return "ERR usage: editor content list | refresh | open on|off | add <Assets-relative path>";
        }
        std::string Gizmo(ApplicationCore& app, const std::vector<std::string>& args)
        {
            EditorGizmo& gizmo = Tools::GetEditorWindows(app).Gizmo();
            if (args.size() == 2)
            {
                if (args[1] == "translate")
                    gizmo.SetOperation(EditorGizmoOperation::Translate);
                else if (args[1] == "rotate")
                    gizmo.SetOperation(EditorGizmoOperation::Rotate);
                else if (args[1] == "scale")
                    gizmo.SetOperation(EditorGizmoOperation::Scale);
                else if (args[1] == "local")
                    gizmo.SetSpace(EditorGizmoSpace::Local);
                else if (args[1] == "world")
                    gizmo.SetSpace(EditorGizmoSpace::World);
                else if (args[1] != "status")
                    return "ERR usage: editor gizmo translate|rotate|scale|local|world|status";
            }
            return std::string("OK op=") + EditorGizmoOperationName(gizmo.Operation()) + " space="
                 + EditorGizmoSpaceName(gizmo.Space()) + " using=" + (gizmo.IsUsing() ? "1" : "0")
                 + " edits=" + std::to_string(gizmo.EditCount())
                 + " input=" + (gizmo.LastInputEnabled() ? "1" : "0")
                 + " wantMouse=" + (ImGui::GetIO().WantCaptureMouse ? "1" : "0")
                 + " mouse=" + std::to_string(static_cast<int>(ImGui::GetIO().MousePos.x)) + ","
                 + std::to_string(static_cast<int>(ImGui::GetIO().MousePos.y))
                 + " hovered=" + (GImGui->HoveredWindow != nullptr ? GImGui->HoveredWindow->Name : "none");
        }
    }

    void RegisterEditorCommands(DebugCommandRegistry& registry, ApplicationCore& app)
    {
        registry.Register("editor", "on | off | status | select <static|skinned|point|spot|camera|directional|probe|wind|smoke> <index> | pick <x> <y> | probe | visible on|off | update on|off | panels | panel <name> on|off | view [lit|unlit|wireframe] | content list|refresh|open on|off|add <relpath> | gizmo translate|rotate|scale|local|world|status | undo | redo | undocheck | add point|spot|camera | duplicate | delete | adddeletecheck | icons [on|off] | stats [on|off] | layout reset | play [check|full|view] | stop | playstate | tab [scene|game] | split on|off | maximize [view|off|<panel>] | selftest - UE-style editor: WorldObjects/Details/Content Browser docked (Ctrl+E toggles, left click in the view picks, Window menu opens panels and resets the layout, View menu sets the view mode, the Play/Stop toolbar restores the edited scene, the ImGuizmo gizmo moves the selection; Space cycles T/R/S; F11 maximizes the view, Shift+Space the window under the mouse, Esc restores)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.size() == 1 && (args[0] == "on" || args[0] == "off")) {
                    Tools::GetEditorWindows(app).SetVisible(args[0] == "on");
                    return std::string("OK visible=") + (args[0] == "on" ? "1" : "0");
                }

                if (args.size() == 1 && args[0] == "status")
                    return Status(app);

                if (args.size() == 3 && args[0] == "select")
                    return Select(app, args[1], args[2]);

                if (args.size() == 3 && args[0] == "pick")
                    return Pick(app, args[1], args[2]);

                if (args.size() == 1 && args[0] == "probe")
                    return ProbeInfo(app);

                if (args.size() == 2 && (args[0] == "visible" || args[0] == "update"))
                    return SetSelectionFlag(app, args[0], args[1]);

                if (args.size() == 1 && args[0] == "panels")
                    return ListPanels(app);

                if (args.size() >= 3 && args[0] == "panel")
                    return SetPanelOpen(app, args);

                if (args.size() >= 2 && args[0] == "content")
                    return Content(app, args);

                if (args.size() == 1 && (args[0] == "undo" || args[0] == "redo"))
            {
                EditorWindows& editor = Tools::GetEditorWindows(app);
                const bool done = args[0] == "undo" ? editor.Undo(app) : editor.Redo(app);
                return std::string(done ? "OK " : "OK nothing ") + args[0]
                     + " undo=" + std::to_string(editor.UndoHistory().UndoCount())
                     + " redo=" + std::to_string(editor.UndoHistory().RedoCount());
            }
            if (args.size() == 1 && args[0] == "undocheck")
            {
                return UndoCheck(app);
            }
            if (args.size() == 2 && args[0] == "add")
            {
                EditorObjectKind kind = EditorObjectKind::None;
                if (!ParseAddKind(args[1], kind))
                {
                    return "ERR usage: editor add point|spot|camera";
                }
                const std::string result = Tools::GetEditorWindows(app).AddObject(app, kind);
                return result + CountLine(app);
            }
            if (args.size() == 1 && args[0] == "delete")
            {
                const std::string result = Tools::GetEditorWindows(app).DeleteSelection(app);
                return result + CountLine(app);
            }
            if (args.size() == 1 && args[0] == "duplicate")
            {
                const std::string result = Tools::GetEditorWindows(app).DuplicateSelection(app);
                return result + CountLine(app);
            }
            if ((args.size() == 1 || args.size() == 2) && args[0] == "icons")
            {
                EditorViewportIcons& icons = Tools::GetEditorWindows(app).ViewportIcons();
                if (args.size() == 2)
                {
                    if (args[1] != "on" && args[1] != "off")
                    {
                        return "ERR usage: editor icons [on|off]";
                    }
                    icons.SetVisible(args[1] == "on");
                }
                return std::string("OK icons=") + (icons.IsVisible() ? "on" : "off")
                     + " drawn=" + std::to_string(icons.LastIconCount());
            }
            if ((args.size() == 1 || args.size() == 2) && args[0] == "stats")
            {
                EditorStatsOverlay& stats = Tools::GetEditorWindows(app).StatsOverlay();
                if (args.size() == 2)
                {
                    if (args[1] != "on" && args[1] != "off")
                    {
                        return "ERR usage: editor stats [on|off]";
                    }
                    stats.SetVisible(args[1] == "on");
                }
                return std::string("OK stats=") + (stats.IsVisible() ? "on" : "off");
            }
            if (args.size() == 1 && args[0] == "adddeletecheck")
            {
                return AddDeleteCheck(app);
            }
            if (args.size() == 2 && args[0] == "layout" && args[1] == "reset") {
                    Tools::GetEditorWindows(app).RequestLayoutReset();
                    return "OK layout=reset";
                }

                if ((args.size() == 1 || args.size() == 2) && args[0] == "gizmo")
                    return Gizmo(app, args);

                if (!args.empty() && (args[0] == "play" || args[0] == "stop" || args[0] == "playstate"))
                    return Play(app, args);

                if (!args.empty() && args[0] == "maximize") {
                    // editor maximize [view|off|<panel name>] - applies on the next frame.
                    UI::MaximizeState& maximize = ImGuiCoordinator::Instance().Maximize();
                    if (args.size() >= 2) {
                        std::string target = args[1];
                        for (size_t i = 2; i < args.size(); ++i) {
                            target += " " + args[i];
                        }
                        if (target == "off") {
                            maximize.Restore();
                        } else if (target == "view") {
                            maximize.Request(UI::MaximizeState::VIEW);
                        } else if (Tools::GetEditorWindows(app).IsMaximizable(target)) {
                            maximize.Request(target);
                        } else {
                            return "ERR unknown window: " + target + " (editor panels lists them)";
                        }
                    }
                    const auto name = [](const std::string& target) {
                        return target.empty() ? std::string("off") : (target == UI::MaximizeState::VIEW ? std::string("view") : target);
                    };
                    return "OK maximize=" + name(maximize.Pending()) + " current=" + name(maximize.Current());
                }

                if (args.size() == 2 && args[0] == "split" && (args[1] == "on" || args[1] == "off")) {
                    app.GetViewportManager().SetSplit(args[1] == "on");
                    return std::string("OK split=") + args[1];
                }

                if ((args.size() == 1 || args.size() == 2) && args[0] == "tab") {
                    ViewportManager& viewports = app.GetViewportManager();
                    if (args.size() == 2) {
                        if (args[1] == "scene") {
                            viewports.SelectView(EngineViewKind::Scene);
                        } else if (args[1] == "game") {
                            viewports.SelectView(EngineViewKind::Game);
                        } else {
                            return "ERR tab must be scene or game";
                        }
                    }
                    // The active view follows on the next frame's update.
                    const EngineViewport view = app.GetActiveView();
                    RenderEngine& renderer = Internal::RendererAccess::Get(app);
                    return std::string("OK tab=") + EngineViewKindName(viewports.SelectedView())
                         + " view=" + EngineViewKindName(view.kind)
                         + " rect=" + std::to_string(static_cast<int>(view.width)) + "x" + std::to_string(static_cast<int>(view.height))
                         + " render=" + std::to_string(renderer.GetViewOutputWidth()) + "x" + std::to_string(renderer.GetViewOutputHeight())
                         + " deferredFrames=" + std::to_string(app.GetViewportPresenter().DeferredFrames())
                         + " split=" + (viewports.IsSplit() ? "1" : "0")
                         + " renderKind=" + EngineViewKindName(viewports.RenderKind())
                         + " slots=" + std::to_string(renderer.GetViewOutputSlotCount());
                }

                if ((args.size() == 1 || args.size() == 2) && args[0] == "view") {
                    if (args.size() == 2) {
                        EditorViewMode mode = EditorViewMode::Lit;
                        if (!ParseEditorViewMode(args[1].c_str(), mode))
                            return "ERR view must be lit, unlit or wireframe";
                        ApplyEditorViewMode(app, mode);
                    }
                    return std::string("OK view=") + EditorViewModeName(CurrentEditorViewMode(app));
                }

                if (args.size() == 1 && args[0] == "selftest") {
                    int checks = 0;
                    int failures = RunEditorTransformSelfTest(checks);
                    failures += RunEditorPickingSelfTest(checks);
                    failures += UI::RunPanelRegistrySelfTest(checks);
                    failures += UI::RunMaximizeStateSelfTest(checks);
                    failures += RunEditorViewModeSelfTest(checks);
                    failures += RunContentAssetCatalogSelfTest(checks);
                    failures += RunEditorGizmoSelfTest(checks);
                    return std::string(failures == 0 ? "OK" : "FAIL") + " checks=" + std::to_string(checks)
                        + " failures=" + std::to_string(failures);
                }

                return "ERR usage: editor on | off | status | select <kind> <index> | pick <x> <y> | probe | visible on|off | update on|off | panels | panel <name> on|off | view [lit|unlit|wireframe] | content ... | gizmo <op|space|status> | layout reset | play [check|full|view] | stop | playstate | tab [scene|game] | split on|off | maximize [view|off|<panel>] | selftest";
            });
    }
}
