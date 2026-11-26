---
title: シーンを出し直すたびに SRV ディスクリプタが残り、約 16 回でヒープが尽きる
status: todo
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
