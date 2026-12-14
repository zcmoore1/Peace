# The public MW2 binds in Peace

Players wrote trick binds for MW2 (IW4x): one line of console text a trick, the
buttons timed with `wait`. They are not a source for what MW2 does; MW2's code
is. But a line that lands in MW2 says which command its Y has to be first seen
on, to the command, so the lines are a check from outside on Peace's tables and
on the order of `PM_Weapon`.

The lines below are played through the real client, selection, `Pmove` and use
step by the tests, and each lands on the command the game's own tables give
for its trick. A frame either side of it is a whole drop. Nothing in the game
names a bind or a trick. In the game itself a line lands most times, not every
time, as in MW2: "How often a line lands" below.

## Using them

`exec peace-macros` (`assets/baseq3/peace-macros.cfg`, in the build's `baseq3`
after a build) does all of this: it sets `com_maxfps 57`, puts every line below
in a variable of its own name, defines the classes they need and binds three
keys (F5 `Tacflip`, F6 `shotroll`, F7 `glide`). Then:

```
vstr class_m300mm     the class a line is listed under in the file
kill                  a class applies on your next spawn
bind F8 "vstr internac"
```

The classes are `class_spasmm` and `class_spas` (the SPAS in hand, the M300
behind it, with and without Muscle Memory), `class_m300mm` and `class_m300`
(the other way round), `class_zoomload` (the M300 with the throwing knife),
`class_moni` (the M16 and its Masterkey) and `class_tacflip` (the G19 with the
Tactical Knife). The frame rate is a saved setting: `com_maxfps 85` is Peace's
default. The tests read that file, so what it holds is what they play.

By hand:

- `com_maxfps 57`. The lines count frames, so each is right at one frame rate:
  57 (17ms frames), except `spasnac125` (125, 8ms frames). Peace's default is
  85. Keep vsync off (`r_swapInterval 0`), or the frames are the display's.
- Put a line in a variable and bind the variable, as the public configs do:

  ```
  set spasnac "+attack;-attack;wait 3;+reload;-reload;wait 26;weapnext"
  bind F5 "vstr spasnac"
  ```

  A line bound straight to the key is not the same thing: see "A line bound
  to the key itself" below.
- MW2's button names are not Peace's. The text is otherwise the same.

  | MW2 | Peace |
  |---|---|
  | `+speed_throw` | `+ads` |
  | `+breath_sprint` | `+sprint` |
  | `+frag` | `+lethal` |
  | `+smoke` | `+tactical` |
  | `+activate` | `+use` |
  | `+actionslot 3` | `weapalt` |

  `+attack`, `+usereload`, `+reload`, `+melee`, `+forward`, `+gostand`,
  `+stance`, `weapnext` and `wait` are the same in both.
