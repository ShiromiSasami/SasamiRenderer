---
title: "GI プローブ球表示中の DEVICE_HUNG (1 回だけ発生) を調べる"
status: done
agent: any
model: 
auto: false
priority: 3
created: 2026-12-05
updated: 2026-12-06
source: "20260903-todo111 の動作確認中に発見"
---
## 背景

todo111 (疎なプローブ配置) のシナリオ `.claude/scenarios/gi-probe-sparse.py` を流したとき、1 回だけ GPU がハングした。
sparse レイアウトでベイクを終え、`render.gbuffer 0` と `render.gi probes 1` でプローブ球を表示して 2 枚撮ったあと、数秒で
`Present failed (hr=0x887A0005, device removed reason=0x887A0006)` が出た (Release、`Build/bin/x64/Release/PBRApp.exe.log`、当時の 8163 行)。
続く `render.gi probes 0` がタイムアウトし、dense のベイクが "probe dispatch failed" で止まった。

その後、同じシナリオを 3 回流しても、球の表示だけを dense / sparse で 40 秒続けても再現しなかった。
疎配置の変更が原因か、もともとある別の問題かは分かっていない。

2026-12-06 に 2 回目が起きた (todo111 の動作確認、Release、同じく sparse で球を表示して撮影した直後。直前に
`[Watchdog] long frame ... render=3203ms`)。その後、PBRApp Debug + D3D12 debug layer で
`gi-probe-sparse.py --build --config Debug` を通しで流したところ、sparse / dense の球表示と撮影、3 回のベイクを通してハングしなかった。
exe.log (ローテーション分を含む) の D3D12 メッセージは既知の無害なもの (id=1328/745/820/821、sev=2) だけだった。
GPU-based validation (`SASAMI_GPU_VALIDATION=1`) では流していない。
コードを読んだ範囲 (todo111 の作業中) では、`DebugProbeGrid_PS.hlsl` の索引表の読み (`GI_GridToProbeElement`) は
バッファの範囲内で、プローブ数の変化時は `AllocateProbeBuffer` が `WaitForGPU` してから作り直している。原因は未特定。

2026-12-06 の後半に、3 回目が起きた。todo111 でジッタを直した後の Release で、`--bake-timeout 600` を付けた実行だった。
これも sparse で `render.gi probes 1` を実行し、`sparse_spheres.png` を撮った直後に起きた。直前のフレームは `[Watchdog] long frame ... render=1109ms` で、
`Present failed` は 218 行出た。この日の Release の実行では、ベイク中かどうかに関係なく、アプリ全体が約 300ms/フレームで動いていた。
同じ日のもう 1 回の Release の実行では、同じ場面を通過したがハングしなかった (その回は dense のベイクが 180 秒で打ち切られた)。
球のパスは、sparse でも dense でも全格子点 (98532 個) のインスタンスを描く (`DebugProbeGridRenderPass.cpp:119,171`)。
1 フレームが TDR の 2 秒を超えた可能性があるが、推測で確かめていない。3 回とも、シナリオで最初に球を表示した場面だった。

## 原因と修正 (2026-12-06、todo111 の回答「ハングの調査を先に済ませる」を受けた自動実行のセッション)

- 再現: Release の PBRApp で、起動後に `render.gbuffer 0` → `render.gi probes 1` を送るだけで、最初の撮影までに毎回ハングした
  (ベイク不要、自動露出なし、`radius=0.01` でも同じ)。`render.gisparse 0` (dense) では 3 回表示してもハングせず、球のパスは 18 ms だった。
  使った調査用スクリプトは `Build/tmp/gi_hang_probe.py`、出力は `Build/tmp/gi_hang_*.txt`。
- 切り分け: `DebugProbeGrid_PS.hlsl` の `discard` を `return float4(1, 0, 0, 1)` に替えるとハングしなかった。元のシェーダーを実行時に
  再コンパイルさせた場合はハングした (.cso の古さではない)。
