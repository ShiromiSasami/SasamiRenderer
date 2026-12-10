"""Shared helpers for the SasamiRenderer scenarios in .claude/scenarios/.

What is here (import it, do not copy it into a scenario):
  - launch(app, config, pipe_name)   start <app> through Source/NativeTools/Debug/run-wsl.ps1 (-Headless -Pipe), return new PIDs
  - run_wsl(app, config, ...)         run run-wsl.ps1 once, return the CompletedProcess (no PID wait)
  - app_pids(app)                     PIDs of <app>.exe (tasklist)
  - exe_path(app, config) / exe_pids(exe)   exe of a configuration / PIDs running exactly that exe
  - close(pids)                       close each PID with Source/NativeTools/Debug/close-app.ps1 and print its line
  - close_exe(exe, timeout)           close-app.ps1 -ExePath (every process of that exe), return the CompletedProcess
  - fresh_session(app)                with-block: move PBRApp.scene / .settings.ini / .gi_probe_cache.bin aside so the
                                      app starts from its defaults, put them back afterwards (one per work tree at a
                                      time: Build/keep/session_lock_<app>, a second one raises RuntimeError)
  - keep_session(app) / restore_session(app)   run_wsl / launch copy PBRApp's session files once per process and
                                      put them back at exit; restore_session puts them back now (before each run)
  - build_app(app, config)            build-app.ps1, return (CompletedProcess, error lines of its log, log exists)
  - build_cmake(preset, target)       build-cmake.ps1, return (CompletedProcess, error lines, log text); launch and
                                      exe_path take config "cmake-<preset>" for that build tree
  - build_log_text(app, config) / build_warnings(text)   the UTF-16 build log as text / its "warning C" lines and compiled count
  - newest_source(app) / check_exe_fresh(rep, app, config)   newest C++ source of an app / NG before launch when the exe is older
  - find_dxc()                        dxc.exe path (DXC_EXECUTABLE, bundled, Windows Kits, VulkanSDK) or None
  - close_exe_checked(rep, tag, exe)  close_exe + report "closed through WM_CLOSE" and "no process left"
  - launch_checked(rep, app, config, ready_cmd, body, ready_timeout, pipe_tag)   launch headless, wait ready,
                                      body(pipe, rep), close, report the [Exit] line of this run's exe.log
  - vvl_summary(path) / vulkan_layers_line(applog)   vvl-summary.ps1, and the exe.log "[Vulkan] instance layers:" line
  - check_vulkan_layers(rep, tag, applog, validation)   report the validation layer loaded (or no layer loaded)
  - Pipe(name, timeout)               debug pipe line protocol (send one line, read one reply line)
  - send_retry(pipe, cmd)             send, resend up to TIMEOUT_RETRIES times while the reply is "ERR timeout"
  - wait_ready(pipe, cmd, seconds)    send cmd until it answers OK READY_STREAK times in a row
  - wait_gi_baked(pipe, rep) / wait_probe_captured(pipe, seconds)   poll render.gibake / render.probe status
  - Reporter                          report(name, passed, detail) prints OK / NG lines, finish() prints PASS / FAIL
  - check(pipe, rep, cmd, name, pred) send_retry + report "<cmd> -> <name>"
  - exe_log_path / log_size / log_since   the app's <exe>.log and the lines written since an offset
  - wait_log(path, pattern, seconds)  poll the log until a regex matches (re.Match or None at the deadline)
  - screenshot(pipe, path)            debug.screenshot, wait until the file exists
  - capture(pipe, path, command=)     strict screenshot (or debug.dumptarget <name>): wait until status is not
                                      PENDING, raise on ERR / no file
  - imgdiff(a, b, rows=None) / mean_luma(paths, work_dir, rect=whole)   imgdiff.ps1 / mean Rec.709 sRGB luma of PNGs
  - field / vec / num / parse_status  key=value parsing of replies
  - settled_reply(send, cmd)          resend cmd until its reply stops changing (render.passes list after boot)
  - d3d12_lines(log_text) / KNOWN_D3D12_IDS   [D3D12] debug-layer lines of an exe.log, and the ones not known harmless
  - drop_swrt_527(unknown)            remove the open SWRT reflection id=527 sev=1 from that list (prints a line)

Python is run with -I, which leaves the script's folder off sys.path, so a scenario imports it with
  sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
  import sasami_lib as lib
Nothing runs on import.
"""
import contextlib
import csv
import io
import os
import re
import subprocess
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
RUN_WSL = os.path.join(REPO, "Source", "NativeTools", "Debug", "run-wsl.ps1")
CLOSE_APP = os.path.join(REPO, "Source", "NativeTools", "Debug", "close-app.ps1")
IMGDIFF = os.path.join(REPO, "Source", "NativeTools", "Debug", "imgdiff.ps1")
VVL_SUMMARY = os.path.join(REPO, "Source", "NativeTools", "Debug", "vvl-summary.ps1")
BUILD_APP = os.path.join(REPO, "Source", "NativeTools", "Compile", "Build", "build-app.ps1")
BUILD_CMAKE = os.path.join(REPO, "Source", "NativeTools", "Compile", "Build", "build-cmake.ps1")
CMAKE_CONFIG_PREFIX = "cmake-"   # config "cmake-release" = Build/cmake/release (exe_dir, run_wsl, build_cmake)
READY_STREAK = 3
TIMEOUT_RETRIES = 5
POWERSHELL = ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File"]


