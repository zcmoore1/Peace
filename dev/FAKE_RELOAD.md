# Fake reload, fake bullet, burstload, skree, M NAC and wild scope

MW2 behaviour, emergent from MW2's own use/reload. No code names any of these.

## What the player does

All of these need **use/reload** (`+usereload`, the gamepad's X, as on console
MW2). The plain reload key (`+reload`, PC MW2's R) is the weapon's own button:
it is predicted exactly and never fakes anything, as in MW2, where the trick
scripts do every one of these with `+usereload`.

- **Fake reload (zoomload).** Tap X (a press, not a hold) as the gun comes back
  from a knife or from equipment (frag, flash, Semtex throw or Semtex cancel),
  releasing it by the time the gun is back. The reload animation plays but
  nothing reloads. You can aim, shoot, or start a real reload during it. A
  held X is a real reload.
- **Fake bullet.** Tap X just before a shot. The gun shows the shot, but the
  shot never happened and no round is spent: the server reloaded instead.
  Bullets are drawn by the clients (MW2's `sv_clientSideBullets`), so the
  shooter also sees its tracer and impact, blood on a player included, with no
  damage, as in MW2. Only the picture is new; the window below did not move
  (`dev/tests/run-bullets.sh` checks the drawn shot, `run-fakereload.sh` the
  windows).
- **Burstload.** With a burst gun (the M16 rifle), shoot and press X right
  after, letting go before the third shot leaves. A reload plays as the burst
  finishes, nothing reloads, and you can aim (or shoot, or really reload)
  through it: a fake reload with no knife or grenade before it. X still down
  as the third shot leaves is a real reload the moment the burst ends, with
  none of the rifle's cooldown. Its windows are below.
- **Skree** (the owner's name). In a bolt, a pump or the G19's SF, press X a
  frame or more before the Y that NACs it (Y first seen on the close note's
  command). The NAC shows: the next gun comes up at once. Then the old gun is
  back on screen going down, its drop starting over from the top as MW2 draws
  it, and the swap is an ordinary one: the bolt or pump still owed, the SF
  lost, nothing reloaded. The next gun shows for 16-64ms on your own host
  at 125 and 62 fps, 33-66ms at 30 fps, and about 70-200ms at 100ms of ping.
  X with Y (the same frame) or after it is a real NAC. X much earlier (from
  about 25-100ms before Y on your own host, depending on the frame rate and
  the snapshot phase; more online) shows no flash, just a plain swap, with
  the reload starting first once X is earlier still. A G19 with a full
  magazine has nothing to reload, so every X and Y there is a real SF NAC.
- **M NAC and C NAC** (the owner's names). In the SPAS's pump or the M300's
  bolt, press X exactly a frame before the command the pump or bolt closes on
  (C), then Y so that it is first seen on the command the reload's first round
  would come on, the action's delay early (D): 151ms after C on the SPAS (19,
  10 and 5 commands at 125, 62 and 30 fps; about half that with Muscle
  Memory), 1199ms on the M300. The next gun is up at once, the pump or bolt is
  done, and nothing is loaded. Press the trigger as the pump ends (E, 18ms
  after C on the SPAS; where C and E are one command, on the command after,
  as MW2 fires nothing on it) and your screen also fires a shot the server
  never fires: the M NAC. Without the trigger it is the same swap with no shot: the
  C NAC. `+reload` on C (instead of X a frame before) is the same swap,
  predicted exactly, with no shot. X a frame earlier is the skree's side (Y on
  C a whole holster, the pump owed); X on C or later an ordinary reload; Y
  on C the plain NAC (owed); Y a command off D a whole holster (paid). The
  M300's bolt has 265ms after C, longer than the client's snapshot is ever
  old on your own host or at 100ms of ping, so there its M NAC shows no shot.
  The G19's SF owes nothing, so it has no window.
- **Wild scope.** With a scoped gun (the M300), hold aim, do the fake reload,
  and knife straight after. The knife plays while you stay scoped (a fake
  knife).
- **Fake lunge.** The same with a lunge stored (MW2's auto melee keeps the
  target of a press Pmove refused, and the next press sends its distance,
  255 at most, however far: the stored lunge, `cg_automelee.c`). The client,
  not aiming through the fake reload, predicts the knife and its lunge; the
  server, scoped, refuses the knife and never moves; prediction is corrected
  back to where the server is. Nothing names it. In the harness
  (`WildScopes`) the client moves for as long as its snapshot base is older
  than the press: on your own host up to 166 units of the 255 (the snapshot
  that refuses it comes within sv_fps 20's 50ms and the held frame), and the
  whole lunge at 50, 100 and 200ms of ping, every time back on the server's
  spot. The picture only finishes a knife it showed (its position is never
  drawn) and never lunges by itself.
- **A knife alone** is never a knife you can scope through. Pressed while the
  gun is still coming back it is nothing (late or nothing, as MW2's knife check
  skips the quick raise). Once the gun is back it is a real knife hip-fired, and
  nothing aimed through a scope (MW2 starts no knife while a scoped gun is
  aimed).
- On your own host every window is tight, as on an MW2 host: let go of X
  within about 16ms of the gun coming up and the fake reload always happens;
  pull the trigger within 24ms of X (three commands at 125 fps, two at 85)
  and the fake bullet always happens (MW2's client clock and MW2's host,
  below). With ping every window is much wider, and online the server sends
  a snapshot only every 100ms, as MW2's does, which is most of why it feels so
  much easier there (below). It also means X has to be held across one of
  those snapshots: online, a press held longer than 100ms is sure, a quick tap
  a gamble on where the snapshots fall.
- **The silent shot** is the same family on another set of MW2's pieces: shoot,
  then press the throwing knife within a server frame, and the round's
  killcam shows no shot and a kicked-over view, while the shooter, the
  opponents and the server all got it. It comes from the four-event rings,
  client-side bullets and the view kick, through the same client and server
  clocks; `dev/SILENT_SHOT.md` has it and its windows.

## The rules that make it

1. **Use/reload is a server button.** It is never a reload press in pmove
   (pmove reads it only to hold for a floor gun). After each
   command's `Pmove`, the server's use code (`BG_UpdateActivate`, MW2's
   `Player_UpdateActivate`, from `ClientThink_real`) clears the
   `PWF_USE_RELOAD` bit on `ps.weapFlags`, then sets it for a press that found
   nothing to use, and again on every command while that press is held. The
   weapon takes the bit as a reload press on the next command, but does not
   read it during a quick action, from the press to the end of the recovery
   draw, as MW2's reload check skips its melee and offhand states. Nor does
   it read or clear it while a burst is pending (a burst gun between its
   first shot and its last, `BG_BurstFirePending`): MW2's `PM_Weapon` runs no
   reload check then (0x44C444-0x44C4B3), and that check is the only place
   its Pmove touches the bit (0x5786E3-0x5786F6).
2. **The client never sets the bit.** It arrives in a snapshot, and the client
   replays its own commands over it. A tap made while the server's gun is still
   away reaches the client in a snapshot taken then; the client's replay
   carries it through the rest of the quick action and starts a reload when its
   gun is back. The server cleared it a command after the tap: the fake reload.
   A tap just before a shot is taken by the server first (it reloads, and a
   reload beats the trigger); the client learns of it a round trip later and
   has already shown the shot: the fake bullet.
   X pressed inside a burst is the same thing with the burst in the place of
   the quick action. The server's use code clears its bit after the first
   command X is up on; if that is before the burst's last shot, the server's
   reload check, which runs again on the command after that shot, finds
   nothing. The client's copy, from a snapshot taken while X was down, rides
   the rest of the burst through the replay and is taken on that same
   command, out of the last shot (a reload is taken out of a shot at once,
   MW2's `PM_BeginWeaponReload` 0x575E92): the burstload. With X still down
   on the last shot's command the server's bit is set too, and both reload
   there for real.
   The skree is the same bit under a NAC. X pressed in a bolt, a pump or the
   SF a frame or more before the Y that lands on the close note's command
   reaches the server's weapon a command or more before Y's (Y's selection
   reaches the commands a frame after its press, X's bit the command after
   X's), and step 4e takes the reload out of the action there (MW2's
   `PM_BeginWeaponReload` takes RECHAMBERING). So on Y's command no close
   note lands, and the change check stamps a whole holster: an ordinary swap,
   the pump or bolt still owed (the SF lost, the owner's rule), the reload
   lost with it. The client, without the bit, predicts the close note and the
   NAC, and draws the next gun until a snapshot taken after the server ran
   X's command is its base; then prediction is the old gun going down, and
   the picture follows it at once, cutting that drop in from its first frame
   (rule 4). X with Y or after it is a real NAC on both
   sides: the change check runs before the reload check (MW2 0x44C4D7,
   0x44C4DE), and a gun going down or coming up takes no reload. X early
   enough for its snapshot to be the base before Y's command shows the reload
   start, then the plain holster.
   The M NAC is the same bit one command later. X a frame before the close
   note's command (C) reaches the weapon on C itself, and MW2's reload check
   comes before its hand step pays the pump (0x44C4DE, 0x44C571): the reload
   begins owing it, and its own delayed action runs on C, pays it and takes
   its delay as the reload's (0x576850), so its first round comes the pump's
   or bolt's `rechamberBoltTime` early (`PWF_RELOAD_TOOK_DELAY`; CLAUDE.md,
   "The reload's delayed action is MW2's"). Y first seen on that round's
   command (D) is an instant swap, paid, the round lost. The client, without
   the bit, predicts the plain close on C and the gun READY at the action's
   end (E), so the trigger on the first command it fires on (F: E, or E+1
   where the close note crossed on E too, MW2's `CheckForRechamber` returning
   1 there, 0x575B51-0x575B6B) fires a shot only the client sees until a
   snapshot taken after X's command is its base; that snapshot carries the
   use bit, or after C the reload's taken delay, and prediction is then the
   server's exactly (both cross the real codec in the suite). The picture
   follows it at once: prediction's reload is a real action, so the fire clip
   gives way to the reload's start (rule 4), and then to the next gun on D.
3. **No knife while a scoped gun is aimed** (MW2's melee rule;
   `BG_WeaponScopeOverlay`, from the rifle's `scope_overlay`). During a fake
   reload the client thinks the gun is reloading, so it is not aiming, and its
   knife starts. The server is not reloading, so it is aimed through the scope
   and refuses the knife: the wild scope.
4. **The gun never un-plays an action it showed** (`cg_weappicture.c`). When
   prediction is corrected away from a reload, shot or pump of the held gun that
   you were shown, the viewmodel keeps running the client's own commands through
   the real `Pmove`, withholding whatever would begin something new (it only
   finishes what you saw), until that run comes to rest or prediction starts a
   real action. It never detaches into an action that only its own run began.
   It withholds a press, never a button: it runs that command again without
   the press buttons, and the run's record of the buttons stays the command's
   as it came (`CG_WeapPicture_KeepHeld`, as after a frozen command), so a
   button held through a withheld press is no fresh press on a later command.
   A sprint that command would begin without those buttons (MW2's
   sprint-ending buttons, which kept it from starting in prediction) hands
   the picture back to prediction instead of being drawn. Before, a lethal
   button kept down after a Semtex cancel, through a fake reload's withheld
   knife, restarted the Semtex in the run on every command, each withheld
   again without its buttons, and a sprint the held button blocked in
   prediction went through in the picture, which then sprinted alone for up
   to 4 seconds.
   A shot's pump or bolt is the same action as the shot, across the READY
   command between them (`BG_ShotAwaitsAction`), so a shot you were shown is
   drawn to the end of its action. A correction that only removes a swap is
   followed at once. When the gun that corrected prediction is putting down
   is not the one you were shown (the skree; or a knife or equipment you were
   shown taken back, with Y pressed behind it), the picture is showing another
   gun, with no pose of this one to flow from, and its drop is drawn as MW2
   draws it (the owner's choice, for these corrections only): MW2's viewmodel
   follows the predicted state, and starts a drop at its first frame at full
   weight with no transition (`StartWeaponAnim`, 0x59B3C0-0x59B40B), played
   at the rate that stretches the clip over the state's whole time
   (`GetWeaponAnimRate`, 0x59B1F0). So the gun's drop clip is cut in from its
   start, however much of the drop
   the server has run, and the next gun's draw cuts it short where prediction
   ends the drop (`CG_WeapPicture_FollowCorrection`, `CG_WeapAnim_CutIn`).
   Every other drop and raise still flows from the pose on screen. And the
   G19's fitted semi/auto model is never the run's own: it is the gun's real
   mode, prediction's, the HUD's (`CG_WeapPicture_Auto`; MW2 draws its weapon
   model from the predicted state, 0x47F555), so an SF the server never began
   plays through in the mode the gun is really in. A corrected snapshot keeps
   the action you were shown only if the server's state in it shows the same
   kind of action: a reload
   is kept only by a server that is reloading. (So the last shot of a burst,
   which the server is still in when your burstload's reload begins, does
   not un-play that reload.) Once detached, the picture goes back to
   prediction as soon as prediction is not at rest: a reload you were shown
   plays out only under a predicted gun at rest, and a throwing knife, in hand
   and READY on its press command, is drawn at once. That is MW2's viewmodel
   too, read from its code: an idle lets a running animation finish, any
   other animation replaces it at once (`WeaponRunXModelAnims`, 0x59B5E0). Aim, camera, HUD
   and gameplay read the predicted state.

## The clock and the host (MW2's)

How wide these windows are is set by one thing: how old the snapshot is that
the client replays its own commands over. Peace's client keeps MW2's time
base, and its host MW2's frame, read from MW2's executable (`iw4x.exe`), in
the engine:

- **The target.** `cl.serverTime = cls.realtime + delta`, and the delta drifts
  toward *newest snapshot - (newest - previous snapshot) - 16ms*
  (`CL_AdjustTimeDelta` 0x5a1ad0; `CL_DriftTimeDelta` in
  `code/client/cl_timedelta.c`, with the previous snapshot's time kept as each
  new one is copied in, `cl.prevSnapServerTime`, 0x5ac0ce). ioquake3's clock
  aimed at the newest snapshot itself.
- **The drift.** One millisecond a snapshot toward the target; two back after a
  frame that came within 8ms of the newest snapshot (`CL_SetCGameTime`'s
  extrapolation guard, 0x5031ed; ioquake3's was 5); half the gap when it is
  more than 100ms; a reset to newest - 16ms beyond 500ms. Ahead of the target,
  one snapshot interval of lead is free before a gap counts. No time nudge
  (`cl_timeNudge` stays 0). The first snapshot starts the clock exactly on it,
  as MW2's `CL_FirstSnapshot` (0x5a1cd0) does, and the drift takes it back to
  the target in about two seconds. Demos never drift.
- **The base.** cgame reads snapshots in order and keeps the two either side of
  its time; prediction starts from the later one, `cg.nextSnap`
  (`CG_PredictPlayerState`, as MW2 at 0x48f1cc), which is the newest snapshot
  only for the last part of each interval.
- **The host.** A host reads its own server's snapshot one frame after the
  server sent it. MW2 runs its server in a thread of its own, started at boot
  (0x4121e0, thread 0x627040; IW4x keeps it for clients). Its `SV_Frame`
  (0x627610) only adds the frame time to the residual and, at 50ms, signals the
  thread (0x627695) and returns without waiting. The thread then reads the
  clients' packets (0x458160), runs the game frame (0x415cd0) and sends the
  snapshots (0x4517b0), while the main thread goes on to its second event loop
  (0x47dfc6) and the client frame (0x47dfe1). So the host reads each snapshot
  in the next frame's event loop (0x47dd80), and the clock and the base above
  count from then. (The order is the exe's; that the thread never finishes
  first is a race the code makes all but certain: it would have to run the
  packets, the whole game frame and every snapshot in the few instructions
  between the signal and the second event loop.) ioquake3 runs `SV_Frame`
  inline, and its second event loop read the snapshot "without a frame of
  latency". Peace's `Com_Frame` now holds what `SV_Frame` sends the local
  client (`NET_HoldLoopPackets` in `net_chan.c`) and releases it just before
  the next frame's first event loop. Nothing else waits: the commands, the
  server's answers to the client's own packets (connect, gamestate) and every
  remote client keep ioquake3's timing. Over every snapshot phase it moves
  the own-host fake reload and fake bullet windows exactly one client frame
  later (8ms at 125 fps, 12 at 85, 17 at 57), and the wild scope, which
  rides on a fake reload, with them. Everything else that sets these windows
  was already the same in both games (the flag's rules, Pmove then the use
  code, the clock, the base, the packet rule, the 50ms snapshots to a host,
  the controller).

At sv_fps 20 on your own host the clock runs 19..68ms behind the newest
snapshot and prediction starts from 39..90ms back (`TestClockBase`; 31..82ms
before the held frame). The 16ms is a floor that no snapshot rate takes away:
with snapshots every 8ms the clock is still 24ms behind and the base 38..40ms
old. That age, and nothing else, is the window: no gameplay timer, bit or
picture rule changed for it.

The cost, as in MW2: `cg.time`, other players and command timestamps sit
about 11ms further behind than under ioquake3's clock. Peace has no antilag,
so moving targets need about 11ms more lead.

## Measured (dev/tests/run-fakereload.sh)

The SPAS and the M300 in hand, 125 fps client, sv_fps 20 (MW2's fixed 50ms
frame, and the shipped autoexec's). Times are from the moment the client sees
the gun at rest.

Re-measured with the SPAS on `spas12_mp`'s times and the M300 on
`cheytac_mp`'s: every number on this page is unchanged but three, all from
the run's printout. The SPAS's fake reload after a Semtex cancel at 200 ms of
ping reads 248–48 (it read 280–48), and the M300's wild scope after one 296
(272): the harness's Semtex cancel now presses its Y once, timed from the
gun's quick drop and the Semtex's prepare, where it re-read the server's drop
time every frame and so, after the gun was back, held the lethal button and
pressed Y a second time, later the longer the gun's own drop (the M300's is
1200 now). And the M300's skree at 125 fps shows the next gun for 16–64 ms,
as the SPAS's (16–56 before), and an X 330 ms before Y at 100 ms of ping now
fits in the SPAS's pump at 30 fps too.

Re-measured at protocol 86, with MW2's event rings, the view kick and
client-side bullets in: every number on this page was unchanged (the suite's
summary, `FAKERELOAD_PHASES=1` and `FAKERELOAD_MAXPACKETS=30`, compared line
for line with the build before them). None of them touches `Pmove`, the
use/reload bit or the clocks; the kick moves only the aim, and the knife's
press adds events, not time.

Re-measured with MW2's snapshot rate online (`sv_onlineGame`, below). Your
own host's numbers did not move (a loopback client still gets every
snapshot); every ping row is now an internet client getting one every 100ms,
where before it got one every 50ms.

Re-measured before that with MW2's host (the held frame, above). Only your own
host's numbers moved; a remote client's snapshots are not held, so every ping
row is unchanged. Over every snapshot phase each own-host window now ends
exactly one client frame later than on ioquake3's host (the harness checks
the fake bullet's gap by gap). The harness now runs your own host in
`Com_Frame`'s order, so its server frames fall on client frames and the one
phase the per-tap tables below use moved: some of those cells narrowed though
every all-phase rate widened. Compare the all-phase tables.

Fake reload. What matters is when X is let go: by the moment the gun is fully
up, and as close to it as you can. The X press must also be held across the
snapshot the client predicts from as the gun comes up, which you cannot see,
so the window is a success rate. A 64ms tap (online also X held 112ms, longer
than the 100ms between snapshots), SPAS, every snapshot phase, after a knife,
a frag and a Semtex cancel (`FAKERELOAD_PHASES=1`; the held rows from the
harness's `SuccessRate`):

| let go of X, before the gun is up | 0 ms | 8 ms | 16 ms   | 24 ms  | 32 ms  | 40 ms  | 48 ms  | 56 ms  | 64 ms   | 72 ms  | 80 ms  | 88 ms  |
|-----------------------------------|------|------|---------|--------|--------|--------|--------|--------|---------|--------|--------|--------|
| own host (0 ms ping)              | 100% | 100% | 100%    | 88%    | 72%    | 56%    | 40%    | 24%    | 8%      | 0%     | 0%     | 0%     |
| (ioquake3's host, before)         | 100% | 100% | 88%     | 72%    | 56%    | 40%    | 24%    | 8%     | 0%      | 0%     | 0%     | 0%     |
| 50 ms ping, a 64ms tap            | 60–65% | 60–65% | 60–70% | 60–65% | 65–70% | 65–70% | 65–70% | 65–70% | 60–65% | 70% | 60–70% | 65–70% |
| 50 ms ping, X held 112ms          | 100% | 100% | 100%    | 100%   | 100%   | 100%   | 100%   | 100%   | 100%    | 95%    | 80–85% | 75–80% |
| 100 ms ping, a 64ms tap           | 60%  | 60%  | 60–65%  | 60–65% | 60–65% | 60–70% | 60–65% | 65–70% | 65–70%  | 65–70% | 65–70% | 60–65% |
| 100 ms ping, X held 112ms         | 100% | 100% | 100%    | 100%   | 100%   | 100%   | 100%   | 100%   | 100%    | 100%   | 100%   | 100%   |
| (50 ms ping, 64ms, 50ms snapshots, before) | 100% | 100% | 100% | 100% | 100% | 100% | 100% | 100% | 84% | 68% | 48–60% | 32–48% |

(Measured with MW2's offhand prepares: the frag and Semtex pull for 600ms,
holdFireTime, and are thrown or cancelled from HOLD. The frag rows moved by a
snapshot phase or so from the old 150ms/350ms pulls; the windows are still
counted from the gun at rest. The own-host rows are over every client frame
of one cycle of the server's frames against them, the same for all three
actions; the old table's rows sampled the phase unevenly.)

Let go after the gun is up (even 8ms) and it is a real reload, at any ping.
So on your own host it is certain if you let go within 16ms of the gun coming
up (the clock's 16ms, plus the host's held frame, less the frame the release
goes out in), likely up to about 40ms early, and gone by about 72ms: the
chance falls across one snapshot interval, as the base's age runs over one.
With ping it is easy once X is held across one of the server's snapshots:
online they come every 100ms, so X held 112ms is sure well before the gun is
up, while a quick tap is a 60–70% gamble wherever it is let go (a snapshot
every 50ms made the 64ms tap sure: the row marked before). The recovery is the gun's MW2 quick raise (SPAS 0.75s,
M300 0.25s), so "up" is the end of that raise. The harness checks these edges
on both guns by formula from the clock and the held frame (`Windows`): 100%
for every release up to 16ms + the held frame - one frame, within 20 points
of the straight fall at 16ms + the held frame + half an interval, and 0% from
16ms + the held frame + an interval + two frames; online, X held across a
snapshot (100ms and two frames), 100% let go 40ms early at 50ms ping and 72ms
early at 100ms.

A 48ms tap at one snapshot phase fakes when pressed this many ms before the
gun is at rest (the suite's summary; `FAKERELOAD_PROBE=1` prints every tap
time and tap length on the SPAS, and shows `+reload` never fakes):

| after         | gun  | 0 ms     | 50 ms     | 100 ms    | 200 ms    |
|---------------|------|----------|-----------|-----------|-----------|
| knife         | SPAS | 112–48   | 120–80    | 248–48    | 296–56    |
| knife         | M300 | 64–48    | 128–88    | 248–48    | 296–56    |
| frag          | SPAS | 80–48    | 144–48    | 168–48    | 320–80    |
| frag          | M300 | 88–48    | 152–48    | 176–48    | 224–80    |
| Semtex cancel | SPAS | 104–48   | 176–48    | 200–64    | 248–48    |
| Semtex cancel | M300 | 112–48   | 184–48    | 208–64    | 256–48    |

(Online a 48ms tap is seen only where one of the 100ms snapshots falls inside
it, so the ping columns are spans with holes in them: the suite prints how
many 8ms steps of each span fake. With a snapshot every 50ms online they read
128–48, 128–48, 152–48, 152–48, 120–48 and 128–48 at 50ms ping. Before the held
frame the own-host column read 104, 104, 72, 80, 96 and 104: that one phase
moved, see above. The M300's knife return now lands where that phase is
unkind; over every phase the M300 passes the same `Windows` checks as the
SPAS, sure zone included.)

Burstload (the M16 rifle, a 3-round burst of 64ms shots; `Burstloads` in the
suite, `FAKERELOAD_BURSTLOAD=1` for these tables). The trigger goes down on
command 0 and the burst's last shot leaves on command L: 16 at 125 fps, 8 at
62, 4 at 30 (a command more or less with the snapshot phase, as the client's
clock drifts; everything is counted from the command it really left on). Two
things decide it:

- **X must be up on command L.** The server's reload check runs again on
  L + 1 and reads the bit its use code left after L. X down on L is a real
  reload on L + 1, on both sides, at every phase and ping.
- **The snapshot your client predicts from must have been taken while X was
  down**, when it builds command L + 1 (the reload appears, on that command)
  and still when it builds the command the last shot's time runs out on (it
  plays out). If prediction is corrected while it is still in the last shot,
  the picture goes back to the shot and the reload is gone after a few
  frames; corrected into the cooldown, the gun is at rest and the reload
  plays to its end, with aim, the trigger and a real reload all free.

X down from the command after the trigger's, first up j commands before L;
the share of snapshot phases at which a reload the server never began appears,
and at which it plays out:

| 125 fps (8ms), j = | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 12 | 14 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| own host, appears | 100% | 100% | 100% | 88% | 68% | 56% | 36% | 20% | 8% | 0% | 0% | 0% | 0% |
| own host, plays out | 32% | 16% | 8% | 0% | 0% | 0% | 0% | 0% | 0% | 0% | 0% | 0% | 0% |
| 50 ms ping, appears | 100% | 100% | 100% | 100% | 92% | 84% | 76% | 68% | 60% | 52% | 48% | 32% | 12% |
| 50 ms ping, plays out | 100% | 100% | 92% | 84% | 76% | 68% | 60% | 52% | 44% | 36% | 32% | 16% | 0% |
| 100 ms ping, both | 100% | 100% | 100% | 100% | 96% | 88% | 80% | 68% | 60% | 52% | 44% | 28% | 12% |
| 200 ms ping, both | 100% | 100% | 100% | 100% | 96% | 88% | 76% | 68% | 60% | 52% | 44% | 28% | 12% |

| 62 fps (16ms), j = | 0 | 1 | 2 | 3 | 4 | 5 | 6 |
|---|---|---|---|---|---|---|---|
| own host, appears | 100% | 100% | 80% | 52% | 20% | 0% | 0% |
| own host, plays out | 68% | 36% | 16% | 0% | 0% | 0% | 0% |
| 50 ms ping, appears | 100% | 100% | 88% | 72% | 56% | 40% | 28% |
| 50 ms ping, plays out | 100% | 100% | 84% | 64% | 48% | 32% | 20% |
| 100 and 200 ms ping, both | 100% | 96% | 88% | 80% | 64% | 44% | 24% |

| 30 fps (33ms), j = | 0 | 1 | 2 |
|---|---|---|---|
| own host, both | 100% | 94% | 28% |
| 50 ms ping, both | 100% | 64% | 32% |
| 100 ms ping, both | 100% | 68% | 32% |
| 200 ms ping, both | 96% | 64% | 32% |

(j = -1, X still down on L, is the real reload in every cell. Online the
fall with j is the press getting shorter, not the release getting earlier:
X has to be down across one of the 100ms snapshots, and the whole burst,
128ms from the trigger to the last shot, holds just one such interval.)

So online it is sure when X goes down with the trigger or just after and
comes up in the last frame or two before the third shot; a quick tap inside
the burst works about as often as (its length / 100ms): a tap one shot long
plays out at 64-88% of phases, depending on the rate. On your own host the
reload always appears for a release in the clock's sure zone before the
third shot (16ms + the held frame - one frame, as the fake reload after a
knife) and never from 16ms + the held frame + an interval + two frames
before it (a tap wholly inside the burst and up early is nothing at all),
but it plays out only when the snapshot that brought the bit is still the
base a shot's time later: at best 32% of phases at 125 fps, 68% at 62 and
all of them at 30; otherwise it flickers for a few frames as the burst ends.
The trigger held or tapped makes no difference, and nor does X going down
with the trigger rather than after it (the shot goes first: the use code runs
after the command's Pmove). X before the trigger with the magazine not full
is a real reload instead of the burst. `+reload` is read by the same check
as a level: down on L + 1 it is a real reload there on both sides at once,
let go by then it is nothing, and it never fakes. In every fake the server
fires exactly three rounds, loses exactly three, and is never reloading; the
suite checks that for every run, and that prediction never aims while it is
reloading (the aim returns with the correction: no gate is loosened).

Skree (`Skrees` in the suite; `FAKERELOAD_SKREE=check` runs its checks
alone). The M300's bolt, the SPAS's pump and the G19's SF, each counted from
the command its close note crosses at that snapshot phase (C, found by
running the phase with the action alone), with Y first seen on C (pressed on
the frame before, C - 1, which every time before Y below counts from) and X
down for one command, the next gun's magazine two rounds short, over every
snapshot phase, at 8, 16 and 33ms commands, on your own host and at 100ms of
ping. X a frame before Y (its command C - 2):

| X a frame before Y | 125 fps (8ms) | 62 fps (16ms) | 30 fps (33ms) |
|---|---|---|---|
| own host, phases that draw the next gun | 100% | 100% | 96% (G19 94%) |
| own host, drawn for | 16–64 ms | 16–64 ms | 33–66 ms |
| 100 ms ping, phases | 100% | 100% | 100% |
| 100 ms ping, drawn for | 104–200 ms | 96–192 ms | 66–165 ms |

On the server, at every phase, the reload begins on C - 1, out of the action,
and on C the gun goes down whole: the next gun is in hand once the gun's
whole drop time has run, the pump or bolt is still owed (the SF lost, its
mode as it was) and the magazine is as it was. The client draws, on every
frame whose prediction base the server took after X's command, what the
server did on that frame's command, and on every frame before, what the
server did with Y alone, which is the NAC. So the next gun shows from C until
the first frame whose base has run X's command, and that frame draws the old
gun going down; nothing detaches. The suite checks that rule frame by frame
on every run; that the next gun shows no longer than MW2's clock lets the
base lag (its 16 ms backoff, a snapshot interval, and the round trip or, on
your own host, the frame the host holds its snapshot: 74, 82 and 99 ms on
your own host, 216 ms at 100 ms of ping); and with ping, that it shows for at
least the round trip less those two commands, and longer, shortest and
longest, than on your own host. (At 30 fps on your own host the base is
sometimes newer than two commands, and the client knows of X by C: the
earlier-X case below.) X with Y (its command C - 1), one or two frames after
Y, and Y alone are a real NAC on both sides at every phase. The next gun
there has rounds to load, so what refuses the reload during its raise is the
raise itself, not a full magazine.

The old gun coming back is MW2's picture (`SkreeCut`, every run that drew the
next gun): on the frame its base has run X's command the drop clip is at its
first frame, the whole picture with no blend, though the server's holster is
already under way (15–66 ms into it on your own host at 125 fps, 16–66 at 62,
32–67 at 30; at 100 ms of ping 104–200, 95–194 and 65–166), and from there it
runs at the rate that stretches it over the gun's whole drop time, until
prediction ends the drop, before the clip's end, and the next gun's draw
takes the picture. Where
the next gun was not drawn first, the old gun was on screen, and its drop
fades in from where it was as any drop does (`SkreeFlows`).

X earlier: on your own host the next gun is no longer drawn for X from 24–72
ms before Y at 125 fps, 32–80 at 62 and 33–99 at 30, depending on the phase
(and at that phase never again for any earlier X); X more than the base is
ever old before Y (104, 144 and 231 ms) draws the reload starting, then the
plain holster, at every phase. At 100 ms of ping that X is 240, 272 and 330
ms before Y, which fits in the bolt and the pump at every rate (MW2's 467ms
pump) and in the SF only at 125 fps (at some phases); the suite requires it of
the bolt. An X so early that its reload has paid the pump or bolt (MW2's
reload delayed action) or filled a round by Y's command is a reload that Y
cuts short, not the skree, and is not tried. A G19 with a full magazine is a
real SF NAC wherever X is, before Y, with it or after it.

The M NAC (`MNacs`; `FAKERELOAD_MNAC=check` runs it alone): on the SPAS and
the M300, X down on the command before C and Y first seen on D, over every
snapshot phase, on your own host and at 100 ms of ping, at 125, 62 and 30
fps, every snapshot through the real playerstate codec. D is the command the
reload clock, started on C, reaches the first round less the action's delay
(`BG_ReloadTime`): the SPAS's C+19, C+10 and C+5, the M300's C+150, C+75 and
C+37 (C+36 at some phases at 30 fps and 100 ms, where the clock's drift
stretched a command); the action's end E is C+2–3, C+1–2 and C+1 on the SPAS
(C+0–1 at 30 fps and 100 ms), C+33–34, C+16–17 and C+7–9 on the M300. A
trigger pressed on E fires on it, except where the close note crossed on E
too: there it fires on E+1 (MW2's `CheckForRechamber` returns 1 for the
delay, and its hand step returns before its fire check), so the first
command it fires on, F, is E but for the SPAS at 30 fps and 100 ms, where it
is C+1 at every phase. At every phase the server swaps instantly on D, the
action paid, nothing loaded and one shot fired, whatever the trigger does;
every frame whose base has run X's command predicts exactly what the server
did, and none before it predicts a reload. With the trigger pressed on F the
client fires a shot the server never fires exactly where its base had not
run X's command by F:

| | 125 fps | 62 fps | 30 fps |
|---|---|---|---|
| SPAS, your own host | 96% of phases, the fire clip drawn 8–56 ms | 96%, 16–64 ms | 96%, 33–66 ms |
| SPAS, 100 ms ping | 100%, 96–192 ms | 100%, 96–192 ms | 100%, 66–165 ms |
| M300, your own host or 100 ms ping | none | none | none |

At 200 ms of ping, which the suite does not run, the M300's base is older
than its 265 ms at some phases: a shot only the client fires at 32%, 28% and
24% of phases at 125, 62 and 30 fps (its fire clip drawn 8–32, 16–48 and 33
ms). The SPAS's comes at every phase (192–288, 192–288 and 165–264 ms), with
the old gun going down first at every phase and the next gun 56–152, 48–144
and 33–132 ms after D.

Without the trigger nothing is fired on either side (the C NAC). The picture
draws the reload's start once prediction knows of X: on your own host at
every phase, before D, and the next gun on D. At 100 ms of ping on the SPAS
it draws the reload's start at 36%, 32% and 44% of phases and the old gun
going down from D (the whole holster the client predicts without X) at 60%,
52% and 24%, and the next gun 0–56, 0–48 and 0–33 ms after D, once the
correction comes. The M300's D is far enough after C that the reload's start
is always drawn and the next gun always on D. Once drawn, the next gun stays.
`+reload` on C, the trigger on F, is the same server and a prediction that
never differs from it, never detached; X with Y on C is the plain NAC on both
sides, the pump or bolt owed.

Fake bullet. What matters is how long after X the trigger goes out. X and
the trigger in one command is a real shot, then the reload; the trigger one
command or more later is fake until the client learns of the reload. Which
snapshot the client predicts from cannot be seen, so this too is a success
rate. A one-command X tap, then a one-command trigger pull this long after
it, over every snapshot phase, your own host, sv_fps 20 (`FAKERELOAD_BULLETS=1`
with `FAKERELOAD_CLFRAME`; `FAKERELOAD_HOSTHOLD=0` gives ioquake3's host):

| your own host | MW2's host (Peace now) | ioquake3's host (Peace before) |
|---|---|---|
| 125 fps (8ms) | 8–24: 100%, 32: 88%, 40: 72%, 48: 56%, 56: 40%, 64: 24%, 72: 8%, 80: 0% | 8–16: 100%, 24: 88%, 32: 72%, 40: 56%, 48: 40%, 56: 24%, 64: 8%, 72: 0% |
| 85 fps (12ms), MW2's default | 12–24: 100%, 36: 92%, 48: 68%, 60: 44%, 72: 20%, 84: 0% | 12: 100%, 24: 92%, 36: 68%, 48: 44%, 60: 20%, 72: 0% |
| 60 fps (16ms), console | 16–32: 100%, 48: 80%, 64: 48%, 80: 16%, 96: 0% | 16: 100%, 32: 80%, 48: 48%, 64: 16%, 80: 0% |
| 57 fps (17ms), the IW4x scripts | 17–34: 100%, 51: 80%, 68: 46%, 85: 12%, 102: 0% | 17: 100%, 34: 80%, 51: 46%, 68: 12%, 85: 0% |

So on your own host it is certain within 24ms (two commands at 85 fps, three
at 125), even odds near 55ms, and gone by about 80ms. The suite checks the
125 fps row on both guns (`FakeBulletWindows`): 0% on the same command, 100%
up to 16ms + the held frame, within 20 points of the straight fall half an
interval on, 0% from an interval and two frames past the sure zone, and every
gap exactly one frame later than ioquake3's host. These match MW2's host as
rebuilt from `iw4x.exe` (its server thread, above) gap for gap.

At one snapshot phase (the suite's summary, both guns, from the very next
command):

| 0 ms  | 50 ms | 100 ms | 200 ms |
|-------|-------|--------|--------|
| 8–56  | 8–136 | 8–160  | 8–208  |

(8–64 at 0 ms before the held frame; that phase moved, see above. With a
snapshot every 50ms online the ping columns read 8–88, 8–160 and 8–256: at one
phase a later snapshot can land either side of the shot. Over every phase
online is wider, the table under "Online" below.)

Fired first, or on the same command, the shot is real and the reload follows
at once.

The 8ms is one command at 125 fps. The window opens one command after X at
any frame rate: 16ms at `com_maxfps 60`, about 12ms at MW2's default 85
(`com_maxfps` is 85 in both, MW2's registered at 0x60ad10). MW2 is the same.
Its server runs `Pmove` (0x493686) and fires the bullet that command (the
event loop, 0x5d7000) before `Player_UpdateActivate` (0x4939a1, the only
writer of the flag) looks at X. The flag is read on the next command
(0x5786E3). So X and RT in one command give a real shot in both games. The
input side matches too. IW4x polls the pad once a frame and sends X and RT in
the same pass, in that order (`Controller/Engine/Key.cpp`). Its trigger engages
at 13% of travel, Peace's at 15% (`joy_threshold`). The IW4x fake shot script
below leaves two frames between X and the shot.

`cl_debugButtons 1` prints, for each X and RT press, the command it went out
in and the gap between them ("SAME command" means a real shot).

Wild scope (M300, aim held): a knife this long after the gun is back, from
16ms (the command aim is in; a knife before that is a real hip-fired one):

| after         | 0 ms  | 50 ms | 100 ms | 200 ms |
|---------------|-------|-------|--------|--------|
| knife         | ≤56   | ≤80   | ≤208   | ≤256   |
| frag          | ≤32   | ≤160  | ≤184   | ≤232   |
| Semtex cancel | ≤56   | ≤128  | ≤152   | ≤296   |

(With a snapshot every 50ms online the ping columns read ≤80, ≤152, ≤256;
≤104, ≤128, ≤232; ≤80, ≤152, ≤256.)

These are measured with a packet every frame (loopback and LAN) and MW2's
snapshot rate: your own host gets one every server frame, 50ms at the
shipped autoexec's `sv_fps 20`; every ping row is an internet client and gets
one every 100ms (`sv_onlineGame 1`). (The old autoexec's `sv_fps 125` sent
your own host a snapshot every 8ms frame.) Snapshots every 8ms
(`FAKERELOAD_SVFPS=125`) narrow the own-host fake reload to the clock's floor
alone: 100% let go up to 16ms early, none from 24ms; the 16ms floor keeps the
sure zone. Over the internet `cl_maxpackets`
(default 30) batches commands, which shifts the edges by a packet or so
(`FAKERELOAD_MAXPACKETS=30`). Every per-tap check still holds then; the
success-rate edges are swept over snapshot phase with a packet every frame
(your own host and LAN ignore `cl_maxpackets`), so `Windows` and
`FakeBulletWindows` are skipped there. The harness's own host sends every
frame whatever it is set to, as ioquake3's loopback does.
`FAKERELOAD_CLOCK=1` prints the clock frame by frame.

The game itself is held to this model by `dev/tests/run-realgame.sh`, which
plays lines in the built client on its own listen server
(`dev/tests/realgame_test.py`, `dev/tools/play_bind.py`). At 57 frames a
second the model's own-host fake bullet (`FAKERELOAD_BULLETS=1
FAKERELOAD_CLFRAME=17`) is 100, 100, 80, 46 and 12% with the trigger 17, 34,
51, 68 and 85ms after X; the real game, at ten places in the clock's drift,
gives 10, 10, 8, 5 and 1 of 10, and the public zoomload line 10 of 10. That
agreement is the snapshot rule's: until `SV_SnapshotDue` asked for a new
server frame, a listen server sent its own client a snapshot at every one of
its frames (three of one server frame at 57 a second). The client's clock,
which drifts at every snapshot it reads, then sat a frame nearer the newest
snapshot (49ms behind it as it was read, where MW2's interval and 16 are 65)
and the real game's fake bullet was a frame tighter than the model's: 10, 8,
5, 1 and 0 of 10. MW2 sends from its server's frame only (0x62727a ->
0x626d59 -> 0x4517b0).

### Online: why it feels easier (MW2's snapshot rate)

Even with the held frame, the own-host windows are this tight, as on an MW2
host: a sure fake bullet within 24ms of X, gone by about 80ms. The much easier
fake bullet most MW2 players remember is online play, and comes from two
things your own host does not have:

- **Ping.** The client learns of the reload a round trip later.
- **Half the snapshots.** MW2 replaces each client's `snaps` with one snapshot
  every 100ms when `onlinegame` is set (its default; IW4x's dedicated server
  sets it too), else 50ms (`SV_UserinfoChanged` 0x401950: parsed at
  0x401a21, overwritten at 0x401a8a-0x401aa1; `onlinegame` registered at
  0x404cfd; IW4x `Dedicated.cpp:67`). A loopback or LAN client gets a
  snapshot every server frame whatever that says (`SV_SendMessageToClient`
  0x48fe90, 0x48ff84-0x490033), so a host never sees this. Peace's server now
  does exactly that: `sv_onlineGame` (default 1) sets 100ms or 50ms
  (`SV_ClientSnapshotMsec`, stored by `SV_UserinfoChanged`), a loopback or LAN
  client gets every frame (`SV_SnapshotEveryFrame`; `sv_lanForceRate` 1, as
  shipped), and `snaps` has no say. Before, Peace honoured `snaps` (default
  20, 50ms) for every client. `replay_test.c` checks the rule
  (`TestSnapshotRate`), and the harness's ping rows are internet clients of it.

The fake bullet over every phase at 85 fps with `cl_maxpackets 30`
(`FAKERELOAD_BULLETS=1 FAKERELOAD_CLFRAME=12 FAKERELOAD_MAXPACKETS=30`;
`FAKERELOAD_ONLINEGAME=0` for 50ms):

| | 0 ms (your own host) | 50 ms ping | 100 ms ping |
|---|---|---|---|
| a snapshot every 100ms online (MW2; Peace now, `sv_onlineGame 1`) | 12–24: 100%, 36: 92%, 48: 68%, 60: 44%, 72: 20%, 84: 0% | to 72: 100%, 84: 95%, 108: 75%, 132: 51%, 156: 27%, 180: 6%, 204: 0% | to 120: 100%, 144: 90%, 180: 54%, 204: 30%, 228: 8%, 252: 0% |
| a snapshot every 50ms online (Peace before, `sv_onlineGame 0`) | the same | to 72: 100%, 84: 90%, 96: 72%, 108: 48%, 120: 24%, 144: 0% | to 108: 100%, 132: 90%, 156: 50%, 180: 10%, 192: 0% |

(The own-host column is the same in both rows: a loopback client gets every
snapshot and sends every frame, whatever `cl_maxpackets` says.) The fake
reload online needs X held across one of the 100ms snapshots: held 112ms it
is sure (and wide, above); a 64ms tap fakes 60–70% of the time and a 48ms one
about half, wherever it is let go. For real ping and the online rate against
your own server, connect through `127.0.0.1` or a LAN address rather than
`localhost` (the loopback ignores `cl_packetdelay`/`sv_packetdelay`), set
`sv_lanForceRate 0` so that address counts as an internet one, and set the
delays (cheats; the dev autoexec sets `sv_cheats 1`). Each delay is rounded up
to a frame of the side that sends, because the queue is emptied once a
`Com_Frame` (`NET_FlushPacketQueue`): a dedicated server's frame is the
server's 50ms, so any `sv_packetdelay` from 1 to 49 holds a snapshot 50ms, and
a client at 57 a second holds `cl_packetdelay 40` for 51.

Played that way in the built game (a dedicated server and a client over UDP on
one machine, in real time at 57 a second, `cl_maxpackets 30`): a snapshot
every 100ms and the clock 111 to 128ms behind each as it is read, 118 on
average, where the interval and 16 are 116; with `sv_onlineGame 0` a snapshot
every 50ms and the clock 65 to 82 behind (70). With those two delays, about
100ms in all, the fake bullet was 12, 9, 4, 2 and 0 of 12 with the trigger
119, 153, 187, 221 and 255ms after X, the presses spread over the snapshot
interval; the model's 100ms row at 17ms frames
(`FAKERELOAD_BULLETS=1 FAKERELOAD_CLFRAME=17 FAKERELOAD_MAXPACKETS=30`) gives
100, 79, 45, 11 and 0%. Real time is not repeatable to the millisecond, so
this is a measurement and not a test.

The ping the server shows for a client is measured as MW2's is (a message
stamped on the real clock as it is sent and by the first packet that
acknowledges it, and the middle one of those times; `SV_ClientPing`): in those
runs it read 8 or 9ms with no delay set (a message waits up to a client frame
for the client's next packet), 60 with `sv_packetdelay 25`, 61 with
`cl_packetdelay 40` and 111 with both, which is what each setting holds a
packet for. ioquake3's stamps, a message stamped again by every packet that
still named it and in the server frame's time, read 53, 101, 107 and about
160: half a 100ms snapshot interval too many. Your own host reads two of its
frames, 34 at 57 a second: its snapshot is read a frame after it was sent
("The clock and the host", above) and the server reads the packet that
acknowledges it a frame after that.

## The cost to ordinary play (as in MW2)

- On use/reload, the server decides the reload, so online every X reload starts
  about one round trip late on screen. `+reload` is instant but has no tricks.
- Nothing else waits for the server: fire, quick actions and slot changes are
  predicted as before, and a fire tap after a quick action is always real.

## Where Peace and MW2 still differ

- **The skree's picture** is MW2's as read from its code (the owner's
  choice): the old gun's drop cut in from its first frame at the rate of the
  whole drop. MW2's start of a drop (`StartWeaponAnim`) and its rate
  (`GetWeaponAnimRate`) were read, not watched in play. Peace keeps its own
  flowing picture for every other raise and drop (YY, the ladder, equipment's
  and the knife's returns, a swap from rest), though MW2 starts every drop
  from its clip's first frame the same way.

- **Whether a burstload's reload plays out** is read from MW2's viewmodel
  code (above), not watched in MW2. If MW2 in fact kept the reload when the
  correction finds the gun still in its last shot, its burstload on a host
  would be as easy as the "appears" rows, and Peace's picture, which goes
  back to a predicted shot, would be stricter than MW2's there. A cut-short
  one also differs in picture for a few frames: MW2 restarts its fire
  animation, Peace's rifle shows the tail of the shot.

- **The IW4x wild scope script** presses knife and X on the same frame while
  the gun is still coming back from equipment, with aim held. That knife is
  lost in Peace, as in MW2's code, so the script gives a zoomload and no knife;
  the order above (fake reload, then knife) gives the wild scope. Which order
  MW2 players use is still open; the pack also ships a modified client.
- **The IW4x fake shot script** (X for one frame at 57 fps, shot two frames
  later) puts the shot two or three frames (35–53ms) after X, depending on
  how its `wait`s fall. At 57 fps on your own host a shot two frames after X
  (34ms) is always a fake bullet and three frames after (51ms) 80% of the
  time (the table above); under ioquake3's clock it needed ping.
- **Aiming.** MW2's knife rule reads its ADS fraction, so its knife also waits
  for the scope to ease out; Peace has no gameplay ADS fraction and uses the
  aim state.
These are read from MW2's own executable (`iw4x.exe`; knife check 0x577670,
offhand check 0x579030, offhand init/end 0x578E00/0x577A10, knife end 0x578D80).

- **The knife's own timing** now agrees: as MW2's, it never drops the gun. It
  is out on the press, hits `BG_MELEE_DELAY` (meleeDelay, 79ms) in, and is over
  at `BG_MELEE_TIME` (meleeTime, 800ms), straight into the quick raise (MW2's
  MeleeInit, MeleeFire, MeleeEnd); a charge, a lunge further than 64, hits at
  100ms and is over at 1159ms (meleeChargeDelay, meleeChargeTime). It is drawn
  with its own knife and hand (a horizontal slash), not on the gun's model.
  With no drops left either side, its return times much like a Semtex
  cancel's, and the knife rows above sit close to that one's.
