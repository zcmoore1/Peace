/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.

This file is part of Quake III Arena source code.

Quake III Arena source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

Quake III Arena source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Quake III Arena source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/
//
// cg_weapons.c -- events and effects dealing with weapons
#include "cg_local.h"

/*
==========================
CG_MachineGunEjectBrass
==========================
*/
static void CG_MachineGunEjectBrass( centity_t *cent ) {
	localEntity_t	*le;
	refEntity_t		*re;
	vec3_t			velocity, xvelocity;
	vec3_t			offset, xoffset;
	float			waterScale = 1.0f;
	vec3_t			v[3];

	if ( cg_brassTime.integer <= 0 ) {
		return;
	}

	le = CG_AllocLocalEntity();
	re = &le->refEntity;

	velocity[0] = 0;
	velocity[1] = -50 + 40 * crandom();
	velocity[2] = 100 + 50 * crandom();

	le->leType = LE_FRAGMENT;
	le->startTime = cg.time;
	le->endTime = le->startTime + cg_brassTime.integer + ( cg_brassTime.integer / 4 ) * random();

	le->pos.trType = TR_GRAVITY;
	le->pos.trTime = cg.time - (rand()&15);

	AnglesToAxis( cent->lerpAngles, v );

	offset[0] = 8;
	offset[1] = -4;
	offset[2] = 24;

	xoffset[0] = offset[0] * v[0][0] + offset[1] * v[1][0] + offset[2] * v[2][0];
	xoffset[1] = offset[0] * v[0][1] + offset[1] * v[1][1] + offset[2] * v[2][1];
	xoffset[2] = offset[0] * v[0][2] + offset[1] * v[1][2] + offset[2] * v[2][2];
	VectorAdd( cent->lerpOrigin, xoffset, re->origin );

	VectorCopy( re->origin, le->pos.trBase );

	if ( CG_PointContents( re->origin, -1 ) & CONTENTS_WATER ) {
		waterScale = 0.10f;
	}

	xvelocity[0] = velocity[0] * v[0][0] + velocity[1] * v[1][0] + velocity[2] * v[2][0];
	xvelocity[1] = velocity[0] * v[0][1] + velocity[1] * v[1][1] + velocity[2] * v[2][1];
	xvelocity[2] = velocity[0] * v[0][2] + velocity[1] * v[1][2] + velocity[2] * v[2][2];
	VectorScale( xvelocity, waterScale, le->pos.trDelta );

	AxisCopy( axisDefault, re->axis );
	re->hModel = cgs.media.machinegunBrassModel;

	le->bounceFactor = 0.4 * waterScale;

	le->angles.trType = TR_LINEAR;
	le->angles.trTime = cg.time;
	le->angles.trBase[0] = rand()&31;
	le->angles.trBase[1] = rand()&31;
	le->angles.trBase[2] = rand()&31;
	le->angles.trDelta[0] = 2;
	le->angles.trDelta[1] = 1;
	le->angles.trDelta[2] = 0;

	le->leFlags = LEF_TUMBLE;
	le->leBounceSoundType = LEBS_BRASS;
	le->leMarkType = LEMT_NONE;
}

/*
==========================
CG_ShotgunEjectBrass
==========================
*/
static void CG_ShotgunEjectBrass( centity_t *cent ) {
	localEntity_t	*le;
	refEntity_t		*re;
	vec3_t			velocity, xvelocity;
	vec3_t			offset, xoffset;
	vec3_t			v[3];
	int				i;

	if ( cg_brassTime.integer <= 0 ) {
		return;
	}

	for ( i = 0; i < 2; i++ ) {
		float	waterScale = 1.0f;

		le = CG_AllocLocalEntity();
		re = &le->refEntity;

		velocity[0] = 60 + 60 * crandom();
		if ( i == 0 ) {
			velocity[1] = 40 + 10 * crandom();
		} else {
			velocity[1] = -40 + 10 * crandom();
		}
		velocity[2] = 100 + 50 * crandom();

		le->leType = LE_FRAGMENT;
		le->startTime = cg.time;
		le->endTime = le->startTime + cg_brassTime.integer*3 + cg_brassTime.integer * random();

		le->pos.trType = TR_GRAVITY;
		le->pos.trTime = cg.time;

		AnglesToAxis( cent->lerpAngles, v );

		offset[0] = 8;
		offset[1] = 0;
		offset[2] = 24;

		xoffset[0] = offset[0] * v[0][0] + offset[1] * v[1][0] + offset[2] * v[2][0];
		xoffset[1] = offset[0] * v[0][1] + offset[1] * v[1][1] + offset[2] * v[2][1];
		xoffset[2] = offset[0] * v[0][2] + offset[1] * v[1][2] + offset[2] * v[2][2];
		VectorAdd( cent->lerpOrigin, xoffset, re->origin );
		VectorCopy( re->origin, le->pos.trBase );
		if ( CG_PointContents( re->origin, -1 ) & CONTENTS_WATER ) {
			waterScale = 0.10f;
		}

		xvelocity[0] = velocity[0] * v[0][0] + velocity[1] * v[1][0] + velocity[2] * v[2][0];
		xvelocity[1] = velocity[0] * v[0][1] + velocity[1] * v[1][1] + velocity[2] * v[2][1];
		xvelocity[2] = velocity[0] * v[0][2] + velocity[1] * v[1][2] + velocity[2] * v[2][2];
		VectorScale( xvelocity, waterScale, le->pos.trDelta );

		AxisCopy( axisDefault, re->axis );
		re->hModel = cgs.media.shotgunBrassModel;
		le->bounceFactor = 0.3f;

		le->angles.trType = TR_LINEAR;
		le->angles.trTime = cg.time;
		le->angles.trBase[0] = rand()&31;
		le->angles.trBase[1] = rand()&31;
		le->angles.trBase[2] = rand()&31;
		le->angles.trDelta[0] = 1;
		le->angles.trDelta[1] = 0.5;
		le->angles.trDelta[2] = 0;

		le->leFlags = LEF_TUMBLE;
		le->leBounceSoundType = LEBS_BRASS;
		le->leMarkType = LEMT_NONE;
	}
}


#ifdef MISSIONPACK
/*
==========================
CG_NailgunEjectBrass
==========================
*/
static void CG_NailgunEjectBrass( centity_t *cent ) {
	localEntity_t	*smoke;
	vec3_t			origin;
	vec3_t			v[3];
	vec3_t			offset;
	vec3_t			xoffset;
	vec3_t			up;

	AnglesToAxis( cent->lerpAngles, v );

	offset[0] = 0;
	offset[1] = -12;
	offset[2] = 24;

	xoffset[0] = offset[0] * v[0][0] + offset[1] * v[1][0] + offset[2] * v[2][0];
	xoffset[1] = offset[0] * v[0][1] + offset[1] * v[1][1] + offset[2] * v[2][1];
	xoffset[2] = offset[0] * v[0][2] + offset[1] * v[1][2] + offset[2] * v[2][2];
	VectorAdd( cent->lerpOrigin, xoffset, origin );

	VectorSet( up, 0, 0, 64 );

	smoke = CG_SmokePuff( origin, up, 32, 1, 1, 1, 0.33f, 700, cg.time, 0, 0, cgs.media.smokePuffShader );
	// use the optimized local entity add
	smoke->leType = LE_SCALE_FADE;
}
#endif


/*
==========================
CG_RailTrail
==========================
*/
void CG_RailTrail (clientInfo_t *ci, vec3_t start, vec3_t end) {
	vec3_t axis[36], move, move2, vec, temp;
	float  len;
	int    i, j, skip;
 
	localEntity_t *le;
	refEntity_t   *re;
 
#define RADIUS   4
#define ROTATION 1
#define SPACING  5
 
	start[2] -= 4;
 
	le = CG_AllocLocalEntity();
	re = &le->refEntity;
 
	le->leType = LE_FADE_RGB;
	le->startTime = cg.time;
	le->endTime = cg.time + cg_railTrailTime.value;
	le->lifeRate = 1.0 / (le->endTime - le->startTime);
 
	re->shaderTime = cg.time / 1000.0f;
	re->reType = RT_RAIL_CORE;
	re->customShader = cgs.media.railCoreShader;
 
	VectorCopy(start, re->origin);
	VectorCopy(end, re->oldorigin);
 
	re->shaderRGBA[0] = ci->color1[0] * 255;
	re->shaderRGBA[1] = ci->color1[1] * 255;
	re->shaderRGBA[2] = ci->color1[2] * 255;
	re->shaderRGBA[3] = 255;

	le->color[0] = ci->color1[0] * 0.75;
	le->color[1] = ci->color1[1] * 0.75;
	le->color[2] = ci->color1[2] * 0.75;
	le->color[3] = 1.0f;

	AxisClear( re->axis );
 
	if (cg_oldRail.integer)
	{
		// nudge down a bit so it isn't exactly in center
		re->origin[2] -= 8;
		re->oldorigin[2] -= 8;
		return;
	}

	VectorCopy (start, move);
	VectorSubtract (end, start, vec);
	len = VectorNormalize (vec);
	PerpendicularVector(temp, vec);
	for (i = 0 ; i < 36; i++)
	{
		RotatePointAroundVector(axis[i], vec, temp, i * 10);//banshee 2.4 was 10
	}

	VectorMA(move, 20, vec, move);
	VectorScale (vec, SPACING, vec);

	skip = -1;
 
	j = 18;
	for (i = 0; i < len; i += SPACING)
	{
		if (i != skip)
		{
			skip = i + SPACING;
			le = CG_AllocLocalEntity();
			re = &le->refEntity;
			le->leFlags = LEF_PUFF_DONT_SCALE;
			le->leType = LE_MOVE_SCALE_FADE;
			le->startTime = cg.time;
			le->endTime = cg.time + (i>>1) + 600;
			le->lifeRate = 1.0 / (le->endTime - le->startTime);

			re->shaderTime = cg.time / 1000.0f;
			re->reType = RT_SPRITE;
			re->radius = 1.1f;
			re->customShader = cgs.media.railRingsShader;

			re->shaderRGBA[0] = ci->color2[0] * 255;
			re->shaderRGBA[1] = ci->color2[1] * 255;
			re->shaderRGBA[2] = ci->color2[2] * 255;
			re->shaderRGBA[3] = 255;

			le->color[0] = ci->color2[0] * 0.75;
			le->color[1] = ci->color2[1] * 0.75;
			le->color[2] = ci->color2[2] * 0.75;
			le->color[3] = 1.0f;

			le->pos.trType = TR_LINEAR;
			le->pos.trTime = cg.time;

			VectorCopy( move, move2);
			VectorMA(move2, RADIUS , axis[j], move2);
			VectorCopy(move2, le->pos.trBase);

			le->pos.trDelta[0] = axis[j][0]*6;
			le->pos.trDelta[1] = axis[j][1]*6;
			le->pos.trDelta[2] = axis[j][2]*6;
		}

		VectorAdd (move, vec, move);

		j = (j + ROTATION) % 36;
	}
}

/*
==========================
CG_RocketTrail
==========================
*/
static void CG_RocketTrail( centity_t *ent, const weaponInfo_t *wi ) {
	int		step;
	vec3_t	origin, lastPos;
	int		t;
	int		startTime, contents;
	int		lastContents;
	entityState_t	*es;
	vec3_t	up;
	localEntity_t	*smoke;

	if ( cg_noProjectileTrail.integer ) {
		return;
	}

	up[0] = 0;
	up[1] = 0;
	up[2] = 0;

	step = 50;

	es = &ent->currentState;
	startTime = ent->trailTime;
	t = step * ( (startTime + step) / step );

	BG_EvaluateTrajectory( &es->pos, cg.time, origin );
	contents = CG_PointContents( origin, -1 );

	// if object (e.g. grenade) is stationary, don't toss up smoke
	if ( es->pos.trType == TR_STATIONARY ) {
		ent->trailTime = cg.time;
		return;
	}

	BG_EvaluateTrajectory( &es->pos, ent->trailTime, lastPos );
	lastContents = CG_PointContents( lastPos, -1 );

	ent->trailTime = cg.time;

	if ( contents & ( CONTENTS_WATER | CONTENTS_SLIME | CONTENTS_LAVA ) ) {
		if ( contents & lastContents & CONTENTS_WATER ) {
			CG_BubbleTrail( lastPos, origin, 8 );
		}
		return;
	}

	for ( ; t <= ent->trailTime ; t += step ) {
		BG_EvaluateTrajectory( &es->pos, t, lastPos );

		smoke = CG_SmokePuff( lastPos, up, 
					  wi->trailRadius, 
					  1, 1, 1, 0.33f,
					  wi->wiTrailTime, 
					  t,
					  0,
					  0, 
					  cgs.media.smokePuffShader );
		// use the optimized local entity add
		smoke->leType = LE_SCALE_FADE;
	}

}

#ifdef MISSIONPACK
/*
==========================
CG_NailTrail
==========================
*/
static void CG_NailTrail( centity_t *ent, const weaponInfo_t *wi ) {
	int		step;
	vec3_t	origin, lastPos;
	int		t;
	int		startTime, contents;
	int		lastContents;
	entityState_t	*es;
	vec3_t	up;
	localEntity_t	*smoke;

	if ( cg_noProjectileTrail.integer ) {
		return;
	}

	up[0] = 0;
	up[1] = 0;
	up[2] = 0;

	step = 50;

	es = &ent->currentState;
	startTime = ent->trailTime;
	t = step * ( (startTime + step) / step );

	BG_EvaluateTrajectory( &es->pos, cg.time, origin );
	contents = CG_PointContents( origin, -1 );

	// if object (e.g. grenade) is stationary, don't toss up smoke
	if ( es->pos.trType == TR_STATIONARY ) {
		ent->trailTime = cg.time;
		return;
	}

	BG_EvaluateTrajectory( &es->pos, ent->trailTime, lastPos );
	lastContents = CG_PointContents( lastPos, -1 );

	ent->trailTime = cg.time;

	if ( contents & ( CONTENTS_WATER | CONTENTS_SLIME | CONTENTS_LAVA ) ) {
		if ( contents & lastContents & CONTENTS_WATER ) {
			CG_BubbleTrail( lastPos, origin, 8 );
		}
		return;
	}

	for ( ; t <= ent->trailTime ; t += step ) {
		BG_EvaluateTrajectory( &es->pos, t, lastPos );

		smoke = CG_SmokePuff( lastPos, up, 
					  wi->trailRadius, 
					  1, 1, 1, 0.33f,
					  wi->wiTrailTime, 
					  t,
					  0,
					  0, 
					  cgs.media.nailPuffShader );
		// use the optimized local entity add
		smoke->leType = LE_SCALE_FADE;
	}

}
#endif

