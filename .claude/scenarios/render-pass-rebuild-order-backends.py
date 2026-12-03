"""Pass-sequence rebuild: water / smoke order and the sequence on the native backends (20261201-pass-sequence-rebuild-followups).

1. WaveApp / FluidApp / CinemaApp (Release; only CinemaApp draws the ocean): wait until `render.passes list` stops changing, then `render.passes seq remove <p>` /
   `seq add <p>` with the first non-OpaqueGBuffer pass of the sequence, and check the list after the rebuild is the
   same as at startup (same tags, same order; in particular SmokeVolume / Particles / ParticleVolume keep their place
   relative to OceanSurface / FoamSprites / Underwater).
2. PBRApp on Release_DX11 / Release_Vulkan / Release_OpenGL: `render.passes seq` is not empty, and remove / add
   gives back the same sequence.
3. PBRApp Debug (D3D12 debug layer): `render.passes seq remove Skybox` / `add Skybox` 5 times in a row with no frame
   wait in between (SetRenderPassSequence does not WaitForGPU), the app still answers, and the [D3D12] lines of the
   run have only the known harmless ids at sev=2 (1328/745/820/821/527); the log has the debug-layer line and [Exit].

Usage: python -I .claude/scenarios/render-pass-rebuild-order-backends.py [--build] [--skip-order] [--skip-backends]
       [--skip-debug] [App ...]
  --build builds every app / config first (build-app.ps1; the native configs take ~40 s each).
  App names limit step 1 to those apps.
Prints one OK / NG line per check; exit code 0 when all pass.
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

ORDER_APPS = ["WaveApp", "FluidApp", "CinemaApp"]
BACKENDS = ["Release_DX11", "Release_Vulkan", "Release_OpenGL"]
WATER = ["OceanSurface", "FoamSprites", "Underwater"]
OVER_WATER = ["Particles", "SmokeVolume", "ParticleVolume"]
# Tags each app must have at startup, so the water / smoke comparison is not between two empty sets.
EXPECTED_TAGS = {"WaveApp": ["FluidSurface", "SmokeVolume"], "FluidApp": ["FluidSurface", "SmokeVolume"],
                 "CinemaApp": ["OceanSurface", "FoamSprites", "Underwater", "SmokeVolume"]}

rep = lib.Reporter()
check = rep.report


def build(app, config):
    r, errors, log_exists = lib.build_app(app, config)
    check("%s %s build exit code 0" % (app, config), r.returncode == 0, "exit %d" % r.returncode)
    check("%s %s build log has no errors" % (app, config), log_exists and not errors,
          errors[0] if errors else "log missing")


def water_relation(tags):
    """For each pass drawn over the water that is in the list: 'after' / 'before' the water family (or '-')."""
    water = [tags.index(t) for t in WATER if t in tags]
    out = {}
    for tag in OVER_WATER:
        if tag not in tags or not water:
            out[tag] = "-"
        else:
            out[tag] = "after" if tags.index(tag) > max(water) else "before"
    return out


def remove_add(app, send, seq0):
    seq = lib.field(seq0, "seq").split(",")
    # Skybox as the task names it; else the first pass that may be removed (OpaqueGBuffer may not).
    target = "Skybox" if "Skybox" in seq else next((p for p in seq if p and p != "OpaqueGBuffer"), "")
    check(app + " seq has a removable pass", bool(target), seq0)
    if not target:
        return None
    removed = send("render.passes seq remove " + target)
    check(app + " remove " + target + " -> OK", removed.startswith("OK"), removed)
    added = send("render.passes seq add " + target)
    check(app + " add " + target + " -> OK", added.startswith("OK"), added)
    check(app + " seq back to the start", lib.field(added, "seq") == lib.field(seq0, "seq"), added)
    return target


def with_app(app, config, body):
    pipe_name = "SasamiPassRebuild_%s_%s_%d" % (app, config, os.getpid())
    pipe = None
    try:
        lib.launch(app, config, pipe_name)
        pipe = lib.Pipe(pipe_name, 30)
        ready, last = lib.wait_ready(pipe, "render.passes", 60)
        check("%s %s render.passes answers OK" % (app, config), ready, last[:200])
        if ready:
            body(lambda cmd: lib.send_retry(pipe, cmd))
    except Exception as e:  # noqa: BLE001 - one app / backend failing is an NG line, the others still run
        check("%s %s ran" % (app, config), False, "%s: %s" % (type(e).__name__, e))
    finally:
        if pipe:
            pipe.close()
        # Checked close: a forced close could cut the Debug exe.log (read below) short.
        lib.close_exe_checked(rep, "%s %s" % (app, config), lib.exe_path(app, config))


def check_order(app):
    def body(send):
        list0, settled = lib.settled_reply(send, "render.passes list")
        check(app + " pass list settles", settled, list0[:200])
        print("-- start   " + list0)
        tags0 = lib.field(list0, "tags").split(",")
        for tag in EXPECTED_TAGS.get(app, []):
            check(app + " list has " + tag, tag in tags0, list0[:300])
        print("-- water relation at start: %s" % water_relation(tags0))
        if not remove_add(app, send, send("render.passes seq")):
            return
        list1 = send("render.passes list")
        print("-- rebuilt " + list1)
        tags1 = lib.field(list1, "tags").split(",")
        print("-- water relation after rebuild: %s" % water_relation(tags1))
        check(app + " water / smoke relation unchanged by the rebuild",
              water_relation(tags1) == water_relation(tags0),
              "start %s, rebuilt %s" % (water_relation(tags0), water_relation(tags1)))
        check(app + " list back to the start", tags1 == tags0, list1[:400])
    with_app(app, "Release", body)


def check_backend(config):
    def body(send):
        seq0 = send("render.passes seq")
        print("-- %s %s" % (config, seq0))
        check(config + " seq is not empty", seq0.startswith("OK") and lib.field(seq0, "seq") != "", seq0)
        if lib.field(seq0, "seq"):
            remove_add("PBRApp " + config, send, seq0)
    with_app("PBRApp", config, body)


def check_debug_layer():
    def body(send):
        seq0 = send("render.passes seq")
        check("Debug seq has Skybox", "Skybox" in lib.field(seq0, "seq").split(","), seq0)
        for i in range(5):
            removed = send("render.passes seq remove Skybox")
            added = send("render.passes seq add Skybox")
            check("Debug round %d remove / add Skybox -> OK" % i, removed.startswith("OK") and added.startswith("OK"),
                  removed + " / " + added)
        time.sleep(2.0)
        seq1 = send("render.passes seq")
        check("Debug app answers after the rebuilds, seq back to the start",
              seq1.startswith("OK") and lib.field(seq1, "seq") == lib.field(seq0, "seq"), seq1[:300])
    with_app("PBRApp", "Debug", body)
    applog = lib.exe_log_path("PBRApp", "Debug")
    text = lib.log_since(applog, 0)
    check("Debug exe.log has 'D3D12 debug layer enabled.'", "D3D12 debug layer enabled." in text, applog)
    check("Debug exe.log has an [Exit] line (left through the main loop)", "[Exit]" in text, applog)
    lines, ids, unknown = lib.d3d12_lines(text)
    print("-- [D3D12] lines this run: %d ids=%s" % (len(lines), ids))
    check("Debug no unknown [D3D12] debug-layer ids", not unknown, unknown[0][:300] if unknown else "")


def main():
    if "--skip-order" not in sys.argv:
        only = [a for a in sys.argv[1:] if not a.startswith("--")]
        for app in (only or ORDER_APPS):
            if "--build" in sys.argv:
                build(app, "Release")
            check_order(app)
    if "--skip-backends" not in sys.argv:
        for config in BACKENDS:
            if "--build" in sys.argv:
                build("PBRApp", config)
            check_backend(config)
    if "--skip-debug" not in sys.argv:
        if "--build" in sys.argv:
            build("PBRApp", "Debug")
        check_debug_layer()
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
