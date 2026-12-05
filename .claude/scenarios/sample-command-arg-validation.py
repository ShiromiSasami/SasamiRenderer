"""Checks that WaveApp / CinemaApp debug commands reject bad numbers (task 20261203-sample-command-arg-validation).

Checks:
  - source: WaveApp.cpp / WaveFlipTank.cpp / WaveWind.cpp no longer call strtof and no longer cast a float straight
    to uint32_t (static_cast<uint32_t>(f)).
  - --launch: WaveApp answers wave.set res=nan / res=abc / res=-5, wave.wind swell=nan / swell=-3 / swell=1e30,
    wave.flip ppa=inf / band=1e30 and wave.diffuse max=x / max=-1 with "ERR bad <key>" (not a number, not finite,
    negative or above 2^24 for a count); counts inside that keep clamping to the setting's range (res=4 -> res=8,
    swell=20 -> swell=8); wave.flip rock=1 then rock=0 typo=1 returns "ERR unknown key typo" and a reset still shows
    the rocks. CinemaApp answers cinema.surf check 0 / 201 / 1e9 / "201 extra" / "60 extra" with ERR usage, check 60
    with OK and check 200 (the limit) in under 5 s.
    Each app closes through WM_CLOSE and its exe.log has an [Exit] line (check_launch of 20261202-cinemaapp.py).

  python -I .claude/scenarios/sample-command-arg-validation.py [--launch] [--config Release|Debug]

Does not build: run build-app.ps1 -App WaveApp / CinemaApp first. Prints one OK / NG line per check; exit code 0
when all pass.
"""
import argparse
import importlib.util
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import sasami_lib as lib  # noqa: E402

_spec = importlib.util.spec_from_file_location("cinemaapp_scenario", os.path.join(HERE, "20261202-cinemaapp.py"))
cinema = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(cinema)

WAVE_FILES = ["Sample/WaveApp/WaveApp.cpp", "Sample/WaveApp/WaveFlipTank.cpp", "Sample/WaveApp/WaveWind.cpp"]


def check_source(rep):
    for rel in WAVE_FILES:
        with open(os.path.join(lib.REPO, rel), encoding="utf-8-sig", errors="replace") as f:
            text = f.read()
        rep.report(f"{rel} has no strtof", "strtof" not in text)
        rep.report(f"{rel} has no static_cast<uint32_t>(f)", not re.search(r"static_cast<uint32_t>\(\(?(std::max\)\()?f\b", text))


def bad(key):
    return lambda r: r.startswith(f"ERR bad {key}")


def wave_checks(pipe, rep):
    lib.check(pipe, rep, "wave.set res=nan", "ERR bad res", bad("res"))
    lib.check(pipe, rep, "wave.set res=abc", "ERR bad res", bad("res"))
    lib.check(pipe, rep, "wave.set res=-5", "ERR bad res", bad("res"))
    lib.check(pipe, rep, "wave.set res=4", "OK res=8 (clamped)", lambda r: r.startswith("OK") and lib.num(r, "res") == 8)
    lib.check(pipe, rep, "wave.wind swell=nan", "ERR bad swell", bad("swell"))
    lib.check(pipe, rep, "wave.wind swell=-3", "ERR bad swell", bad("swell"))
    lib.check(pipe, rep, "wave.wind swell=1e30", "ERR bad swell", bad("swell"))
    lib.check(pipe, rep, "wave.wind swell=20", "OK swell=8 (clamped)", lambda r: r.startswith("OK speed=") and lib.num(r, "swell") == 8)
    lib.check(pipe, rep, "wave.flip ppa=inf", "ERR bad ppa", bad("ppa"))
    lib.check(pipe, rep, "wave.flip band=1e30", "ERR bad band", bad("band"))
    # status shows the solver's rocks, which take the settings only on a reset while the tank is on. The default
    # tank has no rocks, so add them first; then a failed rock=0 must leave the settings (seen after reset) alone.
    lib.check(pipe, rep, "wave.flip on", "OK", lambda r: r.startswith("OK"))
    before = lib.check(pipe, rep, "wave.flip rock=1", "OK rocks>0", lambda r: r.startswith("OK flip=1") and lib.num(r, "rocks") > 0)
    rocks = lib.num(before, "rocks")
    lib.check(pipe, rep, "wave.flip rock=0 typo=1", "ERR unknown key typo", lambda r: r.startswith("ERR unknown key typo"))
    lib.check(pipe, rep, "wave.flip reset", f"rocks={rocks} unchanged", lambda r: r.startswith("OK flip=1") and lib.num(r, "rocks") == rocks)
    lib.check(pipe, rep, "wave.flip off", "OK flip=0", lambda r: r.startswith("OK flip=0"))
    lib.check(pipe, rep, "wave.diffuse max=x", "ERR bad max", bad("max"))
    lib.check(pipe, rep, "wave.diffuse max=-1", "ERR bad max", bad("max"))
    lib.check(pipe, rep, "wave.diffuse max=0", "OK max=0", lambda r: r.startswith("OK diffuse=") and lib.num(r, "max") == 0)


def cinema_checks(pipe, rep):
    for steps in ("0", "201", "1e9", "201 extra", "60 extra"):
        lib.check(pipe, rep, f"cinema.surf check {steps}", "ERR usage", lambda r: r.startswith("ERR usage: cinema.surf check"))
    lib.check(pipe, rep, "cinema.surf check 60", "OK steps=60",
              lambda r: r.startswith("OK steps=60") and lib.num(r, "mismatch") == 0)
    # The upper limit must fit the 5 s debug command timeout.
    lib.check(pipe, rep, "cinema.surf check 200", "OK steps=200 ms<5000",
              lambda r: r.startswith("OK steps=200") and lib.num(r, "ms") < 5000)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--launch", action="store_true")
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    check_source(rep)
    if args.launch:
        cinema.check_launch(rep, "WaveApp", args.config, "wave.status", wave_checks, args.ready_timeout)
        cinema.check_launch(rep, "CinemaApp", args.config, "cinema.status", cinema_checks, args.ready_timeout)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
