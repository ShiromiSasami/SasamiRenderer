#pragma once

// =============================================================================
// LightCBData.h
// GPU ライティング定数バッファのメモリレイアウト定義。
//
// シェーダー側の LightCB.hlsli（cbuffer LightCB : register(b1)）と
// バイト単位で完全一致する必要がある。
//
// LightSystem::UpdateFrameLighting() が毎フレームこの構造体を
// アップロードバッファに書き込み、GPU へ転送する。
// =============================================================================

#include <cstddef>
#include <cstdint>

namespace SasamiEngine::inline Renderer::Scene
{
    namespace LightCBLayout
    {
        // 拡散照明用球面調和（Spherical Harmonics）係数の本数。
        // L0 + L1 の 1+3=4 本ではなく L2 まで含む 9 本（SH2 次）を使用。
        constexpr size_t kDirectionalCascadeCount = 4u;

        // How many spot/point lights can cast shadows at once. They all share one shadow atlas
        // (LocalShadowAtlas.h), so the limit is constant-buffer space: each spot costs one matrix,
        // each point six. Lights beyond these counts still light the scene without occluding, and
        // LightSystem logs them. Must be mirrored in Shaders/Shared/Common/LightCB.hlsli.
        constexpr size_t kMaxSpotShadows = 32u;
        constexpr size_t kMaxPointShadows = 16u;
        // The cap before the atlas (`render.localshadowatlas off` keeps it for comparisons).
        constexpr size_t kLegacySpotShadows = 8u;
        constexpr size_t kLegacyPointShadows = 4u;
        constexpr size_t kDiffuseShCoefficientCount = 9u;

        // Clustered forward decals: one bit per decal in a uint mask, so at most 32. Mirrored in
        // Shaders/Shared/Common/LightCB.hlsli (CLUSTERED_DECAL_*).
        constexpr size_t kMaxClusteredDecals = 32u;
        constexpr size_t kDecalRowsPerDecal = 5u;
        constexpr size_t kDecalTilesX = 32u;
        constexpr size_t kDecalTilesY = 18u;
        constexpr size_t kDecalDepthBins = 32u;

        // =============================================================================
        // LightCBData
        // シェーダーの cbuffer LightCB（b1 レジスタ）に対応する CPU 側構造体。
        //
        // 【注意】D3D12 の定数バッファは 256 バイトアライン必須。
        //         LightSystem 側でアライン済みのアップロードバッファを確保している。
        // =============================================================================
        struct LightCBData
        {
            // シャドウマップ生成時に使用するライト視点のビュープロジェクション行列（列優先 4x4）。
            // ピクセルシェーダーでワールド座標をライトクリップ空間に変換し、
            // シャドウマップと深度比較するために使う。
            float lightVP[kDirectionalCascadeCount][16];

            // ディレクショナルライトの方向と強度。
            // xyz: ライト方向ベクトル（ワールド空間、正規化済み・ライトへ向かう方向）
            // w:   強度スカラー（ライトカラーに乗算される）
            float dirDir[4];

            // ディレクショナルライトの色。
            // rgb: 線形 RGB カラー
            // w:   ディレクショナルシャドウの供給元モード（LightSystem::UpdateFrameLighting が設定）。
            //      0 = ラスタライズカスケード（既存の複数カスケード選択/ブレンド処理をそのまま使う）
            //      1 = SWRT（ソフトウェアレイトレース）の安定カスケード1枚をそのままサンプルする
            //          （LightSystem::BuildStableDirectionalShadowPassContext によりカスケード数は
            //          1 に設定されるため、既存のカスケード選択ループがそのまま cascadeIndex=0 を
            //          選ぶ。シェーダー側の分岐は不要）
            //      2 = SWRT が有効だが今フレームの結果が信頼できない（未レンダリングのフォールバック
            //          テクスチャが束縛されている）。PBR_Shadow.hlsli 側でサンプルせず 1.0 を返す
            float dirColor[4];

            // ライト数カウント。
            // x: ポイントライトの数（最大 16）
            // y: スポットライトの数（最大 16）
            // zw: 未使用
            float lightCounts[4];

            // カメラのワールド空間座標。
            // xyz: ワールド座標
            // w:   未使用
            // シェーダーで視線ベクトルや反射方向の計算に使う。
            float cameraPos[4];
            float cameraPV[16];
            float invCameraPV[16];

            // Image-Based Lighting（IBL）パラメータ。
            // x: IBL 有効フラグ（1.0 = 有効）
            // y: IBL 全体強度スカラー
            // z: プリフィルタキューブマップの最大 Mip レベル数（粗さマッピングに使用）
            // w: 拡散 IBL に SH を使うか（1.0 = SH 使用、0.0 = キューブマップ直接サンプリング）
            float iblParams[4];

