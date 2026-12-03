---
title: [レビュー] 依存違反: サンプルアプリ (PBRApp・WaveApp・PerfLabApp を含む) から出る依存 (9 件)
status: done
agent: claude
model: claude-opus-5-5
auto: true
priority: 2
created: 2026-12-02
updated: 2026-12-03
source: Work Hub レビュー地図 (2026-12-02T00:51:18+09:00)
review_nodes: cpp:SasamiEngine::Application::Diagnostics::CrowdCase, cpp:SasamiEngine::Application::Diagnostics::TextureUploadCase, cpp:SasamiEngine::Application::Debug::VoxelCloudState, cpp:SasamiEngine::Application::Diagnostics::GBufferDrawCase, cpp:SasamiEngine::Application::Input::WindTapGesture, cpp:SasamiEngine::Sample::PerfLab::PerfVariantResult, cpp:SasamiEngine::Sample::Wave::WindFoliage, cpp:SasamiEngine::Common::Ocean::CoastalWindField, cpp:SasamiEngine::Common::Ocean::OceanSurfaceMesh, cpp:SasamiEngine::Sample::PerfLab::FrameProfilerView, cpp:SasamiEngine::Sample::Wave::WaveApp, cpp:SasamiEngine::Sample::Cinema::SurfFoamParticles, cpp:SasamiEngine::Sample::Cinema::CinemaApp, cpp:SasamiEngine::Application::CinemaCharacter, cpp:SasamiEngine::Sample::Cinema::CinemaDayCycle, cpp:SasamiEngine::Sample::Cinema::LoopedRippleField, cpp:SasamiEngine::Sample::Cinema::SkyBakeResult, cpp:SasamiEngine::Sample::PerfLab::MeshQuantizeCase, cpp:SasamiEngine::Sample::Wave::FlipDiffuseParticles, cpp:SasamiEngine::Sample::Wave::FlipWaterSettings, cpp:SasamiEngine::Sample::Wave::FlipWaterSolver, cpp:SasamiEngine::Application::Internal::RendererAccess, cpp:SasamiEngine::Application::Input::WindTapGesture::Settings, cpp:SasamiEngine::Application::Diagnostics::PerfMetrics, cpp:SasamiEngine::Common::Math::Pcg32, cpp:SasamiEngine::Common::Ocean::CoastalWindSettings, cpp:SasamiEngine::Common::Ocean::OceanSurfaceStats, cpp:SasamiEngine::Common::Profiler::CpuFrameCapture, cpp:SasamiEngine::Common::Ocean::WindWaveSpectrumInfo, cpp:SasamiEngine::Common::Ocean::WindWaveSpectrumSettings, cpp:SasamiEngine::Renderer::Runtime::RenderEngine, cpp:SasamiEngine::Renderer::Clouds::VoxelCloudNoise, cpp:SasamiEngine::Sample::Cinema::Random, cpp:SasamiEngine::Application::SitPoseParams, cpp:SasamiEngine::Application::GltfSkinRig, cpp:SasamiEngine::Sample::Cinema::CinemaShot, cpp:SasamiEngine::Sample::Cinema::SunsetSkySettings, cpp:SasamiEngine::Sample::Cinema::DayCycleLight, cpp:SasamiEngine::Sample::Cinema::DayCycleSettings, cpp:SasamiEngine::Sample::Cinema::LoopedRippleStats, cpp:SasamiEngine::Sample::Cinema::SkyBakeRequest, cpp:SasamiEngine::Sample::Cinema::SunsetSky, cpp:SasamiEngine::Sample::Cinema::SurfFoamSettings, cpp:SasamiEngine::Sample::Cinema::SurfFoamStats, cpp:SasamiEngine::Sample::PerfLab::PerfSummary, cpp:SasamiEngine::Sample::PerfLab::VertexQuantizeBounds, cpp:SasamiEngine::Sample::PerfLab::VertexQuantizeError, cpp:SasamiEngine::Sample::Wave::FlipDiffuseSettings, cpp:SasamiEngine::Sample::Wave::FlipDiffuseStats, cpp:SasamiEngine::Sample::Wave::ColumnSizingSettings, cpp:SasamiEngine::Sample::Wave::OpticalLayerSettings, cpp:SasamiEngine::Sample::Wave::PressureSolveSettings, cpp:SasamiEngine::Sample::Wave::TallCellLayout, cpp:SasamiEngine::Sample::Wave::FlipWaterStats, cpp:SasamiEngine::Sample::Wave::WindFoliageSettings, cpp:SasamiEngine::Sample::Wave::WindFoliageStats, cpp:SasamiEngine::Sample::PBR::RenderPassBuilderUIEntry, cpp:SasamiEngine::Application::Runtime::ApplicationCore, cpp:SasamiEngine::Sample::Wave::PressureRow, cpp:SasamiEngine::Sample::Wave::Candidate, cpp:SasamiEngine::Sample::Wave::CellBasis, cpp:SasamiEngine::Sample::Wave::FlipCellGrid, cpp:SasamiEngine::Sample::Wave::QuadtreeColumnLayout, cpp:SasamiEngine::Sample::Wave::BasisEntry, cpp:SasamiEngine::Sample::PerfLab::PerfCaseRunner::Pending, cpp:SasamiEngine::Application::Diagnostics::IPerfCase
review_findings: f.segv.seg.samples|seg.application, f.segv.seg.samples|seg.common, f.segv.seg.samples|seg.renderer, f.segv.seg.samples|seg.sample-cinemaapp, f.segv.seg.samples|seg.sample-perflabapp, f.segv.seg.samples|seg.sample-waveapp, f.segv.seg.sample-pbrapp|seg.app-framework, f.segv.seg.sample-waveapp|seg.samples, f.segv.seg.sample-perflabapp|seg.samples
---

## 背景

同じセグメントから出る依存違反を束ねた。元側のコードを 1 回読んで、まとめて直す。

関係する指摘の 1 件ごとに、結果 (直した / 誤検知 / 見送り) と理由を本文に書く。

## 対象のクラス

