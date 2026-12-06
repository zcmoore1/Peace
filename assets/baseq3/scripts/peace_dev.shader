// Peace dev materials: plain, readable surfaces for blocking out maps.
//
// Written for Peace. The images are drawn by mapping/tools/make_textures.py;
// nothing here comes from retail Quake 3.
//
// Every material is the classic two-stage shader, the lightmap times the
// image, which both renderers (opengl1 and opengl2) draw the same way and
// q3map2 lights normally. Only stock keywords are used: map, blendFunc,
// rgbGen, tcMod, skyparms and surfaceparm, plus q3map_ and qer_ keywords,
// which only q3map2 and Radiant read (both renderers skip them).
//
// At Radiant's usual texture scale of 0.5 one 128-pixel tile covers 64 units.

textures/peace_dev/floor
{
	qer_editorimage textures/peace_dev/floor.tga
	{
		map $lightmap
		rgbGen identity
	}
	{
		map textures/peace_dev/floor.tga
		blendFunc GL_DST_COLOR GL_ZERO
		rgbGen identity
	}
}

textures/peace_dev/wall
{
	qer_editorimage textures/peace_dev/wall.tga
	{
		map $lightmap
		rgbGen identity
	}
	{
		map textures/peace_dev/wall.tga
		blendFunc GL_DST_COLOR GL_ZERO
		rgbGen identity
	}
}

textures/peace_dev/ceiling
{
	qer_editorimage textures/peace_dev/ceiling.tga
	{
		map $lightmap
		rgbGen identity
	}
	{
		map textures/peace_dev/ceiling.tga
		blendFunc GL_DST_COLOR GL_ZERO
		rgbGen identity
	}
}

// A wooden crate side. The diagonal brace runs corner to corner, so fit one
// tile to a face (Radiant: Fit) for a whole crate.
textures/peace_dev/crate
{
	qer_editorimage textures/peace_dev/crate.tga
	{
		map $lightmap
		rgbGen identity
	}
	{
		map textures/peace_dev/crate.tga
		blendFunc GL_DST_COLOR GL_ZERO
		rgbGen identity
	}
}

// Hazard stripes for edges, steps and ledges (128 x 64).
textures/peace_dev/trim
{
	qer_editorimage textures/peace_dev/trim.tga
	{
		map $lightmap
		rgbGen identity
	}
	{
		map textures/peace_dev/trim.tga
		blendFunc GL_DST_COLOR GL_ZERO
		rgbGen identity
	}
}

// A visible, climbable ladder (64 x 128: rails and a rung every 16 units at
// scale 0.5). surfaceparm ladder is SURF_LADDER (0x8), which Peace's
// PM_LadderTrace climbs. Put it on the ONE face the player climbs, which must
// be within about 5.7 degrees of vertical (|normal z| < 0.1); use other
// materials on the brush's other faces. For a ladder drawn by a model, use
// textures/common/ladderclip instead.
textures/peace_dev/ladder
{
	qer_editorimage textures/peace_dev/ladder.tga
	surfaceparm ladder
	{
		map $lightmap
		rgbGen identity
	}
	{
		map textures/peace_dev/ladder.tga
		blendFunc GL_DST_COLOR GL_ZERO
		rgbGen identity
	}
}

// Search & Destroy bomb site markers for the floor: a big A (orange) and B
// (cyan), the colours of peace_sd. Decoration only: the site itself is a
// peace_bombsite entity (g_snd.c). Fit one tile to the pad.
textures/peace_dev/site_a
{
	qer_editorimage textures/peace_dev/site_a.tga
	{
		map $lightmap
		rgbGen identity
	}
	{
		map textures/peace_dev/site_a.tga
		blendFunc GL_DST_COLOR GL_ZERO
		rgbGen identity
	}
}

textures/peace_dev/site_b
{
	qer_editorimage textures/peace_dev/site_b.tga
	{
		map $lightmap
		rgbGen identity
	}
	{
		map textures/peace_dev/site_b.tga
		blendFunc GL_DST_COLOR GL_ZERO
		rgbGen identity
	}
}

// Daylight sky. Put it on the inside faces of the brushes that close the map
// above (and around) the playable space: sky faces seal the map like walls.
// q3map2 lights the map from it: a warm sun from the south-east, 50 degrees
// up (q3map_sunExt: colour, intensity, azimuth, elevation, then a 2 degree
// spread over 16 samples for soft shadow edges), plus blue fill light from
// the whole dome (q3map_skyLight: intensity, iterations; its colour is the
// image's average). No retail sky images: the sky is one seamless cloud
// layer (skyparms with no far box) that drifts slowly.
textures/peace_dev/sky
{
	qer_editorimage textures/peace_dev/sky.tga
	surfaceparm sky
	surfaceparm noimpact
	surfaceparm nolightmap
	surfaceparm nomarks
	q3map_sunExt 1 0.95 0.85 100 315 50 2 16
	q3map_skyLight 300 4
	skyparms - 512 -
	{
		map textures/peace_dev/sky.tga
		tcMod scale 3 3
		tcMod scroll 0.004 0.002
		rgbGen identityLighting
	}
}

textures/peace_dev/brick
{
	qer_editorimage textures/peace_dev/brick.tga
	{
		map $lightmap
		rgbGen identity
	}
	{
		map textures/peace_dev/brick.tga
		blendFunc GL_DST_COLOR GL_ZERO
		rgbGen identity
	}
}

textures/peace_dev/concrete
{
	qer_editorimage textures/peace_dev/concrete.tga
	{
		map $lightmap
		rgbGen identity
	}
	{
		map textures/peace_dev/concrete.tga
		blendFunc GL_DST_COLOR GL_ZERO
		rgbGen identity
	}
}

textures/peace_dev/metal
{
	qer_editorimage textures/peace_dev/metal.tga
	{
		map $lightmap
		rgbGen identity
	}
	{
		map textures/peace_dev/metal.tga
		blendFunc GL_DST_COLOR GL_ZERO
		rgbGen identity
	}
}

textures/peace_dev/clay
{
	qer_editorimage textures/peace_dev/clay.tga
	{
		map $lightmap
		rgbGen identity
	}
	{
		map textures/peace_dev/clay.tga
		blendFunc GL_DST_COLOR GL_ZERO
		rgbGen identity
	}
}
