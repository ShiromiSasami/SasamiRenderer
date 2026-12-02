"""Checks that the project MCP config registers NVIDIA's CUDA MCP Server (nvidia-cuda-docs).

Run: python .claude/scenarios/mcp-config-cuda-docs.py
Expect: every line OK, then PASS and exit code 0. Also runs `claude mcp get nvidia-cuda-docs` when the
claude CLI is on PATH (skipped otherwise) and checks it resolves to the project scope. Sign-in to the
NVIDIA account is not checked here.
"""
import json
import os
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib

URL = "https://api.copilot.nsight.ngc.nvidia.com/mcp/cuda-docs"
rep = lib.Reporter()

with open(os.path.join(lib.REPO, ".mcp.json"), encoding="utf-8") as f:
    config = json.load(f)
server = (config.get("mcpServers") or {}).get("nvidia-cuda-docs")
if not isinstance(server, dict):
    server = {}
rep.report(".mcp.json has nvidia-cuda-docs", server, "expected an object entry")
rep.report("transport is http", server.get("type") == "http", f"expected 'http', got {server.get('type')!r}")
rep.report("url matches NVIDIA docs", server.get("url") == URL, f"expected {URL!r}, got {server.get('url')!r}")

claude = shutil.which("claude")
if claude:
    out = subprocess.run([claude, "mcp", "get", "nvidia-cuda-docs"], cwd=lib.REPO,
                         capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=60)
    text = out.stdout + out.stderr
    rep.report("claude mcp get exits 0", out.returncode == 0, f"exit {out.returncode}: {text.strip()[:200]}")
    rep.report("claude mcp get resolves the project scope", "Scope: Project config" in text and URL in text,
               f"expected 'Scope: Project config' and {URL!r}, got {text.strip()[:200]!r}")
else:
    print("SKIP claude CLI not on PATH")

sys.exit(rep.finish())
