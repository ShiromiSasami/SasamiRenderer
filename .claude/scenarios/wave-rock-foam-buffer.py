"""WaveApp: rock foam buffer on the Gerstner sea (wave.rockfoam).

Checks: wave.selftest and wave.rockfoam selftest pass; with the default waves the buffer around the rocks
fills (maxFoam > 0.5) and its mean moves over time (grows and fades with the waves); with time paused, the
`on` and `off` screenshots differ while two `off` screenshots are the same (so the diff is the foam, not noise).
Screenshots stay in Build/tmp/wave-rock-foam/ to look at (on.png = foam around the rocks, off.png = old look).

Run (Windows python, WaveApp Release built, no WaveApp running):
  python -I .claude/scenarios/wave-rock-foam-buffer.py [--config Release]
Expected: one OK line per check, PASS, exit code 0 (about 30 s).
"""
import argparse
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

OUT = os.path.join(lib.REPO, "Build", "tmp", "wave-rock-foam")


def body(pipe, rep):
    lib.check(pipe, rep, "wave.selftest", "OK", lambda r: r.startswith("OK"))
    lib.check(pipe, rep, "wave.rockfoam selftest", "OK", lambda r: r.startswith("OK"))
    lib.check(pipe, rep, "wave.rockfoam on", "enabled", lambda r: lib.field(r, "on") == "1")

    means, maxes = [], []
    for _ in range(12):
        time.sleep(0.5)
        r = lib.send_retry(pipe, "wave.rockfoam status")
        means.append(lib.num(r, "meanFoam") or 0.0)
        maxes.append(lib.num(r, "maxFoam") or 0.0)
    print(f"-- maxFoam {['%.2f' % v for v in maxes]}")
    print(f"-- meanFoam {['%.5f' % v for v in means]}")
    print(f"-- last status: {r}")
    rep.report("foam builds around the rocks (maxFoam > 0.5)", max(maxes) > 0.5, f"maxes={maxes}")
    steps = [b - a for a, b in zip(maxes, maxes[1:])]
    rep.report("foam rises and fades with the waves (maxFoam goes up and down by > 0.05)",
               any(s > 0.05 for s in steps) and any(s < -0.05 for s in steps), f"maxes={maxes}")

    os.makedirs(OUT, exist_ok=True)
    # Closer than the start view (-12, 4, -10), still facing the two rocks near x = 6..10.
    lib.check(pipe, rep, "camera.setTarget 0 3 -6", "OK", lambda r: r.startswith("OK"))
    lib.check(pipe, rep, "camera.setYawPitch 1.0 0.3", "OK", lambda r: r.startswith("OK"))
    lib.check(pipe, rep, "wave.set pause=1", "paused", lambda r: lib.field(r, "paused") == "1")
    time.sleep(0.5)
    on_png = lib.capture(pipe, os.path.join(OUT, "on.png"))
    lib.check(pipe, rep, "wave.rockfoam off", "disabled", lambda r: lib.field(r, "on") == "0")
    time.sleep(0.5)
    off_png = lib.capture(pipe, os.path.join(OUT, "off.png"))
    time.sleep(0.5)
    off2_png = lib.capture(pipe, os.path.join(OUT, "off2.png"))
    changed, px, out = lib.imgdiff(on_png, off_png)
    rep.report("on vs off screenshots differ", px is not None and px > 0, out.strip()[:300])
    print(f"-- on vs off: changed>8={changed}% changedPx={px}")
    _, px2, out2 = lib.imgdiff(off_png, off2_png)
    rep.report("two off screenshots match (paused)", px2 == 0, out2.strip()[:300])
    lib.check(pipe, rep, "wave.rockfoam on", "re-enabled", lambda r: lib.field(r, "on") == "1")
    lib.send_retry(pipe, "wave.set pause=0")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release")
    args = ap.parse_args()
    rep = lib.Reporter()
    lib.check_exe_fresh(rep, "WaveApp", args.config)
    lib.launch_checked(rep, "WaveApp", args.config, "wave.status", body, 60, "rockfoam")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
