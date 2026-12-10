#include "Application/Viewport/ViewportPresenter.h"
#include "Application/Internal/RendererAccess.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <dxgiformat.h>

#include "imgui_internal.h"
#include "Application/ApplicationCore.h"
#include "Renderer/Runtime/Renderer.h"
#include "Application/UI/ImGuiCoordinator.h"
#include "Application/UI/UIParts.h"

namespace SasamiEngine::inline Application::Viewport
{
    void ViewportPresenter::DrawBackground(ApplicationCore& app, ImGuiID dockSpaceId)
    {
        ViewportManager& viewports = app.GetViewportManager();
        RenderEngine* renderer = app.IsRendererReady() ? &Internal::RendererAccess::Get(app) : nullptr;
        const ImGuiDockNode* central = dockSpaceId != 0 ? ImGui::DockBuilderGetCentralNode(dockSpaceId) : nullptr;
        // Maximized view: the whole work area (below the main menu bar) instead of the central node.
        // A maximized panel covers the view with an opaque window; the view keeps its last node rect
        // (the dock space is kept alive, not laid out), so restoring does not resize anything.
        const ImGuiViewport* mainViewport = ImGui::GetMainViewport();
        const bool viewMaximized = ImGuiCoordinator::Instance().Maximize().IsView();
        const ImVec2 areaPos = viewMaximized ? mainViewport->WorkPos : (central != nullptr ? central->Pos : ImVec2());
        const ImVec2 areaSize = viewMaximized ? mainViewport->WorkSize : (central != nullptr ? central->Size : ImVec2());
        const bool want = renderer != nullptr && renderer->SupportsViewOutput() && renderer->SupportsD3D12OverlayRendering()
                       && app.GetTools() != nullptr && app.GetTools()->PresentsEditorView()
                       && ImGuiCoordinator::Instance().IsDrawVisible()
                       && (viewMaximized || central != nullptr) && areaSize.x >= 2.0f && areaSize.y >= 2.0f;
        if (!want)
        {
            if (m_presenting && renderer != nullptr)
            {
                renderer->SetViewOutput(false);
            }
            m_presenting = false;
            viewports.ClearViewRect();
            return;
        }

        // The view is rendered at the central node's pixel size (UE's level viewport), so the
        // projection takes the node's aspect and nothing is scaled. V3-1 split: two halves of the
        // same size (Scene left, Game right) with a small gap, one render target slot each.
        const bool split = viewports.IsSplitRequested();
        constexpr float SPLIT_GAP = 4.0f;
        const float x = std::floor(areaPos.x);
        const float y = std::floor(areaPos.y);
        const float areaW = std::floor(areaSize.x);
        const UINT rectWidth = static_cast<UINT>((std::max)(1.0f, split ? std::floor((areaW - SPLIT_GAP) * 0.5f) : areaW));
        const UINT rectHeight = static_cast<UINT>((std::max)(1.0f, std::floor(areaSize.y)));
        UINT width = rectWidth;
        UINT height = rectHeight;
        // RP-1: a reflection probe capture renders its cube faces at a fixed size; the image is stretched
        // into the rect for those few frames.
        const bool sizeOverride = renderer->GetViewOutputSizeOverride(width, height);
        const UINT slots = split ? 2u : 1u;
        // V2c: while the left button is held (dragging a dock splitter, resizing a docked panel) a
        // size change would wait for the GPU and reallocate every size-dependent target each frame.
        // Keep rendering at the old size and stretch the image into the new rect instead (the camera
        // aspect already follows the rect, so shapes stay right); resize once the button is released.
        const bool sizeChanged = renderer->GetViewOutputWidth() != width || renderer->GetViewOutputHeight() != height;
        const bool deferResize = !sizeOverride && m_presenting && renderer->IsViewOutputEnabled() && ImGui::IsMouseDown(ImGuiMouseButton_Left)
                              && renderer->GetViewOutputSlotCount() == slots;
        if (!deferResize)
        {
            renderer->SetViewOutput(true, width, height, slots);
        }
        else if (sizeChanged)
        {
            ++m_deferredFrames;
        }
        m_presenting = renderer->IsViewOutputEnabled();
        if (!m_presenting)
        {
            viewports.ClearViewRect();
            return;
        }

        const float w = static_cast<float>(rectWidth);
        const float h = static_cast<float>(rectHeight);
        const UINT shown = renderer->GetViewOutputSlotCount();
        if (shown == 2)
        {
            const float sceneRect[4] = { x, y, w, h };
            const float gameRect[4] = { x + w + SPLIT_GAP, y, w, h };
            viewports.SetSplitRects(sceneRect, gameRect);
        }
        else
        {
            viewports.SetViewRect(x, y, w, h);
        }

        ImDrawList* drawList = ImGui::GetBackgroundDrawList();
        for (UINT slot = 0; slot < shown; ++slot)
        {
            ID3D12Resource* output = renderer->GetViewOutputResource(slot);
            if (output == nullptr)
            {
                continue;
            }
            const ImTextureID id = ImGuiCoordinator::Instance().GetExternalTextureId(
                output, static_cast<uint32_t>(output->GetDesc().Format), renderer->GetViewOutputGeneration(slot), slot);
            if (id == ImTextureID{})
            {
                continue;
            }
            const float left = x + static_cast<float>(slot) * (w + SPLIT_GAP);
            drawList->AddImage(ImTextureRef(id), ImVec2(left, y), ImVec2(left + w, y + h));
            // The hardware ray-tracing path runs no post-process pass, so there is no divider to grab.
            if (renderer->GetDepthSplitEnabled() &&
                renderer->GetRenderPathMode() == ::SasamiEngine::Renderer::Settings::RendererEnums::RenderPathMode::Raster)
            {
                DrawDepthSplitHandle(*renderer, slot, left, y, w, h);
            }
        }
        if (shown == 2)
        {
            // Mark the half that gets input, picking and overlays.
            const float left = viewports.SelectedView() == EngineViewKind::Scene ? x : x + w + SPLIT_GAP;
            drawList->AddRect(ImVec2(left, y), ImVec2(left + w, y + h), IM_COL32(255, 170, 40, 200), 0.0f, 0, 2.0f);
        }
        DrawViewTabs(viewports, *renderer, x, y);
    }

