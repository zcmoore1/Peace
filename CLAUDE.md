# Peace

CoD-style total conversion on ioquake3.

## Build command — give the user EXACTLY this, never reworded, never varied

```
cd /d C:\Users\ZackI\Desktop\OneManIW\ProjectPeace\dev2\Peace
cmake --build out\build\x64-Debug --clean-first
```

Run it in the **x64 Native Tools Command Prompt for VS**. Always include the
`cd`. Do not substitute paths, drop `/d`, or make `--clean-first` conditional —
the user asked for this block verbatim.

When a pull is also needed, put `git pull origin <branch>` between the two lines.

The owner builds with MSVC; Linux GCC builds and tests do not see its
preprocessor. **Define every negative constant in parentheses**
(`#define MINS_Z (-24)`): MSVC pastes a sign written against a bare negative
macro inside a macro argument into one token, so `VectorMA( a, -MINS_Z, b, c )`
with `-24` became `--24` (error C2105, '--' needs l-value) where GCC builds.
`gcc -E -traditional-cpp` substitutes text the same way and shows it.

## Branches

- `dev` — **the development branch.** Work here and pull from here. It grew
  out of `dev-gpt-usereload` (MW2 use/reload, movement, quick actions, throwing
  knife and sea lion, GPT's class menus, perks, attachments and M300, S&D,
  ladders, Semtex) and took in the standalone boot check and the generated maps
  from the older branches.
- Merged into `dev` and retired, safe to delete (their history is all in `dev`): `dev1`,
  `dev2`, `dev3`, `dev3b`, `gptbranch`, `dev-3b-gpt`, `dev-gpt`,
  `dev-gpt-usereload`, `feature/nested-class-menu`,
  `integration/usereload-class-menu`, `claude/barrel-roll-dev` (MW2's forced
  idle, the barrel roll, the zone-file reader) and `codex/g19-tactical-knife`
  (the G19's Tactical Knife; its wrist blend in cgame was left out for the
  flip that comes out of the clips).
- Kept as history, superseded: `dev2-standalone` (its `fs_checkPak0` skip is in
  `dev`), `dev-claude` (an earlier S&D; its `peace_sd` map was regenerated for
  `g_snd.c` in `dev`) and the early `claude/*` prototypes (the `dm_outpost`
  source and map tools from `claude/quake3-mod-maps-67wm8k` are in `dev`).
  `main` is still the initial commit.

## Config files

