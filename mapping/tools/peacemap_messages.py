#!/usr/bin/env python3
"""Every message the map tool shows the mapper, in one place.

Each problem the tool can find has a short id that never changes, a
severity ("problem": something wrong, which build, check, play and
add-to-game stop on; "note": worth a look, nothing stops), a title that
never changes (one line, what the troubleshooting page is keyed by), what is
wrong and how to fix it. peacemap.py prints a problem as one short
paragraph, sends it to Radiant's build window (a click selects what it is
about) and writes the problems of a command to NAME.problems.json beside the
map, which the tool's window reads. The balance review is optional and
stops nothing: its findings go to NAME.review.json instead, so they never
stand in the map's list of problems.

    PROBLEM: A bomb site cannot be planted
      Where: bomb site B (entity 9) at x 512, y -256, z 40, in Search and Destroy
      No player standing near the site can see its marker, so ...
      To fix it: move the marker out from behind or under what blocks it.

For developers: the what and fix texts are templates; {name} is filled from
the fields the code passes (missing ones show as "?", never a crash). Titles
take no fields, so the same problem always has the same title. Where the
game's code decides a rule, the code is named in a comment beside the
message, never in the message. Add a message here, then use its id; the
catalogue test (mapping/tests/test_messages.py) fails on an id the code uses
that is not here, on one here that nothing uses, and on a troubleshooting
entry in mapping/README.md whose title is not a title here.

Standard library only, Python 3.9 or later.
"""

import json
import os
import string
import sys
import textwrap
import time
import traceback
from pathlib import Path

SEVERITIES = ("problem", "note")

# Words the mapper should never meet: the tool's own internals.
INTERNAL_WORDS = ("stage", "lint", "rules", "physics", "navgraph", "pmove", "q3map2", "worldspawn",
                  "homepath", "bsp", "g_error", "mapcheck", "traceback")


class Message:
    __slots__ = ("id", "severity", "title", "what", "fix")

    def __init__(self, id, severity, title, what, fix):
        self.id, self.severity, self.title, self.what, self.fix = id, severity, title, what, fix


CATALOGUE = {}


def _m(id, severity, title, what, fix):
    if id in CATALOGUE:
        raise ValueError("message id %s twice" % id)
    if severity not in SEVERITIES:
        raise ValueError("message %s: severity %s" % (id, severity))
    CATALOGUE[id] = Message(id, severity, title, what, fix)


# ---------------------------------------------------------------------------
# Building the map
# ---------------------------------------------------------------------------

_m("leak", "problem", "The map leaks",
   "There is a gap in the map's outside walls, floor or ceiling: the empty space around the map reaches "
   "{entity}. A map with a gap cannot be built properly (its lighting and what players can see are wrong).",
   "Follow the red line from where it starts outside the map{start}: the gap is where it goes through a "
   "wall{gap}. Close the gap with a brush, save, and build again. Radiant draws the line (if it does not, "
   "use File, Pointfile){pictured}.")
# the entity at the end of the line is itself outside every brush: the line
# then shows no gap in a wall, only the way to the entity
_m("leak-entity-outside", "problem", "An entity is outside the map",
   "{entity} is outside the map's walls, in the empty space around the map, so the map counts as leaking "
   "(the empty space must never reach an entity).",
   "Move it inside the map (drag it in the top view), or delete it if it is not needed, then save and build "
   "again. Radiant draws a red line from the outside to it (if it does not, use File, Pointfile){pictured}.")
# a BSP whose compile leaked with _ignoreleaks set: q3map2 then neither says
# so nor writes the .lin (leakfile.cpp)
_m("leak-ignored", "problem", "The map leaks, and its leak warnings are turned off",
   "The map was built with the world's key _ignoreleaks set, which only hides the leak: there is still a gap "
   "between the inside of the map and the empty space around it.",
   "Click a wall, press N, delete the key _ignoreleaks, save, and build again (peace build {name}): the tool "
   "then shows the gap with a red line.")
_m("leak-earlier", "problem", "The map leaked when it was built",
   "The built map was made from a map with a gap between its inside and the empty space around it.",
   "Build it again (peace build {name}): the tool then shows the gap with a red line in Radiant.")
_m("map-unreadable", "problem", "The map file cannot be read",
   "{file} is not a map as Radiant saves it, or it is damaged: {error}.",
   "Open it in Radiant and save it again (File, Save). If Radiant cannot open it either, take the newest "
   "copy from the autosaves folder beside it or from mapping/backups.")
# q3map2 crashes on a map without brushes (exit -11)
_m("no-brushes", "problem", "The map has no brushes",
   "{file} has nothing to build: it has no brushes (the blocks that walls, floors and ceilings are made of).",
   "Start from a room the tool makes (peace new NAME), or draw a closed room in Radiant, save, and build "
   "again.")
_m("build-failed", "problem", "The map could not be built",
   "The compiler stopped at step {step} of {steps} ({stepname}) with exit code {code}. Its last lines are "
   "shown above.",
   "Its last lines usually name the brush or entity that is wrong: fix that in Radiant, save, and build "
   "again. If they name nothing, build again with --verbose to see everything it said.")
