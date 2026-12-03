"""Temporal upscaling inputs (render.upscale, task 20260823-todo198) on PBRApp.

What it checks (Source/Renderer/Runtime/RendererTemporalUpscale.cpp, MotionVectorRenderPass, MotionVector_PS.hlsl):
  - optional --build: PBRApp <config> builds with no error lines
  - render.upscale selftest -> OK (Halton table, jitter shifts a point by exactly the jitter UV, the motion
    vector math gives 0 for a still camera)
  - defaults: scale=1 jitter=0 mv=0, render size == output size, phases=0, mipBias=0, mvActive=0
  - bad arguments (scale 0.1 / 2 / abc, jitter 2) are rejected and change nothing
  - render.upscale 0.5 1 1: after a few frames render == output / 2 (+-1), phases 32..33 (FSR2: 8 * ratio^2),
    mipBias = log2(render / output) ~ -1, mvActive=1, jitterPx in [-0.5, 0.5] and changing between frames
  - a screenshot at scale 0.5 keeps the output size and differs from the scale 1 shot by more than the noise
    floor (two scale 1 shots)
  - a reflection probe capture at scale 0.5 finishes and the render size goes back to output / 2 after it
  - render.path 1 (hardware ray tracing, when available) runs at scale 1 without jitter / motion vectors,
    render.path 0 brings scale 0.5 back
  - render.upscale 1 0 0 restores render == output, phases=0, mipBias=0, mvActive=0
  - exe.log of this run has the "Renderer::BeginTemporalUpscaleFrame: render" line, no failed MotionVectors
    insertion and no MotionVector_PS compile failure
Run:      python -I .claude/scenarios/20260823-todo198.py [--build] [--config Release|Debug] [--keep <dir>]
Expected: one OK / NG line per check, last line PASS, exit code 0 (PBRApp is started and closed by the script).
"""
import argparse
import math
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
SETTLED_PCT = 1.0  # the moving fox alone stays near 0.26% (LEARNINGS 20261005-todo075)


def state(pipe):
    return lib.send_retry(pipe, "render.upscale")


def size(reply, key):
    value = lib.field(reply, key) or ""
    parts = value.split("x")
    return (int(parts[0]), int(parts[1])) if len(parts) == 2 and all(p.isdigit() for p in parts) else None


