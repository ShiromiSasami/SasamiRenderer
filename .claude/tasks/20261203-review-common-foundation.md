---
title: [レビュー] Common と基盤ユーティリティの相互依存 (2 件)
status: done
agent: claude
model: claude-opus-5-5
auto: true
priority: 2
created: 2026-12-03
updated: 2026-12-03
source: レビュータスクの束ね直し (判断、2026-12-03)
review_nodes: cpp:SasamiEngine::Common::JobSystem::Job, cpp:SasamiEngine::Common::JobSystem::JobCounter, cpp:SasamiEngine::Common::JobSystem::JobWorker, cpp:SasamiEngine::Common::Boot::MainThreadTaskPump, cpp:SasamiEngine::Common::JobSystem::WorkStealingDeque, cpp:SasamiEngine::Common::Boot::MainThreadTaskPump::Entry
review_findings: f.segv.seg.common|seg.foundation, f.segv.seg.foundation|seg.common
---

## 背景

Common → 基盤ユーティリティ と 基盤ユーティリティ → Common の逆向きの違反。どちらを下の層にするかを 1 回で決めて、両方を直す。基盤ユーティリティ → Common の側は、設計タスク `20261202-renderer-settings-layer.md` の対象にも入っている。設定の型の話ならそちらの設計に合わせる。

元のタスクごとに、結果 (直した / 誤検知 / 見送り) と理由を本文に書く。

## 元のタスク: `20261201-job.md` — [レビュー] Common から 基盤ユーティリティ への依存は、決まりで許可されていない (1 本)

### 背景

Common から 基盤ユーティリティ への依存は、決まりで許可されていない (1 本)

例: Job→JobCounter

(指摘の種類: segment_violation、重さ: 中)

### 対象のクラス

- `Job` (セグメント: Common / 役割: ジョブシステムのPODジョブ記述子) — Source/Common/Jobs/JobTypes.h:12
- `JobCounter` (セグメント: 基盤ユーティリティ / 役割: フォーク・ジョイン同期カウンタ) — Source/Common/Jobs/JobCounter.h:14

### 対象の関係

- `Job` → `JobCounter` [参照 (弱/アセット)] 理由: ポインタ参照でジョブ記述子をPODに保ち、完了数を共有カウンタへ通知する。 — Source/Common/Jobs/JobTypes.h:16
  - Source/Common/Jobs/JobTypes.h:16 `JobCounter counter`

### 関係する指摘

- [中] Common から 基盤ユーティリティ への依存は、決まりで許可されていない (1 本) — 例: Job→JobCounter

### やること

- 背景のコメントに沿って直す。下のセグメントの決まりから外れる依存を作らない。

### セグメントの決まり

- Common (seg.common):  依存してよい先 = (未設定)
- 基盤ユーティリティ (seg.foundation): 数学型、ジョブシステム、起動タスクスケジューラ、計測タイマーなど、描画にも App にも依存しない共通部品。 依存してよい先 = (未設定)

### 完了条件

- 上の関係が、コメントの意図どおりに変わっている (変えたファイルと行を本文に書く)。
- ビルドが通る。
- Work Hub のレビュー地図で「構造を読む」をやり直すと、該当の線が変わっている。

## 元のタスク: `20261201-mainthreadtaskpump.md` — [レビュー] 基盤ユーティリティ から Common への依存は、決まりで許可されていない (4 本)

### 背景

基盤ユーティリティ から Common への依存は、決まりで許可されていない (4 本)

例: JobWorker→WorkStealingDeque / MainThreadTaskPump→Entry / JobWorker→Job

(指摘の種類: segment_violation、重さ: 中)

### 対象のクラス

- `JobWorker` (セグメント: 基盤ユーティリティ / 役割: ワーカースレッドと専用キューの所有者) — Source/Common/Jobs/JobWorker.h:25
- `MainThreadTaskPump` (セグメント: 基盤ユーティリティ / 役割: メインスレッド初期化処理の時間分割実行器) — Source/Common/Boot/MainThreadTaskPump.h:22
- `WorkStealingDeque` (セグメント: Common / 役割: ワークスティール用両端キュー) — Source/Common/Jobs/WorkStealingDeque.h:36
- `Entry` (セグメント: Common / 役割: メインスレッドで実行する起動タスクの登録項目) — Source/Common/Boot/MainThreadTaskPump.h:37
- `Job` (セグメント: Common / 役割: ジョブシステムのPODジョブ記述子) — Source/Common/Jobs/JobTypes.h:12

