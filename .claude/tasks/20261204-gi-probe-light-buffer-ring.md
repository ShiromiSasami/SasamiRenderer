---
title: "GI プローブ更新のライトバッファが 1 つしかなく、前のディスパッチが読む前に上書きされうる"
status: todo
agent: any
model: 
auto: false
priority: 3
created: 2026-12-04
updated: 2026-12-04
source: "20260825-todo188 の実装レビュー (critic) で見つかった"
---

`IrradianceProbeGrid::UpdateProbes` は毎回 `FillLightDataBuffer` で、常時マップしたアップロードバッファ 1 つに point / spot ライトを書き込む
(`Source/Renderer/GI/IrradianceProbeGrid.cpp:745-749`、確保は `:247-252`、バインドは `:780-784` で GPU アドレス固定)。
同じ関数の更新 CB は `kUpdateCbRing` でスロットを回しているが、ライトバッファは回していない。
ベイクが複数フレームにまたがる間にライトを動かすと、GPU がまだ読んでいない前フレームのディスパッチが、新しいライト値で評価されうる (推測。フレーム間のフェンスで守られているかは未確認)。

## やること
- 前フレームの GPU 読み取りが終わる前に書き込みが起きうるかを、フレームのフェンス待ちの位置から確かめる
- 起きうるなら、ライトバッファも CB と同じ数のリングにする

## 完了条件
- ライトバッファの書き込みが、GPU が読み終えていない領域に重ならないことをコードで示せる
