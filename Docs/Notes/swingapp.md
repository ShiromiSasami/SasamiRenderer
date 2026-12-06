# SwingApp (wire swing action sample)

Written 2026-12-07 (task 20261031-todo226, Release build and pipe scenario; the window was not looked at).

## What it is
- `Sample/SwingApp/` + `SwingApp.vcxproj`. Third person: run on the ground, shoot a wire at the surface under the
  screen-centre crosshair, swing as a pendulum, release keeping the momentum. A procedural course of boxes along +Z:
  floor 120 x 240 m, 9 gates every 20 m (pillars at x = +-10, a beam 2 m thick at y = 20..27 to hang the wire on),
  8 rings between the gates, finish at z = 185, respawn below y = -20. Course timer starts on the first move.
- Controls: WASD (camera relative), Shift sprint, Space jump / reel in while attached, Ctrl reel out, E held: press
  fires the wire, letting go releases it, R restart, RMB drag orbit, wheel zoom. Tuning sliders in the "Swing" tab.

## Files
- `SwingPhysics.*`: the body as one particle, the wire as an inequality distance constraint (Jakobsen 2001
  projection; the outward velocity removed and the velocity turned back into the tangent plane keeping its speed,
  so a swing keeps its height). Engine free; `RunSwingSelfTest` (9 checks: period, length bound, release, slack
  ballistic, reel, energy, ray / box).
- `SwingStage.*`: the box layout, one StaticModel per box, collision as a TriangleBvh of the same boxes, slab-test
  raycast for the wire and the camera probe.
- `SwingPlayer.*`: CapsuleCharacterController (its gravity 0). Ground: exponential spring of the horizontal velocity
  (slower halflife while faster than sprint, so a landing keeps its momentum). Air / swing: StepBody gives the move and
  the capsule makes it; a contact takes the capsule's velocity, never faster than before. Free in the air the stick
  cannot push the horizontal speed past the run speed. On attach the wire reels itself in (reelSpeed) until the arc's
  bottom keeps the body `swingClearance` (1 m) above the ground under the anchor; otherwise a wire hung on a 20 m beam
  dragged the body along the floor.
- `SwingAvatar.*`: VRoid AvatarSample_D (CC0) with no clips: bind pose, turned to the heading, up axis leaned toward
  the anchor (spring, at most ~78 deg), CharacterAnimator look-at toward the anchor. The model matrix is set by the
  app (`EnableCharacterAnimator(false)`), so the animator frame is identity and the look-at target is in model space.
  Without the glb the player is an overlay circle.
- `SwingApp.*`: fixed step 1/120 s (at most 8 per frame), FollowCamera with the stage raycast as its collision,
  overlay (rings, wire line, crosshair orange when the aim hits, HUD).

## Debug commands
`swing.selftest`, `swing.status`, `swing.reset [pause=0|1]`, `swing.fire [at=x,y,z]`, `swing.release`,
`swing.step seconds=<s> [stick=x,z] [reel=in|out] [sprint=1] [jump=1]` (<= 10 s, synchronous; pause=1 stops the live
update so steps are repeatable). Replies: `OK state=ground|air|swing pos= vel= speed= grounded= wire= anchor= len=
dist= taut= yaw= rings=a/b time= finished= paused= avatar= aim=`.
Check: `python -I .claude/scenarios/swingapp-wire-swing.py [--config Release|Debug] [--build]`.
Log lines: `SwingApp: stage built, N boxes, N rings, N collision triangles.`, `SwingAvatar: avatar loaded, look-at
on|unavailable.`, `SwingApp: course finished time= rings=`, `SwingApp: restarted.`

## Measured (2026-12-07, Release, headless, pipe)
Run-up 1 s, jump, fire at (0,20,15) from z ~4.3 at 6.2 m/s: after 1.5 s the wire is 18.2 m, the body passes under the
beam at feet y ~1.0 and 8.2 m/s; release keeps the speed; running reaches 6.0 m/s.

## Limits (not done)
- No animation clips (plan: Kimodo run / jump / hang): Kimodo text generation needs the gated Llama 3 model (see
  animation.md), and the Kimodo -> VRoid retarget only exists as CinemaApp's CPU skinning, not as a clip for
  SkinnedModel / CharacterAnimator. No state machine, no inertialization between poses, no arm IK to the anchor yet.
- The wire is an ImGui overlay line (no depth, drawn over the stage); no wrapping around geometry.
- Rings count as passed on a plane crossing within the radius, in any order; reaching z = 185 finishes the course
  even with rings missed (the HUD shows how many). No gamepad; play feel only checked through the pipe.
- After `scene.load` the course models are gone but its collision and wire targets stay (invisible course); restart
  the app to get the course back.
- Losing window focus lets go of the held keys and the wire (the key-ups go to the other window).
- Ground movement is SwingPlayer's own spring, not Gameplay::CharacterMovement.
- Debug build, DX11 / Vulkan / OpenGL backends and the window itself were not checked.
