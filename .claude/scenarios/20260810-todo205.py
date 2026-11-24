"""Scenario for task 20260810-todo205 (heightfield water CFL substepping).

Static checks that FluidHeightfieldSim plans substeps and writes one CB slot per substep,
then a CPU replica of FluidHeightfield_CS's wave update (symplectic Euler, clamped edges)
driven by the same PlanSubsteps rule:
  - the old single step diverges at c=20, dt=1/60 and the substepped run stays bounded,
  - c=4 with a 0.1 s hitch stays bounded,
  - damping per 1/60 s gives the same decay after 1 s at 50 and 100 fps.
Prints one OK/NG line per step and exits 0 only when every step passes. No input, no app launch.
"""
import math
import os
import re
import shutil
import sys
import tempfile

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
HEADER = os.path.join(REPO, "Source", "Renderer", "Fluid", "FluidHeightfieldSim.h")
SOURCE = os.path.join(REPO, "Source", "Renderer", "Fluid", "FluidHeightfieldSim.cpp")

MAX_COURANT = 0.5
MAX_SUBSTEPS = 16
DAMPING_REFERENCE_RATE = 60.0

results = []


def report(name, ok, detail=""):
    results.append(ok)
    print(f"{'OK' if ok else 'NG'} {name}" + (f" ({detail})" if detail else ""))


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


def plan_substeps(dt, speed, cell, damping):
    # Same rule as FluidHeightfieldSim::PlanSubsteps.
    dt = max(dt, 0.0)
    speed = max(speed, 0.0)
    max_sub = MAX_COURANT * cell / speed if speed > 0 and cell > 0 else dt
    count = 1
    if dt > 0 and max_sub > 0 and dt > max_sub:
        needed = math.ceil(dt / max_sub)
        count = MAX_SUBSTEPS if needed >= MAX_SUBSTEPS else max(1, int(needed))
    sub = dt / count
    if sub > max_sub:
        sub = max_sub
    step_damping = min(max(damping, 0.0), 1.0) ** (sub * DAMPING_REFERENCE_RATE)
    return count, sub, step_damping


N = 49
CELL = 0.25


def splash_grid():
    h = [[0.0] * N for _ in range(N)]
    c = N // 2
    for z in range(N):
        for x in range(N):
            d = math.hypot((x - c) * CELL, (z - c) * CELL)
            if d < 1.0:
                h[z][x] = 2.0 * (1.0 - d)
    return h, [[0.0] * N for _ in range(N)]


def wave_step(h, v, speed, dt, damping):
    inv = 1.0 / (CELL * CELL)
    nh = [[0.0] * N for _ in range(N)]
    nv = [[0.0] * N for _ in range(N)]
    for z in range(N):
        zu = max(z - 1, 0)
        zd = min(z + 1, N - 1)
        row, ru, rd = h[z], h[zu], h[zd]
        for x in range(N):
            xl = max(x - 1, 0)
            xr = min(x + 1, N - 1)
            lap = row[xl] + row[xr] + ru[x] + rd[x] - 4.0 * row[x]
            vel = (v[z][x] + speed * speed * lap * inv * dt) * damping
            nv[z][x] = vel
            nh[z][x] = row[x] + vel * dt
    return nh, nv


def max_abs(h):
    return max(abs(a) for r in h for a in r)


def run(speed, frame_dt, frames, damping, substep):
    h, v = splash_grid()
    for _ in range(frames):
        if substep:
            count, sub, sd = plan_substeps(frame_dt, speed, CELL, damping)
        else:
            count, sub, sd = 1, frame_dt, damping
        for _ in range(count):
            h, v = wave_step(h, v, speed, sub, sd)
        m = max_abs(h)
        if not math.isfinite(m) or m > 1e3:
            return float("inf")
    return max_abs(h)


def main():
    tmp_root = os.path.join(REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="todo205_", dir=tmp_root)
    try:
        return run_checks(tmp)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def run_checks(tmp):
    hdr = read(HEADER)
    src = read(SOURCE)

    report("header declares PlanSubsteps / MAX_COURANT 0.5 / MAX_SUBSTEPS",
           "PlanSubsteps" in hdr and re.search(r"MAX_COURANT\s*=\s*0\.5f", hdr) is not None
           and "MAX_SUBSTEPS" in hdr and "DAMPING_REFERENCE_RATE" in hdr)
    report("CB buffer sized for one slot per substep",
           re.search(r"kCbSize\s*=.*CB_SLOT_SIZE.*MAX_SUBSTEPS", src) is not None)
    report("Update loops over plan.count with per-substep CB slots",
           re.search(r"for\s*\(uint32_t step = 0; step < plan\.count", src) is not None
           and "step) * CB_SLOT_SIZE" in src
           and "FillUpdateCB(plan.subDt, plan.stepDamping, first, cb)" in src)

    count, sub, _ = plan_substeps(1.0 / 60.0, 20.0, CELL, 0.995)
    courant = 20.0 * sub / CELL
    report("plan c=20 dt=1/60 keeps Courant <= 0.5", courant <= MAX_COURANT + 1e-6,
           f"count={count} courant={courant:.3f}")
    count, sub, _ = plan_substeps(5.0, 20.0, CELL, 0.995)
    report("plan caps a 5 s hitch at MAX_SUBSTEPS", count == MAX_SUBSTEPS and 20.0 * sub / CELL <= 0.5 + 1e-6,
           f"count={count} simulated={count * sub:.3f}s")
    count, _, sd = plan_substeps(1.0 / 60.0, 4.0, CELL, 0.995)
    report("default c=4 at 60 fps is one step with damping 0.995", count == 1 and abs(sd - 0.995) < 1e-9,
           f"count={count} stepDamping={sd:.6f}")

    old = run(20.0, 1.0 / 60.0, 60, 0.995, substep=False)
    new = run(20.0, 1.0 / 60.0, 60, 0.995, substep=True)
    report("c=20 dt=1/60: old single step diverges", math.isinf(old), f"max={old}")
    report("c=20 dt=1/60: substepped stays bounded", math.isfinite(new) and new <= 2.0, f"max={new:.4f}")

    hitch = run(4.0, 0.1, 30, 0.995, substep=True)
    report("c=4 dt=0.1 hitch: substepped stays bounded", math.isfinite(hitch) and hitch <= 2.0,
           f"max={hitch:.4f}")

    # Damping alone (no wave term): amplitude kept after 1 s should not depend on fps.
    kept = {}
    for fps in (50, 100):
        count, sub, sd = plan_substeps(1.0 / fps, 4.0, CELL, 0.995)
        kept[fps] = sd ** (count * fps)
    report("damping decay after 1 s equal at 50 and 100 fps", abs(kept[50] - kept[100]) < 1e-6,
           f"50fps={kept[50]:.4f} 100fps={kept[100]:.4f} (old per-step: 0.78 / 0.61)")

    with open(os.path.join(tmp, "result.txt"), "w", encoding="utf-8") as f:
        f.write("pass\n" if all(results) else "fail\n")

    ok = all(results)
    print(("PASS" if ok else "FAIL") + f" {sum(results)}/{len(results)}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
