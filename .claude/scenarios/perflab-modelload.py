"""Scenario for PerfLabApp's modelload_* cases (task 20261024-todo052 stage 4b, Sample/PerfLabApp/Cases/ModelLoadCase).

Launches PerfLabApp (default Release, headless, private debug pipe), points `perf.case csv` at a temp folder and runs
`perf.case run modelload_sponza repeat=N` (Baseline = StaticModel::LoadModel, Optimized = LoadModelAsync; both decode
their textures every run; the case loads the model once in Prepare so no run pays the GPU texture upload). Checks:
  1. `perf.case list` has modelload_sponza and modelload_bistro.
  2. the run finishes (status idle) within --run-timeout and its result line has check=ok (both variants loaded, same
     render proxy count) with a base and an opt median > 0 ms.
  3. the async load does not stall a frame like the blocking one: opt maxFrameMs < base maxFrameMs * 0.75, each the
     median over the cold and warm runs in the case's CSV; the detail lists every async run's maxFrameMs with
     maxFrameAt / readyAt, i.e. whether the long gap ended before, at or after the step that first saw the model Ready.
  4. modelload_sponza.csv was written to the temp folder.
With --bistro it also runs modelload_bistro (repeat=2; about a minute or more). The app this script started is closed
at the end; the temp folder is removed. Prints the result lines so the timings can be copied into the task.

  python -I .claude/scenarios/perflab-modelload.py [--config Release|Debug] [--repeat 3] [--bistro] [--build]

One OK / NG line per check; exit code 0 when all pass.
"""
import argparse
import csv
import os
import re
import shutil
import statistics
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

APP = "PerfLabApp"


def result_line(status, case):
    # A result line ends with " [<check detail>]" (PerfLabApp::ResultLine).
    m = re.search(r"(" + re.escape(case) + r" repeat=[^\[]*\[[^\]]*\])", status)
    return m.group(1) if m else ""


def extra(text, name):
    # The CSV writes extras with %.6g, so allow an exponent.
    m = re.search(r"\b" + re.escape(name) + r"=([-+0-9.eE]+)", text)
    return float(m.group(1)) if m else None


def run_case(pipe, rep, csv_dir, case, repeat, timeout):
    lib.check(pipe, rep, f"perf.case run {case} repeat={repeat}", "queued", lambda r: r.startswith("OK queued"))
    deadline = time.time() + timeout
    status = ""
    while time.time() < deadline:
        status = lib.send_retry(pipe, "perf.case status")
        if status.startswith("OK idle") and case + " repeat=" in status:
            break
        time.sleep(2.0)
    line = result_line(status, case)
    print(f"-- {line or status[:400]}")
    if not rep.report(f"{case}: finished within {timeout:.0f} s", bool(line), status[:400]):
        return
    rep.report(f"{case}: check=ok", " check=ok " in line, line)
    meds = re.findall(r"(base|opt)\(cold=[-0-9.]+ med=([-0-9.]+)", line)
    rep.report(f"{case}: base and opt medians > 0 ms", len(meds) == 2 and all(float(v) > 0 for _, v in meds), str(meds))
    csv_path = os.path.join(csv_dir, case + ".csv")
    runs = csv_runs(csv_path)
    base_hitch = median([extra(e, "maxFrameMs") for v, _, e in runs if v == "baseline"])
    opt_hitch = median([extra(e, "maxFrameMs") for v, _, e in runs if v == "optimized"])
    opt_detail = " ".join(f"{k}:{extra(e, 'maxFrameMs')}@{extra(e, 'maxFrameAt')}/ready{extra(e, 'readyAt')}"
                          for v, k, e in runs if v == "optimized")
    # 0.75, not just "less": on 2026-12-06 an async sponza run stalled one frame for 628 ms vs 641 ms sync and still
    # passed. Not half either: Bistro's async stall after Ready is 0.59-0.61 of the sync one (2026-12-07).
    # Median over all runs, not the cold one: Bistro's async stall at readyAt+1 swung 1839-2327 ms between runs and a
    # single 2327 ms cold run (0.763) failed on 2026-12-07.
    rep.report(f"{case}: async maxFrameMs < sync maxFrameMs * 0.75 (median of {len(runs) // 2} runs)",
               base_hitch is not None and opt_hitch is not None and opt_hitch < base_hitch * 0.75,
               f"base={base_hitch} opt={opt_hitch} opt runs (maxFrameMs@maxFrameAt/readyAt): {opt_detail}")
    rep.report(f"{case}: CSV written", os.path.exists(csv_path), csv_dir)


def csv_runs(path):
    # (variant, kind, extras) of each cold / warm row of a PerfLab CSV (PerfCsvWriter.cpp); [] if missing.
    if not os.path.exists(path):
        return []
    with open(path, newline="", encoding="utf-8") as f:
        return [(r["variant"], r["kind"], r["extras"]) for r in csv.DictReader(f) if r["kind"] in ("cold", "warm")]


def median(values):
    values = [v for v in values if v is not None]
    return statistics.median(values) if values else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--repeat", type=int, default=3)
    ap.add_argument("--bistro", action="store_true")
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    ap.add_argument("--run-timeout", type=float, default=300.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    if args.build:
        r, errors, _ = lib.build_app(APP, args.config)
        if not rep.report(f"build {APP} {args.config}", r.returncode == 0 and not errors, "; ".join(errors[:5])):
            return rep.finish()
    if not lib.check_exe_fresh(rep, APP, args.config):
        return rep.finish()

    csv_dir = tempfile.mkdtemp(prefix="perflab-modelload-")
    pipe_name = f"SasamiRenderer.PerfLabModelLoad.{os.getpid()}"
    pipe = None
    started = set()
    try:
        started = lib.launch(APP, args.config, pipe_name)
        print(f"-- launched {APP} {args.config} pid={sorted(started)} pipe={pipe_name}")
        pipe = lib.Pipe(pipe_name, timeout=60)
        ready, reply = lib.wait_ready(pipe, "perf.case status", args.ready_timeout)
        if not rep.report("pipe ready (perf.case status -> OK)", ready, f"last reply: {reply}"):
            return rep.finish()
        lib.check(pipe, rep, "perf.case list", "has modelload_sponza and modelload_bistro",
                  lambda r: "modelload_sponza -" in r and "modelload_bistro -" in r)
        lib.check(pipe, rep, f"perf.case csv {csv_dir}", "csv dir set", lambda r: r.startswith("OK csvDir="))
        run_case(pipe, rep, csv_dir, "modelload_sponza", args.repeat, args.run_timeout)
        if args.bistro:
            run_case(pipe, rep, csv_dir, "modelload_bistro", 2, args.run_timeout)
    except Exception as e:  # noqa: BLE001
        rep.report("scenario ran without an exception", False, repr(e))
    finally:
        if pipe:
            pipe.close()
        for pid in sorted(started):  # only what this run started, not another PerfLabApp already open
            r = lib.close_pid(pid, 60)
            rep.report(f"{APP} pid={pid}: closed through WM_CLOSE (not forced)",
                       r.returncode == 0 and "method=wm_close" in r.stdout, f"exit={r.returncode}")
        shutil.rmtree(csv_dir, ignore_errors=True)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