/*
==========================
CG_PlasmaTrail
==========================
*/
static void CG_PlasmaTrail( centity_t *cent, const weaponInfo_t *wi ) {
	localEntity_t	*le;
	refEntity_t		*re;
	entityState_t	*es;
	vec3_t			velocity, xvelocity, origin;
	vec3_t			offset, xoffset;
	vec3_t			v[3];

	float	waterScale = 1.0f;

	if ( cg_noProjectileTrail.integer || cg_oldPlasma.integer ) {
		return;
	}

	es = &cent->currentState;

	BG_EvaluateTrajectory( &es->pos, cg.time, origin );

	le = CG_AllocLocalEntity();
	re = &le->refEntity;

	velocity[0] = 60 - 120 * crandom();
	velocity[1] = 40 - 80 * crandom();
	velocity[2] = 100 - 200 * crandom();

	le->leType = LE_MOVE_SCALE_FADE;
	le->leFlags = LEF_TUMBLE;
	le->leBounceSoundType = LEBS_NONE;
	le->leMarkType = LEMT_NONE;

	le->startTime = cg.time;
	le->endTime = le->startTime + 600;

	le->pos.trType = TR_GRAVITY;
	le->pos.trTime = cg.time;

	AnglesToAxis( cent->lerpAngles, v );

	offset[0] = 2;
	offset[1] = 2;
	offset[2] = 2;

	xoffset[0] = offset[0] * v[0][0] + offset[1] * v[1][0] + offset[2] * v[2][0];
	xoffset[1] = offset[0] * v[0][1] + offset[1] * v[1][1] + offset[2] * v[2][1];
	xoffset[2] = offset[0] * v[0][2] + offset[1] * v[1][2] + offset[2] * v[2][2];

	VectorAdd( origin, xoffset, re->origin );
	VectorCopy( re->origin, le->pos.trBase );

	if ( CG_PointContents( re->origin, -1 ) & CONTENTS_WATER ) {
		waterScale = 0.10f;
	}

	xvelocity[0] = velocity[0] * v[0][0] + velocity[1] * v[1][0] + velocity[2] * v[2][0];
	xvelocity[1] = velocity[0] * v[0][1] + velocity[1] * v[1][1] + velocity[2] * v[2][1];
	xvelocity[2] = velocity[0] * v[0][2] + velocity[1] * v[1][2] + velocity[2] * v[2][2];
	VectorScale( xvelocity, waterScale, le->pos.trDelta );

	AxisCopy( axisDefault, re->axis );
	re->shaderTime = cg.time / 1000.0f;
	re->reType = RT_SPRITE;
	re->radius = 0.25f;
	re->customShader = cgs.media.railRingsShader;
	le->bounceFactor = 0.3f;

	re->shaderRGBA[0] = wi->flashDlightColor[0] * 63;
	re->shaderRGBA[1] = wi->flashDlightColor[1] * 63;
	re->shaderRGBA[2] = wi->flashDlightColor[2] * 63;
	re->shaderRGBA[3] = 63;

	le->color[0] = wi->flashDlightColor[0] * 0.2;
	le->color[1] = wi->flashDlightColor[1] * 0.2;
	le->color[2] = wi->flashDlightColor[2] * 0.2;
	le->color[3] = 0.25f;

	le->angles.trType = TR_LINEAR;
	le->angles.trTime = cg.time;
	le->angles.trBase[0] = rand()&31;
	le->angles.trBase[1] = rand()&31;
	le->angles.trBase[2] = rand()&31;
	le->angles.trDelta[0] = 1;
	le->angles.trDelta[1] = 0.5;
	le->angles.trDelta[2] = 0;

}
/*
==========================
CG_GrappleTrail
==========================
*/
void CG_GrappleTrail( centity_t *ent, const weaponInfo_t *wi ) {
	vec3_t	origin;
	entityState_t	*es;
	vec3_t			forward, up;
	refEntity_t		beam;

	es = &ent->currentState;

	BG_EvaluateTrajectory( &es->pos, cg.time, origin );
	ent->trailTime = cg.time;

	memset( &beam, 0, sizeof( beam ) );
	//FIXME adjust for muzzle position
	VectorCopy ( cg_entities[ ent->currentState.otherEntityNum ].lerpOrigin, beam.origin );
	beam.origin[2] += DEFAULT_VIEWHEIGHT;
	AngleVectors( cg_entities[ ent->currentState.otherEntityNum ].lerpAngles, forward, NULL, up );
	VectorMA( beam.origin, -6, up, beam.origin );
	VectorCopy( origin, beam.oldorigin );

	if (Distance( beam.origin, beam.oldorigin ) < 64 )
		return; // Don't draw if close

	beam.reType = RT_LIGHTNING;
	beam.customShader = cgs.media.lightningShader;

	AxisClear( beam.axis );
	beam.shaderRGBA[0] = 0xff;
	beam.shaderRGBA[1] = 0xff;
	beam.shaderRGBA[2] = 0xff;
	beam.shaderRGBA[3] = 0xff;
	trap_R_AddRefEntityToScene( &beam );
}

/*
==========================
CG_GrenadeTrail
==========================
*/
static void CG_GrenadeTrail( centity_t *ent, const weaponInfo_t *wi ) {
	CG_RocketTrail( ent, wi );
}


// First-person viewmodels: arms and gun skinned into one IQM, with a clip table
// of the same name beside it. Positional - one entry per weapon in enum order,
// "" for a weapon that has none. Paths carry no extension: ".iqm" is the model
// and ".cfg" the clip table.
static const char *cg_viewModelBase[WP_NUM_WEAPONS] = {
	"",									// WP_NONE
	"",									// WP_GAUNTLET
	"",									// WP_MACHINEGUN
	"models/weapons2/spas12/view",		// WP_SHOTGUN
	"",									// WP_GRENADE_LAUNCHER
	"",									// WP_ROCKET_LAUNCHER
	"",									// WP_LIGHTNING
	"",									// WP_RAILGUN
	"",									// WP_PLASMAGUN
	"",									// WP_BFG
	"",									// WP_GRAPPLING_HOOK
#ifdef MISSIONPACK
	"", "", "",
#endif
	"",									// WP_KNIFE
	"",									// WP_FRAG
	"",                                 // WP_FLASH
	"",                                 // WP_SEMTEX (procedural MD3 hand pose)
	"models/weapons2/m40a3/view",         // WP_M40A3
	"",                                 // WP_THROWING_KNIFE (MD3 hand and tagged knife)
	"",                                 // WP_TACTICAL_INSERTION (placeholder: the flash's legacy hands and grenade)
	"models/weapons2/m16/view",          // WP_M16
	"models/weapons2/m16/masterkey",     // WP_MASTERKEY (the same gun, its underbarrel mode)
	"models/weapons2/g19/view"           // WP_G19
};

/*
MW2's pullbackSound and pullbackSoundPlayer (WeaponDef +0x64/+0x68), from the
IW4 dump: frag_grenade_mp, flash_grenade_mp, semtex_mp and flare_mp have a
world pullback (their pin, or the flare's lift); throwingknife_mp has none,
and no offhand has a first-person one. Peace keeps each under its MW2 alias
name and plays it only if the sound is there (none ships yet). Word-only, as
q3asm needs.
*/
static const struct { int weapon; const char *world; } cg_pullbackSounds[] = {
	{ WP_FRAG,               "sound/weapons/offhand/weap_fraggrenade_pin.wav" },
	{ WP_FLASH,              "sound/weapons/offhand/weap_flashgrenade_pin.wav" },
	{ WP_SEMTEX,             "sound/weapons/offhand/weap_semtexgrenade_pin.wav" },
	{ WP_TACTICAL_INSERTION, "sound/weapons/offhand/tactical_insert_flare_lift_npc.wav" }
};

// A sound only if its file is there: a missing one is no sound, not a warning.
static sfxHandle_t CG_RegisterSoundIfPresent( const char *path ) {
	fileHandle_t f = 0;
	int length = trap_FS_FOpenFile( path, &f, FS_READ );
	if ( length <= 0 ) {
		if ( length == 0 && f ) trap_FS_FCloseFile( f );
		return 0;
	}
	trap_FS_FCloseFile( f );
	return trap_S_RegisterSound( path, qfalse );
}

/*
=================
CG_RegisterWeapon

The server says this item is used on this level
=================
*/
void CG_RegisterWeapon( int weaponNum ) {
	weaponInfo_t	*weaponInfo;
	gitem_t			*item, *ammo;
	char			path[MAX_QPATH];
	const char		*handClips = NULL;
	vec3_t			mins, maxs;
	int				i;

	weaponInfo = &cg_weapons[weaponNum];

	if ( weaponNum == 0 ) {
		return;
	}

	if ( weaponInfo->registered ) {
		return;
	}

	memset( weaponInfo, 0, sizeof( *weaponInfo ) );
	weaponInfo->registered = qtrue;

	for ( item = bg_itemlist + 1 ; item->classname ; item++ ) {
		if ( item->giType == IT_WEAPON && item->giTag == weaponNum ) {
			weaponInfo->item = item;
			break;
		}
	}
	if ( !item->classname ) {
		CG_Error( "Couldn't find weapon %i", weaponNum );
	}
	CG_RegisterItemVisuals( item - bg_itemlist );

	// load cmodel before model so filecache works
	weaponInfo->weaponModel = trap_R_RegisterModel( item->world_model[0] );

	// calc midpoint for rotation
	trap_R_ModelBounds( weaponInfo->weaponModel, mins, maxs );
	for ( i = 0 ; i < 3 ; i++ ) {
		weaponInfo->weaponMidpoint[i] = mins[i] + 0.5 * ( maxs[i] - mins[i] );
	}

	weaponInfo->weaponIcon = trap_R_RegisterShader( item->icon );
	weaponInfo->ammoIcon = trap_R_RegisterShader( item->icon );

	for ( ammo = bg_itemlist + 1 ; ammo->classname ; ammo++ ) {
		if ( ammo->giType == IT_AMMO && ammo->giTag == weaponNum ) {
			break;
		}
	}
	if ( ammo->classname && ammo->world_model[0] ) {
		weaponInfo->ammoModel = trap_R_RegisterModel( ammo->world_model[0] );
	}

	COM_StripExtension( item->world_model[0], path, sizeof(path) );
	Q_strcat( path, sizeof(path), "_flash.md3" );
	weaponInfo->flashModel = trap_R_RegisterModel( path );

	COM_StripExtension( item->world_model[0], path, sizeof(path) );
	Q_strcat( path, sizeof(path), "_barrel.md3" );
	weaponInfo->barrelModel = trap_R_RegisterModel( path );

	COM_StripExtension( item->world_model[0], path, sizeof(path) );
	Q_strcat( path, sizeof(path), "_hand.md3" );
	weaponInfo->handsModel = trap_R_RegisterModel( path );

	if ( !weaponInfo->handsModel ) {
		weaponInfo->handsModel = trap_R_RegisterModel( "models/weapons2/shotgun/shotgun_hand.md3" );
	}

	// Optional CoD-style viewmodel: arms and gun exported together as one
	// skinned IQM. Named per weapon rather than derived from the world model,
	// because the folder belongs to the MODEL and not to the weapon slot - the
	// SPAS fills the shotgun slot today, and its material strings are baked to
	// models/weapons2/spas12 inside the IQM itself. An empty entry means the
	// weapon has no viewmodel and takes the stock hands-parents-the-gun path.
	if ( cg_viewModelBase[weaponNum][0] ) {
		Com_sprintf( path, sizeof(path), "%s.iqm", cg_viewModelBase[weaponNum] );
		weaponInfo->viewModel = trap_R_RegisterModel( path );
	}

	for ( i = 0; i < ARRAY_LEN( cg_pullbackSounds ); i++ ) {
		if ( cg_pullbackSounds[i].weapon == weaponNum ) {
			weaponInfo->pullbackSound = CG_RegisterSoundIfPresent( cg_pullbackSounds[i].world );
		}
	}

	switch ( weaponNum ) {
	case WP_G19:
		weaponInfo->knifeModel[0] = trap_R_RegisterModel("models/weapons2/g19/knife.iqm");
		weaponInfo->knifeModel[1] = trap_R_RegisterModel("models/weapons2/g19/knife_semi.iqm");
		weaponInfo->knifeModel[2] = trap_R_RegisterModel("models/weapons2/g19/knife_auto.iqm");
		weaponInfo->selectorModel[0] = trap_R_RegisterModel("models/weapons2/g19/semi.iqm");
		weaponInfo->selectorModel[1] = trap_R_RegisterModel("models/weapons2/g19/auto.iqm");
		weaponInfo->flashSound[0] = trap_S_RegisterSound("sound/weapons/g19/fire.wav", qfalse);
		weaponInfo->flashModel = trap_R_RegisterModel("models/weapons2/m40a3/world_flash.md3");
		MAKERGB( weaponInfo->flashDlightColor, 1, .8f, .45f );
		cgs.media.bulletExplosionShader = trap_R_RegisterShader("bulletExplosion");
		break;
	case WP_M40A3:
		MAKERGB( weaponInfo->flashDlightColor, 1, 0.8f, 0.45f );
		weaponInfo->flashSound[0] = trap_S_RegisterSound("sound/weapons/m40a3/fire.wav", qfalse);
		cgs.media.bulletExplosionShader = trap_R_RegisterShader("bulletExplosion");
		break;
	case WP_SEMTEX:
		weaponInfo->missileModel = weaponInfo->weaponModel;
		weaponInfo->flashModel = 0;
		weaponInfo->barrelModel = 0;
		cgs.media.grenadeExplosionShader = trap_R_RegisterShader("grenadeExplosion");
		break;
	case WP_THROWING_KNIFE:
		// +X is the blade tip, matching the server's flight/stick orientation.
		weaponInfo->missileModel = weaponInfo->weaponModel;
		weaponInfo->flashModel = 0;
		weaponInfo->barrelModel = 0;
		handClips = "models/weapons2/throwingknife/throw.cfg";
		break;
	case WP_KNIFE:
		// The same blade and hand, with a horizontal melee motion. No gun flash.
		weaponInfo->flashModel = weaponInfo->barrelModel = 0;
		handClips = "models/weapons2/throwingknife/melee.cfg";
		break;
	case WP_TACTICAL_INSERTION:
		// Placeholder art until the flare lands: the planted TI is drawn with
		// its item model (the flash's grenade). CG_Missile adds its glow.
		weaponInfo->missileModel = weaponInfo->weaponModel;
		weaponInfo->flashModel = 0;
		weaponInfo->barrelModel = 0;
		break;
	case WP_GAUNTLET:
		MAKERGB( weaponInfo->flashDlightColor, 0.6f, 0.6f, 1.0f );
		weaponInfo->firingSound = trap_S_RegisterSound( "sound/weapons/melee/fstrun.wav", qfalse );
		weaponInfo->flashSound[0] = trap_S_RegisterSound( "sound/weapons/melee/fstatck.wav", qfalse );
		break;

	case WP_LIGHTNING:
		MAKERGB( weaponInfo->flashDlightColor, 0.6f, 0.6f, 1.0f );
		weaponInfo->readySound = trap_S_RegisterSound( "sound/weapons/melee/fsthum.wav", qfalse );
		weaponInfo->firingSound = trap_S_RegisterSound( "sound/weapons/lightning/lg_hum.wav", qfalse );

		weaponInfo->flashSound[0] = trap_S_RegisterSound( "sound/weapons/lightning/lg_fire.wav", qfalse );
		cgs.media.lightningShader = trap_R_RegisterShader( "lightningBoltNew");
		cgs.media.lightningExplosionModel = trap_R_RegisterModel( "models/weaphits/crackle.md3" );
		cgs.media.sfx_lghit1 = trap_S_RegisterSound( "sound/weapons/lightning/lg_hit.wav", qfalse );
		cgs.media.sfx_lghit2 = trap_S_RegisterSound( "sound/weapons/lightning/lg_hit2.wav", qfalse );
		cgs.media.sfx_lghit3 = trap_S_RegisterSound( "sound/weapons/lightning/lg_hit3.wav", qfalse );

		break;

	case WP_GRAPPLING_HOOK:
		MAKERGB( weaponInfo->flashDlightColor, 0.6f, 0.6f, 1.0f );
		weaponInfo->missileModel = trap_R_RegisterModel( "models/ammo/rocket/rocket.md3" );
		weaponInfo->missileTrailFunc = CG_GrappleTrail;
		weaponInfo->missileDlight = 200;
		MAKERGB( weaponInfo->missileDlightColor, 1, 0.75f, 0 );
		weaponInfo->readySound = trap_S_RegisterSound( "sound/weapons/melee/fsthum.wav", qfalse );
		weaponInfo->firingSound = trap_S_RegisterSound( "sound/weapons/melee/fstrun.wav", qfalse );
		cgs.media.lightningShader = trap_R_RegisterShader( "lightningBoltNew");
		break;

#ifdef MISSIONPACK
	case WP_CHAINGUN:
		weaponInfo->firingSound = trap_S_RegisterSound( "sound/weapons/vulcan/wvulfire.wav", qfalse );
		MAKERGB( weaponInfo->flashDlightColor, 1, 1, 0 );
		weaponInfo->flashSound[0] = trap_S_RegisterSound( "sound/weapons/vulcan/vulcanf1b.wav", qfalse );
		weaponInfo->flashSound[1] = trap_S_RegisterSound( "sound/weapons/vulcan/vulcanf2b.wav", qfalse );
		weaponInfo->flashSound[2] = trap_S_RegisterSound( "sound/weapons/vulcan/vulcanf3b.wav", qfalse );
		weaponInfo->flashSound[3] = trap_S_RegisterSound( "sound/weapons/vulcan/vulcanf4b.wav", qfalse );
		weaponInfo->ejectBrassFunc = CG_MachineGunEjectBrass;
		cgs.media.bulletExplosionShader = trap_R_RegisterShader( "bulletExplosion" );
		break;
#endif

	case WP_MACHINEGUN:
	case WP_M16:
		MAKERGB( weaponInfo->flashDlightColor, 1, 1, 0 );
		weaponInfo->flashSound[0] = trap_S_RegisterSound( "sound/weapons/machinegun/machgf1b.wav", qfalse );
		weaponInfo->flashSound[1] = trap_S_RegisterSound( "sound/weapons/machinegun/machgf2b.wav", qfalse );
		weaponInfo->flashSound[2] = trap_S_RegisterSound( "sound/weapons/machinegun/machgf3b.wav", qfalse );
		weaponInfo->flashSound[3] = trap_S_RegisterSound( "sound/weapons/machinegun/machgf4b.wav", qfalse );
		weaponInfo->ejectBrassFunc = CG_MachineGunEjectBrass;
		cgs.media.bulletExplosionShader = trap_R_RegisterShader( "bulletExplosion" );
		break;

	case WP_SHOTGUN:
	case WP_MASTERKEY:
		MAKERGB( weaponInfo->flashDlightColor, 1, 1, 0 );
		weaponInfo->flashSound[0] = trap_S_RegisterSound( "sound/weapons/shotgun/sshotf1b.wav", qfalse );
		weaponInfo->ejectBrassFunc = CG_ShotgunEjectBrass;
		break;

	case WP_ROCKET_LAUNCHER:
		weaponInfo->missileModel = trap_R_RegisterModel( "models/ammo/rocket/rocket.md3" );
		weaponInfo->missileSound = trap_S_RegisterSound( "sound/weapons/rocket/rockfly.wav", qfalse );
		weaponInfo->missileTrailFunc = CG_RocketTrail;
		weaponInfo->missileDlight = 200;
		weaponInfo->wiTrailTime = 2000;
		weaponInfo->trailRadius = 64;
		
		MAKERGB( weaponInfo->missileDlightColor, 1, 0.75f, 0 );
		MAKERGB( weaponInfo->flashDlightColor, 1, 0.75f, 0 );

		weaponInfo->flashSound[0] = trap_S_RegisterSound( "sound/weapons/rocket/rocklf1a.wav", qfalse );
		cgs.media.rocketExplosionShader = trap_R_RegisterShader( "rocketExplosion" );
		break;

#ifdef MISSIONPACK
	case WP_PROX_LAUNCHER:
		weaponInfo->missileModel = trap_R_RegisterModel( "models/weaphits/proxmine.md3" );
		weaponInfo->missileTrailFunc = CG_GrenadeTrail;
		weaponInfo->wiTrailTime = 700;
		weaponInfo->trailRadius = 32;
		MAKERGB( weaponInfo->flashDlightColor, 1, 0.70f, 0 );
		weaponInfo->flashSound[0] = trap_S_RegisterSound( "sound/weapons/proxmine/wstbfire.wav", qfalse );
		cgs.media.grenadeExplosionShader = trap_R_RegisterShader( "grenadeExplosion" );
		break;
#endif

	case WP_GRENADE_LAUNCHER:
		weaponInfo->missileModel = trap_R_RegisterModel( "models/ammo/grenade1.md3" );
		weaponInfo->missileTrailFunc = CG_GrenadeTrail;
		weaponInfo->wiTrailTime = 700;
		weaponInfo->trailRadius = 32;
		MAKERGB( weaponInfo->flashDlightColor, 1, 0.70f, 0 );
		weaponInfo->flashSound[0] = trap_S_RegisterSound( "sound/weapons/grenade/grenlf1a.wav", qfalse );
		cgs.media.grenadeExplosionShader = trap_R_RegisterShader( "grenadeExplosion" );
		break;

#ifdef MISSIONPACK
	case WP_NAILGUN:
		weaponInfo->ejectBrassFunc = CG_NailgunEjectBrass;
		weaponInfo->missileTrailFunc = CG_NailTrail;
//		weaponInfo->missileSound = trap_S_RegisterSound( "sound/weapons/nailgun/wnalflit.wav", qfalse );
		weaponInfo->trailRadius = 16;
		weaponInfo->wiTrailTime = 250;
		weaponInfo->missileModel = trap_R_RegisterModel( "models/weaphits/nail.md3" );
		MAKERGB( weaponInfo->flashDlightColor, 1, 0.75f, 0 );
		weaponInfo->flashSound[0] = trap_S_RegisterSound( "sound/weapons/nailgun/wnalfire.wav", qfalse );
		break;
#endif

	case WP_PLASMAGUN:
//		weaponInfo->missileModel = cgs.media.invulnerabilityPowerupModel;
		weaponInfo->missileTrailFunc = CG_PlasmaTrail;
		weaponInfo->missileSound = trap_S_RegisterSound( "sound/weapons/plasma/lasfly.wav", qfalse );
		MAKERGB( weaponInfo->flashDlightColor, 0.6f, 0.6f, 1.0f );
		weaponInfo->flashSound[0] = trap_S_RegisterSound( "sound/weapons/plasma/hyprbf1a.wav", qfalse );
		cgs.media.plasmaExplosionShader = trap_R_RegisterShader( "plasmaExplosion" );
		cgs.media.railRingsShader = trap_R_RegisterShader( "railDisc" );
		break;

	case WP_RAILGUN:
		weaponInfo->readySound = trap_S_RegisterSound( "sound/weapons/railgun/rg_hum.wav", qfalse );
		MAKERGB( weaponInfo->flashDlightColor, 1, 0.5f, 0 );
		weaponInfo->flashSound[0] = trap_S_RegisterSound( "sound/weapons/railgun/railgf1a.wav", qfalse );
		cgs.media.railExplosionShader = trap_R_RegisterShader( "railExplosion" );
		cgs.media.railRingsShader = trap_R_RegisterShader( "railDisc" );
		cgs.media.railCoreShader = trap_R_RegisterShader( "railCore" );
		break;

	case WP_BFG:
		weaponInfo->readySound = trap_S_RegisterSound( "sound/weapons/bfg/bfg_hum.wav", qfalse );
		MAKERGB( weaponInfo->flashDlightColor, 1, 0.7f, 1 );
		weaponInfo->flashSound[0] = trap_S_RegisterSound( "sound/weapons/bfg/bfg_fire.wav", qfalse );
		cgs.media.bfgExplosionShader = trap_R_RegisterShader( "bfgExplosion" );
		weaponInfo->missileModel = trap_R_RegisterModel( "models/weaphits/bfg.md3" );
		weaponInfo->missileSound = trap_S_RegisterSound( "sound/weapons/rocket/rockfly.wav", qfalse );
		break;

	 default:
		MAKERGB( weaponInfo->flashDlightColor, 1, 1, 1 );
		weaponInfo->flashSound[0] = trap_S_RegisterSound( "sound/weapons/rocket/rocklf1a.wav", qfalse );
		break;
	}

	// Clip table lives beside the model it describes, so the two can never drift
	// apart. MD3 quick-action hands use the same clip format and loader.
	if ( weaponInfo->viewModel ) {
		Com_sprintf( path, sizeof(path), "%s.cfg", cg_viewModelBase[weaponNum] );
		CG_WeapAnim_RegisterClips( weaponNum, weaponInfo->viewModel, path );
		Com_sprintf( path, sizeof(path), "%s.sights", cg_viewModelBase[weaponNum] );
		CG_Sights_Register( weaponNum, path );
	} else {
		CG_WeapAnim_RegisterClips( weaponNum, weaponInfo->handsModel, handClips );
		CG_Sights_Register( weaponNum, NULL );
	}
}

