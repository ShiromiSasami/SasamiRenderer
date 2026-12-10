#include "Renderer/Animation/BvhLoader.h"

#include "Renderer/Animation/ClipSampler.h"
#include "Renderer/Animation/PoseModelSpace.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <vector>

namespace SasamiEngine::inline Renderer::Anim
{
    namespace
    {
        constexpr float DEG_TO_RAD = 3.14159265358979323846f / 180.0f;

        enum class Channel : uint8_t { PosX, PosY, PosZ, RotX, RotY, RotZ };

        struct ParsedJoint
        {
            std::string name;
            int parent = -1;
            float offset[3] = {};
            std::vector<Channel> channels;
        };

        class TokenReader
        {
        public:
            explicit TokenReader(std::string_view text) : m_text(text) {}

            bool Next(std::string_view& out)
            {
                while (m_pos < m_text.size() && IsSpace(m_text[m_pos])) {
                    ++m_pos;
                }
                if (m_pos >= m_text.size()) {
                    return false;
                }
                const size_t start = m_pos;
                while (m_pos < m_text.size() && !IsSpace(m_text[m_pos])) {
                    ++m_pos;
                }
                out = m_text.substr(start, m_pos - start);
                return true;
            }

            bool NextFloat(float& out)
            {
                std::string_view token;
                if (!Next(token)) {
                    return false;
                }
                // std::from_chars<float> needs a newer toolset than some configs use; strtof on a copy is fine here.
                char buffer[64];
                if (token.size() >= sizeof(buffer)) {
                    return false;
                }
                std::memcpy(buffer, token.data(), token.size());
                buffer[token.size()] = '\0';
                char* end = nullptr;
                out = std::strtof(buffer, &end);
                return end == buffer + token.size() && std::isfinite(out);
            }

            bool Expect(std::string_view word)
            {
                std::string_view token;
                return Next(token) && token == word;
            }

        private:
            static bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

            std::string_view m_text;
            size_t m_pos = 0;
        };

        bool ParseChannelName(std::string_view name, Channel& out)
        {
            if (name == "Xposition") { out = Channel::PosX; return true; }
            if (name == "Yposition") { out = Channel::PosY; return true; }
            if (name == "Zposition") { out = Channel::PosZ; return true; }
            if (name == "Xrotation") { out = Channel::RotX; return true; }
            if (name == "Yrotation") { out = Channel::RotY; return true; }
            if (name == "Zrotation") { out = Channel::RotZ; return true; }
            return false;
        }

        // Body of a ROOT/JOINT after its name: "{ OFFSET x y z CHANNELS n ... children }".
        bool ParseJointBody(TokenReader& reader, int parent, std::string name, std::vector<ParsedJoint>& joints,
                            std::string& error)
        {
            if (!reader.Expect("{")) {
                error = "expected '{' after joint " + name;
                return false;
            }
            const int index = static_cast<int>(joints.size());
            if (index >= static_cast<int>(Skeleton::kMaxBones)) {
                error = "more than " + std::to_string(Skeleton::kMaxBones) + " joints";
                return false;
            }
            joints.push_back({});
            joints.back().name = std::move(name);
            joints.back().parent = parent;

            std::string_view token;
            while (reader.Next(token)) {
                if (token == "}") {
                    return true;
                }
                if (token == "OFFSET") {
                    for (float& v : joints[static_cast<size_t>(index)].offset) {
                        if (!reader.NextFloat(v)) {
                            error = "bad OFFSET in " + joints[static_cast<size_t>(index)].name;
                            return false;
                        }
                    }
                } else if (token == "CHANNELS") {
                    float countValue = 0.0f;
                    if (!reader.NextFloat(countValue) || countValue < 0.0f || countValue > 6.0f) {
                        error = "bad CHANNELS count in " + joints[static_cast<size_t>(index)].name;
                        return false;
                    }
                    const int count = static_cast<int>(countValue);
                    for (int c = 0; c < count; ++c) {
                        Channel channel{};
                        if (!reader.Next(token) || !ParseChannelName(token, channel)) {
                            error = "unknown channel in " + joints[static_cast<size_t>(index)].name;
                            return false;
                        }
                        joints[static_cast<size_t>(index)].channels.push_back(channel);
                    }
                } else if (token == "JOINT") {
                    std::string_view childName;
                    if (!reader.Next(childName)) {
                        error = "JOINT without a name";
                        return false;
                    }
                    if (!ParseJointBody(reader, index, std::string(childName), joints, error)) {
                        return false;
                    }
                } else if (token == "End") {
                    // "End Site { OFFSET x y z }": a leaf marker, not a bone.
                    if (!reader.Expect("Site") || !reader.Expect("{")) {
                        error = "bad End Site in " + joints[static_cast<size_t>(index)].name;
                        return false;
                    }
                    while (reader.Next(token) && token != "}") {
                    }
                } else {
                    error = "unexpected token '" + std::string(token) + "' in " + joints[static_cast<size_t>(index)].name;
                    return false;
                }
            }
            error = "unterminated joint " + joints[static_cast<size_t>(index)].name;
            return false;
        }

