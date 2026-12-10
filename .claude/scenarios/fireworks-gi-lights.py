"""Fireworks (FireworkSystem + FireworkSpriteRenderPass): a shell's stars are aggregated into a few representative
point lights that reach the GI probes, while every star is drawn as an additive sprite (task 20260829-todo145).

What it checks on PBRApp:
  - optional --build: PBRApp <config> builds with no error lines
  - fireworks selftest (CPU: light count, energy conservation, apex height, determinism, expiry, maxStars)
  - argument checks: nan / unknown key / lights=0 are rejected with ERR
  - one shell: after its burst `fireworks lights` lists exactly lightsPerShell (4) lights, their intensities add up to
    `lightIntensity` of the status; after the stars' life the shell is gone (shells=0 lights=0)
  - render.passes list contains FireworkSprites
  - sprites: with intensity=0 (no light at all) a burst in front of the camera brightens FinalLit (stars are drawn)
  - GI: render.gibake continuous on; with fireworks firing in the Sponza corridor the IndirectIrradiance view gets
    brighter than without them (by more than the frame noise), and drops back after they stop
  - exe.log of this run has an [Exit] line and no "[Fireworks] sprite capacity" error
  - --config Debug: the D3D12 debug layer is enabled and logs only known harmless ids (sasami_lib.KNOWN_D3D12_IDS)
Run:      python -I .claude/scenarios/fireworks-gi-lights.py [--build] [--config Release|Debug] [--keep <dir>]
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
# The Sponza corridor used by gi-bake-punctual-lights.py; shells burst 1.5 m above (-6, 0, 0).
CAMERA = ["camera.setTarget -9 2 0", "camera.setYawPitch 1.5708 0.05"]
LAUNCH = "fireworks launch -6 0 0 height=1.5"
AUTO = "fireworks auto 0.4 at=-6,0,0 spread=1 height=1.5"


def wait_bake(pipe, seconds):
    deadline = time.time() + seconds
    reply = ""
    while time.time() < deadline:
        reply = lib.send_retry(pipe, "render.gibake")
        probes = lib.field(reply, "probes").split("/")
        if lib.field(reply, "baked") == "1" and len(probes) == 2 and probes[0] == probes[1] and probes[0] != "0":
            return True, reply
        time.sleep(0.5)
    return False, reply


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--config", default="Release")
    ap.add_argument("--bake-timeout", type=float, default=120.0)
    ap.add_argument("--keep", default="")
    args = ap.parse_args()
    rep = lib.Reporter()

    if args.build:
        r, errors, exists = lib.build_app(APP, args.config)
        rep.report(f"build {APP} {args.config}", r.returncode == 0 and exists and not errors,
                   f"exit={r.returncode} errors={errors[:3]}")
        if not rep.ok:
            return rep.finish()

    work = tempfile.mkdtemp(prefix="fireworks_gi_")
    pipe_name = f"sasami_fireworks_{os.getpid()}"
    pids = set()
    pipe = None
    continuous_at_start = None
    ok = lambda r: r.startswith("OK")
    err = lambda r: r.startswith("ERR")
    try:
        launched_at = time.time()
        pids = lib.launch(APP, args.config, pipe_name)
        pipe = lib.Pipe(pipe_name, 60)
        ready, reply = lib.wait_ready(pipe, "render.gibake", 90)
        rep.report("render.gibake answers OK", ready, reply)
        if not ready:
            return rep.finish()
        shot = lambda name: lib.capture(pipe, os.path.join(work, name + ".png"))

        # CPU self-test and argument checks.
        lib.check(pipe, rep, "fireworks selftest", "OK (every item OK)", lambda r: ok(r) and "=NG" not in r)
        lib.check(pipe, rep, "fireworks launch 0 nan 0", "ERR", err)
        lib.check(pipe, rep, "fireworks set lights=0", "ERR", err)
        lib.check(pipe, rep, "fireworks set bogus=1", "ERR", err)
        lib.check(pipe, rep, "fireworks auto inf", "ERR", err)
        lib.check(pipe, rep, "fireworks", "OK shells=0 lightsPerShell=4",
                  lambda r: lib.field(r, "shells") == "0" and lib.field(r, "lightsPerShell") == "4")

        # One shell: 4 lights after the burst (apex after sqrt(2h/g) = 0.55 s), gone after starLife (2.2 s).
        lib.check(pipe, rep, LAUNCH, "OK shells=1", lambda r: lib.field(r, "shells") == "1")
        time.sleep(1.0)
        status = lib.send_retry(pipe, "fireworks")
        lights = lib.send_retry(pipe, "fireworks lights")
        rep.report("after the burst: 4 representative lights", lib.field(lights, "count") == "4", lights[:200])
        total = sum(float(part.split("=")[1]) for part in lights.split() if part.startswith("intensity="))
        status_total = float(lib.field(status, "lightIntensity") or "nan")
        rep.report("light intensities add up to the status lightIntensity (0 < total <= 200)",
                   0.0 < total <= 200.0 and abs(total - status_total) <= 0.05 * max(status_total, 1.0),
                   f"sum={total:.2f} status={status_total:.2f}")
        time.sleep(3.0)
        lib.check(pipe, rep, "fireworks", "shells=0 lights=0 after the stars' life",
                  lambda r: lib.field(r, "shells") == "0" and lib.field(r, "lights") == "0")
        lib.check(pipe, rep, "render.passes list", "tags contain FireworkSprites", lambda r: "FireworkSprites" in r)

        lib.check(pipe, rep, "render.indirect gi", "gi=1", lambda r: lib.field(r, "gi") == "1")
        lib.check(pipe, rep, "light.point clear", "OK", ok)
        lib.check(pipe, rep, "render.exposure auto off", "OK", ok)
        for cmd in CAMERA:
            lib.check(pipe, rep, cmd, "OK", ok)

        # Sprites alone: no light from the shell (intensity=0), so only the drawn stars can brighten FinalLit.
        lib.check(pipe, rep, "fireworks set intensity=0", "intensity=0", lambda r: lib.field(r, "intensity") == "0")
        lib.check(pipe, rep, "render.gbuffer 0", "OK", ok)
        time.sleep(1.0)
        s0 = shot("sprites_off")
        lib.check(pipe, rep, LAUNCH, "OK", ok)
        time.sleep(0.9)
        s1 = shot("sprites_on")
        time.sleep(3.0)
        s2 = shot("sprites_gone")
        l0, l1, l2 = lib.mean_luma([s0, s1, s2], work)
        print(f"-- mean luma (FinalLit, intensity=0): before={l0:.3f} burst={l1:.3f} after={l2:.3f}")
        rep.report("star sprites brighten FinalLit (> 0.1 over before and after)",
                   l1 - max(l0, l2) > 0.1, f"before={l0:.3f} burst={l1:.3f} after={l2:.3f}")
        lib.check(pipe, rep, "fireworks set intensity=200", "intensity=200", lambda r: lib.field(r, "intensity") == "200")

        # GI: a one-shot bake first (its time bounds one pass), then continuous probe updates follow the
        # representative lights. In continuous mode a pass restarts as soon as it ends, so baked= cycles.
        lib.check(pipe, rep, "render.gbuffer IndirectIrradiance", "OK", ok)
        before = lib.send_retry(pipe, "render.gibake")
        continuous_at_start = lib.field(before, "continuous")
        print(f"-- continuous at start: {continuous_at_start}")
        lib.check(pipe, rep, "render.gibake continuous off", "continuous=0", lambda r: lib.field(r, "continuous") == "0")
        t0 = time.time()
        lib.check(pipe, rep, "render.gibake start", "OK", ok)
        done, reply = wait_bake(pipe, args.bake_timeout)
        rep.report("one-shot bake finished", done, reply)
        if not done:
            return rep.finish()
        settle = max(4.0 * (time.time() - t0), 6.0)   # several passes, for the EMA to settle
        reply = lib.send_retry(pipe, "render.gibake continuous on")
        rep.report("render.gibake continuous on -> continuous=1", lib.field(reply, "continuous") == "1", reply)
        time.sleep(settle)
        a = shot("gi_no_fireworks")
        time.sleep(1.0)
        a2 = shot("gi_no_fireworks_2")
        # gain=0: the sprites add nothing, so the IndirectIrradiance view (drawn before the sprites) only shows GI.
        lib.check(pipe, rep, "fireworks set gain=0", "gain=0", lambda r: lib.field(r, "gain") == "0")
        lib.check(pipe, rep, AUTO, "auto=0.4", lambda r: lib.field(r, "auto") == "0.4")
        time.sleep(settle)
        b = shot("gi_fireworks")
        lib.check(pipe, rep, "fireworks auto off", "auto=0", lambda r: lib.field(r, "auto") == "0")
        lib.check(pipe, rep, "fireworks clear", "shells=0", lambda r: lib.field(r, "shells") == "0")
        time.sleep(settle)
        c = shot("gi_fireworks_stopped")
        la, la2, lb, lc = lib.mean_luma([a, a2, b, c], work)
        noise = abs(la - la2)
        print(f"-- mean luma (IndirectIrradiance): none={la:.3f}/{la2:.3f} fireworks={lb:.3f} stopped={lc:.3f} "
              f"noise={noise:.3f} settle={settle:.1f}s")
        rep.report("fireworks brighten the GI view (by more than the noise)",
                   lb - la > max(noise, 0.05), f"none={la:.3f} fireworks={lb:.3f} noise={noise:.3f}")
        rep.report("after they stop the GI view returns toward the first level (within half the rise + noise)",
                   abs(lc - la) <= 0.5 * (lb - la) + noise, f"none={la:.3f} stopped={lc:.3f} fireworks={lb:.3f}")
        lib.check(pipe, rep, "render.gibake continuous off", "continuous=0", lambda r: lib.field(r, "continuous") == "0")
        lib.check(pipe, rep, "render.gbuffer 0", "OK", ok)
    except (OSError, RuntimeError, ValueError) as e:
        rep.report("scenario ran without exceptions", False, str(e))
    finally:
        if pipe:
            # The app saves the continuous mode in its settings on exit: leave it as it was found.
            if continuous_at_start in ("0", "1"):
                try:
                    lib.send_retry(pipe, "render.gibake continuous " + ("on" if continuous_at_start == "1" else "off"))
                except (OSError, RuntimeError, ValueError):
                    pass
            pipe.close()
        lib.close(pids)
        if args.keep:
            os.makedirs(args.keep, exist_ok=True)
            for name in os.listdir(work):
                shutil.copy2(os.path.join(work, name), args.keep)
        shutil.rmtree(work, ignore_errors=True)

    # Debug writes more than the 10 MB rotation limit in this run (LogSinks.inl): the head, with the debug-layer
    # line, moves to <app>.exe.<N>.log. Read the generations written since the launch, oldest first.
    log_path = lib.exe_log_path(APP, args.config)
    stem, ext = os.path.splitext(log_path)
    rotated = [p for p in (f"{stem}.{n}{ext}" for n in range(9, 0, -1))
               if os.path.exists(p) and os.path.getmtime(p) >= launched_at]
    log = "".join(lib.log_since(p, 0) for p in rotated + [log_path])
    rep.report("exe.log has an [Exit] line", "[Exit]" in log)
    rep.report("exe.log has no [Fireworks] sprite capacity error", "[Fireworks] sprite capacity" not in log)
    if args.config == "Debug":
        lines, ids, unknown = lib.d3d12_lines(log)
        rep.report("Debug: D3D12 debug layer enabled", "D3D12 debug layer enabled" in log)
        rep.report("Debug: only known harmless debug-layer ids", not unknown,
                   f"lines={len(lines)} ids={ids} unknown={unknown[:3]}")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
