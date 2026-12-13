# Loadouts and weapon selection

Open the in-game pause menu and choose **EDIT LOADOUT** to edit your selected
custom class, or Custom 1 when a preset is equipped. **CHANGE CLASS** opens a
browser with five saved custom classes and four fixed presets, a loadout preview,
and an **EQ** marker for the next-spawn selection. The main menu's **CLASS SELECT**
and **CREATE A CLASS** entries and the existing console commands remain available.

1. Open a custom class with **EDIT LOADOUT**, **X** on a controller, or **E**.
2. Choose **PRIMARY → Sniper rifles → M300 Praetorian**, for example. Primary and
   secondary both browse the full gun catalog by category. The gun in the other
   slot is marked **IN USE** and cannot be duplicated. Choosing a gun returns to
   the loadout overview; Back returns one level without changing that choice.
3. Open a gun's **Attachments** row to fit/remove compatible attachments. Open
   **LETHAL** or **TACTICAL** and choose equipment. LETHAL offers MW2's
   equipment: Frag grenade, Semtex, Throwing knife and **Tactical Insertion**
   ("Plant it where you stand; your next life starts there; pick it back up
   with use."); TACTICAL offers the flash. Counts are MW2's weapon data, fixed
   per item (`BG_ClassEquipmentCount`): one frag, Semtex, throwing knife or
   Tactical Insertion, two flashes. There is no quantity screen. A class saved
   when counts were chosen (1–3) loads with MW2's count and the rest of the
   class unchanged. Choosing None empties that slot.
4. Open any **PERK** card to read descriptions and select a perk. Perks already in
   another slot are marked **IN USE**. Choose the name row to rename the class.
5. **SAVE & EQUIP** saves the class and resumes the match. It applies on the next
   spawn or S&D round. **SAVE ONLY** saves without selecting a different class;
   editing an already equipped class updates its next-spawn definition.

The editor uses a private draft. Back from a changed loadout asks whether to
**KEEP EDITING** or **DISCARD CHANGES**; Back from a picker preserves the draft.
Selecting or editing a class never refills the current life's ammo.

Melee is always a button action. It is not selectable as a primary/secondary.
Each of the three perk slots can select **None**, **Muscle Memory**, **9 Lives**,
**Inaudible**, **Second Nature**, or **Lightweight**. Perks must
be distinct; choose any three of the five, or leave slots empty. Existing presets
are unchanged.

- Muscle Memory is MW2's Sleight of Hand with its Pro. It was Quick Reload,
  and keeps that perk's saved ID, so existing classes keep it.
  - Its reload halves authored reload segments and their notetrack timestamps
    together. The predicted animation and server ammo events stay aligned. It
    does not speed up firing/bolting, swapping, first draw, equipment or pickup
    holds.
  - Its aim is Sleight of Hand Pro (`specialty_quickdraw`): aiming in and
    aiming out both take the sight's time divided by 1.5 (MW2's
    `perk_quickDrawSpeedScale`), so the SPAS takes 133 ms each way, the M300
    267 ms in and 400 ms out, and the M16 rifle 167 ms each way. The gun, the
    FOV, the mouse, the scope, the pad's turn rate and the view kick follow
    the one aim clock. Gameplay does not read that clock, so the aim flag,
    movement, spread and the knife rule are unchanged, where MW2's read its
    fraction (`dev/MW2_DIFFERENCES.md`, "Gameplay ADS fraction"). The
    catalog's `adsSpeedScale` is the value.
- 9 Lives prevents server-applied landing damage. It does not change
  gravity, landing movement, camera feedback, or protection from other damage.
- Inaudible suppresses running, metal, wading and swimming footstep
  events at their shared source, for all listeners including replay viewers.
  It is not a mute-all perk: shots, reloads, jump sounds, heavier landing impacts
  and entering/leaving water still behave normally.
- Second Nature unlocks a second optional attachment slot **on each gun**.
  By default the editor allows one. The G19 accepts Select Fire and Tactical Knife. Other
  compatible guns accept Red dot. The M300 has an integral scope.
