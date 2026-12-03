"""Scenario for the async-compute stage-2 groundwork (task 20260828-todo169).

What it checks:
  - source: RenderGraph has PrepareComputePassResources and calls it in the level loop; the old "cross-queue
    transitions are NOT implemented" note is gone; the graphics-node rotation retargets the shared encoder
    (no extraGraphicsEncoders); no frame closure captures the graphics cmdList by value,
  - build: PBRApp Debug and Release build with no "error XXnnnn" lines (skipped with --no-build),
  - runtime: PBRApp Debug (D3D12 debug layer) starts headless, answers the debug pipe for a few seconds, leaves no
    [D3D12] line outside the known harmless ids, and its exe.log gets an [Exit] line after close-app.ps1.
No pass prefers the compute queue yet, so the runtime part only proves the graphics path is unchanged.

  python -I .claude/scenarios/async-compute-handoff.py [--no-build]

Prints one OK / NG line per check; exit code 0 when all pass (a few minutes with the builds).
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

APP = "PBRApp"
RUN_SECONDS = 5.0


def read(rel):
    with open(os.path.join(lib.REPO, rel), encoding="utf-8", errors="replace") as f:
        return f.read()


def check_sources(rep):
    graph = read("Source/Renderer/RenderGraph/RenderGraph.cpp")
    rep.report("RenderGraph defines PrepareComputePassResources",
               "bool RenderGraph::PrepareComputePassResources(const PassNode& pass)" in graph)
    rep.report("the level loop calls PrepareComputePassResources",
               "pass.preferCompute && !PrepareComputePassResources(pass)" in graph)
    rep.report("the 'transitions are NOT implemented' note is gone", "are NOT implemented anywhere" not in graph)

    services = read("Source/Renderer/Runtime/RendererPassServices.cpp")
    context = read("Source/Renderer/Runtime/FrameRenderContext.h")
    rep.report("rotation retargets the shared graphics encoder",
               "graphicsCommandEncoder.Retarget(slot.cmdList);" in services)
    rep.report("extraGraphicsEncoders is gone",
               "extraGraphicsEncoders" not in services and "extraGraphicsEncoders" not in context)

    callbacks = read("Source/Renderer/Runtime/RendererDrawCallbacks.cpp")
    by_value = [m.group(0) for text in (services, callbacks)
                for m in re.finditer(r"\[(?:[^\]\n]*,)?\s*cmdList\s*[,\]]", text)]
    rep.report("no closure captures cmdList by value", not by_value, "; ".join(by_value))

    encoder = read("Source/Renderer/Runtime/D3D12CommandListRhiEncoder.h")
    rep.report("the encoder holds a retargetable pointer",
               "CommandList* m_commandList;" in encoder and "void Retarget(CommandList& commandList)" in encoder)


def check_build(rep, config):
    r, errors, exists = lib.build_app(APP, config)
    rep.report(f"build {APP} {config} (exit 0, no error lines)", r.returncode == 0 and exists and not errors,
               f"rc={r.returncode} log={exists} " + " | ".join(errors[:5]))


def check_runtime(rep):
    pipe_name = f"SasamiRenderer.AsyncComputeHandoff.{os.getpid()}"
    started = set()
    pipe = None
    try:
        started = lib.launch(APP, "Debug", pipe_name)
        print(f"-- launched {APP} Debug pid={sorted(started)}")
        pipe = lib.Pipe(pipe_name, timeout=60)
        ready, reply = lib.wait_ready(pipe, "app.ui hide", 240)
        if rep.report("pipe ready", ready, f"last reply: {reply}"):
            time.sleep(RUN_SECONDS)
            r = lib.send_retry(pipe, "app.ui hide")
            rep.report(f"still answering after {RUN_SECONDS:.0f} s", r.startswith("OK"), r)
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        rep.report("runtime ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        for pid in sorted(started):  # only what this run started, not another PBRApp Debug already open
            r = lib.close_pid(pid, 30)
            print(f"-- {r.stdout.strip() or r.stderr.strip()}")
            rep.report(f"PBRApp Debug pid={pid}: closed through WM_CLOSE (not forced)",
                       r.returncode == 0 and "method=wm_close" in r.stdout, f"exit={r.returncode}")
        rep.report("PBRApp Debug: no started process left", not (started & lib.app_pids(APP)))

    text = lib.log_since(lib.exe_log_path(APP, "Debug"), 0)
    lines, ids, unknown = lib.d3d12_lines(text)
    rep.report("no [D3D12] line outside the known ids", not unknown, f"ids={ids} first: {unknown[:3]}")
    rep.report("exe.log has an [Exit] line", "[Exit]" in text)


def main():
    rep = lib.Reporter()
    check_sources(rep)
    if "--no-build" not in sys.argv:
        for config in ("Debug", "Release"):
            check_build(rep, config)
    check_runtime(rep)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
