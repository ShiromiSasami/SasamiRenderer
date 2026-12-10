"""Source/Renderer の include の循環と Renderer.h の大きさを測る (タスク 20261017-todo065 の G6)。

include は行頭の #include "..." を文字列で拾う (#if 0 やコメントの中も数える)。"Renderer/..." と、自分のフォルダからの相対、Source/ と Source/Renderer/ からの相対を解決する。
ディレクトリは Source/Renderer の直下 1 段 (Scene, RayTracing, GI など) で数える。
測るもの:
  - ヘッダ同士 (.h -> .h) の循環 (強連結成分)。1 本でもあればヘッダの循環 include。
  - 直下ディレクトリ間で、両方向に include がある組 (.h と .cpp を含む。.h だけの数も出す)。
  - Renderer.h の行数と、Renderer.h を (間接に) include する .cpp の数 (Renderer.h を触ったときの再コンパイル数)。
--json <path> で結果を JSON にも書く。

流し方: python -I .claude/scenarios/renderer-include-cycles.py [--json Build/tmp/include-cycles.json]
期待: 全行 OK、終了コード 0。OK / NG は G6 の提案が前提にしている事実 (下の CHECKS) を見る。
数値は「計測」行に出るだけで、増減では落ちない。
"""
import json
import os
import re
import sys
from collections import defaultdict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

SRC = os.path.join(lib.REPO, "Source")
RENDERER = os.path.join(SRC, "Renderer")
SAMPLE = os.path.join(lib.REPO, "Sample")
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.M)


def rel(path):
    return os.path.relpath(path, lib.REPO).replace("\\", "/")


def collect(top=RENDERER):
    files = []
    for root, _, names in os.walk(top):
        for n in names:
            if n.endswith((".h", ".hpp", ".cpp", ".inl")):
                files.append(os.path.normpath(os.path.join(root, n)))
    return files


def resolve(src, inc):
    for base in (os.path.dirname(src), SRC, RENDERER):
        p = os.path.normpath(os.path.join(base, inc))
        if os.path.isfile(p):
            return p
    return None


def build_graph(files):
    edges = defaultdict(set)
    for f in files:
        with open(f, encoding="utf-8-sig", errors="replace") as fh:
            text = fh.read()
        for inc in INCLUDE_RE.findall(text):
            p = resolve(f, inc)
            if p and p.startswith((SRC, SAMPLE)):
                edges[f].add(p)
    return edges


def top_dir(path):
    r = os.path.relpath(path, RENDERER).replace("\\", "/")
    return r.split("/")[0] if "/" in r else "(root)"


def sccs(nodes, edges):
    """Tarjan (反復版)。2 個以上の成分だけ返す。"""
    index, low, on, stack, out = {}, {}, set(), [], []
    counter = [0]
    for start in nodes:
        if start in index:
            continue
        work = [(start, iter(sorted(edges.get(start, ()))))]
        index[start] = low[start] = counter[0]
        counter[0] += 1
        stack.append(start)
        on.add(start)
        while work:
            v, it = work[-1]
            advanced = False
            for w in it:
                if w not in nodes:
                    continue
                if w not in index:
                    index[w] = low[w] = counter[0]
                    counter[0] += 1
                    stack.append(w)
                    on.add(w)
                    work.append((w, iter(sorted(edges.get(w, ())))))
                    advanced = True
                    break
                if w in on:
                    low[v] = min(low[v], index[w])
            if advanced:
                continue
            work.pop()
            if work:
                low[work[-1][0]] = min(low[work[-1][0]], low[v])
            if low[v] == index[v]:
                comp = []
                while True:
                    w = stack.pop()
                    on.discard(w)
                    comp.append(w)
                    if w == v:
                        break
                if len(comp) > 1:
                    out.append(sorted(comp))
    return out


