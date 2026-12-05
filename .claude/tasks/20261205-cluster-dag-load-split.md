---
title: "クラスタ構築の DAG 読み込み段 (ClusterDagStore::Build、約 104ms) もフレームに分ける"
status: todo
agent: any
model: 
auto: false
priority: 3
created: 2026-12-05
updated: 2026-12-05
source: 20260906-todo103
---
## 背景
20260906-todo103 でクラスタ構築を `SceneSubmitter::StepClusterDagGpuBuild` の段階式にし、パックをメッシュ単位で 1 フレーム 4ms ずつ進めるようにした。
2026-12-05 の Release 実行 (`.claude/scenarios/cluster-build-spread.py`) では `[ClusterBuild] ready: 121 call(s), longest 104.3 ms; dags=104.2 pack=787.4 upload=12.3 pages=33.3 ms` で、残る最長の 1 フレームは DAG 読み込み段 (`ClusterDagStore::Build`、`ParallelFor` で全メッシュを一度に読む) になっている。

## やること
- `ClusterDagStore::Build` をメッシュ範囲ごとに呼べる形 (BeginBuild / BuildRange / EndBuild など) にし、Step の Dags 段階も予算で区切る。
- DAG キャッシュが無いときは 1 メッシュの構築が重いので、範囲の大きさを予算に合わせる方法を決める。

## 完了条件
- cluster-build-spread.py の longest が DAG 読み込み以外の段階 (pages 約 33ms) 程度まで下がる。
- `render.pagestats` / `render.pagestore verify` の結果が分割前と同じになる。
