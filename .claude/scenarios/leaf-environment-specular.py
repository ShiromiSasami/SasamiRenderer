"""Environment specular on the Sponza vase-plant leaves in PBRApp, per indirect mode (task 20260827-todo180).

Camera -2.9,1.0,-1.77 yaw 1.5708 pitch 0.5 looks down at the vase plant at about (-1.95, 0.47, -1.77). Leaf pixels are
the strongly green pixels of the Albedo view inside the vase rectangle. Mean sRGB of those pixels is printed per shot.
What it checks:
  - GI mode (default, IBL 0, no reflection probe): render.gbuffer IndirectSpecular is ~0 on the leaves
  - the scene starts with no reflection probe (otherwise NG and stop: scene probes are saved, so they are not cleared)
  - GI mode + one reflection probe at the camera: the probe raises the leaf IndirectSpecular above the no-probe shot,
    and it stays small (< 8 of 255 per channel)
  - GI off (render.indirect none, sky ambient): the leaf IndirectSpecular is > 0 and ~0 after render.skyambient spec=0
  - the sky ambient specular / diffuse ratio on the leaves is printed (the "plastic" sheen; red channel dominates)
  - each render.gbuffer reply names the requested view
  - the starting render.indirect / skyambient spec / gbuffer view are put back and the added probe cleared before
    closing (PBRApp saves them to PBRApp.settings.ini); each restore reply must be OK
Run:      python .claude/scenarios/leaf-environment-specular.py [--config Release|Debug] [--keep <dir>]
          (needs PIL, so no -I)
Expected: one OK / NG line per check, last line PASS, exit code 0 (PBRApp is started and closed by the script).
"""
import argparse
import os
import shutil
import sys
import tempfile
import time

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib

APP = "PBRApp"
CAMERA_POS = "-2.9 1.0 -1.77"
CAMERA_YAW_PITCH = "1.5708 0.5"


def load(path):
    return np.asarray(Image.open(path).convert("RGB")).astype(float)


def leaf_mask(albedo):
    h, w, _ = albedo.shape
    region = np.zeros((h, w), bool)
    region[int(h * 0.18):int(h * 0.45), int(w * 0.42):int(w * 0.6)] = True
    g = albedo[..., 1]
    return region & (g > albedo[..., 0] * 1.2) & (g > albedo[..., 2] * 1.2)


