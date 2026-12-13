/* MW2's auto melee (owner's decision: cgame's third exception to "picture
 * only"): the knife's lunge is chosen by the client from its picture of the
 * other players, and the view is pulled onto the target.
 *
 * MW2 runs it in its client (iw4x.exe, VA = file offset + 0x400000):
 * every rendered frame AimTarget_UpdateClientTargets (0x47A040) lists the
 * players a knife could be aimed at and AimAssist_UpdateScreenTargets
 * (0x455F80) projects them onto the screen; every command the client builds,
 * CL_MouseMove (0x5A6240) runs AimAssist_ApplyAutoMelee (0x56A360) after the
 * look input and writes its answer back: the pull into cl.viewangles, and the
 * lunge's yaw and distance into the command (cmd.meleeChargeYaw and
 * cmd.meleeChargeDist), which Pmove takes when it starts the knife
 * (PM_SetMeleeCharge, bg_pmove.c). Peace's cgame holds the picture, so it
 * keeps MW2's lists and state here, and the client's command builder asks it
 * once a command (CG_AUTO_MELEE) and takes its answer (trap_SetAutoMelee,
 * CL_AutoMelee in cl_input.c).
 *
 * This is the one place cgame writes a command's lunge and the client's view,
 * and only this: it never reads or writes ammo or weapon state, and pmove is
 * unchanged by it (a command it never answers carries no lunge). Only the
 * player's own live view: nothing in a demo or a killcam, and no target while
 * following (MW2's own rule).
 *
 * The arithmetic is MW2's, at the x87's 53 bits where MW2 computes in its
 * registers and as floats where it stores (doubles here; a QVM's are floats,
 * as for the aim clock). Peace has no skeleton: a target's aim point, its
 * visibility point and the top of its target box are its eye (the entity's
 * origin2[2]), where MW2 reads the aim_bone, aim_vis_bone and
 * aim_highest_bone tags. */
#include "cg_local.h"

// MW2's autoMeleeState (aaGlob +0xE58)
#define AUTOMELEE_OFF			0
#define AUTOMELEE_TARGETED		1
#define AUTOMELEE_UPDATING		2

// MW2's aim target list and screen target list hold 64 each (0x56AC0E,
// 0x569FCA), the nearest in space and the nearest the crosshair.
#define AUTOMELEE_MAX_TARGETS	64
// MW2's projection (0x4AC130): 1 - 2^-11 on x, y and depth, near plane 1
// (0x569B30), and the clip box started at +-131072 (0x569C70).
#define AUTOMELEE_PROJECTION	0.99951171875
#define AUTOMELEE_ZNEAR			1.0
#define AUTOMELEE_CLIP_START	131072.0f
// AimAssist_UpdateAutoMeleeTarget takes 15 degrees off the pitch it pulls
// toward in third person (0x56A325-0x56A343, 0x6F6798).
#define AUTOMELEE_THIRD_PERSON_PITCH	15.0
// MW2's virtual screen (ScreenPlacement, 0x48E980): 480 high, 640 wide at
// 4:3. The region's width on another aspect is the likely reading of its
// scaleVirtualToReal (uniform, from the height), not a traced one.
#define AUTOMELEE_VIRTUAL_HEIGHT	480.0f

vmCvar_t	aim_automelee_enabled;
vmCvar_t	aim_automelee_range;
vmCvar_t	aim_automelee_lerp;
vmCvar_t	aim_automelee_region_width;
vmCvar_t	aim_automelee_region_height;
vmCvar_t	perk_extendedMeleeRange;
vmCvar_t	aim_target_sentient_radius;

// MW2's screen target (0x34 bytes at aaGlob +0x13C)
typedef struct {
	int		entIndex;
	float	clipMins[2], clipMaxs[2];
	vec3_t	aimPos;
	float	distSqr;
	float	crosshairDistSqr;
} autoMeleeTarget_t;

// MW2's aim target (0x2C bytes at 0x7A3540): kept in order of distance
typedef struct {
	int		entIndex;
	float	distSqr;
	float	height;		// the target box's, feet to the top (0x56AC60)
} autoMeleeAimTarget_t;

