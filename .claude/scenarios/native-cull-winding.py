"""Front-face convention of the native Vulkan / OpenGL mesh paths against DX11 (task 20261101-todo043 C4).

`render.cull gbuffer=back|front` reaches the native opaque static / skinned mesh draws through
RhiBackendMeshFrameDesc::gbufferCull. For each of Release_DX11, Release_Vulkan, Release_OpenGL this launches PBRApp
headless, looks down the Sponza arcade, and captures gbuffer=none twice (noise), back and front. Per backend it builds
the mask of pixels whose max channel moved by more than 8 from `none` (colours differ between backends, the masks do
not depend on that). Checks:
  - every render.cull reply is OK and echoes the mode,
  - per backend: front changes the image (changed > MIN_FRONT_PCT and > NOISE_FACTOR x the none/none noise),
  - Vulkan and OpenGL against DX11: IoU(back,back) + IoU(front,front) > IoU(back,front) + IoU(front,back), and
    IoU(front,front) >= MIN_FRONT_IOU. A flipped winding would make the native `back` look like DX11's `front`.
Each app is closed with close-app.ps1; render.cull is set back to none before closing.

  python .claude/scenarios/native-cull-winding.py [--build] [--keep <dir>]

Needs PIL, so run it without -I. Prints one OK / NG line per check; exit code 0 when all pass.
"""
import argparse
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

from PIL import Image, ImageChops  # noqa: E402

APP = "PBRApp"
REFERENCE = "Release_DX11"
NATIVE = ("Release_Vulkan", "Release_OpenGL")
CAMERA = ["camera.setTarget -9 2 0", "camera.setYawPitch 1.5708 0.05"]
SETTLE_SECONDS = 1.0
MIN_FRONT_PCT = 1.0
NOISE_FACTOR = 3.0
MIN_FRONT_IOU = 0.5


def changed_mask(a_path, b_path):
    a = Image.open(a_path).convert("RGB")
    b = Image.open(b_path).convert("RGB")
    if a.size != b.size:
        raise RuntimeError(f"size differs: {a_path} {a.size} vs {b_path} {b.size}")
    r, g, bl = ImageChops.difference(a, b).split()
    return ImageChops.lighter(ImageChops.lighter(r, g), bl).point(lambda v: 255 if v > 8 else 0).convert("1")


def count(mask):
    return mask.convert("L").histogram()[255]


def pct(mask):
    return 100.0 * count(mask) / (mask.size[0] * mask.size[1])


def iou(a, b):
    if a.size != b.size:
        raise RuntimeError(f"mask size differs: {a.size} vs {b.size}")
    union = count(ImageChops.logical_or(a, b))
    return count(ImageChops.logical_and(a, b)) / union if union else 0.0


def capture_backend(rep, config, shot_dir):
    """Returns {"none1","none2","back","front": png path} or None."""
    pipe_name = f"SasamiRenderer.NativeCull.{config}.{os.getpid()}"
    started = set()
    pipe = None
    shots = {}
    try:
        started = lib.launch(APP, config, pipe_name)
        print(f"-- launched {APP} {config} pid={sorted(started)}")
        pipe = lib.Pipe(pipe_name, timeout=60)
        ready, reply = lib.wait_ready(pipe, "app.ui hide", 180)
        if not rep.report(f"{config}: pipe ready", ready, f"last reply: {reply}"):
            return None
        for cmd in CAMERA:
            r = lib.send_retry(pipe, cmd)
            rep.report(f"{config}: {cmd}", r.startswith("OK"), f"got: {r}")
        for name, mode in (("none1", "none"), ("none2", "none"), ("back", "back"), ("front", "front")):
            r = lib.send_retry(pipe, f"render.cull gbuffer={mode}")
            if not rep.report(f"{config}: render.cull gbuffer={mode}", r.startswith(f"OK gbuffer={mode}"), f"got: {r}"):
                return None
            time.sleep(SETTLE_SECONDS)
            shots[name] = lib.capture(pipe, os.path.join(shot_dir, f"{config}_{name}.png"))
        lib.send_retry(pipe, "render.cull gbuffer=none")
        return shots
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        rep.report(f"{config}: captured", False, f"{type(e).__name__}: {e}")
        return None
    finally:
        if pipe:
            pipe.close()
        lib.close(started)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", action="store_true", help="build PBRApp for the three backends first")
    parser.add_argument("--keep", help="copy the captured PNGs here")
    args = parser.parse_args()

    rep = lib.Reporter()
    if args.build:
        for config in (REFERENCE,) + NATIVE:
            proc, errors, _ = lib.build_app(APP, config)
            if not rep.report(f"build {APP} {config}", proc.returncode == 0 and not errors,
                              f"exit={proc.returncode} errors={errors[:3]}"):
                return rep.finish()

    shot_dir = tempfile.mkdtemp(prefix="native_cull_", dir=os.path.join(lib.REPO, "Build", "tmp"))
    try:
        masks = {}
        for config in (REFERENCE,) + NATIVE:
            if lib.check_exe_fresh(rep, APP, config) is False:
                continue
            shots = capture_backend(rep, config, shot_dir)
            if not shots:
                continue
            noise = pct(changed_mask(shots["none1"], shots["none2"]))
            back = changed_mask(shots["none1"], shots["back"])
            front = changed_mask(shots["none1"], shots["front"])
            print(f"-- {config}: changed>8 noise={noise:.3f}% back={pct(back):.3f}% front={pct(front):.3f}%")
            threshold = max(MIN_FRONT_PCT, NOISE_FACTOR * noise)
            rep.report(f"{config}: front cull changes the image ({pct(front):.3f}% >= {threshold:.3f}%)",
                       pct(front) >= threshold)
            masks[config] = (back, front)

        ref = masks.get(REFERENCE)
        rep.report(f"{REFERENCE} reference captured", ref is not None)
        for config in NATIVE:
            if ref is None or config not in masks:
                rep.report(f"{config}: compared against {REFERENCE}", False, "missing captures")
                continue
            back, front = masks[config]
            same_back, same_front = iou(back, ref[0]), iou(front, ref[1])
            cross = iou(back, ref[1]) + iou(front, ref[0])
            print(f"-- {config} vs {REFERENCE}: IoU back/back={same_back:.3f} front/front={same_front:.3f} "
                  f"crossed={cross:.3f}")
            rep.report(f"{config}: same-mode masks overlap more than crossed ({same_back + same_front:.3f} > {cross:.3f})",
                       same_back + same_front > cross)
            rep.report(f"{config}: IoU front/front {same_front:.3f} >= {MIN_FRONT_IOU}", same_front >= MIN_FRONT_IOU)
    finally:
        if args.keep:
            os.makedirs(args.keep, exist_ok=True)
            for name in os.listdir(shot_dir):
                shutil.copy2(os.path.join(shot_dir, name), args.keep)
            print(f"-- shots copied to {args.keep}")
        shutil.rmtree(shot_dir, ignore_errors=True)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
