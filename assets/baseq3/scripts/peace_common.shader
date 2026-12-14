// Peace tool shaders: the invisible brushes of map making.
//
// Written for Peace. The editor images are drawn by
// mapping/tools/make_textures.py; nothing here comes from retail Quake 3.
//
// The names are textures/common/<tool> because NetRadiant-custom looks those
// names up for its filters, its texture toggles and AutoCaulk
// (radiant/filterbar.cpp, radiant/brushmanip.cpp). Other names would lose
// those editor features.
//
// q3map2 (-game quake3) turns each surfaceparm into the flags it writes to the
// BSP, by its quake3 table (tools/quake3/q3map2/games.cpp). Those flags are
// Peace's: code/qcommon/surfaceflags.h is the stock table, and Peace reads
//   MASK_PLAYERSOLID = SOLID | PLAYERCLIP | BODY   (movement)
//   MASK_SHOT        = SOLID | BODY | CORPSE       (bullets, grenades, knives)
//   MASK_SOLID       = SOLID                       (a map item settling at spawn)
// (code/game/bg_public.h; a dropped or thrown item moves with
// MASK_PLAYERSOLID less BODY, g_items.c, so it lands on clip too).
// What each parm does at compile time:
//   nodraw      SURF_NODRAW: no draw surface, nothing reaches the renderer
//   nolightmap  SURF_NOLIGHTMAP | SURF_POINTLIGHT: no lightmap space
//   nonsolid    clears CONTENTS_SOLID (SURF_NONSOLID only marks it)
//   trans       CONTENTS_TRANSLUCENT; the brush becomes detail (no vis
//               blocking) unless it also says structural
//   structural  CONTENTS_STRUCTURAL: stays in the vis tree even when trans
//   nomarks     SURF_NOMARKS: no bullet holes or scorch marks
//   noimpact    SURF_NOIMPACT: a missile that hits it vanishes, no effect
// None of these shaders has a stage: none of them is ever drawn in game.
// qer_editorimage and qer_trans are for Radiant only (the renderers skip
// every qer_ keyword).

// Faces nobody can see: the outside of the hull, the backs of walls, the
// undersides of floors. Solid to everything, structural (it seals the map and
// blocks vis) and never drawn. Caulk every face the player cannot see.
textures/common/caulk
{
	qer_editorimage textures/common/caulk.tga
	surfaceparm nodraw
	surfaceparm nolightmap
	surfaceparm nomarks
}

// Invisible and solid to players, bullets and grenades, but detail (trans):
// it neither seals the map nor blocks vis. For hidden faces of detail brushes
// where caulk would cut away the faces behind it.
textures/common/nodraw
{
	qer_editorimage textures/common/nodraw.tga
	qer_trans 0.5
	surfaceparm nodraw
	surfaceparm nolightmap
	surfaceparm nomarks
	surfaceparm trans
}

// Invisible and not solid to anything.
textures/common/nodrawnonsolid
{
	qer_editorimage textures/common/nodrawnonsolid.tga
	qer_trans 0.4
	surfaceparm nodraw
	surfaceparm nolightmap
	surfaceparm nonsolid
	surfaceparm trans
	surfaceparm nomarks
}

// Player clip: stops players (CONTENTS_PLAYERCLIP is in MASK_PLAYERSOLID) but
// not bullets or grenades (it is not in MASK_SHOT). Smooths stairs, keeps
// players off ledges and out of corners. q3map2 makes playerclip detail.
textures/common/clip
{
	qer_editorimage textures/common/clip.tga
	qer_trans 0.4
	surfaceparm nodraw
	surfaceparm nolightmap
	surfaceparm nonsolid
	surfaceparm trans
	surfaceparm nomarks
	surfaceparm noimpact
	surfaceparm playerclip
}

// Full clip: an invisible wall that stops players AND bullets and grenades
// (plain CONTENTS_SOLID), detail so it never affects vis. Quake 3 called it
// weapclip; the name is kept for Radiant's Clips filter.
textures/common/weapclip
{
	qer_editorimage textures/common/weapclip.tga
	qer_trans 0.4
	surfaceparm nodraw
	surfaceparm nolightmap
	surfaceparm nomarks
	surfaceparm trans
}