static struct {
	qboolean	initialized;	// aa.initialized: AimAssist_Init, on the first snapshot
	int			prevButtons;	// aa.prevButtons: the last command's buttons
	int			state;			// autoMeleeState
	int			targetEnt;		// autoMeleeTargetEnt: kept until a reset
	float		pitch, pitchTarget, yaw, yawTarget;	// the pull's angles and goals
	vec3_t		eyeOrigin;		// aa.eyeOrigin, the eye before any third-person offset
	vec3_t		viewAngles;		// aa.viewAngles, the view before any third-person offset
	float		fovScaleInv;	// aa.fovScaleInv
	float		scaleVirtualToReal;	// the view's ScreenPlacement, both ways
	float		screenSize[2];	// aa.screenWidth, aa.screenHeight
	autoMeleeAimTarget_t	aimTargets[AUTOMELEE_MAX_TARGETS];
	int			aimTargetCount;
	autoMeleeTarget_t		targets[AUTOMELEE_MAX_TARGETS];
	int			targetCount;
} am;

/*
=================
CG_AutoMeleeClear

MW2's state reset (0x56A1E0): off, no target, the pull's angles 0.
=================
*/
static void CG_AutoMeleeClear( void ) {
	am.state = AUTOMELEE_OFF;
	am.targetEnt = ENTITYNUM_NONE;
	am.pitch = am.pitchTarget = am.yaw = am.yawTarget = 0.0f;
}

/*
=================
CG_AutoMeleeReset / CG_AutoMeleeInit

At CG_Init nothing runs (aa.initialized clear); MW2's AimAssist_Init
(0x4CFC00), from cgame's first snapshot (0x4E8A13), clears everything and
starts it: the FOV scale 1 and no target.
=================
*/
void CG_AutoMeleeReset( void ) {
	memset( &am, 0, sizeof( am ) );
	CG_AutoMeleeClear();
}

void CG_AutoMeleeInit( void ) {
	CG_AutoMeleeReset();
	am.fovScaleInv = 1.0f;
	am.scaleVirtualToReal = 1.0f;	// a virtual screen until the first frame
	am.screenSize[0] = AUTOMELEE_VIRTUAL_HEIGHT * 4.0f / 3.0f;
	am.screenSize[1] = AUTOMELEE_VIRTUAL_HEIGHT;
	am.initialized = qtrue;
}

/*
=================
CG_AutoMeleeExtended

MW2's isExtendedMelee (AimAssist_UpdatePlayerState 0x44F5CA-0x44F5D9: perks[1]
bit 3, Commando): the auto melee's search reaches perk_extendedMeleeRange
instead of aim_automelee_range. Peace has no Commando (no free perk bit): the
hook stays false until the perk is added.
=================
*/
static qboolean CG_AutoMeleeExtended( const playerState_t *ps ) {
	(void)ps;
	return qfalse;
}

/*
=================
CG_AutoMeleeView

The eye and view MW2's aim assist reads (0x59A5E5-0x59A631: the view origin
and angles before the third-person camera moves them, 0x5961F0), set by
CG_CalcViewValues each frame.
=================
*/
void CG_AutoMeleeView( const vec3_t eye, const vec3_t angles ) {
	VectorCopy( eye, am.eyeOrigin );
	VectorCopy( angles, am.viewAngles );
}

/*
=================
CG_AutoMeleeCvar

A cheat cvar read within MW2's dvar range.
=================
*/
static float CG_AutoMeleeCvar( const vmCvar_t *v, float max ) {
	if ( !( v->value >= 0.0f ) ) {
		return 0.0f;
	}
	return v->value > max ? max : v->value;
}

/*
=================
MW2's angle arithmetic: vectoyaw (0x45AD10), vectoangles (0x4B5B50),
AngleNormalize180's arithmetic (AngleDelta 0x446CA0's), DiffTrack (0x4FBCF0)
and DiffTrackAngle (0x4F30D0).
=================
*/
static float CG_AutoMeleeVectoYaw( float x, float y ) {
	float a, yaw;
	if ( y == 0.0f && x == 0.0f ) {
		return 0.0f;
	}
	a = (float)atan2( y, x );
	yaw = (float)( (double)a * 57.2957763671875 );
	if ( yaw < 0.0f ) {
		yaw = yaw + 360.0f;
	}
	return yaw;
}