- X is `+usereload` (the gamepad's X); R is `+reload`. The fake tricks need X
  (`dev/FAKE_RELOAD.md`).

## The lines

Counted in commands at 17ms, the key's frame being command 0. A Y typed in
frame f is first seen by Pmove on command f + 1; X typed in frame f starts a
reload on command f + 1 (the server sets its bit after the command), `+reload`
on command f. "MM" is a class with Muscle Memory, whose reload times are half.
Every number comes from the weapon tables; the test works each out from them.

### Shoot, reload, swap (the NACs)

Pressed with the gun at rest and a round in it. The bind fires, and the reload
it starts out of the shot owes the pump or bolt.

| Bind | Text (Peace's names) | Needs | What lands |
|---|---|---|---|
| `spasnac` | `+attack;-attack;wait 3;+reload;-reload;wait 26;weapnext` | SPAS, MM | Y on the reload's settle (the pump's 449ms halved: command 15): instant swap, the pump owed |
| `spasmaranac` | `+attack;-attack;wait 3;+reload;-reload;wait 52;weapnext` | SPAS, no MM | the same without the perk (449ms in: command 28) |
| `spasnacm` | `+attack;-attack;+usereload;-usereload;wait 55;weapnext` | SPAS, no MM | the same with X (command 28) |
| `spasnaceq` | `+attack;-attack;wait 10;+usereload;-usereload;wait 30;+tactical;-tactical` | SPAS, MM, a flash | the flash pressed on the settle's command (20) is in hand at once, its drop spent |
| `spasreloadnac` | `+attack;-attack;+usereload;-usereload;wait 38;weapnext` | SPAS, MM | Y on the start's own shell, re-armed from the settle (command 20): instant, the pump paid, the shell lost |
| `spasnac125` | `+attack;-attack;wait 5;+usereload;-usereload;wait 78;weapnext` | SPAS, MM, `com_maxfps 125` | the same trick at 8ms: the settle's 29 commands and the re-armed shell's 10 (command 42) |
| `3spasnac` | `+attack;-attack;+usereload;-usereload;wait 180;weapnext` | SPAS, MM, room for four shells after the shot | Y on the third pass's shell (command 91): instant, three shells in, the fourth lost |
| `internac` | `+attack;-attack;+usereload;-usereload;wait 37;weapnext` | M300, MM | Y on the settle (the bolt's 600ms halved: command 19): instant, the bolt owed |
| `internacm` | `+attack;-attack;+usereload;-usereload;wait 72;weapnext` | M300, no MM | the same without the perk (600ms in: command 37) |
| `interreloadnac` | `+usereload;-usereload;wait 106;weapnext` | M300, MM, a magazine that is not full | Y on the magazine's command (54): instant, nothing loaded |
| `intermararnac` | `+usereload;-usereload;wait 212;weapnext` | M300, no MM, a magazine that is not full | the same without the perk (command 107) |

Two of these say something about the rules that the others do not. An owed
reload's first round is re-armed from its settle, the round's time less the
action's delay (MW2's 0x57691C-0x57697B): `spasreloadnac` and `spasnac125` land
a command later than a round left on the reload's own clock would be, at two
frame rates. And each reload segment starts afresh on the command the one
before it ended: `3spasnac`'s 30 + 20 + 20 + 20 commands are one more than the
reload's times end to end.

### After a shot: Y, Y, then the trick

Fire by hand, then press the bind once the shot is over and before the pump or
bolt closes (the SPAS's shot is 469ms and its pump closes 449ms into its
action; the M300's are 50 and 600). The bind's first Y puts the gun down with
its action owed and the second takes that back: the gun is ready on that
command and works the whole action again from its start. The bind counts from
there.

| Bind | Text (Peace's names) | Needs | What lands |
|---|---|---|---|
| `intertittynac` | `weapnext;wait 10;weapnext;wait 72;weapnext;wait 3` | M300 | Y on the bolt's close: instant swap, the bolt owed (the bolt NAC) |
| `spastittynac` (Peace's name: the configs' line after `spasmaranac` has none) | `weapnext;wait 10;weapnext;+ads;wait 55;weapnext;wait 3;-ads` | SPAS | the same on the pump's close, aimed |
| `intertittynaceq` | `weapnext;wait 10;weapnext;wait 74;+tactical;-tactical` | M300, a flash | the flash on the bolt's close: in hand at once |
| `spastittynaceq` | `weapnext;wait 10;weapnext;+ads;wait 56;-ads;+tactical;-tactical` | SPAS, a flash | the same on the pump's close |
| `spasmnac` | `+ads;weapnext;wait 5;weapnext;wait 53;+usereload;wait 1;+attack;wait 10;weapnext;-attack;-usereload;-ads` | SPAS, MM | X the command before the pump's close: the reload takes the pump's delay, and Y on its moved shell is instant, the pump paid (the M NAC). The trigger, down with X, fires a shot on your screen that the server never fires, wherever your client did not yet have X's bit |
| `interskree` | `weapnext;wait 5;weapnext;+ads;wait 69;weapnext;+usereload;weapnext;-usereload;wait 2;weapnext;wait 10;weapnext;-ads` | M300 | X two commands before the bolt's close and Y on it: the server's whole holster, the bolt owed; your screen shows the NAC first (the skree) |
| `spassnacyy` | `weapnext;wait 5;weapnext;wait 52;+usereload;-usereload;wait 2;weapnext` | SPAS | the skree on the pump |

### The rest

| Bind | Text (Peace's names) | Needs | What lands |
|---|---|---|---|
| `moninac` | `+attack;-attack;wait 10;weapnext;wait 10;weapnext;wait 10;+usereload;-usereload` | the Masterkey in hand, another gun | the swap waits for the shot; X's reload settles the pump on its first command and the swap is instant there, the pump owed (the Moni) |
| `fakeshot` | `+usereload;wait 1;-usereload;wait 2;+attack;-attack` | a magazine that is not full | the server reloads and fires nothing; your screen fires (the fake bullet) |
| `fake` | `+usereload;wait 2;+attack;wait 1;-attack;-usereload;wait 20;weapnext;wait 20;weapnext` | a magazine that is not full | the same, then Y, Y takes the reload back: nothing loaded, nothing fired |
| `zoomloadtk` | `-ads;+lethal;wait 2;weapnext;wait 7;-lethal;+ads;wait 20;+usereload;wait 5;-usereload;wait 33;-ads` | M300, the throwing knife as lethal, a magazine that is not full | Y cancels the knife; X is let go on the command the rifle is back: the server never reloads and aims, your screen plays the reload (the zoomload) |
| `shotroll` | `+attack;-attack;wait 2;+usereload;-usereload;wait 37;weapnext;wait 4;+forward;wait 2;+sprint;wait 15;weapnext;wait 10;weapnext;wait 2;-forward;-sprint` | M300 in hand, SPAS, MM | a NAC to the SPAS, a sprint two commands into its raise, Y eleven in, Y back five later as the stick is let go: the SPAS is ready on that command and its picture goes the long way round (the barrel roll) |
| `glide` | `+forward;wait 2;+sprint;wait 10;weapnext;wait 5;weapnext;wait 2;-forward;-sprint` | any gun | a holster begun in a sprint and taken back as the sprint ends: ready on that command (the glide) |
| `Tacflip` | `+forward;+sprint;weapnext;wait 5;-forward;-sprint;weapnext` | G19 with the Tactical Knife, pressed while it is still coming up (swap to it, then press) | its sprint lands in the pistol's draw, the holster begun in it keeps the draw on screen, and Y back as the sprint ends readies the pistol with the draw still playing: the blade goes round (the tac flip). Pressed with the pistol at rest it is the same out of the sprint's entry, which turns nothing |

`fakeshot`'s text is its start; the configs' copies are cut short after it.

## How a bind's text becomes commands

MW2 and ioquake3 do this the same way, and ioquake3's is Peace's.

- The frame runs the command buffer twice before it builds the frame's command
  (MW2 0x47DF95, 0x47DFD5; `Com_Frame`'s two `Cbuf_Execute`), and the key is
  read by the first.
- `wait N` (MW2 0x4969F0, `Cmd_Wait_f`) sets a counter; the executor (MW2
  0x6096B0, `Cbuf_Execute`) takes one off it each run and runs nothing more
  that run, and only while text is waiting behind it. So text behind waits
  that add up to S runs in buffer run S counted from the key's, which is in
  frame S / 2. `wait` is `wait 1`.
- A `+button` is in the command of the frame it ran in, also when its `-button`
  ran in the same frame.
- `weapnext` changes cgame's selection, which the frame's draw hands to the
  client for the next frame's command (MW2 0x4EB3B0, 0x5A66E0;
  `trap_SetUserCmdValue`, `CL_FinishMove`). A Y that cancels equipment goes the
  same way, as one bit beside the selection (MW2 0x59D5F0-0x59D622,
  0x4EB3B5-0x4EB3C2, 0x5A677D-0x5A6785; `CG_UserCmdValue`,
  `USERCMD_VALUE_SWAP_PRESS`, `cl.cgameExtraButtons`). It is not console text,
  so a wait in the bind that pressed it cannot hold it back.
- A frame is `1000 / com_maxfps` whole milliseconds: 17 at 57, 8 at 125.

Only this reading lands the lines. Were the key read by the frame's second
run, the binds whose only wait is odd would be a frame late; a run early, and
those whose only wait is even would be a frame early (`TestKeyRun`).

### What follows from it

- A wait left over at a line's end stays in the counter and holds back the
  next text by its runs (`intertittynac` ends with `wait 3`: whatever is
  pressed next comes a frame late).
- Text from any key pressed while a line is waiting queues behind that line's
  wait.
- A press let go in its own frame still counts; a line's `+attack;-attack` is a
  shot.

### A line bound to the key itself

`bind F5 "+forward;+sprint;weapnext;wait 5;-forward;-sprint;weapnext"` is not
the `vstr` form:

- A `+forward` typed (or from `vstr`) is a whole frame's push at once. Bound to
  the key it carries the key's time, so its first frame is a part of a frame,
  usually under the sprint's least (`BG_SPRINT_FORWARD_MINIMUM`): the sprint
  starts a command later. Tacflip still begins its holster in the sprint either
  way.
- Letting the key go runs the line's `-` commands, but they queue behind the
  line's wait, so they change nothing while it waits.

## The gflip has no public line here

The gflip (go prone on the move during a swap, sprint out of it as the next
gun starts to come up: `CLAUDE.md`, "The gun's movement by stance is MW2's")
is pressed by hand, and no public bind for it is in the configs read. A line
of your own for it has one catch. The sprint stands the player up, and the
client's own stance is then put back to standing by cgame through the hidden
console command `_peaceSetStance` (`dev/STANCE.md`). That command is console
text: while a line with a `wait` still to run is in the command buffer it
waits behind the rest of the line, the client goes on sending prone, and the
sprint ends on its second command. By hand there is no line in the buffer
and it arrives before the next command. In a line, put the stance back
yourself beside the sprint, as the run that was looked at did:

    +forward;wait 30;weapnext;wait 112;toggleprone;wait 34;+sprint;toggleprone;wait 120;-sprint;-forward

(the M300 in hand and the SPAS behind it, at 57 frames a second: the stance
asked for 16 frames before the SPAS's raise begins, which has the player
lying down three frames before it, and the sprint a frame into the raise).

## Not decoded

Left out of the tests because MW2's code as read does not give their numbers.
None of them is followed.

- `spasmnac2` (`+attack;-attack;wait 2;weapnext;wait 5;weapnext;wait 53;...`):
  its M NAC lands only if the pump starts over at its second Y, two frames into
  the bind's own shot. MW2's change check refuses a gun whose shot has time
  left (0x578C31), so from rest that Y, Y does nothing. Question for the owner:
  does Y, Y right after a SPAS shot restart the pump in MW2?
- `spaslognac`, `spaslogsnac`: aimed, they put Y on the command after the one
  the tables give for the pump's close out of a plain shot (shot + 57 against
  56). What "log" is, is not known.
- `spasskree` (`wait 49`): a command early by the tables; `spasskree2`'s
  `wait 51` fits but ends in a killstreak.
- `spasmnaceq`, `spasmnacstreak`: the M NAC's numbers with the last wait a run
  shorter, which puts the frag or the streak a command before the moved shell.
- `spasmnacslow`, `spasmnacaimyy`, `wildscope`, `instaglide`, `instaglide2`:
  not played yet.
- Everything for a gun or an action Peace does not have: the killstreak lines
  (`+actionslot 4`), the Model 1887, the R870, the FAMAS, the pistols.

## Watching a line in the real game

The tests play the lines through the game's own code, a piece at a time.
`dev/tools/play_bind.py` plays one in the whole game instead: it starts the
real client with no screen (Linux: `xvfb-run` and Mesa's software GL), loads a
map with `devmap`, runs the line as a key would, and keeps a picture and a
`peacedump` of every command.

```
cmake -S . -B <build dir> -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SERVER=OFF \
    -DBUILD_RENDERER_GL2=OFF -DBUILD_GAME_QVMS=OFF -DUSE_INTERNAL_SDL=OFF \
    -DUSE_OPENAL=OFF -DUSE_HTTP=OFF -DUSE_VOIP=OFF -DUSE_MUMBLE=OFF \
    -DUSE_CODEC_OPUS=OFF -DUSE_CODEC_VORBIS=OFF
cmake --build <build dir>
python3 dev/tools/play_bind.py --engine <build dir>/Release/ioquake3 \
    --line shotroll --class class_m300mm --out <a scratch directory> --gif 5
```

It prints the weapon state each command left where it changes (`--all` for
every command; all of them are in `states.txt`), with the command's length and
how far the client's clock is behind the newest snapshot it has read (the
dump's `clock` line), and writes `frames/before.jpg`
and `frames/cmd000.jpg` on, each named for the command it shows, the game's
log and, with `--gif N`, the frames N times slower. `shotroll` gives:

```
cmd   0  M300  FIRING
cmd   4  M300  RELOADING
cmd  20  SPAS  RAISING     Y on the reload's settle: no drop
cmd  22  SPAS  RAISING     sprinting
cmd  31  SPAS  DROPPING    Y: the holster, begun in the sprint
cmd  36  SPAS  READY       Y back, the stick let go: the roll starts here
```

`--text "..."` plays a line that is not in the config. The roll by hand, with
`--class class_m300mm`, is
`weapnext;wait 146;+forward;+sprint;wait 2;weapnext;wait 6;-forward;-sprint;weapnext`:
an ordinary swap to the SPAS, whose raise starts on command 72; the sprint on
73 and Y's holster on 75; the stick let go on 77 and Y back, READY, on 78.

What it does and does not show:

- Every frame is the frame rate's whole length (`fixedtime`), however slowly
  the pictures are drawn. The commands are still the real client's: their
  times follow its clock, which the drift correction (`CL_DriftTimeDelta`)
  moves a millisecond at a snapshot, so two commands in three are 17ms and
  the third 16, 17 or 18, where the tests' are all 17 (next section).
- Every run starts at the same place in the clock's drift. `--lead` moves it:
  ten runs later is five frames later, and ten such steps cover the drift's
  whole 50 frames at 57 a second.
- A screenshot asked for at the start of a frame is read before that frame is
  drawn, so it is the frame before: the tool names each picture for the
  command it shows. That holds for a GL that copies on a swap, as Mesa's
  software one does.
- Without Quake 3's `pak0.pk3` beside the engine there is no `default.cfg`
  and no player model, and the game stops on either. The tool writes both
  (a one-triangle player) into its own scratch homepath, under `--out`, which
  it refuses to put inside the repository. The HUD is off (`--hud`): its
  fonts and icons are Quake 3's too.
- It is a way to look. The test that uses it is `dev/tests/run-realgame.sh`
  (`realgame_test.py`): the host's clock, a NAC with room in its frame, the
  fake shot, the zoomload line and the roll's, the tac flip's and the glide's
  lines, played in the built client and read from its dumps.

## How often a line lands

A test plays a line with every command the frame's whole length. In the game
a command is as long as the client's clock moved, and that clock drifts: MW2's
rule (`CL_DriftTimeDelta`; MW2's 0x5a1ad0, the slow drift at 0x5a1c02-0x5a1c3c)
moves it a millisecond toward its target at every snapshot it reads, and the
target is the snapshot's own time against the frame it was read on.

On your own host a snapshot comes every 50ms and is read on a frame. At 57 a
second three frames are 51ms, so each snapshot is read a millisecond later
against the server's time than the one before, until a server frame falls
after two frames and is read 16ms sooner. The target saws down a millisecond a
snapshot and jumps back 16 every 850ms (17 snapshots, 50 frames). The clock
follows it down and climbs back after each jump: for about eight snapshots
every third command is 18ms, for the nine after every third is 16. So the
gun's clocks run up to 8ms ahead of a count of 17s, then fall back.

A NAC's command is one frame wide, and the tables say where in that frame its
note falls. The SPAS's settle with Muscle Memory is 225ms into the reload:
thirteen 17ms commands are 221, so it is crossed 4ms into the fourteenth. Once
the clock has gained 4ms it is crossed in the thirteenth instead, and Y, now a
frame late, is a whole drop. Without the perk the settle is 7ms into its
frame (449 after 442); the M300's is 11ms in with the perk (300 after 289) and
5 without it (600 after 595).

Each line played in the real game on your own host (`play_bind.py`) at ten
places in those 50 frames, five frames apart:

| line | lands |
|---|---|
| `spasnac`, `spasreloadnac`, `spasnaceq` | 7 of 10 |
| `spasmaranac`, `spasnacm`, `3spasnac` | 9 of 10 |
| `internac`, `interreloadnac`, `intermararnac` | 10 of 10 |
| `internacm` | 7 of 10 |
| `moninac` | 10 of 10 |
| `spasnac125` (125 a second) | 8 of 10 |

(`3spasnac` after three shots, `interreloadnac` and `intermararnac` after one,
`moninac` after `weapalt`. At one place in ten `moninac` shows the Masterkey
starting down for a frame before the SPAS: the client, which never has X's
bit, predicted the swap's drop until the snapshot came.)

A miss is a frame early or late, a whole drop. The clock's rule is MW2's and
so is the frame a line counts in, so nothing in Peace is there to change: a
line that has to land every time needs more of its frame than its numbers give
it, which is the line's own business (its waits, or another frame rate).

Where the frame's length divides the server's 50ms nothing drifts. At
`com_maxfps 100` every command in the real game is 10ms and the clock stays
66ms behind each new snapshot: a SPAS NAC counted for it
(`+attack;-attack;+usereload;-usereload;wait 91;weapnext`, the settle 449ms
into the reload and so 45 commands after its first) lands wherever in the
server's frame it is pressed. Peace's default 85 (11ms) drifts as 57 does, four
commands in five the frame's length. The lines that turn on a snapshot, the
fake shot and the zoomload, depend on where in the server's frame they are
pressed at any rate.

What was Peace's own, and is gone: until `SV_SnapshotDue` asked for a new
server frame, a listen server sent its own client (and every LAN client) a
snapshot at each of the host's frames, three for one server frame at 57 a
second. The clock then moved at every frame: no command was the frame's
length (16 or 18ms at 57 a second; 6, 7 or 9 at 125), and `spasnac125` landed
at 2 places of 10. MW2 sends from one place, its server's frame.

## Tests

- `dev/tests/macro_player.h`: the bind player (the rules above) and the lines,
  under MW2's names and Peace's.
- `dev/tests/macro_test.c` (in `run-masterkey`): every line through the real
  selection (`cg_weapons.c`), the real `Pmove` and the server's use step. Each
  lands on its command; a frame either side is a whole drop; the client's half
  of the fake tricks is a replay from a state before or after X's command.
- `dev/tests/macro_client_test.c` (in `run-stanceinput`): the player held to
  the real `cmd.c`, `cl_keys.c`, `cl_input.c` and `cl_cgame.c`, frame for
  frame: every line typed and through `bind` and `vstr`, every wait count, a
  line bound to the key itself, and the Y press's one command.
- Both read `assets/baseq3/peace-macros.cfg`: every line played is the file's
  own text, each is played with the class the file lists it under, and the
  file goes through the real console, its class variables and its keys
  included.
- `dev/tests/weapon_pose_test.c`: the picture on `shotroll`'s own commands (the
  SPAS goes round the long way, on screen from when it comes on) and on
  `Tacflip`'s, with the pistol at rest (the blade stays in the hand) and
  coming up (it goes round) (`TestGunTracks`, `TestKnifeTracks`).
- `dev/tests/run-realgame.sh` (`realgame_test.py`, Linux): the built client
  itself, with no screen, on its own listen server. The host's clock at 57, 85
  and 125 a second, then `internac`, the fake shot, `zoomloadtk`, `shotroll`,
  `Tacflip` and `glide`, each read from the game's own dump of every command.