_m("build-crashed", "problem", "The compiler crashed",
   "The compiler crashed at step {step} of {steps} ({stepname}){signal}. Its last lines are shown above.",
   "A brush with a broken shape is the usual cause: undo your last change in Radiant (Edit, Undo), save, "
   "and build again. Its last lines above may name the brush.")
_m("map-in-tool-folder", "note", "The map is saved in a folder the tool remakes",
   "{file} is inside mapping/.stage, which the tool fills itself and which is not kept in the repository.",
   "Save it in mapping/maps instead (in Radiant: File, Save as).")
_m("stale-build", "problem", "The built map is older than the map",
   "{map} was saved after {built} was built, so the built map does not show the map as it is now.",
   "Build it again (peace build {name}).")
_m("numbers-not-radiants", "note", "Entity numbers are not Radiant's",
   "{reason}, so the entity numbers below count the built map's entities, not Radiant's (Radiant also "
   "counts the lights and groups the compiler leaves out). A click in Radiant may select the wrong one.",
   "Keep the map beside its built file, and build it again after every change (peace build {name}).")

# ---------------------------------------------------------------------------
# Textures, models and sounds: every one must be Peace's own (assets/baseq3)
# ---------------------------------------------------------------------------

_m("texture-missing", "problem", "A texture is not one of Peace's",
   "{thing}{uses} is not in Peace's files: no shader defines it and assets/baseq3 has no image of that name. "
   "It is a retail Quake 3 texture, which Peace cannot ship, or it is missing.",
   "Select what uses it, open the Texture Browser (T) and pick a Peace texture (common/ or peace_dev/), or "
   "add your texture to assets/baseq3.")
_m("texture-case", "problem", "A texture's name and its file differ in capital letters",
   "{thing}{uses} is spelled {other} in assets/baseq3: the capitals differ, so the game on Linux does not "
   "find it.",
   "Pick the texture again from the Texture Browser (T), or rename the file so the two match exactly.")
_m("texture-images-missing", "problem", "A texture uses images that are not Peace's",
   "{thing} (defined in scripts/{script}) uses {images}, which assets/baseq3 does not have (retail art, or "
   "missing).",
   "Add the images to assets/baseq3, or change the shader to use Peace's images.")
_m("texture-images-case", "problem", "A texture names images whose capitals differ from the files",
   "{thing} (defined in scripts/{script}) names {images}: the capitals differ, so the game on Linux does not "
   "find them.",
   "Change the names in the shader so they match the files exactly.")
_m("file-case", "problem", "A file's name differs from the real file in capital letters",
   "The key \"{key}\" names {file}, but assets/baseq3 has {other}: the capitals differ, so the game on Linux "
   "does not find it.",
   "Select it, press N and change the key to {other}, or rename the file.")
_m("file-missing", "problem", "A model, sound or music file is not one of Peace's",
   "The key \"{key}\" names the {kind} {file}, which is not in assets/baseq3.",
   "Use one of Peace's {kind}s (select it and press N to change the key), or add the file to assets/baseq3.")
_m("model-textures-unchecked", "note", "The textures inside a model were not checked",
   "The tool reads only MD3 and IQM models, so the textures inside {model} were not checked.",
   "Look at the model in the game to see that it shows its textures.")
_m("retail-item", "note", "An item is drawn with retail art",
   "The game draws this item with {model}, which is not in assets/baseq3: it is Quake 3's retail art, so a "
   "game with only Peace's files shows nothing there.",
   "Use one of Peace's items instead, or keep it if that is all right.")

# ---------------------------------------------------------------------------
# Entities: what the game does with each one (code/game)
# ---------------------------------------------------------------------------

# G_SpawnEntitiesFromString, g_spawn.c
_m("no-entities", "problem", "The map has no entities",
   "The map has not even the world entity, so the game stops when it loads the map.",
   "Save the map again from Radiant, which always writes the world entity.")
# SP_worldspawn, g_spawn.c
_m("first-not-world", "problem", "The first entity is not the world",
   "The game expects the world (the entity that holds the map's brushes) first, and stops loading the map "
   "otherwise.",
   "Save the map from Radiant, which writes the world first. If it still happens, the file was edited by "
   "hand: move the world's block to the top of it.")
# MAX_SPAWN_VARS, g_spawn.c and g_local.h
_m("too-many-keys", "problem", "An entity has too many keys",
   "This entity has {count} keys; the game stops loading the map when an entity has more than {limit}.",
   "Select it, press N and remove the keys it does not need.")
# MAX_SPAWN_VARS_CHARS, g_spawn.c
_m("keys-too-long", "problem", "An entity's keys are too long",
   "This entity's keys and values take {size} bytes; the game stops loading the map above {limit}.",
   "Select it, press N and shorten or remove keys.")
_m("entity-lump-broken", "problem", "The built map's entity list is damaged",
   "The game cannot read the list of entities in the built map ({detail}), so it stops loading it.",
   "Build the map again (peace build {name}).")
# G_CallSpawn, g_spawn.c
_m("no-classname", "note", "An entity has no classname",
   "The game removes an entity with no classname (the key that says what the entity is).",
   "Select it, press N and give it a classname, or delete it (Edit, Delete).")
_m("second-world", "note", "A second world entity",
   "Only the first world entity counts; the game removes this one.",
   "Delete it (Edit, Delete): the map's brushes belong in the first world entity, number 0.")
