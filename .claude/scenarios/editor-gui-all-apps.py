"""Editor GUI in every sample app over the pipe (task 20261026-todo048).

For each app (default PBRApp, ToonApp, WaveApp, PerfLabApp, RayMarchApp, NeuralShaderApp; Release, headless, private
pipe) checks that `editor on` brings up the UE-style editor:
  - `editor panels` lists WorldObjects / Details / Content Browser open and docked (dock != 0),
  - the app's RegisterTab panels (APPS: name and tab count, from Sample/<App>/*.cpp) are listed with that many tabs
    and docked in the same dock node as Details (EditorDockLayout::Build / AdoptFloatingPanels; a panel moved by
    hand in the shared imgui.ini is reported as NG: `editor layout reset` or a fresh imgui.ini restores it),
  - `editor content list` answers OK (Content Browser catalog),
  - `editor select directional 0` + `editor gizmo rotate` -> selected=directional, op=rotate (gizmo target),
  - `editor play` -> playing=1, `editor stop` -> playing=0 (Play toolbar),
  - `editor selftest` -> OK.
Whether the panels and the gizmo look right on screen is not checked here (the pipe cannot see the UI).

  python -I .claude/scenarios/editor-gui-all-apps.py [--build] [--config Release|Debug] [--apps A,B,...]

Prints one OK / NG line per check; exit code 0 when all pass. An app that is already running is NG and skipped;
each app is closed with close-app.ps1 and a forced close or a leftover process is NG.
"""
import argparse
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

# app -> {panel window: tab count} registered with ImGuiCoordinator::RegisterTab.
APPS = {
    "PBRApp": {"PBR Controls": 4},
    "ToonApp": {"Toon Shading": 1},
    "WaveApp": {"Wave": 1},
    "PerfLabApp": {"PerfLab": 2},
    "RayMarchApp": {"Camera": 1},
    "NeuralShaderApp": {"Neural Shader": 1},
}
EDITOR_PANELS = ("WorldObjects", "Details", "Content Browser")


def parse_panels(reply):
    """{name: (category, tabs, open, dock)} from `OK panels=N [Cat/Name tabs=T open=O dock=0xD] ...`."""
    out = {}
    for item in reply.split(" [")[1:]:
        head, rest = item.split("]", 1)[0].rsplit(" tabs=", 1)
        category, name = head.split("/", 1)
        tabs, *pairs = rest.split()
        fields = dict(kv.split("=", 1) for kv in pairs)
        out[name] = (category, int(tabs), fields.get("open"), int(fields.get("dock", "0x0"), 16))
    return out


def all_docked(panels, names):
    return all(panels.get(n, (None, 0, None, 0))[3] != 0 for n in names)


def check_app(rep, app, config):
    tag = app
    if not rep.report(f"{tag}: not running before launch", not lib.app_pids(app), f"pids={lib.app_pids(app)}"):
        return
    if not lib.check_exe_fresh(rep, app, config):
        return
    started, pipe = set(), None
    try:
        pipe_name = f"SasamiRenderer.EditorGui.{app}.{os.getpid()}"
        started = lib.launch(app, config, pipe_name)
        pipe = lib.Pipe(pipe_name, timeout=60)
        ready, reply = lib.wait_ready(pipe, "editor on", 180)
        if not rep.report(f"{tag}: pipe ready (editor on)", ready, f"last reply: {reply}"):
            return
        # Docking is applied while frames are drawn (AdoptFloatingPanels may take a later frame than Details);
        # wait until every expected panel has a dock node.
        expected = APPS[app]
        panels = {}
        for _ in range(20):
            panels = parse_panels(lib.send_retry(pipe, "editor panels"))
            if all_docked(panels, EDITOR_PANELS + tuple(expected)):
                break
            time.sleep(0.5)
        print(f"-- {tag} panels: " + ", ".join(f"{c}/{n} tabs={t} open={o} dock={d:#x}"
                                               for n, (c, t, o, d) in panels.items()))
        for name in EDITOR_PANELS:
            _, _, is_open, dock = panels.get(name, (None, 0, None, 0))
            rep.report(f"{tag}: {name} open and docked", is_open == "1" and dock != 0, f"open={is_open} dock={dock:#x}")
        details_dock = panels.get("Details", (None, 0, None, 0))[3]
        for name, tab_count in expected.items():
            category, tabs, _, dock = panels.get(name, (None, 0, None, 0))
            rep.report(f"{tag}: app panel {name} listed with {tab_count} tab(s)", tabs == tab_count,
                       f"listed={name in panels} tabs={tabs}")
            rep.report(f"{tag}: app panel {name} docked with Details", dock != 0 and dock == details_dock,
                       f"dock={dock:#x} details={details_dock:#x}")
        lib.check(pipe, rep, "editor content list", f"{tag}: OK", lambda x: x.startswith("OK"))
        lib.check(pipe, rep, "editor select directional 0", f"{tag}: OK", lambda x: x.startswith("OK"))
        lib.check(pipe, rep, "editor status", f"{tag}: selected=directional", lambda x: "selected=directional" in x)
        lib.check(pipe, rep, "editor gizmo rotate", f"{tag}: op=rotate", lambda x: x.startswith("OK op=rotate"))
        lib.check(pipe, rep, "editor play", f"{tag}: playing=1", lambda x: x.startswith("OK playing=1"))
        lib.check(pipe, rep, "editor stop", f"{tag}: playing=0", lambda x: x.startswith("OK playing=0"))
        lib.check(pipe, rep, "editor selftest", f"{tag}: OK", lambda x: x.startswith("OK checks="))
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        rep.report(f"{tag}: scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            try:
                pipe.close()
            except OSError:
                pass
        if started:
            lib.close_exe_checked(rep, tag, lib.exe_path(app, config))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true", help="build each app first (build-app.ps1)")
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--apps", default=",".join(APPS))
    args = ap.parse_args()
    rep = lib.Reporter()
    apps = [a for a in args.apps.split(",") if a]
    unknown = [a for a in apps if a not in APPS]
    if not rep.report("--apps names known apps", apps and not unknown, f"apps={apps} known={list(APPS)}"):
        return rep.finish()
    for app in apps:
        if args.build:
            r, errors, _ = lib.build_app(app, args.config)
            if not rep.report(f"build {app} {args.config}", r.returncode == 0 and not errors,
                              f"exit={r.returncode} errors={errors[:3]}"):
                continue
        check_app(rep, app, args.config)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