- 原因 (上の 2 つの実験からの判断): `if (stored < 0) discard;` の後ろの SH の読みが、discard した画素でも実行され、
  `probe = (uint)-1` で t10 (ルート SRV、範囲チェックなし) の約 40 億要素先を読んでいた。NVIDIA はこのフォルトを DEVICE_HUNG として報告した。
  dense では `stored < 0` が無いので起きない。Debug で起きなかった理由は確かめていない (最適化なしのコードで読みの順序が違う、などの推測)。
  `GI_SampleProbeGrid` (GI_Common.hlsli:186) と `GI_ProbeBounce` (GI_ProbeBounce.hlsli:74) は `continue` で読みを飛ばすので影響しない。
- 修正: `Shaders/Debug/ProbeGrid/DebugProbeGrid_PS.hlsl` で `probe = (uint)max(stored, 0)` にした。修正後は Release で球の表示を 4 回繰り返してハングしなかった。
- シナリオ `.claude/scenarios/gi-probe-spheres-sparse.py` (約 1 分) を足した。

## やること

1. Debug ビルドで debug layer (必要なら GPU-based validation) を有効にし、sparse で球の表示を繰り返して再現を試す。
2. 再現したら、最初のエラーと、そのフレームで動いていたパス (球の描画、ベイク、流体など) を特定する。
3. 再現しないときは、再現条件が分からない旨を書いて閉じるかをユーザーに聞く。

## 完了条件

- 原因を特定して直したか、再現しないことを Debug + debug layer で確かめて記録した。

## 動作確認

1. PBRApp Release を起動していない状態で、短いシナリオを流す (約 1 分、ベイク不要)。

   ```
   python -I .claude/scenarios/gi-probe-spheres-sparse.py
   ```

   期待する結果: 最後の行が `PASS`、終了コード 0。sparse で球を 3 回表示・撮影し、`render.gputime` の DebugProbeGrid が 0 ms より大きく、
   exe.log (`Build/bin/x64/Release/PBRApp.exe.log`) に `Present failed` が無く `[Exit]` があることを確かめる。
   2026-12-06 の実行: 修正後は PASS (`Build/tmp/gi_spheres_fixed.txt`)。修正前の PS に戻すと
   `screenshot spheres_0.png: ERR record copy failed` と `Present failed` 379 行で FAIL した (`Build/tmp/gi_spheres_orig.txt`)。
2. 通しの確認は todo111 のシナリオ `gi-probe-sparse.py --keep Build/tmp/gi_sparse_keep --bake-timeout 600` (約 15 分)。2026-12-06 に PASS した。
3. 未確認: Debug + D3D12 debug layer で修正後の PS を流すこと (修正前も Debug では起きていなかった)。

## 動作確認の結果

2026-12-06、確認のセッションで実施。PBRApp が起動していないことを確かめてから流した。
`DebugProbeGrid_PS.hlsl:33` が `(uint)max(stored, 0)` になっていることと、Release / Debug の exe が最後の Source / Sample のコミットより新しいことを確かめた。

- `python -u .claude/scenarios/gi-probe-spheres-sparse.py` (Release): 終了コード 0、23 秒で `PASS`。sparse (0 < probes < gridProbes) で球の表示・撮影・`render.gputime` の DebugProbeGrid > 0 ms を 3 回とも通った。exe.log に `Present failed` は無く、`[Exit]` があり、WM_CLOSE で閉じた。出力は `Build/tmp/verify_gi_spheres.txt`。
- `--config Debug` (手順 3 の未確認だった分): 終了コード 0、39 秒で `PASS`。`Build/bin/x64/Debug/PBRApp.exe.log` の D3D12 メッセージは既知の id=1328/745/820/821 (sev=2) だけだった。出力は `Build/tmp/verify_gi_spheres_dbg.txt`。GPU-based validation では流していない。
- 手順 2 の通しの `gi-probe-sparse.py` (約 15 分) は、実装のセッションで 2026-12-06 に PASS した記録があり、今回は流していない。
- 撮った PNG はシナリオの一時フォルダごと消えるため、目では見ていない (撮影が成功したことだけを確かめた)。
