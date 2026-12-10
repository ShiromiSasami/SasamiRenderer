#include "Renderer/Animation/MotionMatching.h"

#include "Renderer/Animation/BvhLoader.h"
#include "Renderer/Animation/SpringDamper.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <sstream>

// Checks for MotionMatching.cpp on synthetic clips, plus a numeric report on BVH files (anim.mm).
namespace SasamiEngine::inline Renderer::Anim
{
    namespace
    {
        constexpr float STEP_DT = 1.0f / 60.0f;

        class Report
        {
        public:
            Report() { m_out << std::fixed << std::setprecision(6); }

            void Check(const char* name, bool ok, const std::string& detail = std::string())
            {
                ++m_total;
                if (ok) {
                    ++m_passed;
                }
                m_out << (ok ? "ok " : "FAIL ") << name;
                if (!detail.empty()) {
                    m_out << ' ' << detail;
                }
                m_out << '\n';
            }

            std::ostringstream& Out() { return m_out; }

            std::string Finish()
            {
                m_out << "mm selftest: " << m_passed << "/" << m_total << " passed\n";
                return m_out.str();
            }

        private:
            std::ostringstream m_out;
            int m_passed = 0;
            int m_total = 0;
        };

        std::string Fmt(const char* label, double value)
        {
            std::ostringstream s;
            s << std::fixed << std::setprecision(6) << label << "=" << value;
            return s.str();
        }

        // Deterministic uniform in [-1, 1].
        struct Lcg
        {
            uint32_t state = 12345u;
            float Next()
            {
                state = state * 1664525u + 1013904223u;
                return static_cast<float>(state >> 8) / static_cast<float>(1u << 24) * 2.0f - 1.0f;
            }
        };

        void SetBone(Skeleton& s, int i, int parent, const char* name, const Vec3& offset)
        {
            s.parentIndex[i] = parent;
            std::snprintf(s.boneName[i], sizeof(s.boneName[i]), "%s", name);
            s.bindLocalT[i][0] = offset.x;
            s.bindLocalT[i][1] = offset.y;
            s.bindLocalT[i][2] = offset.z;
            s.bindLocalR[i][0] = s.bindLocalR[i][1] = s.bindLocalR[i][2] = 0.0f;
            s.bindLocalR[i][3] = 1.0f;
            s.bindLocalS[i][0] = s.bindLocalS[i][1] = s.bindLocalS[i][2] = 1.0f;
        }

        // Root (static) -> Hips -> LeftFoot / RightFoot.
        Skeleton MakeLocomotionSkeleton()
        {
            Skeleton s{};
            s.boneCount = 4;
            SetBone(s, 0, -1, "Root", {});
            SetBone(s, 1, 0, "Hips", { 0.0f, 0.9f, 0.0f });
            SetBone(s, 2, 1, "LeftFoot", { -0.1f, -0.85f, 0.0f });
            SetBone(s, 3, 1, "RightFoot", { 0.1f, -0.85f, 0.0f });
            return s;
        }

        void PushKey(std::vector<AnimKeyframe>& keys, float t, float x, float y, float z, float w = 0.0f)
        {
            keys.push_back(AnimKeyframe{ t, { x, y, z, w } });
        }

