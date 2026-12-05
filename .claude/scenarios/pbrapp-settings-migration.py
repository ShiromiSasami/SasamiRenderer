"""PBRApp.settings.ini schema version 3 (task 20261205-settings-retroactive-defaults).

What it checks (RenderingAppSettingsFile.cpp MigrateSettings / WriteSettingsFile, IniDocument::RemoveKey,
IniWriter::WriteAlwaysString):
  - optional --build: PBRApp <config> builds with no error lines
  - run v1 (no [meta], the dense era) and run v2, each holding clusterShadowLodThresholdPx = 8 and cloudCover = 0.8:
    render.shadowlodthreshold reports the default 4 (the key was dropped), and the file written on exit has
    [meta] version = 3, no [render_settings] clusterShadowLodThresholdPx, cloudCover = 0.8 kept, and
    [app] probe_cache = PBRApp.gi_probe_cache.bin
  - run again, launched on the file run v2 wrote: the file written on exit is byte-identical
  - run v3, a version 3 file holding clusterShadowLodThresholdPx = 8: it stays 8 (the rule runs only below version 3)
  - each run waits for render.gibake baked=1 before closing ([gi] baked is written from it); exe.log has an [Exit] line
PBRApp saves its scene / settings / probe cache on exit; the script copies them before launch and puts them back.
The GI probe cache is keyed on the settings file's bytes, so each run may rebake once.
Run:      python -I .claude/scenarios/pbrapp-settings-migration.py [--build] [--config Release|Debug]
Expected: one OK / NG line per check, last line PASS, exit code 0.
"""
import argparse
import configparser
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib

APP = "PBRApp"
SAVED = ["PBRApp.scene", "PBRApp.settings.ini", "PBRApp.gi_probe_cache.bin"]
SETTINGS = os.path.join(lib.REPO, "PBRApp.settings.ini")
BODY = "[render_settings]\nclusterShadowLodThresholdPx = 8\ncloudCover = 0.8\n"


def write_settings(version):
    """version None writes no [meta] section, which is how a v1 file looks."""
    with open(SETTINGS, "w", newline="\n") as f:
        f.write(("" if version is None else f"[meta]\nversion = {version}\n") + BODY)


def wait_baked(pipe, seconds):
    deadline = time.time() + seconds
    reply = ""
    while time.time() < deadline:
        reply = lib.send_retry(pipe, "render.gibake")
        if lib.field(reply, "baked") == "1":
            return True, reply
        time.sleep(0.5)
    return False, reply


def run_once(rep, tag, config):
    """Launch, read render.shadowlodthreshold, wait for the GI bake, close through WM_CLOSE; returns the threshold."""
    pipe_name = f"sasami_settingsmig_{os.getpid()}_{tag.replace(' ', '_')}"
    pids, pipe, value = set(), None, None
    try:
        pids = lib.launch(APP, config, pipe_name)
        pipe = lib.Pipe(pipe_name, 60)
        ready, reply = lib.wait_ready(pipe, "render.shadowlodthreshold", 120)
        rep.report(f"{tag}: render.shadowlodthreshold answers OK", ready, reply)
        value = lib.num(reply, "shadowLodThresholdPx")
        baked, reply = wait_baked(pipe, 180)
        rep.report(f"{tag}: GI bake finished before exit", baked, reply)
    finally:
        if pipe:
            pipe.close()
        if pids:
            lib.close_exe_checked(rep, tag, lib.exe_path(APP, config))
    rep.report(f"{tag}: exe.log has an [Exit] line", "[Exit]" in lib.log_since(lib.exe_log_path(APP, config), 0))
    return value


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--config", default="Release")
    args = ap.parse_args()
    rep = lib.Reporter()

    if args.build:
        r, errors, _ = lib.build_app(APP, args.config)
        rep.report(f"build {APP} {args.config}", r.returncode == 0 and not errors, f"exit={r.returncode} errors={errors[:3]}")
        if not rep.ok:
            return rep.finish()
    lib.check_exe_fresh(rep, APP, args.config)
    others = lib.app_pids(APP)
    rep.report(f"no other {APP}.exe is running", not others, f"pids {sorted(others)}")
    if not rep.ok:
        return rep.finish()

    tmp_root = os.path.join(lib.REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    work = tempfile.mkdtemp(prefix="settings_mig_", dir=tmp_root)
    for name in SAVED:
        src = os.path.join(lib.REPO, name)
        if os.path.exists(src):
            shutil.copy2(src, os.path.join(work, name))
    try:
        # Files older than version 3 holding the stale value: v1 (no [meta]) and v2.
        first = b""
        for version in (None, 2):
            tag = f"run v{version or 1}"
            write_settings(version)
            value = run_once(rep, tag, args.config)
            rep.report(f"{tag}: clusterShadowLodThresholdPx follows the default 4", value == 4.0, f"got {value}")
            with open(SETTINGS, "rb") as f:
                first = f.read()
            text = first.decode("utf-8")
            print("-- written:\n" + text.rstrip())
            ini = configparser.ConfigParser(interpolation=None)
            ini.optionxform = str
            ini.read_string(text)
            get = lambda section, key: ini.get(section, key, fallback=None)
            rep.report(f"{tag}: [meta] version = 3", get("meta", "version") == "3")
            rep.report(f"{tag}: no [render_settings] clusterShadowLodThresholdPx",
                       get("render_settings", "clusterShadowLodThresholdPx") is None)
            rep.report(f"{tag}: [render_settings] cloudCover = 0.8 kept", get("render_settings", "cloudCover") == "0.8")
            rep.report(f"{tag}: [app] probe_cache written",
                       get("app", "probe_cache") == "PBRApp.gi_probe_cache.bin", str(get("app", "probe_cache")))

        # Start -> exit on what run v2 wrote must leave it byte for byte.
        run_once(rep, "run again", args.config)
        with open(SETTINGS, "rb") as f:
            second = f.read()
        rep.report("run again: file byte-identical to run v2's", second == first, f"{len(first)} vs {len(second)} bytes")

        # A current-version file keeps its value.
        write_settings(3)
        value = run_once(rep, "run v3", args.config)
        rep.report("run v3: clusterShadowLodThresholdPx stays 8", value == 8.0, f"got {value}")
    except (OSError, RuntimeError, ValueError, configparser.Error) as e:
        rep.report("scenario ran without exceptions", False, str(e))
    finally:
        # Only this configuration's exe: run_once already closed it; this catches a launch that failed half way.
        lib.close(lib.exe_pids(lib.exe_path(APP, args.config)))
        for name in SAVED:
            saved = os.path.join(work, name)
            target = os.path.join(lib.REPO, name)
            if os.path.exists(saved):
                shutil.copy2(saved, target)
            elif os.path.exists(target):
                os.remove(target)
        shutil.rmtree(work, ignore_errors=True)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
