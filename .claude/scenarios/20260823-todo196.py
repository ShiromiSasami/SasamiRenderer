"""Scenario for BC-compressed scene texture upload (task 20260823-todo196).

Launches PBRApp Release (headless, private debug pipe) through Tools/Debug/run-wsl.ps1. Its default scene loads Bistro
(FBX + DDS), so the DX12 SceneSubmitter should upload those DDS textures as BC blocks. Checks:
  - <exe>.log of this run has `[SceneTexture] BC upload #1 fmt=<n> <w>x<h> mips=<m>` with a DXGI BC format value,
  - the last `[SceneTexture] BC upload totals n=<n> fmt<dxgi>=<count>...` line (once it stays unchanged for
    TOTALS_STABLE_SEC) adds up to n, has only DXGI BC values (BC4/BC5 have no sRGB value, so none may appear), and,
    unless the log says the Bistro load failed, has BC5 UNORM (83) at least once,
  - a back-buffer screenshot is not black (mean sRGB luma > MIN_LUMA).
The app this script started is closed with Tools/Debug/close-app.ps1 at the end.

  python -I .claude/scenarios/20260823-todo196.py

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import csv
import io
import os
import re
import subprocess
import sys
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
RUN_WSL = os.path.join(REPO, "Tools", "Debug", "run-wsl.ps1")
CLOSE_APP = os.path.join(REPO, "Tools", "Debug", "close-app.ps1")
SHOT_DIR = os.path.join(REPO, "Build", "tmp", "todo196_scenario")
APP = "PBRApp"
CONFIG = "Release"
EXE_LOG = os.path.join(REPO, "Build", "bin", "x64", CONFIG, APP + ".exe.log")
READY_STREAK = 3
TIMEOUT_RETRIES = 5
MIN_LUMA = 1.0
# DXGI_FORMAT values of BC1/3/4/5/7 (UNORM, UNORM_SRGB, SNORM for BC4/5), as the log prints the DXGI format.
DXGI_BC_FORMATS = {71, 72, 77, 78, 80, 81, 83, 84, 98, 99}
BC_LINE = re.compile(r"\[SceneTexture\] BC upload #1 fmt=(\d+) (\d+)x(\d+) mips=(\d+)")
# Running totals after each upload batch that added BC textures; the last one of the run is the final count.
TOTALS_LINE = re.compile(r"\[SceneTexture\] BC upload totals n=(\d+)((?: fmt\d+=\d+)*)")
TOTALS_STABLE_SEC = 5.0
DXGI_BC5_UNORM = 83

MEAN_LUMA_PS = r"""
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System; using System.Drawing; using System.Drawing.Imaging; using System.Runtime.InteropServices;
public static class Luma {
  public static double Mean(string path) {
    using (var bmp = new Bitmap(path)) {
      var r = new Rectangle(0, 0, bmp.Width, bmp.Height);
      var d = bmp.LockBits(r, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
      var buf = new byte[d.Stride * d.Height]; Marshal.Copy(d.Scan0, buf, 0, buf.Length); bmp.UnlockBits(d);
      double sum = 0; long n = 0;
      for (int y = 0; y < d.Height; ++y) for (int x = 0; x < d.Width; ++x) {
        int i = y * d.Stride + x * 4;
        sum += 0.2126 * buf[i + 2] + 0.7152 * buf[i + 1] + 0.0722 * buf[i]; ++n;
      }
      return sum / n;
    }
  }
}
'@
foreach ($p in $args) { '{0:F3}' -f [Luma]::Mean($p) }
"""


class Pipe:
    """Line protocol of the debug pipe (one command line, one reply line)."""

    def __init__(self, name, timeout):
        path = r"\\.\pipe" + "\\" + name
        deadline = time.time() + timeout
        while True:
            try:
                self.f = open(path, "r+b", buffering=0)
                return
            except OSError:
                if time.time() > deadline:
                    raise
                time.sleep(1.0)

    def send(self, cmd):
        self.f.write((cmd + "\r\n").encode("utf-8"))
        buf = bytearray()
        while True:
            b = self.f.read(1)
            if not b:
                raise OSError("pipe closed")
            if b == b"\n":
                break
            buf += b
        return buf.decode("utf-8", "replace").rstrip("\r")

    def close(self):
        self.f.close()


def app_pids():
    out = subprocess.run(["tasklist", "/FI", f"IMAGENAME eq {APP}.exe", "/FO", "CSV", "/NH"],
                         capture_output=True, text=True).stdout
    return {int(row[1]) for row in csv.reader(io.StringIO(out)) if len(row) > 1 and row[1].isdigit()}


def launch(pipe_name):
    before = app_pids()
    r = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", RUN_WSL,
                        "-App", APP, "-Configuration", CONFIG, "-Headless", "-Pipe", pipe_name],
                       capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError("run-wsl.ps1 failed: " + (r.stdout + r.stderr).strip()[:300])
    deadline = time.time() + 30
    while time.time() < deadline:
        new = app_pids() - before
        if new:
            return new
        time.sleep(0.5)
    raise RuntimeError(f"{APP}.exe did not start")


def close(pids):
    for pid in sorted(pids):
        r = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", CLOSE_APP,
                            "-ProcessId", str(pid)], capture_output=True, text=True)
        print(f"-- {r.stdout.strip() or r.stderr.strip()}")


def mean_luma(paths):
    script = os.path.join(SHOT_DIR, "mean_luma.ps1")
    with open(script, "w", encoding="utf-8") as f:
        f.write(MEAN_LUMA_PS)
    r = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script] + paths,
                       capture_output=True, text=True)
    values = [float(v) for v in r.stdout.split()]
    if len(values) != len(paths):
        raise RuntimeError("mean luma failed: " + (r.stdout + r.stderr).strip()[:300])
    return values


def read_run_log(start_time):
    """The exe log of this run: the app rewrites the file at start, so it counts once written after launch."""
    if not os.path.exists(EXE_LOG) or os.path.getmtime(EXE_LOG) < start_time:
        return ""
    with open(EXE_LOG, "rb") as f:
        return f.read().decode("utf-8", "replace")


def main():
    ok = True

    def report(name, passed, detail=""):
        nonlocal ok
        ok &= passed
        print(f"{'OK' if passed else 'NG'} {name}" + (f" ({detail})" if detail and not passed else ""))
        return passed

    pipe_name = f"SasamiRenderer.Todo196Scenario.{os.getpid()}"
    os.makedirs(SHOT_DIR, exist_ok=True)
    start_time = time.time()
    started = set()
    pipe = None
    try:
        started = launch(pipe_name)
        print(f"-- launched {APP} {CONFIG} pid={sorted(started)} pipe={pipe_name}")
        pipe = Pipe(pipe_name, timeout=60)

        deadline = time.time() + 180
        reply = ""
        streak = 0
        while time.time() < deadline and streak < READY_STREAK:
            reply = pipe.send("app.ui hide")
            streak = streak + 1 if reply.startswith("OK") else 0
            if streak == 0:
                time.sleep(2.0)
        if not report(f"pipe ready ({READY_STREAK} x app.ui hide -> OK in a row)", streak >= READY_STREAK,
                      f"last reply: {reply}"):
            return 1

        def send(cmd):
            r = pipe.send(cmd)
            for attempt in range(1, TIMEOUT_RETRIES + 1):
                if r != "ERR timeout":
                    break
                print(f"-- {cmd}: ERR timeout, resend {attempt}/{TIMEOUT_RETRIES}")
                r = pipe.send(cmd)
            return r

        # Textures are uploaded with the first submission after the scene load; give it a moment.
        match = None
        deadline = time.time() + 30
        while time.time() < deadline and not match:
            match = BC_LINE.search(read_run_log(start_time))
            if not match:
                time.sleep(1.0)
        if match:
            fmt, w, h, mips = (int(g) for g in match.groups())
            print(f"-- first BC upload: fmt={fmt} {w}x{h} mips={mips}")
            report("exe log has a BC upload (DXGI BC format, width/height multiples of 4, mips >= 1)",
                   fmt in DXGI_BC_FORMATS and w % 4 == 0 and h % 4 == 0 and mips >= 1, match.group(0))
        else:
            report("exe log has `[SceneTexture] BC upload #1`", False, f"not found in {EXE_LOG}")

        # Wait until the last totals line stops changing (async model loads keep adding batches).
        last, since = None, time.time()
        deadline = time.time() + 60
        while time.time() < deadline:
            found = TOTALS_LINE.findall(read_run_log(start_time))
            current = found[-1] if found else None
            if current != last:
                last, since = current, time.time()
            elif current and time.time() - since >= TOTALS_STABLE_SEC:
                break
            time.sleep(1.0)
        if last:
            total = int(last[0])
            by_format = {int(k): int(v) for k, v in re.findall(r"fmt(\d+)=(\d+)", last[1])}
            print(f"-- BC upload totals: n={total} " + " ".join(f"fmt{k}={v}" for k, v in sorted(by_format.items())))
            report("totals add up to n", sum(by_format.values()) == total, f"sum={sum(by_format.values())} n={total}")
            # BC4/BC5 have no sRGB DXGI value; anything outside the known BC set would be a wrong format.
            unknown = {k: v for k, v in by_format.items() if k not in DXGI_BC_FORMATS}
            report("no BC upload with a non-BC / non-existent sRGB DXGI value", not unknown, f"{unknown}")
            # PBRApp's default scene loads Bistro synchronously (RenderingAppScene.cpp) and logs only a failure.
            bistro = "Bistro model load failed" not in read_run_log(start_time)
            print(f"-- Bistro loaded in this run: {bistro}")
            if bistro:
                report(f"BC5 UNORM (fmt{DXGI_BC5_UNORM}) uploaded at least once",
                       by_format.get(DXGI_BC5_UNORM, 0) >= 1, f"{by_format}")
        else:
            report("exe log has `[SceneTexture] BC upload totals`", False, f"not found in {EXE_LOG}")

        time.sleep(1.0)
        path = os.path.join(SHOT_DIR, "default.png")
        if os.path.exists(path):
            os.remove(path)
        r = send(f"debug.screenshot {path}")
        if not r.startswith("OK"):
            raise RuntimeError(f"debug.screenshot -> {r}")
        deadline = time.time() + 15
        status = "PENDING"
        while time.time() < deadline and status == "PENDING":
            time.sleep(0.1)
            status = send("debug.screenshot.status")
        if status.startswith("ERR") or status == "PENDING" or not os.path.exists(path):
            raise RuntimeError(f"screenshot: {status}")
        (luma,) = mean_luma([path])
        report(f"screenshot mean luma {luma:.2f} > {MIN_LUMA}", luma > MIN_LUMA)
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        report("scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        close(started)
    print(f"-- shots in {SHOT_DIR}")
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