- Lightweight is MW2's (`_perkfunctions.gsc` setLightWeight): **x1.07 on the
  class speed**, so on the ground only (running, sprinting, crouching, aiming
  and wading). The air, ladders, swimming, the jump, gravity, knockback, the
  camera bob and weapon timings are unchanged. It took the place of Peace's
  Expeditious (+10% everywhere) under the same saved ID, so existing classes
  keep the perk. The catalog's `movementPercent` (107) is the value. Shared
  movement derives the multiplier per command without modifying `ps.speed`,
  so prediction cannot compound it.

Each class also moves at its **primary's class speed**, MW2's
`updateMoveSpeedScale`: the catalog's move-class column gives each gun its MW2
twin's weapon class (Machinegun rifle 0.95, SPAS-12 spread 0.95, M300 sniper 1,
Rocket launcher rocketlauncher 0.80; railgun, grenade launcher, lightning,
plasma and BFG have no MW2 twin and take the script's default 1). It is set
once at spawn (`ps.moveClass`) and multiplied last into the walk only; holding
the secondary or a picked-up gun never changes it. At `g_speed` 190 the presets
run at Assault 180.5, Sniper 190, Demolition 152 and Support 190. Aiming also
takes the gun in hand's MW2 `adsMoveSpeedScale` (SPAS-12 2, the rest 1).

Attachment choices are now per gun in Create Class. Capacity and compatibility
are validated on the server as part of the saved class. They apply to spawn
loadouts, not to looted guns: pickup instances keep the attachments they carried.
Removing Second Nature trims attachments to the remaining capacity. Duplicate
perks/attachments are rejected rather than stacked.

