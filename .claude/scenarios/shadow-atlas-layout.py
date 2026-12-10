"""Directional shadow cascades as array or atlas (`render.shadowatlas`, task 20260829-todo144). DX12 only.

What it checks:
  - optional --build: PBRApp <config> builds with no error lines
  - dxc -WX compiles every shader that reads the cascades or builds the cascade HZB (ps_6_6 / cs_6_6)
  - PBRApp starts; `render.shadowatlas` reports the array by default (4096x4096x4, 256 MiB) and rejects a bad value
  - `debug.dumptarget shadow0` on the array writes a 4096x4096 PNG (Debug prints the id=527 count of each dump)
  - `render.shadowatlas 1` plans the atlas (4096x10240x1, 160 MiB, cascades 0,0 / 0,4096 at 4096 and 0,8192 / 2048,8192
    at 2048); after a few frames the live texture is the atlas, exe.log has the rebuild line, and
    `debug.dumptarget shadow0` writes a 4096x10240 PNG
  - from POSE (a wide view of shadowed buildings) the frame with the atlas stays close to the array frame
    (changed>8 <= ATLAS_MAX_PCT; 0.032% when written)
  - `render.shadowatlas 0` returns to the 256 MiB array and the frame matches the first array frame within the noise
  - --config Debug: no [D3D12] debug-layer line beyond the known sev=2 ids (sasami_lib.KNOWN_D3D12_IDS)
The Shadow pass GPU time of both layouts is printed (not judged: GPU timings vary run to run).
Run:      python -I .claude/scenarios/shadow-atlas-layout.py [--build] [--config Release|Debug] [--keep <dir>]
Expected: one OK / NG line per check, last line PASS, exit code 0 (PBRApp is started and closed by the script).
"""
import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

APP = "PBRApp"
SHADERS = os.path.join(lib.REPO, "Shaders")
COMPILES = [
    ("ps_6_6", "PSMain", r"Raster\Lighting\PBR\CookTorranceGGX_PS.hlsl"),
    ("ps_6_6", "PSMain", r"Raster\Lighting\Deferred\DeferredLighting_PS.hlsl"),
    ("ps_6_6", "PSMain", r"Debug\GBuffer\GBufferDebug_PS.hlsl"),
    ("ps_6_6", "PSMain", r"Shared\Basic\BasicShader.hlsl"),
    ("ps_6_6", "PSMain", r"Effects\Volumetric\Fog\VolumetricFog_PS.hlsl"),
    ("ps_6_6", "PSMain", r"Effects\Volumetric\Fog\VolumetricFogInject_PS.hlsl"),
    ("cs_6_6", "CSCopyDepthArray", r"Compute\Culling\ClusterHzb_CS.hlsl"),
    ("cs_6_6", "CSCopyDepth", r"Compute\Culling\ClusterHzb_CS.hlsl"),
    ("cs_6_6", "CSDownsample", r"Compute\Culling\ClusterHzb_CS.hlsl"),
]
ARRAY_PLAN = "0,0,4096,0;0,0,4096,1;0,0,4096,2;0,0,4096,3"
ATLAS_PLAN = "0,0,4096,0;0,4096,4096,0;0,8192,2048,0;2048,8192,2048,0"
# A wide view with shadowed buildings (the start pose is a close-up wall with no shadow edge, which diffs 0.0%).
POSE = ["camera.setTarget -40 30 -60", "camera.setYawPitch 0.6 0.4"]
SETTLE_SECONDS = 1.5
ATLAS_MAX_PCT = 5.0
NOISE_FACTOR = 3.0
NOISE_FLOOR_PCT = 0.5