def find_dxc():
    """dxc.exe in the build's order (Source/NativeTools/Compile/DXC/README.md): DXC_EXECUTABLE, the bundled dxc, the SDKs."""
    import glob
    cands = [p for p in [os.environ.get("DXC_EXECUTABLE"),
                         os.path.join(REPO, "Source", "NativeTools", "Compile", "DXC", "bin", "x64", "dxc.exe")] if p and os.path.exists(p)]
    cands += sorted(glob.glob(r"C:\Program Files (x86)\Windows Kits\10\bin\10.*\x64\dxc.exe"), reverse=True)
    cands += glob.glob(r"C:\VulkanSDK\*\Bin\dxc.exe")
    return cands[0] if cands else None


def exe_dir(config):
    """Folder of the exes: Release_Vulkan / Release_OpenGL live under Release/<backend>/. A config
    "cmake-<preset>" is the CMake build tree of build-cmake.ps1 -Preset <preset> (Build/cmake/<preset>/bin)."""
    if config.startswith(CMAKE_CONFIG_PREFIX):
        return os.path.join(REPO, "Build", "cmake", config[len(CMAKE_CONFIG_PREFIX):], "bin")
    base = os.path.join(REPO, "Build", "bin", "x64")
    if config == "Release_Vulkan":
        return os.path.join(base, "Release", "Vulkan")
    if config == "Release_OpenGL":
        return os.path.join(base, "Release", "OpenGL")
    if config == "Release_DX11":
        return os.path.join(base, "Release", "DirectX11")
    return os.path.join(base, config)


def exe_log_path(app, config):
    return os.path.join(exe_dir(config), f"{app}.exe.log")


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


def app_pids(app):
    out = subprocess.run(["tasklist", "/FI", f"IMAGENAME eq {app}.exe", "/FO", "CSV", "/NH"],
                         capture_output=True, text=True).stdout
    return {int(row[1]) for row in csv.reader(io.StringIO(out)) if len(row) > 1 and row[1].isdigit()}


def exe_path(app, config):
    return os.path.join(exe_dir(config), f"{app}.exe")


def exe_pids(exe):
    """PIDs whose ExecutablePath is exe (tells Release from Release_Vulkan, which app_pids cannot)."""
    q = subprocess.run(["powershell.exe", "-NoProfile", "-Command",
                        "(Get-CimInstance Win32_Process | Where-Object { $_.ExecutablePath -eq '%s' }).ProcessId" % exe],
                       capture_output=True, text=True)
    return [p for p in q.stdout.split() if p.isdigit()]


def run_wsl(app, config, pipe_name=None, extra_args=(), headless=True, timeout=None):
    """Run run-wsl.ps1 once and return the CompletedProcess (no waiting for the app). The first call for an app
    in SESSION_FILES backs up its session files and puts them back at exit (keep_session)."""
    keep_session(app)
    if config.startswith(CMAKE_CONFIG_PREFIX):
        cmd = POWERSHELL + [RUN_WSL, "-App", app, "-CMakePreset", config[len(CMAKE_CONFIG_PREFIX):]]
    else:
        cmd = POWERSHELL + [RUN_WSL, "-App", app, "-Configuration", config]
    if headless:
        cmd.append("-Headless")
    if pipe_name:
        cmd += ["-Pipe", pipe_name]
    cmd += list(extra_args)
    return subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)


def launch(app, config, pipe_name=None, extra_args=(), headless=True, start_timeout=30):
    """Start app through run-wsl.ps1 and return the set of PIDs that appeared."""
    before = app_pids(app)
    r = run_wsl(app, config, pipe_name, extra_args, headless)
    if r.returncode != 0:
        raise RuntimeError("run-wsl.ps1 failed: " + (r.stdout + r.stderr).strip()[:300])
    deadline = time.time() + start_timeout
    while time.time() < deadline:
        new = app_pids(app) - before
        if new:
            return new
        time.sleep(0.5)
    raise RuntimeError(f"{app}.exe did not start")


