# MW2's first-person weapon animation, read from iw4x.exe

How MW2 picks the animation on the gun, how it blends from one to the next,
and what Peace does with it on `claude/barrel-roll-dev`: a cancelled holster
is MW2's forced idle, and the glide, the turn of a raise kept through a sprint
holster and the tactical knife's turn all come out of it.

## Source

- `iw4x.exe` from `iw4x/iw4x-rawfiles` at `7e0a78e`
  (sha256 `49ea90e34c9cd64d9d0ae7f4b399e4ecc5ea13976823b2b8667390a4b8767009`).
  Every address below is in that file.
- Names and struct layouts from `iw4x/iw4x-client` at `cd8dc25`
  (`src/Game/Structs.hpp`: `playerState_s`, `PlayerActiveWeaponState`,
  `weapAnimFiles_t`, the weapon states).
- One function names itself: the string at 0x71EF94 is
  `WeaponRunXModelAnims: Unknown weapon animation %i`.

To read it again:

```
git clone --depth 1 --filter=blob:none --no-checkout https://github.com/iw4x/iw4x-rawfiles
git -C iw4x-rawfiles cat-file -p HEAD:iw4x.exe > iw4x.exe
objdump -d -M intel --no-show-raw-insn iw4x.exe > iw4x.asm
```

## The playerstate says which animation, with a toggle bit

`ps.weapState[hand]` is at ps+0x1E8, 0x1C bytes a hand: `weapAnim`,
`weaponTime`, `weaponDelay`, `weaponRestrictKickTime`, `weaponState`
(ps+0x1F8), `weapHandFlags`, `weaponShotCount`.

`PM_StartWeaponAnim` (0x5754E0) writes `weapAnim = (~weapAnim & 0x200) | code`,
so starting the same animation twice is still a change. The codes are not the
animation indexes. `WeaponRunXModelAnims` maps them through the table at
0x59BA44: 0 idle, 1 forced idle, 2 fire, 3 last shot, 4 rechamber, 5-7 the aimed
three, 8 melee, 9 melee charge, 10 drop, 11 raise, 12 first raise, 13-16 the
reloads, 17 alt drop, 18 alt raise, 19 quick drop, 20 quick raise, 21 empty
drop, 22 empty raise, 23 sprint in, 24 sprint loop, 25 sprint out.

Pmove alone writes it. Cgame only reacts to the value changing.

## Pmove: which animation each step asks for

`PM_Weapon` is 0x44C380. The sprint check (0x578060) runs before the offhand
check (0x579030), the weapon change check (0x578BC0), the reload check
(0x578670) and the knife check (0x577670).

- **Sprint never takes a gun that is being raised or dropped.**
  `PM_Weapon_CheckForSprint` (0x578060) returns in FIRING 6, RECHAMBERING 7,
  the melee states, RAISING 1, RAISING_ALTSWITCH 2, DROPPING 3, 4 and 5, every
  offhand state and both night vision states.
- **A sprint still starts while the gun is being raised or dropped.** The start
  gate (0x56ED10, inside `PM_UpdateSprint` 0x56EE40) refuses only the melee and
  offhand states. So the flag is on while the raise runs on untouched.
- **A weapon change is taken during a raise.** `PM_Weapon_CheckForChangeWeapon`
  (0x578BC0) with `weaponTime` left returns only in FIRING, or with a
  `weaponDelay` pending (0x578C0A-0x578C41). RAISING goes on to
  `PM_BeginWeaponChange`, which refuses only a gun already dropping
  (0x575F96-0x575FB1).
- **A holster begun while sprinting starts no animation.**
  `PM_BeginWeaponChange` (0x575F70) stamps the state (3, or 4 quick) and the
  time (`dropTime` +0x288, `quickDropTime` +0x294, `altDropTime` +0x290,
  `emptyDropTime` +0x2A4) as always, but the loop that writes the drop's
  animation code (0x576130-0x576169) is skipped when `pm_flags & 0x4000`
  (0x57611E). `weapAnim` keeps whatever it held: the sprint loop, the sprint
  entry, or a raise the sprint never took.
- **Y back to the gun in hand during a drop readies it at once, and asks for
  forced idle.** In states 3, 4 and 5 with `cmd.weapon == ps.weapon`
  (0x578D00-0x578D46): `PM_Weapon_Idle` (0x5777A0: READY, `weaponTime` 0,
  `weaponDelay` 0), then `PM_StartWeaponAnim` with code 1.

## Cgame: how one animation gives way to the next

