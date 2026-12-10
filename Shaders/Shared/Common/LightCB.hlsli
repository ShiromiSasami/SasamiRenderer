
// シャドウを持つスポット/ポイントライトの本数。LightCBData.h の
// kMaxSpotShadows / kMaxPointShadows と必ず一致させること。
#define MAX_SPOT_SHADOWS  32
#define MAX_POINT_SHADOWS 16
// =============================================================================
// LightCB.hlsli
// ライティング定数バッファの HLSL 定義。
//
// C++ 側の LightCBData.h（LightCBLayout::LightCBData）と
// バイト単位で一致している必要がある。
//
// 全てのライティングシェーダー（CookTorranceGGX_PS.hlsl, DeferredLighting_PS.hlsl, BasicShader.hlsl, SWRT_*, DXR など）
// がこのヘッダーをインクルードして照明データにアクセスする。
// =============================================================================

#ifndef SASAMI_LIGHT_CB_LAYOUT_INCLUDED
#define SASAMI_LIGHT_CB_LAYOUT_INCLUDED

// 拡散照明用球面調和係数の本数（L0 + L1 + L2 = 9 本）
#define DIFFUSE_SH_COEFFICIENT_COUNT 9
#define DIRECTIONAL_SHADOW_CASCADE_COUNT 4
// Clustered forward decals; must match kMaxClusteredDecals / kDecalRowsPerDecal / kDecalTiles* /
// kDecalDepthBins in LightCBData.h.
#define CLUSTERED_DECAL_MAX 32
#define CLUSTERED_DECAL_ROWS 5
#define CLUSTERED_DECAL_TILES_X 32
#define CLUSTERED_DECAL_TILES_Y 18
#define CLUSTERED_DECAL_DEPTH_BINS 32