def close_pid(pid, timeout=None):
    """close-app.ps1 -ProcessId pid; returns the CompletedProcess."""
    cmd = POWERSHELL + [CLOSE_APP, "-ProcessId", str(pid)]
    if timeout is not None:
        cmd += ["-TimeoutSec", str(timeout)]
    return subprocess.run(cmd, capture_output=True, text=True)


def close_exe(exe, timeout=30):
    """close-app.ps1 -ExePath exe -TimeoutSec timeout; returns the CompletedProcess (stdout has method=...)."""
    return subprocess.run(POWERSHELL + [CLOSE_APP, "-ExePath", exe, "-TimeoutSec", str(timeout)],
                          capture_output=True, text=True, timeout=timeout + 60)


def build_log_text(app, config):
    """Text of Build/tmp/build_<app>_<config>.log ('' when missing). build-app.ps1 writes it with
    PowerShell 5.1 `*>`, which is UTF-16LE with a BOM; read as UTF-8 no "error" / "warning" line matches."""
    log = os.path.join(REPO, "Build", "tmp", f"build_{app}_{config}.log")
    if not os.path.exists(log):
        return ""
    with open(log, "rb") as f:
        raw = f.read()
    return raw.decode("utf-16", "replace") if raw[:2] == b"\xff\xfe" else raw.decode("utf-8-sig", "replace")


def build_warnings(text):
    """(distinct "warning C1234" lines, number of compiled source lines) of a build log text.
    compiled=0 means nothing was recompiled, so the log cannot show warnings of unchanged files."""
    warnings = sorted({l.strip() for l in text.splitlines() if re.search(r"\bwarning C\d{4}", l)})
    compiled = sum(1 for l in text.splitlines() if re.match(r"^\s+[\w.\-]+\.(cpp|cc|cxx|c|ixx)\s*$", l))
    return warnings, compiled


def build_app(app, config):
    """build-app.ps1 -App app -Configuration config; returns (CompletedProcess, error lines of
    Build/tmp/build_<app>_<config>.log, whether that log exists)."""
    r = subprocess.run(POWERSHELL + [BUILD_APP, "-App", app, "-Configuration", config],
                       cwd=REPO, capture_output=True, text=True, errors="replace")
    exists = os.path.exists(os.path.join(REPO, "Build", "tmp", f"build_{app}_{config}.log"))
    text = build_log_text(app, config)
    errors = [l.strip() for l in text.splitlines() if re.search(r"\berror [A-Z]+\d+", l)]
    return r, errors, exists


def build_cmake(preset, target):
    """build-cmake.ps1 -Preset preset -Target target; returns (CompletedProcess, error lines of
    Build/tmp/cmake_<preset>_<target>.log, the log text)."""
    r = subprocess.run(POWERSHELL + [BUILD_CMAKE, "-Preset", preset, "-Target", target],
                       cwd=REPO, capture_output=True, text=True, errors="replace")
    log = os.path.join(REPO, "Build", "tmp", f"cmake_{preset}_{target}.log")
    text = ""
    if os.path.exists(log):
        with open(log, "rb") as f:
            text = f.read().decode("utf-8", "replace")
    errors = [l.strip() for l in text.splitlines() if re.search(r"\berror [A-Z]+\d+|^FAILED:|CMake Error", l)]
    return r, errors, text


SOURCE_EXTS = (".cpp", ".h", ".ixx", ".inl")
LIBRARY_PROJECTS = ("SasamiCommon", "SasamiRenderer", "AppFramework")


def newest_source(app):
    """(mtime, path) of the newest file the app's exe is built from: .cpp / .h / .ixx / .inl under Source/ (not
    Source/NativeTools/Compile/DXC: vendored headers) and Sample/<app>/, the .vcxproj of the app and the three
    libraries, and the shared .props / .targets they import (RhiBuild.props defines, ...). Shaders are left out:
    the app recompiles a .hlsl newer than its .cso at start."""
    import glob
    files = [os.path.join(REPO, p + ".vcxproj") for p in LIBRARY_PROJECTS + (app,)]
    files += glob.glob(os.path.join(REPO, "*.props")) + glob.glob(os.path.join(REPO, "*.targets"))
    compile_dir = os.path.join(REPO, "Source", "NativeTools", "Compile")
    for root in (os.path.join(REPO, "Source"), os.path.join(REPO, "Sample", app)):
        for d, dirs, names in os.walk(root):
            if d == compile_dir:
                dirs[:] = [x for x in dirs if x != "DXC"]
            files += [os.path.join(d, n) for n in names if n.endswith(SOURCE_EXTS)]
    return max(((os.path.getmtime(p), p) for p in files if os.path.exists(p)), default=(0.0, ""))


