#!/usr/bin/env python3
"""
確かめること: BistroExterior.fbx を分割したパート (BistroExterior.part00.fbx ...) から読んでも、ロード結果と描画が
元の 1 ファイルから読んだときと同じであること。

手順 (PBRApp、--config の構成で 4 回起動する):
  1. whole: Assets/Models/Bistro に元の BistroExterior.fbx だけを置き、.smesh キャッシュを消して起動 (パース) →
     もう一度起動 (キャッシュから)。
  2. parts: 元のファイルを作業フォルダへ退避し、--parts-dir のパートを置いて同じく 2 回起動。
  各起動では、カメラを固定した視点ごとに、絵が落ち着くまで撮ってから最後の 1 枚を残す (UI は隠す)。
判定:
  - 作られた .smesh キャッシュ (LoadedStaticMesh 全体: 頂点・インデックス・変換・マテリアル・テクスチャパス) が、
    見出しの元ファイルのサイズと更新時刻 (8..24 バイト目) を除いて whole と parts でバイト一致する。
  - exe.log の "ModelLoaderFbx: ... -> N submeshes, V vertices, T triangles" の合計が whole と parts で一致する。
  - 視点ごとの画像: whole(パース) と whole(キャッシュ) の差をばらつきの下限として、parts の画像との差が
    その下限以下である (下限が 0 なら changedPx=0)。
  - 実行ログの [D3D12] 行に既知の id 以外が無い (Debug のときに意味がある)。
後片付け: Assets/Models/Bistro を起動前の状態 (元の FBX があるか、パートがあるか) に戻し、PBRApp.scene と
PBRApp.settings.ini も起動前の内容に戻す。

流し方 (Windows の Python で。デバッグパイプを開くため):
  python.exe -I .claude/scenarios/bistro-split-identity.py --parts-dir Build/tmp/fbxsplit [--config Release]
  元の FBX がもうリポジトリに無いときは --whole Build/keep/BistroExterior.fbx で元ファイルの場所を渡す。
期待: 全行 OK、PASS、終了コード 0。撮った画像と exe.log は Build/tmp/bistro_split_identity/<config>/ に残る。
"""
import argparse
import glob
import os
import re
import shutil
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

APP = "PBRApp"
BISTRO_DIR = os.path.join(lib.REPO, "Assets", "Models", "Bistro")
WHOLE_NAME = "BistroExterior.fbx"
PART_GLOB = "BistroExterior.part[0-9][0-9].fbx"
CACHE_GLOB = "*Bistro_BistroExterior.fbx.1.smesh"
STATS = re.compile(r"ModelLoaderFbx: (\S+) -> (\d+) submeshes, (\d+) vertices, (\d+) triangles")
# Fixed views: (name, position xyz or None for the saved camera, yaw, pitch). Bistro sits at +60 on X.
VIEWS = [
    ("default", None, None, None),
    ("street", (60.0, 2.0, -25.0), 0.0, 0.0),
    ("overview", (60.0, 40.0, -90.0), 0.0, 0.35),
]
SETTLE_POLL_SEC = 3.0
SETTLE_TIMEOUT_SEC = 120


def cache_files(config):
    """The .smesh of BistroExterior.fbx at scale 1 in <exe>/AssetCache (the name embeds the source path)."""
    return glob.glob(os.path.join(lib.exe_dir(config), "AssetCache", CACHE_GLOB))


def settle_capture(pipe, path, work):
    """Capture until two shots in a row are pixel-identical (async loads and accumulation finished)."""
    prev = None
    deadline = time.time() + SETTLE_TIMEOUT_SEC
    n = 0
    while time.time() < deadline:
        time.sleep(SETTLE_POLL_SEC)
        shot = lib.capture(pipe, os.path.join(work, f"_settle_{n % 2}.png"))
        if prev is not None:
            _, px, _ = lib.imgdiff(prev, shot)
            if px == 0:
                shutil.copy2(shot, path)
                return True
        prev = shot
        n += 1
    if prev:
        shutil.copy2(prev, path)
    return False