_m("unused-entity", "note", "An entity Peace's game does not use",
   "{classname} does nothing in Peace: {reason}. The game skips it.",
   "Delete it (select it, then Edit, Delete).")
_m("team-arena-entity", "note", "An entity only Team Arena has",
   "{classname} belongs to Team Arena, not to Peace's game, so the game removes it.",
   "Delete it (select it, then Edit, Delete).")
_m("unknown-entity", "note", "An entity the game does not know",
   "The game has nothing called {classname}, so it removes this entity.",
   "Check the spelling of its classname (press N; capitals count), or delete it.")
# SP_target_speaker, g_target.c
_m("speaker-without-sound", "problem", "A speaker has no sound",
   "A target_speaker without a \"noise\" key stops the map loading.",
   "Select it, press N and give it a \"noise\" key naming a sound, or delete it.")
# the "gametype" key: G_SpawnGEntityFromSpawnVars looks for the mode's name in
# the value, g_spawn.c
_m("gametype-key-names-nothing", "note", "An entity's \"gametype\" key names no mode",
   "Its \"gametype\" is \"{value}\", which names no game mode, so the game removes this entity in every mode.",
   "Press N and write the modes it should be in, separated by spaces: snd for Search and Destroy, team for "
   "Team Deathmatch, ffa for Free For All. Or remove the key.")
_m("gametype-key-word", "note", "A word in an entity's \"gametype\" key names no mode",
   "Its \"gametype\" is \"{value}\": {words} name no game mode and count for nothing.",
   "Use snd for Search and Destroy, team for Team Deathmatch and ffa for Free For All.")
# G_PickTarget, g_utils.c
_m("target-missing", "note", "A target names no entity",
   "Its \"target\" is {target}, but no entity has that \"targetname\", so nothing happens when it fires.",
   "Fix the name in its \"target\" or in the other entity's \"targetname\" (press N).")
_m("removed-in-mode", "note", "An entity is left out of a mode by its keys",
   "It is left out of {mode} by {key}, so the map has no {needed} there.",
   "Press N and change or remove that key.")

# --- spawns (g_client.c, g_team.c; S&D: g_snd.c) ---
_m("no-team-spawns", "problem", "A team has no spawns",
   "There are no {team}' spawns ({classname}): the {team} spawn on the deathmatch spawns instead{extra}.",
   "Place at least 4 {team}' spawns: right-click in the top view and pick {classname}.")
_m("few-team-spawns", "note", "A team has few spawns",
   "Only {count} {team}' spawns: Search and Destroy puts a whole team on its spawns at once, so each side "
   "needs {wanted} or more.",
   "Place more {team}' spawns ({classname}).")
_m("too-many-team-spawns", "note", "A team has more spawns than are used",
   "{count} {team}' spawns: only the first 32 free ones are ever used.",
   "Remove some.")
_m("no-deathmatch-spawns", "problem", "The map has no deathmatch spawns",
   "There are no deathmatch spawns (info_player_deathmatch), so the server stops when the first player "
   "spawns.",
   "Place 8 or more: right-click in the top view and pick info_player_deathmatch.")
_m("one-deathmatch-spawn", "note", "The map has only one deathmatch spawn",
   "With one spawn, a second player spawns on top of the first and kills them.",
   "Place more deathmatch spawns (info_player_deathmatch).")
_m("too-many-deathmatch-spawns", "note", "The map has more deathmatch spawns than are used",
   "{count} deathmatch spawns: only the first 128 are used.",
   "Remove some.")
_m("initial-spawn-flag", "note", "More than one spawn is marked 'initial'",
   "Only the first spawn marked 'initial' (entity {first}) is ever used as the first spawn.",
   "Press N and untick 'initial' on this one.")
_m("all-spawns-nohumans", "note", "Every deathmatch spawn has \"nohumans\"",
   "Players then always spawn on the first one.",
   "Remove the \"nohumans\" key from the spawns players should use (press N).")
_m("spawn-in-solid", "problem", "A spawn is inside a wall or the floor",
   "A player spawned here is stuck: the player's box (30 wide and 70 tall) does not fit where the game puts "
   "it.",
   "Move the spawn into the open: 15 units clear of walls on every side, its centre 24 above the floor and "
   "46 clear above that.")
_m("spawn-in-air", "problem", "A spawn hangs in the air",
   "There is no floor within {depth} units below this spawn, so a player spawned here hangs in the air "
   "(frozen through the Search and Destroy countdown) and then falls.",
   "Lower the spawn so its centre is 24 above the floor.")
_m("spawn-on-steep-floor", "problem", "A spawn is on floor too steep to stand on",
   "A player spawned here never comes to rest on floor they can walk on (they end at {end}).",
   "Put the spawn on flat floor.")
_m("spawn-slides", "note", "A player slides from a spawn",
   "A player spawned here slides {distance} units before standing still (at {end}): the floor under it is "
   "uneven or too steep.",
   "Put the spawn on flat floor.")
_m("spawns-overlap", "note", "Two spawns are too close",
   "This spawn overlaps spawn {other}: while a player stands on one, the game skips the other, so a side can "
   "run out of free spawns and spawn players inside each other.",
   "Keep spawns at least {apart} units apart.")
