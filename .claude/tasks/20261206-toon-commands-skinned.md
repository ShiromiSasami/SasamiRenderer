---
title: "toon.apply / toon.face / toon.hair / toon.spec をスキンモデルにも効かせる"
status: done
agent: any
model: 
auto: false
priority: 3
created: 2026-12-06
updated: 2026-12-09
source: "20261021-todo059 の作業中に見つけた"
---
ToonApp のキャラは 2026-12-06 に StaticModel から SkinnedModel に変わった (`Sample/ToonApp/ToonCharacter.cpp`)。
一方で `toon.apply`、`toon.face list / mesh=`、`toon.hair mesh=`、`toon.spec` は `app.GetStaticModels()` だけを走査している
(`Source/Application/Debug/RemoteControl/DebugToonCommands.cpp` の 375 行、476 行、607 行付近と toon.spec)。

- [ ] これらのコマンドがスキンモデルのマテリアルも読み書きできるようにする (`SkinnedMeshComponent::GetMaterial / SetMaterial / GetMeshCount` がある)。model= の番号の振り方 (静的とスキンをどう並べるか) を決める。
- [ ] `.claude/scenarios/toon-specular-per-material.py` は静的モデルしか見なくなったので、キャラまで含めて確かめ直す。

## 統合
2026-12-09 に `20261209-merge-toon-rest.md` の段 3 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