def png_size(path):
    with open(path, "rb") as f:
        head = f.read(24)
    return int.from_bytes(head[16:20], "big"), int.from_bytes(head[20:24], "big")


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

    work = tempfile.mkdtemp(prefix="upscale_")
    pipe_name = f"sasami_upscale_{os.getpid()}"
    pids = set()
    pipe = None
    try:
        pids = lib.launch(APP, args.config, pipe_name)
        pipe = lib.Pipe(pipe_name, 60)
        ready, reply = lib.wait_ready(pipe, "render.upscale", 90)
        rep.report("render.upscale answers OK", ready, reply)
        if not ready:
            return rep.finish()

        lib.check(pipe, rep, "render.upscale selftest", "OK selftest", lambda r: r.startswith("OK selftest"))
        r = state(pipe)
        rep.report("defaults: scale=1 jitter=0 mv=0, render == output, phases=0 mipBias=0 mvActive=0",
                   lib.field(r, "scale") == "1" and lib.field(r, "jitter") == "0" and lib.field(r, "mv") == "0"
                   and size(r, "render") is not None and size(r, "render") == size(r, "output")
                   and lib.field(r, "phases") == "0" and lib.field(r, "mipBias") == "0"
                   and lib.field(r, "mvActive") == "0", r)
        output = size(r, "output")

        for bad in ["0.1", "2", "abc", "1 2", "1 0 5", "0.5 1 abc", "1 0 0 0", "nan 1 1", "inf"]:
            lib.check(pipe, rep, f"render.upscale {bad}", "rejected", lambda r: r.startswith("ERR"))
        r = state(pipe)
        rep.report("rejected commands change nothing (scale=1 jitter=0 mv=0)",
                   lib.field(r, "scale") == "1" and lib.field(r, "jitter") == "0" and lib.field(r, "mv") == "0", r)

        # Sponza and the props stream in after boot (a scooter appears seconds later): shoot until two shots in a row
        # differ by less than SETTLED_PCT, so every later shot sees the same, loaded scene.
        for cmd in POSE:
            lib.send_retry(pipe, cmd)
        full_a = lib.capture(pipe, os.path.join(work, "scale1_a.png"))
        settled, settle_pct = False, None
        deadline = time.time() + SETTLE_TIMEOUT_S
        while time.time() < deadline:
            time.sleep(SETTLE_S)
            full_b = lib.capture(pipe, os.path.join(work, "scale1_b.png"))
            settle_pct, _, _ = lib.imgdiff(full_a, full_b)
            if settle_pct is not None and float(settle_pct) < SETTLED_PCT:
                settled = True
                break
            shutil.copy2(full_b, full_a)
        rep.report("scene settled (two scale 1 shots in a row nearly equal)", settled, f"changed>8={settle_pct}%")

        lib.check(pipe, rep, "render.upscale 0.5 1 1", "scale=0.5 jitter=1 mv=1",
                  lambda r: lib.field(r, "scale") == "0.5" and lib.field(r, "jitter") == "1" and lib.field(r, "mv") == "1")
        time.sleep(1.0)
        r = state(pipe)
        render = size(r, "render")
        half_ok = (output is not None and render is not None
                   and abs(render[0] - output[0] / 2) <= 1 and abs(render[1] - output[1] / 2) <= 1)
        rep.report("scale 0.5: render == output / 2", half_ok and size(r, "output") == output, r)
        phases = int(lib.field(r, "phases") or "0")
        rep.report("scale 0.5: phases 32..33", 32 <= phases <= 33, f"phases={phases}")
        mip = float(lib.field(r, "mipBias") or "nan")
        expected_mip = math.log2(render[0] / output[0]) if half_ok else float("nan")
        rep.report("scale 0.5: mipBias == log2(render / output)", abs(mip - expected_mip) < 0.01,
                   f"mipBias={mip} expected={expected_mip:.3f}")
        rep.report("scale 0.5: mvActive=1", lib.field(r, "mvActive") == "1", r)

        jitters = []
        for _ in range(4):
            time.sleep(0.2)
            jitters.append(lib.field(state(pipe), "jitterPx"))
        values = [float(v) for j in jitters if j for v in j.split(",")]
        rep.report("jitterPx stays in [-0.5, 0.5] and changes between frames",
                   len(values) == 8 and all(-0.5 <= v <= 0.5 for v in values) and len(set(jitters)) > 1,
                   f"jitterPx={jitters}")

        half = lib.capture(pipe, os.path.join(work, "scale05.png"))
        rep.report("scale 0.5 screenshot keeps the output size", png_size(half) == png_size(full_a),
                   f"scale1={png_size(full_a)} scale0.5={png_size(half)}")
        _, noise_px, _ = lib.imgdiff(full_a, full_b)
        pct, half_px, _ = lib.imgdiff(full_a, half)
        rep.report("scale 0.5 image differs from scale 1 by more than two scale 1 shots",
                   noise_px is not None and half_px is not None and half_px > max(2 * noise_px, 500),
                   f"noise changedPx={noise_px} scale0.5 changedPx={half_px} (changed>8={pct}%)")

        # A reflection probe capture renders its faces at scale 1, then the next frames go back to scale 0.5.
        lib.send_retry(pipe, "render.probe clear")
        lib.check(pipe, rep, "render.probe add", "OK added (at scale 0.5)", lambda r: r.startswith("OK added"))
        captured, reply = False, ""
        deadline = time.time() + 20
        while time.time() < deadline and not captured:
            reply = lib.send_retry(pipe, "render.probe status")
            s = lib.parse_status(reply)
            captured = s.get("captured") == "1" and s.get("pending") == "0" and s.get("capturing") == "0"
            time.sleep(0.3)
        rep.report("probe capture at scale 0.5 finishes", captured, reply)
        time.sleep(1.0)
        r = state(pipe)
        rep.report("after the probe capture: render == output / 2 again", size(r, "render") == render, r)
        lib.send_retry(pipe, "render.probe clear")

        # The hardware ray tracing path runs none of the raster passes: scale 1, no jitter, no motion vectors
        # while on it, scale 0.5 again after going back to raster. Skipped when the GPU has no DXR.
        path_reply = lib.send_retry(pipe, "render.path 1")
        time.sleep(1.0)
        path_now = lib.send_retry(pipe, "render.path")
        if not path_reply.startswith("OK") or not path_now.startswith("OK"):
            rep.report("render.path answers", False, f"set: {path_reply} get: {path_now}")
        elif lib.field(path_now, "renderPath") == "1":
            r = state(pipe)
            rep.report("render.path 1: render == output, phases=0, mvActive=0",
                       size(r, "render") == output and lib.field(r, "phases") == "0"
                       and lib.field(r, "mvActive") == "0", r)
            lib.send_retry(pipe, "render.path 0")
            time.sleep(1.0)
            r = state(pipe)
            rep.report("render.path 0: back to render == output / 2 with mvActive=1",
                       size(r, "render") == render and lib.field(r, "mvActive") == "1", r)
        else:
            print(f"-- render.path 1 not available, skipped ({path_reply})")
            lib.send_retry(pipe, "render.path 0")

        lib.send_retry(pipe, "render.upscale 1 0 0")
        time.sleep(1.0)
        r = state(pipe)
        rep.report("render.upscale 1 0 0 restores render == output, phases=0 mipBias=0 mvActive=0",
                   size(r, "render") == output and lib.field(r, "phases") == "0"
                   and lib.field(r, "mipBias") == "0" and lib.field(r, "mvActive") == "0", r)
        # The scene did not change under the shots: back at scale 1 the image is close to the first one again.
        full_c = lib.capture(pipe, os.path.join(work, "scale1_restored.png"))
        _, back_px, _ = lib.imgdiff(full_a, full_c)
        rep.report("scale 1 again is closer to the first scale 1 shot than the scale 0.5 shot is",
                   back_px is not None and half_px is not None and back_px * 2 < half_px,
                   f"restored changedPx={back_px} scale0.5 changedPx={half_px}")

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

    log = lib.log_since(lib.exe_log_path(APP, args.config), 0)
    lines = log.splitlines()
    rep.report("exe.log has the BeginTemporalUpscaleFrame resize line",
               any("Renderer::BeginTemporalUpscaleFrame: render" in l for l in lines), "")
    bad = [l for l in lines if "failed to insert MotionVectors" in l
           or ("MotionVector_PS" in l and ("fail" in l.lower() or "error" in l.lower()))]
    rep.report("exe.log has no MotionVectors insertion / compile failure", not bad, "; ".join(bad[:3]))
    if args.config == "Debug":
        _, _, unknown = lib.d3d12_lines(log)
        rep.report("Debug: no unknown D3D12 debug-layer messages", not unknown, "; ".join(unknown[:3]))
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
