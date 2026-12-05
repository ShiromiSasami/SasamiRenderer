---
title: "Exposure スライダーが Deferred なのにドラッグ中に反映される理由を調べる"
status: todo
agent: any
model: 
auto: false
priority: 3
created: 2026-12-05
updated: 2026-12-05
source: "20260906-todo099 の実機確認 (2026-12-05) から分けた"
---
## 背景
`20260906-todo099.md` の実機確認で、Camera / Lens の `Exposure` スライダーがドラッグ中から画面に反映されたと報告された。
ユーザーは負荷が小さいならこのままでよいと答えている。ただし、コード上は離したときに確定する Deferred になっている。

- `Source/Application/Editor/CameraLensDetails.cpp:37` は `UI::Volume` を使う。`CommitScope` は `DirectionalLightDetails.cpp:186` にしか無い。
- `Source/Application/UI/UIVolume.cpp:29-43` は、ドラッグ中 (`IsItemActive`) に値を EditBuffer に置いて false を返す。
- 試した exe (Build/bin/x64/{Release,Debug}/PBRApp.exe、2026-12-05 ビルド) は UIVolume.cpp の最終変更より新しい。

## やること
1. まず、触ったのが Auto exposure オフのときに出る `Exposure` だったかをユーザーに確かめる。Auto exposure オンのときの `Compensation (EV)` などは `UI::SliderFloat` (`UIParts.cpp:40-44`) で、即時反映が正しい挙動である。
2. `Exposure` で再現するなら、`UI::Volume` の Deferred 経路で `IsItemActive` 中に false が返っているかをログか debug コマンドで確かめ、原因を直す。ほかの Deferred パーツ (UIAngle / UIVector3 / UIIntVolume / UIColor) も同じ作りなので、共通の原因なら 1 か所で直す。
3. Deferred が要らないと判断したら、ユーザーと相談して即時反映に揃える案も検討する。

## 完了条件
- 食い違いの原因が分かり、直すか、コードどおりの挙動だったことが根拠付きで記録されている。