static void CG_AutoMeleeVectoAngles( const vec3_t v, float *pitch, float *yaw ) {
	float a, forward;
	if ( v[1] == 0.0f && v[0] == 0.0f ) {
		*yaw = 0.0f;
		*pitch = -v[2] < 0.0f ? 270.0f : 90.0f;
		return;
	}
	*yaw = CG_AutoMeleeVectoYaw( v[0], v[1] );
	forward = (float)sqrt( (float)( (double)v[0] * v[0] + (double)v[1] * v[1] ) );
	a = (float)atan2( v[2], forward );
	*pitch = (float)( (double)a * -57.2957763671875 );
	if ( *pitch < 0.0f ) {
		*pitch = *pitch + 360.0f;
	}
}

static float CG_AutoMeleeNormalize180( float angle ) {
	float t = (float)( (double)angle * 0.0027777778450399637 );
	float f = (float)floor( (float)( (double)t + 0.5 ) );
	return (float)( ( (double)t - f ) * 360.0 );
}

static float CG_AutoMeleeDiffTrack( float tgt, float cur, float rate, float dt ) {
	float d = tgt - cur;
	float step = (float)( (double)d * rate * dt );
	if ( fabs( d ) <= 0.001f ) {
		return tgt;
	}
	if ( fabs( step ) <= fabs( d ) ) {
		return cur + step;
	}
	return tgt;
}

static float CG_AutoMeleeDiffTrackAngle( float tgt, float cur, float rate, float dt ) {
	while ( (double)tgt - cur > 180.0 ) {
		tgt = (float)( (double)tgt - 360.0 );
	}
	while ( (double)tgt - cur < -180.0 ) {
		tgt = (float)( (double)tgt + 360.0 );
	}
	return CG_AutoMeleeNormalize180( CG_AutoMeleeDiffTrack( tgt, cur, rate, dt ) );
}

/*
=================
CG_AutoMeleeYawWire

MW2's usercmd writer (0x60E7D4-0x60E7F9) sends the yaw as a 16-bit angle:
fistp( (float)( yaw * 182.0444 + 0.5 ) - 0.4999999991 ), rounding to nearest.
For a float that is at least 0.5 that rounding is the float's floor (its
fraction never comes within 2^-24 of 1). Peace's client stores this wire value
in the command itself, so prediction reads the yaw the server reads (but for
MW2's codec carry of an earlier press's lunge within a packet: msg.c).
=================
*/
static int CG_AutoMeleeYawWire( float yaw ) {
	float t = (float)( (double)yaw * 182.04444885253906 + 0.5 );
	return (int)floor( t ) & 0xFFFF;
}

/*
=================
CG_AutoMeleeEye

A target's eye: Peace's stand-in for MW2's aim and visibility tags.
=================
*/
static void CG_AutoMeleeEye( const centity_t *cent, vec3_t eye ) {
	VectorCopy( cent->lerpOrigin, eye );
	eye[2] += cent->currentState.origin2[2];
}

/*
=================
CG_AutoMeleeTargetable

AimTarget_ProcessEntity's tests (0x56B190): none while following (POF_FOLLOW,
0x56B193) or with a pm_type that has no aim (noclip, spectating, intermission,
dead: the jump table at 0x56B214; Peace's PM_FREEZE is S&D's dead); a player
with a valid clientinfo not on the viewer's team in a team game (0x56ADCD-
0x56AE0F); in front of the view plane within aim_target_sentient_radius,
measured from the viewer's origin (0x56AE35-0x56AEAD); and visible: the trace
from the view to its eye clear, or ending on it (0x56AEC0-0x56B032, mask
0x803003, of which Peace has solid and clipshot).
=================
*/
static qboolean CG_AutoMeleeTargetable( const centity_t *cent ) {
	const playerState_t *ps = &cg.predictedPlayerState;
	const clientInfo_t *target, *viewer;
	vec3_t delta, eye;
	float dot;
	trace_t tr;
	int clientNum = cent->currentState.clientNum;

	if ( ps->pm_flags & PMF_FOLLOW ) {
		return qfalse;
	}
	switch ( ps->pm_type ) {
	case PM_NOCLIP:
	case PM_SPECTATOR:
	case PM_DEAD:
	case PM_FREEZE:
	case PM_INTERMISSION:
	case PM_SPINTERMISSION:
		return qfalse;
	default:
		break;
	}
	if ( clientNum < 0 || clientNum >= MAX_CLIENTS || ps->clientNum < 0 || ps->clientNum >= MAX_CLIENTS ) {
		return qfalse;
	}
	target = &cgs.clientinfo[clientNum];
	viewer = &cgs.clientinfo[ps->clientNum];
	if ( !target->infoValid ) {
		return qfalse;
	}
	if ( target->team == viewer->team && target->team != TEAM_FREE ) {
		return qfalse;
	}
	delta[0] = cent->lerpOrigin[0] - ps->origin[0];
	delta[1] = cent->lerpOrigin[1] - ps->origin[1];
	delta[2] = cent->lerpOrigin[2] - ps->origin[2];
	dot = (float)( (double)cg.refdef.viewaxis[0][0] * delta[0] + (double)cg.refdef.viewaxis[0][1] * delta[1] +
		(double)cg.refdef.viewaxis[0][2] * delta[2] );
	if ( dot + CG_AutoMeleeCvar( &aim_target_sentient_radius, 128.0f ) < 0.0f ) {
		return qfalse;
	}
	CG_AutoMeleeEye( cent, eye );
	CG_Trace( &tr, cg.refdef.vieworg, NULL, NULL, eye, ps->clientNum, CONTENTS_SOLID | CONTENTS_CLIPSHOT );
	return tr.fraction == 1.0f || tr.entityNum == cent->currentState.number;
}

