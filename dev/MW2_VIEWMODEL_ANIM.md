# MW2's first-person weapon animation, read from iw4x.exe

How MW2 picks the animation on the gun, how it blends from one to the next,
and what Peace does with it: a cancelled holster is MW2's forced idle, and
the glide, the turn of a raise kept through a sprint holster and the tactical
knife's flip all come out of it.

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
- **The holster has to begin in the sprint.** The change skips its drop
  animation only while the sprint flag is on (0x57611E). With the sprint over
  (in the sprint's exit, which the change check takes, 0x578C0A-0x578C47, or
  the sprint ended on Y's own command, the sprint check being first), the
  change cuts to the drop animation, and Y back blends that drop.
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
| Sprint and Y first seen on one command, the gun at rest | the sprint check is first (0x44C4CA, then 0x44C4D7): the entry starts, and the change after it starts no animation | the retained layer plays the entry from its first frame, as far in as the holster is (`CG_WeapAnim_UpdateRetention`, `entry`); the state shows only the holster |
| Holster begun with the sprint over (in the sprint's exit, or the sprint ended on Y's own command) | cuts to the drop animation | the retained layer keeps what was on screen (the exit, the carry, or what the sprint was carrying) through the holster |
| Y back out of that holster | forced idle over the drop animation | forced idle over the kept clip, blended the short way even over tracks: its keys are not what MW2 would be adding (`CG_WeapAnim_BeginForcedIdle`, `standIn`) |

Still different, and why:

- **Peace never cuts.** "YY flows; it never snaps" is the owner's rule, so the
  places MW2 cuts are a short release from the pose on screen instead.
- **A swap begun in the sprint's exit.** MW2 cuts to the drop animation.
  Peace's retained layer keeps the exit through the whole holster (sprint
  ownership: a posture transition under way is carried, not replaced), so the
  gun plays its exit out and stands at rest until the next gun's raise takes
  the picture: it is never seen going down. Left as it is; only its forced
  idle changed (the short way, above).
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
model's forced idle is mixed MW2's way. Both conventions are Peace's. MW2's
converter is not in the executable, but what it wrote is in every zone file,
and that has now been read ("Reading MW2's animations", below): every key on
the side of the one before, and a clip's first key on the side of the joint's
rotation in its model's own pose. The generated guns' w >= 0 is that rule
wherever a joint's own pose is no rotation; the SPAS's zero for its gun is
not. What the executable shows is that its keys must be continuous and that
nothing aligns one animation to another.