def check_exe_fresh(rep, app, config):
    """Report whether exe_path(app, config) exists and is not older than newest_source(app); returns the result.
    Call it before launch (after --build): a stale exe otherwise fails 100 s later as a pipe ERR timeout."""
    exe = exe_path(app, config)
    if not os.path.exists(exe):
        return rep.report(f"{app} {config} exe is missing (run with --build)", False, exe)
    exe_time = os.path.getmtime(exe)
    src_time, src = newest_source(app)
    if exe_time >= src_time:
        return rep.report(f"{app} {config} exe is newer than sources", True)
    stamp = lambda t: time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(t))
    return rep.report(f"{app} {config} exe is older than sources (run with --build)", False,
                      f"exe {stamp(exe_time)} < {os.path.relpath(src, REPO)} {stamp(src_time)}")


def vvl_summary(path):
    """vvl-summary.ps1 -Path path; returns the CompletedProcess (stdout: counts per VUID, then total=)."""
    return subprocess.run(POWERSHELL + [VVL_SUMMARY, "-Path", path], capture_output=True, text=True)


def vulkan_layers_line(applog):
    """Last "[Vulkan] instance layers: ..." line of a Vulkan exe.log ('' when missing). An empty validation log
    proves nothing unless this line names VK_LAYER_KHRONOS_validation with validationDll=1."""
    with open(applog, encoding="utf-8", errors="replace") as f:
        lines = [l.strip() for l in f if "[Vulkan] instance layers:" in l]
    return lines[-1] if lines else ""


def check_vulkan_layers(rep, tag, applog, validation=True):
    """Print the "[Vulkan] instance layers:" line and report that the validation layer loaded (validation=True)
    or that no layer loaded (validation=False)."""
    line = vulkan_layers_line(applog)
    print(f"-- {tag} {line or 'no [Vulkan] instance layers line'}")
    if validation:
        # The name must be in the found list right after "layers:", not only after missing=.
        rep.report(f"{tag}: validation layer loaded (instance layers line)",
                   "instance layers: VK_LAYER_KHRONOS_validation" in line and "validationDll=1" in line,
                   line or "line missing")
    else:
        rep.report(f"{tag}: no layer without -VulkanValidation (layers: none)",
                   "instance layers: none" in line and "validationDll=0" in line, line or "line missing")


def close_exe_checked(rep, tag, exe, timeout=30):
    """close_exe, print its lines, and report "<tag>: closed through WM_CLOSE (not forced)" and
    "<tag>: no process left". A forced close may cut a validation log short."""
    pids = exe_pids(exe)
    r = close_exe(exe, timeout)
    for line in r.stdout.strip().splitlines():
        print(f"-- {tag} {line.strip()}")
    if r.stderr.strip():
        print(f"-- {tag} close-app.ps1 stderr: {r.stderr.strip()}")
    rep.report(f"{tag}: closed through WM_CLOSE (not forced)", r.returncode == 0 and "method=wm_close" in r.stdout,
               f"exit={r.returncode} pids={pids}")
    left = exe_pids(exe)
    rep.report(f"{tag}: no process left", not left, f"left={left}")


