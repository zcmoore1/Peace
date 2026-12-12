# Mapping for Peace

Peace maps are Quake 3 maps (IBSP 46) made with stock
[NetRadiant-custom](https://github.com/Garux/netradiant-custom) (NRC)
20260114 and its q3map2. This folder turns NRC into a Peace editor without
changing it, and checks maps the way Peace's own code uses them, with
Search and Destroy (S&D) first.

| Path | What it is |
|---|---|
| `tools/peacemap.py` | The one tool: gets the editor, starts it, compiles, checks, tests and installs maps. Python 3.8+, standard library only. |
| `peace-radiant.sh`, `PeaceRadiant.cmd` | Start Radiant as Peace's editor (Linux, Windows). |
| `radiant/` | The gamepack peacemap installs into NRC: game file, entity definitions, Build menu, mapping guide. See `radiant/README.md`. |
| `check/` | `mapcheck`: runs Peace's real collision and movement code on a compiled map. |
| `src/` | Map sources. **Your maps go here.** |
| `scripts/`, `levelshots/` | Each map's `.arena` (menu entry) and menu picture. |
| `tools/mapgen.py`, `tools/make_levelshot.py` | Generate the bundled maps and their pictures. |
| `tools/make_textures.py` | Generates the tool and dev textures in `assets/baseq3`. |

Everything here is original Peace work, and nothing retail may be added.
Making, compiling, checking, testing on a dedicated server and installing
maps needs nothing retail. Only testing in the game's client does, for now
(setup step 3).

## Linux setup (once)

You need Python 3.8 or later (`python3`), a desktop session, `cc` (gcc or
clang, for the map checker) and glibc 2.38 or later: Ubuntu 24.04, Debian 13,
Fedora 39, current Arch or newer (`ldd --version` shows yours). Upstream's
editor binaries need that glibc. On an older system, use an Ubuntu 24.04
distrobox or toolbox. Run everything from the repo's top folder.

1. **Get the editor.**

       python3 mapping/tools/peacemap.py editor

   This downloads upstream's `netradiant-custom-20260114-linux-x86_64.7z`
   from GitHub and checks its SHA-256. It then unpacks the AppImage inside
   into `mapping/.nrc/`, which needs no FUSE and no 7-Zip, checks that q3map2
   runs, and records the folder. If the release cannot be used,
   `editor --build` builds the same tag from source; it needs gcc 14 and
   prints the packages it is missing.

2. **Build Peace** (the game the tests start):

       sudo apt install cmake libsdl2-dev
       cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_GAME_QVMS=OFF
       cmake --build build -j4

   The game folder is `build/Release`: `ioquake3`, `ioq3ded`, and `baseq3/`
   with the native game modules (`qagame.so`, `cgame.so`, `ui.so`, which the
   tests load) and the Peace assets the `peace_assets` target copies there on
   every build. peacemap finds it there, or under `out/build/*`, `build-*` or
   `cmake-build-*`: the newest build that has the binary and modules a test
   needs. To use another folder:

       python3 mapping/tools/peacemap.py config --game /path/to/folder

3. **Client testing only:** Peace does not ship a player model, fonts or menu
   art yet, so the game's client stops on a Peace-only folder. Put your own
   Quake 3 `pak0.pk3` in `build/Release/baseq3`, as on Windows. Never put it
   in `assets/baseq3` or `mapping/`. Without it, only `test --dedicated`
   works.

4. `python3 mapping/tools/peacemap.py config` shows what was found: the
   editor, q3map2, the game folder, the homepath and the stage.

5. **Start the editor:**

       sh mapping/peace-radiant.sh [mapping/src/yourmap.map]

## Why the editor sees a stage, not your game folder

Your game folders hold retail `pak0.pk3`. If Radiant or q3map2 could see it,
retail textures and models would slip into Peace maps. So both read
`mapping/.stage/`, a mirror of `assets/baseq3` that never holds a `.pk3`.
`radiant`, `compile`, `ci` and `stage` refresh it. Peace's game file also
hides any `pak?.pk3` and adds no home folder.

The stage's `baseq3/maps` is a link to `mapping/src`. Radiant's
File > Save, Open and unnamed autosave start there, so a new map lands in
`mapping/src`. peacemap deletes only stage files it copied itself.

## Making an S&D map

Start from the starter: open `mapping/src/peace_sd_starter.map` and choose
File > Save as `mapping/src/<yourmap>.map`. Do not edit the starter in place:
`mapgen.py` generates it, and CI fails once it differs. Then add
`mapping/scripts/<yourmap>.arena`:

    {
        map         "yourmap"
        longname    "Your Map"
        type        "snd team ffa"
    }

`type` lists the menu modes: `snd` is S&D, `team` is Team Deathmatch, `ffa`
is Free For All. The checks cover exactly the modes listed.

Entities (each one's keys and rules are in Radiant's entity inspector, and
the numbers in Help > Peace mapping guide):

- **Bomb sites:** two `peace_bombsite`, `site` 0 (A) and 1 (B). Set the
  origin 24 to 48 units above the floor it marks, in the open, on the
  defenders' half. `radius` is 32 to 160 (default 72).
- **Starts:** `team_CTF_redplayer` for the attackers and
  `team_CTF_blueplayer` for the defenders, at least 4 each and at least as
  many as players. Set each box on the floor, origins at least 32 apart (red
  and blue starts count against each other too).
- **Other modes:** if `type` lists `team` or `ffa`, add a few
  `info_player_deathmatch`. Add one `info_player_intermission`, where
  spectators start.
- **Per mode:** an entity's `gametype` key keeps it only in the modes it
  names. Use the game's words: `snd`, `team`, `ffa`. `sd` or `tdm` there
  match nothing, so the game removes the entity everywhere.
- **Ladders:** put `peace_dev/ladder` on the one climbed face, or put
  `common/ladderclip` on the climbed face of a clip brush (its other faces
  `common/clip`). To have the checker climb it, place an `info_null` with
  `targetname` `check_ladder1` (any name starting `check_ladder`) just above
  the floor in front of it, with `angle` facing the ladder.
- **Timing markers:** an `info_null` with `targetname` `timing_<label>`
  (`timing_mid`, `timing_window`, ...) resting on the floor or just above it
  adds a row for that place to the S&D timings (below); give each its own
  label. The game removes `info_null`, so markers cost nothing in play.
- **Perch markers:** an `info_null` with `targetname` `perch_<label>`
  standing on a cover top, a ledge or a roof a jump is meant to reach tells
  the S&D audit (below) the perch on that floor is intended: it is listed, not
  warned about. It marks that floor only, not the crate beside it.
- **Watch markers:** an `info_null` with `targetname` `watch_<label>` on the
  floor of a head-glitch watch the S&D audit (below) finds (one of its spots,
  or a spot next to one on the same floor) tells it the watch is intended: it
  is listed, not warned about.
- **Guns:** `weapon_m16`, `weapon_g19` and `weapon_m40a3` have Peace art.
  Rest the editor box on the floor (origin 16 above it). The game's own box
  is one unit smaller each way, and a gun whose game box touches a brush
  when the map starts is removed; the editor box keeps that one-unit gap.
  There are no ammo boxes: they would overfill Peace's magazines.

Textures: `common/` holds the tool shaders (caulk, clip, weapclip, nodraw,
trigger, hint/skip, origin, areaportal, nodrop, ladderclip); the guide's
table says what each does. Radiant draws hint and clip brushes see-through
in its camera view; View > Filter > Hints (Ctrl+H) and Clips (Alt+7) hide
them. `peace_dev/` holds placeholder materials: floor,
wall, ceiling, crate, trim, ladder, site_a, site_b, brick, concrete, metal,
clay, and sky. `peace_dev/sky` seals the map and lights it with a sun. All of
them are drawn by `tools/make_textures.py` (`--check` verifies them).

## The Build menu

| Entry | Does |
|---|---|
| compile BSP only / quick / final | q3map2 on the stage. BSP only is fast and finds leaks. Final is full vis and light. The `.bsp` lands beside the `.map`. |
| check (the game types its .arena lists) | lint + rules + physics, below. |
| check for Search and Destroy / every game type | The same, for those modes. |
| S&D timings | How long each side takes to each site, the other side's starts and every timing marker, running and sprinting, and a picture. See below. |
| S&D audit | Sight lines between the sides, the starts and the sites, head-glitch watches and power positions, and the jumps that reach floor the timings do not: perches, shortcuts and escapes; with a picture. See below. |
| test in S&D / FFA / TDM | Copies the map into the engine's data folder (Linux `~/.local/share/Quake3/baseq3/maps`), starts Peace on it, and reports when you quit the game. |
| dedicated server S&D load check | Loads the map on `ioq3ded` in S&D with two training dummies for 15 s and reads the log (spawn errors, freed items, invalid sites). Needs no display or player model. |
| quick compile, check, test S&D | All three in turn, stopping at the first failure. |

Output appears in Radiant's console. A failure ends on a red line and stops
the rest of the entry. Findings about an entity also open the Q3Map debug
window: click one to select that entity. The audit's findings at a place (a
perch, a shortcut or an escape where it lands, a line between the start areas
or the sites, the spot watching a plant zone from afar, a head-glitch
watcher) are listed there too: click one to mark the place in the 2D views.

