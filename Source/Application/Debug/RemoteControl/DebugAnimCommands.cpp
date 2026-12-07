#include "Application/Debug/RemoteControl/DebugAnimCommands.h"

#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/ApplicationCore.h"
#include "Application/ApplicationResourcePaths.h"
#include "Application/Gameplay/CapsuleCharacterController.h"
#include "Application/Gameplay/GameplaySelfTest.h"
#include "Application/Gameplay/XpbdSolver.h"
#include "Application/Loader/ModelLoader.h"
#include "Renderer/Animation/AnimSelfTest.h"
#include "Renderer/Animation/AnimStateMachine.h"
#include "Renderer/Animation/BlendSpace1D.h"
#include "Renderer/Animation/BoneMask.h"
#include "Renderer/Animation/CharacterAnimator.h"
#include "Renderer/Animation/ClipSampler.h"
#include "Renderer/Animation/MotionMatching.h"
#include "Renderer/Animation/PoseModelSpace.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/KimodoMotionGenerator.h"
#include "Application/Debug/MotionClipOverlay.h"
#include "Application/UI/ImGuiCoordinator.h"
#include "Renderer/Animation/BvhLoader.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <map>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace SasamiEngine::Application::Debug
{
    namespace
    {
        const Renderer::SkeletonAnimation* FindClipContaining(const SkinnedModelData& model, const char* fragment)
        {
            const std::string needle = ToLower(fragment);
            for (const Renderer::SkeletonAnimation& clip : model.animations) {
                if (ToLower(clip.name).find(needle) != std::string::npos) {
                    return &clip;
                }
            }
            return nullptr;
        }

        // 0 for the first quarter, ramp to maxSpeed over the second, hold, then 0 for the last quarter.
        float ScriptedSpeed(float time, float duration, float maxSpeed)
        {
            const float u = time / duration;
            if (u < 0.25f) {
                return 0.0f;
            }
            if (u < 0.5f) {
                return maxSpeed * (u - 0.25f) / 0.25f;
            }
            if (u < 0.75f) {
                return maxSpeed;
            }
            return 0.0f;
        }

        struct FoxRunResult
        {
            int switches = 0;
            float maxJumpNearSwitch = 0.0f;
            float maxJumpElsewhere = 0.0f;
            float rootX = 0.0f;
            float rootZ = 0.0f;
            float rootYaw = 0.0f;
            Renderer::Anim::Vec3 finalPosition{};
            float finalYaw = 0.0f;
        };

        FoxRunResult RunFoxScenario(const Renderer::Skeleton& skeleton, const Renderer::SkeletonAnimation& survey,
                                    const Renderer::Anim::BlendSpace1D& blendSpace, Renderer::Anim::TransitionBlendMode mode,
                                    float seconds)
        {
            using namespace Renderer::Anim;

            AnimStateMachine machine;
            machine.Initialize(&skeleton);
            machine.SetBlendMode(mode);
            machine.SetRootMotionEnabled(true);

            AnimState idle;
            idle.name = "Idle";
            idle.clip = &survey;
            AnimState locomotion;
            locomotion.name = "Locomotion";
            locomotion.blendSpace = &blendSpace;
            locomotion.blendParam = "speed";
            const int idleIndex = machine.AddState(idle);
            const int locomotionIndex = machine.AddState(locomotion);

            AnimTransition toLoco;
            toLoco.from = idleIndex;
            toLoco.to = locomotionIndex;
            toLoco.duration = 0.25f;
            toLoco.conditions.push_back({ "speed", ConditionOp::Greater, 0.1f });
            machine.AddTransition(toLoco);

            AnimTransition toIdle;
            toIdle.from = locomotionIndex;
            toIdle.to = idleIndex;
            toIdle.duration = 0.25f;
            toIdle.conditions.push_back({ "speed", ConditionOp::Less, 0.1f });
            machine.AddTransition(toIdle);

            machine.SetFloat("speed", 0.0f);
            machine.Start(idleIndex);

            constexpr float DT = 1.0f / 60.0f;
            const int frames = (std::max)(1, static_cast<int>(std::lround(seconds / DT)));

            std::vector<float> jumps(static_cast<size_t>(frames), 0.0f);
            std::vector<int> switchFrames;

            FoxRunResult result;
            LocalPose pose = MakeBindPose(skeleton);
            ModelPose model;
            ModelPose previous;
            Vec3 position{};
            float yaw = 0.0f;
            int lastState = machine.CurrentState();

            for (int frame = 0; frame < frames; ++frame) {
                machine.SetFloat("speed", ScriptedSpeed(static_cast<float>(frame) * DT, seconds, 3.0f));
                machine.Update(DT, pose);

                const RootMotionDelta delta = machine.ConsumeRootMotion();
                result.rootX += delta.translation.x;
                result.rootZ += delta.translation.z;
                result.rootYaw += delta.yaw;
                ApplyRootMotion(position, yaw, delta);

                if (machine.CurrentState() != lastState) {
                    ++result.switches;
                    switchFrames.push_back(frame);
                    lastState = machine.CurrentState();
                }

                LocalToModel(skeleton, pose, model);
                if (frame > 0) {
                    float maxJump = 0.0f;
                    for (size_t i = 0; i < model.size() && i < previous.size(); ++i) {
                        maxJump = (std::max)(maxJump, Length(Mat4Translation(model[i]) - Mat4Translation(previous[i])));
                    }
                    jumps[static_cast<size_t>(frame)] = maxJump;
                }
                previous = model;
            }

            for (int frame = 1; frame < frames; ++frame) {
                bool nearSwitch = false;
                for (const int switchFrame : switchFrames) {
                    if (std::abs(frame - switchFrame) <= 5) {
                        nearSwitch = true;
                        break;
                    }
                }
                float& bucket = nearSwitch ? result.maxJumpNearSwitch : result.maxJumpElsewhere;
                bucket = (std::max)(bucket, jumps[static_cast<size_t>(frame)]);
            }

            result.finalPosition = position;
            result.finalYaw = yaw;
            return result;
        }

        void AppendFoxResult(std::ostringstream& out, const char* label, const FoxRunResult& r)
        {
            out << label << ": switches=" << r.switches
                << " maxJumpNearSwitch=" << r.maxJumpNearSwitch
                << " maxJumpElsewhere=" << r.maxJumpElsewhere
                << " rootMotion=(x=" << r.rootX << " z=" << r.rootZ << " yaw=" << r.rootYaw << ")"
                << " finalPos=(" << r.finalPosition.x << ", " << r.finalPosition.y << ", " << r.finalPosition.z << ")"
                << " finalYaw=" << r.finalYaw << "\n";
        }

        std::string RunFoxCommand(const std::vector<std::string>& args)
        {
            if (args.size() > 2) {
                return "ERR usage: anim.fox [seconds=4] [crossfade|inertial|both=both]";
            }

            float seconds = 4.0f;
            std::string modeText = "both";
            for (const std::string& arg : args) {
                if (const std::optional<float> parsed = ParsePositiveFloat(arg)) {
                    seconds = *parsed;
                } else {
                    modeText = ToLower(arg);
                }
            }
            if (modeText != "crossfade" && modeText != "inertial" && modeText != "both") {
                return "ERR usage: anim.fox [seconds=4] [crossfade|inertial|both=both]";
            }

            const std::string path = ApplicationResourcePaths::ResolveAssetPathString("Models/Fox/Fox.gltf");
            SkinnedModelData model;
            if (!LoadGLTFSkinned(path, model)) {
                return "ERR load failed " + path;
            }
            if (model.skeleton.boneCount == 0 || model.animations.empty()) {
                return "ERR Fox has no skeleton or animations";
            }

            const Renderer::SkeletonAnimation* survey = FindClipContaining(model, "survey");
            const Renderer::SkeletonAnimation* walk = FindClipContaining(model, "walk");
            const Renderer::SkeletonAnimation* run = FindClipContaining(model, "run");
            if (survey == nullptr || walk == nullptr || run == nullptr) {
                std::ostringstream err;
                err << "ERR missing clip(s) survey=" << (survey != nullptr) << " walk=" << (walk != nullptr)
                    << " run=" << (run != nullptr) << "; available:";
                for (const Renderer::SkeletonAnimation& clip : model.animations) {
                    err << ' ' << clip.name;
                }
                return err.str();
            }

            Renderer::Anim::BlendSpace1D blendSpace;
            blendSpace.AddSample(walk, 1.0f);
            blendSpace.AddSample(run, 3.0f);

            std::ostringstream out;
            out << std::fixed << std::setprecision(4);
            out << "anim.fox seconds=" << seconds << " bones=" << model.skeleton.boneCount
                << " clips=" << model.animations.size() << "\n";

            if (modeText == "crossfade" || modeText == "both") {
                AppendFoxResult(out, "crossfade",
                    RunFoxScenario(model.skeleton, *survey, blendSpace, Renderer::Anim::TransitionBlendMode::Crossfade, seconds));
            }
            if (modeText == "inertial" || modeText == "both") {
                AppendFoxResult(out, "inertial",
                    RunFoxScenario(model.skeleton, *survey, blendSpace, Renderer::Anim::TransitionBlendMode::Inertialization, seconds));
            }

            Renderer::Anim::CharacterAnimatorSettings settings;
            const bool humanoid = Renderer::Anim::CharacterAnimator::AutoConfigureHumanoid(model.skeleton, settings);
            out << "humanoid auto-configure: " << (humanoid ? "found" : "nothing found (expected for a quadruped)")
                << " lookAtJoints=" << settings.lookAt.joints.size() << " legs=" << settings.legs.size() << "\n";

            Renderer::Anim::CharacterAnimator animator;
            animator.Initialize(&model.skeleton);
            animator.Settings() = settings;
            animator.Settings().lookAtEnabled = !settings.lookAt.joints.empty();
            animator.Settings().footIkEnabled = !settings.legs.empty();

            Renderer::Anim::AnimStateMachine& machine = animator.StateMachine();
            Renderer::Anim::AnimState idle;
            idle.name = "Idle";
            idle.clip = survey;
            machine.AddState(idle);
            machine.Start(0);

            constexpr float DT = 1.0f / 60.0f;
            for (int i = 0; i < 60; ++i) {
                animator.Update(DT);
            }
            out << "character animator: ran 60 frames, pose bones=" << animator.Pose().size()
                << " footIkReached=" << animator.FootIk().ReachedCount() << "\n";
            return out.str();
        }

        // anim.bvh / anim.text state. The overlay is registered with ImGuiCoordinator on first use
        // (after the renderer is up); ImGuiCoordinator::Shutdown drops it, so a renderer re-init needs
        // another anim.bvh/anim.text command to bring the stick figure back.
        struct MotionCommandState
        {
            MotionClipOverlay overlay;
            KimodoMotionGenerator generator;
            bool overlayRegistered = false;
            Renderer::Anim::BvhImportSettings importSettings;
            std::string lastGeneration = "none";
        };

        MotionCommandState& GetMotionState()
        {
            static MotionCommandState state;
            return state;
        }

        void PollGeneration(MotionCommandState& state)
        {
            KimodoMotionGenerator::Result result;
            if (!state.generator.TakeFinished(result)) {
                return;
            }
            std::ostringstream text;
            text << std::fixed << std::setprecision(1) << "seconds=" << result.seconds << " ";
            if (!result.ok) {
                text << "failed " << result.message;
            } else {
                std::string error;
                if (state.overlay.Load(result.bvhPath.string(), state.importSettings, error)) {
                    text << "loaded " << result.bvhPath.string();
                } else {
                    text << "load failed " << error;
                }
            }
            state.lastGeneration = text.str();
        }

        void EnsureMotionOverlay(ApplicationCore& app, MotionCommandState& state)
        {
            if (state.overlayRegistered) {
                return;
            }
            state.overlayRegistered = true;
            ImGuiCoordinator::Instance().RegisterOverlay([&app, &state]() {
                PollGeneration(state);
                state.overlay.Draw(app);
            });
        }

        std::string ResolveRepoPath(const std::string& path)
        {
            std::filesystem::path p(path);
            if (p.is_relative()) {
                const std::filesystem::path root = KimodoMotionGenerator::FindRepoRoot();
                if (!root.empty() && std::filesystem::exists(root / p)) {
                    p = root / p;
                }
            }
            return p.make_preferred().string();
        }

        std::string RunBvhCommand(ApplicationCore& app, const std::vector<std::string>& args)
        {
            constexpr const char* USAGE =
                "ERR usage: anim.bvh load <path> [at=x,y,z] [scale=0.01] [mirror=1] | play | pause | time <s> | speed <x> | "
                "at x,y,z | off | status | selftest";
            if (args.empty()) {
                return USAGE;
            }
            MotionCommandState& state = GetMotionState();
            const std::string sub = ToLower(args[0]);
            if (sub == "selftest") {
                return Renderer::Anim::RunBvhSelfTest();
            }
            EnsureMotionOverlay(app, state);
            if (sub == "load") {
                if (args.size() < 2) {
                    return USAGE;
                }
                std::map<std::string, std::string> options;
                if (!ParseKeyValues(std::vector<std::string>(args.begin() + 2, args.end()), { "at", "scale", "mirror" }, options)) {
                    return USAGE;
                }
                Renderer::Anim::BvhImportSettings settings;
                float at[3] = {};
                if (options.count("at") && !ParseFloat3(options["at"], at)) {
                    return "ERR at=x,y,z";
                }
                if (options.count("scale")) {
                    const std::optional<float> scale = ParsePositiveFloat(options["scale"]);
                    if (!scale) {
                        return "ERR scale must be > 0";
                    }
                    settings.unitScale = *scale;
                }
                if (options.count("mirror")) {
                    settings.mirrorX = options["mirror"] != "0";
                }
                std::string error;
                const std::string path = ResolveRepoPath(args[1]);
                if (!state.overlay.Load(path, settings, error)) {
                    return "ERR " + error;
                }
                state.importSettings = settings;
                state.overlay.SetPlacement(at);
                return "OK " + state.overlay.Status();
            }
            if (sub == "play" || sub == "pause") {
                state.overlay.SetPlaying(sub == "play");
                return "OK " + state.overlay.Status();
            }
            if (sub == "time" || sub == "speed") {
                const std::optional<float> value = args.size() == 2 ? ParseFloat(args[1]) : std::nullopt;
                if (!value) {
                    return USAGE;
                }
                if (sub == "time") {
                    state.overlay.SetTime(*value);
                } else {
                    state.overlay.SetSpeed(*value);
                }
                return "OK " + state.overlay.Status();
            }
            if (sub == "at") {
                float at[3] = {};
                if (args.size() != 2 || !ParseFloat3(args[1], at)) {
                    return USAGE;
                }
                state.overlay.SetPlacement(at);
                return "OK " + state.overlay.Status();
            }
            if (sub == "off") {
                state.overlay.Clear();
                return "OK off";
            }
            if (sub == "status") {
                return "OK " + state.overlay.Status();
            }
            return USAGE;
        }

        // One reply line for the pipe: "OK|ERR <summary> | <check> | <check> ...". The text has one
        // summary line starting with summaryPrefix and one line per check ("ok ..." or "FAIL ...").
        std::string JoinSelfTestReply(const std::string& text, const char* summaryPrefix)
        {
            std::istringstream lines(text);
            std::vector<std::string> checks;
            std::string summary;
            bool allPassed = true;
            for (std::string line; std::getline(lines, line);) {
                if (line.empty()) {
                    continue;
                }
                if (line.rfind(summaryPrefix, 0) == 0) {
                    summary = line;
                } else {
                    allPassed &= line.rfind("ok ", 0) == 0;
                    checks.push_back(line);
                }
            }
            std::string out = (allPassed && !summary.empty() ? "OK " : "ERR ") + summary;
            for (const std::string& check : checks) {
                out += " | " + check;
            }
            return out;
        }

        // gameplay.capsule: one capsule controller on a TriangleBvh of the static models, stepped
        // synchronously at a fixed 1/60 s from the command (nothing is drawn).
        struct CapsuleCommandState
        {
            Gameplay::TriangleBvh bvh;
            Gameplay::CapsuleCharacterController controller;
            bool spawned = false;
        };

        CapsuleCommandState& GetCapsuleState()
        {
            static CapsuleCommandState state;
            return state;
        }

        std::string FormatVec3(const Renderer::Anim::Vec3& v)
        {
            return FormatFloat(v.x) + "," + FormatFloat(v.y) + "," + FormatFloat(v.z);
        }

        std::string CapsuleStatus(const CapsuleCommandState& state)
        {
            const Gameplay::TriangleBvhStats& bs = state.bvh.Stats();
            std::ostringstream out;
            out << "tris=" << bs.triangles << " nodes=" << bs.nodes << " depth=" << bs.depth
                << " spawned=" << (state.spawned ? 1 : 0);
            if (state.spawned) {
                const Gameplay::CapsuleCharacterController& c = state.controller;
                out << " pos=" << FormatVec3(c.Position()) << " vel=" << FormatVec3(c.Velocity())
                    << " grounded=" << (c.IsGrounded() ? 1 : 0) << " groundNormal=" << FormatVec3(c.GroundNormal())
                    << " radius=" << FormatFloat(c.Settings().radius) << " height=" << FormatFloat(c.Settings().height);
            }
            return out.str();
        }

        std::string RunCapsuleCommand(ApplicationCore& app, const std::vector<std::string>& args)
        {
            constexpr const char* USAGE =
                "ERR usage: gameplay.capsule build [model=N] | spawn at=x,y,z [radius= height= slope= step= snap=] | "
                "move dir=x,y,z [speed=3] [seconds=1] | jump [speed=5] | status | selftest";
            if (args.empty()) {
                return USAGE;
            }
            CapsuleCommandState& state = GetCapsuleState();
            const std::string sub = ToLower(args[0]);
            const std::vector<std::string> rest(args.begin() + 1, args.end());
            std::map<std::string, std::string> options;
            if (sub == "selftest") {
                return JoinSelfTestReply(Gameplay::RunCapsuleSelfTest(), "capsule selftest:");
            }
            if (sub == "status") {
                return "OK " + CapsuleStatus(state);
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
                const auto start = std::chrono::steady_clock::now();
                state.bvh.BuildFromStaticModels(app.GetStaticModels(), filter);
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                const Gameplay::TriangleBvhStats& bs = state.bvh.Stats();
                std::ostringstream out;
                out << "OK tris=" << bs.triangles << " nodes=" << bs.nodes << " depth=" << bs.depth
                    << " skippedModels=" << bs.skippedModels << " skippedMeshes=" << bs.skippedMeshes
                    << " degenerate=" << bs.degenerate << " buildMs=" << FormatFloat(static_cast<float>(ms));
                Renderer::Anim::Vec3 lo{};
                Renderer::Anim::Vec3 hi{};
                if (state.bvh.Bounds(lo, hi)) {
                    out << " lo=" << FormatVec3(lo) << " hi=" << FormatVec3(hi);
                }
                return out.str();
            }
            if (sub == "spawn") {
                if (!ParseKeyValues(rest, { "at", "radius", "height", "slope", "step", "snap" }, options) || !options.count("at")) {
                    return USAGE;
                }
                float at[3] = {};
                if (!ParseFloat3(options["at"], at)) {
                    return "ERR at=x,y,z";
                }
                Gameplay::CapsuleControllerSettings settings;
                const std::pair<const char*, float*> positives[] = {
                    { "radius", &settings.radius }, { "height", &settings.height }, { "slope", &settings.maxSlopeDeg } };
                for (const auto& [key, target] : positives) {
                    if (options.count(key)) {
                        const std::optional<float> value = ParsePositiveFloat(options[key]);
                        if (!value) {
                            return std::string("ERR ") + key + " must be > 0";
                        }
                        *target = *value;
                    }
                }
                const std::pair<const char*, float*> nonNegatives[] = {
                    { "step", &settings.stepHeight }, { "snap", &settings.snapDistance } };
                for (const auto& [key, target] : nonNegatives) {
                    if (options.count(key)) {
                        const std::optional<float> value = ParseFloat(options[key]);
                        if (!value || !std::isfinite(*value) || *value < 0.0f) {
                            return std::string("ERR ") + key + " must be >= 0";
                        }
                        *target = *value;
                    }
                }
                // Walkable contacts push up by pen / normal.y, which grows without bound as slope nears 90.
                if (settings.height < 2.0f * settings.radius || settings.maxSlopeDeg > 89.0f) {
                    return "ERR need height >= 2*radius and slope <= 89";
                }
                // A huge capsule makes every scene triangle a candidate in every sub-step (5 s timeout).
                if (settings.radius > 10.0f || settings.height > 20.0f) {
                    return "ERR need radius <= 10 and height <= 20";
                }
                state.controller.SetSettings(settings);
                state.controller.SetPosition({ at[0], at[1], at[2] });
                state.spawned = true;
                return "OK " + CapsuleStatus(state);
            }
            if (!state.spawned) {
                return "ERR spawn first";
            }
            if (sub == "jump") {
                if (!ParseKeyValues(rest, { "speed" }, options)) {
                    return USAGE;
                }
                float speed = 5.0f;
                if (options.count("speed")) {
                    const std::optional<float> value = ParsePositiveFloat(options["speed"]);
                    if (!value) {
                        return "ERR speed must be > 0";
                    }
                    speed = *value;
                }
                state.controller.Jump(speed);
                return "OK " + CapsuleStatus(state);
            }
            if (sub == "move") {
                if (!ParseKeyValues(rest, { "dir", "speed", "seconds" }, options)) {
                    return USAGE;
                }
                float dir[3] = {};
                if (options.count("dir") && !ParseFloat3(options["dir"], dir)) {
                    return "ERR dir=x,y,z";
                }
                float speed = 3.0f;
                float seconds = 1.0f;
                if (options.count("speed")) {
                    const std::optional<float> value = ParseFloat(options["speed"]);
                    if (!value || !std::isfinite(*value) || *value < 0.0f) {
                        return "ERR speed must be >= 0";
                    }
                    speed = *value;
                }
                if (options.count("seconds")) {
                    const std::optional<float> value = ParsePositiveFloat(options["seconds"]);
                    // 600 fixed steps stay far below the 5 s command timeout.
                    if (!value || *value > 10.0f) {
                        return "ERR seconds must be in (0, 10]";
                    }
                    seconds = *value;
                }
                Renderer::Anim::Vec3 horizontal{ dir[0], 0.0f, dir[2] };
                horizontal = Renderer::Anim::Normalize(horizontal, Renderer::Anim::Vec3{}) * speed;
                constexpr float DT = 1.0f / 60.0f;
                const int steps = std::max(1, static_cast<int>(std::lround(seconds / DT)));
                const Renderer::Anim::Vec3 startPos = state.controller.Position();
                uint32_t steppedFrames = 0;
                uint32_t snappedFrames = 0;
                uint32_t airborneFrames = 0;
                uint32_t maxSubSteps = 0;
                uint64_t contacts = 0;
                uint64_t candidates = 0;
                const auto start = std::chrono::steady_clock::now();
                for (int i = 0; i < steps; ++i) {
                    const Gameplay::CapsuleMoveStats stats = state.controller.Move(state.bvh, horizontal, DT);
                    steppedFrames += stats.stepped ? 1u : 0u;
                    snappedFrames += stats.snapped ? 1u : 0u;
                    airborneFrames += state.controller.IsGrounded() ? 0u : 1u;
                    maxSubSteps = std::max(maxSubSteps, stats.subSteps);
                    contacts += stats.contacts;
                    candidates += stats.candidates;
                }
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                const Renderer::Anim::Vec3 moved = state.controller.Position() - startPos;
                std::ostringstream out;
                out << "OK steps=" << steps << " moved=" << FormatVec3(moved) << " stepped=" << steppedFrames
                    << " snapped=" << snappedFrames << " airborne=" << airborneFrames << " maxSubSteps=" << maxSubSteps
                    << " contacts=" << contacts << " candidates=" << candidates
                    << " moveMs=" << FormatFloat(static_cast<float>(ms)) << " " << CapsuleStatus(state);
                return out.str();
            }
            return USAGE;
        }

        // gameplay.xpbd: one particle chain on the XpbdSolver, colliding with the ground y = 0 and a
        // TriangleBvh of the static models, stepped synchronously at 1/60 s (nothing is drawn).
        struct XpbdCommandState
        {
            Gameplay::TriangleBvh bvh;
            Gameplay::XpbdSolver solver;
            Gameplay::XpbdStepStats lastStats;
        };

        XpbdCommandState& GetXpbdState()
        {
            static XpbdCommandState state;
            return state;
        }

        std::string XpbdStatus(const XpbdCommandState& state)
        {
            const std::vector<Gameplay::XpbdParticle>& particles = state.solver.Particles();
            std::ostringstream out;
            out << "tris=" << state.bvh.Stats().triangles << " particles=" << particles.size()
                << " distances=" << state.solver.Distances().size();
            if (!particles.empty()) {
                float minY = particles.front().position.y;
                uint32_t touching = 0;
                for (const Gameplay::XpbdParticle& p : particles) {
                    minY = std::min(minY, p.position.y - p.radius);
                    touching += p.contact ? 1u : 0u;
                }
                out << " first=" << FormatVec3(particles.front().position) << " last=" << FormatVec3(particles.back().position)
                    << " minBottomY=" << FormatFloat(minY) << " touching=" << touching
                    << " maxStretch=" << FormatFloat(state.lastStats.maxStretch);
            }
            const std::vector<Gameplay::XpbdBody>& bodies = state.solver.Bodies();
            out << " bodies=" << bodies.size() << " joints=" << state.solver.Joints().size();
            if (!bodies.empty()) {
                constexpr float TO_DEG = 180.0f / Renderer::Anim::ANIM_PI;
                float maxSwing = 0.0f;
                float maxTwist = 0.0f;
                for (const Gameplay::XpbdJoint& joint : state.solver.Joints()) {
                    float swing = 0.0f;
                    float twist = 0.0f;
                    Gameplay::XpbdJointAngles(joint, bodies, swing, twist);
                    maxSwing = std::max(maxSwing, swing);
                    maxTwist = std::max(maxTwist, std::fabs(twist));
                }
                // Capsule bottom: the lower segment end minus the radius.
                float minBottom = bodies.front().position.y;
                for (const Gameplay::XpbdBody& b : bodies) {
                    const float halfY = std::fabs(Renderer::Anim::QuatRotate(b.rotation, { 0.0f, b.halfHeight, 0.0f }).y);
                    minBottom = std::min(minBottom, b.position.y - halfY - b.radius);
                }
                out << " lastBody=" << FormatVec3(bodies.back().position) << " bodyMinBottomY=" << FormatFloat(minBottom)
                    << " maxSwingDeg=" << FormatFloat(maxSwing * TO_DEG) << " maxTwistDeg=" << FormatFloat(maxTwist * TO_DEG)
                    << " jointError=" << FormatFloat(state.lastStats.maxJointError)
                    << " limitExcessDeg=" << FormatFloat(state.lastStats.maxLimitExcess * TO_DEG);
            }
            return out.str();
        }

        std::string RunXpbdCommand(ApplicationCore& app, const std::vector<std::string>& args)
        {
            constexpr const char* USAGE =
                "ERR usage: gameplay.xpbd build [model=N] | chain at=x,y,z [count=10 length=0.2 compliance=0 radius=0.05] | "
                "limb at=x,y,z [count=3 length=0.4 radius=0.05 swing=45 twist=20] | step [seconds=1] | status | selftest";
            if (args.empty()) {
                return USAGE;
            }
            XpbdCommandState& state = GetXpbdState();
            const std::string sub = ToLower(args[0]);
            const std::vector<std::string> rest(args.begin() + 1, args.end());
            std::map<std::string, std::string> options;
            if (sub == "selftest") {
                return JoinSelfTestReply(Gameplay::RunXpbdSelfTest(), "xpbd selftest:");
            }
            if (sub == "status") {
                return "OK " + XpbdStatus(state);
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
                return "OK " + XpbdStatus(state);
            }
            if (sub == "chain") {
                if (!ParseKeyValues(rest, { "at", "count", "length", "compliance", "radius" }, options) || !options.count("at")) {
                    return USAGE;
                }
                float at[3] = {};
                if (!ParseFloat3(options["at"], at)) {
                    return "ERR at=x,y,z";
                }
                int count = 10;
                if (options.count("count")) {
                    const std::optional<int> value = ParseInt(options["count"]);
                    // 1000 particles x 600 steps x 10 sub-steps stays inside the 5 s command timeout.
                    if (!value || *value < 2 || *value > 1000) {
                        return "ERR count must be in [2, 1000]";
                    }
                    count = *value;
                }
                float length = 0.2f;
                float radius = 0.05f;
                float compliance = 0.0f;
                if (options.count("length")) {
                    const std::optional<float> value = ParsePositiveFloat(options["length"]);
                    if (!value || *value > 10.0f) {
                        return "ERR length must be in (0, 10]";
                    }
                    length = *value;
                }
                if (options.count("radius")) {
                    const std::optional<float> value = ParsePositiveFloat(options["radius"]);
                    if (!value || *value > 1.0f) {
                        return "ERR radius must be in (0, 1]";
                    }
                    radius = *value;
                }
                if (options.count("compliance")) {
                    const std::optional<float> value = ParseFloat(options["compliance"]);
                    if (!value || !std::isfinite(*value) || *value < 0.0f) {
                        return "ERR compliance must be >= 0";
                    }
                    compliance = *value;
                }
                // The first particle is pinned at at=, the rest hang out along +x and swing down.
                state.solver.Clear();
                state.lastStats = {};
                for (int i = 0; i < count; ++i) {
                    state.solver.AddParticle({ at[0] + length * static_cast<float>(i), at[1], at[2] }, i == 0 ? 0.0f : 1.0f, radius);
                    if (i > 0) {
                        state.solver.AddDistance(static_cast<uint32_t>(i - 1), static_cast<uint32_t>(i), compliance, length);
                    }
                }
                return "OK " + XpbdStatus(state);
            }
            if (sub == "limb") {
                if (!ParseKeyValues(rest, { "at", "count", "length", "radius", "swing", "twist" }, options) || !options.count("at")) {
                    return USAGE;
                }
                float at[3] = {};
                if (!ParseFloat3(options["at"], at)) {
                    return "ERR at=x,y,z";
                }
                int count = 3;
                if (options.count("count")) {
                    const std::optional<int> value = ParseInt(options["count"]);
                    // Kept small so step seconds=10 stays well inside the 5 s command timeout.
                    if (!value || *value < 1 || *value > 20) {
                        return "ERR count must be in [1, 20]";
                    }
                    count = *value;
                }
                float radius = 0.05f;
                if (options.count("radius")) {
                    const std::optional<float> value = ParsePositiveFloat(options["radius"]);
                    if (!value || *value > 1.0f) {
                        return "ERR radius must be in (0, 1]";
                    }
                    radius = *value;
                }
                float length = 0.4f;
                if (options.count("length")) {
                    const std::optional<float> value = ParsePositiveFloat(options["length"]);
                    if (!value || *value > 10.0f) {
                        return "ERR length must be in (2 radius, 10]";
                    }
                    length = *value;
                }
                // Also for the default length with a large radius.
                if (length <= 2.0f * radius) {
                    return "ERR length must be in (2 radius, 10]";
                }
                float limits[2] = { 45.0f, 20.0f };
                const char* limitKeys[2] = { "swing", "twist" };
                for (int k = 0; k < 2; ++k) {
                    if (options.count(limitKeys[k])) {
                        const std::optional<float> value = ParseFloat(options[limitKeys[k]]);
                        if (!value || !std::isfinite(*value) || *value < 0.0f || *value > 180.0f) {
                            return std::string("ERR ") + limitKeys[k] + " must be in [0, 180] degrees";
                        }
                        limits[k] = *value;
                    }
                }
                // Capsules of total length `length` lie end to end along +x from at=; the first is jointed
                // to the world at at=, each next one to the previous at their shared end.
                constexpr float TO_RAD = Renderer::Anim::ANIM_PI / 180.0f;
                const float halfHeight = 0.5f * length - radius;
                const Renderer::Anim::Quat alongX = Renderer::Anim::QuatFromTo({ 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f });
                state.solver.Clear();
                state.lastStats = {};
                for (int i = 0; i < count; ++i) {
                    const float x0 = at[0] + length * static_cast<float>(i);
                    const uint32_t id = state.solver.AddBody({ x0 + 0.5f * length, at[1], at[2] }, alongX, 1.0f,
                        Gameplay::CapsuleInvInertia(1.0f, radius, halfHeight), radius, halfHeight);
                    state.solver.AddJoint(i == 0 ? Gameplay::XPBD_WORLD : id - 1, id, { x0, at[1], at[2] },
                        { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, limits[0] * TO_RAD, limits[1] * TO_RAD);
                }
                return "OK " + XpbdStatus(state);
            }
            if (sub == "step") {
                if (state.solver.Particles().empty() && state.solver.Bodies().empty()) {
                    return "ERR chain or limb first";
                }
                if (!ParseKeyValues(rest, { "seconds" }, options)) {
                    return USAGE;
                }
                float seconds = 1.0f;
                if (options.count("seconds")) {
                    const std::optional<float> value = ParsePositiveFloat(options["seconds"]);
                    if (!value || *value > 10.0f) {
                        return "ERR seconds must be in (0, 10]";
                    }
                    seconds = *value;
                }
                constexpr float DT = 1.0f / 60.0f;
                const int steps = std::max(1, static_cast<int>(std::lround(seconds / DT)));
                const Gameplay::TriangleBvh* bvh = state.bvh.Stats().triangles > 0 ? &state.bvh : nullptr;
                uint64_t contacts = 0;
                uint64_t candidates = 0;
                const auto start = std::chrono::steady_clock::now();
                for (int i = 0; i < steps; ++i) {
                    state.lastStats = state.solver.Step(DT, bvh);
                    contacts += state.lastStats.contacts;
                    candidates += state.lastStats.candidates;
                }
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                std::ostringstream out;
                out << "OK steps=" << steps << " contacts=" << contacts << " candidates=" << candidates
                    << " stepMs=" << FormatFloat(static_cast<float>(ms)) << " " << XpbdStatus(state);
                return out.str();
            }
            return USAGE;
        }

        std::string RunTextCommand(ApplicationCore& app, const std::vector<std::string>& args)
        {
            constexpr const char* USAGE =
                "ERR usage: anim.text <prompt words...> [duration=5] [seed=0] | status | convert <repo-relative kimodo.npz>";
            if (args.empty()) {
                return USAGE;
            }
            MotionCommandState& state = GetMotionState();
            EnsureMotionOverlay(app, state);
            PollGeneration(state);
            const std::string sub = ToLower(args[0]);
            if (args.size() == 1 && sub == "status") {
                std::ostringstream out;
                out << std::fixed << std::setprecision(1) << "OK running=" << (state.generator.IsRunning() ? 1 : 0);
                if (state.generator.IsRunning()) {
                    out << " seconds=" << state.generator.RunningSeconds() << " stem=" << state.generator.LastOutputStem();
                }
                out << " last=" << state.lastGeneration << " clip=" << state.overlay.Status();
                return out.str();
            }

            KimodoMotionGenerator::Request request;
            if (sub == "convert") {
                if (args.size() != 2) {
                    return USAGE;
                }
                request.convertNpz = args[1];
            } else {
                std::string prompt;
                for (const std::string& arg : args) {
                    const size_t eq = arg.find('=');
                    const std::string key = eq == std::string::npos ? std::string() : arg.substr(0, eq);
                    if (key == "duration") {
                        const std::optional<float> value = ParsePositiveFloat(arg.substr(eq + 1));
                        if (!value || *value > 20.0f) {
                            return "ERR duration must be in (0, 20]";
                        }
                        request.durationSec = *value;
                    } else if (key == "seed") {
                        const std::optional<uint32_t> value = ParseUintInRange(arg.substr(eq + 1), 0u, 0x7fffffffu);
                        if (!value) {
                            return "ERR seed must be a non-negative integer";
                        }
                        request.seed = static_cast<int>(*value);
                    } else {
                        prompt += (prompt.empty() ? "" : " ") + arg;
                    }
                }
                request.prompt = prompt;
            }
            std::string error;
            if (!state.generator.Start(request, error)) {
                return "ERR " + error;
            }
            state.importSettings = Renderer::Anim::BvhImportSettings{};
            return "OK started stem=" + state.generator.LastOutputStem() + " (poll anim.text status; loads when done)";
        }

        std::string CharacterAnimatorStatus(SkinnedMeshComponent& mesh)
        {
            Renderer::Anim::CharacterAnimator* animator = mesh.GetCharacterAnimator();
            if (!animator) {
                return "OK animator=0 clips=" + std::to_string(mesh.GetAnimationController().AnimationCount());
            }
            const Renderer::Anim::AnimStateMachine& machine = animator->StateMachine();
            const int current = machine.CurrentState();
            const Renderer::Anim::Vec3 position = animator->Position();
            std::ostringstream out;
            out << std::fixed << std::setprecision(3) << "OK animator=1 bones="
                << (mesh.GetSkeleton() ? mesh.GetSkeleton()->boneCount : 0)
                << " drive=" << (mesh.CharacterAnimatorDrivesModel() ? 1 : 0)
                << " state=" << (current >= 0 ? machine.State(current).name : std::string("none"))
                << " time=" << machine.CurrentTime()
                << " rootMotion=" << (machine.RootMotionEnabled() ? 1 : 0)
                << " pos=" << position.x << ',' << position.y << ',' << position.z
                << " yaw=" << animator->Yaw() << " scale=" << animator->Scale();
            return out.str();
        }

        std::string RunCharacterCommand(ApplicationCore& app, const std::vector<std::string>& args)
        {
            constexpr const char* USAGE =
                "ERR usage: anim.character on [model=0] [clip=<index|name>] [drive=1] [rootmotion=1] | off [model=0] | status [model=0]";
            if (args.empty()) {
                return USAGE;
            }
            const std::string sub = ToLower(args[0]);
            std::map<std::string, std::string> options;
            if (!ParseKeyValues(std::vector<std::string>(args.begin() + 1, args.end()),
                                { "model", "clip", "drive", "rootmotion" }, options)) {
                return USAGE;
            }

            const std::vector<SkinnedModel*> models = app.GetSkinnedModels();
            uint32_t modelIndex = 0;
            if (const auto it = options.find("model"); it != options.end()) {
                const std::optional<uint32_t> value = ParseUintInRange(it->second, 0u, 0xffffu);
                if (!value) {
                    return "ERR model must be a skinned model index";
                }
                modelIndex = *value;
            }
            if (modelIndex >= models.size() || !models[modelIndex]) {
                return "ERR no skinned model " + std::to_string(modelIndex) + " (count=" + std::to_string(models.size()) + ")";
            }
            SkinnedMeshComponent& mesh = models[modelIndex]->SkinnedMeshComponentRef();

            if (sub == "status") {
                return CharacterAnimatorStatus(mesh);
            }
            if (sub == "off") {
                mesh.DisableCharacterAnimator();
                return "OK off";
            }
            if (sub != "on") {
                return USAGE;
            }

            const AnimationController& controller = mesh.GetAnimationController();
            const Renderer::SkeletonAnimation* clip = controller.GetAnimation(0);
            if (const auto it = options.find("clip"); it != options.end()) {
                if (const std::optional<uint32_t> index = ParseUintInRange(it->second, 0u, 0xffffu)) {
                    clip = controller.GetAnimation(static_cast<int>(*index));
                } else {
                    clip = nullptr;
                    const std::string needle = ToLower(it->second);
                    for (int i = 0; i < controller.AnimationCount(); ++i) {
                        if (ToLower(controller.GetAnimation(i)->name).find(needle) != std::string::npos) {
                            clip = controller.GetAnimation(i);
                            break;
                        }
                    }
                }
                if (!clip) {
                    return "ERR clip not found: " + it->second;
                }
            }
            if (!clip) {
                return "ERR the model has no animation clips";
            }
            bool drive = true;
            bool rootMotion = true;
            for (const char* key : { "drive", "rootmotion" }) {
                if (const auto it = options.find(key); it != options.end()) {
                    // The usage says 0/1; on/off is accepted too.
                    std::optional<bool> value = ParseOnOff(it->second);
                    if (!value && (it->second == "0" || it->second == "1")) {
                        value = it->second == "1";
                    }
                    if (!value) {
                        return std::string("ERR ") + key + " must be 0 or 1";
                    }
                    (std::string(key) == "drive" ? drive : rootMotion) = *value;
                }
            }

            if (!mesh.EnableCharacterAnimator(drive)) {
                return "ERR the model has no skeleton";
            }
            Renderer::Anim::CharacterAnimator& animator = *mesh.GetCharacterAnimator();
            Renderer::Anim::AnimState state;
            state.name = clip->name.empty() ? std::string("Clip") : clip->name;
            state.clip = clip;
            Renderer::Anim::AnimStateMachine& machine = animator.StateMachine();
            machine.Start(machine.AddState(state));
            machine.SetRootMotionEnabled(rootMotion);
            animator.Update(0.0f);
            return CharacterAnimatorStatus(mesh);
        }
    }

    void RegisterAnimCommands(DebugCommandRegistry& registry, ApplicationCore& app)
    {
        registry.Register("anim.bvh", "anim.bvh load <path> [at=x,y,z] [scale=0.01] [mirror=1] | play | pause | time <s> | "
                                      "speed <x> | at x,y,z | off | status | selftest  BVH clip as a stick figure overlay",
            [&app](const std::vector<std::string>& args) -> std::string {
                return RunBvhCommand(app, args);
            });

        registry.Register("anim.text", "anim.text <prompt...> [duration=5] [seed=0] | status | convert <npz>  "
                                       "Kimodo text-to-motion in WSL (async), then plays the BVH like anim.bvh",
            [&app](const std::vector<std::string>& args) -> std::string {
                return RunTextCommand(app, args);
            });

        registry.Register("anim.character", "anim.character on [model=0] [clip=<index|name>] [drive=1] [rootmotion=1] | off | status  "
                                            "drive a skinned model with Anim::CharacterAnimator (one looping state)",
            [&app](const std::vector<std::string>& args) -> std::string {
                return RunCharacterCommand(app, args);
            });

        registry.Register("anim.mm", "anim.mm selftest | bvh <path...>  motion matching: synthetic-clip self-test, or a "
                                     "database report (self-query, AABB vs brute force, search time, matcher run) on BVH files",
            [](const std::vector<std::string>& args) -> std::string {
                if (args.size() == 1 && ToLower(args[0]) == "selftest") { return Renderer::Anim::RunMotionMatchingSelfTest(); }
                if (args.size() < 2 || ToLower(args[0]) != "bvh") { return "ERR usage: anim.mm selftest | bvh <path...>"; }
                std::vector<std::string> paths;
                for (size_t i = 1; i < args.size(); ++i) { paths.push_back(ResolveRepoPath(args[i])); }
                return Renderer::Anim::RunMotionMatchingBvhReport(paths);
            });

        registry.Register("anim.selftest", "CPU animation runtime self-test (math, sampling, blend, springs, IK, state machine)",
            [](const std::vector<std::string>& args) -> std::string {
                if (!args.empty()) { return "ERR usage: anim.selftest"; }
                return Renderer::Anim::RunAnimSelfTest();
            });

        registry.Register("gameplay.selftest", "CharacterMovement / FollowCamera / CameraShake self-test",
            [](const std::vector<std::string>& args) -> std::string {
                if (!args.empty()) { return "ERR usage: gameplay.selftest"; }
                return Gameplay::RunGameplaySelfTest();
            });

        registry.Register("gameplay.capsule", "gameplay.capsule build [model=N] | spawn at=x,y,z [radius= height= slope= step= snap=] | "
                                              "move dir=x,y,z [speed=3] [seconds=1] | jump [speed=5] | status | selftest  "
                                              "capsule character controller on a CPU BVH of the static models (fixed 1/60 s steps, not drawn)",
            [&app](const std::vector<std::string>& args) -> std::string {
                return RunCapsuleCommand(app, args);
            });

        registry.Register("gameplay.xpbd", "gameplay.xpbd build [model=N] | chain at=x,y,z [count=10 length=0.2 compliance=0 radius=0.05] | "
                                           "limb at=x,y,z [count=3 length=0.4 radius=0.05 swing=45 twist=20] | "
                                           "step [seconds=1] | status | selftest  XPBD particle chain (distance constraints) or rigid "
                                           "capsule limb (joints with cone / twist limits), ground + static-model BVH collision; "
                                           "fixed 1/60 s steps, not drawn",
            [&app](const std::vector<std::string>& args) -> std::string {
                return RunXpbdCommand(app, args);
            });

        registry.Register("anim.fox", "anim.fox [seconds=4] [crossfade|inertial|both=both]  Fox locomotion state machine transition-quality report",
            [](const std::vector<std::string>& args) -> std::string {
                return RunFoxCommand(args);
            });
    }
}