// b1 レジスタに割り当てられるライティング定数バッファ。
// LightSystem::UpdateFrameLighting() が毎フレーム書き込む。
cbuffer LightCB : register(b1)
{
    // シャドウマップ生成時のライト視点ビュープロジェクション行列。
    // ピクセルシェーダーで頂点をライトクリップ空間へ変換し、
    // シャドウマップ深度と比較して遮蔽判定を行う。
    row_major float4x4 u_lightVP[DIRECTIONAL_SHADOW_CASCADE_COUNT];

    // ディレクショナルライト方向と強度。
    // xyz: ワールド空間でのライト方向（ライトへ向かう正規化ベクトル）
    // w:   強度スカラー（ライトカラーに乗算される）
    float4 u_dirDir;      // xyz: forward dir, w: intensity

    // ディレクショナルライト色。
    // rgb: 線形 RGB カラー
    // w:   ディレクショナルシャドウの供給元モード（LightCBData.h の dirColor コメント参照）
    //      0 = ラスタライズカスケード, 1 = SWRT（そのままサンプル可）, 2 = SWRT 信頼不可（1.0 を返す）
    float4 u_dirColor;    // rgb: color, w: directional shadow source mode

    // ライト数カウント。
    // x: ポイントライト数（StructuredBuffer の要素数）
    // y: スポットライト数
    // z: 1 = DeferredLighting は方向ライトのコンタクトシャドウをブラー済みマスク (t21) から読む
    // w: ディレクショナルライトの BRDF 近似モード（bit1 = 可視項近似, bit2 = Fresnel 近似。0 = 厳密）
    float4 u_lightCounts; // x: pointCount, y: spotCount, z: contact shadow mask active, w: directional BRDF approx bits

    // カメラのワールド座標。
    // xyz: カメラ位置（視線ベクトル・反射方向の計算に使用）
    // w:   未使用
    float4 u_cameraPos;   // xyz: camera world position
    row_major float4x4 u_cameraPV;
    row_major float4x4 u_invCameraPV; // inverse of u_cameraPV, for NDC → world reconstruction

    // Image-Based Lighting（IBL）パラメータ。
    // x: IBL 有効フラグ（1.0 = 有効、キューブマップ照明を適用する）
    // y: IBL 強度スカラー
    // z: プリフィルタキューブマップの最大 Mip レベル（粗さに応じたサンプリング用）
    // w: 拡散 IBL に球面調和を使うか（1.0 = SH 使用）
    float4 u_iblParams;   // x: IBL enable, y: intensity, z: prefilter max mip, w: diffuse SH enable

    // デバッグ表示モード。
    // x: 0=通常ライティング, 1=アルベド, 2=法線, 3=粗さ, 4=メタリック, 5=AO, 6=シャドウ
    float4 u_debugParams; // x: gbuffer debug view mode, y: direct-light micro-shadowing strength (Chan 2018), z: punctual light falloff mode (RendererEnums::PunctualLightFalloff, PUNCTUAL_FALLOFF_*), w: sky ambient intensity (0 = off)

    // シャドウマップのテクセルサイズ（PCF サンプリングオフセット計算用）。
    // x: 1.0 / シャドウマップ幅
    // y: 1.0 / シャドウマップ高さ
    float4 u_shadowParams; // x/y reserved, z: PCF disk radius (texels), w: AO min occlusion
    float4 u_shadowCascadeSplits;
    float4 u_shadowCascadeTexelSize[DIRECTIONAL_SHADOW_CASCADE_COUNT];
    float4 u_shadowCascadeParams; // x: shadow distance, y: blend fraction, z: normal bias, w: cascade count
    float4 u_contactShadowParams; // x: enable, y: march distance (world m), z: occluder thickness (world m), w: step count

    // リフレクションテクスチャのパラメータ。
    // x: リフレクション有効フラグ
    // y: 反射強度スカラー
    // z: 描画幅（スクリーン座標 → UV 変換用）
    // w: 描画高さ
    float4 u_reflectionParams; // x: reflection mode (0 off, 1 SWRT, 2 SSR), y: strength, z/w: screen size

    // 拡散照明用の球面調和係数（9 本）。
    // xyz に係数値を格納（w は未使用）。
    // PBR_IBL.hlsli の EvaluateDiffuseIrradianceFromSh() で参照される。
    float4 u_diffuseSh[DIFFUSE_SH_COEFFICIENT_COUNT];

    // スポットライト #0 のシャドウ用ビュープロジェクション行列。
    row_major float4x4 u_spotLightVP[MAX_SPOT_SHADOWS];

    // スポットシャドウのパラメータ。
    // x: 深度バイアス, y: 法線オフセット係数, z: 有効フラグ(1=有効), w: 未使用
    float4 u_spotShadowParams;

    // ポイントライト #0 のキューブシャドウマップ用ビュープロジェクション行列（6面）。
    // 面インデックスの規約: 0:+X, 1:-X, 2:+Y, 3:-Y, 4:+Z, 5:-Z。
    // [shadowIndex][face] ではなく [shadowIndex * 6 + face] と1次元で持つ。cbuffer 内の
    // 2次元行列配列に対して DXC の SPIR-V 出力が MatrixStride 装飾を落とし、不正なモジュールを
    // 生成するため（"must be explicitly laid out with MatrixStride decorations"）。1次元なら通る。
    // C++ 側の LightCBData::pointLightVP[kMaxPointShadows][6][16] とバイト配置は同一。
    row_major float4x4 u_pointLightVP[MAX_POINT_SHADOWS * 6];

    // ポイントシャドウのパラメータ。
    // x: 深度バイアス, y: 法線オフセット係数, z: 有効フラグ(1=有効), w: 未使用
    float4 u_pointShadowParams;

    // VSM シャドウのパラメータ。
    // x: シャドウモード (0/1=CSM系, 2=VSM 1cascade, 3=VSM 4cascade)
    // y: ライトブリーディング低減値 [0,1]
    // z: 最小バリアンス
    // w: Layered VSM (1 = 深度を 2 層に分ける, 0 = 層なし。ShadowVSM_PS.hlsl 参照)
    float4 u_vsmParams;

    // Cel shading controls. Global, not per-material -- see LightCBData.h.
    // x: band count, y: band edge softness, z: specular threshold, w: specular softness
    float4 u_toonParams;
    // x: rim strength, y: rim power, z: specular intensity, w: shadow floor (darkest band)
    float4 u_toonParams2;
    // x: ambient scale applied to indirect diffuse on Toon surfaces,
    // y: depth-rim width (px at 1 m, 0 disables), z: depth-rim threshold (m), w: depth-rim strength
    float4 u_toonParams3;

    // Inverted-hull outline. x: width in world units (0 disables), yzw: line colour.
    float4 u_toonOutline;

    // SDF face shadow. Forward xyz: face forward (world), w: edge softness.
    // Right xyz: face right (world; negated to mirror the map), w: 1 = enabled.
    float4 u_toonFaceForward;
    float4 u_toonFaceRight;

    // Toon hair angel ring (LightSystem::ToonHairSettings).
    // Shift: x/y primary/secondary tangent shift, z/w primary/secondary band width.
    // Strength: x primary (light colour), y secondary (albedo tint), z edge softness, w 1 = enabled.
    // Up xyz: head up in world space (strand direction before projection).
    float4 u_toonHairShift;
    float4 u_toonHairStrength;
    float4 u_toonHairUp;
    // Front-hair screen-space shadow (LightSystem::ToonHairShadowSettings):
    // x march length (m), y occluder thickness (m), z strength 0..1, w 1 = enabled.
    float4 u_toonHairShadow;
    // Head sphere normals (LightSystem::ToonHeadNormalSettings):
    // sphere xyz head centre (world), w radius (m); normal x blend 0..1, w 1 = enabled.
    float4 u_toonHeadSphere;
    float4 u_toonHeadNormal;
    // Screen-space toon outline (ToonEdge_PS): x depth threshold, y normal threshold, z width px, w inner band px;
    // edge2 x Fresnel power, y Fresnel strength, z mode (0 hull, 1 Laplacian, 2 both), w 1 = StylizedPbr lines too.
    float4 u_toonEdge;
    float4 u_toonEdge2;
    // Hull outline width scaling: x width px (0 = fixed world width u_toonOutline.x), y max world width (m, 0 = no cap).
    float4 u_toonOutline2;
    // P1 shadow tint: xyz colour multiplied in at the shadow floor, fading to 1 at the lit band; w unused.
    float4 u_toonShadowTint;
    // P2 shadow halftone: x ink strength (0 disables), y cell size px, z screen angle rad, w pattern (0 dots, 1 lines).
    float4 u_toonHalftone;
    // Temporal upscaling: x material texture mip bias (log2(render / output), 0 at full resolution), yzw unused.
    float4 u_temporalParams;
    // Directional cascade placement (see LightCBData::shadowCascadeAtlasRect / Info).
    // Rect: (scaleU, scaleV, offsetU, offsetV). Info: x slice, y PCF texel scale, z clamp margin.
    float4 u_shadowCascadeAtlasRect[DIRECTIONAL_SHADOW_CASCADE_COUNT];
    float4 u_shadowCascadeAtlasInfo[DIRECTIONAL_SHADOW_CASCADE_COUNT];
    // ShadingModel::StylizedPbr (see LightCBData.h): params x terminator threshold, y softness,
    // z ramp blend (0 = Lambert), w rim strength; shadow xyz shadow-side colour, w rim power.
    float4 u_stylizedPbrParams;
    float4 u_stylizedPbrShadow;
    // Directional PCSS (see LightCBData.h): x tan(half the light's angular diameter), 0 = fixed-radius
    // PCF; y radius cap in the cascade's texels.
    float4 u_shadowSoftParams;
    // Runtime AO (see LightCBData.h): x 1 = RuntimeAOTex carries the GTAO bent normal in .gba (AoBentNormal.hlsli);
    // y floor on the sky ambient's GI probe sky visibility, lerp(y, 1, vis).
    float4 u_runtimeAoParams;
    // Clustered forward decals (see LightCBData.h decal*, ClusteredDecal.hlsli): params x count, y depth-bin
    // scale, z zNear of bin 0; rows CLUSTERED_DECAL_ROWS per decal; one mask bit per decal per tile / bin.
    float4 u_decalParams;
    float4 u_decalRows[CLUSTERED_DECAL_MAX * CLUSTERED_DECAL_ROWS];
    uint4 u_decalTileMask[CLUSTERED_DECAL_TILES_X * CLUSTERED_DECAL_TILES_Y / 4];
    uint4 u_decalBinMask[CLUSTERED_DECAL_DEPTH_BINS / 4];
    // Area lights (see LightCBData.h, PBR_AreaLight.hlsli): x light count in t25 (0 = off).
    float4 u_areaLightParams;
    // Screen-space subsurface scattering (`render.sss`, SubsurfaceBlur_PS.hlsl): x 1 = on, y largest
    // scattering radius in metres (the GBuffer stores per-channel ratios of it), z 1 = sun transmission
    // through thin parts (DirectionalShadowThickness), w unused.
    float4 u_subsurfaceParams;
    // Local shadow atlas tiles by shadowIndex (see LightCBData.h): xy UV offset of the tile (spot) or of
    // face 0 of the 3 x 2 face block (point), z tile edge / atlas edge, w tile edge in texels.
    float4 u_spotShadowAtlasRect[MAX_SPOT_SHADOWS];
    float4 u_pointShadowAtlasRect[MAX_POINT_SHADOWS];
}

