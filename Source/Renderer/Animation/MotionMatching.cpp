#include "Renderer/Animation/MotionMatching.h"

#include "Renderer/Animation/ClipSampler.h"
#include "Renderer/Animation/PoseModelSpace.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstring>

// Motion matching after Clavet (GDC 2016) and Holden et al. "Learned Motion Matching" (SIGGRAPH 2020).
// Feature layout, normalization and the two-level AABB search follow Holden's public sample
// (orangeduck/Motion-Matching, MIT), re-written for this runtime's types.
namespace SasamiEngine::inline Renderer::Anim
{
    namespace
    {
        constexpr int BLOCK_SMALL = 16;
        constexpr int BLOCK_LARGE = 64;

        struct FeatureGroup
        {
            int begin;
            int end;
        };
        constexpr FeatureGroup GROUP_FOOT_POSITION{ 0, 6 };
        constexpr FeatureGroup GROUP_FOOT_VELOCITY{ 6, 12 };
        constexpr FeatureGroup GROUP_HIPS_VELOCITY{ 12, 15 };
        constexpr FeatureGroup GROUP_TRAJECTORY_POSITION{ 15, 21 };
        constexpr FeatureGroup GROUP_TRAJECTORY_DIRECTION{ 21, 27 };
        constexpr int POSE_FEATURE_COUNT = 15;

