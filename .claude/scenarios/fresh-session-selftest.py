"""Self-check of sasami_lib.fresh_session without starting an app (uses dummy file names at the repo root).

What it checks:
  - inside the with-block the existing file is moved away, and it comes back unchanged afterwards
  - a file the "app" writes during the block that did not exist before is removed afterwards
  - an exception inside the block still restores the file and leaves no Build/keep/session_backup_* folder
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
    finally:
        for name in FILES:
            if os.path.isfile(path(name)):
                os.remove(path(name))
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
