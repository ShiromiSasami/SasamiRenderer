"""Self-check of sasami_lib.fresh_session and keep_session / restore_session without starting an app (uses dummy
file names at the repo root).

What it checks:
  - inside the with-block the existing file is moved away, and it comes back unchanged afterwards
  - a file the "app" writes during the block that did not exist before is removed afterwards
  - an exception inside the block still restores the file and leaves no Build/keep/session_backup_* folder
  - keep_session does nothing inside fresh_session; after it, an ini the "app" rewrote comes back from
    restore_session (and from the final one atexit runs, which also removes the backup folder)
Run:      python -I .claude/scenarios/fresh-session-selftest.py
Expected: one OK / NG line per check, last line PASS, exit code 0 (well under a second).
"""
import glob
import os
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
        check_keep_session(rep)
    finally:
        for name in FILES + KEEP_FILES:
            if os.path.isfile(path(name)):
                os.remove(path(name))
    return rep.finish()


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