### 対象の関係

- `JobWorker` → `WorkStealingDeque` [呼び出し] 理由: 自キューへの追加と取得、他からのスチールに使うため — Source/Common/Jobs/JobWorker.cpp:47
  - Source/Common/Jobs/JobWorker.cpp:47 `return m_queue.PushBottom(job);`
  - Source/Common/Jobs/JobWorker.cpp:52 `return m_queue.Steal();`
  - Source/Common/Jobs/JobWorker.cpp:92 `std::optional<Job*> job = m_queue.PopBottom();`
- `MainThreadTaskPump` → `Entry` [呼び出し] 理由: キュー先頭の要素を実行し結果を通知するため — Source/Common/Boot/MainThreadTaskPump.cpp:27
  - Source/Common/Boot/MainThreadTaskPump.cpp:27 `const InitStepResult result = front.step();`
  - Source/Common/Boot/MainThreadTaskPump.cpp:35 `front.onFinished(result == InitStepResult::Done);`
- `JobWorker` → `Job` [呼び出し] 理由: 取得したジョブの関数を呼ぶため — Source/Common/Jobs/JobWorker.cpp:112
  - Source/Common/Jobs/JobWorker.cpp:112 `job.function(job.userdata);`
- `JobWorker` → `WorkStealingDeque` [所有/コンポーネント] 理由: ワーカーごとに独立キューを持ち競合を減らすため — Source/Common/Jobs/JobWorker.h:65
  - Source/Common/Jobs/JobWorker.h:65 `WorkStealingDeque m_queue`

### 関係する指摘

- [中] 基盤ユーティリティ から Common への依存は、決まりで許可されていない (4 本) — 例: JobWorker→WorkStealingDeque / MainThreadTaskPump→Entry / JobWorker→Job

### やること

- 背景のコメントに沿って直す。下のセグメントの決まりから外れる依存を作らない。

### セグメントの決まり

- 基盤ユーティリティ (seg.foundation): 数学型、ジョブシステム、起動タスクスケジューラ、計測タイマーなど、描画にも App にも依存しない共通部品。 依存してよい先 = (未設定)
- Common (seg.common):  依存してよい先 = (未設定)

### 完了条件

- 上の関係が、コメントの意図どおりに変わっている (変えたファイルと行を本文に書く)。
- ビルドが通る。
- Work Hub のレビュー地図で「構造を読む」をやり直すと、該当の線が変わっている。

## 破棄

着手時に完了済みのため破棄。

2 件とも誤検知で、コードは変えていない。違反とされた 6 クラスはすべて `Source/Common/Jobs/` と `Source/Common/Boot/` にあるジョブシステムと起動タスクスケジューラの部品で、1 つの部品の中のクラスが Common (heuristic で付いたセグメント) と基盤ユーティリティに分かれていただけだった。下の層は基盤ユーティリティ (`seg.foundation`) に決まっている。

- コミット 4c0a1c2 (Pin review-map segments ...) で `.claude/review-map.json` の pins に `Job` / `WorkStealingDeque` / `MainThreadTaskPump::Entry` が `seg.foundation` として入った (review-map.json:243, 261, 262)。config の segments に `seg.common` は無い。
- 確認: 保存済みの `D:/AI/work-hub/data/review/SasamiRenderer-0aaaa2c7/graph.json` (pins を入れる前の 01:28 に作られたもの) に、`review-map-segment-pins.py` と同じ手順で pins と `annotate.apply` を当てた。結果は次のとおり。
  - `20261201-job.md` (f.segv.seg.common|seg.foundation): `Job → JobCounter` は foundation → foundation になった。
  - `20261201-mainthreadtaskpump.md` (f.segv.seg.foundation|seg.common): `MainThreadTaskPump → Entry`、`JobWorker → Job`、`JobWorker → WorkStealingDeque` (呼び出しと所有の 2 本) の 4 本は、どれも foundation → foundation になった。
  - 出し直した後、2 件の finding はどちらも出ない。`seg.common` に入るクラスも 0 個。
  - `python .claude/scenarios/review-map-segment-pins.py` は PASS。残ったセグメント違反は render-core/render-runtime など 4 件で、どれもこのタスクの対象外。
- ビルド: ソースを変えていないので、ビルド結果は変わらない。
- 「構造を読む」のやり直し: Work Hub 上ではまだ流していない。上の再適用は、graph.py の pins の段と同じ処理を手元で再現したもの。