- **The G19 with the tactical knife** (`dev/tools/build_g19.py`). Three
  joints after the gun's: the forearm (`support_arm`), the wrist under it
  (`support_wrist`), which carries the left hand, and the blade's own
  (`support_knife`), under the gun's root as MW2's `tag_knife` is under
  `j_gun`. The blade is placed as the owner placed it, forward from the pinky
  side of the hand, under the pistol hand, and every frame keys its joint
  into the hand: on the grip the wrist carries, turned as the wrist is. The
  wrist only pitches (`wrist_pitch`): 0 where it rests; in the draw out to
  -112, cocked back, as the hand comes into view, and home; in the sprint out
  to +100, the tuck (`sprint_pitch`), the other way. The wrist's zero is its
  rest, so the hand is on idle's side everywhere. The blade's zero, the pose
  its mesh is built in, is -178.7 from where it rests (`knife_zero`:
  `weapon.json`'s `support_knife`), so every clip stores the pitch it shows
  plus 178.7. Idle is stored at +178.7, just short of half a turn. A sprint
  clip never shows the hand quite at rest: the entry's first frame is already
  2.5 degrees into the tuck (`sprint_lead`), which is 181.2, past the half
  turn: its first key is written the other way, at -178.8, and the track runs
  on from there to -81.3, the carry. So the sprint's three clips store the
  blade on the far side of idle, all of them, the entry starting all but on
  idle's pose written the other way; the draw (out to +66.7 and back), the
  drop, the shot, the reload and the selector clips are on idle's side, and
  no other joint is ever on the far side (`check_knife_sides` stops the
  generator otherwise). That is the layout MW2's plain Desert Eagle has for
  `tag_knife` ("MW2's own long way round", below). Out of a sprint clip kept
  through a holster begun in the sprint, the forced idle takes the blade on
  round the way the tuck was taking it, the rest of a full turn, while the
  hand comes back the short way: measured through the real Pmove, 354
  degrees on the public macro's line, a command a frame at its own 57 a
  second (the gun READY three frames into the entry, the hand 6 degrees into
  its tuck); and at 8ms commands 343 with a sprint and Y on one command and
  the stick let go and Y back 80ms later (17 degrees in), 304 out of the
  entry's middle, 260 out of the carry: over some 500ms, no command taking it
  a sixteenth of the way round, the blade half a turn out of the hand on the
  way. Once the entry has run out under the holster (300ms) nothing is
  blended. With the sprint still on at the second Y, with no sprint (the
  drop), in a draw, and where the holster began with the sprint over, the
  blade stays in the hand. A shot takes it straight back. The sprint clips'
  side is Peace's choice, shaped to give that from MW2's mix, and
  provisional: see "MW2's own long way round", below.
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
  its converter's tracks, which are in the game's zone files and in no
  repository read here; `draw.json` and `gun.json` are where Peace's is tuned.
  The zero is Peace's invention, not MW2's rule for a first key (next
  section), so the shape of this roll is provisional until MW2's own SPAS
  clips are read from the owner's install.

## Reading MW2's animations

Which side of a rotation each key is stored on is data, and MW2's is in its
zone files (`zone\<language>\*.ff`), not in the executable. Two tools read it:

- `dev/tools/mw2_xanim.py SOURCE COMMAND` reads a `.ff`, an inflated zone or
  a dump report: `list`, `show CLIP`, `sides CLIP IDLE` (the frames on which
  CLIP stores a joint on the far side of IDLE's rotation), `mix CLIP IDLE
  --from FRAME --world JOINT` (MW2's forced idle begun while CLIP shows FRAME:
  how far each joint turns, alone and in the view model's space), `json`,
  `rule`, `check`, `mentions` and `catalog`.
- `dev/tools/mw2_animdump.ps1` is for the owner's machine: it finds the game,
  inflates its zones and copies out, as the game stores them, every animation
  and skeleton whose name fits one of `-Names` (`*` is any run of characters;
  a name with none is the start of a name) into `%TEMP%\mw2_animdump.txt`.
  The default names are the SPAS (`viewmodel_spas12*`), the view hands,
  every tactical knife and knife clip (`viewmodel_*_tac_*`,
  `viewmodel_*tactical*`, `viewmodel_*knife*`) and the USP
  (`viewmodel_usp*`). It also lists, by name only,
  every view model animation and skeleton in the zones it read (`catalog`),
  so the next thing to ask it for can be named exactly. The retail game's
  zones are in no repository; this is the only way its SPAS clips get read.
  **The report is the game's own data and this repository is public: it is
  attached to a session and read there, never committed.**

### The format

Layouts are IW4x's (`iw4x/iw4x-client` at `e6fbc4b`: `src/Game/Structs.hpp`,
and `src/Components/Modules/AssetInterfaces/IXAnimParts.cpp` and `IXModel.cpp`
for the order things follow in). How keys are packed is read from MW2's own
decoder in `iw4x.exe`.

- A zone file is 21 bytes of header (`IWffu100`, version 276) and one zlib
  stream. The inflated zone starts with the 0x28-byte `XFile`, then the asset
  list at 0x28: the count of script strings, their pointer array at 0x38 and
  the strings. Joint and note names are numbers into that list.
- A pointer that is 0xFFFFFFFF means its data follows in the stream. An
  asset's struct is followed at once by what its pointers name, in the order
  the loader takes them, with no padding.
- `XAnimParts` is 88 bytes: `dataByteCount` +4, `dataShortCount` +6,
  `dataIntCount` +8, `randomDataByteCount` +0xA, `randomDataIntCount` +0xC,
  `numframes` +0xE (the last frame's number: a clip is `numframes /
  framerate` long), `flags` +0x10 (bit 0: loops), `boneCount[10]` +0x11,
  `notifyCount` +0x1B, `randomDataShortCount` +0x20, `indexCount` +0x24,
  `framerate` +0x28, then ten pointers from +0x30. After it: the name; the
  joint names (a short each); the notes (8 bytes each); the delta part; then
  `dataByte`, `dataShort`, `dataInt`, `randomDataShort`, `randomDataByte`,
  `randomDataInt` and `indices`.
- The joints come in the order of `boneCount`: no rotation, a rotation about
  z with keys (2 int16 a key), a full rotation with keys (4), a constant one
  about z, a constant full one. A keyed track is its key count less one (a
  short in `dataShort`), its keys' frame numbers and its keys in
  `randomDataShort`. Then the translations, each naming its joint with a
  byte: keyed in bytes or shorts over a box of two float triples, constant,
  or none.
- The decoder is 0x656970 for clips of up to 255 frames, whose frame numbers
  are bytes in `dataByte`, and 0x657B20 for longer ones: there a track of
  fewer than 0x40 keys has its frame numbers as shorts in `dataShort`
  (0x657CE8), and a longer one a coarse table there, `((size - 1) >> 8) + 2`
  shorts, and its frame numbers in `indices` (0x657D30). The key lookup is
  0x654240 / 0x654320 and the translation 0x653FB0. A component is an int16
  over 32767 (the double at 0x719BB8), and the value between two keys is a
  straight line between them with no test of which of q and -q either is.
- `XModel` is 304 bytes: `numBones` +4, `numRootBones` +5, then pointers from
  +36. After it: the name, the joint names, each joint's distance back to its
  parent (a byte, the roots having none), its rotation from its parent (4
  int16) and its offset (3 floats).

The reader was checked on IW4x's own public zone, `zone/patch/iw4x_patch_mp.ff`
in `iw4x/iw4x-rawfiles` at `222ced6` (sha256 `74eeeb32...1901`), which is in
this format and holds 225 animations and 56 models: the view hands' skeleton
and whole sets of view model clips for the guns IW4x adds (AK-47, AK-74u,
M40A3, Dragunov, Beretta 393, the Desert Eagle with and without the tactical
knife, akimbo pairs, and a Black Ops 2 Peacekeeper it converted itself).
`check` decodes all 593 copies with nothing left over in any buffer, and 551
of them end exactly where the next asset begins. The SPAS is not in it.

### What the converter does

`mw2_xanim.py iw4x_patch_mp.ff rule`:

- 87,084 pairs of keys follow one another in a track; none is on opposite
  sides. A track never flips.
- The first key is not "w >= 0": 119 first keys have w below 0.
- The first key is on the side of the joint's rotation in its model's own
  pose: 10,746 on that side, 3 on the other, 10 within 0.02 of neither. The
  three are the Peacekeeper's sprint clips, the one gun here whose clips IW's
  converter did not write.

So two clips can only disagree where a joint is turned far enough from its
model's pose, or travels far enough inside one clip. Of the 77 pullout,
putaway and sprint clips there that have an idle to hold them against, 13
store some joint on the far side of that idle on some frame: the Desert
Eagle's tactical knife pullout (the knife, frames 0 to 4; below); the plain
Desert Eagle's three sprint clips (the same joint, in the clips of the gun
without the knife); akimbo sets (the UMP45's left-hand sprint clips hold the
right hand's `tag_weapon_right` and shoulder there throughout, its right-hand
sprint loop the right shoulder for 3 frames, the Beretta's left-hand sprint
entry and loop a thumb joint); and the Peacekeeper's three sprint clips. No
pullout or putaway of a single gun has any but the knife's.

### The view hands

`viewmodel_base_viewhands` has 66 joints: `tag_origin` > `tag_view` >
`tag_ads` > `tag_torso`, and under `tag_torso` the two shoulders and
`tag_weapon`. A gun's model has one root, `j_gun`. The clips move the gun
with `tag_weapon` alone: they leave `j_gun` with no rotation and no offset,
and nothing above `tag_weapon` turns in a pullout (the reading here is that
the gun's root hangs on `tag_weapon`; MW2's code for that was not re-read).
So the gun does not ride a hand, and a turn of the gun is a turn of
`tag_weapon`, which is no rotation in its model's own pose: its first key in
every clip has w >= 0.

### The gun's own joint is never on the far side at the start of a raise

Every gun's ordinary idle there holds `tag_weapon` at no rotation: the AK-47,
AK-74u, Dragunov, M40A3, Desert Eagle and Peacekeeper store none, the
tactical knife Desert Eagle's keys start at none and the Beretta 393's is a
fifth of a degree. (The akimbo idles and the AK-47's grenade launcher idle
hold it 8 to 15 degrees over.) With the converter's rule that makes a
pullout's first key, whose w is 0 or more, a key on idle's side, always. In
the 27 pullouts there w starts between +0.63 and +0.98 and never goes below
+0.63 anywhere in a clip: the gun comes up 25 to 102 degrees from where idle
holds it and never gets near a half turn from it.

| pullout | gun from idle on frame 0 | most in the clip | forced idle from frame 0 / 2 / 5 / 10 turns it |
| --- | --- | --- | --- |
| AK-47, AK-74u | 84 | 90 | 89 / 98 / 95 / 61 |
| M40A3 | 69 | 77 | 98 / 112 / 136 / 102 |
| Dragunov | 72 | 85 | 82 / 83 / 83 / 86 |
| Desert Eagle | 79 | 83 | 85 / 91 / 94 / 84 |
| Desert Eagle, tactical knife | 50 | 66 | 67 / 66 / 68 / 65 |
| Beretta 393 | 79 | 79 | 85 / 85 / 83 / 72 |
| AK-47, quick | 46 | 68 | 114 / 103 / 69 / 63 |
| M40A3, quick | 52 | 52 | 52 / 51 / 44 / 21 |

So in MW2 a forced idle out of a raise kept through a sprint holster turns
each of these guns the short way: by about how far the pullout still has it
from idle, more where the pullout's own path bends (it plays on while idle
takes the weight), 21 to 136 degrees in half a second, more the earlier it
starts. That is the same mix as the long way round; only the stored side
differs, and for a gun's own joint MW2's is idle's. Unless MW2's SPAS clips
break the pattern of every gun read here, MW2's barrel roll is this, out of
a pullout that starts far over, and not a joint on the far side. Peace's
SPAS gets its roll from a zero of its own that puts the gun's joint on the
far side for the whole early raise (about 300 degrees round); by this
evidence that is the wrong kind, and it is to be rebuilt from MW2's own
pullout once that is read.

### MW2's own long way round: the tactical knife's pullout

`viewmodel_desert_eagle_tac_pullout` (29 frames at 30) against
`viewmodel_desert_eagle_tac_idle`: the knife's joint, `tag_knife`, is stored
on the far side of idle for frames 0 to 4 (a dot of -0.19 on frame 0, 0 at
frame 5, +1.00 at the end), and nothing else is. MW2's forced idle begun
there (`mix --from`) turns the blade the long way, less the later it starts:

| forced idle from frame | stored dot | the short way | turned |
| --- | --- | --- | --- |
| 0 | -0.19 | 157 | 209 |
| 2 | -0.21 | 155 | 206 |
| 4 | -0.09 | 169 | 193 |
| 5 | +0.00 | 180 | 183 |
| 8 | +0.29 | 147 | 152 |
| 12 | +0.61 | 105 | 113 |
| 20 | +0.94 | 39 | 46 |

So the long way round is in MW2's own data, at the start of a raise, and
bigger the earlier: for a knife's joint, not for a gun's. Its sprint clips,
putaway, shot and reloads store nothing on the far side of idle.

That is the Desert Eagle's, and its pullout comes round to idle's side by
frame 5 and ends on idle's own keys: a forced idle there only makes, sooner,
the turn the pullout was making anyway. The owner's rule is that MW2's tac
flip is the USP's, not the Desert Eagle's. No public zone or raw file holds
the USP's tactical knife clips (of the 281 view model animations IW4x's
public zone names, none is a USP's; its raw files have weapon files for the
akimbo USP only), so they have not been read.

Two things are public. One is how the plain Desert Eagle's clips hold the
same joint: its idle 1.3 degrees short of half a turn from the joint's own
pose, and its three sprint clips just past it (the entry's first frame 1.2
degrees past), so on the far side of idle on every frame. The other is the
input, as the community's own macro presses it with the pistol out
(`Tacflip` in the public config `Quikkster/FableAzza`, "MUST BE ON 57 FPS
CAP"): `+forward; +breath_sprint; weapnext; wait 5; -forward;
-breath_sprint; weapnext`. That is a sprint and a holster pressed on one
frame, then the sprint ended and Y back.

What commands that makes is in MW2's client, read in the executable (the
function names here are Quake 3's for the same jobs):

- The frame runs the command buffer twice (0x47DF95, and 0x47DFD5 after its
  second event loop). Before each line, a run that finds `wait`'s count
  above 0 takes one off it and stops (0x6096E0, 0x6097A2; the count is the
  command's argument, 0x4969F0): the run that ran the `wait` takes the first
  one off. Key events are handed out by the event loop (0x43D140, its case
  1), and the frame cap's wait is a loop around the first one (0x47DD80), so
  a key pressed while a frame is drawn or the cap waits is run by the next
  frame's first run, and what follows `wait 5` by the second run two frames
  later. (A key that falls between a frame's two event loops is run by its
  second run, and the rest three frames later.)
- A selection reaches the command a frame after a button pressed with it.
  The frame's command is built inside the cgame's frame (0x486BE4, through
  0x4A87C0, to `CL_CreateNewCommands` 0x5A6E30; its `CL_FinishMove`, 0x5A66E0,
  stamps the weapon from the client's copy, 0xB2F87C), and only after it does
  that frame hand the cgame's selection (0x863F7C, which is what `weapnext`
  writes, 0x48BBBE) to the copy (0x486EC4, the call at 0x4EB3B0 to
  0x4CA5E0).

So the four commands are one a frame: the sprint starts, the holster begins
(the entry a frame in), the stick is let go, which ends the sprint, and the
pistol is named again, READY three frames into the entry, 53ms at that cap.
Under MW2's code that is a forced idle out of the sprint entry, kept through
a holster begun in the sprint. Peace's client has both orders (they are
ioquake3's: the buffer twice a frame with the same `wait`, the selection
handed over in `CG_DrawActiveFrame` after that frame's command), so the same
line presses the same commands there, and at another frame rate `wait N`
puts the third command N / 2 frames, rounded down, after the first.
Peace's G19 therefore stores its blade as the plain Desert Eagle
stores `tag_knife`, on the far side of idle through its three sprint clips
and nowhere else, which under MW2's mix turns the blade a full turn on that
input. It is an inference from another gun's layout and a macro's input, not
the USP's own keys: provisional, to be rebuilt from the USP's clips once the
owner's install has been read (the dump's default names bring every
`viewmodel_usp*` clip).

### What is still unread

MW2's SPAS clips: `viewmodel_spas12_HB_idle`, `_HB_pullout` (the raise and
the first raise), `_HB_putaway`, `_HB_pullout_quick`, `_HB_putaway_quick`,
`_HB_sprint_in`, `_HB_sprint_loop`, `_HB_sprint_out`, `_HB_fire`,
`_HB_rechamber`, `_HB_reload_in`, `_HB_reload_loop`, `_HB_reload_out`,
`viewmodel_spas12_ADS_up` and `_ADS_down` (names from IW4x's `spas12_fmj_mp`),
and the model `viewmodel_spas12`. They say how far over the SPAS's pullout
starts, about which axis, and how it comes home: the roll's whole shape. From
the owner's machine:

```
powershell -ExecutionPolicy Bypass -File dev\tools\mw2_animdump.ps1
```

then `python3 dev/tools/mw2_xanim.py mw2_animdump.txt list`, `sides
viewmodel_spas12_HB_pullout viewmodel_spas12_HB_idle` and `mix ... --from 2
--world tag_weapon`.

The dump's work is C# inside the script (PowerShell 5.1 builds it, C# 5). It
was built with mono and run on the public zone: the same report at four
window sizes, so assets that straddle a window are whole; the reader decodes
its report to the same JSON, byte for byte, as it decodes the zone itself;
its list of names is the zone's own (236); a game folder is found by the
drive search, and both forms of Steam's library file are read. The registry
lookups and the few lines of PowerShell around the C# were not run in this
environment, which is not Windows and has no PowerShell. The report is a line of
sizes, a deflated stream of records in base64 (`Z` a zone's name and script
strings, `A` an asset's bytes with its place, `C` the names of every view
model animation and skeleton, `N` the log) and `END`; it holds zone file
names and game data only, no path and nothing of the machine. A name it finds
in no animation or model it knows is copied with what surrounds it
(`mentions`: a weapon's list of its clips is one), so a layout that differs
in the retail zones can still be read from one run. The first name is the one
that must be found: the zones every multiplayer map loads are always read,
and the rest only until that name has given an animation.

## Tests

`dev/tests/weapon_pose_test.c` (in `run-loadouts`): `TestFlow`,
`TestSprintFlow`, `TestForcedIdlePicture`, `TestForcedIdleFromUnmovedEntry`,
`TestLoopWrapIsFinished`, `TestRaiseKeptThroughSprintHolster`,
`TestSprintReentry`, `TestSprintWithHolster`, `TestLadderHeldPicture`,
`TestSFPicture`, `TestKnifeTracks` and `TestGunTracks`. The weights and the mix are worked out
by hand in the test (`ForcedIdleShare`, `TrackMix`) from the numbers above,
never by the code's own formula, and every picture of every forced idle is
compared with them from the shipped poses. 32 mutations of the rule were each
caught, and five more for the SPAS: never mixing tracks, a draw run backwards
mixing them, a draw run backwards carried by a sprint, a shot's fade keeping
MW2's mix, and a forced idle always taking the nearer side. Seven for a
holster begun with the sprint over (the stand-in ignored, always or never
set where a holster begins in a retention or with one, passed for the move
layer, or dropped at the call), and four for a sprint and Y on one command
(the rule off, a holster already shown, the entry's first frame, the
holster's elapsed time).
`dev/tests/spas_asset_test.py` checks what the SPAS's clips store (every key
on the side of the one before, the far side of idle exactly `raise` and
`first_raise` on the gun's joint) and that some of the gun is in view on every
frame of its draw and drop.
