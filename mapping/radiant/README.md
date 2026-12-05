# Peace gamepack for NetRadiant-custom

Data that makes stock NetRadiant-custom a Peace editor. `mapping/tools/peacemap.py radiant`
copies `gamepack/games/peace.game` and `gamepack/peace.game/` into `<NRC>/gamepacks/`,
renders the Build menu and starts Radiant on the Peace-only stage.

| File | What it is |
|---|---|
| `gamepack/games/peace.game` | The game description: data folder `baseq3`, XML entity definitions, tool textures in `textures/common/`, no home-folder search path, retail `pak?.pk3` hidden (`forbidden_paths`). Each attribute is explained in the file. |
| `gamepack/peace.game/baseq3/entities.ent` | Entity definitions. **Generated**: do not edit. |
| `gamepack/peace.game/docs/peace_mapping.html` | The mapping guide on Radiant's Help, Peace menu. **Generated**. |
| `gamepack/peace.game/default_build_menu.xml.in` | The Build menu template. peacemap replaces the two at-sign placeholders, PYTHON and PEACEMAP, with absolute paths (XML-escaped) and writes `default_build_menu.xml`. The comment at its top says how Radiant runs the lines. |
| `gamepack/peace.game/game.xlink` | The Help menu link to the guide. |
| `gamepack/peace.game/install/.description` | Keeps Radiant's "Install Map Developer's Files" folder present and empty. |
| `make_entities.py` | Writes the two generated files from the game code. |

## Regenerating

    python3 mapping/radiant/make_entities.py           # write entities.ent and the guide
    python3 mapping/radiant/make_entities.py --check   # exit 1 if either is out of date
    python3 mapping/radiant/make_entities.py --json    # which classnames are documented or hidden, and why
    python3 mapping/radiant/make_entities.py --refs    # every file:line the text cites, with the line

The class list comes from `spawns[]` (`code/game/g_spawn.c`) and `bg_itemlist[]`
(`code/game/bg_misc.c`). The generator stops with an error, instead of writing stale
definitions, when the game spawns a classname it has no decision for, when a spawn
function reads a key the definitions do not document, when a documented class is gone,
or when a code line the text cites can no longer be found. Fix it in `build()` in
`make_entities.py` and run it again. Python 3.8 or later, standard library only.