## What check verifies, and how to read it

- **lint**: every shader, image, model, sound and music file the map names
  must exist in `assets/baseq3`, with the same case. That covers brush
  faces, patches, keys, the shaders inside `misc_model` models, the images
  inside Peace's shader scripts, and the compiled BSP's own shaders. Any
  retail name is an error.
- **rules**: what the game code does with the entities. Examples: the sites'
  keys and count, starts per team, spawns each mode needs, keys that remove
  an entity, `target`s that name nothing, and the `.arena`.
- **physics**: the compiled map must not leak. q3map2 still writes a
  `.bsp` after a leak, with no vis and broken light, so check reads the
  BSP itself for one. Then `mapcheck` runs Peace's collision and Pmove on
  it, and checks that:
  - spawns are clear and stand on the floor;
  - items do not start in solid;
  - each site has a floor and can be planted (a standing spot in its radius
    that can see it) and defused;
  - ladder markers attach and climb;
  - with the movement graph (the S&D timings' graph, below): every site can
    be reached from the attackers' starts and from the defenders' starts,
    and every start reaches every site its side reaches (ERROR otherwise);
    in FFA and TDM every `info_player_deathmatch` reaches every other one
    and can be reached from them (a one-way drop is fine only with a way
    back); floor that players can drop or jump into but never leave is a
    WARN, with where it is.

A line reads:

    ERROR entity 15 peace_bombsite (384 256 232): [sd] what is wrong - how to fix it

The number is Radiant's (the order in the `.map`, worldspawn 0; Misc > Find
brush selects it). `[..]` names the modes the line applies to. ERROR fails
the check; WARN does not. If the `.map` was saved after its last compile,
check compiles a geometry-only copy in a temporary folder, so it always
checks the map as it is, and your `.bsp` is left alone. When physics cannot
run (no C compiler, the map does not compile), the result is INCOMPLETE,
exit 1, never PASS.

