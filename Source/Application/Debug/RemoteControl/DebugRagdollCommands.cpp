#include "Application/Debug/RemoteControl/DebugRagdollCommands.h"

#include "Application/ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/Gameplay/Ragdoll.h"
#include "Application/Object/SkinnedModel.h"
#include "Renderer/Animation/ClipSampler.h"
#include "Renderer/Animation/PoseModelSpace.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        using namespace Renderer::Anim;

        // gameplay.ragdoll: one Gameplay::Ragdoll on a copy of a skinned model's skeleton, colliding with
        // the ground y = 0 and a TriangleBvh of the static models, stepped at a fixed 1/60 s from the
        // command. The model on screen is not changed (the ragdoll pose is not drawn).
        struct RagdollCommandState
        {
            Gameplay::TriangleBvh bvh;
            std::unique_ptr<Skeleton> skeleton;   // copy: the ragdoll must not point into a model that reloads
            Gameplay::Ragdoll ragdoll;
            Mat4 modelToWorld{};
            float scale = 1.0f;
            Gameplay::XpbdStepStats lastStats;
        };

        RagdollCommandState& GetRagdollState()
        {
            static RagdollCommandState state;
            return state;
        }

        std::string FormatVec3(const Vec3& v)
        {
            return FormatFloat(v.x) + "," + FormatFloat(v.y) + "," + FormatFloat(v.z);
        }

        std::string RagdollStatus(const RagdollCommandState& state)
        {
            const Gameplay::Ragdoll& ragdoll = state.ragdoll;
            std::ostringstream out;
            out << "tris=" << state.bvh.Stats().triangles << " bodies=" << ragdoll.Bodies().size()
                << " joints=" << ragdoll.Solver().Joints().size();
            if (!ragdoll.Built()) {
                return out.str();
            }
            constexpr float TO_DEG = 180.0f / ANIM_PI;
            const std::vector<Gameplay::XpbdBody>& bodies = ragdoll.Solver().Bodies();
            float minBottom = bodies.front().position.y;
            float maxSpeed = 0.0f;
            uint32_t touching = 0;
            for (const Gameplay::XpbdBody& b : bodies) {
                const float halfY = std::fabs(QuatRotate(b.rotation, { 0.0f, b.halfHeight, 0.0f }).y);
                minBottom = std::min(minBottom, b.position.y - halfY - b.radius);
                maxSpeed = std::max(maxSpeed, Length(b.velocity));
                touching += b.contact ? 1u : 0u;
            }
            // Joint k - 1 holds body k to its parent (Ragdoll::Build).
            float worstExcess = 0.0f;
            size_t worstBody = 0;
            const std::vector<Gameplay::XpbdJoint>& joints = ragdoll.Solver().Joints();
            for (size_t j = 0; j < joints.size(); ++j) {
                float swing = 0.0f;
                float twist = 0.0f;
                Gameplay::XpbdJointAngles(joints[j], bodies, swing, twist);
                const float excess = std::max(swing - joints[j].maxSwing, std::fabs(twist) - joints[j].maxTwist);
                if (excess > worstExcess) {
                    worstExcess = excess;
                    worstBody = j + 1;
                }
            }
            const Gameplay::RagdollGetUpFrame frame = ragdoll.GetUpFrame();
            out << " worstJoint="
                << (worstBody > 0 ? Gameplay::RagdollPartName(ragdoll.Bodies()[worstBody].part) : "none") << "#" << worstBody << ":"
                << FormatFloat(worstExcess * TO_DEG) << " pelvis=" << FormatVec3(bodies.front().position) << " minBottomY=" << FormatFloat(minBottom)
                << " touching=" << touching << " maxSpeed=" << FormatFloat(maxSpeed)
                << " jointError=" << FormatFloat(state.lastStats.maxJointError)
                << " limitExcessDeg=" << FormatFloat(state.lastStats.maxLimitExcess * TO_DEG)
                << " faceUp=" << (frame.faceUp ? 1 : 0) << " getUpYaw=" << FormatFloat(frame.yaw)
                << " getUpRootYaw=" << FormatFloat(frame.rootYaw)
                << " getUpAt=" << FormatVec3(frame.position);
            return out.str();
        }

        // part:bone for every body, e.g. "pelvis:mixamorig:Hips,spine:mixamorig:Spine2,...".
        std::string RagdollMap(const RagdollCommandState& state)
        {
            std::string map;
            for (const Gameplay::RagdollBody& body : state.ragdoll.Bodies()) {
                map += (map.empty() ? "" : ",") + std::string(Gameplay::RagdollPartName(body.part)) + ":" +
                       state.skeleton->boneName[body.bone];
            }
            return map;
        }

        std::optional<float> ParseSeconds(std::map<std::string, std::string>& options, float fallback)
        {
            if (!options.count("seconds")) {
                return fallback;
            }
            const std::optional<float> value = ParsePositiveFloat(options["seconds"]);
            if (!value || *value > 10.0f) {
                return std::nullopt;
            }
            return value;
        }

        std::string RunRagdollCommand(ApplicationCore& app, const std::vector<std::string>& args)
        {
            constexpr const char* USAGE =
                "ERR usage: gameplay.ragdoll build [model=N] | on [model=0] [at=x,y,z] [push=x,y,z] | step [seconds=1] | "
                "getup [seconds=0.5] | status | selftest";
            if (args.empty()) {
                return USAGE;
            }
            RagdollCommandState& state = GetRagdollState();
            const std::string sub = ToLower(args[0]);
            const std::vector<std::string> rest(args.begin() + 1, args.end());
            std::map<std::string, std::string> options;
            if (sub == "selftest") {
                return JoinSelfTestReply(Gameplay::RunRagdollSelfTest(), "ragdoll selftest:");
            }
            if (sub == "status") {
                return "OK " + RagdollStatus(state);
            }
            if (sub == "build") {
                if (!ParseKeyValues(rest, { "model" }, options)) {
                    return USAGE;
                }
                int filter = -1;
                if (options.count("model")) {
                    const std::optional<int> model = ParseInt(options["model"]);
                    if (!model || *model < 0) {
                        return "ERR model=<index>";
                    }
                    filter = *model;
                }
                state.bvh.BuildFromStaticModels(app.GetStaticModels(), filter);
                return "OK " + RagdollStatus(state);
            }
            if (sub == "on") {
                if (!ParseKeyValues(rest, { "model", "at", "push" }, options)) {
                    return USAGE;
                }
                const std::vector<SkinnedModel*> models = app.GetSkinnedModels();
                uint32_t modelIndex = 0;
                if (options.count("model")) {
                    const std::optional<uint32_t> value = ParseUintInRange(options["model"], 0u, 0xffffu);
                    if (!value) {
                        return "ERR model must be a skinned model index";
                    }
                    modelIndex = *value;
                }
                if (modelIndex >= models.size() || !models[modelIndex]) {
                    return "ERR no skinned model " + std::to_string(modelIndex) + " (count=" + std::to_string(models.size()) + ")";
                }
                float at[3] = {};
                float push[3] = {};
                if (options.count("at") && !ParseFloat3(options["at"], at)) {
                    return "ERR at=x,y,z";
                }
                if (options.count("push") && !ParseFloat3(options["push"], push)) {
                    return "ERR push=x,y,z";
                }
                SkinnedMeshComponent& mesh = models[modelIndex]->SkinnedMeshComponentRef();
                if (!mesh.GetSkeleton() || mesh.GetSkeleton()->boneCount == 0) {
                    return "ERR the model has no skeleton";
                }
                // Anim::Mat4 has the same bytes as the component's row-major, row-vector model matrix.
                Mat4 modelToWorld = Mat4FromColumnMajor(mesh.GetModelMatrix());
                if (options.count("at")) {
                    modelToWorld.m[12] = at[0];
                    modelToWorld.m[13] = at[1];
                    modelToWorld.m[14] = at[2];
                }
                // Built aside so that a failed `on` keeps the running ragdoll (the skeleton stays on the heap
                // when its unique_ptr moves, so the ragdoll's pointer to it stays valid).
                auto skeleton = std::make_unique<Skeleton>(*mesh.GetSkeleton());
                Gameplay::Ragdoll ragdoll;
                if (!ragdoll.Build(*skeleton, modelToWorld)) {
                    CharacterAnimatorSettings guessed;
                    CharacterAnimator::AutoConfigureHumanoid(*skeleton, guessed);
                    return "ERR no humanoid bones (needs pelvis, spine, head and two legs by name) bones=" +
                           std::to_string(skeleton->boneCount) + " lookAtJoints=" +
                           std::to_string(guessed.lookAt.joints.size()) + " legs=" + std::to_string(guessed.legs.size());
                }
                // The animator's current pose when it runs, else the bind pose; starts at rest plus push=.
                ModelPose model;
                if (CharacterAnimator* animator = mesh.GetCharacterAnimator();
                    animator && animator->Model().size() == skeleton->boneCount) {
                    model = animator->Model();
                } else {
                    LocalToModel(*skeleton, MakeBindPose(*skeleton), model);
                }
                ragdoll.SetFromPose(model, modelToWorld, model, modelToWorld, 0.0f);
                ragdoll.AddVelocity({ push[0], push[1], push[2] });
                state.ragdoll = std::move(ragdoll);
                state.skeleton = std::move(skeleton);
                state.lastStats = {};
                state.modelToWorld = modelToWorld;
                state.scale = Length(Mat4Column(modelToWorld, 0));
                return "OK " + RagdollStatus(state) + " map=" + RagdollMap(state);
            }
            if (!state.ragdoll.Built()) {
                return sub == "step" || sub == "getup" ? "ERR ragdoll on first" : USAGE;
            }
            if (sub == "step") {
                if (!ParseKeyValues(rest, { "seconds" }, options)) {
                    return USAGE;
                }
                const std::optional<float> seconds = ParseSeconds(options, 1.0f);
                if (!seconds) {
                    return "ERR seconds must be in (0, 10]";
                }
                constexpr float DT = 1.0f / 60.0f;
                const int steps = std::max(1, static_cast<int>(std::lround(*seconds / DT)));
                const Gameplay::TriangleBvh* bvh = state.bvh.Stats().triangles > 0 ? &state.bvh : nullptr;
                uint64_t contacts = 0;
                const auto start = std::chrono::steady_clock::now();
                for (int i = 0; i < steps; ++i) {
                    state.lastStats = state.ragdoll.Step(DT, bvh);
                    contacts += state.lastStats.contacts;
                }
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                std::ostringstream out;
                out << "OK steps=" << steps << " contacts=" << contacts << " stepMs=" << FormatFloat(static_cast<float>(ms))
                    << " " << RagdollStatus(state);
                return out.str();
            }
            if (sub == "getup") {
                if (!ParseKeyValues(rest, { "seconds" }, options)) {
                    return USAGE;
                }
                const std::optional<float> seconds = ParseSeconds(options, 0.5f);
                if (!seconds) {
                    return "ERR seconds must be in (0, 10]";
                }
                // Stand the root where GetUpFrame says, take the ragdoll pose seen from there, then blend
                // to the bind pose (stand-in for a get-up clip) at 1/60 s. The ragdoll itself stays as is.
                const Gameplay::RagdollGetUpFrame frame = state.ragdoll.GetUpFrame();
                Transform root;
                root.t = frame.position;
                root.r = QuatFromYaw(frame.rootYaw);
                root.s = { state.scale, state.scale, state.scale };
                const Mat4 rootToWorld = Mat4FromTransform(root);
                const LocalPose bind = MakeBindPose(*state.skeleton);
                LocalPose ragdollPose = bind;
                state.ragdoll.WritePose(rootToWorld, ragdollPose);
                Gameplay::RagdollBlendOut blend;
                blend.Begin(ragdollPose, *seconds);
                LocalPose out;
                int frames = 0;
                float weight = 0.0f;
                for (; blend.Active() && frames < 1000; ++frames) {
                    weight = blend.Apply(bind, 1.0f / 60.0f, out);
                }
                float endDiff = 0.0f;
                for (size_t i = 0; i < out.size(); ++i) {
                    endDiff = std::max({ endDiff, Length(out[i].t - bind[i].t),
                                         1.0f - std::fabs(QuatDot(out[i].r, bind[i].r)) });
                }
                std::ostringstream reply;
                reply << "OK faceUp=" << (frame.faceUp ? 1 : 0) << " yaw=" << FormatFloat(frame.yaw)
                      << " at=" << FormatVec3(frame.position) << " frames=" << frames << " weight=" << FormatFloat(weight)
                      << " endDiff=" << FormatFloat(endDiff);
                return reply.str();
            }
            return USAGE;
        }
    }

    void RegisterRagdollCommands(DebugCommandRegistry& registry, ApplicationCore& app)
    {
        registry.Register("gameplay.ragdoll", "gameplay.ragdoll build [model=N] | on [model=0] [at=x,y,z] [push=x,y,z] | "
                                              "step [seconds=1] | getup [seconds=0.5] | status | selftest  ragdoll of a skinned "
                                              "model's skeleton (one capsule per humanoid bone, XPBD joints), ground + static-model "
                                              "BVH collision; fixed 1/60 s steps, not drawn",
            [&app](const std::vector<std::string>& args) -> std::string {
                return RunRagdollCommand(app, args);
            });
    }
}