- `CrowdCase` (セグメント: サンプルアプリ / 役割: 群衆のVAT性能ケース) — Source/Application/Diagnostics/CrowdCase.h:29
- `TextureUploadCase` (セグメント: サンプルアプリ / 役割: テクスチャアップロード性能ケース) — Source/Application/Diagnostics/TextureUploadCase.h:27
- `VoxelCloudState` (セグメント: サンプルアプリ / 役割: cloud.voxel コマンドの状態保持) — Source/Application/Debug/RemoteControl/VoxelCloudCommand.cpp:38
- `GBufferDrawCase` (セグメント: サンプルアプリ / 役割: GBufferパスGPU時間の性能ケース) — Source/Application/Diagnostics/GBufferDrawCase.h:38
- `WindTapGesture` (セグメント: サンプルアプリ / 役割: タップ/ドラッグを風源に変換) — Source/Application/Input/WindTapGesture.h:32
- `PerfVariantResult` (セグメント: サンプルアプリ / 役割: 変種ごとの計測結果値型) — Sample/PerfLabApp/PerfCaseRunner.h:14
- `WindFoliage` (セグメント: サンプルアプリ / 役割: 風に曲がる砂丘の草の生成と更新) — Sample/WaveApp/WindFoliage.h:49
- `CoastalWindField` (セグメント: サンプルアプリ / 役割: 海岸の解析的風場) — Source/Common/Ocean/CoastalWindField.h:32
- `OceanSurfaceMesh` (セグメント: サンプルアプリ / 役割: Gerstner変位の海面メッシュ) — Source/Common/Ocean/OceanSurfaceMesh.h:42
- `FrameProfilerView` (セグメント: サンプルアプリ / 役割: フレームプロファイラ表示) — Sample/PerfLabApp/FrameProfilerView.h:23
- `WaveApp` (セグメント: サンプルアプリ / 役割: 波レンダリング研究用のサンプルアプリ) — Sample/WaveApp/WaveApp.h:28
- `SurfFoamParticles` (セグメント: サンプルアプリ / 役割: Whitewater for the looping cinema sea, a) — Sample/CinemaApp/SurfFoamParticles.h:89
- `CinemaApp` (セグメント: サンプルアプリ / 役割: Cinemaサンプル本体) — Sample/CinemaApp/CinemaApp.h:35
- `CinemaCharacter` (セグメント: サンプルアプリ / 役割: VRoid キャラを座り姿勢で焼きシーンへ追加) — Sample/CinemaApp/CinemaCharacter.h:15
- `CinemaDayCycle` (セグメント: サンプルアプリ / 役割: 日周サイクルの光と空の評価) — Sample/CinemaApp/CinemaDayCycle.h:57
- `LoopedRippleField` (セグメント: サンプルアプリ / 役割: ループする波紋場) — Sample/CinemaApp/LoopedRippleField.h:39
- `SkyBakeResult` (セグメント: サンプルアプリ / 役割: 空ベイク結果の値型) — Sample/CinemaApp/CinemaSkyBaker.h:23
- `MeshQuantizeCase` (セグメント: サンプルアプリ / 役割: 頂点量子化性能ケース) — Sample/PerfLabApp/Cases/MeshQuantizeCase.h:19
- `FlipDiffuseParticles` (セグメント: サンプルアプリ / 役割: Spray, foam and air bubbles as a post-pr) — Sample/WaveApp/FlipDiffuseParticles.h:66
- `FlipWaterSettings` (セグメント: サンプルアプリ / 役割: FLIP水の設定値型) — Sample/WaveApp/FlipWaterSolver.h:29
- `FlipWaterSolver` (セグメント: サンプルアプリ / 役割: FLIP/PIC水ソルバ) — Sample/WaveApp/FlipWaterSolver.h:95
- `RendererAccess` (セグメント: Application / 役割: アプリからレンダラー内部への内部アクセサ) — Source/Application/Internal/RendererAccess.h:11
- `Settings` (セグメント: Application / 役割: 水霧シートの設定) — Source/Application/Input/WindTapGesture.h:35
- `PerfMetrics` (セグメント: Application / 役割: One measured run.) — Source/Application/Diagnostics/PerfCase.h:28
- `Pcg32` (セグメント: Common) — Source/Common/Math/Pcg32.h:9
- `CoastalWindSettings` (セグメント: Common / 役割: 沿岸風場の設定値) — Source/Common/Ocean/CoastalWindField.h:9
- `OceanSurfaceStats` (セグメント: Common / 役割: 海面メッシュの統計情報) — Source/Common/Ocean/OceanSurfaceMesh.h:27
- `CpuFrameCapture` (セグメント: Common / 役割: 1フレーム分のCPUゾーン記録) — Source/Common/Profiling/CpuZoneRecorder.h:28
- `WindWaveSpectrumInfo` (セグメント: Common / 役割: 風波スペクトルの算出情報) — Source/Common/Ocean/WindWaveSpectrum.h:33
- `WindWaveSpectrumSettings` (セグメント: Common / 役割: 風波スペクトルの設定値) — Source/Common/Ocean/WindWaveSpectrum.h:11
- `RenderEngine` (セグメント: Renderer / 役割: レンダラー本体の統括) — Source/Renderer/Runtime/Renderer.h:139
- `VoxelCloudNoise` (セグメント: Renderer / 役割: タイリング RGBA ノイズボリューム) — Source/Renderer/Clouds/VoxelCloudField.h:26
- `Random` (セグメント: Sample/CinemaApp / 役割: 泡パーティクル用の簡易乱数生成器) — Sample/CinemaApp/SurfFoamParticles.cpp:80
- `SitPoseParams` (セグメント: Sample/CinemaApp / 役割: Seated pose for a humanoid rig with VRoi) — Sample/CinemaApp/CinemaSitPose.h:13
- `GltfSkinRig` (セグメント: Sample/CinemaApp / 役割: glTF のノード・スキン・プリミティブのリグ集合) — Sample/CinemaApp/GltfSkinRig.h:37
- `CinemaShot` (セグメント: Sample/CinemaApp / 役割: The one shot of stage 1: a character sea) — Sample/CinemaApp/CinemaShot.h:10
- `SunsetSkySettings` (セグメント: Sample/CinemaApp / 役割: Stage 4d: a low-sun sky for the PV shot,) — Sample/CinemaApp/CinemaSunsetSky.h:16
- `DayCycleLight` (セグメント: Sample/CinemaApp / 役割: 日周サイクルのライト状態) — Sample/CinemaApp/CinemaDayCycle.h:43
- `DayCycleSettings` (セグメント: Sample/CinemaApp / 役割: Stage TD-1: time of day -> sun, moon, th) — Sample/CinemaApp/CinemaDayCycle.h:23
- `LoopedRippleStats` (セグメント: Sample/CinemaApp / 役割: ループ波紋フィールドの統計情報) — Sample/CinemaApp/LoopedRippleField.h:31
- `SkyBakeRequest` (セグメント: Sample/CinemaApp / 役割: 空ベイク要求のパラメータ) — Sample/CinemaApp/CinemaSkyBaker.h:13
- `SunsetSky` (セグメント: Sample/CinemaApp / 役割: 夕焼け空の色データ) — Sample/CinemaApp/CinemaSunsetSky.h:31
- `SurfFoamSettings` (セグメント: Sample/CinemaApp / 役割: サーフ泡パーティクルの設定) — Sample/CinemaApp/SurfFoamParticles.h:19
- `SurfFoamStats` (セグメント: Sample/CinemaApp / 役割: サーフ泡パーティクルの統計情報) — Sample/CinemaApp/SurfFoamParticles.h:57
- `PerfSummary` (セグメント: Sample/PerfLabApp / 役割: 性能計測の要約データ) — Sample/PerfLabApp/PerfStats.h:8
- `VertexQuantizeBounds` (セグメント: Sample/PerfLabApp / 役割: 頂点量子化の範囲情報) — Sample/PerfLabApp/Cases/VertexQuantizer.h:22
- `VertexQuantizeError` (セグメント: Sample/PerfLabApp / 役割: Largest dequantisation error over all ve) — Sample/PerfLabApp/Cases/VertexQuantizer.h:29
- `FlipDiffuseSettings` (セグメント: Sample/WaveApp / 役割: FLIP 拡散粒子の設定値) — Sample/WaveApp/FlipDiffuseParticles.h:18
- `FlipDiffuseStats` (セグメント: Sample/WaveApp / 役割: FLIP 拡散粒子の統計) — Sample/WaveApp/FlipDiffuseParticles.h:42
- `ColumnSizingSettings` (セグメント: Sample/WaveApp / 役割: カラムサイズ決定の設定値) — Sample/WaveApp/ColumnSizing.h:12
- `OpticalLayerSettings` (セグメント: Sample/WaveApp / 役割: 光学層サイズ決定の設定値) — Sample/WaveApp/OpticalLayerSizing.h:12
- `PressureSolveSettings` (セグメント: Sample/WaveApp / 役割: 圧力ソルブの設定値) — Sample/WaveApp/FlipPressureSystem.h:31
- `TallCellLayout` (セグメント: Sample/WaveApp / 役割: Tall cell のカラム配置) — Sample/WaveApp/TallCellPressureBasis.h:20
- `FlipWaterStats` (セグメント: Sample/WaveApp / 役割: FLIP 水ソルバの統計) — Sample/WaveApp/FlipWaterSolver.h:57
- `WindFoliageSettings` (セグメント: Sample/WaveApp / 役割: 風植生の設定値) — Sample/WaveApp/WindFoliage.h:14
- `WindFoliageStats` (セグメント: Sample/WaveApp / 役割: 風植生の統計) — Sample/WaveApp/WindFoliage.h:32