            // デバッグ表示モード。
            // x: 0=通常ライティング, 1=アルベド, 2=法線, 3=粗さ, 4=メタリック, 5=AO, 6=シャドウ
            // y: 直接光マイクロシャドウイング強度 [0,1]（Chan 2018 式、AO から光方向依存の遮蔽を近似）
            // zw: 未使用
            float debugParams[4];

            // シャドウマップのテクセルサイズ（PCF 用）。
            // x: 1 / シャドウマップ幅
            // y: 1 / シャドウマップ高さ
            // PCF（Percentage Closer Filtering）でサンプルオフセットを計算するために使う。
            float shadowParams[4];
            float shadowCascadeSplits[4];
            float shadowCascadeTexelSize[kDirectionalCascadeCount][4];
            float shadowCascadeParams[4];
            float contactShadowParams[4];

            // リフレクションテクスチャのパラメータ。
            // x: リフレクション有効フラグ（1.0 = 有効）
            // y: 反射強度スカラー
            // z: 描画幅（リフレクションテクスチャの UV 計算用）
            // w: 描画高さ
            float reflectionParams[4];

            // 拡散照明用の球面調和係数（9 本）。
            // 各係数は float4 で格納され xyz を使用（w は未使用）。
            // EvaluateDiffuseIrradianceFromSh() でスカイライトの拡散照明を効率的に評価する。
            float diffuseSh[kDiffuseShCoefficientCount][4];

            // シャドウを持つスポットライトのビュープロジェクション行列（行優先 4x4）。
            // 添字は SpotLightGPU::params.y の shadowIndex（-1 は影なし）と対応する。
            float spotLightVP[kMaxSpotShadows][16];

            // スポットシャドウのパラメータ。
            // x: 深度バイアス（セルフシャドウ防止）
            // y: ニアプレーン（参照用）
            // z: 有効フラグ（1.0 = シャドウ有効）
            // w: 未使用（タイルの大きさは spotShadowAtlasRect.w）
            float spotShadowParams[4];

            // シャドウを持つポイントライトのキューブ用ビュープロジェクション行列（行優先 4x4 × 6面）。
            // 第1添字は PointLightGPU::params.x の shadowIndex（-1 は影なし）。
            // 面インデックスの規約: 0:+X, 1:-X, 2:+Y, 3:-Y, 4:+Z, 5:-Z（Math::BuildCubeFaceViewProjection と一致）。
            float pointLightVP[kMaxPointShadows][6][16];

            // ポイントシャドウのパラメータ。
            // x: 深度バイアス（セルフシャドウ防止）
            // y: ニアプレーン（参照用）
            // z: 有効フラグ（1.0 = シャドウ有効）
            // w: 未使用（タイルの大きさは pointShadowAtlasRect.w）
            float pointShadowParams[4];

            // VSM シャドウのパラメータ。
            // x: シャドウモード（0/1=CSM系, 2=VSM 1cascade, 3=VSM 4cascade）
            // y: ライトブリーディング低減値 [0,1]（デフォルト 0.2）
            // z: 最小バリアンス（デフォルト 0.00002）
            // w: Layered VSM（1.0 = 深度を 2 層に分ける, 0.0 = 層なし）
            float vsmParams[4];

            // Cel shading controls, global rather than per-material: the GBuffer has no spare
            // channel to carry them per surface, and one consistent look across the scene is
            // what a toon style wants anyway. Only read when the surface selects ShadingModel::Toon.
            // x: band count, y: band edge softness, z: specular threshold, w: specular softness
            float toonParams[4];
            // x: rim strength, y: rim power, z: specular intensity, w: shadow floor (darkest band)
            float toonParams2[4];
            // x: ambient scale applied to indirect diffuse on Toon surfaces,
            // y: depth-rim width (px at 1 m, 0 disables), z: depth-rim threshold (m), w: depth-rim strength
            float toonParams3[4];

            // Inverted-hull outline. x: width in world units (0 disables), yzw: line colour.
            float toonOutline[4];

            // SDF face shadow (LightSystem::ToonFaceSettings). xyz: face forward (world, unit),
            // w: edge softness in threshold units.
            float toonFaceForward[4];
            // xyz: face right (world, unit; negate it to mirror the map), w: 1 = enabled.
            float toonFaceRight[4];

