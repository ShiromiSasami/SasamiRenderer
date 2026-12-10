// LightSystemShadow.cpp
// Shadow pass context building and execution.
// =============================================================================
// LightSystem.cpp
// ライトデータの管理と GPU バッファへのアップロード実装。
//
// 【データフロー】
//   CPU (m_pointLights etc.)
//     → EnsureLightBuffers() でアップロードバッファを確保・拡張
//     → UpdateFrameLighting() でライトデータを書き込み
//     → ExecuteShadowPass() でシャドウマップを描画
//     → DeferredLightingRenderPass が SRV を参照してライティングを実行
// =============================================================================

#include "Renderer/Scene/LightSystem.h"
#include "Renderer/Scene/ShadowMapManager.h"
#include "Renderer/Culling/Frustum.h"
#include "Renderer/Profiling/GpuTimestampProfiler.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>

import Sasami.Common;
#include "Renderer/Scene/LightCBData.h"
#include "Renderer/Utilities/ResourceUploadUtility.h"
#include "d3dx12.h"

namespace
{
    // PSSM practical-split weight between the logarithmic and power splits (Zhang 2006).
    constexpr float kCascadeLogSplitLambda = 0.5f;

    // =========================================================================
    // GPU 転送用ライト構造体
    // シェーダー側の StructuredBuffer レイアウトと一致する必要がある。
    // RayTracing.hlsl の PointLightData / SpotLightData と対応。
    // =========================================================================

    // ポイントライト GPU レイアウト（48 バイト）
    // PBR_LightTypes.hlsli の PointLight と一致させること。
    struct PointLightGPU
    {
        float posRange[4];       // xyz: ワールド座標, w: 有効半径
        float colorIntensity[4]; // rgb: 色（線形）, w: 強度スカラー
        float params[4];         // x: shadowIndex（負値 = 影なし）, y: 球光源の半径（0 = 点）, zw: 未使用
    };

    // スポットライト GPU レイアウト（64 バイト）
    struct SpotLightGPU
    {
        float posRange[4];       // xyz: ワールド座標, w: 有効半径
        float dirCosInner[4];    // xyz: 照射方向（正規化）, w: コーン内角のコサイン値
        float colorIntensity[4]; // rgb: 色（線形）, w: 強度スカラー
        float params[4];         // x: コーン外角のコサイン値, y: shadowIndex（負値 = 影なし）, z: 球光源の半径（0 = 点）, w: 未使用
    };

    // 面光源 GPU レイアウト（64 バイト）。PBR_LightTypes.hlsli の AreaLight と一致させること。
    struct AreaLightGPU
    {
        float centerShape[4];    // xyz: 中心, w: 0 片面長方形 / 1 両面長方形 / 2 筒
        float axisX[4];          // xyz: 長方形の半幅ベクトル（筒は半長の軸）, w: 筒の半径
        float axisY[4];          // xyz: 長方形の半高ベクトル（cross(axisX, axisY) が発光側）, w: 未使用
        float colorIntensity[4]; // rgb: 色（線形）, w: 放射輝度のスケール
    };
    static_assert(sizeof(AreaLightGPU) == 64, "AreaLightGPU must match the 64-byte buffer stride");

    using SasamiEngine::Common::Math::Dot3;
    using SasamiEngine::Common::Math::TransformPoint;
    using SasamiEngine::Common::Math::RoundToMultiple;
    using SasamiEngine::Common::Math::Clamp01;
    using SasamiEngine::Common::Math::Lerp3;
}


namespace SasamiEngine::inline Renderer::Scene
{
    namespace
    {
        // Shadow maps are created through the RHI as ShaderResource, which D3D12 sees as
        // NON_PIXEL|PIXEL (0xC0) -- the compute-driven cluster path reads them from a compute
        // shader as well as the pixel stage. Barriers that named only PIXEL (0x80) therefore
        // disagreed with the real state and the debug layer reported id=527 on every frame
        // (36 of the 51 baseline occurrences came from the two shadow maps alone).
        //
        // Do NOT apply this blanket-style to every PIXEL_SHADER_RESOURCE in the renderer: three
        // screen-sized textures really are created at 0x80 (plain SRVs, no render-target or
        // depth-stencil flag) and their barriers are already correct. An earlier attempt to change
        // the graph's read state globally made the count worse for exactly that reason.
        constexpr D3D12_RESOURCE_STATES kShadowReadState =
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        // Chooses which local lights get a spot / point shadow (task 20260825-todo189) and how large a tile
        // of the local shadow atlas each one gets (task 20261204-local-shadow-atlas).
        //
        // Survey (engine manuals, checked 2026-12-04): Godot's positional shadow atlas is split into
        // quadrants of subdivided cells; the full-size cell is for a light covering the screen and
        // smaller cells go to lights farther away and smaller on screen, moving down a size when a
        // quadrant fills (docs.godotengine.org, "3D lights and shadows"). Unity HDRP renders shadow
        // maps into a fixed atlas, caps them with "Max Shadows on Screen" and can rescale maps that
        // do not fit (HDRP manual, "Shadows in HDRP"). Both hand a fixed budget to the lights that
        // matter on screen. Taking the first N lights in list order here instead let an off-screen
        // or zero-intensity light hold a slot while a light in view went unshadowed and shone
        // through walls and floors.
        //
        // Chosen for this renderer's size (a handful to tens of local lights): reject lights with no
        // brightness or whose bounds are outside the camera frustum (the influence sphere of a point
        // light, the bounding sphere of a spot's cone so a spot behind the camera facing away is out),
        // then rank by brightness x coverage, coverage = (radius / distance)^2 of those bounds (1 with
        // the camera inside), x kKeepShadowBonus for a light that had a shadow last frame so two lights
        // of nearly equal score do not swap at the cut every frame. A sort over tens of lights costs
        // nothing next to one shadow pass. Not done yet: refresh-rate control (caching) for static
        // lights, and the native DX11 / Vulkan / OpenGL backends, which have no local shadows at all.
        constexpr float kKeepShadowBonus = 1.25f;

        struct LocalShadowCandidate
        {
            uint32_t light = 0;
            float score = 0.0f;
            float screenRatio = 1.0f;   // bounds radius / distance, 1 with the camera inside
        };

        void LocalShadowBounds(const RenderPointLight& light, float outCenter[3], float& outRadius)
        {
            std::memcpy(outCenter, light.pos, sizeof(light.pos));
            outRadius = light.range;
        }

        void LocalShadowBounds(const RenderSpotLight& light, float outCenter[3], float& outRadius)
        {
            float dir[3] = {};
            Math::DirectionFromYawPitch(light.yaw, light.pitch, dir);
            LocalShadowAtlas::SpotBoundingSphere(light.pos, dir, light.range, light.outerAngle, outCenter, outRadius);
        }

        template <typename Light>
        void RankLocalShadowLights(const std::vector<Light>& lights,
                                   bool inOrder,
                                   const float cameraPos[3],
                                   const Culling::FrustumPlanes& frustum,
                                   const std::vector<int>& previousSlotOfLight,
                                   std::vector<LocalShadowCandidate>& out)
        {
            out.clear();
            for (size_t i = 0; i < lights.size(); ++i) {
                const Light& light = lights[i];
                float center[3] = {};
                float radius = 0.0f;
                LocalShadowBounds(light, center, radius);
                const float offset[3] = { center[0] - cameraPos[0], center[1] - cameraPos[1], center[2] - cameraPos[2] };
                const float distanceSq = Dot3(offset, offset);
                const float radiusSq = radius * radius;
                const float ratio = (distanceSq > radiusSq) ? radius / std::sqrt(distanceSq) : 1.0f;
                if (inOrder) {
                    out.push_back({ static_cast<uint32_t>(i), 0.0f, ratio });
                    continue;
                }
                const float brightness =
                    light.intensity * (std::max)(light.color[0], (std::max)(light.color[1], light.color[2]));
                // Written as !(x > 0) so a NaN brightness or range is rejected too.
                if (!(brightness > 0.0f) || !(light.range > 0.0f) || !(radius > 0.0f)) {
                    continue;
                }
                const float boundsMin[3] = { center[0] - radius, center[1] - radius, center[2] - radius };
                const float boundsMax[3] = { center[0] + radius, center[1] + radius, center[2] + radius };
                if (!Culling::IsAabbVisible(frustum, boundsMin, boundsMax)) {
                    continue;
                }
                float score = brightness * ratio * ratio;
                if (i < previousSlotOfLight.size() && previousSlotOfLight[i] >= 0) {
                    score *= kKeepShadowBonus;
                }
                // inf x 0 gives NaN, which would break the strict weak ordering of the sort.
                if (score != score) {
                    continue;
                }
                out.push_back({ static_cast<uint32_t>(i), score, ratio });
            }
            if (!inOrder) {
                // Stable so equal scores keep list order and the choice does not flicker.
                std::stable_sort(out.begin(), out.end(),
                                 [](const LocalShadowCandidate& a, const LocalShadowCandidate& b) { return a.score > b.score; });
            }
        }
    }