## 対象の関係

- `CrowdCase` → `RendererAccess` [呼び出し] 理由: appからRenderEngineを得るため — Source/Application/Diagnostics/CrowdCase.cpp:75
  - Source/Application/Diagnostics/CrowdCase.cpp:75 `Renderer::RenderEngine& renderer = Internal::RendererAccess::Get(m_app);`
  - Source/Application/Diagnostics/CrowdCase.cpp:107 `Renderer::Crowd::CrowdSystem& crowd = Internal::RendererAccess::Get(m_app).GetCrowdSystem();`
  - Source/Application/Diagnostics/CrowdCase.cpp:131 `Renderer::RenderEngine& renderer = Internal::RendererAccess::Get(m_app);`
- `TextureUploadCase` → `RendererAccess` [呼び出し] 理由: アップロード先デバイスを得るため — Source/Application/Diagnostics/TextureUploadCase.cpp:73
  - Source/Application/Diagnostics/TextureUploadCase.cpp:73 `if (!Internal::RendererAccess::Get(m_app).GetRhiDevice()) {`
  - Source/Application/Diagnostics/TextureUploadCase.cpp:152 `Renderer::RHI::IRHIDevice* device = Internal::RendererAccess::Get(m_app).GetRhiDevice();`
- `VoxelCloudState` → `RendererAccess` [呼び出し] 理由: ボクセル化結果をレンダラーから取るため — Source/Application/Debug/RemoteControl/VoxelCloudCommand.cpp:256
  - Source/Application/Debug/RemoteControl/VoxelCloudCommand.cpp:256 `const Renderer::Voxel::SceneVoxelization& vox = Internal::RendererAccess::GetSceneVoxelization(app);`
- `GBufferDrawCase` → `RendererAccess` [呼び出し] 理由: タイミング参照用 — Source/Application/Diagnostics/GBufferDrawCase.cpp:148
  - Source/Application/Diagnostics/GBufferDrawCase.cpp:148 `const Renderer::RenderEngine& renderer = Internal::RendererAccess::Get(m_app);`
- `WindTapGesture` → `Settings` [所有/コンポーネント] 理由: ジェスチャ設定を持つ — Source/Application/Input/WindTapGesture.h:58
  - Source/Application/Input/WindTapGesture.h:58 `Settings m_settings`
- `PerfVariantResult` → `PerfMetrics` [所有/コンポーネント] 理由: 初回計測値を持つ — Sample/PerfLabApp/PerfCaseRunner.h:16
  - Sample/PerfLabApp/PerfCaseRunner.h:16 `PerfMetrics cold`
- `WindFoliage` → `Pcg32` [呼び出し] — Sample/WaveApp/WindFoliage.cpp:141
  - Sample/WaveApp/WindFoliage.cpp:141 `const float x = m_settings.areaMin[0] + (m_settings.areaMax[0] - m_settings.areaMin[0]) * rng.NextFloat();`
  - Sample/WaveApp/WindFoliage.cpp:142 `const float z = m_settings.areaMin[1] + (m_settings.areaMax[1] - m_settings.areaMin[1]) * rng.NextFloat();`
  - Sample/WaveApp/WindFoliage.cpp:153 `blade.height = m_settings.heightMin + (m_settings.heightMax - m_settings.heightMin) * rng.NextFloat();`
- `CoastalWindField` → `CoastalWindSettings` [所有/コンポーネント] 理由: 値で設定を持つ — Source/Common/Ocean/CoastalWindField.h:45
  - Source/Common/Ocean/CoastalWindField.h:45 `CoastalWindSettings m_settings`
- `OceanSurfaceMesh` → `OceanSurfaceStats` [所有/コンポーネント] 理由: 値で統計を持つ — Source/Common/Ocean/OceanSurfaceMesh.h:67
  - Source/Common/Ocean/OceanSurfaceMesh.h:67 `OceanSurfaceStats m_stats`
- `FrameProfilerView` → `CpuFrameCapture` [所有/コンポーネント] 理由: 表示対象フレームを持つ — Sample/PerfLabApp/FrameProfilerView.h:68
  - Sample/PerfLabApp/FrameProfilerView.h:68 `Common::Profiler::CpuFrameCapture m_frame`
- `WaveApp` → `WindWaveSpectrumInfo` [所有/コンポーネント] 理由: スペクトル計算結果を表示・利用するため値で持つ — Sample/WaveApp/WaveApp.h:87
  - Sample/WaveApp/WaveApp.h:87 `WindWaveSpectrumInfo m_spectrumInfo`
- `WaveApp` → `WindWaveSpectrumSettings` [所有/コンポーネント] 理由: 波生成の入力設定をアプリ側で調整するため値で持つ — Sample/WaveApp/WaveApp.h:86
  - Sample/WaveApp/WaveApp.h:86 `WindWaveSpectrumSettings m_spectrumSettings`
