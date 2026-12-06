#include "SwingStage.h"
#include "SwingPhysics.h"
#include "ApplicationCore.h"
#include "Object/StaticModel.h"
#include "Application/RenderTypes/Materials.h"

#include <cmath>

namespace SasamiEngine::Sample::Swing
{
    namespace
    {
        constexpr int GATE_COUNT = 9;
        constexpr float GATE_SPACING = 20.0f;
        constexpr float GATE_FIRST_Z = 15.0f;
        constexpr float GATE_HALF_SPAN = 10.0f;   // pillar centres at x = +-10
    }

    void SwingStage::AddBox(const Vec3& center, const Vec3& size, float r, float g, float b)
    {
        StageBox box;
        box.lo = Vec3{ center.x - size.x * 0.5f, center.y - size.y * 0.5f, center.z - size.z * 0.5f };
        box.hi = Vec3{ center.x + size.x * 0.5f, center.y + size.y * 0.5f, center.z + size.z * 0.5f };
        box.color[0] = r;
        box.color[1] = g;
        box.color[2] = b;
        m_boxes.push_back(box);
    }

    void SwingStage::BuildLayout()
    {
        m_boxes.clear();
        m_checkpoints.clear();

        // Floor: top at y = 0, from z = -40 to 200.
        AddBox(Vec3{ 0.0f, -0.5f, 80.0f }, Vec3{ 120.0f, 1.0f, 240.0f }, 0.42f, 0.46f, 0.40f);

        // A few low blocks by the start to jump on.
        AddBox(Vec3{ 5.0f, 0.75f, 2.0f }, Vec3{ 3.0f, 1.5f, 3.0f }, 0.70f, 0.55f, 0.35f);
        AddBox(Vec3{ -6.0f, 1.25f, 5.0f }, Vec3{ 3.0f, 2.5f, 3.0f }, 0.70f, 0.55f, 0.35f);

        // Gates: two pillars and a beam across their tops. Heights cycle 22 / 25 / 28 m.
        for (int i = 0; i < GATE_COUNT; ++i) {
            const float z = GATE_FIRST_Z + GATE_SPACING * static_cast<float>(i);
            const float h = 22.0f + 3.0f * static_cast<float>(i % 3);
            AddBox(Vec3{ -GATE_HALF_SPAN, h * 0.5f, z }, Vec3{ 3.0f, h, 3.0f }, 0.55f, 0.58f, 0.66f);
            AddBox(Vec3{ GATE_HALF_SPAN, h * 0.5f, z }, Vec3{ 3.0f, h, 3.0f }, 0.55f, 0.58f, 0.66f);
            AddBox(Vec3{ 0.0f, h - 1.0f, z }, Vec3{ 2.0f * GATE_HALF_SPAN + 3.0f, 2.0f, 2.0f }, 0.80f, 0.36f, 0.30f);
        }

        // Rings halfway between gates, alternating sides, low enough to pass at the bottom of a swing.
        for (int i = 0; i + 1 < GATE_COUNT; ++i) {
            Checkpoint ring;
            const float x = (i % 2 == 0) ? -3.0f : 3.0f;
            ring.center = Vec3{ x, 7.0f + 1.5f * static_cast<float>(i % 3), GATE_FIRST_Z + GATE_SPACING * (static_cast<float>(i) + 0.5f) };
            ring.normal = Vec3{ 0.0f, 0.0f, 1.0f };
            ring.radius = 3.0f;
            m_checkpoints.push_back(ring);
        }

        // Collision: the same boxes as 12 triangles each.
        std::vector<Application::Gameplay::CollisionTriangle> triangles;
        triangles.reserve(m_boxes.size() * 12);
        for (const StageBox& box : m_boxes) {
            const Vec3& a = box.lo;
            const Vec3& b = box.hi;
            const Vec3 c[8] = {
                { a.x, a.y, a.z }, { b.x, a.y, a.z }, { b.x, b.y, a.z }, { a.x, b.y, a.z },
                { a.x, a.y, b.z }, { b.x, a.y, b.z }, { b.x, b.y, b.z }, { a.x, b.y, b.z },
            };
            static const int faces[6][4] = {
                { 0, 3, 2, 1 }, { 4, 5, 6, 7 }, { 0, 4, 7, 3 }, { 1, 2, 6, 5 }, { 3, 7, 6, 2 }, { 0, 1, 5, 4 },
            };
            for (const auto& f : faces) {
                triangles.push_back({ c[f[0]], c[f[1]], c[f[2]] });
                triangles.push_back({ c[f[0]], c[f[2]], c[f[3]] });
            }
        }
        m_collision.Build(std::move(triangles));
    }

    bool SwingStage::Spawn(ApplicationCore& app)
    {
        bool ok = true;
        for (const StageBox& box : m_boxes) {
            StaticModel* model = app.CreateStaticModel();
            if (!model) {
                ok = false;
                continue;
            }
            StaticModel::BoxDesc desc{};
            desc.width = box.hi.x - box.lo.x;
            desc.height = box.hi.y - box.lo.y;
            desc.depth = box.hi.z - box.lo.z;
            desc.material = MakeOpaqueSurfaceMaterial(box.color[0], box.color[1], box.color[2], 0.75f, 0.0f);
            model->AddBox(desc);
            model->SetTranslation((box.lo.x + box.hi.x) * 0.5f, (box.lo.y + box.hi.y) * 0.5f, (box.lo.z + box.hi.z) * 0.5f);
        }
        app.InvalidateRenderObjects();
        return ok;
    }

    bool SwingStage::Raycast(const Vec3& origin, const Vec3& dir, float maxT, float& outT, Vec3& outNormal,
                             float inflate) const
    {
        bool hit = false;
        float best = maxT;
        for (const StageBox& box : m_boxes) {
            const Vec3 lo{ box.lo.x - inflate, box.lo.y - inflate, box.lo.z - inflate };
            const Vec3 hi{ box.hi.x + inflate, box.hi.y + inflate, box.hi.z + inflate };
            float t = 0.0f;
            Vec3 n{};
            if (RayBox(origin, dir, lo, hi, best, t, n) && t < best) {
                best = t;
                outNormal = n;
                hit = true;
            }
        }
        if (hit) {
            outT = best;
        }
        return hit;
    }
}
