---
title: "シナリオの共通部品 sasami_lib.py を git に入れる"
status: todo
agent: any
model: 
auto: false
priority: 3
created: 2026-12-06
updated: 2026-12-06
source: "20261017-todo065 の G6 のレビューで見つけた"
---
`.claude/scenarios/` のうち git に入っている 63 本の中で 61 本が `import sasami_lib` するが、`sasami_lib.py` は `.gitignore:7` の `.claude/` で外れていて追跡されていない (2026-12-06 に `git ls-files` と `git check-ignore -v` で確認)。共通部品 `review_map_lib.py` は追跡されている。クリーンなチェックアウトではこれらのシナリオが import の時点で止まる。

## やること
- `sasami_lib.py` に他の作業の未コミット変更が無いかを確かめてから `git add -f` でコミットする。混ざっていれば、その作業が落ち着くまで待つ。

- 2026-12-06 (20260917-todo083): `fresh_session` を足した。これを使う `pso-rhi-contact-shadow.py` と `fresh-session-selftest.py` はコミット済みなので、`sasami_lib.py` が入るまではクリーンなチェックアウトで動かない。

## 完了条件
- `git ls-files .claude/scenarios/sasami_lib.py` が 1 行を返す。