        Vec3 ConvertPosition(const float p[3], const BvhImportSettings& settings)
        {
            Vec3 v{ p[0] * settings.unitScale, p[1] * settings.unitScale, p[2] * settings.unitScale };
            if (settings.mirrorX) {
                v.x = -v.x;
            }
            return v;
        }

        Quat ConvertRotation(const Quat& q, const BvhImportSettings& settings)
        {
            // Reflection S = diag(-1, 1, 1): S R S keeps the x axis of rotation and flips the angle sense of y/z.
            return settings.mirrorX ? Quat{ q.x, -q.y, -q.z, q.w } : q;
        }
    }

    bool ParseBvh(std::string_view text, const BvhImportSettings& settings, BvhClip& out, std::string& error)
    {
        out = BvhClip{};
        TokenReader reader(text);
        if (!reader.Expect("HIERARCHY")) {
            error = "missing HIERARCHY";
            return false;
        }

        std::vector<ParsedJoint> joints;
        std::string_view token;
        while (true) {
            if (!reader.Next(token)) {
                error = "missing MOTION";
                return false;
            }
            if (token == "MOTION") {
                break;
            }
            if (token != "ROOT") {
                error = "expected ROOT or MOTION, got '" + std::string(token) + "'";
                return false;
            }
            std::string_view rootName;
            if (!reader.Next(rootName)) {
                error = "ROOT without a name";
                return false;
            }
            if (!ParseJointBody(reader, -1, std::string(rootName), joints, error)) {
                return false;
            }
        }
        if (joints.empty()) {
            error = "no joints";
            return false;
        }

        float frameCountValue = 0.0f;
        float frameTime = 0.0f;
        if (!reader.Expect("Frames:") || !reader.NextFloat(frameCountValue) || frameCountValue < 1.0f) {
            error = "bad Frames:";
            return false;
        }
        if (!reader.Expect("Frame") || !reader.Expect("Time:") || !reader.NextFloat(frameTime) || frameTime <= 0.0f) {
            error = "bad Frame Time:";
            return false;
        }
        const uint32_t frameCount = static_cast<uint32_t>(frameCountValue);

        uint32_t channelCount = 0;
        for (const ParsedJoint& joint : joints) {
            channelCount += static_cast<uint32_t>(joint.channels.size());
        }

        Skeleton& skeleton = out.skeleton;
        skeleton.boneCount = static_cast<uint32_t>(joints.size());
        for (uint32_t i = 0; i < skeleton.boneCount; ++i) {
            const ParsedJoint& joint = joints[i];
            skeleton.parentIndex[i] = joint.parent;
            const size_t nameLength = (std::min)(joint.name.size(), sizeof(skeleton.boneName[i]) - 1);
            std::memcpy(skeleton.boneName[i], joint.name.data(), nameLength);
            skeleton.boneName[i][nameLength] = '\0';
            const Vec3 t = ConvertPosition(joint.offset, settings);
            skeleton.bindLocalT[i][0] = t.x;
            skeleton.bindLocalT[i][1] = t.y;
            skeleton.bindLocalT[i][2] = t.z;
            skeleton.bindLocalR[i][0] = 0.0f;
            skeleton.bindLocalR[i][1] = 0.0f;
            skeleton.bindLocalR[i][2] = 0.0f;
            skeleton.bindLocalR[i][3] = 1.0f;
            skeleton.bindLocalS[i][0] = 1.0f;
            skeleton.bindLocalS[i][1] = 1.0f;
            skeleton.bindLocalS[i][2] = 1.0f;
        }
        {
            ModelPose bindModel;
            LocalToModel(skeleton, MakeBindPose(skeleton), bindModel);
            for (uint32_t i = 0; i < skeleton.boneCount; ++i) {
                const Mat4 inverse = Mat4InverseAffine(bindModel[i]);
                std::memcpy(skeleton.inverseBindPose[i], inverse.m, sizeof(skeleton.inverseBindPose[i]));
            }
        }

        SkeletonAnimation& animation = out.animation;
        animation.boneTracks.resize(joints.size());
        for (size_t i = 0; i < joints.size(); ++i) {
            bool hasPosition = false;
            bool hasRotation = false;
            for (const Channel c : joints[i].channels) {
                hasPosition = hasPosition || c == Channel::PosX || c == Channel::PosY || c == Channel::PosZ;
                hasRotation = hasRotation || c == Channel::RotX || c == Channel::RotY || c == Channel::RotZ;
            }
            if (hasPosition) {
                animation.boneTracks[i].translation.reserve(frameCount);
            }
            if (hasRotation) {
                animation.boneTracks[i].rotation.reserve(frameCount);
            }
        }

        for (uint32_t frame = 0; frame < frameCount; ++frame) {
            const float time = static_cast<float>(frame) * frameTime;
            for (size_t i = 0; i < joints.size(); ++i) {
                const ParsedJoint& joint = joints[i];
                if (joint.channels.empty()) {
                    continue;
                }
                // Position channels start from OFFSET only for the axes they do not drive.
                float position[3] = { joint.offset[0], joint.offset[1], joint.offset[2] };
                Quat rotation{ 0.0f, 0.0f, 0.0f, 1.0f };
                bool hasPosition = false;
                bool hasRotation = false;
                for (const Channel c : joint.channels) {
                    float value = 0.0f;
                    if (!reader.NextFloat(value)) {
                        error = "MOTION ends early at frame " + std::to_string(frame) + " (expected " +
                            std::to_string(frameCount) + " frames of " + std::to_string(channelCount) + " values)";
                        return false;
                    }
                    switch (c) {
                    case Channel::PosX: position[0] = value; hasPosition = true; break;
                    case Channel::PosY: position[1] = value; hasPosition = true; break;
                    case Channel::PosZ: position[2] = value; hasPosition = true; break;
                    case Channel::RotX:
                        rotation = QuatMul(rotation, QuatFromAxisAngle({ 1.0f, 0.0f, 0.0f }, value * DEG_TO_RAD));
                        hasRotation = true;
                        break;
                    case Channel::RotY:
                        rotation = QuatMul(rotation, QuatFromAxisAngle({ 0.0f, 1.0f, 0.0f }, value * DEG_TO_RAD));
                        hasRotation = true;
                        break;
                    case Channel::RotZ:
                        rotation = QuatMul(rotation, QuatFromAxisAngle({ 0.0f, 0.0f, 1.0f }, value * DEG_TO_RAD));
                        hasRotation = true;
                        break;
                    }
                }
                BoneTrack& track = animation.boneTracks[i];
                if (hasPosition) {
                    const Vec3 t = ConvertPosition(position, settings);
                    track.translation.push_back({ time, { t.x, t.y, t.z, 0.0f } });
                }
                if (hasRotation) {
                    const Quat q = ConvertRotation(QuatNormalize(rotation), settings);
                    track.rotation.push_back({ time, { q.x, q.y, q.z, q.w } });
                }
            }
        }

        out.frameCount = frameCount;
        out.frameTime = frameTime;
        out.channelCount = channelCount;
        animation.durationSec = static_cast<float>(frameCount - 1) * frameTime;
        return true;
    }

