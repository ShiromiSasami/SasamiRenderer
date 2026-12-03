---
title: [レビュー] VoxelCloudState が samples にある
status: done
agent: claude
model: claude-opus-5-5
auto: true
priority: 2
created: 2026-12-01
updated: 2026-12-03
source: Work Hub レビュー地図 (2026-12-01T20:09:55+09:00)
review_nodes: cpp:SasamiEngine::Application::Debug::VoxelCloudState
review_finding: f.claude.12
---

## 背景

VoxelCloudState が samples にある

VoxelCloudState は cloud.voxel デバッグコマンドの状態で、Source/Application/Debug/RemoteControl にある。セグメントは samples になっている。

(指摘の種類: misplaced、重さ: 中)

## 対象のクラス

- `VoxelCloudState` (セグメント: サンプルアプリ / 役割: cloud.voxel コマンドの状態保持) — Source/Application/Debug/RemoteControl/VoxelCloudCommand.cpp:37

## 関係する指摘

- [中] VoxelCloudState が samples にある — VoxelCloudState は cloud.voxel デバッグコマンドの状態で、Source/Application/Debug/RemoteControl にある。セグメントは samples になっている。

## やること

- 背景のコメントに沿って直す。下のセグメントの決まりから外れる依存を作らない。

## セグメントの決まり

- サンプルアプリ (seg.samples): PBR/Cinema/Wave/Fluid/Crowd/PerfLab/Toon などの IApplication 実装とその専用ロジック。 依存してよい先 = 基盤ユーティリティ, レンダラー中核リソース・シーン, GPU/CPU シミュレーション・ボクセル, RenderGraph とレンダーパス, レンダラーランタイム, アプリケーションフレームワーク, エディタ・デバッグツール, RHI・バックエンド

## 完了条件

- 上の関係が、コメントの意図どおりに変わっている (変えたファイルと行を本文に書く)。
- ビルドが通る。
- Work Hub のレビュー地図で「構造を読む」をやり直すと、該当の線が変わっている。

## 破棄

着手時に完了済みのため破棄

- 関係の変更: `.claude/review-map.json:154` で `cpp:SasamiEngine::Application::Debug::VoxelCloudState` が `seg.app-tools` (エディタ・デバッグツール、`.claude/review-map.json:90-92`) に固定されている。入れたのはコミット 4c0a1c2 (`git log -S'Application::Debug::VoxelCloudState' -- .claude/review-map.json` で確認)。作業ツリーの review-map.json は HEAD と同じ。
- ビルド: コードは変えておらず、review-map.json は Work Hub の設定なのでビルドに影響しない。
- 地図の線: 保存済みの graph.json では VoxelCloudState は seg.samples のまま (「構造を読む」の前のデータ) だが、Work Hub の `annotate._pin` に今の review-map.json を当てると `seg.app-tools` になる。`python .claude/scenarios/review-map-segment-pins.py` は全項目 OK、終了コード 0 (項目 3「Source/Application のクラスがサンプルアプリに無い」を含む)。Work Hub で「構造を読む」をやり直すと、f.claude.8 / f.segv.seg.samples|seg.application の線から外れる見込み (やり直しはここでは未実施)。