## S&D timings

    python3 mapping/tools/peacemap.py timings mapping/src/yourmap.map [--gametype sd] [--image FILE.png] [--json FILE.json]

(Build menu: **Peace: S&D timings**.) mapcheck lays a grid of 32 units over
the floor: one spot per floor height in each cell, found every 8 units, so
it sees any gap of 38 units or more (the player is 30 wide). It joins two
neighbouring spots where Peace's real `Pmove` gets from one to the other:
the player put on the first spot already running at 190 (`g_speed`), forward
held and the view turned at the second every command. Stairs, slopes, steps,
drops (one-way), ledges up to the jump height (one jump press) and ladders
(forward climbs, back climbs down) all come out of that. Where a spot's
floor ends in a drop, a pit or a wall, spots up to 160 units off that way
(from the jump height above to 64 below) are tried too, running off the
edge or jumping on the last command on the floor: gaps a running jump
clears. Such a move counts only if it also works from a standing start at
the spot, so it works whichever way a player comes. An edge's time includes
what arriving below full speed costs (a step up, a hard landing, MW2's
landing slowdown after a jump), measured with the same `Pmove`; a move that
lands past its target ends where it crossed the target's line in the air,
so the times along a path add up to what running it costs. Dijkstra over
those times gives each side's earliest arrival everywhere.

Each route is then run again as one continuous `Pmove` run from a standing
start, by a controller that steers along the path (cutting across where the
way is clear and the floor is there, sliding along a wall it is pressed
against, jumping where the path jumps, going on from where it lands when a
fall takes it off the path): once running, once sprinting the way a player
sprints in MW2 (a press starts it, a fresh press would end it; it runs out
after 4 s and is pressed again as soon as more than 1 s of the meter is
back). For peace_sd_starter:

    attackers -> A                 run  7.9 s  sprint  5.7 s   (fastest start entity 7, slowest entity 6: run 9.2 s, sprint 6.7 s)
    defenders -> A                 run  1.8 s  sprint  1.3 s   (fastest start entity 11, slowest entity 18: run 4.8 s, sprint 3.2 s)
    A: defenders lead by 6.1 s; the attackers' route meets the defenders at (-468 -20 0), 5.1 s in (the defenders there by 5.0 s)

- The first column is the fastest start's route; in brackets the slowest
  start's. Entity numbers are Radiant's.
- *lead* is the difference of the two sides' running times to the site.
- *meets* is the contact point: the first spot on the attackers' route that
  the defenders reach no later than the attackers do, and both times.
