#include "Application/Editor/DirectionalLightGizmo.h"

#include "Application/ApplicationCore.h"
#include "Application/Light/DirectionalLight.h"
#include "Common/Math/MathUtil.h"
#include "imgui.h"

#include <cmath>

namespace SasamiEngine::Application::Editor
{
    void DirectionalLightGizmo::Draw(ApplicationCore& app) const
    {
        if (!m_visible)
        {
            return;
        }
        const DirectionalLight light = app.GetDirectionalLight();
        const auto& proxy = app.GetViewCameraProxy();
        const float* vp = proxy.viewProjection;
        const float sw = static_cast<float>(app.GetWidth());
        const float sh = static_cast<float>(app.GetHeight());

        float dir[3] = {};
        Math::DirectionFromYawPitch(light.yaw, light.pitch, dir);

        // The sun sits 2.5x the shadow camera distance back along the light, so it stays visible
        // outside the scene bounds; the arrow points from it toward the scene.
        const float gizmoDist = light.distance * 2.5f;
        const float lx = -dir[0] * gizmoDist;
        const float ly = -dir[1] * gizmoDist;
        const float lz = -dir[2] * gizmoDist;
        const float arrowLen = gizmoDist * 0.45f;
        const float ax = lx + dir[0] * arrowLen;
        const float ay = ly + dir[1] * arrowLen;
        const float az = lz + dir[2] * arrowLen;

        // World -> screen (row vectors: clip = p * VP).
        auto toScreen = [&](float wx, float wy, float wz, ImVec2& out) -> bool {
            const float cx = wx * vp[0] + wy * vp[4] + wz * vp[8] + vp[12];
            const float cy = wx * vp[1] + wy * vp[5] + wz * vp[9] + vp[13];
            const float cw = wx * vp[3] + wy * vp[7] + wz * vp[11] + vp[15];
            if (std::abs(cw) < 1e-7f || cw < 0.0f) return false;
            const float ndcX = cx / cw;
            const float ndcY = cy / cw;
            out = { (ndcX + 1.0f) * 0.5f * sw, (1.0f - ndcY) * 0.5f * sh };
            return ndcX >= -1.1f && ndcX <= 1.1f && ndcY >= -1.1f && ndcY <= 1.1f;
        };

        ImVec2 sun{}, tip{};
        const bool sunOk = toScreen(lx, ly, lz, sun);
        const bool tipOk = toScreen(ax, ay, az, tip);

        // Background list: drawn before the windows, so the panels stay in front and clickable.
        ImDrawList* drawList = ImGui::GetBackgroundDrawList();
        constexpr ImU32 YELLOW = IM_COL32(255, 220, 50, 230);
        constexpr ImU32 YELLOW_BG = IM_COL32(255, 180, 0, 160);
        constexpr float RADIUS = 13.0f;

        if (sunOk)
        {
            drawList->AddCircleFilled(sun, RADIUS, YELLOW_BG, 20);
            drawList->AddCircle(sun, RADIUS, YELLOW, 20, 2.0f);
            for (int r = 0; r < 8; ++r)
            {
                const float angle = static_cast<float>(r) * 3.14159265f * 0.25f;
                const float cs = std::cos(angle);
                const float sn = std::sin(angle);
                const ImVec2 inner = { sun.x + cs * (RADIUS + 4.0f), sun.y + sn * (RADIUS + 4.0f) };
                const ImVec2 outer = { sun.x + cs * (RADIUS + 10.0f), sun.y + sn * (RADIUS + 10.0f) };
                drawList->AddLine(inner, outer, YELLOW, 2.0f);
            }
            drawList->AddText({ sun.x + RADIUS + 4.0f, sun.y - 7.0f }, YELLOW, "Light");
        }
        if (sunOk && tipOk)
        {
            drawList->AddLine(sun, tip, YELLOW, 2.5f);
            float dx = tip.x - sun.x;
            float dy = tip.y - sun.y;
            const float len = std::sqrt(dx * dx + dy * dy);
            if (len > 1.0f)
            {
                dx /= len;
                dy /= len;
                const ImVec2 left = { tip.x - dx * 10.0f + dy * 5.0f, tip.y - dy * 10.0f - dx * 5.0f };
                const ImVec2 right = { tip.x - dx * 10.0f - dy * 5.0f, tip.y - dy * 10.0f + dx * 5.0f };
                drawList->AddTriangleFilled(tip, left, right, YELLOW);
            }
        }
    }
}
