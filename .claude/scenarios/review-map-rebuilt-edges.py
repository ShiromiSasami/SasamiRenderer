"""今のソースからレビュー地図のグラフをメモリ上で組み直し、依存線の向き先とセグメントを確かめる。

Work Hub (D:/AI/work-hub) の codemap で、保存済みの facts.json を下敷きに、中身が変わったファイルだけ解析し直して
graph.build と annotate.apply を通す (「構造を読む」の静的な段と同じ)。Work Hub のデータは書き換えない。
流し方: python .claude/scenarios/review-map-rebuilt-edges.py
期待: 全行 OK、終了コード 0。
1. WaterFogSheet と RenderEngine から WindTapGesture::Settings への線が無い (20261202-settings。WaterFogSheet の
   using Settings 別名を、Work Hub が同じ短い名前の WindTapGesture::Settings に解決していた)
2. WaterFogSheet が WaterFogSettings を持つ線 (own) がある
3. render-sim から app-framework への依存違反が出ない
4. IPerfCase の実装 10 クラスの責務重複 25 件 (20261202-brickgridcase) が ignore_findings にあり、指摘に出ない
5. その 10 クラスが今もあり、最初の基底が IPerfCase (クラスが消えたり基底が変わったら無視を見直す)
6. IApplication の実装 4 クラス (Crowd / NeuralShader / RayMarch / Toon) のどの 2 つの組も、責務重複の指摘に
   出ない (20261202-crowdapp。ID ではなくクラスの組で見る)
7. その 4 クラスが今もあり、最初の基底が IApplication で、どれも seg.samples にある (同じセグメントの組は
   graph.py が重複判定から外すので無視設定は要らない。セグメントが分かれたら 6 を見直す)
8. render-runtime から heuristic の seg.renderer への依存違反が出ない (20261201-framecontext)
9. D3 から Frame / StrokeCutContext への線と、その 3 型を含む循環が無い (20261201-d3。Work Hub の graph.py が
   型の 2 つ以上あるファイルの名前空間直下の関数を最初の型に付けていた)
"""
import hashlib
import importlib.util
import json
import os
import subprocess
import sys
from pathlib import Path

HUB = Path("D:/AI/work-hub")
DATA = HUB / "data/review/SasamiRenderer-0aaaa2c7"
# C++ の解析に要る tree_sitter_cpp は Work Hub の venv にだけある
# (起動し直した子でも無ければ、もう一度起動せずに止める)
if importlib.util.find_spec("tree_sitter_cpp") is None:
    if os.environ.get("SASAMI_REVIEW_MAP_REEXEC"):
        sys.exit("NG tree_sitter_cpp が Work Hub の venv にも無い")
    env = {**os.environ, "SASAMI_REVIEW_MAP_REEXEC": "1"}
    sys.exit(subprocess.run([str(HUB / ".venv/Scripts/python.exe"), os.path.abspath(__file__)], env=env).returncode)

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402
sys.path.insert(0, str(HUB))
from codemap import FACTS_VERSION, annotate, graph as cgraph, mapconf, pipeline, scan  # noqa: E402

rep = lib.Reporter()
check = rep.report

cfg = mapconf.load(lib.REPO)
kind = scan.detect(lib.REPO)
files, truncated = scan.walk(lib.REPO, kind, cfg)
cache = json.loads((DATA / "facts.json").read_text(encoding="utf-8"))
facts, reparsed = {}, 0
for f in files:
    rel = f["rel"]
    data = (Path(lib.REPO) / rel).read_bytes()
    old = cache.get(rel)
    # pipeline.static_pass と同じく、解析に失敗した分は使い回さない
    if (old and old.get("v") == FACTS_VERSION and not old.get("facts", {}).get("error")
            and old.get("sha1") == hashlib.sha1(data).hexdigest()):
        facts[rel] = old["facts"]
    else:
        facts[rel] = pipeline._parse(f["lang"], rel, data, cfg)
        reparsed += 1
failed = [rel for rel, fx in facts.items() if fx.get("error")]
check(f"0 {len(files)} ファイル中 {reparsed} を解析し直して失敗が無く、走査が打ち切られていない",
      not failed and not truncated, failed[:5] + (["max_files で打ち切り"] if truncated else []))

g = cgraph.build(lib.REPO, kind, facts, cfg)
g.pop("funcs", None)
static_cycles = [f for f in g["findings"] if f.get("type") == "cycle"]   # 保存済みノートを重ねる前の、今の線からの循環
g = annotate.apply(g, json.loads((DATA / "notes.json").read_text(encoding="utf-8")), cfg)

WFS = "cpp:SasamiEngine::Renderer::WaterFogSheet"
ENGINE = "cpp:SasamiEngine::Renderer::Runtime::RenderEngine"
TAP = "cpp:SasamiEngine::Application::Input::WindTapGesture::Settings"
bad = [f"{e['kind']} {e['src']}" for e in g["edges"] if e["dst"] == TAP and e["src"] in (WFS, ENGINE)]
check("1 WaterFogSheet / RenderEngine から WindTapGesture::Settings への線が無い", not bad, bad)
own = [e for e in g["edges"] if e["src"] == WFS and e["kind"] == "own"
       and e["dst"] == "cpp:SasamiEngine::Renderer::Settings::WaterFogSettings"]