/*
=================
CG_AutoMeleeAddAimTarget

AimTarget_AddTargetToList (0x56B060, 0x56ABC0): the target's distance squared
from the predicted player, origin to origin (MW2's feet to feet; Peace's
origins are both MINS_Z above the feet), kept in order of distance, a tie
after the targets before it, at most 64.
=================
*/
static void CG_AutoMeleeAddAimTarget( const centity_t *cent ) {
	autoMeleeAimTarget_t t;
	float dx, dy, dz;
	int lo, hi, mid;

	dx = cent->lerpOrigin[0] - cg.predictedPlayerState.origin[0];
	dy = cent->lerpOrigin[1] - cg.predictedPlayerState.origin[1];
	dz = cent->lerpOrigin[2] - cg.predictedPlayerState.origin[2];
	t.entIndex = cent->currentState.number;
	t.distSqr = (float)( (double)dx * dx + (double)dy * dy + (double)dz * dz );
	// the box's height (0x56AC60): from the feet to the top tag, the eye
	t.height = cent->currentState.origin2[2] - MINS_Z;

	lo = 0;
	hi = am.aimTargetCount;
	while ( lo < hi ) {
		mid = ( lo + hi ) / 2;
		if ( am.aimTargets[mid].distSqr <= t.distSqr ) {
			lo = mid + 1;
		} else {
			hi = mid;
		}
	}
	if ( lo >= AUTOMELEE_MAX_TARGETS ) {
		return;
	}
	if ( am.aimTargetCount == AUTOMELEE_MAX_TARGETS ) {
		am.aimTargetCount = AUTOMELEE_MAX_TARGETS - 1;
	}
	memmove( &am.aimTargets[lo + 1], &am.aimTargets[lo], ( am.aimTargetCount - lo ) * sizeof( am.aimTargets[0] ) );
	am.aimTargets[lo] = t;
	am.aimTargetCount++;
}