def wait_field(pipe, cmd, pred, seconds):
    deadline = time.time() + seconds
    reply = ""
    while time.time() < deadline:
        reply = lib.send_retry(pipe, cmd)
        if pred(reply):
            return True, reply
        time.sleep(0.5)
    return False, reply


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release")
    ap.add_argument("--keep", default="")
    args = ap.parse_args()
    rep = lib.Reporter()

    work = args.keep or tempfile.mkdtemp(prefix="leaf_envspec_")
    os.makedirs(work, exist_ok=True)
    pipe_name = f"sasami_leafspec_{os.getpid()}"
    pids = set()
    pipe = None
    restore = []  # commands that put back what this run changed, sent in finally
    try:
        pids = lib.launch(APP, args.config, pipe_name)
        pipe = lib.Pipe(pipe_name, 60)
        ready, reply = lib.wait_ready(pipe, "render.get", 90)
        rep.report("render.get answers OK", ready, reply)
        if not ready:
            return rep.finish()
        # PBRApp saves these to PBRApp.settings.ini on exit, so put back the values it started with.
        view0 = reply.split("(")[1].split(")")[0] if "(" in reply else "FinalLit"
        method0 = lib.field(lib.send_retry(pipe, "render.indirect"), "method") or "gi"
        spec0 = lib.field(lib.send_retry(pipe, "render.skyambient"), "spec") or "1"
        restore = [f"render.skyambient spec={spec0}", f"render.indirect {method0}", f"render.gbuffer {view0}"]
        # Scene probes are saved with the scene; do not clear someone else's, only skip.
        probes0 = lib.field(lib.send_retry(pipe, "render.probe status"), "probes")
        rep.report("no reflection probe in the scene to start with", probes0 == "0", f"probes={probes0}")
        if not rep.ok:
            return rep.finish()
        lib.send_retry(pipe, "camera.setTarget " + CAMERA_POS)
        lib.send_retry(pipe, "camera.setYawPitch " + CAMERA_YAW_PITCH)
        lib.check(pipe, rep, "render.indirect gi", "gi=1", lambda r: lib.field(r, "gi") == "1")
        lib.check(pipe, rep, "render.skyambient spec=1", "spec=1", lambda r: lib.field(r, "spec") == "1")
        done, reply = wait_field(pipe, "render.gibake", lambda r: lib.field(r, "baked") == "1", 90)
        rep.report("GI probes baked or loaded", done, reply)

        def shot(name, view):
            reply = lib.send_retry(pipe, "render.gbuffer " + view)
            if f"({view})" not in reply:
                raise RuntimeError(f"render.gbuffer {view} applied another view: {reply}")
            time.sleep(0.6)
            return load(lib.capture(pipe, os.path.join(work, name + ".png")))

        mask = leaf_mask(shot("albedo", "Albedo"))
        rep.report("leaf pixels found in the vase rectangle", mask.sum() > 1000, f"pixels={int(mask.sum())}")
        if not rep.ok:
            return rep.finish()
        mean = lambda img: img[mask].mean(0)

        gi_spec = mean(shot("gi_spec", "IndirectSpecular"))
        gi_final = mean(shot("gi_final", "FinalLit"))
        print(f"-- GI: FinalLit={gi_final.round(1)} IndirectSpecular={gi_spec.round(1)}")
        rep.report("GI mode: leaf IndirectSpecular ~0 (no IBL, no probe)", gi_spec.max() < 1.0, f"{gi_spec.round(2)}")

        lib.check(pipe, rep, "render.probe add", "OK added index=0", lambda r: r.startswith("OK added index=0"))
        restore.append("render.probe clear")
        done, reply = wait_field(pipe, "render.probe status",
                                 lambda r: lib.field(r, "captured") == "1" and lib.field(r, "pending") == "0"
                                 and lib.field(r, "capturing") == "0", 20)
        rep.report("reflection probe captured", done, reply)
        time.sleep(1.0)
        probe_spec = mean(shot("probe_spec", "IndirectSpecular"))
        print(f"-- GI + probe: IndirectSpecular={probe_spec.round(1)}")
        rep.report("GI + probe: the probe reaches the leaves (IndirectSpecular above the no-probe shot)",
                   probe_spec.max() > gi_spec.max() + 0.2, f"probe={probe_spec.round(2)} none={gi_spec.round(2)}")
        rep.report("GI + probe: leaf IndirectSpecular small (< 8)", probe_spec.max() < 8.0, f"{probe_spec.round(2)}")
        lib.check(pipe, rep, "render.probe clear", "probes=0", lambda r: lib.field(r, "probes") == "0")

        lib.check(pipe, rep, "render.indirect none", "gi=0", lambda r: lib.field(r, "gi") == "0")
        time.sleep(1.0)
        sky_final = mean(shot("sky_final", "FinalLit"))
        sky_spec = mean(shot("sky_spec", "IndirectSpecular"))
        sky_diff = mean(shot("sky_diff", "IndirectDiffuse"))
        lib.check(pipe, rep, "render.skyambient spec=0", "spec=0", lambda r: lib.field(r, "spec") == "0")
        time.sleep(1.0)
        sky_final0 = mean(shot("sky_final_spec0", "FinalLit"))
        sky_spec0 = mean(shot("sky_spec_spec0", "IndirectSpecular"))
        print(f"-- sky ambient: FinalLit={sky_final.round(1)} IndirectSpecular={sky_spec.round(1)} "
              f"IndirectDiffuse={sky_diff.round(1)} FinalLit(spec=0)={sky_final0.round(1)}")
        print(f"-- sky ambient spec / diffuse per channel (sRGB): {(sky_spec / np.maximum(sky_diff, 1e-3)).round(2)}")
        rep.report("sky ambient: leaf IndirectSpecular > 0", sky_spec.max() > 1.0, f"{sky_spec.round(2)}")
        rep.report("sky ambient spec=0: leaf IndirectSpecular ~0", sky_spec0.max() < 1.0, f"{sky_spec0.round(2)}")
    except (OSError, RuntimeError, ValueError) as e:
        rep.report("scenario ran without exceptions", False, str(e))
    finally:
        if pipe:
            for cmd in restore:
                try:
                    reply = lib.send_retry(pipe, cmd)
                    rep.report(f"restore: {cmd}", reply.startswith("OK"), reply)
                except (OSError, RuntimeError) as e:
                    rep.report(f"restore: {cmd}", False, str(e))
            pipe.close()
        lib.close(pids)
        if not args.keep:
            shutil.rmtree(work, ignore_errors=True)

    log = lib.log_since(lib.exe_log_path(APP, args.config), 0)
    rep.report("exe.log has an [Exit] line", "[Exit]" in log)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
