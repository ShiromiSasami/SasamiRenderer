---
title: "アセットに GUID と .meta (インポート設定) を付け、シーンから GUID で参照する"
status: done
agent: any
model: 
auto: true
priority: 2
created: 2026-12-03
updated: 2026-12-09
source: "20260817-todo220.md (ゲームエンジン移行) の子タスク (d-2)。2026-12-03 ユーザー回答で最初に進めると決定"
---
親タスク: `20260817-todo220.md`。分割案の 3 番目 (d-2) で、ユーザーが最初に進めるものに選んだ。

## 背景
シーンはモデルをパス文字列で参照する (`ApplicationCoreScene.cpp` の 246 行付近と 266 行付近)。ファイルを動かすとシーンが壊れ、
インポート設定 (スケール、形式など) はシーン側の `[static_model]` / `[instance]` に毎回書いている。
メッシュにはバイナリ変換キャッシュ (`Source/Application/Loader/StaticMeshCache.cpp`) があるが、テクスチャのキャッシュ、
インポート設定、`.meta` は無い。

## やること
1. `Assets/` 以下のアセット (まずモデル: obj / fbx / gltf / glb) に、隣に `<file>.meta` を置く仕組みを作る。
   中身は ini 形式 (`IniDocument` を使う、`Docs/Notes/shared-helpers.md`) で、`guid` と、モデルのインポート設定 (format、uniform_scale など今シーンに書いている値) を持つ。
2. `.meta` が無いアセットは、読み込み時かエディタの操作で GUID を発行して `.meta` を書く。GUID の作り方は `CoCreateGuid` などの標準機能を使う。
3. GUID からパスを引く索引 (起動時に `Assets/` を走査して `.meta` を読む) を作る。
4. シーン保存で `path` に加えて `guid` を書き、読み込みでは `guid` を優先し、引けなければ `path` に戻す。古いシーン (guid なし) はそのまま読めること。
5. テクスチャの変換キャッシュはこのタスクに含めない (必要なら別タスク)。

## 完了条件
- モデルを読み込むと隣に `.meta` ができ、2 回目以降は同じ GUID が使われる。
- 保存したシーンに `guid` が入り、モデルのファイルを別フォルダへ動かして (`.meta` も一緒に) もシーンが読める。
- guid の無い既存シーン (`Assets/` 内の既存 `.scene` など) が今までどおり読める。
- Debug / Release の PBRApp がビルドでき、上の確認をシナリオ (`.claude/scenarios/`) で流せる。

## メモ
- シーン形式の版上げ (親子と安定 ID、d-1: `20261203-scene-format-v2-hierarchy.md`) と同じ場所を触る。guid の追加は v1 のまま key を足すだけにし、版上げは d-1 に任せる。
- `.meta` を Git に含めるかどうか (Unity と同じく含める想定) は、着手時に決めて本文に書く。

## 決めたこと
- `.meta` は Git に含める (GUID がクローンごとに変わると保存シーンの guid が引けないため)。`.gitignore` の `*.meta` に
  例外 `!/Assets/**/*.meta` を足した。

## 進捗 (2026-12-09)
- やること 1〜4 を実装した。`Source/Application/Loader/AssetMeta.h/.cpp` (新規)、`IniDocument::GetString`、
  `MeshComponent::AdoptLoadedMeshes` から `EnsureModelMeta`、`ApplicationCoreScene.cpp` の `WriteModelSource` / `ResolveModelPath`。
  詳細と未対応は `Docs/Notes/editor.md` の「アセットの GUID と .meta」。
- 索引は「起動時」ではなく最初に GUID を引くときに Assets/ を走査して作る (guid の無いシーンでは走査しない)。
- 未コミット: `ApplicationCoreScene.cpp` と `MeshComponent.*` に別セッション (d-1、シーン v2) の未コミット変更が混ざって
  いるため、コミットしていない。起動で既定のモデルの .meta 4 件 (Bistro/BistroExterior.fbx.meta、Bunny.obj.meta、
  Sponza/glTF/Sponza.gltf.meta、stanford_bunny_pbr/scene.gltf.meta) ができて未追跡になっている。これも一緒にコミットする。
  `Bunny.obj` 自体は `*.obj` で無視されているので、その .meta だけが入る点に注意。

## 動作確認
PBRApp をビルドし、ヘッドレスで起動して、.meta の作成、2 回目の同一 GUID、保存シーンの guid、フォルダ移動後の
GUID での読み込み、guid の無い v1 シーンの読み込みを判定する。Release と Debug それぞれ、ビルドを除いて約 30 秒。
別の PBRApp が動いていると NG になるので、止まっているときに流す。

```verify
python -I .claude/scenarios/asset-guid-meta.py --build
python -I .claude/scenarios/asset-guid-meta.py --build --config Debug
```
目視: なし

期待する結果: どちらも全行 OK のあと `PASS`、終了コード 0。exe.log に
`[Scene] guid <GUID> resolved to _scenario_asset_guid/b/Fox.gltf` が出る。

## 自動実行メモ (2026-12-09 19:01)

## 動作確認の結果

Work Hub が `## 動作確認` のコマンドを流し、すべて終了コード 0 でした (目視の確認なし。AI のセッションは使っていません)。

- `python -I .claude/scenarios/asset-guid-meta.py --build` → 終了コード 0 (26.5 秒)

```
OK build PBRApp Release
OK PBRApp Release not already running
OK PBRApp pipe ready (scene.models -> OK)
OK scene.load of a v1 scene without guid -> OK
OK v1 scene without guid loads its model (count=1)
OK loading wrote a/Fox.gltf.meta with a 32-hex [asset] guid
OK .meta keeps the import settings (format=gltf, uniform_scale=0.01)
OK second load keeps the same .meta (same GUID, same bytes)
OK scene.save writes guid = <the .meta GUID>
OK moved a/ to b/ together with the .meta
OK saved scene still loads the moved model by guid (count=1)
OK exe.log: guid resolved to the new path
OK path-only scene no longer finds the moved model (count=0)
-- PBRApp close pid=30528 method=wm_close windows=1 ms=1141
OK PBRApp: closed through WM_CLOSE (not forced)
OK PBRApp: no process left
OK PBRApp exe.log of this run has an [Exit] line
OK test assets removed
PASS
```

- `python -I .claude/scenarios/asset-guid-meta.py --build --config Debug` → 終了コード 0 (43.2 秒)

```
OK build PBRApp Debug
OK PBRApp Debug not already running
OK PBRApp pipe ready (scene.models -> OK)
OK scene.load of a v1 scene without guid -> OK
OK v1 scene without guid loads its model (count=1)
OK loading wrote a/Fox.gltf.meta with a 32-hex [asset] guid
OK .meta keeps the import settings (format=gltf, uniform_scale=0.01)
OK second load keeps the same .meta (same GUID, same bytes)
OK scene.save writes guid = <the .meta GUID>
OK moved a/ to b/ together with the .meta
OK saved scene still loads the moved model by guid (count=1)
OK exe.log: guid resolved to the new path
OK path-only scene no longer finds the moved model (count=0)
-- PBRApp close pid=48252 method=wm_close windows=1 ms=1087
OK PBRApp: closed through WM_CLOSE (not forced)
OK PBRApp: no process left
OK PBRApp exe.log of this run has an [Exit] line
OK test assets removed
PASS
```