- `CrowdCase` → `RenderEngine` [呼び出し] 理由: 群衆の有効化と状態退避のため — Source/Application/Diagnostics/CrowdCase.cpp:76
  - Source/Application/Diagnostics/CrowdCase.cpp:76 `Renderer::Crowd::CrowdSystem& crowd = renderer.GetCrowdSystem();`
  - Source/Application/Diagnostics/CrowdCase.cpp:84 `m_savedEnabled = renderer.GetCrowdEnabled();`
  - Source/Application/Diagnostics/CrowdCase.cpp:95 `renderer.SetCrowdEnabled(true);`
- `GBufferDrawCase` → `RenderEngine` [呼び出し] 理由: パス別GPU時間を読むため — Source/Application/Diagnostics/GBufferDrawCase.cpp:163
  - Source/Application/Diagnostics/GBufferDrawCase.cpp:163 `m_lastTimingFrame = renderer.GetGpuTimingFrameCounter();`
  - Source/Application/Diagnostics/GBufferDrawCase.cpp:170 `const uint64_t timingFrame = renderer.GetGpuTimingFrameCounter();`
  - Source/Application/Diagnostics/GBufferDrawCase.cpp:178 `for (const auto& scope : renderer.GetGpuPassTimings()) {`
- `VoxelCloudState` → `VoxelCloudNoise` [所有/コンポーネント] 理由: 雲の見た目パラメータを持つため — Source/Application/Debug/RemoteControl/VoxelCloudCommand.cpp:41
  - Source/Application/Debug/RemoteControl/VoxelCloudCommand.cpp:41 `Renderer::Clouds::VoxelCloudNoise noise`
- `SurfFoamParticles` → `Random` [呼び出し] 理由: 粒子の発生を確率的に決める — Sample/CinemaApp/SurfFoamParticles.cpp:264
  - Sample/CinemaApp/SurfFoamParticles.cpp:264 `if (rng.Next() < expected - float(n))`
  - Sample/CinemaApp/SurfFoamParticles.cpp:272 `const float angle = rng.Range(0.0f, 6.2831853f);`
  - Sample/CinemaApp/SurfFoamParticles.cpp:273 `const float r = 0.45f * std::sqrt(rng.Next());`
- `CinemaApp` → `SitPoseParams` [呼び出し] 理由: キャラの姿勢を切替えるため — Sample/CinemaApp/CinemaApp.cpp:831
  - Sample/CinemaApp/CinemaApp.cpp:831 `m_sitPose = m_characterOnGround ? SitPoseParams::HugKnees() : SitPoseParams{};`
  - Sample/CinemaApp/CinemaApp.cpp:2335 `m_sitPose = m_characterOnGround ? SitPoseParams::HugKnees() : SitPoseParams{};`
  - Sample/CinemaApp/CinemaApp.h:105 `SitPoseParams m_sitPose = SitPoseParams::HugKnees();`
- `CinemaCharacter` → `GltfSkinRig` [呼び出し] 理由: 座り姿勢のため骨ノードを引く — Sample/CinemaApp/CinemaCharacter.cpp:92
  - Sample/CinemaApp/CinemaCharacter.cpp:92 `const int leftHip = m_rig.FindNode("J_Bip_L_UpperLeg");`
  - Sample/CinemaApp/CinemaCharacter.cpp:93 `const int rightHip = m_rig.FindNode("J_Bip_R_UpperLeg");`
- `CinemaCharacter` → `GltfSkinRig` [所有/コンポーネント] 理由: 姿勢計算用のリグを値で持つ — Sample/CinemaApp/CinemaCharacter.h:35
  - Sample/CinemaApp/CinemaCharacter.h:35 `GltfSkinRig m_rig`
- `CinemaApp` → `SitPoseParams` [所有/コンポーネント] 理由: キャラ状態として持つ — Sample/CinemaApp/CinemaApp.h:105
  - Sample/CinemaApp/CinemaApp.h:105 `SitPoseParams m_sitPose`
- `CinemaApp` → `CinemaShot` [所有/コンポーネント] — Sample/CinemaApp/CinemaApp.h:125
  - Sample/CinemaApp/CinemaApp.h:125 `CinemaShot m_shot`
- `CinemaApp` → `SunsetSkySettings` [所有/コンポーネント] — Sample/CinemaApp/CinemaApp.h:153
  - Sample/CinemaApp/CinemaApp.h:153 `SunsetSkySettings m_skySettings`
- `CinemaDayCycle` → `DayCycleLight` [所有/コンポーネント] 理由: 評価の基準値として持つ — Sample/CinemaApp/CinemaDayCycle.h:81
  - Sample/CinemaApp/CinemaDayCycle.h:81 `DayCycleLight m_referenceLight`
- `CinemaDayCycle` → `DayCycleSettings` [所有/コンポーネント] 理由: 日周の条件を保持する — Sample/CinemaApp/CinemaDayCycle.h:78
  - Sample/CinemaApp/CinemaDayCycle.h:78 `DayCycleSettings m_settings`
- `LoopedRippleField` → `LoopedRippleStats` [所有/コンポーネント] 理由: 構成結果の統計を公開するため — Sample/CinemaApp/LoopedRippleField.h:55
  - Sample/CinemaApp/LoopedRippleField.h:55 `LoopedRippleStats m_stats`
- `SkyBakeResult` → `SkyBakeRequest` [所有/コンポーネント] 理由: 結果と対応づけるため — Sample/CinemaApp/CinemaSkyBaker.h:26
  - Sample/CinemaApp/CinemaSkyBaker.h:26 `SkyBakeRequest request`
- `SkyBakeResult` → `SunsetSky` [所有/コンポーネント] 理由: ベイク結果本体 — Sample/CinemaApp/CinemaSkyBaker.h:25
  - Sample/CinemaApp/CinemaSkyBaker.h:25 `SunsetSky sky`
- `SurfFoamParticles` → `SurfFoamSettings` [所有/コンポーネント] 理由: 挙動パラメータを持つ — Sample/CinemaApp/SurfFoamParticles.h:137
  - Sample/CinemaApp/SurfFoamParticles.h:137 `SurfFoamSettings m_settings`
- `SurfFoamParticles` → `SurfFoamStats` [所有/コンポーネント] 理由: 発生数などを記録 — Sample/CinemaApp/SurfFoamParticles.h:152
  - Sample/CinemaApp/SurfFoamParticles.h:152 `SurfFoamStats m_stats`
- `PerfVariantResult` → `PerfSummary` [所有/コンポーネント] 理由: CPU/GPU別に集計を持つ — Sample/PerfLabApp/PerfCaseRunner.h:18
  - Sample/PerfLabApp/PerfCaseRunner.h:18 `PerfSummary cpuMs`
  - Sample/PerfLabApp/PerfCaseRunner.h:19 `PerfSummary gpuMs`
- `MeshQuantizeCase` → `VertexQuantizeBounds` [所有/コンポーネント] 理由: 復元に必要な範囲を持つ — Sample/PerfLabApp/Cases/MeshQuantizeCase.h:40
  - Sample/PerfLabApp/Cases/MeshQuantizeCase.h:40 `VertexQuantizeBounds m_bounds`
