"""GTAO as the third runtime AO method (Hi-Z tracker H4a / H4b / H4c, task 20261017-todo066) on PBRApp, per backend.

What it checks (SSAO.sir GtaoVisibility, selected by u_ssaoStability2.y; RuntimeAmbientOcclusionMethod::GTAO):
  - optional --build: PBRApp <config> builds with no error lines
  - the exe is not older than its C++ sources (lib.check_exe_fresh)
  - render.runtimeao.method 2 -> runtimeAoMethod=2, method 4 -> ERR (0..3 only), method 0 -> runtimeAoMethod=0
  - render.runtimeao.gtaomips 2 -> ERR, gtaomips 0 / 1 -> gtaoDepthMips=0 / 1 (H4b depth mip atlas, u_ssaoStability2.z)
  - FinalLit, Sponza corridor: GTAO on vs runtime AO off changes more pixels than two GTAO shots differ
  - FinalLit: GTAO vs SSAO changes more pixels than the noise (the GTAO branch really runs on this backend)
  - FinalLit: GTAO with depth mips vs full-res depth differs by more than the noise and less than AO off
    (the atlas is drawn and read on this backend, and only moves the far taps)
  - render.runtimeao.bentnormal 2 -> ERR, 0 / 1 -> gtaoBentNormal=0 / 1 (H4c bent normal, u_ssaoStability2.w)
  - FinalLit: GTAO with vs without the bent normal differs by more than the noise and less than AO off
  - exe.log of this run has no SSAO shader / program failure line
Run:      python -I .claude/scenarios/runtime-ao-gtao.py [--build] [--config Release[,Release_DX11,...]] [--keep <dir>]
          --config takes a comma list (Release, Debug, Release_DX11, Release_Vulkan, Release_OpenGL); each is launched
          and closed in turn (about 45 s each without --build).
Expected: one OK / NG line per check, last line PASS, exit code 0. --keep copies the PNGs to <dir>/<config>/.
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
# Sponza corridor (LEARNINGS 20261005-todo075): columns and arches give contact darkening to show.
POSE = ["camera.setTarget -9 2 0", "camera.setYawPitch 1.5708 0.05"]
SETTLE_S = 1.5
POSE_SETTLE_S = 8.0


def shoot(pipe, work, name):
    time.sleep(SETTLE_S)
    return lib.capture(pipe, os.path.join(work, name))


def run_config(rep, config, build, keep):
    tag = f"[{config}]"
    if build:
        r, errors, exists = lib.build_app(APP, config)
        if not rep.report(f"{tag} build {APP}", r.returncode == 0 and exists and not errors,
                          f"exit={r.returncode} errors={errors[:3]}"):
            return
    if not lib.check_exe_fresh(rep, APP, config):
        return

    log_path = lib.exe_log_path(APP, config)
    tmp_root = os.path.join(lib.REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    work = tempfile.mkdtemp(prefix="runtime_ao_gtao_", dir=tmp_root)
    pipe_name = f"sasami_gtao_{os.getpid()}_{config}"
    pids = set()
    pipe = None
    try:
        pids = lib.launch(APP, config, pipe_name)
        pipe = lib.Pipe(pipe_name, 60)
        ready, reply = lib.wait_ready(pipe, "render.runtimeao", 90)
        if not rep.report(f"{tag} render.runtimeao answers OK (renderer initialised)", ready, reply):
            return

        lib.check(pipe, rep, "render.runtimeao.method 4", f"{tag} ERR (only 0..3)", lambda r: r.startswith("ERR"))
        lib.check(pipe, rep, "render.runtimeao 1", f"{tag} runtimeAo=1", lambda r: lib.field(r, "runtimeAo") == "1")
        for cmd in POSE:
            lib.send_retry(pipe, cmd)
        # DX12 keeps changing almost every pixel slightly for several seconds after the move (2026-12-06: two
        # shots 1.5 s apart differed in 99% of pixels, 0.6% by more than 8), which swamps the noise floor.
        time.sleep(POSE_SETTLE_S)

        lib.check(pipe, rep, "render.runtimeao.method 0", f"{tag} runtimeAoMethod=0",
                  lambda r: lib.field(r, "runtimeAoMethod") == "0")
        ssao = shoot(pipe, work, "ssao.png")
        lib.check(pipe, rep, "render.runtimeao.method 2", f"{tag} runtimeAoMethod=2",
                  lambda r: lib.field(r, "runtimeAoMethod") == "2")
        lib.check(pipe, rep, "render.runtimeao.gtaomips 2", f"{tag} gtaomips ERR (only 0 / 1)",
                  lambda r: r.startswith("ERR"))
        lib.check(pipe, rep, "render.runtimeao.gtaomips 1", f"{tag} gtaoDepthMips=1",
                  lambda r: lib.field(r, "gtaoDepthMips") == "1")
        # Same on a method switch (with or without the depth mips); a gtaomips switch settles within 1.5 s.
        time.sleep(POSE_SETTLE_S)
        gtao_a = shoot(pipe, work, "gtao_a.png")
        gtao_b = shoot(pipe, work, "gtao_b.png")
        lib.check(pipe, rep, "render.runtimeao.gtaomips 0", f"{tag} gtaoDepthMips=0",
                  lambda r: lib.field(r, "gtaoDepthMips") == "0")
        gtao_full = shoot(pipe, work, "gtao_fullres.png")
        lib.check(pipe, rep, "render.runtimeao.gtaomips 1", f"{tag} gtaoDepthMips=1 (restored)",
                  lambda r: lib.field(r, "gtaoDepthMips") == "1")
        # H4c: the bent normal only steers the ambient lookups (and the DX12 specular occlusion).
        lib.check(pipe, rep, "render.runtimeao.bentnormal 2", f"{tag} bentnormal ERR (only 0 / 1)",
                  lambda r: r.startswith("ERR"))
        lib.check(pipe, rep, "render.runtimeao.bentnormal 0", f"{tag} gtaoBentNormal=0",
                  lambda r: lib.field(r, "gtaoBentNormal") == "0")
        gtao_nobent = shoot(pipe, work, "gtao_nobent.png")
        lib.check(pipe, rep, "render.runtimeao.bentnormal 1", f"{tag} gtaoBentNormal=1 (restored)",
                  lambda r: lib.field(r, "gtaoBentNormal") == "1")
        lib.check(pipe, rep, "render.runtimeao 0", f"{tag} runtimeAo=0", lambda r: lib.field(r, "runtimeAo") == "0")
        off = shoot(pipe, work, "off.png")
        lib.send_retry(pipe, "render.runtimeao 1")

        _, noise_px, _ = lib.imgdiff(gtao_a, gtao_b)
        pct_off, off_px, _ = lib.imgdiff(gtao_a, off)
        pct_ssao, ssao_px, _ = lib.imgdiff(gtao_a, ssao)
        floor = max(2 * (noise_px or 0), 500)
        rep.report(f"{tag} FinalLit: GTAO vs AO off changes more pixels than two GTAO shots differ",
                   off_px is not None and off_px > floor,
                   f"noise changedPx={noise_px} gtao/off changedPx={off_px} ({pct_off}%) floor={floor}")
        rep.report(f"{tag} FinalLit: GTAO vs SSAO changes more pixels than the noise",
                   ssao_px is not None and ssao_px > floor, f"gtao/ssao changedPx={ssao_px} ({pct_ssao}%) floor={floor}")
        # H4b: far taps read the depth mip atlas, so mips on vs off must differ by more than the noise, but
        # far less than AO on vs off (the mips only move where far taps find their horizon).
        pct_mips, mips_px, _ = lib.imgdiff(gtao_a, gtao_full)
        mips_floor = max(2 * (noise_px or 0), 1)
        rep.report(f"{tag} FinalLit: GTAO depth mips on vs off differ by more than the noise",
                   mips_px is not None and mips_px > mips_floor,
                   f"gtao mips/fullres changedPx={mips_px} ({pct_mips}%) floor={mips_floor}")
        rep.report(f"{tag} FinalLit: depth mips change fewer pixels than turning AO off",
                   mips_px is not None and off_px is not None and mips_px < off_px,
                   f"mips changedPx={mips_px} off changedPx={off_px}")
        # H4c: the bent normal is decoded and used on this backend (not a no-op), but it only bends the
        # ambient, so it cannot move more pixels than removing AO altogether.
        pct_bent, bent_px, _ = lib.imgdiff(gtao_a, gtao_nobent)
        rep.report(f"{tag} FinalLit: GTAO bent normal on vs off differ by more than the noise",
                   bent_px is not None and bent_px > mips_floor,
                   f"gtao bent/nobent changedPx={bent_px} ({pct_bent}%) floor={mips_floor}")
        rep.report(f"{tag} FinalLit: the bent normal changes fewer pixels than turning AO off",
                   bent_px is not None and off_px is not None and bent_px < off_px,
                   f"bent changedPx={bent_px} off changedPx={off_px}")

        if keep:
            dest = os.path.join(keep, config)
            os.makedirs(dest, exist_ok=True)
            for name in os.listdir(work):
                if name.endswith(".png"):
                    shutil.copy2(os.path.join(work, name), dest)
    except (OSError, RuntimeError) as e:
        rep.report(f"{tag} scenario ran without exceptions", False, str(e))
    finally:
        if pipe:
            pipe.close()
        lib.close(pids)
        shutil.rmtree(work, ignore_errors=True)

    log = lib.log_since(log_path, 0)
    bad = [l for l in log.splitlines()
           if ("SSAO" in l or "Ssao" in l) and ("fail" in l.lower() or "error" in l.lower())]
    rep.report(f"{tag} exe.log has no SSAO shader / program failure", not bad, "; ".join(bad[:3]))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--config", default="Release")
    ap.add_argument("--keep", default="")
    args = ap.parse_args()
    configs = [c.strip() for c in args.config.split(",") if c.strip()]
    if not configs:
        ap.error("--config needs at least one configuration")
    rep = lib.Reporter()
    for config in configs:
        run_config(rep, config, args.build, args.keep)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