`WeaponRunXModelAnims` (0x59B5E0) runs when `ps.weapAnim` differs from the
copy it keeps (viewmodel info +0xC) or the viewmodel's weapon changed.

- **Every code but the two idles starts at once.** It calls `StartWeaponAnim`
  (0x59B270) with a transition time of 0.
- **Idle waits.** Code 0: if any of animations 1 to 0x22 has not finished, the
  kept copy is set to -1 and nothing starts; it asks again next frame. So a
  raise or a shot plays out before idle, with no blend.
- **Forced idle blends over half a second.** Code 1 (0x59B70A-0x59B74B): the
  same test, but an unfinished animation sets the transition time to 0.5 (the
  float at 0x711DDC) instead of waiting. With nothing unfinished it is 0. The
  kept copy is then set to the code, so it is started once.
- **Finished** (`XAnimHasFinished`, 0x4166B0): the animation has no node, or
  its time is 1.0, or its time went back or its cycle count went up in the
  last update. So a loop counts as finished on the update that wrapped it.
- **`StartWeaponAnim` sets every animation's goal.** For each of 1 to 0x22: the
  one asked for gets `XAnimSetGoalWeight(obj, anim, 1.0, transition, rate, 0,
  1, restart = 1)`; every other one gets `XAnimSetGoalWeight(obj, anim, 0.0,
  transition, 1.0, 0, 0, 0)`. So what was playing is not stopped. It keeps
  playing, at rate 1.0, while its weight goes to 0.
- **The rate fits an animation to its timer** (0x59B1F0, table 0x7983F0):
  length in ms over `raiseTime` for the raise, `dropTime` for the drop, and so
  on for quick raise and drop, the sprint three, the reloads and melee. Idle,
  fire, last shot, rechamber and the aimed ones have no timer and play at 1.0.
  A fading animation loses its fit: it runs on at its authored speed.

## XAnim: weights and the mix

An `XAnimInfo` is 56 bytes in the array at 0x64A4130: time +0x18 (0 to 1),
old time +0x1C, cycle count +0x20, goal time +0x24, goal weight +0x28, weight
+0x2C, rate +0x30, instant change +0x34.

- **Setting a goal** (`XAnimSetGoalWeight` 0x444B90, inner 0x652380): a goal
  time of 0 writes the weight at once. Otherwise a weight of exactly 0 first
  becomes 0.001 of the goal (the double at 0x6F7D60), then the weight travels
  to the goal over the goal time.
- **Each frame** (`XAnimUpdateInfoInternal` 0x652B50): while goal time is
  more than the frame, `weight += (goal - weight) * dt / goalTime` and
  `goalTime -= dt`; otherwise the weight is the goal. A straight line.
- **Time** (0x653E80, leaf 0x653BD0): `time += rate * frequency * dt`. An
  animation that does not loop stops at 1.0 and holds its last frame; a loop
  wraps. A node whose weight reached 0 is freed (0x6510A0).
- **The mix** (`XAnimCalc` 0x659060; the merge at 0x6565F0): each animation's
  rotation is normalized (the fast inverse square root at 0x656670), scaled by
  the animation's weight and added to the total; translations are added the
  same way and divided by the total weight. There is no comparison in the
  three key decoders (0x656970, 0x657B20, 0x654C00) and none on a rotation in
  the merge: nothing asks which of q and -q a rotation was stored as. Keys are
  read as stored and interpolated the same way, so an animation's keys must
  already be continuous.

So a forced idle from one animation at full weight is, per bone,

```
s      = elapsed / 500ms, held to 1
wOld   = 1 - s
wIdle  = 0.001 + 0.999 * s
pose   = (wOld * old(t) + wIdle * idle) / (wOld + wIdle)
```

with `old(t)` still advancing at its authored speed, and with the two
rotations added as they are stored. If they are stored on the same side the
bone turns the short way between them. If they are stored on opposite sides
the sum passes near zero in the middle and the bone turns the long way round:
the rest of a full turn. An animation is converted knowing nothing of any
other, so which side a bone lands on is decided inside its own file: a bone
turned about half way round from its parent (w near 0) lands on either side
by where its first key falls.

## What MW2's code makes of the inputs

Nothing in MW2 names a trick. Each is a holster begun while sprinting, which
leaves an animation running that a drop would have replaced, then Y back,
which blends that animation into idle over half a second.

- **Glide.** Sprint (in the loop), Y, end the sprint, Y: ready at once, and
  the carry keeps looping while it fades.
