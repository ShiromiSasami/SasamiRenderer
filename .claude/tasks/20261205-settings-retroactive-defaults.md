---
title: 既存の設定ファイルに残る古い既定値の遡及適用と probe_cache キーの扱い
status: verify
agent: any
model: 
auto: false
priority: 2
created: 2026-12-05
updated: 2026-12-05
source: "2026-12-05 棚卸しで 20261007-todo001.md から分割"
---
## 判断してほしいこと

### 1. 既存環境に残る古い既定値を消しますか
疎保存化 (既定値と異なる値だけを書く) は今後に効くが、既存の `PBRApp.settings.ini` に残る `clusterShadowLodThresholdPx = 8` などは
消えない (ディスク上で古い既定値と意図的な上書きを区別できないため)。
- [x] (a) `MigrateSettings` (`Sample/PBRApp/RenderingAppSettingsFile.cpp:60`) で版を 3 に上げ、該当キーを erase する
- [ ] (b) しない (必要なら手で消す)

### 2. `[app] probe_cache` を常時書く形に戻しますか
疎保存化で落とした (コンパイル時定数を書き戻すだけで読まれていなかった)。情報用に常時書くことも可能。
- [x] (a) 常時書く
- [ ] (b) 書かない (今のまま)

## 背景

元の記述 (20261007-todo001 の A 完了): 「今すぐ消したいなら `MigrateSettings` がその置き場 (version 3 に上げてキーを erase)。指示が無いため未実装。」
「`[app] probe_cache` を落とした。情報用に常時書く形に戻すことも可能。要確認。」

## 完了条件

- 回答に従って実装し、起動 → 終了 → 再起動で ini がバイト一致することを確かめる。

## 回答 (2026-12-05 12:14、Work Hub から)

- 1. 既存環境に残る古い既定値を消しますか: (a) `MigrateSettings` (`Sample/PBRApp/RenderingAppSettingsFile.cpp:60`) で版を 3 に上げ、該当キーを erase する
- 2. `[app] probe_cache` を常時書く形に戻しますか: (a) 常時書く

## 実装 (2026-12-05)

- `Sample/PBRApp/RenderingAppSettingsFile.cpp`: `kSettingsFileVersion` を 3 に上げ、`MigrateSettings` で版 3 未満 (版キーの無い v1 を含む) のファイルから `[render_settings] clusterShadowLodThresholdPx` を値にかかわらず消す。`[app] probe_cache = PBRApp.gi_probe_cache.bin` を常に書く (読み戻しはしない)。
- `Source/Application/Config/IniDocument.{h,cpp}` に `RemoveKey`、`IniWriter.{h,cpp}` に `WriteAlwaysString` を足した。
- 消すキーは記録に残っている `clusterShadowLodThresholdPx` だけ。本文の「など」に当たる他のキーは記録が無いので消していない。
- 移行後の初回起動では設定ファイルのバイトが変わるため、GI プローブキャッシュが 1 回再ベイクされる (`RenderingAppGiProbeCache.cpp:62` のハッシュが設定ファイルを含む)。
- PBRApp Release のビルドは通った (34 秒)。シナリオの初版 (v2 → v3、再起動でバイト一致、v3 は値を保つ) は 41 秒で PASS。レビューを受けて v1 のケース・GI ベイク完了待ち・セクション単位の検査・後始末の範囲を直した版は、別の PBRApp (17:59 起動、ユーザーか別セッション) が動いていたため流せていない。

## 動作確認

1. PBRApp が起動していないことを確かめる (起動中なら閉じられるまで待つ。ユーザーのプロセスは閉じない)。
2. `python -I .claude/scenarios/pbrapp-settings-migration.py --build` を流す。期待: 最後の行が PASS、終了コード 0 (PBRApp を 4 回起動する。1 回あたり GI ベイク待ちを含めて十数秒〜数十秒)。シナリオは PBRApp.scene / settings.ini / gi_probe_cache.bin を退避して最後に戻す。
3. Debug もビルドできることを確かめる: `Source/NativeTools/Compile/Build/build-app.ps1 -App PBRApp -Configuration Debug`。期待: `OK PBRApp Debug Build`。
