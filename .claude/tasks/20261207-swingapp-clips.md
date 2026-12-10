---
title: "SwingApp のキャラクターに走る・跳ぶ・ぶら下がるのクリップを付ける"
status: done
agent: any
model: 
auto: false
priority: 3
created: 2026-12-07
updated: 2026-12-09
source: "2026-12-07、20261031-todo226 の残り (M2 のアニメーション)"
---
## 経緯
20261031-todo226 では、クリップを「Kimodo で走る・跳ぶ・ぶら下がるを生成して VRoid に載せる」と決めた。しかし SwingApp の VRoid は、今はクリップ無しの立ち姿勢のまま動いている。体をワイヤー方向へ傾けることと、視線をアンカーへ向けることだけを付けた (Docs/Notes/swingapp.md)。

止まっている理由は 2 つある。
- Kimodo のテキストからの生成には、ゲート付きの meta-llama/Meta-Llama-3-8B-Instruct が要る。`hf auth login` をしていないので 401 になる (Docs/Notes/animation.md の 74-75 行)。
- Kimodo の BVH を VRoid に載せる経路は、CinemaApp の CPU スキニング (`SomaVroidRetarget` と `CinemaMotionActor`) しか無い。SkinnedModel や CharacterAnimator のクリップとしては読み込めない。

## やること
1. Hugging Face で Llama 3 の利用許諾を取り、WSL で `hf auth login` を済ませる (ユーザーの作業)。
2. Kimodo で run / jump / fall / hang (swing) / land の BVH を作り、Build/keep か Assets に置く。
3. `SomaVroidRetarget` の結果を、SkinnedModel のスケルトン用の SkeletonAnimation に変換する経路を作る。
4. SwingAvatar を CharacterAnimator の状態機械 (Idle / Run / Jump / Swing / Fall / Land、慣性補間) で動かし、Swing 中は aim IK で腕をアンカーへ向ける。

## 完了条件
- SwingApp で状態に応じてクリップが切り替わり、遷移で姿勢が飛ばない (画面で確認する)。
- `.claude/scenarios/swingapp-wire-swing.py` が通る。

## 判断してほしいこと

### Kimodo 用に Llama 3 の利用許諾と hf auth login を用意できますか
- [x] 用意する (済んだら、このタスクを自動実行に回してよい)
- [ ] Kimodo は使わず、ライセンスの合う外部の人型クリップを探して Assets に入れる
- [ ] 今は進めない (立ち姿勢と傾きのままにする)

## 回答 (2026-12-07 22:24、Work Hub から)

- Kimodo 用に Llama 3 の利用許諾と hf auth login を用意できますか: 用意する (済んだら、このタスクを自動実行に回してよい)

## 統合
2026-12-09 に `20261209-merge-character-anim-draw.md` の段 4 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