_m("spawn-cut-off", "problem", "A spawn is cut off from the rest of the map",
   "A player spawned here reaches only {reach} of the {others} other deathmatch spawns, and can be reached "
   "from {from_count}{detail}.",
   "Connect its floor both ways (a drop needs stairs, a ladder or a ledge low enough to jump back), or move "
   "the spawn.")
_m("spawn-cannot-reach-site", "problem", "A spawn cannot reach a bomb site",
   "A player spawned here cannot get to site {site} (entity {site_entity}), which {count} other {team}' "
   "spawns reach: the spawn is cut off.",
   "Move the spawn, or connect its floor to the rest of the map.")
_m("site-on-attackers-side", "note", "A bomb site is on the attackers' side",
   "Site {site} is nearer the attackers' spawns ({attackers} away) than the defenders' ({defenders}); the "
   "attackers always spawn on the attackers' spawns, so they reach it first.",
   "Move the sites to the defenders' side, or swap the teams' spawns.")
# FindIntermissionPoint, g_main.c
_m("no-spectator-view", "note", "The map has no spectator view",
   "There is no spectator view (info_player_intermission): spectators and the end-of-game view use a spawn "
   "instead.",
   "Place one where the map looks good from: right-click in the top view and pick info_player_intermission.")
_m("no-spectator-view-or-spawns", "problem", "The map has no spectator view and no deathmatch spawn",
   "With neither a spectator view (info_player_intermission) nor a deathmatch spawn, the first spectator "
   "stops the server (in team games everyone joins as one).",
   "Place a spectator view: right-click in the top view and pick info_player_intermission.")
_m("extra-spectator-view", "note", "A spectator view that is never used",
   "The game uses only the first spectator view (entity {first}).",
   "Delete this one.")
_m("spectator-view-in-solid", "note", "The spectator view is inside a wall",
   "The spectator and end-of-game view starts inside a wall or the floor.",
   "Move it into open space.")

# --- items (g_items.c) ---
_m("item-in-solid", "problem", "An item is inside a wall or the floor",
   "Its box ({size} units each way) starts inside something solid, so the game removes it.",
   "Raise it so its box clears the floor (its centre at least {height} above it) and walls.")
_m("item-in-air", "problem", "An item falls out of the map",
   "There is no floor within {depth} units below it, so it drops out of the world.",
   "Put a floor under it, or tick 'suspended' (press N) to keep it in the air.")
_m("suspended-item-in-solid", "note", "A suspended item is inside a wall",
   "It is suspended (it stays in the air) with its box inside something solid, so a player can take it only "
   "by touching that box.",
   "Move it into the open.")

# --- bomb sites (SP_peace_bombsite, g_snd.c) ---
_m("site-number-not-number", "note", "A bomb site's \"site\" key is not a number",
   "Its \"site\" is \"{value}\", which the game reads as {number}.",
   "Press N and set \"site\" to 0 for site A or 1 for site B.")
_m("site-number-wrong", "problem", "A bomb site's number is wrong",
   "Its \"site\" is {number}: only 0 (site A) and 1 (site B) exist, so the game removes it.",
   "Press N and set \"site\" to 0 or 1.")
_m("site-duplicate", "problem", "Two bomb sites have the same letter",
   "This is site {letter} (\"site\" {number}), but entity {first} already is, so the game removes this one.",
   "Give each site its own \"site\": 0 for A, 1 for B (a site with no \"site\" key is A).")
_m("site-radius-not-number", "note", "A bomb site's radius is not a number",
   "Its \"radius\" is \"{value}\", which the game reads as 0 and raises to 32.",
   "Press N and give \"radius\" a number from 32 to 160.")
_m("site-radius-out-of-range", "note", "A bomb site's radius is out of range",
   "Its \"radius\" {value} becomes {clamped}: the game keeps it between 32 and 160.",
   "Use a radius from 32 to 160.")
_m("site-flags-unused", "note", "Flags on a bomb site do nothing",
   "A bomb site reads only \"site\" and \"radius\"; its flags (\"spawnflags\") do nothing.",
   "Press N and untick them.")
_m("site-key-unused", "note", "A key on a bomb site does nothing",
   "A bomb site reads only \"site\" and \"radius\"; \"{key}\" does nothing.",
   "Press N and remove it.")
_m("site-no-position", "problem", "A bomb site has no position",
   "The site has no origin, so it sits at the middle of the world (0 0 0).",
   "Move it to where the site should be, then save.")
_m("no-sites", "problem", "The map has no bomb sites",
   "Search and Destroy never starts a round on a map without bomb sites.",
   "Place site A and site B: right-click in the top view, pick peace_bombsite, and set \"site\" to 0 on one "
   "and 1 on the other.")
_m("one-site", "note", "The map has only one bomb site",
   "Search and Destroy then plays with a single site.",
   "Place the other site: right-click in the top view, pick peace_bombsite, and set its \"site\" to 0 for "
   "site A or 1 for site B, whichever is missing.")
_m("site-in-solid", "problem", "A bomb site's marker is inside a wall or the floor",
   "Site {site}'s marker is inside something solid, so no player can see it and the bomb can never be "
   "planted there.",
   "Move the marker into the open, a little above the floor.")