def png_size(path):
    with open(path, "rb") as f:
        head = f.read(24)
    if head[:8] != b"\x89PNG\r\n\x1a\n":
        return None
    return struct.unpack(">II", head[16:24])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--config", default="Release")
    ap.add_argument("--keep", default="")
    args = ap.parse_args()
    rep = lib.Reporter()
    report = rep.report

    if args.build:
        r, errors, exists = lib.build_app(APP, args.config)
        report(f"build {APP} {args.config}", r.returncode == 0 and exists and not errors,
               f"exit={r.returncode} errors={errors[:3]}")
        if not rep.ok:
            return rep.finish()

    dxc = lib.find_dxc()
    report("dxc found", dxc is not None)
    tmp_root = os.path.join(lib.REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    work = tempfile.mkdtemp(prefix="shadow_atlas_", dir=tmp_root)
    if dxc:
        for profile, entry, rel in COMPILES:
            out = os.path.join(work, f"{entry}.cso")
            r = subprocess.run([dxc, "-nologo", "-T", profile, "-E", entry, "-WX", "-I", SHADERS,
                                os.path.join(SHADERS, rel), "-Fo", out], capture_output=True, text=True)
            report(f"dxc {profile} -WX {os.path.basename(rel)} {entry}", r.returncode == 0 and os.path.exists(out),
                   f"rc={r.returncode} {r.stderr.strip()[:300]}")

    pipe_name = f"sasami_shadowatlas_{os.getpid()}"
    log_path = lib.exe_log_path(APP, args.config)
    pids = set()
    pipe = None
    try:
        pids = lib.launch(APP, args.config, pipe_name)
        pipe = lib.Pipe(pipe_name, 60)
        ready, reply = lib.wait_ready(pipe, "app.ui hide", 180)
        report("pipe ready (app.ui hide -> OK)", ready, reply)
        if not ready:
            return rep.finish()

        def send(cmd):
            return lib.send_retry(pipe, cmd)

        def shot(name):
            time.sleep(SETTLE_SECONDS)
            path = os.path.join(work, name + ".png")
            lib.capture(pipe, path)
            return path

        def shadow_ms():
            time.sleep(SETTLE_SECONDS)
            r = send("render.gputime")
            m = re.search(r"(?:^|\s)Shadow_\d+=([\d.]+)", r)
            return m.group(1) if m else f"? ({r[:160]})"

        def expect(reply, wanted, plan_size, plan_mib, plan):
            return (lib.field(reply, "wanted") == wanted and lib.field(reply, "planSize") == plan_size and
                    lib.field(reply, "planMiB") == plan_mib and lib.field(reply, "plan") == plan)

        r = send("render.shadowatlas")
        report("default -> shadowAtlas=0, array 4096x4096x4 256 MiB",
               lib.field(r, "shadowAtlas") == "0" and expect(r, "array", "4096x4096x4", "256", ARRAY_PLAN) and
               "texture=array 4096x4096 MiB=256" in r, r)
        r = send("render.shadowatlas 2")
        report("bad value -> ERR, still 0", r.startswith("ERR") and
               lib.field(send("render.shadowatlas"), "shadowAtlas") == "0", r)

        for cmd in POSE:
            report(cmd, send(cmd).startswith("OK"))
        array_a = shot("array_a")
        array_b = shot("array_b")
        array_ms = shadow_ms()

        # exe.log text written while each shadow0 dump ran (Debug only): the known dump id=527 is excused only there.
        dump_logs = []

        def dump_shadow0(name, wanted_size, label):
            path = os.path.join(work, name)
            if os.path.exists(path):
                os.remove(path)
            offset = lib.log_size(log_path)
            r = send(f"debug.dumptarget shadow0 {path}")
            deadline = time.time() + 20
            status = r
            while time.time() < deadline and r.startswith("OK"):
                status = send("debug.screenshot.status")
                if status != "PENDING":
                    break
                time.sleep(0.2)
            size = png_size(path) if os.path.exists(path) else None
            report(f"debug.dumptarget shadow0 writes the {wanted_size[0]}x{wanted_size[1]} {label}",
                   status.startswith("OK") and size == wanted_size, f"{r} / {status} / {size}")
            if args.config == "Debug":
                time.sleep(SETTLE_SECONDS)
                dump_logs.append(lib.log_since(log_path, offset))
                print(f"-- id=527 lines during the {label} shadow0 dump: {dump_logs[-1].count('[D3D12] id=527')}")

        # The array dump tells whether a debug-layer line from the dump comes from the atlas or from the dump itself.
        dump_shadow0("array_shadow0.png", (4096, 4096), "array slice")

        log_offset = lib.log_size(log_path)
        r = send("render.shadowatlas 1")
        report("shadowatlas 1 -> plan atlas 4096x10240x1 160 MiB",
               lib.field(r, "shadowAtlas") == "1" and expect(r, "atlas", "4096x10240x1", "160", ATLAS_PLAN), r)
        time.sleep(SETTLE_SECONDS)
        r = send("render.shadowatlas")
        report("live texture is the atlas (texture=atlas 4096x10240 MiB=160)",
               "texture=atlas 4096x10240 MiB=160" in r, r)
        log = lib.log_since(log_path, log_offset)
        report("exe.log: rebuilt as atlas 4096x10240 160 MiB",
               "directional shadow atlas 4096x10240 x1 slice(s), 160 MiB" in log,
               "no 'ShadowMapManager: directional shadow atlas' line since the switch")

        dump_shadow0("atlas_shadow0.png", (4096, 10240), "atlas")

        atlas = shot("atlas")
        atlas_ms = shadow_ms()

        r = send("render.shadowatlas 0")
        time.sleep(SETTLE_SECONDS)
        r = send("render.shadowatlas")
        report("shadowatlas 0 -> texture=array 4096x4096 MiB=256", "texture=array 4096x4096 MiB=256" in r, r)
        array_back = shot("array_back")

        noise, _, _ = lib.imgdiff(array_a, array_b)
        diff_atlas, _, _ = lib.imgdiff(array_a, atlas)
        diff_back, _, _ = lib.imgdiff(array_a, array_back)
        print(f"-- changed>8: array vs array {noise}%  array vs atlas {diff_atlas}%  array vs array after the round trip {diff_back}%")
        print(f"-- Shadow pass ms: array {array_ms}  atlas {atlas_ms} (not judged)")
        report(f"atlas frame close to the array frame (<= {ATLAS_MAX_PCT}%)",
               diff_atlas is not None and diff_atlas <= ATLAS_MAX_PCT, f"{diff_atlas}%")
        limit = max(NOISE_FACTOR * (noise or 0.0), NOISE_FLOOR_PCT)
        report(f"array after the round trip matches the first array frame (<= {limit:.3f}%)",
               diff_back is not None and diff_back <= limit, f"{diff_back}%")

        if args.config == "Debug":
            log = lib.log_since(log_path, 0)
            _, ids, unknown = lib.d3d12_lines(log)
            # Open issue, task 20261204-dumptarget-shadow-resting-state: debug.dumptarget shadowN assumes the shadow map
            # rests in PIXEL_SHADER_RESOURCE (RendererScreenshot.cpp) but it rests in 0xC0, so each dump logs two
            # id=527 lines on the shadow texture, array and atlas alike. Reported, not failed, until it is fixed; only
            # lines written while a dump ran are excused, so a 527 from the layout switch or normal frames still fails.
            shadow_res = set(re.findall(r"created id=(\d+) \S+ gpuVA=0x0 dim=3 width=4096 height=(?:4096|10240) "
                                        r"format=39 ", log))
            dump_527 = [l for d in dump_logs for l in lib.d3d12_lines(d)[0]
                        if l.startswith("[D3D12] id=527 sev=1") and
                        any(f"'RhiRes_{int(i):08d}'" in l for i in shadow_res)]
            if dump_527:
                print(f"-- known open issue: {len(dump_527)} x id=527 sev=1 on the shadow map during the dumps "
                      f"(task 20261204-dumptarget-shadow-resting-state)")
            for line in dump_527:
                if line in unknown:
                    unknown.remove(line)
            report("no unknown [D3D12] debug-layer line", not unknown, f"ids={ids} unknown={unknown[:3]}")
        if args.keep:
            os.makedirs(args.keep, exist_ok=True)
            for name in os.listdir(work):
                if name.endswith(".png"):
                    shutil.copy2(os.path.join(work, name), args.keep)
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        report("scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        lib.close(pids)
        shutil.rmtree(work, ignore_errors=True)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