            // Toon hair angel ring (LightSystem::ToonHairSettings).
            // x/y: primary/secondary tangent shift, z/w: primary/secondary band width.
            float toonHairShift[4];
            // x: primary strength, y: secondary strength, z: edge softness, w: 1 = enabled.
            float toonHairStrength[4];
            // xyz: head up (world), w unused.
            float toonHairUp[4];
            // Front-hair screen-space shadow: x march length (m), y occluder thickness (m),
            // z strength (0..1), w 1 = enabled.
            float toonHairShadow[4];
            // Head sphere normals: xyz head centre (world), w sphere radius (m).
            float toonHeadSphere[4];
            // x blend toward the sphere normal (0..1), w 1 = enabled.
            float toonHeadNormal[4];
            // Screen-space toon outline (ToonEdge_PS, LightSystem::ToonEdgeSettings):
            // x depth threshold, y normal threshold, z width (px), w inner band (px).
            float toonEdge[4];
            // x Fresnel power, y Fresnel strength, z mode (0 hull, 1 Laplacian, 2 both),
            // w 1 = lines on StylizedPbr pixels too (StylizedPbrSettings::outline).
            float toonEdge2[4];
            // Hull outline width scaling (LightSystem::ToonOutlineScaleSettings): x width in pixels
            // (0 = fixed world width toonOutline.x), y max world width (m, 0 = no cap), zw unused.
            float toonOutline2[4];
            // P1 shadow tint (LightSystem::ToonSettings::shadowTint): xyz colour at the shadow floor, w unused.
            float toonShadowTint[4];
            // P2 shadow halftone (LightSystem::ToonSettings::halftone*): x ink strength (0 disables),
            // y cell size (px), z screen angle (rad), w pattern (0 dots, 1 lines).
            float toonHalftone[4];
            // Temporal upscaling (LightSystem::SetTextureMipBias): x material texture mip bias
            // (log2(render / output), 0 at full resolution), yzw unused.
            float temporalParams[4];
            // Directional cascade placement (ShadowMapManager::DirectionalShadowLayout, task
            // 20260829-todo144). Rect: (scaleU, scaleV, offsetU, offsetV) from the cascade's own UV
            // into the shadow texture. Info: x array slice, y PCF texel scale relative to
            // shadowParams.xy, z clamp margin in the cascade's UV (half a texel in the atlas so
            // filtering cannot read a neighbour), w unused. Identity (rect 1,1,0,0 / info c,1,0,0)
            // for the array layout and for the SWRT texture.
            float shadowCascadeAtlasRect[kDirectionalCascadeCount][4];
            float shadowCascadeAtlasInfo[kDirectionalCascadeCount][4];
            // ShadingModel::StylizedPbr (LightSystem::StylizedPbrSettings), global like the toon controls.
            // x terminator threshold, y terminator softness, z ramp blend (0 = Lambert), w rim strength.
            float stylizedPbrParams[4];
            // xyz shadow-side colour (fraction of the key light, 0 = none), w rim power.
            float stylizedPbrShadow[4];
            // Directional PCSS (LightSystem::SetDirectionalSourceAngleDegrees, `render.shadowsourceangle`).
            // x tan(half the light's angular diameter), 0 = fixed-radius PCF; y radius cap in the
            // cascade's texels; zw unused.
            float shadowSoftParams[4];
            // x 1 = the runtime AO texture carries the GTAO bent normal in .gba (Hi-Z tracker H4c;
            // LightSystem::SetRuntimeAoBentNormalActive, set each frame in EnsureAndImportFrameTargets);
            // y floor on the GI probe sky visibility of the sky ambient, lerp(y, 1, vis) (`render.skyambient min=`); zw unused.
            float runtimeAoParams[4];
            // Clustered forward decals (ClusteredDecals.h, `render.decal clustered`). x decal count (0 = off),
            // y depth-bin scale (bins / log(far / zNear)), z zNear of bin 0, w unused.
            float decalParams[4];
            // Per decal kDecalRowsPerDecal rows: world-to-decal X / Y / Z (xyz axis / size, w offset),
            // colour (rgb, a opacity), material (x roughness, y metallic, z normal strength, w shape).
            float decalRows[kMaxClusteredDecals * kDecalRowsPerDecal][4];
            // Bit i = decal i touches the screen tile (row-major, kDecalTilesX x kDecalTilesY, y down) /
            // the log-depth bin. A pixel evaluates tileMask[tile] & binMask[bin].
            uint32_t decalTileMask[kDecalTilesX * kDecalTilesY];
            uint32_t decalBinMask[kDecalDepthBins];
            // Area lights (PBR_AreaLight.hlsli, `light.area`): x light count in t25 (0 = off), yzw unused.
            float areaLightParams[4];
            // Screen-space subsurface scattering (`render.sss`, SubsurfaceBlur_PS.hlsl): x 1 = on, y largest
            // scattering radius in metres, z 1 = sun transmission through thin parts, w unused.
            float subsurfaceParams[4];
            // Where each shadowed light sits in the local shadow atlas (LocalShadowAtlas.h), indexed by
            // shadowIndex: x/y offset of the tile (spot) or of face 0 of the 3 x 2 face block (point) in atlas
            // UV, z tile edge / atlas edge, w tile edge in texels (PCF texel size). Point face f adds
            // (f % 3, f / 3) * z.
            float spotShadowAtlasRect[kMaxSpotShadows][4];
            float pointShadowAtlasRect[kMaxPointShadows][4];
        };
    }
}

namespace SasamiEngine::inline Renderer { using namespace Scene; }