def run_once(rep, config, tag, work):
    """Launch, shoot every view, close. Returns (stats tuples, {view: png}, log text)."""
    applog = lib.exe_log_path(APP, config)
    pipe_name = f"SasamiRenderer.BistroSplit.{os.getpid()}.{tag}"
    started, pipe, shots = set(), None, {}
    try:
        # Every run starts from the same saved camera / settings (backup taken at the first launch); raises while
        # the previous PBRApp still runs.
        lib.restore_session(APP)
        started = lib.launch(APP, config, pipe_name)
        pipe = lib.Pipe(pipe_name, timeout=120)
        ready, reply = lib.wait_ready(pipe, "app.ui hide", 900)
        if rep.report(f"{tag}: pipe ready", ready, f"last reply: {reply}"):
            for view, pos, yaw, pitch in VIEWS:
                if pos is not None:
                    lib.check(pipe, rep, "camera.setTarget %g %g %g" % pos, "OK", lambda r: r.startswith("OK"))
                    lib.check(pipe, rep, f"camera.setYawPitch {yaw:g} {pitch:g}", "OK", lambda r: r.startswith("OK"))
                path = os.path.join(work, f"{tag}_{view}.png")
                settled = settle_capture(pipe, path, work)
                rep.report(f"{tag}: view {view} settled (two identical shots in a row)", settled)
                shots[view] = path
    except Exception as e:  # noqa: BLE001 - a failure is an NG line
        rep.report(f"{tag}: run", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        lib.close(started)
    text = lib.log_since(applog, 0)
    shutil.copy2(applog, os.path.join(work, f"{tag}.exe.log"))
    return STATS.findall(text), shots, text


def totals(stats):
    return tuple(sum(int(s[i]) for s in stats) for i in (1, 2, 3))


def smesh_body(path):
    with open(path, "rb") as f:
        data = f.read()
    return data[:8] + data[24:]  # drop sourceFileSize / sourceWriteTime


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Debug", "Release"])
    ap.add_argument("--parts-dir", required=True, help="folder holding BistroExterior.partNN.fbx")
    ap.add_argument("--whole", help="the original BistroExterior.fbx when it is not in Assets/Models/Bistro")
    args = ap.parse_args()
    rep = lib.Reporter()

    root = os.path.join(lib.REPO, "Build", "tmp", "bistro_split_identity")
    work = os.path.join(root, args.config)
    stash = os.path.join(root, "stash")
    os.makedirs(work, exist_ok=True)
    os.makedirs(stash, exist_ok=True)
    if lib.app_pids(APP):  # any configuration: they share PBRApp.scene / .settings.ini
        rep.report("no PBRApp already running", False, "close it first")
        return rep.finish()

    parts_src = sorted(glob.glob(os.path.join(os.path.abspath(args.parts_dir), PART_GLOB)))
    if not rep.report("parts found in --parts-dir", parts_src, args.parts_dir):
        return rep.finish()
    whole_in_assets = os.path.join(BISTRO_DIR, WHOLE_NAME)
    whole_src = os.path.abspath(args.whole) if args.whole else whole_in_assets
    if not rep.report("original BistroExterior.fbx found", os.path.isfile(whole_src), whole_src):
        return rep.finish()

    # Remember the starting layout of Assets/Models/Bistro to restore it (the session files: lib.keep_session).
    had_whole = os.path.isfile(whole_in_assets)
    parts_before = sorted(glob.glob(os.path.join(BISTRO_DIR, PART_GLOB)))
    for p in parts_before:
        shutil.move(p, os.path.join(stash, os.path.basename(p)))
    if had_whole:
        shutil.move(whole_in_assets, os.path.join(stash, WHOLE_NAME))
        if not args.whole:
            whole_src = os.path.join(stash, WHOLE_NAME)

    results = {}
    try:
        for layout in ("whole", "parts"):
            placed = []
            if layout == "whole":
                shutil.copy2(whole_src, whole_in_assets)
                placed.append(whole_in_assets)
            else:
                for p in parts_src:
                    dst = os.path.join(BISTRO_DIR, os.path.basename(p))
                    shutil.copy2(p, dst)
                    placed.append(dst)
            for c in cache_files(args.config):
                os.remove(c)
            parsed = run_once(rep, args.config, f"{layout}_parse", work)
            caches = cache_files(args.config)
            rep.report(f"{layout}: .smesh cache written", len(caches) == 1, str(caches))
            if len(caches) == 1:
                shutil.copy2(caches[0], os.path.join(work, f"{layout}.smesh"))
            cached = run_once(rep, args.config, f"{layout}_cache", work)
            results[layout] = (parsed, cached)
            for p in placed:
                os.remove(p)
    finally:
        for p in glob.glob(os.path.join(BISTRO_DIR, PART_GLOB)) + glob.glob(os.path.join(BISTRO_DIR, WHOLE_NAME)):
            os.remove(p)
        if had_whole:
            shutil.move(os.path.join(stash, WHOLE_NAME), whole_in_assets)
        for p in parts_before:
            shutil.move(os.path.join(stash, os.path.basename(p)), p)
        lib.restore_session(APP, final=True)
        for c in cache_files(args.config):  # the next normal run rebuilds it from the restored layout
            os.remove(c)

    if set(results) != {"whole", "parts"}:
        return rep.finish()

    # 1. Load result: the serialized LoadedStaticMesh list.
    a, b = os.path.join(work, "whole.smesh"), os.path.join(work, "parts.smesh")
    if rep.report("both .smesh copies exist", os.path.isfile(a) and os.path.isfile(b)):
        rep.report(f"whole.smesh == parts.smesh except the source stamp ({os.path.getsize(a)} bytes)",
                   smesh_body(a) == smesh_body(b), f"sizes {os.path.getsize(a)} vs {os.path.getsize(b)}")

    # 2. Loader stats of the parse runs.
    whole_stats = [s for s in results["whole"][0][0] if s[0] == WHOLE_NAME]
    parts_stats = [s for s in results["parts"][0][0] if ".part" in s[0]]
    print(f"-- whole stats: {whole_stats}")
    print(f"-- parts stats: {parts_stats}")
    rep.report("whole parse logged BistroExterior.fbx", len(whole_stats) >= 1)
    rep.report(f"parts parse logged each part ({len(parts_src)})",
               sorted({s[0] for s in parts_stats}) == [os.path.basename(p) for p in parts_src])
    whole_tot = totals(whole_stats[:1])
    parts_tot = totals(parts_stats[:len(parts_src)])
    rep.report(f"submeshes / vertices / triangles: whole {whole_tot} == parts {parts_tot}", whole_tot == parts_tot)

    # 3. Images.
    for view, _, _, _ in VIEWS:
        shots = {(layout, i): results[layout][i][1].get(view) for layout in ("whole", "parts") for i in (0, 1)}
        if not rep.report(f"view {view}: all four shots taken", all(shots.values())):
            continue
        _, floor, _ = lib.imgdiff(shots[("whole", 0)], shots[("whole", 1)])
        floor = floor or 0
        print(f"-- view {view}: noise floor (whole parse vs whole cache) changedPx={floor}")
        for i, kind in enumerate(("parse", "cache")):
            _, px, out = lib.imgdiff(shots[("whole", 0)], shots[("parts", i)])
            rep.report(f"view {view}: whole vs parts_{kind} changedPx={px} <= floor {floor}",
                       px is not None and px <= floor, out.strip()[-200:])

    # 4. Debug layer (only meaningful on Debug).
    for layout in ("whole", "parts"):
        for i, kind in enumerate(("parse", "cache")):
            _, ids, unknown = lib.d3d12_lines(results[layout][i][2])
            rep.report(f"{layout}_{kind}: no unknown [D3D12] ids (ids={ids})", not unknown,
                       unknown[0][:200] if unknown else "")
    print(f"-- evidence in {work}")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