/*
=================
CG_RegisterItemVisuals

The server says this item is used on this level
=================
*/
void CG_RegisterItemVisuals( int itemNum ) {
	itemInfo_t		*itemInfo;
	gitem_t			*item;

	if ( itemNum < 0 || itemNum >= bg_numItems ) {
		CG_Error( "CG_RegisterItemVisuals: itemNum %d out of range [0-%d]", itemNum, bg_numItems-1 );
	}

	itemInfo = &cg_items[ itemNum ];
	if ( itemInfo->registered ) {
		return;
	}

	item = &bg_itemlist[ itemNum ];

	memset( itemInfo, 0, sizeof( *itemInfo ) );
	itemInfo->registered = qtrue;

	itemInfo->models[0] = trap_R_RegisterModel( item->world_model[0] );

	itemInfo->icon = trap_R_RegisterShader( item->icon );

	if ( item->giType == IT_WEAPON ) {
		CG_RegisterWeapon( item->giTag );
	}

	//
	// powerups have an accompanying ring or sphere
	//
	if ( item->giType == IT_POWERUP || item->giType == IT_HEALTH || 
		item->giType == IT_ARMOR || item->giType == IT_HOLDABLE ) {
		if ( item->world_model[1] ) {
			itemInfo->models[1] = trap_R_RegisterModel( item->world_model[1] );
		}
	}
}


/*
========================================================================================

VIEW WEAPON

========================================================================================
*/

/*
=================
CG_MapTorsoToWeaponFrame

=================
*/
static int CG_MapTorsoToWeaponFrame( clientInfo_t *ci, int frame ) {

	// change weapon
	if ( frame >= ci->animations[TORSO_DROP].firstFrame 
		&& frame < ci->animations[TORSO_DROP].firstFrame + 9 ) {
		return frame - ci->animations[TORSO_DROP].firstFrame + 6;
	}

	// stand attack
	if ( frame >= ci->animations[TORSO_ATTACK].firstFrame 
		&& frame < ci->animations[TORSO_ATTACK].firstFrame + 6 ) {
		return 1 + frame - ci->animations[TORSO_ATTACK].firstFrame;
	}

	// stand attack 2
	if ( frame >= ci->animations[TORSO_ATTACK2].firstFrame 
		&& frame < ci->animations[TORSO_ATTACK2].firstFrame + 6 ) {
		return 1 + frame - ci->animations[TORSO_ATTACK2].firstFrame;
	}
	
	return 0;
}


/*
==============
MW2's weapon movement

MW2's CG_AddViewWeapon (0x4ab140) each frame: the kept movement is taken from
the client's view state (0x59c560: the predicted player, the view's
horizontal speed, the frame's milliseconds times 0.001), moved a frame
(0x4ec440 -> 0x57c6b0: BG_WeaponMovement), read out (0x57d020, 0x57d120:
BG_WeaponMoveOffsets), placed (0x59ca90, 0x59c9b0) and kept again
(0x59c6d0). The stance and the move are the predicted player's; the gun is
the one the picture draws. It runs on while the gun is not drawn (on a
ladder, behind equipment), and a respawn or another viewed player starts it
from nothing (MW2 zeroes it with the rest of the view, 0x4730C1-0x47310E).
Nothing here knows a trick: a gun thrown wide by a move made lying down,
then seen coming home slowly because the player stood up, is these rates.
==============
*/
static void CG_UpdateWeaponMovement( const playerState_t *gun ) {
	BG_WeaponMovement( &cg.weaponMove, &cg.predictedPlayerState, gun, cg.xyspeed, cg.adsFrac,
		cg.frametime * 0.001f );
}

// The place is along the view's axes; the turn is put before the gun's own
// axis, which is the view's with Peace's sway on it (MW2's 0x59c9b0 turns the
// weapon's angles into an axis of their own and multiplies the view's by it).
static void CG_ApplyWeaponMovement( vec3_t origin, vec3_t axis[3] ) {
	vec3_t angles, offset, turn[3], base[3];
	int i;

	BG_WeaponMoveOffsets( &cg.weaponMove, cg.adsFrac, angles, offset );
	for ( i = 0; i < 3; i++ ) {
		VectorMA( origin, offset[i], cg.refdef.viewaxis[i], origin );
	}
	AnglesToAxis( angles, turn );
	AxisCopy( axis, base );
	MatrixMultiply( turn, base, axis );
}

/*
==============
CG_CalculateWeaponPosition
==============
*/
static void CG_CalculateWeaponPosition( vec3_t origin, vec3_t angles ) {
	float	scale;
	int		delta;
	float	fracsin;

	VectorCopy( cg.refdef.vieworg, origin );
	VectorCopy( cg.refdefViewAngles, angles );

	// on odd legs, invert some angles
	if ( cg.bobcycle & 1 ) {
		scale = -cg.xyspeed;
	} else {
		scale = cg.xyspeed;
	}

	// gun angles from bobbing
	angles[ROLL] += scale * cg.bobfracsin * 0.005;
	angles[YAW] += scale * cg.bobfracsin * 0.01;
	angles[PITCH] += cg.xyspeed * cg.bobfracsin * 0.005;

	// drop the weapon when landing
	delta = cg.time - cg.landTime;
	if ( delta < LAND_DEFLECT_TIME ) {
		origin[2] += cg.landChange*0.25 * delta / LAND_DEFLECT_TIME;
	} else if ( delta < LAND_DEFLECT_TIME + LAND_RETURN_TIME ) {
		origin[2] += cg.landChange*0.25 * 
			(LAND_DEFLECT_TIME + LAND_RETURN_TIME - delta) / LAND_RETURN_TIME;
	}

#if 0
	// drop the weapon when stair climbing
	delta = cg.time - cg.stepTime;
	if ( delta < STEP_TIME/2 ) {
		origin[2] -= cg.stepChange*0.25 * delta / (STEP_TIME/2);
	} else if ( delta < STEP_TIME ) {
		origin[2] -= cg.stepChange*0.25 * (STEP_TIME - delta) / (STEP_TIME/2);
	}
#endif

	// idle drift
	scale = cg.xyspeed + 40;
	fracsin = sin( cg.time * 0.001 );
	angles[ROLL] += scale * fracsin * 0.01;
	angles[YAW] += scale * fracsin * 0.01;
	angles[PITCH] += scale * fracsin * 0.01;
}


/*
===============
CG_LightningBolt

Origin will be the exact tag point, which is slightly
different than the muzzle point used for determining hits.
The cent should be the non-predicted cent if it is from the player,
so the endpoint will reflect the simulated strike (lagging the predicted
angle)
===============
*/
static void CG_LightningBolt( centity_t *cent, vec3_t origin ) {
	trace_t  trace;
	refEntity_t  beam;
	vec3_t   forward;
	vec3_t   muzzlePoint, endPoint;

	if (cent->currentState.weapon != WP_LIGHTNING) {
		return;
	}

	memset( &beam, 0, sizeof( beam ) );

	// CPMA  "true" lightning
	if ((cent->currentState.number == cg.predictedPlayerState.clientNum) && (cg_trueLightning.value != 0)) {
		vec3_t angle;
		int i;

		for (i = 0; i < 3; i++) {
			float a = cent->lerpAngles[i] - cg.refdefViewAngles[i];
			if (a > 180) {
				a -= 360;
			}
			if (a < -180) {
				a += 360;
			}

			angle[i] = cg.refdefViewAngles[i] + a * (1.0 - cg_trueLightning.value);
			if (angle[i] < 0) {
				angle[i] += 360;
			}
			if (angle[i] > 360) {
				angle[i] -= 360;
			}
		}

		AngleVectors(angle, forward, NULL, NULL );
		VectorCopy(cent->lerpOrigin, muzzlePoint );
//		VectorCopy(cg.refdef.vieworg, muzzlePoint );
	} else {
		// !CPMA
		AngleVectors( cent->lerpAngles, forward, NULL, NULL );
		VectorCopy(cent->lerpOrigin, muzzlePoint );
	}

	// the player's own eye, which its entity carries (origin2[2]: ps.viewheight)
	muzzlePoint[2] += cent->currentState.origin2[2];

	VectorMA( muzzlePoint, 14, forward, muzzlePoint );

	// project forward by the lightning range
	VectorMA( muzzlePoint, LIGHTNING_RANGE, forward, endPoint );

	// see if it hit a wall
	CG_Trace( &trace, muzzlePoint, vec3_origin, vec3_origin, endPoint, 
		cent->currentState.number, MASK_SHOT );

	// this is the endpoint
	VectorCopy( trace.endpos, beam.oldorigin );

	// use the provided origin, even though it may be slightly
	// different than the muzzle origin
	VectorCopy( origin, beam.origin );

	beam.reType = RT_LIGHTNING;
	beam.customShader = cgs.media.lightningShader;
	trap_R_AddRefEntityToScene( &beam );

	// add the impact flare if it hit something
	if ( trace.fraction < 1.0 ) {
		vec3_t	angles;
		vec3_t	dir;

		VectorSubtract( beam.oldorigin, beam.origin, dir );
		VectorNormalize( dir );

		memset( &beam, 0, sizeof( beam ) );
		beam.hModel = cgs.media.lightningExplosionModel;

		VectorMA( trace.endpos, -16, dir, beam.origin );

		// make a random orientation
		angles[0] = rand() % 360;
		angles[1] = rand() % 360;
		angles[2] = rand() % 360;
		AnglesToAxis( angles, beam.axis );
		trap_R_AddRefEntityToScene( &beam );
	}
}
/*

static void CG_LightningBolt( centity_t *cent, vec3_t origin ) {
	trace_t		trace;
	refEntity_t		beam;
	vec3_t			forward;
	vec3_t			muzzlePoint, endPoint;

	if ( cent->currentState.weapon != WP_LIGHTNING ) {
		return;
	}

	memset( &beam, 0, sizeof( beam ) );

	// find muzzle point for this frame
	VectorCopy( cent->lerpOrigin, muzzlePoint );
	AngleVectors( cent->lerpAngles, forward, NULL, NULL );

	// FIXME: crouch
	muzzlePoint[2] += DEFAULT_VIEWHEIGHT;

	VectorMA( muzzlePoint, 14, forward, muzzlePoint );

	// project forward by the lightning range
	VectorMA( muzzlePoint, LIGHTNING_RANGE, forward, endPoint );

	// see if it hit a wall
	CG_Trace( &trace, muzzlePoint, vec3_origin, vec3_origin, endPoint, 
		cent->currentState.number, MASK_SHOT );

	// this is the endpoint
	VectorCopy( trace.endpos, beam.oldorigin );

	// use the provided origin, even though it may be slightly
	// different than the muzzle origin
	VectorCopy( origin, beam.origin );

	beam.reType = RT_LIGHTNING;
	beam.customShader = cgs.media.lightningShader;
	trap_R_AddRefEntityToScene( &beam );

	// add the impact flare if it hit something
	if ( trace.fraction < 1.0 ) {
		vec3_t	angles;
		vec3_t	dir;

		VectorSubtract( beam.oldorigin, beam.origin, dir );
		VectorNormalize( dir );

		memset( &beam, 0, sizeof( beam ) );
		beam.hModel = cgs.media.lightningExplosionModel;

		VectorMA( trace.endpos, -16, dir, beam.origin );

		// make a random orientation
		angles[0] = rand() % 360;
		angles[1] = rand() % 360;
		angles[2] = rand() % 360;
		AnglesToAxis( angles, beam.axis );
		trap_R_AddRefEntityToScene( &beam );
	}
}
*/