- The same rows follow for the other site, each side's way to the other
  side's starts and every `timing_<label>` marker, then the rotations: from
  one site's plant spot into the other's plant zone (the same for both
  sides: the movement is).
- A time marked `~ ... *` is the graph's: the replay did not get there, and
  a note after the table says where it stopped.

The picture, `<map>_timings.png` beside the BSP (for a BSP in
`assets/baseq3/maps`, in `mapping/src`; gitignored), is the map from above,
north up: red floor the attackers reach first, blue the defenders, the
deeper the bigger the lead (full colour at 5 s); yellow where both arrive
together; grey floor nobody reaches (wall and crate tops); dark where there
is no floor at all. The lines are the fastest routes to the sites, the x
marks the contact points, squares the starts, circles the sites with their
radius, diamonds the markers. `--json` keeps the whole graph: every spot
with each side's arrival time, every edge with its time and kind (walk,
drop, jump, ladder), and every route with its waypoints and replay times.

FFA and TDM have no sides: `--gametype ffa` reports the time from the
nearest spawn to each marker, and the picture shades the floor by it.

Limits: the times are for a class speed of 1.0 (SMG, pistol and sniper
classes); a rifle or shotgun class (0.95) takes about 5% longer on the
ground. The graph has no crouch-only or prone-only passages, no water, no
moving brushes and no other players. Every jump is tried at run speed and
8 ms commands: a sprint jump goes farther (about 300 units off a 160-high
roof onto a lower roof, a lower floor or a ledge up to jump height 150 to
250 units across), a 3 ms command jumps higher (46 units against 41), and
air-strafing (the view held off the way the player flies, which gains speed
in the air) carries a jump 20 to 30 units farther again, so the graph has
none of them. The S&D audit (below) tries them, and reports what they
reach. A one-way pocket smaller than 3 spots is not reported. A 4096 x 4096 map of rooms takes about 15 s; the bundled maps
0.3 s (box2guns) to about 9 s (peace_sd_kilnyard) on 4 cores.

Like physics, timings on a `.bsp` reports a stale or leaked BSP as an ERROR;
timings on a `.map` saved since its last compile times a geometry-only
compile of it made in a temporary folder, as check does.

## S&D audit

    python3 mapping/tools/peacemap.py audit mapping/src/yourmap.map [--gametype sd] [--image FILE.png] [--json FILE.json]

(Build menu: **Peace: S&D audit**.) What a reviewer finds by walking the
map, from the timings' graph and the real `Pmove`: who sees whom, and where a
jump takes a player that the graph does not go. ERROR fails the audit (exit
1); WARN does not. On a `.map` it always audits a compile of the geometry
with full vis made in a temporary folder (the sight lines need the PVS a full
vis makes; your `.bsp` is left alone); on a `.bsp`, a stale or leaked one is
an ERROR, as in check, and one with no vis is traced pair by pair (minutes on
a big map). peace_sd_kilnyard takes about 14 s, 3.5 s of it the watches;
the jump search grows with the unreached floor a jump can get to (up to a
minute on a big map with many low cover tops).

**Sight.** A line is clear when a bullet passes it (`MASK_SHOT`: brushes and
bodies; `common/clip` lets it through, so a player-clip brush screens
nothing; `common/weapclip` stops it). It is traced from the eye that looks
(a patch stops a bullet from its front only), and a line that is clear only
through a seam (the shared edge of two brushes that touch, which a point
trace slips through) does not count: it must stay clear moved half a unit to
one side and half a unit up or down. A spot sees another when its standing
eye (60 above the floor), crouched eye (40) or prone eye (11) sees any point
of the other's body, the box a bullet hits (30 wide, 70 tall standing,
reaching 10 above the eye): its top (69, a unit inside), eye (60), chest
(47.5), waist (35) and knee (17.5), and its edges as that eye sees them (the
box's vertical edges farthest left and right, its corners when seen along a
diagonal) at the top, the chest and the knee. A planter is crouched: a box
50 tall, at 49, 40, 32.5, 25 and 12.5. So cover screens a standing player
only from 70 up and a crouched one from 50 up. A prone body (longer than the
box) is not a target. Pairs whose clusters (every cluster the body's box
touches) the PVS keeps apart are not traced. Every grid spot counts for
first contact; the pair work samples every other spot (a 64-unit grid), so a
line through a slit narrower than that can be missed. The lines:

- **first contact**: the earliest moment a spot the attackers can have
  reached sees a spot the defenders can have, running and sprinting (the
  meter as the timings' replays use it: full at the start, pressed again as
  soon as more than 1 s is back), with both spots.
