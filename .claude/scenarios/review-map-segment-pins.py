"""Work Hub のレビュー地図で、.claude/review-map.json のセグメント定義と pins が効いているかを確かめる。

Work Hub (D:/AI/work-hub) の codemap を読み込み、保存済みの graph.json / notes.json に review-map.json を載せて
セグメント違反を出し直す (graph.py の pins の段と annotate.apply を通す)。データは書き換えない。
流し方: python .claude/scenarios/review-map-segment-pins.py
期待: 全行 OK、終了コード 0。
1. review-map.json の pins の先が、すべて定義済みのセグメントである
2. 20261202-cinemacharacter の 9 件の指摘 (f.segv.seg.samples|... など) が出ない
3. Source/Application と Source/Common/Ocean のクラスが「サンプルアプリ」に入っていない
4. Claude の割り当てが無い (heuristic) Source/ と Sample/ のクラスが残っていない
"""
import json
import sys
from pathlib import Path

HUB = Path("D:/AI/work-hub")
ROOT = Path(__file__).resolve().parents[2]
DATA = HUB / "data/review/SasamiRenderer-0aaaa2c7"
sys.path.insert(0, str(HUB))
from codemap import annotate, mapconf  # noqa: E402

fails = 0


def check(name, ok, detail=""):
    global fails
    print(f"{'OK' if ok else 'NG'} {name}" + ("" if ok else f" -- {detail}"))
    fails += 0 if ok else 1


cfg = mapconf.load(str(ROOT))
graph = json.loads((DATA / "graph.json").read_text(encoding="utf-8"))
notes = json.loads((DATA / "notes.json").read_text(encoding="utf-8"))

# graph.py の「4. セグメント」の config と pins の段を、保存済みの graph に当てる
segments = {s["id"]: s for s in graph["segments"]}
for s in cfg["segments"]:
    segments[s["id"]] = {**segments.get(s["id"], {}), **s, "source": "config"}
bad = sorted({sid for sid in cfg["pins"].values() if sid not in segments})
check("1 pins の先がすべて定義済み", not bad and len(cfg["pins"]) > 0, bad)
for n in graph["nodes"]:
    sid = annotate._pin(n, cfg["pins"])
    if sid and not n.get("external"):
        n["segment"] = sid
graph["segments"] = list(segments.values())
graph = annotate.apply(graph, notes, cfg)

ids = {f["id"] for f in graph["findings"]}
gone = ["f.segv.seg.samples|seg.application", "f.segv.seg.samples|seg.common", "f.segv.seg.samples|seg.renderer",
        "f.segv.seg.samples|seg.sample-cinemaapp", "f.segv.seg.samples|seg.sample-perflabapp",
        "f.segv.seg.samples|seg.sample-waveapp", "f.segv.seg.sample-pbrapp|seg.app-framework",
        "f.segv.seg.sample-waveapp|seg.samples", "f.segv.seg.sample-perflabapp|seg.samples"]
left = [i for i in gone if i in ids]
check("2 9 件の指摘が出ない", not left, left)

real = [n for n in graph["nodes"] if not n.get("external")]
wrong = [n["name"] for n in real if n["segment"] == "seg.samples"
         and (n["file"].startswith("Source/Application/") or n["file"].startswith("Source/Common/Ocean/"))]
check("3 Source/Application と Common/Ocean がサンプルアプリに無い", not wrong, wrong[:10])
heur = [n["file"] for n in real if n.get("segment_src") == "heuristic" and n["file"].startswith(("Source/", "Sample/"))]
check("4 heuristic のクラスが残らない", not heur, heur[:10])

print("残りのセグメント違反:", sorted(i for i in ids if i.startswith("f.segv.")))
sys.exit(1 if fails else 0)