/*
======================
CG_MachinegunSpinAngle
======================
*/
#define		SPIN_SPEED	0.9
#define		COAST_TIME	1000
static float	CG_MachinegunSpinAngle( centity_t *cent ) {
	int		delta;
	float	angle;
	float	speed;

	delta = cg.time - cent->pe.barrelTime;
	if ( cent->pe.barrelSpinning ) {
		angle = cent->pe.barrelAngle + delta * SPIN_SPEED;
	} else {
		if ( delta > COAST_TIME ) {
			delta = COAST_TIME;
		}

		speed = 0.5 * ( SPIN_SPEED + (float)( COAST_TIME - delta ) / COAST_TIME );
		angle = cent->pe.barrelAngle + delta * speed;
	}

	if ( cent->pe.barrelSpinning == !(cent->currentState.eFlags & EF_FIRING) ) {
		cent->pe.barrelTime = cg.time;
		cent->pe.barrelAngle = AngleMod( angle );
		cent->pe.barrelSpinning = !!(cent->currentState.eFlags & EF_FIRING);
#ifdef MISSIONPACK
		if ( cent->currentState.weapon == WP_CHAINGUN && !cent->pe.barrelSpinning ) {
			trap_S_StartSound( NULL, cent->currentState.number, CHAN_WEAPON, trap_S_RegisterSound( "sound/weapons/vulcan/wvulwind.wav", qfalse ) );
		}
#endif
	}

	return angle;
}


/*
========================
CG_AddWeaponWithPowerups
========================
*/
static void CG_AddWeaponWithPowerups( refEntity_t *gun, int powerups ) {
	// add powerup effects
	if ( powerups & ( 1 << PW_INVIS ) ) {
		gun->customShader = cgs.media.invisShader;
		trap_R_AddRefEntityToScene( gun );
	} else {
		trap_R_AddRefEntityToScene( gun );

		if ( powerups & ( 1 << PW_BATTLESUIT ) ) {
			gun->customShader = cgs.media.battleWeaponShader;
			trap_R_AddRefEntityToScene( gun );
		}
		if ( powerups & ( 1 << PW_QUAD ) ) {
			gun->customShader = cgs.media.quadWeaponShader;
			trap_R_AddRefEntityToScene( gun );
		}
	}
}


/*
=============
CG_AddPlayerWeapon

Used for both the view weapon (ps is valid) and the world modelother character models (ps is NULL)
The main player will have this called for BOTH cases, so effects like light and
sound should only be done on the world model case.
=============
*/
void CG_AddPlayerWeapon( refEntity_t *parent, playerState_t *ps, centity_t *cent, int team ) {
	refEntity_t	gun;
	refEntity_t	barrel;
	refEntity_t	flash;
	vec3_t		angles;
	weapon_t	weaponNum, flashNum;
	weaponInfo_t	*weapon, *flashWeapon;
	centity_t	*nonPredictedCent;
	orientation_t	lerped;

	weaponNum = cent->currentState.weapon;

	CG_RegisterWeapon( weaponNum );
	weapon = &cg_weapons[weaponNum];

	// add the weapon
	memset( &gun, 0, sizeof( gun ) );
	VectorCopy( parent->lightingOrigin, gun.lightingOrigin );
	gun.shadowPlane = parent->shadowPlane;
	gun.renderfx = parent->renderfx;

	// set custom shading for railgun refire rate
	if( weaponNum == WP_RAILGUN ) {
		clientInfo_t *ci = &cgs.clientinfo[cent->currentState.clientNum];
		if( cent->pe.railFireTime + 1500 > cg.time ) {
			int scale = 255 * ( cg.time - cent->pe.railFireTime ) / 1500;
			gun.shaderRGBA[0] = ( ci->c1RGBA[0] * scale ) >> 8;
			gun.shaderRGBA[1] = ( ci->c1RGBA[1] * scale ) >> 8;
			gun.shaderRGBA[2] = ( ci->c1RGBA[2] * scale ) >> 8;
			gun.shaderRGBA[3] = 255;
		}
		else {
			Byte4Copy( ci->c1RGBA, gun.shaderRGBA );
		}
	}

	gun.hModel = weapon->weaponModel;
	if (!gun.hModel) {
		return;
	}

	if ( !ps ) {
		// add weapon ready sound
		cent->pe.lightningFiring = qfalse;
		if ( ( cent->currentState.eFlags & EF_FIRING ) && weapon->firingSound ) {
			// lightning gun and guantlet make a different sound when fire is held down
			trap_S_AddLoopingSound( cent->currentState.number, cent->lerpOrigin, vec3_origin, weapon->firingSound );
			cent->pe.lightningFiring = qtrue;
		} else if ( weapon->readySound ) {
			trap_S_AddLoopingSound( cent->currentState.number, cent->lerpOrigin, vec3_origin, weapon->readySound );
		}
	}

	trap_R_LerpTag(&lerped, parent->hModel, parent->oldframe, parent->frame,
		1.0 - parent->backlerp, "tag_weapon");
	VectorCopy(parent->origin, gun.origin);

	VectorMA(gun.origin, lerped.origin[0], parent->axis[0], gun.origin);

	// Make weapon appear left-handed for 2 and centered for 3
	if(ps && cg_drawGun.integer == 2)
		VectorMA(gun.origin, -lerped.origin[1], parent->axis[1], gun.origin);
	else if(!ps || cg_drawGun.integer != 3)
	       	VectorMA(gun.origin, lerped.origin[1], parent->axis[1], gun.origin);

	VectorMA(gun.origin, lerped.origin[2], parent->axis[2], gun.origin);

	MatrixMultiply(lerped.axis, ((refEntity_t *)parent)->axis, gun.axis);
	gun.backlerp = parent->backlerp;
	// a scaled body (cg_players.c) scales the gun it holds
	gun.nonNormalizedAxes = parent->nonNormalizedAxes;

	CG_AddWeaponWithPowerups( &gun, cent->currentState.powerups );

	// add the spinning barrel
	if ( weapon->barrelModel ) {
		memset( &barrel, 0, sizeof( barrel ) );
		VectorCopy( parent->lightingOrigin, barrel.lightingOrigin );
		barrel.shadowPlane = parent->shadowPlane;
		barrel.renderfx = parent->renderfx;

		barrel.hModel = weapon->barrelModel;
		angles[YAW] = 0;
		angles[PITCH] = 0;
		angles[ROLL] = CG_MachinegunSpinAngle( cent );
		AnglesToAxis( angles, barrel.axis );

		CG_PositionRotatedEntityOnTag( &barrel, &gun, weapon->weaponModel, "tag_barrel" );

		CG_AddWeaponWithPowerups( &barrel, cent->currentState.powerups );
	}

	// make sure we aren't looking at cg.predictedPlayerEntity for LG
	nonPredictedCent = &cg_entities[cent->currentState.number];

	// if the index of the nonPredictedCent is not the same as the clientNum
	// then this is a fake player (like on the single player podiums), so
	// go ahead and use the cent
	if( ( nonPredictedCent - cg_entities ) != cent->currentState.clientNum ) {
		nonPredictedCent = cent;
	}

	// add the flash
	flashNum = weaponNum;
	if ( ( weaponNum == WP_LIGHTNING || weaponNum == WP_GAUNTLET || weaponNum == WP_GRAPPLING_HOOK )
		&& ( nonPredictedCent->currentState.eFlags & EF_FIRING ) ) 
	{
		// continuous flash
	} else {
		// impulse flash: the fire event's gun (CG_FireWeapon), with its
		// flash model, its light and its own muzzle, even when the entity
		// holds an offhand pulled since, which MW2's es.weapon never shows
		if ( cg.time - cent->muzzleFlashGunTime > MUZZLE_FLASH_TIME ||
			cent->muzzleFlashGun <= WP_NONE || cent->muzzleFlashGun >= WP_NUM_WEAPONS ) {
			return;
		}
		flashNum = cent->muzzleFlashGun;
	}
	CG_RegisterWeapon( flashNum );
	flashWeapon = &cg_weapons[flashNum];

	memset( &flash, 0, sizeof( flash ) );
	VectorCopy( parent->lightingOrigin, flash.lightingOrigin );
	flash.shadowPlane = parent->shadowPlane;
	flash.renderfx = parent->renderfx;

	flash.hModel = flashWeapon->flashModel;
	if (!flash.hModel) {
		return;
	}
	angles[YAW] = 0;
	angles[PITCH] = 0;
	angles[ROLL] = crandom() * 10;
	AnglesToAxis( angles, flash.axis );

	// colorize the railgun blast
	if ( flashNum == WP_RAILGUN ) {
		clientInfo_t	*ci;

		ci = &cgs.clientinfo[ cent->currentState.clientNum ];
		flash.shaderRGBA[0] = 255 * ci->color1[0];
		flash.shaderRGBA[1] = 255 * ci->color1[1];
		flash.shaderRGBA[2] = 255 * ci->color1[2];
	}

	CG_PositionRotatedEntityOnTag( &flash, &gun, flashWeapon->weaponModel, "tag_flash");
	trap_R_AddRefEntityToScene( &flash );

	if ( ps || cg.renderingThirdPerson ||
		cent->currentState.number != cg.predictedPlayerState.clientNum ) {
		// add lightning bolt
		CG_LightningBolt( nonPredictedCent, flash.origin );

		if ( flashWeapon->flashDlightColor[0] || flashWeapon->flashDlightColor[1] || flashWeapon->flashDlightColor[2] ) {
			trap_R_AddLightToScene( flash.origin, 300 + (rand()&31), flashWeapon->flashDlightColor[0],
				flashWeapon->flashDlightColor[1], flashWeapon->flashDlightColor[2] );
		}
	}
}

/*
==============
CG_AddViewWeapon

Add the weapon, and flash for the player's view
==============
*/
// MD3 quick-action hands use authored motion where supplied, with the existing
// equipment gesture as fallback. tag_weapon carries the SAME blade through all
// frames without rotating the world model. Gameplay alone owns hits and throws.
static void CG_EquipmentView(const playerState_t *ps, const weaponInfo_t *weapon) {
	refEntity_t hand;
	vec3_t angles;
	qboolean animated;
	float t = 1, x = 18, y = -8, z = -8;
	memset(&hand, 0, sizeof(hand));
	animated = CG_WeapAnim_ActionFrame(ps, &hand);
	if (!animated && ps->weaponstate == WEAPON_RAISING) {
		t = BG_WeaponRaiseTime(ps->weapon) > 0 ? 1.0f - (float)ps->weaponTime / BG_WeaponRaiseTime(ps->weapon) : 1;
		if (t < 0) t = 0;
		if (t > 1) t = 1;
		t = t*t*(3-2*t);
		x += 7*(1-t); z -= 19*(1-t);
	} else if (!animated && ps->weaponstate == WEAPON_FIRING) {
		t = 1.0f - (float)ps->weaponTime / BG_QUICK_ACTION_HOLD;
		if (t < 0) t = 0;
		if (t > 1) t = 1;
		x += 18*sin(t*M_PI); z += 8*sin(t*M_PI)-24*t;
	} else if (!animated && ps->weaponstate == WEAPON_DROPPING) {
		t = 1.0f - (float)ps->weaponTime / BG_HolsterTime(ps);
		z -= 24*t;
	}
	VectorCopy(cg.refdef.vieworg, hand.origin);
	VectorMA(hand.origin, x, cg.refdef.viewaxis[0], hand.origin);
	VectorMA(hand.origin, y, cg.refdef.viewaxis[1], hand.origin);
	VectorMA(hand.origin, z, cg.refdef.viewaxis[2], hand.origin);
	VectorCopy(ps->viewangles, angles);
	angles[ROLL] -= 15;
	AnglesToAxis(angles, hand.axis);
	VectorCopy(hand.origin, hand.oldorigin);
	hand.renderfx = RF_DEPTHHACK | RF_FIRST_PERSON | RF_MINLIGHT;
	hand.hModel = weapon->handsModel;
	trap_R_AddRefEntityToScene(&hand);
	if (BG_QuickActionInPlace(ps->weapon) || !(ps->weaponAction & (WA_FIRED | WA_RECOVERING))) {
		refEntity_t item = hand;
		orientation_t grip;
		int i;
		if (trap_R_LerpTag(&grip, weapon->handsModel, hand.oldframe, hand.frame, 1.0f-hand.backlerp, "tag_weapon")) {
			for (i = 0; i < 3; i++)
				VectorMA(item.origin, grip.origin[i], hand.axis[i], item.origin);
			MatrixMultiply(grip.axis, hand.axis, item.axis);
			VectorCopy(item.origin, item.oldorigin);
		}
		item.hModel = weapon->weaponModel;
		// The hand animates; the world/pickup blade is a single-frame mesh.
		item.frame = item.oldframe = 0;
		item.backlerp = 0;
		trap_R_AddRefEntityToScene(&item);
	}
}

