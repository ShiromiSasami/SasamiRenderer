"""Scenario: the working-tree commits of task 20261210-commit-working-tree are on origin/main and PBRApp builds.

Checks:
  - origin/main (local remote-tracking ref, no fetch) contains the five commits split with jj, by subject.
  - no blob above 100 MB between 5a61099 (HEAD before the task) and origin/main (GitHub rejects those).
  - with --build: build-app.ps1 -App PBRApp builds Debug and Release (exit 0, no "error XXX" line in the log).

  python -I .claude/scenarios/commit-working-tree-pushed.py [--build]

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

BASE = "5a61099"
SUBJECTS = [
    "Move to inline namespaces, RHI PSOs, Agility 1.620 and DXC 1.9",
    "Add an Android Gradle project that builds Sasami.Common",
    "Update feature notes, AGENTS.md and README for the new work",
    "Update check scenarios and the review map",
    "Update task notes",
]
GITHUB_LIMIT = 100 * 1024 * 1024


def git(*args, stdin=None):
    """(exit code, stdout) of a git command in the repo."""
    r = subprocess.run(["git", *args], cwd=lib.REPO, input=stdin, capture_output=True, text=True, errors="replace")
    return r.returncode, r.stdout


def main():
    rep = lib.Reporter()
    code, out = git("log", "--format=%s", f"{BASE}..origin/main")
    rep.report("git log origin/main succeeds", code == 0, f"exit={code}")
    subjects = out.splitlines()
    for s in SUBJECTS:
        rep.report(f"origin/main has '{s}'", s in subjects)

    code, objects = git("rev-list", "--objects", f"{BASE}..origin/main")
    code2, sizes = git("cat-file", "--batch-check=%(objecttype) %(objectsize) %(rest)", stdin=objects)
    big = [l for l in sizes.splitlines() if l.startswith("blob ") and int(l.split()[1]) > GITHUB_LIMIT]
    rep.report("no blob over 100 MB in the pushed range", code == 0 and code2 == 0 and objects and not big,
               f"rev-list exit={code} cat-file exit={code2} big={big[:3]}")

    if "--build" in sys.argv:
        # The build uses the working tree, so it only stands for origin/main when the build inputs match it.
        # --numstat: files that differ only in CR still get listed by --name-only, with 0 0 here.
        code, numstat = git("diff", "--ignore-cr-at-eol", "--numstat", "origin/main", "--",
                            "Source", "Shaders", "Sample", "Libraries", "*.vcxproj", "*.vcxproj.filters", "*.sln",
                            ":(exclude)*.ps1", ":(exclude)*.py")
        changed = [l.split("\t")[-1] for l in numstat.splitlines() if not l.startswith("0\t0\t")]
        rep.report("build inputs in the working tree match origin/main", code == 0 and not changed,
                   f"exit={code} changed={changed[:5]}")
        for config in ("Debug", "Release"):
            r, errors, exists = lib.build_app("PBRApp", config)
            rep.report(f"PBRApp {config} builds", r.returncode == 0 and exists and not errors,
                       f"exit={r.returncode} errors={errors[:3]}")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