        bool EqualsIgnoreCase(const char* a, const char* b)
        {
            for (; *a != '\0' && *b != '\0'; ++a, ++b) {
                if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b))) {
                    return false;
                }
            }
            return *a == *b;
        }

        int FindBone(const Skeleton& skeleton, int requested, const char* name)
        {
            const int count = static_cast<int>((std::min)(skeleton.boneCount, Skeleton::kMaxBones));
            if (requested >= 0) {
                return requested < count ? requested : -1;
            }
            for (int i = 0; i < count; ++i) {
                if (EqualsIgnoreCase(skeleton.boneName[i], name)) {
                    return i;
                }
            }
            return -1;
        }

        // Rotation into the character frame of yaw `yaw`.
        Vec3 ToCharacter(float yaw, const Vec3& v)
        {
            return QuatRotate(QuatFromYaw(-yaw), v);
        }

        // Squared distance from `query` to the box, the lower bound of the cost of any frame inside it.
        float BoxCost(const float* query, const float* boxMin, const float* boxMax)
        {
            float cost = 0.0f;
            for (int d = 0; d < MM_FEATURE_COUNT; ++d) {
                const float c = std::clamp(query[d], boxMin[d], boxMax[d]);
                const float diff = query[d] - c;
                cost += diff * diff;
            }
            return cost;
        }

        void BuildBounds(const std::vector<float>& features, int frameCount, int blockSize,
                         std::vector<float>& outMin, std::vector<float>& outMax)
        {
            const int blocks = (frameCount + blockSize - 1) / blockSize;
            outMin.assign(static_cast<size_t>(blocks) * MM_FEATURE_COUNT, FLT_MAX);
            outMax.assign(static_cast<size_t>(blocks) * MM_FEATURE_COUNT, -FLT_MAX);
            for (int f = 0; f < frameCount; ++f) {
                const size_t b = static_cast<size_t>(f / blockSize) * MM_FEATURE_COUNT;
                const float* x = &features[static_cast<size_t>(f) * MM_FEATURE_COUNT];
                for (int d = 0; d < MM_FEATURE_COUNT; ++d) {
                    outMin[b + d] = (std::min)(outMin[b + d], x[d]);
                    outMax[b + d] = (std::max)(outMax[b + d], x[d]);
                }
            }
        }
    }

    bool MotionDatabase::Build(const Skeleton& skeleton, const std::vector<const SkeletonAnimation*>& clips,
                               const MotionDatabaseSettings& settings, std::string& error)
    {
        *this = MotionDatabase{};
        m_settings = settings;
        if (settings.sampleRate <= 0.0f || settings.trajectoryStepSec <= 0.0f || settings.rootSmoothSec < 0.0f) {
            error = "sampleRate and trajectoryStepSec must be positive";
            return false;
        }
        m_hips = FindBone(skeleton, settings.hipsBone, "Hips");
        const int leftFoot = FindBone(skeleton, settings.leftFootBone, "LeftFoot");
        const int rightFoot = FindBone(skeleton, settings.rightFootBone, "RightFoot");
        if (m_hips < 0 || leftFoot < 0 || rightFoot < 0) {
            error = "hips / left foot / right foot bone not found";
            return false;
        }
        if (clips.empty()) {
            error = "no clips";
            return false;
        }

        const float rate = settings.sampleRate;
        const int smoothHalf = static_cast<int>(std::lround(settings.rootSmoothSec * rate * 0.5f));
        const int marginFrames = static_cast<int>(std::lround(settings.endMarginSec * rate));
        int trajectoryOffsets[MM_TRAJECTORY_COUNT];
        for (int k = 0; k < MM_TRAJECTORY_COUNT; ++k) {
            trajectoryOffsets[k] = (std::max)(1, static_cast<int>(std::lround((k + 1) * settings.trajectoryStepSec * rate)));
        }

        const LocalPose bind = MakeBindPose(skeleton);
        std::vector<float> raw;   // un-normalized features
        ModelPose model;
        for (size_t c = 0; c < clips.size(); ++c) {
            const SkeletonAnimation& clip = *clips[c];
            const int count = (std::max)(1, static_cast<int>(std::floor(clip.durationSec * rate + 1e-3f)) + 1);
            const int start = FrameCount();
            m_rangeStart.push_back(start);
            m_rangeEnd.push_back(start + count);

            // Sample the clip; keep the model-space points the features need.
            std::vector<Vec3> hipsPos(count), leftPos(count), rightPos(count), rawForward(count);
            std::vector<Mat4> hipsModel(count), hipsParentModel(count);
            const int hipsParent = skeleton.parentIndex[m_hips];
            for (int i = 0; i < count; ++i) {
                LocalPose pose = bind;
                SampleClip(clip, (std::min)(static_cast<float>(i) / rate, clip.durationSec), pose);
                LocalToModel(skeleton, pose, model);
                hipsModel[i] = model[m_hips];
                hipsParentModel[i] = hipsParent >= 0 ? model[hipsParent] : Mat4{};
                hipsPos[i] = Mat4Translation(model[m_hips]);
                leftPos[i] = Mat4Translation(model[leftFoot]);
                rightPos[i] = Mat4Translation(model[rightFoot]);
                const Vec3 f = Mat4TransformVector(model[m_hips], { 0.0f, 0.0f, 1.0f });
                rawForward[i] = Normalize({ f.x, 0.0f, f.z }, { 0.0f, 0.0f, 1.0f });
                m_poses.push_back(std::move(pose));
                m_clipOf.push_back(static_cast<int>(c));
            }

            // Character frame: box-filtered ground projection of the hips and their forward.
            for (int i = 0; i < count; ++i) {
                const int a = (std::max)(0, i - smoothHalf);
                const int b = (std::min)(count - 1, i + smoothHalf);
                Vec3 position{}, forward{};
                for (int j = a; j <= b; ++j) {
                    position += Vec3{ hipsPos[j].x, 0.0f, hipsPos[j].z };
                    forward += rawForward[j];
                }
                position = position * (1.0f / static_cast<float>(b - a + 1));
                forward = Normalize(forward, rawForward[i]);
                m_rootPosition.push_back(position);
                m_rootYaw.push_back(std::atan2(forward.x, forward.z));
            }

            for (int i = 0; i < count; ++i) {
                const int g = start + i;
                const Vec3 rootPos = m_rootPosition[g];
                const float rootYaw = m_rootYaw[g];

                // The hips move into the character frame; their ancestors keep the clip's values.
                Transform toCharacter;
                toCharacter.r = QuatFromYaw(-rootYaw);
                toCharacter.t = QuatRotate(toCharacter.r, -rootPos);
                const Mat4 hipsInCharacter = Mat4Mul(Mat4FromTransform(toCharacter), hipsModel[i]);
                const Vec3 hipsScale = m_poses[g][m_hips].s;
                m_poses[g][m_hips] = Mat4ToTransform(Mat4Mul(Mat4InverseAffine(hipsParentModel[i]), hipsInCharacter));
                m_poses[g][m_hips].s = hipsScale;

                const int next = i + 1 < count ? i + 1 : i;
                const int prev = i + 1 < count ? i : (std::max)(0, i - 1);
                const float invDt = next != prev ? rate : 0.0f;
                const Vec3 values[5] = {
                    ToCharacter(rootYaw, leftPos[i] - rootPos),
                    ToCharacter(rootYaw, rightPos[i] - rootPos),
                    ToCharacter(rootYaw, (leftPos[next] - leftPos[prev]) * invDt),
                    ToCharacter(rootYaw, (rightPos[next] - rightPos[prev]) * invDt),
                    ToCharacter(rootYaw, (hipsPos[next] - hipsPos[prev]) * invDt),
                };
                for (const Vec3& v : values) {
                    raw.push_back(v.x);
                    raw.push_back(v.y);
                    raw.push_back(v.z);
                }
                for (int k = 0; k < MM_TRAJECTORY_COUNT; ++k) {
                    const int j = start + (std::min)(i + trajectoryOffsets[k], count - 1);
                    const Vec3 p = ToCharacter(rootYaw, m_rootPosition[j] - rootPos);
                    raw.push_back(p.x);
                    raw.push_back(p.z);
                }
                for (int k = 0; k < MM_TRAJECTORY_COUNT; ++k) {
                    const int j = start + (std::min)(i + trajectoryOffsets[k], count - 1);
                    const float d = m_rootYaw[j] - rootYaw;
                    raw.push_back(std::sin(d));
                    raw.push_back(std::cos(d));
                }
                m_searchable.push_back(i < count - marginFrames ? 1 : 0);
            }
        }

        if (std::find(m_searchable.begin(), m_searchable.end(), uint8_t{ 1 }) == m_searchable.end()) {
            error = "no searchable frame (every clip is shorter than endMarginSec)";
            *this = MotionDatabase{};
            return false;
        }

        // Normalize: per-dimension mean, one std per group divided by the group weight.
        const int frames = FrameCount();
        const struct { FeatureGroup group; float weight; } groups[] = {
            { GROUP_FOOT_POSITION, settings.weightFootPosition },
            { GROUP_FOOT_VELOCITY, settings.weightFootVelocity },
            { GROUP_HIPS_VELOCITY, settings.weightHipsVelocity },
            { GROUP_TRAJECTORY_POSITION, settings.weightTrajectoryPosition },
            { GROUP_TRAJECTORY_DIRECTION, settings.weightTrajectoryDirection },
        };
        for (const auto& g : groups) {
            double varianceSum = 0.0;
            for (int d = g.group.begin; d < g.group.end; ++d) {
                double sum = 0.0;
                for (int f = 0; f < frames; ++f) {
                    sum += raw[static_cast<size_t>(f) * MM_FEATURE_COUNT + d];
                }
                const double mean = sum / frames;
                double sq = 0.0;
                for (int f = 0; f < frames; ++f) {
                    const double diff = raw[static_cast<size_t>(f) * MM_FEATURE_COUNT + d] - mean;
                    sq += diff * diff;
                }
                m_mean[d] = static_cast<float>(mean);
                varianceSum += sq / frames;
            }
            const float groupStd = static_cast<float>(std::sqrt(varianceSum / (g.group.end - g.group.begin)));
            const float scale = (groupStd > 1e-6f ? groupStd : 1.0f) / (std::max)(g.weight, 1e-6f);
            for (int d = g.group.begin; d < g.group.end; ++d) {
                m_scale[d] = scale;
            }
        }
        m_features.resize(raw.size());
        for (size_t i = 0; i < raw.size(); ++i) {
            const int d = static_cast<int>(i % MM_FEATURE_COUNT);
            m_features[i] = (raw[i] - m_mean[d]) / m_scale[d];
        }

        BuildBounds(m_features, frames, BLOCK_SMALL, m_boundsSmallMin, m_boundsSmallMax);
        BuildBounds(m_features, frames, BLOCK_LARGE, m_boundsLargeMin, m_boundsLargeMax);
        return true;
    }

    void MotionDatabase::BuildQuery(int currentFrame, const MotionTrajectory& trajectory, float* out) const
    {
        std::memcpy(out, Features(currentFrame), sizeof(float) * POSE_FEATURE_COUNT);
        for (int k = 0; k < MM_TRAJECTORY_COUNT; ++k) {
            const Vec3 p = ToCharacter(trajectory.rootYaw, trajectory.futurePosition[k] - trajectory.rootPosition);
            const float d = trajectory.futureYaw[k] - trajectory.rootYaw;
            const int pd = GROUP_TRAJECTORY_POSITION.begin + k * 2;
            const int dd = GROUP_TRAJECTORY_DIRECTION.begin + k * 2;
            out[pd + 0] = (p.x - m_mean[pd + 0]) / m_scale[pd + 0];
            out[pd + 1] = (p.z - m_mean[pd + 1]) / m_scale[pd + 1];
            out[dd + 0] = (std::sin(d) - m_mean[dd + 0]) / m_scale[dd + 0];
            out[dd + 1] = (std::cos(d) - m_mean[dd + 1]) / m_scale[dd + 1];
        }
    }

    float MotionDatabase::Cost(const float* query, int frame) const
    {
        const float* x = Features(frame);
        float cost = 0.0f;
        for (int d = 0; d < MM_FEATURE_COUNT; ++d) {
            const float diff = query[d] - x[d];
            cost += diff * diff;
        }
        return cost;
    }

    int MotionDatabase::SearchBruteForce(const float* query, float* outCost) const
    {
        int best = -1;
        float bestCost = FLT_MAX;
        for (int f = 0; f < FrameCount(); ++f) {
            if (!m_searchable[f]) {
                continue;
            }
            const float cost = Cost(query, f);
            if (cost < bestCost) {
                bestCost = cost;
                best = f;
            }
        }
        if (outCost != nullptr) {
            *outCost = bestCost;
        }
        return best;
    }

    int MotionDatabase::Search(const float* query, float* outCost) const
    {
        int best = -1;
        float bestCost = FLT_MAX;
        const int frames = FrameCount();
        for (int largeBlock = 0; largeBlock * BLOCK_LARGE < frames; ++largeBlock) {
            const size_t lb = static_cast<size_t>(largeBlock) * MM_FEATURE_COUNT;
            if (BoxCost(query, &m_boundsLargeMin[lb], &m_boundsLargeMax[lb]) >= bestCost) {
                continue;
            }
            const int smallEnd = (std::min)(frames, (largeBlock + 1) * BLOCK_LARGE);
            for (int smallStart = largeBlock * BLOCK_LARGE; smallStart < smallEnd; smallStart += BLOCK_SMALL) {
                const size_t sb = static_cast<size_t>(smallStart / BLOCK_SMALL) * MM_FEATURE_COUNT;
                if (BoxCost(query, &m_boundsSmallMin[sb], &m_boundsSmallMax[sb]) >= bestCost) {
                    continue;
                }
                const int frameEnd = (std::min)(smallEnd, smallStart + BLOCK_SMALL);
                for (int f = smallStart; f < frameEnd; ++f) {
                    if (!m_searchable[f]) {
                        continue;
                    }
                    // Same summation order as Cost(), stopped once it can no longer win.
                    const float* x = Features(f);
                    float cost = 0.0f;
                    for (int d = 0; d < MM_FEATURE_COUNT && cost < bestCost; ++d) {
                        const float diff = query[d] - x[d];
                        cost += diff * diff;
                    }
                    if (cost < bestCost) {
                        bestCost = cost;
                        best = f;
                    }
                }
            }
        }
        if (outCost != nullptr) {
            *outCost = bestCost;
        }
        return best;
    }

    void MotionMatcher::Reset(const MotionDatabase& database, int startFrame, const MotionMatcherSettings& settings)
    {
        m_db = &database;
        m_settings = settings;
        m_frame = std::clamp(startFrame, 0, (std::max)(0, database.FrameCount() - 1));
        m_output = database.FrameCount() > 0 ? database.Pose(m_frame) : LocalPose{};
        m_previousOutput = m_output;
        m_inertializer.Reset(m_output.size());
        m_frameAccum = 0.0f;
        m_searchTimer = 0.0f;
        m_transitions = 0;
        m_searches = 0;
        m_lastCost = 0.0f;
        m_previousDt = 0.0f;
    }

    void MotionMatcher::JumpTo(int frame)
    {
        // The shown pose changed over the previous update's dt (zero right after Reset).
        PoseVelocity displayedVel;
        ComputePoseVelocity(m_previousOutput, m_output, m_previousDt, displayedVel);

        const int clip = m_db->ClipOf(frame);
        const int next = frame + 1 < m_db->RangeEnd(clip) ? frame + 1 : frame;
        const int prev = next != frame ? frame : (std::max)(m_db->RangeStart(clip), frame - 1);
        PoseVelocity targetVel;
        ComputePoseVelocity(m_db->Pose(prev), m_db->Pose(next), next != prev ? m_db->FrameDt() : 0.0f, targetVel);

        m_inertializer.Transition(m_output, displayedVel, m_db->Pose(frame), targetVel);
        m_frame = frame;
        ++m_transitions;
    }

    void MotionMatcher::Update(float dt, const MotionTrajectory& trajectory)
    {
        if (m_db == nullptr || m_db->FrameCount() == 0 || dt <= 0.0f) {
            return;
        }

        // Search on the frame being shown, before advancing (Holden's sample does the same).
        const bool atEnd = m_frame + 1 >= m_db->RangeEnd(m_db->ClipOf(m_frame));
        // The tolerance keeps 0.1 s at 60 Hz a 6-frame period despite float rounding.
        m_searchTimer -= dt;
        if (atEnd || m_searchTimer <= 1e-5f) {
            float query[MM_FEATURE_COUNT];
            m_db->BuildQuery(m_frame, trajectory, query);
            float bestCost = FLT_MAX;
            const int best = m_db->Search(query, &bestCost);
            ++m_searches;
            // Playing on is a candidate too, also inside the end margin (only the last frame forces a jump).
            const float currentCost = atEnd ? FLT_MAX : m_db->Cost(query, m_frame);
            const bool keepCurrent = currentCost <= bestCost;
            if (best >= 0 && best != m_frame && !keepCurrent) {
                JumpTo(best);
            }
            m_lastCost = keepCurrent ? currentCost : bestCost;
            m_searchTimer = m_settings.searchIntervalSec;
        }

        m_frameAccum += dt;
        const float frameDt = m_db->FrameDt();
        while (m_frameAccum >= frameDt) {
            m_frameAccum -= frameDt;
            if (m_frame + 1 < m_db->RangeEnd(m_db->ClipOf(m_frame))) {
                ++m_frame;
            }
        }

        m_previousOutput = m_output;
        m_inertializer.Update(m_db->Pose(m_frame), m_settings.inertializeHalflife, dt, m_output);
        m_previousDt = dt;
    }
}