// Every face of a trigger brush entity (trigger_multiple, trigger_hurt,
// trigger_push, trigger_teleport). The brush gets CONTENTS_TRIGGER: nothing
// collides with it, and the game's touch test (G_TouchTriggers ->
// trap_EntityContact, which traces with every content bit) still finds it.
// A brush with no content bits at all would never be touched.
textures/common/trigger
{
	qer_editorimage textures/common/trigger.tga
	qer_trans 0.5
	qer_nocarve
	surfaceparm nodraw
	surfaceparm nolightmap
	surfaceparm nomarks
	surfaceparm trigger
}

// Vis: put hint on the face of a brush that should split the BSP, and skip on
// all its other faces. Neither is solid, drawn or kept as a surface.
textures/common/hint
{
	qer_editorimage textures/common/hint.tga
	qer_trans 0.3
	qer_nocarve
	surfaceparm nodraw
	surfaceparm nolightmap
	surfaceparm nonsolid
	surfaceparm structural
	surfaceparm trans
	surfaceparm noimpact
	surfaceparm hint
}

// The other faces of a hint brush: q3map2 ignores them when it splits.
textures/common/skip
{
	qer_editorimage textures/common/skip.tga
	qer_trans 0.3
	qer_nocarve
	surfaceparm nodraw
	surfaceparm nolightmap
	surfaceparm nonsolid
	surfaceparm structural
	surfaceparm trans
	surfaceparm skip
}

// The pivot of a brush entity that turns (func_rotating, func_pendulum; it
// also sets func_bobbing's centre): one small brush of origin inside the
// entity. q3map2 reads its centre as the entity's origin and removes it.
textures/common/origin
{
	qer_editorimage textures/common/origin.tga
	qer_nocarve
	surfaceparm nodraw
	surfaceparm nolightmap
	surfaceparm nonsolid
	surfaceparm origin
}

// An area portal: a thin brush filling a doorway, in the world (q3map2
// refuses one in a brush entity), with a func_door covering it. While the
// door is shut the areas on either side are not sent to each other's players
// (g_mover.c opens and closes the portal with the door). The areas must be
// sealed from each other everywhere else, or q3map2 merges them into one.
// Put it on every face of the brush. NetRadiant-custom's q3map2 then keeps
// the largest face as the portal and says "areaportal brush with > 1
// areaportal faces"; that message is expected and harmless.
textures/common/areaportal
{
	qer_editorimage textures/common/areaportal.tga
	qer_trans 0.5
	surfaceparm nodraw
	surfaceparm nolightmap
	surfaceparm nonsolid
	surfaceparm structural
	surfaceparm trans
	surfaceparm nomarks
	surfaceparm areaportal
}

// Pits and out-of-bounds volumes: CONTENTS_NODROP. A body or item that ends
// up inside is removed instead of left there (g_client.c, g_items.c,
// g_combat.c), and in Search & Destroy a bomb dropped into it is returned
// (g_snd.c). Not solid.
textures/common/nodrop
{
	qer_editorimage textures/common/nodrop.tga
	qer_trans 0.5
	qer_nocarve
	surfaceparm nodraw
	surfaceparm nolightmap
	surfaceparm nonsolid
	surfaceparm trans
	surfaceparm nomarks
	surfaceparm nodrop
}

// Peace: an invisible climbable ladder. Player clip that is also a ladder
// (SURF_LADDER 0x8), for a ladder drawn by a model or by detail brushes:
// bullets pass through it to whatever is drawn behind. Put ladderclip on the
// ONE face the player climbs and common/clip on the brush's other faces.
// Peace attaches to a SURF_LADDER face within 4 units whose normal is within
// about 5.7 degrees of horizontal (|normal z| < 0.1): PM_LadderTrace in
// bg_pmove.c, dev/LADDERS.md.
textures/common/ladderclip
{
	qer_editorimage textures/common/ladderclip.tga
	qer_trans 0.4
	surfaceparm nodraw
	surfaceparm nolightmap
	surfaceparm nonsolid
	surfaceparm trans
	surfaceparm nomarks
	surfaceparm noimpact
	surfaceparm playerclip
	surfaceparm ladder
}

// Peace: the scale kit's reference shapes (mapping/tools/make_scalekit.py
// writes them; File, Import brings one into a map). Never drawn, never solid
// and detail, so it neither seals the map nor changes what can be seen from
// where: a piece left in a map changes nothing in the game.
textures/common/scalekit
{
	qer_editorimage textures/common/scalekit.tga
	qer_trans 0.5
	qer_nocarve
	surfaceparm nodraw
	surfaceparm nolightmap
	surfaceparm nonsolid
	surfaceparm trans
	surfaceparm nomarks
}
