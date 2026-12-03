"""レビュー地図のグラフを今のソースからメモリ上で組み直す共通部品。

Work Hub (D:/AI/work-hub) の codemap で、保存済みの facts.json を下敷きに、中身が変わったファイルだけ解析し直して
graph.build と annotate.apply を通す (「構造を読む」の静的な段と同じ)。Work Hub のデータは書き換えない。
使い方: 呼び出す側のシナリオの先頭で ensure_venv(__file__) を呼び、rebuild(check) で (グラフ, cfg) を受け取る。
review-map-rebuilt-edges.py にも同じ処理が書いてある (別の作業が未コミットのため、まだこちらへ移していない)。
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


def ensure_venv(script: str) -> None:
    """C++ の解析に要る tree_sitter_cpp は Work Hub の venv にだけあるので、無ければ venv の python で流し直す。"""
    if importlib.util.find_spec("tree_sitter_cpp") is not None:
        return
    if os.environ.get("SASAMI_REVIEW_MAP_REEXEC"):
        sys.exit("NG tree_sitter_cpp が Work Hub の venv にも無い")
    env = {**os.environ, "SASAMI_REVIEW_MAP_REEXEC": "1"}
    sys.exit(subprocess.run([str(HUB / ".venv/Scripts/python.exe"), os.path.abspath(script)], env=env).returncode)


def rebuild(repo: str, check):
    """グラフを組み直して (g, cfg) を返す。解析の失敗と走査の打ち切りは check に 0 番として報告する。"""
    sys.path.insert(0, str(HUB))
    from codemap import FACTS_VERSION, annotate, graph as cgraph, mapconf, pipeline, scan

    cfg = mapconf.load(repo)
    kind = scan.detect(repo)
    files, truncated = scan.walk(repo, kind, cfg)
    cache = json.loads((DATA / "facts.json").read_text(encoding="utf-8"))
    facts, reparsed = {}, 0
    for f in files:
        rel = f["rel"]
        data = (Path(repo) / rel).read_bytes()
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

    g = cgraph.build(repo, kind, facts, cfg)
    g.pop("funcs", None)
    g = annotate.apply(g, json.loads((DATA / "notes.json").read_text(encoding="utf-8")), cfg)
    return g, cfg