    void ViewportPresenter::DrawDepthSplitHandle(RenderEngine& renderer, UINT slot, float left, float y, float w, float h)
    {
        // The divider itself is drawn by DepthSplitRenderPass into the image; this is only the grab area.
        constexpr float HANDLE_WIDTH = 10.0f;
        const float dividerX = left + std::floor(renderer.GetDepthSplitPosition() * w);
        ImGui::SetNextWindowPos(ImVec2(dividerX - HANDLE_WIDTH * 0.5f, y), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(HANDLE_WIDTH, h), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, 1.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking
                                     | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBackground
                                     | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing
                                     | ImGuiWindowFlags_NoNav;
        char name[32];
        std::snprintf(name, sizeof(name), "##DepthSplitHandle%u", slot);
        if (ImGui::Begin(name, nullptr, flags))
        {
            ImGui::InvisibleButton("##divider", ImVec2(HANDLE_WIDTH, h));
            if (ImGui::IsItemHovered() || ImGui::IsItemActive())
            {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            }
            const float mouseX = ImGui::GetIO().MousePos.x;
            if (ImGui::IsItemActivated())
            {
                m_depthSplitGrabOffset = mouseX - dividerX;
            }
            if (ImGui::IsItemActive())
            {
                renderer.SetDepthSplitPosition((mouseX - m_depthSplitGrabOffset - left) / w);
            }
            ImGui::SetItemTooltip("Drag: final image left, split view right");
        }
        ImGui::End();
        ImGui::PopStyleVar(3);
    }

    void ViewportPresenter::DrawViewTabs(ViewportManager& viewports, RenderEngine& renderer, float x, float y)
    {
        constexpr float MARGIN = 6.0f;
        ImGui::SetNextWindowPos(ImVec2(x + MARGIN, y + MARGIN), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.75f);
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking
                                     | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize
                                     | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing;
        if (ImGui::Begin("##EditorViewTabs", nullptr, flags))
        {
            const EngineViewKind selected = viewports.SelectedView();
            const auto tab = [&](const char* label, EngineViewKind kind, const char* tooltip) {
                if (UI::Selectable(label, selected == kind, 0, ImGui::CalcTextSize(label)))
                {
                    viewports.SelectView(kind);
                }
                ImGui::SetItemTooltip("%s", tooltip);
            };
            tab("Scene", EngineViewKind::Scene, "Editor camera (WASD / right drag move it)");
            ImGui::SameLine();
            tab("Game", EngineViewKind::Game, "The app's camera, as the game sees it");
            ImGui::SameLine();
            bool split = viewports.IsSplitRequested();
            if (UI::Checkbox("Both", &split))
            {
                viewports.SetSplit(split);
            }
            ImGui::SetItemTooltip("Scene and Game side by side (each drawn every other frame; temporal effects reset)");
            ImGui::SameLine();
            bool depthSplit = renderer.GetDepthSplitEnabled();
            if (UI::Checkbox("Split", &depthSplit))
            {
                renderer.SetDepthSplitEnabled(depthSplit);
            }
            ImGui::SetItemTooltip("Final image left, the view picked next to it right of a divider you can drag (render.depthsplit)");
            ImGui::SameLine();
            if (depthSplit)
            {
                // Same order as SplitViewMode.
                int view = static_cast<int>(renderer.GetDepthSplitView());
                ImGui::SetNextItemWidth(120.0f);
                if (UI::Combo("##SplitView", &view,
                              "Depth\0Albedo\0Normal\0Roughness\0Metallic\0Material AO\0Runtime AO\0Emissive\0"
                              "Specular Workflow\0Shading Model\0"))
                {
                    renderer.SetDepthSplitView(static_cast<SplitViewMode>(view));
                }
                ImGui::SetItemTooltip("What the right side shows: scene depth or one GBuffer input (no tone map)");
                ImGui::SameLine();
            }
            if (depthSplit && renderer.GetDepthSplitView() == SplitViewMode::Depth)
            {
                float range = renderer.GetDepthSplitRange();
                ImGui::SetNextItemWidth(80.0f);
                if (UI::DragFloat("##DepthRange", &range, 0.5f, 0.5f, 10000.0f, "%.1f m", ImGuiSliderFlags_AlwaysClamp))
                {
                    renderer.SetDepthSplitRange(range);
                }
                ImGui::SetItemTooltip("Depth shown black at this distance (white at the near plane)");
                ImGui::SameLine();
            }
            UI::MaximizeState& maximize = ImGuiCoordinator::Instance().Maximize();
            if (UI::SmallButton(maximize.IsView() ? "Restore" : "Maximize"))
            {
                maximize.Toggle(UI::MaximizeState::VIEW);
            }
            ImGui::SetItemTooltip("Fill the editor with the view (F11; Shift+Space over a panel maximizes that panel; Esc restores)");
        }
        ImGui::End();
    }
}
