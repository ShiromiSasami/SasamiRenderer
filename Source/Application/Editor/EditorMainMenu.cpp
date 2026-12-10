#include "Application/Editor/EditorMainMenu.h"
#include "Application/Tools/AppTools.h"

#include "Application/ApplicationCore.h"
#include "Application/Editor/ContentBrowserPanel.h"
#include "Application/Editor/EditorWindows.h"
#include "Application/Editor/ObjectInspectorPanel.h"
#include "Application/Editor/SceneHierarchyPanel.h"
#include "Application/Editor/EditorViewMode.h"
#include "Application/UI/ImGuiCoordinator.h"
#include "Application/UI/UIPanelRegistry.h"

#include "imgui.h"

#include <string>
#include <vector>
#include "Application/UI/UIParts.h"
#include "Application/UI/UIText.h"
#include "Application/UI/UILayout.h"

namespace SasamiEngine::inline Application::Editor
{
    namespace
    {
        // Window > Maximize: the view, the editor panels and every registered panel; one entry is checked.
        void DrawMaximizeMenu(UI::UIPanelRegistry& panels)
        {
            if (!ImGui::BeginMenu("Maximize"))
            {
                return;
            }
            UI::MaximizeState& maximize = ImGuiCoordinator::Instance().Maximize();
            const auto item = [&](const char* label, const std::string& target, const char* shortcut) {
                if (ImGui::MenuItem(label, shortcut, maximize.Current() == target))
                {
                    maximize.Toggle(target);
                }
            };
            item("Restore Layout", std::string(), "Esc");
            UI::Separator();
            item("View", UI::MaximizeState::VIEW, "F11");
            item(SceneHierarchyPanel::WINDOW_NAME, SceneHierarchyPanel::WINDOW_NAME, nullptr);
            item(ObjectInspectorPanel::WINDOW_NAME, ObjectInspectorPanel::WINDOW_NAME, nullptr);
            item(ContentBrowserPanel::WINDOW_NAME, ContentBrowserPanel::WINDOW_NAME, nullptr);
            for (const UI::PanelInfo& info : panels.List())
            {
                item(info.name.c_str(), info.name, nullptr);
            }
            UI::TextDisabled("Shift+Space maximizes the window under the mouse");
            ImGui::EndMenu();
        }

        void DrawWindowMenu(UI::UIPanelRegistry& panels, bool& showHierarchy, bool& showInspector,
                            bool& showContentBrowser, bool& resetLayout)
        {
            if (!ImGui::BeginMenu("Window"))
            {
                return;
            }

            UI::SeparatorText("Editor");
            ImGui::MenuItem(SceneHierarchyPanel::WINDOW_NAME, nullptr, &showHierarchy);
            ImGui::MenuItem(ObjectInspectorPanel::WINDOW_NAME, nullptr, &showInspector);
            ImGui::MenuItem(ContentBrowserPanel::WINDOW_NAME, nullptr, &showContentBrowser);
            if (ImGui::MenuItem("Reset Layout"))
            {
                resetLayout = true;
            }
            DrawMaximizeMenu(panels);

            // Categories in order of first registration.
            const std::vector<UI::PanelInfo> infos = panels.List();
            std::vector<std::string> categories;
            for (const UI::PanelInfo& info : infos)
            {
                bool seen = false;
                for (const std::string& category : categories)
                {
                    seen = seen || category == info.category;
                }
                if (!seen)
                {
                    categories.push_back(info.category);
                }
            }

            for (const std::string& category : categories)
            {
                UI::SeparatorText(category.c_str());
                for (const UI::PanelInfo& info : infos)
                {
                    if (info.category != category)
                    {
                        continue;
                    }
                    bool open = info.open;
                    if (ImGui::MenuItem(info.name.c_str(), nullptr, &open))
                    {
                        panels.SetOpen(info.name, open);
                    }
                }
            }
            ImGui::EndMenu();
        }

        void DrawEditMenu(ApplicationCore& app)
        {
            if (!ImGui::BeginMenu("Edit"))
            {
                return;
            }
            EditorWindows& editor = Tools::GetEditorWindows(app);
            const bool playing = editor.PlaySession().IsPlaying();
            const EditorUndoHistory& history = editor.UndoHistory();
            if (ImGui::MenuItem("Undo", "Ctrl+Z", false, !playing && history.UndoCount() > 0))
            {
                editor.Undo(app);
            }
            if (ImGui::MenuItem("Redo", "Ctrl+Y", false, !playing && history.RedoCount() > 0))
            {
                editor.Redo(app);
            }
            UI::Separator();
            if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, editor.CanDuplicateSelection(app)))
            {
                editor.DuplicateSelection(app);
            }
            if (ImGui::MenuItem("Delete", "Del", false, editor.CanDeleteSelection(app)))
            {
                editor.DeleteSelection(app);
            }
            ImGui::EndMenu();
        }

        void DrawAddMenu(ApplicationCore& app)
        {
            if (!ImGui::BeginMenu("Add"))
            {
                return;
            }
            SceneHierarchyPanel::DrawAddMenuItems(app);
            ImGui::EndMenu();
        }

        void DrawViewMenu(ApplicationCore& app)
        {
            if (!ImGui::BeginMenu("View"))
            {
                return;
            }
            const EditorViewMode current = CurrentEditorViewMode(app);
            const struct { EditorViewMode mode; const char* label; } items[] = {
                { EditorViewMode::Lit, "Lit" },
                { EditorViewMode::Unlit, "Unlit" },
                { EditorViewMode::Wireframe, "Wireframe" },
            };
            for (const auto& item : items)
            {
                if (ImGui::MenuItem(item.label, nullptr, current == item.mode))
                {
                    ApplyEditorViewMode(app, item.mode);
                }
            }
            UI::Separator();
            EditorStatsOverlay& stats = Tools::GetEditorWindows(app).StatsOverlay();
            if (ImGui::MenuItem("Show FPS", nullptr, stats.IsVisible()))
            {
                stats.SetVisible(!stats.IsVisible());
            }
            ImGui::EndMenu();
        }
    }

    void EditorMainMenu::Draw(ApplicationCore& app, UI::UIPanelRegistry& panels, bool& showHierarchy, bool& showInspector,
                              bool& showContentBrowser, bool& resetLayout)
    {
        if (!ImGui::BeginMainMenuBar())
        {
            return;
        }
        DrawEditMenu(app);
        DrawAddMenu(app);
        DrawWindowMenu(panels, showHierarchy, showInspector, showContentBrowser, resetLayout);
        DrawViewMenu(app);
        ImGui::EndMainMenuBar();
    }
}
