"""Scenario for task 20261201-vulkan-utils-duplicate (unused VulkanGraphicsDevice_Utils.h removed).

Checks (no build, no launch; a few seconds):
  1. Source/Renderer/Backends/Vulkan/VulkanGraphicsDevice_Utils.h no longer exists.
  2. VulkanGraphicsDeviceUtils.h still exists.
  3. No file under Source/ or Sample/, and no *.vcxproj / *.vcxproj.filters at the repo root, names
     "VulkanGraphicsDevice_Utils".
Build and validation are judged by the existing scenarios (see the task's 動作確認).

Usage:
  python -I .claude/scenarios/20261201-vulkan-utils-duplicate.py
Exit code 0 when every step is OK.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

VULKAN = os.path.join(lib.REPO, "Source", "Renderer", "Backends", "Vulkan")
NAME = "VulkanGraphicsDevice_Utils"
rep = lib.Reporter()


def referencing_files():
    paths = [os.path.join(lib.REPO, n) for n in os.listdir(lib.REPO) if n.endswith((".vcxproj", ".vcxproj.filters"))]
    for top in ("Source", "Sample"):
        for root, _, files in os.walk(os.path.join(lib.REPO, top)):
            paths += [os.path.join(root, n) for n in files if n.endswith((".h", ".cpp", ".hlsl", ".hlsli"))]
    hits = []
    for p in paths:
        with open(p, encoding="utf-8", errors="replace") as f:
            if NAME in f.read():
                hits.append(os.path.relpath(p, lib.REPO))
    return hits


rep.report(NAME + ".h removed", not os.path.exists(os.path.join(VULKAN, NAME + ".h")), "file still exists")
rep.report("VulkanGraphicsDeviceUtils.h kept", os.path.exists(os.path.join(VULKAN, "VulkanGraphicsDeviceUtils.h")),
           "file missing")
hits = referencing_files()
rep.report("no references to " + NAME, not hits, "expected none, found " + ", ".join(hits[:5]))
sys.exit(rep.finish())
