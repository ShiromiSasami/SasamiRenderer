"""Self-check of sasami_lib.fresh_session and keep_session / restore_session without starting an app (uses dummy
file names at the repo root).

What it checks:
  - inside the with-block the existing file is moved away, and it comes back unchanged afterwards
  - a file the "app" writes during the block that did not exist before is removed afterwards
  - an exception inside the block still restores the file, leaves no Build/keep/session_backup_* folder and leaves
    the lock file Build/keep/session_lock_<app> empty
  - a second fresh_session (nested, and while a child process is inside one) raises RuntimeError before touching
    the files; after the child is killed with the files moved away the next one still raises (the lock file names
    the backup folder), and once they are put back by hand the lock is free again
  - keep_session does nothing inside fresh_session; after it, an ini the "app" rewrote comes back from
    restore_session (and from the final one atexit runs, which also removes the backup folder)
Run:      python -I .claude/scenarios/fresh-session-selftest.py
Expected: one OK / NG line per check, last line PASS, exit code 0 (a few seconds: tasklist per check, one child python).
"""
import glob
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib

APP = "NoSuchApp_freshsession"
FILES = (f"{APP}.kept", f"{APP}.new")
KEEP_APP = "NoSuchApp_keepsession"
KEEP_FILES = (f"{KEEP_APP}.settings.ini", f"{KEEP_APP}.new")


def path(name):
    return os.path.join(lib.REPO, name)


def main():
    rep = lib.Reporter()
    backups = os.path.join(lib.REPO, "Build", "keep", f"session_backup_{APP}_*")
    lock = os.path.join(lib.REPO, "Build", "keep", f"session_lock_{APP}")
    with open(path(FILES[0]), "w") as f:
        f.write("user state")
    try:
        with lib.fresh_session(APP, FILES):
            rep.report("inside: existing file moved away", not os.path.exists(path(FILES[0])))
            for name in FILES:
                with open(path(name), "w") as f:
                    f.write("app state")
        with open(path(FILES[0])) as f:
            rep.report("after: existing file restored unchanged", f.read() == "user state")
        rep.report("after: file written during the run removed", not os.path.exists(path(FILES[1])))
        try:
            with lib.fresh_session(APP, FILES):
                raise ValueError("boom")
        except ValueError:
            pass
        rep.report("after exception: existing file restored", os.path.isfile(path(FILES[0])))
        rep.report("no backup folder left", not glob.glob(backups), str(glob.glob(backups)))
        with open(lock) as f:
            rep.report("lock file emptied (no backup recorded)", f.read() == "")
        check_concurrent(rep, lock)
        check_keep_session(rep)
    finally:
        for name in FILES + KEEP_FILES:
            if os.path.isfile(path(name)):
                os.remove(path(name))
    return rep.finish()


def refused(rep, name, expect):
    """Enter fresh_session while another run has moved FILES[0] away; report that it raised RuntimeError containing
    expect and did not bring the file back (which the first run would later count as its own)."""
    try:
        with lib.fresh_session(APP, FILES):
            rep.report(f"{name}: refused", False, "entered the block")
    except RuntimeError as e:
        rep.report(f"{name}: RuntimeError before the block", expect in str(e), str(e))
    rep.report(f"{name}: files left alone", not os.path.exists(path(FILES[0])))


def check_concurrent(rep, lock):
    """A second fresh_session (nested in this process, then while another process is inside one) stops before
    touching the files; after that process is killed with the files moved away, the next one stops too until they
    are put back by hand, and then the lock is free again."""
    with lib.fresh_session(APP, FILES):
        with open(path(FILES[1]), "w") as f:
            f.write("app state")
        try:
            with lib.fresh_session(APP, FILES):
                rep.report("nested fresh_session: refused", False, "entered the block")
        except RuntimeError as e:
            rep.report("nested fresh_session: RuntimeError before the block", "another fresh_session" in str(e), str(e))
        rep.report("nested fresh_session: files left alone", os.path.isfile(path(FILES[1]))
                   and not os.path.exists(path(FILES[0])))
    with open(path(FILES[0])) as f:
        rep.report("after the first: existing file restored", f.read() == "user state")
    holder = subprocess.Popen(
        [sys.executable, "-I", "-c", "import sys; sys.path.insert(0, sys.argv[1]); import sasami_lib as lib; "
         "files = (sys.argv[2] + '.kept', sys.argv[2] + '.new')\n"
         "with lib.fresh_session(sys.argv[2], files):\n    print('inside', flush=True)\n    sys.stdin.read()",
         os.path.dirname(os.path.abspath(__file__)), APP],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    try:
        rep.report("other process inside fresh_session", holder.stdout.readline().strip() == "inside")
        refused(rep, "fresh_session while another process is inside", "another fresh_session")
    finally:
        holder.kill()
        holder.wait()
    refused(rep, "after it was killed with the files moved away", "left the session files")
    with open(lock) as f:
        backup = f.read().strip()
    os.replace(os.path.join(backup, FILES[0]), path(FILES[0]))  # what the user does by hand
    os.rmdir(backup)
    os.remove(lock)
    with lib.fresh_session(APP, FILES):
        rep.report("after putting them back: lock free again", not os.path.exists(path(FILES[0])))
    with open(path(FILES[0])) as f:
        rep.report("after putting them back: existing file restored", f.read() == "user state")


def check_keep_session(rep):
    """keep_session (what run_wsl / launch call): a setting the scenario changed is put back, a new file removed."""
    backups = os.path.join(lib.REPO, "Build", "keep", f"session_backup_{KEEP_APP}_*")
    lib.SESSION_FILES[KEEP_APP] = KEEP_FILES
    with open(path(KEEP_FILES[0]), "w") as f:
        f.write("autoExposure = 1")
    with lib.fresh_session(KEEP_APP, KEEP_FILES):
        lib.keep_session(KEEP_APP)
        rep.report("keep_session: skipped inside fresh_session", KEEP_APP not in lib._kept_sessions)
    lib.keep_session(KEEP_APP)
    for name in KEEP_FILES:
        with open(path(name), "w") as f:
            f.write("autoExposure = 0")  # the "app" saved what the scenario set
    lib.restore_session(KEEP_APP)
    with open(path(KEEP_FILES[0])) as f:
        rep.report("restore_session: ini back to the saved state", f.read() == "autoExposure = 1")
    rep.report("restore_session: file the app created removed", not os.path.exists(path(KEEP_FILES[1])))
    rep.report("restore_session: backup kept until the end", len(glob.glob(backups)) == 1, str(glob.glob(backups)))
    with open(path(KEEP_FILES[0]), "w") as f:
        f.write("autoExposure = 0")
    lib.restore_session(KEEP_APP, final=True)  # what atexit runs
    with open(path(KEEP_FILES[0])) as f:
        rep.report("restore_session final: ini back to the saved state", f.read() == "autoExposure = 1")
    rep.report("restore_session final: backup folder removed", not glob.glob(backups), str(glob.glob(backups)))
    # An app already running (here: this python.exe) would save over the restore, so nothing is kept for it.
    lib.SESSION_FILES["python"] = KEEP_FILES
    lib.keep_session("python")
    rep.report("keep_session: nothing kept while the app already runs", lib._kept_sessions.get("python") is None)
    del lib.SESSION_FILES["python"], lib._kept_sessions["python"]


if __name__ == "__main__":
    sys.exit(main())