- **start areas**: an ERROR for every attackers' start and defenders' start
  whose players see each other the moment they spawn (S&D spawns both sides
  at once and every round after the first starts live, with no countdown);
  a WARN when floor either side reaches within 1.5 s of its starts sees the
  other's, with the earliest line; how many lines within 3 s.
- **site to site**: a WARN when a player in one plant zone sees one in the
  other: a defender holds both sites from one spot.
- **plant zones**: for each site, the crouched planter's spots (every 16
  units in the radius) seen from each side's start area, from every timing
  marker's neighbourhood and from the other site's zone, and the longest
  lines into it with the markers nearest their ends. A WARN when floor 1200
  or more from the site sees 25% or more of its plant spots (the plant held
  from far off).
- **cross-front lines**: lines 1400 or longer between floor the attackers
  reach first and floor the defenders do: how many, and the longest with
  the markers nearest their ends.

**Watches.** The routes are each start's best way through the graph to
each plant zone and both rotations (from one site's plant spot into the
other's zone), every spot of each a point; a point's times are its side's
earliest arrival there, running and sprinting (on a rotation, the side's
arrival at the site it leaves, then the path). A spot watches a point when
its standing or crouched eye sees any point of a runner there, 190 (a
second's run) to under 1400 away, with its side there sooner by a stop from a
run (measured with the real `Pmove`, 320 ms), the slowest raise out of a
sprint (350 ms) and the slowest aim-in (the M300's 400 ms), 1070 ms in all,
running and sprinting both: he is set and aimed before they come.

- **head-glitch watch** (WARN): standing or crouched, he sees the runners
  below their eye while their eyes see only his head (his top, its edges or
  his eye, and something of it: a runner who sees nothing has his own eye
  behind a corner his body sticks out past), over cover or through a gap;
  on 50% or more of the points (and at least 2) of a second of one route,
  running; and out of their way: they get to his spot 1.5 s or more after
  they get to that route's end, running and sprinting (a site's own cover
  shows the head only too, but the runners come to it). Such spots joined on
  one floor are one area: one finding an area and destination, with its best
  spot, the stretch, what each side sees of the other and how long the
  runners take to get round to it. Screen the line (a wall, or
  `common/weapclip`; `common/clip` lets bullets through), raise the cover to
  his eye or lower it to show his chest, or put a `watch_<label>` marker on
  the area's floor, which lists it as intended.
- **power position** (listed): for each side and each destination of the
  other side's, the spot whose watched points add up to the most of himself
  hidden from the runners' standing eye (the share of his top, eye, chest,
  waist and knee they do not see), standing or crouched, whichever hides
  more at each point.

The spawn sight line is an audit ERROR, not a check one: check fails a map
the game cannot play, and a spawn line is a design fault (the starter has
some, below). An S&D audit with nothing to look at fails too: a side with no
start on the graph's floor, or no bomb site, is an ERROR (one site is a
WARN: nothing is site to site).

**Jumps.** From the reached floor (spots a side gets to), wherever its floor
ends near unreached floor or lower floor, or a rise is in front of it (or
across a gap from an edge), mapcheck runs real jumps: at 3, 4, 7, 8, 11, 16
and 33 ms commands (the command length that jumps highest and the one that
jumps farthest are measured first and added when they are not among them;
3 ms rises 46.4, 8 ms 41.3), running and sprinting (the meter full), the
jump pressed on the last command on the floor (or the first against the
face) or 1 to 4 commands before, and running off the edge with no jump; for
the press at the edge and the run off, held straight in the air, steered at
the target, or air-strafed (the view held 55 degrees left or right of the
way it flies: Peace's air accelerate gains speed that way, as a strafe jump
does); and a standing jump. A run that comes down is held back until it
stands, and classified (where the grid has no spot for the floor it stands
on, a stair's step too shallow for a box or a strip as wide as one, the real
`Pmove` walks it out to find whose floor it is):