- `MeshQuantizeCase` → `VertexQuantizeError` [所有/コンポーネント] 理由: 精度評価の結果を持つ — Sample/PerfLabApp/Cases/MeshQuantizeCase.h:41
  - Sample/PerfLabApp/Cases/MeshQuantizeCase.h:41 `VertexQuantizeError m_error`
- `FlipDiffuseParticles` → `FlipDiffuseSettings` [所有/コンポーネント] 理由: 値で設定を持つ — Sample/WaveApp/FlipDiffuseParticles.h:90
  - Sample/WaveApp/FlipDiffuseParticles.h:90 `FlipDiffuseSettings m_settings`
- `FlipDiffuseParticles` → `FlipDiffuseStats` [所有/コンポーネント] 理由: 値で統計を持つ — Sample/WaveApp/FlipDiffuseParticles.h:91
  - Sample/WaveApp/FlipDiffuseParticles.h:91 `FlipDiffuseStats m_stats`
- `FlipWaterSettings` → `ColumnSizingSettings` [所有/コンポーネント] 理由: ソルバ設定を一まとめにする — Sample/WaveApp/FlipWaterSolver.h:50
  - Sample/WaveApp/FlipWaterSolver.h:50 `ColumnSizingSettings sizing`
- `FlipWaterSettings` → `OpticalLayerSettings` [所有/コンポーネント] 理由: ソルバ設定を一まとめにする — Sample/WaveApp/FlipWaterSolver.h:48
  - Sample/WaveApp/FlipWaterSolver.h:48 `OpticalLayerSettings opticalLayers`
- `FlipWaterSettings` → `PressureSolveSettings` [所有/コンポーネント] 理由: ソルバ設定を一まとめにする — Sample/WaveApp/FlipWaterSolver.h:51
  - Sample/WaveApp/FlipWaterSolver.h:51 `PressureSolveSettings pressure`
- `FlipWaterSolver` → `TallCellLayout` [呼び出し] 理由: 柱ごとの情報を引くため — Sample/WaveApp/FlipWaterSolver.cpp:617
  - Sample/WaveApp/FlipWaterSolver.cpp:617 `const TallCellColumn& col = m_layout.At(i, k);`
- `FlipWaterSolver` → `FlipWaterStats` [所有/コンポーネント] 理由: ステップ結果を公開するため — Sample/WaveApp/FlipWaterSolver.h:158
  - Sample/WaveApp/FlipWaterSolver.h:158 `FlipWaterStats m_stats`
- `FlipWaterSolver` → `TallCellLayout` [所有/コンポーネント] 理由: ソルバの格子構造として持つ — Sample/WaveApp/FlipWaterSolver.h:165
  - Sample/WaveApp/FlipWaterSolver.h:165 `TallCellLayout m_layout`
- `WindFoliage` → `WindFoliageSettings` [所有/コンポーネント] 理由: 本数や剛性などを値でまとめて持つため — Sample/WaveApp/WindFoliage.h:77
  - Sample/WaveApp/WindFoliage.h:77 `WindFoliageSettings m_settings`
- `WindFoliage` → `WindFoliageStats` [所有/コンポーネント] 理由: 更新結果をデバッグ表示に出すため値で持つ — Sample/WaveApp/WindFoliage.h:80
  - Sample/WaveApp/WindFoliage.h:80 `WindFoliageStats m_stats`

## 関係する指摘

- [中] サンプルアプリ から Application への依存は、決まりで許可されていない (6 本) — 例: CrowdCase→RendererAccess / TextureUploadCase→RendererAccess / VoxelCloudState→RendererAccess
- [中] サンプルアプリ から Common への依存は、決まりで許可されていない (6 本) — 例: WindFoliage→Pcg32 / CoastalWindField→CoastalWindSettings / OceanSurfaceMesh→OceanSurfaceStats
- [中] サンプルアプリ から Renderer への依存は、決まりで許可されていない (3 本) — 例: CrowdCase→RenderEngine / GBufferDrawCase→RenderEngine / VoxelCloudState→VoxelCloudNoise
- [中] サンプルアプリ から Sample/CinemaApp への依存は、決まりで許可されていない (14 本) — 例: SurfFoamParticles→Random / CinemaApp→SitPoseParams / CinemaCharacter→GltfSkinRig
- [中] サンプルアプリ から Sample/PerfLabApp への依存は、決まりで許可されていない (3 本) — 例: PerfVariantResult→PerfSummary / MeshQuantizeCase→VertexQuantizeBounds / MeshQuantizeCase→VertexQuantizeError
- [中] サンプルアプリ から Sample/WaveApp への依存は、決まりで許可されていない (10 本) — 例: FlipDiffuseParticles→FlipDiffuseSettings / FlipDiffuseParticles→FlipDiffuseStats / FlipWaterSettings→ColumnSizingSettings

## やること

- 背景のコメントに沿って直す。下のセグメントの決まりから外れる依存を作らない。

## セグメントの決まり

- サンプルアプリ (seg.samples): PBR/Cinema/Wave/Fluid/Crowd/PerfLab/Toon などの IApplication 実装とその専用ロジック。 依存してよい先 = 基盤ユーティリティ, レンダラー中核リソース・シーン, GPU/CPU シミュレーション・ボクセル, RenderGraph とレンダーパス, レンダラーランタイム, アプリケーションフレームワーク, エディタ・デバッグツール, RHI・バックエンド
- Application (seg.application):  依存してよい先 = (未設定)
- Common (seg.common):  依存してよい先 = (未設定)
- Renderer (seg.renderer):  依存してよい先 = (未設定)
- Sample/CinemaApp (seg.sample-cinemaapp):  依存してよい先 = (未設定)
- Sample/PerfLabApp (seg.sample-perflabapp):  依存してよい先 = (未設定)
- Sample/WaveApp (seg.sample-waveapp):  依存してよい先 = (未設定)

## 完了条件

- 上の関係が、コメントの意図どおりに変わっている (変えたファイルと行を本文に書く)。
- ビルドが通る。
- Work Hub のレビュー地図で「構造を読む」をやり直すと、該当の線が変わっている。

## 追加で束ねた指摘 (2026-12-03)

## 元のタスク: `20261201-applicationcore-2.md` — [レビュー] Sample/PBRApp から アプリケーションフレームワーク への依存は、決まりで許可されていない (1 本)

### 背景

Sample/PBRApp から アプリケーションフレームワーク への依存は、決まりで許可されていない (1 本)

例: RenderPassBuilderUIEntry→ApplicationCore

(指摘の種類: segment_violation、重さ: 中)

### 対象のクラス

- `RenderPassBuilderUIEntry` (セグメント: Sample/PBRApp / 役割: レンダーパス構成UIの1項目を表す定義) — Sample/PBRApp/RenderingAppUIRendering.cpp:27
- `ApplicationCore` (セグメント: アプリケーションフレームワーク / 役割: アプリ全体を統括する中核クラス) — Source/Application/ApplicationCore.h:80

### 対象の関係