Both go in `out\build\x64-Debug\Debug\baseq3\`:
- `dev/peace-autoexec.cfg` → rename to `autoexec.cfg`
- `dev/peace-gamepad.cfg` → copy as-is, keep the name (autoexec execs it by name)

`assets/baseq3/peace-macros.cfg` is already there after a build (`exec
peace-macros`): the public MW2 trick binds under Peace's button names, each in
a variable of its own name, the classes they need (`vstr class_<name>`, then
respawn) and `com_maxfps 57`, the rate they count frames at. A line goes
under the class it needs. The macro tests read that file: change a line or a
class there and in `dev/tests/macro_player.h` together (`dev/MACROS.md`).

The stance binds are MW2's (owner's decision). PC (MW2's
`default_mp_controls.cfg`): SPACE `+gostand` (stands up; jumps only when
standing), CTRL `toggleprone`, `c` `togglecrouch` (a toggle now, not a held
crouch). Pad: RS `+stance` (MW2's Tactical stance button: tap to crouch or
stand, hold `cl_stanceHoldTime`, 300ms, to go prone or up from prone), A
`+gostand`. `+movedown` and `+prone` are MW2's held crouch and prone, unbound;
`+moveup` raises one stance, then jumps. The q3_ui controls menu has MW2's PC
rows and defaults (attack on MOUSE1). `cl_debugButtons 1` also prints the
command a `+stance` hold fired in and each change of a command's stance bits.
See `dev/STANCE.md`.

## Diagnostics

- `qconsole.log` and `peacedump.txt` land in the **homepath**, not the build dir:
  `%APPDATA%\Quake3\baseq3\`
- Logging defaults to `logfile 2` (unbuffered, survives a hard crash) and
  appends, with a `===== session started` banner per run.
- `peacedump` prints the full weapon/loadout state. `F11` = `peacedump; condump`.
  Its `clock` line is the client's clock against its snapshots: the frame's
  time, the last command predicted, the next snapshot and the newest one read.
  On your own host at 57 a second the newest is 65ms ahead on the frame it is
  read (MW2's snapshot interval and 16), up to 82 while the clock drifts back
  after a server frame that came a frame early, and a frame's length less on
  each frame after; a command is the frame's length, one in three a
  millisecond off (`dev/MACROS.md`, "How often a line lands").
- In-game: `cg_weaponDebug 1`, `g_debugMove 1`, `devmap <map>` (not `map`).
- `cl_debugButtons 1` prints which command each X (use/reload) and RT press
  went out in. X must go out a command before RT for a fake bullet.
- `dev/tools/play_bind.py` (Linux, `xvfb-run`) plays one bind line, or any
  text given it, in the real game with no screen and keeps a picture and a
  `peacedump` of every command (`dev/MACROS.md`, "Watching a line in the real
  game"). Use it to see a picture the pose tests only measure; it writes only
  into the scratch directory it is given.
- `spawndummy [red|blue]` (server console) adds a stationary training dummy on
  any map. It needs no bot AI and no `.aas` file — Peace's maps have none, and
  botlib refuses a map without one. The mark is the `peace_dummy` userinfo key,
  so it survives `map_restart`. In team games it joins the named or smaller
  team, which makes S&D testable alone: `team red`, then `spawndummy blue`.
  `pers.isDummy` survives `ClientSpawn`'s clear/restore; putting the flag in the
  transient part of `gclient_t` loses it on the very first spawn and every round.

## MW2 evidence (owner's rule)

"Do what MW2 does" means MW2's own code. Read it in the MW2 multiplayer
executable (IW4x's `iw4x.exe`, unpacked; IW4x's source gives the addresses,
struct layouts and names). CoD4's decompile is only a labeled fallback, never
proof of what MW2 does. **Permanent rule: absolutely no copying iw4L unless
the owner explicitly instructs it.** Do not read it, cite it or use it as a
source for MW2 behaviour; the owner rejects it.

MW2's animations are data, not code: every clip's keys, which of q and -q each
is stored as, and the skeletons are in the game's zone files
(`zone\<language>\*.ff`), not in the executable. `dev/tools/mw2_animdump.ps1`
copies them out of the owner's own install and `dev/tools/mw2_xanim.py` reads
that report, or a `.ff`, and works out MW2's mix of any two clips
(`dev/MW2_VIEWMODEL_ANIM.md`, "Reading MW2's animations"). What has been read
so far: IW4x's public zone, which holds the Desert Eagle's clips under MW2's
own names (with and without the tactical knife) and CoD4's guns; and, from
the owner's install, the game's unsigned zones, which hold the tactical
USP's clips (`viewmodel_uspmgs_*`, the ones multiplayer's `usp_tactical_mp`
names) and single-player's SPAS clips (`viewmodel_spas12_*`). Multiplayer's
SPAS clips (`viewmodel_spas12_HB_*`) are in the signed zones (`IWff0100`),
which the dump tool reads since that first run (`dev/tests/mw2_zone_test.py`
holds the layout); they wait for the owner's next run, which also asks for
the Intervention's clips (`viewmodel_cheytac*`: the M300's draw waits for
its pullout). The report is the
game's data and this repository is public: read it in a session, never
commit it.

## Design invariants — do not violate

- **Words (owner's rule).** Say "command" for one run of Pmove: the user
  command the client sends each frame (every 8ms at 125fps); never "think"
  for it (the owner does not use the word). Pmove runs a command longer than
  66ms, or longer than `pmove_msec` with `pmove_fixed`, as several steps; say
  "Pmove step" only where that matters. Quake's think names (`ent->think`,
  `nextthink`, `G_RunThink`, `ClientThink`, ...) stay. "SF" is the
  G19's select-fire switch and "SF NAC" a NAC out of it; never "the switch"
  for it (a weapon switch is a weapon change). Keep the code identifiers that
  already exist (`ASEQ_SELECT_*`, `G19_SWITCH_MS`, `bgnotes_g19_switch`, ...).
- **The NAC is not code.** It emerges from ordering in `PM_Weapon`: a holster
  ALWAYS stamps a real time from `BG_HolsterTime`, `WNOTE_MAG_IN` zeroes `weaponTime`, and a
  transition whose lock is already spent finishes that command and `return`s —
  before the queued clip fill. Never add `if (nac)`, a NAC-named function, a
  special state, or a zero drop time. (One gun changing firing mode is not a
  holster: its times are MW2's `altDropTime` and `altRaiseTime`, and MW2's
  data makes that drop 0. See the M16 entry under "Adding a weapon".)
- **Two clocks, kept separate.** `weaponAnimTime` counts UP and is what notes
  fire off; `weaponTime` counts DOWN and is only a busy lock. Never derive note
  times from `weaponTime`.
- **Reload never resumes.** It always restarts from 0. No partial-reload state.
- **Animation ownership is generic.** Sprint preserves a running non-reload
  action; a holster keeps that source through its whole duration, including a
  ladder holster. One-shots finish and hold their endpoint; loops keep playing.
  An ordinary sprint entry still reverses into its exit within its own layer;
  a sprint on again during the exit lets the exit finish (MW2's sprint check
  does nothing in SPRINT_DROP, 0x5780F4-0x578107), and the entry, on the
  command after the exit's last, starts at its ready pose, where the exit left it.
  Returning the requested slot releases the retained picture through the same
  cancellation used for any drop. No named-glitch branch, weapon-specific
  retention list, zero lock, or separate glide state. Reloads and quick actions
  cannot own a retained layer. Cgame must never confer gameplay readiness.
- **YY flows; it never snaps (owner's rule).** Every raise and drop starts from
  the pose on screen. A holster that interrupts an unfinished draw plays that
  same draw back down, fitted to `BG_HolsterTime`; a gun at rest fades into its
  drop. When YY cancels a holster, gameplay is `WEAPON_READY` at once and the
  picture is MW2's forced idle (next). A raise whose lock runs out ends on its
  last frame and hands to idle with the 40ms crossfade. A shot cuts a forced
  idle immediately, and one is never a retained sprint source. It holds no
  lock and is not a gameplay state. `TestFlow` drives it through the real
  `PM_Weapon`.
  The one drop that does not flow is MW2's, kept for a correction after
  which prediction puts down a gun other than the one you were shown (a gun
  change taken back, as in the skree, or a knife or equipment taken back with
  the gun then going down; owner's choice 1b; "The gun never un-plays an
  action it showed", below): the picture is showing another gun, so there is
  no pose of this one to flow from.
- **A cancelled holster is MW2's forced idle (do what MW2 does; it replaced
  the eased return and the sprint-exit glide, both Peace's own until MW2's
  was read).** MW2's change
  check readies the gun and asks its viewmodel for a forced idle
  (`PM_Weapon_CheckForChangeWeapon`, 0x578D0E-0x578D46).
  `WeaponRunXModelAnims` (0x59B5E0) then starts idle over 0.5s if any weapon
  animation has not finished, and at once if all have (`XAnimHasFinished`,
  0x4166B0: at its end, or a loop on the update that wrapped it);
  `StartWeaponAnim` (0x59B270) gives every other animation a goal weight of 0
  over that time and a rate of 1, and each weight goes to its goal in a
  straight line (`XAnimUpdateInfoInternal`, 0x652B50), a weight of exactly 0
  starting at 0.001 of its goal (0x652380). So what was on screen is not
  stopped: it plays on at its authored speed while idle takes its weight.
  `CG_WeapAnim_BeginForcedIdle` is that, for whatever clip the cancelled
  holster was showing: its drop, the draw it reversed (still running down),
  or what the retained layer kept through a holster begun in a sprint (MW2
  starts no drop animation while sprinting, `PM_BeginWeaponChange` 0x57611E):
  the sprint carry, which keeps looping, a sprint entry, a shot, or a
  raise the sprint never took. A sprint and a holster first seen on one
  command, the gun at rest, is that too: MW2's sprint check comes before its
  change check (`PM_Weapon`, 0x44C4CA and 0x44C4D7), so the entry starts and
  the change after it starts no drop animation, and the retained layer plays
  the entry from its first frame, as far in as the holster is. Two pictures
  are Peace's stand-ins for the drop animation MW2 cuts to (owner's rule: no
  cut): the draw run back down by a holster that interrupts it, and a clip
  the retained layer keeps through a holster that began with the sprint over
  (Y in the sprint's exit, or the sprint ended on Y's own command; MW2 skips
  the drop animation only while sprinting). Both are treated as that drop:
  their forced idle goes the short way even over tracks (next), where
  the drop animation would stand on idle's side: the same sum, each joint
  added on the side nearer idle's as the forced idle begins and on that side
  from then on (`MIX_SIDE_PICK`, then held; taken again on every frame, the
  nearer side changes where a clip that is playing on passes half a turn from
  idle, as the SPAS's pullout does, and the picture jumped there). A sprint
  begun in the
  reversed draw's holster leaves it going down (the retained layer never
  carries a draw run backwards; MW2's sprint check does nothing in DROPPING,
  0x578060). One-shots stop at their end and hold it. A
  clip that has finished is not blended and is let go as any finished clip
  is. Whatever else then takes the picture (another holster, a sprint's
  entry, a reload) starts over, as MW2 starts every animation but idle with
  no transition; Peace releases it from the pose on screen (the 100ms pose
  release) where MW2 cuts, and a shot fades it out over the move layer's
  40ms, each rotation of that fade added on the side nearer the shot's, taken
  on the shot's own frame and kept (`CG_WeapAnim_MixTracks`'s `flip`): MW2
  cuts to the fire animation, so a turn the forced idle was making is not
  made. A sprint still running through the swap still requests sprint: YY
  readies the gun on its command and the next command lowers it again (MW2's
  double-tap cancel comes after its sprint check, 0x44C4D7), so the blend is
  only seen once the sprint is over (a fresh press, aim, letting go of
  forward); a pump or bolt still owed is worked first, from READY on the YY
  command. The ladder's lowering goes with the drop's weight. In the air the
  picture uses the same sprint weapon states; whether a sprint starts, goes
  on or ends there is the MW2 sprint rule below (holding jump ends one).
  The glide is this out of the carry; never add a glide state, an exit
  played for it or a second return rule. `dev/MW2_VIEWMODEL_ANIM.md` has the
  whole trace.
- **The turns emerge from the mix; nothing names them.** MW2 mixes weighted
  animations by adding each one's rotations, normalized and times its
  weight, with no test of which of q and -q a rotation was stored as
  (`XAnimCalc`, 0x659060; the merge, 0x6565F0). Two animations that store a
  joint on opposite sides are therefore mixed the long way round: through
  the rest of a full turn. An animation is exported knowing nothing of any
  other, so a joint turned about half way round (w near 0) lands on either
  side by where its first key falls. `CG_WeapAnim_MixTracks` is that sum,
  used for a forced idle (MW2's only blend) of a model whose clip config has
  the line `tracks`: its exporter wrote every key on the side of the one
  before and chose each clip's first key by its own rule. The generated guns'
  (`dev/tools/build_m40a3.py`, `tracks`) writes the first key with w >= 0; the
  SPAS's baker (`dev/tools/build_spas_sprint.py`, `tracks`) within half a turn
  of where idle's first frame holds the joint. Every other blend, and every
  model without the line, is Peace's, the short way (the two stand-ins for
  the drop, above, are that sum too, taken on the side nearer idle's).
  Both of the owner's turns are MW2's own, read from its clips
  (`dev/MW2_VIEWMODEL_ANIM.md`, "MW2's SPAS and tactical USP"), and they are
  one thing: a forced idle out of a raise kept through a holster begun in a
  sprint (the gun coming up: sprint, Y, end the sprint, Y), where the pullout
  stores a joint on the far side of idle.
  The G19's tactical knife: the blade has a joint of its own
  under the gun's (`support_knife`, as MW2's `tag_knife` hangs under
  `j_gun`), keyed on every frame into the left hand, which hangs on the wrist
  (`support_wrist`; the placement is the owner's, `weapon.json`'s
  `support_wrist`). The blade's zero is just short of half a turn from where
  it rests (`build_g19.py`, `knife_zero`; `weapon.json`'s `support_knife`),
  and the draw starts with the wrist cocked right over, past that half turn:
  so `raise` stores the blade on the far side of idle on every frame and ends
  in idle's hold written the other way, and every other clip (the holster,
  the sprint's three, the shot, the reload, the SF's), and every other joint
  in every clip, is on idle's side. That is how MW2's tactical USP stores
  `tag_knife` (`usp_tactical_mp`'s `viewmodel_USPMGS_pullout`: the far side on
  every frame, 132 degrees out on the first; its putaway, its sprint's three,
  its shot and its reload store nothing there). So the tac flip is the
  pistol's draw kept through a sprint holster: the forced idle takes the
  blade on round the way the cock took it, the rest of a full turn, out of
  the hand and back into it, while the hand under it comes home the short
  way; the later in the draw, the later and faster the turn, and once the
  draw would end before idle has half the weight nothing turns. The draw and
  the holster are authored over the lengths of MW2's pullout and putaway
  (`raise_clip_ms` 933, `drop_clip_ms` 1000) and fitted to their 550 and 449,
  as MW2 fits its clips (`GetWeaponAnimRate`, 0x59B1F0): a forced idle lets a
  clip run on at the speed it was authored at. The community macro's line
  (`+forward; +sprint; weapnext; wait; -forward; -sprint; weapnext`) pressed
  with the pistol at rest keeps the sprint's entry, which turns nothing;
  pressed while the pistol is still coming up, its sprint lands in the draw
  and the blade goes round. A forced idle out of a sprint clip, a holster
  begun with the sprint over (above), a sprint still on at the second Y, Y, Y
  with no sprint and Y, Y from rest all leave the blade in the hand.
  The SPAS's pullout (`assets/source/spas12/draw.json`: Peace's own keys on
  the path of MW2's `viewmodel_spas12_pullout`) brings the gun up from behind
  the right shoulder, upside down and pointing back, over the top and down
  into idle's hold, more than half a turn in all, turning about the grip,
  where the gun's joint is (`gun.json`). The gun's joint passes half a turn
  from idle's hold an eighth of the way up `raise` and `first_raise` and is
  stored on the far side from there to their end, which is idle's hold
  written the other way (MW2's passes it between frames 3 and 4 of 32 and
  ends the same way), and in `drop`'s last frames; no other joint ever is. So
  a forced idle out of a raise kept through a sprint holster (the owner's
  barrel roll), begun after that eighth, takes the gun the rest of a full
  turn, READY from the second Y's command. The gun hangs about where the
  raise has it while the raise has the weight, and the turn is made around
  the moment the two weights are level, about whatever axis the raise has
  the gun turned about by then: early, the swing (the muzzle over the top:
  the flip); from a quarter of the way up, the cant about the barrel (the
  roll). The later, the less there is to see: half way up the turn is over
  within a frame, and once the raise would end before idle has half the
  weight, about three quarters of the way up, nothing turns; in the raise's
  first eighth, the gun still behind the shoulder, it comes home the way it
  went; a shot stops it (above); and Y, Y with no sprint, a sprint
  begun after the first Y, a sprint ended on the first Y's own command (a
  holster begun with the sprint over, above), YY from rest, the glide and a
  sprint still on at the second Y go the short way. No arm joint passes half
  a turn, as in MW2's clips: the gun turns in the hands. The pullout starts
  off the screen, as MW2's does; on the public bind's timing the gun is on
  screen 68ms after the second Y and does not leave it again. The earliest
  rolls still take it out of the bottom of the view for a few frames (48ms a
  sixth of the way up): an open gap against the owner's rule (the SPAS never
  leaves the screen completely), and not MW2's, whose own gun under its own
  mix never leaves the view once it has come on. The cause is the hold, not
  the path: the pack's model rests 7.7 units nearer the eye than MW2 holds
  its SPAS, its grip below the view, and its arms are too short to be moved
  out to MW2's hold ("Known SPAS gaps"). Never
  add a knife, roll or flip state, a turn weight, extra turn
  poses or a weapon id to cgame for any of it; a gun's turns are its clips.
  `weapon_pose_test.c`'s `TestKnifeTracks` and `TestGunTracks` press only the
  buttons. What was read of the SPAS is MW2's single-player set; multiplayer's
  `spas12_mp` names `viewmodel_spas12_HB_*`, in the signed zones, which
  `dev/tools/mw2_animdump.ps1` now reads: hold the path to that set once the
  owner has run it again, and do not tune the roll further before then.
- **Base-action releases preserve the last picture.** Fire/bolt/reload completion
  and interruption into a holster use a 100ms pose release in native and
  frame-only rendering. It never overlays a forced idle with a second
  transition, and it is what releases whatever takes the picture from one;
  a new shot cancels it. Stereo eyes share one cosmetic clock.
- **Bolting is a state, not a phase of firing.** `WEAPON_FIRING` is the shot;
  `WEAPON_BOLTING` is the action being worked. "Bolting" covers bolt, pump,
  cock and lever — they differ only in cycle length and note placement, never
  in code — and the SF (the G19's select-fire switch; owner's rule, the SF
  NAC; Peace-only, MW2 has no selector): the selector's press starts it from 0 on
  its own segment (`ASEQ_SELECT_AUTO`/`_SEMI`, `bg_weaponSelect`; the
  segment's length is `BG_ActionLength`, read wherever the action's end is),
  its close note is the click, and what that note closes is the slot's mode,
  committed in step 4 beside the chambering. Nothing is owed by an SF: one
  taken out of the gun's hands before the click is lost, and step 4d never
  starts one, so nothing of it is worked again. A reload cancels it at once,
  as it cancels a pump (owner's rule). It cannot fire, it cannot be
  sprinted out of, and it CAN be holstered out of. Sprint is MW2's `PM_Weapon_CheckForSprint` (iw4x
  0x578060), which does nothing while the gun is FIRING or RECHAMBERING;
  the sprint flag, speed and meter run as usual (MW2's sprint gates never
  test those states). With the trigger let go, MW2's shot ends READY owing its
  action at the end of its last command (`ShouldBeFiring`, 0x576D99-0x576DA3),
  and on the next command
  every check, the sprint's included, comes before `CheckForRechamber`
  (0x575a30, which starts the action only from READY, 0x575B77), so a sprint
  on by then takes the READY gun and the action stays owed: step 4d works all
  of it once the gun is back up (a deferral, never a cancel). The shot's last
  command is the one its clock reaches `WNOTE_BOLT_OPEN` (`PM_ShotOver`): still
  FIRING, it does not lower, and step 4f leaves it READY at that note
  (`BG_ShotAwaitsAction`, which cgame reads to keep the one fire clip on
  screen); the next command lowers before step 4d can start the action. Once
  the action is under way step 1b never lowers `WEAPON_BOLTING`: you run
  while it finishes and the gun lowers the command after step 4c ends it,
  chambered. A knife waits for `WNOTE_BOLT_CLOSED` (MW2's knife refuses the
  rechamber's pending bolt-close delay, 0x577734, and the command a delay runs
  out on, 0x5776ED): a press before it, or on it, is lost, one after it cuts
  the tail short; the shot and its READY command take one. The test is the
  close note still ahead of the action's clock (`PM_ActionOpen`), which for a
  pump or bolt is exactly its debt, and for the SF its click. It
  ends on the anim clock, never on the lock. A reload is taken at once out
  of the shot, its READY command or the action, as MW2's
  `PM_BeginWeaponReload` accepts READY, FIRING and RECHAMBERING (owner's
  rule: shoot and reload with no delay); the fire cycle is simply abandoned,
  its debt still owed. An empty gun reloads itself once the shot is over, on
  its READY command (MW2's auto reload refuses FIRING), never out of the shot,
  unless the trigger is still down from the shot (below); a gun with no fire
  clip, whose shot ends as its lock runs out, the command after that one, or on
  it with the trigger held (MW2's FireWeapon ammo check, 0x5770C0); a burst
  gun on that command whatever the trigger, out of its cooldown's READY.
- **A single-shot gun fires once a pull of the trigger (owner's rule: do what
  MW2 does).** MW2's fire is a level test of the trigger (`ShouldBeFiring`,
  0x576CC0); what stops a held trigger is the lock `PM_WeaponTimeAdjust` puts
  on the command a state's time runs out (MW2's `PM_Weapon_WeaponTimeAdjust`,
  0x5789DD-0x578B71), before anything else of the command: with the trigger
  down, the pull's shots all fired (`BG_ShotLimitReached`, MW2's
  `ShotLimitReached` 0x5769E0, on the gun's fireType from `BG_WeaponFireType`,
  and `ps.weaponShotCount`, MW2's counter, which every shot but a full-auto one
  adds to, capped at 4, 0x576F93-0x576FC5, and a reload zeroes, 0x575EFE), the
  command still naming the gun and a round in its magazine, the gun's time
  becomes 1 (0x578AE6): the shot's end, the action's end and the knife's end
  leave the gun READY, any other state (a raise, the sprint-out, the ladder's holster) keeps its
  state, and the 1 runs out on the next command, which asks again. A command that
  asks with the trigger up zeroes the count. So the SPAS, the M300 (as the
  Intervention) and the Masterkey, Single Shot in MW2's files, are READY
  under the lock on the shot's last command with the trigger held, and step 4d
  starts the action from that READY on that same command (MW2's
  `CheckForRechamber` takes READY with no weaponDelay, 0x575B07-0x575BA9):
  the bolt and the end come a command sooner
  than with the trigger let go, the READY command after the shot exists only
  with the trigger let go, and the gun fires nothing until the trigger has
  been let go: let go on the action's last command and pulled on the next, it
  fires on the command a let-go trigger would have, so holding gains nothing
  (`dev/tests/trigger_test.c`). The action's end is READY at the top of its
  command (MW2's FinishRechamber, 0x578B06-0x578B0F), before that command's
  notes: a close note crossed on the same Pmove step (a tail after it no
  longer than the step: the SPAS's 18ms, at many command lengths from 26ms
  on, or a hitch) neither gives the lock away nor pays the action, as MW2's
  `CheckForRechamber` pays only a gun still RECHAMBERING (0x575ABD-0x575ACC);
  the READY gun, still owing it, works the whole action again from step 4d
  (0x575B07-0x575BA9), and keeps doing so on each such command while the
  trigger is held. Its delay ran out all the same (0x578B7B), so a knife
  pressed there is lost (`PM_Weapon` reads the delay before the lock;
  `TestHeldEndOnTheBolt`). With the trigger let go, that step's close note
  pays the action and step 4c ends it, and the command is over: a trigger
  pressed on it fires on the next (MW2's `CheckForRechamber` returns 1 for a
  delay that ran out, 0x575B51-0x575B6B, and its hand step returns before its
  fire check, 0x57946E; a reload asked for on it is still taken, its check
  coming first; `mnac_test.c`'s `TestSharedStep`). Full auto (the
  machinegun's `m4_mp`, the rocket launcher's `rpg_mp`, the Quake 3 guns) is
  never locked, and each of its shots is given its whole time on the command the
  last one's ran out (MW2's `StartFiring` assigns `iFireTime`, 0x576E9C-0x576E9F,
  after the crossing dropped the overshoot, 0x578B71): held, it fires every
  ceil(fireTime / msec) commands. That crossing drops the overshoot in every
  state the lock does not take, not only before a shot: a raise (the quick
  raises included), a ladder's holster the lock does not take and equipment's prepare all end with
  no time over (MW2 never leaves a weaponTime below 0), and the state after
  each starts its whole time. (The knife's time is MW2's one meleeTime, or
  meleeChargeTime, from the press, so its draw's overshoot carries into it:
  its draw is MW2's meleeDelay, or meleeChargeDelay, no crossing,
  `PM_WeaponTimeRanOut`.) The fire type is data (`bg_weaponFireType`, and the generated
  guns' `fire_type` in their `weapon.json`); never test a weapon id for it.
  The lock is only the time, so whatever zeroes it lets a held trigger fire:
  YY's return, the gun's return after equipment (MW2's offhand states are
  never locked, 0x578A94), a reload; the count is the hand's, so a
  single-shot gun swapped to with the trigger still down from another's shot
  waits in its raise. With the trigger down on the last command of a last
  round's shot (let go and pulled again in the shot is the same: a level
  test), nothing is locked (no round): with a reserve the reload starts out of
  the shot on that command, the action owed (MW2's `CheckFiringAmmo`,
  0x5770C0), and with nothing anywhere and nowhere to go it dry-fires there
  (below). Never add a
  semi-auto flag, a trigger-release latch or a weapon-named branch: the
  count, the fire type and the time are the whole rule (a burst gun adds
  MW2's own pending pull and cooldown, next).
- **A burst is the shot count (owner's rule: do what MW2 does).** MW2 has no
  burst state. While the count is above 0 and below the fire type's limit and
  the magazine has a round, a burst is pending (`BG_BurstFirePending`, MW2's
  `BurstFirePending` 0x576A70; a pure function of the playerstate, true in a
  raise as in the shot): the gun fires on every command its time has run out
  whatever the trigger does (the fire test, MW2's `ShouldBeFiring`
  0x576D3F-0x576D62), and `PM_Weapon` runs none of its checks (0x44C444-
  0x44C4B3; `pml.burstPending`, asked once after the time step): no knife or
  equipment (the press is spent, its held record still written), no ladder
  holster, no weapon change, no sprint lowering, no selector press, and the
  use/reload bit and the reload button are not read at all. So nothing asked
  for inside a burst begins before its last shot has left. On the command a burst gun's shot runs
  out with no burst pending (the pull's shots all fired, or the magazine run
  dry) the gun is READY with `BG_BURST_FIRE_COOLDOWN` (200, MW2's
  `player_burstFireCooldown`) on its time, trigger up or down
  (`PM_WeaponTimeAdjust`, 0x578939-0x5789CD). A fresh press of the trigger
  with a burst gun is latched just before the time step
  (`PM_UpdatePendingTriggerPull`, MW2's 0x576AD0; `PWF_PENDING_PULL`, MW2's
  `weapHandFlags` bit 0): the latch keeps the lock off (0x5789DD) and, with
  the trigger down on a crossing with no burst pending, ends the pull as a
  release would (0x578B51-0x578B67), so a press made after a burst's first
  shot and held starts the next burst on the command the cooldown runs out; a
  trigger held since the first shot is locked like a single-shot gun's. Only
  a pull's first shot clears the latch (0x576FB0); only a reload or a
  crossing with no burst pending and the trigger up or latched zeroes the
  count. A change, the alt switch, the knife, equipment, a sprint, a ladder
  and death write neither, so a count carried to the rifle (a Masterkey
  shell, the trigger kept down through the mode switch) fires the rest of a
  burst by itself after the raise, and YY inside the cooldown leaves one
  round on the next pull, as the ladder's cancel does for a trigger held
  since the burst (the drop hangs under the lock with the count at 3, and
  the jump off fires one round, the count 4): all come out of MW2's code as
  read, never add or remove any. A frozen burst waits, still pending, and
  goes on at the thaw (0x579505). Whatever asks a gun's fire type for any of
  this asks its slot's (`BG_SlotFireType`, which `PM_SlotFireType` is for
  `pm->ps`): the G19's selector makes it Single Shot or Full Auto, neither a
  burst type, so it latches nothing, has no cooldown and is never pending,
  and a pending pull left over from the rifle is to it what MW2's is to any
  gun (read at every crossing, cleared by a pull's first counted shot; the
  owner chose MW2's rule here: pressed again inside a burst and held, with Y
  first seen by the command the cooldown runs out on, a G19 in semi fires one
  shot on the command after its raise, then the lock holds it until the
  trigger is let go; a Y seen later comes after the rifle's next burst, which
  the held trigger starts as the cooldown runs out, and the semi G19's raise
  hangs under the lock). The M16 rifle is the one burst gun (`m16_shotgun_mp`,
  `fire_type` "3-Round Burst", 64ms a shot): shots on commands 0, 8, 16 at
  8ms (0, 4, 8 at 16ms; 0, 2, 4 at 33ms), the cooldown from 24 (12, 6), free
  or the next burst on 49 (25, 13). Bots work the trigger as a player must:
  `BotPullTrigger` lets it go for one AI frame once the pull's shots have left
  (`BG_TriggerNeedsRelease`). Never test a weapon id for any of this, never
  add a burst state or timer, never clear the latch or the count anywhere
  else, and never read or clear `PWF_USE_RELOAD` while a burst is pending
  (the burstload, below, is exactly that). `dev/tests/burst_test.c`.
- **The bolt cancel is the reload cancel.** `WNOTE_BOLT_CLOSED` on the fire
  animation carries no rounds. Like `WNOTE_MAG_IN` it clears the lock on its
  command and only queues its completion: the chambering commits in step 4, the
  same commit point as a reload's fill and delayed action. A swap or ladder
  grab that completes on that exact command is still instant, but it returns
  before step 4, so the chamber debt stays owed (owner's rule: a successful
  NAC does not complete the pump). A sprint is not one of them: it never
  lowers a gun in the action, so the note has no sprint lock to take and
  there is no "bolt NAC into a sprint" (MW2 has none). One command later — the
  late cancel — the chambering has committed and is kept. It is the same note,
  in the same place, that opens the reload's window. The G19's selector click
  is this note on the SF's segment, so the SF NAC is this NAC: a swap,
  equipment or a ladder that completes on the click's command is instant and
  leaves the mode uncommitted, from the hip or aimed, and a command later the
  new mode is kept (`dev/tests/sf_test.c` runs the SPAS's pump, the M300's
  bolt and the SF through the same inputs side by side). Never write a
  second cancel.
- **An open action is a debt, and it is never resumed.** Firing sets the
  weapon's bit in `STAT_UNCHAMBERED`; only the close note's step-4 commit, the
  reload's delayed action, or MW2's dry fire clears it (a close note on the
  command the held trigger's lock ends the action commits nothing: see the
  single-shot gun above). The dry fire is MW2's
  `PM_Weapon_CheckFiringAmmo` (0x576FE0), which clears the rechamber
  (`BG_ClearRechamber`, 0x577094) whenever it dry-fires a gun with no round in
  its magazine and none in reserve; it only ever finds a debt on the last
  command of that gun's last round's shot (`PM_ShotOver`), when the trigger is
  down on that command and no change begins on it (no gun to go to). MW2's fire
  is a level test of the trigger (`ShouldBeFiring`, 0x576CC0), so a trigger
  let go during the shot and pulled again by that command dry-fires as one held
  throughout: the gun dry-fires on that command, out of the shot, and never
  works the action. With the trigger up on that command the shot ends READY and
  step 4d starts the action on the next, before any pull can dry-fire. (Out of
  READY it never has one: step 4d starts the action first.) A gun that reaches `WEAPON_READY`
  with its bit set re-enters `WEAPON_BOLTING` (step 4d) on the next command
  that finds it READY, from the action's own start, the open note: the whole
  action, never from where it was and never the shot again, exactly as a
  reload restarts from 0. That is MW2's `CheckForRechamber` from READY
  (0x575B77): RECHAMBERING (0x575BA9) for `rechamberTime` (0x575BD2), the fire
  clip after its open note, with the bolt `rechamberBoltTime` in, or 1 when
  that is 0 (0x575BD8-0x575C03), the close note's place after the open note.
  The shot itself ends READY with its bit set (step 4f, or with the trigger
  held the lock on its last command), so the same rule starts the action after
  every shot: the bolt comes a command after the action begins at the earliest,
  and the gun is ready ceil(rechamberTime / msec) commands after. A cancel before
  the close note, or on its very command, costs the full pump or bolt when you
  come back; a cancel a command later keeps the chambering. Never add a
  partial-bolt state, and never clear the bit anywhere but those three places
  (spawn is the one exception).
- **The reload's delayed action is MW2's (owner's rule: do what MW2 does).**
  When a reload starts on a gun that still owes its pump or bolt, the action is
  settled after the gun's OWN action length (fire-cycle open to close, MW2's
  `rechamberBoltTime`) on the reload clock, capped by the first round of the
  reload's first segment or that segment's end (its start, or a magazine's one
  segment where there is no start: MW2 arms it in RELOAD_START and RELOADING
  alike, 0x575C50; `PM_ReloadSettleCrossed`; derived from the tables, never a
  written time). It lands like a note: step 2b releases the lock, step 4 settles
  the debt alongside the queued fill. So Y on that command is the fastest NAC —
  the holster is spent and finishes in step 3, skipping step 4, and the gun
  comes back owing its whole pump, as in MW2. YY a command or more later leaves a
  ready gun with no pump — the Fayde; YY before it pumps again; an ordinary
  reload gains nothing. Never add a state test or a placed time to this.
  Where it pays, MW2's reload delayed action re-arms the reload's delay for its
  first round from that command, the round's time less the action's
  (0x576850, 0x57691C-0x57697B), its overshoot dropped (0x578B89-0x578B9C):
  step 4 keeps the reload clock it paid on (`reloadSettleClock`, networked,
  read only in the first segment) and the round lands that long after it
  (`PM_ReloadNoteTime`; until the settle has run the round is not on the
  clock). So an owed reload's first round can come a command after an
  ordinary reload's: the SPAS's start shell 151ms after its 449ms settle, the
  M300's magazine 1199ms after its 600, the Masterkey's 600 after its 1.
  MW2 asks for a reload before its hand step works the action (PM_Weapon,
  0x44C4DE before 0x44C571), so a reload begun on the command the pump's or
  bolt's delay runs out (C: its close note's, `pml.delayedAction`), on a gun
  that owed the action as the command began (`pml.actionOwed`, MW2's
  needsRechamber), begins owing it, and its own delayed action runs on C
  (0x5783A9/0x578518 -> 0x576850): the action is paid there (step 4 has paid
  it already where the close note crossed; where the held trigger's lock ended
  the action first, `PM_BeginReload` pays it) and the reload takes the delay as
  its own (`PWF_RELOAD_TOOK_DELAY`, networked, read only in the reload's first
  segment): its first round comes the action's delay early, the round's time
  less `rechamberBoltTime` (or 1 where that is not less, never under 1:
  0x57691C-0x57697B; `PM_ReloadNoteTime`, scaled by `BG_ReloadTime` after),
  and a first segment with no round keeps its settle point as a delay command
  that pays nothing and raises no event (0x5768EF-0x576900). The moved round
  is an ordinary note: it takes the lock, is a delay command (a knife on it is
  lost; equipment's drop, a sprint's lowering and a ladder's holster are spent
  on it) and fills in step 4. Nothing else of the reload moves, and its clock
  still starts from 0. So X down on the command before C (or `+reload` on C)
  and Y first seen on that round's command D is an instant swap with the action
  paid and the round lost: the owner's M NAC with the trigger pressed on the
  first command it fires on (the action's end E, or the command after it
  where the close note crossed on E too), where the client, which never has
  X's bit, fires a shot the server never fires; his C NAC without it. With MW2's data: the SPAS's D
  is C + 151ms (C+19/10/5 at 8/16/33ms, C+10/5/3 with Muscle Memory), the
  M300's C + 1199ms. X a command earlier is the owed reload above (its settle
  the fastest NAC, Y on C the skree), X on C an ordinary reload, Y on C the
  plain NAC (owed), Y a command off D a whole drop (paid). The SF owes nothing,
  so it has no window; nothing of the Masterkey's moves: MW2's raw
  `rechamberBoltTime` 0, which the table carries as a 1ms bolt, subtracts
  nothing (`PM_ReloadNoteTime`).
  Nothing names it: `dev/tests/mnac_test.c` and the fake reload harness's
  `MNacs` only press the buttons.
  A gun whose bolt is 1ms into its action (MW2's `rechamberBoltTime` 0, which
  MW2 never arms as 0: the Masterkey, and CoD4's W1200) settles on the reload's
  first command. A swap already waiting when that reload starts therefore always
  meets it, on any timing: shoot, Y, Y, X on the Masterkey is MW2's Moni, and
  the SPAS (449 of its 467, as MW2's) cannot do it. Nothing names it;
  `dev/tests/moni_test.c` only presses the buttons.
- **A swap asked for during the shot begins on the shot's last command (owner's
  rule: do what MW2 does).** MW2's change check refuses FIRING only while the
  shot has time left (0x578C0A-0x578C31), and its rechamber starts only from
  READY, on a later command (0x575B77): the change takes the gun first and the
  action stays owed. Here the shot ends on the command its clock reaches
  `WNOTE_BOLT_OPEN`: `PM_WeaponChangeOpen` opens there (`PM_ShotOver`), the
  shot's clock stops at that note, and step 4f leaves the gun READY there.
  MW2's change check runs before its rechamber check (0x44C4D7), so a change
  first seen on the READY command after is a whole drop with the action owed
  too, and only one first seen on the bolt's own command (the next one on the
  Masterkey) is instant with it owed: the bolt's delayed action finishes the
  drop begun on its command (MW2's path A, 0x579474, 0x57928C; model trace
  `mk_rech_frame` in wf20). A command later the bolt is paid. With the trigger
  held from the shot the action starts on the shot's last command (the lock's
  READY), so the Masterkey's bolt command, the instant swap's, is the one after
  the shot's last; a change first seen on the shot's last command names another
  gun, so it locks nothing and is the whole drop with the action owed, as
  with the trigger let go (`moni_test.c`'s `TestHeldRechamber`). The Moni
  (shoot, Y, Y, X inside the shot) is the same either way. Never let the
  fire clock run from the shot into the action: a gun whose bolt is 1ms in
  would pay its pump on the very command a waiting swap begins, and swap free.
- **The ladder's holster is MW2's weapon change to weapon 0 (owner's rule: MW2's
  behaviour; the gun goes down with the trigger held, and comes back at once
  when the ladder is left still holding it, however long it was held).** MW2's
  ladder takes the gun with an ordinary change to weapon 0, the gun still in
  `ps->weapon` and still named by the command (`CheckForChangeWeapon`'s ladder
  branch, 0x578C72-0x578C78 into 0x578C54-0x578C67). Three things follow from
  that, and they are the whole rule. It is behind the change gate
  (0x578C0A-0x578C41): `PM_LadderWeapon` begins the holster only through
  `PM_WeaponChangeOpen`, so a ladder grabbed during a shot takes the gun on
  the shot's last command and its action stays owed, and only on a command the
  weapon code finds the ladder held (a grab and a jump on one command put
  nothing down: MW2's jump clears PMF_LADDER before `PM_Weapon`, 0x56DB85). The
  held trigger's lock takes its crossing like any other state's
  (`PM_LockGun`; MW2 0x578A94-0x578AE6) and keeps it a drop with weaponTime 1
  (0x578B25-0x578B28); a drop ends only at 0 (the ladder's block in
  `PM_Weapon`; MW2's `ProcessHand` 0x579474, `FinishWeaponChange` 0x576370), so
  with the pull spent, the command naming the gun and a round in it the
  holster never ends while the trigger stays down, and the command the
  trigger is let go ends it (`WEAPON_LADDER`, the count 0). And the command the
  ladder is found left with the holster unfinished, `PM_LadderLeft` clears its
  mark before any check reads it: what is left is an ordinary drop, which the
  existing YY cancel readies when the command names the gun in hand (MW2's
  double-tap cancel, 0x578D00-0x578D41, `PM_Weapon_Idle` 0x5777C7-0x5777D8),
  with no raise, and which runs out its time and raises the gun named
  otherwise. The rest of that command is the READY gun's: step 4d starts an owed
  pump or bolt, whole, or the held trigger fires (the lock was only the time).
  The one path that pays a raise with the trigger held is MW2's too: a ladder
  grabbed on the bolt's own command has its drop finished by that delayed action
  at once (step 2c, MW2's path A), the hands empty, and the raise after
  leaving waits under the lock. A gun's drop already running at the grab is
  not begun again: MW2's `PM_BeginWeaponChange` returns for any drop state
  (0x575F96-0x575FB1), so a swap's drop keeps its own time
  (`PM_LadderKeepsDrop`: nothing is marked or restamped). While the ladder is
  held it is the ladder's all the same: nothing cancels it there, a Y back
  included (MW2's ladder branch returns before its cancel), the lock asks it
  like any drop, and its end is `WEAPON_LADDER` (MW2's `FinishWeaponChange`
  with PMF_LADDER, 0x576388), from which the gun the command names is raised
  when the ladder is left; left inside it, it is the swap's drop again.
  `BG_LADDER_DROP_TIME` stays 100 (owner's call;
  MW2's path never reads the length). cgame draws a holster that has run out
  and hangs as it draws `WEAPON_LADDER`, the gun out of view
  (`BG_LadderHolsterDown`, picture only: pmove never reads it; it asks the
  lock's own conditions, the burst's pending pull and `BG_SlotFireType`
  included, because a holster still running passes through weaponTime 1 by
  itself at 11 and 33ms commands; `ladder_test.c`'s `PictureAgrees` holds it
  to pmove's next command), keeps it out of view for
  what is left of that drop when equipment takes it on the leaving command
  (`CG_WeapAnim_LadderStowed`), puts a
  cancelled one into its forced idle with the gun READY, the 24-unit lowering
  going with the drop's weight, and has the gun in hand at once when a shot or
  the action takes it out of a hung one. A holster begun while that lowering is
  still on screen (a ladder grabbed again inside the forced idle) takes the
  lowering down from where it is, and a gun with no view model reads the same
  eased lowering: neither
  ever moves 24 units in a frame. Never add a trigger test, a timer or a
  weapon id to any
  of this, never let the lock skip the holster again, never restamp a running
  drop for the ladder, and never raise the gun
  on a path the cancel covers.
- **Clip frame ranges are data.** They live in the `.cfg` beside the model and
  are read by `CG_WeapAnim_RegisterClips`. Re-exporting a model must never mean
  editing C, and no weapon may be named in that loader. The one-word line
  `tracks` there says the exporter wrote each clip's rotations as a continuous
  track ("The turns emerge from the mix", above).
- **cgame is picture only.** It never touches ammo or weapon state. The owner
  has approved three exceptions. The first is MW2's view kick, and only the
  kick: cgame authors it and the client adds it into the command's aim. The
  second is MW2's `CL_SetStance`, and only it: on the player's own
  `EV_STANCE_FORCE_STAND/CROUCH/PRONE` (MW2's 6-8, 0x4DD48F-0x4DD4EB), and
  after every prediction pass while the predicted playerstate has
  `PMF_RESPAWNED` (0x5901AF), cgame puts the client's stance where pmove put
  the body, through the hidden console command `_peaceSetStance` (leaveads's
  channel: the next frame's `Cbuf_Execute` runs it before that frame's command
  is built, the command a direct call reaches). Client input only, the
  player's own view only (never a demo, a killcam or a followed player), and a
  held stance key refuses it as MW2's does; it never touches the `+stance`
  hold, and pmove alone decides the body. Never let cgame write the stance
  anywhere else. The third is MW2's auto melee, and only it
  (`cg_automelee.c`): once for each command it builds, the client's
  `CL_AutoMelee` asks cgame (the export `CG_AUTO_MELEE`, with the command's
  buttons and the frame's msec), and cgame's answer (`trap_SetAutoMelee`) is
  the knife's lunge, its yaw as a 16-bit angle and its distance, which the
  client writes into the command (`meleeChargeYaw`, `meleeChargeDist`), and
  the view pull, which it adds into `cl.viewangles`, as MW2's `CL_MouseMove`
  writes `AimAssist_ApplyAutoMelee`'s answer (0x56A360, 0x5A64E0-0x5A6502).
  The target comes from cgame's picture, MW2's screen list (0x47A040,
  0x455F80: every living enemy drawn on the screen and in sight, with no
  distance limit), mouse and pad alike (the pad's look waits while the pull
  runs, IW4x's), and its cvars are MW2's cheat dvars at their defaults. The
  player's own live view only: the client never asks on a frame of 0 msec or
  with a frozen or killcam snapshot (0x5A6243, 0x5A626B), cgame answers
  nothing in a demo or a killcam, and while following it answers nothing and
  forgets its target (the owner's scope; MW2's list is empty then, 0x56B193,
  but its state machine runs on and pulls toward a target kept from the
  player's own life, a pull nobody sees). Pmove alone decides whether the knife and its lunge happen. The
  owner's stored lunge emerges from MW2's kept target: a press Pmove refuses
  (in a raise or a drop, aimed through a scope) leaves it TARGETED, and the
  next fresh press Pmove takes sends that target's distance less 30, held to
  255, however far, while it is still on the screen list (0x56A400 ->
  0x56A0F0, a plain search; only a reset forgets it; "The knife's reach and
  lunge are MW2's", below). Never name it, and never let cgame write any
  other part of a command.
- **The view kick is MW2's, and the tilt emerges (owner's rule).** The
  predicted player's own `EV_FIRE_WEAPON` assigns the kick's angular velocity
  (`BG_WeaponFireRecoil`'s view part, MW2's 0x4a5fe0, ADS data only at
  `cg.adsFrac` exactly 1, which Muscle Memory's faster aim clock reaches
  sooner, the client-only `cg_kickSeed`). `CG_KickAngles`
  (MW2's 0x596790) runs it out once a frame in 5ms steps, at the centre speed
  of `BG_ViewmodelWeapon` (MW2's viewmodel weapon: `ps.weapon`, but the gun
  under the melee knife, which MW2 writes over the gun's state), 2400 with no
  MW2 def, clamped at 10 degrees, a step back cut to 0.06. It is zeroed
  unless the state is the player's own (no demo, killcam or follow: MW2's
  `POF_PLAYER`). `trap_SetUserCmdKickAngles` hands it to
  `cl.cgameKickAngles`, and `CL_FinishMove` adds it into `cmd.angles`, all
  three axes, never into `cl.viewangles`. The view shows it only through the
  predicted `ps.viewangles`; the server aims with them and the killcam
  replays them, so pmove is unchanged and the replay adds no kick. The
  throwing knife's centre speed is 0, so a knife pulled just after a shot lets
  the kick run to the clamp: the tilt. Never add a knife, tilt or killcam
  branch to it, never draw the kick into the refdef, and never let it touch
  `cl.viewangles`. A quick action's fire kicks nothing (MW2 fires no gun event
  for it), and a gun with no MW2 counterpart has no row. See
  `dev/VIEW_KICK.md`.
- **Bullets are drawn by the clients (MW2's sv_clientSideBullets, owner's
  decision).** The server traces every hitscan shot for its damage only and
  sends no impact, tracer, blast or beam for it (`g_weapon.c`: `Bullet_Fire`
  for the machinegun, the M16 rifle, M300 and chaingun, the SPAS's pellets, the railgun, the
  lightning gun). Every client traces the shot again from its fire event and
  draws them (`CG_FireBullets`, cg_weapons.c). Both build it with the same
  `bg_misc.c` code: `BG_ShotMuzzle`, MW2's seed (the shot command's time,
  Bullet_Fire's gameTime, through BG_srand 0x410720 and BG_random 0x44c590:
  `BG_BulletSeed`, `BG_BulletRandom`) and Peace's own shapes (`BG_BulletEnd`
  scaled by `BG_WeaponSpread`, `BG_ShotgunAxes`/`BG_ShotgunPelletEnd`), so a
  shot hurts what it always did. The player's own shot comes from its
  playerstate event, from the state its command left (`CG_RecordShots`, in
  the prediction loop): it lands exactly where the server's damage traces
  went. With nothing predicted (a demo, a followed player, the killcam) it is
  drawn from the state the event came in, MW2's predictedPlayerState.
  Everyone else's comes from the shooter's entity event and what the entity
  carries (its last command's snapped origin, its eye unsnapped in
  `origin2[2]`, whole-degree aim, `pos.trTime` and MW2's `EF_CROUCHING`/
  `EF_PRONE` for the spread's stance; no aim state, so the hip's spread):
  exact only when the entity shows the shot's own command (MW2 seeds others'
  from the clock). The viewed player is never in their own snapshot, so
  `CG_ShotTrace` tests their box (`BG_PlayerBox`), but only while they have
  one: with no health and no `PM_DEAD` corpse (S&D's
  player out of the round, unlinked on the server) the bullet goes through.
  Damage, ammo and weapon state stay the server's and pmove's; the fire event's
  parm names the gun that fired, never a seed or spread. Projectiles, both
  knives and Team Arena's invulnerability bounces keep their server effects.
  The fake bullet now shows its tracer and impacts on the shooter's screen,
  with no damage, as MW2's does; no window moved. Run
  `dev/tests/run-bullets.sh`.
- **What a bullet hits is Peace's approximation of MW2's skeleton (owner's
  decision; a placeholder, not a match).** MW2 hits the posed skeleton,
  never its move box. Peace's bullets, pellets and the melee knife's nine
  rays (MW2's knife traces the same posed model as its bullets, owner's
  decision) hit the move box plus two volumes from `BG_PlayerHitVolumes`, the
  one function the server's damage traces (`G_TraceVolumes`: `G_ShotTrace`
  for `Bullet_Fire` and `ShotgunPellet`, `G_MeleeTrace` for the knife) and
  cgame's drawn bullets and pellets (`CG_ShotTrace`) all call, on the
  target's entity and the box their own trace tests: over
  the box while the eye is above it (a downward stance leg, 110ms of stand to
  crouch and 106ms of crouch to prone, in whole commands: whoever can fire over
  cover can be shot over it), up to the eye plus `BG_HIT_HEAD_ALLOWANCE`; and, prone, the
  body MW2's prone room check traces (`BG_PRONE_FEET_DIST` behind the
  origin, `BG_PRONE_TRACE_HALF` either side, feet to the prone top, turned
  by the body's yaw and pitch on the entity). The nearest entry wins; a
  shot that starts inside a volume and leaves it passes, as the engine's
  own box passes one (startsolid, the fraction kept); a corpse is its box,
  and no target of the knife at all (`MASK_MELEE` passes corpses: a player
  is a volume target only while the trace's mask takes it; MW2's 0x2806091
  passes a body clone only once its death animation is over, an open
  difference, `dev/MW2_DIFFERENCES.md`'s "The knife against a fresh
  corpse"). cgame draws no knife ray, so the knife has only the server's
  trace. Everything else keeps the move box: the railgun, the lightning
  gun, the throwing knife, explosions, collision.
  Everything the volumes read is on the entity (`EF_DEAD`, `EF_PRONE`,
  `origin2`), so both sides agree whenever they see the same entity. Never
  let one side test a volume the other does not, and never add a volume
  that reads anything but the entity and the box.
- **Aim follows simulation permission, never a scheduled scope flash.** Aim
  progress belongs to the player and survives weapon/slot/attachment changes.
  `BG_CanAimDownSights` is the shared physical rule (no empty hand, no quick
  action, ladder, sprint, reload, raise or drop); `PM_CheckADS` adds the
  buttons (aim held, and no sprint held with an unscoped gun) and runs before
  the move, so before `PM_Weapon`. An instant transition, such as a NAC from an
  aimed SPAS to the M300, can therefore select a scoped gun while the outgoing
  aim flag is still live, and that frame shows the scope. The next movement
  update sees the raise and revokes permission; cgame clears aim when `PMF_ADS`
  is off and `BG_CanAimDownSights` refuses. Letting go of aim, or holding
  sprint, blends out normally. No handoff event, frame counter, NAC detector or
  weapon exception may manufacture a visible flash. Multiple movement updates
  before a render may pass through this overlap unseen. It reads only fields
  that already travel: no protocol or game version change.
- **Movement modifiers are per-command values.** `PM_WalkScale`,
  `PM_AirScale` and `PM_CmdScale` must not write sprint/ADS/crouch/class
  multipliers into `ps.speed`, and nothing writes the command: prediction
  replay and pmove substeps would apply them repeatedly, making speed depend
  on latency or command count. MW2 writes its sprint strafe into the command;
  Peace scales this Pmove step's copy, `pml.rightmove`, set from the command at the
  top of `PmoveSingle`. MW2's prone crawl stops zero the command too; Peace
  zeroes this Pmove step's copies (`pml.forwardmove`, `pml.rightmove`), and every
  mover, the bob, the legs and the sprint read the copies. The stance's speed
  (`BG_StanceScale`) is read from the eye's state every Pmove step, and MW2's
  `oldcmd` (`ps.prevCmd`) is written once a command, never per step (MW2's
  `Pmove` copies it after every step, 0x4CFF61, which differs only on a
  command chopped into steps; the trigger's record, `WA_ATTACK_HELD`, is
  written every step as MW2's). Besides the freeze's, the talk's and death's
  overwrites, Pmove writes its copy of the command in one place, MW2's own:
  while a lunge runs (`BG_MeleeCharging`) `PmoveSingle` sets
  `pm->cmd.forwardmove` to 127 and `rightmove` to 0 (MW2's
  0x5743FC-0x574409, before the freeze's mask, which then zeroes them;
  owner's decision). It is an overwrite of
  Pmove's own copy of the command, never a scale, so a replay or a chopped
  command cannot compound it; a chopped command's later Pmove steps keep it,
  as MW2's do (it differs from per-step copies only when the lunge ends
  before the command's last step); `ps.prevCmd` is packed from the command as
  it came; nothing outside Pmove sees it. The lunge's move reads only its
  velocity: the forced forward is what a ladder reached in it climbs with and
  what the legs and the bob see. Never add another.
- **The walk is MW2's (owner's rule: MW2's numbers, at IW4x's exe defaults).**
  `g_speed` is 190 (`BG_PLAYER_SPEED`; the world was already MW2's, so nothing
  else is scaled, never by 0.8). `PM_WalkScale` is MW2's `PM_CmdScale_Walk`
  (0x572DB0), for `PM_WalkMove` only: forward and right only (the crouch's
  upmove never counts); a backward forwardmove worth 0.7 of itself and a
  rightmove 0.8 (`BG_BACK_SPEED_SCALE`, `BG_STRAFE_SPEED_SCALE`; the retail
  playlist's 1 and 1 are one line each), the larger setting the magnitude,
  never the direction; then aim x0.4, the sprint x1.5 and the stance
  (`BG_StanceScale`, MW2's PM_CmdScaleForStance: the crouch x0.65, prone
  x0.15, and the ramps between them over the 400ms prone legs), each a float
  multiply; the aimed gun's `adsMoveSpeedScale`
  (`BG_WeaponAdsMoveScale`: SPAS 2, the rest 1); and the class speed last
  (`BG_MoveClassScale`). While sprinting the walk truncates `pml.rightmove` to
  0.667 of itself before the jump check (MW2's order); a jump press ends the
  sprint before the move (MW2's 0xCF35), so no take-off is sprinting.
  The air is the base speed alone, x0.4 aimed: no class, sprint, crouch or gun.
  Friction 5.5, walk accel 9 standing, 12 crouched and 19 prone, 1.0 on slick
  ground or under knockback; noclip keeps Quake 3's 10 and 9 under their own
  names. Every mover's `pml.frametime` is MW2's: the Pmove step's ms times the
  float 0.001, widened (PmoveSingle 0x5746F3-0x5746FD); a double 0.001 is
  another float at 32 command lengths from 1 to 66ms, never 8, 16, 33 or 66
  (`knife_lunge_test.c`'s `TestFrameTimes`). The
  class speed is MW2's script (`updateMoveSpeedScale`): `ps.moveClass` is set
  once, at spawn, by `BG_ApplyClass` from the class's primary through the
  catalog's move-class column, and a swap or a pickup never changes it. Guns
  with no MW2 twin take the script's default 1.0 (owner's choice). Lightweight
  (MW2's perk; Peace's Expeditious slot, same ID) multiplies the class speed by
  1.07, so it is the ground walk's alone. The bob's most (`PM_BobMaxSpeed`,
  MW2's PM_GetMaxSpeed 0x573850) mixes the strafe and back scales MW2's own way
  and leaves the class speed out, so a rifle class bobs at 95% of the rate.
  Pitch is clamped at 85 up and 85 down (`BG_VIEW_PITCH_UP/DOWN`, constants
  so prediction always agrees; the playlist's 70 is one line each). MW2's flash
  `moveSpeedScale` 1.2 is not ported: MW2 keeps the gun in `ps->weapon` through
  an offhand and Peace does not. Sprint and aim are decided before the stance
  and the move, as MW2's PmoveSingle (0x574A20-0x574A26): the command that
  presses or ends either already moves with it (`move_order_test.c`), except
  lying down, where MW2's walk reads the aim from its aim fraction, which
  only `PM_Weapon` moves, after the walk: `PM_WalkAimed` is MW2's walking flag
  (0x5726C0: the aim just decided, the last command not prone) or, prone, the
  aim the last command left, Peace's stand-in for the fraction (MW2 eases out
  over the gun's aim-out time; Peace for one command). The
  sprint check runs before the aim check (MW2's runs after; its
  `PM_IsAdsAllowed` has no sprint test and `BG_CanAimDownSights` has, so this
  order gives MW2's flags). GAME_VERSION -26, protocol 95 unchanged: modules
  of different builds would predict different moves. Tests read every number
  from the code (`BG_PLAYER_SPEED` and the scale constants), never a literal.
- **The body is MW2's.** 70 tall standing with the eye at 60, 50 crouched with
  the eye at 40, 30 prone with the eye at 11, 30 wide, above the feet. Peace
  keeps its origin `MINS_Z` (24) above the feet, so `DEFAULT_HEIGHT` is 46,
  `CROUCH_HEIGHT` 26, `PRONE_HEIGHT` 6, `DEFAULT_VIEWHEIGHT` 36,
  `CROUCH_VIEWHEIGHT` 16 and `PRONE_VIEWHEIGHT` -13: no map, spawn, death drop
  or TI ground point moves. `BG_PlayerBox` is the one box rule (pmove, the
  server's entity, cgame's viewed player); every eye-based reach (use,
  throwback, knife, muzzle, the PVS) reads `ps.viewheight`, a float. Never
  hard-code a box or an eye in code or tests. The stance is MW2's: the command
  carries it as a level (`BUTTON_PRONE`, `BUTTON_CROUCH`, `BUTTON_TEMP_STANCE`
  for a held key) and `PM_CheckDuck` decides what the body can do, asking for
  room (other players never block it) and saying what it refused or forced
  through the single-client `EV_STANCE_*` events. The eye runs MW2's curve in
  pmove (`PM_ViewHeightAdjust`, its four waypoint tables), a leg at a time,
  the elapsed ms in `viewHeightLerpTime` (never a clock); the flags and the
  box follow the eye's target, so the box drops at a leg's start and a request
  mid-leg waits. Prone is MW2's room check (`BG_CheckProne`), view, crawl and
  weapon rules. Drop shots, crouch spam, a queued prone and a sprint out of
  prone come out of these rules: never name one in code, and never write the
  command (a stopped crawl zeroes this Pmove step's copies). See `dev/STANCE.md`.
  MW2's landing stun, mantle and dive are not ported.
- **Selection is MW2's cycle (owner's rule).** `weapnext` and `weapprev` run
  MW2's `CycleWeapPrimary` (0x59ED40) from the latest requested selection, not
  the server's last acknowledged gun: from an underbarrel they select the gun
  that carries it, from any other gun the next slot, and the cycle brings a gun
  back in its own mode, never the underbarrel (MW2's `altModeSameWeapon` is 0
  in every multiplayer weapon file). So the Masterkey is two presses from the
  next gun. `weapalt` is MW2's alt toggle (+actionslot 3): refused while a gun
  goes down and during a mode change's own raise, and from a gun with no other
  mode it selects the next gun's underbarrel as one ordinary change. If an
  unfinished ordinary holster's destination returns to the gun still held,
  shared pmove cancels the drop and reaches the normal fire gates that command.
  There is no YY timing window or extra delay. Initial drops still stamp their
  real times; chamber debt, ammo, sprint and ladder ownership still apply.
  A gun run completely dry (nothing in the magazine, nothing in reserve) asks
  for another itself, as MW2's: pmove raises `EV_NOAMMO` after its last round
  (MW2's `BG_SwitchWeaponsIfEmpty`, 0x576320) and on a dry pull, which starts
  no shot and puts `BG_DRY_FIRE_TIME` (500) on the lock, so a held trigger
  clicks again each time it runs out (`PM_Weapon_CheckFiringAmmo`, 0x576FE0).
  With the trigger down on the last round's shot's last command (held, or let go
  and pulled again in the shot) and nowhere to go, the click comes on that
  command, out of the shot: the gun stays FIRING (no change until
  the 500 has run out, 0x578C31), shows its idle (`BG_DryFiring`) and its
  action is forgiven (An open action is a debt); each click re-arms the 750ms
  Y lockout below, so Y waits for the trigger to be let go.
  The player's own live view then runs `CG_OutOfAmmoChange` (MW2's 0x5A07C0):
  an underbarrel selects its own gun in its own mode, the alt switch, if that
  gun has ammo; otherwise, and for any other gun, the cycle runs from the
  latest selection skipping empty guns (MW2's ignoreEmpty): from an
  underbarrel still selected its own gun, from any other selection the next
  slot's gun in its own mode, only if that mode has rounds in its magazine or
  reserve; if that finds nothing an underbarrel still goes to its own gun and
  any other gun selects nothing. It is a selection like Y's, with no swap
  press, so every change gate, the freeze and the times are the ordinary
  ones. From a gun that is not an underbarrel it also holds Y and `weapprev`
  off for `CG_EMPTY_SWITCH_LOCKOUT` (750, MW2's `weaponForcedSelectTime`,
  0x5A084C), selection or not: a Y then is lost and the change goes on; the
  alt toggle is not held off. A gun given rounds during the dry pull's 500ms
  reloads at once (MW2's reload check comes before the busy gate, step 4e).
  The empty-fire sound is not played. Nothing names a gun.
- **Inventory instances own attachments and ammunition.** `BG_GetSlot` /
  `BG_PutSlot` / `BG_SelectSlot` bridge the two instances to the existing
  `ammo[]`, `ammoReserve[]` and `STAT_UNCHAMBERED` working registers. Stowed
  variants of the same base gun must keep separate magazines and chamber debt.
  Do not replace a floor pickup with a full-mag grant. Death drops the held
  slot, not the requested destination. Exact weapon+attachment matches scavenge
  to reserve on touch (capacity-capped) and consume the item; other guns, a
  resting throwing knife and a Tactical Insertion take MW2's use hold
  (`BG_UseHoldTime`, one hold entity: `useHold`): `+activate`
  at once (g_useholdtime 0), use/reload (and, for guns, the owner's plain
  reload) held 250ms (IW4x's gpad_use_hold_time), nothing in the first 500ms
  after the PLAYER spawns, never an item's age. A short tap still reloads: a
  reload tap in pmove, a use/reload tap through the server's bit (`pickupHeld`
  3 marks a use/reload hold so pmove does not also reload). S&D use is separate.
- **Pickup does not own selection.** The reload hold latches its replacement
  slot, while `cmd.weapon = BG_SlotCommand(ps, slot)` (`BG_SLOT_COMMAND` + slot,
  + `SLOT_COUNT` for the slot's generation bit) continues carrying the latest
  selection. A pickup that replaces the held slot flips that slot's
  `BG_GUN_GENERATION` and empties the hand (`WP_NONE`, MW2's
  BG_TakePlayerWeapon) but leaves a running drop running; a slot command
  still carrying the old generation names the gun just dropped, so it names
  no gun (`BG_SlotCommandCurrent`, MW2's CheckForChangeWeapon): a running drop
  runs on (YY never returns to an empty hand), one that ends meanwhile leaves
  the hand empty and ready (`PM_FinishWeaponChange` to `WP_NONE` spends no
  first draw), and the hand stays empty about a round trip, until the
  client's selection catches up (MW2's select hand-off). Nothing is put down
  from an empty hand and nothing is aimed with it; equipment out of it pays
  `BG_EMPTY_HAND_OFFHAND_TIME` (none on the command another's return to the
  empty hand ends, MW2's one-command OFFHAND_END delay; with no use hint it pays
  nothing, and on that command it is in hand and ready, its prepare unplayed:
  MW2's switch sends OFFHAND_PREPARE to OffHandHold, 0x5792DA), and comes
  back to an empty hand (`WA_LEFT_EMPTY`, MW2's OffHandEnd with weapon 0), a
  Semtex cancel's included, so the gun then comes up on its ordinary raise.
  The knife out of an empty hand is Peace's own (MW2's knife is the gun's
  melee, and its knife check needs the weapon's melee damage, 0x5776E0): it
  goes back to the empty hand as MW2's MeleeEnd goes with no knife model to
  raise, `PM_Weapon_Idle` on the knife's last command (0x578DF3-0x578DF7: READY,
  no time, no delay), so the command after is an ordinary READY command, with no
  OFFHAND_END delay: a knife, a gun asked for and equipment are all taken on
  it, equipment's prepare played. Equipment pressed during that knife comes
  out of the empty hand under it (MW2's offhand code reads weapon 0 under its
  knife, which never changes the weapon: `emptyHand` in
  `PM_UpdateWeaponAction`): with no use hint straight out, no drop
  (`CheckForOffHand`'s OffHandPrepare, 0x5791B0-0x5791CE), and on the knife's
  hit command, a delay command, in hand and ready on it, its prepare unplayed;
  with a hint the knife goes on `BG_EMPTY_HAND_OFFHAND_TIME` (OffHandInit's
  weapon-0 branch, 0x578ED3), not a gun's quick drop; and it goes back to the
  empty hand (`WA_LEFT_EMPTY`, OffHandEnd with weapon 0, 0x577A1A), so a gun
  asked for comes up two commands after the hand empties, on its ordinary
  raise. Old plain weapon IDs are supported for bots/tools. Neither
  inventory replacement nor a delayed pickup event may overwrite Y intent.
  First deployment is pending until the instance is drawn, then consumed on
  start; normal holster/YY/sprint retention may interrupt it. No CAN state.
  `first_raise` is optional clip data, with ordinary raise as the art fallback.
  `cg_sight` seeds attachments at spawn; owned/dropped gun state drives optics
  thereafter, including spectators and replays. See `dev/WEAPON_PICKUPS.md`.
- **The sea lion is MW2's, and emerges (owner's rule: do what MW2 does).**
  `ps.cursorHintEntIndex` is MW2's sticky use hint, written only by the
  server: `G_UpdateCursorHint` (end-frame) names the pickup in reach (or
  `ENTITYNUM_WORLD`, live and never freed, while an S&D site or the bomb is
  usable, which ends a sea lion) and
  never clears it; with nothing in reach, sprinting, equipment out
  (`BG_OffhandOut`) or dead it writes nothing; spawn leaves 0, a live entity
  number. Only freeing what it names (`G_ClearCursorHintRefs` in
  `G_FreeEntity`, flagged `FL_CURSOR_HINT`) makes it `ENTITYNUM_NONE`, and a
  pickup frees its dropped gun - or a throwing knife taken back by use, or a
  Tactical Insertion picked up by its owner or smashed by an enemy - at once.
  MW2's use list ranks by score, lowest first: a resting knife outranks
  anything; a TI (-192) and a floor gun compare by 128 * (1 - dot) + eye
  distance (`G_UseScore`). Its type, `ps.cursorHint`, is cleared by every pass
  and set beside a written index; the server's use test and cgame's use
  prompt read it, pmove never does.
  Pmove only reads the index: with no hint at
  all and either no gun in hand or the gun's quick raise after equipment
  (MW2's OFFHAND_END, a Semtex cancel's included), equipment comes straight
  out and the gun is never lowered (MW2's CheckForOffHand 5791b0-5791ce). So
  swapping for a gun, then pulling equipment before the dropped gun (after
  `BG_PICKUP_OWNER_DELAY`) or another becomes the hint, gives instant pulls
  and instant double cancels until a gun in reach takes the hint. Never test
  for the glitch; never write `ENTITYNUM_NONE` into the hint anywhere else
  (doing so at spawn would start every life in it). The knife's return is not
  OFFHAND_END. The throwing knife's own pull never lowers the gun, hint or not
  (MW2's weaponClass 9 prepares in OffHandInit, `BG_OffhandPreparesAtOnce`).
  A quick action pulled from an empty hand goes back to an empty hand
  (`WA_LEFT_EMPTY`), every offhand alike: its own drop goes to no gun, the only
  drop that may, and `WA_RECOVERING` is set only when a Semtex left a gun, so a
  queued Y then draws straight from the empty hand. A gun is never lowered
  toward an unowned selection. This drop that never happens is not a holster.
  The throwing knife's instant pull also comes out of a reload, a shot or a
  pump/bolt (MW2's OffHandInit+Prepare for class 9). It abandons what the gun
  was doing, as any swap does: a reload keeps only rounds whose fill landed
  before the press (a note due on the press command is lost, MW2's same-command
  hand step) and restarts from 0, and an open action stays owed in
  `STAT_UNCHAMBERED` and is worked whole, from its open note, when the gun is
  back. It stamps no
  drop, so the NAC ordering is untouched.
- **The knife is MW2's: no drop, the hit at meleeDelay, over at meleeTime
  (owner's rule: MW2's MeleeInit, MeleeFire and MeleeEnd).** On the press the
  gun is never lowered: the knife is in hand on the press command itself,
  through the same no-drop path as the throwing knife's pull
  (`PM_UpdateWeaponAction`'s prepare, `PM_FinishWeaponChange` on the press).
  No drop happens at all - it is not a zero drop time - as MW2's MeleeInit
  writes the melee state straight over the gun's. The knife's draw is
  `BG_MELEE_DELAY` (79ms, MW2's meleeDelay) and ends in the hit
  (`EV_FIRE_WEAPON`, the server's knife trace) on the command it runs out; the
  knife is over `BG_MELEE_TIME` (800ms, MW2's meleeTime) after the press, and
  on that command the gun's quick raise starts with nothing put down in
  between (`PM_BeginWeaponChange` draws straight from the knife, as from an
  empty hand). A charge, a lunge further than `BG_MELEE_RANGE` (next), is
  MW2's other knife (MeleeInit 0x5774E0-0x5775F9, weapAnim 9,
  `WDRAW_MELEE_CHARGE`): its draw is `BG_MELEE_CHARGE_DELAY` (100ms, MW2's
  meleeChargeDelay) and it is over `BG_MELEE_CHARGE_TIME` (1159ms, MW2's
  meleeChargeTime) after the press. `BG_MeleeDelay` and `BG_MeleeTime` are the
  one rule for which pair a knife has, read by pmove's draw and fire times and
  by cgame's clip fits, so every knife rule here (the hit command a delay
  command, the held trigger's lock at the end, the quick raise after it) moves
  with them. With the trigger down there and the gun's pull already fired
  (a knife pressed in a single-shot gun's shot, or out of its lock), MW2's
  lock takes the knife's end (MELEE_FIRE, 0x578B2A-0x578B39): the gun is READY
  in hand at once, under the lock, with no quick raise, and works an owed
  action from there; MW2's MELEE_END, the quick raise's end, is locked the
  same way. All four are MW2 weapon data, identical for every MW2 MP gun with
  a knife in the dump; everything else follows from them. The only knife data
  is `BG_QuickActionInPlace` and the knife's table rows and constants: no
  knife-named branch, no glitch branch. Every knife gate stays: equipment
  pressed on the knife's own command wins (MW2 checks its offhands first),
  and equipment cuts the knife at any point (MW2's offhand check takes every
  melee state): pressed before the hit, or on the hit's own command, it
  never lands. A knife is
  started only from no quick
  action, and never in a raise or drop (MW2's knife check refuses states 1-5),
  so a knife pressed during a swap, a draw or a quick action's return is lost -
  except on the command YY returns the drop to the held gun, as MW2 readies
  the gun before its knife (the knife is out on that command). For the same
  reason Y and the knife on one command is the swap: its holster starts and
  the knife is lost. No knife while a scoped gun is aimed, nor while a pump or
  bolt is still open: a press before `WNOTE_BOLT_CLOSED` is lost. Nor on any
  command a weapon delay runs out (`PM_WeaponDelayEnds`, MW2's delayedAction,
  which its knife check refuses, 0x5776ED): a reload's round or its settle of
  an owed action, the bolt's close, or the command equipment's return to an
  empty hand ends (OFFHAND_END's one-command delay, a state the check refuses
  as well, 0x5776AE-0x5776B6); the press is lost, and the round seats
  or the action is paid. The close note of a reload's end is none (MW2's
  RELOAD_END has no delay, 0x5785EB-0x578606): the knife is taken on it.
  A knife or grenade pressed during a gun's fire lock, or on the READY command
  after the shot, starts at once (MW2's melee and offhand checks take FIRING
  and READY, and run before its rechamber check; only a Y swap waits out the shot,
  `PM_WeaponChangeOpen`), and a pump or bolt still owed is worked whole, from
  its open note, when the gun is back. Whatever the gun was doing is abandoned on the press, as by
  the throwing knife's pull. `BG_HolsterTime` is the single drop rule - gun's
  own drop, quick drop, rapid, or the ladder's; the knife has no line in it,
  since nothing is put down for it - used by pmove to stamp and by cgame to
  fit the drop clip, so the two cannot disagree. Every grenade (frag, flash,
  Semtex) sends the gun, or the knife it cuts, away on the gun's MW2
  `quickDropTime` (`BG_WeaponQuickDropTime`, 250ms), as MW2's OffHandInit
  (owner's rule: MW2's numbers). Out of the knife, in hand or in the gun's
  quick raise after it, that is the whole quick drop from the press: no drop
  is running there to keep or restamp, and the knife's time after its hit
  ends on the press (`PM_WeaponChangeOpen`). The one exception is the command
  the knife's draw ends: that is MW2's meleeDelay (or meleeChargeDelay)
  running out, a weapon delay,
  so like a note it takes the lock of a drop begun on it (step 2c), and the
  equipment is prepared on that command, with no drop and no hit (MW2's
  OffHandInit, then OFFHAND_INIT's case of its state switch, 0x5792C7). A
  grenade pressed during a
  running holster keeps it, as OffHandInit keeps a drop already going: while
  more of the gun's own drop is left than a quick drop, `BG_HolsterTime`
  answers that drop, so nothing shortens it. cgame re-anchors a drop whose
  lock is restamped or whose `BG_HolsterTime` changes where the old fit has it
  (`CG_WeapAnim_ReanchorDrop`), so the picture never jumps; the fit is still
  `BG_HolsterTime`. Do not add a second timing rule in the renderer.
- **The knife's reach and lunge are MW2's (owner's request "Knife reach and
  lunge": do what MW2 does).** The hit is MW2's MeleeTrace (0x5FC8A0), which
  its FireWeaponMelee (0x4F2470 -> Weapon_Melee 0x5019F0) runs on the hit's
  command: `G_MeleeTrace`, nine point rays from `BG_MELEE_TRACE_BACK` (10)
  behind the eye (`ps.origin` + `ps.viewheight`) along the view, each to its
  point of the square `BG_MELEE_RANGE` (64, `player_meleeRange`) ahead,
  `BG_MELEE_WIDTH` and `BG_MELEE_HEIGHT` (10) out along the view's right and
  up, in MW2's table and order (0x73DB00: the centre, the cross, the corners),
  against `MASK_MELEE` (MW2's 0x2806091 at 0x5FCA01: the world, live players
  and clipshot, never water and never a corpse's bit; MW2's body clone stops
  it through its 0x4000 bit until its death animation is over, which Peace
  does not model: "The knife against a fresh corpse" in
  `dev/MW2_DIFFERENCES.md`) and the hit volumes ("What a bullet hits"). A ray that reaches its end or ends on a noimpact surface
  misses; the first ray in that order to hit a player is the hit at once,
  however near anything an earlier ray found (0x5FCB00-0x5FCB3C); anything
  else is kept while it is no farther than the best so far, so a later ray
  wins a tie (0x5FCBE3-0x5FCC21). No angle, team, sight or backstab test.
  `Weapon_Knife` is MeleeHit (0x5FCCF0): what cannot take damage takes none,
  the rest `BG_MELEE_DAMAGE` + rand() % `BG_MELEE_DAMAGE_RANDOM` (135 to 139,
  0x5FCE37-0x5FCE48), flat, toward forward + (0, 0, 0.25), not normalised. The
  lunge is chosen by the client and run by Pmove. The client: MW2's auto melee
  ("cgame is picture only", its third exception) puts the press command's
  lunge into `cmd.meleeChargeYaw` (MW2's 16-bit wire angle) and
  `cmd.meleeChargeDist` (the target's distance less
  `BG_MELEE_CHARGE_TARGET_GAP` 30, truncated, held to
  `BG_MELEE_CHARGE_DIST_MAX` 255; nothing at 30 or nearer, nothing prone,
  0x56A457-0x56A4FA), which travel only with `BUTTON_MELEE` (the reader keeps
  the last command's otherwise, 0x491F00, 0x49232C-0x49238F); the server
  checks neither, as MW2's. Pmove: where the knife is chosen, once every knife
  gate has passed, `PM_SetMeleeCharge` (MW2's 0x470ED0, just before MeleeInit,
  0x577779) takes them into the playerstate, unless a lunge is already set,
  the command asks for none, the player is not `PM_NORMAL`, is on a ladder, or
  is in the air: no ground entity and no ground plane (0x571720), so ground
  too steep to walk on, or a player underfoot, is ground. No stance, sprint,
  aim or perk test. Charging is `meleeChargeDist != 0` (`BG_MeleeCharging`,
  MW2's `PMF_MELEE_CHARGE`, which MW2 writes with the distance every time).
  Further than `BG_MELEE_RANGE` the knife is the charge, 100/1159 ("The knife
  is MW2's"); nearer it is the plain knife, 79/800, and still lunges
  (MeleeInit clears nothing). While charging, `PmoveSingle` forces the command
  full forward ("Movement modifiers are per-command values"); after the drop
  timers `PM_MeleeChargeStart` (0x574AFE -> 0x572740) starts it on the Pmove
  step after the press: T is the knife's delay in seconds (the int times the
  float 0.001), the velocity across the ground the yaw's direction times
  2 dist / T, up and down kept, and its time T in ms. The move order is MW2's
  (0x574B06-0x574B45): the ladder, then the lunge, then the walk and the air.
  `PM_MeleeChargeMove` (0x572850) has no friction, push, gravity or jump (a
  jump pressed in it is spent): the speed falls by its whole over the time
  left, the step moves at its mean speed along the velocity laid on the ground
  (`PM_ProjectVelocity`, MW2's 0x417A80) with a step slide that has no
  gravity, the velocity left is the direction before the move times the new
  speed (a wall or the target's body changes only where the player is), and
  the time counts down; at 0 the velocity across the ground is zeroed and the
  lunge cleared (0x57293F-0x572973). It ends on its time alone, never on
  distance, contact or target: its time is the knife's delay counted from the
  command after the press, so the last move and the hit fall on one command,
  P + ceil(T / msec) (a charge 13, 7 and 4 commands at 8, 16 and 33ms, a plain
  lunge 10, 5 and 3), and it covers its distance, a little more where its last
  step outlasts its time (255.4, 256.2 and 255.8 units for 255 at 8, 16 and
  33ms). What follows comes out of those rules, never out of a case: a ladder
  reached in it takes the move, the forced forward climbs it and its time
  waits until the ladder is left; off a ledge it goes on level until its time
  is out; a freeze zeroes its velocity every command while its time runs out;
  equipment cuts the knife, never the lunge; `player_die` zeroes a charging
  player's velocity across the ground first (0x42BC9A-0x42BCA6) and the move
  runs out on the corpse. The lunger's own move predicts exactly (the command
  and the playerstate carry every field); only a target it runs into can be
  where the client did not draw it, and one emergent MW2 desync: the codec
  sends a lunge only with the melee bit and deltas it from the last command,
  the writer from the client's own (0 and 0 but on a fresh press,
  0x60E7FD-0x60E865), the reader from the one it decoded, which carries the
  last melee command's (0x491F18, 0x492332-0x49238F), so in one packet a
  fresh press the auto melee answers with nothing, after a press Pmove
  refused that carried a lunge, is read with that press's distance and yaw:
  the server lunges and runs the charge's knife where the client knifes in
  place, and prediction is corrected (`knife_lunge_test.c`'s
  `TestPacketCarry`). Nothing names it. The auto melee's state is MW2's
  (0x56A360): a fresh knife press with the state not UPDATING looks first for
  the target it kept, a plain search of the screen list by entity number with
  no range and no region (0x56A0F0), and only if it is not there for the one
  nearest the crosshair within `aim_automelee_range` 128 and the region
  (0x56A130); either way `SetAutoMeleeTarget` (0x56A210) leaves it TARGETED
  with that target kept. TARGETED becomes UPDATING only once the predicted
  state is the knife's draw, MELEE_INIT (0x56A508-0x56A517); UPDATING resets
  at the hit (MELEE_FIRE) or in any state but MELEE_INIT and MELEE_END
  (0x56A52E-0x56A542); only the reset paths (0x56A1E0, 0x56A62C) forget the
  target. The screen list (AimTarget_UpdateClientTargets 0x47A040, the tests
  at 0x56ADC0-0x56AEC0, AimAssist_UpdateScreenTargets 0x455F80) is every
  living enemy in the drawn snapshot in front of the view plane, in sight (a
  trace to its eye clear or ending on it) and with its box on the screen: no
  distance limit. Two of the owner's glitches emerge from this, and nothing
  names them. The stored lunge: a press Pmove refuses (in a raise or a drop,
  or aimed with `BG_WeaponScopeOverlay`, the M300's scope; a red dot takes the
  knife, as MW2's ACOG does) leaves its target kept and TARGETED, and the next
  fresh press Pmove takes sends that target's distance less 30, held to 255,
  however far away it is, while it is still on the screen list ("in your
  crosshair" is anywhere on the screen and in sight): a lunge is 255 units at
  most, so from further away it does not bring you all the way. The fake
  lunge: through the wild scope ("No knife while a scoped gun is aimed") the
  client, not aiming, predicts the knife and the stored lunge; the server,
  scoped, refuses the knife and never moves; prediction is corrected back to
  where the server is. MW2's mantle lunge cannot happen: Peace has no mantle
  (MW2's mantle check runs its own move before the lunge's,
  0x574A58-0x574AC4). The owner's three decisions: the auto melee in cgame for
  the mouse and the pad alike (4.1; stock PC MW2 runs it with a mouse, IW4x's
  pad holds its look still during the pull), the rays against the hit volumes
  (4.3), and MW2's write of the command (4.4). Defaults taken: no Commando yet
  (MW2's `perk_extendedMeleeRange` 176 is the search's range with it; Peace
  has no perk bit free, so `CG_AutoMeleeExtended` is a hook that stays false),
  the G19's Tactical Knife stays picture only (MW2's tactical-knife pistols
  end both knives at 529, a charge's hit at 79: a catalog row through
  `BG_MeleeDelay`/`BG_MeleeTime` would add it), and the server trusts the
  command's yaw and distance, as MW2's does (the auto melee sends at most 98
  for a target it searches for, up to 255 for a kept one). Still Peace's, each
  for a reason: no antilag for the knife (Peace has none anywhere; MW2 rewinds
  the other clients, up to 400ms); the eye without MW2's view bob (at most
  about 1.3 units at a run, and none at a lunge's hit if MW2's bob reads the
  velocity, 0x431080, not read; the view origin's other two parts, the lean's
  offset, 0x406F80, which returns at once with `leanf` 0, and a floor 8 above
  the feet, 0x47ED55-0x47ED7A, change nothing for a living player who cannot
  lean); a target's aim point, sight point and box top are its eye, its box
  the body's yaw (Peace has no skeleton or `aim_bone` tags); the yaw quantised
  in the command before prediction (MW2's client predicts the float it then
  sends as 16 bits; Peace predicts what the server runs); the region's width
  on a wide screen (read, not traced); `MOD_GAUNTLET` and none of MW2's melee
  events; no glass, `trigger_damage`, riot shield, turret or mantle cases
  (Peace has none of them); `PM_Friction`'s charge case (MW2 never reaches
  it); the third-person melee animations and the charge's clip (the slash is
  fitted to 100 and 1059; `charge_raise` and `charge_fire` are optional clip
  lines). Never add a lunge, glitch or knife-named branch, never test a weapon
  id, and never move the knife's reach into weapon data (MW2's is three dvars,
  constants here so prediction and the server agree). `knife_lunge_test.c`
  (run-loadouts), `knife_server_test.c` (run-bullets), `automelee_test.c`
  (run-automelee), `automelee_qvm_test.c` (run-kick), `action_wire_test.c` and
  `fake_reload_test.c`'s `Lunges` and `WildScopes` pin it. The glitches are
  shown by pressing buttons only: the stored lunge by `automelee_test.c`'s
  `TestStoredLunge` (the real `CL_CreateCmd`, `cg_automelee.c` and Pmove at 8,
  16 and 33ms: a press in the M300's raise and one through its scope beside a
  target, the target walked 600 away, the next press lunging 255 toward it;
  the same far off the crosshair; a kept target behind a wall, out of the
  snapshot or off the screen forgotten; a plain knife storing nothing), and
  the fake lunge by `WildScopes` (the M300 at 0, 50, 100 and 200ms of ping;
  the harness has no target list, so the knife's command carries the stored
  255 as the auto melee sends it).
- **Offhands are MW2's pre-throw machine, from each one's data (owner's rule:
  do what MW2 does).** The table in `bg_loadout.c` and the raise table carry
  the IW4 dump's values; pmove names no offhand. The prepare is the item's
  holdFireTime as its raise (`BG_WeaponRaiseTime` never floors an offhand's):
  frag, flash and Semtex 600ms, the throwing knife 0 (in hand and ready on the
  press command), the TI's 2630 ignite. holdButtonToThrow is 0 for every one
  (`BG_OffhandHeldToThrow`): in hand and ready is MW2's HOLD, which waits while
  an offhand button is down on this command and the one before
  (`PM_OffhandHeld`: lethal OR tactical, MW2's `0xc000`, the two commands asked
  separately, 578f2d-578f3f) and throws on the first command that is not so. A
  release in the drop or the prepare is queued: nothing is thrown early and
  nothing throws itself. Only offhandHoldIsCancelable takes Y
  (`BG_OffhandCancelable`, read from the action's own weapon: Semtex, throwing
  knife, TI); a frag or flash Y is weapnext's toggle, which waits behind the
  recovery. HOLD entry writes fuseTime into `ps.grenadeTimeLeft` (MW2's
  ps+0x34, predicted and networked); only cookOffHold (the frag) counts it
  down, in `PM_UpdateGrenadeThrow` at the top of `PM_Weapon` after the timers
  and before anything else, in HOLD only, so the frag goes off 3500ms after
  HOLD entry whenever it is let go, and a release on the command it runs out
  loses. Run out in hand it is MW2's grenade suicide: -1, the predicted
  `EV_GRENADE_SUICIDE` whose parm is the frag (577c37: offHandIndex), the frag
  spent, that Pmove step over; the server kills the holder as a suicide unless in
  god mode (`G_GrenadeSuicide`), firing the frag the event names through the
  death drop at once, and the next Pmove step ends the offhand as a cancel does.
  That next step can be in the same command (pmove_fixed,
  or a hitch past 66ms), before the server reads the event: so the event names
  the frag and MW2's OffHandEnd never writes the fuse (577bf7) - the -1 stays
  until the next offhand's start clears it (OffHandInit, 578e00). Never key
  the suicide's drop on what is in hand after pmove. The throw is the release
  command (MW2's fireDelay is not modelled), so the countdown stops at
  `WA_FIRED`; the server reads what is left and zeroes it at the throw
  (`fire_equipment`'s fuse, MW2's 5e9400). IW4x's bg_weaponOffHandFix zeroes
  it after a HOLD cancel only (0x578F52; the INIT and PREPARE cancels have none
  yet). A ladder grab takes nothing: MW2's ladder drop is a weapon change,
  which waits out every melee and offhand state and the quick raise after one
  (`PM_LadderWeapon` holds `LADDER_HOLSTER` until the command after the latch
  clears), so the
  fuse runs on and no new quick action starts on the ladder. The launch is MW2's
  (4c3690): forward times projectileSpeed, plus projectileSpeedUp and the
  flattened forward's projectileSpeedForward (`BG_OffhandLaunchVelocity`),
  snapped, then the thrower's velocity along it, its component only and
  unsnapped (`G_ThrowOffhand`); like every offhand missile and death drop it
  starts at level.time (408490), never with Q3's `MISSILE_PRESTEP_TIME`, which
  only Quake's own `fire_grenade` and the other Quake missiles keep. Death
  fires what has a fuse with that fuse, from 40 above MW2's feet at up to 160
  per axis (`G_DropOffhand`, first in `player_die`; a TI is planted); in the
  drop, the prepare and after the throw there is nothing to fire. An offhand
  let go on the command whose own events kill its holder before its throw (a
  fatal fall's `EV_FALL_FAR` comes first) still has its fuse, MW2's FIRE before
  fireDelay, and is dropped; player_die's `s.weapon = WP_NONE` leaves the
  throw nothing. Ammo is spent only at the throw and at a cook-out. No cook
  timer on the HUD (MW2 has none).
- **Recovering from equipment is ONE thing, in time and function, and the
  knife ends in the same quick raise.** Frag, flash, a released Semtex, the
  throwing knife and the Tactical Insertion (not MW2's flare fireTime 0.6 /
  fireDelay 0.129) are held `BG_QUICK_ACTION_HOLD` (500ms), whole from the
  throw's command at every command rate (MW2's prepare crossing drops the
  overshoot, 0x578B71, OffHandHold zeroes the time, 0x577934, and the throw
  assigns its own, 0x578F82), and go away in
  `BG_RAPID_DROP_TIME` (50ms); the knife has neither, and goes straight from
  `BG_MeleeTime` (800ms, a charge's 1159) into the raise (or, the trigger held with the gun's pull
  fired, into the READY gun with no raise at all: "The knife is MW2's"). Either way the gun comes back on its MW2
  quick raise (`BG_WeaponQuickRaiseTime`: 750ms for rifles, shotguns and
  launchers, 250ms for the M300, as the Intervention), a Semtex cancel's
  return included (owner's rule: MW2's MeleeEnd and OffHandEnd). A frag that
  cooks out in a hand that lives is no throw: like a cancel it goes straight
  into the quick raise (MW2's OffHandEnd from PM_UpdateGrenadeThrow). Only
  equipment's return is OFFHAND_END, so with no use hint at all, equipment
  pulled during it comes straight out, while the knife's return still
  quick-drops (the sea lion). `BG_WeaponDrawTime` is the single draw rule,
  used by pmove to stamp and by cgame to fit the raise clip.
  **You cannot sprint through it**: the `weaponAction` latch lasts until the
  gun is fully drawn, and the latch is what blocks sprint. No weapon change
  happens during a knife, a grenade or the gun's quick raise after one (owner's
  rule: MW2's CheckForChangeWeapon refuses every melee and offhand state):
  while latched, `PM_DesiredWeapon` wants the knife or equipment, then the gun
  it left. A Y meanwhile updates the requested slot/HUD at once, the gun the
  action left comes back on its quick raise, and the ordinary holster starts on
  the command after the ready boundary: that command is still MW2's MELEE_END or
  OFFHAND_END, which its state switch ends and its change check refuses
  (0x578BC9-0x578BF2), so step 1 and the ladder hold it (`pml.recoveryEnds`);
  equipment pressed on it comes out. (The knife's quick raise ending under the
  held trigger's lock, below, is READY to that check, which takes it
  (0x578C0A-0x578C47): a ladder grabbed then drops the gun on that command; a
  queued swap never meets the lock, whose command names the gun.) An empty
  hand's return from equipment is MW2's one-command
  OFFHAND_END (`OffHandEnd` with weapon 0, 0x577A1A-0x577A2A), so a gun
  selected meanwhile is drawn two commands after the hand empties; that one
  command's delay is a weapon delay (`PM_WeaponDelayEnds`), so equipment pressed
  on it comes out with no empty-hand drop (step 2c, MW2's path A), and with no
  use hint, straight out, is in hand and ready on it (MW2's switch runs on the
  OFFHAND_PREPARE its offhand check left: OffHandHold, 0x5792DA -> 0x577920),
  and a knife pressed on it is lost. The knife's own return to an empty hand
  has no such command (Pickup does not own selection, above).
  So YY never cancels a recovery draw, and a Semtex cancel can never reset a
  fire lock for free. A grenade pressed during the draw starts the next one,
  as MW2 lets one come out of the gun's return, but a knife pressed while a
  gun is being drawn back, the draw's last command
  included, is lost (owner's rule: MW2's knife check skips every raise).
- **An ordinary raise is cancellable by YY.** That is the owner's rule, not a
  bug: the NAC skips a holster, YY skips a draw, so long swap times on both
  halves reward technique instead of only slowing play. A quick action's
  recovery raise is not an ordinary raise (see above).
- **Sprint latches and ends the MW2 way (owner's rule).** As PC MW2's
  `PM_UpdateSprint`: a press starts a sprint, the sprint goes on with the
  button let go or held, and a fresh press ends it. `PM_CheckSprint` uses
  MW2's sprint-ending conditions, which also keep one from starting: ladder, a
  quick action, the trigger (the gun fires once it is back up if it is still
  held), the aim button, a reload or use/reload button, the knife and equipment
  buttons (grenade or not), holding jump, forward under
  `BG_SPRINT_FORWARD_MINIMUM` (105, MW2's `player_sprintForwardMinimum`),
  a held crouch or prone bit, deep water (MW2 has no swimming). The stance
  bits end a sprint but do not keep one from starting (MW2's two masks): a
  sprint begun from a crouch or prone needs room to stand, and `PM_CheckDuck`
  (MW2's 0x570B7B) stands the player up on its first command, before that
  command's move, with `EV_STANCE_FORCE_STAND`, so the client's stance is reset
  before its next command. A crouch and a sprint pressed on one command from
  standing end crouched, as MW2's: the sprint starts standing, the crouch
  follows, and the crouch still asked for ends the sprint on the next command.
  The sprint is decided before the move from the ladder, stance and jump the
  last command left, so a ladder ends it on the command after the grab, and the
  command that leaves a ladder starts none. `PWF_SPRINT_RELEASE` is set while
  the button stays down from the sprint it started or ended, and only letting go
  clears it: MW2's previous-buttons test and `sprintButtonUpRequired` in one
  bit (a quick action sets it in `PM_UpdateWeaponAction`). So a sprint ended
  under its button waits for it to come up - except after a jump: MW2's
  `Jump_Start` clears the wait (`PM_CheckJump`), so a held button sprints again
  as soon as jump is let go. MW2 has no ground test: a sprint goes on and can
  start in the air (once jump is let go). Its speed (x1.5) applies only on
  the ground (`PM_WalkScale`, as MW2 scales its walk and not its air move), so
  a sprint begun in the air pays off on landing. Prediction carries
  the flag in `weapFlags`. Never make a sprint need its button held. MW2's
  sprint time: `BG_SPRINT_TIME` (4s) in `ps.sprintUsed`, used while sprinting
  and refilled 1:1 while not; spent, the sprint ends like any other, and a
  start needs more than `BG_SPRINT_MIN_TIME` (1s) left. Peace has no Marathon
  or Extreme Conditioning perk yet. In the air after a jump (`jumpLand` -1, the
  last command's jump, as MW2's PMF_JUMPING) MW2's start gate skips the
  quick-action test: that sprint starts and `PM_UpdateWeaponAction` ends it the
  same command, so its button waits. The same end is re-applied after
  `PM_Weapon` for commands that never reach it (a use-item press, a ladder
  holster), so no sprint flag survives a command.
- **The camera bob is MW2's.** `BG_ViewBobCycle`, `BG_VerticalViewBob` and
  `BG_HorizontalViewBob` are MW2's view bob (BG_GetPlayerViewOrigin): the eye
  moves on z and along the view's right by an amplitude set by stance, sprint
  and aim, times speed, capped at 8 units. `CG_OffsetFirstPersonView` adds it;
  Quake's angle bob and run tilt are gone (MW2 tilts neither at the hip).
  `PM_Footsteps` turns the cycle at MW2's rate (speed over the posture's most,
  `PM_BobMaxSpeed`, times 0.335 standing, 0.34 ducked, 0.36 backpedalling, less aimed, 0.5
  sprinting, 0.25 prone whatever the aim or direction; prone's amplitude is
  MW2's (0.02, 0.005) with no aim blend) and holds it in the air, so a sprint switching in the air moves
  the camera, as in MW2. Picture only: the muzzle, aim and the gun's own bob
  are unchanged.
- **The gun's movement by stance is MW2's, and the gflip emerges (owner's
  rule: do what MW2 does).** MW2 moves and turns the first-person gun toward
  a target set by the stance, the speed and the strafe, and keeps where it
  has got to from frame to frame (its `CG_AddViewWeapon`, 0x4ab140: the state
  built at 0x59c560, moved by 0x57c6b0 with 0x57c2b0, 0x57c3e0 and 0x57c580,
  read out by 0x57d020 and 0x57d120, placed at 0x59ca90 and 0x59c9b0).
  `BG_WeaponMovement` is that frame and `bg_weaponMove` its data, the weapon
  file's standMove, standRot, strafeMove, strafeRot, duckedOfs, duckedMove,
  duckedRot, proneOfs, proneMove, proneRot, the three MoveMinSpeed fields,
  posMoveRate, posProneMoveRate, posRotRate, posProneRotRate and adsAimPitch,
  keyed by weapon for the guns the view kick's table names and the G19 (the
  tactical USP's). The stance is the one pmove's flags say (MW2 reads its
  eFlags' prone and crouch bits, which its stance code writes in the same
  instructions as the flags, 0x571037-0x571102 and 0x570BA0). Lying down or
  crouched the target has the stance's offset; moving (the view's speed and
  the player's both over the stance's minimum, off a ladder, not in MW2's
  RELOADING state) it has the stance's move and turn times the speed over
  the player's speed, at most 1, and the strafe's times the share of the
  speed that is sideways; turns are scaled by how far from aimed the gun is.
  Each frame the kept place closes posMoveRate times the frame's seconds of
  what is left and the kept turn posRotRate, lying down posProneMoveRate and
  posProneRotRate (25 and 30 against 6 and 6 in every file read). It is drawn
  times 1 - 2 * the aim fraction, nothing from half aimed on, the place along
  the view's forward, left and up and the turn put before the gun's own axis
  (`CG_ApplyWeaponMovement`); the stance and the speed are the predicted
  player's, the row the drawn gun's (`BG_ViewmodelWeapon`: the gun under the
  knife, none for equipment); it runs on while the gun is not drawn and
  starts from nothing when the viewed player or their life changes (MW2's
  0x4730C1-0x47310E, `CG_ViewedPlayerChanged`). cgame only: pmove, the
  server and prediction never see it. So a crawl tucks every gun away (the
  M300 37 units down and 33 degrees round at a crawl's 15% of the speed), a
  strafe leans it, a crouch shifts it, and going prone on the move throws it
  wide: MW2's prone move and turn are huge (the Intervention's 250 down and
  220 and -200 degrees at full speed), and the speed is still most of a run
  when the eye's target turns to prone. The owner's gflip is that and one
  thing more: sprint out of prone as the next gun starts to come up, and the
  sprint stands the player up on its first command (`PM_StanceForceStand`),
  so the gun, still wide, comes home at the standing rates, four and five
  times slower, turning back as it rises (on the test's timing 80 to 125
  degrees round and 75 to 90 units down on the sprint's command, about half
  of it left a tenth of a second on, home in some 0.7s). Standing still through the same buttons nothing
  turns: the move made lying down is what throws it. Never add a prone,
  sprint, raise or flip test to any of it, a rate of your own, or a weapon
  id; a gun with no MW2 twin has no row and is moved toward nothing. Still
  Peace's: the gun's own bob and idle drift (Quake 3's; MW2's other terms at
  0x57c800, 0x57cd10 and 0x57ceb0 are not read), the equipment and knife
  views, which are not moved, no night vision cases, and the M300's draw, a
  placeholder that keeps the rifle under the view for most of its first two
  thirds, by when the gun is home: on the M300 the flip is all but unseen
  until the Intervention's pullout (`viewmodel_cheytac_pullout`, which the
  dump tool now asks for) has been read; the SPAS, whose pullout is on
  screen from a quarter of the way, shows it. `dev/tests/weapon_move_test.c`
  (run-loadouts) holds the arithmetic to MW2's written out apart from the
  code and presses the gflip's buttons through the real Pmove;
  `dev/MW2_VIEWMODEL_ANIM.md`, "The gun's movement by stance", has the trace.
- **The FOV is MW2's.** `cg_fov` (default 65, held to 65-80 by `CG_ClampFov`)
  is horizontal at 4:3, widened for the view (Hor+): `CG_ProjectFov` fixes the
  height by tan(fovY/2) = 0.75 tan(fov/2) and lets the width follow the aspect.
  `CG_ViewFov` is MW2's `CG_GetViewFov`: intermission 90, then
  lerp(cg_fov, min(cg_fov, zoom), f), where zoom is the sight file's `zoomfov`
  (MW2's `adsZoomFov`; 50 without a file) and f the one aim blend that also
  moves the gun and the hipfire HUD. The mouse follows tan(fov/2)/tan(32.5).
  Never scale the hip FOV for aim, and never let a sight widen the view.
  Under the blend is one linear aim clock, `cg.adsFrac`, which
  `CG_Sights_Update` moves once a frame by MW2's lerp of its fraction, in its
  arithmetic (`BG_AdsLerp`, PM_UpdateAimDownSightLerp 0x4A8370: the frame's ms,
  times the perk's scale, times one over the time kept as a float, added at the
  x87's 53 bits, as MW2's CRT sets it (0x6BCFF0), and stored as a float): the
  sight file's aim-in and aim-out times (150 and 120 without one), both divided
  by `BG_QUICKDRAW_SPEED_SCALE` for a viewed player with Muscle Memory (MW2's
  Sleight of Hand Pro). Every reader of the aim (the gun, the FOV, the mouse,
  the HUD, the scope, the pad's turn rate and the view kick) reads that clock;
  never give one of them a time or a perk test of its own. Never divide the
  step by the time, or add in floats: either is through a frame off MW2's at
  some frame lengths, with the perk or without it (with the shipped sights, up
  to 66ms, a float sum at 20, 25, 30 and 50ms, a division at those and at 16,
  24 and 40ms). A QVM cgame adds in floats all the same (q3lcc's double is a
  float), so only a QVM is a frame off MW2's at 20, 25, 30 and 50ms.
- **The eye is the playerstate's.** The first- and third-person view origins
  add `ps.viewheight` (a float: MW2's curve passes through fractions),
  whatever pmove put there; nothing in cgame writes 26, 50 or any other eye
  height. Another player's eye is their own `ps.viewheight`, which
  `BG_PlayerStateToEntityState` writes unsnapped into their ET_PLAYER entity's
  `origin2[2]` (owner's decision: their drawn bullets start where the server's
  damage trace did, mid-leg too); never guess it from the legs animation.
- **The player picture fills the box.** The player models are Quake 3
  placeholders authored 56 tall. `CG_ScalePlayerModel` scales the legs by
  `CG_PLAYER_MODEL_SCALE` ((DEFAULT_HEIGHT - MINS_Z)/56, x1.25 for MW2's 70)
  about the feet, and the tag functions carry `nonNormalizedAxes` down the
  chain, so the torso, head, gun, barrel, flash and flag scale with it; the
  shadow, sprites and splash follow. Every live player, corpse and podium
  player goes through it. Prone is the owner's one exception to filling the
  box (MW2's prone body overhangs its 30-tall box too): a live player with
  `EF_PRONE` lies face down along the legs' yaw, which is the body's (MW2's
  `proneDirection` and the ground's pitch, `origin2[0..1]`), the model's eye on
  the prone eye over the origin and the body running back behind it, where
  MW2's prone room check and the prone hit volume put it, scaled about the
  rotated feet (`CG_PlaceProneModel`); a placeholder until there is prone art.
  Picture only: no origin, box, trace or lighting
  origin moves. Code that measures directions on a scaled piece (the flag's
  swing) must normalise its axes first.
- **Jumps and landings are MW2's.** A jump leaves at `BG_JumpVelocity`, MW2's
  sqrt(2 g jump_height) for `BG_JUMP_HEIGHT` 39 (249.8 at gravity 800; Q3's
  270 is gone). The engine rounds velocity to nearest every command, as MW2
  does, so 8ms commands jump about 41: MW2's 125fps jump. Test harnesses snap
  the same way (`rintf`), never with q_shared's truncating `SnapVector`.
  `ps.jumpLand` is MW2's jumping flag and
  landing timer in one (0 none, -1 jumped and not landed, >0 ms of slowdown),
  `ps.jumpWait` its 500ms between jumps, `ps.jumpOriginZ` the take-off height.
  A landing from `BG_HARD_LAND_HEIGHT` (12) or more keeps 0.67 of all the
  velocity (`PM_CrashLand`) and raises the landing event (sound and view dip),
  so every jump's landing does; the first command on the ground after a jump lands keeps
  0.65 more and starts 1800ms of slowdown (0.5 and 1200ms if it landed 18 units
  above the take-off). During it the ground friction and the squared speed of
  a jump are both scaled by `BG_JumpLandFactor` (2.5 falling to 1). A jump
  inside `BG_JUMP_WAIT` is refused and its press spent, and so is a press made
  in the air (MW2's Jump_Check reads the command before): holding it through
  the landing never jumps. So is one crouched under a ceiling too low to
  stand. A jump ends any running pm_time (Jump_Start), so a landing's timer
  never stops it clipping. A ladder jump-off keeps `BG_LADDER_JUMP_SCALE`
  (0.75) of the take-off speed (Jump_PushOffLadder). Another player is never
  ground (MW2's PM_GroundTrace): no landing on heads, no jumping off them. A
  ladder or ground too steep to walk on clears the state; walking off a
  ledge clears a pending slowdown. A jump that comes down in deep water ends
  there (`PM_WaterMove`), but a slowdown already running runs on through
  water: MW2 has no water mover. Stairs and curbs are not ledges:
  `PM_StepSlideMove` is MW2's whole function. Every ground move is pushed
  down up to `STEPSIZE_DOWN` (9) past its step, so walking down them never
  lands (`EV_STEP_DOWN_4/8` smooth the eye). A step is kept only if it got
  farther along the move than the unstepped slide; a walked step costs speed
  by its height (`STEP_SPEED_KEEP` for a full one); one taken while rising
  turns the rise into speed along the ground (`PM_ProjectVelocity`). In the
  air only a jump steps up, and only to `BG_JUMP_HEIGHT` above `jumpOriginZ`
  (Jump_GetStepHeight, Jump_IsPlayerAboveMax, Jump_ClampVelocity): a fall
  never climbs a lip, and a jump never climbs a ledge it cannot clear. A
  water jump and flight leave the ground before the step move. Peace has no
  mantle. All three are durations or positions, never clocks, so a replay
  rebases none.
  MW2's damaging-landing stun is not ported (Peace keeps Q3's fall damage;
  its doubling reads only the crouch, so a prone landing is not doubled, as
  MW2's landing reads no stance). Lying down starts a landing's slowdown in
  `jumpLand` (MW2's Jump_ActivateSlowdown), unless knockback's timer runs:
  friction 2.5x easing off, and a jump soon after is lower. A jump needs the
  standing stance; from a crouch or prone the press is spent.
- **Air control is MW2's.** `PM_AirMove` uses `PM_AirScale`, MW2's air move
  speed: base speed over forward/right only, slowed by `BG_ADS_SPEED_SCALE`
  (0.4) while aiming (MW2's air scale keeps the walking scale aiming sets) - no jump axis
  and no sprint (Quake's held jump would cut it to 71%). `PM_Accelerate` pushes at least as
  hard as at `pm_stopspeed` except on a ladder, as MW2's accelerate does. So
  holding forward never slows a sprint jump, and pulling back always brakes it
  at base speed per second. Sprint itself never touches the air, but a held
  sprint button cancels an unscoped gun's aim every command, airborne too, so
  a sprint press mid-jump while aimed restores full air control from that
  command (the aim is decided before the move): MW2's "a sprint trick throws off
  your jump". It emerges from the two rules; never add it as a case.
- **Holding sprint stops aim, except through a scope.** `PM_CheckADS` refuses
  aim while `BUTTON_SPRINT` is held unless `BG_WeaponScopeOverlay`: MW2's sprint
  key is also its hold-breath key, so a scoped gun aims with it held. This
  needs the latch above; with a hold-to-sprint button it would stop aim after
  every shot or reload until sprint was let go. The sprint's weapon states do
  not refuse aim (MW2's `PM_IsAdsAllowed` never tests them): the aim button ends
  the sprint first and aims that same command (`PM_CheckSprint` before
  `PM_CheckADS`, both before the move), whose move is already aimed, while the
  sprint-out still holds the trigger. As MW2's `CL_KeyMove`, `CL_CmdButtons`
  sends no sprint bit while `+back` is held (a tap then waits for back to be let
  go), so backpedalling with sprint held still aims.
- **Never ADS through a reload.** `PM_CheckADS` blocks `WEAPON_RELOADING` on
  purpose. The ZOOMload trick is a client/server desync — the reload animation
  starts client-side from the use/reload bit and the server never agrees one is
  happening — not a rule being relaxed. Do not reproduce it by loosening the gate.
- **No knife while a scoped gun is aimed (MW2).** `BG_WeaponScopeOverlay`
  (MW2's `adsOverlayReticle`, from `weapon.json`'s `scope_overlay`, which also
  writes the `.sights` scope line) refuses a melee press while `PMF_ADS` is set;
  the press is lost. It is the whole wild scope: through a fake reload the
  client is not aiming, so its knife starts, while the server is scoped and
  refuses it. Do not add a wild-scope rule anywhere else. MW2 tests its
  predicted ADS fraction, so its knife also waits for the scope to ease out;
  Peace has no gameplay ADS fraction, so `PMF_ADS` stands in for it.
- **A button held through respawn is not a new press.** When `PMF_RESPAWNED`
  clears, seed the melee/lethal/tactical held mask from the current command.
  Preserve the other action bits; a release and new press still work normally.
  The loadout suite drives full `Pmove` for ordinary/frozen spawns and an
  attack-held spawn gate, including Semtex.
- **Use/reload is MW2's (owner's rule: do what MW2 does).** `+usereload`
  (`BUTTON_USE_RELOAD`, the gamepad's X) is never a reload press in pmove, which
  reads it only to hold for a floor gun and to end a sprint. After each command's `Pmove`, the
  server's `BG_UpdateActivate` (MW2's `Player_UpdateActivate`, run from
  `ClientThink_real`) clears `PWF_USE_RELOAD` on `ps.weapFlags`, then sets it
  again for a press that finds nothing to use, and on every command while that
  press is held. A press over a floor gun is held for the pickup and reloads
  only if released early; a press at a bomb site or the bomb is a use, and the
  bomb comes first (one use per press, as MW2's use list; `G_UseThink`). A press
  made while sprinting, or while equipment is coming out or going (MW2's
  OFFHAND_INIT..DETONATE), is used up as MW2's `Player_ActivateCmd` does: no
  use, no hold, no reload, and none while held. The gun's return after a throw
  (OFFHAND_END) is not refused, which is where the fake reload after equipment
  is tapped. As in MW2 (owner's rule), X and
  R end a sprint and keep one from starting (`PM_CheckSprint`), and the reload
  is taken straight out of the rise (step 4e; on its last command, step 3b); a
  fresh sprint press still
  cancels the reload. A
  released press holds nothing (CoD4 keeps its hold entity until the next
  press). `PM_Weapon` takes the bit as a reload press and
  clears it — except during a quick action, from the press through the
  recovery draw, where it is not read at all (MW2's reload check skips melee
  and offhand), and while a burst is pending, where it is neither read nor
  cleared (MW2 runs no reload check then, 0x44C444-0x44C4B3, and that check
  is the only place its Pmove touches the bit, 0x5786E3-0x5786F6) — and a
  gun that is reloading when the command begins drops it
  (MW2's rule). Peace's own rule: the trigger may fire on the Pmove step a reload
  ends, so a held trigger and reload alternate (MW2's reload's last step fires
  nothing, and a held trigger fires on the one after: one pmove step later.
  With `pmove_fixed` off that is the next command at any rate up to 66ms; a
  longer command is split into steps of at most 66ms, MW2's `Pmove` 0x4CFF4A
  as Peace's, and the step after can be in the same command. With
  `pmove_fixed` on, Peace steps every `pmove_msec`, which MW2 has no mode for,
  and the next step is often in the same command). The trigger stops a
  segmented reload as MW2's does: asked by a fresh press (in the start only
  past 0.4 of it, `PM_Weapon_CheckForReload` 0x578750-0x5787AD) or by a
  trigger down as a segment ends (0x5783DE-0x5783FC, 0x578564-0x578582), the
  segment it is in plays out with its round, then the end; the request is
  `PWF_RELOAD_INTERRUPT` and the press compares with `WA_ATTACK_HELD`, the last
  step's trigger (MW2's `pm->oldcmd`, copied every step, 0x4CFF61). Each
  segment starts afresh on the command the one before it ended, with its whole
  length to run (`PM_AdvanceReloadSegments`: MW2's crossing drops the
  overshoot, 0x578B71, and `PM_SetReloadingState` assigns the next segment's
  time, 0x575E20), so a segment ends ceil(length / msec) commands after it
  began. The client never sets the bit; it
  gets it from a snapshot and replays its commands over it, so a tap made as
  the gun comes back can reach the client's return after the server has already
  dropped it: the fake reload. A tap just before a shot is taken by the server
  first and reaches the client late: the fake bullet. X pressed inside a
  burst and let go before its last shot: the server's use code clears its bit
  before its reload check runs again, while the client's copy rides the rest
  of the burst through the replay and is taken on the command after the last
  shot, out of the shot: MW2's burstload, a reload that plays as the burst
  finishes, with the aim free once prediction is corrected (X still down on
  the last shot's command is a real reload on it, on both sides). X pressed a
  frame or more before the Y that NACs a bolt, pump or SF (an SF only with a
  magazine that is not full) is the owner's skree: the server takes the reload
  out of the action a command or more before Y's, so Y is a whole holster with
  the pump or bolt owed (an SF lost) and the reload lost, while the client
  shows the NAC's next gun until a snapshot tells it of the reload (X pressed
  with Y or after it is a real NAC on both sides). X pressed exactly a frame
  before the close note's command begins the reload on it, which takes the
  action's delay (The reload's delayed action is MW2's, above): Y on its
  moved first round's command is the owner's M NAC (with the trigger on the
  first command it fires on after the action, a shot only the client fires,
  as the client never has X's bit) or C NAC (without). `+reload` is the
  weapon's own button, predicted exactly, with no such tricks — as in MW2,
  where the scripts do every trick with `+usereload`. A reload request beats the
  trigger on the same command, as MW2 checks reload before it fires. Never
  predict the bit on the client, never hold the gun back after a quick action,
  and never name a trick. How wide the window is comes only from the client's
  clock and the host's frame, both MW2's. The clock (`CL_DriftTimeDelta`,
  0x5a1ad0) sits one snapshot interval plus 16ms behind the newest snapshot,
  and prediction replays from the time-selected `cg.nextSnap`. The host reads
  its own server's snapshot a frame after the server sent it (below). So on
  your own host (sv_fps 20, MW2's fixed frame, 125 fps) a release up to 16ms
  before the gun is up always fakes and up to 64ms sometimes does, and a
  trigger pull up to 24ms after X (three commands at 125 fps, two at 85) is
  always a fake bullet and up to ~75ms sometimes is. Never move that clock
  toward the newest snapshot. `dev/FAKE_RELOAD.md` has the measured windows.
- **A host reads its own snapshots a frame late, as MW2's does (owner's rule:
  do what MW2 does).** MW2 runs its server in a thread of its own: `SV_Frame`
  (0x627610) only signals it (0x627695) and returns, and the thread's game
  frame and snapshots (0x415cd0, 0x4517b0) come after the main thread's second
  event loop (0x47dfc6), so the snapshot is read in the next frame (0x47dd80).
  Peace's `Com_Frame` holds what `SV_Frame` sends the local client
  (`NET_HoldLoopPackets`) and releases it before the next frame's first event
  loop. Nothing else waits: commands, the server's answers to the client's own
  packets, and remote clients keep ioquake3's timing. Over every snapshot
  phase it moves the own-host fake reload and fake bullet exactly one frame
  later (the suite checks the fake bullet gap by gap); the wild scope rides
  on the fake reload. Never read the host's snapshot in the frame that made
  it, and never touch Pmove, the use/reload bit, the clock or the picture rule
  for these windows. `run-fakereload.sh` runs every own-host case through the
  real `Com_Frame` and loopback and checks it against the harness's model.
- **Snapshots come at MW2's rate, not the client's (owner's rule: do what MW2
  does).** MW2's `SV_UserinfoChanged` parses `snaps` and replaces it
  (0x401a8a): a snapshot every 100ms while `onlinegame` is set (default 1;
  IW4x's dedicated server sets it too), else 50ms, and
  `SV_SendMessageToClient` sends a loopback or LAN client one every server
  frame regardless (0x48ff84, 0x490033). Peace's server does the same
  (`sv_onlineGame`, default 1; `SV_ClientSnapshotMsec`,
  `SV_SnapshotEveryFrame`, `SV_SnapshotDue`; a bot or the dummy, sent
  nothing, keeps every frame); `snaps` has no say. One a server frame is
  also the most: MW2 sends from one place, its server thread's frame
  (0x627257 moves the server's time on 50, 0x62726d runs the game frame,
  0x62727a -> 0x626d59 -> 0x4517b0 sends). A listen server's `SV_Frame`, and
  `SV_SendClientMessages` in it, runs at every frame of the host, so
  `SV_SnapshotDue` answers a loopback or LAN client only once the server's
  time has moved since its last snapshot. A second snapshot of one server
  frame is not harmless: the client's clock drifts at every snapshot it reads
  (`CL_DriftTimeDelta`), so the host's moved at every frame, no command was
  the frame's length (16 or 18ms at 57 a second, never 17) and the clock
  sat 16ms nearer the newest snapshot than MW2's base (49ms behind it as it
  was read, where MW2's interval and 16 are 65), every own-host window that
  much narrower. Online,
  half the snapshots make the base older and every window wider, which is
  most of why MW2 felt easier there, though X must now be held across one of
  them to be seen at all; your own host and LAN are unchanged.
  `sv_lanForceRate 0` treats a LAN client (127.0.0.1 included) as an internet
  one. Never honour `snaps` again, never send one client two snapshots of one
  server frame, and never move this into Pmove, the use/reload bit
  or the clocks; `replay_test.c` checks the rule (asked again between two
  server frames, nothing is due) and the fake reload harness
  models it for every ping row (`dev/FAKE_RELOAD.md`). What is left on your
  own host is MW2's own: its clock moves a millisecond a snapshot, so a
  frame-counted bind lands at most places in that drift and not at all of
  them (`dev/MACROS.md`, "How often a line lands"). The scoreboard's ping is
  measured as MW2's is: a message is stamped on the
  real clock as it is sent (`SV_SendMessageToClient`, MW2's 0x48ff43) and by
  the first packet of the client's that acknowledges it, that one only
  (`SV_MessageAcked`, 0x4b9f31-0x4b9f70), and the ping is the middle one of
  those times (`SV_ClientPing`, MW2's `SV_CalcPings` 0x626b40). Quake 3
  stamped a message again with every packet that still named it, in server
  frame time, and took the mean: with a snapshot every 100ms an internet
  client's ping read about 50ms high. Nothing in the game reads the ping;
  `replay_test.c`'s `TestPing` checks it.
- **The gun never un-plays an action it showed (owner's rule).**
  `cg_weappicture.c` draws the viewmodel from its own run of the client's
  commands through the real `Pmove` once prediction is corrected away from a
  reload, shot or pump of the held gun that you were shown (the G19's SF is
  such an action: it is worked in `WEAPON_BOLTING`, and one begun straight
  out of a G19 shot is a new action, not that shot's pump,
  `TestSFOutOfAShot`). That run only
  finishes what you saw: it withholds whatever in your commands would begin
  something new, never detaches into an action it began itself, and follows
  prediction again when it comes to rest or prediction starts a real action
  (prediction anywhere but at rest: a throwing knife is in hand and READY on
  its press command). It withholds a press, never a button: it runs that
  command again without the press buttons, then writes the run's record of
  the buttons from the command as it came (`CG_WeapPicture_KeepHeld`, as
  `PM_KeepHeldThroughFreeze` after a frozen command), so a button held
  through a withheld press is held on the next command, never a fresh press;
  and a sprint that command begins without those buttons (MW2's
  sprint-ending buttons, which kept it from starting in prediction) is the
  run's own, so the picture goes back to prediction. Never leave a button
  record written from the stripped command. A
  correction that only removes a swap is followed at once, so a lone knife is
  never a fake knife. When the gun a corrected prediction is putting down is
  not the one you were shown (the skree: the next gun drawn, then the old
  gun going down; or a knife or equipment you were shown taken back with the
  gun going down behind it), that drop is drawn as MW2 draws it, MW2's
  viewmodel following the predicted state (owner's choice 1b, for these
  corrections only): cut in on that frame at the drop clip's first frame, the
  whole picture with no blend and every other layer let go (`StartWeaponAnim`,
  0x59B3C0-0x59B40B), then played at the rate that stretches the clip over
  the gun's whole drop (`GetWeaponAnimRate`, 0x59B1F0), never fitted to the
  part the server has already run; prediction ends the drop and the next
  gun's draw cuts the clip short (`CG_WeapPicture_FollowCorrection`,
  `CG_WeapAnim_CutIn`). Every other drop and raise flows. The G19's fitted
  mode model is never the picture's own: it is the gun's real mode,
  prediction's, the one the HUD shows (`CG_WeapPicture_Auto`; MW2 draws its
  weapon model from the predicted state, `BG_GetViewmodelWeaponIndex`,
  0x47F555; the owner's choice, MW2's rule for now), so an SF the server
  never began plays through in the mode the gun is really in, and a real one
  changes the model on its click's command. A corrected snapshot keeps the
  action you were shown only when the server's own state there shows the
  same kind of action: a
  reload is kept only by a server that is reloading, so a server still in a
  shot when your reload began (the burstload) does not un-play it; a
  detached picture goes back to prediction as soon as prediction is not
  READY, as MW2's viewmodel puts a fire animation over a reload's and lets
  the reload play out under an idle (`WeaponRunXModelAnims`, 0x59B5E0). The
  harness checks that the picture never draws a reload
  or knife prediction never had, that a knife the server refuses never cuts a
  fake reload short, that a run which would begin something by itself
  hands back to prediction, and that a shot the server never fired is drawn
  through its READY command and its whole pump or bolt, one fire clip, before
  the picture comes to rest (the shot's READY command, `BG_ShotAwaitsAction`,
  is neither rest nor a new action); that a taken-back gun change cuts the old
  gun's drop in from its first frame at the whole drop's rate, at 8, 16 and
  33ms and at 100ms of ping (`SkreeCut`, `TestCorrectionCut`, a twin gun in
  the other slot included), as does a knife or a frag taken back with the gun
  going down behind it (`TestCorrectionCutAfterQuick`), and that no other
  drop is cut (`SkreeFlows`, `TestDropsFlow`: a swap, YY and a frag's quick
  drop); and that the fitted
  model keeps the server's mode through a played-through SF and changes on a
  real SF's click (`TestSFOutOfAShot`, `TestSFModel`).
  Aim, camera and HUD always read the predicted state. Run
  `dev/tests/run-fakereload.sh`; `dev/FAKE_RELOAD.md` has the measured windows.
- **The game pad moves and aims the MW2 way (owner's rule: do what MW2 does).**
  `code/client/cl_gamepadaim.c` is MW2's console pad code as IW4x ported it
  (iw4x-client e49e17d6, Gamepad.cpp; the stick mapping is iw4x-rawfiles'
  thumbstick_default.cfg), as pure functions. `CL_StickDeadzone`
  is GPad_ConvertStickToFloat: radial per stick (`gpad_stick_deadzone_min`
  0.2 / `_max` 0.01), applied in `IN_GamepadMove`; the triggers and older
  joysticks keep `joy_threshold` (0.13, IW4x's `gpad_button_deadzone`).
  `CL_StickMove` is CL_GamepadMove's move with the move stick MAP_SQUARED:
  each axis times the stick's length (half a stick, a quarter of the speed),
  stretched from the circle onto the move square by sqrt(1 + (minor/major)^2)
  and floored, so a full diagonal is the corner and a sprint needs forward
  over `BG_SPRINT_FORWARD_MINIMUM` (about 91% of the stick past the
  deadzone). It moves while a menu is up; only the look waits.
  `CL_AimTurn` is AimAssist_CalcAdjustedAxis + AimAssist_ApplyTurnRates: the
  aim graph over the stick's length, the dominant-axis scale, then
  `aim_turnrate_*` (MW2's exe dvars, 260/90 hip, 90/55 ADS) lerped by the aim
  fraction, times `input_viewSensitivity` (IW4x's console presets: 4.0 is
  "Insane", 10), reached at `aim_accel_turnrate_lerp` * sensitivity deg/s^2
  and left at once; the speed is the stick's size, so a flip keeps it. cgame
  sends `cg.adsFrac` (the aim clock's linear base) as `trap_SetUserCmdValue`'s
  third argument: picture state that only the client's look input reads,
  never gameplay. With Muscle Memory the clock, so the lean to the ADS rates,
  runs 1.5 times as fast, as MW2's `adsLerp` copies its fraction (0x569AA0).
  No pad look while anything catches keys
  (CG_ShouldUpdateViewAngles). Not ported: aim assist slowdown;
  `fovTurnRateScale` (aaGlob +288, set by MW2's per-frame aim assist; IW4x
  only reads it) is 1; MW2's graph 3 knots (aaInputGraph 0x7A2FC0) are unread,
  so `aim_input_graph` is empty and the look is linear in the stick until they
  are set there with `aim_input_graph_scale` (GraphFloat's own layout).
  `dev/tools/mw2_aimdump.ps1`, run beside a live IW4x match, reads both out of
  MW2 itself: the graphs, the live aim globals, the code of
  AimAssist_UpdateTweakables/UpdateAdsLerp with every global it names, and
  every instruction naming fovTurnRateScale, fovScaleInv, adsLerp,
  fWeaponPosFrac or the graphs; `dev/tools/mw2_aimdump_disasm.sh` disassembles
  its report. Never
  invent a graph, a FOV scale or a second turn-rate rule. `j_mw2Aim 0` and
  `j_mw2Move 0` hand the look or the move back to Quake's linear `j_*`
  values; with them on, only the signs of `j_yaw`, `j_pitch`, `j_forward`
  and `j_side` count.
- **Events are MW2's rings (owner's rule: do what MW2 does).** The playerstate
  holds MW2's four predictable events (`MAX_PS_EVENTS`); every entity carries
  MW2's own ring of four (`eventSequence`, 11 bits, `events[]`,
  `eventParms[]`). After each command and at each frame's end
  `BG_PlayerStateToEntityState` copies the player's new events onto its entity
  (MW2's 56eab0), skipping MW2's serverOnly and singleClient lists
  (`BG_EventReachesOthers`); `G_AddEvent` puts any entity's on its own ring,
  and a client's there too beside its external event. There is no temp entity
  per event: Q3's SendPendingPredictableEvents is gone (MW2 has none, and the
  ring would play each twice). `CG_CheckEvents` plays every event since the
  last snapshot, up to four, oldest first, each with its own parm. Each slot
  is emptied `EVENT_VALID_MSEC` after it was filled (`G_AgeEntityEvents`, Q3's
  rule per slot), so an entity seen again after that long plays what its ring
  still holds and one seen just before plays only what is new. A player's
  entity is MW2's exception (`CG_ResetEntity`'s ET_PLAYER case, 5951f4):
  whenever it is reset (back in view, teleported, or back after it was
  followed) its ring counts as played, so a follow switch never replays the
  shots its playerstate already played. The fire event names the gun that
  fired (`EV_FIRE_WEAPON`'s parm): the ring can still hold it after an
  offhand has taken the hand, where MW2's `es.weapon` stays the gun. cgame
  takes the whole shot from that parm, never from `es.weapon`: the sound, the
  bullets, and the third-person impulse flash with its light and muzzle tag
  (`muzzleFlashGun`). A fire with no flash model (a throw) leaves the gun's
  flash alone. The offhand press raises MW2's events in MW2's order:
  CheckForOffHand's `EV_SWITCH_OFFHAND`, OffHandInit's
  `EV_WEAPON_SWITCH_STARTED` and `EV_RESET_ADS` unless the offhand comes
  straight out (the sea lion's direct
  prepare, 5791ce), and OffHandPrepare's `EV_PREP_OFFHAND` when its pull
  begins (`PM_FinishWeaponChange`), the throwing knife's on the press command.
  So the knife's press is four events, every other offhand's three and later
  its pullback, straight out two; the offhand's drop raises no
  `EV_CHANGE_WEAPON` (OffHandInit has none). Each has MW2's function: the
  HUD's equipped offhand (whatever player is viewed; when the viewed player
  or their life changes, outside a demo, MW2's snapshot transition takes it
  from the playerstate and drops the view kick, `CG_ViewedPlayerChanged`),
  the server's switch-start notice (a
  `WeaponSwitchStarted:` log line, MW2's script notify), leaving a toggled aim
  (`leaveads`, client input only, the player's own and never in a killcam or
  demo; the client has MW2's `toggleads` and `leaveads` on `cl.usingAds`),
  and the offhand's pullback from its data (MW2's names, under
  `sound/weapons/offhand/`, played only if the file is there). A killcam that
  loses the shot of a shot and a knife press in one recorded frame emerges
  from the four slots: never test for it in game code, never special-case it.
  A new event is appended to `entity_event_t` and `eventnames`, and handled in
  `CG_EntityEvent` (its default is an error).
- **The silent shot emerges; nothing names it (owner's rule).** Shoot, then
  press the throwing knife: the shooter gets the shot (flash, sound, impacts,
  kick), live opponents get it with the gun that fired, the victim dies, and
  the round's killcam shows no shot at all, only the kicked view, exactly when
  the shot and the press ran in one recorded server frame (under 50ms apart
  with a packet a frame, under 80ms with `cl_maxpackets 30`). It is the four
  pieces above working as MW2's: the press's four events overwrite the shot's
  slot in the one archived playerstate a frame, the bullet is drawn from that
  event alone, the kick is in the recorded aim and the knife's centre speed
  of 0 leaves it at the clamp, and the entity ring keeps it for everyone
  live. Never add a flag, branch, event, state or test hook for it, and never
  "fix" it in one piece. `dev/tests/run-silentshot.sh` drives it end to end;
  `dev/SILENT_SHOT.md` has the sources and the measured windows.

## Capacity limits

- `pm_flags` — **full.** All 19 networked bits used: protocol 88 widened the
  field from 16 for MW2's `PMF_PRONE` (bit 16) and `PMF_PRONEMOVE_OVERRIDDEN`
  (bit 17), protocol 91 to 19 for MW2's `PMF_FROZEN` (bit 18). A 20th needs
  `msg.c` widened again (MW2's is 23 bits). MW2's `PMF_MELEE_CHARGE` (its
  bit 0x10000) takes none: every write of it in MW2 writes the lunge's
  distance with it, and it is set only with a distance (0x470F0E/0x470F31,
  0x572752-0x572757, 0x5727DE, 0x57295A), so it is the same fact as
  `meleeChargeDist != 0` (`BG_MeleeCharging`), and Peace keeps no flag.
- `STAT_WEAPONS` — full 32-bit wire mask at `PS_STAT_WEAPONS`. `MAX_WEAPONS`
  is 24; the M300 is 15, the throwing knife 16 and the Tactical Insertion 17
  in baseq3 (18, 19 and 20 in missionpack). M16/Masterkey append 18/19
  (21/22 in missionpack; `WP_NUM_WEAPONS` 20 / 23). The
  networked `ps.weapon` is 5 bits, so no weapon may pass 31. Other
  stats remain signed int16: their bit 15 must stay unused.
- `weaponAnimSeq` uses 3 bits for three reload segments, fire and the two G19 selector directions.
- `weaponstate` — 4 bits, values 0-9 (`WEAPON_LADDER` the last; the G19's
  SF is `WEAPON_BOLTING`). GAME_VERSION -24 (protocol 94 then unchanged): the SF
  left its own state, `WEAPON_SELECTING`, for `WEAPON_BOLTING` on its own
  segment, so a weaponstate value's meaning changed and a game module and a
  cgame from different builds would disagree. GAME_VERSION -26 (protocol 95
  unchanged) is MW2's order: the sprint and the aim decided before the move,
  so a game module and a cgame from different builds would predict different
  moves for the same commands.
- `weaponAction` — a separate 11-bit predicted/networked field: action type (2),
  fired latch (1), previous action buttons (3), cancel return acknowledgement,
  swap edge latch, post-throw recovery, `WA_LEFT_EMPTY`, and `WA_ATTACK_HELD`
  (the last step's trigger, MW2's `pm->oldcmd`, for a reload's fresh press;
  written every step and kept through a freeze). Protocol 95 (GAME_VERSION
  -25) requires client, server and all modules rebuilt together. Older
  builds/demos are incompatible.
- `weaponShotCount` — MW2's `weapState[hand].weaponShotCount` (ps+0x200, its
  netfield's 3 bits, 0x742600): the shots of this pull of the trigger, 0 to
  `BG_SHOT_COUNT_MAX` (4). Predicted, never rebased. Protocol 92.
- `weaponDraw` — 2 bits, **full**: all four values used (`WDRAW_NORMAL`,
  `WDRAW_FIRST`, `WDRAW_ALT`, `WDRAW_MELEE_CHARGE`): the kind of draw, for a
  mode change the kind of drop before it (MW2's RAISING_ALTSWITCH and
  DROPPING_ALT states), and for the knife whether it is MW2's charge
  (weapAnim 9), written by `BG_BeginWeaponDraw` after its first-draw line (so
  a charge never spends a gun's first deployment) and set back to
  `WDRAW_NORMAL` by the two ends of a knife with no draw (the held trigger's
  lock at its end, its return to an empty hand). A fifth needs `msg.c`
  widened. Read every value by name.
- MW2's lunge: **protocol 96, GAME_VERSION -27.** `usercmd_t` gains
  `meleeChargeYaw` (an int holding MW2's 16-bit wire angle, which the client
  stores in the command itself, so prediction reads the yaw the server reads)
  and `meleeChargeDist` (a byte), MW2's usercmd +0x1C and +0x20. The codec
  compares both in its no-change test and carries them only with
  `BUTTON_MELEE` (16 and 8 bits, after `weapon`; MW2's
  MSG_WriteDeltaUsercmdKey 0x60E7CA-0x60E87C); the reader keeps the last
  command's without it, in both its branches (0x491F00, 0x49232C-0x49238F).
  The writer's base is the client's own last command and the reader's the
  one it decoded, so within a packet a fresh press with no lunge after a
  press that carried one is read with that press's (MW2's own carry, "The
  knife's reach and lunge are MW2's"; `action_wire_test.c` reads a whole
  packet as `SV_UserMove` does).
  The struct grows from 24 to 32 bytes with padding; it already mixed ints
  and bytes and nothing initialises it statically. `playerState_t` gains
  `meleeChargeYaw` (a full float), `meleeChargeDist` (8 bits) and
  `meleeChargeTime` (8 bits: ms left of the move, never more than
  `BG_MELEE_CHARGE_DELAY`, which `bg_public.h`'s static assert holds below
  256 with `BG_MELEE_DELAY`), MW2's ps+0x41C..0x424 and netfields 0x742900,
  0x742910 and 0x7428D0, appended after `grenadeTimeLeft`: a direction, a
  distance and a duration, none a clock, so the replay rebases none. No
  pm_flags bit (above) and no event (the four-slot ring is unchanged).
  GAME_VERSION -27 because pmove moves the same commands differently and
  `WDRAW_MELEE_CHARGE` is new; protocol 96 because the wire carries the five
  fields and the client and cgame gained the auto melee's import and export
  (next): client, server and every module are rebuilt together, and older
  demos do not play.
- Slot caches/attachments/flags, first draw, and pickup target/serial/hold are
  explicit playerstate net fields, not extra `stats[]` or `pm_flags` bits.
  Protocol 93 uses six bits per slot for the flags, including `BG_GUN_AUTO`.
  `weapFlags` uses four bits for `PWF_SELECTOR_HELD`, `PWF_USE_RELOAD`,
  the server's use/reload request, `PWF_SPRINT_RELEASE` and
  `PWF_RELOAD_INTERRUPT` (MW2's RELOAD_START_INTERUPT and RELOADING_INTERUPT,
  set only while reloading; protocol 92), and since protocol 94 a fifth for
  `PWF_PENDING_PULL` (a burst gun's pending trigger pull, MW2's
  `weapHandFlags` bit 0, netfield 0x7427E0; 16, above `PWF_SELECTOR_HELD`'s
  8), and since protocol 95 (GAME_VERSION -25) a sixth for
  `PWF_RELOAD_TOOK_DELAY` (32: a reload that took its gun's action delay, the
  fact MW2 nets as `weaponDelay`, netfield 0x7422F0; set only by
  `PM_BeginReload`, cleared when the reload's first segment ends and at the
  top of every command that finds the gun not reloading, so the state of the
  command a swap takes the gun out of the reload on still carries it; nothing
  reads it there). None is a clock, and none is rebased. A seventh
  needs `msg.c` widened. Beside it protocol 95 adds `reloadSettleClock` (16
  bits, MW2's `weaponDelay` width): the reload clock on the command an owed
  reload's delayed action paid the action, from which MW2 re-arms the delay
  for the first round; written only by step 4, cleared where the bit is. It
  is a reading of the reload's own clock, not a time, so the replay never
  rebases it. Protocol 80 adds `jumpLand` (signed 12 bits: `MSG_ReadBits`
  extends a signed width that is not whole bytes from the field's own top bit;
  read from the byte's, every value with bit 7 set came back negative and a
  client replayed the landing), `jumpWait` (10), `jumpOriginZ` (float) and
  `sprintUsed` (14): durations and a height, none rebased. Protocol 81 adds
  `cursorHintEntIndex` (`GENTITYNUM_BITS`; an entity number, never rebased) and
  widens `slotFlags` to 3 bits for `BG_GUN_GENERATION`, a slot's bit that never
  travels with a dropped instance. Protocol 83 adds `cursorHint`
  (`cursorHint_t`, MW2's ps+0x194): the hint's type, rewritten by every
  end-frame pass where the index is sticky. Server only, never rebased; pmove
  does not read it; cgame's use prompt draws from it. It replaced the
  gclient-only boolean of the same name. Protocol 84 (GAME_VERSION -13) widens
  `PS_CURSOR_HINT_BITS` to 3 for the Tactical Insertion's two types (own:
  pick up; enemy's: smash): six of eight values used, guarded by the static
  assert in `g_items.c`. A seventh and eighth fit; a ninth needs 4 bits.
  Protocol 85 (GAME_VERSION -14) adds `grenadeTimeLeft`, MW2's playerstate
  netfield (0x742550, signed 16 bits): the fuse of the offhand in hand, -1
  after a cook-out. Every offhand's fuseTime fits (the throwing knife's 30000
  the longest). A duration, never rebased by the replay. `EV_GRENADE_SUICIDE`
  (MW2's 0x5d) is appended to `entity_event_t`.
  Protocol 87 (GAME_VERSION -16) adds `moveClass` (`PS_MOVECLASS_BITS` 4,
  beside `perks`): MW2's class speed (`moveClass_t`, nine classes, the riot
  shield's included, guarded by the static assert in `bg_loadout.c`). Spawn
  owned and predicted; not a clock, so the replay never rebases it.
  Protocol 88 (GAME_VERSION -17) is MW2's stance and prone. `viewheight` is a
  float (MW2's eye curve passes through fractions; same offset and size).
  Beside it: `viewHeightTarget` (8, `BG_EYE_*` in MW2 units above the feet,
  0 = never set), `viewHeightLerpTime` (`PS_EYE_LEG_BITS` 10: ms into the
  running leg, always below `BG_PRONE_LERP_MS`), `viewHeightLerpTarget` (8,
  0 = no leg), `viewHeightLerpDown` (1), `proneDirection`,
  `proneDirectionPitch` and `proneTorsoPitch` (full floats, MW2 ps+0x160..)
  and `prevCmd` (17: MW2's oldcmd, `BG_PrevCmdPack`, written per command,
  never per step). None is a clock: the replay rebases none of them. The
  usercmd carries the stance in bits 22-24 (`BUTTON_PRONE`, `BUTTON_CROUCH`,
  `BUTTON_TEMP_STANCE`; 25-31 spare). An ET_PLAYER entity carries MW2's
  `EF_CROUCHING`/`EF_PRONE` (bits 20, 21: the entity's `eFlags` is 22 bits,
  which also lets `EF_TEAMVOTED`, bit 19, through), the eye unsnapped in
  `origin2[2]` and, while prone, the body's yaw and pitch in `origin2[0..1]`
  (`BG_PlayerStateToEntityState`); never in `playerState_t.eFlags`, whose 16
  bits would drop them. The legs anims gain `LEGS_IDLEPR`, `LEGS_CRAWL`,
  `LEGS_CRAWLB` (40 in all; legsAnim stays 8 bits with the toggle at 128).
  The stance events can come every Pmove step (`EV_STANCE_INVALID` while a prone
  turn stays blocked, `EV_STANCE_FORCE_STAND` on a ladder with a crouch or
  prone bit, any FORCE event until the client's stance is reset), and they
  share MW2's four predictable slots: a command Pmove chops into five or more
  steps (pmove_fixed with a small pmove_msec, or a long command) can push its
  shot out of the last four that `ClientEvents` reads, as MW2's ring would.
  Never special-case it; `stance_test.c` prints the cases (with 66ms chops
  the shot always stays).
  Dropped ET_ITEM uses `generic1` for attachments, `time2` for packed magazine
  and reserve, `otherEntityNum2` for chamber debt, and `time` as a spawn serial.
- cgame imports are appended after `CG_KEY_GETBINDINGNAME`:
  `CG_SETUSERCMDKICKANGLES` (115, QVM stub -116 in `cg_syscalls.asm`) passes
  the view kick as three floats by value, which the engine reads as
  `VMF(1..3)`, and `CG_SETAUTOMELEE` (116, QVM stub -117) the auto melee's
  answer as two floats and three ints by value (`VMF(1..2)`, `args[3..5]`).
  Keep the traps' parameters scalar: a QVM call has no C
  wrapper, so a `vec3_t` parameter would push one word, the pointer, and the
  engine would read garbage. `run-kick.sh` checks both through q3lcc-built
  QVMs. The import numbers above them never change. The one cgame export
  added is `CG_AUTO_MELEE`, appended after `CG_EVENT_HANDLING`, two ints. A new
  cgame on an older client calls an import that client does not have, which
  is one more reason protocol 86 (and 96, the auto melee's) needs the client
  rebuilt with the modules.
- The pose traps (`CG_R_BUILDMODELPOSE`, `CG_R_BLENDMODELPOSES`) and
  `refEntity_t` with its pose (`cl_vm.c`) take their QVM pointers through
  `VM_ExplicitArgBlock`, which drops the game when the block runs past the
  VM's memory, so a QVM cgame passes `cg.weaponPose` to either renderer as
  native cgame does. The other traps still use `VMA` (`VM_ArgPtr`), which masks
  only the start; give a new trap that hands the engine a whole block
  `VM_ExplicitArgBlock`. Each renderer skins from a pose only when its joint
  count is the model's, and `RE_BlendModelPoses` never writes past
  `MAX_MODEL_JOINTS`.
- Event rings: **protocol 86, GAME_VERSION -15** (one bump with the view
  kick's import and client-side bullets). The playerstate's
  `events[2..3]` and `eventParms[2..3]` (8 bits) sit beside `[0..1]`; the
  entity's `eventSequence` (11 bits), `events[0..3]` and `eventParms[0..3]`
  (8 bits) take Q3's `event`'s place in the netfield order, and `event` moved
  to the end: it is the cgame's working copy, which the server never sets.
  `entityState_t` grew by nine ints, so `sharedEntity_t`/`gentity_t` offsets
  moved: the engine, the server and every native and QVM module are rebuilt
  together, and older demos do not play. Event numbers are 8 bits on both
  rings, so `entity_event_t` stays below 256 (it ends at `EV_STANCE_INVALID`,
  95, well under; `bg_misc.c` asserts it and one name per event); parms are 8
  bits as before (a weapon, a direction byte, a sound index). Client-side bullets add no field: the server simply stops sending
  hitscan impact, tracer, blast and beam temp entities, so a client older
  than protocol 86 would draw none.
- `perks` is a five-bit spawn-owned playerstate field. All three class perk
  slots share the roster in `bg_loadout.c`; duplicate nonzero IDs are invalid.
  Muscle Memory (`PERK_MUSCLE_MEMORY`, ID 1, the ID Quick Reload was saved
  under, so saved classes keep it) is MW2's Sleight of Hand and its Pro. Its
  reload retimes authored notes, segment endpoints and presentation via
  `BG_ReloadTime`/`BG_ReloadSegmentTime`, never by changing clock progression or
  note/holster/fill ordering. Fire/bolt, swap and pickup timings stay unchanged.
  Its aim is MW2's Sleight of Hand Pro (`specialty_quickdraw`): the aim clock's
  step times `BG_QUICKDRAW_SPEED_SCALE` (1.5, `perk_quickDrawSpeedScale`,
  0x4A85AF-0x4A85D1) both ways, aim in and aim out (`BG_AdsSpeedScale`, the
  catalog's `adsSpeedScale`, read only by `BG_AdsLerp`). Only cgame runs that
  clock, so pmove, the server and prediction never see it: no GAME_VERSION or
  protocol change.
  Inaudible filters shared footstep events only; falling damage events still
  reach the server, which separately applies 9 Lives (no fall damage).
  Lightweight is MW2's: x1.07 on the class speed (`BG_MoveClassScale`, the
  catalog's `movementPercent` 107), which only the ground walk (and its wading
  clamp) reads; never the air, a ladder, swimming, the jump or the bob, and
  never by mutating `ps.speed`, jump impulse or timers.
  Second Nature raises the per-gun class attachment limit to two. The G19
  supports Select Fire and other compatible guns support Red dot.
  Pickup instances keep their own attachments regardless of the looter's perks.
  Class format 2 stores attachment masks; format 1 retains `cg_sight` fallback.
  Run `dev/tests/run-perks.sh` and the loadout suite after perk changes.
- `stats[]` — **15 of 16 used in baseq3; all 16 in missionpack.** Every entry round-trips as a SIGNED
  short (`MSG_WriteShort`) except `STAT_WEAPONS` and `STAT_UNCHAMBERED`.
  Both weapon masks are full-width so guns at IDs 15+ keep chamber debt through
  prediction corrections. Other bitmask stats still have the bit-15 trap.
- `STAT_LADDER` packs attachment, holster destination, jump separation latch,
  and 12-bit inward-facing yaw into bits 0–14. No bit 15, no extra pm_flags.
  Ladder contact stamps `BG_LADDER_DROP_TIME` before the unchanged note pass
  (a gun's drop already running keeps its own time and gets no mark);
  its destination completes before queued ammo fill, just like a normal holster.
  Like any weapon change it waits for a latched quick action (MW2's
  CheckForChangeWeapon refuses the melee and offhand states) and for a shot's
  last command, hangs under the held trigger's lock, and is cancelled when the
  ladder is left before it ends ("The ladder's holster is MW2's weapon change
  to weapon 0", above): all of it is these same bits, `weaponstate` and
  `weaponTime`, so nothing was added to the wire. Never add a
  reload/NAC-specific ladder branch. See `dev/LADDERS.md`.

## Weapon animation assets

- Source SMDs in `assets/source/<model>/`; built IQM + clip table in
  `assets/baseq3/models/weapons2/<model>/`. CMake copies `assets/baseq3` into
  the build's `baseq3` on every build.
- `dev/tools/import_spas.py` runs under `blender --background --python` and
  builds the IQM. **`SOURCE_FPS` is 60**, inferred, not stated by the pack;
  it is only the rate of a clip with no gameplay time. Every SPAS clip with
  one is played over it (`CLIP_SECONDS`): the draw and drop, the fire clip
  (MW2's fireTime 469 + rechamberTime 467 = 936) and the reload's three (1000,
  666, 1000), the pack's fire and reload clips stretched to them, the owner's
  call until the art is re-made. It will not overwrite a hand-edited
  `view.cfg`.
- The SPAS's draw and holster are Peace's own keys, authored in
  `assets/source/spas12/draw.json` on the path of MW2's pullout and putaway
  (measured from the owner's install: `dev/MW2_VIEWMODEL_ANIM.md`, "MW2's SPAS
  and tactical USP") and baked by `build_spas_sprint.py` (no Blender); the
  pack's `draw.smd` is no longer in the IQM, only in the importer's `.blend`
  preview. The gun comes from behind the right shoulder, upside down and
  pointing back, over the top and down into idle's hold, 26 frames over the
  1075ms; the holster swings it back over in 829. Each is a list of keys for
  the gun's joint (how far over, to the side and canted, and where), the
  trigger hand on the grip as far as the arm reaches and the pump hand coming
  on, or leaving, over a span. The first raise is the same pullout
  (`first_raise.json`). The pullout starts off the screen, as MW2's does, for
  about its first quarter, and the holster ends off it. The keys are offsets
  from idle's hold, MW2's from MW2's and Peace's from the pack's, which is
  7.7 units nearer the eye: so the earliest rolls take the gun out of the
  bottom of the view for a few frames where MW2's stays on ("Known SPAS
  gaps"). Every clip is baked as continuous tracks
  and `view.cfg` ends with `tracks`; `gun.json` names the gun's own joint
  (`Base`, parentless, the model's first) and where on the gun it sits
  (`origin`, the grip: the baker moves the joint there in the bind and in
  every clip, and nothing drawn moves). After tuning either file run the
  baker, its `--check`, `dev/tests/spas_asset_test.py` and `run-loadouts`:
  where the gun's joint is on the far side of idle (from an eighth of the way
  up `raise` and `first_raise` to their end and in `drop`'s last frames, and
  no other joint anywhere) is pinned by both tests, and `POSE_GUN_TURNS=1
  out/tests/weapon-pose-test` prints the turn each timing gives.
- Clip lengths and the gameplay timers in `bg_pmove.c` are the SAME numbers.
  When they disagree the clip is time-warped to fit and reads as jittery.
  The G19's draw and holster are the exception, on purpose: authored over
  MW2's pullout and putaway lengths and fitted to their times, as MW2 fits
  them, so that a forced idle runs them on at MW2's speed ("The turns emerge
  from the mix").
- Material strings are baked into the IQM (`models/weapons2/spas12/...`), so
  moving an asset folder breaks its textures until re-export.
- Every SPAS time is the dumped MW2 multiplayer `spas12_mp`'s: holster 829ms
  and draw 1075ms (`dropTime`/`raiseTime`), the shot 469 and the pump 467 with
  the shell chambered 449 into it, a reload start of 1000 with its own shell at
  600, 666 a shell after it and a 1000 end, sprint in and out 300 (loop 699),
  aim 200/200, and a first draw of 1075, the plain pullout as MW2's
  (`firstRaiseAnim`). `view.cfg`, the IQM and the importer (`CLIP_SECONDS`)
  carry those same lengths; the authored clips are stretched uniformly to them
  until they are re-made (`view.cfg`'s header lists what that shows). The end's
  close note (488, the frame it always had) is Peace's own. Ladder holster
  stays the universal 100ms. Transition-note ordering and YY cancellation are
  unchanged.
- Export IQM triangle indices clockwise for Quake's GL_FRONT culling, while
  retaining outward normals. Blender keeps CCW indices. Reusing Blender order
  in the game renders inside surfaces and hides the front post during ADS.
- `peace_spas.shader` maps the gun material explicitly to `gun_skin.jpg`, an
  original generated UV skin. The explicit map avoids an older loose `gun.tga`
  shadowing it after a build. Re-exporting must preserve authored textures.
- SPAS sprint has separate non-looping entry (300ms), looping carry (699ms),
  and non-looping exit (300ms), `spas12_mp`'s. `dev/tools/build_spas_sprint.py` bakes the
  original motion from `assets/source/spas12/sprint.json` without Blender;
  the full importer invokes it too. Sprint-in/out follow predicted transition
  locks for presentation only. Sprint/holster retention also covers draw,
  drop, initial pullout and fire/bolt clips through the generic layer owner.
  Both renderers, native and QVM alike, blend skeletal poses; the frame-only
  crossfade of the released source is the fallback for a model without poses. The full authored clip coverage currently belongs to SPAS;
  legacy placeholder weapons still need their own animation assets.
- Known SPAS gaps: the draw and the holster follow single-player's
  `viewmodel_spas12_pullout` and `_putaway`, the set the owner's first dump
  held; multiplayer's `spas12_mp` names `viewmodel_spas12_HB_*`, in the
  signed zones, not yet read. The hands still use a flat placeholder, and
  the pump hand shows open as it comes on to the gun and leaves it. The hold
  is the pack's, not MW2's: the gun's joint rests 3.9 ahead of the eye, 2.7
  to the right and 3.5 below, where MW2's `tag_weapon` rests 11.7 ahead, 3.9
  to the right and 4.8 below, its grip just inside the bottom of the view.
  With the same path the earliest rolls therefore pass below the view for a
  few frames, against the owner's rule (the SPAS never leaves the screen
  completely), where MW2's gun never leaves it once it has come on. The
  arms are stubs that end just off the screen: at MW2's hold their open ends
  show at rest and in most clips, so the hold moves when the hands are
  re-made with arms, not before, and the path is not bent to hide it.
  The source mesh references missing `mw2_spas12.bmp`/`v_hands.bmp` atlases;
  other bundled BMPs do not match this model's UV layout. See `dev/SPAS12.md`.
- ADS reset tracks the player `EF_TELEPORT_BIT` edge, not `thisFrameTeleport`:
  prediction owns that flag and never clears it during interpolation/demo play.
  Repeatedly using it would pin the ADS blend at zero.

## Tests

`dev/tests/run-shotgun-reload.cmd` builds and runs `shotgun_reload_test.c`,
which `#include`s `bg_pmove.c` and drives `PM_Weapon` directly — reload
segments, ammo conservation, swap/sprint ordering and the fire cycle, plus
shoot-reload resets (instant reload, fastest NAC, Fayde, YY too early) on every
gun with a worked action, the close note's chamber commit (early, exact and
late cancels by swap and ladder, at every command length), MW2's shot ending READY
on its last command and the action starting from READY at the open note on the
next (`TestPumpIsItsOwnState`; frozen, the shot stays FIRING until the freeze
lifts, and a trigger down as it lifts fires it again with its action owed, as
MW2's, `TestFrozenShotEnd`), a sprint begun in the
shot, on its last command or on the READY command after it lowering the gun on that
READY command with the whole action still owed, and one begun in the action or on
any command around the close note waiting for the whole cycle (`PM_Weapon` alone and
full `Pmove` with a real sprint press, SPAS and M300, at every command length) and the aim a
NAC carries onto the incoming gun through full `Pmove`. Every
timing in it is read from the shipped tables; never write a literal there, or
retiming a weapon breaks the test without telling you anything. Its reload
tests pin MW2's trigger against a segmented reload (a press in the start's
first 0.4 forgotten, the segment the trigger stops always played out with its
round, the start's own shell, MW2's reloadStartAdd, counted from its notes),
the reset read from the reload's first segment (a magazine's loop where there
is no start), and `TestPumpCannotBeShortCircuited` MW2's held trigger (no second
shot until a release). `dev/tests/trigger_test.c` (in `run-masterkey`) drives
the held trigger through the real `Pmove` and the client's selection at 8, 16
and 33ms commands: the lock on the SPAS, the M300 and the Masterkey (the
action from the shot's last command, no shot while held, the release), full
auto, what releases the lock (YY, a grenade's return, a swap with the count
at its limit), the shot count's cap at 4 through YY within one pull (each
count through the real codec), the last round held (the reload out of the
shot, the dry fire with nowhere to go), the knife's end (from an empty hand,
nothing to lock), and the reload's stop (a segmented reload's; a magazine's,
the M300's, is never stopped and fires on its last command).
`TestHeldEndOnTheBolt` finds, from the tables, every command length from 8 to
66ms at which a single-shot gun's close note and its action's end share a
command (the SPAS's 18ms tail: 24 lengths), and a hitch at 8ms that spans
both: with the trigger held the action is worked again there, owed, three
times over, a knife pressed on it is lost, the trigger let go pays it on that
command, and nothing fires until a release.

`dev/tests/run-masterkey.sh` (and `.cmd`) also builds `state_end_test.c`:
what the command a weapon state ends does, MW2's `ProcessHand` (0x579450),
through the real `Pmove` at 8, 16 and 33ms commands for the SPAS, the M300 and
the Machinegun. The sprint-out's last command readies the gun, with no time
over, and is over (the
shot, an owed action and an empty magazine's reload come on the next; a reload
press is taken on it); a sprint on again in the sprint-out waits for its end; a
swap queued behind the knife's or equipment's return, or an empty hand's
after equipment, begins the command after it ends, while equipment pressed then comes out; YY
while sprinting is READY on its command, working an owed action first; a gun
with no fire clip (the Machinegun) reloads the command after its
last round's lock with the
trigger up (a burst gun, the M16 rifle, on that crossing itself, out of its
cooldown's READY, trigger up or down); equipment pressed on the knife's hit, or on the command
an empty hand's return from equipment ends, is prepared on that command (with no use
hint, out of the empty hand, it is in hand and ready on it; a command later its
prepare plays), and a knife pressed there is lost, after the flash as after
the frag; the knife's own return to an empty hand has no such command (a knife,
a gun asked for and equipment are all taken on the command after it), and
equipment pressed during that knife comes out of the empty hand under it
(straight out with no use hint, in hand and ready on the hit's command; the
empty hand's drop with one) and goes back to it, a gun asked for drawn two
commands after on its ordinary raise; every crossing leaves no time over (a
raise's end, normal, first or alternate, a quick raise's, a reload's with its
button held) and equipment's throw holds `BG_QUICK_ACTION_HOLD` whole from its
command, the rapid drop, the quick raise and the recovery's end following on
their whole times, for the frag, flash, Semtex, TI and throwing knife;
a knife pressed on a reload's round or settle is lost while the round seats
or the pump is paid, and one pressed on the SPAS's reload end's close note
is taken (MW2's RELOAD_END has no delay; the M300's magazine reload has no
end). The held trigger at
those ends (`TestHeldTriggerAtTheEnds`): with the SPAS's or M300's pull spent
(a frag thrown out of the lock, the trigger let go after the return) the
sprint-out stays lowered under the lock while the trigger is down and ends
READY when it is let go; YY with the trigger pressed on its command fires there,
or works an owed action first; a frag on the knife's hit with the trigger held
is prepared there and the gun's unlocked return fires on the next command; and
after a swap on a reload's settle the other gun's raise, the reload having
begun a new pull, ends unlocked. Only buttons are pressed, and every time is
read from the tables or from the lock pmove stamped. `ladder_test.c`'s
`TestHeldTriggerGrab` grabs a ladder during the knife's quick raise: ended
under the held trigger's lock it is READY, and the ladder drop starts on that
command; let go, on the command after. Grabbed during the knife itself, its own
end under the lock is READY and the drop, on the knife's last command.
That drop then hangs, and the jump starts the pump it owes.
`TestHeldTriggerHolster`, which pinned Peace's old holster (no lock, always
the raise on leaving), now pins MW2's ladder with the trigger held, through
the real Pmove on the ladder BSP at 8, 16, 33 and 66ms, every command worked
out from the tables: the SPAS, the M300 and the Masterkey hung with the pull
spent for no time, 3 seconds and 10 (`BG_LadderHolsterDown` throughout) and
the jump's own command firing (chambered) or starting the whole action
(owed); the grab in the shot (the drop on its last command), before the bolt
(the command before the bolt's too), on the bolt's own command (empty hands at
once, and the raise that then waits under the lock) and the command after it;
the trigger let go on the ladder (`WEAPON_LADDER` on that command, the raise
on leaving, no hang) and on the jump's command; the jump inside the holster;
a full-auto gun never hung and firing on out of a
holster left (`TestFullAutoLadder`); a holster left with the trigger up, and
the grab and the jump on one command, which puts nothing down
(`TestLadderLeftInHolster`); the top climbed off with the trigger held, the
shot on the command the ladder lets go (`TestHeldTopExit`: every way off is
the same cancel); the leaving command's knife, frag, reload and Y,
and a Masterkey's holster left toward another gun, no mode change
(`TestLadderLeavingCommand`); and a hang and its cancel replayed from a
snapshot (`TestHeldPredictionReplay`). `TestSwapDropOnLadder` is a swap's drop
already running at the grab: its own time across the grab, `WEAPON_LADDER` at
its end and the named gun's raise after the jump; the jump inside it; Y back
on the ladder (no cancel there, the cancel on the leaving command); with the
trigger held from a spent pull, hung and fired on the jump (Y back) or ended
in the empty hands (no Y back); and equipment's drop, which is no hang.
`TestG19Ladder` is the G19 with Select Fire: in semi the holster hangs and the
jump's command fires, in auto (set through the real selector) it never hangs,
and a ladder grabbed during the SF is a ladder grabbed in a pump (the SF is
worked as a bolt: before the click's command the SF is lost, on it the hands
are empty at once and the mode is not committed, after it the new mode
stays); `TestSFLadderLikePump` grabs the SPAS's pump and the SF side by side
around their close notes and requires the same commands (left by a jump, the
pump is worked again and the SF is not). `TestGrabOnTheReloadsDelay` is a
reload taken on the close note's command (`+reload` on it), on the SPAS and
the M300 at all four rates: grabbed on its moved first round's command the
hands are empty at once, the round lost and the action paid; grabbed a
command earlier the holster runs its time.
`TestHeldTriggerBurst` is the burst gun there, at the same four rates: the M16 rifle's burst playing out on a
ladder grabbed inside it, the drop on the last shot's crossing (the
cooldown's command), hung with the trigger held since the first shot for no
time, 3 seconds and 10, and the jump's command firing one round (the count 3
to 4), then its cooldown and the lock; the jump inside the drop; the grab in
the cooldown and under the lock after it; and the three ways the gun is put
away instead (let go on the ladder, the trigger tapped, a fresh press inside
the burst, whose pending pull ends the drop with the trigger down and is a
whole burst after the raise). `TestSwapDropBurst` is the two together: Y
inside the burst waits for it, the swap's drop begins on the last shot's
crossing and the ladder grabbed inside it keeps its time; with Y back the
held trigger hangs it and the jump fires one round, a pending pull ends it
with the trigger down and is a whole burst after the raise, and without Y
back it ends and the jump raises the other gun. `QuickTick` holds the
picture's hang to pmove's after every command (`PictureAgrees`).

