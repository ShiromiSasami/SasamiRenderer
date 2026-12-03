---
title: [レビュー] インプットシステムに、現在のWindTap構造をもっと汎用的な
status: verify
agent: claude
model: claude-opus-5-5
auto: true
priority: 2
created: 2026-12-01
updated: 2026-12-04
source: Work Hub レビュー地図 (2026-12-01T20:09:55+09:00)
review_nodes: cpp:SasamiEngine::Application::Input::WindTapGesture
---

## 背景

インプットシステムに、現在のWindTap構造をもっと汎用的な
Webアプリとかで使えるタップ判定のものにして、InputSystemにそれをいれて

## 対象のクラス

- `WindTapGesture` (セグメント: サンプルアプリ / 役割: タップ/ドラッグを風源に変換) — Source/Application/Input/WindTapGesture.h:32

## やること

- 背景のコメントに沿って直す。下のセグメントの決まりから外れる依存を作らない。

## セグメントの決まり

- サンプルアプリ (seg.samples): PBR/Cinema/Wave/Fluid/Crowd/PerfLab/Toon などの IApplication 実装とその専用ロジック。 依存してよい先 = 基盤ユーティリティ, レンダラー中核リソース・シーン, GPU/CPU シミュレーション・ボクセル, RenderGraph とレンダーパス, レンダラーランタイム, アプリケーションフレームワーク, エディタ・デバッグツール, RHI・バックエンド

## 完了条件

- 上の関係が、コメントの意図どおりに変わっている (変えたファイルと行を本文に書く)。
- ビルドが通る。
- Work Hub のレビュー地図で「構造を読む」をやり直すと、該当の線が変わっている。

## 実装メモ (2026-12-04)

WindTapGesture の中にあった「押した位置から何ピクセル動いたらタップでなくなるか」の判定と ImGui のマウス状態の読み取りを、
入力源にも用途にも依存しない `Input::TapGesture` に切り出し、InputSystem が左ボタン用に 1 つ持つようにした。
Web の pointerdown / pointermove / pointerup の扱いと同じく、押した点のスロップ円 (既定 6 px) を一度でも出たらドラッグになり、戻ってもタップには戻らない。

- `Source/Application/Input/TapGesture.h:10` / `TapGesture.cpp` (新規): Press / Move / Release / Cancel をイベントごとに受け、`NextFrame()` でそのフレームの状態 (`pressed` / `began` / `ended` / `tap` / 開始点 / 現在点) を `Frame()` に出す。
- `Source/Application/Input/InputSystem.h:61` `GetLeftTap()`、`:83` `TapGesture m_leftTap;`。
- `Source/Application/Input/InputSystem.cpp:90` Update で NextFrame、`:125` フォーカス喪失で Cancel、`:290` / `:300` / `:308` raw input の左ボタンと移動を送る (押下は ImGui が掴んでいないときだけ)、`:322` raw input 有効時の WM_LBUTTON* は何もせず false を返す、`:376-386` raw input 無しの WM_LBUTTONDOWN / UP / MOUSEMOVE を送る (WM_LBUTTON* は false を返して既定処理に回す)。
- `Source/Application/ApplicationCore.cpp:1071-1072`: ウィンドウプロシージャが WM_LBUTTONDOWN / UP も InputSystem に渡す (raw input の登録に失敗したときの経路。従来は ImGui にも届いていなかった)。
- 同じフレームで「離す → 押す」が来たときは、前の離す (`ended`) を捨てて新しい押下から始め直す。フォーカス喪失の Cancel も `ended` を消す (`TapGesture.cpp`)。
- `Source/Application/Input/WindTapGesture.cpp:128-164`: ImGui (`IsMouseClicked` / `IsMouseDown` / `io.MousePos`) を読むのをやめ、`InputSystem::Instance().GetLeftTap()` を読む。`imgui.h` の include と `TAP_MAX_PIXELS`、`m_pressScreen` を削除。
- `AppFramework.vcxproj` / `.filters`: TapGesture.h / .cpp を登録。

レビュー地図の線は、WindTapGesture → ImGui が消え、WindTapGesture → InputSystem → TapGesture が増える見込み (「構造を読む」は未実施)。
風の解決 (`ResolveWindTapPoint`, DynamicWindSource への変換) は `Source/Application/Debug/RemoteControl/FluidWindCommands.cpp:420` も使うので、WindTapGesture は Application に残した。

挙動の違い: タップかドラッグかは「離したときの位置が押した点から 6 px 未満」から「押している間に一度も 6 px を出なかった」に変わった。残っている既知の差: raw input の座標は処理時点の `GetCursorPos` なので、メッセージ処理が大きく遅れたフレームでスロップ円を出て戻った移動はタップに見えることがある (右ボタンのカメラと同じ取り方、未確認)。押下を無視する条件の `WantCaptureMouse` は、そのフレームの NewFrame 後の値から、メッセージ処理時点 (前フレーム) の値に変わった (右ボタンのカメラ操作と同じ扱い)。

## 動作確認

- `python -I .claude/scenarios/tap-gesture.py --build` を流し、全行 OK、末尾 PASS、終了コード 0 になること (TapGesture 単体の判定を cl /W4 /WX でコンパイルして実行、include と vcxproj 登録の検査、FluidApp の Release / Debug ビルド。ビルド込みで約 1〜2 分)。
- 手で見ること: FluidApp を起動し、Fluid ウィンドウの Wind タブで「Tap to blow」を有効にする。ビューで左クリックすると押した点に風源の円が出て視線方向へ吹く。左ドラッグすると橙の矢印がドラッグに付いてきて、離すとその向きに吹く。ImGui のウィンドウ上で押しても風源が出ないこと。ドラッグ中にカーソルが ImGui ウィンドウの上へ出ても矢印が付いてくること。
- Work Hub のレビュー地図で「構造を読む」をやり直し、WindTapGesture から ImGui への線が消え、InputSystem / TapGesture への線が出ていること。