void CG_AddViewWeapon( playerState_t *ps ) {
	refEntity_t	hand;
	centity_t	*cent;
	clientInfo_t	*ci;
	vec3_t		angles;
	weaponInfo_t	*weapon;

	if ( ps->persistant[PERS_TEAM] == TEAM_SPECTATOR ) {
		return;
	}

	if ( ps->pm_type == PM_INTERMISSION ) {
		return;
	}
	CG_UpdateWeaponMovement( ps );
	// No climbing-hand asset yet. Occupied hands hide the gun, never change
	// gameplay state or decide whether a reload is real. A holster that has
	// run its time and hangs under the held trigger's lock is the same
	// picture: MW2's drop animation played out and holds its last frame, the
	// gun stowed, for as long as the trigger is held (BG_LadderHolsterDown).
	// The state is still the drop and the gun still in hand: pmove gives it
	// back on the command the ladder is left, and the layers below, kept
	// running, carry the picture on from the drop's end. It stays stowed for
	// what is left of that drop when equipment takes it on the leaving
	// command (CG_WeapAnim_LadderStowed).
	if ( ps->weaponstate == WEAPON_LADDER || CG_WeapAnim_LadderStowed( ps ) ) {
		// Keep picture-only layers advancing while hidden, so leaving a long
		// hang cannot resume a drop/sprint pose frozen on the contact frame.
		// A gun with no view model has only the holster's lowering there
		// (below), and it runs on the same way.
		if ( ps->weapon > WP_NONE && ps->weapon < MAX_WEAPONS ) {
			CG_WeapAnim_BuildPose( ps, cg_weapons[ps->weapon].viewModel ? cg_weapons[ps->weapon].viewModel :
				cg_weapons[ps->weapon].weaponModel, cg.frametime );
		}
		return;
	}

	// no gun if in third person view or a camera is active
	//if ( cg.renderingThirdPerson || cg.cameraMode) {
	if ( cg.renderingThirdPerson ) {
		return;
	}


	// allow the gun to be completely removed
	if ( !cg_drawGun.integer ) {
		vec3_t		origin;

		if ( cg.predictedPlayerState.eFlags & EF_FIRING ) {
			// special hack for lightning gun...
			VectorCopy( cg.refdef.vieworg, origin );
			VectorMA( origin, -8, cg.refdef.viewaxis[2], origin );
			CG_LightningBolt( &cg_entities[ps->clientNum], origin );
		}
		return;
	}

	// don't draw if testing a gun model
	if ( cg.testGun ) {
		return;
	}

	cent = &cg.predictedPlayerEntity;	// &cg_entities[cg.snap->ps.clientNum];
	CG_RegisterWeapon( ps->weapon );
	weapon = &cg_weapons[ ps->weapon ];
	if (ps->weapon == WP_SEMTEX || ps->weapon == WP_THROWING_KNIFE || ps->weapon == WP_KNIFE) {
		CG_EquipmentView(ps, weapon);
		return;
	}

	memset (&hand, 0, sizeof(hand));

	// set up gun position
	CG_CalculateWeaponPosition( hand.origin, angles );

	VectorMA( hand.origin, cg_gun_x.value, cg.refdef.viewaxis[0], hand.origin );
	VectorMA( hand.origin, cg_gun_y.value, cg.refdef.viewaxis[1], hand.origin );
	VectorMA( hand.origin, cg_gun_z.value, cg.refdef.viewaxis[2], hand.origin );

	if ( weapon->viewModel ) {
		refEntity_t flash;
		qboolean knifeFitted = qfalse;
		hand.hModel = weapon->viewModel;
		if (ps->weapon == WP_G19) {
			int slot = ps->stats[STAT_ACTIVE_SLOT];
			qboolean selector = BG_HasSelector(ps, ps->weapon);
			qhandle_t fitted = 0;
			// The fitted mode is the gun's real one, prediction's, as the HUD
			// shows it; only the clips come from the picture's own state.
			int mode = selector ? 1 + CG_WeapPicture_Auto(ps, &cg.predictedPlayerState) : 0;
			if (slot >= 0 && slot < SLOT_COUNT && (ps->slotAttachments[slot] & BG_ATTACHMENT_TACTICAL_KNIFE)) {
				fitted = weapon->knifeModel[mode];
				knifeFitted = fitted != 0;
			}
			if (!fitted && selector) fitted = weapon->selectorModel[mode - 1];
			if (fitted) hand.hModel = fitted;
		}
		hand.renderfx = RF_DEPTHHACK | RF_FIRST_PERSON | RF_MINLIGHT;
		AnglesToAxis( angles, hand.axis );
		CG_ApplyWeaponMovement( hand.origin, hand.axis );
		CG_WeapAnim_Apply( ps, &hand, cg.frametime );
		// The ladder holster's own lowering: down over the holster's time, and
		// eased back when pmove gives the gun back (CG_WeapAnim_LadderLower).
		VectorMA(hand.origin, -24.0f*CG_WeapAnim_LadderLower(), cg.refdef.viewaxis[2], hand.origin);
		if ( cg_gun_frame.integer ) {
			hand.frame = hand.oldframe = cg_gun_frame.integer;
			hand.backlerp = 0;
			hand.pose = NULL;
		}
		// Align the whole animated viewmodel. Never replace a playing clip
		// with idle or read its layer to decide whether aiming is permitted.
		// At the hip the G19 sights sit just below screen center. Apply
		// this offset before ADS so the iron sights still converge on target.
		if (knifeFitted) VectorMA(hand.origin, 1.0f, cg.refdef.viewaxis[2], hand.origin);
		CG_Sights_Apply( ps->weapon, &hand );
		if (knifeFitted) VectorMA(hand.origin, 9.0f, hand.axis[0], hand.origin);
		// A full-screen ocular replaces the model only once fully aimed. Keep
		// evaluating its layers above, so unscoping never resumes stale frames.
		if (CG_Sights_HideViewModel()) return;
		CG_AddWeaponWithPowerups( &hand, cent->currentState.powerups );
		if ( !(cent->currentState.powerups & (1 << PW_INVIS)) ) {
			CG_Sights_AddOptic( ps->weapon, &hand );
		}
		if ( weapon->flashModel && cg.time - cent->muzzleFlashTime <= MUZZLE_FLASH_TIME ) {
			memset( &flash, 0, sizeof(flash) );
			flash.hModel = weapon->flashModel;
			flash.renderfx = hand.renderfx;
			AxisClear( flash.axis );
			CG_PositionRotatedEntityOnTag( &flash, &hand, hand.hModel, "tag_flash" );
			trap_R_AddRefEntityToScene( &flash );
		}
		return;
	}

	// Placeholder reload animation: arc the weapon down and back using a sin curve.
	// Replace TORSO_GESTURE + this offset with a real weapon anim when assets exist.
	// Picture only - this never touches ammo. Driven by the PREDICTED anim clock
	// (ps->weaponAnimTime), not a client-side stopwatch, so the viewmodel sits at
	// exactly the frame the notes are being fired from. Switching away sets
	// RAISING, which drops out of this branch: the reload clip is abandoned and
	// the new gun raises from frame 0 - no drop is played for it.
	if ( ps->weaponstate == WEAPON_RELOADING && ps->weaponAnimTime >= 0 ) {
		int   segLen = BG_ReloadSegmentTime( ps, ps->weaponAnimSeq );
		float t;
		float arc;

		// Per-SEGMENT, so a shell gun arcs once per shell instead of once for
		// the whole reload.
		t = ( segLen > 0 )
		    ? (float)ps->weaponAnimTime / (float)segLen
		    : 0.0f;
		if ( t < 0.0f ) t = 0.0f;
		if ( t > 1.0f ) t = 1.0f;

		// Shape depends on which segment is playing, so a shell-at-a-time gun
		// reads as ONE continuous reload instead of the gun bobbing back up
		// between every shell:
		//   START  ease down into the reload posture
		//   LOOP   hold it down (each shell is a note, not a fresh animation)
		//   END    ease back up
		// A magazine gun has only a LOOP, so it still gets a single arc.
		if ( ps->weaponAnimSeq == RSEQ_START ) {
			arc = sin( 1.57079633f * t );			// 0 -> 1
		} else if ( ps->weaponAnimSeq == RSEQ_END ) {
			arc = sin( 1.57079633f * ( 1.0f - t ) );	// 1 -> 0
		} else if ( BG_WeaponReloadSegLength( ps->weapon, RSEQ_START ) > 0 ) {
			arc = 1.0f;								// segmented: hold the posture
		} else {
			arc = sin( 3.14159265f * t );			// magazine: single down-and-up
		}
		angles[PITCH] += 45.0f * arc;
		angles[ROLL]  -= 25.0f * arc;
	}

	AnglesToAxis( angles, hand.axis );
	CG_ApplyWeaponMovement( hand.origin, hand.axis );

	// Blend-tree path: evaluate the animation state machine and set re.pose.
	// Falls back to the legacy torso-mapped frame path if no IQM clips are
	// registered for this weapon (i.e. until real assets land).
	if ( cg_gun_frame.integer ) {
		hand.frame = hand.oldframe = cg_gun_frame.integer;
		hand.backlerp = 0;
		hand.pose = NULL;
	} else if ( CG_WeapAnim_BuildPose( ps,
			weapon->viewModel ? weapon->viewModel : weapon->weaponModel,
			cg.frametime ) ) {
		hand.pose = &cg.weaponPose;
	} else if ( weapon->viewModel ) {
		// Model is in, clips are not yet. Hold frame 0 rather than feeding it
		// the legacy torso frame numbers, which index a completely different
		// animation table and would land anywhere.
		hand.frame = hand.oldframe = 0;
		hand.backlerp = 0;
		hand.pose = NULL;
	} else {
		ci = &cgs.clientinfo[ cent->currentState.clientNum ];
		hand.frame    = CG_MapTorsoToWeaponFrame( ci, cent->pe.torso.frame );
		hand.oldframe = CG_MapTorsoToWeaponFrame( ci, cent->pe.torso.oldFrame );
		hand.backlerp = cent->pe.torso.backlerp;
		hand.pose = NULL;
	}
	// A short universal lowering works for the placeholder MD3s too, and does
	// not take animation-layer ownership away from the existing still-swap rule.
	// It is the same eased value the view models take, read once the layers
	// have run for this frame (CG_WeapAnim_BuildPose above): down over the
	// holster's time from where it is on screen, and coming home, never
	// snapped, when pmove gives the gun back with the holster unfinished.
	if ( !weapon->viewModel ) {
		VectorMA( hand.origin, -24.0f * CG_WeapAnim_LadderLower(), cg.refdef.viewaxis[2], hand.origin );
	}

	hand.renderfx = RF_DEPTHHACK | RF_FIRST_PERSON | RF_MINLIGHT;

	if ( weapon->viewModel ) {
		// Arms and gun are one skeleton, so there is no parent to hang a child
		// off: the model IS the view and it draws directly. The pose set above
		// is what animates it.
		//
		// No muzzle flash or spinning barrel on this path yet - those are md3
		// children placed with tag_flash / tag_barrel, and an IQM viewmodel
		// wants its own tags. Wire them once the model is confirmed on screen.
		hand.hModel = weapon->viewModel;
		trap_R_AddRefEntityToScene( &hand );
		return;
	}

	hand.hModel = weapon->handsModel;

	// add everything onto the hand
	CG_AddPlayerWeapon( &hand, ps, &cg.predictedPlayerEntity, ps->persistant[PERS_TEAM] );
}

/*
==============================================================================

WEAPON SELECTION

==============================================================================
*/

/*
===================
CG_DrawWeaponSelect
===================
*/
void CG_DrawWeaponSelect( void ) {
	int		i;
	int		bits;
	int		count;
	int		x, y, w;
	char	*name;
	float	*color;

	// don't display if dead
	if ( cg.predictedPlayerState.stats[STAT_HEALTH] <= 0 ) {
		return;
	}

	color = CG_FadeColor( cg.weaponSelectTime, WEAPON_SELECT_TIME );
	if ( !color ) {
		return;
	}
	trap_R_SetColor( color );

	// showing weapon select clears pickup item display, but not the blend blob
	cg.itemPickupTime = 0;

	// count the number of weapons owned
	bits = cg.snap->ps.stats[ STAT_WEAPONS ];
	count = 0;
	for ( i = 1 ; i < MAX_WEAPONS ; i++ ) {
		if ( (bits & ( 1 << i )) && BG_BaseWeapon(i) == i ) {
			count++;
		}
	}

	x = 320 - count * 20;
	y = 380;

	for ( i = 1 ; i < MAX_WEAPONS ; i++ ) {
		if ( !( bits & ( 1 << i ) ) || BG_BaseWeapon(i) != i ) {
			continue;
		}

		CG_RegisterWeapon( i );

		// draw weapon icon
		CG_DrawPic( x, y, 32, 32, cg_weapons[i].weaponIcon );

		// draw selection marker
		if ( i == BG_BaseWeapon(cg.weaponSelect) ) {
			CG_DrawPic( x-4, y-4, 40, 40, cgs.media.selectShader );
		}

		// no ammo cross on top
		if ( !cg.snap->ps.ammo[ i ] ) {
			CG_DrawPic( x, y, 32, 32, cgs.media.noammoShader );
		}

		x += 40;
	}

	// draw the selected name
	if ( cg_weapons[ cg.weaponSelect ].item ) {
		name = cg_weapons[ cg.weaponSelect ].item->pickup_name;
		if ( name ) {
			w = CG_DrawStrlen( name ) * BIGCHAR_WIDTH;
			x = ( SCREEN_WIDTH - w ) / 2;
			CG_DrawBigStringColor(x, y - 22, name, color);
		}
	}

	trap_R_SetColor( NULL );
}


/*
===============
CG_WeaponSelectable
===============
*/
static qboolean CG_WeaponSelectable( int i ) {
	if ( !cg.snap->ps.ammo[i] ) {
		return qfalse;
	}
	if ( ! (cg.snap->ps.stats[ STAT_WEAPONS ] & ( 1 << i ) ) ) {
		return qfalse;
	}

	return qtrue;
}

// Select a slot's gun in one of its firing modes. The selection is local
// intent, as MW2's cg.weaponSelect is: a press counts at once, so two presses
// before the next snapshot are still two presses.
static void CG_SelectWeaponSlotMode( const playerState_t *ps, int slot, qboolean alternate ) {
	if (slot < 0 || slot >= SLOT_COUNT) slot = SLOT_PRIMARY;
	cg.weaponSelectSlot = slot;
	cg.weaponSelectAlternate = alternate &&
		BG_AlternateWeapon(ps->stats[STAT_SLOT_PRIMARY + slot]) != WP_NONE;
	cg.weaponSelectGeneration = cg.snap->ps.slotFlags[slot] & BG_GUN_GENERATION;
	cg.weaponSelect = BG_RequestedWeapon(ps, BG_WeaponCommand(ps, slot, cg.weaponSelectAlternate));
}

// The slot as the server has it: the mode that instance was last raised in.
// For following what is in hand (a cancelled offhand, a pickup's new gun),
// never for the cycle.
static void CG_SelectWeaponSlot( const playerState_t *ps, int slot ) {
	if (slot < 0 || slot >= SLOT_COUNT) slot = SLOT_PRIMARY;
	CG_SelectWeaponSlotMode( ps, slot, (ps->slotFlags[slot] & BG_GUN_ALTERNATE) != 0 );
}

// MW2's CycleWeapPrimary (59ed40), which weapnext and weapprev both run. From
// an underbarrel (an altmode weapon) it selects the gun that carries it,
// whichever way the cycle runs (59ed8c-59edce). From any other gun it selects
// the next one, and that gun comes up in its own mode: the cycle lands on an
// alternate only where the weapon file says altModeSameWeapon (59eee3-59ef09),
// and no MW2 multiplayer weapon does. So it is two presses from the Masterkey
// to the next gun, and the cycle never selects the Masterkey. It starts from
// the latest selection, not from the gun in hand (cg.weaponSelect, 59ed68).
// MW2's ignoreEmpty (its third argument, 59eebf-59eecf; only the out-of-ammo
// change passes it) skips a next gun whose own mode has nothing in its
// magazine or reserve, and then nothing is selected: false. The underbarrel's
// step to its gun asks no ammo (59ed8c-59edce).
static qboolean CG_SlotModeHasAmmo( const playerState_t *ps, int slot, qboolean alternate ) {
	bg_weaponInstance_t gun;
	BG_GetSlot( ps, slot, &gun );
	if ( gun.weapon <= WP_NONE || gun.weapon >= WP_NUM_WEAPONS ||
	     !( ps->stats[STAT_WEAPONS] & ( 1 << gun.weapon ) ) ) {
		return qfalse;
	}
	return alternate ? gun.altAmmo + gun.altReserve > 0 : gun.ammo + gun.reserve > 0;
}
static qboolean CG_CycleWeapon( const playerState_t *ps, qboolean ignoreEmpty ) {
	int next;
	if ( cg.weaponSelectAlternate && cg.weaponSelectSlot >= 0 && cg.weaponSelectSlot < SLOT_COUNT &&
	     BG_AlternateWeapon( ps->stats[STAT_SLOT_PRIMARY + cg.weaponSelectSlot] ) != WP_NONE ) {
		CG_SelectWeaponSlotMode( ps, cg.weaponSelectSlot, qfalse );
		return qtrue;
	}
	next = ( cg.weaponSelectSlot + 1 ) % SLOT_COUNT;
	if ( ignoreEmpty && !CG_SlotModeHasAmmo( ps, next, qfalse ) ) {
		return qfalse;
	}
	CG_SelectWeaponSlotMode( ps, next, qfalse );
	return qtrue;
}

