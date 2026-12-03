"""Temporal upscaler (render.upscaler fsr, task 20260823-todo199) on PBRApp.

What it checks (Source/Renderer/Passes/PostProcess/TemporalUpscaler.cpp, FsrTemporalUpscaler.cpp,
RendererTemporalUpscale.cpp, ToneMapSceneColor in RendererGraphicsCommands.cpp):
  - optional --build: PBRApp <config> builds with no error lines
  - the FSR runtime DLLs (amd_fidelityfx_loader_dx12.dll / amd_fidelityfx_upscaler_dx12.dll) sit next to the exe
    (copied by the CopyFidelityFXRuntime target after Source/NativeTools/Compile/Build/fetch-fidelityfx.ps1)
  - defaults: upscaler=none active=0; bad arguments are rejected and change nothing
  - render.upscaler fsr at scale 1 without jitter / mv: active=0 and the status names what is missing
  - render.upscale 0.5 1 1 + render.upscaler fsr: active=1 status=ready
  - the FSR screenshot keeps the output size and is closer to the scale 1 shot than the plain (jittered,
    bilinear-stretched) scale 0.5 shots are, i.e. FSR output replaced the stretched scene color
  - render.upscaler none: active=0 again
  - exe.log of this run has "TemporalUpscaler: ready fsr" and no "TemporalUpscaler: failed" line
Run:      python -I .claude/scenarios/temporal-upscaler-fsr.py [--build] [--config Release|Debug] [--keep <dir>]
Expected: one OK / NG line per check, last line PASS, exit code 0 (PBRApp is started and closed by the script).
"""
import argparse
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib

APP = "PBRApp"
# Sponza corridor (LEARNINGS 20261005-todo075): textured arches and columns show the half-resolution blur.
POSE = ["camera.setTarget -9 2 0", "camera.setYawPitch 1.5708 0.05"]
SETTLE_S = 2.0
SETTLE_TIMEOUT_S = 40.0
SETTLED_PCT = 1.0
DLLS = ["amd_fidelityfx_loader_dx12.dll", "amd_fidelityfx_upscaler_dx12.dll"]


def upscaler(pipe, arg=""):
    return lib.send_retry(pipe, ("render.upscaler " + arg).strip())


def png_size(path):
    with open(path, "rb") as f:
        head = f.read(24)
    return int.from_bytes(head[16:20], "big"), int.from_bytes(head[20:24], "big")