- `RenderPassBuilderUIEntry` → `ApplicationCore` [呼び出し] 理由: UIがアプリ本体から現在のパス列と機能の対応可否・非対応理由を取得して表示するため — Sample/PBRApp/RenderingAppUIRendering.cpp:73
  - Sample/PBRApp/RenderingAppUIRendering.cpp:73 `std::vector<ApplicationCore::RenderPassType> currentSequence = app.GetRenderPassSequence();`
  - Sample/PBRApp/RenderingAppUIRendering.cpp:83 `UI::Gate gate{app.IsRenderFeatureSupported(entry.feature), app.RenderFeatureUnsupportedReason(entry.feature)};`
  - Sample/PBRApp/RenderingAppUIRendering.cpp:83 `UI::Gate gate{app.IsRenderFeatureSupported(entry.feature), app.RenderFeatureUnsupportedReason(entry.feature)};`

### 関係する指摘

- [中] Sample/PBRApp から アプリケーションフレームワーク への依存は、決まりで許可されていない (1 本) — 例: RenderPassBuilderUIEntry→ApplicationCore

### やること

- 背景のコメントに沿って直す。下のセグメントの決まりから外れる依存を作らない。

### セグメントの決まり

- Sample/PBRApp (seg.sample-pbrapp):  依存してよい先 = (未設定)
- アプリケーションフレームワーク (seg.app-framework): ApplicationCore、起動、オブジェクト/コンポーネント/ECS、ローダ、入力、UI 基盤、ビューポート、ゲームプレイ部品。 依存してよい先 = 基盤ユーティリティ, レンダラー中核リソース・シーン, GPU/CPU シミュレーション・ボクセル, RenderGraph とレンダーパス, レンダラーランタイム, RHI・バックエンド

### 完了条件

- 上の関係が、コメントの意図どおりに変わっている (変えたファイルと行を本文に書く)。
- ビルドが通る。
- Work Hub のレビュー地図で「構造を読む」をやり直すと、該当の線が変わっている。

## 元のタスク: `20261201-basisentry.md` — [レビュー] Sample/WaveApp から サンプルアプリ への依存は、決まりで許可されていない (3 本)

### 背景

Sample/WaveApp から サンプルアプリ への依存は、決まりで許可されていない (3 本)

例: PressureRow→FlipCellGrid / Candidate→QuadtreeColumnLayout / CellBasis→BasisEntry

(指摘の種類: segment_violation、重さ: 中)

### 対象のクラス

- `PressureRow` (セグメント: Sample/WaveApp / 役割: 一様格子圧力方程式の 1 行(6 近傍)) — Sample/WaveApp/FlipPressureUniform.cpp:15
- `Candidate` (セグメント: Sample/WaveApp / 役割: 四分木カラムレイアウトの候補セル/葉の評価用構造) — Sample/WaveApp/QuadtreeColumnLayout.cpp:12
- `CellBasis` (セグメント: Sample/WaveApp / 役割: Tall cell 圧力基底のセル単位の基底情報) — Sample/WaveApp/TallCellPressureBasis.cpp:19
- `FlipCellGrid` (セグメント: サンプルアプリ / 役割: Cell classification of the FLIP water gr) — Sample/WaveApp/FlipPressureSystem.h:19
- `QuadtreeColumnLayout` (セグメント: サンプルアプリ / 役割: Horizontal quadtree over the nx * nz col) — Sample/WaveApp/QuadtreeColumnLayout.h:21
- `BasisEntry` (セグメント: サンプルアプリ / 役割: 背の高いセル圧力基底の補助) — Sample/WaveApp/TallCellPressureBasis.cpp:13

### 対象の関係

- `PressureRow` → `FlipCellGrid` [呼び出し] 理由: 流体セル判定と行割当のため格子を参照するため — Sample/WaveApp/FlipPressureUniform.cpp:32
  - Sample/WaveApp/FlipPressureUniform.cpp:32 `return cells.At(uint32_t(x), uint32_t(y), uint32_t(z));`
  - Sample/WaveApp/FlipPressureUniform.cpp:38 `cellToRow.assign(cells.CellCount(), -1);`
  - Sample/WaveApp/FlipPressureUniform.cpp:48 `if (cells.At(x, y, z) != FlipCell::Fluid)`
- `Candidate` → `QuadtreeColumnLayout` [呼び出し] 理由: 隣接セルの葉レベルをレイアウトから引いて分割可否を判定するため — Sample/WaveApp/QuadtreeColumnLayout.cpp:254
  - Sample/WaveApp/QuadtreeColumnLayout.cpp:254 `const uint32_t level = layout.leaves[layout.LeafAt(x, z)].level;`
  - Sample/WaveApp/QuadtreeColumnLayout.cpp:257 `const uint32_t other = layout.leaves[layout.LeafAt(x + 1, z)].level;`
  - Sample/WaveApp/QuadtreeColumnLayout.cpp:265 `const uint32_t other = layout.leaves[layout.LeafAt(x, z + 1)].level;`
- `CellBasis` → `BasisEntry` [所有/コンポーネント] 理由: セル基底が BasisEntry を値で持つ構成のため — Sample/WaveApp/TallCellPressureBasis.cpp:21
  - Sample/WaveApp/TallCellPressureBasis.cpp:21 `BasisEntry e`

### 関係する指摘

- [中] Sample/WaveApp から サンプルアプリ への依存は、決まりで許可されていない (3 本) — 例: PressureRow→FlipCellGrid / Candidate→QuadtreeColumnLayout / CellBasis→BasisEntry

### やること

- 背景のコメントに沿って直す。下のセグメントの決まりから外れる依存を作らない。

### セグメントの決まり

- Sample/WaveApp (seg.sample-waveapp):  依存してよい先 = (未設定)
- サンプルアプリ (seg.samples): PBR/Cinema/Wave/Fluid/Crowd/PerfLab/Toon などの IApplication 実装とその専用ロジック。 依存してよい先 = 基盤ユーティリティ, レンダラー中核リソース・シーン, GPU/CPU シミュレーション・ボクセル, RenderGraph とレンダーパス, レンダラーランタイム, アプリケーションフレームワーク, エディタ・デバッグツール, RHI・バックエンド

### 完了条件

- 上の関係が、コメントの意図どおりに変わっている (変えたファイルと行を本文に書く)。
- ビルドが通る。
- Work Hub のレビュー地図で「構造を読む」をやり直すと、該当の線が変わっている。

## 元のタスク: `20261201-iperfcase.md` — [レビュー] Sample/PerfLabApp から サンプルアプリ への依存は、決まりで許可されていない (1 本)

### 背景

Sample/PerfLabApp から サンプルアプリ への依存は、決まりで許可されていない (1 本)

例: Pending→IPerfCase

(指摘の種類: segment_violation、重さ: 中)

### 対象のクラス

