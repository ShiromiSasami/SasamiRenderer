#include "Renderer/Scene/ClusteredDecals.h"

#include "Renderer/Scene/LightCBData.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        // Depth bins are log-spaced between these view depths; nearer / farther surfaces clamp to the end bins,
        // which keeps them correct (the bins only ever over-include).
        constexpr float kBinZNear = 0.5f;
        constexpr float kBinZFar = 200.0f;
    }

    DecalFrame ComputeDecalFrame(const DecalDesc& d)
    {
        const float cy = std::cos(d.yaw), sy = std::sin(d.yaw);
        const float cp = std::cos(d.pitch), sp = std::sin(d.pitch);
        // Yaw turns X / Z around world Y; pitch then tilts the projection axis (Y) toward Z.
        const float axisZYaw[3] = { sy, 0.0f, cy };
        const float axes[3][3] = {
            { cy, 0.0f, -sy },
            { sp * axisZYaw[0], cp, sp * axisZYaw[2] },
            { cp * axisZYaw[0], -sp, cp * axisZYaw[2] },
        };

        DecalFrame f{};
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                f.decalToWorld[r * 4 + c] = axes[r][c] * d.size[r];
            }
            f.decalToWorld[r * 4 + 3] = 0.0f;
        }
        f.decalToWorld[12] = d.position[0];
        f.decalToWorld[13] = d.position[1];
        f.decalToWorld[14] = d.position[2];
        f.decalToWorld[15] = 1.0f;

        // local_i = dot(world - position, axis_i) / size_i
        for (int r = 0; r < 3; ++r) {
            const float inv = 1.0f / d.size[r];
            f.worldToDecal[r][0] = axes[r][0] * inv;
            f.worldToDecal[r][1] = axes[r][1] * inv;
            f.worldToDecal[r][2] = axes[r][2] * inv;
            f.worldToDecal[r][3] = -(axes[r][0] * d.position[0] + axes[r][1] * d.position[1] +
                                     axes[r][2] * d.position[2]) * inv;
        }
        return f;
    }

    ClusteredDecalStats WriteClusteredDecals(const std::vector<DecalDesc>* decals,
                                             const float cameraPV[16],
                                             Scene::LightCBLayout::LightCBData& cb)
    {
        using namespace Scene::LightCBLayout;
        constexpr int kTilesX = static_cast<int>(kDecalTilesX);
        constexpr int kTilesY = static_cast<int>(kDecalTilesY);
        constexpr int kBins = static_cast<int>(kDecalDepthBins);
        const float binScale = static_cast<float>(kBins) / std::log(kBinZFar / kBinZNear);

        // The caller zero-initialises cb; only the count and the masks of written decals become non-zero.
        cb.decalParams[1] = binScale;
        cb.decalParams[2] = kBinZNear;
        ClusteredDecalStats stats;
        if (decals == nullptr) {
            return stats;
        }

        uint32_t slot = 0;
        for (const DecalDesc& d : *decals) {
            if (slot >= kMaxClusteredDecals) {
                break;
            }
            const DecalFrame frame = ComputeDecalFrame(d);

            // Screen / depth bounds of the box's 8 corners (row vectors: clip = world * cameraPV).
            float minX = 1e30f, minY = 1e30f, maxX = -1e30f, maxY = -1e30f;
            float minW = 1e30f, maxW = -1e30f;
            bool crossesCamera = false;
            for (int corner = 0; corner < 8; ++corner) {
                const float local[3] = { (corner & 1) ? 0.5f : -0.5f, (corner & 2) ? 0.5f : -0.5f,
                                         (corner & 4) ? 0.5f : -0.5f };
                float world[3];
                for (int c = 0; c < 3; ++c) {
                    world[c] = local[0] * frame.decalToWorld[c] + local[1] * frame.decalToWorld[4 + c] +
                               local[2] * frame.decalToWorld[8 + c] + frame.decalToWorld[12 + c];
                }
                float clip[4];
                for (int c = 0; c < 4; ++c) {
                    clip[c] = world[0] * cameraPV[c] + world[1] * cameraPV[4 + c] + world[2] * cameraPV[8 + c] +
                              cameraPV[12 + c];
                }
                minW = (std::min)(minW, clip[3]);
                maxW = (std::max)(maxW, clip[3]);
                if (clip[3] <= 1e-4f) {
                    crossesCamera = true;
                    continue;
                }
                const float ndcX = clip[0] / clip[3], ndcY = clip[1] / clip[3];
                minX = (std::min)(minX, ndcX);
                maxX = (std::max)(maxX, ndcX);
                minY = (std::min)(minY, ndcY);
                maxY = (std::max)(maxY, ndcY);
            }
            if (maxW <= 1e-4f) {
                continue; // wholly behind the camera
            }
            if (crossesCamera) {
                // A corner behind the eye makes the projected rectangle meaningless; take the whole screen.
                minX = minY = -1.0f;
                maxX = maxY = 1.0f;
                minW = kBinZNear;
            }
            if (maxX < -1.0f || minX > 1.0f || maxY < -1.0f || minY > 1.0f) {
                continue; // off screen
            }

            // Slight padding so a surface exactly on a tile / bin edge cannot round into a neighbour that is not marked.
            // NDC is clamped to the screen before the int cast: a huge box's corners can project far outside int range.
            constexpr float kPad = 1e-3f;
            const auto tileX = [&](float ndc) {
                ndc = std::clamp(ndc, -1.0f, 1.0f);
                return std::clamp(static_cast<int>(std::floor((ndc * 0.5f + 0.5f) * kTilesX)), 0, kTilesX - 1);
            };
            const auto tileY = [&](float ndc) { // NDC +y up, tiles counted downward like SV_Position
                ndc = std::clamp(ndc, -1.0f, 1.0f);
                return std::clamp(static_cast<int>(std::floor((0.5f - 0.5f * ndc) * kTilesY)), 0, kTilesY - 1);
            };
            const auto bin = [&](float w) {
                const float b = std::floor(std::log((std::max)(w, 1e-4f) / kBinZNear) * binScale);
                return std::clamp(static_cast<int>(b), 0, kBins - 1);
            };
            const int tx0 = tileX(minX - kPad), tx1 = tileX(maxX + kPad);
            const int ty0 = tileY(maxY + kPad), ty1 = tileY(minY - kPad);
            const int b0 = bin(minW * 0.99f), b1 = bin(maxW * 1.01f);

            const uint32_t bit = 1u << slot;
            for (int ty = ty0; ty <= ty1; ++ty) {
                for (int tx = tx0; tx <= tx1; ++tx) {
                    cb.decalTileMask[ty * kTilesX + tx] |= bit;
                }
            }
            for (int b = b0; b <= b1; ++b) {
                cb.decalBinMask[b] |= bit;
            }

            float (*rows)[4] = &cb.decalRows[slot * kDecalRowsPerDecal];
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 4; ++c) {
                    rows[r][c] = frame.worldToDecal[r][c];
                }
            }
            rows[3][0] = d.color[0];
            rows[3][1] = d.color[1];
            rows[3][2] = d.color[2];
            rows[3][3] = d.opacity;
            rows[4][0] = d.roughness;
            rows[4][1] = d.metallic;
            rows[4][2] = d.normalStrength;
            rows[4][3] = static_cast<float>(d.shape);

            stats.tiles += static_cast<uint32_t>((tx1 - tx0 + 1) * (ty1 - ty0 + 1));
            stats.bins += static_cast<uint32_t>(b1 - b0 + 1);
            ++slot;
        }
        stats.decals = slot;
        cb.decalParams[0] = static_cast<float>(slot);
        return stats;
    }
}