// Maps a spot / point face tile's own [0,1] UV into the local shadow atlas, clamped half a texel inside
// the tile so PCF taps and bilinear comparison never read a neighbouring tile.
float3 LocalShadowAtlasTexCoord(float2 tileUV, float4 rect, int face)
{
    const float margin = 0.5 / rect.w;
    const float2 uv = clamp(tileUV, margin, 1.0 - margin);
    const float2 faceOffset = float2(face % 3, face / 3) * rect.z;
    return float3(rect.xy + faceOffset + uv * rect.z, 0.0);
}

// Maps a cascade's own [0,1] UV to the ShadowMapTex coordinate (atlas rect + slice). In the array
// layout the rect is identity and the margin 0, so this returns float3(cascadeUV, cascade).
float3 ShadowCascadeTexCoord(float2 cascadeUV, int cascade)
{
    const float4 rect = u_shadowCascadeAtlasRect[cascade];
    const float4 info = u_shadowCascadeAtlasInfo[cascade];
    // Margin 0 (array / SWRT) leaves edge taps to the sampler's address mode as before.
    const float2 uv = (info.z > 0.0) ? clamp(cascadeUV, info.z, 1.0 - info.z) : cascadeUV;
    return float3(uv * rect.xy + rect.zw, info.x);
}

#endif
