#pragma once
#include "Gameplay/TriangleBvh.h"

#include <vector>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::Sample::Swing
{
    using Application::ApplicationCore;
    using Application::Gameplay::Vec3;

    struct StageBox
    {
        Vec3 lo;
        Vec3 hi;
        float color[3] = { 0.6f, 0.6f, 0.6f };
    };

    // A ring to fly through, facing `normal` (the direction of travel).
    struct Checkpoint
    {
        Vec3 center;
        Vec3 normal;
        float radius = 3.0f;
    };

    // The procedural course: a floor, pairs of pillars joined by a beam overhead every 20 m along +Z (the beams
    // are what the wire is shot at), a few low blocks near the start and rings between the gates. Every solid is
    // an axis-aligned box, so the wire's ray test is a slab test per box and the capsule collides with the same
    // boxes as triangles.
    class SwingStage
    {
    public:
        // Fills the boxes and rings (no engine objects). Deterministic.
        void BuildLayout();
        // One StaticModel per box. False when a model could not be created.
        bool Spawn(ApplicationCore& app);

        // Nearest box hit along dir within maxT; boxes grown by `inflate` on every side (camera probe).
        bool Raycast(const Vec3& origin, const Vec3& dir, float maxT, float& outT, Vec3& outNormal,
                     float inflate = 0.0f) const;

        const Application::Gameplay::TriangleBvh& Collision() const { return m_collision; }
        const std::vector<StageBox>& Boxes() const { return m_boxes; }
        const std::vector<Checkpoint>& Checkpoints() const { return m_checkpoints; }
        Vec3 StartPosition() const { return Vec3{ 0.0f, 0.0f, -4.0f }; }
        float StartYaw() const { return 0.0f; }   // facing +Z, down the course
        float KillHeight() const { return -20.0f; }
        float FinishZ() const { return 185.0f; }   // past the last gate

    private:
        void AddBox(const Vec3& center, const Vec3& size, float r, float g, float b);

        std::vector<StageBox> m_boxes;
        std::vector<Checkpoint> m_checkpoints;
        Application::Gameplay::TriangleBvh m_collision;
    };
}