- `Pending` (セグメント: Sample/PerfLabApp / 役割: 実行待ちの性能ケース保持体) — Sample/PerfLabApp/PerfCaseRunner.h:61
- `IPerfCase` (セグメント: サンプルアプリ / 役割: 性能ケースの抽象インターフェース) — Source/Application/Diagnostics/PerfCase.h:45

### 対象の関係

- `Pending` → `IPerfCase` [参照 (弱/アセット)] 理由: Pendingが所有せず、実行対象のIPerfCaseを指すため参照で持つ — Sample/PerfLabApp/PerfCaseRunner.h:63
  - Sample/PerfLabApp/PerfCaseRunner.h:63 `IPerfCase perfCase`

### 関係する指摘

- [中] Sample/PerfLabApp から サンプルアプリ への依存は、決まりで許可されていない (1 本) — 例: Pending→IPerfCase

### やること

- 背景のコメントに沿って直す。下のセグメントの決まりから外れる依存を作らない。

### セグメントの決まり

- Sample/PerfLabApp (seg.sample-perflabapp):  依存してよい先 = (未設定)
- サンプルアプリ (seg.samples): PBR/Cinema/Wave/Fluid/Crowd/PerfLab/Toon などの IApplication 実装とその専用ロジック。 依存してよい先 = 基盤ユーティリティ, レンダラー中核リソース・シーン, GPU/CPU シミュレーション・ボクセル, RenderGraph とレンダーパス, レンダラーランタイム, アプリケーションフレームワーク, エディタ・デバッグツール, RHI・バックエンド

### 完了条件

- 上の関係が、コメントの意図どおりに変わっている (変えたファイルと行を本文に書く)。
- ビルドが通る。
- Work Hub のレビュー地図で「構造を読む」をやり直すと、該当の線が変わっている。

## 結果 (2026-12-03)

9 件の指摘はどれも誤検知と判断した。コードは変えていない。線の両端は同じフォルダか、決まりで依存してよい先にある。原因は Work Hub のセグメント分けで、同じ場所のクラスが 2 つのセグメントに割り振られている。

- `Source/Application/` のクラスは「Application」と「サンプルアプリ」に分かれている。CrowdCase / TextureUploadCase / GBufferDrawCase / WindTapGesture も AppFramework のクラスである (AppFramework.vcxproj:648,650,663,674、namespace `SasamiEngine::Application::Diagnostics` / `::Input`)。
- IPerfCase と PerfMetrics も「サンプルアプリ」側に入っている。実際は `Source/Application/Diagnostics/PerfCase.h:28,45` にある。
- `Source/Common/Ocean/` のクラスは「Common」と「サンプルアプリ」に分かれている。CoastalWindField と OceanSurfaceMesh がそれに当たる。
- `Sample/<App>/` の中は「サンプルアプリ」と「Sample/<App>」に分かれている。

`Source/` から `Sample/` を include する箇所は無く、逆向きの依存も無い (`grep -rn '#include "\(Sample\|CinemaApp\|WaveApp\|PerfLabApp\)' Source` が 0 件)。`Source/Common/Ocean/` は Common の中だけを include している (Common/Jobs/ParallelFor.h、Common/Meshes/Mesh.h と同じフォルダ内)。

### 指摘ごとの結果

- f.segv.seg.samples|seg.application: 誤検知。元側の CrowdCase / TextureUploadCase / GBufferDrawCase / VoxelCloudState / WindTapGesture は AppFramework にある。先の RendererAccess (`Source/Application/Internal/RendererAccess.h:11`) は同じ AppFramework 内の型である。WindTapGesture→Settings は自分の入れ子の型 (`Source/Application/Input/WindTapGesture.h:35`) である。PerfVariantResult→PerfMetrics (`Sample/PerfLabApp/PerfCaseRunner.h:16`) は、サンプルからアプリケーションフレームワークへの依存で、決まりで許されている。
- f.segv.seg.samples|seg.common: 誤検知。WindFoliage→Pcg32 は、サンプルから基盤ユーティリティ (`Source/Common/Math/Pcg32.h:9`) への依存で、許されている。CoastalWindField→CoastalWindSettings と OceanSurfaceMesh→OceanSurfaceStats は同じヘッダー内の値型である。FrameProfilerView→CpuFrameCapture (`Sample/PerfLabApp/FrameProfilerView.h:68`) と WaveApp→WindWaveSpectrum* (`Sample/WaveApp/WaveApp.h:86-87`) も、サンプルから Common への依存である。
- f.segv.seg.samples|seg.renderer: 誤検知。CrowdCase / GBufferDrawCase→RenderEngine と VoxelCloudState→VoxelCloudNoise は、AppFramework からレンダラーランタイム・雲への依存である。アプリケーションフレームワークの決まりで許されている。
- f.segv.seg.samples|seg.sample-cinemaapp: 誤検知。14 本とも `Sample/CinemaApp/` の中の依存である (例 `Sample/CinemaApp/CinemaCharacter.h:35` `GltfSkinRig m_rig`)。
- f.segv.seg.samples|seg.sample-perflabapp: 誤検知。3 本とも `Sample/PerfLabApp/` の中の依存である。
- f.segv.seg.samples|seg.sample-waveapp: 誤検知。10 本とも `Sample/WaveApp/` の中の依存である (例 `Sample/WaveApp/FlipWaterSolver.h:165` `TallCellLayout m_layout`)。
- f.segv.seg.sample-pbrapp|seg.app-framework (元 20261201-applicationcore-2): 誤検知。PBRApp の UI が ApplicationCore のパス列と機能の対応可否を読んでいる (`Sample/PBRApp/RenderingAppUIRendering.cpp:73,83`)。サンプルからアプリケーションフレームワークへの依存で、許されている。Sample/PBRApp の行き先が「(未設定)」になっているのが原因である。
- f.segv.seg.sample-waveapp|seg.samples (元 20261201-basisentry): 誤検知。PressureRow→FlipCellGrid、Candidate→QuadtreeColumnLayout、CellBasis→BasisEntry は、どれも `Sample/WaveApp/` の中の依存である。
- f.segv.seg.sample-perflabapp|seg.samples (元 20261201-iperfcase): 誤検知。Pending→IPerfCase (`Sample/PerfLabApp/PerfCaseRunner.h:63` `IPerfCase* perfCase`) の先は `Source/Application/Diagnostics/PerfCase.h:45` で、アプリケーションフレームワークにある。

見送った点が 1 つある。`Source/Application/Diagnostics/` の性能ケースを使うのは PerfLabApp だけである (RendererBenchmarks.h を include するのは `Sample/PerfLabApp/PerfLabApp.cpp:3` だけ)。これを Sample/PerfLabApp へ移すかは依存違反とは別の設計判断なので、ここでは手を付けていない。

### 完了条件の状態

- 関係の変化: コードの変更は無い。線を消すには、Work Hub のセグメント定義を直す必要がある。定義はリポジトリの外にある (`seg.samples` などの文字列はリポジトリ内で見つからなかった)。
- ビルド: コードを変えていないので、流していない。
- レビュー地図: この環境からは見られないので未確認。

