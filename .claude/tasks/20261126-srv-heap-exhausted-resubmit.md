---
title: シーンを出し直すたびに SRV ディスクリプタが残り、約 16 回でヒープが尽きる
status: done
agent: any
model: 
auto: false
priority: 2
created: 2026-11-26
updated: 2026-11-26
source: 2026-11-26 自動実行 (20260917-todo083 の light.point シナリオ作成中に見つけた)
---

PBRApp Release で `light.point add/set/remove` を 1 回の起動で約 16 回続けたところ、SRV ディスクリプタヒープが尽きてデバイスが外れた。
どの変更も `InvalidateRenderObjects()` を呼び、シーン全体を出し直している。出し直すたびに確保した SRV が解放されていないと推測しているが、確保している場所は調べていない。

やること:
- 出し直しのたびに SRV を確保している箇所 (SceneSubmitter、MeshBuffer、テクスチャの SRV など) を特定し、古い SRV を解放するか使い回すようにする。
- 再現手順: PBRApp Release で `light.point add 0 1 0` と `light.point remove 0` を 20 回ほど交互に送る。直す前はデバイスが外れ、`<exe>.log` に記録が残る見込み (未確認)。

完了条件:
- `light.point add/remove` を 50 回続けてもデバイスが外れないこと。そのとき、使っている SRV の数が増え続けないこと (数を出すコマンドかログを足す)。
- シナリオ `.claude/scenarios/20260917-todo083.py` が今まで通り通ること。

## 実装 (2026-11-26)
原因は `ClusterInstanceBuffer::EnsureVertexSrvs` (Source/Renderer/VirtualGeometry/ClusterInstanceBuffer.cpp) だった。出し直しでどの VB も作り直されて id が変わり、そのたびに SRV スロットを新しく確保していた。`SrvDescriptorAllocator` は解放のない bump allocator なので、確保した分がそのまま残っていた。修正後は、メッシュの index ごとにスロットを 1 つ持たせ、VB が変わったときはそのスロットに SRV を書き直す。出し直しは ClearRenderObjects で GPU を待つので、古い記述子を読んでいるフレームはない。
`render.srvheap` (DebugRenderCommands.cpp) は `OK used=N capacity=M` を返す。N はこれまでに確保したスロットの数で、解放はされない。
他の SRV 確保元 (テクスチャ、パス) は出し直しでは増えなかったので、調べた範囲を広げていない。

## 動作確認
先に PBRApp Release をビルドする (`Tools/Build/build-app.ps1 -App PBRApp -Configuration Release`)。
- `python -I .claude/scenarios/20261126-srv-heap-exhausted-resubmit.py` → 終了コード 0。add/remove を 50 回 (出し直し 100 回) 送り、すべて OK、`render.srvheap` の used が 1 回目の値から変わらないこと、その後も list と screenshot が通ることを見る。実装時の実行では used=2169 / capacity=16384 で一定だった。
- `python -I .claude/scenarios/20260917-todo083.py` → 終了コード 0 (今まで通り)。
- 未確認: 直す前の exe で used が増えることは比べていない。Debug の debug layer は流していない。

## 動作確認の結果
2026-11-26 に確かめた。
- `Tools/Build/build-app.ps1 -App PBRApp -Configuration Release` → OK (差分なし 1.7 秒)。
- `python -I .claude/scenarios/20261126-srv-heap-exhausted-resubmit.py` → 終了コード 0、PASS (約 332 秒)。add/remove 50 回がすべて OK、`render.srvheap` の used は開始前・1 回目から 50 回目まで 2169 / capacity 16384 で一定。その後 `light.point list` → count=0、screenshot も書けた。close は wm_close。
- `python -I .claude/scenarios/20260917-todo083.py` → 終了コード 0、PASS (約 60 秒)。光の画像差 87.255%、キューブの影 7.670% (ノイズ床 0.161%)。
- 未確認 (実装時の記録どおり): 直す前の exe との used の比較、Debug の debug layer。