        // Hips travel at a speed going linearly from `speed0` to `speed1` (m/s) over the first second, while
        // turning at `turnRate` (rad/s); feet swing with a cadence that grows with speed. Keys at 30 fps like
        // the Kimodo BVH files. Start / stop clips give the matcher a way between standing and moving, as
        // real locomotion data does.
        SkeletonAnimation MakeLocomotionClip(const char* name, float speed0, float speed1, float turnRate, float duration)
        {
            SkeletonAnimation clip;
            clip.name = name;
            clip.durationSec = duration;
            clip.boneTracks.resize(4);
            const int keys = static_cast<int>(std::lround(duration * 30.0f));
            Vec3 position{};
            float yaw = 0.0f;
            float phase = 0.0f;
            for (int k = 0; k <= keys; ++k) {
                const float t = static_cast<float>(k) / 30.0f;
                const float speed = speed0 + (speed1 - speed0) * (std::min)(t, 1.0f);
                const float cadence = speed > 1e-3f ? 1.0f + 0.35f * speed : 0.0f;
                const float halfStride = speed > 1e-3f ? speed / (4.0f * cadence) : 0.0f;
                const float gait = (std::min)(speed, 1.0f);   // fades the bob and lift in and out
                const Quat r = QuatFromYaw(yaw);
                PushKey(clip.boneTracks[1].translation, t, position.x, 0.9f + 0.02f * gait * std::sin(2.0f * phase), position.z);
                PushKey(clip.boneTracks[1].rotation, t, r.x, r.y, r.z, r.w);
                const float swing = halfStride * std::sin(phase);
                const float liftL = 0.05f * gait * (std::max)(0.0f, std::cos(phase));
                const float liftR = 0.05f * gait * (std::max)(0.0f, -std::cos(phase));
                PushKey(clip.boneTracks[2].translation, t, -0.1f, -0.85f + liftL, swing);
                PushKey(clip.boneTracks[3].translation, t, 0.1f, -0.85f + liftR, -swing);
                phase += 2.0f * ANIM_PI * cadence / 30.0f;
                yaw += turnRate / 30.0f;
                position += QuatRotate(QuatFromYaw(yaw), { 0.0f, 0.0f, speed / 30.0f });
            }
            return clip;
        }

        float PoseJump(const LocalPose& a, const LocalPose& b)
        {
            float jump = 0.0f;
            for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
                jump = (std::max)(jump, Length(a[i].t - b[i].t));
            }
            return jump;
        }

        // A spring character (CharacterMovement's model) following `desiredVelocity(time)`, feeding its
        // predicted trajectory to `matcher` every 1/60 s.
        struct SimResult
        {
            float maxOutputJump = 0.0f;   // largest per-step change of any bone translation in the output
            float maxRawJump = 0.0f;      // same on the database frames shown (no inertialization)
        };

        template <typename DesiredVelocity>
        SimResult Simulate(const MotionDatabase& db, MotionMatcher& matcher, Vec3& position, Vec3& velocity, Vec3& acceleration,
                           Quat& rotation, Vec3& angularVelocity, float seconds, DesiredVelocity desiredVelocity)
        {
            SimResult result;
            const float step = db.Settings().trajectoryStepSec;
            const int steps = static_cast<int>(std::lround(seconds / STEP_DT));
            for (int s = 0; s < steps; ++s) {
                const Vec3 goal = desiredVelocity(s * STEP_DT);
                float goalYaw = QuatYaw(rotation);
                if (Length(goal) > 0.05f) {
                    goalYaw = std::atan2(goal.x, goal.z);
                }
                CharacterSpringUpdate(position, velocity, acceleration, goal, 0.2f, STEP_DT);
                SimpleSpringDamperQuat(rotation, angularVelocity, QuatFromYaw(goalYaw), 0.12f, STEP_DT);

                MotionTrajectory trajectory;
                trajectory.rootPosition = position;
                trajectory.rootYaw = QuatYaw(rotation);
                Quat futureRotation[MM_TRAJECTORY_COUNT];
                PredictTrajectory(position, velocity, acceleration, goal, 0.2f, step, trajectory.futurePosition, MM_TRAJECTORY_COUNT);
                PredictRotations(rotation, angularVelocity, QuatFromYaw(goalYaw), 0.12f, step, futureRotation, MM_TRAJECTORY_COUNT);
                for (int k = 0; k < MM_TRAJECTORY_COUNT; ++k) {
                    trajectory.futureYaw[k] = QuatYaw(futureRotation[k]);
                }

                const LocalPose before = matcher.Pose();
                const int frameBefore = matcher.CurrentFrame();
                matcher.Update(STEP_DT, trajectory);
                result.maxOutputJump = (std::max)(result.maxOutputJump, PoseJump(before, matcher.Pose()));
                result.maxRawJump = (std::max)(result.maxRawJump, PoseJump(db.Pose(frameBefore), db.Pose(matcher.CurrentFrame())));
            }
            return result;
        }