- **From a raise.** The gun is being raised. Sprint: the flag goes on, the
  raise runs on. Y: the state is DROPPING, the raise is still the animation.
  End the sprint. Y: ready at once, and forced idle blends the raise, still
  playing, into idle. Without the sprint the first Y would have cut to the
  drop animation. The sooner in the raise, the further the gun is from idle
  while the blend runs.
- **The sprint has to be over at the second Y.** The change check that readies
  the gun comes after the sprint check, so with the sprint still on the next
  command starts the sprint entry, which starts with no transition and ends
  the blend after one frame.
- **From a sprint entry.** Sprint and Y on one command: the sprint check runs
  first and starts the entry, the change check then begins the holster without
  an animation. Y back blends the entry while it plays on to the carry; if it
  has already reached the carry it has finished, and idle is taken at once.
- **A full turn** is not in the code at all. It is the mix above over two
  animations that store a bone on opposite sides.

## What Peace does with it

`code/cgame/cg_anim.c`; pmove is untouched (it already had MW2's order here).

| Step | MW2 | Peace on this branch |
|---|---|---|
| Sprint during a raise or drop | flag on, gun untouched | the same (`PM_Weapon` step 1b) |
| Holster while sprinting | no drop animation, the old one runs on | the retained layer keeps the source (`CG_WeapAnim_UpdateRetention`) |
| Y back during a drop | READY at once | READY at once |
| Picture after Y back | the old animation runs on at its authored speed and fades over 500ms while idle fades in, in a straight line from a 0.001 floor | the same (`CG_WeapAnim_BeginForcedIdle`, `FORCE_IDLE_MS`, `FORCE_IDLE_FLOOR`) |
| Nothing still running at Y back | idle at once | no forced idle; the finished clip is let go over 80ms (retained) or 40ms |
| A loop on the update that wrapped it | counts as finished | the same |
| Bone rotations in the forced idle | added with no sign test | the same for a model whose clip config says `tracks` (`CG_WeapAnim_MixTracks`); the short way for any other |
| Something else takes the picture (holster, sprint, reload) | starts with no transition: a cut | starts over, released from the pose on screen over 100ms |
| A shot during it | cut: nothing of the forced idle is left | the move layer fades out over 40ms; over tracks each rotation of that fade is taken on the side nearer the shot's (`CG_WeapAnim_MixTracks`, `nearest`), so a turn under way is not made |
| A raise's lock runs out | idle starts when the raise has finished, no blend | the raise is put on its last frame and handed to idle over 40ms |
| Holster during a raise, not sprinting | cuts to the drop's first frame | the draw runs backwards from where it was (owner's rule) |
| Sprint begun in that holster | nothing: the sprint check returns in DROPPING (0x578060) and the drop animation runs on | the draw goes on down on the move layer; the retained layer never carries a draw run backwards (`CG_WeapAnim_UpdateRetention`) |
| Y back out of that holster | forced idle over the drop animation, which starts where idle stands | forced idle over the draw run backwards, blended the short way even over tracks: its keys are not what MW2 would be adding (`CG_WeapAnim_BeginForcedIdle`, `reversed`) |

Still different, and why:

- **Peace never cuts.** "YY flows; it never snaps" is the owner's rule, so the
  places MW2 cuts are a short release from the pose on screen instead.
- **A ladder's hung holster.** MW2's drop animation has played out there, so
  leaving the ladder takes idle at once. Peace's clip is held a frame short of
  its end by the lock, so it is blended, the lowering going with its weight.
- **Both Y presses between two pictures.** MW2's toggle bit still tells its
  viewmodel a forced idle was asked for. Peace's picture sees states, not
  requests: a holster begun and cancelled between two pictures is not seen.
- **The frame-only fallback** (a model without poses) has one pair of frames
  and crossfades each clip's nearest one, the short way.

## Tracks: what the mix needs from a model

MW2's sum is only meaningful over continuous tracks, and which side a track
sits on is the converter's doing. Peace's exporters write every key on the
side of the one before it and choose each clip's first key by a rule of their
own. The generated guns go through one exporter (`dev/tools/build_m40a3.py`,
`tracks`), which writes the first key with w >= 0. The SPAS's baker
(`dev/tools/build_spas_sprint.py`, `tracks`) writes it within half a turn of
its joint's zero: where idle's first frame holds the joint, except the gun's
own joint, whose zero is `assets/source/spas12/gun.json`'s. A clip config with
the one-word line `tracks` says the clips are such tracks, and only such a
model's forced idle is mixed MW2's way. Both conventions are Peace's: MW2's
converter is not in the executable and was not read. What the executable does
show is that its keys must be continuous and that nothing aligns one animation
to another.

