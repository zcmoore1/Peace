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
| test in S&D / FFA / TDM | Copies the map into the engine's data folder (Linux `~/.local/share/Quake3/baseq3/maps`), starts Peace on it, and reports when you quit the game. |
| dedicated server S&D load check | Loads the map on `ioq3ded` in S&D with two training dummies for 15 s and reads the log (spawn errors, freed items, invalid sites). Needs no display or player model. |
| quick compile, check, test S&D | All three in turn, stopping at the first failure. |

Output appears in Radiant's console. A failure ends on a red line and stops
the rest of the entry. Findings about an entity also open the Q3Map debug
window: click one to select that entity.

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
moving brushes and no other players. Every jump is tried at run speed: a
sprint jump goes farther (about 300 units off a 160-high roof onto a lower
roof, a lower floor or a ledge up to jump height 150 to 250 units across),
so the graph does not have it. Check roof edges near lower roofs, and cover
near raised floor, by hand, and keep players off what they should not
reach with `common/clip`. A one-way pocket smaller than 3 spots is not
reported. A 4096 x 4096 map of rooms takes about 15 s; the bundled maps
0.3 s (box2guns) to about 9 s (peace_sd_kilnyard) on 4 cores.

Like physics, timings on a `.bsp` reports a stale or leaked BSP as an ERROR;
timings on a `.map` saved since its last compile times a geometry-only
compile of it made in a temporary folder, as check does.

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
  three-lane middle wall, and a tower with a checked ladder.
- `peace_sd_kilnyard` ("Kilnyard"): a full-size S&D map (4064 square) in
  brick, concrete, metal and clay. Three lanes: the west lane to site A, a
  roofed drying shed with a window onto its pad; mid through two dog-leg
  tunnels or over the kiln's roof to a plaza with links to both sites; the
  east lane to site B, an open loading dock. Timed with `peacemap timings`
  (sprinting, from the fastest start): attackers reach A in 15.4 s and B in
  15.3 s, defenders 5.9 s sooner at each; the defenders rotate between the
  sites in 12 s. No start sees another. It also plays FFA and TDM. Two hint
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

Pass `--map` with the source `.map` to get Radiant's entity numbers. The
movement graph is `check/navgraph.c`, which `mapcheck.c` includes; the
checker is built with optimisation (`-O2`, `/O2`) because the graph runs the
real `Pmove` millions of times. `MAPCHECK_NAV_DEBUG=1` prints every command
of every route's replay.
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