/*
===============
CG_NextWeapon_f
===============
*/
void CG_NextWeapon_f( void ) {
	playerState_t	*ps;
	int				want;

	if ( !cg.snap ) {
		return;
	}
	if ( cg.snap->ps.pm_flags & PMF_FOLLOW ) {
		return;
	}
	// MW2's WeaponCycleAllowed (59d590) and ActionSlotUsageAllowed (59d6f0)
	// refuse a frozen player: a Y in the countdown is not kept for after it.
	if ( cg.predictedPlayerState.pm_flags & PMF_FROZEN ) {
		return;
	}
	// WeaponCycleAllowed also refuses Y and weapprev, not the alt toggle,
	// until the out-of-ammo change's lockout has run out (59d5cd-59d5d3):
	// a press then is lost, and the change that went for a gun with ammo
	// goes on.
	if ( cg.time < cg.weaponForcedSelectTime ) {
		return;
	}

	ps = &cg.predictedPlayerState;
	// MW2's weapnext (59d5f0-59d622): an offhand still to be thrown (its
	// states INIT, PREPARE and HOLD in the predicted playerstate) whose data
	// says offhandHoldIsCancelable gets only the cancel, a bit in cgame's
	// extra buttons (59d618) that the draw hands the client beside the
	// selection (CG_UserCmdValue). No other Y sets it: the frag and flash
	// cannot be cancelled, so their Y asks for the other slot, which waits
	// for the gun's return, and a Y made before prediction shows the
	// equipment is an ordinary selection (the equipment comes out).
	if (!(ps->weaponAction & WA_FIRED) &&
		BG_OffhandCancelable(BG_QuickActionWeapon(ps, ps->weaponAction))) {
		cg.weaponSwapPress = qtrue;
		CG_SelectWeaponSlot(ps, ps->stats[STAT_ACTIVE_SLOT]);
		cg.weaponSelectTime = cg.time;
		return;
	}

	// Two slots: melee and equipment are NOT slots - they are temporary
	// actions that return here. The cycle runs from the requested selection,
	// not the last acknowledged active slot: a second press counts even before
	// a server snapshot lands.
	CG_CycleWeapon( ps, qfalse );
	want = cg.weaponSelect;

	if ( want <= WP_NONE || want >= WP_NUM_WEAPONS ) {
		return;					// empty slot - nothing to swap to
	}
	if ( !( ps->stats[STAT_WEAPONS] & ( 1 << want ) ) ) {
		return;
	}

	cg.weaponSelectTime = cg.time;
	cg.weaponSelect     = want;
}

/*
===============
CG_UserCmdValue

What the draw hands the client for its next command (trap_SetUserCmdValue):
the selection, and a Y's cancel made since the last draw, once. The slot
carries the generation the latest snapshot shows for it, so the server can tell
a selection made before a pickup reached us.

MW2's draw hands over the weapon and cgame's extra buttons together
(CL_SetUserCmdWeapons 0x4EB3B0, CL_SetExtraButtons 0x4EB3BD, the buttons zeroed
at 0x4EB3C2), and its CL_FinishMove puts those buttons in the next command it
builds (0x5A677D-0x5A6785). So a Y's cancel is first seen by Pmove on the
command a Y's selection is, the one after the frame its key ran in, and it is
no console text: a wait in the bind that pressed it cannot hold it back.
===============
*/
int CG_UserCmdValue( void ) {
	int value = cg.snap ? BG_WeaponCommand( &cg.snap->ps, cg.weaponSelectSlot, cg.weaponSelectAlternate ) :
		BG_SLOT_COMMAND + cg.weaponSelectSlot;
	if ( cg.weaponSwapPress ) {
		cg.weaponSwapPress = qfalse;
		value |= USERCMD_VALUE_SWAP_PRESS;
	}
	return value;
}

/*
===============
CG_PrevWeapon_f
===============
*/
void CG_PrevWeapon_f( void ) {
	// With 2 slots prev and next are the same step, and MW2's cycle leaves an
	// underbarrel for its gun in either direction.
	CG_NextWeapon_f();
}

/* The underbarrel is a mode of the selected inventory instance. All timing and
 * readiness belong to the shared weapon code. This is MW2's alt toggle
 * (+actionslot 3: CG_ActionSlotDown_f 59f090, ToggleWeaponAltMode 59f030,
 * CG_AltWeaponToggleIndex 59ef70). It is refused while a gun is going down
 * (59d6f9) and while a mode change's own raise runs (59f030); an ordinary
 * raise takes it. From either mode it selects the other. From a gun with no
 * other mode it selects the next gun that has one, in that mode, and that is
 * one ordinary change (59f002-59f00f). */
void CG_AltWeapon_f( void ) {
	playerState_t *ps;
	int slot, i;
	if (!cg.snap || (cg.snap->ps.pm_flags & PMF_FOLLOW)) return;
	// MW2's WeaponCycleAllowed (59d590) and ActionSlotUsageAllowed (59d6f0)
	// refuse a frozen player: a Y in the countdown is not kept for after it.
	if ( cg.predictedPlayerState.pm_flags & PMF_FROZEN ) {
		return;
	}
	CG_ValidateWeaponSelect();
	ps = &cg.predictedPlayerState;
	if ( ps->weaponstate == WEAPON_DROPPING ||
	     ( ps->weaponstate == WEAPON_RAISING && ps->weaponDraw == WDRAW_ALT ) ) return;
	slot = cg.weaponSelectSlot;
	if ( BG_AlternateWeapon( ps->stats[STAT_SLOT_PRIMARY + slot] ) != WP_NONE ) {
		CG_SelectWeaponSlotMode( ps, slot, !cg.weaponSelectAlternate );
	} else {
		for ( i = 1; i < SLOT_COUNT; i++ ) {
			int gun;
			slot = ( cg.weaponSelectSlot + i ) % SLOT_COUNT;
			gun = ps->stats[STAT_SLOT_PRIMARY + slot];
			if ( gun > WP_NONE && gun < WP_NUM_WEAPONS && BG_AlternateWeapon( gun ) != WP_NONE &&
			     ( ps->stats[STAT_WEAPONS] & ( 1 << gun ) ) ) break;
		}
		if ( i == SLOT_COUNT ) return;
		CG_SelectWeaponSlotMode( ps, slot, qtrue );
	}
	cg.weaponSelectTime = cg.time;
}

/*
===============
CG_Weapon_f
===============
*/
void CG_Weapon_f( void ) {
	int		num;

	if ( !cg.snap ) {
		return;
	}
	if ( cg.snap->ps.pm_flags & PMF_FOLLOW ) {
		return;
	}
	// MW2's WeaponCycleAllowed (59d590) and ActionSlotUsageAllowed (59d6f0)
	// refuse a frozen player: a Y in the countdown is not kept for after it.
	if ( cg.predictedPlayerState.pm_flags & PMF_FROZEN ) {
		return;
	}
	// MW2 has no number select: every selection but the alt toggle goes
	// through WeaponCycleAllowed, which also holds it off while the
	// out-of-ammo change's lockout runs (59d5cd-59d5d3), as CG_NextWeapon_f.
	if ( cg.time < cg.weaponForcedSelectTime ) {
		return;
	}

	num = atoi( CG_Argv( 1 ) );

	if ( num < 1 || num > MAX_WEAPONS-1 ) {
		return;
	}

	cg.weaponSelectTime = cg.time;

	if ( ! ( cg.snap->ps.stats[STAT_WEAPONS] & ( 1 << num ) ) ) {
		return;		// don't have the weapon
	}
	if ( BG_BaseWeapon(num) != cg.snap->ps.stats[STAT_SLOT_PRIMARY] &&
	     BG_BaseWeapon(num) != cg.snap->ps.stats[STAT_SLOT_SECONDARY] ) {
		return; // melee/equipment are button actions, never standalone selections
	}

	cg.weaponSelect = num;
	cg.weaponSelectSlot = BG_RequestedSlot(&cg.snap->ps, num);
	cg.weaponSelectAlternate = BG_BaseWeapon(num) != num;
	cg.weaponSelectGeneration = cg.snap->ps.slotFlags[cg.weaponSelectSlot] & BG_GUN_GENERATION;
}

/*
===================
CG_OutOfAmmoChange

MW2's (5a07c0), from the player's own out-of-ammo event (CG_EntityEvent
4dd77e, through 5041f7, which passes no forceCycle): the gun in hand has
nothing in its magazine and nothing in reserve, after its last shot
(BG_SwitchWeaponsIfEmpty, 576320) or on a dry pull of the trigger
(PM_Weapon_CheckFiringAmmo, 577080). It runs on the predicted state and
selects as a Y does, with no swap press; pmove then changes guns as for any
selection, so the freeze, the change gates and the drop and raise times are
the ordinary ones. From a gun that is not an underbarrel it then holds Y off
for CG_EMPTY_SWITCH_LOCKOUT, as MW2's does.
===================
*/
void CG_OutOfAmmoChange( void ) {
	const playerState_t	*ps;
	int					slot, gun;

	if ( !cg.snap || ( cg.snap->ps.pm_flags & PMF_FOLLOW ) ) {
		return;
	}
	ps = &cg.predictedPlayerState;
	if ( ps->pm_type >= PM_DEAD ) {		// 5a07e7
		return;
	}
	slot = ps->stats[STAT_ACTIVE_SLOT];
	if ( slot < 0 || slot >= SLOT_COUNT ) {
		return;
	}
	// The gun the event is about is the slot's, in the mode it was raised in:
	// MW2's ps.weapon, which an offhand pulled meanwhile never replaces.
	gun = BG_ActiveSlotWeapon( ps );
	// From a gun that is not an underbarrel MW2 holds Y and weapprev off for
	// a while (5a0847-5a0865, CG_NextWeapon_f), before it looks for anything
	// to select: also when nothing is then selected. The alt toggle is not
	// held off.
	if ( BG_BaseWeapon( gun ) == gun ) {
		cg.weaponForcedSelectTime = cg.time + CG_EMPTY_SWITCH_LOCKOUT;
	}

	// Not a scan of weapon numbers, as stock Q3's was: melee and equipment are
	// in the weapon enum above the guns, and a scan handed over a flashbang.
	// Each selection is stamped as MW2's CG_SelectWeaponIndex stamps it
	// (48bb03); a change that selects nothing stamps nothing.
	// An underbarrel (MW2's altmode weapon, 5a0891) whose gun has ammo selects
	// that gun in its own mode (5a08a3-5a08c4): MW2's alt switch, with its alt
	// drop and raise.
	if ( BG_BaseWeapon( gun ) != gun && CG_SlotModeHasAmmo( ps, slot, qfalse ) ) {
		CG_SelectWeaponSlotMode( ps, slot, qfalse );
		cg.weaponSelectTime = cg.time;
		return;
	}
	// Otherwise MW2's cycle skipping empty guns (CycleWeapPrimary(lc, 1, 1, 0),
	// 5a08dc), from the latest selection: from an underbarrel still selected
	// that is its gun, ammo or not; from any other selection (the gun in hand,
	// or the rifle a Y has already asked for) the next gun in its own mode if
	// that has ammo.
	if ( CG_CycleWeapon( ps, qtrue ) ) {
		cg.weaponSelectTime = cg.time;
		return;
	}
	// The cycle found nothing: an underbarrel still goes to its gun
	// (5a08e8-5a08fa); any other gun stays and clicks, as the event asks for
	// no forced cycle (5a0906-5a090b).
	if ( BG_BaseWeapon( gun ) != gun ) {
		CG_SelectWeaponSlotMode( ps, slot, qfalse );
		cg.weaponSelectTime = cg.time;
	}
}

/*
===============
CG_ValidateWeaponSelect

Selection is a stable slot, not the gun ID that happened to occupy it in an
older snapshot. Updating its HUD label never undoes a more recent Y press.
===============
*/
void CG_ValidateWeaponSelect( void ) {
	playerState_t	*ps;

	if ( !cg.snap ) {
		return;
	}
	ps  = &cg.snap->ps;
	if (cg.predictedPlayerState.weaponAction & WA_RETURNING) {
		CG_SelectWeaponSlot(&cg.predictedPlayerState,
			cg.predictedPlayerState.stats[STAT_ACTIVE_SLOT]);
		return;
	}
	if (cg.weaponSelectSlot < 0 || cg.weaponSelectSlot >= SLOT_COUNT ||
		cg.weaponSelectGeneration != (ps->slotFlags[cg.weaponSelectSlot] & BG_GUN_GENERATION)) {
		// A pickup replaces an instance, not the latest requested slot. Its new
		// mode is the only reason a snapshot may replace local mode intent.
		CG_SelectWeaponSlot(ps, cg.weaponSelectSlot < 0 || cg.weaponSelectSlot >= SLOT_COUNT ?
			ps->stats[STAT_ACTIVE_SLOT] : cg.weaponSelectSlot);
	}
	if (BG_AlternateWeapon(ps->stats[STAT_SLOT_PRIMARY + cg.weaponSelectSlot]) == WP_NONE)
		cg.weaponSelectAlternate = qfalse;
	cg.weaponSelect = BG_RequestedWeapon(ps,
		BG_WeaponCommand(ps, cg.weaponSelectSlot, cg.weaponSelectAlternate));
}



/*
===================================================================================================

WEAPON EVENTS

===================================================================================================
*/

/*
================
CG_FireWeapon

Caused by an EV_FIRE_WEAPON event. The event names the gun that fired: by the
time its ring slot is played the entity may hold an offhand already, as MW2's
es.weapon never does. A fire event with no gun (a map shooter's) is the
entity's own weapon.
================
*/
void CG_FireWeapon( centity_t *cent, int weapon ) {
	entityState_t *ent;
	int				c;
	weaponInfo_t	*weap;

	ent = &cent->currentState;
	if ( weapon == WP_NONE ) {
		weapon = ent->weapon;
	}
	if ( weapon == WP_NONE ) {
		return;
	}
	if ( weapon < 0 || weapon >= WP_NUM_WEAPONS ) {
		CG_Error( "CG_FireWeapon: weapon %i out of range", weapon );
		return;
	}
	CG_RegisterWeapon( weapon );
	weap = &cg_weapons[ weapon ];

	// mark the entity as muzzle flashing, so when it is added it will
	// append the flash to the weapon model
	cent->muzzleFlashTime = cg.time;
	// the third-person flash is this gun's, which the entity may no longer
	// hold (CG_AddPlayerWeapon). A fire with no flash (a throw) puts none
	// out: MW2's flash is an effect of its own fire event.
	if ( weap->flashModel ) {
		cent->muzzleFlashGunTime = cg.time;
		cent->muzzleFlashGun = weapon;
	}

	// the shot's tracer and impacts: the server sends none (MW2's
	// sv_clientSideBullets, CG_FireWeapon 4fb2df). Every fire event, the
	// lightning gun's after its first too.
	CG_FireBullets( cent, weapon );

	// lightning gun only does this this on initial press
	if ( weapon == WP_LIGHTNING ) {
		if ( cent->pe.lightningFiring ) {
			return;
		}
	}

	if( weapon == WP_RAILGUN ) {
		cent->pe.railFireTime = cg.time;
	}

	// play quad sound if needed
	if ( cent->currentState.powerups & ( 1 << PW_QUAD ) ) {
		trap_S_StartSound (NULL, cent->currentState.number, CHAN_ITEM, cgs.media.quadSound );
	}

	// play a sound
	for ( c = 0 ; c < 4 ; c++ ) {
		if ( !weap->flashSound[c] ) {
			break;
		}
	}
	if ( c > 0 ) {
		c = rand() % c;
		if ( weap->flashSound[c] )
		{
			trap_S_StartSound( NULL, ent->number, CHAN_WEAPON, weap->flashSound[c] );
		}
	}

	// do brass ejection
	if ( weap->ejectBrassFunc && cg_brassTime.integer > 0 ) {
		weap->ejectBrassFunc( cent );
	}
}

/*
================
CG_PrepOffhand

Caused by an EV_PREP_OFFHAND event: MW2's (501c40) plays the offhand's
pullbackSoundPlayer in the player's own view and its pullbackSound for
everyone else, each only if the weapon has one.
================
*/
void CG_PrepOffhand( centity_t *cent, int weapon ) {
	sfxHandle_t sound;
	if ( weapon <= WP_NONE || weapon >= WP_NUM_WEAPONS ) {
		return;
	}
	CG_RegisterWeapon( weapon );
	sound = CG_EventPlayerView( cent ) ? cg_weapons[weapon].pullbackSoundPlayer : cg_weapons[weapon].pullbackSound;
	if ( sound ) {
		trap_S_StartSound( NULL, cent->currentState.number, CHAN_WEAPON, sound );
	}
}