`dev/tests/mnac_test.c` (in `run-masterkey`) is MW2's reload that takes its
gun's action delay, through the real `Pmove`, the client's selection and the
server's use step at 8, 16 and 33ms commands, with and without Muscle
Memory, every command counted from the action's landmarks (C its close note's,
E its end's) and every time from the tables: X on the command before C (and
`+reload` on C) begins the reload on C with `PWF_RELOAD_TOOK_DELAY`, the
action paid with one event, its first round on D (the round's time less the
action's delay) and the rest of the reload the ordinary one's; Y on D instant,
paid, the round lost, Y on C the plain NAC (owed), Y on every other command
from C to D+1 a whole drop; X a command earlier the owed reload (its settle
the fastest NAC, Y on C the skree, its first round re-armed from its settle,
whose reload clock lives through the first segment, crosses the real codec and
is gone a command after a swap), X on C no window; on D a knife lost (and
no other command of the first segment a delay command), a frag prepared and a
sprint lowered at once; on D-1 each ordinary; the trigger pressed on E fires
nothing on the server; held from the shot, C and its window a command sooner;
a freeze from C begins nothing, one after C keeps the round on D; the server's
state between C and D through the real codec and the commands replayed from
it reach D, and from an owed reload's base before its settle or between it
and its first round, the round; the SPAS at every command length from 8 to
66ms that puts its close note and its end in one command, the trigger let go
and held (the lock ends the action first, and the reload pays it; let go and
pressed again on that command, it fires on the next); the Masterkey (its
round where an ordinary reload's is, every command the ordinary reload's,
also with a command of another length that leaves the reload's clock 1ms
short of the round; begun owing, its round a command after an ordinary
reload's) and the G19's SF (nothing owed, no window). The branch with no
round in the first segment is written from the table and was checked on the
SPAS's pre-MW2 tables, which no shipped gun has any more; so was an owed
reload's round no later than its settle, on a start shell moved to 400ms.

`dev/tests/macro_test.c` (in `run-masterkey`) plays the public MW2 binds
(players' IW4x macros, written for `com_maxfps 57`; `dev/MACROS.md`) through
the real selection (`cg_weapons.c`), the real `Pmove` and the server's use
step at their own 17ms commands (`spasnac125` at 125's 8), with
`macro_player.h`'s bind player: a bind's text becomes commands as MW2's
client and ioquake3's make them (the buffer run twice a frame, `wait` counted
a run each, the key read by the frame's first run, a Y's selection and its
cancel of equipment in the next frame's command). The binds are not a source
for what MW2 does; each has to land on the command the tables give for its
trick, a frame either side a whole drop: the NACs on the reload's settle
(`spasnac`, `spasmaranac`, `spasnacm`, `internac`, `internacm`, and
`spasnaceq`'s flash in hand at once on it); the reload NACs on an owed
reload's re-armed first round at two frame rates (`spasreloadnac`,
`spasnac125`), on the third pass's shell with every segment counted afresh
(`3spasnac`) and on a magazine's round (`interreloadnac`, `intermararnac`);
after a shot fired by hand and Y, Y, which works the action again from its
start, the bolt NAC on its close note (`intertittynac`, `spastittynac`,
`intertittynaceq`, `spastittynaceq`), the M NAC (`spasmnac`: X on the command
before the close note's, Y on the moved round's, the client's shot on the
action's end) and the skree (`interskree`, `spassnacyy`); the Moni
(`moninac`); the fake shot (`fakeshot`, `fake`); the zoomload (`zoomloadtk`:
the Y's cancel in one command, X let go on the command the rifle is back, a
client that has the bit reloading where the server aims); and what the sprint
binds leave the gun doing (`shotroll`, `glide`, `Tacflip`, typed and with the
stick's first frame a part of one). `TestKeyRun` shows that no other reading
of the buffer lands them all. `macro_client_test.c` (in `run-stanceinput`)
holds the player to the real `cmd.c`, `cl_keys.c`, `cl_input.c` and
`cl_cgame.c` frame for frame: every line typed and through `bind` and `vstr`,
every wait count and form, a wait left at a line's end, a line bound to the
key itself, and the Y press (in the next command only, kept across a second
draw, never console text). The binds whose numbers MW2's code does not give
are listed in `dev/MACROS.md` and not followed. Both tests read the shipped
`assets/baseq3/peace-macros.cfg`: `macro_test.c` requires every line it plays
to be the file's own text under the bind's name, the file's frame rate to be
the one played, and (in baseq3's numbering, which the class strings carry) the
class each line is played with to be the class the file lists it under, every
class in the file used; `macro_client_test.c` runs the file through the real
console (`set`, `bind`, the buffer's quotes and comments), each class variable
through `vstr` into `peace_loadout`, and each key the file binds, whose frames
have to be the player's.

`dev/tests/sf_test.c` (in `run-masterkey`) runs the SPAS's pump, the
M300's bolt and the G19's SF side by side through the real
`Pmove`, the client's selection and the server's use step at 8, 16 and 33ms
commands, and requires the same commands counted from each action's own
start, close note and end, at every place each gun has as a command of its
own (the SPAS's 18ms after its close note makes the command after its close
note its last at 16 and 33ms: those places are compared between the other
two), and the bolt's rule: Y (and `weapalt`) from the
hip and aimed, at the action's first command, inside it, on the command
before the close note, on it (the NAC: instant, not closed) and after it; a
sprint inside it and a sprint then Y; YY; a frag; the trigger held from inside
it and tapped on its end; a spent pull held through its end (MW2's lock there:
the SF begun out of a full-auto spray under an M16 burst's pull); the
close note's event on a NAC; a freeze; a knife and a reload on every command
of it, with Muscle Memory too. Back on the G19 after an SF NAC the SF is lost
(rule (e)): its mode as it was, nothing worked again, a new press a whole
SF from 0 (where the pump is owed and worked from its open note).
`TestSFEdges` pins the SF's own press: on an empty G19's last command it
is reloaded out of on the next (step 4e: one frame of the SF shows first,
the reload on time; the owner has left it as it is for now), and pressed
again on its end it starts the next. `weapon_pose_test.c`'s `TestSFPicture`
holds its picture to the pump's at 8, 16 and 33ms: released into a drop,
carried by a sprint, kept through the sprint swap's holster, in a forced idle
after YY, taking over a sprint YY's forced idle at the move layer's crossfade
(beside the SPAS's shot), never snapping, and the idle at rest after it,
though `weaponAnimSeq` still names the SF (after it played out, after YY
lost it, on the next gun).

`dev/tests/burst_test.c` (in `run-masterkey`) drives MW2's burst fire on the
M16 rifle through the real `Pmove` and the client's selection at 8, 16 and
33ms commands: a tap (three shots on 0, c and 2c, the cooldown, the gun free
on C); held (the lock from C until a release); a press in the cooldown or
inside the burst, held (the next burst on C, each state through the real
codec) and let go again; Y, the alt switch (trigger up, held, pressed again),
a held and a tapped reload, a knife and a frag tapped, held and pressed after
the last shot, the knife's end with the count on the hand, a sprint, a
freeze, a death and a ladder, each asked for inside the burst; 2 rounds and 1
with a reserve, with another gun and with nothing anywhere (the dry fires);
YY inside the cooldown and a count carried from a Masterkey shell (read from
MW2's code); the use/reload bit on the server and in a client's replay; the
rifle's reserve at spawn, first raise, reload and sprint times; a
trigger worked as the bots work theirs (`BG_TriggerNeedsRelease`) on every
fire type; and the G19 beside it (`TestG19`: semi one shot a pull and auto a
shot every fire time, its SF's press, click and end, never a burst
pending, with a pending pull left over from the rifle and without one, the
whole playerstate compared command for command; and the trigger held through
the swap from the rifle in each mode). Every count and time is read from the
fire type, the generated headers and `BG_BURST_FIRE_COOLDOWN`. `bullets_test.c` has the rifle among
its guns (every round of every burst drawn where the server's went, on the
shooter's and a watcher's screen) and its damage by range through the real
`ClientThink`, `FireWeapon`, `Bullet_Fire` and `G_Damage`
(`TestRangeFalloff`).

`dev/tests/run-loadouts.cmd` (or `.sh`) checks class validation/persistence,
modulo selection, same-update YY firing, reload/pull-out cancellation, tap/hold
actions, the sprint latch and its ending conditions, aim with sprint held, MW2
air control (stick-only push, aim scale, stopspeed floor, ladder exempt), MW2's
walk through the real Pmove against MW2's own arithmetic at 8ms, command for
command (run, rifle class, sprint, strafe, backpedal, crouch and aim: steady
speed, 90%/99% times, a second's distance, the stops), every class's run,
sprint, crouch, aim and half stick (the secondary and a pickup keeping the spawn
class), the sprint strafe (a 132ms command scales once), the pitch clamp, the
70/50 body (a 70 gap stands, 69 does not), all ten action bits through the
actual network codec, and pose release. It
also builds `knife_missile_test.c` (the throwing knife's real launch, impact,
carry and rest code), `knife_corpse_test.c` (the real `CopyToBodyQue`,
`BodySink`, `G_FreeEntity` and use code with a carried knife) and
`missile_draw_test.c` (the real `CG_Missile` and snapshot lerp, a planted
Tactical Insertion's rest pose and glow included). `TestTacticalInsertion`
drives the TI's quick drop, 2630ms ignite, queued tap, hold, Y cancels,
recovery and sea lion chain through the real `PM_Weapon` in both numberings;
`TestHoldThrowsBeforeCancel` checks MW2's HOLD for every offhand: a tap queued
and thrown on HOLD's first command, a re-press held through the prepare, the
throw before Y unless an offhand button (either one) is held across both
commands, and the cancel allowed (Semtex, throwing knife, TI) or refused (frag,
flash, whose Y waits behind the recovery). `TestFragCook` drives the frag's
cook: the fuse at the release, the cook-out at every command length and on every
step of a several-step command (with and without a gun), the event's frag, a
hand that lives keeping the -1 until the next offhand, a death, and a ladder
grabbed while cooking (the fuse runs on, the throw or cook-out, then the ladder
drop on the command after the latch would clear without one).
`offhand_server_test.c` (sh only) runs the real `ClientThink`,
`ClientEvents`, `FireWeapon`, missiles and `player_die`: every launch velocity,
start time and fuse, the cook-out's suicide and explosion (also on commands
the real `Pmove` chops, pmove_fixed or not, gun or empty hand), god mode and a
kill in its raise, the death drop of every class, a release on the
command a fall kills its holder, and `player_die` stopping a lunge across the
ground (MW2's 0x42BC9A), its move running out on the corpse at 8, 16 and 33ms
commands (`TestLungeDeath`).
`knife_lunge_test.c` (`.sh` and `.cmd`) is MW2's lunge through the real
`Pmove` on the stance suite's brush world, every position and velocity after
every command against MW2's arithmetic written out apart from the code (the
x87's 53 bits as doubles, its stores as floats, the engine's snap to
nearest), every count ceil(time / msec) from the press, at 8, 16 and 33ms,
a 132ms command and `pmove_fixed`: pmove's frame time MW2's, and the whole
lunge with it command for command at every length from 1 to 66ms
(`TestFrameTimes`); the press command's fields and
`weaponDraw` for every distance (0, 1, `BG_MELEE_RANGE` and one past it, 98,
146, 255) and four yaws; the first velocity 2d/T along the yaw; the forced
command; the last move and the hit on one command; the end at 1159 (800
plain) into the quick raise; sprint and aim refused throughout
(`TestLunge`); up and down a slope (`TestSlope`); out of an empty hand, the
gun's first deployment kept (`TestEmptyHand`); the air, no distance and a
ladder refused, steep ground and a body underfoot taken (`TestRefusals`);
crouched, prone, out of a sprint and out of an aim, and none with the M300
scoped (`TestStances`); a wall and the target's body (`TestBlocked`); a
ledge (`TestLedge`); a ladder (`TestLadder`); equipment in it and on the
hit's command (`TestEquipment`); the held trigger's lock at 1159 and 800
(`TestHeldTriggerEnd`); a freeze, knockback, a held jump and a corpse; a
rise given before its first step kept along it (`TestRise`); the movement
direction forward from its first step out of a backward or sideways walk
(`TestMovementDir`); a
press on a chopped command's first step and a lunge ending inside one, the
forced forward on its later steps (`TestChopped`); from every command's
state through the real codec the rest replayed exactly, the server's commands
read in packets of four as `SV_UserMove` reads them (`TestReplay`); and MW2's
codec carry, a press refused through the M300's scope with a lunge, a
release and a fresh press sent with none in one packet: the server reads
the first press's lunge, lunges and ends its knife at 1159 while the client
knifes in place and ends at 800, and with the fresh press first in its own
packet, or with a lunge of its own, both run alike (`TestPacketCarry`).
Pose checks cover source retention, ladder holsters, loop/endpoint semantics,
reload/action exclusions, ordinary sprint reversal and frame-only crossfades,
plus YY flow (reversed draw, MW2's forced idle frame by frame, fire cut-in,
a raise's own end, a holster and a sprint taken out of a forced idle) and a
sprint over the
shot (lowered on the READY command after it, the fire clip still on screen
across that command, the whole action played from its open note once back up)
or the action (fire clip to its end, entry from rest after it), and the one
fire clip played across the shot's READY command with no release eased over it
(`TestShotPictureAcrossReady`), through the real `PM_Weapon`, which is why the
pose test links
`pickup_pmove_driver.c`.
`TestLadderHeldPicture` is the ladder's holster under the held trigger: down
its drop clip and the lowering over its own time, held at the drop's end and
stowed for 3 seconds of the lock, then in hand at once into the shot or the
action, into its forced idle with the trigger let go (the lowering going with
the drop's weight, never a snap), crossfaded from the pose shown out of a
holster still on screen, and kept to its end toward another gun; grabbed again
inside the forced idle (out of a hang let go on the leaving command, and out of
a holster left with the trigger up) its drop starts over from the pose on
screen and the lowering goes down from where it is, and
the raise after `WEAPON_LADDER` carries no lowering. `TestLadderKeepsDrop`
(which pinned the old ladder restamp of a running drop as `TestRestampLower`)
is a swap's drop, or the draw it reversed, running on at its own fit across a
ladder grab. `TestCutIn` is the correction's cut on its own: the drop clip's
first frame at full weight over a retained clip, a sprint and a release, the
whole drop's rate after it (a sprint on from there carries it on at that
rate), the cut made once (a stereo second eye, a later frame on the same
command), and a request for another command or gun let go.
`equipment_view_test.c`'s
`TestLadderView` draws the same through the real `CG_AddViewWeapon`: lowered
24 units over the holster, not drawn in `WEAPON_LADDER` or hung, the layers
running on under it, the two ways grabbed again and the raise after the empty
hands; `TestLadderViewEdges` is the holster's last millisecond at 11ms commands
(drawn with the trigger up or let go inside it, stowed under the lock), the
frag pressed on the leaving command out of a hang (no gun drawn) and an
ordinary swap's drop at weaponTime 1 (drawn); `TestLadderPlainGun` is a gun
with no view model (eased home, grabbed again from where it is);
`TestSelectorModel` is the G19's fitted mode model, prediction's mode
whatever the picture's, read for the slot of the gun the picture draws
wherever prediction's hand is (the picture's own where prediction has another
gun in that slot). That test
defines every symbol `cg_weapons.c` names and is linked without
`-Wl,--gc-sections`, as MSVC needs.
The forced idle out of every sprint posture (the loop, an exit under way, a
partial entry, an entry that has not moved; a finished entry is not blended)
is compared frame by frame with MW2's mix worked out by hand from the shipped
poses where its holster began in the sprint, and with the short way's (over
tracks the same sum, each joint on the side nearer idle's from the forced
idle's first frame on; the renderer's blend for a model without them)
where it began with the sprint over, in both rendering paths, for SPAS and
M300 (`TestForcedIdlePicture`, `TestForcedIdleFromUnmovedEntry`), with the
loop's wrap (`TestLoopWrapIsFinished`) and a raise kept through a sprint
holster, early, half way and late, the sprint ended in the holster (MW2's
mix), still on, or ended on the first Y's own command (the short way)
(`TestRaiseKeptThroughSprintHolster`). `TestSprintWithHolster` is a sprint
and Y on one command through the real Pmove, for SPAS and M300: the gun at
rest shows the sprint's entry from its first frame, as far in as the holster
is, at the entry's own rate, and Y back with the stick let go is MW2's forced
idle over it; Y a command or more before the sprint keeps the drop, and in a
raise the raise. `TestKnifeTracks` is
the G19's tactical knife through the real Pmove, at 8, 16 and 33ms commands:
what its clips store (the blade on the far side of idle on every frame of
the draw, which ends in idle's hold written the other way, and in no other
clip; no other joint ever; every frame keying the blade into the hand; the
draw and the holster authored over longer than their times); the flip, out
of the draw kept through a holster begun in a sprint, the sprint ended by
the stick or by a fresh press: a sixth of the way up the blade on round the
way the cock took it, the rest of a full turn, more than a quarter turn out
of the hand on the way for more than a frame and back in it at the end, the
hand home the short way, no 8ms command taking it a sixteenth of the way
round; half way up later and faster (at 33ms commands between two frames);
nothing turned five sixths up; a shot before the half turn bringing the
blade straight back the way it went, and one past it stopping the rest;
the public line's own commands, a frame each at its own 57 a second: with
the pistol at rest the sprint's entry kept and the blade in the hand, with
the pistol coming up the draw kept and the blade round; every other way the
short way, the blade in the hand (out of the sprint's entry, carry and exit,
the entry run out and nothing blended, the sprint still on, Y, Y from rest,
and Peace's stand-ins out of the draw: the stick let go on Y's own command,
the draw run back down, a sprint begun in that holster); never turned by an
ordinary raise, holster or sprint; and the draw's end handed to idle with
the blade at rest.
`POSE_KNIFE_TURNS=1` prints the turns it measured. `TestGunTracks` is the SPAS's barrel roll, only buttons pressed, at
8, 16 and 33ms commands on the first draw and on a later one: what its clips
store (every key on the side of the one before; every clip's first key on
idle's side for every joint; the gun's joint on the far side from where the
raise and the first raise pass half a turn from idle's hold, in their first
quarter, to their end, and in the drop's last eighth, and no joint anywhere
else in a clip a forced idle can take; the raise starting more than a
quarter turn from rest and ending in idle's hold written the other way); the
gun READY on the second Y's command and every frame of every forced idle
against MW2's mix by hand; a sixth of the way up the gun gone round (the
turn, followed from the side the clip stored it on, ending on the other),
the rest of a full turn at the least, further from rest on the way than it
began and for more than a frame; done at once, the gun still behind the
shoulder and off the screen, half a turn; half way up the turn over within a
frame and nothing off the screen; nothing turned five sixths up; less of a
turn for a slower second Y; the same turn with the sprint ended by a fresh
press; the short way with the sprint still on, with no sprint, with the
sprint begun after the first Y, from rest, out of the carry, and for a model
that does not say `tracks`; a shot before the half turn (the turn not made)
and on the frame past it (what is left not made), the fire clip alone once
the crossfade is over; and the public roll bind's own commands (`shotroll`
through `macro_player.h`, at its 17ms: the sprint two commands into the
raise, Y eleven in, Y back five later as the stick is let go), the gun round
the long way, on screen within six commands and never off it again.
`POSE_GUN_TURNS=1` prints the turns it measured. Every rule
in both was mutation-checked. `dev/tests/spas_asset_test.py` (stdlib Python,
in the workflow) checks the shipped IQM: winding, the clip table, the tracks
and the far side as above, the draw ending in idle's hold and the holster
starting in it, the first raise key for key the raise, the gun's joint at
its grip (the muzzle 23.55 ahead of it and 1.32 above), every vertex of the
gun against the narrowest view on every frame of the draw and the drop (on
the screen from between a fifth and two fifths of the way up and never off
it again; off it once, between a quarter of the way down and half), the
parked shell never in view, each hand's place on the gun, the holster's
departure, and the sprint clips' endpoints and grips.
`stance_shared_test.c` checks the shared stance definitions and the hit
volumes' contract and geometry (`BG_PlayerHitVolumes`, `BG_HitVolumeTrace`);
`offhand_server_test.c` also checks a prone death drop and a prone throw.
`event_ring_test.c` (with `event_ring_wire.c`) runs MW2's event rings end to
end: the real Pmove and `BG_PlayerStateToEntityState`, the real codec, and
the cgame's real snapshot transition, `CG_CheckEvents`, `CG_FireWeapon`,
`CG_PrepOffhand` and `CG_CheckPlayerstateEvents` - an opponent's shot named
by its gun after a knife pull, the press's routing, up to four a snapshot
across the 11-bit wrap, an entity seen again (a player's ring as played), the
player's own view, and the
killcam losing the shot only when shot and press share a recorded frame.
`offhand_server_test.c`'s `TestEventRing` checks every offhand's press events
and parms through the real `ClientThink`, the entity's ring, the switch-start
log line, no per-event temp entity, `G_AddEvent` and the ring's aging.
The native/QVM pointer-boundary test links `cl_vm.c` and `vm_ptr.c` directly;
keep it independent of the full client and VM lifecycle so MSVC can link it.
It also checks that an entity or pose running past the VM's memory is refused
with ERR_DROP (`VM_ExplicitArgBlock`) before the renderer sees it.
Loadouts UI and class definitions are documented in `dev/LOADOUTS.md`.

`run-loadouts` also builds `weapon_move_test.c` (`.sh` and `.cmd`): MW2's
weapon movement. Every gun's row and a gun with none against MW2's arithmetic
written out apart from the code, in each stance, from rest to a sprint's
speed, ahead, back and to either side, from the hip to fully aimed, on and
off a ladder, in and out of a reload, at frames from 1 to 66ms
(`TestArithmetic`), and against rows no gun has, so that every field, the
minimum speeds included, is told from every other (`TestEveryField`); MW2's
RELOADING against a segmented reload's start and end, the gun under the
knife and equipment's none (`TestStates`); what is drawn of it by the aim
(`TestOffsets`); a steady crawl and its stop (`TestCrawl`); and the gflip,
only buttons pressed through the real Pmove at 8, 16 and 33ms
(`TestProneSprint`): running, the swap to the M300 from the SPAS and from
the machinegun, the stance timed to be lying down just before the M300's
raise, the sprint pressed as it begins. The gun is thrown more than a
quarter of its prone turn round lying down, the sprint's command stands the
player up with `EV_STANCE_FORCE_STAND` and leaves the raise running, every
frame after is the standing rate's (more than twice what the prone rate
would leave a tenth of a second on), the raise runs its whole time and the
sprint takes the gun the command after; standing still, nothing turns.
`WEAPON_MOVE_FLIP=1` prints what it measured. `equipment_view_test.c`'s
`TestWeaponMovement` draws it through the real `CG_AddViewWeapon`, for a
view model and for a gun with none: the place along the view's axes and the
turn before the gun's own axis, by the aim; a frame moving it from the
predicted player's stance and the drawn gun's row, a frame of no time moving
nothing, and the gun hidden on a ladder moved all the same;
`event_ring_test.c` that another viewed player or a new life starts it from
nothing and an ordinary snapshot does not. Every rule in the three was
mutation-checked.

`run-loadouts` also builds `move_order_test.c`: MW2's order, the sprint and
the aim decided before the stance and the move (PmoveSingle 0x574A20,
0x574A26), through the real `Pmove` at 8, 16 and 33ms commands, every speed
MW2's walk arithmetic on the code's own constants. The command that starts a
sprint or an aim moves with it, from rest and from a steady walk; the command
that ends one moves without it: the aim pressed out of a sprint (aimed on that
command), a fresh sprint press, the sprint's time run out (ceil(BG_SPRINT_TIME
/ msec) commands from the press), the aim let go, and the sprint button held
on an unscoped gun's aim. In the air a sprint press drops the aim before that
command's air move; off a sprint the jump ends it before the take-off, which
clears the button's wait. The first command after a freeze lifts moves with
what it decides, a sprint held through the freeze starting on it; a 132ms
command chopped into two Pmove steps ends where two 66ms commands do; and
from the state after any command of a script that runs all of these
(crouch and sprint on one command, a sprint out of the crouch, a jump and its
landing included), written and read through the real codec, the
commands after it replay to the server's states exactly. The stance half is
`stance_test.c`'s `TestSprintStanceOrder` (crouch and sprint on one command
end crouched; out of a crouch or prone, `EV_STANCE_FORCE_STAND` and a standing
sprint's first push), `TestAimStanceOrder` (an aim refused in a crawl stays
refused on the command a crouch lifts the body out of prone, and aims on the
next) and `TestProneAimWalk` (MW2's aim in the walk, `PM_WalkAimed`, on the
Machinegun and the M300: unaimed on the command an aim begins in a crawl,
aimed on the one it ends on or a push drops it on, aimed on the command that
lies down with the aim pressed, unaimed on the one a crouch lifts an aimed
crawl out of prone), the ladder's `ladder_test.c`'s `TestLadderEndsSprint`
(the grab's command still sprints, the next ends it, the command that leaves
starts none, and a grab by that command's own ladder check comes after a
sprint begun on it) and `TestJumpSprint`, at 8, 16 and 33ms.
`action_wire_test.c` round-trips every `jumpLand` value through the codec,
and MW2's lunge on the wire (`TestMeleeChargeWire`): the command's yaw and
distance at every value only with `BUTTON_MELEE`, the last command's kept
without it in both of the reader's branches; a whole packet in one message as
`CL_WritePacket` writes it and `SV_UserMove` reads it (a command differing
only in its distance or only in its yaw, a held press, junk without the bit,
a byte after them read back as written) and MW2's carry in it (a fresh press
sent with no lunge after a press that carried one read with that one's); the
playerstate's yaw, distance and time at every value; the four kinds of
`weaponDraw`; protocol 96.

`dev/tests/run-stance.sh` (`STANCE_TEST_FLAGS=-DMISSIONPACK`; `.cmd` for the
pmove half) runs MW2's stance and prone. `stance_test.c` drives the real
`Pmove` against brushes traced as the engine traces a brush (floors, walls,
ceilings, steps, slopes, water, ladders, bodies), spawning through
`BG_SpawnStance`, every command counted from the tables and constants (a leg of
L ms started on command t0 ends on t0 + ceil(L / msec)) at 8, 16 and 33ms: the
eye on every command of all four legs, both prone transitions, a request mid-leg,
the reversal, the dead eye, the stance scale and crawl speeds against MW2's
arithmetic, a 132ms command against two 66ms ones, the bob, every room
refusal and its event, `BG_CheckProne` path by path (the two walkables apart,
the bend), steep ground and ledges, the crawl into a wall, the prone step, the
turn, the blocked turn and its event every command, the 0.98 undo, the pitch,
the crawl against every weapon action and aim, the slowdown, sprint, jump,
ladder, talk and respawn, the over-the-box windows with the hit volume that
covers them, the ring budget and the turn's cost (both printed), and water.
`stance_server_test.c` runs the real `ClientThink`, `G_ShotTrace`, railgun,
knife and `SetClientViewAngle`: the prone legs and the leg over the box are
hit, a shot past every volume misses, the railgun keeps the box and the
knife's rays reach a prone target's legs where none of them meets the box,
two players prone in a file (the shooter's muzzle inside the other's body:
over them and turned away, a miss; into their box, a hit, through the real
`Bullet_Fire`), and the server agrees with `BG_PlayerHitVolumes` on rays
through every volume, every frame the over-box lasts on a crouch-to-prone leg
reached by its state and as many after (each volume must be hit; every wait
is for a state, never a written time). Test harnesses that
call pmove pieces directly copy the command's moves into `pml.forwardmove`
and `pml.rightmove` first, as `PmoveSingle` does, and before a walk the aim
and the stance the last step left (`pml.aimedBefore`, `pml.proneBefore`,
`pml.adsWalking`, which `PM_WalkAimed` reads); crouch with `BUTTON_CROUCH`,
never `upmove`.

`dev/tests/run-sights.cmd` builds `sights_test.c` with the shared bg code:
sight configs, the aim clock, and the SPAS-to-M300 NAC through full `Pmove`
showing the scope on that frame only. `TestMuscleMemory` runs the clock for
every gun with a sight file and one with none at 8, 16, 20, 25, 33 and 40ms
frames, with no perk, Muscle Memory, another perk and every perk: each frame of
the way in and out is MW2's fraction to the bit (`aim_clock_model.h`, MW2's
arithmetic, its sum at the x87's 53 bits, written out apart from `BG_AdsLerp`)
and frames * msec * scale / time within rounding, through on MW2's frame
(ceil(time / (msec * scale)), a frame later only where that is whole and the
sum, stored as a float, falls short; at 20, 25 and 40ms a float sum or the old
step / time is through on another frame), and a turn midway goes at once at
the new direction's rate. On Linux, build the same file list
with `cc` (see `.github/workflows/weapon-sights.yml`).

`dev/tests/run-pickups.sh` runs the inventory, pickup, use/reload, take
window (with the client's selection lagging the snapshot), throwing-knife
pickup, Tactical Insertion pickup/smash/ranking, hint type and sea lion checks
(the TI's end to end through the real plant), `cursor_hint_wiring_test.c`,
which links the real `ClientEndFrame` (TI spot sampling included),
`G_FreeEntity` and hint pass, `use_hint_test.c`: the knife and TI prompts
through the real `cg_draw.c`, `cg_usehint.c` and the engine's bind lookup in
`cl_keys.c`, and `insertion_test.c`: the TI's plant through the real
`FireWeapon`, its damage through the real `G_Damage`/`G_RadiusDamage` from real
shots, the spawn on it inside the real `ClientSpawn` (a corpse there, killed
through the real `G_Damage`, is left untouched), and cleanup through the
real `SetTeam` and `ClientDisconnect`. `dev/TACTICAL_INSERTION.md` lists the
TI's checks in every suite.

`dev/tests/run-fakereload.cmd` (or `.sh`) models the client/server clocks
(MW2's client time base through the real `CL_DriftTimeDelta`, snapshot
selection by the client clock, sv_fps frames, ping) with the real `Pmove` on both
sides, the server's use/reload step after each command, and the real `cg_anim`
+ `cg_weappicture.c` on the client. 0 ms is your own host, in `Com_Frame`'s
order with the snapshot held a frame; the `.sh` also runs every own-host case
through the real `Com_Frame` and loopback (`common.c`, `net_chan.c`,
`fake_reload_engine.c`), requires the same outcome, and checks that only
`SV_Frame`'s packets wait. On the SPAS and the M300 it checks the fake
reload after knife/frag/Semtex cancel, tap vs hold, aiming/shooting/real reload
during it, `+reload` never faking, no fake shot, the lone knife, the fake bullet
(per tap, and over every snapshot phase on your own host, one frame later than
ioquake3's host) and the M300 wild scope at 0/50/100/200 ms. On the M16 rifle
it checks MW2's burstload (`Burstloads`) at 8, 16 and 33ms commands over every
snapshot phase, every press counted from the command the burst's last shot
left on: X let go before that command plays a reload on the command after it
that the server never begins (three rounds fired, none reloaded), at every
phase on your own host for a release inside the clock's sure zone and never
once the release is the clock's whole lag early; it plays out only when the
correction finds the gun in its cooldown (some phases at 8ms, all at 33ms;
all with ping when X spans a snapshot); X still down on that command and
`+reload` down on the next are real reloads on both sides, `+reload` never a
fake; aim, a trigger pull (a real second burst) and a real reload through
one; and prediction never aims while reloading. `FAKERELOAD_BURSTLOAD=1`
prints its windows, `=check` runs its checks alone. On the M300, the SPAS and
the G19's SF it checks the owner's skree (`Skrees`) at 8, 16 and 33ms commands
over every snapshot phase, Y first seen on the close note's command: X a frame
before Y is a whole holster on the server, the pump or bolt owed (the SF lost)
and the reload lost, while the client draws the next gun until its base has
run X's command and then the old gun going down (longer at 100ms of ping),
its drop cut in from the clip's first frame at the whole drop's rate until
prediction ends it (`SkreeCut`; MW2's picture, owner's choice 1b); X
with Y or after it is a real NAC on both sides; X long before it draws the
reload start, then a plain holster; and a G19 with a full magazine is a real
SF NAC whatever X does. `FAKERELOAD_SKREE=check` runs its checks alone. On
the SPAS and the M300 it runs the owner's M NAC and C NAC (`MNacs`) at 8, 16
and 33ms commands over every snapshot phase, on your own host and at 100ms of
ping, every snapshot through the real playerstate codec: X down on the command
before the close note's (C) and Y first seen on the moved round's command (D)
is the server's instant swap, the action paid and nothing loaded, on the
command the reload clock reaches the round less the action's delay; every
frame whose base has run X's command predicts the server exactly (the bit
came with it), and none before predicts a reload; the trigger on the first
command it fires on (F: the action's end E, or E+1 where the close note
crossed on E too, which fires nothing) is a shot only the client fires
exactly where its base had not run X's command by F (the SPAS's 18ms tail: at
nearly every phase, on your own host too; at these pings never the M300's
265ms, which 200ms of ping reaches at about a quarter of phases), without it
none; the picture never draws the next gun before D (at 100ms of ping up to
56ms after it) and, once drawn, never leaves it; `+reload` on C is predicted
exactly, never detached; X with Y on C is the plain NAC on both sides.
`FAKERELOAD_MNAC=check` runs its checks alone. It
also drives the picture directly where no modelled lag reaches: a correction
whose snapshot lands exactly on the shot's READY command keeps the shot the
picture began (`TestCorrectionOnTheReadyCommand`: `BG_ShotAwaitsAction` is a
gun action to `CG_WeapPicture_PredictionKept`); at 8, 16 and 33ms commands, a
correction that takes back a gun change cuts the old gun's drop in, one that
only moves the same gun's drop flows on (`TestCorrectionCut`), one that takes
back a knife or a frag with the gun going down behind it cuts that drop in
(`TestCorrectionCutAfterQuick`), no drop
without a correction is cut (`TestDropsFlow`), and the G19's fitted model is
prediction's mode, through a played-through SF and on a real SF's click
(`TestSFOutOfAShot`, `TestSFModel`). Every frame of every run checks that the
picture never runs alone while prediction is not at rest, never sprints
unless prediction does, and records the buttons as prediction does
(`Record`). A press the picture withholds, with a button held through it, is
driven directly at 8, 16 and 33ms (`TestWithheldPressKeepsHeld`: the M300's
fake reload aimed, the knife withheld while the lethal, tactical or knife
button or the spent trigger stays down, or on Y's own command; then aim let
go and sprint: the picture is the plain fake reload's, frame for frame; and a
spent pull's trigger held with sprint through the fake reload, whose withheld
shot at the reload's end would let the sprint through,
`TestWithheldShotKeepsSprintBlocked`) and in real play
(`HeldThroughWithheld`: after a knife or a Semtex cancelled with the lethal
button kept down, your own host and 100ms of ping, then sprint or Y); a
throwing knife pulled through a fake reload is drawn on its press command
(`TestOffhandHandsBack`). `FAKERELOAD_HELD=check` runs these alone.
`FAKERELOAD_PROBE=1` prints every tap timing; `FAKERELOAD_SVFPS` changes the
server rate; `FAKERELOAD_BULLETS=1` prints the fake bullet over every phase
(`FAKERELOAD_CLFRAME`, `FAKERELOAD_ONLINEGAME=0` for 50ms snapshots online,
`FAKERELOAD_MAXPACKETS`, `FAKERELOAD_HOSTHOLD=0` for ioquake3's host). Every
ping row is an internet client of Peace's server: a snapshot every 100ms.

`dev/tests/run-gamepad-aim.cmd` (or `.sh`) drives the real `cl_gamepadaim.c`:
the radial deadzone, the squared move with its diagonal stretch, floor
rounding and the sprint threshold (read from `BG_SPRINT_FORWARD_MINIMUM`),
full-tilt hip/ADS rates at sensitivity 10, the aim
fraction lerp and clamp, the 217ms ramp at any sensitivity, instant slowdown,
the flip keeping speed, the 281ms 180, the dominant-axis scale, and graph
evaluation and validation. Its expectations are worked out by hand from MW2's
numbers, not by the code's formula, and every rule was mutation-checked.

`dev/tests/run-bullets.sh` (`BULLETS_TEST_FLAGS` for -DMISSIONPACK) runs
client-side bullets end to end: the real `ClientThink`, `Pmove`, `FireWeapon`
and `G_Damage` on the server half (`bullets_server.c`), the real
`CG_PredictPlayerState`, playerstate and entity events and `CG_FireWeapon` on
the client half (`bullets_client.c`), over one world (`bullets_world.c`). For
every hitscan gun it checks that no impact or tracer is sent, the damage per
hit, and that the shooter's client draws every bullet, pellet and beam where
the server's damage traces ended (hip and aimed, still and moving, aim moving,
one or several commands a frame, lag), the unpredicted path, other players'
view from the entity event (the victim's own box included), the sky, a
projectile and the fake bullet. With the stance it checks the hit volumes
(bullets and pellets stopped by a prone target's body behind its box, and
over a target's box while its eye is above it, on the server and every
screen), drop shots drawn from the eye the shooter's entity carries on every
command of both legs, and every bullet's real `G_Damage` (wrapped by the
linker) against its mark. It also builds `knife_server_test.c`, MW2's knife
hit through the real `ClientThink`, `FireWeapon` and `G_Damage` (wrapped):
the nine rays' reach a quarter unit inside and outside `BG_MELEE_RANGE` and
from `BG_MELEE_TRACE_BACK` behind the eye (`TestReach`); the square per side
and at a corner, a unit inside and outside, for things and players
(`TestSquare`); a player taken in ray order over a nearer wall, thing or
player found later (`TestPlayerFirst`); the nearest of the rest, a later ray
winning a tie, the world or a thing that takes no damage nearest
(`TestNearest`); a noimpact surface (`TestNoImpact`); a corpse passed and a
live player behind it hit, Peace's rule (MW2's fresh body stops the ray:
`TestCorpse`); every damage from 135 to 139 and
none other, the quad, the exact direction, means of death, point and blood
(`TestDamage`); the prone legs and the leg over the box (`TestHitVolumes`);
the Tactical Insertion smashed (`TestInsertion`); and through real presses
at 8, 16 and 33ms the hit on the knife's delay command and a lunge's hit
from the moved origin, which the same press without the lunge never reaches
(`TestPresses`). Every geometry number comes from the constants and
`BG_PlayerBox`.

`dev/tests/run-kick.sh` (`KICK_TEST_FLAGS=-DMISSIONPACK` for the other
numbering) runs MW2's view kick through the real `cg_kick.c`, `cg_event.c`,
`cg_playerstate.c`, cgame's native traps, `CL_FinishMove` and full `Pmove`:
every weapon's data, kicksim.py's published results, the throwing knife's
tilt held in the recorded `ps.viewangles`, the melee knife and frag after a
shot, the demo/killcam/follow gates and the QVM stub's number. It then builds
the real `cg_kick.c` and `cg_syscalls.asm` into a QVM with q3lcc and q3asm,
runs it on the real `vm_interpreted.c`, and checks that the real
`CL_CgameSystemCalls` and `CL_FinishMove` receive exactly the kick cgame holds.
It then does the same for the viewmodel's skeletal pose (`pose_qvm_test.c`):
the real `cg_anim.c`, built into the QVM as a shipped cgame.qvm builds it, loads
the SPAS's clip table through the file traps and hands the engine a viewmodel
pointing at its own `cg.weaponPose` every frame; the two pose traps and the
entity's pose pointer, called directly, reach the renderer as host pointers to
the QVM's own poses, and a pose running past the QVM's memory is dropped at
each of the three places. Both QVM tests share `qvm_engine.c`, the engine
state and loader a real QVM runs in.

`dev/tests/run-iqmpose.sh` builds each renderer's real `tr_model_iqm.c`
(`iqm_pose_test.c`, plain for GL1, `-DIQM_POSE_GL2`) and loads the shipped
SPAS and M40A3 viewmodels with the real `R_LoadIQM`. A pose built from frames
skins exactly as the frames, a blend of two single-frame poses within float
rounding of their lerp, and a pose whose joint count is not the model's is
ignored. Both renderers' pose code is the same code: the runner requires the
digest of GL1's every skin, built pose, blend and blended skin to be GL2's.

`dev/tests/run-silentshot.sh` (`SILENTSHOT_TEST_FLAGS=-DMISSIONPACK`) models
the client/server clocks as the fake reload test does and runs the real game
module (`ClientThink`, `ClientEvents`, `FireWeapon`, `G_AddEvent`,
`G_AgeEntityEvents`, `ClientEndFrame`), `sv_snapshot.c`'s killcam recording and
snapshots through the real codec, the real `CL_FinishMove`, and cgame's real
snapshot pipeline, prediction, events, client-side bullets and kick. It shoots
(SPAS and M300), presses the throwing knife N ms later, and sweeps N against
every arrival phase, a packet a frame and `cl_maxpackets 30`, at 0/50/100/200ms:
the shooter and a live opponent always get the shot (its flash drawn by the
real `CG_AddPlayerWeapon` from the gun, though the entity may hold the knife
already), the killcam loses it exactly when the server ran shot and press in
one frame, the recorded aim is the commands' own, kick and all, held at the
clamp with the knife, and a frag in the same frame never loses it. A spectator
who follows the shooter and switches away sees the shot once, and a viewer
out of an S&D round in the line of fire draws the bullets through their absent
body. `run-loadouts.sh` checks that a body and a podium model start with an
empty ring (`body_ring_test.c`).

`dev/tests/run-view.sh` (`VIEW_TEST_FLAGS=-DMISSIONPACK` for the other
numbering) runs the camera through the real `CG_CalcViewValues` with the real
sights and `Pmove`: MW2's projection at 4:3, 16:10, 16:9 and 21:9, the 65-80
range, intermission, the aimed lerp from the shipped sight files at every hip
FOV, the sensitivity, and the eye at every stance from `ps.viewheight`;
`TestMuscleMemory` follows Muscle Memory's faster clock (MW2's fraction to
the bit, `aim_clock_model.h`) at 8, 16 and 33ms frames through the FOV, the
mouse, the real pad turn (`CL_AimTurn`) and the real view kick (`CG_KickFire`:
its ADS row from MW2's frame the clock is full on, its hip row from the first
frame of the way out). Then
the real `CG_Player`, tag chain and `CG_AddPlayerWeapon` draw live players, a
leaning runner, a corpse, a podium player and the viewer's mirror body: the
feet stay, the top reaches the box top, and every attachment sits where the
unscaled assembly would, scaled about the feet.

MW2's stance button and its cgame half (`dev/STANCE.md`):
`dev/tests/run-stanceinput.sh` (`STANCEINPUT_TEST_FLAGS`) drives the real
`cl_input.c` commands and command builder through the real `cmd.c`, `cvar.c`
and `cl_keys.c` key path frame by frame at 8, 16 and 33 ms: the tap/hold
matrix from every stance, exactly `cl_stanceHoldTime`, the held stance keys,
every toggle and gate, `+gostand`/`+moveup` (the jump under a held
`+movedown` or `+prone`: DOWN never cancels it, MW2's 0x400 being its own
bit), `_peaceSetStance`, a hold across death and a console opened mid-hold.
`run-stancecgame.sh` (`STANCECGAME_TEST_FLAGS`) runs the respawn reset in the real
`CG_PredictPlayerState`, the unpredicted eye's lerp and MW2's invalid-command
hint through its real arm and draw. `run-stanceflow.sh`
(`STANCEFLOW_TEST_FLAGS`) runs client, Pmove and cgame end to end: a sprint
from a crouch toggle (and from a held crouch, which ends it and crouches once
the stand leg the sprint started has run out), a blocked stand-up, prone
refused, the respawn, a prone turn blocked into a wall with the hint
blinking, `+stance` while sprinting, and `+gostand` under a held `+movedown`
or `+prone` (spent lowered, no jump when the key is let go under it, a ladder
jump-off with the crouch held). `event_ring_test.c` checks the stance events'
routing and the hint's arming, `view_test.c` the eye over every command of a
stance change, and `player_model_test.c` the prone placeholder's pose.

`dev/tests/run-realgame.sh` is the one test of the whole game: it builds the
client and `realgame_test.py` plays lines in it with no screen
(`dev/tools/play_bind.py`: xvfb and Mesa's software GL, every frame the frame
rate's whole length, so the same build gives the same commands on any
machine), on its own listen server, and reads the game's `peacedump` of every
command. It is there for what only the whole game has, the listen server's
frame, the loopback, the host's snapshots and the client's clock on them, and
holds them to MW2's: at 57, 85 and 125 a second a command is the frame's
length give or take the drift's millisecond and most are exactly it, each new
snapshot is the next server frame, and the clock is a snapshot interval and
16ms behind it on the frame it is read (a listen server that sends its host
a snapshot at every one of its frames fails there: no command is the frame's
length, and the clock is a frame nearer the snapshot); `internac` is the
instant swap at five places in the clock's drift; the trigger a frame after X
is a shot only the client fires and six frames after X nobody's, the server
reloading and firing nothing either way; the public zoomload line is a reload
only the client plays, the rifle aimed after it; `shotroll` reaches the NAC,
the sprint in the raise, Y's holster and READY on Y's way back; and `Tacflip`
and `glide` are Y's holster begun in the sprint and READY on Y's way back
with the sprint over (ended in the holster for the tac flip, on Y's own
command for the glide). Linux only (xvfb, SDL2's headers, Mesa);
`REALGAME_ENGINE` names a client already built.

`dev/tests/run-automelee.sh` (`AUTOMELEE_TEST_FLAGS=-DMISSIONPACK`) runs MW2's
auto melee end to end: the real `cl_input.c` command builder (`CL_CreateCmd`,
`CL_AutoMelee`, the mouse and the pad's look; `automelee_client.c`), the real
`cg_automelee.c` over the cgame state a frame leaves (`automelee_cgame.c`) and
the real Pmove on every command, at 8, 16 and 33 ms frames, every number from
the cvars' defaults (cg_local.h's `AIM_*`), the melee constants and the FOV,
every expectation worked out from MW2's rules apart from the code: the target
nearest the crosshair, not in space; the range at exactly
`AIM_AUTOMELEE_RANGE` and past it; the region's edge across and up and down
the screen, at the hip and zoomed (the same place: MW2's FOV scale); the
distance less 30 truncated, 0 at 30 or nearer; the yaw's rounding to the
codec's 16-bit angle; a teammate, a player behind, out of sight or dead
refused, and in third person one behind the player's view plane by less than
the radius on the list; a held press, an empty hand,
`aim_automelee_enabled` 0, prone, a demo, a killcam and following sending
nothing (following a player in the knife's draw, a target kept from the
player's own life neither pulled nor kept); frozen and killcam snapshots asking nothing (the press held into the
first command after is fresh to the auto melee, as MW2's skip leaves its
record); the pull TARGETED on the press, UPDATING from the knife's draw,
closing `AIM_AUTOMELEE_LERP` * dt of the angle left per command (all of it at
33ms), 15 degrees less pitch in third person, followed off the list while the
target is in the snapshot, reset at the hit, and reset the command after
equipment cuts the knife in its draw, the next press picking again
(`TestPullCut`); the pad's look held back and the mouse not; a second press in
the pull picking nothing; and the owner's stored
lunge: a press refused in the M300's raise or through its scope, the target
walked 600 away (or off to one side, out of the region), and the next press
Pmove takes lunging 255 toward it, its numbers MW2's; a kept target behind a
wall, out of the snapshot or off the screen forgotten (the search takes one in
range, or nothing); a plain knife leaving nothing stored. `run-kick.sh` also
builds the real `cg_automelee.c` into a QVM with q3lcc
(`automelee_qvm_cgame.c`) and checks that its answers reach the real
`CL_CgameSystemCalls` and `CL_SetAutoMelee` exactly at 8, 16 and 33ms
commands, every number from the driver's placement, `AIM_AUTOMELEE_LERP` and
`BG_MELEE_CHARGE_TARGET_GAP` (`automelee_qvm_test.c`).
`run-fakereload.sh`'s `Lunges` predicts a lunge command for command (position
and velocity, at 0, 50 and 100ms of ping, every knife time over a snapshot
interval), and `WildScopes` runs the owner's fake lunge on the M300: the
client, not aiming through the fake reload, lunges with a stored 255; the
server, scoped, never moves; prediction is corrected back to it (it prints how
far the client went at each ping); the picture never runs alone with a lunge
(`Record`). `equipment_view_test.c`'s `TestCharge` fits the knife's slash to a
lunge's 100 and 1059 through the real `CG_EquipmentView` (the plain knife's
at the same fraction, no snap at the hit) and plays optional `charge_raise`
and `charge_fire` clips when the config has them; its `TestGameplay` drives a
lunge through the real `PM_Weapon` at 1ms and at 8, 16 and 33ms commands (the
hit on ceil(100 / msec), the end on ceil(1159 / msec)); `weapon_pose_test.c`'s
`TestKnifePicture` runs the gun's quick raise after a lunge's 1159 as after the
plain knife's 800, at 8, 16 and 33ms.

`run-bullets`, `run-kick`, `run-silentshot`, `run-view`, `run-stanceinput`,
`run-stancecgame`, `run-stanceflow`, `run-automelee` and `run-iqmpose` have
no `.cmd`. They link
whole game, cgame and client files and rely on GNU ld's `--gc-sections` to
drop the functions that reach engine code they do not build, and MSVC's
linker resolves every external of every object first. Run them under WSL or
with any gcc or clang.

Do not statically initialize structs with inline char arrays mixed with ints:
q3asm splits byte literals and word data into different segments. Use word-only
source tables and fill editable structs at runtime, as in `bg_loadout.c`.

## Search and Destroy

- `g_gametype 8` (`GT_SND`) uses server-owned `g_snd.c`, configstrings 28/29,
  and the existing Use stats. Do not use weapon states or playerState bits
  for bomb ownership or round membership. `bg_pmove.c` knows nothing of S&D
  (the freeze below is MW2's general `PMF_FROZEN`, every mode's).
- `peace_ladder` has Site A on the platform. `peace_sd` is a generated
  two-site arena (`dev/tools/build_sd_map.py`, `--check`; its collision test
  is in `run-snd`). Normal rounds need both teams;
  `exec peace-snd-practice` is a separate cheat-only solo test setup.
- Run `dev/tests/run-snd.cmd` or `.sh`; see `dev/SEARCH_AND_DESTROY.md`.
- A Tactical Insertion can be planted, picked up and smashed in S&D but is
  never spawned on; `SND_StartRound` frees it with every missile and
  `SND_WaitForPlayers` frees it too (MW2's round restart frees everything).
- QVM `sscanf` returns zero even after parsing! Do not use its return count
  to validate HUD data. The S&D site reader uses `COM_Parse` instead.
- **The round end is MW2's endGame (owner's rule: do what MW2 does).** A round
  is postgame the moment it ends - no damage, no use - but alive players keep
  full control (`G_SNDClientThink` returns qfalse, so the real Pmove runs) until
  `snd.freezeTime`: the deciding moment plus `ROUNDEND_FREEZE_DELAY` (1050:
  endGame's waitframe and `freezePlayerForRoundEnd( 1.0 )`). The deciding moment
  is the decisive death's time for an elimination, else the frame the result
  comes. That window is why a knife pressed after the round-winning shot comes
  out; never shorten it or freeze on the kill's frame. An elimination is
  decided inside the death, as MW2's onDeadEvent is (`player_die` ->
  `G_SNDRecordKill` -> `SND_CheckElimination`): from that moment nothing later
  in the same frame - a missile landing, a grenade going off, the rest of a
  blast - deals damage or changes the result, so the first decisive death
  decides. `G_SNDRunFrame` catches teams emptied without a death
  (disconnects, team changes) and the end of the grace period (below). Both
  teams dead at once is the defenders' round before the plant and the
  attackers' after it (`SND_Eliminated`: sd.gsc's onDeadEvent "all"); MW2's
  S&D has no draw. A detonation or defuse
  first waits out sd.gsc's delay (`SND_DETONATION_DELAY` 3000,
  `SND_DEFUSE_DELAY` 1500) with phase still `SND_PLANTED` and `snd.result`
  set: play and damage go on, eliminations are ignored, nothing more can be
  used. Timeouts end at once. The detonation's blast is sd.gsc's
  `radiusDamage( origin, 512, 200, 20, planter )` (`SND_BombBlast`), dealt
  after the result is set, so no death in it decides the round. A player's
  own damage is dealt whole (`G_Damage`: MW2 has no scale for it; Quake 3
  halved it), so the planter beside his bomb takes all of its blast, and a
  frag at one's own feet costs what an enemy's would.
- **The freeze is MW2's `PMF_FROZEN` (owner's rule: do what MW2 does).** It is
  a flag on a living player who stays `PM_NORMAL`, never a pm_type and never a
  skipped Pmove. `ClientEndFrame` sets it (`ClientFrozen`: S&D's prematch
  countdown and round ends, every other mode `ROUNDEND_FREEZE_DELAY` after the
  game ends), as MW2's end frame copies `freezeControls` (0x5d7e33), so the
  snapshot of the frame that freezes already carries it. `PmoveSingle` then
  keeps only the command's stance buttons, zeroes its moves and the velocity
  (0x57440d-0x57445d) and skips gravity; `PM_CheckDuck` reads no stance;
  `PM_Weapon` begins no weapon change. Everything else runs on, so what was
  under way finishes (a reload, a swap, a stance change, a knife or grenade in
  hand, which is thrown) and nothing new starts; the aim and the sprint end and
  the legs idle. MW2 masks only that command, never the one before it
  (oldcmd), so what is held stays held: after a frozen Pmove the player
  state's button records (weaponAction's held bits and Y, `PMF_JUMP_HELD`) are
  written again from the command as it came (`PM_KeepHeldThroughFreeze`), and
  a knife, grenade or jump held through the countdown waits for a fresh press.
  Never update one of those records from the masked command alone. The sprint
  is not one of them: MW2's sprint start reads no oldcmd, only
  `sprintButtonUpRequired` (0x56EFB0), which its masked command clears every
  frozen command (0x56EE4D-0x56EE5B, 0x574419), so a sprint held through the
  countdown starts on the first command after it (`PWF_SPRINT_RELEASE` stays
  as the frozen command left it). A floor gun's hold neither counts nor, let
  go, reloads while frozen. The server reads the command as it came, as MW2's
  does (no frozen test; its use code reads the raw buttons): the frozen Pmove
  drops any use/reload request. The client asks for no Y, alt toggle or weapon
  number while frozen (MW2's `WeaponCycleAllowed` 0x59D590,
  `ActionSlotUsageAllowed` 0x59D6F0), so nothing waits to begin when it lifts.
  The client takes no look input while its last snapshot says frozen
  (`CL_CreateCmd`; MW2's mouse, keyboard and pad turns all return), nor
  through a killcam, whose snapshots carry the killer's state. A spawn is
  put down onto the floor below its Quake 3 lift (`ClientSpawn`; MW2's spawns
  stand on it), or a frozen countdown would leave it hanging; a frozen
  swimmer does not sink. `PM_FREEZE`
  is only S&D's dead waiting for a round. Never freeze by returning before
  Pmove: the gun, the aim and the legs stop where they are and the view still
  turns.
- **S&D counts down only before a first round.** MW2's prematch period is 0
  once the game has started, so a round that follows another starts live with
  nobody frozen (`SND_StartRound( qfalse )` -> `SND_GoLive`); only the match's
  first round counts down (`g_sndCountdown`), frozen, also when a team
  emptied mid-match and the game waited for players.
- **MW2's grace period (`g_sndGracePeriod`, 15).** Before `snd.graceEnd`
  (set by `SND_GoLive`: gracePeriod's fifteen 1s waits) a team wiped out has
  not lost: `SND_CheckElimination` returns, the round goes on with damage and
  the bomb, and gracePeriod's own check `SND_GRACE_CHECK_DELAY` (0.05s) after
  `graceEnd` decides it, with the freeze 1.05s after that frame, not after
  the death. A death from `graceEnd` on decides in the death, as any other.
  Never end a round on a kill inside it. Such a round has no killcam: MW2's
  final kill is the death that made the game postgame (`onNormalDeath`,
  sd.gsc:347, runs after `removeFromAliveCount` may have ended it), so
  `SND_EndRound` asks for one only for a deciding kill past `graceEnd`
  (`SND_DecidingKill`), and the round's pause follows. MW2 also lets late comers spawn
  and drops no weapon in that time; Peace does neither yet.
- Round-winning killcams use a bounded engine snapshot history in
  `sv_snapshot.c`, including the killer's player state and original visibility.
  The window is MW2's final killcam: `KILLCAM_REWIND` 4000 before the death to
  `KILLCAM_LINGER` 1950 after it. `trap_ReplayStart( killer, from, to, begin )`
  records on to `to`, pins the clip, and plays it from `begin` at a constant
  offset: S&D passes the deciding moment plus `KILLCAM_ROUND_DELAY` (5050, roundEndWait(
  4, true )) or, on the match-winning round, `KILLCAM_MATCH_DELAY` (4550).
  Elsewhere only the kill whose score ended the match gets one (MW2's
  `finalKill`, _gamescore.gsc): `player_die` asks for it with the kill plus
  `KILLCAM_GAME_DELAY` (6050) when that kill's `AddScore` queued the
  intermission; a time or capture limit never replays an earlier kill. It
  returns the shared playback deadline; S&D starts the next round
  `SND_KILLCAM_RESTART` (100) after it, and the intermission waits for it.
  Every mode freezes its survivors `ROUNDEND_FREEZE_DELAY` after the game
  ends (MW2's endGame freezes before its round/game branch): `ClientFrozen`,
  with `PMF_FROZEN` as in S&D. Nobody respawns once the game has ended. A
  death after it scores nothing (`player_die`: MW2's `PlayerKilled` returns
  in postgame, _damage.gsc:459), and outside S&D a team change then leaves
  the switcher dead where he fell (`SetTeam` skips `ClientBegin`). The
  scoreboard waits for MW2's screens (`G_GameEndDue`, `G_IntermissionTime`,
  g_combat.c, which CheckExitRules asks each frame): a game
  without rounds shows VICTORY or DEFEAT for `KILLCAM_GAME_DELAY`, then its
  final killcam; S&D's match-winning round shows the round's end
  (`KILLCAM_MATCH_DELAY`), its killcam, then VICTORY or DEFEAT for
  `GAME_END_DELAY`. It used to come 1s after the end, before anyone froze.
  `SV_ReplayStart` refuses a window longer than the history
  (`REPLAY_HISTORY_MSEC` 6500), one ending more than `KILLCAM_LINGER` ahead, or a
  `begin` before the last sample. This changed the game/server syscall, not the
  wire: rebuild the server and game modules together.
  `SNAPFLAG_REPLAY` disables client prediction and marks presentation cuts.
  Playback rebases absolute clocks only; never rewind live entities, change
  weapon/note timers, predict the viewer's input, or use their local PVS history.
  Reset capture each round and on map restart. Objective/world/disconnect wins
  without a decisive enemy kill use the normal result pause. Run
  `dev/tests/run-replay.sh` alongside the S&D tests; `run-snd.sh` includes
  `snd_roundend_test.c`, the round-winning shot and the knife after it, a
  defender's knife still in the air at the deciding death, and a team game's
  score-limit and time-limit ends through the real server.

## Adding a weapon — touches TWO lists

- M16 / Masterkey (`WP_M16` / `WP_MASTERKEY`, 18/19 base or 21/22 missionpack)
  are one inventory instance with two firing modes. `weapalt` is MW2's alt
  toggle (keyboard B, D-pad down), and Y from the Masterkey is the rifle (see
  "Selection is MW2's cycle"). The mode change is MW2's alt switch:
  `PM_BeginWeaponChange` marks the drop `WDRAW_ALT` (MW2's DROPPING_ALT),
  `BG_HolsterTime` gives it the gun's `altDropTime` (0 in MW2's data, so step 3
  finishes it on that command) and its raise is the new mode's `altRaiseTime`
  (730, MW2's RAISING_ALTSWITCH); a sprinting player gets the ordinary drop and
  raise, as in MW2. Slot commands carry mode separately from pickup
  generation; both ammo pools and pump debt survive drops and pickups. The
  geometry and animation are original. `assets/source/m16/weapon.json` holds
  the timing and `dev/tools/build_m16.py` generates the models, clips and
  `bg_m16_data.h` from it, the same bytes on every platform. The swap times,
  the mode switch and the Masterkey's shot (330), pump (430, its bolt 1ms in)
  and reload (a 1000 start that feeds a shell at 600, 750 a shell, a 1350 end)
  are MW2's `m16_shotgun_mp` and `m16_shotgun_attach_mp`. As MW2's, the shot
  ends READY on its last command, the pump starts from READY on the next, its
  bolt on the one after, and it is ready ceil(430/msec) commands after it
  began; a swap first seen on the bolt's command is the instant one with the
  pump owed (`moni_test.c`'s `TestRechamberTiming` pins it, and the SPAS's,
  command by command at 8, 16 and 33ms). The Masterkey is Single Shot (MW2's
  `fireType`, `weapon.json`'s `fire_type`): held from the shot the pump starts
  on the shot's last command and nothing fires until the trigger is let go
  (`TestHeldRechamber`, `trigger_test.c`). The rifle is `m16_shotgun_mp`
  as far as Peace models it, all from `weapon.json`: `fire_type` "3-Round
  Burst" at 64ms a shot ("A burst is the shot count" above), 40 damage to
  1500 units falling to 30 at 2000 (`BG_BulletDamage`, MW2's
  `Bullet_GetDamage` 0x5D5220: a per-weapon table, keyed by weapon, that any
  gun can be given a row in; a gun without one deals what `FireWeapon`
  passes), 30 rounds and 60 in reserve at spawn under a 180 cap (MW2's
  startAmmo fills the magazine first: `BG_WeaponStartReserve`,
  `BG_WeaponMaxReserve`), a 2029 reload with the magazine in at 1100 (the
  generator hangs the reload pose on those keys), first raise 850, sprint
  300/300 (699 loop), aim 250/250 at zoom FOV 50, and its view kick row.
  Still Peace's, each waiting for something: one reload length (MW2's empty
  reload, 2359, needs a remembered length and a clip), the hip spread (MW2's
  spread model is not ported) and `mag_out_ms`, a sound cue. The Masterkey's
  damage, ammo counts, sprint and aim times are still provisional, and so
  are its sights (MW2's has none). It uses ordinary note/holster/raise rules. Never add
  a special NAC for it: MW2's Moni comes out of its data. Protocol 89 / game
  -18 added the alternate ammo fields; protocol 90 / game -19 widened
  `weaponDraw` for the alt switch; protocol 94 / game -23 the burst's pending
  pull. The sight files use `zoomfov` in degrees.
  Run `run-masterkey` (which includes `moni_test.c`), `m16_asset_test.py` and
  `test-masterkey.ps1`; see `dev/M16.md`.
- M300 Praetorian (`WP_M40A3`) is a separate, appended weapon (15 basegame / 18 missionpack). The
  Sniper preset occupies the former Scout index; custom-class indices and
  existing serialized weapon IDs are unchanged. Railgun remains selectable.
- `assets/source/m40a3/weapon.json` is the rifle's timing source: every time
  in it is MW2's `cheytac_mp` (the Intervention): raise 1000, first raise 1000
  (its plain pullout), drop 1200, quick drop and raise 250, the shot 50 and the
  bolt 865 closing 600 into it, one magazine reload of 2267 with the magazine
  in at 1799 (MW2's `segmentedReload` 0: the trigger never stops it, and an
  owed bolt settles 600 into it), sprint 300/699/300 and aim 400/600. Its
  magazine-out cue, one reload length (MW2's empty reload is 3867), the
  reserve and the hip spread are Peace's. So is its draw, a placeholder: the
  rifle eases up from 20 units under its hold and is under the view for most
  of the first two thirds of the raise, where MW2's pullouts show the gun
  within their first third. The gflip is therefore all but unseen on it ("The
  gun's movement by stance is MW2's") until the draw is authored on the
  Intervention's pullout, which the dump tool now asks for. Run
  `python3 dev/tools/build_m40a3.py` after changes; it generates the IQM, MD3,
  clip/sight configs and `bg_m40a3_data.h`. `--check` is deterministic/read-only.
  Keep every IQM/MD3 surface below 1000 vertices for GL1. Run
  `dev/tests/run-sniper.sh` and `dev/tests/m40a3_asset_test.py`.
- `zoomfov` in a viewmodel's `.sights` file is MW2's `adsZoomFov` in `cg_fov`
  degrees; the M300's comes from `weapon.json`'s `ads_zoom_fov` (15).
- `scope` in a viewmodel's `.sights` file opts into the aspect-correct ocular
  overlay. At full ADS the overlay replaces the gun picture; its animation
  layers still advance. This never changes ADS permission or note clocks.
  The generator writes that line from `weapon.json`'s `scope_overlay`, which
  also feeds `BG_WeaponScopeOverlay`, MW2's no-knife-while-scoped rule.
- Supported attachment masks live in the shared class weapon catalog. The
  M40's scope is integral, so a red-dot spawn preference cannot invent a
  nonexistent attachment variant. See `dev/M40A3.md`.
- The throwing knife (`WP_THROWING_KNIFE`) is appended lethal equipment
  (16 basegame / 19 missionpack), with original Peace knife/hand/icon art from
  `dev/tools/build_throwingknife.py` (`--check` supported). The world blade
  points along +X; the hand's `tag_weapon` authors its first-person grip.
  `animation.json` beside its source authors the pullout and regular melee's
  horizontal slash. Both use the same blade and animated hand; `throw.cfg` and
  `melee.cfg` supply the frame ranges through the existing clip loader.
  `CG_WeapAnim_ActionFrame` fits the MD3 picture to existing timers only (79ms
  melee hit / 800ms melee end, a charge's 100/1159 through `BG_MeleeDelay` and
  `BG_MeleeTime`, with optional `charge_raise`/`charge_fire` clips falling back
  to `raise`/`fire`; the throwing knife has no pull, holdFireTime 0,
  so it is drawn at the pullout's last frame at once). The grip tag is interpolated with the
  hand, while the blade stays frame 0. `CG_EquipmentView` hides a thrown blade
  on release but keeps melee's blade through the slash. Semtex's gesture and
  the throwing follow-through are unchanged. See `assets/source/throwingknife/README.md`.
  Its flight, stick, pickup by use and world bound are in `dev/THROWING_KNIFE.md`.
  Its damage and bounce are placeholder weapon data; its pull (0), fuse (30s)
  and launch (1400, 40 up) are throwingknife_mp's. It
  sticks in players (owner's choice of MW2's `stickToPlayers`), rides them and
  their corpse, and falls when the corpse goes; that carry is Semtex's
  (`G_CarryMissile`/`G_FollowHost`, the `host*` fields), and only knives move
  to corpses. A carried missile is sent `TR_INTERPOLATE` (pos and apos) so it
  lerps with its carrier. `CG_Missile` registers a missile's weapon on first
  sight: never rely on someone holding it (a frag in flight is
  `WP_GRENADE_LAUNCHER`, which nobody holds).
- The G19's Tactical Knife (`BG_ATTACHMENT_TACTICAL_KNIFE`, the catalog's
  G19 row; three fitted view models, `knife.iqm`, `knife_semi.iqm`,
  `knife_auto.iqm`, with three joints after the gun's: `support_arm`,
  `support_wrist` and `support_knife`, `G19_ARM_JOINT`, `G19_WRIST_JOINT`
  and `G19_KNIFE_JOINT`) is picture only:
  the blade points forward from the pinky side of the left hand, under the
  pistol hand (the owner's placement: `weapon.json`'s `support_wrist` and
  `cg_weapons.c`'s two offsets for a fitted knife), and the knife button is
  still the ordinary melee. Its flip is not code ("The turns emerge from the
  mix"): `build_g19.py` authors the wrist's pitch in each clip and keys the
  blade's own joint into the hand on every frame, about a zero just short of
  half a turn from where the blade rests (`weapon.json`'s `support_knife`),
  the exporter stores the tracks, and the generator stops unless the draw
  stores the blade on the far side of idle on every frame and ends in idle's
  hold, and no other clip or joint is stored there (`check_knife_sides`):
  MW2's tactical USP's layout. The models share the G19's clip config, which
  says `tracks`, and whose draw and holster are authored over MW2's pullout
  and putaway lengths (`raise_clip_ms`, `drop_clip_ms`), not their own times.
  Regenerate with
  `python3 dev/tools/build_g19.py` (`--check` is read-only; CI runs it).
- The Tactical Insertion (`WP_TACTICAL_INSERTION`) is appended lethal
  equipment (17 basegame / 20 missionpack; its item is appended at the end of
  `bg_itemlist`), MW2's `flare_mp` in the LETHAL slot (owner's choice of MW2's
  way: equipment, thrown with `BUTTON_LETHAL`, one per class, never a
  tactical). In pmove it is only data: the gun's quick drop, a 2630ms ignite
  (`BG_INSERTION_IGNITE_MS`, holdFireTime) as its raise, held to throw and
  Y-cancelable like the Semtex, the one equipment recovery, the ordinary sea
  lion gate; no TI-named branch. The server (`g_insertion.c`) plants it on its
  fire at the last sampled standing spot (MW2's TISpawnPosition), spawns its
  owner on it (not in S&D; not over another player; that spawn skips
  `G_KillBox`, so a corpse not yet respawned is never gibbed or credited, as
  MW2's spawn there has no telefrag), and frees it on pickup,
  smash, more than 20 counted damage, a new plant, the spawn, a team change,
  disconnect and S&D resets. It is `CONTENTS_CLIPSHOT`, MW2's script-model
  contents (`SP_script_model`, 0x4591F3; MW2's TI is a script model): shot,
  knifed (`MASK_MELEE`, which Peace's corpses are not in), hit by missiles
  and splash, never in a player's way. Whether MW2's own knife reaches it
  also rests on its model's collision contents, in the zone files, not
  read: kept knifeable, unverified (`dev/MW2_DIFFERENCES.md`, "The knife
  against a Tactical Insertion"). Placeholder art: the flash's grenade model and
  icon. See `dev/TACTICAL_INSERTION.md`.

The enum is not enough. A weapon in `STAT_WEAPONS` with no `bg_itemlist` entry
crashes on spawn: `CG_RegisterWeapon` calls `CG_Error`, and `BG_FindItemForWeapon`
calls `Com_Error`. This has already caused one map-load crash. Also check every
`MAX_WEAPONS` table in `bg_pmove.c` — they are positional. A gun that models
an MW2 gun also gets that gun's row in `bg_viewKick` (keyed, not positional;
see `dev/VIEW_KICK.md`) and in `bg_weaponMove` (its stance movement, from the
same weapon file), and equipment gets its zero kick row.

Semtex, the throwing knife and the Tactical Insertion (`BG_OffhandCancelable`): pre-release Y cancels to the same gun using its melee-return raise.
The frag and flash wait in hand the same way but take no cancel.
As MW2's offhand states: in the drop and the pull (INIT, PREPARE) Y cancels
whatever the buttons; in hand and ready (HOLD, 578f00-578f69) the throw comes
first unless an offhand button (lethal or tactical) is down on that command
and one was on the one before (`PM_OffhandHeld`, weaponAction's held bits), so
a release and Y on one command, or Y (or a re-press) on the first command
after a queued tap's pull, throws and the Y is eaten. weapnext keeps the slot either way (MW2's
59d5f0-59d622 sets only the cancel bit). No per-weapon or glitch branch.
The cancel travels MW2's way: `CG_NextWeapon_f` asks for it only when the
predicted state shows cancelable equipment still to be thrown
(`cg.weaponSwapPress`), the draw hands it to the client beside the selection
(`CG_UserCmdValue`: `USERCMD_VALUE_SWAP_PRESS` in `trap_SetUserCmdValue`'s
value; MW2's CL_SetExtraButtons, 0x4EB3BD), and `CL_FinishMove` puts
`BUTTON_WEAPON_SWAP` in the next command it builds, once
(`cl.cgameExtraButtons`; MW2's 0x5A677D-0x5A6785). So Pmove first sees it on
the command it would first see a Y's selection, the one after the frame its
key ran in, and no other Y carries the bit. Never send it as console text
again: a `wait` in the bind that pressed Y held it back behind the rest of
the line, so the public zoomload bind's cancel never reached its knife in
time. Client and cgame are rebuilt together for it; no import, protocol or
GAME_VERSION changed.
Post-release Y queues a normal slot swap behind throw and original-gun recovery,
as every quick action now does.
Never treat an emitted throw as a cancellable equip or reset queued selection
during recovery. Keep note ordering intact; no NAC/zoomload feature branches.
See `dev/SEMTEX.md` and the Semtex tests in `dev/tests/run-loadouts.*`.
