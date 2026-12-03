#pragma once
#include "Renderer/Structures/Skeleton.h"
#include "Renderer/Structures/SkeletonAnimation.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace SasamiEngine::Renderer::Anim
{
    struct BvhImportSettings
    {
        // BVH offsets/positions are multiplied by this (Kimodo / BONES-SEED write centimetres).
        float unitScale = 0.01f;
        // Kimodo is right-handed Y-up (+Z forward, +X = the character's left); the engine is left-handed.
        // Mirroring X keeps the character's left on its left: p.x = -p.x, q = (x, -y, -z, w).
        bool mirrorX = true;
    };

    struct BvhClip
    {
        Skeleton skeleton{};            // bind pose = OFFSETs with identity rotations
        SkeletonAnimation animation;    // one key per frame on every channel the file drives
        uint32_t frameCount = 0;
        float frameTime = 0.0f;         // seconds
        uint32_t channelCount = 0;
    };

    // Plain-text BVH (Lander 1998 / Biovision). Rotation channels compose in the listed order,
    // q = q(c0) * q(c1) * q(c2) (column vectors: R = R0 R1 R2), angles in degrees.
    // A joint with position channels takes them as its local translation (they replace OFFSET,
    // as in Kimodo's exporter, where the Hips channels hold the root position). "End Site" blocks are
    // skipped (no bone). Fails on more than Skeleton::kMaxBones joints or a malformed file.
    bool ParseBvh(std::string_view text, const BvhImportSettings& settings, BvhClip& out, std::string& error);
    bool LoadBvhFile(const std::string& path, const BvhImportSettings& settings, BvhClip& out, std::string& error);

    // Parser checks on inline files (rotation order, position channels, mirroring, End Site, errors).
    std::string RunBvhSelfTest();
}

namespace SasamiEngine { using namespace Renderer; }