/*
=================
CG_AutoMeleeClipBox

MW2's clip box of a target (0x569C70, 0x569B90): the eight corners of its
target box, a column aim_target_sentient_radius each way about its feet up to
its top tag (0x56AC60), turned by its angles (Peace: the body's yaw), each
projected with the view; a corner behind the eye (w <= 0) is left out. The
box must overlap the screen ([-1, 1] across and up, a corner past the near
plane) and is clamped to it.
=================
*/
static qboolean CG_AutoMeleeClipBox( const centity_t *cent, float height, float clipMins[2], float clipMaxs[2] ) {
	vec3_t angles, axis[3], feet, corner, d;
	float mins[3], maxs[3], r, tanX, tanY, w, x, y, z;
	int i, k;

	VectorSet( angles, 0.0f, cent->lerpAngles[YAW], 0.0f );
	AnglesToAxis( angles, axis );
	VectorCopy( cent->lerpOrigin, feet );
	feet[2] += MINS_Z;
	r = CG_AutoMeleeCvar( &aim_target_sentient_radius, 128.0f );
	tanX = tan( cg.refdef.fov_x * M_PI / 360.0f );
	tanY = tan( cg.refdef.fov_y * M_PI / 360.0f );
	for ( k = 0; k < 3; k++ ) {
		mins[k] = AUTOMELEE_CLIP_START;
		maxs[k] = -AUTOMELEE_CLIP_START;
	}
	for ( i = 0; i < 8; i++ ) {
		float cx = ( i & 1 ) ? r : -r;
		float cy = ( i & 2 ) ? r : -r;
		float cz = ( i & 4 ) ? height : 0.0f;
		for ( k = 0; k < 3; k++ ) {
			corner[k] = feet[k] + axis[0][k] * cx + axis[1][k] * cy + axis[2][k] * cz;
		}
		VectorSubtract( corner, cg.refdef.vieworg, d );
		w = DotProduct( d, cg.refdef.viewaxis[0] );
		if ( !( w > 0.0f ) ) {
			continue;
		}
		x = (float)( AUTOMELEE_PROJECTION * -DotProduct( d, cg.refdef.viewaxis[1] ) / ( w * tanX ) );
		y = (float)( -( AUTOMELEE_PROJECTION * DotProduct( d, cg.refdef.viewaxis[2] ) ) / ( w * tanY ) );
		z = (float)( AUTOMELEE_PROJECTION * ( 1.0 - AUTOMELEE_ZNEAR / w ) );
		if ( x < mins[0] ) mins[0] = x;
		if ( x > maxs[0] ) maxs[0] = x;
		if ( y < mins[1] ) mins[1] = y;
		if ( y > maxs[1] ) maxs[1] = y;
		if ( z < mins[2] ) mins[2] = z;
		if ( z > maxs[2] ) maxs[2] = z;
	}
	for ( k = 0; k < 3; k++ ) {
		if ( !( maxs[k] > mins[k] ) ) {
			return qfalse;
		}
	}
	if ( mins[0] > 1.0f || mins[1] > 1.0f || mins[2] > 1.0f ||
	     maxs[0] < -1.0f || maxs[1] < -1.0f || maxs[2] < 0.0f ) {
		return qfalse;
	}
	for ( k = 0; k < 2; k++ ) {
		clipMins[k] = mins[k] < -1.0f ? -1.0f : mins[k] > 1.0f ? 1.0f : mins[k];
		clipMaxs[k] = maxs[k] < -1.0f ? -1.0f : maxs[k] > 1.0f ? 1.0f : maxs[k];
	}
	return qtrue;
}

/*
=================
CG_AutoMeleeAddScreenTarget

AimAssist_UpdateScreenTargets' insert (0x456191-0x4561D5, 0x569F80): the
distance from the clip box's centre to the crosshair, squared, kept in that
order, a tie after the targets before it, at most 64.
=================
*/
static void CG_AutoMeleeAddScreenTarget( const autoMeleeTarget_t *t ) {
	int lo = 0, hi = am.targetCount, mid;
	while ( lo < hi ) {
		mid = ( lo + hi ) / 2;
		if ( am.targets[mid].crosshairDistSqr <= t->crosshairDistSqr ) {
			lo = mid + 1;
		} else {
			hi = mid;
		}
	}
	if ( lo >= AUTOMELEE_MAX_TARGETS ) {
		return;
	}
	if ( am.targetCount == AUTOMELEE_MAX_TARGETS ) {
		am.targetCount = AUTOMELEE_MAX_TARGETS - 1;
	}
	memmove( &am.targets[lo + 1], &am.targets[lo], ( am.targetCount - lo ) * sizeof( am.targets[0] ) );
	am.targets[lo] = *t;
	am.targetCount++;
}