    bool LoadBvhFile(const std::string& path, const BvhImportSettings& settings, BvhClip& out, std::string& error)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file) {
            error = "cannot open " + path;
            return false;
        }
        std::ostringstream buffer;
        buffer << file.rdbuf();
        const std::string text = buffer.str();
        return ParseBvh(text, settings, out, error);
    }

    namespace
    {
        // A(root: 6 channels) -> B(+10 y, Zrotation Xrotation) -> C(+10 y, no channels) -> End Site.
        // Frame 0: A at (1,2,3), B z=90 x=90. Frame 1: A at (1,2,3) z=90, B unrotated.
        constexpr const char* SELFTEST_BVH =
            "HIERARCHY\n"
            "ROOT A\n{\n  OFFSET 0 50 0\n  CHANNELS 6 Xposition Yposition Zposition Zrotation Yrotation Xrotation\n"
            "  JOINT B\n  {\n    OFFSET 0 10 0\n    CHANNELS 2 Zrotation Xrotation\n"
            "    JOINT C\n    {\n      OFFSET 0 10 0\n      CHANNELS 0\n"
            "      End Site\n      {\n        OFFSET 0 5 0\n      }\n    }\n  }\n}\n"
            "MOTION\nFrames: 2\nFrame Time: 0.5\n"
            "1 2 3 0 0 0 90 90\n"
            "1 2 3 90 0 0 0 0\n";

        bool Near(const Vec3& a, const Vec3& b, float tolerance)
        {
            return std::abs(a.x - b.x) <= tolerance && std::abs(a.y - b.y) <= tolerance && std::abs(a.z - b.z) <= tolerance;
        }

        ModelPose PoseAt(const BvhClip& clip, float time)
        {
            LocalPose local = MakeBindPose(clip.skeleton);
            SampleClip(clip.animation, time, local);
            ModelPose model;
            LocalToModel(clip.skeleton, local, model);
            return model;
        }
    }

    std::string RunBvhSelfTest()
    {
        int checks = 0;
        std::ostringstream fail;
        auto check = [&](bool ok, const char* what) {
            ++checks;
            if (!ok && fail.tellp() == 0) {
                fail << what;
            }
        };

        BvhImportSettings raw;
        raw.unitScale = 1.0f;
        raw.mirrorX = false;
        BvhClip clip;
        std::string error;
        const bool parsed = ParseBvh(SELFTEST_BVH, raw, clip, error);
        check(parsed, "parse");
        if (parsed) {
            check(clip.skeleton.boneCount == 3, "boneCount (End Site must not be a bone)");
            check(clip.frameCount == 2 && clip.channelCount == 8, "frames/channels");
            check(std::abs(clip.animation.durationSec - 0.5f) < 1e-6f, "duration = (frames-1)*frameTime");
            check(clip.skeleton.parentIndex[0] == -1 && clip.skeleton.parentIndex[1] == 0 && clip.skeleton.parentIndex[2] == 1,
                  "parents");
            check(clip.animation.boneTracks[2].rotation.empty() && clip.animation.boneTracks[2].translation.empty(),
                  "no tracks for a joint without channels");

            // Bind pose keeps OFFSETs: C at (0, 70, 0) before the root channels apply.
            ModelPose bind;
            LocalToModel(clip.skeleton, MakeBindPose(clip.skeleton), bind);
            check(Near(Mat4Translation(bind[2]), { 0.0f, 70.0f, 0.0f }, 1e-4f), "bind pose offsets");
            const Vec3 bindBack = Mat4TransformPoint(Mat4FromColumnMajor(clip.skeleton.inverseBindPose[2]), Mat4Translation(bind[2]));
            check(Near(bindBack, { 0.0f, 0.0f, 0.0f }, 1e-4f), "inverse bind pose");

            // Frame 0: position channels replace OFFSET; B = Rz(90) Rx(90) (listed order) sends +y to +z.
            const ModelPose f0 = PoseAt(clip, 0.0f);
            check(Near(Mat4Translation(f0[0]), { 1.0f, 2.0f, 3.0f }, 1e-4f), "root position channels replace OFFSET");
            check(Near(Mat4Translation(f0[1]), { 1.0f, 12.0f, 3.0f }, 1e-4f), "child offset");
            check(Near(Mat4Translation(f0[2]), { 1.0f, 12.0f, 13.0f }, 1e-4f), "rotation order Z then X (R = Rz Rx)");

            // Frame 1: root Rz(90) sends +y to -x.
            const ModelPose f1 = PoseAt(clip, 0.5f);
            check(Near(Mat4Translation(f1[1]), { -9.0f, 2.0f, 3.0f }, 1e-4f), "root rotation");
            check(Near(Mat4Translation(f1[2]), { -19.0f, 2.0f, 3.0f }, 1e-4f), "root rotation chain");

            // Mirrored and scaled import is the mirror image of the raw one, joint by joint and frame by frame.
            BvhImportSettings mirrored;
            mirrored.unitScale = 0.01f;
            mirrored.mirrorX = true;
            BvhClip mirrorClip;
            const bool parsedMirror = ParseBvh(SELFTEST_BVH, mirrored, mirrorClip, error);
            check(parsedMirror, "parse mirrored");
            if (parsedMirror) {
                bool same = true;
                for (const float time : { 0.0f, 0.25f, 0.5f }) {
                    const ModelPose a = PoseAt(clip, time);
                    const ModelPose b = PoseAt(mirrorClip, time);
                    for (size_t i = 0; i < a.size(); ++i) {
                        const Vec3 pa = Mat4Translation(a[i]);
                        same = same && Near({ -pa.x * 0.01f, pa.y * 0.01f, pa.z * 0.01f }, Mat4Translation(b[i]), 1e-5f);
                    }
                }
                check(same, "mirrorX + unitScale = reflected raw pose");
            }
        }

        BvhClip broken;
        std::string brokenError;
        check(!ParseBvh("HIERARCHY\nROOT A\n{\n OFFSET 0 0 0\n CHANNELS 3 Xposition Yposition Zposition\n}\n"
                        "MOTION\nFrames: 2\nFrame Time: 0.1\n0 0 0\n", raw, broken, brokenError),
              "short MOTION must fail");
        check(!ParseBvh("HIERARCHY\nROOT A\n{\n OFFSET 0 0 0\n CHANNELS 1 Wrotation\n}\nMOTION\nFrames: 1\nFrame Time: 0.1\n0\n",
                        raw, broken, brokenError),
              "unknown channel must fail");

        std::ostringstream out;
        if (fail.tellp() == 0) {
            out << "OK bvh selftest checks=" << checks;
        } else {
            out << "ERR bvh selftest checks=" << checks << " first failure: " << fail.str();
            if (!error.empty()) {
                out << " (" << error << ")";
            }
        }
        return out.str();
    }
}
