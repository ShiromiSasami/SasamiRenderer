#pragma once
#include "Renderer/Animation/AnimPose.h"
#include "Renderer/Animation/Inertialization.h"
#include "Renderer/Structures/Skeleton.h"
#include "Renderer/Structures/SkeletonAnimation.h"

#include <string>
#include <vector>

// Motion matching (Clavet, "Motion Matching and The Road to Next-Gen Animation", GDC 2016), with the
// feature set, normalization and AABB search of Holden et al., "Learned Motion Matching" (SIGGRAPH 2020)
// and its public sample (orangeduck/Motion-Matching, used as a design reference only).
// The database is every frame of every clip, resampled at a fixed rate. Each frame stores a pose in the
// "character frame" (hips projected on the ground, facing the hips' smoothed forward) and 27 features:
//   [0..2] left foot position   [3..5] right foot position      (character frame)
//   [6..8] left foot velocity   [9..11] right foot velocity     [12..14] hips velocity
//   [15..20] future character positions (x, z) at 1, 2, 3 * trajectoryStepSec
//   [21..26] future facing directions (x, z) at the same times
// Each group is shifted by its per-dimension mean and divided by (group std / weight), so a squared
// distance between two feature vectors is the weighted matching cost.
namespace SasamiEngine::Renderer::Anim
{
    constexpr int MM_FEATURE_COUNT = 27;
    constexpr int MM_TRAJECTORY_COUNT = 3;

    struct MotionDatabaseSettings
    {
        float sampleRate = 60.0f;
        float trajectoryStepSec = 20.0f / 60.0f;
        // Box filter over the character frame (position and facing), seconds of the whole window.
        float rootSmoothSec = 0.2f;
        // Frames this close to the end of their clip are never returned by a search (Holden: 20 frames),
        // so playback always has frames left after a jump.
        float endMarginSec = 20.0f / 60.0f;
        // -1: looked up by name ("Hips", "LeftFoot", "RightFoot", case-insensitive exact match).
        int hipsBone = -1;
        int leftFootBone = -1;
        int rightFootBone = -1;
        // Holden's sample defaults.
        float weightFootPosition = 0.75f;
        float weightFootVelocity = 1.0f;
        float weightHipsVelocity = 1.0f;
        float weightTrajectoryPosition = 1.0f;
        float weightTrajectoryDirection = 1.5f;
    };

    // What the character controller wants: where it is now and where it will be (world space, yaw about +Y,
    // positive towards +X). future[i] is at (i + 1) * trajectoryStepSec.
    struct MotionTrajectory
    {
        Vec3 rootPosition{};
        float rootYaw = 0.0f;
        Vec3 futurePosition[MM_TRAJECTORY_COUNT]{};
        float futureYaw[MM_TRAJECTORY_COUNT]{};
    };

    class MotionDatabase
    {
    public:
        // Every clip must animate `skeleton`. Clips shorter than endMarginSec + one frame add frames but no
        // search candidates. Fails when a bone is missing or no frame is searchable.
        bool Build(const Skeleton& skeleton, const std::vector<const SkeletonAnimation*>& clips,
                   const MotionDatabaseSettings& settings, std::string& error);

        const MotionDatabaseSettings& Settings() const { return m_settings; }
        float FrameDt() const { return 1.0f / m_settings.sampleRate; }
        int FrameCount() const { return static_cast<int>(m_poses.size()); }
        int ClipCount() const { return static_cast<int>(m_rangeStart.size()); }
        int ClipOf(int frame) const { return m_clipOf[frame]; }
        int RangeStart(int clip) const { return m_rangeStart[clip]; }
        int RangeEnd(int clip) const { return m_rangeEnd[clip]; }     // one past the last frame
        bool Searchable(int frame) const { return m_searchable[frame] != 0; }
        int HipsBone() const { return m_hips; }