/*
=================
CG_AutoMeleeFrame

Once a rendered frame, after the view and the entities' positions: MW2's
AimTarget_UpdateClientTargets (0x47A040) and AimAssist_UpdateScreenTargets
(0x455F80). Every snapshot entity drawn, valid and not the viewer, that is a
living player and passes AimTarget_ProcessEntity's tests, nearest first; then
each projected, kept if its box is on the screen, nearest the crosshair first.
There is no distance limit in either list: a target anywhere on the screen
and in sight is on it.
=================
*/
void CG_AutoMeleeFrame( void ) {
	int i;
	float tanY;

	if ( !am.initialized || !cg.snap ) {
		return;
	}
	// AimAssist_UpdateScreenTargets' FOV scale (0x456038-0x45607E):
	// 0.75 tan( cg_fov / 2 ) over the view's own tan( fovY / 2 ), 1 at the hip
	tanY = tan( cg.refdef.fov_y * M_PI / 360.0f );
	am.fovScaleInv = (float)( (float)( 0.75 * (float)tan( (float)( cg_fov.value * 0.01745329238474369 * 0.5 ) ) ) /
		tanY );
	am.scaleVirtualToReal = cg.refdef.height / AUTOMELEE_VIRTUAL_HEIGHT;
	am.screenSize[0] = cg.refdef.width;
	am.screenSize[1] = cg.refdef.height;

	am.aimTargetCount = 0;
	for ( i = 0; i < cg.snap->numEntities; i++ ) {
		const centity_t *cent = &cg_entities[cg.snap->entities[i].number];
		if ( ( cent->currentState.eFlags & EF_NODRAW ) || !cent->currentValid ||
		     cent->currentState.number == cg.predictedPlayerState.clientNum ) {
			continue;
		}
		// MW2 also takes a script mover flagged for aim assist: Peace has none
		if ( cent->currentState.eType != ET_PLAYER || ( cent->currentState.eFlags & EF_DEAD ) ) {
			continue;
		}
		if ( CG_AutoMeleeTargetable( cent ) ) {
			CG_AutoMeleeAddAimTarget( cent );
		}
	}

	am.targetCount = 0;
	for ( i = 0; i < am.aimTargetCount; i++ ) {
		const centity_t *cent = &cg_entities[am.aimTargets[i].entIndex];
		autoMeleeTarget_t t;
		float cx, cy;
		if ( !cent->currentValid ||
		     !CG_AutoMeleeClipBox( cent, am.aimTargets[i].height, t.clipMins, t.clipMaxs ) ) {
			continue;
		}
		t.entIndex = am.aimTargets[i].entIndex;
		t.distSqr = am.aimTargets[i].distSqr;
		CG_AutoMeleeEye( cent, t.aimPos );
		cx = (float)( ( (double)t.clipMins[0] + t.clipMaxs[0] ) * 0.5 );
		cy = (float)( ( (double)t.clipMins[1] + t.clipMaxs[1] ) * 0.5 );
		t.crosshairDistSqr = (float)( (double)cx * cx + (double)cy * cy );
		CG_AutoMeleeAddScreenTarget( &t );
	}
}

/*
=================
CG_AutoMeleeFind

A plain search of the screen list by entity (0x56A0F0): no range or region.
=================
*/
static const autoMeleeTarget_t *CG_AutoMeleeFind( int entIndex ) {
	int i;
	if ( entIndex == ENTITYNUM_NONE ) {
		return NULL;
	}
	for ( i = 0; i < am.targetCount; i++ ) {
		if ( am.targets[i].entIndex == entIndex ) {
			return &am.targets[i];
		}
	}
	return NULL;
}

/*
=================
CG_AutoMeleeBest

AimAssist_GetBestTarget (0x56A130): the first on the screen list, so the
nearest the crosshair, within the range (0x56A15C-0x56A16D) whose clip box
meets the region (0x56A16F-0x56A1B8).
=================
*/
static const autoMeleeTarget_t *CG_AutoMeleeBest( float range, float w, float h ) {
	float rangeSqr = range * range;
	int i;
	for ( i = 0; i < am.targetCount; i++ ) {
		const autoMeleeTarget_t *t = &am.targets[i];
		if ( t->distSqr <= rangeSqr && t->clipMins[0] <= w && t->clipMaxs[0] >= -w &&
		     t->clipMins[1] <= h && t->clipMaxs[1] >= -h ) {
			return t;
		}
	}
	return NULL;
}

/*
=================
CG_AutoMeleeUpdateTarget

AimAssist_UpdateAutoMeleeTarget (0x56A250): the angles from the eye to the
target's aim point, its screen entry's, or, off the list, a player's own while
it is still one (0x56A28E-0x56A2C7: MW2 needs its model, Peace its entity in
the snapshot); 15 degrees less pitch in third person.
=================
*/
static qboolean CG_AutoMeleeUpdateTarget( void ) {
	const autoMeleeTarget_t *t;
	vec3_t aimPos, delta;
	float pitch, yaw;

	if ( am.targetEnt == ENTITYNUM_NONE ) {
		return qfalse;
	}
	t = CG_AutoMeleeFind( am.targetEnt );
	if ( t ) {
		VectorCopy( t->aimPos, aimPos );
	} else {
		const centity_t *cent = &cg_entities[am.targetEnt];
		if ( cent->currentState.eType != ET_PLAYER || !cent->currentValid ) {
			return qfalse;
		}
		CG_AutoMeleeEye( cent, aimPos );
	}
	VectorSubtract( aimPos, am.eyeOrigin, delta );
	CG_AutoMeleeVectoAngles( delta, &pitch, &yaw );
	am.pitchTarget = pitch;
	am.yawTarget = yaw;
	if ( cg.renderingThirdPerson ) {
		am.pitchTarget = (float)( (double)pitch - AUTOMELEE_THIRD_PERSON_PITCH );
	}
	return qtrue;
}