_m("site-in-air", "problem", "A bomb site's marker is too high above the floor",
   "There is no floor within {depth} units below site {site}'s marker, so a bomb planted there hangs in the "
   "air at the marker and is hard to defuse or pick up.",
   "Lower the marker to just above the floor.")
_m("site-cannot-plant", "problem", "A bomb site cannot be planted",
   "{detail}",
   "{fix}")
_m("site-cannot-defuse", "problem", "A bomb planted at a site cannot be defused",
   "A bomb planted at site {site} rests at {rest}, and no player standing within {reach} units of it can "
   "see it.",
   "Give the floor under the site room to stand and a clear view.")
_m("site-bomb-return-unreachable", "note", "A returned bomb cannot be picked up",
   "A bomb that falls out of the map goes back to site {site}, the first site, but no player standing within "
   "{reach} units of {rest} can see it there.",
   "Give the floor under the site room to stand.")
_m("site-unreachable", "problem", "A team cannot reach a bomb site",
   "No way from any of the {team}' {count} spawns leads to site {site} by walking, stepping, dropping, "
   "jumping or climbing standing up (a way that needs crouching does not count).",
   "Connect the site to the {team}' side of the map.")

# --- ladders and timing markers (the map checker's markers) ---
_m("ladder-marker-no-angle", "problem", "A ladder marker has no angle",
   "A ladder marker needs an \"angle\": the direction from the marker to the ladder.",
   "Press N and give it an \"angle\" that faces the ladder.")
_m("ladder-marker-in-solid", "problem", "A ladder marker is in the wrong place",
   "The marker is {place} - it belongs just above the floor in front of the ladder.",
   "Move it just above the floor in front of the ladder.")
_m("ladder-marker-no-room", "problem", "A ladder marker has no room for a player",
   "A standing player (30 wide and 70 tall) does not fit on the floor under the marker ({spot}).",
   "Move it into the open in front of the ladder.")
_m("ladder-marker-not-on-floor", "problem", "A ladder marker is not on the floor",
   "A player put at the marker never stands on floor they can walk on (they end at {end}).",
   "Put it on the floor in front of the ladder.")
_m("ladder-not-reached", "problem", "A player walking from a ladder marker never gets onto the ladder",
   "Walking from the marker toward {yaw} degrees for {seconds} s ({distance} units, ending at {end}) never "
   "gets the player onto a ladder.",
   "Turn the marker's angle toward the ladder, or give the ladder's face the texture common/ladderclip or "
   "peace_dev/ladder.")
_m("ladder-too-short", "problem", "A ladder does not go all the way up",
   "A player gets onto the ladder {ms} ms after setting off toward {yaw} degrees, but holding forward climbs "
   "only {height} units (z {from_z} to {to_z}).",
   "Make the ladder's face run up the whole climb.")
_m("ladder-no-floor-at-top", "note", "There is no floor at the top of a ladder",
   "A player climbs {height} units (z {from_z} to {to_z}) but stays hanging at the top: there is no floor to "
   "step onto there.",
   "Put a floor at the top of the ladder.")
_m("timing-marker-twice", "note", "Two timing markers have the same name",
   "Timing marker \"{label}\": entity {other} has the same targetname, so the balance review lists two "
   "places under one name.",
   "Give each marker its own name (timing_<label>).")
_m("timing-marker-no-floor", "note", "A timing marker is not on the floor",
   "Timing marker \"{label}\": no floor a standing player fits on within {depth} units below it, so its run "
   "times are not measured.",
   "Put it on or just above the floor, in the open ({clear} units clear on every side).")
_m("floor-no-way-back", "note", "Players can drop somewhere with no way back",
   "Players can get to the floor around {point} ({spots} spots) but cannot get back from it: there is no "
   "stairs, ladder or ledge low enough (a step of {step} units, a jump of {jump}).",
   "Give it a way back, or keep players out with common/clip.")

# ---------------------------------------------------------------------------
# The menu entry (scripts/NAME.arena; q3_ui ui_gameinfo.c, ui_startserver.c)
# ---------------------------------------------------------------------------

_m("no-menu-entry", "note", "The map has no menu entry",
   "There is no {name}.arena, so the map is missing from the game's map list (it still loads from the "
   "console).",
   "peace add-to-game {name} writes one, or make mapping/scripts/{name}.arena with map, longname and type.")
_m("menu-entry-other-map", "note", "The menu entry is for another map",
   "{arena} has no entry whose map is \"{name}\", so the menu cannot load this map from it.",
   "Set map \"{name}\" in it.")
_m("menu-entry-lacks-mode", "note", "The menu entry does not offer a mode",
   "{arena}'s type \"{types}\" lacks \"{word}\", so the game's menu does not offer the map in {mode}.",
   "Add {word} to its type.")
_m("menu-entry-no-modes", "note", "The menu entry offers no mode",
   "{arena}'s type \"{types}\" names no mode Peace's menu offers (snd, team, ffa).",
   "Set its type, for example \"snd team ffa\".")
_m("problem-in-other-mode", "note", "A problem in another mode the menu offers",
   "{arena} also offers the map in {mode}, where: {inner}",
   "Fix it, or take {word} out of the menu entry's type.")

# ---------------------------------------------------------------------------
# Playing it
# ---------------------------------------------------------------------------