- **escape** (ERROR): it stands out of the play space (unreached floor the
  sides' floor is level with, in the open: past a low outer wall), on top of
  the sky, or in sight of the outside over the outer wall.
- **perch** (WARN): it stands on floor no side reaches (a cover top, a
  parapet, a roof). One on the floor a `perch_<label>` marker stands on is
  listed as intended instead (where the grid has no spot for either, a marker
  within 128 units of the landing and 96 in height).
- **shortcut** (WARN): it stands on reached floor 1.5 s or more sooner than
  the graph's own best way there from the take-off.

Findings are grouped by the floor they land on (a shortcut also by where it
leaves): each line gives one landing and its take-off, the way the jump was
made at the command length of that example, the other command lengths it
was found at and the ones none of its runs landed at, and how many runs
landed there. A perch found only at 3 ms needs `com_maxfps 333`; it is still
a perch. The search samples the ways to jump: a "not at" is where its runs
did not land, not a proof that no jump does. It jumps only from reached
floor: a perch reached only from another perch is not found, and neither is
a jump that needs a run-up longer than the floor before its edge allows or a
turn in the air other than toward the target or a strafe.

The report, peace_sd_kilnyard:

    first contact running   11.9 s: the attackers at (-84 -28 144) by 11.9 s and the defenders at (-148 908 128) by 11.7 s, 938 apart
    start areas: no start sees the other side's; 0 lines between floor each side reaches within 1.5 s of its starts (of 92496 pairs); 0 within 3.0 s
    site B plant zone: 54 crouched plant spots; seen from the attackers' start area 0, the defenders' 0, the other site's zone 0; from the markers: timing_b_dock 54, timing_b_link 4, timing_b_main 52
    head-glitch watches (WARN): none
    power positions: each side's spot that watches the most of the other side's points of one destination while showing them the least of himself (the share of his top to knee their standing eye sees)
        the defenders over the attackers' route to B: (1228 780 0), 17 of its 220 points, showing 28% (8 standing, 9 crouched)
        the defenders over the attackers' rotation from A to B: (44 940 128), 59 of its 91 points, showing 38% (35 standing, 24 crouched)
    perches (WARN): none

The picture, `<map>_audit.png` beside the BSP (gitignored), is the map from
above, north up: the floor pale red where the attackers arrive first, pale
blue the defenders (in FFA and TDM pale green where players go), grey where
nobody does, dark where there is none; the first contact (yellow running,
orange sprinting), spawn lines (red), start area lines (magenta), site to
site (cyan), the longest lines into each plant zone (white) and across the
front (purple), a green x with its site's letter and a line to the site where
a plant zone is watched from afar, each head-glitch watch's area in brown
(grey an intended one) with lines from its best spot to both ends of the
stretch it watches, each power position as a diamond in its side's colour
labelled with what it watches (A, B, A>B, B>A), and every finding as a line
from its take-off to a dot where it lands (orange perch, grey an intended
one, blue shortcut, a red x escape); the starts, sites and markers, and a
legend that says so.

`--json FILE` keeps every number, line and finding, the same bytes for the
same map (the seconds are only on mapcheck's own output line). Heights in it
are the feet's (the floor's), except `nodes`, which hold the standing
origin as the timings' file does (`player_mins_z` above the feet), and
`markers`, `sites` and `starts`, which hold the entities' own origins; a
marker's `label` drops the `timing_` its key in `from_markers` keeps. Every
listed line has `a` and `b`, its `len`, and `a_ms` and `b_ms`: the
attackers' and the defenders' running time to that end (`[attackers,
defenders]`, -1 for none); in `start_areas` and `cross_front` `a` is the
attackers' end, in a plant zone's `longest` `a` is the viewer and `b` the
planter. `points` gives the eyes and body points, `limits` the thresholds,
`cost` the counts of pairs, traces, runs and `Pmove` commands. In S&D,
`watches` gives its thresholds (`lead_ms` and its parts, `near`, `far`, the
stretch's `stretch_ms`, `stretch_share` and `stretch_min`, `way_round_ms`)
and counts; `routes`, for each side and destination (`A`, `B`, `A>B`,
`B>A`), its routes and points, the spots that watch them with a head glitch
and those that would but stand in their way (`candidate_spots`, and the
latest of them after the route's end); `head_glitch`, every area (`team`
the watcher's side, `at` its best spot and `stance`, `spot_list`, the
stretch's `first` and `last` with `watched` of its `points`, `lead_ms`, both
sides' times, `dist`, `way_round_ms`, what each sees of the other, and the
`marker` that makes it intended, or null); and `power`, each power position
with its `score` (the sum of the hidden shares), `watched` of its `of`
points and `hidden_share`.

## In the menu, and into the game

A map shows in Start Server when `scripts/<map>.arena` names its modes. A
picture, `levelshots/<map>.tga` (or `.jpg`), is optional. Once a map is
finished:

    python3 mapping/tools/peacemap.py compile mapping/src/yourmap.map --final
    python3 mapping/tools/peacemap.py install mapping/src/yourmap.map

`install` refuses a `.bsp` that is older than its `.map`, leaks, or has no
vis or light (a `--bsp-only` compile, or one that stopped). It then runs
check for the arena's modes and refuses a failing map. Otherwise it copies
the `.bsp`, `.arena` and levelshot into
`assets/baseq3/{maps,scripts,levelshots}`. Commit them; the next game build
copies them into the game folder. `test` leaves its copy in the engine's
data folder, which wins over the game folder's; delete it when done
(`install` says where).

## Command line

    python3 mapping/tools/peacemap.py COMMAND ...     (python on Windows)

| Command | |
|---|---|
| `config [--nrc DIR] [--game DIR] [--homepath DIR]` | Show or set the settings (`mapping/peacemap.local.json`; `""` clears one). The homepath may be a folder the game has not made yet. The environment variables `PEACE_NRC`, `PEACE_GAME`, `PEACE_HOMEPATH` and `Q3MAP2` win over it. |
| `editor [--build] [--force] [--dir DIR]` | Get NRC 20260114. |
| `radiant [MAP]` | Install the gamepack and start Radiant (what `peace-radiant.sh` runs). |
| `stage` | Refresh the stage. |
| `compile MAP [--bsp-only \| --quick \| --final]` | Compile. |
| `lint`, `rules`, `physics`, `check MAP\|BSP [--gametype arena\|sd\|ffa\|tdm\|all]` | Run the checks. `arena`, the default, means the modes the `.arena` lists, or S&D when there is none. |
| `timings MAP\|BSP [--gametype arena\|sd\|ffa\|tdm] [--image FILE.png] [--json FILE.json] [--grid N]` | The S&D timings table and picture (above). `--grid` is the graph's cell, 16 to 64 (default 32). |
| `audit MAP\|BSP [--gametype arena\|sd\|ffa\|tdm] [--image FILE.png] [--json FILE.json] [--grid N]` | The S&D audit and its picture (above). In FFA and TDM only the jumps. |
| `test MAP\|BSP [--gametype sd\|ffa\|tdm] [--dedicated] [--seconds N]` | Start the game on the map. |
| `playtest MAP [--gametype ..] [--dedicated]` | compile `--quick`, check, test. What the test needs (game build, display, player model) is checked first. |
| `install MAP\|BSP [--into DIR]` | Check, then copy into `assets/baseq3`. |
| `ci` | Compile and check every `mapping/src/*.map` (autosaves skipped) for its arena's modes; a map without an `.arena` fails. |

`python3 mapping/tools/peacemap.py -h` prints the full help. Exit status:
0 ok, 1 problems found, 2 a usage or setup problem (the message says what
to do).

## The bundled maps

`mapping/src` holds four maps, all written by `tools/mapgen.py`.
`tools/make_levelshot.py` draws their pictures. Run both with `--check` to
verify them, or without it to regenerate. mapgen validates every map against
the game's sizes and refuses to write any with problems. It also refuses to
overwrite a map edited in Radiant, unless you pass `--force`.

- `peace_sd_starter`: the S&D starter. Attackers start in the south and
  defenders in the north. It has sites A (open yard) and B (roofed), a
  three-lane middle wall, and a tower with a checked ladder. The audit
  fails it, to show what it finds: every attackers' start (entities 3 to
  10) sees a defenders' start, ten pairs in all, crossing in the middle lane
  and passing the tower's corners and the 64-high crates (ERROR); the start
  areas see each other; both plant zones are watched from afar, from the
  attackers' starts, over the 48-high walls in front of the sites (a
  crouched planter's box is 50 tall); a jump off the tower's roof lands
  on three 64-high crates beside it (two toward A, one toward B); and a
  defender at (396 972), by the defenders' starts, watches the attackers'
  way to B up the east lane, 965 away, while they see only the top of his
  head (a head-glitch watch). In your
  copy, the tower 64 units wider each way (x -192 to 192) closes every spawn
  line; the warnings need more work.
- `peace_sd_kilnyard` ("Kilnyard"): a full-size S&D map (4064 square) in
  brick, concrete, metal and clay. Three lanes: the west lane to site A, a
  roofed drying shed with a window onto its pad; mid through two dog-leg
  tunnels or over the kiln's roof to a plaza with links to both sites; the
  east lane to site B, an open loading dock. Timed with `peacemap timings`
  (sprinting, from the fastest start): attackers reach A in 15.4 s and B in
  15.3 s, defenders 5.9 s sooner at each; the defenders rotate between the
  sites in 12 s. No start sees another, and the audit finds nothing: first
  contact 11.9 s running and 8.8 s sprinting, kiln roof against office
  roof; no perch, shortcut or escape. It also plays FFA and TDM. Two hint
  brushes cover the whole map above z 160 and z 320 (they keep vis from
  seeing over the roofs): hide them in Radiant with View > Filter > Hints
  (Ctrl+H). Player-clip brushes keep jumps off the docks and the kiln roof
  from landing on cover or on the office roof, and fill the drying window.
- `dm_outpost`: a small FFA/TDM arena with Peace guns.
- `box2guns`: the minimal weapon-test room, with a rocket launcher and a
  railgun. Its two lint warnings are expected: those guns' models are retail
  and appear only where `pak0.pk3` is.

The shipped `assets/baseq3/maps/peace_sd.bsp` and `peace_ladder.bsp` are
written straight to BSP by `dev/tools/build_*_map.py`; check works on them
too.

## The checker

peacemap builds `mapcheck` into `out/build/mapcheck/` the first time
physics runs, and again when its sources change. To build or run it
yourself:

    sh mapping/check/run-mapcheck.sh [--gametype sd] [--map FILE.map] FILE.bsp
    sh mapping/check/run-mapcheck.sh --timings OUT.json --gametype sd [--map FILE.map] FILE.bsp
    sh mapping/check/run-mapcheck.sh --audit OUT.json --gametype sd [--map FILE.map] FILE.bsp

Pass `--map` with the source `.map` to get Radiant's entity numbers. The
movement graph is `check/navgraph.c` and the audit `check/audit.c`, which
`mapcheck.c` includes; the
checker is built with optimisation (`-O2`, `/O2`) because the graph runs the
real `Pmove` millions of times. `MAPCHECK_NAV_DEBUG=1` prints every command
of every route's replay; `MAPCHECK_WATCH_DEBUG=1` prints every spot that
would be a head-glitch watch but stands in the runners' way.
q3map2 leaves lights, func_groups and misc_models out of the BSP, so BSP
numbers run lower.

## CI

`.github/workflows/maps.yml` runs on pushes to `dev` and
`claude/quake3-mod-maps-*` that touch the map tools, the assets or the game
and server code, on pull requests, and by hand. It runs:

- the four generators' `--check`;
- q3map2 built from NRC 20260114 (cached);
- `peacemap.py ci`;
- `peacemap.py timings` on `peace_sd_starter` and `peace_sd_kilnyard`, every
  route replayed to its end;
- `peacemap.py audit` on `peace_sd_kilnyard`, which must give
  `audit: PASS (0 warnings)` (not on the starter: its spawn lines, above);
- the dedicated S&D load check of both, which must give
  `test: PASS (0 warnings)`.

To run the same locally:

    python3 mapping/tools/make_textures.py --check
    python3 mapping/radiant/make_entities.py --check
    python3 mapping/tools/mapgen.py --check
    python3 mapping/tools/make_levelshot.py --check
    python3 mapping/tools/peacemap.py ci
    python3 mapping/tools/peacemap.py timings mapping/src/peace_sd_starter.map --gametype sd
    python3 mapping/tools/peacemap.py test mapping/src/peace_sd_starter.map --gametype sd --dedicated
    python3 mapping/tools/peacemap.py timings mapping/src/peace_sd_kilnyard.map --gametype sd
    python3 mapping/tools/peacemap.py audit mapping/src/peace_sd_kilnyard.map --gametype sd
    python3 mapping/tools/peacemap.py test mapping/src/peace_sd_kilnyard.map --gametype sd --dedicated

`ci` leaves the compiled `.bsp` files in `mapping/src` (gitignored).

## Windows (not yet tested)

The Windows paths are written but have not been run.

- `python mapping\tools\peacemap.py editor` downloads and unzips upstream's
  `netradiant-custom-20260114-windows-x86_64.zip`. Alternatively, unzip it
  yourself and run `python mapping\tools\peacemap.py config --nrc <folder>`.
- `mapping\PeaceRadiant.cmd [map]` starts the editor. The game folder
  defaults to `out\build\x64-Debug\Debug`.
- The checker is built with `mapping\check\run-mapcheck.cmd`, from the x64
  Native Tools Command Prompt for VS. peacemap also looks for Visual Studio
  with vswhere.
- The stage's `maps` link is a directory junction. If it cannot be made, the
  Save dialog starts in the stage: save in `mapping\src` yourself.

## Open-sourcing later

The Peace map tools, gamepack, textures and maps here are original and
GPL-2.0 like the engine; keep it that way, and never add retail Quake 3 files
or the stock Q3 gamepack's `entities.ent`. NetRadiant-custom is GPL as well:
do not redistribute its binaries without their source. Point people at
upstream's releases instead (as `peacemap.py editor` does).
