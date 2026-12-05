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
- **Guns:** `weapon_m16`, `weapon_g19` and `weapon_m40a3` have Peace art.
  Rest the editor box on the floor (origin 16 above it). The game's own box
  is one unit smaller each way, and a gun whose game box touches a brush
  when the map starts is removed; the editor box keeps that one-unit gap.
  There are no ammo boxes: they would overfill Peace's magazines.

Textures: `common/` holds the tool shaders (caulk, clip, weapclip, nodraw,
trigger, hint/skip, origin, areaportal, nodrop, ladderclip); the guide's
table says what each does. `peace_dev/` holds placeholder materials: floor,
wall, ceiling, crate, trim, ladder, site_a, site_b, and sky. `peace_dev/sky`
seals the map and lights it with a sun. All of them are drawn by
`tools/make_textures.py` (`--check` verifies them).

## The Build menu

| Entry | Does |
|---|---|
| compile BSP only / quick / final | q3map2 on the stage. BSP only is fast and finds leaks. Final is full vis and light. The `.bsp` lands beside the `.map`. |
| check (the game types its .arena lists) | lint + rules + physics, below. |
| check for Search and Destroy / every game type | The same, for those modes. |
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
  - ladder markers attach and climb.

A line reads:

    ERROR entity 15 peace_bombsite (384 256 232): [sd] what is wrong - how to fix it

The number is Radiant's (the order in the `.map`, worldspawn 0; Misc > Find
brush selects it). `[..]` names the modes the line applies to. ERROR fails
the check; WARN does not. If the `.map` was saved after its last compile,
check compiles a geometry-only copy in a temporary folder, so it always
checks the map as it is, and your `.bsp` is left alone. When physics cannot
run (no C compiler, the map does not compile), the result is INCOMPLETE,
exit 1, never PASS.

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
| `test MAP\|BSP [--gametype sd\|ffa\|tdm] [--dedicated] [--seconds N]` | Start the game on the map. |
| `playtest MAP [--gametype ..] [--dedicated]` | compile `--quick`, check, test. What the test needs (game build, display, player model) is checked first. |
| `install MAP\|BSP [--into DIR]` | Check, then copy into `assets/baseq3`. |
| `ci` | Compile and check every `mapping/src/*.map` (autosaves skipped) for its arena's modes; a map without an `.arena` fails. |

`python3 mapping/tools/peacemap.py -h` prints the full help. Exit status:
0 ok, 1 problems found, 2 a usage or setup problem (the message says what
to do).

## The bundled maps

`mapping/src` holds three maps, all written by `tools/mapgen.py`.
`tools/make_levelshot.py` draws their pictures. Run both with `--check` to
verify them, or without it to regenerate. mapgen validates every map against
the game's sizes and refuses to write any with problems. It also refuses to
overwrite a map edited in Radiant, unless you pass `--force`.

- `peace_sd_starter`: the S&D starter. Attackers start in the south and
  defenders in the north. It has sites A (open yard) and B (roofed), a
  three-lane middle wall, and a tower with a checked ladder.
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

Pass `--map` with the source `.map` to get Radiant's entity numbers.
q3map2 leaves lights, func_groups and misc_models out of the BSP, so BSP
numbers run lower.

## CI

`.github/workflows/maps.yml` runs on pushes to `dev` and
`claude/quake3-mod-maps-*` that touch the map tools, the assets or the game
and server code, on pull requests, and by hand. It runs:

- the four generators' `--check`;
- q3map2 built from NRC 20260114 (cached);
- `peacemap.py ci`;
- the dedicated S&D load check of `peace_sd_starter`, which must give
  `test: PASS (0 warnings)`.

To run the same locally:

    python3 mapping/tools/make_textures.py --check
    python3 mapping/radiant/make_entities.py --check
    python3 mapping/tools/mapgen.py --check
    python3 mapping/tools/make_levelshot.py --check
    python3 mapping/tools/peacemap.py ci
    python3 mapping/tools/peacemap.py test mapping/src/peace_sd_starter.map --gametype sd --dedicated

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