_m("game-stopped-map", "problem", "The game stopped loading the map",
   "The game said: {detail}",
   "Fix what it names in Radiant, save, and play again. The game's whole output is in {log}.")
# g_snd.c: a peace_bombsite whose "site" is neither 0 nor 1, or a second one
# with the same number
_m("game-removed-site", "problem", "The game removed a bomb site",
   "The game removed bomb site number {number}: only 0 (site A) and 1 (site B) exist, and each only once.",
   "Give each site its own \"site\" (press N): 0 for A, 1 for B. The game's whole output is in {log}.")
# FinishSpawningItem, g_items.c
_m("game-removed-item", "problem", "The game removed an item",
   "The game removed the {item} at {at}: its box starts inside a wall or the floor.",
   "Raise it clear of the floor and move it out of walls, save, and play again (peace check finds every one "
   "of these before you play).")
_m("game-crashed", "problem", "The game crashed",
   "The game crashed (signal {signal}) while it ran the map.",
   "Play again; if it crashes again, the game's whole output is in {log}.")
_m("game-never-started", "problem", "The game never started the map",
   "The game never got as far as loading {map}.",
   "Read the game's last lines above; its whole output is in {log}.")
_m("game-closed-early", "problem", "The game closed before you were in the map",
   "The game {how} before you were in the map.",
   "Read the game's last lines above; its whole output is in {log}.")
_m("game-said", "note", "The game warned about the map",
   "The game said: {detail}",
   "Fix what it names if it matters (the game's whole output is in {log}).")
_m("dummy-missing", "note", "Not every training dummy came into the game",
   "Only {count} of the 2 training dummies entered the game.",
   "Look at the game's output in {log}.")

# ---------------------------------------------------------------------------
# The balance review's findings (relabelled: the review itself is unchanged)
# ---------------------------------------------------------------------------

_m("spawns-see-each-other", "problem", "Players can see each other as they spawn",
   "{detail}", "{fix}")
_m("escape-sky", "problem", "Players can reach the sky",
   "{detail}", "{fix}")
_m("escape-jump", "problem", "A jump takes players out of the map",
   "{detail}", "{fix}")
_m("perch", "note", "A jump reaches a spot no team should stand on",
   "{detail}", "{fix}")
_m("shortcut", "note", "A jump makes a shortcut",
   "{detail}", "{fix}")
_m("head-glitch-watch", "note", "A spot lets a player watch with only their head showing",
   "{detail}", "{fix}")
_m("start-areas-see-each-other", "note", "The teams' start areas see each other",
   "{detail}", "{fix}")
_m("sites-see-each-other", "note", "The bomb sites see each other",
   "{detail}", "{fix}")
_m("site-watched-from-afar", "note", "A bomb site is watched from far away",
   "{detail}", "{fix}")
_m("nothing-to-review", "problem", "Nothing to review for a team or a site",
   "{detail}", "{fix}")

# ---------------------------------------------------------------------------
# Anything else the map checker says, and the tool itself
# ---------------------------------------------------------------------------

_m("checker-problem", "problem", "The map checker found a problem",
   "{detail}", "{fix}")
_m("checker-note", "note", "The map checker has a note",
   "{detail}", "{fix}")
_m("check-not-finished", "problem", "The check could not finish",
   "{reason}, so spawns, items, bomb sites and ladders were not checked.",
   "{fix}")
_m("could-not", "problem", "The tool could not do it",
   "{detail}",
   "{fix}")
_m("tool-fault", "problem", "The map tool hit a fault of its own",
   "The tool itself went wrong (this is not a problem in your map) while it {doing}.",
   "Try again. If it happens again, the details for whoever looks after the tool are in {log}.")


# ---------------------------------------------------------------------------
# Problems: what the code reports
# ---------------------------------------------------------------------------

class _Fields(dict):
    def __missing__(self, key):
        return "?"


_FORMATTER = string.Formatter()


def fill(template, fields):
    """A template with its fields; a field the code did not pass shows as
    "?" (never an error)."""
    try:
        return _FORMATTER.vformat(template, (), _Fields(fields))
    except (ValueError, IndexError, AttributeError):
        return template


MODE_NAMES = {"sd": "Search and Destroy", "tdm": "Team Deathmatch", "ffa": "Free For All"}

# What the mapper calls an entity, by classname
ENTITY_NAMES = {
    "worldspawn": "the world",
    "team_CTF_redplayer": "attackers' spawn",
    "team_CTF_blueplayer": "defenders' spawn",
    "info_player_deathmatch": "deathmatch spawn",
    "info_player_start": "deathmatch spawn",
    "info_player_intermission": "spectator view",
    "peace_bombsite": "bomb site",
    "target_speaker": "speaker",
    "func_group": "group",
    "misc_model": "model",
}


def plain_number(v):
    v = float(v)
    if abs(v - round(v)) < 0.05:
        return "%d" % round(v)
    return "%.1f" % v


def plain_point(p):
    """x 512, y -256, z 40"""
    return "x %s, y %s, z %s" % tuple(plain_number(c) for c in p)


def entity_name(classname, site=None):
    """What the mapper calls an entity: 'attackers' spawn', 'bomb site B'."""
    name = ENTITY_NAMES.get(classname, classname or "an entity without a classname")
    if classname == "peace_bombsite" and site in (0, 1):
        name += " " + "AB"[site]
    return name