## 判断してほしいこと

### この 9 件の誤検知をどう片付けますか
- [x] Work Hub のセグメント定義を直す (Source/Application と Source/Common/Ocean を「サンプルアプリ」から外す。Sample/<App> のセグメントは「サンプルアプリ」に統合するか、サンプルアプリと同じ依存先を許可する)。直したらこのタスクを done にする
- [ ] 誤検知として記録して、このタスクを done にする (セグメント定義は変えない)
- [ ] 今は進めない

## 回答 (2026-12-03 01:23、Work Hub から)

- この 9 件の誤検知をどう片付けますか: Work Hub のセグメント定義を直す (Source/Application と Source/Common/Ocean を「サンプルアプリ」から外す。Sample/<App> のセグメントは「サンプルアプリ」に統合するか、サンプルアプリと同じ依存先を許可する)。直したらこのタスクを done にする

## 対応 (2026-12-03、回答を受けて)

Work Hub のセグメント定義を、プロジェクト側の設定 `.claude/review-map.json` で直した。リポジトリのコードは変えていない。

- 原因: Claude の割り当て (Work Hub の `data/review/SasamiRenderer-0aaaa2c7/notes.json` の `assign`) が 600 クラスにしか付いていない。残りの 667 クラスは、フォルダ名から作られた仮のセグメント (seg.application / seg.common / seg.renderer / seg.sample-<app> など、`allowed` が空) に入っていた。さらに、Source/Application/Diagnostics の性能ケース、WindTapGesture、VoxelCloudState、Source/Common/Ocean の 4 クラスが「サンプルアプリ」に割り当てられていた。
- 直し方: `.claude/review-map.json` の `pins` で、上の 667 クラスと誤って割り当てられた 13 クラスに Sample/ の全クラスを足した計 717 クラスを、フォルダの前方一致でセグメントに固定した。Sample/ はサンプルアプリ、Source/Application/{Debug,Editor,Tools} はエディタ・デバッグツール、それ以外の Source/Application はアプリケーションフレームワークに入れた。Source/Common/Ocean と Simulation は GPU/CPU シミュレーションに入れた。ほかのフォルダは、Claude の割り当ての多数派に合わせた (Common/Graphics・Meshes などはレンダラー中核、その他の Common は基盤ユーティリティ、Renderer/Passes・RenderGraph は RenderGraph、Runtime・Frame はランタイム、RHI・Backends は RHI、Voxel・Fluid・Crowd・Clouds・ParticleCharacter はシミュレーション、残りの Renderer はレンダラー中核)。
- 同じファイルの `segments` には、Work Hub が付けた 10 個のセグメント定義を写した。work-hub の `codemap/graph.py:389-391` は、pin の先が config に無いと `allowed: []` の仮セグメントを config として作る。`codemap/annotate.py:235-237` では config が Claude の定義に勝つので、写さないとすべての依存が違反になる。
- Sample/ は Claude の割り当てが付いているクラスも pin した。notes.json が無いまま「構造を読む」を流しても、同じアプリの中のクラスがサンプルアプリと seg.sample-<app> に分かれないようにするため。
- pins はクラスの id で固定している。新しく足したクラスや改名したクラスは、Claude の割り当てが付くまで仮のセグメントに戻る。Work Hub の pins はファイルパスの完全一致だけを見る (`codemap/annotate.py:207-212`)。フォルダの前方一致でセグメントを決めるには Work Hub 側の変更が要るので、ここでは手を付けていない。
- `notes.json` の `assign` は直していない。注釈の A パス (`codemap/annotate.py:847`) で丸ごと書き換わるので、pins のほうが残る。

### 指摘ごとの結果 (更新)

9 件とも直した。シナリオで、保存済みの graph.json と notes.json に review-map.json を載せて出し直した。9 件の指摘に載っていた依存線 47 本は、どれも同じセグメント内か、許可された組になる。

Source/ と Sample/ のセグメント違反は全体で 40 件から 4 件に減った。残った 4 件は今回の範囲の外で、元から出ていた指摘である。
- render-core→render-runtime、render-core→render-sim、render-graph→render-runtime: Claude の割り当て同士の違反で、そのまま残る。
- render-sim→app-framework (WaterFogSheet→Settings): 元の render-sim→application が名前だけ変わったもの。先が `WindTapGesture::Settings` になっているのは、Work Hub が `Settings` という名前を取り違えた誤検知と見ている (推測。WaterFogSheet 側の `Settings` を開いて確かめる)。

## 動作確認

1. `python .claude/scenarios/review-map-segment-pins.py` を流す。期待: 4 行とも OK、終了コード 0。Work Hub の本体 `D:/AI/work-hub` と、保存済みのレビューデータ `data/review/SasamiRenderer-0aaaa2c7/` を読む。
2. Work Hub のレビュー地図で「構造を読む」をやり直す (画面の操作なのでシナリオにしていない)。期待: 指摘の一覧に「サンプルアプリ から Application / Common / Renderer / Sample/CinemaApp / Sample/PerfLabApp / Sample/WaveApp」「Sample/PBRApp から アプリケーションフレームワーク」「Sample/WaveApp・Sample/PerfLabApp から サンプルアプリ」が出ない。CrowdCase と CoastalWindField はアプリケーションフレームワークと GPU/CPU シミュレーションに入っている。

## 動作確認の結果 (2026-12-03)

- `python .claude/scenarios/review-map-segment-pins.py`: 終了コード 0、PASS (約 0.4 秒)。2 回流して同じ結果だった。
  - OK 1 pins の先がすべて review-map.json の segments にある
  - OK 2 9 件の依存線 47 本が許可された組になる
  - OK 3 Source/Application と Common/Ocean がサンプルアプリに無い
  - OK 4 heuristic のクラスが残らない
  - OK 5 CrowdCase はアプリケーションフレームワーク、CoastalWindField はシミュレーション (今回シナリオに足した。手順 2 の後半をコマンドで判定するため)
  - 残りのセグメント違反は render-core→render-runtime、render-core→render-sim、render-graph→render-runtime、render-sim→app-framework の 4 件で、本文の記載と一致した。
- ビルド: `git diff --stat 4c0a1c2~1 HEAD -- Source Sample` が空で、このタスクのコミット (4c0a1c2、85fdbd0) はコードを変えていない。4c0a1c2 で消えた RendererGIBakeStep.cpp は f9ce4cb で戻っている。ビルドは流していない。

### ユーザーに確かめてほしいこと

- Work Hub のレビュー地図で「構造を読む」をやり直し、指摘の一覧に「サンプルアプリ から Application / Common / Renderer / Sample/CinemaApp / Sample/PerfLabApp / Sample/WaveApp」「Sample/PBRApp から アプリケーションフレームワーク」「Sample/WaveApp・Sample/PerfLabApp から サンプルアプリ」が出ないこと。シナリオは保存済みの graph.json / notes.json に設定を当てて出し直したもので、画面の再解析そのものは確かめていない。