    void LightSystem::PlanLocalShadows(const float cameraPos[3], const float cameraPV[16])
    {
        const bool inOrder = (m_localShadowSlotMode == LocalShadowSlotMode::InOrder);
        const size_t spotCap = m_localShadowAtlasEnabled ? LightCBLayout::kMaxSpotShadows : LightCBLayout::kLegacySpotShadows;
        const size_t pointCap = m_localShadowAtlasEnabled ? LightCBLayout::kMaxPointShadows : LightCBLayout::kLegacyPointShadows;

        const Culling::FrustumPlanes frustum = Culling::ExtractFrustumPlanes(cameraPV);
        std::vector<LocalShadowCandidate> spots;
        std::vector<LocalShadowCandidate> points;
        RankLocalShadowLights(m_spotLights, inOrder, cameraPos, frustum, m_spotShadowSlotOfLight, spots);
        RankLocalShadowLights(m_pointLights, inOrder, cameraPos, frustum, m_pointShadowSlotOfLight, points);

        LocalShadowAtlasStats stats{};
        stats.spotCandidates = static_cast<uint32_t>(spots.size());
        stats.pointCandidates = static_cast<uint32_t>(points.size());
        stats.overCap = static_cast<uint32_t>((spots.size() > spotCap ? spots.size() - spotCap : 0u) +
                                              (points.size() > pointCap ? points.size() - pointCap : 0u));
        spots.resize((std::min)(spots.size(), spotCap));
        points.resize((std::min)(points.size(), pointCap));

        // One priority order over both kinds, so a full atlas drops the least important light of either.
        struct Entry
        {
            bool point;
            uint32_t rank;
            float score;
        };
        std::vector<Entry> entries;
        entries.reserve(spots.size() + points.size());
        for (size_t i = 0; i < spots.size(); ++i) {
            entries.push_back({ false, static_cast<uint32_t>(i), spots[i].score });
        }
        for (size_t i = 0; i < points.size(); ++i) {
            entries.push_back({ true, static_cast<uint32_t>(i), points[i].score });
        }
        std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.score > b.score; });

        std::vector<uint32_t> spotDesired(m_spotLights.size(), 0u);
        std::vector<uint32_t> pointDesired(m_pointLights.size(), 0u);
        std::vector<LocalShadowAtlas::Request> requests;
        requests.reserve(entries.size());
        for (const Entry& e : entries) {
            const LocalShadowCandidate& c = e.point ? points[e.rank] : spots[e.rank];
            const std::vector<uint32_t>& previous = e.point ? m_pointShadowDesiredTile : m_spotShadowDesiredTile;
            const uint32_t previousTile = (c.light < previous.size()) ? previous[c.light] : 0u;
            const uint32_t tile = m_localShadowAtlasEnabled
                ? LocalShadowAtlas::DesiredTileSize(c.screenRatio, previousTile)
                : LocalShadowAtlas::kMaxTileSize;
            (e.point ? pointDesired : spotDesired)[c.light] = tile;
            requests.push_back({ tile, e.point });
        }
        std::vector<LocalShadowAtlas::Placement> placements;
        LocalShadowAtlas::PackResult packed{};
        if (m_shadowMapManager.IsLocalShadowAtlasFailed()) {
            // No atlas to draw into (creation failed and is not retried): give no light a shadow flag, so the
            // lighting never compares against the null SRV. Counted as dropped and logged below.
            placements.assign(entries.size(), LocalShadowAtlas::Placement{});
        } else {
            packed = LocalShadowAtlas::Pack(LocalShadowAtlas::kAtlasSize, LocalShadowAtlas::kMinTileSize, requests, placements);
        }

        m_spotShadowLights.clear();
        m_pointShadowLights.clear();
        m_spotShadowTiles.clear();
        m_pointShadowTiles.clear();
        m_spotShadowSlotOfLight.assign(m_spotLights.size(), -1);
        m_pointShadowSlotOfLight.assign(m_pointLights.size(), -1);
        for (size_t k = 0; k < entries.size(); ++k) {
            const LocalShadowAtlas::Placement& placement = placements[k];
            if (placement.tileSize == 0u) {
                continue;
            }
            const Entry& e = entries[k];
            const uint32_t light = (e.point ? points[e.rank] : spots[e.rank]).light;
            std::vector<uint32_t>& slotLights = e.point ? m_pointShadowLights : m_spotShadowLights;
            (e.point ? m_pointShadowSlotOfLight : m_spotShadowSlotOfLight)[light] = static_cast<int>(slotLights.size());
            slotLights.push_back(light);
            (e.point ? m_pointShadowTiles : m_spotShadowTiles).push_back(placement);
            stats.minTile = (stats.minTile == 0u) ? placement.tileSize : (std::min)(stats.minTile, placement.tileSize);
            stats.maxTile = (std::max)(stats.maxTile, placement.tileSize);
        }
        m_spotShadowDesiredTile = std::move(spotDesired);
        m_pointShadowDesiredTile = std::move(pointDesired);

        stats.spotShadowed = static_cast<uint32_t>(m_spotShadowLights.size());
        stats.pointShadowed = static_cast<uint32_t>(m_pointShadowLights.size());
        stats.dropped = static_cast<uint32_t>(entries.size() - packed.placed);
        stats.shrinkSteps = packed.shrinkSteps;
        m_localShadowAtlasStats = stats;

        // A light in view without a shadow is reported once per change, never silently.
        const uint32_t shadowless = stats.overCap + stats.dropped;
        if (shadowless != m_loggedShadowlessLights) {
            char line[256];
            std::snprintf(line, sizeof(line),
                          "[LocalShadow] %u light(s) in view without a shadow: %u over the cap (%zu spots / %zu points), "
                          "%u not fitting the %u px atlas at %u px tiles\n",
                          shadowless, stats.overCap, spotCap, pointCap, stats.dropped,
                          LocalShadowAtlas::kAtlasSize, LocalShadowAtlas::kMinTileSize);
            DebugLog(line);
            m_loggedShadowlessLights = shadowless;
        }
    }

    size_t LightSystem::GetLocalShadowViewBudget() const
    {
        const size_t spotCap = m_localShadowAtlasEnabled ? LightCBLayout::kMaxSpotShadows : LightCBLayout::kLegacySpotShadows;
        const size_t pointCap = m_localShadowAtlasEnabled ? LightCBLayout::kMaxPointShadows : LightCBLayout::kLegacyPointShadows;
        return (std::min)(m_spotLights.size(), spotCap) +
               (std::min)(m_pointLights.size(), pointCap) * ShadowMapManager::kPointShadowFaceCount;
    }

    int LightSystem::GetPointShadowSlot(size_t lightIndex) const
    {
        if (m_localShadowSlotMode == LocalShadowSlotMode::InOrder) {
            const size_t cap = m_localShadowAtlasEnabled ? LightCBLayout::kMaxPointShadows : LightCBLayout::kLegacyPointShadows;
            return (lightIndex < cap) ? static_cast<int>(lightIndex) : -1;
        }
        return (lightIndex < m_pointShadowSlotOfLight.size()) ? m_pointShadowSlotOfLight[lightIndex] : -1;
    }

    void LightSystem::BuildShadowPassContext(ShadowPassContext& outContext,
                                             const float cameraPos[3],
                                             const float cameraPV[16],
                                             uint32_t shadowMapWidth,
                                             uint32_t shadowMapHeight) const
    {
        std::memset(&outContext, 0, sizeof(outContext));

        float lightForward[3] = {};
        Math::DirectionFromYawPitch(m_lightYaw, m_lightPitch, lightForward);

        const uint32_t cascadeCount =
            (m_shadowMode == DirectionalShadowMode::Csm4 ||
             m_shadowMode == DirectionalShadowMode::Vsm4)
            ? kDirectionalCascadeCount
            : 1u;
        outContext.cascadeCount = cascadeCount;
        outContext.cascadeBlendFraction = m_cascadeBlendFraction;

        float invCameraPV[16] = {};
        if (cameraPV == nullptr ||
            cameraPos == nullptr ||
            shadowMapWidth == 0u ||
            shadowMapHeight == 0u ||
            !Math::Invert4x4(cameraPV, invCameraPV)) {
            Math::BuildDirectionalLightViewProjection(m_lightYaw,
                                                      m_lightPitch,
                                                      m_lightDistance,
                                                      m_lightOrthoHalf,
                                                      m_lightNear,
                                                      m_lightFar,
                                                      outContext.lightViewProjection,
                                                      lightForward);
            std::memcpy(outContext.cascadeLightViewProjection[0],
                        outContext.lightViewProjection,
                        sizeof(outContext.lightViewProjection));
            // Reverse-Z far plane. This is the "this single cascade covers the whole range"
            // sentinel, so it has to sit at the far end of NDC depth, which is now 0.
            outContext.cascadeSplitDepths[0] = 0.0f;
            // World units per texel, matching the CSM and stable-projection paths below. This
            // used to store 1/resolution -- a UV-space texel -- which no shader noticed only
            // because nothing read .xy. It does now (PBR_Shadow.hlsli scales the normal bias by
            // it), so all three fill sites have to agree on the unit.
            const float fallbackTexelWorld = (m_lightOrthoHalf * 2.0f) /
                static_cast<float>((std::max)(1u, (std::max)(shadowMapWidth, shadowMapHeight)));
            outContext.cascadeTexelSize[0][0] = fallbackTexelWorld;
            outContext.cascadeTexelSize[0][1] = fallbackTexelWorld;
            return;
        }

        float referenceUp[3] = { 0.0f, 1.0f, 0.0f };
        if (std::fabs(lightForward[1]) > 0.99f) {
            referenceUp[0] = 0.0f;
            referenceUp[1] = 0.0f;
            referenceUp[2] = 1.0f;
        }

        float lightRight[3] = {};
        Math::Cross(lightForward, referenceUp, lightRight);
        Math::Normalize(lightRight);

        float lightUp[3] = {};
        Math::Cross(lightRight, lightForward, lightUp);
        Math::Normalize(lightUp);

        float nearCorners[4][3] = {};
        float farCorners[4][3] = {};
        const float clipCorners[4][2] = {
            { -1.0f, -1.0f },
            {  1.0f, -1.0f },
            { -1.0f,  1.0f },
            {  1.0f,  1.0f },
        };
        for (int i = 0; i < 4; ++i) {
            // Reverse-Z: the near plane is NDC z = 1 and the far plane is z = 0. Getting these
            // the wrong way round swaps the near and far corner sets, which silently inverts
            // every cascade's extent rather than failing outright.
            const float nearClipPoint[3] = { clipCorners[i][0], clipCorners[i][1], 1.0f };
            const float farClipPoint[3]  = { clipCorners[i][0], clipCorners[i][1], 0.0f };
            TransformPoint(invCameraPV, nearClipPoint, nearCorners[i]);
            TransformPoint(invCameraPV, farClipPoint, farCorners[i]);
        }

        float nearCenter[3] = {};
        float farCenter[3] = {};
        for (int i = 0; i < 4; ++i) {
            nearCenter[0] += nearCorners[i][0];
            nearCenter[1] += nearCorners[i][1];
            nearCenter[2] += nearCorners[i][2];
            farCenter[0] += farCorners[i][0];
            farCenter[1] += farCorners[i][1];
            farCenter[2] += farCorners[i][2];
        }
        nearCenter[0] *= 0.25f; nearCenter[1] *= 0.25f; nearCenter[2] *= 0.25f;
        farCenter[0] *= 0.25f;  farCenter[1] *= 0.25f;  farCenter[2] *= 0.25f;

        const float nearDx = nearCenter[0] - cameraPos[0];
        const float nearDy = nearCenter[1] - cameraPos[1];
        const float nearDz = nearCenter[2] - cameraPos[2];
        const float farDx = farCenter[0] - cameraPos[0];
        const float farDy = farCenter[1] - cameraPos[1];
        const float farDz = farCenter[2] - cameraPos[2];
        const float fullNearDistance = (std::max)(0.001f, std::sqrt(nearDx * nearDx + nearDy * nearDy + nearDz * nearDz));
        const float fullFarDistance = (std::max)(fullNearDistance + 0.01f, std::sqrt(farDx * farDx + farDy * farDy + farDz * farDz));
        const float shadowDistance = (std::min)(m_shadowDistance, fullFarDistance);
        const float splitRange = (std::max)(0.001f, fullFarDistance - fullNearDistance);

        float splitDistances[kDirectionalCascadeCount] = {};
        for (uint32_t cascadeIndex = 0; cascadeIndex < cascadeCount; ++cascadeIndex) {
            const float p = static_cast<float>(cascadeIndex + 1u) / static_cast<float>(cascadeCount);
            const float splitRatio = std::pow(p, (std::max)(1.0f, m_cascadeDistributionExponent));
            const float powSplit = fullNearDistance + (shadowDistance - fullNearDistance) * splitRatio;
            // Practical split scheme (Zhang et al. 2006, PSSM; GPU Gems 3 ch.10): blend the
            // logarithmic split, which keeps the texel/pixel ratio constant, with the existing
            // power split. The log term uses a clamped near so a tiny camera near plane does
            // not starve the far cascades.
            const float logNear = (std::max)(0.1f, fullNearDistance);
            const float logSplit = (shadowDistance > logNear)
                ? logNear * std::pow(shadowDistance / logNear, p)
                : powSplit;
            splitDistances[cascadeIndex] = kCascadeLogSplitLambda * logSplit + (1.0f - kCascadeLogSplitLambda) * powSplit;
        }
        for (uint32_t cascadeIndex = cascadeCount; cascadeIndex < kDirectionalCascadeCount; ++cascadeIndex) {
            splitDistances[cascadeIndex] = shadowDistance;
        }

        for (uint32_t cascadeIndex = 0; cascadeIndex < cascadeCount; ++cascadeIndex) {
            const float cascadeNearDistance = (cascadeIndex == 0u)
                ? fullNearDistance
                : splitDistances[cascadeIndex - 1u];
            const float cascadeFarDistance = splitDistances[cascadeIndex];
            const float nearT = Clamp01((cascadeNearDistance - fullNearDistance) / splitRange);
            const float farT = Clamp01((cascadeFarDistance - fullNearDistance) / splitRange);

            float cascadeCorners[8][3] = {};
            for (int cornerIndex = 0; cornerIndex < 4; ++cornerIndex) {
                Lerp3(nearCorners[cornerIndex], farCorners[cornerIndex], nearT, cascadeCorners[cornerIndex + 0]);
                Lerp3(nearCorners[cornerIndex], farCorners[cornerIndex], farT,  cascadeCorners[cornerIndex + 4]);
            }

            float frustumCenter[3] = {};
            for (const auto& corner : cascadeCorners) {
                frustumCenter[0] += corner[0];
                frustumCenter[1] += corner[1];
                frustumCenter[2] += corner[2];
            }
            frustumCenter[0] *= 0.125f;
            frustumCenter[1] *= 0.125f;
            frustumCenter[2] *= 0.125f;

            float radiusSq = 0.0f;
            for (const auto& corner : cascadeCorners) {
                const float dx = corner[0] - frustumCenter[0];
                const float dy = corner[1] - frustumCenter[1];
                const float dz = corner[2] - frustumCenter[2];
                const float distSq = dx * dx + dy * dy + dz * dz;
                if (distSq > radiusSq) {
                    radiusSq = distSq;
                }
            }

            // Quantised so float noise in the corner maths cannot change the texel size frame to frame.
            const float frustumRadius = std::ceil(std::sqrt(radiusSq) * 16.0f) / 16.0f;
            const float depthMargin = (std::max)(2.0f, frustumRadius * 0.1f);
            const float lightOffset = (std::max)(m_lightDistance, frustumRadius + depthMargin);

            const float xyMargin = (std::max)(1.0f, frustumRadius * 0.05f);
            const float stableHalfExtent = (std::max)(m_lightOrthoHalf, frustumRadius + xyMargin);
            const float halfWidth = stableHalfExtent;
            const float halfHeight = stableHalfExtent;
            // In the atlas the far cascades have fewer texels than cascade 0; scale the size the
            // context is built with by the same ratio (1 in the array layout).
            const float cascadeScale = static_cast<float>(m_shadowMapManager.GetCascadeRect(cascadeIndex).size) /
                                       static_cast<float>((std::max)(1u, m_shadowMapManager.GetShadowMapSize()));
            const float texelWorldX = (halfWidth * 2.0f) / ((std::max)(1.0f, static_cast<float>(shadowMapWidth) * cascadeScale));
            const float texelWorldY = (halfHeight * 2.0f) / ((std::max)(1.0f, static_cast<float>(shadowMapHeight) * cascadeScale));

            // Snap the light origin to the shadow texel grid along lightRight/lightUp. The light
            // view is built around the cascade centre, so the centre always lands at light-space
            // (0, 0); snapping it there afterwards was a no-op and the cascades shimmered as the
            // camera moved. Snapping the world-space centre's projection keeps every texel at a
            // fixed world position. The shift is at most half a texel, well inside xyMargin.
            const float centerRight = Dot3(frustumCenter, lightRight);
            const float centerUp = Dot3(frustumCenter, lightUp);
            const float snapRight = RoundToMultiple(centerRight, texelWorldX) - centerRight;
            const float snapUp = RoundToMultiple(centerUp, texelWorldY) - centerUp;
            const float snappedCenter[3] = {
                frustumCenter[0] + lightRight[0] * snapRight + lightUp[0] * snapUp,
                frustumCenter[1] + lightRight[1] * snapRight + lightUp[1] * snapUp,
                frustumCenter[2] + lightRight[2] * snapRight + lightUp[2] * snapUp
            };
            const float lightPosition[3] = {
                snappedCenter[0] - lightForward[0] * lightOffset,
                snappedCenter[1] - lightForward[1] * lightOffset,
                snappedCenter[2] - lightForward[2] * lightOffset
            };

            float lightView[16];
            Math::BuildLookToView(lightPosition, lightRight, lightUp, lightForward, lightView);

            // snappedCenter sits at light-space (0, 0) by construction.
            const float minX = -halfWidth;
            const float maxX = halfWidth;
            const float minY = -halfHeight;
            const float maxY = halfHeight;

            // The light sits lightOffset behind the cascade centre, so in light space this
            // cascade's bounding sphere occupies [lightOffset - frustumRadius, lightOffset +
            // frustumRadius]. Anything nearer than that -- a wall, a roof, the upper storeys of
            // a building between the sun and the street -- still casts into the cascade, so the
            // depth slab has to begin at the light plane, not at the sphere.
            //
            // It used to be centred on lightSpaceCenter[2] with a half-depth floored at
            // (m_lightFar - m_lightNear) * 0.5, a constant that describes the fallback
            // projection and has nothing to do with this cascade. The two floors disagreed:
            // lightOffset is floored at m_lightDistance (50) while the half-depth was floored at
            // 15, so whenever frustumRadius + depthMargin fell below 50 -- every near cascade --
            // the slab came out as [35, 65] and DepthClipEnable threw away every caster in
            // [0, 35). That is the shadow leak: the CPU deliberately keeps those casters
            // (Culling::IsAabbVisibleIgnoringNearPlane) and the rasteriser then discarded them.
            //
            // Both planes below are functions of frustumRadius and depthMargin only. Those depend
            // on the cascade's frustum shape, not on where the camera is or which way it looks, so
            // the slab is constant per cascade and needs no snapping to stay shimmer-free -- the
            // depth quantisation the old RoundToMultiple provided is now structural.
            const float minZ = 0.001f;
            const float maxZ = lightOffset + frustumRadius + depthMargin;

            if (maxX <= minX || maxY <= minY || maxZ <= minZ) {
                Math::BuildDirectionalLightViewProjection(m_lightYaw,
                                                          m_lightPitch,
                                                          m_lightDistance,
                                                          m_lightOrthoHalf,
                                                          m_lightNear,
                                                          m_lightFar,
                                                          outContext.cascadeLightViewProjection[cascadeIndex],
                                                          lightForward);
            } else {
                // Reverse-Z: minZ maps to 1 and maxZ to 0.
                float lightProjection[16];
                Math::BuildOrthoReverseZ(minX, maxX, minY, maxY, minZ, maxZ, lightProjection);
                Math::Mul4x4(lightView, lightProjection, outContext.cascadeLightViewProjection[cascadeIndex]);
            }

            float splitCenter[3] = {};
            for (int i = 4; i < 8; ++i) {
                splitCenter[0] += cascadeCorners[i][0];
                splitCenter[1] += cascadeCorners[i][1];
                splitCenter[2] += cascadeCorners[i][2];
            }
            splitCenter[0] *= 0.25f;
            splitCenter[1] *= 0.25f;
            splitCenter[2] *= 0.25f;
            float splitClip[3] = {};
            TransformPoint(cameraPV, splitCenter, splitClip);
            outContext.cascadeSplitDepths[cascadeIndex] = Clamp01(splitClip[2]);
            outContext.cascadeTexelSize[cascadeIndex][0] = texelWorldX;
            outContext.cascadeTexelSize[cascadeIndex][1] = texelWorldY;
        }

        std::memcpy(outContext.lightViewProjection,
                    outContext.cascadeLightViewProjection[0],
                    sizeof(outContext.lightViewProjection));
        outContext.activeCascadeIndex = 0u;
    }

    void LightSystem::BuildStableDirectionalShadowPassContext(ShadowPassContext& outContext,
                                                              uint32_t shadowMapWidth,
                                                              uint32_t shadowMapHeight) const
    {
        float lightForward[3] = {};

        const float stableOrthoHalf = (std::max)(m_lightOrthoHalf, m_shadowDistance * 0.25f);
        const float stableNear = (std::max)(0.001f,
                                            (std::min)(m_lightNear, m_lightDistance - m_shadowDistance));
        const float stableFar = (std::max)((std::max)(m_lightFar, stableNear + 1.0f),
                                           m_lightDistance + m_shadowDistance);

        Math::BuildDirectionalLightViewProjection(m_lightYaw,
                                                  m_lightPitch,
                                                  m_lightDistance,
                                                  stableOrthoHalf,
                                                  stableNear,
                                                  stableFar,
                                                  outContext.lightViewProjection,
                                                  lightForward);

        outContext.cascadeCount = 1u;
        outContext.activeCascadeIndex = 0u;
        outContext.cascadeBlendFraction = 0.0f;

        const float texelWorld = (stableOrthoHalf * 2.0f) /
            static_cast<float>((std::max)(1u, (std::max)(shadowMapWidth, shadowMapHeight)));
        for (uint32_t cascadeIndex = 0; cascadeIndex < kDirectionalCascadeCount; ++cascadeIndex) {
            std::memcpy(outContext.cascadeLightViewProjection[cascadeIndex],
                        outContext.lightViewProjection,
                        sizeof(outContext.lightViewProjection));
            outContext.cascadeSplitDepths[cascadeIndex] = 0.0f;  // reverse-Z far plane
            outContext.cascadeTexelSize[cascadeIndex][0] = texelWorld;
            outContext.cascadeTexelSize[cascadeIndex][1] = texelWorld;
        }
    }

    // =========================================================================
    // UpdateFrameLighting
    // 毎フレーム呼び、全ライトデータを CPU アップロードバッファに書き込む。
    //
    // 【書き込む内容】
    //  1. シャドウ VP 行列
    //  2. ディレクショナルライトの方向・色・強度
    //  3. ポイントライト配列（StructuredBuffer）
    //  4. スポットライト配列（StructuredBuffer）
    //  5. カメラ座標、IBL パラメータ、デバッグモード、シャドウ解像度、リフレクション設定
    //  6. 拡散 SH 係数（IBL 拡散照明）
    // =========================================================================
    void LightSystem::UpdateFrameLighting(FrameResources& frame,
                                          const float cameraPos[3],
                                          const float cameraPV[16],
                                          bool iblEnabled,
                                          float iblIntensity,
                                          float iblPrefilterMaxMip,
                                          bool hasDiffuseSh,
                                          const float (*diffuseShCoefficients)[3],
                                          RendererEnums::GBufferDebugView debugView,
                                          uint32_t shadowMapWidth,
                                          uint32_t shadowMapHeight,
                                          float reflectionMode,
                                          float reflectionStrength,
                                          uint32_t renderWidth,
                                          uint32_t renderHeight,
                                          bool useStableDirectionalShadowProjection)
    {
        Resource* lightCB = frame.GetLightCBResource();
        if (!lightCB || !lightCB->IsValid() || frame.lightCBPtr == nullptr) {
            return;
        }

        // --- ステップ1: シャドウ VP 行列を計算 ---
        ShadowPassContext shadowContext{};
        if (useStableDirectionalShadowProjection) {
            BuildStableDirectionalShadowPassContext(shadowContext, shadowMapWidth, shadowMapHeight);
        } else {
            BuildShadowPassContext(shadowContext, cameraPos, cameraPV, shadowMapWidth, shadowMapHeight);
        }

        // --- ステップ2: ディレクショナルライトの方向ベクトルを計算 ---
        // yaw/pitch から単位ベクトルを生成する（MathUtil の汎用関数を使用）
        float lightForward[3] = {};
        Math::DirectionFromYawPitch(m_lightYaw, m_lightPitch, lightForward);

        // --- ステップ3: ライトバッファ容量を確保・拡張 ---
        EnsureLightBuffers(frame, m_pointLights.size(), m_spotLights.size());

        // Shadow slots and atlas tiles for this frame; ExecuteLocalLightShadowPasses renders the same choice.
        PlanLocalShadows(cameraPos, cameraPV);

        size_t pointCount = m_pointLights.size();
        size_t spotCount  = m_spotLights.size();

        // --- ステップ4: ポイントライトデータをアップロードバッファに書き込む ---
        if (!frame.pointLightBufferPtr) {
            pointCount = 0;
        } else {
            auto* pointDst = reinterpret_cast<PointLightGPU*>(frame.pointLightBufferPtr);
            for (size_t i = 0; i < pointCount; ++i) {
                const auto& pl = m_pointLights[i];
                pointDst[i].posRange[0] = pl.pos[0];
                pointDst[i].posRange[1] = pl.pos[1];
                pointDst[i].posRange[2] = pl.pos[2];
                pointDst[i].posRange[3] = pl.range;          // w = 有効半径
                pointDst[i].colorIntensity[0] = pl.color[0];
                pointDst[i].colorIntensity[1] = pl.color[1];
                pointDst[i].colorIntensity[2] = pl.color[2];
                pointDst[i].colorIntensity[3] = pl.intensity; // w = 強度

                // シャドウ枠は PlanLocalShadows が選んだライトだけに割り当てる（ステップ6の VP と同じ表）。
                const int shadowIndex = m_pointShadowSlotOfLight[i];
                pointDst[i].params[0] = static_cast<float>(shadowIndex); // x: shadowIndex（負値 = 影なし）
                pointDst[i].params[1] = (std::max)(pl.sourceRadius, 0.0f); // y: 球光源の半径（0 = 点）
                pointDst[i].params[2] = static_cast<float>(pl.iesProfile); // z: IES スロット（0 = なし）
                pointDst[i].params[3] = 0.0f;
            }
        }

        // --- ステップ5: スポットライトデータをアップロードバッファに書き込む ---
        // スポットライトの方向は yaw/pitch から計算し、
        // コーン角度はコサイン値に変換してシェーダーで smoothstep に使う。
        if (!frame.spotLightBufferPtr) {
            spotCount = 0;
        } else {
            auto* spotDst = reinterpret_cast<SpotLightGPU*>(frame.spotLightBufferPtr);
            for (size_t i = 0; i < spotCount; ++i) {
                const auto& sl = m_spotLights[i];
                float spotDir[3] = {};
                Math::DirectionFromYawPitch(sl.yaw, sl.pitch, spotDir);

                // inner > outer になってしまう場合は inner を outer にクランプ
                float inner = sl.innerAngle;
                float outer = sl.outerAngle;
                if (inner > outer) {
                    inner = outer;
                }
                const float cosOuter = std::cos(outer); // smoothstep の下端（照射なし）
                // inner == outer だと HLSL の smoothstep(cosOuter, cosInner, x) が 0 除算になり、
                // コーン境界で NaN、内外で ±INF を踏む（保存済みシーンに実例あり）。
                // cos は角度に対して単調減少なので、cosInner を cosOuter より必ず大きくしておく。
                const float cosInner = (std::max)(std::cos(inner), cosOuter + 1e-4f); // smoothstep の上端（完全照射）

                spotDst[i].posRange[0] = sl.pos[0];
                spotDst[i].posRange[1] = sl.pos[1];
                spotDst[i].posRange[2] = sl.pos[2];
                spotDst[i].posRange[3] = sl.range;
                spotDst[i].dirCosInner[0] = spotDir[0];
                spotDst[i].dirCosInner[1] = spotDir[1];
                spotDst[i].dirCosInner[2] = spotDir[2];
                spotDst[i].dirCosInner[3] = cosInner;   // w = コーン内角コサイン
                spotDst[i].colorIntensity[0] = sl.color[0];
                spotDst[i].colorIntensity[1] = sl.color[1];
                spotDst[i].colorIntensity[2] = sl.color[2];
                spotDst[i].colorIntensity[3] = sl.intensity;
                // シャドウ枠は PlanLocalShadows が選んだライトだけに割り当てる（ステップ6の VP と同じ表）。
                const int shadowIndex = m_spotShadowSlotOfLight[i];

                spotDst[i].params[0] = cosOuter;         // x = コーン外角コサイン
                spotDst[i].params[1] = static_cast<float>(shadowIndex); // y: shadowIndex（負値 = 影なし）
                spotDst[i].params[2] = (std::max)(sl.sourceRadius, 0.0f); // z: 球光源の半径（0 = 点）
                // w: 8 * IES スロット + yaw（[0, 2pi)、IES の水平 0 度の向きに使う。0 = なし。EvalSpotLight 参照）
                float iesYaw = std::fmod(sl.yaw, 6.28318531f);
                iesYaw = iesYaw < 0.0f ? iesYaw + 6.28318531f : iesYaw;
                spotDst[i].params[3] = sl.iesProfile != 0 ? 8.0f * static_cast<float>(sl.iesProfile) + (std::min)(iesYaw, 6.2831f) : 0.0f;
            }
        }

        // --- ステップ5b: 面光源（LTC 表が無ければ描かない）---
        uint32_t areaCount = 0;
        if (m_areaLightsEnabled && frame.areaLightBufferPtr && m_ltcTable.IsValid()) {
            auto* areaDst = reinterpret_cast<AreaLightGPU*>(frame.areaLightBufferPtr);
            for (const AreaLight& al : m_areaLights) {
                if (areaCount >= kMaxAreaLights) {
                    break;
                }
                // 発光側 fwd に対し、axisX = right、axisY = fwd x right とすると cross(axisX, axisY) = fwd。
                // right は yaw だけで決める (= normalize(cross((0,1,0), fwd)))。pitch が真上・真下に近づいても
                // 参照軸を切り替えないので、長方形の向きが pitch に対して連続に変わる。
                float fwd[3] = {};
                Math::DirectionFromYawPitch(al.yaw, al.pitch, fwd);
                const float right[3] = { std::cos(al.yaw), 0.0f, -std::sin(al.yaw) };
                float up[3] = {};
                Math::Cross(fwd, right, up);

                AreaLightGPU& dst = areaDst[areaCount++];
                const bool tube = (al.shape == AreaLightShape::Tube);
                const float halfX = 0.5f * (std::max)(al.width, 0.0f);
                const float halfY = 0.5f * (std::max)(al.height, 0.0f);
                for (int c = 0; c < 3; ++c) {
                    dst.centerShape[c] = al.pos[c];
                    dst.axisX[c] = tube ? fwd[c] * halfX : right[c] * halfX;
                    dst.axisY[c] = tube ? 0.0f : up[c] * halfY;
                    dst.colorIntensity[c] = al.color[c];
                }
                dst.centerShape[3] = tube ? 2.0f : (al.twoSided ? 1.0f : 0.0f);
                dst.axisX[3] = tube ? (std::max)(al.height, 1e-4f) : 0.0f; // 筒は height を半径に使う
                dst.axisY[3] = 0.0f;
                dst.colorIntensity[3] = al.intensity;
            }
        }

        // --- ステップ6: 定数バッファ（LightCBData）を構築して書き込む ---
        LightCBLayout::LightCBData cb = {};
        cb.areaLightParams[0] = static_cast<float>(areaCount);
        std::memcpy(cb.lightVP, shadowContext.cascadeLightViewProjection, sizeof(cb.lightVP));

        cb.dirDir[0] = lightForward[0];
        cb.dirDir[1] = lightForward[1];
        cb.dirDir[2] = lightForward[2];
        cb.dirDir[3] = m_dirIntensity;

        cb.dirColor[0] = m_dirColor[0];
        cb.dirColor[1] = m_dirColor[1];
        cb.dirColor[2] = m_dirColor[2];
        cb.dirColor[3] = m_directionalShadowSourceMode; // shadow source mode, see LightSystem::SetDirectionalShadowSourceState

        cb.lightCounts[0] = static_cast<float>(pointCount);
        cb.lightCounts[1] = static_cast<float>(spotCount);
        cb.lightCounts[2] = m_contactShadowMaskActive ? 1.0f : 0.0f;
        // Bits 1/2: BRDF-1 directional approximations; bit 4: sky-ambient specular (SA-2);
        // bit 8: point / spot lights from the SWRT ReSTIR texture (DeferredLighting t23);
        // bit 16: neural directional specular (BRDF-1 `render.brdf neural`);
        // bit 32: indirect diffuse from the SWRT ReSTIR GI texture (DeferredLighting t24);
        // bit 64: Burley diffuse for the directional / point / spot lights (`render.diffuse burley`);
        // bits 128 / 256: Lightmap L2 baked sun visibility / irradiance (DeferredLighting t28);
        // bit 512: rough refractive transmission (`render.transmission rough`, CookTorranceGGX_PS / TransparentOIT_PS);
        // bit 1024: sky ambient x GI probe sky visibility (`render.skyambient vis=1`, PBR_IBL.hlsli).
        cb.lightCounts[3] = static_cast<float>(m_directionalBrdfApprox | (m_skyAmbientSpecular ? 4u : 0u) |
                                               (m_skyAmbientProbeVisibility ? 1024u : 0u) |
                                               (m_restirPunctualLightingActive ? 8u : 0u) |
                                               (m_restirGIActive ? 32u : 0u) |
                                               (m_diffuseBurley ? 64u : 0u) |
                                               (m_roughTransmission ? 512u : 0u) |
                                               (m_lightmapSunMode == 1u ? 128u : 0u) |
                                               (m_lightmapSunMode == 2u ? 256u : 0u));

        cb.cameraPos[0] = cameraPos[0];
        cb.cameraPos[1] = cameraPos[1];
        cb.cameraPos[2] = cameraPos[2];
        cb.cameraPos[3] = 1.0f;
        std::memcpy(cb.cameraPV, cameraPV, sizeof(cb.cameraPV));
        {
            float invCamPV[16] = {};
            if (!Math::Invert4x4(cameraPV, invCamPV)) {
                for (int i = 0; i < 16; ++i) invCamPV[i] = (i % 5 == 0) ? 1.0f : 0.0f;
            }
            std::memcpy(cb.invCameraPV, invCamPV, sizeof(cb.invCameraPV));
        }

        cb.iblParams[0] = iblEnabled ? 1.0f : 0.0f;
        cb.iblParams[1] = iblIntensity;
        cb.iblParams[2] = iblPrefilterMaxMip;
        cb.iblParams[3] = (hasDiffuseSh && diffuseShCoefficients != nullptr) ? 1.0f : 0.0f;

        cb.debugParams[0] = static_cast<float>(static_cast<int>(debugView));
        cb.debugParams[1] = m_aoDirectLightingStrength;
        cb.debugParams[2] = static_cast<float>(static_cast<uint32_t>(m_punctualLightFalloff));
        cb.debugParams[3] = 0.0f;

        // シャドウマップの逆解像度（PCF テクスチャ座標オフセット計算用）
        cb.shadowParams[0] = (shadowMapWidth  > 0u) ? (1.0f / static_cast<float>(shadowMapWidth))  : 0.0f;
        cb.shadowParams[1] = (shadowMapHeight > 0u) ? (1.0f / static_cast<float>(shadowMapHeight)) : 0.0f;
        cb.shadowParams[2] = useStableDirectionalShadowProjection ? 1.25f : 2.0f; // SWRTは少し細かくする
        cb.shadowParams[3] = m_aoMinOcclusion;  // AO minimum occlusion (UE-style floor)
        for (uint32_t cascadeIndex = 0; cascadeIndex < kDirectionalCascadeCount; ++cascadeIndex) {
            cb.shadowCascadeSplits[cascadeIndex] = shadowContext.cascadeSplitDepths[cascadeIndex];
            cb.shadowCascadeTexelSize[cascadeIndex][0] = shadowContext.cascadeTexelSize[cascadeIndex][0];
            cb.shadowCascadeTexelSize[cascadeIndex][1] = shadowContext.cascadeTexelSize[cascadeIndex][1];
            const float cascadeFarT = (kDirectionalCascadeCount > 1u)
                ? (static_cast<float>(cascadeIndex) / static_cast<float>(kDirectionalCascadeCount - 1u))
                : 0.0f;
            const float cascadeBiasScale = 1.0f + (m_shadowFarBiasScale - 1.0f) * cascadeFarT;
            cb.shadowCascadeTexelSize[cascadeIndex][2] = (m_shadowDepthBias * 1.0e-6f) * cascadeBiasScale;
            cb.shadowCascadeTexelSize[cascadeIndex][3] = (m_shadowSlopeScaleBias * 5.0e-4f) * cascadeBiasScale;

            // The SWRT texture bound in the same slot is one plain map: identity there.
            float rect[4] = { 1.0f, 1.0f, 0.0f, 0.0f };
            float info[4] = { static_cast<float>(cascadeIndex), 1.0f, 0.0f, 0.0f };
            if (!useStableDirectionalShadowProjection &&
                m_shadowMapManager.GetShadowLayout() == ShadowMapManager::DirectionalShadowLayout::Atlas) {
                const ShadowMapManager::CascadeRect& r = m_shadowMapManager.GetCascadeRect(cascadeIndex);
                const float texW = static_cast<float>((std::max)(1u, m_shadowMapManager.GetShadowTextureWidth()));
                const float texH = static_cast<float>((std::max)(1u, m_shadowMapManager.GetShadowTextureHeight()));
                const float size = static_cast<float>((std::max)(1u, r.size));
                rect[0] = size / texW;
                rect[1] = size / texH;
                rect[2] = static_cast<float>(r.x) / texW;
                rect[3] = static_cast<float>(r.y) / texH;
                info[0] = static_cast<float>(r.slice);
                info[1] = static_cast<float>(m_shadowMapManager.GetShadowMapSize()) / size;
                info[2] = 0.5f / size;
            }
            std::memcpy(cb.shadowCascadeAtlasRect[cascadeIndex], rect, sizeof(rect));
            std::memcpy(cb.shadowCascadeAtlasInfo[cascadeIndex], info, sizeof(info));
        }
        cb.shadowCascadeParams[0] = m_shadowDistance;
        cb.shadowCascadeParams[1] = m_cascadeBlendFraction;
        cb.shadowCascadeParams[2] = m_shadowNormalBias;
        cb.shadowCascadeParams[3] = static_cast<float>(shadowContext.cascadeCount);

        cb.contactShadowParams[0] =
            (useStableDirectionalShadowProjection || !m_contactShadowEnabled) ? 0.0f : 1.0f;
        cb.contactShadowParams[1] = 0.75f;   // march length, world metres
        // Occluder thickness, world metres. This used to be 0.0025 in reverse-Z NDC depth,
        // which is ~20cm of world separation one metre from the camera and ~20m at ten --
        // the shader's test was unusable up close and dead in the distance. It is compared
        // in linear depth now (see ComputeContactShadowAlongRay), so the unit is metres:
        // 5cm is the scale of the small-object contacts this effect exists to catch, and
        // matches the effective window Filament's screenSpaceContactShadow lands on for a
        // ray of this length (~9cm at 45 degrees to the view).
        cb.contactShadowParams[2] = 0.05f;
        cb.contactShadowParams[3] = 12.0f;   // march steps

        cb.reflectionParams[0] = reflectionMode;
        cb.reflectionParams[1] = reflectionStrength;
        cb.reflectionParams[2] = static_cast<float>(renderWidth);
        cb.reflectionParams[3] = static_cast<float>(renderHeight);

        // --- 球面調和係数をコピー（なければ 0 埋め）---
        for (size_t i = 0; i < LightCBLayout::kDiffuseShCoefficientCount; ++i) {
            cb.diffuseSh[i][0] = (hasDiffuseSh && diffuseShCoefficients != nullptr) ? diffuseShCoefficients[i][0] : 0.0f;
            cb.diffuseSh[i][1] = (hasDiffuseSh && diffuseShCoefficients != nullptr) ? diffuseShCoefficients[i][1] : 0.0f;
            cb.diffuseSh[i][2] = (hasDiffuseSh && diffuseShCoefficients != nullptr) ? diffuseShCoefficients[i][2] : 0.0f;
            cb.diffuseSh[i][3] = 0.0f;
        }
        // Sky ambient: with no environment SH, project a two-colour hemisphere (radiance S for
        // y > 0, G for y < 0) onto the same L2 basis EvaluateDiffuseIrradianceFromSh uses. Only
        // two terms survive by symmetry: c0 = Y00 * 2pi (S + G) and c1 (basis 0.488603 y) =
        // 0.488603 * pi (S - G), since the hemisphere integrals of 1 and y are 2pi and pi.
        cb.debugParams[3] = m_skyAmbientIntensity;
        if (m_skyAmbientIntensity > 0.0f && !(hasDiffuseSh && diffuseShCoefficients != nullptr)) {
            constexpr float PI = 3.14159265f;
            for (int c = 0; c < 3; ++c) {
                cb.diffuseSh[0][c] = 0.282095f * 2.0f * PI * (m_skyAmbientSky[c] + m_skyAmbientGround[c]);
                cb.diffuseSh[1][c] = 0.488603f * PI * (m_skyAmbientSky[c] - m_skyAmbientGround[c]);
            }
        }

        // --- シャドウ枠を得たスポットライトのシャドウ VP を計算して書き込む ---
        // 添字は m_spotShadowLights のスロット番号で、ステップ5の spotDst[i].params[1] と一致する。
        std::memset(cb.spotLightVP, 0, sizeof(cb.spotLightVP));
        {
            const size_t spotShadowLightCount = m_spotShadowLights.size();
            for (size_t shadowIndex = 0; shadowIndex < spotShadowLightCount; ++shadowIndex) {
                const auto& sl = m_spotLights[m_spotShadowLights[shadowIndex]];
                const float spotPos[3] = { sl.pos[0], sl.pos[1], sl.pos[2] };
                Math::BuildSpotLightViewProjection(sl.yaw, sl.pitch, spotPos,
                                                   sl.outerAngle, 0.1f, sl.range,
                                                   cb.spotLightVP[shadowIndex]);
            }
            cb.spotShadowParams[0] = 0.0005f;                              // 深度バイアス
            cb.spotShadowParams[1] = 0.006f;                               // 法線オフセット係数（距離に比例）
            cb.spotShadowParams[2] = (spotShadowLightCount > 0) ? 1.0f : 0.0f; // 影を落とすスポットライトが1つでもあれば有効
            cb.spotShadowParams[3] = 0.0f;
        }

        // --- シャドウ枠を得たポイントライトのキューブシャドウ VP(6面)を計算して書き込む ---
        // 添字は m_pointShadowLights のスロット番号で、ステップ4の pointDst[i].params[0] と一致する。
        std::memset(cb.pointLightVP, 0, sizeof(cb.pointLightVP));
        {
            const size_t pointShadowLightCount = m_pointShadowLights.size();
            for (size_t shadowIndex = 0; shadowIndex < pointShadowLightCount; ++shadowIndex) {
                const auto& pl = m_pointLights[m_pointShadowLights[shadowIndex]];
                const float pointPos[3] = { pl.pos[0], pl.pos[1], pl.pos[2] };
                for (uint32_t face = 0; face < ShadowMapManager::kPointShadowFaceCount; ++face) {
                    Math::BuildCubeFaceViewProjection(pointPos, face, 0.1f, pl.range, cb.pointLightVP[shadowIndex][face]);
                }
            }
            cb.pointShadowParams[0] = 0.0005f;                              // 深度バイアス
            cb.pointShadowParams[1] = 0.006f;                               // 法線オフセット係数（距離に比例）
            cb.pointShadowParams[2] = (pointShadowLightCount > 0) ? 1.0f : 0.0f; // 影を落とすポイントライトが1つでもあれば有効
            cb.pointShadowParams[3] = 0.0f;
        }

        // --- 各シャドウ枠のアトラス上の位置 (LightCBData::spotShadowAtlasRect / pointShadowAtlasRect) ---
        std::memset(cb.spotShadowAtlasRect, 0, sizeof(cb.spotShadowAtlasRect));
        std::memset(cb.pointShadowAtlasRect, 0, sizeof(cb.pointShadowAtlasRect));
        {
            const float invAtlas = 1.0f / static_cast<float>(LocalShadowAtlas::kAtlasSize);
            const auto writeRect = [invAtlas](const LocalShadowAtlas::Placement& tile, float (&outRect)[4]) {
                outRect[0] = static_cast<float>(tile.x) * invAtlas;
                outRect[1] = static_cast<float>(tile.y) * invAtlas;
                outRect[2] = static_cast<float>(tile.tileSize) * invAtlas;
                outRect[3] = static_cast<float>(tile.tileSize);
            };
            for (size_t slot = 0; slot < m_spotShadowTiles.size() && slot < LightCBLayout::kMaxSpotShadows; ++slot) {
                writeRect(m_spotShadowTiles[slot], cb.spotShadowAtlasRect[slot]);
            }
            for (size_t slot = 0; slot < m_pointShadowTiles.size() && slot < LightCBLayout::kMaxPointShadows; ++slot) {
                writeRect(m_pointShadowTiles[slot], cb.pointShadowAtlasRect[slot]);
            }
        }

        // VSM シャドウパラメータ
        cb.vsmParams[0] = static_cast<float>(static_cast<uint32_t>(m_shadowMode));
        cb.vsmParams[1] = 0.2f;     // light bleeding reduction
        cb.vsmParams[2] = 0.00002f; // min variance
        cb.vsmParams[3] = m_vsmLayered ? 1.0f : 0.0f; // Layered VSM (two depth layers)

        // Cel shading controls. Written unconditionally: the CB is uploaded whole, so leaving
        // these unset would feed the toon branch whatever happened to be in the buffer.
        // Defaults chosen to read as anime cel shading out of the box -- three bands is the
        // classic light/mid/shadow split.
        cb.toonParams[0]  = m_toonBandCount;
        cb.toonParams[1]  = m_toonBandSoftness;
        cb.toonParams[2]  = m_toonSpecularThreshold;
        cb.toonParams[3]  = m_toonSpecularSoftness;
        cb.toonParams2[0] = m_toonRimStrength;
        cb.toonParams2[1] = m_toonRimPower;
        cb.toonParams2[2] = m_toonSpecularIntensity;
        cb.toonParams2[3] = m_toonShadowFloor;
        cb.toonParams3[0] = m_toonAmbientScale;
        cb.toonParams3[1] = m_toonDepthRimWidth;
        cb.toonParams3[2] = m_toonDepthRimThreshold;
        cb.toonParams3[3] = m_toonDepthRimStrength;
        // Laplacian-only mode turns the inverted hull off (width 0 makes its VS emit nothing).
        cb.toonOutline[0] = (m_toonEdge.mode == ToonOutlineMode::Laplacian) ? 0.0f : m_toonOutlineWidth;
        cb.toonOutline[1] = m_toonOutlineColor[0];
        cb.toonOutline[2] = m_toonOutlineColor[1];
        cb.toonOutline[3] = m_toonOutlineColor[2];
        for (int i = 0; i < 3; ++i) {
            cb.toonFaceForward[i] = m_toonFace.forward[i];
            cb.toonFaceRight[i] = m_toonFace.right[i];
        }
        cb.toonFaceForward[3] = m_toonFace.softness;
        cb.toonFaceRight[3] = m_toonFace.enabled ? 1.0f : 0.0f;
        cb.toonHairShift[0] = m_toonHair.primaryShift;
        cb.toonHairShift[1] = m_toonHair.secondaryShift;
        cb.toonHairShift[2] = m_toonHair.primaryWidth;
        cb.toonHairShift[3] = m_toonHair.secondaryWidth;
        cb.toonHairStrength[0] = m_toonHair.primaryStrength;
        cb.toonHairStrength[1] = m_toonHair.secondaryStrength;
        cb.toonHairStrength[2] = m_toonHair.softness;
        cb.toonHairStrength[3] = m_toonHair.enabled ? 1.0f : 0.0f;
        for (int i = 0; i < 3; ++i) {
            cb.toonHairUp[i] = m_toonHair.up[i];
        }
        cb.toonHairUp[3] = 0.0f;
        cb.toonHairShadow[0] = m_toonHairShadow.length;
        cb.toonHairShadow[1] = m_toonHairShadow.thickness;
        cb.toonHairShadow[2] = m_toonHairShadow.strength;
        cb.toonHairShadow[3] = m_toonHairShadow.enabled ? 1.0f : 0.0f;
        cb.toonEdge[0] = m_toonEdge.depthThreshold;
        cb.toonEdge[1] = m_toonEdge.normalThreshold;
        cb.toonEdge[2] = m_toonEdge.widthPx;
        cb.toonEdge[3] = m_toonEdge.innerBandPx;
        cb.toonEdge2[0] = m_toonEdge.fresnelPower;
        cb.toonEdge2[1] = m_toonEdge.fresnelStrength;
        cb.toonEdge2[2] = static_cast<float>(static_cast<int>(m_toonEdge.mode));
        cb.toonEdge2[3] = m_stylizedPbr.outline ? 1.0f : 0.0f;
        cb.toonOutline2[0] = m_toonOutlineScale.screenSpace ? (std::max)(m_toonOutlineScale.widthPx, 0.0f) : 0.0f;
        cb.toonOutline2[1] = (std::max)(m_toonOutlineScale.maxWorldWidth, 0.0f);
        cb.toonOutline2[2] = 0.0f;
        cb.toonOutline2[3] = 0.0f;
        cb.toonShadowTint[0] = m_toonShadowTint[0];
        cb.toonShadowTint[1] = m_toonShadowTint[1];
        cb.toonShadowTint[2] = m_toonShadowTint[2];
        cb.toonShadowTint[3] = 0.0f;
        cb.toonHalftone[0] = m_toonHalftoneStrength;
        cb.toonHalftone[1] = m_toonHalftoneCellPx;
        cb.toonHalftone[2] = m_toonHalftoneAngleDeg * (3.14159265f / 180.0f);
        cb.toonHalftone[3] = m_toonHalftoneMode;
        cb.stylizedPbrParams[0] = m_stylizedPbr.terminatorThreshold;
        cb.stylizedPbrParams[1] = m_stylizedPbr.terminatorSoftness;
        cb.stylizedPbrParams[2] = m_stylizedPbr.rampBlend;
        cb.stylizedPbrParams[3] = m_stylizedPbr.rimStrength;
        for (int i = 0; i < 3; ++i) {
            cb.stylizedPbrShadow[i] = m_stylizedPbr.shadowColor[i];
        }
        cb.stylizedPbrShadow[3] = m_stylizedPbr.rimPower;
        // PCSS only on the raster cascades: the SWRT texture in the same slot is traced, and its
        // single slice has no blocker depths to average.
        cb.shadowSoftParams[0] = useStableDirectionalShadowProjection
            ? 0.0f
            : std::tan(0.5f * m_directionalSourceAngleDegrees * (3.14159265f / 180.0f));
        cb.shadowSoftParams[1] = 24.0f;
        cb.runtimeAoParams[0] = m_runtimeAoBentNormalActive ? 1.0f : 0.0f;
        cb.runtimeAoParams[1] = m_skyAmbientProbeVisibilityMin;
        cb.subsurfaceParams[0] = m_subsurfaceActive ? 1.0f : 0.0f;
        cb.subsurfaceParams[1] = m_subsurfaceMaxRadius;
        cb.subsurfaceParams[2] = m_subsurfaceTransmission ? 1.0f : 0.0f;
        cb.temporalParams[0] = m_textureMipBias;
        cb.temporalParams[1] = 0.0f;
        cb.temporalParams[2] = 0.0f;
        cb.temporalParams[3] = 0.0f;
        for (int i = 0; i < 3; ++i) {
            cb.toonHeadSphere[i] = m_toonHeadNormal.center[i];
        }
        cb.toonHeadSphere[3] = m_toonHeadNormal.radius;
        cb.toonHeadNormal[0] = m_toonHeadNormal.blend;
        cb.toonHeadNormal[1] = 0.0f;
        cb.toonHeadNormal[2] = 0.0f;
        cb.toonHeadNormal[3] = m_toonHeadNormal.enabled ? 1.0f : 0.0f;
        m_clusteredDecalStats = WriteClusteredDecals(m_clusteredDecals, cameraPV, cb);

        // 定数バッファのアップロードバッファに書き込む（永続 Map 済み）
        std::memcpy(frame.GetLightCBMapped(), &cb, sizeof(cb));
    }

    // =========================================================================
    // ExecuteShadowPass
    // シャドウマップの描画パスを実行する。
    //
    // 【処理フロー】
    //  1. UpdateFrameLighting() でライトデータを更新
    //  2. ExecuteDirectionalShadowPass() でディレクショナルカスケード(+VSM)を描画
    //  3. ExecuteLocalLightShadowPasses() でスポット/ポイントライトのシャドウを描画
    //
    // NOTE: SWRT (software ray-traced) directional shadow replaces only step 2 above
    // (see ShadowRenderPass::Execute). Step 3 (spot/point shadow maps) must always run
    // regardless of which directional shadow path is used, otherwise their shadow-enable
    // flags in the light CB point at never-rendered textures and those lights go black.
    // =========================================================================
    void LightSystem::ExecuteShadowPass(CommandList* cmdList,
                                        FrameResources& frame,
                                        RenderPipelineStateCache& pipelineStateCache,
                                        DescriptorHeap& srvHeap,
                                        const float cameraPos[3],
                                        const float cameraPV[16],
                                        bool useTessellationPath,
                                        bool iblEnabled,
                                        float iblIntensity,
                                        float iblPrefilterMaxMip,
                                        bool hasDiffuseSh,
                                        const float (*diffuseShCoefficients)[3],
                                        RendererEnums::GBufferDebugView debugView,
                                        uint32_t shadowMapWidth,
                                        uint32_t shadowMapHeight,
                                        float reflectionMode,
                                        float reflectionStrength,
                                        uint32_t renderWidth,
                                        uint32_t renderHeight,
                                        const DrawShadowCallback& drawCallback,
                                        const DrawShadowCallback& drawSkinnedCallback,
                                        bool vsmBlurEnabled,
                                        const DrawShadowCallback& drawClusterCallback)
    {
        Resource* lightCB = frame.GetLightCBResource();
        if (!cmdList || !lightCB || !lightCB->IsValid()) {
            return;
        }

        // --- ステップ1: ライトデータを CPU バッファに書き込む ---
        UpdateFrameLighting(frame,
                            cameraPos,
                            cameraPV,
                            iblEnabled,
                            iblIntensity,
                            iblPrefilterMaxMip,
                            hasDiffuseSh,
                            diffuseShCoefficients,
                            debugView,
                            shadowMapWidth,
                            shadowMapHeight,
                            reflectionMode,
                            reflectionStrength,
                            renderWidth,
                            renderHeight);

        // --- ステップ2: ディレクショナルカスケード(+VSM)を描画 ---
        // EnsureShadowResources() が失敗した場合は、元の実装と同様にステップ3もスキップする。
        if (!ExecuteDirectionalShadowPass(cmdList,
                                          frame,
                                          pipelineStateCache,
                                          srvHeap,
                                          cameraPos,
                                          cameraPV,
                                          useTessellationPath,
                                          shadowMapWidth,
                                          shadowMapHeight,
                                          drawCallback,
                                          drawSkinnedCallback,
                                          vsmBlurEnabled,
                                          drawClusterCallback)) {
            return;
        }

        // --- ステップ3: スポット/ポイントライトのシャドウを描画 ---
        ExecuteLocalLightShadowPasses(cmdList,
                                      frame,
                                      pipelineStateCache,
                                      srvHeap,
                                      useTessellationPath,
                                      drawCallback,
                                      drawSkinnedCallback);
    }

    // =========================================================================
    // ExecuteDirectionalShadowPass
    // ディレクショナルライトのカスケードシャドウ(深度)と VSM モーメント/ブラーを描画する。
    // SWRT が有効な場合、呼び出し元 (ShadowRenderPass) はこの関数を呼ばずに
    // software ray-traced なコールバックで置き換える。
    //
    // 【処理フロー】
    //  1. EnsureShadowResources() でシャドウマップを遅延生成
    //  2. シャドウマップをリソースバリアで DEPTH_WRITE 状態へ遷移
    //  3. パイプラインステート・ディスクリプタヒープ・定数バッファを設定
    //  4. シャドウ DSV をクリアし、drawCallback でオブジェクトを描画
    //  5. シャドウマップを PIXEL_SHADER_RESOURCE 状態に戻す
    //  6. VSM モード(Vsm/Vsm4)ならモーメントを描画し、必要ならブラーをかける
    // =========================================================================
    bool LightSystem::ExecuteDirectionalShadowPass(CommandList* cmdList,
                                                    FrameResources& frame,
                                                    RenderPipelineStateCache& pipelineStateCache,
                                                    DescriptorHeap& srvHeap,
                                                    const float cameraPos[3],
                                                    const float cameraPV[16],
                                                    bool useTessellationPath,
                                                    uint32_t shadowMapWidth,
                                                    uint32_t shadowMapHeight,
                                                    const DrawShadowCallback& drawCallback,
                                                    const DrawShadowCallback& drawSkinnedCallback,
                                                    bool vsmBlurEnabled,
                                                    const DrawShadowCallback& drawClusterCallback)
    {
        Resource* lightCB = frame.GetLightCBResource();

        // --- ステップ2: シャドウマップリソースを遅延生成（初回のみ）---
        if (!m_shadowMapManager.EnsureShadowResources(GetWantedDirectionalShadowLayout())) {
            return false;
        }
        const bool atlasLayout = m_shadowMapManager.GetShadowLayout() == ShadowMapManager::DirectionalShadowLayout::Atlas;
        const auto setCascadeViewport = [&](uint32_t cascadeIndex) {
            const Viewport viewport = m_shadowMapManager.GetCascadeViewport(cascadeIndex);
            const Rect scissor = m_shadowMapManager.GetCascadeScissor(cascadeIndex);
            cmdList->RSSetViewports(1, &viewport);
            cmdList->RSSetScissorRects(1, &scissor);
        };

        // --- ステップ3: シャドウマップを深度書き込み状態へ遷移 ---
        // 生成直後(ライフタイム中で最初の1回のみ通過)の実際の状態は ShadowMapManager 側の
        // 生成処理で PIXEL_SHADER_RESOURCE|NON_PIXEL_SHADER_RESOURCE の結合状態になっているため、
        // StateBefore はそれに合わせる(以降のバリアは全てこの遷移の StateAfter から連鎖するため
        // 単体で PIXEL_SHADER_RESOURCE のままで整合する)。
        auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(m_shadowMapManager.GetShadowMap().Get(),
            static_cast<D3D12_RESOURCE_STATES>(
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
            D3D12_RESOURCE_STATE_DEPTH_WRITE);
        cmdList->ResourceBarrier(1, &barrier);

        // --- ステップ4: パイプラインステートと各種設定 ---
        cmdList->SetGraphicsRootSignature(pipelineStateCache.GetRootSignature());
        // テッセレーションパスが有効な場合は専用の PSO を使う
        if (useTessellationPath) {
            cmdList->SetPipelineState(pipelineStateCache.GetTessellationShadowPipelineState());
        } else {
            cmdList->SetPipelineState(pipelineStateCache.GetShadowPipelineState());
        }

        DescriptorHeap* heaps[] = { &srvHeap };
        cmdList->SetDescriptorHeaps(1, heaps);
        cmdList->SetGraphicsRootDescriptorTable(1, m_shadowMapManager.GetShadowSrv()); // シャドウマップ SRV（自身）
        cmdList->SetGraphicsRootDescriptorTable(4, frame.lightSrvTable); // ライト StructuredBuffer SRV

        setCascadeViewport(0);
        // テッセレーションパスはコントロールポイントパッチリストで描画
        cmdList->IASetPrimitiveTopology(useTessellationPath
            ? D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST
            : D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        // --- ステップ5: 深度バッファをクリアして描画コールバックを呼ぶ ---
        auto dsv = m_shadowMapManager.GetDirectionalCascadeDsv(0);
        cmdList->OMSetRenderTargets(0, nullptr, FALSE, &dsv); // カラーターゲットなし（深度のみ）
        // Cascade 0 is cleared again inside the cascade loop below; this one is timed on its own
        // ("Shadow.ClearPre") so its share can be read before deciding whether to drop it.
        // In the atlas every cascade DSV is the same single slice, so this full clear is the only
        // one: it keeps the driver's fast clear, which a per-cascade rect clear would lose.
        const bool detailPre = m_detailProfiler && m_detailProfiler->IsDetailEnabled();
        if (detailPre) {
            m_detailProfiler->BeginDetailScope(cmdList->Get(), "Shadow.ClearPre");
        }
        cmdList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0, 0, nullptr);
        if (detailPre) {
            m_detailProfiler->EndDetailScope(cmdList->Get());
        }

        ShadowPassContext shadowContext{};
        BuildShadowPassContext(shadowContext, cameraPos, cameraPV, shadowMapWidth, shadowMapHeight);

        // 定数バッファを b3 に設定
        cmdList->SetGraphicsRootConstantBufferView(3, frame.GetLightCBGpuAddress());

        // ルートシグネチャ/PSO/ディスクリプタテーブル/プリミティブトポロジを、通常メッシュ用の
        // 頂点シェーダー影描画状態に復元する。スキンメッシュ描画後(invokeSkinnedShadowDraw)と、
        // クラスタ(メッシュシェーダー)描画後(drawClusterCallback)の両方から共用する。
        // useD16Dsv: スポット/ポイントライトの512x512シャドウマップ(DSVフォーマット D16_UNORM)向けに
        // 描画する場合は true を渡す。ディレクショナルカスケード(D32_FLOAT)と異なるDSVフォーマットのDSVへ
        // D32_FLOAT前提のPSOで描画すると GPU-Based Validation の "depth stencil format does not match" が
        // 発生するため、復元先のPSOをDSVフォーマットに合わせて切り替える。
        const auto restoreDirectionalShadowState = [&](bool useD16Dsv) {
            cmdList->SetGraphicsRootSignature(pipelineStateCache.GetRootSignature());
            cmdList->SetPipelineState(useD16Dsv
                ? (useTessellationPath ? pipelineStateCache.GetTessellationShadowD16PipelineState() : pipelineStateCache.GetShadowD16PipelineState())
                : (useTessellationPath ? pipelineStateCache.GetTessellationShadowPipelineState() : pipelineStateCache.GetShadowPipelineState()));
            cmdList->SetGraphicsRootDescriptorTable(1, m_shadowMapManager.GetShadowSrv());
            cmdList->SetGraphicsRootDescriptorTable(4, frame.lightSrvTable);
            cmdList->SetGraphicsRootConstantBufferView(3, frame.GetLightCBGpuAddress());
            cmdList->IASetPrimitiveTopology(useTessellationPath
                ? D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST
                : D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        };

        // スキンメッシュの影描画: 深度専用の SkinnedShadow PSO/ルートシグネチャに切り替えて描画し、
        // 通常メッシュ用のバインド状態(ルートシグネチャ切替でリセットされる root 引数)を呼び出し後に復元する。
        // VSM モードは色出力(モーメント)を書く専用 PSO が無いため未対応(呼び出し元では VSM 描画時に呼ばない)。
        const auto invokeSkinnedShadowDraw = [&](const ShadowPassContext& ctx, bool useD16Dsv) {
            if (!drawSkinnedCallback) {
                return;
            }
            cmdList->SetGraphicsRootSignature(pipelineStateCache.GetSkinnedRootSignature());
            cmdList->SetPipelineState(useD16Dsv
                ? pipelineStateCache.GetSkinnedShadowD16PipelineState()
                : pipelineStateCache.GetSkinnedShadowPipelineState());
            // ルートシグネチャ切替で b3(ライトCB) の束縛もリセットされるため再設定する。
            // (drawSkinnedCallback 側は b2/b16 のみ設定し b3 には触れないため未設定のまま描画すると
            //  GPU Based Validation で uninitialized root argument エラーになる)
            cmdList->SetGraphicsRootConstantBufferView(3, frame.GetLightCBGpuAddress());
            cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ShadowPassContext skinnedCtx = ctx;
            skinnedCtx.d16Target = useD16Dsv;
            drawSkinnedCallback(skinnedCtx);

            restoreDirectionalShadowState(useD16Dsv);
        };

        // `render.gputime detail 1`: per-cascade detail scopes inside the Shadow pass scope
        // (Clear / Static = the static draw callback incl. the cluster select CS, which records
        // its own finer scopes / Tail = state restore, dynamic and skinned draws).
        const bool detailTiming = m_detailProfiler && m_detailProfiler->IsDetailEnabled();
        const auto beginDetail = [&](const char* what, uint32_t cascadeIndex) {
            if (detailTiming) {
                const std::string name = std::string("Shadow.") + what + "_c" + std::to_string(cascadeIndex);
                m_detailProfiler->BeginDetailScope(cmdList->Get(), name);
            }
        };
        const auto endDetail = [&]() {
            if (detailTiming) {
                m_detailProfiler->EndDetailScope(cmdList->Get());
            }
        };

        if (drawCallback || drawClusterCallback) {
            for (uint32_t cascadeIndex = 0; cascadeIndex < shadowContext.cascadeCount; ++cascadeIndex) {
                ShadowPassContext cascadeContext = shadowContext;
                cascadeContext.activeCascadeIndex = cascadeIndex;
                cascadeContext.allowAlphaMaskPipeline = !useTessellationPath;
                std::memcpy(cascadeContext.lightViewProjection,
                            shadowContext.cascadeLightViewProjection[cascadeIndex],
                            sizeof(cascadeContext.lightViewProjection));
                auto cascadeDsv = m_shadowMapManager.GetDirectionalCascadeDsv(cascadeIndex);
                cmdList->OMSetRenderTargets(0, nullptr, FALSE, &cascadeDsv);
                setCascadeViewport(cascadeIndex);
                if (!atlasLayout) {
                    beginDetail("Clear", cascadeIndex);
                    cmdList->ClearDepthStencilView(cascadeDsv, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0, 0, nullptr);
                    endDetail();
                }
                if (drawClusterCallback) {
                    // The cluster callback sets the mesh-shader root signature/PSO itself; static
                    // opaque items must not also go through drawCallback or they would be
                    // rasterized twice. Its select / draw detail scopes are recorded inside it.
                    drawClusterCallback(cascadeContext);
                    beginDetail("Tail", cascadeIndex);
                    restoreDirectionalShadowState(false);
                    if (drawCallback) {
                        ShadowPassContext dynamicContext = cascadeContext;
                        dynamicContext.dynamicVerticesOnly = true;
                        drawCallback(dynamicContext);
                    }
                } else {
                    beginDetail("Static", cascadeIndex);
                    drawCallback(cascadeContext);
                    endDetail();
                    beginDetail("Tail", cascadeIndex);
                }
                invokeSkinnedShadowDraw(cascadeContext, false);
                endDetail();
            }
            if (false) {
            drawCallback(shadowContext); // 呼び出し元がメッシュを描画する
            }
        }

        // --- ステップ6: シャドウマップをシェーダー参照可能状態に戻す ---
        barrier = CD3DX12_RESOURCE_BARRIER::Transition(m_shadowMapManager.GetShadowMap().Get(),
            D3D12_RESOURCE_STATE_DEPTH_WRITE,
            kShadowReadState);
        cmdList->ResourceBarrier(1, &barrier);

        // --- ステップ6b: VSM シャドウパス（Vsm / Vsm4 モード）---
        const bool isVsmMode = (m_shadowMode == DirectionalShadowMode::Vsm ||
                                m_shadowMode == DirectionalShadowMode::Vsm4);
        // GetWantedDirectionalShadowLayout() is always Array in VSM modes, so the slices below match.
        if (isVsmMode && m_shadowMapManager.EnsureVsmResources() &&
            m_shadowMapManager.EnsureShadowResources(GetWantedDirectionalShadowLayout()))
        {
            // vsmMap をレンダーターゲット状態に遷移
            {
                auto vsmBarrier = CD3DX12_RESOURCE_BARRIER::Transition(m_shadowMapManager.GetVsmMap().Get(),
                    kShadowReadState,
                    D3D12_RESOURCE_STATE_RENDER_TARGET);
                cmdList->ResourceBarrier(1, &vsmBarrier);
            }
            // shadowMap を深度書き込み状態に遷移（再度）
            {
                auto depthBarrier = CD3DX12_RESOURCE_BARRIER::Transition(m_shadowMapManager.GetShadowMap().Get(),
                    kShadowReadState,
                    D3D12_RESOURCE_STATE_DEPTH_WRITE);
                cmdList->ResourceBarrier(1, &depthBarrier);
            }

            cmdList->SetGraphicsRootSignature(pipelineStateCache.GetRootSignature());
            cmdList->SetPipelineState(pipelineStateCache.GetShadowVsmPipelineState());
            DescriptorHeap* heapsVsm[] = { &srvHeap };
            cmdList->SetDescriptorHeaps(1, heapsVsm);
            cmdList->SetGraphicsRootConstantBufferView(3, frame.GetLightCBGpuAddress());
            setCascadeViewport(0);
            cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

            if (drawCallback) {
                // VSM stores (depth, depth^2). An untouched texel must read as the far plane,
                // which reverse-Z puts at 0, so both moments clear to 0 rather than 1.
                static const float kClearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                for (uint32_t ci = 0; ci < shadowContext.cascadeCount; ++ci) {
                    ShadowPassContext cascadeCtx = shadowContext;
                    cascadeCtx.activeCascadeIndex = ci;
                    std::memcpy(cascadeCtx.lightViewProjection,
                                shadowContext.cascadeLightViewProjection[ci],
                                sizeof(cascadeCtx.lightViewProjection));
                    auto vsmRtv = m_shadowMapManager.GetVsmRtv(ci);
                    auto cascadeDsv = m_shadowMapManager.GetDirectionalCascadeDsv(ci);
                    cmdList->OMSetRenderTargets(1, &vsmRtv, FALSE, &cascadeDsv);
                    cmdList->ClearRenderTargetView(vsmRtv, kClearColor, 0, nullptr);
                    cmdList->ClearDepthStencilView(cascadeDsv, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0, 0, nullptr);
                    drawCallback(cascadeCtx);
                }
            }

            // vsmMap を適切な次状態へ遷移, shadowMap を PSR へ戻す
            {
                D3D12_RESOURCE_STATES vsmNextState = vsmBlurEnabled
                    ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                    : kShadowReadState;
                D3D12_RESOURCE_BARRIER postBarriers[2] = {
                    CD3DX12_RESOURCE_BARRIER::Transition(m_shadowMapManager.GetVsmMap().Get(),
                        D3D12_RESOURCE_STATE_RENDER_TARGET, vsmNextState),
                    CD3DX12_RESOURCE_BARRIER::Transition(m_shadowMapManager.GetShadowMap().Get(),
                        D3D12_RESOURCE_STATE_DEPTH_WRITE, kShadowReadState),
                };
                cmdList->ResourceBarrier(2, postBarriers);
            }

            if (vsmBlurEnabled &&
                pipelineStateCache.GetShadowVsmBlurHPipelineState() &&
                pipelineStateCache.GetShadowVsmBlurVPipelineState())
            {
                DescriptorHeap& vsmBlurDescHeap = m_shadowMapManager.GetVsmBlurDescHeap();
                ID3D12DescriptorHeap* blurHeap = vsmBlurDescHeap.Get();
                cmdList->SetDescriptorHeaps(1, &blurHeap);

                const UINT bInc = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                D3D12_GPU_DESCRIPTOR_HANDLE blurBase = vsmBlurDescHeap->GetGPUDescriptorHandleForHeapStart();
                D3D12_GPU_DESCRIPTOR_HANDLE srvH = { blurBase.ptr + 0 * bInc }; // vsmMap SRV (H-pass input)
                D3D12_GPU_DESCRIPTOR_HANDLE uavH = { blurBase.ptr + 1 * bInc }; // vsmMapTemp UAV (H-pass output)
                D3D12_GPU_DESCRIPTOR_HANDLE srvV = { blurBase.ptr + 2 * bInc }; // vsmMapTemp SRV (V-pass input)
                D3D12_GPU_DESCRIPTOR_HANDLE uavV = { blurBase.ptr + 3 * bInc }; // vsmMap UAV (V-pass output)

                const UINT shadowMapSize = m_shadowMapManager.GetShadowMapSize();
                const UINT dispatchCount = (shadowMapSize + 7u) / 8u;

                // H-blur: vsmMap → vsmMapTemp
                cmdList->SetComputeRootSignature(pipelineStateCache.GetShadowVsmBlurRootSignature());
                cmdList->SetPipelineState(pipelineStateCache.GetShadowVsmBlurHPipelineState());
                for (uint32_t ci = 0; ci < shadowContext.cascadeCount; ++ci) {
                    uint32_t constants[4] = { shadowMapSize, shadowMapSize, ci, 0u };
                    cmdList->SetComputeRoot32BitConstants(0, 4, constants, 0);
                    cmdList->SetComputeRootDescriptorTable(1, srvH);
                    cmdList->SetComputeRootDescriptorTable(2, uavH);
#if defined(_DEBUG)
                    DebugIncrementDispatchCount();
#endif
                    cmdList->Dispatch(dispatchCount, dispatchCount, 1);
                }

                // H→V 間バリア: vsmMap→UAV, vsmMapTemp→NSPS
                {
                    D3D12_RESOURCE_BARRIER hvBarriers[2] = {
                        CD3DX12_RESOURCE_BARRIER::Transition(m_shadowMapManager.GetVsmMapTemp().Get(),
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
                        CD3DX12_RESOURCE_BARRIER::Transition(m_shadowMapManager.GetVsmMap().Get(),
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                    };
                    cmdList->ResourceBarrier(2, hvBarriers);
                }

                // V-blur: vsmMapTemp → vsmMap
                cmdList->SetPipelineState(pipelineStateCache.GetShadowVsmBlurVPipelineState());
                for (uint32_t ci = 0; ci < shadowContext.cascadeCount; ++ci) {
                    uint32_t constants[4] = { shadowMapSize, shadowMapSize, ci, 0u };
                    cmdList->SetComputeRoot32BitConstants(0, 4, constants, 0);
                    cmdList->SetComputeRootDescriptorTable(1, srvV);
                    cmdList->SetComputeRootDescriptorTable(2, uavV);
#if defined(_DEBUG)
                    DebugIncrementDispatchCount();
#endif
                    cmdList->Dispatch(dispatchCount, dispatchCount, 1);
                }

                // 後始末バリア: vsmMap→PSR, vsmMapTemp→UAV
                {
                    D3D12_RESOURCE_BARRIER finalBarriers[2] = {
                        CD3DX12_RESOURCE_BARRIER::Transition(m_shadowMapManager.GetVsmMap().Get(),
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                            kShadowReadState),
                        CD3DX12_RESOURCE_BARRIER::Transition(m_shadowMapManager.GetVsmMapTemp().Get(),
                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                            D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                    };
                    cmdList->ResourceBarrier(2, finalBarriers);
                }

                // メインの SRV ヒープに戻す
                DescriptorHeap* mainHeaps[] = { &srvHeap };
                cmdList->SetDescriptorHeaps(1, mainHeaps);
            }
        }

        return true;
    }

    // =========================================================================
    // ExecuteLocalLightShadowPasses
    // スポットライト/ポイントライトのシャドウマップを描画する。
    //
    // SWRT (software ray-traced) directional shadow のときも、この処理は必ず呼ばれる
    // 必要がある。ディレクショナルのカスケード描画を置き換えても、スポット/ポイントの
    // シャドウマップが未描画のままだとライトCB側の shadow-enable フラグだけが立って
    // 実体のテクスチャが無い状態になり、それらのライトの寄与がゼロになってしまう。
    //
    // 【処理フロー】
    //  PlanLocalShadows が選んだスポット / ポイントライトを、ローカルシャドウアトラスの
    //  各タイル (ポイントは 6 面の 3x2 ブロック) に描く。
    // =========================================================================
    void LightSystem::ExecuteLocalLightShadowPasses(CommandList* cmdList,
                                                     FrameResources& frame,
                                                     RenderPipelineStateCache& pipelineStateCache,
                                                     DescriptorHeap& srvHeap,
                                                     bool useTessellationPath,
                                                     const DrawShadowCallback& drawCallback,
                                                     const DrawShadowCallback& drawSkinnedCallback)
    {
        Resource* lightCB = frame.GetLightCBResource();
        if (!cmdList || !lightCB || !lightCB->IsValid()) {
            return;
        }

        // スキンメッシュの影描画: 深度専用の SkinnedShadow PSO/ルートシグネチャに切り替えて描画し、
        // 通常メッシュ用のバインド状態(ルートシグネチャ切替でリセットされる root 引数)を呼び出し後に復元する。
        // useD16Dsv: スポット/ポイントライトの512x512シャドウマップ(DSVフォーマット D16_UNORM)向けに
        // 描画する場合は true を渡す。ディレクショナルカスケード(D32_FLOAT)と異なるDSVフォーマットのDSVへ
        // D32_FLOAT前提のPSOで描画すると GPU-Based Validation の "depth stencil format does not match" が
        // 発生するため、復元先のPSOをDSVフォーマットに合わせて切り替える。
        const auto invokeSkinnedShadowDraw = [&](const ShadowPassContext& ctx, bool useD16Dsv) {
            if (!drawSkinnedCallback) {
                return;
            }
            cmdList->SetGraphicsRootSignature(pipelineStateCache.GetSkinnedRootSignature());
            cmdList->SetPipelineState(useD16Dsv
                ? pipelineStateCache.GetSkinnedShadowD16PipelineState()
                : pipelineStateCache.GetSkinnedShadowPipelineState());
            // ルートシグネチャ切替で b3(ライトCB) の束縛もリセットされるため再設定する。
            // (drawSkinnedCallback 側は b2/b16 のみ設定し b3 には触れないため未設定のまま描画すると
            //  GPU Based Validation で uninitialized root argument エラーになる)
            cmdList->SetGraphicsRootConstantBufferView(3, frame.GetLightCBGpuAddress());
            cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ShadowPassContext skinnedCtx = ctx;
            skinnedCtx.d16Target = useD16Dsv;
            drawSkinnedCallback(skinnedCtx);

            cmdList->SetGraphicsRootSignature(pipelineStateCache.GetRootSignature());
            cmdList->SetPipelineState(useD16Dsv
                ? (useTessellationPath ? pipelineStateCache.GetTessellationShadowD16PipelineState() : pipelineStateCache.GetShadowD16PipelineState())
                : (useTessellationPath ? pipelineStateCache.GetTessellationShadowPipelineState() : pipelineStateCache.GetShadowPipelineState()));
            cmdList->SetGraphicsRootDescriptorTable(1, m_shadowMapManager.GetShadowSrv());
            cmdList->SetGraphicsRootDescriptorTable(4, frame.lightSrvTable);
            cmdList->SetGraphicsRootConstantBufferView(3, frame.GetLightCBGpuAddress());
            cmdList->IASetPrimitiveTopology(useTessellationPath
                ? D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST
                : D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        };

        // --- ステップ7: シャドウ枠を得たスポット / ポイントライトをアトラスのタイルへ描く ---
        // shadowIndex は PlanLocalShadows が選んだスロット番号、タイルは m_spotShadowTiles / m_pointShadowTiles。
        if ((!m_spotShadowLights.empty() || !m_pointShadowLights.empty()) && m_shadowMapManager.EnsureLocalShadowAtlas())
        {
            Resource& atlas = m_shadowMapManager.GetLocalShadowAtlas();
            auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(atlas.Get(), kShadowReadState, D3D12_RESOURCE_STATE_DEPTH_WRITE);
            cmdList->ResourceBarrier(1, &barrier);

            // アトラスは D16_UNORM DSV(EnsureLocalShadowAtlas 参照)のため、
            // D32_FLOAT 前提の通常 Shadow PSO のままでは DSVフォーマット不一致になる。専用 D16 版へ切り替える。
            cmdList->SetPipelineState(useTessellationPath
                ? pipelineStateCache.GetTessellationShadowD16PipelineState()
                : pipelineStateCache.GetShadowD16PipelineState());
            const CpuDescriptorHandle atlasDsv = m_shadowMapManager.GetLocalShadowAtlasDsv();
            cmdList->OMSetRenderTargets(0, nullptr, FALSE, &atlasDsv);

            // Clears and draws one square tile; the viewport maps the light's NDC onto it.
            const auto renderTile = [&](uint32_t x, uint32_t y, uint32_t size, const ShadowPassContext& ctx) {
                const Viewport vp = { static_cast<float>(x), static_cast<float>(y),
                                      static_cast<float>(size), static_cast<float>(size), 0.0f, 1.0f };
                const Rect rect = { static_cast<LONG>(x), static_cast<LONG>(y),
                                    static_cast<LONG>(x + size), static_cast<LONG>(y + size) };
                cmdList->RSSetViewports(1, &vp);
                cmdList->RSSetScissorRects(1, &rect);
                cmdList->ClearDepthStencilView(atlasDsv, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0, 1, &rect);
                if (drawCallback) {
                    drawCallback(ctx);
                    invokeSkinnedShadowDraw(ctx, true);
                }
            };

            for (size_t shadowIndex = 0; shadowIndex < m_spotShadowLights.size() && shadowIndex < m_spotShadowTiles.size(); ++shadowIndex) {
                // The list can change between UpdateFrameLighting and here only by a bug, but an
                // out-of-range index would read freed memory; skip rather than trust it.
                if (m_spotShadowLights[shadowIndex] >= m_spotLights.size()) {
                    continue;
                }
                const auto& sl = m_spotLights[m_spotShadowLights[shadowIndex]];
                const float spotPos[3] = { sl.pos[0], sl.pos[1], sl.pos[2] };
                ShadowPassContext spotContext{};
                Math::BuildSpotLightViewProjection(sl.yaw, sl.pitch, spotPos,
                                                   sl.outerAngle, 0.1f, sl.range,
                                                   spotContext.lightViewProjection);
                spotContext.d16Target = true;
                spotContext.allowAlphaMaskPipeline = !useTessellationPath;
                const LocalShadowAtlas::Placement& tile = m_spotShadowTiles[shadowIndex];
                renderTile(tile.x, tile.y, tile.tileSize, spotContext);
            }

            for (size_t shadowIndex = 0; shadowIndex < m_pointShadowLights.size() && shadowIndex < m_pointShadowTiles.size(); ++shadowIndex) {
                if (m_pointShadowLights[shadowIndex] >= m_pointLights.size()) {
                    continue;
                }
                const auto& pl = m_pointLights[m_pointShadowLights[shadowIndex]];
                const float pointPos[3] = { pl.pos[0], pl.pos[1], pl.pos[2] };
                const LocalShadowAtlas::Placement& block = m_pointShadowTiles[shadowIndex];
                for (uint32_t face = 0; face < ShadowMapManager::kPointShadowFaceCount; ++face) {
                    ShadowPassContext pointContext{};
                    Math::BuildCubeFaceViewProjection(pointPos, face, 0.1f, pl.range, pointContext.lightViewProjection);
                    pointContext.d16Target = true;
                    pointContext.allowAlphaMaskPipeline = !useTessellationPath;
                    // Face f sits at (f % 3, f / 3) in the 3 x 2 block (LightCB.hlsli LocalShadowAtlasTexCoord).
                    renderTile(block.x + (face % LocalShadowAtlas::kPointBlockColumns) * block.tileSize,
                               block.y + (face / LocalShadowAtlas::kPointBlockColumns) * block.tileSize,
                               block.tileSize, pointContext);
                }
            }

            barrier = CD3DX12_RESOURCE_BARRIER::Transition(atlas.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, kShadowReadState);
            cmdList->ResourceBarrier(1, &barrier);
        }
    }

    // =========================================================================
    // GetDirectionalLightSettings / SetDirectionalLightSettings
    // ディレクショナルライトのパラメータを一括取得・設定する。
    // ImGui UI から呼ばれる。
    // =========================================================================

} // namespace SasamiEngine::Renderer::Scene