def modes_text(modes):
    names = [MODE_NAMES[m] for m in ("sd", "tdm", "ffa") if m in (modes or ())]
    if not names:
        return ""
    return names[0] if len(names) == 1 else ", ".join(names[:-1]) + " and " + names[-1]


class Where:
    """Where a problem is: an entity (its number as Radiant counts, worldspawn
    0), one of its brushes, a point, or nothing (the whole map). radiant:
    whether the numbers are Radiant's, so a click can select the thing."""

    def __init__(self, entity=None, classname=None, brushes=None, point=None, modes=None, label=None,
                 radiant=True, text=None):
        self.entity = entity
        self.classname = classname
        self.brushes = list(brushes or [])
        self.point = tuple(point) if point is not None else None
        self.modes = list(modes or [])
        self.label = label              # what the mapper calls it ('bomb site B'), when known
        self.radiant = radiant
        self.text = text                # a whole where of its own (a file, a line of the game's output)

    def describe(self):
        parts = []
        if self.text:
            parts.append(self.text)
        elif self.entity is not None and self.brushes:
            b = self.brushes
            owner = "the world" if self.entity == 0 else "%s %d" % (self.label or self.classname or "entity",
                                                                     self.entity)
            if len(b) == 1:
                parts.append("brush %d of %s" % (b[0], owner))
            else:
                shown = ", ".join(str(n) for n in b[:6])
                more = " and %d more" % (len(b) - 6) if len(b) > 6 else ""
                parts.append("brushes %s%s of %s" % (shown, more, owner))
        elif self.entity is not None and self.entity > 0:
            text = "%s (entity %d)" % (self.label or entity_name(self.classname), self.entity)
            if self.point is not None:
                text += " at " + plain_point(self.point)
            parts.append(text)
        elif self.point is not None:
            parts.append("at " + plain_point(self.point))
        else:
            parts.append("the whole map")
        m = modes_text(self.modes)
        if m:
            parts.append("in " + m)
        return ", ".join(parts)

    def short(self):
        """Where it is in a few words, for a list of places: the entity or
        brush, else the point, else the text; no modes."""
        if self.text:
            return self.text
        if self.entity is not None and (self.brushes or self.entity > 0):
            return Where(entity=self.entity, classname=self.classname, brushes=self.brushes[:1],
                         label=self.label).describe()
        if self.point is not None:
            return plain_point(self.point)
        return "the whole map"

    def select(self):
        """(entity, brush) for Radiant's <select>, or None."""
        if self.entity is None or not self.radiant:
            return None
        if self.entity > 0 or self.brushes:
            return (self.entity, self.brushes[0] if self.brushes else 0)
        return None

    def to_json(self):
        return {"text": self.describe(), "entity": self.entity, "brush": self.brushes[0] if self.brushes else None,
                "brushes": self.brushes, "point": list(self.point) if self.point is not None else None,
                "classname": self.classname, "modes": self.modes, "radiant_numbers": self.radiant}


class Problem:
    """One problem the tool found: a catalogue id, where, and the fields its
    texts take. extra: more for the window (a leak's line and picture)."""

    def __init__(self, id, where=None, extra=None, **fields):
        self.id = id
        self.where = where or Where()
        self.fields = fields
        self.extra = extra or {}

    @property
    def message(self):
        m = CATALOGUE.get(self.id)
        if m is None:            # an id missing from the catalogue: said plainly all the same
            m = Message(self.id, "problem", "The map tool found a problem",
                        self.fields.get("detail", self.id), self.fields.get("fix", ""))
        return m

    @property
    def severity(self):
        return self.message.severity

    def texts(self, defaults=None):
        fields = dict(defaults or {})
        fields.update(self.fields)
        m = self.message
        return m.title, fill(m.what, fields), fill(m.fix, fields)

    def paragraph(self, defaults=None, width=100):
        """The console's paragraph."""
        title, what, fix = self.texts(defaults)
        head = "%s: %s" % ("PROBLEM" if self.severity == "problem" else "NOTE", title)
        lines = [head]
        for text in ("Where: " + self.where.describe(), what, "To fix it: " + fix if fix else ""):
            if text:
                lines += textwrap.wrap(text, width=width, initial_indent="  ", subsequent_indent="    ",
                                       break_long_words=False, break_on_hyphens=False) or ["  "]
        return "\n".join(lines)

    def radiant_lines(self, defaults=None):
        """(the line Radiant lists and selects with, the detail lines)."""
        title, what, fix = self.texts(defaults)
        head = "%s: %s - %s" % ("PROBLEM" if self.severity == "problem" else "NOTE", title,
                                self.where.describe())
        return head, ["  " + what] + (["  To fix it: " + fix] if fix else [])

    def to_json(self, defaults=None):
        title, what, fix = self.texts(defaults)
        d = {"id": self.id, "severity": self.severity, "title": title, "what": what, "fix": fix,
             "where": self.where.to_json()}
        d.update(self.extra)
        return d


# ---------------------------------------------------------------------------
# The problems file the window reads
# ---------------------------------------------------------------------------

PROBLEMS_SUFFIX = ".problems.json"
REVIEW_SUFFIX = ".review.json"          # the balance review's findings (optional; they stop nothing)
SUFFIXES = {"problems": PROBLEMS_SUFFIX, "review": REVIEW_SUFFIX}
PROBLEMS_VERSION = 1


