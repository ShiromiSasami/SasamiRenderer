"""Scenario for `cinema.motion` (task 20261024-todo010, text-to-motion stage C): a Kimodo SOMA77 BVH retargeted onto
the VRoid avatar in CinemaApp and skinned on the CPU every frame.

The scenario writes its own small BVH (SOMA joint names, cm, right-handed, faces +Z; frame 0 T-pose, frame 1 both
arms lowered 90 degrees, frame 2 T-pose) into a temporary folder under Build/tmp, so it does not depend on Kimodo.

Checks (CinemaApp is launched headless; nothing is built):
  - cinema.motion selftest -> OK (synthetic arm: rest, lowered arm, root motion / in place, no hips rejected)
  - load of a missing file -> ERR
  - load <synthetic> at=19.6,-5.0 yaw=30 -> OK mapped=22 frames=3; the exe.log has "CinemaMotionActor: loaded"
  - status settles at found=65/65 dup=0 (every primitive's vertices are written through the dynamic path)
  - time 0: hips over at= (root=0), left hand > 0.4 m to the avatar's left (yaw included), feet near the sand
  - time 0.5 (arms down): left hand < 0.3 m to the side; the screenshot differs from time 0
  - cinema.character on -> ERR while the motion is shown; cinema.motion off -> shown=0
  - --bvh <file>: also loads a real Kimodo BVH (mapped>=50), plays it for a few seconds and prints the status

  python -I .claude/scenarios/cinema-motion-retarget.py [--config Release|Debug] [--bvh Build/tmp/kimodo/ex01.bvh]
                                                        [--keep <dir>]

Prints one OK / NG line per check; exit code 0 when all pass. The temporary folder is removed at the end; --keep
copies the screenshots to <dir> first.
"""
import argparse
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

AT = (19.6, -5.0)
YAW_DEG = 30.0

# name, parent, offset (cm). Hips' offset is replaced by its position channels.
JOINTS = [
    ("Hips", None, (0, 95, 0)),
    ("Spine1", "Hips", (0, 10, 0)), ("Spine2", "Spine1", (0, 10, 0)), ("Chest", "Spine2", (0, 10, 0)),
    ("Neck1", "Chest", (0, 15, 0)), ("Head", "Neck1", (0, 10, 0)),
]
for side, sx in (("Left", 1), ("Right", -1)):
    JOINTS += [
        (f"{side}Shoulder", "Chest", (5 * sx, 10, 0)), (f"{side}Arm", f"{side}Shoulder", (12 * sx, 0, 0)),
        (f"{side}ForeArm", f"{side}Arm", (25 * sx, 0, 0)), (f"{side}Hand", f"{side}ForeArm", (25 * sx, 0, 0)),
        (f"{side}Leg", "Hips", (9 * sx, -5, 0)), (f"{side}Shin", f"{side}Leg", (0, -42, 0)),
        (f"{side}Foot", f"{side}Shin", (0, -42, 0)), (f"{side}ToeBase", f"{side}Foot", (0, -6, 12)),
    ]
MAPPED = 22   # 6 centre joints + 2 x 8 limb joints, all with a VRoid partner