def launch_checked(rep, app, config, ready_cmd, body, ready_timeout, pipe_tag):
    """Refuse when the exe already runs, launch it headless with a pipe, wait until ready_cmd answers OK, run
    body(pipe, rep), close through close_exe_checked and report that this run's exe.log has an [Exit] line.
    An exception inside is one NG line, not a traceback."""
    pipe_name = f"SasamiRenderer.{pipe_tag}.{app}.{os.getpid()}"
    exe = exe_path(app, config)
    applog = exe_log_path(app, config)
    # close_exe_checked closes every process of this exe, so refuse to run next to an instance we did not start.
    running = exe_pids(exe)
    if not rep.report(f"{app} {config} not already running", not running, f"pids={running}; close it first"):
        return
    start = time.time()
    pipe = None
    try:
        launch(app, config, pipe_name)
        pipe = Pipe(pipe_name, timeout=60)
        ready, reply = wait_ready(pipe, ready_cmd, ready_timeout)
        if rep.report(f"{app} pipe ready ({ready_cmd} -> OK)", ready, f"last reply: {reply}"):
            body(pipe, rep)
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        rep.report(f"{app} launch checks ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        close_exe_checked(rep, app, exe)
    fresh = os.path.isfile(applog) and os.path.getmtime(applog) >= start - 1.0
    text = log_since(applog, 0) if fresh else ""
    rep.report(f"{app} exe.log of this run has an [Exit] line", "[Exit]" in text, f"log={applog}")


def close(pids):
    """Close every PID and print close-app's line (`close pid= method=...`)."""
    for pid in sorted(pids):
        r = close_pid(pid)
        print(f"-- {r.stdout.strip() or r.stderr.strip() or ('close pid ' + str(pid) + ' rc=' + str(r.returncode))}")


PBRAPP_SESSION_FILES = ("PBRApp.scene", "PBRApp.settings.ini", "PBRApp.gi_probe_cache.bin")
# Apps that save session files at the repo root on close. Only PBRApp does (Sample/PBRApp/RenderingAppSessionFiles.h);
# imgui.ini is shared by every app and left out (editor-stats-overlay.py puts its own entry back).
SESSION_FILES = {"PBRApp": PBRAPP_SESSION_FILES}
_fresh_apps = set()     # apps inside a fresh_session block, which restores their files itself
_kept_sessions = {}     # app -> (backup folder, names that existed, PIDs of <app> before the backup)


def keep_session(app):
    """Once per process, before the first launch of <app>: copy its SESSION_FILES to a new
    Build/keep/session_backup_<app>_* folder and register restore_session(app, final=True) at exit, so settings a
    scenario changes through the pipe (render.exposure, render.gbuffer, ...) do not stay in the user's files.
    The app still starts from the user's saved state; use fresh_session to start from the defaults.
    When <app> already runs (any configuration: they share the files) nothing is kept, since restoring would
    overwrite what that instance saves on close; a "--" line says so."""
    files = SESSION_FILES.get(app)
    if not files or app in _kept_sessions or app in _fresh_apps:
        return
    if app_pids(app):
        _kept_sessions[app] = None  # do not check again on the next launch
        print(f"-- {app} already runs; its session files are not backed up and stay as this run leaves them")
        return
    import atexit
    import shutil
    import tempfile
    keep = os.path.join(REPO, "Build", "keep")
    os.makedirs(keep, exist_ok=True)
    backup = tempfile.mkdtemp(prefix=f"session_backup_{app}_", dir=keep)
    existed = [name for name in files if os.path.isfile(os.path.join(REPO, name))]
    try:
        for name in existed:
            shutil.copy2(os.path.join(REPO, name), os.path.join(backup, name))
    except OSError:
        shutil.rmtree(backup, ignore_errors=True)  # a partial backup must not look like a usable one
        raise
    _kept_sessions[app] = (backup, existed)
    atexit.register(restore_session, app, True)


def restore_session(app, final=False):
    """Put <app>'s session files back to what keep_session copied (files that did not exist are removed); no-op
    before the first launch. Waits up to 30 s for <app> to exit first, since it saves the files on close; when it
    still runs the files are left alone and the backup is kept (final=True, at exit: a "--" line; otherwise
    RuntimeError, so the next run does not start from what that instance writes). final=True removes the backup."""
    import shutil
    entry = _kept_sessions.get(app)
    if not entry:
        return
    backup, existed = entry
    deadline = time.time() + 30
    while app_pids(app) and time.time() < deadline:
        time.sleep(1.0)
    if app_pids(app):
        message = f"{app} still runs; session files left in {backup}, put them back by hand after it exits"
        if not final:
            raise RuntimeError(message)
        print("-- " + message)
        return
    for name in SESSION_FILES[app]:
        path = os.path.join(REPO, name)
        if name in existed:
            shutil.copy2(os.path.join(backup, name), path)
        elif os.path.isfile(path):
            os.remove(path)  # written by the app since the backup
    if final:
        shutil.rmtree(backup)
        del _kept_sessions[app]


def _fresh_lock(app):
    """Open Build/keep/session_lock_<app> and lock its first byte (msvcrt, held until _fresh_unlock or until the
    process dies), so a second fresh_session in this work tree stops before it looks at the files: it would see
    them already moved away and later remove the ones the first run put back. The file holds the backup folder
    while the files are moved away; when a run died or could not put them back, the next one finds that folder and
    raises until it is sorted out by hand. Returns (fd, lock path)."""
    import msvcrt
    keep = os.path.join(REPO, "Build", "keep")
    os.makedirs(keep, exist_ok=True)
    lock = os.path.join(keep, f"session_lock_{app}")
    fd = os.open(lock, os.O_RDWR | os.O_CREAT)
    try:
        msvcrt.locking(fd, msvcrt.LK_NBLCK, 1)
    except OSError:
        os.close(fd)
        raise RuntimeError(f"{app}: another fresh_session is running in this work tree; wait for it (lock {lock})")
    left = os.read(fd, 4096).decode(errors="replace").strip()
    if left and os.path.isdir(left):
        _fresh_unlock(fd)
        raise RuntimeError(f"{app}: an earlier fresh_session left the session files in {left}; put them back at "
                           f"the repo root by hand, then delete {lock}")
    return fd, lock


def _fresh_lock_write(fd, text):
    os.lseek(fd, 0, os.SEEK_SET)
    os.ftruncate(fd, 0)
    os.write(fd, text.encode())


def _fresh_unlock(fd):
    import msvcrt
    os.lseek(fd, 0, os.SEEK_SET)
    msvcrt.locking(fd, msvcrt.LK_UNLCK, 1)
    os.close(fd)


@contextlib.contextmanager
def fresh_session(app="PBRApp", files=PBRAPP_SESSION_FILES):
    """Move the session files <app> saves on close (repo root) aside so it starts from its defaults, and put them
    back afterwards (what the app wrote in between is dropped). Raises RuntimeError when <app> already runs, since
    that instance would write its own files on close, and keeps the backup when <app> is still running at the end.
    The backup is in a new folder under Build/keep/ so a killed run loses nothing.
    Only one fresh_session per app runs in a work tree at a time (_fresh_lock): a second one raises RuntimeError
    before it touches the files, and so does every later one while a backup is left over."""
    import tempfile
    fd, lock = _fresh_lock(app)
    try:
        if app_pids(app):
            raise RuntimeError(f"{app} is running; close it first (it saves {', '.join(files)} on close)")
        backup = tempfile.mkdtemp(prefix=f"session_backup_{app}_", dir=os.path.dirname(lock))
        _fresh_lock_write(fd, backup)
        existed = {name for name in files if os.path.isfile(os.path.join(REPO, name))}
        moved = []
        _fresh_apps.add(app)
        try:
            for name in sorted(existed):
                os.replace(os.path.join(REPO, name), os.path.join(backup, name))
                moved.append(name)
            yield
        finally:
            _fresh_apps.discard(app)
            deadline = time.time() + 30
            while app_pids(app) and time.time() < deadline:
                time.sleep(1.0)
            if app_pids(app):
                raise RuntimeError(f"{app} still runs; session files left in {backup}, put them back by hand after "
                                   f"it exits, then delete {lock}")
            for name in files:
                path = os.path.join(REPO, name)
                if name in moved:
                    os.replace(os.path.join(backup, name), path)
                elif name not in existed and os.path.isfile(path):
                    os.remove(path)  # written by the app during the run
            os.rmdir(backup)
            _fresh_lock_write(fd, "")
    finally:
        _fresh_unlock(fd)


def send_retry(pipe, cmd, retries=TIMEOUT_RETRIES):
    r = pipe.send(cmd)
    for attempt in range(1, retries + 1):
        if r != "ERR timeout":
            break
        print(f"-- {cmd}: ERR timeout, resend {attempt}/{retries}")
        r = pipe.send(cmd)
    return r


def wait_ready(pipe, cmd, seconds, streak_needed=READY_STREAK):
    """Send cmd until it answers OK streak_needed times in a row; returns (ready, last reply)."""
    deadline = time.time() + seconds
    reply = ""
    streak = 0
    while time.time() < deadline and streak < streak_needed:
        reply = pipe.send(cmd)
        streak = streak + 1 if reply.startswith("OK") else 0
        if streak == 0:
            time.sleep(2.0)
    return streak >= streak_needed, reply


class Reporter:
    """One OK / NG line per check; finish() prints PASS / FAIL and returns the exit code."""

    def __init__(self):
        self.ok = True

    def report(self, name, passed, detail=""):
        passed = bool(passed)
        self.ok &= passed
        print(f"{'OK' if passed else 'NG'} {name}" + (f" ({detail})" if detail and not passed else ""))
        return passed

    def finish(self):
        print("PASS" if self.ok else "FAIL")
        return 0 if self.ok else 1


def check(pipe, rep, cmd, name, predicate):
    """send_retry(cmd), judge the reply with predicate (TypeError / IndexError = NG), return the reply."""
    r = send_retry(pipe, cmd)
    try:
        passed = bool(predicate(r))
    except (TypeError, IndexError):
        passed = False
    rep.report(f"{cmd} -> {name}", passed, f"got: {r[:400]}")
    return r


def wait_gi_baked(pipe, rep, timeout_s=120, done=None, label="baked=1"):
    """Poll render.gibake until done(reply) (default: baked=1) and report it. A fresh session has no GI probe cache,
    so the lighting changes when the bake ends (2026-12-08: 200850 px between settled shots). Returns True when baked."""
    done = done or (lambda r: field(r, "baked") == "1")
    deadline = time.time() + timeout_s
    reply = send_retry(pipe, "render.gibake")
    while not done(reply) and time.time() < deadline:
        time.sleep(1.0)
        reply = send_retry(pipe, "render.gibake")
    return rep.report(f"GI bake finished within {timeout_s} s (render.gibake {label})", done(reply), reply)


def wait_probe_captured(pipe, seconds=20, interval=0.3):
    """Poll render.probe status until one probe is captured and nothing is queued or capturing.
    Returns (done, last reply)."""
    deadline = time.time() + seconds
    reply = ""
    while time.time() < deadline:
        reply = send_retry(pipe, "render.probe status")
        s = parse_status(reply)
        if s.get("captured") == "1" and s.get("pending") == "0" and s.get("capturing") == "0":
            return True, reply
        time.sleep(interval)
    return False, reply


def log_size(path):
    return os.path.getsize(path) if os.path.exists(path) else 0


def log_since(path, offset):
    """Text of path written after offset (from 0 when the app truncated the log at start).

    The app recreates <exe>.log at every launch, so pass 0 (not a size taken before the launch) to read this run;
    a size taken before the launch skips that many bytes of the new log. Use log_size() only mid-run.
    """
    if not os.path.exists(path):
        return ""
    with open(path, "rb") as f:
        size = os.path.getsize(path)
        f.seek(offset if offset <= size else 0)
        return f.read().decode("utf-8", "replace")


def wait_log(path, pattern, seconds, offset=0):
    """Poll path (from offset) once a second until the regex pattern matches; returns the re.Match or None.
    E.g. r"\\[ClusterBuild\\] ready:": the cluster build runs over several frames after render.meshshader 1."""
    deadline = time.monotonic() + seconds
    while True:
        match = re.search(pattern, log_since(path, offset))
        if match or time.monotonic() >= deadline:
            return match
        time.sleep(1.0)


def wait_file(path, seconds=20):
    """True once path exists and is non-empty (scene.save may answer ERR timeout and still write later)."""
    deadline = time.time() + seconds
    while time.time() < deadline:
        if os.path.exists(path) and os.path.getsize(path) > 0:
            return True
        time.sleep(0.5)
    return False


def screenshot(pipe, path, timeout=15):
    """debug.screenshot path, then poll debug.screenshot.status until the file exists; returns the last reply."""
    status = pipe.send(f"debug.screenshot {path}")
    deadline = time.time() + timeout
    while time.time() < deadline and not os.path.exists(path):
        time.sleep(0.2)
        status = send_retry(pipe, "debug.screenshot.status")
        if status.startswith("ERR"):
            break
    return status


def capture(pipe, path, timeout=15, command="debug.screenshot"):
    """Strict screenshot: removes path, waits until debug.screenshot.status is no longer PENDING and raises on
    ERR / still PENDING / no file (screenshot() stops as soon as the file exists, maybe half written).
    command="debug.dumptarget gbuffer.normal" dumps a render target the same way."""
    if os.path.exists(path):
        os.remove(path)
    r = send_retry(pipe, f"{command} {path}")
    if not r.startswith("OK"):
        raise RuntimeError(f"{command} -> {r}")
    deadline = time.time() + timeout
    status = "PENDING"
    while time.time() < deadline and status == "PENDING":
        time.sleep(0.1)
        status = send_retry(pipe, "debug.screenshot.status")
    if status.startswith("ERR") or status == "PENDING" or not os.path.exists(path):
        raise RuntimeError(f"screenshot {os.path.basename(path)}: {status}")
    return path


MEAN_LUMA_PS = r"""
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System; using System.Drawing; using System.Drawing.Imaging; using System.Runtime.InteropServices;
public static class Luma {
  public static double Mean(string path, double[] f) {
    using (var bmp = new Bitmap(path)) {
      var r = new Rectangle(0, 0, bmp.Width, bmp.Height);
      var d = bmp.LockBits(r, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
      var buf = new byte[d.Stride * d.Height]; Marshal.Copy(d.Scan0, buf, 0, buf.Length); bmp.UnlockBits(d);
      double sum = 0; long n = 0;
      int x0 = (int)(f[0] * d.Width), y0 = (int)(f[1] * d.Height), x1 = (int)(f[2] * d.Width), y1 = (int)(f[3] * d.Height);
      for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) {
        int i = y * d.Stride + x * 4;
        sum += 0.2126 * buf[i + 2] + 0.7152 * buf[i + 1] + 0.0722 * buf[i]; ++n;
      }
      return sum / n;
    }
  }
}
'@
$f = [double[]]($args[0] -split ',')
foreach ($p in $args[1..($args.Count - 1)]) { '{0:F3}' -f [Luma]::Mean($p, $f) }
"""


def mean_luma(paths, work_dir, rect=(0.0, 0.0, 1.0, 1.0)):
    """Mean sRGB luma (0..255) of each PNG over rect (x0, y0, x1, y1 as fractions of the image);
    the helper script is written to work_dir/mean_luma.ps1."""
    if not (0.0 <= rect[0] < rect[2] <= 1.0 and 0.0 <= rect[1] < rect[3] <= 1.0):
        raise ValueError(f"mean_luma rect out of range: {rect}")
    script = os.path.join(work_dir, "mean_luma.ps1")
    with open(script, "w", encoding="utf-8") as f:
        f.write(MEAN_LUMA_PS)
    r = subprocess.run(POWERSHELL + [script, ",".join(str(v) for v in rect)] + list(paths),
                       capture_output=True, text=True)
    values = [float(v) for v in r.stdout.split()]
    if len(values) != len(paths):
        raise RuntimeError("mean luma failed: " + (r.stdout + r.stderr).strip()[:300])
    return values


def imgdiff(a, b, rows=None, cols=None):
    """Run imgdiff.ps1 (optionally on rows / cols [from, to)); returns (changed>8 percent or None, changedPx or None,
    raw output)."""
    cmd = POWERSHELL + [IMGDIFF, "-A", a, "-B", b]
    if rows:
        cmd += ["-RowFrom", str(rows[0]), "-RowTo", str(rows[1])]
    if cols:
        cmd += ["-ColFrom", str(cols[0]), "-ColTo", str(cols[1])]
    out = subprocess.run(cmd, capture_output=True, text=True).stdout
    m = re.search(r"changed>8=([\d.]+)\s*%", out)
    px = re.search(r"changedPx=(\d+)", out)
    return (float(m.group(1)) if m else None), (int(px.group(1)) if px else None), out


def field(reply, key):
    m = re.search(r"(?:^|\s)" + re.escape(key) + r"=(\S+)", reply)
    return m.group(1) if m else ""


def vec(reply, key):
    try:
        return [float(v) for v in field(reply, key).split(",")]
    except ValueError:
        return None


def num(reply, key):
    try:
        return float(field(reply, key))
    except ValueError:
        return None


def parse_status(reply):
    return dict(re.findall(r"(\w+)=(\S+)", reply))


def settled_reply(send, cmd, stable=3.0, timeout=60):
    """Send cmd every 0.5 s until the reply has not changed for `stable` seconds (e.g. `render.passes list`, which
    grows while boot tasks insert passes); returns (last reply, settled before the timeout)."""
    last, stable_since, deadline = "", time.time(), time.time() + timeout
    while time.time() < deadline:
        reply = send(cmd)
        if reply != last:
            last, stable_since = reply, time.time()
        elif time.time() - stable_since >= stable:
            return last, True
        time.sleep(0.5)
    return last, False


KNOWN_D3D12_IDS = {"1328", "745", "820", "821", "527"}  # harmless debug-layer ids (AGENTS.md)


def d3d12_lines(log_text):
    """[D3D12] debug-layer lines of an exe.log text: (all lines, sorted ids, lines that are not a KNOWN_D3D12_IDS id
    at sev=2 (warning); the "cap reached" lines carry no sev and count as known)."""
    lines = [l for l in log_text.splitlines() if l.startswith("[D3D12] id=")]

    def parse(line):
        m = re.match(r"\[D3D12\] id=(-?\d+)(?: sev=(\d+))?", line)
        return (m.group(1), m.group(2)) if m else ("?", None)
    ids = sorted({parse(l)[0] for l in lines})
    unknown = [l for l in lines if parse(l)[0] not in KNOWN_D3D12_IDS or parse(l)[1] not in (None, "2")]
    return lines, ids, unknown


def drop_swrt_527(unknown):
    """Drop the open SWRT reflection barrier error (id=527 sev=1, Before state PIXEL_SHADER_RESOURCE; task
    20261202-swrt-reflection-barrier-527) from d3d12_lines' unknown list, printing a "known open issue" line.
    For scenarios that keep PBRApp's saved settings, which can have SWRT reflections on."""
    swrt_527 = [l for l in unknown if l.startswith("[D3D12] id=527 sev=1")
                and "Before state (0x80: D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE)" in l]
    if swrt_527:
        print(f"-- known open issue: {len(swrt_527)} x id=527 sev=1 (task 20261202-swrt-reflection-barrier-527)")
    return [l for l in unknown if l not in swrt_527]
