"""Checks that the project MCP config registers NVIDIA's CUDA MCP Server (nvidia-cuda-docs).

Run: python .claude/scenarios/mcp-config-cuda-docs.py
Expect: every line OK and exit code 0. Also runs `claude mcp get nvidia-cuda-docs` when the
claude CLI is on PATH (skipped otherwise). Sign-in to the NVIDIA account is not checked here.
"""
import json
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
URL = "https://api.copilot.nsight.ngc.nvidia.com/mcp/cuda-docs"
failed = False


def check(name, ok, expected="", actual=""):
    global failed
    print(f"{'OK' if ok else 'NG'} {name}" + ("" if ok else f" (expected {expected!r}, actual {actual!r})"))
    failed |= not ok


config = json.loads((ROOT / ".mcp.json").read_text(encoding="utf-8"))
server = config.get("mcpServers", {}).get("nvidia-cuda-docs", {})
check(".mcp.json has nvidia-cuda-docs", bool(server), "entry", server)
check("transport is http", server.get("type") == "http", "http", server.get("type"))
check("url matches NVIDIA docs", server.get("url") == URL, URL, server.get("url"))

claude = shutil.which("claude")
if claude:
    out = subprocess.run([claude, "mcp", "get", "nvidia-cuda-docs"], cwd=ROOT,
                         capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=60)
    text = out.stdout + out.stderr
    check("claude mcp get sees the server", URL in text, URL, text.strip()[:200])
else:
    print("SKIP claude CLI not on PATH")

sys.exit(1 if failed else 0)