/*
=================
CG_MissileHitWall

Caused by an EV_MISSILE_MISS event, or directly by local bullet tracing
=================
*/
void CG_MissileHitWall( int weapon, int clientNum, vec3_t origin, vec3_t dir, impactSound_t soundType ) {
	qhandle_t		mod;
	qhandle_t		mark;
	qhandle_t		shader;
	sfxHandle_t		sfx;
	float			radius;
	float			light;
	vec3_t			lightColor;
	localEntity_t	*le;
	int				r;
	qboolean		alphaFade;
	qboolean		isSprite;
	int				duration;
	vec3_t			sprOrg;
	vec3_t			sprVel;

	mod = 0;
	shader = 0;
	light = 0;
	lightColor[0] = 1;
	lightColor[1] = 1;
	lightColor[2] = 0;

	// set defaults
	isSprite = qfalse;
	duration = 600;

	switch ( weapon ) {
	default:
#ifdef MISSIONPACK
	case WP_NAILGUN:
		if( soundType == IMPACTSOUND_FLESH ) {
			sfx = cgs.media.sfx_nghitflesh;
		} else if( soundType == IMPACTSOUND_METAL ) {
			sfx = cgs.media.sfx_nghitmetal;
		} else {
			sfx = cgs.media.sfx_nghit;
		}
		mark = cgs.media.holeMarkShader;
		radius = 12;
		break;
#endif
	case WP_LIGHTNING:
		// no explosion at LG impact, it is added with the beam
		r = rand() & 3;
		if ( r < 2 ) {
			sfx = cgs.media.sfx_lghit2;
		} else if ( r == 2 ) {
			sfx = cgs.media.sfx_lghit1;
		} else {
			sfx = cgs.media.sfx_lghit3;
		}
		mark = cgs.media.holeMarkShader;
		radius = 12;
		break;
#ifdef MISSIONPACK
	case WP_PROX_LAUNCHER:
		mod = cgs.media.dishFlashModel;
		shader = cgs.media.grenadeExplosionShader;
		sfx = cgs.media.sfx_proxexp;
		mark = cgs.media.burnMarkShader;
		radius = 64;
		light = 300;
		isSprite = qtrue;
		break;
#endif
	case WP_SEMTEX:
	case WP_GRENADE_LAUNCHER:
		mod = cgs.media.dishFlashModel;
		shader = cgs.media.grenadeExplosionShader;
		sfx = cgs.media.sfx_rockexp;
		mark = cgs.media.burnMarkShader;
		radius = 64;
		light = 300;
		isSprite = qtrue;
		break;
	case WP_ROCKET_LAUNCHER:
		mod = cgs.media.dishFlashModel;
		shader = cgs.media.rocketExplosionShader;
		sfx = cgs.media.sfx_rockexp;
		mark = cgs.media.burnMarkShader;
		radius = 64;
		light = 300;
		isSprite = qtrue;
		duration = 1000;
		lightColor[0] = 1;
		lightColor[1] = 0.75;
		lightColor[2] = 0.0;
		if (cg_oldRocket.integer == 0) {
			// explosion sprite animation
			VectorMA( origin, 24, dir, sprOrg );
			VectorScale( dir, 64, sprVel );

			CG_ParticleExplosion( "explode1", sprOrg, sprVel, 1400, 20, 30 );
		}
		break;
	case WP_RAILGUN:
		mod = cgs.media.ringFlashModel;
		shader = cgs.media.railExplosionShader;
		//sfx = cgs.media.sfx_railg;
		sfx = cgs.media.sfx_plasmaexp;
		mark = cgs.media.energyMarkShader;
		radius = 24;
		break;
	case WP_PLASMAGUN:
		mod = cgs.media.ringFlashModel;
		shader = cgs.media.plasmaExplosionShader;
		sfx = cgs.media.sfx_plasmaexp;
		mark = cgs.media.energyMarkShader;
		radius = 16;
		break;
	case WP_BFG:
		mod = cgs.media.dishFlashModel;
		shader = cgs.media.bfgExplosionShader;
		sfx = cgs.media.sfx_rockexp;
		mark = cgs.media.burnMarkShader;
		radius = 32;
		isSprite = qtrue;
		break;
	case WP_SHOTGUN:
		mod = cgs.media.bulletFlashModel;
		shader = cgs.media.bulletExplosionShader;
		mark = cgs.media.bulletMarkShader;
		sfx = 0;
		radius = 4;
		break;

#ifdef MISSIONPACK
	case WP_CHAINGUN:
		mod = cgs.media.bulletFlashModel;
		if( soundType == IMPACTSOUND_FLESH ) {
			sfx = cgs.media.sfx_chghitflesh;
		} else if( soundType == IMPACTSOUND_METAL ) {
			sfx = cgs.media.sfx_chghitmetal;
		} else {
			sfx = cgs.media.sfx_chghit;
		}
		mark = cgs.media.bulletMarkShader;

		radius = 8;
		break;
#endif

	case WP_MACHINEGUN:
		mod = cgs.media.bulletFlashModel;
		shader = cgs.media.bulletExplosionShader;
		mark = cgs.media.bulletMarkShader;

		r = rand() & 3;
		if ( r == 0 ) {
			sfx = cgs.media.sfx_ric1;
		} else if ( r == 1 ) {
			sfx = cgs.media.sfx_ric2;
		} else {
			sfx = cgs.media.sfx_ric3;
		}

		radius = 8;
		break;
	}

	if ( sfx ) {
		trap_S_StartSound( origin, ENTITYNUM_WORLD, CHAN_AUTO, sfx );
	}

	//
	// create the explosion
	//
	if ( mod ) {
		le = CG_MakeExplosion( origin, dir, 
							   mod,	shader,
							   duration, isSprite );
		le->light = light;
		VectorCopy( lightColor, le->lightColor );
		if ( weapon == WP_RAILGUN ) {
			// colorize with client color
			VectorCopy( cgs.clientinfo[clientNum].color1, le->color );
			le->refEntity.shaderRGBA[0] = le->color[0] * 0xff;
			le->refEntity.shaderRGBA[1] = le->color[1] * 0xff;
			le->refEntity.shaderRGBA[2] = le->color[2] * 0xff;
			le->refEntity.shaderRGBA[3] = 0xff;
		}
	}

	//
	// impact mark
	//
	alphaFade = (mark == cgs.media.energyMarkShader);	// plasma fades alpha, all others fade color
	if ( weapon == WP_RAILGUN ) {
		float	*color;

		// colorize with client color
		color = cgs.clientinfo[clientNum].color1;
		CG_ImpactMark( mark, origin, dir, random()*360, color[0],color[1], color[2],1, alphaFade, radius, qfalse );
	} else {
		CG_ImpactMark( mark, origin, dir, random()*360, 1,1,1,1, alphaFade, radius, qfalse );
	}
}


/*
=================
CG_MissileHitPlayer
=================
*/
void CG_MissileHitPlayer( int weapon, vec3_t origin, vec3_t dir, int entityNum ) {
	CG_Bleed( origin, entityNum );

	// some weapons will make an explosion with the blood, while
	// others will just make the blood
	switch ( weapon ) {
	case WP_SEMTEX:
	case WP_GRENADE_LAUNCHER:
	case WP_ROCKET_LAUNCHER:
#ifdef MISSIONPACK
	case WP_NAILGUN:
	case WP_CHAINGUN:
	case WP_PROX_LAUNCHER:
#endif
		CG_MissileHitWall( weapon, 0, origin, dir, IMPACTSOUND_FLESH );
		break;
	default:
		break;
	}
}



/*
============================================================================

CLIENT-SIDE BULLET TRACES

============================================================================
*/

/*
================
CG_PlayerHitVolumesTrace

A bullet or pellet against one player's hit volumes past the move box
(BG_PlayerHitVolumes, owner's decision D7: Peace's approximation of MW2's
skeleton), the same function the server's damage traces use, fed the same
way: the player's entity state and the box the trace tests it at. The engine
trace has already tested the box; the nearest other volume entered before
what it hit becomes the hit, at its own fraction and face.
================
*/
void CG_PlayerHitVolumesTrace( trace_t *tr, const vec3_t start, const vec3_t end, int entityNum,
	const entityState_t *es, const vec3_t origin, const vec3_t mins, const vec3_t maxs ) {
	bgHitVolume_t	vols[BG_MAX_HIT_VOLUMES];
	vec3_t			normal;
	float			f;
	int				i, n;

	n = BG_PlayerHitVolumes( es, origin, mins, maxs, vols );
	for ( i = 0; i < n; i++ ) {
		if ( vols[i].type == HITVOL_BOX ) {
			continue;	// the engine trace's
		}
		if ( !BG_HitVolumeTrace( &vols[i], start, end, &f, normal ) || f >= tr->fraction ) {
			continue;
		}
		tr->fraction = f;
		tr->endpos[0] = start[0] + f * ( end[0] - start[0] );
		tr->endpos[1] = start[1] + f * ( end[1] - start[1] );
		tr->endpos[2] = start[2] + f * ( end[2] - start[2] );
		VectorCopy( normal, tr->plane.normal );
		tr->plane.dist = DotProduct( tr->endpos, normal );
		tr->entityNum = entityNum;
		tr->surfaceFlags = 0;
		tr->contents = CONTENTS_BODY;
		tr->startsolid = tr->allsolid = qfalse;
	}
}

/*
================
CG_ShotTrace

A drawn shot's trace. The viewed player (the one cg.predictedPlayerState is)
is never among a snapshot's entities, so their own box is tested as well:
someone else's bullet stops in them, as the server's did. Only while they
have a body there: a viewer with no health and no PM_DEAD corpse (S&D's
player out of the round, or waiting for the next one) is unlinked on the
server, and the bullet goes through.

A bullet or a pellet (hitVolumes) also tests every player's bullet-only hit
volumes past the box (BG_PlayerHitVolumes, owner's decision D7), as the
server's damage trace does: the viewed player's from their own playerstate,
through the entity conversion the server's entity comes from.
================
*/
static void CG_ShotTrace( trace_t *tr, const vec3_t start, const vec3_t end, int shooter, int mask,
	qboolean hitVolumes ) {
	playerState_t	*ps = &cg.predictedPlayerState;
	entityState_t	es;
	trace_t		body;
	vec3_t		mins, maxs;

	CG_Trace( tr, start, NULL, NULL, end, shooter, mask );
	if ( !( mask & CONTENTS_BODY ) ) {
		return;
	}
	if ( hitVolumes ) {
		CG_ShotHitVolumes( tr, start, end, shooter );
	}
	if ( shooter == ps->clientNum ) {
		return;
	}
	if ( ps->pm_type == PM_SPECTATOR || ps->pm_type == PM_NOCLIP || ps->pm_type == PM_INTERMISSION ||
	     ps->pm_type == PM_SPINTERMISSION || ps->persistant[PERS_TEAM] == TEAM_SPECTATOR ||
	     ( ps->stats[STAT_HEALTH] <= 0 && ps->pm_type != PM_DEAD ) ) {
		return;
	}
	BG_PlayerBox( ps, mins, maxs );
	trap_CM_TransformedBoxTrace( &body, start, end, NULL, NULL, trap_CM_TempBoxModel( mins, maxs ),
		mask, ps->origin, vec3_origin );
	if ( body.fraction < tr->fraction ) {
		body.entityNum = ps->clientNum;
		*tr = body;
	}
	if ( hitVolumes ) {
		memset( &es, 0, sizeof( es ) );
		BG_PlayerStateToEntityState( ps, &es, qfalse );
		CG_PlayerHitVolumesTrace( tr, start, end, ps->clientNum, &es, ps->origin, mins, maxs );
	}
}

/*
================
CG_ShotHitsPlayer

Whether a drawn shot's trace ended in a player (blood, not a wall's mark).
================
*/
static qboolean CG_ShotHitsPlayer( int entityNum ) {
	if ( entityNum == cg.predictedPlayerState.clientNum ) {
		return qtrue;
	}
	return entityNum >= 0 && entityNum < ENTITYNUM_MAX_NORMAL &&
		cg_entities[entityNum].currentState.eType == ET_PLAYER;
}


/*
============================================================================

SHOTGUN TRACING

============================================================================
*/

/*
================
CG_ShotgunPellet
================
*/
static void CG_ShotgunPellet( vec3_t start, vec3_t end, int skipNum ) {
	trace_t		tr;
	int sourceContentType, destContentType;

	CG_ShotTrace( &tr, start, end, skipNum, MASK_SHOT, qtrue );

	sourceContentType = CG_PointContents( start, 0 );
	destContentType = CG_PointContents( tr.endpos, 0 );

	// FIXME: should probably move this cruft into CG_BubbleTrail
	if ( sourceContentType == destContentType ) {
		if ( sourceContentType & CONTENTS_WATER ) {
			CG_BubbleTrail( start, tr.endpos, 32 );
		}
	} else if ( sourceContentType & CONTENTS_WATER ) {
		trace_t trace;

		trap_CM_BoxTrace( &trace, end, start, NULL, NULL, 0, CONTENTS_WATER );
		CG_BubbleTrail( start, trace.endpos, 32 );
	} else if ( destContentType & CONTENTS_WATER ) {
		trace_t trace;

		trap_CM_BoxTrace( &trace, start, end, NULL, NULL, 0, CONTENTS_WATER );
		CG_BubbleTrail( tr.endpos, trace.endpos, 32 );
	}

	if (  tr.surfaceFlags & SURF_NOIMPACT ) {
		return;
	}
	if ( tr.entityNum == ENTITYNUM_NONE ) {
		return;		// nothing in the way: the server's pellet hits nothing either
	}

	if ( CG_ShotHitsPlayer( tr.entityNum ) ) {
		CG_MissileHitPlayer( WP_SHOTGUN, tr.endpos, tr.plane.normal, tr.entityNum );
	} else {
		if ( tr.surfaceFlags & SURF_NOIMPACT ) {
			// SURF_NOIMPACT will not make a flame puff or a mark
			return;
		}
		if ( tr.surfaceFlags & SURF_METALSTEPS ) {
			CG_MissileHitWall( WP_SHOTGUN, 0, tr.endpos, tr.plane.normal, IMPACTSOUND_METAL );
		} else {
			CG_MissileHitWall( WP_SHOTGUN, 0, tr.endpos, tr.plane.normal, IMPACTSOUND_DEFAULT );
		}
	}
}

/*
================
CG_ShotgunPattern

Perform the same traces the server did to locate the
hit splashes: the server's own pattern (bg_misc.c), from the same seed
================
*/
static void CG_ShotgunPattern( vec3_t origin, vec3_t aim, int seed, int otherEntNum ) {
	int			i;
	vec3_t		end;
	vec3_t		forward, right, up;

	BG_ShotgunAxes( aim, forward, right, up );

	// generate the "random" spread pattern
	for ( i = 0 ; i < DEFAULT_SHOTGUN_COUNT ; i++ ) {
		BG_ShotgunPelletEnd( &seed, origin, forward, right, up, end );
		CG_ShotgunPellet( origin, end, otherEntNum );
	}
}

/*
==============
CG_ShotgunFire
==============
*/
void CG_ShotgunFire( entityState_t *es ) {
	vec3_t	v;
	int		contents;

	VectorSubtract( es->origin2, es->pos.trBase, v );
	VectorNormalize( v );
	VectorScale( v, 32, v );
	VectorAdd( es->pos.trBase, v, v );
	if ( cgs.glconfig.hardwareType != GLHW_RAGEPRO ) {
		// ragepro can't alpha fade, so don't even bother with smoke
		vec3_t			up;

		contents = CG_PointContents( es->pos.trBase, 0 );
		if ( !( contents & CONTENTS_WATER ) ) {
			VectorSet( up, 0, 0, 8 );
			CG_SmokePuff( v, up, 32, 1, 1, 1, 0.33f, 900, cg.time, 0, LEF_PUFF_DONT_SCALE, cgs.media.shotgunSmokePuffShader );
		}
	}
	CG_ShotgunPattern( es->pos.trBase, es->origin2, es->eventParm, es->otherEntityNum );
}

/*
==============
CG_ShotgunBlast

A client-side shotgun shot: the smoke at the muzzle, then the pellets.
==============
*/
static void CG_ShotgunBlast( vec3_t muzzle, vec3_t forward, int seed, int shooter ) {
	vec3_t	v, up;

	if ( cgs.glconfig.hardwareType != GLHW_RAGEPRO &&
	     !( CG_PointContents( muzzle, 0 ) & CONTENTS_WATER ) ) {
		VectorMA( muzzle, 32, forward, v );
		VectorSet( up, 0, 0, 8 );
		CG_SmokePuff( v, up, 32, 1, 1, 1, 0.33f, 900, cg.time, 0, LEF_PUFF_DONT_SCALE, cgs.media.shotgunSmokePuffShader );
	}
	CG_ShotgunPattern( muzzle, forward, seed, shooter );
}

/*
============================================================================

BULLETS

============================================================================
*/