check("2 WaterFogSheet -> WaterFogSettings (own) がある", bool(own), "線が無い")
segv = [f["id"] for f in g["findings"] if f["id"] == "f.segv.seg.render-sim|seg.app-framework"]
check("3 render-sim -> app-framework の依存違反が無い", not segv, segv)

# 4-5: IPerfCase の実装同士は override の名前がそろうので責務重複の誤検知になる (20261202-brickgridcase)
DIAG = [f"cpp:SasamiEngine::Application::Diagnostics::{c}"
        for c in ("BrickGridCase", "CrowdCase", "GBufferDrawCase", "StreamCase", "TextureUploadCase")]
PERF = [f"cpp:SasamiEngine::Sample::PerfLab::{c}"
        for c in ("MemcpyCase", "MeshCodecCase", "MeshLoadCase", "MeshQuantizeCase", "VertexCacheCase")]
expected = [f"f.dup.{a}|{b}" for a in DIAG for b in PERF]
ignored = set(cfg.get("ignore_findings") or [])
bad = [i for i in expected if i not in ignored] + [f["id"] for f in g["findings"] if f["id"] in expected]
check(f"4 IPerfCase 実装の責務重複 {len(expected)} 件が ignore_findings にあり、指摘に出ない", not bad, bad[:3])
nodes = {n["id"]: n for n in g["nodes"]}
stale = [f"{n}: {nodes[n]['bases'] if n in nodes else '無い'}" for n in DIAG + PERF
         if n not in nodes or nodes[n]["bases"][:1] != ["IPerfCase"]]
check("5 その 10 クラスがどれも残っていて、最初の基底が IPerfCase", not stale, stale[:3])

# 6-7: IApplication の実装同士は override 名がそろうが、同じ seg.samples にあるので重複判定から外れる (20261202-crowdapp)
# 保存済みノートの指摘 (f.claude.*) も拾えるよう、ID ではなく種別とクラスの組で見る (annotate._finding_key と同じ扱い)
APPS = ["cpp:SasamiEngine::Sample::Crowd::CrowdApp", "cpp:SasamiEngine::Sample::NeuralShader::NeuralShaderApp",
        "cpp:SasamiEngine::Sample::RayMarch::RayMarchApp", "cpp:SasamiEngine::Sample::Toon::ToonApp"]
bad = [f["id"] for f in g["findings"]
       if annotate.TYPE_ALIAS.get(f.get("type", ""), f.get("type", "")) == "duplication"
       and len(set(f.get("nodes") or []) & set(APPS)) >= 2]
check("6 IApplication 実装 4 クラスのどの組も責務重複の指摘に出ない", not bad, bad[:3])
stale = [f"{n}: {(nodes[n]['bases'][:1], nodes[n]['segment']) if n in nodes else '無い'}" for n in APPS
         if n not in nodes or nodes[n]["bases"][:1] != ["IApplication"] or nodes[n]["segment"] != "seg.samples"]
check("7 その 4 クラスがどれも残っていて、最初の基底が IApplication、セグメントが seg.samples", not stale, stale[:3])

# 8: レンダラーランタイムから heuristic の seg.renderer への違反 (20261201-framecontext)。保存済み graph.json に頼らず、
# 今のソースで pin の無い新しいクラスが render-runtime から使われていないかを見る。apply() は起点ノードだけで指摘を
# まとめ、ignore_findings でも外すので、それを通さない segment_violations() の結果で見る
segv = [f"{f['id']} {f.get('edges', [])[:2]}" for f in annotate.segment_violations(g, cfg)
        if f["id"] == "f.segv.seg.render-runtime|seg.renderer"]
check("8 render-runtime -> seg.renderer の依存違反が無い", not segv, segv)

# 9: MeshStrokeCutter.cpp の名前空間直下の公開関数の呼び出しが、最初の型 D3 からの線にならない (20261201-d3)
GEO = "cpp:SasamiEngine::Renderer::Geometry::"
STROKE = {GEO + c for c in ("D3", "Frame", "StrokeCutContext")}
bad = [f"{n} が無い" for n in sorted(STROKE) if n not in nodes]
bad += [e["id"] for e in g["edges"] if e["src"] == GEO + "D3" and e["dst"] in STROKE]
bad += [f["id"] for f in static_cycles if set(f.get("nodes") or []) & STROKE]
check("9 D3 / Frame / StrokeCutContext があり、D3 からほかの 2 型への線と、3 型を含む循環が無い", not bad, bad[:3])
print("seg.renderer (pin 無し) のクラス:", sorted(n["id"] for n in g["nodes"] if n.get("segment") == "seg.renderer"))
print("残りのセグメント違反:", sorted(f["id"] for f in g["findings"] if f["id"].startswith("f.segv.")))
sys.exit(rep.finish())
