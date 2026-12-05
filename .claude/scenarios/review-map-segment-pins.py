"""Work Hub のレビュー地図で、.claude/review-map.json のセグメント定義と pins が効いているかを確かめる。

Work Hub (D:/AI/work-hub) の codemap を読み込み、保存済みの graph.json / notes.json に review-map.json を載せて
セグメント違反を出し直す (graph.py の pins の段と annotate.apply を通す)。データは書き換えない。
流し方: python .claude/scenarios/review-map-segment-pins.py
期待: 全行 OK、終了コード 0。
1. review-map.json の pins の先が、すべて review-map.json の segments にある
2. 20261202-cinemacharacter の 9 件の指摘に載っていた依存線が、どれも同じセグメント内か、許可された組になっている
3. Source/Application と Source/Renderer/Ocean のクラスが「サンプルアプリ」に入っていない
4. Claude の割り当てが無い (heuristic) Source/ と Sample/ のクラスが残っていない
5. CrowdCase と CoastalWindField のセグメント
6. 20261202-inittaskscheduler の 6 件 (Renderer / Common から出る依存違反) が出ない。Renderer / Common に入るクラスが無い
7. 20261201-framecontext の 3 本 (FrameRenderContext → ShadowRecordStats / PartialBehavior / FrameContext) が許可された組
(graph.json を出し直した後は 2 の指摘 id が無いので、Sample/ と Source/Application/ から出る線をすべて調べる)
"""
import json
import os
import sys
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

HUB = Path("D:/AI/work-hub")
DATA = HUB / "data/review/SasamiRenderer-0aaaa2c7"
sys.path.insert(0, str(HUB))
from codemap import annotate, mapconf  # noqa: E402

rep = lib.Reporter()
check = rep.report

cfg = mapconf.load(lib.REPO)
graph = json.loads((DATA / "graph.json").read_text(encoding="utf-8"))
notes = json.loads((DATA / "notes.json").read_text(encoding="utf-8"))

cfg_segs = {s["id"]: s for s in cfg["segments"]}
bad = sorted({sid for sid in cfg["pins"].values() if sid not in cfg_segs})
check("1 pins の先がすべて review-map.json の segments にある", not bad and len(cfg["pins"]) > 0, bad)

# 9 件の指摘に載っていた依存線 (保存済みの graph にある、出し直す前のもの)
FINDINGS = {"f.segv.seg.samples|seg.application", "f.segv.seg.samples|seg.common", "f.segv.seg.samples|seg.renderer",
            "f.segv.seg.samples|seg.sample-cinemaapp", "f.segv.seg.samples|seg.sample-perflabapp",
            "f.segv.seg.samples|seg.sample-waveapp", "f.segv.seg.sample-pbrapp|seg.app-framework",
            "f.segv.seg.sample-waveapp|seg.samples", "f.segv.seg.sample-perflabapp|seg.samples"}
target_edges = {e for f in graph["findings"] if f["id"] in FINDINGS for e in f["edges"]}

# graph.py の「4. セグメント」の config と pins の段を、保存済みの graph に当てる
segments = {s["id"]: s for s in graph["segments"]}
for s in cfg["segments"]:
    segments[s["id"]] = {**segments.get(s["id"], {}), **s, "source": "config"}
for n in graph["nodes"]:
    sid = annotate._pin(n, cfg["pins"])
    if sid and not n.get("external"):
        n["segment"] = sid
graph["segments"] = list(segments.values())
graph = annotate.apply(graph, notes, cfg)

segs = {s["id"]: s for s in graph["segments"]}
nodes = {n["id"]: n for n in graph["nodes"]}
# graph.json を出し直した後は 9 件の指摘 id が無く target_edges が空になる。そのときは同じ範囲 (Sample/ と
# Source/Application/ から出る線) をすべて調べ、0 本で素通りしないようにする
if not target_edges:
    target_edges = {e["id"] for e in graph["edges"]
                    if not nodes[e["dst"]].get("external")
                    and nodes[e["src"]]["file"].startswith(("Sample/", "Source/Application/"))}
still = []
for e in graph["edges"]:
    if e["id"] in target_edges:
        a, b = nodes[e["src"]]["segment"], nodes[e["dst"]]["segment"]
        if a != b and b not in (segs[a].get("allowed") or []):
            still.append(f"{e['id']} ({a}->{b})")
check(f"2 9 件の依存線 {len(target_edges)} 本が許可された組になる", target_edges and not still, still[:5])

real = [n for n in graph["nodes"] if not n.get("external")]
wrong = [n["name"] for n in real if n["segment"] == "seg.samples"
         and (n["file"].startswith("Source/Application/") or n["file"].startswith("Source/Renderer/Ocean/"))]
check("3 Source/Application と Renderer/Ocean がサンプルアプリに無い", not wrong, wrong[:10])
heur = [n["file"] for n in real if n.get("segment_src") == "heuristic" and n["file"].startswith(("Source/", "Sample/"))]
check("4 heuristic のクラスが残らない", not heur, heur[:10])
want = {"cpp:SasamiEngine::Application::Diagnostics::CrowdCase": "seg.app-framework",
        "cpp:SasamiEngine::Renderer::Ocean::CoastalWindField": "seg.render-sim"}
got = {k: nodes[k]["segment"] if k in nodes else None for k in want}
check("5 CrowdCase はアプリケーションフレームワーク、CoastalWindField はシミュレーション", got == want, got)

OLD_SEGS = {"seg.renderer", "seg.common"}
left = [f["id"] for f in graph["findings"] if f["id"].startswith("f.segv.") and OLD_SEGS & set(f["id"][7:].split("|"))]
old = [n["name"] for n in real if n["segment"] in OLD_SEGS]
swrt = nodes.get("cpp:SasamiEngine::Renderer::SwrtReSTIRLightingRenderPass", {}).get("segment")
check("6 Renderer / Common の依存違反とクラスが無い、SwrtReSTIRLightingRenderPass は render-graph",
      not left and not old and swrt == "seg.render-graph", left + old[:10] + [swrt])

FRC = "cpp:SasamiEngine::Renderer::Runtime::FrameRenderContext"
# 指摘に載っていた 3 本 (own 2 本と ref 1 本)。include の線は違反の判定に使われないので見ない
frc_want = {("own", FRC + "::ShadowRecordStats"), ("own", "cpp:SasamiEngine::Renderer::SWRTExecutor::PartialBehavior"),
            ("ref", "cpp:SasamiEngine::Renderer::Frame::RendererFrameCoordinator::FrameContext")}
frc = [e for e in graph["edges"] if e["src"] == FRC and (e["kind"], e["dst"]) in frc_want]
frc_missing = sorted(frc_want - {(e["kind"], e["dst"]) for e in frc})
frc_bad = [f"{e['dst']} ({nodes[e['src']]['segment']}->{nodes[e['dst']]['segment']})" for e in frc
           if nodes[e["src"]]["segment"] != nodes[e["dst"]]["segment"]
           and nodes[e["dst"]]["segment"] not in (segs[nodes[e["src"]]["segment"]].get("allowed") or [])]
check(f"7 FrameRenderContext から ShadowRecordStats / PartialBehavior / FrameContext への線 {len(frc)} 本が許可された組",
      not frc_missing and not frc_bad, frc_missing + frc_bad)

print("残りのセグメント違反:", sorted(f["id"] for f in graph["findings"] if f["id"].startswith("f.segv.")))
sys.exit(rep.finish())