def includers(target, edges):
    rev = defaultdict(set)
    for a, bs in edges.items():
        for b in bs:
            rev[b].add(a)
    seen, todo = {target}, [target]
    while todo:
        for a in rev[todo.pop()]:
            if a not in seen:
                seen.add(a)
                todo.append(a)
    return sorted(f for f in seen if f.endswith(".cpp"))


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    out_json = None
    if "--json" in sys.argv:
        out_json = sys.argv[sys.argv.index("--json") + 1]
    rep = lib.Reporter()
    files = collect()
    edges = build_graph(files)
    headers = {f for f in files if not f.endswith(".cpp")}
    header_edges = {a: {b for b in bs if b in headers} for a, bs in edges.items() if a in headers}

    cycles = sccs(headers, header_edges)
    print(f"計測 ファイル {len(files)} (ヘッダ {len(headers)})、ヘッダ循環の成分 {len(cycles)}")
    for c in cycles:
        dirs = sorted({top_dir(f) for f in c})
        print(f"計測   成分 {len(c)} ファイル / ディレクトリ {','.join(dirs)}")
        for f in c:
            print(f"計測     {rel(f)} -> " + ", ".join(rel(b) for b in sorted(header_edges.get(f, ())) if b in c))

    dir_all, dir_h = defaultdict(int), defaultdict(int)
    for a, bs in edges.items():
        for b in bs:
            da, db = top_dir(a), top_dir(b)
            if da != db:
                dir_all[(da, db)] += 1
                if a in headers:
                    dir_h[(da, db)] += 1
    mutual = sorted({tuple(sorted(k)) for k in dir_all if (k[1], k[0]) in dir_all})
    print(f"計測 両方向に include がある直下ディレクトリの組 {len(mutual)}")
    for x, y in mutual:
        print(f"計測   {x}<->{y}: {x}->{y} {dir_all[(x, y)]} (h {dir_h[(x, y)]}), {y}->{x} {dir_all[(y, x)]} (h {dir_h[(y, x)]})")

    renderer_h = os.path.normpath(os.path.join(RENDERER, "Runtime", "Renderer.h"))
    with open(renderer_h, encoding="utf-8-sig", errors="replace") as fh:
        renderer_lines = fh.read().count("\n")
    users = includers(renderer_h, edges)
    app_files = collect(os.path.join(SRC, "Application")) + collect(SAMPLE)
    all_edges = dict(edges)
    all_edges.update(build_graph(app_files))
    all_users = includers(renderer_h, all_edges)
    print(f"計測 Renderer.h {renderer_lines} 行、間接に include する .cpp は Renderer {len(users)}、"
          f"Application と Sample を含めて {len(all_users)}")

    # G6 の提案が前提にしている事実
    settings_h = os.path.normpath(os.path.join(RENDERER, "Settings", "RenderSettings.h"))
    with open(settings_h, encoding="utf-8-sig", errors="replace") as fh:
        settings_text = fh.read()
    rts_uses = [ln for ln in settings_text.splitlines() if "RayTracingScene" in ln and "#include" not in ln]
    rep.report("Settings/RenderSettings.h は RayTracingScene の名前を使っていない (include は外せる候補)", not rts_uses,
               "; ".join(rts_uses[:3]))
    prof = os.path.join(SRC, "Common", "Profiling", "Profiler.cpp")
    with open(prof, encoding="utf-8-sig", errors="replace") as fh:
        rep.report("Common/Profiling/Profiler.cpp が Renderer/ を include していない",
                   not re.search(r'#\s*include\s*"Renderer/', fh.read()))
    rep.report("Source/Foundation が無い (旧パスは Common に移った)", not os.path.isdir(os.path.join(SRC, "Foundation")))
    rep.report("ヘッダ循環の計測ができた (Renderer.h を include する .cpp が 1 つ以上)", len(users) > 0)

    if out_json:
        os.makedirs(os.path.dirname(os.path.abspath(out_json)), exist_ok=True)
        with open(out_json, "w", encoding="utf-8") as fh:
            json.dump({
                "header_cycles": [[rel(f) for f in c] for c in cycles],
                "mutual_dirs": {f"{x}<->{y}": [dir_all[(x, y)], dir_all[(y, x)], dir_h[(x, y)], dir_h[(y, x)]]
                                for x, y in mutual},
                "renderer_h_lines": renderer_lines,
                "renderer_h_cpp_users": len(users),
                "renderer_h_cpp_users_all": len(all_users),
            }, fh, ensure_ascii=False, indent=1)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