def settle(pipe, work, name):
    """Shoot until two shots in a row differ by less than SETTLED_PCT; returns (shot, previous shot, settled)."""
    a = lib.capture(pipe, os.path.join(work, f"{name}_a.png"))
    deadline = time.time() + SETTLE_TIMEOUT_S
    while time.time() < deadline:
        time.sleep(SETTLE_S)
        b = lib.capture(pipe, os.path.join(work, f"{name}_b.png"))
        pct, _, _ = lib.imgdiff(a, b)
        if pct is not None and float(pct) < SETTLED_PCT:
            return b, a, True
        shutil.copy2(b, a)
    return a, a, False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--config", default="Release")
    ap.add_argument("--keep", default="")
    args = ap.parse_args()
    rep = lib.Reporter()

    if args.build:
        r, errors, exists = lib.build_app(APP, args.config)
        rep.report(f"build {APP} {args.config}", r.returncode == 0 and exists and not errors,
                   f"exit={r.returncode} errors={errors[:3]}")
        if not rep.ok:
            return rep.finish()

    missing = [d for d in DLLS if not os.path.exists(os.path.join(lib.exe_dir(args.config), d))]
    rep.report("FSR runtime DLLs next to the exe", not missing,
               f"missing {missing}: run Source/NativeTools/Compile/Build/fetch-fidelityfx.ps1 and build")

    work = tempfile.mkdtemp(prefix="upscaler_")
    pipe_name = f"sasami_upscaler_{os.getpid()}"
    pids = set()
    pipe = None
    try:
        pids = lib.launch(APP, args.config, pipe_name)
        pipe = lib.Pipe(pipe_name, 60)
        ready, reply = lib.wait_ready(pipe, "render.upscaler", 90)
        rep.report("render.upscaler answers OK", ready, reply)
        if not ready:
            return rep.finish()

        r = upscaler(pipe)
        rep.report("defaults: upscaler=none active=0", lib.field(r, "upscaler") == "none"
                   and lib.field(r, "active") == "0", r)
        for bad in ["dlss", "fsr 1", "abc"]:
            lib.check(pipe, rep, f"render.upscaler {bad}", "rejected", lambda r: r.startswith("ERR"))
        r = upscaler(pipe)
        rep.report("rejected commands change nothing (upscaler=none)", lib.field(r, "upscaler") == "none", r)

        # fsr without jitter / motion vectors stays off and says why.
        lib.check(pipe, rep, "render.upscaler fsr", "upscaler=fsr", lambda r: lib.field(r, "upscaler") == "fsr")
        time.sleep(0.5)
        r = upscaler(pipe)
        rep.report("fsr at scale 1 without jitter / mv: active=0, status names the missing inputs",
                   lib.field(r, "active") == "0" and "jitter" in r and "mv" in r, r)
        upscaler(pipe, "none")

        # Wait for the streamed props at scale 1: jitter without an upscaler moves the image every frame, so the
        # plain scale 0.5 shots never settle; two of them give the noise floor instead.
        for cmd in POSE:
            lib.send_retry(pipe, cmd)
        scale1, _, settled = settle(pipe, work, "scale1")
        rep.report("scene settled at scale 1 (two shots in a row nearly equal)", settled, "")
        lib.check(pipe, rep, "render.upscale 0.5 1 1", "scale=0.5 jitter=1 mv=1",
                  lambda r: lib.field(r, "scale") == "0.5" and lib.field(r, "jitter") == "1" and lib.field(r, "mv") == "1")
        time.sleep(1.0)
        plain_a = lib.capture(pipe, os.path.join(work, "plain05_a.png"))
        time.sleep(0.5)
        plain_b = lib.capture(pipe, os.path.join(work, "plain05_b.png"))

        upscaler(pipe, "fsr")
        time.sleep(1.5)
        r = upscaler(pipe)
        rep.report("scale 0.5 + fsr: active=1 status=ready", lib.field(r, "active") == "1"
                   and "status=ready" in r, r)
        fsr, _, fsr_settled = settle(pipe, work, "fsr05")
        rep.report("fsr image settles (no flicker between shots)", fsr_settled, "")
        rep.report("fsr screenshot keeps the output size", png_size(fsr) == png_size(plain_b),
                   f"plain={png_size(plain_b)} fsr={png_size(fsr)}")
        # FSR rebuilds detail from the jittered frames: its image is closer to the scale 1 image than either plain
        # (jittered, bilinear-stretched) scale 0.5 shot is.
        _, plain_a_px, _ = lib.imgdiff(scale1, plain_a)
        _, plain_b_px, _ = lib.imgdiff(scale1, plain_b)
        pct, fsr_px, _ = lib.imgdiff(scale1, fsr)
        rep.report("fsr image is closer to scale 1 than the plain scale 0.5 shots",
                   None not in (plain_a_px, plain_b_px, fsr_px) and fsr_px < min(plain_a_px, plain_b_px),
                   f"vs scale 1 changedPx: fsr={fsr_px} (changed>8={pct}%) plain={plain_a_px},{plain_b_px}")

        upscaler(pipe, "none")
        time.sleep(0.5)
        r = upscaler(pipe)
        rep.report("render.upscaler none: active=0", lib.field(r, "upscaler") == "none"
                   and lib.field(r, "active") == "0", r)
        # Back on at the same size: the kept context restarts its history (reset) and stays ready.
        upscaler(pipe, "fsr")
        time.sleep(1.0)
        r = upscaler(pipe)
        rep.report("none -> fsr again: active=1 status=ready", lib.field(r, "active") == "1"
                   and "status=ready" in r, r)
        upscaler(pipe, "none")
        lib.send_retry(pipe, "render.upscale 1 0 0")

        if args.keep:
            os.makedirs(args.keep, exist_ok=True)
            for name in os.listdir(work):
                if name.endswith(".png"):
                    shutil.copy2(os.path.join(work, name), args.keep)
    except (OSError, RuntimeError, ValueError) as e:
        rep.report("scenario ran without exceptions", False, str(e))
    finally:
        if pipe:
            pipe.close()
        lib.close(pids)
        shutil.rmtree(work, ignore_errors=True)

    lines = lib.log_since(lib.exe_log_path(APP, args.config), 0).splitlines()
    rep.report('exe.log has "TemporalUpscaler: ready fsr"', any("TemporalUpscaler: ready fsr" in l for l in lines), "")
    bad = [l for l in lines if "TemporalUpscaler: failed" in l]
    rep.report("exe.log has no TemporalUpscaler failure", not bad, "; ".join(bad[:3]))
    if args.config == "Debug":
        _, _, unknown = lib.d3d12_lines("\n".join(lines))
        rep.report("Debug: no unknown D3D12 debug-layer messages", not unknown, "; ".join(unknown[:3]))
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