def write_bvh(path):
    children = {name: [c for c, p, _ in JOINTS if p == name] for name, _, _ in JOINTS}
    offsets = {name: off for name, _, off in JOINTS}
    lines, order = [], []

    def joint(name, depth):
        pad = "  " * depth
        lines.append(f"{pad}{'ROOT' if depth == 0 else 'JOINT'} {name}")
        lines.append(pad + "{")
        lines.append(f"{pad}  OFFSET {' '.join(str(v) for v in offsets[name])}")
        if depth == 0:
            lines.append(f"{pad}  CHANNELS 6 Xposition Yposition Zposition Zrotation Xrotation Yrotation")
        else:
            lines.append(f"{pad}  CHANNELS 3 Zrotation Xrotation Yrotation")
        order.append(name)
        for c in children[name]:
            joint(c, depth + 1)
        if not children[name]:
            lines.extend([f"{pad}  End Site", pad + "  {", f"{pad}    OFFSET 0 5 0", pad + "  }"])
        lines.append(pad + "}")

    lines.append("HIERARCHY")
    joint("Hips", 0)
    lines += ["MOTION", "Frames: 3", "Frame Time: 0.5"]
    for frame in range(3):
        values = []
        for name in order:
            z = 0.0
            if frame == 1 and name == "LeftArm":
                z = -90.0   # +X (the left arm) turns down
            if frame == 1 and name == "RightArm":
                z = 90.0
            values += [0.0, 95.0, 0.0, z, 0.0, 0.0] if name == "Hips" else [z, 0.0, 0.0]
        lines.append(" ".join(f"{v:g}" for v in values))
    with open(path, "w", encoding="ascii", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


def poll(pipe, cmd, pred, seconds):
    reply = ""
    deadline = time.time() + seconds
    while time.time() < deadline:
        reply = lib.send_retry(pipe, cmd)
        if pred(reply):
            return True, reply
        time.sleep(0.5)
    return False, reply


def all_found(r):
    found = lib.field(r, "found")
    return found and found.split("/")[0] == found.split("/")[-1] != "0" and lib.num(r, "dup") == 0


def motion_checks(pipe, rep, bvh, work, keep, real_bvh):
    applog = lib.exe_log_path("CinemaApp", rep.config)
    lib.check(pipe, rep, "cinema.motion selftest", "OK retarget selftest", lambda r: r.startswith("OK retarget selftest"))
    lib.check(pipe, rep, "cinema.character on", "OK on=1", lambda r: r.startswith("OK") and lib.num(r, "on") == 1)
    lib.check(pipe, rep, f"cinema.motion load {os.path.join(work, 'missing.bvh')}", "ERR", lambda r: r.startswith("ERR"))
    lib.check(pipe, rep, "cinema.character status", "on=1 (a failed load keeps the seated avatar)",
              lambda r: r.startswith("OK") and lib.num(r, "on") == 1)
    lib.check(pipe, rep, f"cinema.motion load {bvh} at=nan,0", "ERR bad at", lambda r: r.startswith("ERR bad at"))

    # Repo-relative path: resolved through KimodoMotionGenerator::FindRepoRoot.
    rel = os.path.relpath(bvh, lib.REPO).replace("\\", "/")
    r = lib.check(pipe, rep, f"cinema.motion load {rel} at={AT[0]},{AT[1]} yaw={YAW_DEG:g}",
                  f"OK mapped={MAPPED} frames=3",
                  lambda r: r.startswith("OK shown=1") and lib.num(r, "mapped") == MAPPED and lib.num(r, "frames") == 3)
    lib.check(pipe, rep, "cinema.character status", "on=0 (loading the motion removed the seated avatar)",
              lambda r: r.startswith("OK") and lib.num(r, "on") == 0)
    rep.report("exe.log has 'CinemaMotionActor: loaded'", "CinemaMotionActor: loaded" in lib.log_since(applog, 0))

    lib.check(pipe, rep, "cinema.motion time 0", "OK playing=0", lambda r: r.startswith("OK") and lib.num(r, "playing") == 0)
    passed, r = poll(pipe, "cinema.motion status", all_found, 30)
    rep.report("status settles at found=N/N dup=0", passed, f"last: {r[:400]}")
    print(f"-- {r}")
    hips = lib.vec(r, "hips")
    rep.report("time 0: hips over at= (root=0)",
               hips and abs(hips[0] - AT[0]) < 0.05 and abs(hips[2] - AT[1]) < 0.05, f"hips={hips}")
    side0 = lib.num(r, "leftHandSide")
    rep.report("time 0: left hand > 0.4 m to the avatar's left", side0 is not None and side0 > 0.4, f"leftHandSide={side0}")
    foot = lib.num(r, "footAboveGround")
    rep.report("time 0: feet near the sand (-0.05..0.25 m)", foot is not None and -0.05 <= foot <= 0.25,
               f"footAboveGround={foot}")

    # Ocean paused; a second shot at time 0 measures what still changes without the avatar moving.
    lib.check(pipe, rep, "cinema.pause 1", "OK", lambda r: r.startswith("OK"))
    time.sleep(0.5)
    shot0 = lib.capture(pipe, os.path.join(work, "motion_t0.png"))
    time.sleep(0.5)
    shot0b = lib.capture(pipe, os.path.join(work, "motion_t0_again.png"))
    _, base_px, _ = lib.imgdiff(shot0, shot0b)
    r = lib.check(pipe, rep, "cinema.motion time 0.5", "OK leftHandSide<0.3",
                  lambda r: r.startswith("OK") and lib.num(r, "leftHandSide") < 0.3)
    print(f"-- {r}")
    passed, r = poll(pipe, "cinema.motion status", all_found, 10)
    rep.report("time 0.5: found=N/N dup=0", passed, f"last: {r[:400]}")
    time.sleep(0.5)   # a frame or two for the new vertices to reach the screen
    shot1 = lib.capture(pipe, os.path.join(work, "motion_t05.png"))
    changed, px, out = lib.imgdiff(shot0, shot1)
    rep.report("time 0.5 changes the screen more than time 0 shot twice (arms moved on screen)",
               px is not None and base_px is not None and px > 2 * base_px + 200,
               f"px={px} baseline px={base_px}")
    lib.send_retry(pipe, "cinema.pause 0")

    lib.check(pipe, rep, "cinema.character on", "ERR while the motion is shown", lambda r: r.startswith("ERR"))
    lib.check(pipe, rep, "cinema.character status", "on=0 (the refused 'on' left the flag off)",
              lambda r: r.startswith("OK") and lib.num(r, "on") == 0)

    if real_bvh:
        r = lib.check(pipe, rep, f"cinema.motion load {real_bvh}", "OK mapped>=50",
                      lambda r: r.startswith("OK shown=1") and lib.num(r, "mapped") >= 50)
        passed, r = poll(pipe, "cinema.motion status", all_found, 30)
        rep.report("real clip: found=N/N dup=0", passed, f"last: {r[:400]}")
        time.sleep(3.0)
        r = lib.send_retry(pipe, "cinema.motion status")
        print(f"-- real clip after 3 s: {r}")
        lib.capture(pipe, os.path.join(work, "motion_real.png"))

    lib.check(pipe, rep, "cinema.motion off", "OK shown=0", lambda r: r.startswith("OK shown=0"))
    if keep:
        os.makedirs(keep, exist_ok=True)
        for name in os.listdir(work):
            if name.endswith(".png"):
                shutil.copy2(os.path.join(work, name), keep)
        print(f"-- screenshots copied to {keep}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--bvh", help="a real Kimodo BVH to load as well (repo-relative or absolute)")
    ap.add_argument("--keep", help="copy the screenshots here")
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    rep.config = args.config
    if not lib.check_exe_fresh(rep, "CinemaApp", args.config):
        return rep.finish()
    tmp_root = os.path.join(lib.REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    work = tempfile.mkdtemp(prefix="cinema_motion_", dir=tmp_root)
    try:
        bvh = os.path.join(work, "soma_tpose_arms.bvh")
        write_bvh(bvh)
        real = os.path.abspath(os.path.join(lib.REPO, args.bvh)) if args.bvh else None
        if real and not rep.report(f"--bvh exists ({real})", os.path.isfile(real)):
            return rep.finish()
        lib.launch_checked(rep, "CinemaApp", args.config, "cinema.status",
                           lambda pipe, r: motion_checks(pipe, r, bvh, work, args.keep, real),
                           args.ready_timeout, "CinemaMotion")
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