        // Normalized features of `frame` (MM_FEATURE_COUNT floats).
        const float* Features(int frame) const { return &m_features[static_cast<size_t>(frame) * MM_FEATURE_COUNT]; }
        float Mean(int dim) const { return m_mean[dim]; }
        float Scale(int dim) const { return m_scale[dim]; }
        // Local pose of `frame` with the hips expressed in the character frame (the hips' ancestors are
        // expected to be static, as the Root of a Kimodo BVH is).
        const LocalPose& Pose(int frame) const { return m_poses[frame]; }
        // Character frame of `frame` in the clip's own model space.
        Vec3 RootPosition(int frame) const { return m_rootPosition[frame]; }
        float RootYaw(int frame) const { return m_rootYaw[frame]; }

        // Query = the pose features of `currentFrame` + `trajectory` taken into the character frame and
        // normalized. `out` gets MM_FEATURE_COUNT floats.
        void BuildQuery(int currentFrame, const MotionTrajectory& trajectory, float* out) const;

        // Best searchable frame for `query` (squared normalized distance in `outCost`), -1 when empty.
        // Search prunes with two levels of AABBs (16 / 64 frames); SearchBruteForce checks every frame.
        // Both return the same cost; ties may pick different frames.
        int Search(const float* query, float* outCost) const;
        int SearchBruteForce(const float* query, float* outCost) const;
        float Cost(const float* query, int frame) const;

    private:
        MotionDatabaseSettings m_settings;
        int m_hips = -1;
        std::vector<LocalPose> m_poses;
        std::vector<Vec3> m_rootPosition;
        std::vector<float> m_rootYaw;
        std::vector<int> m_clipOf;
        std::vector<uint8_t> m_searchable;
        std::vector<int> m_rangeStart;
        std::vector<int> m_rangeEnd;
        std::vector<float> m_features;
        float m_mean[MM_FEATURE_COUNT]{};
        float m_scale[MM_FEATURE_COUNT]{};
        std::vector<float> m_boundsSmallMin, m_boundsSmallMax;   // per 16-frame block
        std::vector<float> m_boundsLargeMin, m_boundsLargeMax;   // per 64-frame block
    };

    struct MotionMatcherSettings
    {
        float searchIntervalSec = 0.1f;          // Holden's sample: search_time 0.1
        float inertializeHalflife = 0.1f;
    };

    // `database` must outlive the matcher and must not be rebuilt while it is in use (Reset again after a Build).
    // Plays the database one frame per FrameDt, searches every searchIntervalSec (and when the clip runs
    // out), and jumps with PoseInertializer so the shown pose and velocity stay continuous.
    class MotionMatcher
    {
    public:
        void Reset(const MotionDatabase& database, int startFrame, const MotionMatcherSettings& settings = {});
        void Update(float dt, const MotionTrajectory& trajectory);

        // Character-frame pose (place the model at the controller's root position / yaw).
        const LocalPose& Pose() const { return m_output; }
        int CurrentFrame() const { return m_frame; }
        int TransitionCount() const { return m_transitions; }
        int SearchCount() const { return m_searches; }
        float LastCost() const { return m_lastCost; }

    private:
        void JumpTo(int frame);

        const MotionDatabase* m_db = nullptr;
        MotionMatcherSettings m_settings;
        PoseInertializer m_inertializer;
        LocalPose m_output;
        LocalPose m_previousOutput;
        int m_frame = 0;
        float m_frameAccum = 0.0f;
        float m_searchTimer = 0.0f;
        int m_transitions = 0;
        int m_searches = 0;
        float m_lastCost = 0.0f;
        float m_previousDt = 0.0f;     // dt of the last Update (0: no previous output yet)
    };

    // Synthetic locomotion clips (idle, walk, run, turns) on a 4-bone skeleton: database layout,
    // normalization, AABB search == brute force, query transform, and the matcher picking the clip that
    // fits a spring-predicted trajectory with continuous output.
    std::string RunMotionMatchingSelfTest();

    // Builds a database from BVH files (same skeleton) and reports frame counts, self-query hits,
    // AABB vs brute-force agreement, search times and a short matcher run.
    std::string RunMotionMatchingBvhReport(const std::vector<std::string>& paths);
}

namespace SasamiEngine { using namespace Renderer; }