/*
===============
CG_Tracer
===============
*/
void CG_Tracer( vec3_t source, vec3_t dest ) {
	vec3_t		forward, right;
	polyVert_t	verts[4];
	vec3_t		line;
	float		len, begin, end;
	vec3_t		start, finish;
	vec3_t		midpoint;

	// tracer
	VectorSubtract( dest, source, forward );
	len = VectorNormalize( forward );

	// start at least a little ways from the muzzle
	if ( len < 100 ) {
		return;
	}
	begin = 50 + random() * (len - 60);
	end = begin + cg_tracerLength.value;
	if ( end > len ) {
		end = len;
	}
	VectorMA( source, begin, forward, start );
	VectorMA( source, end, forward, finish );

	line[0] = DotProduct( forward, cg.refdef.viewaxis[1] );
	line[1] = DotProduct( forward, cg.refdef.viewaxis[2] );

	VectorScale( cg.refdef.viewaxis[1], line[1], right );
	VectorMA( right, -line[0], cg.refdef.viewaxis[2], right );
	VectorNormalize( right );

	VectorMA( finish, cg_tracerWidth.value, right, verts[0].xyz );
	verts[0].st[0] = 0;
	verts[0].st[1] = 1;
	verts[0].modulate[0] = 255;
	verts[0].modulate[1] = 255;
	verts[0].modulate[2] = 255;
	verts[0].modulate[3] = 255;

	VectorMA( finish, -cg_tracerWidth.value, right, verts[1].xyz );
	verts[1].st[0] = 1;
	verts[1].st[1] = 0;
	verts[1].modulate[0] = 255;
	verts[1].modulate[1] = 255;
	verts[1].modulate[2] = 255;
	verts[1].modulate[3] = 255;

	VectorMA( start, -cg_tracerWidth.value, right, verts[2].xyz );
	verts[2].st[0] = 1;
	verts[2].st[1] = 1;
	verts[2].modulate[0] = 255;
	verts[2].modulate[1] = 255;
	verts[2].modulate[2] = 255;
	verts[2].modulate[3] = 255;

	VectorMA( start, cg_tracerWidth.value, right, verts[3].xyz );
	verts[3].st[0] = 0;
	verts[3].st[1] = 0;
	verts[3].modulate[0] = 255;
	verts[3].modulate[1] = 255;
	verts[3].modulate[2] = 255;
	verts[3].modulate[3] = 255;

	trap_R_AddPolyToScene( cgs.media.tracerShader, 4, verts );

	midpoint[0] = ( start[0] + finish[0] ) * 0.5;
	midpoint[1] = ( start[1] + finish[1] ) * 0.5;
	midpoint[2] = ( start[2] + finish[2] ) * 0.5;

	// add the tracer sound
	trap_S_StartSound( midpoint, ENTITYNUM_WORLD, CHAN_AUTO, cgs.media.tracerSound );

}


/*
======================
CG_CalcMuzzlePoint
======================
*/
static qboolean	CG_CalcMuzzlePoint( int entityNum, vec3_t muzzle ) {
	vec3_t		forward;
	centity_t	*cent;

	if ( entityNum == cg.snap->ps.clientNum ) {
		VectorCopy( cg.snap->ps.origin, muzzle );
		muzzle[2] += cg.snap->ps.viewheight;
		AngleVectors( cg.snap->ps.viewangles, forward, NULL, NULL );
		VectorMA( muzzle, 14, forward, muzzle );
		return qtrue;
	}

	cent = &cg_entities[entityNum];
	if ( !cent->currentValid ) {
		return qfalse;
	}

	VectorCopy( cent->currentState.pos.trBase, muzzle );

	AngleVectors( cent->currentState.apos.trBase, forward, NULL, NULL );
	muzzle[2] += cent->currentState.origin2[2];	// the shooter's eye (ps.viewheight)

	VectorMA( muzzle, 14, forward, muzzle );

	return qtrue;

}

/*
======================
CG_BulletTrail

A bullet's bubbles and, by cg_tracerChance, its tracer.
======================
*/
static void CG_BulletTrail( vec3_t start, vec3_t end ) {
	trace_t trace;
	int sourceContentType, destContentType;

	sourceContentType = CG_PointContents( start, 0 );
	destContentType = CG_PointContents( end, 0 );

	// do a complete bubble trail if necessary
	if ( ( sourceContentType == destContentType ) && ( sourceContentType & CONTENTS_WATER ) ) {
		CG_BubbleTrail( start, end, 32 );
	}
	// bubble trail from water into air
	else if ( ( sourceContentType & CONTENTS_WATER ) ) {
		trap_CM_BoxTrace( &trace, end, start, NULL, NULL, 0, CONTENTS_WATER );
		CG_BubbleTrail( start, trace.endpos, 32 );
	}
	// bubble trail from air into water
	else if ( ( destContentType & CONTENTS_WATER ) ) {
		trap_CM_BoxTrace( &trace, start, end, NULL, NULL, 0, CONTENTS_WATER );
		CG_BubbleTrail( trace.endpos, end, 32 );
	}

	// draw a tracer
	if ( random() < cg_tracerChance.value ) {
		CG_Tracer( start, end );
	}
}

/*
======================
CG_Bullet

Renders bullet effects.
======================
*/
void CG_Bullet( vec3_t end, int sourceEntityNum, vec3_t normal, qboolean flesh, int fleshEntityNum ) {
	vec3_t		start;

	// if the shooter is currently valid, calc a source point and possibly
	// do trail effects
	if ( sourceEntityNum >= 0 && cg_tracerChance.value > 0 ) {
		if ( CG_CalcMuzzlePoint( sourceEntityNum, start ) ) {
			CG_BulletTrail( start, end );
		}
	}

	// impact splash and mark
	if ( flesh ) {
		CG_Bleed( end, fleshEntityNum );
	} else {
		CG_MissileHitWall( WP_MACHINEGUN, 0, end, normal, IMPACTSOUND_DEFAULT );
	}

}


/*
============================================================================

CLIENT-SIDE BULLETS

MW2's sv_clientSideBullets ("clients will synthesize tracers and bullet
impacts", on by default): the server sends no impact, tracer, blast or beam
for a hitscan shot (g_weapon.c), and every client traces the shot again from
its fire event and draws them (CG_FireWeapon 4fb2df, 0x59fdc0). The player's
own shot comes from its playerstate event: from the state its command left,
which prediction records (CG_RecordShots), or, when nothing is predicted (a
demo, a followed player, the killcam), from the state the event came in,
as MW2 reads predictedPlayerState. Anyone else's comes from their entity's
event and what that entity carries. Both are built with the server's own
bg_misc.c functions and seed, so the player's bullets and pellets land where
the server's damage traces went; another player's are as near as their entity
says (its last command's place, whole-degree aim and seed, no aim state).
Damage is the server's alone; nothing here touches ammo or weapon state.

============================================================================
*/

typedef struct {
	int		shooter;		// the entity the traces skip
	int		seed;			// BG_BulletSeed of the shot command's time
	vec3_t	muzzle;
	vec3_t	forward, right, up;
	float	spread;
} cgShot_t;

// What a predicted shot's command left, by the playerstate event it fired on.
typedef struct {
	qboolean	valid;
	int		sequence;
	int		clientNum;
	int		gameTime;		// the command's time: MW2's seed
	vec3_t	base;			// the snapped origin the server's muzzle starts from
	float	viewheight;		// the eye, a float on MW2's curve
	vec3_t	viewangles;
	float	spreadScale;	// BG_SpreadScale of that state
} cgShotRecord_t;

static cgShotRecord_t	cg_shotRecords[MAX_PS_EVENTS];

/*
================
CG_RecordShots

After each predicted command: the state it left, for every shot it fired. The
server fires the shot from the same state, right after the same command.
================
*/
void CG_RecordShots( const playerState_t *before, const playerState_t *after ) {
	cgShotRecord_t	*record;
	int				i;

	i = before->eventSequence;
	if ( i < after->eventSequence - MAX_PS_EVENTS ) {
		i = after->eventSequence - MAX_PS_EVENTS;
	}
	for ( ; i < after->eventSequence; i++ ) {
		if ( after->events[i & (MAX_PS_EVENTS-1)] != EV_FIRE_WEAPON ) {
			continue;
		}
		record = &cg_shotRecords[i & (MAX_PS_EVENTS-1)];
		record->valid = qtrue;
		record->sequence = i;
		record->clientNum = after->clientNum;
		record->gameTime = after->commandTime;
		BG_PlayerShotBase( after, record->base );
		record->viewheight = after->viewheight;
		VectorCopy( after->viewangles, record->viewangles );
		record->spreadScale = BG_SpreadScale( after );
	}
}

static void CG_ShotAim( cgShot_t *shot, const vec3_t base, float viewheight, const vec3_t viewangles ) {
	AngleVectors( viewangles, shot->forward, shot->right, shot->up );
	BG_ShotMuzzle( base, viewheight, shot->forward, shot->muzzle );
}

/*
================
CG_PlayerShot

The player's own shot, from its playerstate event.
================
*/
static void CG_PlayerShot( const playerState_t *ps, int sequence, int weapon, cgShot_t *shot ) {
	const cgShotRecord_t	*record = &cg_shotRecords[sequence & (MAX_PS_EVENTS-1)];
	vec3_t					base;

	if ( ps == &cg.predictedPlayerState && record->valid && record->sequence == sequence &&
	     record->clientNum == ps->clientNum && record->gameTime <= ps->commandTime ) {
		CG_ShotAim( shot, record->base, record->viewheight, record->viewangles );
		shot->seed = BG_BulletSeed( record->gameTime );
		shot->spread = BG_WeaponBaseSpread( weapon ) * record->spreadScale;
	} else {
		BG_PlayerShotBase( ps, base );
		CG_ShotAim( shot, base, ps->viewheight, ps->viewangles );
		shot->seed = BG_BulletSeed( ps->commandTime );
		shot->spread = BG_WeaponBaseSpread( weapon ) * BG_SpreadScale( ps );
	}
	shot->shooter = ps->clientNum;
}

/*
================
CG_EntityShot

Someone else's shot, from their entity's event: its snapped origin, its eye
(origin2[2], the shooter's ps.viewheight, unsnapped: the eye the server's
muzzle used, on every command of a stance's eye curve), its aim (snapped to
whole degrees), the time of its last command and the spread its motion and
stance show. The stance is MW2's EF_CROUCHING and EF_PRONE, written from the
flags the shot's spread read. Aiming is not on the entity, so it is the hip's.
================
*/
static void CG_EntityShot( const entityState_t *es, int weapon, cgShot_t *shot ) {
	playerState_t	ps;

	memset( &ps, 0, sizeof( ps ) );
	ps.weapon = weapon;
	ps.groundEntityNum = es->groundEntityNum;
	if ( es->pos.trType == TR_LINEAR_STOP ) {
		VectorCopy( es->pos.trDelta, ps.velocity );
	}
	if ( es->eFlags & EF_CROUCHING ) {
		ps.pm_flags |= PMF_DUCKED;
	}
	if ( es->eFlags & EF_PRONE ) {
		ps.pm_flags |= PMF_PRONE;
	}

	CG_ShotAim( shot, es->pos.trBase, es->origin2[2], es->apos.trBase );
	shot->seed = BG_BulletSeed( es->pos.trTime );
	shot->spread = BG_WeaponBaseSpread( weapon ) * BG_SpreadScale( &ps );
	shot->shooter = es->number;
}

/*
================
CG_BulletShot

A bullet (the machinegun's, the M300's, the chaingun's): its tracer and its
impact, as the server's Bullet_Fire traced it.
================
*/
static void CG_BulletShot( const cgShot_t *shot ) {
	trace_t	tr;
	vec3_t	start, end;
	int		seed = shot->seed;

	BG_BulletEnd( &seed, shot->spread, shot->muzzle, shot->forward, shot->right, shot->up, end );
	CG_ShotTrace( &tr, shot->muzzle, end, shot->shooter, MASK_SHOT, qtrue );
	if ( tr.surfaceFlags & SURF_NOIMPACT ) {
		return;		// the server's bullet ends there unseen
	}
	if ( cg_tracerChance.value > 0 ) {
		VectorCopy( shot->muzzle, start );
		CG_BulletTrail( start, tr.endpos );
	}
	if ( tr.entityNum == ENTITYNUM_NONE ) {
		return;		// nothing in the way
	}
	if ( CG_ShotHitsPlayer( tr.entityNum ) ) {
		CG_Bleed( tr.endpos, tr.entityNum );
	} else {
		CG_MissileHitWall( WP_MACHINEGUN, 0, tr.endpos, tr.plane.normal, IMPACTSOUND_DEFAULT );
	}
}

/*
================
CG_RailShot

The railgun's beam, through bodies to the first solid as the server's goes
(its MAX_RAIL_HITS cap aside), and the mark where it stops.
================
*/
static void CG_RailShot( const cgShot_t *shot ) {
	trace_t	tr;
	vec3_t	start, end;
	int		clientNum;

	clientNum = shot->shooter >= 0 && shot->shooter < MAX_CLIENTS ? shot->shooter : 0;
	VectorMA( shot->muzzle, 8192, shot->forward, end );
	CG_Trace( &tr, shot->muzzle, NULL, NULL, end, shot->shooter, CONTENTS_SOLID );

	// a bit to the side, nearer the drawn gun's muzzle
	VectorMA( shot->muzzle, 4, shot->right, start );
	VectorMA( start, -1, shot->up, start );
	if ( shot->shooter == cg.snap->ps.clientNum && !cg.renderingThirdPerson ) {
		if ( cg_drawGun.integer == 2 ) {
			VectorMA( start, 8, cg.refdef.viewaxis[1], start );
		} else if ( cg_drawGun.integer == 3 ) {
			VectorMA( start, 4, cg.refdef.viewaxis[1], start );
		}
	}
	CG_RailTrail( &cgs.clientinfo[clientNum], start, tr.endpos );

	// no explosion at the end of a nomark surface, or of nothing
	if ( tr.entityNum != ENTITYNUM_NONE && !( tr.surfaceFlags & SURF_NOIMPACT ) ) {
		CG_MissileHitWall( WP_RAILGUN, clientNum, tr.endpos, tr.plane.normal, IMPACTSOUND_DEFAULT );
	}
}

/*
================
CG_LightningImpact

Where one of the lightning gun's fire events hits (its beam is drawn from the
entity every frame, CG_LightningBolt).
================
*/
static void CG_LightningImpact( const cgShot_t *shot ) {
	trace_t	tr;
	vec3_t	end;

	VectorMA( shot->muzzle, LIGHTNING_RANGE, shot->forward, end );
	CG_ShotTrace( &tr, shot->muzzle, end, shot->shooter, MASK_SHOT, qfalse );	// a beam: the box alone
	if ( tr.entityNum == ENTITYNUM_NONE ) {
		return;
	}
	if ( CG_ShotHitsPlayer( tr.entityNum ) ) {
		CG_MissileHitPlayer( WP_LIGHTNING, tr.endpos, tr.plane.normal, tr.entityNum );
	} else if ( !( tr.surfaceFlags & SURF_NOIMPACT ) ) {
		CG_MissileHitWall( WP_LIGHTNING, 0, tr.endpos, tr.plane.normal, IMPACTSOUND_DEFAULT );
	}
}

/*
================
CG_FireBullets

A fire event's hitscan shot, drawn on this client. Projectiles, knives and
equipment draw nothing here.
================
*/
void CG_FireBullets( centity_t *cent, int weapon ) {
	cgShot_t	shot;

	switch ( weapon ) {
	case WP_G19:
	case WP_MACHINEGUN:
	case WP_M16:
	case WP_SHOTGUN:
	case WP_MASTERKEY:
	case WP_LIGHTNING:
	case WP_RAILGUN:
	case WP_M40A3:
#ifdef MISSIONPACK
	case WP_CHAINGUN:
#endif
		break;
	default:
		return;
	}

	if ( cg.eventPlayerState ) {
		CG_PlayerShot( cg.eventPlayerState, cg.eventPlayerSequence, weapon, &shot );
	} else if ( cent->currentState.number == cg.snap->ps.clientNum ) {
		return;		// the viewed player's shot is drawn from their playerstate event
	} else {
		CG_EntityShot( &cent->currentState, weapon, &shot );
	}

	switch ( weapon ) {
	case WP_SHOTGUN:
	case WP_MASTERKEY:
		CG_ShotgunBlast( shot.muzzle, shot.forward, shot.seed, shot.shooter );
		break;
	case WP_RAILGUN:
		CG_RailShot( &shot );
		break;
	case WP_LIGHTNING:
		CG_LightningImpact( &shot );
		break;
	default:
		CG_BulletShot( &shot );
		break;
	}
}