def problems_path(mapfile, assets=None, examples=None, kind="problems"):
    """NAME.problems.json beside the map (kind "review": NAME.review.json,
    the balance review's); for a map among the game's own files (assets),
    in the examples' folder instead, as the balance pictures."""
    p = Path(mapfile)
    suffix = SUFFIXES[kind]
    try:
        if assets is not None and examples is not None:
            p.resolve().relative_to(Path(assets).resolve())
            return Path(examples) / (p.stem + suffix)
    except (ValueError, OSError):
        pass
    return p.with_name(p.stem + suffix)


def write_problems(path, data):
    """Writes the problems file through a temporary file, so the window never
    reads half of one."""
    path = Path(path)
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    os.replace(str(tmp), str(path))


def load_problems(path, kind="problems"):
    """The problems file of a map (give the map, or the file itself; kind
    "review": the balance review's file) as a dict: {version, kind, map,
    name, command, finished, result, summary, modes, problems: [{id,
    severity, title, what, fix, where: {text, entity, brush, brushes, point,
    classname, modes, radiant_numbers}, leak?: {line, picture, start, gap,
    side, entity, outside}}]}. result: "fine", "notes", "problems" (one or
    more of severity problem, or the command stopped on the map) or "could
    not" (the tool could not do it: see summary and the could-not problem).
    None when there is none or it cannot be read."""
    p = Path(path)
    if not p.name.endswith(tuple(SUFFIXES.values())):
        p = p.with_name(p.stem + SUFFIXES[kind])
    try:
        data = json.loads(p.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    return data if isinstance(data, dict) else None


# ---------------------------------------------------------------------------
# Faults of the tool itself: never a stack trace on the screen
# ---------------------------------------------------------------------------

def report_fault(log, doing="was working", argv=None, exc_info=None):
    """Call inside an except block (or give exc_info, the exception's
    (type, value, traceback)). Appends the details of the exception to the
    log file and returns one plain line saying what failed and where the
    details are (the log's full path)."""
    log = Path(log).resolve()
    try:
        log.parent.mkdir(parents=True, exist_ok=True)
        with open(str(log), "a", encoding="utf-8") as f:
            f.write("==== %s: %s\n" % (time.strftime("%Y-%m-%d %H:%M:%S"),
                                      " ".join(str(a) for a in (sys.argv if argv is None else argv))))
            if exc_info and exc_info[0] is not None:
                traceback.print_exception(exc_info[0], exc_info[1], exc_info[2], file=f)
            else:
                traceback.print_exc(file=f)
        where = "The details are in %s" % log
    except OSError:
        where = "Its details could not be saved in %s" % log
    return ("The map tool hit a fault of its own while it %s (this is not a problem in your map). %s."
            % (doing, where))


def install_tk_handler(root, log, show, doing="ran the window"):
    """For the tool's window: a fault in a button's or a timer's code (Tk
    calls root.report_callback_exception with it) is logged and shown as one
    plain line (show(line)), never as a stack trace. A fault in show itself
    goes no further than the log."""
    def handler(*exc):
        line = report_fault(log, doing, exc_info=exc if len(exc) == 3 else None)
        try:
            show(line)
        except Exception:
            report_fault(log, "showed a fault")
    root.report_callback_exception = handler
    return handler


def run_safely(log, doing, fn, *args, **kw):
    """Calls fn; on a fault returns (None, the plain line) instead of raising.
    Returns (fn's result, None) otherwise."""
    try:
        return fn(*args, **kw), None
    except Exception:
        return None, report_fault(log, doing)


# ---------------------------------------------------------------------------
# The troubleshooting page
# ---------------------------------------------------------------------------

def troubleshooting_markdown():
    """Every message as Markdown: its exact title as a heading, what it means
    and how to fix it (fields shown as <field>). The README's troubleshooting
    entries are keyed by these titles."""
    out = []
    for m in CATALOGUE.values():
        if m.what.strip() == "{detail}":
            continue                 # the checker's own words: nothing fixed to say here
        what = fill(m.what, _Placeholders())
        fix = fill(m.fix, _Placeholders())
        out.append("### %s\n\n%s (`%s`) %s\n\nTo fix it: %s\n" % (
            m.title, "A problem" if m.severity == "problem" else "A note", m.id, what, fix))
    return "\n".join(out)


class _Placeholders(dict):
    def __missing__(self, key):
        return "<%s>" % key


def documented_titles(markdown):
    """The titles the troubleshooting section of a README names: its
    third-level headings ("### Title") between a heading holding
    "Troubleshooting" and the next heading of that level or higher."""
    titles, level, inside = [], None, False
    for line in markdown.splitlines():
        s = line.strip()
        if not s.startswith("#"):
            continue
        hashes = len(s) - len(s.lstrip("#"))
        text = s[hashes:].strip()
        if inside and hashes <= level:
            inside = False
        if not inside and "troubleshooting" in text.lower():
            inside, level = True, hashes
            continue
        if inside and hashes == level + 1:
            titles.append(text.strip("` ").rstrip(".:"))
    return titles


if __name__ == "__main__":
    print(troubleshooting_markdown())
