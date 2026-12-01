# SPAS-12 on dev-gpt

- The existing animated SPAS mesh now wears a 1024px gunmetal/polymer diffuse
  skin. Its triangle winding is corrected for Quake's culling; the old export
  rendered inside surfaces and hid the front sight post during ADS. UVs,
  vertices, skin weights and animation frames are preserved.
- Normal holster takes **829ms** and draw **1075ms** (YY cancels the draw), and grabbing a ladder
  still uses the shared 100ms holster. YY and reload-note cancellation retain
  their existing shared state-machine behavior. With the trigger held from a
  shot, that holster hangs for as long as it is held (MW2's lock), and jumping
  off still holding fires at once, or starts the pump the shot still owes,
  with no raise (`dev/LADDERS.md`).
  Every SPAS time matches the [MW2 multiplayer SPAS weapon data](https://github.com/FreeTheTech101/IW4-Dump-Files/blob/master/weapons/mp/spas12_mp):
  the shot (fireTime **469ms**), the pump (rechamberTime **467ms**, the shell
  chambered rechamberBoltTime **449ms** into it), the reload (a **1000ms** start
  that loads its own shell at **600ms**, MW2's reloadStartAdd, then **666ms** a
  shell, and a **1000ms** end), sprint **300/300** (carry 699), aim **200/200**,
  and a first deployment of **1075ms** (firstRaiseTime), the plain draw as MW2's
  firstRaiseAnim is its pullout. The authored clips are stretched uniformly to
  these times until they are re-made (the owner's call): the recoil is over at
  222ms while the shot lasts to 469, the pump closes on screen at 739ms while
  the shell counts at 918, the loop's shell goes in at 60% while it counts at
  the pass's end, and the start shows no shell though it loads one. The reload
  end's close note (488ms, the frame it always had) is Peace's own; MW2's
  reload end has none.
- A reload begun on the command the pump's shell is chambered (X a frame
  before it, or `+reload` on it) takes the pump's delay as MW2's does: the pump
  is paid there and the start's shell comes 449ms early, **151ms** into the
  start (19, 10 and 5 commands at 8, 16 and 33ms; 76ms with Sleight of Hand).
  Y first seen on that command is an instant swap, the pump done and the shell
  lost: the owner's M NAC, with the trigger pressed as the pump ends (18ms
  after the shell, a shot only your screen fires; where the shell and the end
  fall in one command, a trigger pressed on it fires on the next, as MW2's),
  or C NAC without it (`CLAUDE.md`, "The reload's delayed action is MW2's";
  `dev/FAKE_RELOAD.md`). A reload begun earlier, owing the pump, pays it 449ms
  in and re-arms the start's shell from that command, 151ms later, as MW2's
  reload delayed action does: at 8 and 16ms commands a command after an
  ordinary reload's shell.
- Pump completion eases from the last rendered pose over **100ms**. YY follows
  the current draw/drop clip back to ready, with an eased return capped at
  **250ms** and a 40ms fade to idle. Interrupting a draw reverses that same clip
  from its current position. These are presentation only: holding fire still
  fires on the second Y when the gun is chambered and gameplay permits it,
  even a trigger held from the last shot: YY readies the gun with its time
  zeroed, and the held-trigger lock is only that time (MW2's
  `PM_Weapon_Idle`).
- The SPAS is single shot (`spas12_mp`'s fireType): it fires once a pull of
  the trigger. Held through the shot, MW2's lock (`PM_Weapon_WeaponTimeAdjust`)
  makes it READY on the shot's last command and the pump starts there, a command
  sooner than with the trigger let go, and nothing fires until the trigger is
  let go; let go on the pump's last command and pulled on the next, it fires
  where a let-go trigger would. The pump's last 18ms come after its shell: at a
  command length where the shell and the pump's end fall on one command (26,
  28, 32, 34, 36-37, 39-40, 43-44, 47-49, 52-56 and 59-64ms) or on a hitch spanning
  both, MW2's lock ends the pump first, the shell is not counted, and the held
  trigger works the whole pump again rather than fire (MW2's FinishRechamber
  before its CheckForRechamber). Held through its last shell with a reserve, it
  reloads on that command, out of the shot, the pump owed; with nothing anywhere
  and nowhere to go, it dry-fires there and never pumps (MW2's
  `PM_Weapon_CheckFiringAmmo` forgives the action, 0x577094). A knife pressed
  in the shot and still held at its end leaves the SPAS READY there, with no
  quick raise, pumping. The trigger stops a shell reload at the end of the
  segment it is in, its shell included (the start's own too): a press in the
  loop at once, in the start only past 0.4 of it (a press before 400ms is
  forgotten), and a trigger down as a segment ends; then the end plays
  (`dev/tests/trigger_test.c`).
- The synthetic holster still follows the draw backwards, but samples that
  path with ease-out progress `f*(2-f)`. This gives the start of a quick YY
  noticeable movement instead of lingering in the draw's near-still final
  poses. Its endpoints, 26-frame range and **829ms** duration stay unchanged;
  no YY impulse or firing delay is added. Both the Blender importer and the
  stdlib animation baker preserve this curve.
- For the sprint glide: start sprint and press Y quickly, end the sprint (a
  sprint latches, as in MW2: tap sprint again, aim, or let go of forward),
  then press Y again. The gun comes back to ready exactly as it does when a
  sprint stops, using the existing transition return: from the carry (entry
  finished, or the carry loop) it plays the **300ms** sprint-out; a partial
  entry runs back over the same 300ms, as a sprint tap reverses it; an exit
  already under way keeps its pace. The authored easing is used once, on a
  linear clock, so it leaves the carry at the exit's pace and settles into
  ready as gently. Gameplay is ready immediately; firing takes over the
  picture at once. Aiming during the return looks like aiming out of a
  sprint: the 200ms aim finishes while the gun is still settling.
- Sprint can begin or continue in the air, as in MW2. Its entry/carry/exit
  animations use the same weapon states as on the ground. Holding jump ends a
  sprint (MW2), and a held sprint button sprints again once jump is let go.
- Sprint never lowers the gun in the middle of the shot or the pump (MW2's
  `PM_Weapon_CheckForSprint` returns on FIRING/RECHAMBERING). The shot's last
  command (the fire clock reaches its open note) ends READY owing the pump, as
  MW2's, and a sprint on by the next command, MW2's READY command, lowers the gun
  there before the pump starts: the pump stays owed, and once the gun is back
  up it works the whole pump, from its open note, before the next shot. A sprint begun once
  the pump is under way waits for it: you run while it finishes and the gun
  goes into the carry the command after, chambered. There is no "bolt NAC into a
  sprint": a sprint pressed on the bolt-close command waits for the pump like one
  pressed at any other point of it.
- A swap or ladder grab on the exact bolt-close command keeps the instant
  transition but abandons chamber completion. Returning requires the **entire
  pump**, from its open note (never the shot again). Going one command late
  keeps the completed chambering.
- Aim progress survives a weapon change while the outgoing ADS permission is
  still live. An instantaneous aimed SPAS-to-M300 swap (the NAC off the pump)
  shows one frame of the M300 scope;
  the following movement update denies ADS during the raise and clears aim.
  This is an observed simulation state, not a forced frame: a render that skips
  over that update shows no delayed scope flash.
- `cg_sight 0` (default) uses the rear aperture and front post. `cg_sight 1`
  selects the existing reflex attachment. Full aim ignores hip offsets.
- The ADS blend now consumes the actual teleport-bit change once. The old
  prediction-owned teleport flag can remain set during synchronous play,
  `cg_nopredict`, or demos, repeatedly resetting aim to hipfire despite ADS
  being allowed by gameplay. This fix changes presentation only.

## Texture asset

`assets/baseq3/models/weapons2/spas12/gun_skin.jpg` is an original texture made
with the built-in image-generation tool using the source SMD's UV layout as a
guide, then encoded as a 1024px JPEG for the engine. No texture was downloaded.
The model's two named source atlases are absent; the other included BMPs have
different layouts. Hands remain the existing flat material.

`assets/baseq3/scripts/peace_spas.shader` explicitly maps the IQM's existing
gun material to this skin, so an old loose `gun.tga` in a player's build folder
cannot take precedence. The neutral fallback remains available. The importer
preserves existing skins instead of overwriting them when the rig is exported.
It now serializes clockwise triangle indices for Quake while keeping Blender's
own preview in its expected counterclockwise order. The shipped IQM is repaired
with the same index conversion, and its embedded drop rate matches `view.cfg`.

`python dev/tests/spas_asset_test.py` checks every shipped surface's orientation
against its outward normals, index bounds, and agreement between IQM clip
metadata and the runtime clip table. CI runs this alongside the movement,
weapon-state, sight, loadout, and native/QVM build checks.

Generation prompt (built-in tool, UV guide supplied as the edit target):

> Production diffuse UV texture atlas for an existing SPAS-12 game viewmodel.
> Preserve every UV island boundary and position exactly; do not rearrange,
> rotate, scale, or add shapes. Gray islands: dark graphite parkerized gunmetal,
> fine granular phosphate finish, restrained edge wear and delicate longitudinal
> scratches. Dark pump island: almost-black matte molded polymer with fine
> stipple and soft wear. Red shell island: muted crimson plastic and brass cap.
> Uniform flat albedo lighting, no cast shadows or perspective. Remove triangle
> wireframe lines; triangulation edges are not physical seams. Fill unused
> background with dark gunmetal for filtering. No text, logos, labels, stamps,
> drawn screws, or new holes; the model already supplies its physical details.

## Sprint animation

Sprint now has three distinct clips: a **300ms sprint-in transition**, a
**699ms repeating carry loop**, and a **300ms sprint-out**, `spas12_mp`'s
sprintInTime, sprintLoopTime and sprintOutTime. Both hands keep
their existing grip as the shotgun turns into a low, horizontal carry across
the body, muzzle to the left. Vertical running bounce dominates the loop;
small lateral sway and roll keep it from looking rigid. The carry is centered
across the lower view. The trigger-side elbow turns around the wrist while
the hand keeps its grip; the loose reload shell/holder stays behind the gun.
This keeps the arm ends and spare shell out of view without pushing the entire
weapon to the right. This is original animation on the supplied
rig, taking its direction from the requested MW2 SPAS/Intervention carry.

Entry and exit follow the existing predicted weapon timers. A short sprint
tap reverses the partial transition; a sprint pressed again during the exit
lets the exit finish and starts the entry from rest the command after (MW2's
sprint check does nothing in its sprint-out, iw4x 0x5780F4-0x578107); ending
the sprint (it latches: a fresh
press, aiming or letting go of forward) does not wait for a whole carry loop
to finish. Swapping preserves the existing ownership rule:
sprint-in plays to its last frame and holds, while the full carry keeps
looping. No movement speeds, gameplay locks, reload notes, swap logic, or
client/server state fields changed.

Tune `assets/source/spas12/sprint.json`, then run:

```sh
python dev/tools/build_spas_sprint.py
python dev/tools/build_spas_sprint.py --check
python dev/tests/spas_asset_test.py
sh dev/tests/run-loadouts.sh
```

The bake rebuilds source animation channels without cumulative quantization,
preserving geometry, UVs, bind skeleton, skin weights and original clip ranges.
Non-sprint clip-table rates and comments remain hand-editable. The Blender
importer calls the same bake after exporting geometry; its `.blend` preview
still contains the supplied SMD actions, with sprint authored in the JSON.
CI checks reproducibility, endpoint/cycle continuity, and sprint/swap poses.

## Playtest

With `dev` checked out, run in **x64 Native Tools Command Prompt for VS**:

```bat
cd /d C:\Users\ZackI\Desktop\OneManIW\ProjectPeace\dev2\Peace
git pull origin dev
cmake --build out\build\x64-Debug --clean-first
```

Choose a class with SPAS-12, launch `devmap peace_ladder`, and hold ADS. Try
`cg_sight 0` and `cg_sight 1`, a full swap, YY during the slower holster, and
descending the ladder to the floor. `peacedump` reports state and drop time.
Hold forward and tap sprint: watch the entry settle into the repeating carry,
then tap sprint again (or aim) to return to hip/ADS. Also try swapping during
entry, and swapping during the full loop. The first swap should hold the final
entry pose; the second should keep moving throughout the holster.
Rebuild both engine and game modules together as usual.