/*
=================
The predicted weapon states MW2's auto melee reads (aa.ps.weaponState):
MELEE_INIT is the knife's draw, MELEE_FIRE the knife after its hit and
MELEE_END the gun's quick raise after it (MW2's knife writes over the gun's
state: BG_QuickActionInPlace).
=================
*/
static qboolean CG_AutoMeleeInitState( const playerState_t *ps ) {
	return BG_QuickActionInPlace( ps->weapon ) && ps->weaponstate == WEAPON_RAISING;
}

static qboolean CG_AutoMeleeFireState( const playerState_t *ps ) {
	return BG_QuickActionInPlace( ps->weapon ) && ps->weaponstate == WEAPON_FIRING;
}

static qboolean CG_AutoMeleeEndState( const playerState_t *ps ) {
	return !BG_QuickActionInPlace( ps->weapon ) && ps->weaponstate == WEAPON_RAISING &&
		( ps->weaponAction & WA_TYPE_MASK ) == WA_MELEE;
}

/*
=================
CG_AutoMelee

MW2's AimAssist_UpdateMouseInput's auto melee (0x4CF890), asked once for each
command the client builds (CG_AUTO_MELEE) with its buttons and the frame's
msec, against the predicted state the last frame left. Its answer goes back
through trap_SetAutoMelee. MW2's AimAssist_ApplyAutoMelee (0x56A360):

- both lunge fields start at 0 (0x56A378, 0x56A387);
- off, the state reset, while aim_automelee_enabled is 0 or the view's weapon
  is none (0x56A38B-0x56A3AE; MW2's stun also, which Peace does not have);
- a fresh knife press (the melee bit, not in the last command's buttons) with
  the state not UPDATING picks a target (0x56A3B4-0x56A44E): the target kept
  from before if it is still on the screen list, wherever it is on it, else
  the one nearest the crosshair in range and region; none resets. Found, the
  state is TARGETED with the pull starting from the view (0x56A210); unless
  prone (0x56A457), the lunge is its distance less 30 if that is over 0,
  truncated and held to 255 (0x56A461-0x56A4D2), toward its aim point's yaw
  from the eye (0x56A4D6-0x56A4FA);
- TARGETED becomes UPDATING once the predicted state is MELEE_INIT
  (0x56A508-0x56A517); UPDATING resets at MELEE_FIRE or in any state but
  MELEE_INIT and MELEE_END (0x56A52E-0x56A542), else pulls each angle
  aim_automelee_lerp of the way per second toward the target, the change added
  to the view (0x56A548-0x56A624).

Only a reset forgets the target. So a press Pmove refuses (in a raise or a
drop, or aimed through a scope) leaves it kept and TARGETED, and the next
fresh press that Pmove takes sends that target's distance, however far,
while it is still on the screen list. Then aa.prevButtons is the command's
buttons (0x4CF8D3), only once MW2 has started (aa.initialized).

cgame's exception is the player's own live view (the owner's scope): in a
demo or a killcam it answers nothing, and while following it answers
nothing and forgets its target. MW2's runs on while following: its list is
empty then (0x56B193), but a target kept from the player's own life is still
followed and pulls a view nobody uses (dev/MW2_DIFFERENCES.md, "Auto
melee").
=================
*/
void CG_AutoMelee( int buttons, int frameMsec ) {
	const playerState_t *ps = &cg.predictedPlayerState;
	float pitchDelta = 0.0f, yawDelta = 0.0f, dt;
	int chargeYaw = 0, chargeDist = 0;

	if ( !am.initialized || !cg.snap || cg.demoPlayback || CG_Killcam_Active() ) {
		trap_SetAutoMelee( 0.0f, 0.0f, 0, 0, qfalse );
		return;
	}
	if ( ps->pm_flags & PMF_FOLLOW ) {
		CG_AutoMeleeClear();
		am.prevButtons = buttons;
		trap_SetAutoMelee( 0.0f, 0.0f, 0, 0, qfalse );
		return;
	}
	// the frame in seconds, at least 0.001 (0x4655A0)
	dt = frameMsec * 0.001f;
	if ( dt < 0.001f ) {
		dt = 0.001f;
	}

	if ( !aim_automelee_enabled.integer || BG_ViewmodelWeapon( ps ) == WP_NONE ) {
		CG_AutoMeleeClear();
	} else {
		qboolean fresh = ( buttons & BUTTON_MELEE ) && !( am.prevButtons & BUTTON_MELEE );
		qboolean reset = qfalse;

		if ( am.state != AUTOMELEE_UPDATING && fresh ) {
			float range = CG_AutoMeleeExtended( ps ) ? CG_AutoMeleeCvar( &perk_extendedMeleeRange, 255.0f ) :
				CG_AutoMeleeCvar( &aim_automelee_range, 255.0f );
			const autoMeleeTarget_t *t = CG_AutoMeleeFind( am.targetEnt );
			if ( !t ) {
				// AimAssist_UpdateTweakables' region (0x569A09-0x569A5E): the
				// virtual size on the screen, over the screen, times the FOV scale
				float w = (float)( CG_AutoMeleeCvar( &aim_automelee_region_width, AUTOMELEE_VIRTUAL_HEIGHT * 4.0f / 3.0f ) *
					am.scaleVirtualToReal ) / am.screenSize[0];
				float h = (float)( CG_AutoMeleeCvar( &aim_automelee_region_height, AUTOMELEE_VIRTUAL_HEIGHT ) *
					am.scaleVirtualToReal ) / am.screenSize[1];
				w = w * am.fovScaleInv;
				h = h * am.fovScaleInv;
				t = CG_AutoMeleeBest( range, w, h );
			}
			if ( !t ) {
				CG_AutoMeleeClear();
				reset = qtrue;
			} else {
				am.state = AUTOMELEE_TARGETED;
				am.targetEnt = t->entIndex;
				am.pitch = am.viewAngles[PITCH];
				am.yaw = am.viewAngles[YAW];
				am.pitchTarget = am.yawTarget = 0.0f;
				if ( !( ps->pm_flags & PMF_PRONE ) && 0.0f < t->distSqr ) {
					float d = (float)sqrt( t->distSqr );
					d = d - BG_MELEE_CHARGE_TARGET_GAP;
					if ( d > 0.0f ) {
						chargeDist = d > BG_MELEE_CHARGE_DIST_MAX ? BG_MELEE_CHARGE_DIST_MAX : (int)d;
						chargeYaw = CG_AutoMeleeYawWire( CG_AutoMeleeVectoYaw( t->aimPos[0] - am.eyeOrigin[0],
							t->aimPos[1] - am.eyeOrigin[1] ) );
					}
				}
			}
		}
		if ( !reset ) {
			if ( am.state == AUTOMELEE_TARGETED && CG_AutoMeleeInitState( ps ) ) {
				am.state = AUTOMELEE_UPDATING;
			}
			if ( am.state == AUTOMELEE_UPDATING ) {
				if ( CG_AutoMeleeFireState( ps ) || ( !CG_AutoMeleeInitState( ps ) && !CG_AutoMeleeEndState( ps ) ) ||
				     !CG_AutoMeleeUpdateTarget() ) {
					CG_AutoMeleeClear();
				} else {
					float rate = CG_AutoMeleeCvar( &aim_automelee_lerp, 100.0f );
					float pitch = CG_AutoMeleeDiffTrackAngle( am.pitchTarget, am.pitch, rate, dt );
					float yaw = CG_AutoMeleeDiffTrackAngle( am.yawTarget, am.yaw, rate, dt );
					pitchDelta = CG_AutoMeleeNormalize180( pitch - am.pitch );
					yawDelta = CG_AutoMeleeNormalize180( yaw - am.yaw );
					am.pitch = pitch;
					am.yaw = yaw;
				}
			}
		}
	}
	am.prevButtons = buttons;
	trap_SetAutoMelee( pitchDelta, yawDelta, chargeYaw, chargeDist, am.state == AUTOMELEE_UPDATING );
}