        const char* ClipName(const std::vector<const SkeletonAnimation*>& clips, const MotionDatabase& db, int frame)
        {
            return clips[db.ClipOf(frame)]->name.c_str();
        }
    }

    std::string RunMotionMatchingSelfTest()
    {
        Report r;
        const Skeleton skeleton = MakeLocomotionSkeleton();
        const SkeletonAnimation idle = MakeLocomotionClip("idle", 0.0f, 0.0f, 0.0f, 4.0f);
        const SkeletonAnimation walk = MakeLocomotionClip("walk", 1.6f, 1.6f, 0.0f, 4.0f);
        const SkeletonAnimation run = MakeLocomotionClip("run", 4.0f, 4.0f, 0.0f, 4.0f);
        const SkeletonAnimation turnL = MakeLocomotionClip("walk_turn_left", 1.6f, 1.6f, -1.2f, 4.0f);
        const SkeletonAnimation turnR = MakeLocomotionClip("walk_turn_right", 1.6f, 1.6f, 1.2f, 4.0f);
        const SkeletonAnimation start = MakeLocomotionClip("start", 0.0f, 1.6f, 0.0f, 4.0f);
        const SkeletonAnimation stop = MakeLocomotionClip("stop", 1.6f, 0.0f, 0.0f, 4.0f);
        const SkeletonAnimation speedUp = MakeLocomotionClip("speed_up", 1.6f, 4.0f, 0.0f, 4.0f);
        const SkeletonAnimation slowDown = MakeLocomotionClip("slow_down", 4.0f, 1.6f, 0.0f, 4.0f);
        const SkeletonAnimation runStop = MakeLocomotionClip("run_stop", 4.0f, 0.0f, 0.0f, 4.0f);
        const std::vector<const SkeletonAnimation*> clips{ &idle, &walk, &run, &turnL, &turnR, &start, &stop, &speedUp, &slowDown, &runStop };
        const int clipCount = static_cast<int>(clips.size());

        MotionDatabase db;
        std::string error;
        const bool built = db.Build(skeleton, clips, MotionDatabaseSettings{}, error);
        r.Check("mm.build", built, error);
        if (!built) {
            return r.Finish();
        }

        int searchable = 0;
        for (int f = 0; f < db.FrameCount(); ++f) {
            searchable += db.Searchable(f) ? 1 : 0;
        }
        r.Check("mm.layout", db.FrameCount() == clipCount * 241 && db.ClipCount() == clipCount && searchable == clipCount * (241 - 20),
                Fmt("frames", db.FrameCount()) + " " + Fmt("searchable", searchable));

        // Normalized features have zero mean per dimension.
        double maxMean = 0.0;
        for (int d = 0; d < MM_FEATURE_COUNT; ++d) {
            double sum = 0.0;
            for (int f = 0; f < db.FrameCount(); ++f) {
                sum += db.Features(f)[d];
            }
            maxMean = (std::max)(maxMean, std::fabs(sum / db.FrameCount()));
        }
        r.Check("mm.normalized_mean", maxMean < 1e-3, Fmt("maxAbsMean", maxMean));

        // Walking straight: the trajectory feature 1 step ahead is 1.6 m/s * step forward, the facing unchanged.
        {
            const int f = db.RangeStart(1) + 120;
            const float* x = db.Features(f);
            const float forward = x[16] * db.Scale(16) + db.Mean(16);
            const float side = x[15] * db.Scale(15) + db.Mean(15);
            const float expected = 1.6f * db.Settings().trajectoryStepSec;
            r.Check("mm.walk_trajectory_feature", std::fabs(forward - expected) < 0.01f && std::fabs(side) < 1e-3f,
                    Fmt("forward", forward) + " " + Fmt("expected", expected) + " " + Fmt("side", side));
        }

        // A query built from the clip's own future, placed anywhere in the world, equals the stored features.
        {
            const int f = db.RangeStart(3) + 100;   // turning clip, so directions are not trivial
            const float worldYaw = 0.7f;
            const Vec3 worldOffset{ 3.0f, 0.0f, -2.0f };
            const Quat worldRot = QuatFromYaw(worldYaw);
            MotionTrajectory t;
            t.rootPosition = worldOffset + QuatRotate(worldRot, db.RootPosition(f));
            t.rootYaw = worldYaw + db.RootYaw(f);
            for (int k = 0; k < MM_TRAJECTORY_COUNT; ++k) {
                const int j = f + (k + 1) * 20;
                t.futurePosition[k] = worldOffset + QuatRotate(worldRot, db.RootPosition(j));
                t.futureYaw[k] = worldYaw + db.RootYaw(j);
            }
            float query[MM_FEATURE_COUNT];
            db.BuildQuery(f, t, query);
            float maxDiff = 0.0f;
            for (int d = 0; d < MM_FEATURE_COUNT; ++d) {
                maxDiff = (std::max)(maxDiff, std::fabs(query[d] - db.Features(f)[d]));
            }
            r.Check("mm.query_world_invariant", maxDiff < 1e-3f, Fmt("maxDiff", maxDiff));
        }

        // Each searchable frame finds a zero-cost match for its own features.
        {
            float maxCost = 0.0f;
            for (int f = 0; f < db.FrameCount(); f += 3) {
                if (!db.Searchable(f)) {
                    continue;
                }
                float cost = 0.0f;
                db.Search(db.Features(f), &cost);
                maxCost = (std::max)(maxCost, cost);
            }
            r.Check("mm.self_query", maxCost < 1e-8f, Fmt("maxCost", maxCost));
        }

        // AABB search returns the brute-force cost on perturbed queries.
        {
            Lcg rng;
            int costMismatch = 0;
            int indexMismatch = 0;
            for (int i = 0; i < 500; ++i) {
                const int f = static_cast<int>((rng.Next() * 0.5f + 0.5f) * (db.FrameCount() - 1));
                float query[MM_FEATURE_COUNT];
                for (int d = 0; d < MM_FEATURE_COUNT; ++d) {
                    query[d] = db.Features(f)[d] + rng.Next() * (i % 2 == 0 ? 0.2f : 2.0f);
                }
                float fast = 0.0f, slow = 0.0f;
                const int a = db.Search(query, &fast);
                const int b = db.SearchBruteForce(query, &slow);
                costMismatch += fast != slow ? 1 : 0;
                indexMismatch += a != b ? 1 : 0;
            }
            r.Check("mm.aabb_equals_bruteforce", costMismatch == 0 && indexMismatch == 0,
                    Fmt("costMismatch", costMismatch) + " " + Fmt("indexMismatch", indexMismatch));
        }

        // The matcher follows a spring character: stand, walk, run, stop (world heading 0.5 rad).
        {
            MotionMatcher matcher;
            matcher.Reset(db, db.RangeStart(0));
            Vec3 position{ 1.0f, 0.0f, 2.0f }, velocity{}, acceleration{}, angularVelocity{};
            Quat rotation = QuatFromYaw(0.5f);
            const Vec3 heading = QuatRotate(QuatFromYaw(0.5f), { 0.0f, 0.0f, 1.0f });
            const float speeds[4] = { 0.0f, 1.6f, 4.0f, 0.0f };
            std::string detail;
            bool picked = true;
            SimResult worst;
            for (int phase = 0; phase < 4; ++phase) {
                const SimResult s = Simulate(db, matcher, position, velocity, acceleration, rotation, angularVelocity, 3.0f,
                    [&](float) { return heading * speeds[phase]; });
                worst.maxOutputJump = (std::max)(worst.maxOutputJump, s.maxOutputJump);
                worst.maxRawJump = (std::max)(worst.maxRawJump, s.maxRawJump);
                // Hips speed of the frame being played (the clip itself does not matter: the end of "start"
                // walks like "walk").
                const float* x = db.Features(matcher.CurrentFrame());
                const Vec3 hipsVelocity{ x[12] * db.Scale(12) + db.Mean(12), 0.0f, x[14] * db.Scale(14) + db.Mean(14) };
                const float shownSpeed = Length(hipsVelocity);
                picked = picked && std::fabs(shownSpeed - speeds[phase]) < 0.25f;
                detail += std::string(ClipName(clips, db, matcher.CurrentFrame())) + "@" + Fmt("speed", shownSpeed) + " ";
            }
            r.Check("mm.matcher_follows_speed", picked,
                    detail + Fmt("transitions", matcher.TransitionCount()) + " " + Fmt("searches", matcher.SearchCount()));
            r.Check("mm.inertialized_continuity", matcher.TransitionCount() > 0 && worst.maxOutputJump < worst.maxRawJump,
                    Fmt("maxOutputJump", worst.maxOutputJump) + " " + Fmt("maxRawJump", worst.maxRawJump));
        }

        // Turning: a goal 90 degrees to the right while walking ends on a right-turn clip at some point.
        {
            MotionMatcher matcher;
            matcher.Reset(db, db.RangeStart(1));
            Vec3 position{}, velocity{ 0.0f, 0.0f, 1.6f }, acceleration{}, angularVelocity{};
            Quat rotation{};
            bool sawRight = false;
            for (int i = 0; i < 12 && !sawRight; ++i) {
                Simulate(db, matcher, position, velocity, acceleration, rotation, angularVelocity, 0.1f,
                    [](float) { return Vec3{ 1.6f, 0.0f, 0.0f }; });
                sawRight = std::strcmp(ClipName(clips, db, matcher.CurrentFrame()), "walk_turn_right") == 0;
            }
            r.Check("mm.matcher_turns", sawRight, std::string("clip=") + ClipName(clips, db, matcher.CurrentFrame()));
        }

        return r.Finish();
    }

    std::string RunMotionMatchingBvhReport(const std::vector<std::string>& paths)
    {
        std::ostringstream out;
        out << std::fixed << std::setprecision(4);
        if (paths.empty()) {
            return "ERR no BVH path";
        }
        std::vector<BvhClip> bvh(paths.size());
        for (size_t i = 0; i < paths.size(); ++i) {
            std::string error;
            if (!LoadBvhFile(paths[i], BvhImportSettings{}, bvh[i], error)) {
                return "ERR " + paths[i] + ": " + error;
            }
            const Skeleton& a = bvh[0].skeleton;
            const Skeleton& b = bvh[i].skeleton;
            bool same = a.boneCount == b.boneCount;
            for (uint32_t j = 0; same && j < a.boneCount; ++j) {
                // Bones without translation keys keep the first file's offsets, so those must match too.
                same = std::strcmp(a.boneName[j], b.boneName[j]) == 0 && a.parentIndex[j] == b.parentIndex[j]
                    && std::memcmp(a.bindLocalT[j], b.bindLocalT[j], sizeof(a.bindLocalT[j])) == 0;
            }
            if (!same) {
                return "ERR " + paths[i] + ": skeleton differs from " + paths[0];
            }
        }
        std::vector<const SkeletonAnimation*> clips;
        for (BvhClip& c : bvh) {
            clips.push_back(&c.animation);
        }

        MotionDatabase db;
        std::string error;
        const auto buildStart = std::chrono::steady_clock::now();
        if (!db.Build(bvh[0].skeleton, clips, MotionDatabaseSettings{}, error)) {
            return "ERR build: " + error;
        }
        const double buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - buildStart).count();
        int searchable = 0;
        for (int f = 0; f < db.FrameCount(); ++f) {
            searchable += db.Searchable(f) ? 1 : 0;
        }
        out << "anim.mm clips=" << db.ClipCount() << " bones=" << bvh[0].skeleton.boneCount << " frames=" << db.FrameCount()
            << " searchable=" << searchable << " buildMs=" << buildMs << "\n";
        out << "scale footPos=" << db.Scale(0) << " footVel=" << db.Scale(6) << " hipsVel=" << db.Scale(12)
            << " trajPos=" << db.Scale(15) << " trajDir=" << db.Scale(21) << "\n";

        int selfHits = 0, selfTotal = 0;
        for (int f = 0; f < db.FrameCount(); ++f) {
            if (!db.Searchable(f)) {
                continue;
            }
            float cost = 0.0f;
            db.Search(db.Features(f), &cost);
            selfHits += cost < 1e-8f ? 1 : 0;
            ++selfTotal;
        }

        Lcg rng;
        int mismatch = 0;
        double fastUs = 0.0, slowUs = 0.0;
        constexpr int QUERIES = 200;
        for (int i = 0; i < QUERIES; ++i) {
            const int f = static_cast<int>((rng.Next() * 0.5f + 0.5f) * (db.FrameCount() - 1));
            float query[MM_FEATURE_COUNT];
            for (int d = 0; d < MM_FEATURE_COUNT; ++d) {
                query[d] = db.Features(f)[d] + rng.Next() * 0.5f;
            }
            float fast = 0.0f, slow = 0.0f;
            const auto t0 = std::chrono::steady_clock::now();
            db.Search(query, &fast);
            const auto t1 = std::chrono::steady_clock::now();
            db.SearchBruteForce(query, &slow);
            const auto t2 = std::chrono::steady_clock::now();
            fastUs += std::chrono::duration<double, std::micro>(t1 - t0).count();
            slowUs += std::chrono::duration<double, std::micro>(t2 - t1).count();
            mismatch += fast != slow ? 1 : 0;
        }
        out << "selfQuery hits=" << selfHits << "/" << selfTotal << " aabbMismatch=" << mismatch << "/" << QUERIES
            << " aabbUs=" << fastUs / QUERIES << " bruteUs=" << slowUs / QUERIES << "\n";

        // Walk forward at the database's mean hips speed for 3 s, then stand for 3 s.
        float meanSpeed = 0.0f;
        for (int f = 0; f < db.FrameCount(); ++f) {
            const float* x = db.Features(f);
            const Vec3 v{ x[12] * db.Scale(12) + db.Mean(12), 0.0f, x[14] * db.Scale(14) + db.Mean(14) };
            meanSpeed += Length(v) / db.FrameCount();
        }
        MotionMatcher matcher;
        matcher.Reset(db, 0);
        Vec3 position{}, velocity{}, acceleration{}, angularVelocity{};
        Quat rotation{};
        const SimResult go = Simulate(db, matcher, position, velocity, acceleration, rotation, angularVelocity, 3.0f,
            [meanSpeed](float) { return Vec3{ 0.0f, 0.0f, meanSpeed }; });
        const int frameAfterGo = matcher.CurrentFrame();
        const SimResult stop = Simulate(db, matcher, position, velocity, acceleration, rotation, angularVelocity, 3.0f,
            [](float) { return Vec3{}; });
        out << "matcher meanSpeed=" << meanSpeed << " transitions=" << matcher.TransitionCount() << " searches=" << matcher.SearchCount()
            << " frameAfterGo=" << frameAfterGo << " frameAfterStop=" << matcher.CurrentFrame() << " lastCost=" << matcher.LastCost()
            << " maxOutputJump=" << (std::max)(go.maxOutputJump, stop.maxOutputJump)
            << " maxRawJump=" << (std::max)(go.maxRawJump, stop.maxRawJump) << "\n";
        return out.str();
    }
}