- **The G19 with the tactical knife** (`dev/tools/build_g19.py`). The blade is
  held reversed: its joint is turned over, end for end, from the way its mesh
  is built. Ready it is at 188 degrees, at the hip 145 and in the sprint carry
  152 (`KNIFE_READY`, `KNIFE_HIP`, `KNIFE_CARRY`). A clip that starts short of
  the half turn has a first key with w > 0 as it stands; one that starts at
  ready has it flipped. So the raise, the sprint loop and the sprint exit store
  the blade on the far side of idle, and the drop, the sprint entry, the shot,
  the reload and the selector clips on idle's. Out of the carry the blade is 36
  degrees from ready and the forced idle turns it 324, the long way; out of a
  raise kept through a sprint holster it turns the rest of a full turn from
  wherever the raise has it; a plain YY (the drop) and a Y inside the sprint
  entry go the short way. No other joint of the gun is ever on the far side.
- **The M300 and the M16** go through the same exporter and store nothing on
  the far side; their configs do not say `tracks` yet, which changes nothing
  they show.
- **The SPAS** (`dev/tools/build_spas_sprint.py`). Its Blender export stored
  each frame by itself (w >= 0 every frame, with sign breaks inside its sprint
  entry and exit, and the left forearm and hand of its sprint loop on the far
  side of idle); the baker now writes every clip as tracks, each starting
  within half a turn of its joint's zero, and `view.cfg` says `tracks`. A
  joint's zero is idle's first frame, so every clip starts every joint on
  idle's side and the glide still blends the short way. The one exception is
  the gun's own joint (`Base`, parentless, the model's first), whose zero
  `gun.json` puts 140 degrees round the barrel's axis from idle's hold: a clip
  that starts with the gun canted more than half a turn from there (about that
  axis alone, more than 40 degrees the other way from idle) is stored on the
  far side of idle. The pullout is Peace's own (`draw.json`, in place of the
  pack's): the gun and both hands, as idle holds them, come up from below the
  view muzzle-up, tip forward, and roll upright last. It starts 90 degrees
  from rest, canted 65 that way, so `raise` and `first_raise` store the gun on
  the far side, and they alone. A forced idle out of a raise kept through a
  sprint holster (while the gun comes up: sprint, Y, end the sprint, Y)
  therefore takes the gun the long way round, the rest of a full turn about
  its barrel while it settles: the barrel roll. At 8ms commands, a sixth of
  the way up, the gun is 86 degrees from rest when it is readied, turns 305,
  and passes the half turn 232ms later; half way up it is a quick flick (65
  degrees from rest, 295 turned, 80ms over on its side); five sixths up
  nothing turns, because a raise that ends before idle has half the weight
  hands idle a key on its own side again. Done at once the muzzle swings up to
  97 degrees off its line: the flip. A shot stops it (the table above), and
  Y, Y with no sprint, YY from rest, the glide and a sprint still on at the
  second Y go the short way. Only the gun's joint goes round: the hands blend
  the short way and meet it. MW2's own roll is in MW2's `spas12` pullout and
  its converter's tracks, which are in the game's fastfiles and in no
  repository read here; `draw.json` and `gun.json` are where Peace's is tuned.

## Tests

`dev/tests/weapon_pose_test.c` (in `run-loadouts`): `TestFlow`,
`TestSprintFlow`, `TestForcedIdlePicture`, `TestForcedIdleFromUnmovedEntry`,
`TestLoopWrapIsFinished`, `TestRaiseKeptThroughSprintHolster`,
`TestSprintReentry`, `TestLadderHeldPicture`, `TestSFPicture`,
`TestKnifeTracks` and `TestGunTracks`. The weights and the mix are worked out
by hand in the test (`ForcedIdleShare`, `TrackMix`) from the numbers above,
never by the code's own formula, and every picture of every forced idle is
compared with them from the shipped poses. 32 mutations of the rule were each
caught, and five more for the SPAS: never mixing tracks, a draw run backwards
mixing them, a draw run backwards carried by a sprint, a shot's fade keeping
MW2's mix, and a forced idle always taking the nearer side.
`dev/tests/spas_asset_test.py` checks what the SPAS's clips store (every key
on the side of the one before, the far side of idle exactly `raise` and
`first_raise` on the gun's joint) and that some of the gun is in view on every
frame of its draw and drop.