Class serialization version 2 adds the two attachment masks; version 1 classes
still load and inherit the old `cg_sight` preference at spawn. New editor saves
store explicit choices, so changing `cg_sight` will not overwrite them. The active
perk mask is a predicted/replayed playerstate field. The current build (MW2's
event rings: four playerstate events and every entity's own ring, with the
view kick's cgame import and client-side bullets, MW2's spawn class speed and
stance, the M16's per-instance underbarrel ammunition, MW2's mode switch, its
frozen flag, its held trigger, the G19's select fire, MW2's burst fire and the
G19's select-fire switch (SF) worked as a bolt, MW2's reload that takes its
gun's action delay, MW2's order of the sprint and the aim, and MW2's knife
lunge) uses protocol **96**, game **-27**. Protocol 96 / game -27 is the
lunge: the command's `meleeChargeYaw` (16 bits) and `meleeChargeDist` (8),
sent only with `BUTTON_MELEE`; the playerstate's `meleeChargeYaw`,
`meleeChargeDist` and `meleeChargeTime`; `weaponDraw`'s fourth value,
`WDRAW_MELEE_CHARGE`; and the auto melee's cgame export `CG_AUTO_MELEE` and
import `CG_SETAUTOMELEE`; pmove moves the same commands differently, and the
version bumps say so. Game -26 is MW2's order: the sprint and the aim are
decided before the move, so a game module and a cgame from different builds
would predict different moves; the wire was unchanged, so the protocol stayed
95. Protocol 95 / game -25 added `PWF_RELOAD_TOOK_DELAY` in `weapFlags` (now 6 bits: MW2 nets
the delay itself, `weaponDelay`, netfield 0x7422F0), so prediction replays a
reload that took its pump's or bolt's delay as the server ran it (the owner's
M NAC and C NAC), and `reloadSettleClock` (16 bits), the reload clock on the
command a reload begun owing its action paid it, from which MW2 re-arms the
delay for the first round. Game -24 is the SF worked as a bolt: it left its
own state, `WEAPON_SELECTING`, for `WEAPON_BOLTING` playing its own segment
(G19 Select Fire, below), so a weaponstate value's meaning changed and a game
module and a cgame from different builds would disagree; the wire was unchanged, so the
protocol stayed 94. Protocol 94 / game -23 added MW2's burst
fire: a burst gun's pending trigger pull, `PWF_PENDING_PULL` in `weapFlags`
(5 bits then; MW2's `weapHandFlags` bit 0, netfield 0x7427E0).
Protocol 93 adds the select-fire button latch, two animation sequences and the
committed mode of each inventory slot. Protocol
92 / game -21 added MW2's held trigger: the shot count `weaponShotCount` (3
bits, MW2's netfield 0x742600), the trigger's last step `WA_ATTACK_HELD` in
`weaponAction` (now 11 bits) and the segmented reload's stop request
`PWF_RELOAD_INTERRUPT` in `weapFlags` (3 bits then). Protocol 91 / game -20
added the frozen flag (`pm_flags` 19 bits), protocol 90 / game -19
added the mode switch, protocol 89 / game -18 the underbarrel
fields, protocol 88 / game -17 added stance, protocol 87 / game -16 added
`moveClass`, protocol 86 / game -15 added the event rings, protocol 85 / game -14
added MW2's `grenadeTimeLeft` playerstate field,
and protocol 84 / game -13 the Tactical Insertion's 3-bit use hint type.
Rebuild the executable, server and all modules together. A saved class stores
raw weapon numbers, so a Tactical Insertion class saved in baseq3 (17) is not
the same number in missionpack (20), as for every appended weapon. Changing
class during a life takes effect only at the next spawn.

Custom names allow 1–23 letters, numbers, spaces, hyphens and underscores. Leaving
an edited draft requires confirming discard. Editing an already selected class updates its next-spawn
definition. Custom classes and the selected class persist through game restarts
in archived cvars; this is local persistence, not cloud account synchronization.

## Controls

| Action | Console | Updated Xbox config |
| --- | --- | --- |
| Class select | `ui_classes` or `class` in a match | D-pad left |
| Class editor | `ui_createclass` | Pause → Edit Loadout |
| G19 Select Fire | `+selectfire` (keyboard H) | D-pad right |
| Choose/menu navigation | Arrow keys, Enter, Escape | D-pad/left stick, A, B |
| Edit highlighted custom class | E | X |
| Name entry | Keyboard | Keep the default name or use a keyboard |
| Next weapon (MW2's cycle) | `weapnext` / `weapprev` | Y |
| M16 / Masterkey mode (MW2's alt toggle) | `weapalt` (keyboard B) | D-pad down |
| Melee | `+melee` | B |
| Lethal (frag, Semtex, knife, Tactical Insertion) / tactical | `+lethal` / `+tactical` | Existing shoulder bindings |

Copy the updated `dev/peace-gamepad.cfg` to the build's `baseq3` directory if
using the supplied controller config. Classes can also be selected with
`class 0`–`class 3` for presets and `class 4`–`class 8` for custom slots.
In a match, press Escape and choose **CHANGE CLASS**, or enter `class` in the
console. Highlight a saved class and activate it with Enter/A or a mouse click
to equip it and resume the match. `class 4` directly selects the first saved custom
class. The new loadout arrives on the next spawn (next round in S&D), not instantly.

### G19 Tactical Knife

Choose **Pistols → G19 → Attachments → Tactical Knife** in either slot. Equip
Second Nature to fit Select Fire as well. The blade points forward from the
pinky side of the left hand, parallel to the barrel, beneath the pistol hand.
The regular melee input still uses the existing melee action.

The knife's flip is not a feature in code. With the G19 out, start a sprint
and tap **Y** with it (or tap **Y** once the sprint is under way), end the
sprint, then tap **Y** again: the gun is ready at once and the blade goes on
round a full turn, out of the hand and back into it, as idle takes the
picture over half a second, while the hand under it comes straight back. It
is the input the tac flip macros press (`+forward; +sprint; weapnext; wait;
-forward; -sprint; weapnext`).

- The first **Y** has to land in the sprint: with the sprint's press or
  after it. A **Y** before the sprint, or after the sprint has ended (in its
  exit), is an ordinary swap, and **YY** from there does not flip.
- With the first **Y** inside the sprint's 300ms entry, the second has to
  come before that entry has run out, 300ms after the sprint began; the
  sooner, the more of the turn is left to make (nearly all of it on the
  macro's line, which has the gun ready 53ms into the sprint). With the
  first **Y** in the sprint's carry, the second can
  come any time before the G19 is down (449ms), and the blade goes 260
  degrees round.
- The sprint has to be over at the second **Y** (ease the stick off, press
  sprint again, or aim): it latches, so letting go of the button alone does
  not end it, and with it still on the gun simply lowers again.
- A shot during the turn takes the blade straight back.
- Plain **YY**, **YY** while the G19 is coming up (with a sprint or
  without) and **YY** with the sprint still on do not flip it.

All of that comes from MW2's blend and what the G19's clips store; see "The
turns emerge from the mix" in `CLAUDE.md` and `dev/MW2_VIEWMODEL_ANIM.md`.
Which clips hold the blade the other way round is provisional: it follows
MW2's plain Desert Eagle, and MW2's own tactical knife clips for the USP are
in the game's zone files and have not been read yet.

To see it with the timing taken out, stand still with a G19 with the
Tactical Knife out and at rest, and press a key bound like this:

```
bind F6 "+forward; +sprint; weapnext; wait 12; -forward; -sprint; weapnext"
```

That is the community macro's line with its `wait 5` made `wait 12`. The
client runs its command buffer twice a frame and each run takes one off a
`wait`, the run that reads it included, and a `weapnext` reaches the game a
frame after a button pressed with it: so the gun starts down a frame after
the sprint begins, the stick is let go N / 2 frames (rounded down) after it
begins, and the gun is ready a frame after that. MW2's client does all of
that the same way (`dev/MW2_VIEWMODEL_ANIM.md`), so the macro's `wait 5` at
the 57 frames a second it is written for is the gun ready 53ms into the
sprint; `wait 12` is that at `com_maxfps 125` (56ms), which these numbers are
for. With a 57 frame cap, use the macro's own `wait 5`. (Bound to the key
itself, as here, the stick's first frame is a part of one, so the sprint
usually begins on the holster's own command; the flip is the same. Put the
line in a variable and bind `vstr` to press it as the public configs do.
`dev/MACROS.md` has the public binds, what each needs and how a bind's text
becomes commands.)

From `wait 4` to about `wait 74` the blade flips. With `wait 2` the sprint
has ended on the command the gun starts down, and from `wait 76` the sprint's
entry has run out before the second **Y**: neither flips. This line (with
`wait 12`, `wait 14` and `wait 22`), and the same inputs a frame at a time,
were run in the real client (a Linux build, 8ms frames, a state dump and a
screenshot a frame): READY on the second **Y**'s command, and the blade
going round on screen over the 400ms after it.

### G19 Select Fire

In Edit Loadout, choose **Pistols → G19** in either slot and equip **Select Fire**
under Attachments. The G19 starts in semi-auto. Tap D-pad Right or H from the hip
or while aiming to start an SF. The HUD changes at the click, 240 ms into the
400 ms animation. Starting a sprint lets the animation finish before the gun
lowers. Swapping on the command that crosses the click takes the next gun out
immediately and keeps the old mode. An earlier or later swap uses the normal
holster. Returning to the G19 starts the next SF from the beginning.

A trigger pressed again inside an M16 burst and held through Y to the G19,
the Y first seen by the command the rifle's cooldown runs out on, is one pull
on the G19, as MW2's pending pull is on any gun it comes to (MW2's rule,
which the owner chose): in semi the G19 fires one shot on the command after
its raise, and MW2's lock then holds it until the trigger is let go
(`burst_test.c`'s `TestG19`). A Y seen later comes after the rifle's next
burst, which the held trigger starts as the cooldown runs out, and the semi
G19's raise then hangs under the lock until the trigger is let go.

The SF is worked like a pump or a bolt (the owner's rule, the SF NAC; MW2
has no selector, so this is Peace's own; `dev/MW2_DIFFERENCES.md`). It is
`WEAPON_BOLTING` playing the SF's own segment (game -24, protocol 94
unchanged: a weaponstate value's meaning changed when the SF's own state,
`WEAPON_SELECTING`, went; above), and the click is that segment's close
note, so everything the pump or bolt allows or refuses during its action the
SF allows or refuses the same way, by the same code:

- **The SF NAC.** A swap (Y or `weapalt`) whose command crosses the
  click is instant, and the mode is not changed, exactly as a pump NAC leaves
  the pump owed. From the hip or aimed: aim stays on through the SF.
  Equipment pressed on that command is in hand at once too, and a ladder
  grabbed on it empties the hands at once.
- **Lose progress.** A swap before the click is the G19's whole holster and
  the SF is lost; one a command after it is the whole holster and the new
  mode is kept. Unlike a pump or bolt, a lost SF is not owed: back on the
  G19 nothing is worked again, the mode is the one it had, and a new press
  starts a whole SF from 0.
- **Sprint.** A sprint started inside the SF never lowers the gun: it
  finishes and the gun lowers on the command after its end. A sprint and then
  a swap is the swap's holster, with the SF's clip carried through it as
  a pump's is.
- **YY** inside the SF has the gun back READY at once: before the click
  in its old mode (no SF worked again, where a pump would be), after it
  in the new one. A **knife** waits for the click (pressed before it, or on
  it, it is lost; after it, it cuts the rest short). A **reload** is taken at
  once and cancels the SF, as it cancels a pump (the owner's rule);
  before the click the SF is lost, on or after it the new mode is
  kept. (A pump or bolt left owed by an early reload is paid
  partway through the reload, by the reload's delayed action: the gun's own
  action length on the reload clock, capped by the first round or the end of
  the reload's first segment, its start or a magazine's one segment
  (CLAUDE.md, "The reload's delayed action is MW2's";
  `PM_ReloadSettleCrossed`). At 16 ms commands, with the reload pressed on the
  action's third command, the SPAS's pump is paid 29 commands after the press
  and its reload ends 126 after it; the M300's bolt is paid 38 after it and its
  reload ends 142 after it. A lost SF is not owed, so nothing
  is paid and the mode stays as it was.) The **trigger** fires nothing inside
  the SF, and is taken on its last command; a trigger still down from a spent
  pull (a burst, say, and the SF begun out of a full-auto spray under it) is
  held there by MW2's lock until it is let go, as at the end of a pump. The
  **freeze** lets the SF run to its end.
- **Its edges.** An empty G19 with rounds in reserve, its selector pressed on
  the command its last shot's lock runs out, starts the SF and is reloaded
  out of it on the next command, as an empty SPAS is reloaded out of its pump:
  the SF is lost and the mode unchanged. So one frame of the SF's animation
  shows before the reload starts; the reload still starts on time, on the
  command it would have without the press. The owner has left this as it is
  for now (a known item, kept here and in `dev/MW2_DIFFERENCES.md`, "SF
  NAC"). A selector pressed again on the SF's last command starts the next
  SF there, as a trigger tapped there fires.
- **The picture.** The SF's clip runs on its segment's length, as the
  fire clip does, so it reaches its last pose about 17 ms before the SF
  ends and holds it, and the art's click shows about 10 ms before the real
  one (the owner accepted both); the mode, the fitted semi/auto model and
  the HUD still change on the click's command.

`dev/tests/sf_test.c` runs the SPAS's pump, the M300's bolt and the G19's
SF through the same inputs at 8, 16 and 33 ms commands and requires the
same commands relative to each action's own close note (`TestSFEdges`
pins the two edges); `weapon_pose_test.c`'s `TestSFPicture` holds the
picture to the pump's at 8, 16 and 33 ms,
`ladder_test.c`'s `TestSFLadderLikePump` the ladder, and
`fake_reload_test.c`'s `TestSFOutOfAShot` an SF prediction was
corrected away from (played through, never snapped). Played through, that
picture's own run commits the mode at the click, but the fitted semi/auto
model is not the run's: it is the gun's real mode, prediction's, the one the
HUD shows (`CG_WeapPicture_Auto`). The owner chose MW2's rule for this, for
now: MW2 draws its weapon model from the predicted state every frame
(`BG_GetViewmodelWeaponIndex` on `cg.predictedPlayerState`, 0x47F555). So
when the server never started the SF, its clip still plays through to its
end (the gun never un-plays an action it showed), and the model stays in the
server's mode all through it, as the HUD does; in a real SF the picture and
prediction commit at the same click command, so the model changes there as
before (`TestSFOutOfAShot` and `TestSFModel` at 8, 16 and 33 ms;
`equipment_view_test.c`'s `TestSelectorModel` through the real
`CG_AddViewWeapon`).

## YY behavior

The selection is MW2's cycle (`CycleWeapPrimary`): from an underbarrel, Y is
the gun that carries it; from any other gun, Y is `(requestedSlot + 1) %
SLOT_COUNT`, and that gun comes up in its own mode, never as its underbarrel.
So from the Masterkey it is two presses to the next gun, and Y never selects
the Masterkey. Gun IDs are looked up through the two slots, so any pair works;
the gun IDs themselves are not treated as contiguous slot numbers. The cycle
runs from the latest request, not from an acknowledged active slot, so rapid
presses each count before the first swap has completed.

When the request returns to the gun still held during an unfinished ordinary
drop, shared pmove makes it READY with no remaining drop timer. The normal firing
checks run in that same update, without an extra raise or animation lock. This
also allows YY after a new gun appears during its raise, or during a reload tail.
The picture is MW2's forced idle: the draw or drop clip on screen plays on at
its own speed while idle takes its weight in a straight line over 500ms. An
interrupted draw reverses that same clip from its current position.
Base-action releases (including a reload interrupted by a holster) blend from
the last rendered pose over 100ms. These add no gameplay delay; a new shot
takes the picture at once.

This does not manufacture ammunition, erase an unfinished bolt/pump cycle, or
override sprint/ladder restrictions. A reload canceled before insertion does
not fill the magazine. A reload canceled after insertion keeps the inserted
ammo. Both presses must reach input processing; presses coalesced into one
usercmd cannot start a transition the simulation never observed.

The initial holster, note timing and finish-before-fill ordering remain intact.
There is no named-glitch branch, NAC helper, fake reload or zoomload feature.

## Sprint and animation ownership

Starting sprint during a draw, drop or fire/bolt animation keeps that clip as
the visible source. If a holster starts, that source owns the picture for the
whole drop. A one-shot finishes and holds its final pose; a looping clip keeps
playing. Sprinting into a ladder uses the same ownership rule. Reload clips
are excluded, and equipment actions/recovery block sprint.

During a fire/bolt cycle the sprint flag runs (speed, meter) while pmove keeps
what the gun is doing: as MW2's `PM_Weapon_CheckForSprint`, step 1b never
lowers a shot in progress or `WEAPON_BOLTING`, just as it never lowers a raise
or a drop. MW2's shot ends READY with the action owed at the end of its last
command (the command the fire clock reaches the open note, `PM_ShotOver`), and on
the next its sprint check comes before the rechamber, so a sprint on by that
READY command lowers the gun there: the picture carries the fire clip it was
showing (still on screen across the READY command, `BG_ShotAwaitsAction`), the
action stays owed, and once the gun is back up it plays the whole action from
its open note (MW2's rechamber from READY), never the shot again. A
sprint begun once the action is under way lets the fire clip play to its end;
the cycle ends `WEAPON_READY` and chambered, and the next command starts the
sprint entry from rest. A sprint therefore never cuts the pump or bolt, and
the close note never meets a sprint lock. A reload is still lowered at once
(MW2's sprint raise is taken out of its reload states).

Sprint + Y and sprint + YY use the ordinary cycle/drop-cancellation path.
A holster begun in a sprint keeps the picture it interrupted (MW2 starts no
drop animation while sprinting): the sprint carry, an entry or exit, a shot,
or a raise the sprint never took. A swap does not end a sprint (a sprint
latches, as in MW2): the YY command readies the gun (MW2's double-tap cancel
comes after its sprint check, iw4x 0x44C4D7, so a pump or bolt still owed is
worked first) and the next command lowers it again, its entry started over
and released from the pose on screen. Sprint, Y, end the sprint (a fresh
sprint press, aim, letting go of forward), Y is the glide: the gun is ready
at once and the kept picture goes into MW2's forced idle. The carry keeps
looping, an entry or exit plays on to its end, and idle takes the weight in
a straight line over 500ms. An entry that had already finished is not
blended (MW2 takes idle at once when nothing is still running); it is let
go over the retained layer's 80ms.
This is only visual travel after gameplay has already become ready. Firing owns
the picture immediately once gameplay permits it. The blend never changes a
busy timer, ammunition or chamber debt.

A sprint can start or go on in the air, as in MW2, with the same
entry/carry/exit animation; MW2's ending conditions still apply there, holding
jump included (see `CLAUDE.md`, "Sprint latches and ends the MW2 way").

Clip ranges and loop flags come from the model's config. The rule works with
any weapon that provides those clips; SPAS currently has the complete authored
set. It does not manufacture missing animations for legacy placeholder models.

## Quick actions and networking

A press latches melee/lethal/tactical, fires the action once without requiring
the trigger, then returns to the selected gun. A held action button does not
repeat.

The knife is MW2's (MeleeInit, MeleeFire, MeleeEnd). It never lowers the gun:
the knife is out on the press command itself, the hit lands
`BG_MELEE_DELAY` (79ms, MW2's meleeDelay) after the press, and the knife is
over `BG_MELEE_TIME` (800ms, MW2's meleeTime) after it, where the gun's quick
raise (`BG_WeaponQuickRaiseTime`) starts with nothing put down in between -
unless the trigger is down there and the gun's pull has fired (a knife pressed
in a single-shot gun's shot, or with the trigger held since it): then MW2's
held-trigger lock leaves the gun READY in hand at once, with no quick raise,
and an owed pump or bolt starts there. A knife pressed with a lunge (MW2's
auto melee puts the target's distance less 30 and its yaw into the press's
command; the client's `cg_automelee.c`) carries the player toward the target
over the knife's draw: further than `BG_MELEE_RANGE` (64) it is the charge,
whose hit lands `BG_MELEE_CHARGE_DELAY` (100ms) after the press and whose end
is `BG_MELEE_CHARGE_TIME` (1159ms) after it; nearer, it lunges over the plain
knife's 79ms and ends at 800ms. Sprint and aim are out of the knife all the
while, a jump pressed while the lunge moves is spent, and nothing but its
time ends the lunge (CLAUDE.md, "The knife's reach and lunge are MW2's"). The
hit is MW2's nine rays, 64 ahead of the eye and 10 to each side and up and
down, a player first, corpses passed (MW2's fresh body stops them during its
death animation, which Peace does not model), 135 to 139. All four times are
MW2 weapon data, the same for every MW2 MP gun with a knife. Equipment (frag,
flash, Semtex, throwing knife, Tactical Insertion) goes the other way, through
MW2's offhand machine with each item's own weapon data (the IW4 dump's
`weapons/mp` files; the table in `bg_loadout.c` and the raise table in
`bg_pmove.c`): the gun goes down on its quick drop (250ms; the throwing knife
comes straight out, and an item pressed on the knife's hit command is prepared
on it, as MW2's meleeDelay running out spends the drop), then the item's prepare, its holdFireTime (600ms for the
frag, flash and Semtex, none for the throwing knife, the TI's 2.63s ignite).
Then it waits in hand (MW2's HOLD) while an offhand button - the lethal or the
tactical, either one - is down on this command and the one before, and is
thrown on the first command that is not so. A tap is queued through the drop
and the prepare; nothing is ever thrown early, and nothing throws itself. Only
the Semtex, the throwing knife and the TI take a Y cancel (offhandHoldIsCancelable);
with the frag or flash out, Y only asks for the other slot. The frag cooks
(cookOffHold): its 3.5s fuse starts when it is in hand and runs while it is
held, a release throws it with what is left, and held to the end it goes off
in the hand and kills its holder (MW2's grenade suicide; in god mode the frag
is simply gone and the gun comes back on its quick raise). The flash's fuse is
1.5s and the Semtex's 2s, from the throw. Frag, flash and Semtex leave at 940
along the view and 120 up, the throwing knife at 1400 and 40 up, each plus the
thrower's own velocity along the throw. Held at death, any of them is dropped
at the body with the fuse it has (a TI is planted). After the throw the item
is held `BG_QUICK_ACTION_HOLD` (500ms), whole from the throw's command at
every command rate (MW2's prepare ends with no time over, 0x578B71, and
OffHandHold and the throw assign theirs, 0x577934, 0x578F82), and goes away in
`BG_RAPID_DROP_TIME` (50ms), then the same quick raise. Neither can be sprinted
through: the latch holds until the gun is fully back. Empty equipment does nothing; a ladder
grab takes nothing from a knife or grenade under way (a frag cooks on): the ladder drop waits for
the gun's quick raise, as MW2's ladder drop is a weapon change, and nothing new starts on the
ladder. (That same change waits out a shot, hangs under the held trigger's lock and is cancelled
back to the gun, with no raise, when the ladder is left before it ends: `dev/LADDERS.md`.)
Every knife and grenade defers a Y until the gun it
left is fully back on its quick raise, and the swap begins on the command after
(MW2's CheckForChangeWeapon refuses that raise's last command too); YY cannot
cancel that raise. The Semtex's hold/release and pre-throw cancel (MW2's: in
the drop or the pull Y always cancels; once held ready only while an offhand
button is still down, so letting go with Y on one command throws) are
described in `dev/SEMTEX.md` with its controls, timing, art and compatibility
notes. The throwing knife is a lethal choice too: it is in hand on the press
without lowering the gun, throws on release, sticks where it lands and is
taken back with use; see `dev/THROWING_KNIFE.md`. The Tactical Insertion is
MW2's lethal equipment as well: the gun's quick drop, a 2.63s ignite no release
cuts short, held until released, Y-cancelable before the release like the
Semtex, then the same recovery. It is planted at your last standing spot; your
next spawn is there (never in S&D), its owner picks it up with use and enemies
smash it with use or 21 damage; see `dev/TACTICAL_INSERTION.md`.

Only the selected validated definition is sent in `peace_loadout` userinfo.
`peace_class_0`–`peace_class_4` stay local. The server rejects malformed names,
invalid guns, duplicate slots, unsupported perks, and impossible counts without
partially replacing the last valid selection.

The ten-bit `weaponAction` field is carried by playerstate deltas so prediction
replays do not forget a tap or replay it twice. So is MW2's `grenadeTimeLeft`
(signed 16 bits, protocol 85): the fuse of the offhand in hand, written on
both sides by pmove and zeroed by the server at the throw or the death drop;
-1 after a cook-out until the next offhand starts. **Rebuild the executable, server
and all modules together; mixing old and new network/module layouts is unsupported.**
QVM build rules now depend on shared headers to avoid stale structure offsets.
The engine also translates the skeletal pose's nested 32-bit QVM address at
the cgame/UI rendering boundary. Previously, selecting an IQM weapon such as
the SPAS from a QVM could pass that address to the native renderer as a pointer
and crash; native DLLs bypass this translation and retain their actual pointers.
A QVM cgame now hands its blended pose to either renderer as native cgame does,
and the engine drops the game (`VM_ExplicitArgBlock`) rather than let a pose,
or the entity carrying it, run past the QVM's memory.

This UI and gameplay validation target Peace/baseq3. The legacy Team Arena
missionpack builds but does not have this class menu. Its equipment capacity and
positional tables are fixed in protocol 72: 24 ammo entries and a full-width
inventory mask. Both builds run the shared class/action regression tests.

## Checks

Run `dev/tests/run-loadouts.cmd` from the VS native tools prompt, or
`sh dev/tests/run-loadouts.sh` on Linux. These exercise the real gameplay,
menu callbacks, real menu input/stack, archived cvar boundary, playerstate codec
and pose layers. Menu checks cover mouse hitboxes, directional gamepad navigation,
nested Back, dirty-draft confirmation, perk/weapon compatibility, all five custom
slots, and the pause menu's Save & Equip/resume path.
The native/QVM pose boundary test links the production `cl_vm.c` and
`vm_ptr.c` directly, so it also runs on MSVC without linking the rest of the
engine or relying on discarded functions to hide unresolved dependencies.
`sh dev/tests/run-perks.sh` checks perk combinations, both class formats,
reload note/cancel boundaries, footstep generation, authoritative fall damage,
movement caps, jump invariance and repeatable prediction.
Existing reload, sight and ladder regressions are separate CI gates.

Manual checks: reopen a saved class; select it while partially empty and verify
ammo is unchanged until respawn; YY while ready, during raise, and before/after
reload insertion; tap and hold melee/equipment; repeat with a controller.
`peacedump` includes active perks, the aim clock and its speed (x1.50 with
Muscle Memory), base speed, movement scale, effective reload note times and the
action type/fired latch/held buttons for diagnosis.
