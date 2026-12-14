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
// bg_pmove.c -- both games player movement code
// takes a playerstate and a usercmd as input and returns a modifed playerstate

#include "../qcommon/q_shared.h"
#include "bg_public.h"
#include "bg_local.h"
#include "bg_m40a3_data.h"
#include "bg_m16_data.h"
#include "bg_g19_data.h"

pmove_t		*pm;
pml_t		pml;

// The command as the player sent it, for Pmove's frozen commands: PMF_FROZEN
// masks pm->cmd in place, and MW2 masks only its cmd, never its oldcmd
// (PmoveSingle 574419; CoD4's ClientThink_real copies the raw command into
// oldcmd). So what a frozen player holds is still held when the freeze
// lifts, and is no new press (PM_KeepHeldThroughFreeze).
static int		pm_rawButtons;
static int		pm_rawUpmove;

// movement parameters
float	pm_stopspeed = 100.0f;	// MW2's stopspeed (0x7A9F9C)
float	pm_swimScale = 0.50f;

// MW2's walk acceleration by stance (PM_WalkMove 0x5733A5: 0x739B9C, 0x6F6CBC,
// prone 0x739B94). Slick ground and knockback take 1.0 there, as the air does
// (0x5730C8).
float	pm_accelerate = 9.0f;
float	pm_duckaccelerate = 12.0f;
float	pm_proneaccelerate = 19.0f;
float	pm_airaccelerate = 1.0f;
float	pm_wateraccelerate = 4.0f;
float	pm_flyaccelerate = 8.0f;
float	pm_noclipaccelerate = 10.0f;	// noclip keeps Quake 3's

float	pm_friction = 5.5f;		// MW2's friction (0x7ADC2C, used 0x56F15D)
float	pm_noclipfriction = 9.0f;	// noclip keeps Quake 3's (6 x 1.5)
float	pm_waterfriction = 1.0f;
float	pm_flightfriction = 3.0f;
float	pm_spectatorfriction = 5.0f;

int		c_pmove = 0;

// MW2's stance (PM_CheckDuck and its helpers, below)
static qboolean	PM_StanceFits( float top );
static qboolean	PM_ProneEntryCheck( void );


/*
===============
PM_AddEvent

===============
*/
void PM_AddEvent( int newEvent ) {
	// Suppress at the predicted/server event source, not at the local listener.
	// Other clients and replay viewers therefore hear the same thing.
	switch ( newEvent ) {
	case EV_FOOTSTEP: case EV_FOOTSTEP_METAL:
	case EV_FOOTSPLASH: case EV_FOOTWADE: case EV_SWIM:
		if ( BG_HasPerk(pm->ps, PERK_SILENT_FOOTSTEPS) ) return;
		break;
	default: break;
	}
	BG_AddPredictableEventToPlayerstate( newEvent, 0, pm->ps );
}

/*
===============
PM_AddTouchEnt
===============
*/
void PM_AddTouchEnt( int entityNum ) {
	int		i;

	if ( entityNum == ENTITYNUM_WORLD ) {
		return;
	}
	if ( pm->numtouch == MAXTOUCH ) {
		return;
	}

	// see if it is already added
	for ( i = 0 ; i < pm->numtouch ; i++ ) {
		if ( pm->touchents[ i ] == entityNum ) {
			return;
		}
	}

	// add it
	pm->touchents[pm->numtouch] = entityNum;
	pm->numtouch++;
}

/*
===================
PM_StartTorsoAnim
===================
*/
static void BG_StartTorsoAnim(playerState_t *ps, int anim) {
	if ( ps->pm_type >= PM_DEAD ) {
		return;
	}
	ps->torsoAnim = ( ( ps->torsoAnim & ANIM_TOGGLEBIT ) ^ ANIM_TOGGLEBIT )
		| anim;
}
static void PM_StartTorsoAnim(int anim) {
	BG_StartTorsoAnim(pm->ps, anim);
}
static void PM_StartLegsAnim( int anim ) {
	if ( pm->ps->pm_type >= PM_DEAD ) {
		return;
	}
	if ( pm->ps->legsTimer > 0 ) {
		return;		// a high priority animation is running
	}
	pm->ps->legsAnim = ( ( pm->ps->legsAnim & ANIM_TOGGLEBIT ) ^ ANIM_TOGGLEBIT )
		| anim;
}

static void PM_ContinueLegsAnim( int anim ) {
	if ( ( pm->ps->legsAnim & ~ANIM_TOGGLEBIT ) == anim ) {
		return;
	}
	if ( pm->ps->legsTimer > 0 ) {
		return;		// a high priority animation is running
	}
	PM_StartLegsAnim( anim );
}

static void PM_ContinueTorsoAnim( int anim ) {
	if ( ( pm->ps->torsoAnim & ~ANIM_TOGGLEBIT ) == anim ) {
		return;
	}
	if ( pm->ps->torsoTimer > 0 ) {
		return;		// a high priority animation is running
	}
	PM_StartTorsoAnim( anim );
}

static void PM_ForceLegsAnim( int anim ) {
	pm->ps->legsTimer = 0;
	PM_StartLegsAnim( anim );
}


/*
==================
PM_ClipVelocity

Slide off of the impacting surface
==================
*/
void PM_ClipVelocity( vec3_t in, vec3_t normal, vec3_t out, float overbounce ) {
	float	backoff;
	float	change;
	int		i;
	
	backoff = DotProduct (in, normal);
	
	if ( backoff < 0 ) {
		backoff *= overbounce;
	} else {
		backoff /= overbounce;
	}

	for ( i=0 ; i<3 ; i++ ) {
		change = normal[i]*backoff;
		out[i] = in[i] - change;
	}
}


/*
==================
MW2's view bob

BG_GetPlayerViewOrigin and CG_OffsetFirstPersonView in MW2's executable: the
eye moves by a vertical bob on z and a horizontal bob along the view's right,
each an amplitude (by stance and sprint, blended with aiming but not prone,
per unit of speed, never above BG_VIEWBOB_MAX) times a curve of the bob cycle. The cycle
freezes in the air, so a sprint switching on or off there moves the camera.
No angle bob at the hip. Amplitudes are { horizontal, vertical }.
==================
*/
static const float bg_viewBobSprinting[2]   = { 0.02f,   0.014f  };
static const float bg_viewBobStanding[2]    = { 0.007f,  0.007f  };
static const float bg_viewBobStandingAds[2] = { 0.007f,  0.007f  };
static const float bg_viewBobDucked[2]      = { 0.0075f, 0.0075f };
static const float bg_viewBobDuckedAds[2]   = { 0.0075f, 0.0075f };
static const float bg_viewBobProne[2]       = { 0.02f,   0.005f  };	// bg_viewBobAmplitudeProne (0x44825F)
#define BG_VIEWBOB_MAX 8.0f

float BG_ViewBobCycle( const playerState_t *ps ) {
	return ( ps->bobCycle & 255 ) / 255.0f * M_PI * 2.0f + M_PI * 2.0f;
}

static float BG_ViewBobAmplitude( const playerState_t *ps, int axis, float speed, float adsFrac ) {
	float amp;
	// MW2 picks prone first, on its eye target, with no aim blend
	if ( ps->pm_flags & PMF_PRONE ) {
		amp = bg_viewBobProne[axis];
	} else if ( ps->pm_flags & PMF_DUCKED ) {
		amp = ( 1.0f - adsFrac ) * bg_viewBobDucked[axis] + adsFrac * bg_viewBobDuckedAds[axis];
	} else if ( ps->pm_flags & PMF_SPRINTING ) {
		amp = bg_viewBobSprinting[axis];
	} else {
		amp = ( 1.0f - adsFrac ) * bg_viewBobStanding[axis] + adsFrac * bg_viewBobStandingAds[axis];
	}
	amp *= speed;
	return amp > BG_VIEWBOB_MAX ? BG_VIEWBOB_MAX : amp;
}

float BG_VerticalViewBob( const playerState_t *ps, float cycle, float speed, float adsFrac ) {
	return ( sin( cycle * 2.0f ) + 0.2f * sin( cycle * 4.0f + M_PI * 0.5f ) ) * 0.75f *
		BG_ViewBobAmplitude( ps, 1, speed, adsFrac );
}

float BG_HorizontalViewBob( const playerState_t *ps, float cycle, float speed, float adsFrac ) {
	return sin( cycle ) * BG_ViewBobAmplitude( ps, 0, speed, adsFrac );
}

/*
==================
BG_AdsLerp

MW2's aim fraction (fWeaponPosFrac), as PM_UpdateAimDownSightLerp (0x4A8370)
moves it, in MW2's arithmetic: the step's milliseconds as a float
(0x4A8393-0x4A839E), times the aim speed of the player's perks
(BG_AdsSpeedScale: Sleight of Hand Pro, 0x4A85AF-0x4A85D1) before aim in or
aim out is picked (0x4A85F2), then that step times one over the aim-in time
added while aiming, or times one over the aim-out time taken off otherwise
(fOOPosAnimLength, kept as floats, 0x57AD10 and 0x57AD2F; 0x4A85F6-0x4A863A),
held to 0..1 (0x4A8658). MW2's x87 runs at 53 bits (its CRT's _controlfp_s
with _PC_53, 0x6BCFF0, from _cinit's _FPinit; its Direct3D device keeps it,
D3DCREATE_FPU_PRESERVE in the 0x46 passed at 0x507481): the product of the two
floats is exact, the sum is rounded to 53 bits, and only the store (fstps)
makes it a float. A double does the same here. q3lcc's double is a float, so
a QVM cgame rounds the sum to a float: MW2's frames at 8, 16 and 33ms all the
same, a frame off it at a few other frame lengths. One reversible linear
clock: let go or pressed again midway, it turns there at the new direction's
rate. Peace has no gameplay fraction: cgame runs this as its aim clock
(CG_Sights_Update), on the viewed player's state and the sight's times, and
nothing in pmove or the server reads it.
==================
*/
float BG_AdsLerp( const playerState_t *ps, float fraction, qboolean aiming, int msec,
	float inTime, float outTime ) {
	float step = (float)msec * BG_AdsSpeedScale( ps );
	float rate = 1.0f / ( aiming ? inTime : outTime );
	double sum;

	if ( aiming ) {
		sum = (double)fraction + (double)rate * (double)step;
	} else {
		sum = (double)fraction - (double)rate * (double)step;
	}
	fraction = (float)sum;
	if ( fraction < 0.0f ) {
		return 0.0f;
	}
	return fraction > 1.0f ? 1.0f : fraction;
}

/*
==================
BG_JumpVelocity

MW2's Jump_Start: the take-off speed that rises BG_JUMP_HEIGHT under this
gravity, sqrt(2 g h) - 249.8 at 800.
==================
*/
float BG_JumpVelocity( const playerState_t *ps ) {
	return ps->gravity > 0 ? sqrt( 2.0f * ps->gravity * BG_JUMP_HEIGHT ) : 0.0f;
}

/*
==================
BG_JumpLandFactor

MW2's Jump_GetSlowdownFriction: with jumpLand ms of a landing's slowdown left,
the ground friction is this many times its usual, and a jump this soon has its
squared take-off speed divided by it. 2.5 at the start, 1 when it runs out.
==================
*/
float BG_JumpLandFactor( int jumpLand ) {
	if ( jumpLand <= 0 ) {
		return 1.0f;
	}
	if ( jumpLand >= 1700 ) {
		return 2.5f;
	}
	return 1.0f + jumpLand * 1.5f / 1700.0f;
}

/*
==================
PM_Friction

Handles both ground friction and water friction
==================
*/
static void PM_Friction( void ) {
	vec3_t	vec;
	float	*vel;
	float	speed, newspeed, control;
	float	drop;
	
	vel = pm->ps->velocity;
	
	VectorCopy( vel, vec );
	if ( pml.walking ) {
		vec[2] = 0;	// ignore slope movement
	}

	speed = VectorLength(vec);
	if (speed < 1) {
		vel[0] = 0;
		vel[1] = 0;		// allow sinking underwater
		// FIXME: still have z friction underwater?
		return;
	}

	drop = 0;

	// apply ground friction
	if ( pm->waterlevel <= 1 ) {
		if ( pml.walking && !(pml.groundTrace.surfaceFlags & SURF_SLICK) ) {
			// if getting knocked back, no friction
			if ( ! (pm->ps->pm_flags & PMF_TIME_KNOCKBACK) ) {
				control = speed < pm_stopspeed ? pm_stopspeed : speed;
				// MW2: up to 2.5x the friction while a jump's landing slows you
				if ( pm->ps->jumpLand > 0 ) {
					control *= BG_JumpLandFactor( pm->ps->jumpLand );
				}
				drop += control*pm_friction*pml.frametime;
			}
		}
	}

	// apply water friction even if just wading
	if ( pm->waterlevel ) {
		drop += speed*pm_waterfriction*pm->waterlevel*pml.frametime;
	}

	// apply flying friction
	if ( pm->ps->powerups[PW_FLIGHT]) {
		drop += speed*pm_flightfriction*pml.frametime;
	}

	if ( pm->ps->pm_type == PM_SPECTATOR) {
		drop += speed*pm_spectatorfriction*pml.frametime;
	}

	// scale the velocity
	newspeed = speed - drop;
	if (newspeed < 0) {
		newspeed = 0;
	}
	newspeed /= speed;

	vel[0] = vel[0] * newspeed;
	vel[1] = vel[1] * newspeed;
	vel[2] = vel[2] * newspeed;
}


/*
==============
PM_Accelerate

Handles user intended acceleration
==============
*/
static void PM_Accelerate( vec3_t wishdir, float wishspeed, float accel ) {
#if 1
	// q2 style
	int			i;
	float		addspeed, accelspeed, currentspeed;

	currentspeed = DotProduct (pm->ps->velocity, wishdir);
	addspeed = wishspeed - currentspeed;
	if (addspeed <= 0) {
		return;
	}
	// MW2's accelerate pushes at least as hard as at stopspeed, so a light
	// stick still steers and still brakes. Its ladder branch does not, and
	// neither does ours.
	if ( wishspeed < pm_stopspeed && !( pm->ps->stats[STAT_LADDER] & LADDER_ATTACHED ) ) {
		accelspeed = accel*pml.frametime*pm_stopspeed;
	} else {
		accelspeed = accel*pml.frametime*wishspeed;
	}
	if (accelspeed > addspeed) {
		accelspeed = addspeed;
	}
	
	for (i=0 ; i<3 ; i++) {
		pm->ps->velocity[i] += accelspeed*wishdir[i];	
	}
#else
	// proper way (avoids strafe jump maxspeed bug), but feels bad
	vec3_t		wishVelocity;
	vec3_t		pushDir;
	float		pushLen;
	float		canPush;

	VectorScale( wishdir, wishspeed, wishVelocity );
	VectorSubtract( wishVelocity, pm->ps->velocity, pushDir );
	pushLen = VectorNormalize( pushDir );

	canPush = accel*pml.frametime*wishspeed;
	if (canPush > pushLen) {
		canPush = pushLen;
	}

	VectorMA( pm->ps->velocity, canPush, pushDir, pm->ps->velocity );
#endif
}



/*
============
PM_CmdScale

Returns the scale factor to apply to cmd movements
This allows the clients to use axial -127 to 127 values for all directions
without getting a sqrt(2) distortion in speed.

Quake 3's, for the moves MW2 has no counterpart of: swimming, flying and
noclip. They read the jump axis. Aiming slows them as it does the air
(BG_ADS_SPEED_SCALE); the sprint and the class speed are the walk's alone
(PM_WalkScale). The scale is this command's, never written into ps.speed:
Pmove's substeps and prediction replay evaluate it more than once.
============
*/
static float PM_CmdScale( usercmd_t *cmd ) {
	int		max;
	float	speed = pm->ps->speed;
	float	total;
	float	scale;

	if ( pm->ps->pm_flags & PMF_ADS ) {
		speed *= BG_ADS_SPEED_SCALE;
	}

	max = abs( cmd->forwardmove );
	if ( abs( cmd->rightmove ) > max ) {
		max = abs( cmd->rightmove );
	}
	if ( abs( cmd->upmove ) > max ) {
		max = abs( cmd->upmove );
	}
	if ( !max ) {
		return 0;
	}

	total = sqrt( cmd->forwardmove * cmd->forwardmove
		+ cmd->rightmove * cmd->rightmove + cmd->upmove * cmd->upmove );
	scale = speed * max / ( 127.0 * total );

	return scale;
}

/*
============
BG_StanceScale

MW2's PM_CmdScaleForStance (0x572C50): the stance's share of the walk, keyed
to the eye. Into prone the crouch's scale ramps down to prone's over the
crouch-to-prone leg, and out of it up again over the prone-to-crouch leg,
linear in the leg's time; otherwise the eye target's own scale. A leg's first
command (no time in it yet) takes the target's flat scale, as MW2's does. It is
read from the playerstate every Pmove step, never stored, so substeps and the
prediction replay cannot compound it.
============
*/
static float BG_StanceScale( const playerState_t *ps ) {
	float	f;

	if ( ps->viewHeightLerpTarget == BG_EYE_PRONE ) {
		f = (float)ps->viewHeightLerpTime / BG_PRONE_LERP_MS;
		if ( f > 1.0f ) {
			return BG_PRONE_SPEED_SCALE;
		}
		if ( f > 0.0f ) {
			return ( 1.0f - f ) * BG_CROUCH_SPEED_SCALE + f * BG_PRONE_SPEED_SCALE;
		}
	} else if ( ps->viewHeightLerpTarget == BG_EYE_CROUCH && !ps->viewHeightLerpDown ) {
		f = (float)ps->viewHeightLerpTime / BG_PRONE_LERP_MS;
		if ( f > 1.0f ) {
			return BG_CROUCH_SPEED_SCALE;
		}
		if ( f > 0.0f ) {
			return ( 1.0f - f ) * BG_PRONE_SPEED_SCALE + f * BG_CROUCH_SPEED_SCALE;
		}
	}
	switch ( ps->viewHeightTarget ) {
	case BG_EYE_PRONE:
		return BG_PRONE_SPEED_SCALE;
	case BG_EYE_CROUCH:
		return BG_CROUCH_SPEED_SCALE;
	default:
		return 1.0f;
	}
}

/*
============
PM_WalkAimed

Whether the walk is aimed, as MW2's PM_CmdScale_Walk asks it (0x572DC0-0x572EF0,
0x572F6B-0x572F80): its walking flag (PM_UpdatePlayerWalkingFlag, 0x5726C0: the
aim just decided, on a stance the last command left standing or crouched) or,
lying down, an aim fraction above 0 (fWeaponPosFrac, which only PM_Weapon's
lerp moves, after the walk: 0x44C3E8 -> 0x4A8370). Peace has no gameplay aim
fraction; the aim the last Pmove step left stands in for it, as in
PM_UsingSniperScope. So lying down, the command an aim begins on walks unaimed
and the command it ends on still aimed; the command that lies down walks with
the aim it decided, though lying down while moving drops that aim
(PM_ProneEntry, whose exit leaves MW2's walking flag set); and the command that
lifts the body out of prone walks unaimed. Standing or crouched otherwise, the
walk is this command's aim.
============
*/
static qboolean PM_WalkAimed( void ) {
	if ( pm->ps->pm_flags & PMF_PRONE ) {
		return pml.adsWalking || pml.aimedBefore;
	}
	return ( pm->ps->pm_flags & PMF_ADS ) && !pml.proneBefore;
}

/*
============
PM_WalkScale

MW2's PM_CmdScale_Walk (0x572DB0), the walk's only scale. The stick alone
counts (MW2's jump is a button): a backward forwardmove is worth
BG_BACK_SPEED_SCALE of itself and a rightmove BG_STRAFE_SPEED_SCALE, and the
larger sets the magnitude, so the scales never turn the direction. Then
aiming (PM_WalkAimed), the sprint, the stance (BG_StanceScale: crouch, prone
and the ramps between) and the aimed gun's adsMoveSpeedScale, each a float
multiply, and the class speed last (0x572FD0). The result is this command's;
nothing is written into ps.speed or the command.
============
*/
static float PM_WalkScale( int forwardmove, int rightmove ) {
	float		f, r, m, scale;
	qboolean	aimed;

	f = forwardmove < 0 ? (float)fabs( BG_BACK_SPEED_SCALE * forwardmove ) : (float)abs( forwardmove );
	r = (float)fabs( BG_STRAFE_SPEED_SCALE * rightmove );
	m = f > r ? f : r;
	if ( m == 0 ) {
		return 0;
	}

	scale = pm->ps->speed * m /
		( (float)sqrt( forwardmove * forwardmove + rightmove * rightmove ) * 127.0f );
	aimed = PM_WalkAimed();
	if ( aimed ) {
		scale *= BG_ADS_SPEED_SCALE;
	}
	if ( pm->ps->pm_flags & PMF_SPRINTING ) {
		scale *= BG_SPRINT_SPEED_SCALE;
	}
	scale *= BG_StanceScale( pm->ps );
	// MW2 takes the gun's moveSpeedScale at the hip (1 on every gun Peace
	// models) and its adsMoveSpeedScale while aiming.
	if ( aimed ) {
		scale *= BG_WeaponAdsMoveScale( pm->ps->weapon );
	}
	return scale * BG_MoveClassScale( pm->ps );
}

/*
============
PM_AirScale

MW2's air move speed (PM_CmdScale 0x56F470): the base speed, spread over the
stick alone, and slowed while aiming (MW2's air scale keeps its walking
scale, which aiming sets). MW2's jump is a button, not a move axis, and
sprint, the crouch, the gun and the class speed are its walk's, so none of
them touches the air. A held jump would otherwise cut air control to 71%.
============
*/
static float PM_AirScale( int forwardmove, int rightmove ) {
	int		max;
	float	speed = pm->ps->speed;
	float	total;

	if ( pm->ps->pm_flags & PMF_ADS ) {
		speed *= BG_ADS_SPEED_SCALE;
	}

	max = abs( forwardmove );
	if ( abs( rightmove ) > max ) {
		max = abs( rightmove );
	}
	if ( !max ) {
		return 0;
	}

	total = sqrt( forwardmove * forwardmove + rightmove * rightmove );
	return speed * max / ( 127.0 * total );
}


/*
================
PM_SetMovementDir

Determine the rotation of the legs relative
to the facing dir, from this Pmove step's moves (a prone crawl stop zeroes them)
================
*/
static void PM_SetMovementDir( void ) {
	if ( pml.forwardmove || pml.rightmove ) {
		if ( pml.rightmove == 0 && pml.forwardmove > 0 ) {
			pm->ps->movementDir = 0;
		} else if ( pml.rightmove < 0 && pml.forwardmove > 0 ) {
			pm->ps->movementDir = 1;
		} else if ( pml.rightmove < 0 && pml.forwardmove == 0 ) {
			pm->ps->movementDir = 2;
		} else if ( pml.rightmove < 0 && pml.forwardmove < 0 ) {
			pm->ps->movementDir = 3;
		} else if ( pml.rightmove == 0 && pml.forwardmove < 0 ) {
			pm->ps->movementDir = 4;
		} else if ( pml.rightmove > 0 && pml.forwardmove < 0 ) {
			pm->ps->movementDir = 5;
		} else if ( pml.rightmove > 0 && pml.forwardmove == 0 ) {
			pm->ps->movementDir = 6;
		} else if ( pml.rightmove > 0 && pml.forwardmove > 0 ) {
			pm->ps->movementDir = 7;
		}
	} else {
		// if they aren't actively going directly sideways,
		// change the animation to the diagonal so they
		// don't stop too crooked
		if ( pm->ps->movementDir == 2 ) {
			pm->ps->movementDir = 1;
		} else if ( pm->ps->movementDir == 6 ) {
			pm->ps->movementDir = 7;
		} 
	}
}


/*
=============
PM_CheckJump
=============
*/
static qboolean PM_CheckJump( void ) {
	if ( pm->ps->pm_flags & PMF_RESPAWNED ) {
		return qfalse;		// don't allow jump until all buttons are up
	}

	if ( pm->cmd.upmove < 10 ) {
		// not holding jump
		return qfalse;
	}

	// must wait for jump to be released
	if ( pm->ps->pm_flags & PMF_JUMP_HELD ) {
		// clear upmove so cmdscale doesn't lower running speed
		pm->cmd.upmove = 0;
		return qfalse;
	}

	// MW2's Jump_Check (0x4E9840): no jump within BG_JUMP_WAIT of the last
	// one, and none unless the effective stance (the eye target, which the
	// flags follow) is standing: crouched, prone, or on a leg down. The press
	// is spent, so holding on never jumps; it takes a fresh press.
	if ( pm->ps->jumpWait > 0 || ( pm->ps->pm_flags & ( PMF_DUCKED | PMF_PRONE ) ) ) {
		pm->ps->pm_flags |= PMF_JUMP_HELD;
		pm->cmd.upmove = 0;
		return qfalse;
	}

	pml.groundPlane = qfalse;		// jumping away
	pml.walking = qfalse;
	pm->ps->pm_flags |= PMF_JUMP_HELD;
	// MW2's Jump_Start (0x56D9E6) clears sprintButtonUpRequired: the jump has
	// ended the sprint (PM_CheckSprint, before the move), and its held button
	// sprints again as soon as jump is let go, in the air as well.
	pm->ps->weapFlags &= ~PWF_SPRINT_RELEASE;

	pm->ps->groundEntityNum = ENTITYNUM_NONE;
	// MW2's Jump_Start: a jump while a landing still slows you is lower, its
	// squared speed divided by the same factor the landing friction uses.
	pm->ps->velocity[2] = BG_JumpVelocity( pm->ps ) / sqrt( BG_JumpLandFactor( pm->ps->jumpLand ) );
	pm->ps->jumpLand = -1;
	pm->ps->jumpWait = BG_JUMP_WAIT;
	pm->ps->jumpOriginZ = pm->ps->origin[2];
	// MW2's Jump_Start ends any running timer (pm_time = 0), so a landing's or
	// knockback's timer never keeps the jump from clipping (PM_SlideMove).
	pm->ps->pm_flags &= ~PMF_ALL_TIMES;
	pm->ps->pm_time = 0;
	PM_AddEvent( EV_JUMP );

	if ( pm->cmd.forwardmove >= 0 ) {
		PM_ForceLegsAnim( LEGS_JUMP );
		pm->ps->pm_flags &= ~PMF_BACKWARDS_JUMP;
	} else {
		PM_ForceLegsAnim( LEGS_JUMPB );
		pm->ps->pm_flags |= PMF_BACKWARDS_JUMP;
	}

	return qtrue;
}

/*
=============
PM_CheckWaterJump
=============
*/
static qboolean	PM_CheckWaterJump( void ) {
	vec3_t	spot;
	int		cont;
	vec3_t	flatforward;

	if (pm->ps->pm_time) {
		return qfalse;
	}

	// check for water jump
	if ( pm->waterlevel != 2 ) {
		return qfalse;
	}

	flatforward[0] = pml.forward[0];
	flatforward[1] = pml.forward[1];
	flatforward[2] = 0;
	VectorNormalize (flatforward);

	VectorMA (pm->ps->origin, 30, flatforward, spot);
	spot[2] += 4;
	cont = pm->pointcontents (spot, pm->ps->clientNum );
	if ( !(cont & CONTENTS_SOLID) ) {
		return qfalse;
	}

	spot[2] += 16;
	cont = pm->pointcontents (spot, pm->ps->clientNum );
	if ( cont & (CONTENTS_SOLID|CONTENTS_PLAYERCLIP|CONTENTS_BODY) ) {
		return qfalse;
	}

	// jump out of water, leaving the ground as a jump does (the step move
	// would otherwise push it back down onto the pool floor)
	VectorScale (pml.forward, 200, pm->ps->velocity);
	pm->ps->velocity[2] = 350;
	pml.groundPlane = qfalse;
	pml.walking = qfalse;
	pm->ps->groundEntityNum = ENTITYNUM_NONE;

	pm->ps->pm_flags |= PMF_TIME_WATERJUMP;
	pm->ps->pm_time = 2000;

	return qtrue;
}

//============================================================================


/*
===================
PM_WaterJumpMove

Flying out of the water
===================
*/
static void PM_WaterJumpMove( void ) {
	// waterjump has no control, but falls

	PM_StepSlideMove( qtrue );

	if ( !( pm->ps->pm_flags & PMF_FROZEN ) ) {
		pm->ps->velocity[2] -= pm->ps->gravity * pml.frametime;
	}
	if (pm->ps->velocity[2] < 0) {
		// cancel as soon as we are falling down again
		pm->ps->pm_flags &= ~PMF_ALL_TIMES;
		pm->ps->pm_time = 0;
	}
}

/*
===================
PM_WaterMove

===================
*/
static void PM_WaterMove( void ) {
	int		i;
	vec3_t	wishvel;
	float	wishspeed;
	vec3_t	wishdir;
	float	scale;
	float	vel;

	// Water breaks the fall (PM_CrashLand): a jump that comes down in deep
	// water ends there, so no landing slowdown waits for the walk out.
	if ( pm->ps->jumpLand < 0 ) {
		pm->ps->jumpLand = 0;
		pm->ps->jumpOriginZ = 0;
	}

	if ( PM_CheckWaterJump() ) {
		PM_WaterJumpMove();
		return;
	}
#if 0
	// jump = head for surface
	if ( pm->cmd.upmove >= 10 ) {
		if (pm->ps->velocity[2] > -300) {
			if ( pm->watertype & CONTENTS_WATER ) {
				pm->ps->velocity[2] = 100;
			} else if ( pm->watertype & CONTENTS_SLIME ) {
				pm->ps->velocity[2] = 80;
			} else {
				pm->ps->velocity[2] = 50;
			}
		}
	}
#endif
	PM_Friction ();

	scale = PM_CmdScale( &pm->cmd );
	//
	// user intentions
	//
	if ( !scale ) {
		wishvel[0] = 0;
		wishvel[1] = 0;
		// sink towards bottom; a frozen swimmer stays where he is, as a frozen
		// player in the air does (MW2 has no swimming to say otherwise)
		wishvel[2] = ( pm->ps->pm_flags & PMF_FROZEN ) ? 0 : -60;
	} else {
		for (i=0 ; i<3 ; i++)
			wishvel[i] = scale * pml.forward[i]*pm->cmd.forwardmove + scale * pml.right[i]*pm->cmd.rightmove;

		wishvel[2] += scale * pm->cmd.upmove;
	}

	VectorCopy (wishvel, wishdir);
	wishspeed = VectorNormalize(wishdir);

	if ( wishspeed > pm->ps->speed * pm_swimScale ) {
		wishspeed = pm->ps->speed * pm_swimScale;
	}

	PM_Accelerate (wishdir, wishspeed, pm_wateraccelerate);

	// make sure we can go up slopes easily under water
	if ( pml.groundPlane && DotProduct( pm->ps->velocity, pml.groundTrace.plane.normal ) < 0 ) {
		vel = VectorLength(pm->ps->velocity);
		// slide along the ground plane
		PM_ClipVelocity (pm->ps->velocity, pml.groundTrace.plane.normal, 
			pm->ps->velocity, OVERCLIP );

		VectorNormalize(pm->ps->velocity);
		VectorScale(pm->ps->velocity, vel, pm->ps->velocity);
	}

	PM_SlideMove( qfalse );
}

#ifdef MISSIONPACK
/*
===================
PM_InvulnerabilityMove

Only with the invulnerability powerup
===================
*/
static void PM_InvulnerabilityMove( void ) {
	pm->cmd.forwardmove = 0;
	pm->cmd.rightmove = 0;
	pm->cmd.upmove = 0;
	VectorClear(pm->ps->velocity);
}
#endif

/*
===================
PM_FlyMove

Only with the flight powerup
===================
*/
static void PM_FlyMove( void ) {
	int		i;
	vec3_t	wishvel;
	float	wishspeed;
	vec3_t	wishdir;
	float	scale;

	// normal slowdown
	PM_Friction ();

	scale = PM_CmdScale( &pm->cmd );
	//
	// user intentions
	//
	if ( !scale ) {
		wishvel[0] = 0;
		wishvel[1] = 0;
		wishvel[2] = 0;
	} else {
		for (i=0 ; i<3 ; i++) {
			wishvel[i] = scale * pml.forward[i]*pm->cmd.forwardmove + scale * pml.right[i]*pm->cmd.rightmove;
		}

		wishvel[2] += scale * pm->cmd.upmove;
	}

	VectorCopy (wishvel, wishdir);
	wishspeed = VectorNormalize(wishdir);

	PM_Accelerate (wishdir, wishspeed, pm_flyaccelerate);

	PM_StepSlideMove( qfalse );
}


/*
===================
PM_AirMove

===================
*/
static void PM_AirMove( void ) {
	int			i;
	vec3_t		wishvel;
	float		fmove, smove;
	vec3_t		wishdir;
	float		wishspeed;
	float		scale;

	PM_Friction();

	// MW2's Jump_Check refuses a jump already down on the command before, and
	// only a command on the ground or on a ladder checks: a press made in the air is spent
	// by the time the ground is reached. It takes a fresh press there.
	if ( pm->cmd.upmove >= 10 ) {
		pm->ps->pm_flags |= PMF_JUMP_HELD;
	}

	// Off the ground during a landing's slowdown (a ledge walked off): MW2
	// clears the jump state, so the next landing is not a jump's.
	if ( pm->ps->jumpLand > 0 ) {
		pm->ps->jumpLand = 0;
		pm->ps->jumpOriginZ = 0;
	}

	// pml.rightmove: a take-off from a sprint keeps the walk's sprint strafe
	// for this Pmove step, as MW2's air move reads the command its walk scaled.
	fmove = pml.forwardmove;
	smove = pml.rightmove;

	scale = PM_AirScale( fmove, smove );

	// set the movementDir so clients can rotate the legs for strafing
	PM_SetMovementDir();

	// project moves down to flat plane
	pml.forward[2] = 0;
	pml.right[2] = 0;
	VectorNormalize (pml.forward);
	VectorNormalize (pml.right);

	for ( i = 0 ; i < 2 ; i++ ) {
		wishvel[i] = pml.forward[i]*fmove + pml.right[i]*smove;
	}
	wishvel[2] = 0;

	VectorCopy (wishvel, wishdir);
	wishspeed = VectorNormalize(wishdir);
	wishspeed *= scale;

	// not on ground, so little effect on velocity
	PM_Accelerate (wishdir, wishspeed, pm_airaccelerate);

	// we may have a ground plane that is very steep, even
	// though we don't have a groundentity
	// slide along the steep plane
	if ( pml.groundPlane ) {
		PM_ClipVelocity (pm->ps->velocity, pml.groundTrace.plane.normal, 
			pm->ps->velocity, OVERCLIP );
	}

#if 0
	//ZOID:  If we are on the grapple, try stair-stepping
	//this allows a player to use the grapple to pull himself
	//over a ledge
	if (pm->ps->pm_flags & PMF_GRAPPLE_PULL)
		PM_StepSlideMove ( qtrue );
	else
		PM_SlideMove ( qtrue );
#endif

	PM_StepSlideMove ( qtrue );

	// MW2's PM_AirMove (0x573151-0x57321E): prone in the air with no room for
	// the body (the entry's check, 0x570700), it crouches at once if the
	// crouch box fits - even mid-leg, where the eye's next command reverses -
	// and resets the client's stance. MW2 leaves its bounds to the next
	// PM_CheckDuck; Peace's box follows the flags now (BG_PlayerBox, the one
	// box rule), so the entity and everyone's traces agree with the flags.
	if ( ( pm->ps->pm_flags & PMF_PRONE ) && pm->ps->pm_type < PM_DEAD &&
	     !PM_ProneEntryCheck() && PM_StanceFits( CROUCH_HEIGHT ) ) {
		pm->ps->pm_flags = ( pm->ps->pm_flags & ~PMF_PRONE ) | PMF_DUCKED;
		pm->ps->viewHeightTarget = BG_EYE_CROUCH;
		BG_PlayerBox( pm->ps, pm->mins, pm->maxs );
		BG_AddPredictableEventToPlayerstate( EV_STANCE_FORCE_CROUCH, BG_STANCE_PARM_FORCED, pm->ps );
	}
}

/*
===================
Ladder movement

===================
*/
// Horizontal hull probes make grabbing independent of camera/input direction.
// The *surface* must be marked: nearby ordinary walls and ladder top faces do
// not attach. Full-height overlap lets feet clear the lip before climbing off.
static qboolean PM_LadderTrace( const vec3_t origin, trace_t *best ) {
	static const vec3_t directions[8] = {
		{1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0},
		{0.707107f,0.707107f,0}, {-0.707107f,0.707107f,0},
		{0.707107f,-0.707107f,0}, {-0.707107f,-0.707107f,0}
	};
	trace_t trace;
	vec3_t end;
	int i;
	best->fraction = 1.0f;
	for ( i = 0; i < 8; i++ ) {
		VectorMA( origin, BG_LADDER_REACH, directions[i], end );
		pm->trace( &trace, origin, pm->mins, pm->maxs, end,
			pm->ps->clientNum, pm->tracemask );
		if ( !trace.startsolid && !trace.allsolid &&
			trace.fraction < best->fraction &&
			(trace.surfaceFlags & SURF_LADDER) &&
			fabs( trace.plane.normal[2] ) < 0.1f ) {
			*best = trace;
		}
	}
	return best->fraction < 1.0f;
}

static void PM_CheckLadder( void ) {
	trace_t trace, below;
	vec3_t inward, lower, angles;
	int state = pm->ps->stats[STAT_LADDER];
	qboolean found;
	// MW2 attaches no ladder while the effective stance is prone (0x573DE6);
	// a crouched player attaches, and PM_CheckDuck stands them up there.
	if ( pm->ps->pm_type != PM_NORMAL || pm->ps->stats[STAT_HEALTH] <= 0 ||
		pm->waterlevel > 1 || pm->ps->powerups[PW_FLIGHT] ||
		(pm->ps->pm_flags & (PMF_TIME_WATERJUMP | PMF_GRAPPLE_PULL | PMF_PRONE))
#ifdef MISSIONPACK
		|| pm->ps->powerups[PW_INVULNERABILITY]
#endif
	) {
		pm->ps->stats[STAT_LADDER] &= LADDER_HOLSTER;
		return;
	}
	found = PM_LadderTrace( pm->ps->origin, &trace );
	if ( !found ) {
		// At the top, carry forward only if the ladder is still directly below
		// us. A sideways slip must retain its sideways momentum, not auto-mantle.
		if ( (state & LADDER_ATTACHED) && pm->cmd.forwardmove > 0 &&
			pm->ps->velocity[2] > 0 ) {
			VectorCopy( pm->ps->origin, lower );
			lower[2] -= STEPSIZE;
			if ( PM_LadderTrace( lower, &below ) ) {
				VectorScale( below.plane.normal, -BG_LADDER_SPEED, inward );
				VectorAdd( pm->ps->velocity, inward, pm->ps->velocity );
			}
		}
		// Jump detach re-arms only once actually clear of all ladder surfaces.
		pm->ps->stats[STAT_LADDER] &= LADDER_HOLSTER;
		return;
	}
	if ( state & LADDER_JUMP_OFF ) {
		return;
	}
	// A ladder face can extend all the way into the floor. Once our feet are
	// supported, down/neutral input must return to walking instead of pinning
	// us in ladder movement. Probe here because attached players skip the
	// normal ground trace. Use its short reach and walkable-slope threshold;
	// an airborne grab must still preserve its slide and settle to a hang.
	// Forward input can immediately climb again, with no cooldown or latch.
	if ( pm->cmd.forwardmove <= 0 && pm->ps->velocity[2] <= 0 ) {
		VectorCopy( pm->ps->origin, lower );
		lower[2] -= 0.25f;
		pm->trace( &below, pm->ps->origin, pm->mins, pm->maxs, lower,
			pm->ps->clientNum, pm->tracemask );
		if ( !below.startsolid && !below.allsolid && below.fraction < 1.0f &&
			below.plane.normal[2] >= MIN_WALK_NORMAL ) {
			// Consume the landing's downward motion before WalkMove can
			// normalize its tiny OVERCLIP remainder back to the old speed.
			PM_ClipVelocity( pm->ps->velocity, below.plane.normal,
				pm->ps->velocity, 1.0f );
			pm->ps->stats[STAT_LADDER] &= LADDER_HOLSTER;
			return;
		}
	}
	VectorCopy( trace.plane.normal, pml.ladderNormal );
	pml.ladderNormal[2] = 0;
	VectorNormalize( pml.ladderNormal );
	VectorNegate( pml.ladderNormal, inward );
	vectoangles( inward, angles );
	pm->ps->stats[STAT_LADDER] = (state & LADDER_HOLSTER) | LADDER_ATTACHED |
		((ANGLE2SHORT( angles[YAW] ) >> 4) << LADDER_YAW_SHIFT);
	if ( !(state & LADDER_ATTACHED) ) {
		// Kill only motion into/away from the face. Vertical and sideways
		// momentum survive contact, including an airborne or falling grab.
		VectorMA( pm->ps->velocity, -DotProduct( pm->ps->velocity, pml.ladderNormal ),
			pml.ladderNormal, pm->ps->velocity );
	}
	PM_AddTouchEnt( trace.entityNum );
	pml.walking = pml.groundPlane = qfalse;
	pm->ps->groundEntityNum = ENTITYNUM_NONE;
}

static void PM_LadderMove( void ) {
	vec3_t right, wishdir;
	float speed, remaining, wishspeed;
	int maxInput;

	// A ladder clears the jump state (MW2's step-slide move on a ladder).
	pm->ps->jumpLand = 0;
	pm->ps->jumpOriginZ = 0;

	if ( PM_CheckJump() ) {
		pm->ps->stats[STAT_LADDER] &= ~LADDER_ATTACHED;
		pm->ps->stats[STAT_LADDER] |= LADDER_JUMP_OFF;
		// MW2's Jump_PushOffLadder: a jump off a ladder keeps 0.75 of its rise.
		pm->ps->velocity[2] *= BG_LADDER_JUMP_SCALE;
		VectorMA( pm->ps->velocity, BG_LADDER_JUMP_PUSH, pml.ladderNormal,
			pm->ps->velocity );
		PM_AirMove();
		return;
	}

	// Dampen ALL tangent velocity, not just XY. With no input, gravity is
	// suspended and the final result is a hang, not an endless downward slide.
	speed = VectorLength( pm->ps->velocity );
	if ( speed > 0 ) {
		remaining = speed - (speed < pm_stopspeed ? pm_stopspeed : speed) *
			BG_LADDER_FRICTION * pml.frametime;
		if ( remaining < 0 ) remaining = 0;
		VectorScale( pm->ps->velocity, remaining / speed, pm->ps->velocity );
	}

	// W/S climb; A/D traverse relative to the face, independent of free look.
	VectorSet( right, -pml.ladderNormal[1], pml.ladderNormal[0], 0 );
	VectorScale( right, pm->cmd.rightmove, wishdir );
	wishdir[2] = pm->cmd.forwardmove;
	maxInput = abs( pm->cmd.forwardmove );
	if ( abs( pm->cmd.rightmove ) > maxInput ) maxInput = abs( pm->cmd.rightmove );
	wishspeed = VectorNormalize( wishdir ) > 0 ?
		BG_LADDER_SPEED * maxInput / 127.0f : 0;
	PM_Accelerate( wishdir, wishspeed, BG_LADDER_ACCELERATE );
	PM_SlideMove( qfalse );
}

static void PM_GrappleMove( void ) {
	vec3_t vel, v;
	float vlen;

	VectorScale(pml.forward, -16, v);
	VectorAdd(pm->ps->grapplePoint, v, v);
	VectorSubtract(v, pm->ps->origin, vel);
	vlen = VectorLength(vel);
	VectorNormalize( vel );

	if (vlen <= 100)
		VectorScale(vel, 10 * vlen, vel);
	else
		VectorScale(vel, 800, vel);

	VectorCopy(vel, pm->ps->velocity);

	pml.groundPlane = qfalse;
}

/*
===================
PM_WalkMove

===================
*/
static void PM_WalkMove( void ) {
	int			i;
	vec3_t		wishvel;
	float		fmove, smove;
	vec3_t		wishdir;
	float		wishspeed;
	float		scale;
	float		accelerate;
	float		vel;

	if ( pm->waterlevel > 2 && DotProduct( pml.forward, pml.groundTrace.plane.normal ) > 0 ) {
		// begin swimming
		PM_WaterMove();
		return;
	}

	// MW2's Jump_ApplySlowdown: the first command on the ground after a jump lands cuts
	// all of the velocity, harder when it landed a step above the take-off, and
	// starts the slowdown that the friction and the next jump read.
	if ( pm->ps->jumpLand < 0 ) {
		float cut = 0.65f;
		pm->ps->jumpLand = BG_JUMP_LAND_TIME;
		if ( pm->ps->origin[2] >= pm->ps->jumpOriginZ + BG_JUMP_LAND_STEP ) {
			pm->ps->jumpLand = BG_JUMP_LAND_HIGH;
			cut = 0.5f;
		}
		VectorScale( pm->ps->velocity, cut, pm->ps->velocity );
	}

	// MW2's sprint strafe (0x573262-0x573286): while sprinting, rightmove is
	// scaled and truncated (127 becomes 84) before the jump check, MW2's
	// place; a jump press ends the sprint before the move (PM_CheckSprint,
	// MW2's 0xCF35), so no take-off is sprinting and only the walk reads it.
	// It bends the direction; the speed is the walk scale's.
	if ( pm->ps->pm_flags & PMF_SPRINTING ) {
		pml.rightmove = (int)( pml.rightmove * BG_SPRINT_STRAFE_SCALE );
	}

	if ( PM_CheckJump () ) {
		// jumped away
		if ( pm->waterlevel > 1 ) {
			PM_WaterMove();
		} else {
			PM_AirMove();
		}
		return;
	}

	PM_Friction ();

	fmove = pml.forwardmove;
	smove = pml.rightmove;

	scale = PM_WalkScale( fmove, smove );

	// set the movementDir so clients can rotate the legs for strafing
	PM_SetMovementDir();

	// project moves down to flat plane
	pml.forward[2] = 0;
	pml.right[2] = 0;

	// project the forward and right directions onto the ground plane
	PM_ClipVelocity (pml.forward, pml.groundTrace.plane.normal, pml.forward, OVERCLIP );
	PM_ClipVelocity (pml.right, pml.groundTrace.plane.normal, pml.right, OVERCLIP );
	//
	VectorNormalize (pml.forward);
	VectorNormalize (pml.right);

	for ( i = 0 ; i < 3 ; i++ ) {
		wishvel[i] = pml.forward[i]*fmove + pml.right[i]*smove;
	}
	// when going up or down slopes the wish velocity should Not be zero
//	wishvel[2] = 0;

	VectorCopy (wishvel, wishdir);
	wishspeed = VectorNormalize(wishdir);
	wishspeed *= scale;

	// clamp the speed lower if wading or walking on the bottom: a fraction
	// of this player's own run, class speed and Lightweight included (MW2
	// has no water; Quake 3's rule)
	if ( pm->waterlevel ) {
		float	waterScale;

		waterScale = pm->waterlevel / 3.0;
		waterScale = 1.0 - ( 1.0 - pm_swimScale ) * waterScale;
		if ( wishspeed > pm->ps->speed * BG_MoveClassScale( pm->ps ) * waterScale ) {
			wishspeed = pm->ps->speed * BG_MoveClassScale( pm->ps ) * waterScale;
		}
	}

	// when a player gets hit, they temporarily lose
	// full control, which allows them to be moved a bit; otherwise MW2's
	// acceleration by stance (0x5733A5)
	if ( ( pml.groundTrace.surfaceFlags & SURF_SLICK ) || pm->ps->pm_flags & PMF_TIME_KNOCKBACK ) {
		accelerate = pm_airaccelerate;
	} else if ( pm->ps->pm_flags & PMF_PRONE ) {
		accelerate = pm_proneaccelerate;
	} else if ( pm->ps->pm_flags & PMF_DUCKED ) {
		accelerate = pm_duckaccelerate;
	} else {
		accelerate = pm_accelerate;
	}

	PM_Accelerate (wishdir, wishspeed, accelerate);

	//Com_Printf("velocity = %1.1f %1.1f %1.1f\n", pm->ps->velocity[0], pm->ps->velocity[1], pm->ps->velocity[2]);
	//Com_Printf("velocity1 = %1.1f\n", VectorLength(pm->ps->velocity));

	if ( pm->ps->pm_flags & PMF_FROZEN ) {
		// no gravity for a frozen player (MW2's PmoveSingle 574efd)
	} else if ( ( pml.groundTrace.surfaceFlags & SURF_SLICK ) || pm->ps->pm_flags & PMF_TIME_KNOCKBACK ) {
		pm->ps->velocity[2] -= pm->ps->gravity * pml.frametime;
	} else {
		// don't reset the z velocity for slopes
//		pm->ps->velocity[2] = 0;
	}

	vel = VectorLength(pm->ps->velocity);

	// slide along the ground plane
	PM_ClipVelocity (pm->ps->velocity, pml.groundTrace.plane.normal, 
		pm->ps->velocity, OVERCLIP );

	// don't decrease velocity when going up or down a slope
	VectorNormalize(pm->ps->velocity);
	VectorScale(pm->ps->velocity, vel, pm->ps->velocity);

	// don't do anything if standing still
	if (!pm->ps->velocity[0] && !pm->ps->velocity[1]) {
		return;
	}

	PM_StepSlideMove( qfalse );

	//Com_Printf("velocity2 = %1.1f\n", VectorLength(pm->ps->velocity));

}


/*
==============
PM_DeadMove
==============
*/
static void PM_DeadMove( void ) {
	float	forward;

	if ( !pml.walking ) {
		return;
	}

	// extra friction

	forward = VectorLength (pm->ps->velocity);
	forward -= 20;
	if ( forward <= 0 ) {
		VectorClear (pm->ps->velocity);
	} else {
		VectorNormalize (pm->ps->velocity);
		VectorScale (pm->ps->velocity, forward, pm->ps->velocity);
	}
}


/*
==============
PM_ClearMeleeCharge

MW2's clear of the lunge (PMF_MELEE_CHARGE off, the yaw, distance and time
zeroed: 0x470F0C-0x470F25, 0x572750-0x57276A, 0x572951-0x572973). The flag is
the distance (BG_MeleeCharging).
==============
*/
static void PM_ClearMeleeCharge( void ) {
	pm->ps->meleeChargeYaw = 0;
	pm->ps->meleeChargeDist = 0;
	pm->ps->meleeChargeTime = 0;
}

/*
==============
PM_SetMeleeCharge

MW2's PM_SetMeleeCharge (0x470ED0), which its melee check calls once every
knife gate has passed, just before MeleeInit (0x577779): the lunge the
command asks for (its yaw and distance, which the client's auto melee chose)
is taken, unless a lunge is already set, the command asks for none, the
player is not PM_NORMAL, is on a ladder (MW2's PMF_LADDER, 0x470EF9; Peace's
knife never starts on one anyway, and Peace has no mantle or turret), or is
in the air: no ground entity and no ground plane (0x571720), so ground too
steep to walk on, or a player underfoot, is ground here (PM_GroundTrace sets
the plane for both). Nothing else is asked: no stance, sprint, aim or perk.
Its time is 0 until the next Pmove step starts it (PM_MeleeChargeStart).
The yaw is MW2's wire value (a 16-bit angle, as its server reads it,
0x49235F-0x49237D), so the client predicts the server's.
==============
*/
static void PM_SetMeleeCharge( void ) {
	if ( BG_MeleeCharging( pm->ps ) || !pm->cmd.meleeChargeDist || pm->ps->pm_type != PM_NORMAL ||
	     ( pm->ps->stats[STAT_LADDER] & LADDER_ATTACHED ) ||
	     ( pm->ps->groundEntityNum == ENTITYNUM_NONE && !pml.groundPlane ) ) {
		PM_ClearMeleeCharge();
		return;
	}
	pm->ps->meleeChargeYaw = SHORT2ANGLE( pm->cmd.meleeChargeYaw & 0xFFFF );
	pm->ps->meleeChargeDist = pm->cmd.meleeChargeDist;
	pm->ps->meleeChargeTime = 0;
}

/*
==============
PM_MeleeChargeForward

MW2's YawVectors (0x426010), forward only: the yaw times the float pi/180
(the double at 0x6E6360 is that float widened, and the product of two floats
is exact, so it is a float product), its cosine and sine kept as floats.
==============
*/
static void PM_MeleeChargeForward( float yaw, vec3_t forward ) {
	float angle = yaw * (float)( M_PI / 180.0 );

	forward[0] = cos( angle );
	forward[1] = sin( angle );
	forward[2] = 0;
}

/*
==============
PM_MeleeChargeStart

MW2's PM_MeleeChargeStart (0x572740), every Pmove step before the move. With
no lunge set it zeroes the fields. A lunge whose time is still 0 (set by the
knife's press on the step before) starts: its time T is the knife's delay in
seconds, meleeChargeDelay further than player_meleeRange, else meleeDelay
(0x572786-0x5727CB: the int times the float 0.001 widened, stored as a
float), and the velocity across the ground becomes the yaw's direction times
2 dist / T (0x5727EE-0x572826: a deceleration to 0 over T covers dist), up
and down kept. Its time is T in ms (0x572829-0x572838), so its moves and the
knife's delay are one count: the last move falls on the hit's command. MW2's
x87 runs at 53 bits (BG_AdsLerp), so the sums and quotients it keeps on its
stack are doubles here and only its stores are floats (q3lcc's double is a
float).
==============
*/
static void PM_MeleeChargeStart( void ) {
	float	dist, T, speed;
	vec3_t	forward;

	if ( !BG_MeleeCharging( pm->ps ) ) {
		PM_ClearMeleeCharge();
		return;
	}
	if ( pm->ps->meleeChargeTime ) {
		return;
	}
	dist = (float)pm->ps->meleeChargeDist;
	T = (float)( (double)( dist > BG_MELEE_RANGE ? BG_MELEE_CHARGE_DELAY : BG_MELEE_DELAY ) *
		(double)0.001f );
	if ( T <= 0 ) {		// no data gives one (bgMeleeChargeTimeFitsWire); MW2 clears it
		PM_ClearMeleeCharge();
		return;
	}
	speed = (float)( 2.0 * ( (double)dist / (double)T ) );
	PM_MeleeChargeForward( pm->ps->meleeChargeYaw, forward );
	pm->ps->velocity[0] = forward[0] * speed;
	pm->ps->velocity[1] = forward[1] * speed;
	pm->ps->meleeChargeTime = (int)( (double)T * 1000.0 );
}

/*
==============
PM_MeleeChargeMove

MW2's PM_MeleeChargeMove (0x572850): the lunge's move, in place of the walk
and the air move (no friction, no push, no gravity, no jump). The speed (the
velocity's length, Vec3NormalizeTo 0x402570) falls by its whole over the time
left (0x572888-0x5728AC, held at 0), the move is made at the step's mean
speed along the velocity laid on the ground (PM_ProjectVelocity, 0x5728EE),
with no gravity (0x572915) and only if it goes somewhere across the ground,
and the velocity left is the direction before the move times the new speed
(0x57291F-0x57293C): a wall or a body changes where the player is, never the
lunge. Its time counts down by the step (0x57293F), and at 0 the velocity
across the ground is zeroed and the lunge cleared (0x572951-0x572973). A jump
down on this step is spent, as in the air (PM_AirMove): MW2's Jump_Check reads
the last command, and only the walk asks it.
==============
*/
static void PM_MeleeChargeMove( void ) {
	vec3_t	dir;
	float	lengthSq, speed, newSpeed, inverse, moveSpeed;

	if ( pm->cmd.upmove >= 10 ) {
		pm->ps->pm_flags |= PMF_JUMP_HELD;
	}

	// Vec3NormalizeTo (0x402570): the squares summed at 53 bits, the length a float
	lengthSq = (float)( ( (double)pm->ps->velocity[0] * pm->ps->velocity[0] +
		(double)pm->ps->velocity[1] * pm->ps->velocity[1] ) +
		(double)pm->ps->velocity[2] * pm->ps->velocity[2] );
	speed = sqrt( lengthSq );
	inverse = 1.0f / ( speed > 0 ? speed : 1.0f );
	VectorScale( pm->ps->velocity, inverse, dir );

	newSpeed = speed;
	if ( speed > 0 ) {
		newSpeed = (float)( (double)speed - (double)speed /
			( (double)pm->ps->meleeChargeTime * (double)0.001f ) * (double)pml.frametime );
		if ( newSpeed < 0 ) {
			newSpeed = 0;
		}
		moveSpeed = (float)( ( (double)speed + (double)newSpeed ) * 0.5 );
		VectorScale( dir, moveSpeed, pm->ps->velocity );
	}
	PM_ProjectVelocity( pm->ps->velocity, pml.groundTrace.plane.normal, pm->ps->velocity );
	if ( pm->ps->velocity[0] || pm->ps->velocity[1] ) {
		PM_StepSlideMove( qfalse );
	}
	VectorScale( dir, newSpeed, pm->ps->velocity );

	pm->ps->meleeChargeTime -= pml.msec;
	if ( pm->ps->meleeChargeTime <= 0 ) {
		pm->ps->velocity[0] = 0;
		pm->ps->velocity[1] = 0;
		PM_ClearMeleeCharge();
	}
	PM_SetMovementDir();
}

/*
===============
PM_NoclipMove
===============
*/
static void PM_NoclipMove( void ) {
	float	speed, drop, friction, control, newspeed;
	int			i;
	vec3_t		wishvel;
	float		fmove, smove;
	vec3_t		wishdir;
	float		wishspeed;
	float		scale;

	// MW2's noclip sets the eye target standing (0x5747B9); Peace also drops
	// the stance and any leg at once (a cheat, never a play state).
	pm->ps->viewheight = DEFAULT_VIEWHEIGHT;
	pm->ps->viewHeightTarget = BG_EYE_STAND;
	pm->ps->viewHeightLerpTarget = 0;
	pm->ps->viewHeightLerpTime = 0;
	pm->ps->viewHeightLerpDown = 0;
	pm->ps->pm_flags &= ~( PMF_DUCKED | PMF_PRONE );

	// friction

	speed = VectorLength (pm->ps->velocity);
	if (speed < 1)
	{
		VectorCopy (vec3_origin, pm->ps->velocity);
	}
	else
	{
		drop = 0;

		friction = pm_noclipfriction;
		control = speed < pm_stopspeed ? pm_stopspeed : speed;
		drop += control*friction*pml.frametime;

		// scale the velocity
		newspeed = speed - drop;
		if (newspeed < 0)
			newspeed = 0;
		newspeed /= speed;

		VectorScale (pm->ps->velocity, newspeed, pm->ps->velocity);
	}

	// accelerate
	scale = PM_CmdScale( &pm->cmd );

	fmove = pm->cmd.forwardmove;
	smove = pm->cmd.rightmove;
	
	for (i=0 ; i<3 ; i++)
		wishvel[i] = pml.forward[i]*fmove + pml.right[i]*smove;
	wishvel[2] += pm->cmd.upmove;

	VectorCopy (wishvel, wishdir);
	wishspeed = VectorNormalize(wishdir);
	wishspeed *= scale;

	PM_Accelerate( wishdir, wishspeed, pm_noclipaccelerate );

	// move
	VectorMA (pm->ps->origin, pml.frametime, pm->ps->velocity, pm->ps->origin);
}

//============================================================================

/*
================
PM_FootstepForSurface

Returns an event number appropriate for the groundsurface
================
*/
static int PM_FootstepForSurface( void ) {
	if ( pml.groundTrace.surfaceFlags & SURF_NOSTEPS ) {
		return 0;
	}
	if ( pml.groundTrace.surfaceFlags & SURF_METALSTEPS ) {
		return EV_FOOTSTEP_METAL;
	}
	return EV_FOOTSTEP;
}


/*
=================
PM_BobMaxSpeed

MW2's PM_GetMaxSpeed (0x573850), the most this posture can go, which only the
bob's rate reads: the base speed mixed by the stick's direction (MW2's own
mix of the strafe and back scales, not the walk's), aiming or the sprint,
the aimed gun's adsMoveSpeedScale and the stance (BG_StanceScale). Unlike the walk it leaves
out the class speed and Lightweight, so a rifle class's bob runs at 95% of
the rate (re/bob_verify.txt B22, B33).
=================
*/
static float PM_BobMaxSpeed( void ) {
	float	speed = pm->ps->speed;
	int		fm = pml.forwardmove, rm = pml.rightmove;

	if ( fm ) {
		if ( rm ) {
			speed *= ( ( BG_STRAFE_SPEED_SCALE - 1.0f ) * 0.75f + 2.0f ) * 0.5f;
			if ( fm < 0 ) {
				speed *= ( BG_BACK_SPEED_SCALE + 1.0f ) * 0.5f;
			}
		} else if ( fm < 0 ) {
			speed *= BG_BACK_SPEED_SCALE;
		}
	} else if ( rm ) {
		speed *= ( BG_STRAFE_SPEED_SCALE - 1.0f ) * 0.75f + 1.0f;
	}
	if ( pm->ps->pm_flags & PMF_ADS ) {
		speed *= BG_ADS_SPEED_SCALE * BG_WeaponAdsMoveScale( pm->ps->weapon );
	} else if ( pm->ps->pm_flags & PMF_SPRINTING ) {
		speed *= BG_SPRINT_SPEED_SCALE;
	}
	// MW2 ends with PM_CmdScaleForStance (0x57395F): the crouch, prone and
	// the ramps between
	return speed * BG_StanceScale( pm->ps );
}

/*
=================
PM_CrashLand

Check for hard landings that generate sound events
=================
*/
static void PM_CrashLand( void ) {
	float		delta;
	float		dist;
	float		vel, acc;
	float		t;
	float		a, b, c, den;
	qboolean	hard;

	// decide which landing animation to use
	if ( pm->ps->pm_flags & PMF_BACKWARDS_JUMP ) {
		PM_ForceLegsAnim( LEGS_LANDB );
	} else {
		PM_ForceLegsAnim( LEGS_LAND );
	}

	pm->ps->legsTimer = TIMER_LAND;

	// calculate the exact velocity on landing
	dist = pm->ps->origin[2] - pml.previous_origin[2];
	vel = pml.previous_velocity[2];
	acc = -pm->ps->gravity;

	a = acc / 2;
	b = vel;
	c = -dist;

	den =  b * b - 4 * a * c;
	if ( den < 0 ) {
		return;
	}
	t = (-b - sqrt( den ) ) / ( 2 * a );

	delta = vel + t * acc;
	// MW2's PM_CrashLand: a landing from BG_HARD_LAND_HEIGHT or more keeps 0.67
	// of all the velocity - every jump's landing, before the slowdown's own
	// cut on the next command on the ground - and raises the landing event (its sound
	// and the view's dip). Water breaks the fall.
	hard = pm->ps->gravity > 0 && pm->waterlevel <= 1 &&
	       delta * delta / ( 2.0f * pm->ps->gravity ) >= BG_HARD_LAND_HEIGHT;
	if ( hard ) {
		VectorScale( pm->ps->velocity, 0.67f, pm->ps->velocity );
	}
	delta = delta*delta * 0.0001;

	// ducking while falling doubles damage
	if ( pm->ps->pm_flags & PMF_DUCKED ) {
		delta *= 2;
	}

	// never take falling damage if completely underwater
	if ( pm->waterlevel == 3 ) {
		return;
	}

	// reduce falling damage if there is standing water
	if ( pm->waterlevel == 2 ) {
		delta *= 0.25;
	}
	if ( pm->waterlevel == 1 ) {
		delta *= 0.5;
	}

	if ( delta < 1 ) {
		return;
	}

	// create a local entity event to play the sound

	// SURF_NODAMAGE is used for bounce pads where you don't ever
	// want to take damage or play a crunch sound
	if ( !(pml.groundTrace.surfaceFlags & SURF_NODAMAGE) )  {
		if ( delta > 60 ) {
			PM_AddEvent( EV_FALL_FAR );
		} else if ( delta > 40 ) {
			// this is a pain grunt, so don't play it if dead
			if ( pm->ps->stats[STAT_HEALTH] > 0 ) {
				PM_AddEvent( EV_FALL_MEDIUM );
			}
		} else if ( delta > 7 || hard ) {
			PM_AddEvent( EV_FALL_SHORT );
		} else {
			PM_AddEvent( PM_FootstepForSurface() );
		}
	}

	// start footstep cycle over
	pm->ps->bobCycle = 0;
}

/*
=============
PM_CheckStuck
=============
*/
/*
void PM_CheckStuck(void) {
	trace_t trace;

	pm->trace (&trace, pm->ps->origin, pm->mins, pm->maxs, pm->ps->origin, pm->ps->clientNum, pm->tracemask);
	if (trace.allsolid) {
		//int shit = qtrue;
	}
}
*/

/*
=============
PM_CorrectAllSolid
=============
*/
static int PM_CorrectAllSolid( trace_t *trace ) {
	int			i, j, k;
	vec3_t		point;

	if ( pm->debugLevel ) {
		Com_Printf("%i:allsolid\n", c_pmove);
	}

	// jitter around
	for (i = -1; i <= 1; i++) {
		for (j = -1; j <= 1; j++) {
			for (k = -1; k <= 1; k++) {
				VectorCopy(pm->ps->origin, point);
				point[0] += (float) i;
				point[1] += (float) j;
				point[2] += (float) k;
				pm->trace (trace, point, pm->mins, pm->maxs, point, pm->ps->clientNum, pm->tracemask);
				if ( !trace->allsolid ) {
					point[0] = pm->ps->origin[0];
					point[1] = pm->ps->origin[1];
					point[2] = pm->ps->origin[2] - 0.25;

					pm->trace (trace, pm->ps->origin, pm->mins, pm->maxs, point, pm->ps->clientNum, pm->tracemask);
					pml.groundTrace = *trace;
					return qtrue;
				}
			}
		}
	}

	pm->ps->groundEntityNum = ENTITYNUM_NONE;
	pml.groundPlane = qfalse;
	pml.walking = qfalse;

	return qfalse;
}


/*
=============
BG_TraceWalkable

MW2's trace walkable byte (trace+0x2A, set by every trace as !startsolid &&
normal[2] >= 0.7: 0x424999-0x4249BF, 0x4783CC-0x4783F9). Peace's trace_t has
no such field, so it is computed where MW2 reads it: the prone room check's
waist and feet traces and the prone pitch's ground trace. It is not
BG_CheckProne's groundIsWalkable parameter, which MW2 tests only with onGround.
=============
*/
qboolean BG_TraceWalkable( const trace_t *tr ) {
	return !tr->startsolid && tr->plane.normal[2] >= MIN_WALK_NORMAL;
}

/*
=============
PM_GroundTraceMissed

The ground trace didn't hit a surface, so we are in freefall
=============
*/
static void PM_GroundTraceMissed( void ) {
	trace_t		trace;
	vec3_t		point;

	if ( pm->ps->groundEntityNum != ENTITYNUM_NONE ) {
		// we just transitioned into freefall
		if ( pm->debugLevel ) {
			Com_Printf("%i:lift\n", c_pmove);
		}

		// if they aren't in a jumping animation and the ground is a ways away, force into it
		// if we didn't do the trace, the player would be backflipping down staircases
		VectorCopy( pm->ps->origin, point );
		point[2] -= 64;

		pm->trace (&trace, pm->ps->origin, pm->mins, pm->maxs, point, pm->ps->clientNum, pm->tracemask);
		if ( trace.fraction == 1.0 ) {
			if ( pm->cmd.forwardmove >= 0 ) {
				PM_ForceLegsAnim( LEGS_JUMP );
				pm->ps->pm_flags &= ~PMF_BACKWARDS_JUMP;
			} else {
				PM_ForceLegsAnim( LEGS_JUMPB );
				pm->ps->pm_flags |= PMF_BACKWARDS_JUMP;
			}
		}
	}

	pm->ps->groundEntityNum = ENTITYNUM_NONE;
	pml.groundPlane = qfalse;
	pml.walking = qfalse;
}


/*
=============
PM_GroundTrace
=============
*/
static void PM_GroundTrace( void ) {
	vec3_t		point;
	trace_t		trace;

	point[0] = pm->ps->origin[0];
	point[1] = pm->ps->origin[1];
	point[2] = pm->ps->origin[2] - 0.25;

	pm->trace (&trace, pm->ps->origin, pm->mins, pm->maxs, point, pm->ps->clientNum, pm->tracemask);
	pml.groundTrace = trace;

	// do something corrective if the trace starts in a solid...
	if ( trace.allsolid ) {
		if ( !PM_CorrectAllSolid(&trace) )
			return;
	}

	// if the trace didn't hit anything, we are in free fall
	if ( trace.fraction == 1.0 ) {
		PM_GroundTraceMissed();
		pml.groundPlane = qfalse;
		pml.walking = qfalse;
		return;
	}

	// check if getting thrown off the ground
	if ( pm->ps->velocity[2] > 0 && DotProduct( pm->ps->velocity, trace.plane.normal ) > 10 ) {
		if ( pm->debugLevel ) {
			Com_Printf("%i:kickoff\n", c_pmove);
		}
		// go into jump animation
		if ( pm->cmd.forwardmove >= 0 ) {
			PM_ForceLegsAnim( LEGS_JUMP );
			pm->ps->pm_flags &= ~PMF_BACKWARDS_JUMP;
		} else {
			PM_ForceLegsAnim( LEGS_JUMPB );
			pm->ps->pm_flags |= PMF_BACKWARDS_JUMP;
		}

		pm->ps->groundEntityNum = ENTITYNUM_NONE;
		pml.groundPlane = qfalse;
		pml.walking = qfalse;
		return;
	}
	
	// slopes that are too steep will not be considered onground, and nor is
	// another player (MW2's PM_GroundTrace: a body is never ground)
	if ( trace.plane.normal[2] < MIN_WALK_NORMAL || trace.entityNum < MAX_CLIENTS ) {
		if ( pm->debugLevel ) {
			Com_Printf("%i:steep\n", c_pmove);
		}
		// FIXME: if they can't slide down the slope, let them
		// walk (sharp crevices)
		pm->ps->groundEntityNum = ENTITYNUM_NONE;
		pml.groundPlane = qtrue;
		pml.walking = qfalse;
		// MW2: ground too steep to walk on ends the jump; no slowdown follows.
		pm->ps->jumpLand = 0;
		pm->ps->jumpOriginZ = 0;
		return;
	}

	pml.groundPlane = qtrue;
	pml.walking = qtrue;

	// hitting solid ground will end a waterjump
	if (pm->ps->pm_flags & PMF_TIME_WATERJUMP)
	{
		pm->ps->pm_flags &= ~(PMF_TIME_WATERJUMP | PMF_TIME_LAND);
		pm->ps->pm_time = 0;
	}

	if ( pm->ps->groundEntityNum == ENTITYNUM_NONE ) {
		// just hit the ground
		if ( pm->debugLevel ) {
			Com_Printf("%i:Land\n", c_pmove);
		}
		
		PM_CrashLand();

		// don't do landing time if we were just going down a slope
		if ( pml.previous_velocity[2] < -200 ) {
			// don't allow another jump for a little while
			pm->ps->pm_flags |= PMF_TIME_LAND;
			pm->ps->pm_time = 250;
		}
	}

	pm->ps->groundEntityNum = trace.entityNum;

	// don't reset the z velocity for slopes
//	pm->ps->velocity[2] = 0;

	PM_AddTouchEnt( trace.entityNum );
}


/*
=============
PM_SetWaterLevel	FIXME: avoid this twice?  certainly if not moving
=============
*/
static void PM_SetWaterLevel( void ) {
	vec3_t		point;
	int			cont;
	int			sample1;
	int			sample2;

	//
	// get waterlevel, from the standing eye in every stance: MW2's stance
	// code reads no water and MW2 has no water mover, so neither a crouch nor
	// prone (whose eye is 11 above the feet) may swim or drown in water a
	// standing player wades in, and an eye leg never moves the level
	//
	pm->waterlevel = 0;
	pm->watertype = 0;

	point[0] = pm->ps->origin[0];
	point[1] = pm->ps->origin[1];
	point[2] = pm->ps->origin[2] + MINS_Z + 1;	
	cont = pm->pointcontents( point, pm->ps->clientNum );

	if ( cont & MASK_WATER ) {
		sample2 = BG_WATER_SAMPLE_EYE;
		sample1 = sample2 / 2;

		pm->watertype = cont;
		pm->waterlevel = 1;
		point[2] = pm->ps->origin[2] + MINS_Z + sample1;
		cont = pm->pointcontents (point, pm->ps->clientNum );
		if ( cont & MASK_WATER ) {
			pm->waterlevel = 2;
			point[2] = pm->ps->origin[2] + MINS_Z + sample2;
			cont = pm->pointcontents (point, pm->ps->clientNum );
			if ( cont & MASK_WATER ){
				pm->waterlevel = 3;
			}
		}
	}

}

/*
=============================================================================

MW2'S STANCE

PM_CheckDuck (0x570A90), the eye's curve (PM_ViewHeightAdjust 0x570270), the
prone room check (BG_CheckProneValid 0x420EB0, through the wrapper 0x43D920)
and prone's entry (0x570830), pitch (0x5723C0), view (0x571ED0) and crawl
rules (PmoveSingle 0x57448B-0x574782). dev/STANCE.md has the whole design.

Eye heights here are MW2 units above the feet (BG_EYE_*); ps->viewheight is
the same eye above Peace's origin, MINS_Z's 24 lower, exact in float both
ways. MW2 keeps a running leg's start time; Peace keeps the time since it
started (viewHeightLerpTime), advanced once a Pmove step at the top of
PM_CheckDuck by pml.msec, which is MW2's serverTime - lerpTime: Pmove's
chopped steps sum to the command. A leg is running while
viewHeightLerpTarget is set (MW2: lerpTime != 0). Nothing here is a clock the
replay rebases.

=============================================================================
*/

#define BG_EYE_LEG_MS			200		// MW2's stand-crouch legs (0x4BFAE0: 0xc8)
#define BG_EYE_DEAD_RATE		180.0f	// the dead eye's fall, units a second (0x6FE380)
#define BG_PRONE_TURN_RATE		55.0f	// the prone body's turn, degrees a second (0x714900)
#define BG_PRONE_TURN_SPAN		240.0f	// BG_CheckProneTurned's spread (0x726560)
#define BG_PRONE_PITCH_RATE		70.0f	// prone pitches follow the ground (0x737EC8)
#define BG_PRONE_YAW_UNDO		0.98f	// a blocked small turn's undo (0x70DC60)
#define BG_PRONE_BOB_RATE		0.25f	// the bob cycle's prone rate (bobFactorTable 0x739D48)

typedef struct {
	int		frac;		// percent of the leg; -1 ends the table
	float	height;		// MW2 units above the feet
} bgEyeWaypoint_t;

// MW2's viewLerpWaypoint tables, waypoint for waypoint (0x795BB0, 0x795C40,
// 0x795CB0, 0x795D38). Their ends are the eyes they join.
static const bgEyeWaypoint_t bg_eyeStandCrouch[] = {
	{ 0, BG_EYE_STAND }, { 1, 59.5f }, { 4, 58.5f }, { 30, 56.0f }, { 80, 44.0f },
	{ 90, 41.5f }, { 95, 40.5f }, { 100, BG_EYE_CROUCH }, { -1, 0 }
};
static const bgEyeWaypoint_t bg_eyeCrouchStand[] = {
	{ 0, BG_EYE_CROUCH }, { 5, 40.5f }, { 10, 41.5f }, { 20, 44.0f }, { 70, 56.0f },
	{ 96, 58.5f }, { 99, 59.5f }, { 100, BG_EYE_STAND }, { -1, 0 }
};
static const bgEyeWaypoint_t bg_eyeCrouchProne[] = {
	{ 0, BG_EYE_CROUCH }, { 11, 38.0f }, { 22, 33.0f }, { 34, 25.0f }, { 45, 16.0f },
	{ 50, 15.0f }, { 55, 16.0f }, { 70, 18.0f }, { 90, 17.0f }, { 100, BG_EYE_PRONE }, { -1, 0 }
};
static const bgEyeWaypoint_t bg_eyeProneCrouch[] = {
	{ 0, BG_EYE_PRONE }, { 5, 10.0f }, { 30, 21.0f }, { 50, 25.0f }, { 67, 31.0f },
	{ 83, 34.0f }, { 100, BG_EYE_CROUCH }, { -1, 0 }
};
// The tables' ends are MW2's eyes (60, 40, 11), which BG_EYE_* must stay.
typedef char bgEyeTablesJoinMW2Eyes[( BG_EYE_STAND == 60 && BG_EYE_CROUCH == 40 &&
	BG_EYE_PRONE == 11 && BG_EYE_DEAD == 8 ) ? 1 : -1];

/*
==============
BG_EyeLegTime

MW2's leg lengths (0x4BFAE0): into prone and out of it BG_PRONE_LERP_MS,
the stand-crouch legs BG_EYE_LEG_MS.
==============
*/
static int BG_EyeLegTime( int lerpTarget, int lerpDown ) {
	if ( lerpTarget == BG_EYE_PRONE ) {
		return BG_PRONE_LERP_MS;
	}
	if ( lerpTarget == BG_EYE_CROUCH ) {
		return lerpDown ? BG_EYE_LEG_MS : BG_PRONE_LERP_MS;
	}
	return BG_EYE_LEG_MS;
}

static const bgEyeWaypoint_t *BG_EyeLegTable( int lerpTarget, int lerpDown ) {
	if ( lerpTarget == BG_EYE_PRONE ) {
		return bg_eyeCrouchProne;
	}
	if ( lerpTarget == BG_EYE_CROUCH ) {
		return lerpDown ? bg_eyeStandCrouch : bg_eyeProneCrouch;
	}
	return bg_eyeCrouchStand;
}

/*
==============
BG_EyeTableLerp

MW2's (0x5701B0): the first waypoint at 0, a waypoint at its own percent,
otherwise linear between the two around it (the fraction kept as a float).
Past the table, the first waypoint.
==============
*/
static float BG_EyeTableLerp( const bgEyeWaypoint_t *table, int frac ) {
	int		i;
	float	f;

	if ( frac == 0 ) {
		return table[0].height;
	}
	for ( i = 1; table[i].frac != -1; i++ ) {
		if ( table[i].frac == frac ) {
			return table[i].height;
		}
		if ( table[i].frac > frac ) {
			f = (float)( frac - table[i - 1].frac ) / (float)( table[i].frac - table[i - 1].frac );
			return (float)( (double)( table[i].height - table[i - 1].height ) * f + table[i - 1].height );
		}
	}
	return table[0].height;
}

/*
==============
PM_ViewHeightAdjust

MW2's eye (0x570270-0x5706F1), on ps->viewheight. The stance eyes run their
legs on MW2's tables: a running leg's height is its table at the percent of
its length gone (whole percent, truncated); when it is done the eye sits at
its end. A target the other way reverses the running leg from the mirrored
percent, and on that command the eye keeps the old leg's height (MW2 computes the
new leg's and discards it). With no leg running and the eye off its target, a
leg starts, which moves the eye from the next command. The dead eye falls at
BG_EYE_DEAD_RATE. MW2's eye 0 (viewheight MINS_Z) and target 0 mean "never
set": the eye jumps to the target.
==============
*/
static void PM_ViewHeightAdjust( void ) {
	playerState_t	*ps = pm->ps;
	int				target = ps->viewHeightTarget;
	float			cur = ps->viewheight - MINS_Z;
	int				frac = 0;

	if ( target == 0 || cur == 0 ) {
		ps->viewheight = ( ps->pm_type == PM_SPECTATOR ? 0 : target ) + MINS_Z;
		return;
	}
	if ( cur == (float)target && !ps->viewHeightLerpTarget ) {
		return;
	}

	if ( target == BG_EYE_PRONE || target == BG_EYE_CROUCH || target == BG_EYE_STAND ) {
		if ( ps->viewHeightLerpTarget ) {
			frac = 100 * ps->viewHeightLerpTime /
				BG_EyeLegTime( ps->viewHeightLerpTarget, ps->viewHeightLerpDown );
			if ( frac < 0 ) {
				frac = 0;
			}
			if ( frac >= 100 ) {
				frac = 100;
				cur = ps->viewHeightLerpTarget;
				ps->viewHeightLerpTarget = 0;
				ps->viewHeightLerpTime = 0;
				ps->viewHeightLerpDown = 0;
			} else {
				cur = BG_EyeTableLerp( BG_EyeLegTable( ps->viewHeightLerpTarget, ps->viewHeightLerpDown ), frac );
			}
		}

		if ( ps->viewHeightLerpTarget && target != ps->viewHeightLerpTarget &&
		     ( ( target < ps->viewHeightLerpTarget && !ps->viewHeightLerpDown ) ||
		       ( target > ps->viewHeightLerpTarget && ps->viewHeightLerpDown ) ) ) {
			// reverse the running leg from the mirrored percent
			frac = 100 - frac;
			ps->viewHeightLerpDown ^= 1;
			if ( ps->viewHeightLerpDown ) {
				if ( ps->viewHeightLerpTarget == BG_EYE_STAND ) {
					ps->viewHeightLerpTarget = BG_EYE_CROUCH;
				} else if ( ps->viewHeightLerpTarget == BG_EYE_CROUCH ) {
					ps->viewHeightLerpTarget = BG_EYE_PRONE;
				}
			} else {
				if ( ps->viewHeightLerpTarget == BG_EYE_PRONE ) {
					ps->viewHeightLerpTarget = BG_EYE_CROUCH;
				} else if ( ps->viewHeightLerpTarget == BG_EYE_CROUCH ) {
					ps->viewHeightLerpTarget = BG_EYE_STAND;
				}
			}
			if ( frac == 100 ) {
				cur = ps->viewHeightLerpTarget;
				ps->viewHeightLerpTarget = 0;
				ps->viewHeightLerpTime = 0;
				ps->viewHeightLerpDown = 0;
			} else {
				// MW2's serverTime - (int)(frac * 0.01 * ms) (0x570529-0x57054D):
				// the double 0.01 is above a hundredth, so its truncation is
				// the integer division's
				ps->viewHeightLerpTime = frac * BG_EyeLegTime( ps->viewHeightLerpTarget,
					ps->viewHeightLerpDown ) / 100;
			}
		} else if ( !ps->viewHeightLerpTarget && cur != (float)target ) {
			// start a leg: the eye moves from the next command
			ps->viewHeightLerpTime = 0;
			if ( target == BG_EYE_PRONE ) {
				ps->viewHeightLerpDown = 1;
				ps->viewHeightLerpTarget = cur > BG_EYE_CROUCH ? BG_EYE_CROUCH : BG_EYE_PRONE;
			} else if ( target == BG_EYE_CROUCH ) {
				ps->viewHeightLerpDown = cur > BG_EYE_CROUCH;
				ps->viewHeightLerpTarget = BG_EYE_CROUCH;
			} else {
				ps->viewHeightLerpDown = 0;
				ps->viewHeightLerpTarget = cur >= BG_EYE_CROUCH ? BG_EYE_STAND : BG_EYE_CROUCH;
			}
		}
	} else {
		// the dead eye (MW2's dive and last stand are not ported)
		ps->viewHeightLerpTarget = 0;
		ps->viewHeightLerpTime = 0;
		ps->viewHeightLerpDown = 0;
		if ( cur < (float)target ) {
			cur += pml.frametime * BG_EYE_DEAD_RATE;
			if ( cur >= (float)target ) {
				cur = target;
			}
		} else {
			cur -= pml.frametime * BG_EYE_DEAD_RATE;
			if ( cur <= (float)target ) {
				cur = target;
			}
		}
	}
	ps->viewheight = cur + MINS_Z;
}

/*
==============
PM_StanceFits

MW2's room check for standing and crouching: the box up to top at the
origin, where it is. Other players never block it (MW2 masks out bodies).
==============
*/
static qboolean PM_StanceFits( float top ) {
	trace_t	tr;
	vec3_t	mins, maxs;

	VectorSet( mins, -PLAYER_WIDTH, -PLAYER_WIDTH, MINS_Z );
	VectorSet( maxs, PLAYER_WIDTH, PLAYER_WIDTH, top );
	pm->trace( &tr, pm->ps->origin, mins, maxs, pm->ps->origin, pm->ps->clientNum,
		pm->tracemask & ~CONTENTS_BODY );
	return !tr.allsolid;
}

// MW2's prone checks take the feet; Peace's origin is MINS_Z above them.
static void PM_ProneFeet( vec3_t feet ) {
	VectorCopy( pm->ps->origin, feet );
	feet[2] += MINS_Z;
}

static void PM_VectorLerp( const vec3_t from, const vec3_t to, float frac, vec3_t out ) {
	out[0] = from[0] + ( to[0] - from[0] ) * frac;
	out[1] = from[1] + ( to[1] - from[1] ) * frac;
	out[2] = from[2] + ( to[2] - from[2] ) * frac;
}

// MW2's vectopitch (0x4DC690): down is positive, 0..360.
static float BG_VecToPitch( const vec3_t v ) {
	float	pitch;

	if ( v[0] == 0 && v[1] == 0 ) {
		return v[2] > 0 ? 270.0f : 90.0f;
	}
	pitch = (float)( atan2( v[2], sqrt( v[0] * v[0] + v[1] * v[1] ) ) * -180.0 / M_PI );
	if ( pitch < 0 ) {
		pitch += 360.0f;
	}
	return pitch;
}

/*
==============
BG_PitchForYawOnNormal

MW2's PitchForYawOnNormal (0x4FF810): the pitch of a plane along a yaw,
down positive.
==============
*/
static float BG_PitchForYawOnNormal( float yaw, const vec3_t normal ) {
	float	r = DEG2RAD( yaw );

	if ( normal[2] == 0 ) {
		return 270.0f;
	}
	return (float)( atan2( ( normal[0] * cos( r ) + normal[1] * sin( r ) ) / normal[2], 1.0 ) * 180.0 / M_PI );
}

static void PM_ProneTrace( trace_t *tr, const vec3_t start, const vec3_t mins, const vec3_t maxs,
	const vec3_t end ) {
	// MW2's client mask (0x810011): solid and player clip, no bodies, no water
	pm->trace( tr, start, mins, maxs, end, pm->ps->clientNum, CONTENTS_SOLID | CONTENTS_PLAYERCLIP );
}

/*
==============
BG_CheckProne

MW2's BG_CheckProneValid (0x420EB0), step for step in MW2's feet frame: is
there room for a body lying behind the feet point along yaw? The box of
size and height goes up 10 from the feet unless already prone; a 6-unit box
(BG_PRONE_TRACE_HALF) then traces to where the legs reach (feetDist, retried
22 higher when close), down at the waist (18 back), and down at the feet; the
bend between torso and legs may not pass 70 with the legs hanging down; two
lines 5 up must be clear. groundIsWalkable is the caller's word for the ground and
counts only on the ground; the waist and feet traces are tested with
BG_TraceWalkable, the trace's own byte. On the ground any failure is a no; in
the air most are a yes with zero pitches, but a leg trace that hits is a no.
==============
*/
static qboolean BG_CheckProne( const vec3_t feet, float size, float height, float yaw,
	float *torsoPitch, float *waistPitch, qboolean alreadyProne, qboolean onGround,
	qboolean groundIsWalkable, float feetDist ) {
	trace_t		tr;
	vec3_t		mins, maxs, b6mins, b6maxs, start, end, fwd, angles, feetPos, waistPos, d;
	float		th, first, len, depth, waist, torso, waistP, diff;
	qboolean	ok = qtrue, firstHit = qfalse;
	const float	half = BG_PRONE_TRACE_HALF;

	if ( !alreadyProne ) {
		VectorSet( mins, -size, -size, 0 );
		VectorSet( maxs, size, size, height );
		VectorCopy( feet, end );
		end[2] += 10;
		PM_ProneTrace( &tr, feet, mins, maxs, end );
		if ( tr.allsolid ) {
			return qfalse;
		}
	}
	if ( onGround && !groundIsWalkable ) {
		return qfalse;
	}

	VectorSet( b6mins, -half, -half, -half );
	VectorSet( b6maxs, half, half, half );
	VectorSet( angles, 0, yaw - 180.0f, 0 );	// behind: toward the feet
	AngleVectors( angles, fwd, NULL, NULL );
	th = height - half;

	// the legs' reach
	VectorCopy( feet, start );
	start[2] += th;
	VectorMA( start, feetDist - half, fwd, end );
	PM_ProneTrace( &tr, start, b6mins, b6maxs, end );
	if ( tr.fraction >= 1.0f ) {
		first = feetDist;
	} else {
		if ( !onGround ) {
			return qfalse;
		}
		firstHit = qtrue;
		first = ( feetDist - half ) * tr.fraction + half;
		if ( first < size + 2 ) {
			return qfalse;
		}
		if ( first < th * 0.7 + 18 ) {
			// close: aim 22 higher, which becomes the direction the rest uses
			firstHit = qfalse;
			end[2] += 22;
			VectorSubtract( end, start, fwd );
			len = VectorNormalize( fwd );
			PM_ProneTrace( &tr, start, b6mins, b6maxs, end );
			if ( tr.fraction >= 1.0f ) {
				first = feetDist;
			} else {
				firstHit = qtrue;
				first = tr.fraction * len + half;
				if ( first < th * 0.7 + 18 ) {
					return qfalse;
				}
			}
		}
	}
	PM_VectorLerp( start, end, tr.fraction, feetPos );

	// the waist: straight down from 18 back, deeper on the ground
	VectorMA( feet, 18, fwd, start );
	start[2] += th;
	depth = ( onGround ? 2.5f : 1.0f ) * size + th - half;
	VectorCopy( start, end );
	end[2] -= depth;
	PM_ProneTrace( &tr, start, b6mins, b6maxs, end );
	if ( tr.fraction == 1.0f ) {
		goto fail;
	}
	if ( !BG_TraceWalkable( &tr ) ) {
		return qfalse;
	}
	waist = depth * tr.fraction + half;
	PM_VectorLerp( start, end, tr.fraction, waistPos );
	waistPos[2] -= half;

	if ( firstHit ) {
		// the legs met something: they may not drop too far below the waist,
		// and a line from the waist toward the feet, raised 18 if blocked,
		// must clear
		if ( waist * -0.75 > first - waist ) {
			goto fail;
		}
		VectorSubtract( feetPos, waistPos, d );
		VectorMA( d, half, fwd, d );
		d[2] += half;
		VectorNormalize( d );
		VectorMA( start, feetDist - half - 18, d, end );
		end[0] = ( ( feetDist - half ) * fwd[0] + feet[0] + end[0] ) * 0.5f;
		end[1] = ( ( feetDist - half ) * fwd[1] + feet[1] + end[1] ) * 0.5f;
		PM_ProneTrace( &tr, start, b6mins, b6maxs, end );
		if ( tr.fraction < 1.0f ) {
			PM_VectorLerp( start, end, tr.fraction, start );
			start[2] += 18;
			end[2] += 18;
			PM_ProneTrace( &tr, start, b6mins, b6maxs, end );
			if ( tr.fraction < 1.0f ) {
				goto fail;
			}
		}
		PM_VectorLerp( start, end, tr.fraction, feetPos );
	}

	// the ground under the feet
	VectorCopy( feetPos, start );
	VectorCopy( feetPos, end );
	end[2] -= 2 * ( feetPos[2] - waistPos[2] ) + size;
	PM_ProneTrace( &tr, start, b6mins, b6maxs, end );
	if ( tr.fraction == 1.0f ) {
		goto fail;
	}
	if ( !BG_TraceWalkable( &tr ) ) {
		return qfalse;
	}
	PM_VectorLerp( start, end, tr.fraction, feetPos );
	feetPos[2] -= half;

	// the bend: both lines run forward, from the waist to the feet point and
	// from the legs' end to the waist (0x4218DE, 0x42198D: the path for a body
	// lying behind, MW2's last argument PM_GetEffectiveStance != last stand,
	// 0x478C20; the last stand's body lies in front and subtracts the other
	// way, 0x421909, 0x4219AF). The waist's pitch (down positive) is held to
	// the torso's + PRONE_WAIST_HOLD, so legs raised always pass and only legs
	// hanging down past PRONE_BEND_MAX against the torso fail.
	VectorSubtract( feet, waistPos, d );
	torso = BG_AngleNormalize180( BG_VecToPitch( d ) );
	VectorSubtract( waistPos, feetPos, d );
	waistP = BG_AngleNormalize180( BG_VecToPitch( d ) );
	if ( waistP > torso + PRONE_WAIST_HOLD ) {
		waistP = torso + PRONE_WAIST_HOLD;
	}
	diff = BG_AngleDelta( torso, waistP );
	if ( diff < PRONE_BEND_MIN || diff > PRONE_BEND_MAX ) {
		ok = qfalse;
	}
	// two lines 5 up: feet point to waist, waist to the feet
	VectorCopy( feet, start );
	start[2] += 5;
	VectorCopy( waistPos, end );
	end[2] += 5;
	PM_ProneTrace( &tr, start, vec3_origin, vec3_origin, end );
	if ( tr.fraction < 1.0f ) {
		ok = qfalse;
	}
	VectorCopy( waistPos, start );
	start[2] += 5;
	VectorCopy( feetPos, end );
	end[2] += 5;
	PM_ProneTrace( &tr, start, vec3_origin, vec3_origin, end );
	if ( tr.fraction < 1.0f ) {
		ok = qfalse;
	}
	if ( torsoPitch ) {
		*torsoPitch = torso;
	}
	if ( waistPitch ) {
		*waistPitch = waistP;
	}
	if ( ok ) {
		return qtrue;
	}

fail:
	if ( onGround ) {
		return qfalse;
	}
	if ( torsoPitch ) {
		*torsoPitch = 0;
	}
	if ( waistPitch ) {
		*waistPitch = 0;
	}
	return qtrue;
}

// BG_CheckProne for this player's prone body (size PLAYER_WIDTH, the prone
// box's height above the feet); Peace draws no torso or waist pitch.
static qboolean PM_CheckProneBody( float yaw, qboolean alreadyProne, qboolean onGround,
	qboolean groundIsWalkable, float feetDist ) {
	vec3_t	feet;

	PM_ProneFeet( feet );
	return BG_CheckProne( feet, PLAYER_WIDTH, PRONE_HEIGHT - MINS_Z, yaw, NULL, NULL,
		alreadyProne, onGround, groundIsWalkable, feetDist );
}

// MW2's 0x570700: room to lie down along the view, as the entry and the air
// check ask it.
static qboolean PM_ProneEntryCheck( void ) {
	return PM_CheckProneBody( pm->ps->viewangles[YAW], qfalse,
		pm->ps->groundEntityNum != ENTITYNUM_NONE, qtrue, BG_PRONE_FEET_DIST );
}

/*
==============
PM_ProneAllowed

MW2's PlayerProneAllowed (0x570780): never with a gun that blocks prone,
always while prone already, never off the ground, else room to lie down.
==============
*/
static qboolean PM_ProneAllowed( void ) {
	// MW2 also asks the command's weapon; Peace's names a slot
	if ( BG_WeaponBlocksProne( pm->ps->weapon ) ||
	     BG_WeaponBlocksProne( pm->ps->stats[STAT_SLOT_PRIMARY + BG_RequestedSlot( pm->ps, pm->cmd.weapon )] ) ) {
		return qfalse;
	}
	if ( pm->ps->pm_flags & PMF_PRONE ) {
		return qtrue;
	}
	if ( pm->ps->groundEntityNum == ENTITYNUM_NONE ) {
		return qfalse;
	}
	return PM_ProneEntryCheck();
}

/*
==============
BG_CheckProneTurned

MW2's (0x5717D0): the body at yaw, checked part way back toward the view
and with the legs drawn in by how far apart they are.
==============
*/
static qboolean BG_CheckProneTurned( float yaw, float viewYaw ) {
	float	d = BG_AngleDelta( yaw, viewYaw );
	float	f = (float)fabs( d ) / BG_PRONE_TURN_SPAN;

	return PM_CheckProneBody( BG_AngleNormalize360( yaw - ( 1.0f - f ) * d ), qtrue,
		pm->ps->groundEntityNum != ENTITYNUM_NONE, qtrue,
		f * BG_PRONE_TURN_FEET_DIST + ( 1.0f - f ) * BG_PRONE_FEET_DIST );
}

static qboolean PM_CheckProneTurn( float yaw ) {
	return PM_CheckProneBody( yaw, qtrue, pm->ps->groundEntityNum != ENTITYNUM_NONE, qtrue,
		BG_PRONE_TURN_FEET_DIST );
}

// MW2's PM_ExitAimDownSight (0x503B30): the aim is dropped and the client
// told (its toggled aim, cgame's leaveads).
static void PM_ExitAimDownSight( void ) {
	PM_AddEvent( EV_RESET_ADS );
	pm->ps->pm_flags &= ~PMF_ADS;
}

/*
==============
PM_ProneSlowdown

MW2's Jump_ActivateSlowdown (0x46D610), as lying down starts it: a landing's
slowdown (friction and the next jump, BG_JumpLandFactor) unless a timer is
already running. Peace keeps it in jumpLand, never pm_time, so the slide
move's velocity hold is untouched; no velocity is cut.
==============
*/
static void PM_ProneSlowdown( void ) {
	if ( !pm->ps->jumpLand && !( pm->ps->pm_time && ( pm->ps->pm_flags & PMF_TIME_KNOCKBACK ) ) ) {
		pm->ps->jumpLand = BG_JUMP_LAND_TIME;
	}
}

/*
==============
PM_ProneEntry

MW2's (0x570830), on the command the prone flag first appears: a moving
player drops a held aim, the prone box settles up 10 and back down (out of a
slope), the body takes the view's yaw and the ground's pitch, and the pitch
clamp centres there, within 45 of the view.
==============
*/
static void PM_ProneEntry( void ) {
	trace_t	tr;
	vec3_t	start, end;
	int		mask = pm->tracemask & ~CONTENTS_BODY;
	float	d;

	if ( pml.forwardmove || pml.rightmove ) {
		pm->ps->pm_flags &= ~PMF_PRONEMOVE_OVERRIDDEN;
		PM_ExitAimDownSight();
	}

	VectorCopy( pm->ps->origin, end );
	end[2] += 10;
	pm->trace( &tr, pm->ps->origin, pm->mins, pm->maxs, end, pm->ps->clientNum, mask );
	VectorCopy( tr.endpos, start );
	pm->trace( &tr, start, pm->mins, pm->maxs, pm->ps->origin, pm->ps->clientNum, mask );
	VectorCopy( tr.endpos, pm->ps->origin );

	pm->ps->proneDirection = pm->ps->viewangles[YAW];
	VectorCopy( pm->ps->origin, end );
	end[2] -= 0.25f;
	pm->trace( &tr, pm->ps->origin, pm->mins, pm->maxs, end, pm->ps->clientNum, mask );
	if ( !tr.startsolid && tr.fraction < 1.0f ) {
		pm->ps->proneDirectionPitch = BG_PitchForYawOnNormal( pm->ps->proneDirection, tr.plane.normal );
	} else {
		pm->ps->proneDirectionPitch = 0;
	}
	d = BG_AngleDelta( pm->ps->proneDirectionPitch, pm->ps->viewangles[PITCH] );
	if ( d < -BG_PRONE_PITCH_CAP ) {
		pm->ps->proneTorsoPitch = pm->ps->viewangles[PITCH] - BG_PRONE_PITCH_CAP;
	} else if ( d > BG_PRONE_PITCH_CAP ) {
		pm->ps->proneTorsoPitch = pm->ps->viewangles[PITCH] + BG_PRONE_PITCH_CAP;
	} else {
		pm->ps->proneTorsoPitch = pm->ps->proneDirectionPitch;
	}
}

/*
==============
PM_StanceForceStand

MW2's sprint out of a crouch or prone (PM_CheckDuck 0x570B7B): standing at
once, the eye's leg turned or started (its clock already advanced this
command), and the client's stance reset to stand.
==============
*/
static void PM_StanceForceStand( void ) {
	pm->ps->pm_flags &= ~( PMF_DUCKED | PMF_PRONE );
	pm->ps->viewHeightTarget = BG_EYE_STAND;
	BG_AddPredictableEventToPlayerstate( EV_STANCE_FORCE_STAND, BG_STANCE_PARM_FORCED, pm->ps );
	PM_ViewHeightAdjust();
	BG_PlayerBox( pm->ps, pm->mins, pm->maxs );
}

/*
==============
PM_CheckDuck

MW2's (0x570A90-0x571120). The command's stance bits only ask: prone (with
room to lie down, else nothing in the air, else a refusal unless the stance
is from a held key), crouch (never refused, but out of prone only with room),
or neither (stand, else crouch, from prone or a crouch, with room). The eye's
target follows only between legs, and the flags and box follow the target -
so a request mid-leg waits, and the first leg of stand to prone asks for room
again every command. Spectators stand and the dead keep their flags. While
PMF_RESPAWNED nothing is asked, and on a ladder the bits are stripped.
Sets mins, maxs and the eye.
==============
*/
static void PM_CheckDuck( void ) {
	playerState_t	*ps = pm->ps;
	int				stance = pm->cmd.buttons & BUTTON_STANCE_MASK;	// a copy: MW2 strips the command's
	qboolean		wasProne = ( ps->pm_flags & PMF_PRONE ) != 0;
	qboolean		temp;

	if ( ps->viewHeightLerpTarget ) {
		ps->viewHeightLerpTime += pml.msec;
	}

	if ( ps->powerups[PW_INVULNERABILITY] ) {
		if ( ps->pm_flags & PMF_INVULEXPAND ) {
			// invulnerability sphere has a 42 units radius
			VectorSet( pm->mins, -INVUL_RADIUS, -INVUL_RADIUS, -INVUL_RADIUS );
			VectorSet( pm->maxs, INVUL_RADIUS, INVUL_RADIUS, INVUL_RADIUS );
		}
		else {
			VectorSet( pm->mins, -PLAYER_WIDTH, -PLAYER_WIDTH, MINS_Z );
			VectorSet( pm->maxs, PLAYER_WIDTH, PLAYER_WIDTH, CROUCH_HEIGHT );
		}
		ps->pm_flags = ( ps->pm_flags & ~PMF_PRONE ) | PMF_DUCKED;
		ps->viewHeightTarget = BG_EYE_CROUCH;
		ps->viewHeightLerpTarget = 0;
		ps->viewHeightLerpTime = 0;
		ps->viewHeightLerpDown = 0;
		ps->viewheight = CROUCH_VIEWHEIGHT;
		return;
	}
	ps->pm_flags &= ~PMF_INVULEXPAND;

	if ( ps->pm_type == PM_SPECTATOR ) {
		// MW2 0x570A9F; Peace keeps its spectator's standing box and eye
		ps->pm_flags &= ~( PMF_DUCKED | PMF_PRONE );
		if ( stance & BUTTON_PRONE ) {
			BG_AddPredictableEventToPlayerstate( EV_STANCE_FORCE_STAND, BG_STANCE_PARM_FORCED, ps );
		}
		ps->viewHeightTarget = BG_EYE_STAND;
		ps->viewHeightLerpTarget = 0;
		ps->viewHeightLerpTime = 0;
		ps->viewHeightLerpDown = 0;
		ps->viewheight = DEFAULT_VIEWHEIGHT;
		BG_PlayerBox( ps, pm->mins, pm->maxs );
		return;
	}

	if ( ps->pm_type == PM_DEAD ) {
		// MW2 0x570B5D: the eye falls, the flags stay, no event
		ps->viewHeightTarget = BG_EYE_DEAD;
		PM_ViewHeightAdjust();
		BG_PlayerBox( ps, pm->mins, pm->maxs );
		return;
	}

	if ( ( ps->pm_flags & PMF_SPRINTING ) && ( ps->pm_flags & ( PMF_PRONE | PMF_DUCKED ) ) ) {
		// MW2 0x570B7B: the sprint's first command out of a crouch or prone
		// (PM_CheckSprint, just before)
		PM_StanceForceStand();
		return;
	}

	// MW2 reads no stance from a respawned or a frozen player (0x570C23); the
	// eye below still runs, so a stance change under way finishes.
	if ( !( ps->pm_flags & ( PMF_RESPAWNED | PMF_FROZEN ) ) ) {
		// MW2's ladder strip (0x570C54-0x570C71) tests no held key
		if ( ( ps->stats[STAT_LADDER] & LADDER_ATTACHED ) && ( stance & ( BUTTON_PRONE | BUTTON_CROUCH ) ) ) {
			stance &= ~( BUTTON_PRONE | BUTTON_CROUCH );
			BG_AddPredictableEventToPlayerstate( EV_STANCE_FORCE_STAND, BG_STANCE_PARM_FORCED, ps );
		}
		temp = ( stance & BUTTON_TEMP_STANCE ) != 0;
		if ( stance & BUTTON_PRONE ) {
			if ( PM_ProneAllowed() ) {
				ps->pm_flags = ( ps->pm_flags & ~PMF_DUCKED ) | PMF_PRONE;
			} else if ( ps->groundEntityNum == ENTITYNUM_NONE ) {
				// in the air: nothing yet; prone comes on the ground
			} else if ( !temp ) {
				BG_AddPredictableEventToPlayerstate( ( ps->pm_flags & ( PMF_PRONE | PMF_DUCKED ) ) ?
					EV_STANCE_FORCE_CROUCH : EV_STANCE_FORCE_STAND, BG_STANCE_PARM_PRONE_BLOCKED, ps );
			}
		} else if ( stance & BUTTON_CROUCH ) {
			if ( ps->pm_flags & PMF_PRONE ) {
				if ( PM_StanceFits( CROUCH_HEIGHT ) ) {
					ps->pm_flags = ( ps->pm_flags & ~PMF_PRONE ) | PMF_DUCKED;
				} else if ( !temp ) {
					BG_AddPredictableEventToPlayerstate( EV_STANCE_FORCE_PRONE, BG_STANCE_PARM_CROUCH_BLOCKED, ps );
				}
			} else {
				ps->pm_flags |= PMF_DUCKED;		// a crouch is never refused
			}
		} else if ( ps->pm_flags & PMF_PRONE ) {
			if ( PM_StanceFits( DEFAULT_HEIGHT ) ) {
				ps->pm_flags &= ~( PMF_PRONE | PMF_DUCKED );
			} else if ( PM_StanceFits( CROUCH_HEIGHT ) ) {
				ps->pm_flags = ( ps->pm_flags & ~PMF_PRONE ) | PMF_DUCKED;
			} else if ( !temp ) {
				BG_AddPredictableEventToPlayerstate( EV_STANCE_FORCE_PRONE, BG_STANCE_PARM_STAND_BLOCKED, ps );
			}
		} else if ( ps->pm_flags & PMF_DUCKED ) {
			if ( PM_StanceFits( DEFAULT_HEIGHT ) ) {
				ps->pm_flags &= ~PMF_DUCKED;
			} else if ( !temp ) {
				BG_AddPredictableEventToPlayerstate( EV_STANCE_FORCE_CROUCH, BG_STANCE_PARM_STAND_BLOCKED, ps );
			}
		}
	}

	// the eye's target moves only between legs (0x570F0A)
	if ( !ps->viewHeightLerpTarget ) {
		if ( ps->pm_flags & PMF_PRONE ) {
			if ( ps->viewHeightTarget == BG_EYE_STAND ) {
				ps->viewHeightTarget = BG_EYE_CROUCH;	// through a crouch, no slowdown yet
			} else if ( ps->viewHeightTarget != BG_EYE_PRONE ) {
				ps->viewHeightTarget = BG_EYE_PRONE;
				PM_ProneSlowdown();
			}
		} else if ( ps->viewHeightTarget == BG_EYE_PRONE ) {
			ps->viewHeightTarget = BG_EYE_CROUCH;		// up through a crouch
		} else {
			ps->viewHeightTarget = ( ps->pm_flags & PMF_DUCKED ) ? BG_EYE_CROUCH : BG_EYE_STAND;
		}
	}
	PM_ViewHeightAdjust();

	// the flags and the box follow the target (0x570FD9)
	ps->pm_flags &= ~( PMF_PRONE | PMF_DUCKED );
	if ( ps->viewHeightTarget == BG_EYE_PRONE ) {
		ps->pm_flags |= PMF_PRONE;
	} else if ( ps->viewHeightTarget == BG_EYE_CROUCH ) {
		ps->pm_flags |= PMF_DUCKED;
	}
	BG_PlayerBox( ps, pm->mins, pm->maxs );
	if ( ( ps->pm_flags & PMF_PRONE ) && !wasProne ) {
		PM_ProneEntry();
	}
}

/*
==============
PM_UpdatePronePitch

MW2's (0x5723C0), every command while prone, after the ground trace. In the
air the body is checked again (BG_CheckProne already prone, off the ground,
the ground's own walkability if there is a plane) and a body with no room
resets the client to crouch; MW2 does the same on unwalkable ground, which
its ground trace (and Peace's) has already dropped, so that branch cannot
run. Then the body's and the clamp's pitches follow the ground under the
body's yaw and the view's at BG_PRONE_PITCH_RATE.
==============
*/
static float PM_PronePitchToward( float pitch, float target ) {
	float	d = BG_AngleDelta( target, pitch );
	float	step = pml.frametime * BG_PRONE_PITCH_RATE;

	if ( d == 0 ) {
		return pitch;
	}
	if ( step < fabs( d ) ) {
		d = d < 0 ? -step : step;
	}
	return BG_AngleNormalize180( pitch + d );
}

static void PM_UpdatePronePitch( void ) {
	playerState_t	*ps = pm->ps;
	float			t;

	if ( !( ps->pm_flags & PMF_PRONE ) ) {
		return;
	}
	if ( ps->groundEntityNum == ENTITYNUM_NONE ) {
		if ( !PM_CheckProneBody( ps->proneDirection, qtrue, qfalse,
		       pml.groundPlane ? BG_TraceWalkable( &pml.groundTrace ) : qtrue, BG_PRONE_FEET_DIST ) ) {
			BG_AddPredictableEventToPlayerstate( EV_STANCE_FORCE_CROUCH, BG_STANCE_PARM_PRONE_BLOCKED, ps );
		}
	} else if ( pml.groundPlane && !BG_TraceWalkable( &pml.groundTrace ) ) {
		BG_AddPredictableEventToPlayerstate( EV_STANCE_FORCE_CROUCH, BG_STANCE_PARM_FORCED, ps );
	}
	t = pml.groundPlane ? BG_PitchForYawOnNormal( ps->proneDirection, pml.groundTrace.plane.normal ) : 0;
	ps->proneDirectionPitch = PM_PronePitchToward( ps->proneDirectionPitch, t );
	t = pml.groundPlane ? BG_PitchForYawOnNormal( ps->viewangles[YAW], pml.groundTrace.plane.normal ) : 0;
	ps->proneTorsoPitch = PM_PronePitchToward( ps->proneTorsoPitch, t );
}

/*
==============
PM_VerifyPronePosition

MW2's (0x574C80), from PM_StepSlideMove once the step is settled, for a move
begun on the ground: a prone body with no room where it ended (a crawl back
into a wall, over a ledge, onto a bend) undoes the move, origin and
velocity, and keeps it from losing speed to a step.
==============
*/
qboolean PM_VerifyPronePosition( const vec3_t startOrigin, const vec3_t startVelocity ) {
	if ( !( pm->ps->pm_flags & PMF_PRONE ) ) {
		return qtrue;
	}
	if ( PM_CheckProneBody( pm->ps->proneDirection, qtrue, qtrue, qtrue, BG_PRONE_FEET_DIST ) ) {
		return qtrue;
	}
	VectorCopy( startOrigin, pm->ps->origin );
	VectorCopy( startVelocity, pm->ps->velocity );
	return qfalse;
}

/*
==============
The prone crawl and the weapon (PmoveSingle 0x57448B-0x574782)

MW2 stops a prone crawl for a weapon action (PM_SetProneMovementOverride at
its drop, raise, every shot, the knife's and each offhand's pull) and for an
unscoped aim; the stop holds until the stick is pushed further than on the
command before, or, with no aim, until the weapon is quiet again. A push
that the weapon allows also drops the aim. Peace's quiet states and the
interrupt are its own weapon states mapped onto MW2's; nothing names a gun.
==============
*/
static qboolean PM_UsingSniperScope( void ) {
	// MW2's BG_UsingSniperScope (0x4C9020); PMF_ADS stands in for its aim fraction
	return BG_WeaponScopeOverlay( pm->ps->weapon ) && ( pm->ps->pm_flags & PMF_ADS );
}

// MW2's weapon state RELOADING (8): a magazine's reload and a shell's loop. A
// segmented reload's start and end are its RELOAD_START and RELOAD_END.
static qboolean BG_StateReloading( const playerState_t *ps ) {
	return ps->weaponstate == WEAPON_RELOADING &&
		( ps->weaponAnimSeq == RSEQ_LOOP ||
		  BG_WeaponReloadSegLength( ps->weapon, ps->weaponAnimSeq ) <= 0 );
}

// MW2's 0x572AA0: ready, raising, dropping or a magazine's reload (RELOADING;
// a segmented reload's start and end are MW2's RELOAD_START and RELOAD_END).
static qboolean PM_WeaponQuiet( void ) {
	if ( pm->ps->weaponAction & WA_TYPE_MASK ) {
		return qfalse;
	}
	switch ( pm->ps->weaponstate ) {
	case WEAPON_READY:
	case WEAPON_RAISING:
	case WEAPON_DROPPING:
		return qtrue;
	case WEAPON_RELOADING:
		return BG_StateReloading( pm->ps );
	default:
		return qfalse;
	}
}

// MW2's PM_InteruptWeaponWithProneMove (0x486860): a push crawls on unless a
// shot is being fired or a knife or offhand is out (through the gun's quick
// raise after it).
static qboolean PM_InterruptWeaponWithProneMove( void ) {
	return pm->ps->weaponstate != WEAPON_FIRING && !( pm->ps->weaponAction & WA_TYPE_MASK );
}

// MW2's PM_SetProneMovementOverride (0x461FE0)
static void PM_SetProneMoveOverride( void ) {
	if ( pm->ps->pm_flags & PMF_PRONE ) {
		pm->ps->pm_flags |= PMF_PRONEMOVE_OVERRIDDEN;
	}
}

static void PM_ProneMoveOverride( void ) {
	playerState_t	*ps = pm->ps;

	if ( ( ps->pm_flags & PMF_PRONE ) && !PM_UsingSniperScope() ) {
		if ( abs( pm->cmd.forwardmove ) > abs( BG_PREVCMD_FORWARD( ps ) ) ||
		     abs( pm->cmd.rightmove ) > abs( BG_PREVCMD_RIGHT( ps ) ) ) {
			if ( PM_InterruptWeaponWithProneMove() ) {
				ps->pm_flags &= ~PMF_PRONEMOVE_OVERRIDDEN;
				PM_ExitAimDownSight();
			}
		} else if ( !( ps->pm_flags & PMF_ADS ) && PM_WeaponQuiet() ) {
			ps->pm_flags &= ~PMF_PRONEMOVE_OVERRIDDEN;
		}
	} else {
		ps->pm_flags &= ~PMF_PRONEMOVE_OVERRIDDEN;
	}
	// an unscoped aim lying down does not crawl
	if ( ( ps->pm_flags & PMF_PRONE ) && ( ps->pm_flags & PMF_ADS ) && !PM_UsingSniperScope() ) {
		pml.forwardmove = 0;
		pml.rightmove = 0;
	}
}

/*
==============
PM_ProneViewAngles

MW2's prone view (0x571ED0, inside its view update, after the pitch clamp),
once a Pmove step and only here: Peace runs PM_UpdateViewAngles more than once.
While prone the body turns toward the view at BG_PRONE_TURN_RATE, when the
view is near the cap, the player moves, or the command asks for prone (every
prone command does, so it always follows); each step is checked
(BG_CheckProneTurned), backing off a degree at a time toward the body, then
at the 45 reach at the view and at the new yaw. A body still off the view is
then synced within this command: while a check fails the view is pushed toward
the body a degree a loop, and a body check that fails moves the yaw tried by
the new difference. The view stays within BG_PRONE_YAW_CAP of the body; when
anything was blocked, EV_STANCE_INVALID tells the client (the hint), and a
small turn the same way since the last command is mostly undone. The pitch
stays within BG_PRONE_PITCH_CAP of proneTorsoPitch. MW2 adds its pushes to
delta_angles; Peace writes the final angles as the ladder clamp does.
==============
*/
static void PM_SetViewAngle( int i, float angle ) {
	pm->ps->delta_angles[i] = ANGLE2SHORT( angle ) - pm->cmd.angles[i];
	pm->ps->viewangles[i] = SHORT2ANGLE( (short)( pm->cmd.angles[i] + pm->ps->delta_angles[i] ) );
}

static void PM_ProneViewAngles( float oldViewYaw ) {
	playerState_t	*ps = pm->ps;
	const float		cap = BG_PRONE_YAW_CAP;
	float			viewYaw, start, d, step, yaw, e, s, test, adj, viewPitch;
	qboolean		blocked = qfalse, more, retry, ok;

	if ( !( ps->pm_flags & PMF_PRONE ) || ps->pm_type != PM_NORMAL || ps->stats[STAT_HEALTH] <= 0 ) {
		return;
	}
	viewYaw = start = ps->viewangles[YAW];

	// the turn
	d = BG_AngleDelta( ps->proneDirection, viewYaw );
	if ( fabs( d ) > cap - 5 || ( ( pml.forwardmove || pml.rightmove ) && d != 0 ) ||
	     ( pm->cmd.buttons & BUTTON_PRONE ) ) {
		step = (float)( pml.msec * BG_PRONE_TURN_RATE * 0.001 );
		if ( step > fabs( d ) ) {
			yaw = viewYaw;
		} else {
			yaw = d > 0 ? ps->proneDirection - step : ps->proneDirection + step;
		}
		more = qtrue;
		while ( !BG_CheckProneTurned( yaw, viewYaw ) ) {
			if ( !more ) {
				goto sync;
			}
			e = BG_AngleDelta( ps->proneDirection, yaw );
			if ( fabs( e ) <= 1 ) {
				more = qfalse;
				blocked = qtrue;
			} else {
				e = e > 0 ? 1.0f : -1.0f;
			}
			yaw = BG_AngleNormalize360( yaw + e );
		}
		if ( !PM_CheckProneTurn( viewYaw ) || !PM_CheckProneTurn( yaw ) ) {
			blocked = qtrue;
			goto sync;
		}
		ps->proneDirection = yaw;
	}

sync:
	s = BG_AngleDelta( ps->proneDirection, viewYaw );
	if ( s != 0 ) {
		retry = qtrue;
		test = ps->proneDirection;
		for ( ;; ) {
			ok = PM_CheckProneTurn( test );
			if ( ok && BG_CheckProneTurned( test, viewYaw ) ) {
				ps->proneDirection = test;
				break;
			}
			if ( !retry ) {
				break;
			}
			if ( fabs( s ) <= 1 ) {
				retry = qfalse;
				step = s;
			} else {
				step = s > 0 ? 1.0f : -1.0f;
			}
			blocked = qtrue;
			viewYaw = BG_AngleNormalize360( viewYaw + step );
			s = BG_AngleDelta( ps->proneDirection, viewYaw );
			if ( !ok ) {
				test = BG_AngleNormalize360( test + s );
			}
		}
	}

	// the yaw clamp (0x571C30)
	if ( s > cap || s < -cap ) {
		adj = s > cap ? s - cap : s + cap;
		viewYaw = BG_AngleNormalize360( adj > 0 ? ps->proneDirection - cap : ps->proneDirection + cap );
	}
	if ( blocked ) {
		BG_AddPredictableEventToPlayerstate( EV_STANCE_INVALID, BG_STANCE_PARM_PRONE_BLOCKED, ps );
		d = BG_AngleDelta( oldViewYaw, viewYaw );
		if ( fabs( d ) <= 1 && d * BG_AngleDelta( start, viewYaw ) > 0 ) {
			viewYaw = BG_AngleNormalize360( viewYaw + BG_PRONE_YAW_UNDO * d );
		}
	}
	if ( viewYaw != start ) {
		PM_SetViewAngle( YAW, viewYaw );
	}

	// the pitch clamp (0x571D80)
	viewPitch = ps->viewangles[PITCH];
	d = BG_AngleDelta( ps->proneTorsoPitch, viewPitch );
	if ( d > BG_PRONE_PITCH_CAP ) {
		PM_SetViewAngle( PITCH, BG_AngleNormalize180( ps->proneTorsoPitch - BG_PRONE_PITCH_CAP ) );
	} else if ( d < -BG_PRONE_PITCH_CAP ) {
		PM_SetViewAngle( PITCH, BG_AngleNormalize180( ps->proneTorsoPitch + BG_PRONE_PITCH_CAP ) );
	}
}

//===================================================================


/*
===============
PM_Footsteps
===============
*/
static void PM_Footsteps( void ) {
	float		bobmove;
	int			old;
	qboolean	footstep;

	//
	// calculate speed and cycle to be used for
	// all cyclic walking effects
	//
	pm->xyspeed = sqrt( pm->ps->velocity[0] * pm->ps->velocity[0]
		+  pm->ps->velocity[1] * pm->ps->velocity[1] );

	if ( pm->ps->groundEntityNum == ENTITYNUM_NONE ) {

		if ( pm->ps->powerups[PW_INVULNERABILITY] ) {
			PM_ContinueLegsAnim( LEGS_IDLECR );
		}
		// airborne leaves position in cycle intact, but doesn't advance
		if ( pm->waterlevel > 1 ) {
			PM_ContinueLegsAnim( LEGS_SWIM );
		}
		return;
	}

	// if not trying to move (this Pmove step's moves: a prone crawl stop zeroes them)
	if ( !pml.forwardmove && !pml.rightmove ) {
		if (  pm->xyspeed < 5 ) {
			if ( pm->xyspeed < 1 ) {
				pm->ps->bobCycle = 0;	// MW2 starts the cycle over once stopped
			}
			if ( pm->ps->pm_flags & PMF_PRONE ) {
				PM_ContinueLegsAnim( LEGS_IDLEPR );
			} else if ( pm->ps->pm_flags & PMF_DUCKED ) {
				PM_ContinueLegsAnim( LEGS_IDLECR );
			} else {
				PM_ContinueLegsAnim( LEGS_IDLE );
			}
		}
		return;
	}
	

	footstep = qfalse;

	if ( pm->ps->pm_flags & PMF_PRONE ) {
		// MW2's walkprone and walkpronebk; prone makes no footsteps
		// (PM_ShouldMakeFootsteps 0x452BA0)
		if ( pm->ps->pm_flags & PMF_BACKWARDS_RUN ) {
			PM_ContinueLegsAnim( LEGS_CRAWLB );
		} else {
			PM_ContinueLegsAnim( LEGS_CRAWL );
		}
	} else if ( pm->ps->pm_flags & PMF_DUCKED ) {
		if ( pm->ps->pm_flags & PMF_BACKWARDS_RUN ) {
			PM_ContinueLegsAnim( LEGS_BACKCR );
		}
		else {
			PM_ContinueLegsAnim( LEGS_WALKCR );
		}
		// ducked characters never play footsteps
	/*
	} else 	if ( pm->ps->pm_flags & PMF_BACKWARDS_RUN ) {
		if ( !( pm->cmd.buttons & BUTTON_WALKING ) ) {
			bobmove = 0.4;	// faster speeds bob faster
			footstep = qtrue;
		} else {
			bobmove = 0.3;
		}
		PM_ContinueLegsAnim( LEGS_BACK );
	*/
	} else {
		if ( !( pm->cmd.buttons & BUTTON_WALKING ) ) {
			if ( pm->ps->pm_flags & PMF_BACKWARDS_RUN ) {
				PM_ContinueLegsAnim( LEGS_BACK );
			}
			else {
				PM_ContinueLegsAnim( LEGS_RUN );
			}
			footstep = qtrue;
		} else {
			if ( pm->ps->pm_flags & PMF_BACKWARDS_RUN ) {
				PM_ContinueLegsAnim( LEGS_BACKWALK );
			}
			else {
				PM_ContinueLegsAnim( LEGS_WALK );
			}
		}
	}

	// MW2's cycle rate: speed over the most this posture can go, times MW2's
	// rate for it - 0.335 standing, 0.34 ducked, 0.36 backpedalling, a little
	// less aimed, 0.5 sprinting, and 0.25 prone whatever the aim or direction
	// (bobFactorTable 0x739D48: the prone rows' other column needs MW2's
	// walking flag, never set prone, or a lean) - so the camera bob keeps
	// MW2's cadence. Too slow to bob holds the cycle. Footstep events still
	// fall on its crossings.
	{
		qboolean back = ( pm->ps->pm_flags & PMF_BACKWARDS_RUN ) != 0;
		qboolean aimed = ( pm->ps->pm_flags & PMF_ADS ) != 0;
		float maxSpeed = PM_BobMaxSpeed();
		if ( pm->ps->pm_flags & PMF_PRONE ) {
			bobmove = BG_PRONE_BOB_RATE;
		} else if ( pm->ps->pm_flags & PMF_DUCKED ) {
			bobmove = aimed ? 0.315f : 0.34f;
		} else if ( ( pm->ps->pm_flags & PMF_SPRINTING ) && !back ) {
			bobmove = 0.5f;		// MW2's player_sprintCameraBob
		} else if ( back ) {
			bobmove = aimed ? 0.325f : 0.36f;
		} else {
			bobmove = aimed ? 0.305f : 0.335f;
		}
		bobmove = ( pm->xyspeed < 10 || maxSpeed <= 0 ) ? 0 : pm->xyspeed / maxSpeed * bobmove;
	}

	// check for footstep / splash sounds
	old = pm->ps->bobCycle;
	pm->ps->bobCycle = (int)( old + bobmove * pml.msec ) & 255;

	// if we just crossed a cycle boundary, play an appropriate footstep event
	if ( ( ( old + 64 ) ^ ( pm->ps->bobCycle + 64 ) ) & 128 ) {
		if ( pm->waterlevel == 0 ) {
			// on ground will only play sounds if running
			if ( footstep && !pm->noFootsteps ) {
				PM_AddEvent( PM_FootstepForSurface() );
			}
		} else if ( pm->waterlevel == 1 ) {
			// splashing
			PM_AddEvent( EV_FOOTSPLASH );
		} else if ( pm->waterlevel == 2 ) {
			// wading / swimming at surface
			PM_AddEvent( EV_SWIM );
		} else if ( pm->waterlevel == 3 ) {
			// no sound when completely underwater

		}
	}
}

/*
==============
PM_WaterEvents

Generate sound events for entering and leaving water
==============
*/
static void PM_WaterEvents( void ) {		// FIXME?
	//
	// if just entered a water volume, play a sound
	//
	if (!pml.previous_waterlevel && pm->waterlevel) {
		PM_AddEvent( EV_WATER_TOUCH );
	}

	//
	// if just completely exited a water volume, play a sound
	//
	if (pml.previous_waterlevel && !pm->waterlevel) {
		PM_AddEvent( EV_WATER_LEAVE );
	}

	//
	// check for head just going under water
	//
	if (pml.previous_waterlevel != 3 && pm->waterlevel == 3) {
		PM_AddEvent( EV_WATER_UNDER );
	}

	//
	// check for head just coming out of water
	//
	if (pml.previous_waterlevel == 3 && pm->waterlevel != 3) {
		PM_AddEvent( EV_WATER_CLEAR );
	}
}


// Magazine capacity per weapon (0 = no magazine / infinite).
// Indexed by WP_* enum; sized to MAX_WEAPONS for safety.
static const int bg_weaponMagSize[MAX_WEAPONS] = {
	0,		// WP_NONE
	0,		// WP_GAUNTLET      (melee)
	30,		// WP_MACHINEGUN
	8,		// WP_SHOTGUN
	6,		// WP_GRENADE_LAUNCHER
	6,		// WP_ROCKET_LAUNCHER
	100,	// WP_LIGHTNING
	10,		// WP_RAILGUN
	30,		// WP_PLASMAGUN
	1,		// WP_BFG
	0,		// WP_GRAPPLING_HOOK (infinite)
#ifdef MISSIONPACK
	10, 5, 100, // nailgun, proximity launcher, chaingun
#endif
	0,		// WP_KNIFE          (no magazine)
	1,		// WP_FRAG           (one in hand)
	1,		// WP_FLASH
	1,      // WP_SEMTEX
	M40_MAG_SIZE,
	1,		// WP_THROWING_KNIFE (one in hand)
	1,		// WP_TACTICAL_INSERTION (one in hand)
	M16_MAG_SIZE,
	MASTERKEY_MAG_SIZE,
	G19_MAG_SIZE, // WP_G19
};

// ---------------------------------------------------------------------------
// Weapon animation notes and segmented reloads.
//
// A reload is an animation with typed notes on its timeline, split into three
// segments: an optional open-up (START), a body that repeats while there is
// still room and stock (LOOP), and an optional close-up (END).
//
// A magazine gun is NOT a special case: it is simply a weapon whose LOOP note
// inserts the whole clip, so the "is there room left" test fails after one pass
// and it falls through to END. A shotgun inserts one shell per pass, so the
// same test keeps it looping. Nothing in the runner knows either weapon type.
//
// Note times are ms into their own SEGMENT. When real viewmodel anims land, a
// note's time is just frame/fps*1000 - the runner does not change.
// Each list is terminated by WNOTE_NONE.
// ---------------------------------------------------------------------------
static const bg_weaponNote_t bgnotes_none[] = {
	{ 0, WNOTE_NONE, 0 }
};

/* magazine guns - one pass, whole clip inserted at mag-in */
static const bg_weaponNote_t bgnotes_mag[] = {
	{  200, WNOTE_MAG_OUT, 0 },
	{  800, WNOTE_MAG_IN,  0 },		/* 0 = fill the magazine */
	{ 0, WNOTE_NONE, 0 }
};
static const bg_weaponNote_t bgnotes_mag_fast[] = {
	{  150, WNOTE_MAG_OUT, 0 },
	{  600, WNOTE_MAG_IN,  0 },
	{ 0, WNOTE_NONE, 0 }
};
static const bg_weaponNote_t bgnotes_mag_heavy[] = {
	{  250, WNOTE_MAG_OUT, 0 },
	{  950, WNOTE_MAG_IN,  0 },
	{ 0, WNOTE_NONE, 0 }
};
static const bg_weaponNote_t bgnotes_mag_bfg[] = {
	{  300, WNOTE_MAG_OUT, 0 },
	{ 1200, WNOTE_MAG_IN,  0 },
	{ 0, WNOTE_NONE, 0 }
};

/* SPAS-12: MW2's spas12_mp (weapons/mp/spas12_mp), its times in ms. The
   authored viewmodel clips are fitted to these (view.cfg's rates), never the
   other way round. */
#define SPAS_FIRE_TIME			469		/* fireTime: the shot */
#define SPAS_RECHAMBER_TIME		467		/* rechamberTime: the pump, from READY */
#define SPAS_RECHAMBER_BOLT		449		/* rechamberBoltTime: the shell chambered, into the pump */
#define SPAS_RELOAD_START		1000	/* reloadStartTime */
#define SPAS_RELOAD_START_ADD	600		/* reloadStartAddTime: reloadStartAdd 1, the start's own shell */
#define SPAS_RELOAD				666		/* reloadTime: one pass, one shell (reloadAmmoAdd 1) */
#define SPAS_RELOAD_END			1000	/* reloadEndTime */
#define SPAS_FIRST_RAISE		1075	/* firstRaiseTime: the plain pullout, as raiseTime */
/* A pass's shell is reloadAddTime (1000) into it, which MW2 arms as the delay
   no later than the state's own time (min(add, time), 575c9f-575cbb): the
   pass's last command. The start's shell is its reloadStartAddTime (575cbf-
   575cd5). The start's magazine-out note is Peace's sound cue, on the authored
   frame it always had (120 of 283 before the start took MW2's 1000); the end's
   close note is Peace's own (MW2's RELOAD_END has no delay), on its frame too
   (260 of 533). */
static const bg_weaponNote_t bgnotes_spas_start[] = {
	{  424, WNOTE_MAG_OUT, 0 },
	{ SPAS_RELOAD_START_ADD, WNOTE_MAG_IN, 1 },	/* the start's own shell */
	{ 0, WNOTE_NONE, 0 }
};
static const bg_weaponNote_t bgnotes_spas_loop[] = {
	{ SPAS_RELOAD, WNOTE_MAG_IN, 1 },		/* one shell, as the pass ends */
	{ 0, WNOTE_NONE, 0 }
};
static const bg_weaponNote_t bgnotes_spas_end[] = {
	{  488, WNOTE_BOLT_CLOSED, 0 },	/* action closes; carries no rounds */
	{ 0, WNOTE_NONE, 0 }
};

/* shell-at-a-time guns - the loop repeats, one round per pass */
static const bg_weaponNote_t bgnotes_shell_start[] = {
	{  120, WNOTE_MAG_OUT, 0 },		/* action opens */
	{ 0, WNOTE_NONE, 0 }
};
static const bg_weaponNote_t bgnotes_shell_loop[] = {
	{  250, WNOTE_MAG_IN, 1 },		/* one shell per pass */
	{ 0, WNOTE_NONE, 0 }
};
static const bg_weaponNote_t bgnotes_shell_end[] = {
	{  180, WNOTE_BOLT_CLOSED, 0 },	/* action closes; no rounds, param unused */
	{ 0, WNOTE_NONE, 0 }
};

#define SEG_NONE	{ 0, bgnotes_none }

/* The fire cycle. A gun whose action has to be worked between shots is not
   "firing" for the whole refire - the shot leaves at the start and the rest is
   the action cycling. Notes mark the two moments that matter:

     WNOTE_BOLT_OPEN    the blast is over: the shot ends here  -> READY (step 4f,
                        or, the trigger held, MW2's lock: PM_WeaponTimeAdjust),
                        and the owed action starts from it     -> WEAPON_BOLTING (step 4d)
     WNOTE_BOLT_CLOSED  a round is chambered                   -> lock released

   The chamber note carries no rounds (param 0): it clears the busy lock at once
   and queues the chambering, which step 4 commits like a reload's fill. That
   is the same note, in the same place in PM_Weapon, that opens the cancel
   window on a reload - which is why the pump can be swap-cancelled without a
   line of code that knows what a pump is. A transition that finishes on the
   note's own command leaves before step 4, so the gun still owes its action.

   The remaining time after the chamber note is settle. The gun cannot fire
   during it because step 7 returns on WEAPON_BOLTING - the STATE holds the
   gun, never the clock, exactly as it does through a reload tail. */
/* MW2's shot, then its rechamber, in one clip (the Masterkey's layout): the
   pump opens at fireTime and its shell is chambered rechamberBoltTime into it. */
static const bg_weaponNote_t bgnotes_spas_fire[] = {
	{ SPAS_FIRE_TIME, WNOTE_BOLT_OPEN, 0 },		/* the shot over, the pump starts */
	{ SPAS_FIRE_TIME + SPAS_RECHAMBER_BOLT, WNOTE_BOLT_CLOSED, 0 },	/* shell chambered */
	{ 0, WNOTE_NONE, 0 }
};

// The M300 is MW2's cheytac_mp (the Intervention), from its weapon.json: the
// shot (fireTime) and the bolt (rechamberTime, closing rechamberBoltTime in) in
// one clip, as the pump's. Its reload is a magazine's, one segment
// (segmentedReload 0): reloadTime, the magazine in at reloadAddTime (reloadAmmoAdd
// 0 fills it). The magazine-out note is Peace's sound cue; its longer empty
// reload (reloadEmptyTime) is not modelled.
static const bg_weaponNote_t bgnotes_m40_fire[] = {
	{ M40_BOLT_OPEN_MS, WNOTE_BOLT_OPEN, 0 },
	{ M40_BOLT_CLOSE_MS, WNOTE_BOLT_CLOSED, 0 },
	{ 0, WNOTE_NONE, 0 }
};
static const bg_weaponNote_t bgnotes_m40_reload[] = {
	{ M40_MAG_OUT_MS, WNOTE_MAG_OUT, 0 },
	{ M40_MAG_IN_MS, WNOTE_MAG_IN, 0 }, { 0, WNOTE_NONE, 0 }
};

// The rifle's reload is MW2's m16_shotgun_mp: reloadTime 2029 with the
// magazine in at reloadAddTime 1100 (its longer empty reload, 2359, is not
// modelled; the magazine-out note is Peace's sound cue). The
// Masterkey's rows are MW2's m16_shotgun_attach_mp: fireTime 330 then
// rechamberTime 430 in one clip, with the bolt MW2's 1ms into the rechamber
// (rechamberBoltTime 0); a start of 1000 that feeds its own shell at 600
// (reloadStartAdd 1), 750 a shell after that with the shell at 550, and an end
// of 1350 with no delayed action in it.
static const bg_weaponNote_t bgnotes_m16_reload[] = {
	{ M16_MAG_OUT_MS, WNOTE_MAG_OUT, 0 },
	{ M16_MAG_IN_MS, WNOTE_MAG_IN, 0 }, { 0, WNOTE_NONE, 0 }
};
static const bg_weaponNote_t bgnotes_masterkey_fire[] = {
	{ MASTERKEY_BOLT_OPEN_MS, WNOTE_BOLT_OPEN, 0 },
	{ MASTERKEY_BOLT_CLOSE_MS, WNOTE_BOLT_CLOSED, 0 }, { 0, WNOTE_NONE, 0 }
};
static const bg_weaponNote_t bgnotes_masterkey_start[] = {
	{ MASTERKEY_RELOAD_START_ADD_MS, WNOTE_MAG_IN, 1 }, { 0, WNOTE_NONE, 0 }
};
static const bg_weaponNote_t bgnotes_masterkey_loop[] = {
	{ MASTERKEY_ROUND_IN_MS, WNOTE_MAG_IN, 1 }, { 0, WNOTE_NONE, 0 }
};

/* Length is the refire, so this and the addTime in PM_Weapon are one number.
   A zero-length entry means the weapon has no modelled fire animation and
   behaves exactly as it did before: FIRING until the lock runs out. */
static const bg_weaponAnimSeg_t bg_weaponFire[MAX_WEAPONS] = {
	/* WP_NONE            */ { 0, bgnotes_none },
	/* WP_GAUNTLET        */ { 0, bgnotes_none },
	/* WP_MACHINEGUN      */ { 0, bgnotes_none },
	/* WP_SHOTGUN         */ { SPAS_FIRE_TIME + SPAS_RECHAMBER_TIME, bgnotes_spas_fire },
	/* WP_GRENADE_LAUNCHER*/ { 0, bgnotes_none },
	/* WP_ROCKET_LAUNCHER */ { 0, bgnotes_none },
	/* WP_LIGHTNING       */ { 0, bgnotes_none },
	/* WP_RAILGUN         */ { 0, bgnotes_none },
	/* WP_PLASMAGUN       */ { 0, bgnotes_none },
	/* WP_BFG             */ { 0, bgnotes_none },
	/* WP_GRAPPLING_HOOK  */ { 0, bgnotes_none },
#ifdef MISSIONPACK
	{ 0, bgnotes_none }, { 0, bgnotes_none }, { 0, bgnotes_none },
#endif
	/* WP_KNIFE           */ { 0, bgnotes_none },
	/* WP_FRAG            */ { 0, bgnotes_none },
	/* WP_FLASH           */ { 0, bgnotes_none },
	/* WP_SEMTEX          */ { 0, bgnotes_none },
	/* WP_M40A3           */ { M40_FIRE_MS, bgnotes_m40_fire },
	/* WP_THROWING_KNIFE  */ { 0, bgnotes_none },
	/* WP_TACTICAL_INSERTION */ { 0, bgnotes_none },
	/* WP_M16             */ { 0, bgnotes_none },
	/* WP_MASTERKEY       */ { MASTERKEY_FIRE_MS, bgnotes_masterkey_fire },
	{ 0, bgnotes_none }, // WP_G19
};

int BG_WeaponFireLength( int weapon ) {
	if ( weapon < 0 || weapon >= MAX_WEAPONS ) return 0;
	return bg_weaponFire[weapon].length;
}

/* Each gun's MW2 fireType (its weapons/mp file), for the guns that stand for an
   MW2 one; the rest, Quake 3's own guns and equipment, are MW2's full auto,
   never counted or locked (MW2's offhands are never counted, and its knife is
   the gun's own melee, so the gun's type decides the knife's end). Full auto
   is not quite how the Quake 3 guns always fired: like every gun's, their shot
   is given its whole time (the crossing drops the overshoot, MW2's 578b71, in
   PM_WeaponTimeAdjust, with the fire path's zero as a backstop), so
   a held one fires every ceil(time / msec) commands where it used to average its
   time: the lightning gun's 50ms every 2 commands at 33ms, the plasma gun's
   100ms every 4. The generated guns take theirs from their weapon.json: the
   M16 rifle is m16_shotgun_mp's 3-Round Burst. */
static const int bg_weaponFireType[MAX_WEAPONS] = {
	/* WP_NONE            */ BG_FIRE_FULLAUTO,
	/* WP_GAUNTLET        */ BG_FIRE_FULLAUTO,
	/* WP_MACHINEGUN      */ BG_FIRE_FULLAUTO,		/* m4_mp: Full Auto */
	/* WP_SHOTGUN         */ BG_FIRE_SINGLESHOT,	/* spas12_mp: Single Shot */
	/* WP_GRENADE_LAUNCHER*/ BG_FIRE_FULLAUTO,
	/* WP_ROCKET_LAUNCHER */ BG_FIRE_FULLAUTO,		/* rpg_mp, at4_mp: Full Auto */
	/* WP_LIGHTNING       */ BG_FIRE_FULLAUTO,
	/* WP_RAILGUN         */ BG_FIRE_FULLAUTO,
	/* WP_PLASMAGUN       */ BG_FIRE_FULLAUTO,
	/* WP_BFG             */ BG_FIRE_FULLAUTO,
	/* WP_GRAPPLING_HOOK  */ BG_FIRE_FULLAUTO,
#ifdef MISSIONPACK
	BG_FIRE_FULLAUTO, BG_FIRE_FULLAUTO, BG_FIRE_FULLAUTO,
#endif
	/* WP_KNIFE           */ BG_FIRE_FULLAUTO,
	/* WP_FRAG            */ BG_FIRE_FULLAUTO,
	/* WP_FLASH           */ BG_FIRE_FULLAUTO,
	/* WP_SEMTEX          */ BG_FIRE_FULLAUTO,
	/* WP_M40A3           */ M40_FIRE_TYPE,			/* cheytac_mp: Single Shot */
	/* WP_THROWING_KNIFE  */ BG_FIRE_FULLAUTO,
	/* WP_TACTICAL_INSERTION */ BG_FIRE_FULLAUTO,
	/* WP_M16             */ M16_FIRE_TYPE,
	/* WP_MASTERKEY       */ MASTERKEY_FIRE_TYPE,	/* m16_shotgun_attach_mp: Single Shot */
	/* WP_G19             */ BG_FIRE_SINGLESHOT
};

int BG_WeaponFireType( int weapon ) {
	if ( weapon < 0 || weapon >= MAX_WEAPONS ) return BG_FIRE_FULLAUTO;
	return bg_weaponFireType[weapon];
}

/* PM_SlotFireType's rule for any playerState, so that what asks a gun's fire
   type outside pmove (BG_BurstFirePending, BG_TriggerNeedsRelease: the server,
   cgame, the bots) gets the same answer the lock does: a gun with a selector
   fires by its slot's committed mode. */
int BG_SlotFireType( const playerState_t *ps, int weapon ) {
	if ( BG_HasSelector( ps, weapon ) &&
	     ( ps->slotFlags[ps->stats[STAT_ACTIVE_SLOT]] & BG_GUN_AUTO ) ) {
		return BG_FIRE_FULLAUTO;
	}
	return BG_WeaponFireType( weapon );
}

/* The held-trigger lock also asks about the gun under a melee action. */
static int PM_SlotFireType( int weapon ) {
	return BG_SlotFireType( pm->ps, weapon );
}

/* MW2's ShotLimitReached (5769e0): whether this pull of the trigger has fired
   all the shots the gun's fireType allows (jump table 576a50: single shot and
   double barrel at 1, the bursts at 2, 3 and 4, full auto never). */
qboolean BG_ShotLimitReached( int fireType, int shotCount ) {
	switch ( fireType ) {
	case BG_FIRE_SINGLESHOT:
	case BG_FIRE_DOUBLEBARREL:
		return shotCount >= 1;
	case BG_FIRE_BURST2:
		return shotCount >= 2;
	case BG_FIRE_BURST3:
		return shotCount >= 3;
	case BG_FIRE_BURST4:
		return shotCount >= 4;
	default:
		return qfalse;
	}
}

/* MW2's BurstFirePending (576a70; inlined for hand 0 in PM_Weapon,
   44c444-44c49f): a burst is under way. The gun in hand has a round in its
   magazine (576a8a, 5759b0: an empty clip is never pending, so a clip run dry
   ends the burst), is not full auto (576a96), has fired at least one shot of
   this pull (576a9c-576aad) and not yet all of them (576ab3-576ac0). A pure
   function of the playerstate: it reads no weapon state and no button, so it
   is as true in a raise as in the shot. While it is, the gun fires as its
   time runs out whatever the trigger does (PM_Weapon_ShouldBeFiring,
   576d3f-576d62) and PM_Weapon runs none of its checks (44c4b3). Only a burst
   type can be: a single shot's first shot is its limit. Equipment and the
   knife are never counted (their rows are full auto). */
qboolean BG_BurstFirePending( const playerState_t *ps ) {
	int weapon = ps->weapon, fireType;

	if ( weapon <= WP_NONE || weapon >= MAX_WEAPONS || ps->ammo[weapon] <= 0 ) {
		return qfalse;
	}
	fireType = BG_SlotFireType( ps, weapon );
	if ( fireType == BG_FIRE_FULLAUTO || !ps->weaponShotCount ) {
		return qfalse;
	}
	return !BG_ShotLimitReached( fireType, ps->weaponShotCount );
}

/* A trigger worked by a program and not a finger (the game's bots): whether it
   must come up on this command for the gun to fire again. MW2's fire is a level
   test of the trigger, and what stops a held one is the lock
   (PM_WeaponTimeAdjust): once the pull's shots have all left
   (BG_ShotLimitReached on the gun in hand's fire type) a trigger still down
   fires nothing more, so one that was down on the last command is let go for
   this one, as a player lets go between pulls. One that is already up is
   pressed whatever the count says: a pull ends only on a command a state's time
   runs out with the trigger up (or with a burst gun's fresh press), and a gun
   at rest has no such command. A full-auto gun never needs it. */
qboolean BG_TriggerNeedsRelease( const playerState_t *ps, qboolean held ) {
	if ( !held || ps->weapon <= WP_NONE || ps->weapon >= MAX_WEAPONS ) {
		return qfalse;
	}
	return BG_ShotLimitReached( BG_SlotFireType( ps, ps->weapon ), ps->weaponShotCount );
}

// MW2's burst fire types, the ones its pending pull and its cooldown ask for
// (576ae9-576af1, 57896c-578974): the double barrel, limited at one shot, is
// not one of them.
static qboolean PM_BurstFireType( int weapon ) {
	int fireType = PM_SlotFireType( weapon );
	return fireType >= BG_FIRE_BURST2 && fireType <= BG_FIRE_BURST4;
}

static const bg_weaponNote_t bgnotes_g19_mag[] = {
	{ G19_MAG_IN_MS, WNOTE_MAG_IN, -1 }, { 0, WNOTE_NONE, 0 }
};
/* The SF (the G19's select-fire switch) is worked as a bolt is (owner's
   rule, the SF NAC, Peace's own: MW2 has no selector): one segment,
   WEAPON_BOLTING, whose close note is the click. Like the bolt's it carries
   no rounds (param 0): it releases the lock on its command and only queues what
   it closes, the slot's mode, which step 4 commits at the chambering's commit
   point. */
static const bg_weaponNote_t bgnotes_g19_switch[] = {
	{ G19_CLICK_MS, WNOTE_BOLT_CLOSED, 0 }, { 0, WNOTE_NONE, 0 }
};

/* Each gun's SF, played by both directions (ASEQ_SELECT_AUTO and
   ASEQ_SELECT_SEMI), laid out as bg_weaponFire: a gun with none has length 0. */
static const bg_weaponAnimSeg_t bg_weaponSelect[MAX_WEAPONS] = {
	/* WP_NONE            */ { 0, bgnotes_none },
	/* WP_GAUNTLET        */ { 0, bgnotes_none },
	/* WP_MACHINEGUN      */ { 0, bgnotes_none },
	/* WP_SHOTGUN         */ { 0, bgnotes_none },
	/* WP_GRENADE_LAUNCHER*/ { 0, bgnotes_none },
	/* WP_ROCKET_LAUNCHER */ { 0, bgnotes_none },
	/* WP_LIGHTNING       */ { 0, bgnotes_none },
	/* WP_RAILGUN         */ { 0, bgnotes_none },
	/* WP_PLASMAGUN       */ { 0, bgnotes_none },
	/* WP_BFG             */ { 0, bgnotes_none },
	/* WP_GRAPPLING_HOOK  */ { 0, bgnotes_none },
#ifdef MISSIONPACK
	{ 0, bgnotes_none }, { 0, bgnotes_none }, { 0, bgnotes_none },
#endif
	/* WP_KNIFE           */ { 0, bgnotes_none },
	/* WP_FRAG            */ { 0, bgnotes_none },
	/* WP_FLASH           */ { 0, bgnotes_none },
	/* WP_SEMTEX          */ { 0, bgnotes_none },
	/* WP_M40A3           */ { 0, bgnotes_none },
	/* WP_THROWING_KNIFE  */ { 0, bgnotes_none },
	/* WP_TACTICAL_INSERTION */ { 0, bgnotes_none },
	/* WP_M16             */ { 0, bgnotes_none },
	/* WP_MASTERKEY       */ { 0, bgnotes_none },
	{ G19_SWITCH_MS, bgnotes_g19_switch }, // WP_G19
};

/* The segment a WEAPON_BOLTING gun plays: the fire clip, whose action is the
   rest of it after the open note, or the SF. The action ends on
   its clock at this length (step 4c), which is also its crossing for the held
   trigger's lock (PM_WeaponTimeRanOut). */
int BG_ActionLength( const playerState_t *ps ) {
	if ( ps->weapon < 0 || ps->weapon >= MAX_WEAPONS ) return 0;
	if ( BG_IS_SELECT_SEQ( ps->weaponAnimSeq ) ) return bg_weaponSelect[ps->weapon].length;
	return bg_weaponFire[ps->weapon].length;
}

static const bg_weaponReload_t bg_weaponReloads[MAX_WEAPONS] = {
	/* WP_NONE            */ { { SEG_NONE, SEG_NONE, SEG_NONE } },
	/* WP_GAUNTLET        */ { { SEG_NONE, SEG_NONE, SEG_NONE } },
	/* WP_MACHINEGUN      */ { { SEG_NONE, { 1000, bgnotes_mag },       SEG_NONE } },
	/* WP_SHOTGUN         */ { { { SPAS_RELOAD_START, bgnotes_spas_start },
	                             { SPAS_RELOAD, bgnotes_spas_loop },
	                             { SPAS_RELOAD_END, bgnotes_spas_end } }, qtrue },
	/* WP_GRENADE_LAUNCHER*/ { { SEG_NONE, { 1200, bgnotes_mag_heavy }, SEG_NONE } },
	/* WP_ROCKET_LAUNCHER */ { { SEG_NONE, { 1200, bgnotes_mag_heavy }, SEG_NONE } },
	/* WP_LIGHTNING       */ { { SEG_NONE, { 800,  bgnotes_mag_fast },  SEG_NONE } },
	/* WP_RAILGUN         */ { { SEG_NONE, { 1200, bgnotes_mag_heavy }, SEG_NONE } },
	/* WP_PLASMAGUN       */ { { SEG_NONE, { 800,  bgnotes_mag_fast },  SEG_NONE } },
	/* WP_BFG             */ { { SEG_NONE, { 1500, bgnotes_mag_bfg },   SEG_NONE } },
	/* WP_GRAPPLING_HOOK  */ { { SEG_NONE, SEG_NONE, SEG_NONE } },
#ifdef MISSIONPACK
	{ { SEG_NONE, { 1200, bgnotes_mag_heavy }, SEG_NONE } },
	{ { SEG_NONE, { 1200, bgnotes_mag_heavy }, SEG_NONE } },
	{ { SEG_NONE, { 1000, bgnotes_mag }, SEG_NONE } },
#endif
	/* WP_KNIFE           */ { { SEG_NONE, SEG_NONE, SEG_NONE } },
	/* WP_FRAG            */ { { SEG_NONE, SEG_NONE, SEG_NONE } },
	/* WP_FLASH           */ { { SEG_NONE, SEG_NONE, SEG_NONE } },
	/* WP_SEMTEX          */ { { SEG_NONE, SEG_NONE, SEG_NONE } },
	/* WP_M40A3           */ { { SEG_NONE, { M40_RELOAD_LOOP_MS, bgnotes_m40_reload }, SEG_NONE } },
	/* WP_THROWING_KNIFE  */ { { SEG_NONE, SEG_NONE, SEG_NONE } },
	/* WP_TACTICAL_INSERTION */ { { SEG_NONE, SEG_NONE, SEG_NONE } },
	/* WP_M16             */ { { SEG_NONE, { M16_RELOAD_MS, bgnotes_m16_reload }, SEG_NONE } },
	/* WP_MASTERKEY       */ { { { MASTERKEY_RELOAD_START_MS, bgnotes_masterkey_start },
	                             { MASTERKEY_RELOAD_LOOP_MS, bgnotes_masterkey_loop },
	                             { MASTERKEY_RELOAD_END_MS, bgnotes_none } }, qtrue },
	{ { SEG_NONE, { G19_RELOAD_MS, bgnotes_g19_mag }, SEG_NONE } }, // WP_G19
};

// Holster / deploy lengths. Always stamped on a weapon change - never 0, so a
// switch always costs real time unless something else clears the lock first.
// (A mode change of one gun is not a holster: MW2's alt switch has its own
// times, below.)
#define WEAPON_MIN_SWAP_TIME	50

static const int bg_weaponDropTime[MAX_WEAPONS] = {
	200,	// WP_NONE
	200,	// WP_GAUNTLET
	200,	// WP_MACHINEGUN
	829,	// WP_SHOTGUN (spas12_mp dropTime; ladder uses its universal time)
	250,	// WP_GRENADE_LAUNCHER
	250,	// WP_ROCKET_LAUNCHER
	200,	// WP_LIGHTNING
	250,	// WP_RAILGUN
	200,	// WP_PLASMAGUN
	300,	// WP_BFG
	150,	// WP_GRAPPLING_HOOK
#ifdef MISSIONPACK
	250, 250, 250,
#endif
	WEAPON_MIN_SWAP_TIME,	// WP_KNIFE: unread, it puts nothing down (BG_QuickActionInPlace)
	BG_RAPID_DROP_TIME,	// WP_FRAG
	BG_RAPID_DROP_TIME,	// WP_FLASH
	BG_RAPID_DROP_TIME,	// WP_SEMTEX
	M40_DROP_MS,
	BG_RAPID_DROP_TIME,	// WP_THROWING_KNIFE
	BG_RAPID_DROP_TIME,	// WP_TACTICAL_INSERTION
	M16_DROP_MS, MASTERKEY_DROP_MS,	// MW2's m16_shotgun_mp 449, m16_shotgun_attach_mp 829
	G19_DROP_MS, // WP_G19
};

static const int bg_weaponRaiseTime[MAX_WEAPONS] = {
	250,	// WP_NONE
	250,	// WP_GAUNTLET
	250,	// WP_MACHINEGUN
	1075,	// WP_SHOTGUN (spas12_mp raiseTime; YY still cancels it)
	300,	// WP_GRENADE_LAUNCHER
	300,	// WP_ROCKET_LAUNCHER
	250,	// WP_LIGHTNING
	300,	// WP_RAILGUN
	250,	// WP_PLASMAGUN
	400,	// WP_BFG
	200,	// WP_GRAPPLING_HOOK
#ifdef MISSIONPACK
	300, 300, 300,
#endif
	BG_MELEE_DELAY,	// WP_KNIFE: MW2's meleeDelay, out on the press and ending in the hit
	// Equipment's rows are its prepare, MW2's holdFireTime (OffHandPrepare
	// 577800), which BG_WeaponRaiseTime never raises to the swap floor.
	BG_GRENADE_HOLD_FIRE_MS,	// WP_FRAG: frag_grenade_mp holdFireTime 0.6
	BG_GRENADE_HOLD_FIRE_MS,	// WP_FLASH: flash_grenade_mp holdFireTime 0.6
	BG_GRENADE_HOLD_FIRE_MS,	// WP_SEMTEX: semtex_mp holdFireTime 0.6
	M40_RAISE_MS,
	BG_THROWING_KNIFE_PULL_MS,	// WP_THROWING_KNIFE: throwingknife_mp holdFireTime 0, in hand on the press
	BG_INSERTION_IGNITE_MS,	// WP_TACTICAL_INSERTION: flare_mp's holdFireTime, the ignite
	M16_RAISE_MS, MASTERKEY_RAISE_MS,	// MW2's m16_shotgun_mp 750, m16_shotgun_attach_mp 829
	G19_RAISE_MS, // WP_G19
};

// MW2's quickDropTime and quickRaiseTime (its weapon files): the gun going
// away for a grenade (PM_Weapon_OffHandInit), and coming back after a knife or
// a grenade (MeleeEnd, OffHandEnd). Every MW2 gun quick-drops in 250; rifles,
// shotguns and launchers quick-raise in 750, pistols and the Intervention in
// 250. Equipment and the knife never quick-drop or quick-raise themselves:
// their rows are unread.
static const int bg_weaponQuickDropTime[MAX_WEAPONS] = {
	250, 250, 250, 250, 250, 250, 250, 250, 250, 250, 250,
#ifdef MISSIONPACK
	250, 250, 250,
#endif
	250, 250, 250, 250,	// WP_KNIFE, WP_FRAG, WP_FLASH, WP_SEMTEX
	M40_QUICK_DROP_MS,
	250,	// WP_THROWING_KNIFE
	250,	// WP_TACTICAL_INSERTION
	250, 250, // M16 / Masterkey (MW2's m16_shotgun_mp, m16_shotgun_attach_mp)
	250, // WP_G19
};
static const int bg_weaponQuickRaiseTime[MAX_WEAPONS] = {
	250,	// WP_NONE
	250,	// WP_GAUNTLET
	750,	// WP_MACHINEGUN (MW2's M4)
	750,	// WP_SHOTGUN (MW2's SPAS-12)
	750,	// WP_GRENADE_LAUNCHER
	750,	// WP_ROCKET_LAUNCHER (MW2's RPG and AT4)
	750,	// WP_LIGHTNING
	750,	// WP_RAILGUN
	750,	// WP_PLASMAGUN
	750,	// WP_BFG
	250,	// WP_GRAPPLING_HOOK
#ifdef MISSIONPACK
	750, 750, 750,
#endif
	250, 250, 250, 250,	// WP_KNIFE, WP_FRAG, WP_FLASH, WP_SEMTEX
	M40_QUICK_RAISE_MS,	// MW2's Intervention
	250,	// WP_THROWING_KNIFE
	250,	// WP_TACTICAL_INSERTION
	750, 750, // M16 / Masterkey (MW2's m16_shotgun_mp, m16_shotgun_attach_mp)
	G19_QUICK_RAISE_MS, // WP_G19
};

// MW2's altDropTime and altRaiseTime (its weapon files): one gun changing firing
// mode. altDropTime is 0 in every MW2 multiplayer weapon file, so the mode
// changes on the command the change begins and only the raise takes time (730
// both ways for a rifle and its Masterkey). A gun with no other mode never
// reads its row.
static const int bg_weaponAltDropTime[MAX_WEAPONS] = {
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
#ifdef MISSIONPACK
	0, 0, 0,
#endif
	0, 0, 0, 0,	// WP_KNIFE, WP_FRAG, WP_FLASH, WP_SEMTEX
	0,	// WP_M40A3
	0,	// WP_THROWING_KNIFE
	0,	// WP_TACTICAL_INSERTION
	M16_ALT_DROP_MS, MASTERKEY_ALT_DROP_MS,
};
static const int bg_weaponAltRaiseTime[MAX_WEAPONS] = {
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
#ifdef MISSIONPACK
	0, 0, 0,
#endif
	0, 0, 0, 0,	// WP_KNIFE, WP_FRAG, WP_FLASH, WP_SEMTEX
	0,	// WP_M40A3
	0,	// WP_THROWING_KNIFE
	0,	// WP_TACTICAL_INSERTION
	M16_ALT_RAISE_MS, MASTERKEY_ALT_RAISE_MS,
};

int BG_WeaponMagSize( int weapon ) {
	if ( weapon < 0 || weapon >= MAX_WEAPONS ) return 0;
	return bg_weaponMagSize[weapon];
}

const bg_weaponReload_t *BG_WeaponReload( int weapon ) {
	if ( weapon < 0 || weapon >= MAX_WEAPONS ) return &bg_weaponReloads[0];
	return &bg_weaponReloads[weapon];
}

int BG_WeaponReloadSegLength( int weapon, int seq ) {
	if ( seq < 0 || seq >= RSEQ_COUNT ) return 0;
	return BG_WeaponReload( weapon )->seg[seq].length;
}

int BG_ReloadSegmentTime( const playerState_t *ps, int seq ) {
	return BG_ReloadTime(ps, BG_WeaponReloadSegLength(ps->weapon, seq));
}

// Nominal single-pass length. Only a rough number for HUD/feel code - the real
// duration of a shell-at-a-time reload depends on how many rounds go in.
int BG_WeaponReloadTime( int weapon ) {
	const bg_weaponReload_t *rl = BG_WeaponReload( weapon );
	return rl->seg[RSEQ_START].length
	     + rl->seg[RSEQ_LOOP].length
	     + rl->seg[RSEQ_END].length;
}

// Sprint transitions. Same shape as drop/raise: a real per-weapon time that is
// always stamped, never zero. The instant version is not authored anywhere - it
// only happens when something else clears the lock in the same command.
// The SPAS's are spas12_mp's sprintInTime and sprintOutTime (300, 300); the
// generated guns' come from their weapon.json.
static const int bg_weaponSprintInTime[MAX_WEAPONS] = {
	150, 150, 200, 300, 250, 250, 200, 250, 200, 300, 120,
#ifdef MISSIONPACK
	250, 250, 250,
#endif
	150, 150, 150, 150, M40_SPRINT_IN_MS, 150, 150,
	M16_SPRINT_IN_MS, MASTERKEY_SPRINT_IN_MS,
	G19_SPRINT_IN_MS, // WP_G19
};
static const int bg_weaponSprintOutTime[MAX_WEAPONS] = {
	180, 180, 250, 300, 300, 300, 250, 300, 250, 350, 150,
#ifdef MISSIONPACK
	300, 300, 300,
#endif
	180, 180, 180, 180, M40_SPRINT_OUT_MS, 180, 180,
	M16_SPRINT_OUT_MS, MASTERKEY_SPRINT_OUT_MS,
	G19_SPRINT_OUT_MS, // WP_G19
};

int BG_WeaponSprintInTime( int weapon ) {
	int t;
	if ( weapon < 0 || weapon >= MAX_WEAPONS ) return WEAPON_MIN_SWAP_TIME;
	t = bg_weaponSprintInTime[weapon];
	return ( t < WEAPON_MIN_SWAP_TIME ) ? WEAPON_MIN_SWAP_TIME : t;
}

int BG_WeaponSprintOutTime( int weapon ) {
	int t;
	if ( weapon < 0 || weapon >= MAX_WEAPONS ) return WEAPON_MIN_SWAP_TIME;
	t = bg_weaponSprintOutTime[weapon];
	return ( t < WEAPON_MIN_SWAP_TIME ) ? WEAPON_MIN_SWAP_TIME : t;
}

int BG_WeaponDropTime( int weapon ) {
	int t;
	if ( weapon < 0 || weapon >= MAX_WEAPONS ) return WEAPON_MIN_SWAP_TIME;
	t = bg_weaponDropTime[weapon];
	return ( t < WEAPON_MIN_SWAP_TIME ) ? WEAPON_MIN_SWAP_TIME : t;
}

/*
==============
BG_HolsterTime

How long the gun in hand takes to go down on the holster this player is doing.
ONE rule, read by pmove when it stamps the holster and by cgame when it fits the
drop clip, so the picture can never disagree with the timer.

  ladder grab - the universal BG_LADDER_DROP_TIME
  equipment   - the gun (or the knife it cuts) going away for a grenade not
                yet thrown: the gun's quickDropTime, as MW2's OffHandInit;
                from an empty hand (or a knife drawn out of one) its
                weapon-0 branch, BG_EMPTY_HAND_OFFHAND_TIME
  recovery    - thrown equipment going away: the universal BG_RAPID_DROP_TIME
  mode change - the gun's own BG_WeaponAltDropTime (MW2's DROPPING_ALT)
  otherwise   - the weapon's own BG_WeaponDropTime

The knife has no line here: nothing is put down for it or after it (MW2's
MeleeInit and MeleeEnd write over the gun's state, BG_QuickActionInPlace).
Every holster's answer is a real, nonzero time, so the NAC is untouched. A mode
change is no holster: its time is MW2's altDropTime, which its data makes 0.
==============
*/
int BG_HolsterTime( const playerState_t *ps ) {
	int action = ps->weaponAction & WA_TYPE_MASK;
	if ( ps->stats[STAT_LADDER] & LADDER_HOLSTER ) {
		return BG_LADDER_DROP_TIME;
	}
	if ( ( action == WA_LETHAL || action == WA_TACTICAL ) && !( ps->weaponAction & WA_FIRED ) ) {
		int quick = BG_WeaponQuickDropTime( BG_ActiveSlotWeapon( ps ) );
		// An empty hand, or the knife drawn out of one (the action out of it
		// keeps WA_LEFT_EMPTY): MW2's OffHandInit with weapon 0 (578e70-578ed3).
		if ( ps->weapon == WP_NONE || ( ps->weaponAction & WA_LEFT_EMPTY ) ) {
			return BG_EMPTY_HAND_OFFHAND_TIME;
		}
		// MW2's OffHandInit keeps a drop already running: while more of the
		// gun's own holster is left than a quick drop, that is the drop.
		if ( ps->weaponstate == WEAPON_DROPPING && !BG_IsActionWeapon( ps->weapon ) &&
		     ps->weaponTime > quick ) {
			return BG_WeaponDropTime( ps->weapon );
		}
		return quick;
	}
	if ( BG_IsActionWeapon(ps->weapon) ) {
		return BG_RAPID_DROP_TIME;
	}
	if ( ps->weaponDraw == WDRAW_ALT ) {
		return BG_WeaponAltDropTime( ps->weapon );
	}
	return BG_WeaponDropTime( ps->weapon );
}

/*
==============
BG_LadderHolsterDown

The ladder's drop has run its time and only the held trigger's lock keeps
it a drop (PM_WeaponTimeAdjust re-arms weaponTime 1 on every command, for as
long as the trigger stays down): the ladder's own holster, or a gun's drop it
found running and left its time (PM_LadderKeepsDrop), which reads the same
with the ladder held. MW2 starts its quick-drop animation once,
when the drop begins (PM_BeginWeaponChange, 576149), and a finished one-shot
holds its last frame (WeaponRunXModelAnims, 59b5e0), so the gun went down in
the drop's time and stays down, stowed, however long the state hangs. Picture
only: cgame draws it as it draws WEAPON_LADDER, the look a ladder has with the
trigger let go. Pmove never reads it: the state is still the drop, the gun
still in hand.

A holster still running passes through weaponTime 1 by itself whenever a step
lands on it (100 - 9 * 11, 100 - 3 * 33), so the time alone does not say it has
hung. The lock does: the trigger down on the last command, no pending pull
(PWF_PENDING_PULL keeps the lock off, 5789dd), the pull's shots all fired by
the gun's fire type as its slot's mode gives it (BG_SlotFireType) and a round
in the clip (PM_WeaponTimeAdjust's conditions, as far as the playerState
carries them; the command's gun is not in it). With the trigger still down on
the next command no new pull can latch before the lock asks (the press needs
it up on this one), so with those the next command keeps it; without them it is
a holster in its last millisecond, still drawn.
==============
*/
qboolean BG_LadderHolsterDown( const playerState_t *ps ) {
	int gun = ps->weapon;
	if ( !( ps->stats[STAT_LADDER] & ( LADDER_HOLSTER | LADDER_ATTACHED ) ) || ps->weaponstate != WEAPON_DROPPING ||
	     ( ps->weaponAction & WA_TYPE_MASK ) || ps->weaponTime > 1 || gun <= WP_NONE || gun >= MAX_WEAPONS ) {
		return qfalse;
	}
	// the lock's own terms (PM_WeaponTimeAdjust): the trigger, the pending
	// pull, the shot limit by the slot's committed mode and the clip
	return ( ps->weaponAction & WA_ATTACK_HELD ) && !( ps->weapFlags & PWF_PENDING_PULL ) &&
		BG_ShotLimitReached( BG_SlotFireType( ps, gun ), ps->weaponShotCount ) && ps->ammo[gun] > 0;
}

// MW2's alt switch times. They are its data and are never raised to the swap
// floor: a mode change puts no gun down.
int BG_WeaponAltDropTime( int weapon ) {
	if ( weapon < 0 || weapon >= MAX_WEAPONS ) return 0;
	return bg_weaponAltDropTime[weapon];
}

int BG_WeaponAltRaiseTime( int weapon ) {
	if ( weapon < 0 || weapon >= MAX_WEAPONS ) return 0;
	return bg_weaponAltRaiseTime[weapon];
}

int BG_WeaponRaiseTime( int weapon ) {
	int t;
	if ( weapon < 0 || weapon >= MAX_WEAPONS ) return WEAPON_MIN_SWAP_TIME;
	t = bg_weaponRaiseTime[weapon];
	// An offhand's prepare is no deploy but its holdFireTime, which may be 0:
	// the throwing knife is in HOLD on the command it is pressed (MW2's
	// OffHandInit, Prepare and Hold in one command). Nothing is put down for it.
	if ( BG_OffhandHeldToThrow( weapon ) ) return t;
	return ( t < WEAPON_MIN_SWAP_TIME ) ? WEAPON_MIN_SWAP_TIME : t;
}

int BG_WeaponQuickDropTime( int weapon ) {
	int t;
	if ( weapon < 0 || weapon >= MAX_WEAPONS ) return WEAPON_MIN_SWAP_TIME;
	t = bg_weaponQuickDropTime[weapon];
	return ( t < WEAPON_MIN_SWAP_TIME ) ? WEAPON_MIN_SWAP_TIME : t;
}

int BG_WeaponQuickRaiseTime( int weapon ) {
	int t;
	if ( weapon < 0 || weapon >= MAX_WEAPONS ) return WEAPON_MIN_SWAP_TIME;
	t = bg_weaponQuickRaiseTime[weapon];
	return ( t < WEAPON_MIN_SWAP_TIME ) ? WEAPON_MIN_SWAP_TIME : t;
}

int BG_ActiveSlotWeapon( const playerState_t *ps ) {
	int slot = ps->stats[STAT_ACTIVE_SLOT] == SLOT_SECONDARY ? SLOT_SECONDARY : SLOT_PRIMARY;
	int weapon = ps->stats[STAT_SLOT_PRIMARY + slot], alternate = BG_AlternateWeapon(weapon);
	return alternate && (ps->slotFlags[slot] & BG_GUN_ALTERNATE) ? alternate : weapon;
}

int BG_RequestedSlot(const playerState_t *ps, int selection) {
	int slot, active = ps->stats[STAT_ACTIVE_SLOT] == SLOT_SECONDARY ? SLOT_SECONDARY : SLOT_PRIMARY;
	if (BG_IS_SLOT_COMMAND(selection))
		return (selection - BG_SLOT_COMMAND) % SLOT_COUNT;
	selection = BG_BaseWeapon(selection);
	if (selection == ps->stats[STAT_SLOT_PRIMARY + active]) return active;
	for (slot = 0; slot < SLOT_COUNT; slot++)
		if (selection == ps->stats[STAT_SLOT_PRIMARY + slot]) return slot;
	return active;
}

int BG_RequestedWeapon(const playerState_t *ps, int selection) {
	int slot = BG_RequestedSlot(ps, selection);
	int weapon = ps->stats[STAT_SLOT_PRIMARY + slot], alternate = BG_AlternateWeapon(weapon);
	if (!BG_SlotCommandCurrent(ps, selection)) return WP_NONE;
	if (BG_IS_SLOT_COMMAND(selection))
		return alternate && ((selection - BG_SLOT_COMMAND) & BG_SLOT_ALTERNATE) ? alternate : weapon;
	return alternate && selection == alternate ? alternate : weapon;
}

// Equipment out or on its way out: MW2's offhand states 0x10-0x14, from the gun
// going down for it to the throw. The gun's quick raise after it (0x15) is not.
qboolean BG_OffhandOut(const playerState_t *ps) {
	int action = ps->weaponAction & WA_TYPE_MASK;
	return (action == WA_LETHAL || action == WA_TACTICAL) &&
		(BG_IsActionWeapon(ps->weapon) || !(ps->weaponAction & WA_FIRED));
}

// MW2's firstRaiseTime, for a gun that has taken it (keyed by weapon): the M16
// rifle's, m16_shotgun_mp's, and the M300's, cheytac_mp's, from their
// weapon.json, and the SPAS's, spas12_mp's.
static const struct {
	int weapon;
	int time;
} bg_weaponFirstRaise[] = {
	{ WP_M16, M16_FIRST_RAISE_MS },
	{ WP_SHOTGUN, SPAS_FIRST_RAISE },
	{ WP_M40A3, M40_FIRST_RAISE_MS }
};

int BG_WeaponFirstRaiseTime(int weapon) {
	int row;

	for ( row = 0; row < ARRAY_LEN( bg_weaponFirstRaise ); row++ ) {
		if ( bg_weaponFirstRaise[row].weapon == weapon ) {
			return bg_weaponFirstRaise[row].time;
		}
	}
	// First deployment has room for the weapon's authored action/check cycle.
	// A gun without that cycle simply uses its ordinary draw.
	return BG_WeaponRaiseTime(weapon) + BG_WeaponFireLength(weapon);
}

/*
==============
BG_MeleeDelay, BG_MeleeTime

MW2's MeleeInit (0x5774E0) gives the knife one of two pairs of times: a
charge's meleeChargeDelay and meleeChargeTime when it is charging further than
player_meleeRange (0x577503-0x577519, 0x577528-0x57753C), else meleeDelay and
meleeTime (0x577581-0x577599). The kind is the knife's weaponDraw
(WDRAW_MELEE_CHARGE, MW2's weapAnim 9), written as it is drawn
(BG_BeginWeaponDraw) and kept to its end. ONE rule: pmove's draw and fire
times, and cgame's clip fits, read it.
==============
*/
int BG_MeleeDelay( const playerState_t *ps ) {
	return ps->weaponDraw == WDRAW_MELEE_CHARGE ? BG_MELEE_CHARGE_DELAY : BG_MELEE_DELAY;
}

int BG_MeleeTime( const playerState_t *ps ) {
	return ps->weaponDraw == WDRAW_MELEE_CHARGE ? BG_MELEE_CHARGE_TIME : BG_MELEE_TIME;
}

/*
==============
BG_MeleeCharging

MW2's PMF_MELEE_CHARGE. Every write of that flag writes meleeChargeDist with
it (PM_SetMeleeCharge 0x470F0E/0x470F31, PM_MeleeChargeStart 0x572752-0x572757
and 0x5727DE, PM_MeleeChargeMove 0x57295A), and it is set only with a
distance that is not 0, so it is on exactly when the distance is: Peace keeps
no flag (pm_flags is full).
==============
*/
qboolean BG_MeleeCharging( const playerState_t *ps ) {
	return ps->meleeChargeDist != 0;
}

/*
==============
BG_WeaponDrawTime

How long the gun coming up takes: ONE rule, read by pmove when it stamps the
draw and by cgame when it fits the raise clip. A first deployment has its
authored cycle; the gun coming back after a knife or a grenade - a Semtex
cancel's return included, which latches as fired - is MW2's quick raise
(MeleeEnd, OffHandEnd);
anything else is the gun's own raise. The raise that ends a mode change is
MW2's RAISING_ALTSWITCH: the gun's altRaiseTime, before any other kind
(MW2's FinishWeaponChange, 5765a8).
==============
*/
int BG_WeaponDrawTime(const playerState_t *ps) {
	if ( ps->weaponDraw == WDRAW_MELEE_CHARGE ) return BG_MeleeDelay( ps );
	if ( ps->weaponDraw == WDRAW_ALT ) return BG_WeaponAltRaiseTime( ps->weapon );
	if ( ps->weaponDraw == WDRAW_FIRST ) return BG_WeaponFirstRaiseTime( ps->weapon );
	if ( ( ps->weaponAction & WA_TYPE_MASK ) && ( ps->weaponAction & WA_FIRED ) &&
	     !BG_IsActionWeapon( ps->weapon ) ) {
		return BG_WeaponQuickRaiseTime( ps->weapon );
	}
	return BG_WeaponRaiseTime( ps->weapon );
}

void BG_GetSlot(const playerState_t *ps, int slot, bg_weaponInstance_t *gun) {
	int active = ps->stats[STAT_ACTIVE_SLOT] == SLOT_SECONDARY ? SLOT_SECONDARY : SLOT_PRIMARY;
	int alternate;
	memset(gun, 0, sizeof(*gun));
	if (slot < 0 || slot >= SLOT_COUNT) return;
	gun->weapon = ps->stats[STAT_SLOT_PRIMARY + slot];
	gun->attachments = ps->slotAttachments[slot];
	gun->flags = ps->slotFlags[slot] & ~BG_GUN_GENERATION;
	gun->ammo = ps->slotAmmo[slot];
	gun->reserve = ps->slotReserve[slot];
	gun->altAmmo = ps->slotAltAmmo[slot];
	gun->altReserve = ps->slotAltReserve[slot];
	if (gun->weapon <= WP_NONE || gun->weapon >= WP_NUM_WEAPONS) return;
	// Unique base IDs use the existing note engine's working registers. Only
	// a stowed duplicate needs its private cache until it becomes active.
	if (slot == active || gun->weapon != ps->stats[STAT_SLOT_PRIMARY + active]) {
		gun->ammo = ps->ammo[gun->weapon];
		gun->reserve = ps->ammoReserve[gun->weapon];
		gun->flags &= ~BG_GUN_UNCHAMBERED;
		if (ps->stats[STAT_UNCHAMBERED] & (1 << gun->weapon)) gun->flags |= BG_GUN_UNCHAMBERED;
		alternate = BG_AlternateWeapon(gun->weapon);
		if (alternate) {
			gun->altAmmo = ps->ammo[alternate];
			gun->altReserve = ps->ammoReserve[alternate];
			gun->flags &= ~BG_GUN_ALT_UNCHAMBERED;
			if (ps->stats[STAT_UNCHAMBERED] & (1 << alternate)) gun->flags |= BG_GUN_ALT_UNCHAMBERED;
		}
	}
}

static void BG_StoreSlots(playerState_t *ps) {
	int slot;
	bg_weaponInstance_t gun;
	for (slot = 0; slot < SLOT_COUNT; slot++) {
		BG_GetSlot(ps, slot, &gun);
		ps->slotAmmo[slot] = gun.ammo;
		ps->slotReserve[slot] = gun.reserve;
		ps->slotAltAmmo[slot] = gun.altAmmo;
		ps->slotAltReserve[slot] = gun.altReserve;
		ps->slotFlags[slot] = (ps->slotFlags[slot] & BG_GUN_GENERATION) | gun.flags;
	}
}

static void BG_LoadSlots(playerState_t *ps) {
	int i, slot, weapon, alternate, active = ps->stats[STAT_ACTIVE_SLOT];
	// Load the held slot last when two instances share a base ID.
	for (i = 1; i >= 0; i--) {
		slot = (active + i) % SLOT_COUNT;
		weapon = ps->stats[STAT_SLOT_PRIMARY + slot];
		if (weapon <= WP_NONE || weapon >= WP_NUM_WEAPONS) continue;
		ps->ammo[weapon] = ps->slotAmmo[slot];
		ps->ammoReserve[weapon] = ps->slotReserve[slot];
		ps->stats[STAT_UNCHAMBERED] &= ~(1 << weapon);
		if (ps->slotFlags[slot] & BG_GUN_UNCHAMBERED) ps->stats[STAT_UNCHAMBERED] |= 1 << weapon;
		alternate = BG_AlternateWeapon(weapon);
		if (alternate) {
			ps->ammo[alternate] = ps->slotAltAmmo[slot];
			ps->ammoReserve[alternate] = ps->slotAltReserve[slot];
			ps->stats[STAT_UNCHAMBERED] &= ~(1 << alternate);
			if (ps->slotFlags[slot] & BG_GUN_ALT_UNCHAMBERED) ps->stats[STAT_UNCHAMBERED] |= 1 << alternate;
		}
	}
}

void BG_PutSlot(playerState_t *ps, int slot, const bg_weaponInstance_t *gun) {
	int alternate = BG_AlternateWeapon(gun->weapon);
	if (slot < 0 || slot >= SLOT_COUNT || gun->weapon <= WP_NONE ||
		gun->weapon >= WP_NUM_WEAPONS || BG_IsActionWeapon(gun->weapon) ||
		BG_BaseWeapon(gun->weapon) != gun->weapon) return;
	BG_StoreSlots(ps);
	ps->stats[STAT_SLOT_PRIMARY + slot] = gun->weapon;
	ps->slotAttachments[slot] = gun->attachments & BG_WeaponAttachmentMask(gun->weapon);
	ps->slotAmmo[slot] = MAX(0, MIN(gun->ammo, BG_WeaponMagSize(gun->weapon)));
	ps->slotReserve[slot] = MAX(0, MIN(gun->reserve, BG_WeaponMaxReserve(gun->weapon)));
	ps->slotAltAmmo[slot] = alternate ? MAX(0, MIN(gun->altAmmo, BG_WeaponMagSize(alternate))) : 0;
	ps->slotAltReserve[slot] = alternate ? MAX(0, MIN(gun->altReserve, BG_WeaponMaxReserve(alternate))) : 0;
	ps->slotFlags[slot] = (ps->slotFlags[slot] & BG_GUN_GENERATION) |
		(gun->flags & (BG_GUN_FIRST_DRAW | BG_GUN_UNCHAMBERED |
			(ps->slotAttachments[slot] & BG_ATTACHMENT_SWITCH ? BG_GUN_AUTO : 0) |
			(alternate ? BG_GUN_ALTERNATE | BG_GUN_ALT_UNCHAMBERED : 0)));
	BG_LoadSlots(ps);
	BG_RebuildWeaponMask(ps);
}

void BG_SelectSlot(playerState_t *ps, int slot) {
	if (slot < 0 || slot >= SLOT_COUNT) return;
	BG_StoreSlots(ps);
	ps->stats[STAT_ACTIVE_SLOT] = slot;
	BG_LoadSlots(ps);
}

void BG_BeginWeaponDraw(playerState_t *ps) {
	int slot = ps->stats[STAT_ACTIVE_SLOT];
	ps->weaponDraw = ( !BG_IsActionWeapon(ps->weapon) &&
		(ps->slotFlags[slot] & BG_GUN_FIRST_DRAW) != 0 ) ? WDRAW_FIRST : WDRAW_NORMAL;
	// Deployment is consumed when it STARTS, not when its animation ends.
	// Holster/YY/sprint may interrupt it without replaying it on every return.
	if (ps->weaponDraw) ps->slotFlags[slot] &= ~BG_GUN_FIRST_DRAW;
	// MW2's MeleeInit: the knife charging further than player_meleeRange is
	// the charge's knife (0x577503-0x577519), with its own times
	// (BG_MeleeDelay). Nearer, it is the plain knife, which still lunges
	// (PM_SetMeleeCharge kept the distance, 0x577581: MeleeInit clears nothing).
	if ( BG_QuickActionInPlace( ps->weapon ) && ps->meleeChargeDist > BG_MELEE_RANGE ) {
		ps->weaponDraw = WDRAW_MELEE_CHARGE;
	}
	ps->weaponstate = WEAPON_RAISING;
	ps->weaponTime = BG_WeaponDrawTime(ps);
	ps->weaponAnimTime = -1;
	ps->pm_flags &= ~PMF_PENDING_MAG;
	BG_StartTorsoAnim(ps, TORSO_RAISE);
}

qboolean BG_WeaponItem(const entityState_t *item, bg_weaponInstance_t *gun) {
	gitem_t *def;
	int alternate;
	memset(gun, 0, sizeof(*gun));
	if (!item || item->eType != ET_ITEM || (item->eFlags & EF_NODRAW) ||
		item->modelindex < 1 || item->modelindex >= bg_numItems) return qfalse;
	def = &bg_itemlist[item->modelindex];
	if (def->giType != IT_WEAPON || BG_IsActionWeapon(def->giTag) ||
		BG_WeaponMagSize(def->giTag) <= 0 || BG_BaseWeapon(def->giTag) != def->giTag) return qfalse;
	gun->weapon = def->giTag;
	alternate = BG_AlternateWeapon(gun->weapon);
	gun->attachments = item->generic1 & BG_WeaponAttachmentMask(gun->weapon);
	gun->flags = BG_GUN_FIRST_DRAW;
	if (item->modelindex2) {
		gun->ammo = item->time2 & 65535;
		gun->reserve = (unsigned int)item->time2 >> 16;
		gun->flags |= item->otherEntityNum2 & BG_GUN_UNCHAMBERED;
		if (gun->attachments & BG_ATTACHMENT_SWITCH) gun->flags |= item->otherEntityNum2 & BG_GUN_AUTO;
		if (alternate) {
			gun->altAmmo = item->weaponAltAmmo;
			gun->altReserve = item->weaponAltReserve;
			gun->flags |= item->otherEntityNum2 & (BG_GUN_ALTERNATE | BG_GUN_ALT_UNCHAMBERED);
		}
	} else {
		gun->ammo = BG_WeaponMagSize(gun->weapon);
		gun->reserve = BG_WeaponStartReserve(gun->weapon);
		gun->altAmmo = BG_WeaponMagSize(alternate);
		gun->altReserve = BG_WeaponStartReserve(alternate);
	}
	return qtrue;
}

int BG_MatchingWeaponSlot(const playerState_t *ps, const bg_weaponInstance_t *gun) {
	int slot;
	for (slot = 0; slot < SLOT_COUNT; slot++)
		if (ps->stats[STAT_SLOT_PRIMARY + slot] == gun->weapon &&
			ps->slotAttachments[slot] == gun->attachments) return slot;
	return -1;
}

float BG_WeaponPickupDistance(const playerState_t *ps, const entityState_t *item, int time) {
	bg_weaponInstance_t gun;
	vec3_t origin, delta;
	float distance;
	if (ps->stats[STAT_HEALTH] <= 0 || ps->pm_type != PM_NORMAL ||
		!BG_WeaponItem(item, &gun) || BG_MatchingWeaponSlot(ps, &gun) >= 0) return -1;
	if (item->modelindex2 && item->clientNum == ps->clientNum && time < item->time + BG_PICKUP_OWNER_DELAY) return -1;
	// MW2's player_useRadius, from the eye to the item's centre
	BG_EvaluateTrajectory(&item->pos, time, origin);
	VectorSubtract(origin, ps->origin, delta);
	delta[2] -= ps->viewheight;
	distance = VectorLengthSquared(delta);
	return distance <= BG_PICKUP_RANGE * BG_PICKUP_RANGE ? distance : -1;
}

// How long a use held with these buttons must last, from the press: IW4x's
// should_use asks gpad_use_hold_time of any hold with use/reload down, and
// MW2's own g_useholdtime of the rest.
int BG_UseHoldTime(int buttons) {
	return (buttons & (BUTTON_USE_RELOAD | BUTTON_RELOAD)) ? BG_USE_RELOAD_HOLD_TIME : BG_USE_HOLD_TIME;
}

qboolean BG_UpdateWeaponPickup(playerState_t *ps, const usercmd_t *cmd,
	const entityState_t *item, int msec) {
	int target = item ? item->number : ENTITYNUM_NONE;
	int serial = item ? item->time : 0;
	// +activate, use/reload and reload all hold to collect (+activate and
	// use/reload reach MW2's use code; reload is the owner's), for MW2's use
	// hold (BG_UseHoldTime), counted from the press: the command that starts
	// the hold adds nothing, as MW2 stamps useHoldTime on the press. Only
	// reload is a reload press here: a use/reload tap is answered by the server
	// (BG_UpdateActivate), so its hold is marked 3 and its early release
	// reloads nothing in pmove.
	qboolean held = (cmd->buttons & (BUTTON_RELOAD | BUTTON_USE_RELOAD | BUTTON_USE)) != 0;
	qboolean reload = (cmd->buttons & BUTTON_RELOAD) != 0;
	if (!held) {
		reload = ps->pickupHeld == 1 && ps->pickupTime < BG_UseHoldTime(BUTTON_RELOAD);
		ps->pickupHeld = 0;
		ps->pickupTime = 0;
	} else if (ps->pickupHeld == 2) {
		reload = qfalse; // a completed hold cannot collect again until release
	} else if (item) {
		if (!ps->pickupHeld || ps->pickupTarget != target || ps->pickupSerial != serial) {
			ps->pickupSlot = ps->stats[STAT_ACTIVE_SLOT];
			ps->pickupTime = 0;
		} else {
			ps->pickupTime = MIN(BG_UseHoldTime(cmd->buttons), ps->pickupTime + msec);
		}
		ps->pickupHeld = reload ? 1 : 3;
		reload = qfalse;
	} else if (ps->pickupHeld) {
		ps->pickupTime = 0;
		reload = qfalse;
	}
	ps->pickupTarget = target;
	ps->pickupSerial = serial;
	return reload;
}

// The knife or equipment a quick action uses.
int BG_QuickActionWeapon( const playerState_t *ps, int action ) {
	switch ( action & WA_TYPE_MASK ) {
	case WA_MELEE: return WP_KNIFE;
	case WA_LETHAL: return BG_LethalWeapon( ps );
	case WA_TACTICAL: return WP_FLASH;
	default: return WP_NONE;
	}
}

int BG_LethalWeapon( const playerState_t *ps ) {
	// Keep the action's identity through its last throw and inventory rebuilds.
	if (ps->weapon == WP_SEMTEX || ps->ammo[WP_SEMTEX] > 0 ||
		(ps->stats[STAT_WEAPONS] & (1 << WP_SEMTEX))) return WP_SEMTEX;
	if (ps->weapon == WP_THROWING_KNIFE || ps->ammo[WP_THROWING_KNIFE] > 0 ||
		(ps->stats[STAT_WEAPONS] & (1 << WP_THROWING_KNIFE))) return WP_THROWING_KNIFE;
	if (ps->weapon == WP_TACTICAL_INSERTION || ps->ammo[WP_TACTICAL_INSERTION] > 0 ||
		(ps->stats[STAT_WEAPONS] & (1 << WP_TACTICAL_INSERTION))) return WP_TACTICAL_INSERTION;
	return WP_FRAG;
}

// Maximum reserve ammo the player can carry per weapon (mags not including the one loaded).
// The M16 rifle's is MW2's maxAmmo (m16_shotgun_mp, 180); it is given with less (BG_WeaponStartReserve).
static const int bg_weaponMaxReserve[MAX_WEAPONS] = {
	0,		// WP_NONE
	0,		// WP_GAUNTLET
	120,	// WP_MACHINEGUN     (30 * 4)
	40,		// WP_SHOTGUN        (8 * 5)
	18,		// WP_GRENADE_LAUNCHER (6 * 3)
	18,		// WP_ROCKET_LAUNCHER  (6 * 3)
	300,	// WP_LIGHTNING      (100 * 3)
	40,		// WP_RAILGUN        (10 * 4)
	120,	// WP_PLASMAGUN      (30 * 4)
	3,		// WP_BFG            (1 * 3)
	0,		// WP_GRAPPLING_HOOK
#ifdef MISSIONPACK
	30, 15, 300,
#endif
	0,		// WP_KNIFE
	0,		// WP_FRAG           (count lives in STAT_LETHAL_COUNT)
	0,		// WP_FLASH          (count lives in STAT_TACTICAL_COUNT)
	0,      // WP_SEMTEX
	M40_RESERVE,
	0,		// WP_THROWING_KNIFE
	0,		// WP_TACTICAL_INSERTION
	M16_RESERVE, MASTERKEY_RESERVE,
	G19_RESERVE, // WP_G19
};

int BG_WeaponMaxReserve( int weapon ) {
	if ( weapon < 0 || weapon >= MAX_WEAPONS ) return 0;
	return bg_weaponMaxReserve[weapon];
}

/*
===============
BG_WeaponStartReserve

The reserve a gun is given with: at spawn, and by a map's gun that carries no
ammunition of its own. MW2 gives a weapon its startAmmo, which fills the
magazine first (its give tops the player up to iStartAmmo, 5d8bd0-5d8e2a, and
Add_Ammo 4e1480 fills the clip out of it), so the reserve starts at startAmmo
less a magazine, below maxAmmo, the most it can hold (BG_WeaponMaxReserve,
which a scavenged gun's rounds fill it to). Only a gun that has taken MW2's
ammunition has a row, keyed by weapon: the M16 rifle, m16_shotgun_mp's 90 of
180, from its weapon.json. Every other gun starts with its whole reserve:
Peace's placeholder counts.
===============
*/
static const struct {
	int weapon;
	int startAmmo;
} bg_weaponStartAmmo[] = {
	{ WP_M16, M16_START_AMMO }	// m16_shotgun_mp
};

int BG_WeaponStartReserve( int weapon ) {
	int row, reserve, max = BG_WeaponMaxReserve( weapon );

	for ( row = 0; row < ARRAY_LEN( bg_weaponStartAmmo ); row++ ) {
		if ( bg_weaponStartAmmo[row].weapon == weapon ) {
			reserve = bg_weaponStartAmmo[row].startAmmo - BG_WeaponMagSize( weapon );
			return reserve < 0 ? 0 : reserve > max ? max : reserve;
		}
	}
	return max;
}

/*
===============
BG_BulletDamage

MW2's Bullet_GetDamage (5d5220) on the gun's weapon data (damage, minDamage,
maxDamageRange, minDamageRange): the gun's damage out to maxDamageRange from
where the bullet started (5d5262-5d5271), its minDamage from minDamageRange on
(5d5289-5d5296), and in between the line from one to the other, truncated to
a whole number (5d5298-5d52d4). Only a gun that has taken its MW2 damage has a
row, keyed by weapon, never positional: the M16 rifle, m16_shotgun_mp's 40
falling to 30 between 1500 and 2000 units, from its weapon.json. Every other
gun deals what its caller passes, at any range: Peace's placeholder numbers.
MW2's hit-location multipliers (5d52d9) are not modelled.
===============
*/
static const struct {
	int weapon;
	int damage, minDamage;
	float maxDamageRange, minDamageRange;
} bg_bulletDamage[] = {
	{ WP_M16, M16_DAMAGE, M16_MIN_DAMAGE, M16_MAX_DAMAGE_RANGE, M16_MIN_DAMAGE_RANGE }	// m16_shotgun_mp
};

int BG_BulletDamage( int weapon, float dist, int damage ) {
	int row;
	float f;

	for ( row = 0; row < ARRAY_LEN( bg_bulletDamage ); row++ ) {
		if ( bg_bulletDamage[row].weapon == weapon ) break;
	}
	if ( row == ARRAY_LEN( bg_bulletDamage ) ) {
		return damage;
	}
	damage = bg_bulletDamage[row].damage;
	if ( damage == bg_bulletDamage[row].minDamage || dist < bg_bulletDamage[row].maxDamageRange ) {
		return damage;
	}
	if ( dist >= bg_bulletDamage[row].minDamageRange ) {
		return bg_bulletDamage[row].minDamage;
	}
	f = ( dist - bg_bulletDamage[row].maxDamageRange ) /
		( bg_bulletDamage[row].minDamageRange - bg_bulletDamage[row].maxDamageRange );
	return (int)( ( 1.0f - f ) * damage + f * bg_bulletDamage[row].minDamage );
}

// Base bullet spread per weapon (hipfire, standing still), in the same units
// the fire code already uses. 0 = no bullet spread (projectile weapons and the
// shotgun, which uses its own fixed pattern). This is the single source of
// truth shared by the game module (the actual bullet trace) and cgame (the
// crosshair), so the reticle always reflects where rounds really go.
static const int bg_weaponSpread[MAX_WEAPONS] = {
	0,		// WP_NONE
	0,		// WP_GAUNTLET
	200,	// WP_MACHINEGUN
	0,		// WP_SHOTGUN (own pattern)
	0,		// WP_GRENADE_LAUNCHER
	0,		// WP_ROCKET_LAUNCHER
	0,		// WP_LIGHTNING
	0,		// WP_RAILGUN
	0,		// WP_PLASMAGUN
	0,		// WP_BFG
	0,		// WP_GRAPPLING_HOOK
#ifdef MISSIONPACK
	0, 0, 0,
#endif
	0,		// WP_KNIFE
	0,		// WP_FRAG
	0,		// WP_FLASH
	0,      // WP_SEMTEX
	M40_HIP_SPREAD,
	0,		// WP_THROWING_KNIFE
	0,		// WP_TACTICAL_INSERTION
	200, 0, // rifle spread; underbarrel uses the shared pellet pattern
	180, // WP_G19
};

static const float bg_weaponAdsSpreadScale[MAX_WEAPONS] = {
	.15f, .15f, .15f, .15f, .15f, .15f, .15f, .15f, .15f, .15f, .15f,
#ifdef MISSIONPACK
	.15f, .15f, .15f,
#endif
	.15f, .15f, .15f, .15f, M40_ADS_SPREAD_SCALE, .15f, .15f, .15f, .15f,
	.05f, // WP_G19
};

// Aimed through an overlay scope rather than over the sights (MW2's
// adsOverlayReticle). The view.sights scope line comes from the same data.
static const int bg_weaponScopeOverlay[MAX_WEAPONS] = {
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
#ifdef MISSIONPACK
	0, 0, 0,
#endif
	0, 0, 0, 0, M40_SCOPE_OVERLAY, 0, 0, 0, 0
};

int BG_WeaponScopeOverlay( int weapon ) {
	if ( weapon < 0 || weapon >= MAX_WEAPONS ) return 0;
	return bg_weaponScopeOverlay[weapon];
}

int BG_WeaponBaseSpread( int weapon ) {
	if ( weapon < 0 || weapon >= MAX_WEAPONS ) return 0;
	return bg_weaponSpread[weapon];
}

/*
===============
MW2's view kick (weapon data)

From the IW4 dump's weapons/mp files: hip/adsViewKickPitchMin/Max,
hip/adsViewKickYawMin/Max and hip/adsViewKickCenterSpeed, in degrees per
second and per second squared. Each Peace gun has the MW2 gun it already
models: the machinegun MW2's M4 (m4_mp), the shotgun its SPAS-12
(spas12_mp), the rocket launcher its RPG and AT4 (rpg_mp and at4_mp, whose
view kicks are the same), the M300 the Intervention (cheytac_mp, owner's
choice; its numbers live in weapon.json) and the M16 rifle MW2's
m16_shotgun_mp (its weapon.json; the Masterkey has no row yet). Equipment is MW2's own: frag, flash,
Semtex, throwing knife and flare all have zero kick and zero centre speed.
A weapon with no row has no MW2 weapon def: no shot of it kicks, and the
centre speed is weapon 0's. That is WP_NONE, and every gun with no MW2
counterpart: the gauntlet, grenade launcher, lightning gun, railgun, plasma
gun, BFG, grappling hook and missionpack's nailgun, prox launcher and
chaingun. The knife has none either: MW2's melee is no weapon of its own
(BG_ViewmodelWeapon). Keyed by weapon, never positional. Word-only, as q3asm
needs.
===============
*/
static const struct {
	int weapon;
	float hipPitchMin, hipPitchMax, hipYawMin, hipYawMax, hipCenterSpeed;
	float adsPitchMin, adsPitchMax, adsYawMin, adsYawMax, adsCenterSpeed;
} bg_viewKick[] = {
	{ WP_MACHINEGUN,	-30,  50,  40, -40, 1500,	-30, 50,  40, -40, 1500 },	// m4_mp
	{ WP_SHOTGUN,		 85,  95, -45,  45, 1000,	 85, 95, -45,  45, 1000 },	// spas12_mp
	{ WP_ROCKET_LAUNCHER,	100, 150, -50, -80, 1500,	 20, 95, -10,  30, 2500 },	// rpg_mp, at4_mp
	{ WP_M40A3,
		M40_HIP_VIEW_KICK_PITCH_MIN, M40_HIP_VIEW_KICK_PITCH_MAX,
		M40_HIP_VIEW_KICK_YAW_MIN, M40_HIP_VIEW_KICK_YAW_MAX, M40_HIP_VIEW_KICK_CENTER_SPEED,
		M40_ADS_VIEW_KICK_PITCH_MIN, M40_ADS_VIEW_KICK_PITCH_MAX,
		M40_ADS_VIEW_KICK_YAW_MIN, M40_ADS_VIEW_KICK_YAW_MAX, M40_ADS_VIEW_KICK_CENTER_SPEED },	// cheytac_mp
	{ WP_M16,
		M16_HIP_VIEW_KICK_PITCH_MIN, M16_HIP_VIEW_KICK_PITCH_MAX,
		M16_HIP_VIEW_KICK_YAW_MIN, M16_HIP_VIEW_KICK_YAW_MAX, M16_HIP_VIEW_KICK_CENTER_SPEED,
		M16_ADS_VIEW_KICK_PITCH_MIN, M16_ADS_VIEW_KICK_PITCH_MAX,
		M16_ADS_VIEW_KICK_YAW_MIN, M16_ADS_VIEW_KICK_YAW_MAX, M16_ADS_VIEW_KICK_CENTER_SPEED },	// m16_shotgun_mp
	{ WP_FRAG,		0, 0, 0, 0, 0,	0, 0, 0, 0, 0 },	// frag_grenade_mp
	{ WP_FLASH,		0, 0, 0, 0, 0,	0, 0, 0, 0, 0 },	// flash_grenade_mp
	{ WP_SEMTEX,		0, 0, 0, 0, 0,	0, 0, 0, 0, 0 },	// semtex_mp
	{ WP_THROWING_KNIFE,	0, 0, 0, 0, 0,	0, 0, 0, 0, 0 },	// throwingknife_mp
	{ WP_TACTICAL_INSERTION,	0, 0, 0, 0, 0,	0, 0, 0, 0, 0 }	// flare_mp
};

static int BG_ViewKickRow( int weapon ) {
	int row;
	for ( row = 0; row < ARRAY_LEN( bg_viewKick ); row++ ) {
		if ( bg_viewKick[row].weapon == weapon ) return row;
	}
	return -1;
}

/*
===============
BG_ViewmodelWeapon

MW2's BG_GetViewmodelWeaponIndex (0x4be4d0): the offhand from its prepare
(weapFlags & 2, set in OffHandPrepare at 57781f) to OffHandEnd, otherwise
the gun. Peace's ps.weapon is that offhand over the same span: a grenade's
quick drop keeps the gun, and the throwing knife is in hand on its press
(BG_OffhandPreparesAtOnce, OffHandInit's same-command Prepare). MW2's knife is
no weapon change (MeleeInit writes over the gun's state,
BG_QuickActionInPlace), so under it the view reads the gun it was written
over, or none from an empty hand.
===============
*/
int BG_ViewmodelWeapon( const playerState_t *ps ) {
	if ( BG_QuickActionInPlace( ps->weapon ) ) {
		return ( ps->weaponAction & WA_LEFT_EMPTY ) ? WP_NONE : BG_ActiveSlotWeapon( ps );
	}
	return ps->weapon;
}

// MW2's CG_KickAngles (596840-5968a3): the ADS centre speed above half aimed,
// the hip one otherwise; weapon 0 (no def) 2400. Peace has no perk that
// scales a scope's centring (MW2's perk_fastSnipeScale).
float BG_WeaponViewKickCenterSpeed( int weapon, float adsFrac ) {
	int row = BG_ViewKickRow( weapon );
	if ( row < 0 ) return BG_KICK_NO_DEF_CENTER_SPEED;
	return adsFrac > 0.5f ? bg_viewKick[row].adsCenterSpeed : bg_viewKick[row].hipCenterSpeed;
}

// MW2's random (0x44c590): seed = seed * 0x343fd + 0x269ec3, its top 15 bits over 32768.
static float BG_KickRandom( unsigned int *holdrand ) {
	*holdrand = *holdrand * 0x343fdu + 0x269ec3u;
	return (float)( *holdrand >> 17 ) * ( 1.0f / 32768.0f );
}

/*
===============
BG_WeaponFireRecoil

The view part of MW2's BG_WeaponFireRecoil (0x4a5fe0), for a shot of the
weapon in hand: the ADS view kick when exactly fully aimed, the hip one
otherwise, each min + r * (max - min) from the caller's seed, pitch drawn
before yaw. It ASSIGNS the angular velocity (pitch up, yaw, and a roll of
-0.5 times the yaw, 0x71a990); it never adds. MW2's reduced kick never applies
to these guns (ReducedKickBullets 0 and fireDelay 0 leave
weaponRestrictKickTime 0), and Peace sets neither of the weapFlags that scale
it (recoil scale, pitch times 5). MW2 has no kick on a melee hit or an
offhand throw, which are not its gun's fire event; Peace raises EV_FIRE_WEAPON
for those too, so a quick action's fire (BG_IsActionWeapon, as pmove marks
it fired) kicks nothing. A weapon with no MW2 def kicks nothing.
===============
*/
qboolean BG_WeaponFireRecoil( const playerState_t *ps, float adsFrac, vec3_t kickAVel, unsigned int *holdrand ) {
	int row;
	float pitch, yaw;

	if ( BG_IsActionWeapon( ps->weapon ) ) {
		return qfalse;
	}
	row = BG_ViewKickRow( ps->weapon );
	if ( row < 0 ) {
		return qfalse;
	}
	if ( adsFrac == 1.0f ) {
		pitch = BG_KickRandom( holdrand ) * ( bg_viewKick[row].adsPitchMax - bg_viewKick[row].adsPitchMin ) + bg_viewKick[row].adsPitchMin;
		yaw = BG_KickRandom( holdrand ) * ( bg_viewKick[row].adsYawMax - bg_viewKick[row].adsYawMin ) + bg_viewKick[row].adsYawMin;
	} else {
		pitch = BG_KickRandom( holdrand ) * ( bg_viewKick[row].hipPitchMax - bg_viewKick[row].hipPitchMin ) + bg_viewKick[row].hipPitchMin;
		yaw = BG_KickRandom( holdrand ) * ( bg_viewKick[row].hipYawMax - bg_viewKick[row].hipYawMin ) + bg_viewKick[row].hipYawMin;
	}
	kickAVel[PITCH] = -pitch;
	kickAVel[YAW] = yaw;
	kickAVel[ROLL] = yaw * -0.5f;
	return qtrue;
}

/*
===============
MW2's weapon movement (weapon data)

From the IW4 dump's weapons/mp files: standMove, standRot, strafeMove,
strafeRot, duckedOfs, duckedMove, duckedRot, proneOfs, proneMove and proneRot
(F, R, U and P, Y, R: MW2's field table, 0x79686c on, loads each as three
floats in that order), posMoveRate, posProneMoveRate, the three MoveMinSpeed
fields, posRotRate, posProneRotRate and adsAimPitch. The guns are the ones
the view kick's table names: the machinegun MW2's M4 (m4_mp), the shotgun its
SPAS-12 (spas12_mp), the rocket launcher its RPG (rpg_mp), the M300 the
Intervention (cheytac_mp), the M16 rifle m16_shotgun_mp and the Masterkey
m16_shotgun_attach_mp; and the G19 the tactical USP (usp_tactical_mp), whose
times and knife it already has. A weapon with no row is moved toward nothing,
at the rates every one of those files has. Keyed by weapon, never
positional. Word-only, as q3asm needs.
===============
*/
static const bg_weaponMoveDef_t bg_weaponMove[] = {
	{ WP_MACHINEGUN,	// m4_mp
		{ 0, 0, -0.5f }, { 0, 0, 0 }, { 0, 0.5f, 0 }, { 0, 0, 5 },
		{ 0, 0.8f, 0 }, { -0.5f, 0, 0 }, { 0, 0, 0 },
		{ -2, 1.5f, 0 }, { -160, 3, -120 }, { 0, 300, -300 },
		6, 25, 0, 0, 0, 6, 30, 0 },
	{ WP_SHOTGUN,		// spas12_mp
		{ 0, 0, -0.5f }, { 0, 0, 0 }, { 0, 0.5f, 0 }, { 0, 0, 5 },
		{ 0, 0.8f, 0 }, { -0.5f, 0, 0 }, { 0, 0, 0 },
		{ -0.5f, 2, 0.8f }, { -100, 3, -105 }, { 0, 220, -300 },
		6, 25, 0, 0, 0, 6, 30, -0.1f },
	{ WP_ROCKET_LAUNCHER,	// rpg_mp
		{ 0, 0, -0.5f }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 },
		{ 0, 0.8f, 0 }, { -0.5f, 0, 0 }, { 0, 0, 0 },
		{ -2, 1, -1 }, { -160, 3, -120 }, { 0, 300, -300 },
		6, 25, 0, 0, 0, 6, 30, 0 },
	{ WP_M40A3,		// cheytac_mp
		{ 0, 0, -0.5f }, { 0, 0, 0 }, { 0, 0.5f, 0 }, { 0, 0, 5 },
		{ 0, 0.8f, 0 }, { -0.5f, 0, 0 }, { 0, 0, 0 },
		{ -2, 1.5f, 0.8f }, { -55, 3, -250 }, { 0, 220, -200 },
		6, 25, 0, 0, 0, 6, 30, 0 },
	{ WP_M16,		// m16_shotgun_mp
		{ 0, 0, -0.5f }, { 0, 0, 0 }, { 0, 0.5f, 0 }, { 0, 0, 5 },
		{ -1, 0.8f, 0 }, { -1, 0, 0 }, { 0, 0, 0 },
		{ -2, 1.5f, 0 }, { -160, 3, -120 }, { 0, 300, -300 },
		6, 25, 0, 0, 0, 6, 30, 0 },
	{ WP_MASTERKEY,		// m16_shotgun_attach_mp
		{ 0, 0, -0.5f }, { 0, 0, 0 }, { 0, 0.5f, 0 }, { 0, 0, 5 },
		{ 0, 0.35f, 0 }, { -0.5f, 0, 0 }, { 0, 0, 0 },
		{ -0.5f, 0.65f, 0.8f }, { -100, 3, -105 }, { 0, 220, -300 },
		6, 25, 0, 0, 0, 6, 30, -0.1f },
	{ WP_G19,		// usp_tactical_mp
		{ 0, 0, -0.5f }, { 0, 0, 0 }, { 0, 0.5f, 0 }, { 0, 0, 5 },
		{ 0, 0.8f, 0 }, { -0.5f, 0, 0 }, { 0, 0, 0 },
		{ 2, 2, -1.6f }, { -20, -25, -95 }, { 0, 270, -300 },
		6, 25, 0, 0, 0, 6, 30, 0 }
};
static const bg_weaponMoveDef_t bg_weaponMoveNone = {
	WP_NONE,
	{ 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 },
	{ 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 },
	{ 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 },
	6, 25, 0, 0, 0, 6, 30, 0
};

const bg_weaponMoveDef_t *BG_WeaponMoveDef( int weapon ) {
	int row;
	for ( row = 0; row < ARRAY_LEN( bg_weaponMove ); row++ ) {
		if ( bg_weaponMove[row].weapon == weapon ) return &bg_weaponMove[row];
	}
	return &bg_weaponMoveNone;
}

/*
===============
BG_WeaponMovement

MW2's weapon movement, a frame of it (0x57c6b0, which CG_AddViewWeapon
reaches through 0x4ec440 each frame). The first-person gun has a place and
a turn it is moved toward, and `last` is where it has got to.

The stance is the one pmove's flags say: MW2 reads its eFlags' EF_PRONE and
EF_CROUCHING, which its stance code writes with the flags, in the same
instructions (0x571037-0x571102, and 0x570BA0 where a sprint stands the
player up). So they follow the eye's target, and a sprint out of prone is
standing on its first command.

The target (0x57c2b0, 0x57c3e0): lying down or crouched, the stance's own
offset (the crouch's read first); and moving, which is the view's horizontal
speed and the player's speed both above the stance's MoveMinSpeed, off a
ladder and not in MW2's RELOADING state, the stance's Move and Rot times how
fast (the speed over the player's speed, each less the minimum, at most 1),
and strafeMove and strafeRot times how much of that speed is sideways. The
turns are also scaled by how far from aimed the gun is; the places are not.
A crouched or prone gun's pitch target has adsAimPitch times the aim
fraction as well (0x57c3bf; MW2 asks that the weapon aims at all, which
every gun here does).

The rates (0x57c580): each frame the place closes posMoveRate times the
frame's seconds of what is left, and the turn posRotRate, at most all of it;
lying down they are posProneMoveRate and posProneRotRate, four and five times
as fast. So a gun thrown wide by a move made lying down comes back slowly
once the player is no longer lying down.

`ps` is the state the stance and the move are read from and `gun` the one
whose gun is drawn; MW2 has one state for both. BG_WeaponMoveStep is the
arithmetic for a given row; BG_WeaponMovement finds the drawn gun's row and
whether it is reloading. MW2's night vision cases are not here (Peace has
none).
===============
*/
void BG_WeaponMoveStep( bg_weaponMove_t *last, const bg_weaponMoveDef_t *def, const playerState_t *ps,
		qboolean reloading, float xyspeed, float adsFrac, float frametime ) {
	qboolean prone = ( ps->pm_flags & PMF_PRONE ) != 0;
	qboolean crouch = ( ps->pm_flags & PMF_DUCKED ) != 0;
	const float *move, *rot;
	vec3_t posT, rotT, right;
	float minSpeed, frac, hip, side, strafe, posRate, rotRate;
	int i;

	VectorClear( posT );
	VectorClear( rotT );
	minSpeed = prone ? def->proneMoveMinSpeed : crouch ? def->duckedMoveMinSpeed : def->standMoveMinSpeed;

	if ( prone || crouch ) {
		move = crouch ? def->duckedOfs : def->proneOfs;
		VectorAdd( posT, move, posT );
		rotT[PITCH] += def->adsAimPitch * adsFrac;
	}

	if ( xyspeed > minSpeed && (float)ps->speed > minSpeed &&
	     !( ps->stats[STAT_LADDER] & LADDER_ATTACHED ) && !reloading ) {
		if ( prone ) {
			move = def->proneMove;
			rot = def->proneRot;
		} else if ( crouch ) {
			move = def->duckedMove;
			rot = def->duckedRot;
		} else {
			move = def->standMove;
			rot = def->standRot;
		}
		frac = ( xyspeed - minSpeed ) / ( (float)ps->speed - minSpeed );
		if ( frac > 1.0f ) {
			frac = 1.0f;
		}
		hip = 1.0f - adsFrac;
		for ( i = 0; i < 3; i++ ) {
			posT[i] += move[i] * frac;
			rotT[i] += rot[i] * ( frac * hip );
		}
		AngleVectors( ps->viewangles, NULL, right, NULL );
		side = ps->velocity[1] * right[1] + ps->velocity[0] * right[0];
		strafe = side * frac / xyspeed;
		for ( i = 0; i < 3; i++ ) {
			posT[i] += def->strafeMove[i] * strafe;
			rotT[i] += def->strafeRot[i] * ( strafe * hip );
		}
	}

	posRate = ( prone ? def->posProneMoveRate : def->posMoveRate ) * frametime;
	rotRate = ( prone ? def->posProneRotRate : def->posRotRate ) * frametime;
	if ( posRate > 1.0f ) {
		posRate = 1.0f;
	}
	if ( rotRate > 1.0f ) {
		rotRate = 1.0f;
	}
	for ( i = 0; i < 3; i++ ) {
		last->org[i] += ( posT[i] - last->org[i] ) * posRate;
		last->ang[i] += ( rotT[i] - last->ang[i] ) * rotRate;
	}
}

void BG_WeaponMovement( bg_weaponMove_t *last, const playerState_t *ps, const playerState_t *gun,
		float xyspeed, float adsFrac, float frametime ) {
	BG_WeaponMoveStep( last, BG_WeaponMoveDef( BG_ViewmodelWeapon( gun ) ), ps, BG_StateReloading( gun ),
		xyspeed, adsFrac, frametime );
}

/*
===============
BG_WeaponMoveOffsets

What of the kept movement the gun is drawn with (MW2's 0x57d020 for the
turn and 0x57d120 for the place): all of it at the hip, none from half aimed
on, 1 - 2 * the aim fraction between. The offset is along the view's forward,
left and up (0x4959a0 over the view's axis, where cg_gun_x, y and z go too,
0x59c900); the angles are a turn of their own, put before the view's
(0x59c9b0), not added to its angles.
===============
*/
void BG_WeaponMoveOffsets( const bg_weaponMove_t *last, float adsFrac, vec3_t angles, vec3_t offset ) {
	float hip = 1.0f - ( adsFrac + adsFrac );

	if ( hip > 0.0f ) {
		VectorScale( last->ang, hip, angles );
		VectorScale( last->org, hip, offset );
	} else {
		VectorClear( angles );
		VectorClear( offset );
	}
}

/*
===============
BG_SpreadScale

State multiplier applied to a weapon's base spread. Pure function of
playerState so the game module and cgame agree exactly:
  - ADS + still   -> near pinpoint
  - hipfire still -> baseline (1.0)
  - moving        -> widens with horizontal speed
  - airborne      -> large penalty (can't control the gun in the air)
  - crouched or prone still -> tighter (prone counts as crouched: a
    placeholder until MW2's hip spread, lerped on the eye, is ported)
===============
*/
float BG_SpreadScale( const playerState_t *ps ) {
	float scale;
	float speed;

	speed = sqrt( ps->velocity[0] * ps->velocity[0] +
	              ps->velocity[1] * ps->velocity[1] );

	if ( ps->pm_flags & PMF_ADS ) {
		scale = ps->weapon >= 0 && ps->weapon < WP_NUM_WEAPONS ?
			bg_weaponAdsSpreadScale[ps->weapon] : 0.15f;
	} else {
		scale = 1.0f;              // hipfire baseline
	}

	// movement penalty, proportional to horizontal speed over the base speed
	// (a full run adds 0.6). A state built from an entity carries no speed;
	// it takes g_speed's default, which the server's player has unless an
	// admin changes it.
	scale += ( speed / ( ps->speed > 0 ? ps->speed : BG_PLAYER_SPEED ) ) * 0.6f;

	if ( ps->groundEntityNum == ENTITYNUM_NONE ) {
		scale += 1.5f;             // airborne: big bloom
	} else if ( ( ps->pm_flags & ( PMF_DUCKED | PMF_PRONE ) ) && speed < 20.0f ) {
		scale *= 0.6f;             // crouched or prone and still: steadier
	}

	return scale;
}

/*
===============
BG_WeaponSpread

Effective bullet spread for the player's current weapon and state. Used by the
game module to aim the trace and by cgame to size the crosshair.
===============
*/
float BG_WeaponSpread( const playerState_t *ps ) {
	return (float)BG_WeaponBaseSpread( ps->weapon ) * BG_SpreadScale( ps );
}

/*
===============
BG_ApplyLoadout

Write a class onto a playerState: both weapon slots (full mag + reserve), the
underbarrel, the equipment counts, and the melee that everyone always carries.
Shared so the server spawn path and any future respawn/loadout-change path can
never disagree about what a class means.
===============
*/
/*
===============
BG_RebuildWeaponMask

STAT_WEAPONS is DERIVED, never accumulated. A weapon is in your inventory if and
only if it occupies one of the two slots - plus melee, which you always have,
and whatever equipment you are carrying.

Everything that changes the inventory must go through here. The old failure was
Pickup_Weapon poking STAT_WEAPONS directly: the mask and the slots disagreed,
the slot named a weapon whose bit had been cleared, and every swap silently
failed the ownership check.
===============
*/
void BG_RebuildWeaponMask( playerState_t *ps ) {
	int mask = 0;
	int i, w;

	for ( i = 0; i < SLOT_COUNT; i++ ) {
		w = ps->stats[STAT_SLOT_PRIMARY + i];
		if ( w > WP_NONE && w < WP_NUM_WEAPONS ) {
			mask |= ( 1 << w );
			if (BG_AlternateWeapon(w)) mask |= 1 << BG_AlternateWeapon(w);
		}
	}

	mask |= ( 1 << WP_KNIFE );					// melee is never a slot

	if ( ps->ammo[WP_FRAG]  > 0 ) mask |= ( 1 << WP_FRAG );
	if ( ps->ammo[WP_FLASH] > 0 ) mask |= ( 1 << WP_FLASH );
	if ( ps->ammo[WP_SEMTEX] > 0 ) mask |= ( 1 << WP_SEMTEX );
	if ( ps->ammo[WP_THROWING_KNIFE] > 0 ) mask |= ( 1 << WP_THROWING_KNIFE );
	if ( ps->ammo[WP_TACTICAL_INSERTION] > 0 ) mask |= ( 1 << WP_TACTICAL_INSERTION );

	ps->stats[STAT_WEAPONS] = mask;
}

/*
===============
BG_SetSlotWeapon

Create a loaded default instance. Transfers must use BG_PutSlot with the
actual source payload instead; they must never refill a picked-up gun.
===============
*/
void BG_SetSlotWeapon( playerState_t *ps, int slot, int weapon ) {
	bg_weaponInstance_t gun;
	if ( slot < 0 || slot >= SLOT_COUNT ) {
		return;
	}
	if ( weapon <= WP_NONE || weapon >= WP_NUM_WEAPONS ||
	     BG_IsActionWeapon( weapon ) ) {
		return;
	}

	memset(&gun, 0, sizeof(gun));
	gun.weapon = weapon;
	gun.ammo = BG_WeaponMagSize(weapon);
	gun.reserve = BG_WeaponStartReserve(weapon);
	gun.altAmmo = BG_WeaponMagSize(BG_AlternateWeapon(weapon));
	gun.altReserve = BG_WeaponStartReserve(BG_AlternateWeapon(weapon));
	BG_PutSlot(ps, slot, &gun);
}

void BG_ApplyLoadout( playerState_t *ps, int classIndex ) {
	BG_ApplyClass( ps, BG_Class(classIndex) );
}

void BG_ApplyClass( playerState_t *ps, const bg_class_t *cl ) {
	int					i, w;
	if ( !BG_ValidateClass(cl) ) cl = BG_Class(0);
	ps->perks = 0;
	for ( i = 0; i < BG_PERK_SLOTS; i++ )
		if ( cl->perk[i] != PERK_NONE ) ps->perks |= 1 << (cl->perk[i] - 1);

	ps->stats[STAT_WEAPONS] = 0;
	for ( i = 0; i < MAX_WEAPONS; i++ ) {
		ps->ammo[i]        = 0;
		ps->ammoReserve[i] = 0;
	}

	// Two weapon slots.
	for ( i = 0; i < SLOT_COUNT; i++ ) {
		w = cl->slot[i];
		if ( w <= WP_NONE || w >= WP_NUM_WEAPONS ) {
			w = WP_MACHINEGUN;
		}
		ps->stats[STAT_SLOT_PRIMARY + i] = w;
		ps->ammo[w]        = BG_WeaponMagSize( w );
		ps->ammoReserve[w] = BG_WeaponStartReserve( w );
		ps->slotAmmo[i] = ps->ammo[w];
		ps->slotReserve[i] = ps->ammoReserve[w];
		ps->slotAltAmmo[i] = BG_WeaponMagSize(BG_AlternateWeapon(w));
		ps->slotAltReserve[i] = BG_WeaponStartReserve(BG_AlternateWeapon(w));
		if (BG_AlternateWeapon(w)) {
			ps->ammo[BG_AlternateWeapon(w)] = ps->slotAltAmmo[i];
			ps->ammoReserve[BG_AlternateWeapon(w)] = ps->slotAltReserve[i];
		}
		ps->slotFlags[i] = 0;
		ps->slotAttachments[i] = cl->attachments[i] < 0 ? 0 : cl->attachments[i];
	}
	ps->stats[STAT_ACTIVE_SLOT] = SLOT_PRIMARY;
	// MW2's class speed is the primary's at spawn (_class.gsc sets
	// self.primaryWeapon once; updateMoveSpeedScale always reads it): a swap
	// to the secondary or a pickup never changes it.
	ps->moveClass = BG_WeaponMoveClass( ps->stats[STAT_SLOT_PRIMARY] );

	// Melee is never a slot - you always have it.
	ps->ammo[WP_KNIFE] = -1;

	// Equipment. The remaining count IS ammo[] for that entry - the weapon
	// entry only exists so a throw can reuse the normal weapon state machine.
	if ( cl->lethal > WP_NONE && cl->lethal < WP_NUM_WEAPONS ) {
		ps->ammo[cl->lethal] = cl->lethalCount;
	}
	if ( cl->tactical > WP_NONE && cl->tactical < WP_NUM_WEAPONS ) {
		ps->ammo[cl->tactical] = cl->tacticalCount;
	}

	BG_RebuildWeaponMask( ps );

	ps->stats[STAT_USE_TARGET]   = -1;
	ps->stats[STAT_USE_PROGRESS] = 0;

	ps->weapon      = cl->slot[SLOT_PRIMARY];
	ps->weaponstate = WEAPON_READY;
	ps->weaponTime = 0;
	ps->weaponAnimTime = -1;
	ps->weaponAction = 0;
	ps->weaponDraw = 0;
	ps->weapFlags = 0;
	ps->reloadSettleClock = 0;
	ps->stats[STAT_UNCHAMBERED] = 0;
	ps->pickupTarget = ENTITYNUM_NONE;
	ps->pickupSerial = ps->pickupTime = ps->pickupHeld = ps->pickupSlot = 0;
}

/*
===============
PM_BeginReload

Reload always starts from scratch - there is no partial reload to resume.
Starts at the first segment with the anim clock at 0; the notes and the segment
runner do the rest.

MW2 asks for a reload before its hand step works the gun's action (PM_Weapon,
44c4de, then 44c571). So a reload begun on the command the gun's pump or bolt
delay runs out (pml.delayedAction), on a gun that owed that action as the
command began (pml.actionOwed), begins owing it: PM_SetWeaponReloadAddAmmoDelay
arms the reload's owed delay (575cd9-575d43), and the reload's own delayed
action runs on this same command, the delay having run out on it
(FinishReloadStart 5783a9, FinishReload 578518 -> 576850). It pays the action
here (5768c5, its event 5768d8) and arms the reload's next delay from this
command: the reload takes the action's delay as its own (PWF_RELOAD_TOOK_DELAY:
PM_ReloadNoteTime, PM_ReloadSettleCrossed). Step 4 has paid the action already
where its close note crossed on this command; where the held trigger's lock
ended the action at the top of it the close note paid nothing
(PM_WeaponTimeAdjust), and the reload pays it here. Nothing else is asked: the
clock still starts from 0, and whatever the reload begins out of is abandoned.
===============
*/
static void PM_BeginReload( void ) {
	pm->ps->weaponstate    = WEAPON_RELOADING;
	pm->ps->weaponAnimSeq  = RSEQ_START;
	pm->ps->weaponAnimTime = 0;
	pm->ps->weaponTime     = BG_ReloadSegmentTime( pm->ps, RSEQ_START );
	pm->ps->pm_flags      &= ~PMF_PENDING_MAG;
	// MW2's PM_BeginWeaponReload starts a new pull of the trigger (575efe) and
	// a reload that nothing has asked to stop (PM_SetReloadingState).
	pm->ps->weaponShotCount = 0;
	pm->ps->weapFlags     &= ~( PWF_RELOAD_INTERRUPT | PWF_RELOAD_TOOK_DELAY );
	pm->ps->reloadSettleClock = 0;
	if ( pml.delayedAction && pml.actionOwed ) {
		pm->ps->weapFlags |= PWF_RELOAD_TOOK_DELAY;
		if ( pm->ps->stats[STAT_UNCHAMBERED] & ( 1 << pm->ps->weapon ) ) {
			pm->ps->stats[STAT_UNCHAMBERED] &= ~( 1 << pm->ps->weapon );
			PM_AddEvent( EV_WEAPON_NOTETRACK );
		}
	}
	PM_StartTorsoAnim( TORSO_GESTURE );
	// The sound belongs to WNOTE_MAG_OUT, not to starting the reload.
}

/*
===============
PM_ReloadWantsMore

Is there anything left to load? This is the ONLY thing that decides whether the
loop segment repeats. A magazine gun fails it after one pass because its note
inserted the whole clip; a shell gun passes it until the tube is full.
===============
*/
static qboolean PM_ReloadWantsMore( void ) {
	int magSize = BG_WeaponMagSize( pm->ps->weapon );

	if ( magSize <= 0 ) {
		return qfalse;
	}
	if ( pm->ps->ammo[pm->ps->weapon] >= magSize ) {
		return qfalse;
	}
	if ( pm->ps->ammoReserve[pm->ps->weapon] <= 0 ) {
		return qfalse;
	}
	return qtrue;
}

/*
===============
PM_ReloadFillClip

Move rounds from the reserve into the magazine. rounds <= 0 means "fill it".
Called from exactly one place - the queued fill in PM_Weapon - never from a
note handler.
===============
*/
static void PM_ReloadFillClip( int weapon, int rounds ) {
	int magSize, needed, reserve, give;

	magSize = BG_WeaponMagSize( weapon );
	if ( magSize <= 0 ) {
		return;			// gauntlet / hook: no magazine
	}

	needed = magSize - pm->ps->ammo[weapon];
	if ( needed <= 0 ) {
		return;
	}
	if ( rounds > 0 && rounds < needed ) {
		needed = rounds;
	}

	reserve = pm->ps->ammoReserve[weapon];
	give    = ( reserve >= needed ) ? needed : reserve;

	pm->ps->ammoReserve[weapon] -= give;
	pm->ps->ammo[weapon]        += give;
}

/*
===============
PM_SegNotes

Never hand back a NULL note list. bg_weaponReloads is sized MAX_WEAPONS but
only the real weapons are initialised, so the tail slots zero out with a NULL
notes pointer - and ps->weapon arrives over the network, so it cannot be
assumed sane.
===============
*/
static const bg_weaponNote_t *PM_SegNotes( int weapon, int seq ) {
	const bg_weaponNote_t *n;

	if ( weapon < 0 || weapon >= MAX_WEAPONS ) {
		return bgnotes_none;
	}

	// Selected by which SEGMENT is playing, deliberately not by weaponstate.
	// By the time the notes run, step 1 may already have flipped the state to
	// DROPPING - and the note that makes that holster free still has to land.
	if ( BG_IS_SELECT_SEQ( seq ) ) {
		n = bg_weaponSelect[weapon].notes;
		return n ? n : bgnotes_none;
	}
	if ( seq == ASEQ_FIRE ) {
		n = bg_weaponFire[weapon].notes;
		return n ? n : bgnotes_none;
	}
	if ( seq < 0 || seq >= RSEQ_COUNT ) {
		return bgnotes_none;
	}
	n = BG_WeaponReload( weapon )->seg[seq].notes;
	return n ? n : bgnotes_none;
}

/*
===============
PM_PendingMagAmount

How many rounds the queued fill should insert: the param on the mag-in note of
the segment currently playing. Safe to look up at fill time because the fill
happens before the segment can advance.
===============
*/
static int PM_PendingMagAmount( void ) {
	const bg_weaponNote_t *n;

	n = PM_SegNotes( pm->ps->weapon, pm->ps->weaponAnimSeq );
	for ( ; n->note != WNOTE_NONE; n++ ) {
		if ( n->note == WNOTE_MAG_IN || n->note == WNOTE_BOLT_CLOSED ) {
			return n->param;
		}
	}
	return 0;
}

/*
===============
PM_ShotOver

The shot of a gun with a worked action is over once its fire clip's clock has
reached the open note (MW2's fireTime: the shot ends there, the action is what
follows). Read from the gun's table; a gun with no open note shoots until its
lock runs out, so its shot is never over here. True only on the command the
clock gets there (MW2's FIRING with its weaponTime run out): with the trigger
held MW2's lock makes the gun READY at the top of that command
(PM_WeaponTimeAdjust); otherwise step 4f leaves it READY at the end of it, or,
frozen, keeps it there.
===============
*/
// Where the shot ends on a gun's fire clip: its open note, or -1 with none.
static int PM_ShotLength( int weapon ) {
	const bg_weaponNote_t *n;

	if ( weapon < 0 || weapon >= MAX_WEAPONS || !bg_weaponFire[weapon].notes ) {
		return -1;
	}
	for ( n = bg_weaponFire[weapon].notes; n->note != WNOTE_NONE; n++ ) {
		if ( n->note == WNOTE_BOLT_OPEN ) {
			return n->time;
		}
	}
	return -1;
}

static qboolean PM_ShotOver( void ) {
	int length;

	if ( pm->ps->weaponstate != WEAPON_FIRING || pm->ps->weaponAnimSeq != ASEQ_FIRE ||
	     pm->ps->weaponAnimTime < 0 ) {
		return qfalse;
	}
	length = PM_ShotLength( pm->ps->weapon );
	return length >= 0 && pm->ps->weaponAnimTime >= length;
}

/*
===============
BG_ShotAwaitsAction

The command between a shot and its action: MW2's READY command, owing the
rechamber (ShouldBeFiring at the shot's last command, 576d99-576da3; the
rechamber from READY on the next, 575b77). Step 4f leaves the gun READY with
the fire clip's clock where the shot stopped it, at the open note, and nothing
else is READY with a fire clock running. Picture only: pmove works an owed
action from READY whatever the clock says, and cgame keeps playing the one
fire clip across this command instead of easing the shot out into idle.
===============
*/
qboolean BG_ShotAwaitsAction( const playerState_t *ps ) {
	return ps->weaponstate == WEAPON_READY && ps->weaponAnimSeq == ASEQ_FIRE &&
		ps->weaponAnimTime >= 0 && ps->weapon > WP_NONE && ps->weapon < MAX_WEAPONS &&
		( ps->stats[STAT_UNCHAMBERED] & ( 1 << ps->weapon ) ) && BG_WeaponFireLength( ps->weapon ) > 0;
}

/*
===============
BG_DryFiring

MW2's dry fire with the trigger held from the last round's shot: the gun stays
FIRING (PM_Weapon_CheckFiringAmmo, 576fe0, leaves the state as it is) with the
idle playing (5770a0), so a gun with a fire clip is FIRING with no fire clock.
Nothing else is: every shot of such a gun starts its clock. Picture only.
===============
*/
qboolean BG_DryFiring( const playerState_t *ps ) {
	return ps->weaponstate == WEAPON_FIRING && ps->weaponAnimTime < 0 &&
		BG_WeaponFireLength( ps->weapon ) > 0;
}

/*
===============
PM_ReloadFirstSeq

The reload's first segment: its start, or, for a reload with none (a
magazine's, segmentedReload 0), its loop. A start of no length is no segment:
PM_AdvanceReloadSegments walks on from it without restarting the clock, so
the loop's clock is the reload's from its begin, as MW2's RELOADING is.
===============
*/
static int PM_ReloadFirstSeq( int weapon ) {
	return BG_WeaponReloadSegLength( weapon, RSEQ_START ) > 0 ? RSEQ_START : RSEQ_LOOP;
}

// Whether the reload is in its first segment (the start of no length on the
// reload's first command included).
static qboolean PM_InReloadFirstSegment( void ) {
	return pm->ps->weaponAnimSeq == RSEQ_START ||
		pm->ps->weaponAnimSeq == PM_ReloadFirstSeq( pm->ps->weapon );
}

/*
===============
PM_ActionBoltTime

The gun's action delay: its fire clip from the open note to the close note,
MW2's rechamberBoltTime as the rechamber arms it (575bd8-575c03: 0 armed as 1,
as the table carries it), or -1 for a gun with no action to work.
===============
*/
static int PM_ActionBoltTime( int weapon ) {
	const bg_weaponNote_t *n;
	int open = 0, close = -1;

	if ( weapon < 0 || weapon >= MAX_WEAPONS || BG_WeaponFireLength( weapon ) <= 0 ) {
		return -1;
	}
	for ( n = bg_weaponFire[weapon].notes; n->note != WNOTE_NONE; n++ ) {
		if ( n->note == WNOTE_BOLT_OPEN ) open = n->time;
		if ( n->note == WNOTE_BOLT_CLOSED ) close = n->time;
	}
	return close > open ? close - open : -1;
}

// The reload's first round: the first WNOTE_MAG_IN of its first segment (MW2's
// reloadStartAddTime with reloadStartAdd, or a magazine's reloadAddTime), or
// NULL for a first segment that loads nothing.
static const bg_weaponNote_t *PM_ReloadFirstRound( int weapon ) {
	const bg_weaponNote_t *n;

	for ( n = PM_SegNotes( weapon, PM_ReloadFirstSeq( weapon ) ); n->note != WNOTE_NONE; n++ ) {
		if ( n->note == WNOTE_MAG_IN ) {
			return n;
		}
	}
	return NULL;
}

// The delay MW2's reload delayed action re-arms for the first round
// (57691c-57697b): the round's time t less the action's bolt, or less 1 where
// the bolt is not shorter than the round's; never under 1 (576976).
static int PM_ReloadRearm( int t, int bolt ) {
	t -= bolt < t ? bolt : 1;
	return t < 1 ? 1 : t;
}

/*
===============
PM_ReloadNoteTime

Where a note of the playing segment lands on its clock: a fire clip's and the
SF's at their authored times, a reload's retimed by its perks (BG_ReloadTime).

The first round of the reload's first segment, on a gun with an action, is
MW2's reload delayed action's when the reload owed that action (576850): run
on the command the delay it was armed with runs out, it pays the action and
re-arms the delay as the round's time less the action's (57691c-57697b:
MW2's rechamberBoltTime as its weapon file has it, or 1 where that is not
less than the round's), counted from that command, its overshoot dropped
(578b89-578b9c). A reload that took its gun's delay (PWF_RELOAD_TOOK_DELAY,
PM_BeginReload) ran it on its first command, clock 0, so its round comes the
action's delay early; one that settled its owed action later (the settle
point, PM_ReloadSettleCrossed) ran it on that command, whose clock step 4
keeps (reloadSettleClock), so its round comes that long after it. Until it
has run, the reload's delay is the settle's, not the round's (575cd9-575d43),
so the round is not on the clock at all. Neither lives past the first segment.
A round re-armed to come before the next command comes on it (MW2 loads it at
once, 576976: no gun has one). Scaled once, after that, as the settle point
is. Every reader of a note's time asks here, so the round releases the lock,
is a delay command and fills the magazine where it lands.
===============
*/
static int PM_ReloadNoteTime( const bg_weaponNote_t *n ) {
	int t = n->time, bolt;

	if ( pm->ps->weaponAnimSeq >= ASEQ_FIRE ) {
		return t;
	}
	if ( n != PM_ReloadFirstRound( pm->ps->weapon ) || ( bolt = PM_ActionBoltTime( pm->ps->weapon ) ) < 0 ) {
		return BG_ReloadTime( pm->ps, t );
	}
	// The re-arm subtracts rechamberBoltTime as the weapon file has it. The
	// table carries a 0 there as a 1ms bolt (the rechamber arms 0 as 1,
	// 575bd8-575c03; PM_ActionBoltTime), and that 0 subtracts nothing.
	if ( bolt == 1 ) {
		bolt = 0;
	}
	if ( pm->ps->weapFlags & PWF_RELOAD_TOOK_DELAY ) {
		return BG_ReloadTime( pm->ps, PM_ReloadRearm( t, bolt ) );
	}
	if ( pm->ps->reloadSettleClock > 0 ) {
		return pm->ps->reloadSettleClock + BG_ReloadTime( pm->ps, PM_ReloadRearm( t, bolt ) );
	}
	if ( PM_InReloadFirstSegment() && ( pm->ps->stats[STAT_UNCHAMBERED] & ( 1 << pm->ps->weapon ) ) ) {
		return 0x7fffffff;	// owed: not on this clock until the settle has run
	}
	return BG_ReloadTime( pm->ps, t );
}

/*
===============
PM_ReloadSettleCrossed

MW2's reload delayed action on a gun that still owes its pump or bolt
(PM_SetWeaponReloadAddAmmoDelay / PM_Weapon_ReloadDelayedAction): when a reload
starts on such a gun, the action is settled after the gun's OWN action length
(its fire cycle from the action opening to its close - MW2's rechamberBoltTime)
counted on the reload's clock, but never later than the reload's first
segment's first round or its end (MW2 arms it in RELOAD_START and in
RELOADING alike, 575c50). Derived from the gun's tables; no time is written
here. Where it pays the action, step 4 keeps the reload clock of that command
(reloadSettleClock), from which MW2 re-arms the delay for the first round
(576850; PM_ReloadNoteTime).

A reload that took its gun's delay (PWF_RELOAD_TOOK_DELAY) has paid the action
on its first command already. With a round to come, MW2 re-armed the delay for
it (PM_ReloadNoteTime) and there is nothing here. A first segment with no
round keeps the delay it was armed with (5768ef-576900): it runs out at the
same point, a delay command with nothing left to pay.

True on the command the reload clock crosses that point.
===============
*/
static qboolean PM_ReloadSettleCrossed( int oldElapsed ) {
	int weapon = pm->ps->weapon, cap, t;
	const bg_weaponNote_t *round;

	if ( !PM_InReloadFirstSegment() || pm->ps->weaponAnimTime < 0 || oldElapsed < 0 ||
	     ( t = PM_ActionBoltTime( weapon ) ) < 0 ) {
		return qfalse;
	}
	round = PM_ReloadFirstRound( weapon );
	if ( pm->ps->weapFlags & PWF_RELOAD_TOOK_DELAY ) {
		if ( round ) {
			return qfalse;
		}
	} else if ( !( pm->ps->stats[STAT_UNCHAMBERED] & ( 1 << weapon ) ) ) {
		return qfalse;
	}
	cap = BG_WeaponReloadSegLength( weapon, PM_ReloadFirstSeq( weapon ) );
	if ( round && round->time < cap ) cap = round->time;
	if ( t > cap ) t = cap;
	t = BG_ReloadTime( pm->ps, t );
	return oldElapsed < t && pm->ps->weaponAnimTime >= t;
}

/*
===============
PM_RunWeaponNotes

Fire every note the anim clock crossed this command, for the segment currently
playing. Crossing test only.

Notes release the busy lock now, but only queue ammo/chamber completion.
PM_Weapon commits those effects after transitions have had a chance to finish.
The returned chamber completion lives only for this command, like its note.
===============
*/
static qboolean PM_RunWeaponNotes( int oldElapsed, int newElapsed ) {
	const bg_weaponNote_t *n;
	qboolean chamberClosed = qfalse;

	n = PM_SegNotes( pm->ps->weapon, pm->ps->weaponAnimSeq );

	for ( ; n->note != WNOTE_NONE; n++ ) {
		int noteTime = PM_ReloadNoteTime( n );
		if ( !( oldElapsed < noteTime && newElapsed >= noteTime ) ) {
			continue;
		}

		switch ( n->note ) {
		case WNOTE_MAG_OUT:
			PM_AddEvent( EV_RELOAD );
			break;


		case WNOTE_BOLT_OPEN:
			// Where the shot ends and the action starts (PM_ShotLength). The
			// note moves nothing: the shot ends READY in step 4f, after this
			// command's checks, and the action starts from READY in step 4d on a
			// later command, at this note (MW2's ShouldBeFiring, then
			// CheckForRechamber); with the trigger held, from the READY MW2's
			// lock left at the top of this one (PM_WeaponTimeAdjust).
			break;

		case WNOTE_BOLT_CLOSED:
			// Chambering is completion of the action, just as inserting ammo is
			// completion of the reload. Queue it until the same commit point;
			// a holster that finishes first abandons either kind of progress.
			// The selector's click is this note on the SF: what it closes
			// is the slot's mode, committed at the same point.
			chamberClosed = qtrue;
		case WNOTE_MAG_IN:
			if ( n->param != 0 || n->note == WNOTE_MAG_IN ) {
				pm->ps->pm_flags |= PMF_PENDING_MAG;
			}
			pm->ps->weaponTime = 0;			// busy lock released on this command
			PM_AddEvent( EV_WEAPON_NOTETRACK );
			if ( pm->debugLevel ) {
				Com_Printf( "%i:MAG_IN wpn %i seq %i elapsed %i add %i\n",
					c_pmove, pm->ps->weapon, pm->ps->weaponAnimSeq,
					newElapsed, n->param );
			}
			break;

		default:
			break;
		}
	}
	return chamberClosed;
}

/*
===============
PM_WeaponDelayEnds

MW2's delayedAction: whether a weapon delay runs out on this command
(PM_Weapon_WeaponTimeAdjust's return, 578b7b-578bab, taken before any check,
44c42b). Peace's delays are the notes that release the lock - a reload's
round (WNOTE_MAG_IN) and the bolt (WNOTE_BOLT_CLOSED, the selector's click
too: the SF is worked as a bolt), exactly as PM_RunWeaponNotes crosses
them, but not the close note of a shell gun's reload end: that is Peace's own data, and MW2's RELOAD_END has no delay
(FinishReload stamps reloadEndTime alone, 5785eb-578606; only RELOADING and
RELOAD_START get one, 575c50), so its knife check takes that command
(577734-577755); the reload's settle of an owed action
(PM_ReloadSettleCrossed, MW2's reload delayed action); the knife's draw,
MW2's meleeDelay (MeleeInit arms it as the weapon delay, 577581-577599; its
hit, MeleeFire, comes on the command it runs out); and an empty hand's return
from equipment, MW2's OffHandEnd with weapon 0, which stamps no raise but a
one-command delay in OFFHAND_END (577a1a-577a2a): it runs out on the command
after the hand empties, the command the latch clears. Not the knife's return to
an empty hand: MW2's knife ends in MeleeEnd, which stamps no delay
(578dc3, or PM_Weapon_Idle's 5777d8 with no knife model to raise), so no
command after it is a delay command (see PM_UpdateWeaponAction).
Read once the clocks have run.
===============
*/
static qboolean PM_WeaponDelayEnds( int oldElapsed ) {
	const bg_weaponNote_t *n;

	if ( pm->ps->weapon == WP_NONE ) {
		int action = pm->ps->weaponAction & WA_TYPE_MASK;
		return pm->ps->weaponstate == WEAPON_READY && ( action == WA_LETHAL || action == WA_TACTICAL ) &&
			( pm->ps->weaponAction & ( WA_FIRED | WA_LEFT_EMPTY ) ) == ( WA_FIRED | WA_LEFT_EMPTY );
	}
	if ( BG_QuickActionInPlace( pm->ps->weapon ) && pm->ps->weaponstate == WEAPON_RAISING ) {
		return pm->ps->weaponTime <= 0;
	}
	if ( pm->ps->weaponAnimTime < 0 || pm->ps->weaponAnimSeq == RSEQ_END ) {
		return qfalse;
	}
	for ( n = PM_SegNotes( pm->ps->weapon, pm->ps->weaponAnimSeq ); n->note != WNOTE_NONE; n++ ) {
		int noteTime = PM_ReloadNoteTime( n );
		if ( ( n->note == WNOTE_MAG_IN || n->note == WNOTE_BOLT_CLOSED ) &&
		     oldElapsed < noteTime && pm->ps->weaponAnimTime >= noteTime ) {
			return qtrue;
		}
	}
	return PM_ReloadSettleCrossed( oldElapsed );
}

/*
===============
PM_ActionOpen

An action still before its close note: WEAPON_BOLTING with the playing
segment's WNOTE_BOLT_CLOSED still ahead of its clock. This is MW2's pending
weaponDelay, which its knife check refuses outside the reload states
(577734-577753): the rechamber's delay is its bolt (rechamberBoltTime,
575bd8-575c03), and Peace's close note is that delay. For a pump or bolt it is
exactly the action's debt: the action only starts at its open note owing it
(step 4d), and only the close note's commit pays it. The SF is worked the
same way (owner's rule), with the click as its close note. The
close note's own command is refused as a delay command (PM_WeaponDelayEnds).
===============
*/
static qboolean PM_ActionOpen( void ) {
	const bg_weaponNote_t *n;

	if ( pm->ps->weaponstate != WEAPON_BOLTING || pm->ps->weaponAnimTime < 0 ) {
		return qfalse;
	}
	for ( n = PM_SegNotes( pm->ps->weapon, pm->ps->weaponAnimSeq ); n->note != WNOTE_NONE; n++ ) {
		if ( n->note == WNOTE_BOLT_CLOSED && pm->ps->weaponAnimTime < n->time ) {
			return qtrue;
		}
	}
	return qfalse;
}

/*
===============
PM_AdvanceReloadSegments

Walk the reload forward whenever the clock runs past the segment it is in.
The loop repeats purely on "is there anything left to load" - there is no
weapon-type test anywhere, which is why a magazine gun runs the loop once and
a shell gun runs it until the tube is full. Each segment starts on the command
the one before it ended, with its whole length to run.

The trigger stops a segmented (interruptible) reload as MW2's does: it is
asked to stop, and the segment it is in plays out, its round included.
A fresh press asks (MW2's PM_Weapon_CheckForReload, 578724-5787ad: this
command's fire button against the last's): in the loop at once, in the start
only once more than 0.4 of it has gone (5787a0, 0.4 at 795d98; a press before
that is forgotten). A trigger down on the command the start or a loop pass ends
asks too (FinishReloadStart 5783de-5783fc, FinishReload 578564-578582). Asked,
the start goes to the end if the magazine has a round, otherwise through one
more pass (578403-57843e, PM_SetReloadingState keeps the request), and a pass
goes to the end (5785b3-5785da). The end ignores the trigger.
===============
*/
static void PM_AdvanceReloadSegments( qboolean attackPressed ) {
	const bg_weaponReload_t *rl = BG_WeaponReload( pm->ps->weapon );
	qboolean attack = ( pm->cmd.buttons & BUTTON_ATTACK ) != 0;
	int guard;

	if ( pm->ps->weaponAnimSeq < 0 || pm->ps->weaponAnimSeq >= RSEQ_COUNT ) {
		pm->ps->weaponAnimSeq = RSEQ_START;
	}

	if ( rl->interruptible && attackPressed ) {
		if ( pm->ps->weaponAnimSeq == RSEQ_START ) {
			int start = BG_ReloadSegmentTime( pm->ps, RSEQ_START );
			// MW2's (iReloadStartTime - weaponTime) / iReloadStartTime > 0.4,
			// this command's time already counted: elapsed / length > 2/5
			if ( start > 0 && pm->ps->weaponAnimTime * 5 > start * 2 ) {
				pm->ps->weapFlags |= PWF_RELOAD_INTERRUPT;
			}
		} else if ( pm->ps->weaponAnimSeq == RSEQ_LOOP ) {
			pm->ps->weapFlags |= PWF_RELOAD_INTERRUPT;
		}
	}

	for ( guard = 0; guard < RSEQ_COUNT + 4; guard++ ) {
		int length = BG_ReloadSegmentTime(pm->ps, pm->ps->weaponAnimSeq);

		if ( length > 0 ) {
			if ( pm->ps->weaponAnimTime < length ) {
				return;						// still playing
			}
			// The next segment starts afresh on this command, as MW2's reload
			// states do: WeaponTimeAdjust drops what the last one overshot
			// by (578b71) and PM_SetReloadingState gives the next its whole
			// time (575e20). (A magazine's reload is one segment.)
			pm->ps->weaponAnimTime = 0;
			// The first segment is over: a delay its reload took, or re-armed
			// from its settle, is behind it.
			pm->ps->weapFlags &= ~PWF_RELOAD_TOOK_DELAY;
			pm->ps->reloadSettleClock = 0;
		}
		// The trigger down as a start or a pass ends asks the reload to stop.
		if ( rl->interruptible && attack && pm->ps->weaponAnimSeq != RSEQ_END ) {
			pm->ps->weapFlags |= PWF_RELOAD_INTERRUPT;
		}

		switch ( pm->ps->weaponAnimSeq ) {
		case RSEQ_START:
			// A start that fed its own round may have filled the gun: MW2's
			// FinishReloadStart goes to the end unless there is still room and
			// stock (578403-578475). A start that feeds nothing always has both.
			// Asked to stop, it goes to the end once there is a round to fire.
			pm->ps->weaponAnimSeq = PM_ReloadWantsMore() &&
				!( ( pm->ps->weapFlags & PWF_RELOAD_INTERRUPT ) && pm->ps->ammo[pm->ps->weapon] > 0 ) ?
				RSEQ_LOOP : RSEQ_END;
			break;

		case RSEQ_LOOP:
			if ( !PM_ReloadWantsMore() || ( pm->ps->weapFlags & PWF_RELOAD_INTERRUPT ) ) {
				pm->ps->weaponAnimSeq = RSEQ_END;
			}
			// else: stay on RSEQ_LOOP - the clock already wrapped, so the
			// segment simply plays again and its mag-in note fires again.
			break;

		case RSEQ_END:
		default:
			// MW2's crossing drops what the end overshot by (578b71) before
			// FinishReloadEnd readies the gun (5769a0). An end with no note
			// to zero its time (the Masterkey's) still has its overshoot
			// here, but this command always goes on to the fire path (a reload
			// asked on it is refused, as MW2 asks a reloading gun nothing),
			// whose READY with nothing to fire zeroes it, or whose shot
			// (or an owed action, step 4d) assigns its whole time: the gun
			// leaves the command with no time over.
			pm->ps->weaponstate    = WEAPON_READY;
			pm->ps->weaponAnimTime = -1;
			pm->ps->weaponAnimSeq  = RSEQ_START;
			pm->ps->weapFlags     &= ~( PWF_RELOAD_INTERRUPT | PWF_RELOAD_TOOK_DELAY );
			pm->ps->reloadSettleClock = 0;
			PM_StartTorsoAnim( TORSO_STAND );
			return;
		}

		// Re-arm the busy lock for the segment we just entered. Each loop pass
		// gets its own lock, so each pass is independently cancelable.
		pm->ps->weaponTime = BG_ReloadSegmentTime(pm->ps, pm->ps->weaponAnimSeq);
	}
}

static int PM_QuickActionWeapon( int action ) {
	return BG_QuickActionWeapon( pm->ps, action );
}

static int PM_ActionWeapon( void ) {
	return PM_QuickActionWeapon( pm->ps->weaponAction );
}

// Melee, lethal and tactical in weaponAction's three held-button bits.
static int PM_HeldActionButtons( void ) {
	return (pm->cmd.buttons >> 15) & 7;
}

// MW2's offhand HOLD (578f00-578f69): an offhand in hand and ready stays
// there only while an offhand button - the lethal or the tactical, either one
// (mask 0xc000) - is down on this command and one was on the command before
// (heldBefore: weaponAction's held bits as the last command left them,
// 578f2d-578f3f). The two commands are asked separately, so lethal then
// tactical still holds. Any other command in HOLD throws it, and does so before the
// cancel is read (578f41-578f52), so a Y on that command is spent on nothing.
// With holdButtonToThrow 0 the throw waits for that, never for a timer.
static qboolean PM_OffhandHeld( int heldBefore ) {
	return ( heldBefore & 6 ) && ( pm->cmd.buttons & ( BUTTON_LETHAL | BUTTON_TACTICAL ) );
}

// MW2's OffHandEnd (577a10), for an offhand that ends without a throw: a Y
// cancel, or a cooked grenade that ran out in its holder's hand. The offhand
// is gone with nothing more spent, and the gun it left comes back on its quick
// raise (BG_WeaponDrawTime: the latch reads as fired); from an empty hand the
// hand is empty again. Like MW2's it never touches grenadeTimeLeft: a cook-out
// leaves its -1 (577bf7), which the next offhand's start clears (OffHandInit,
// 578e00), and a cancel's caller zeroes the fuse (IW4x's fix, at 0x578F52).
static void PM_OffhandEnd( void ) {
	pm->ps->weaponAction |= WA_FIRED;
	pm->ps->weapon = ( pm->ps->weaponAction & WA_LEFT_EMPTY ) ? WP_NONE : BG_ActiveSlotWeapon( pm->ps );
	if ( pm->ps->weapon == WP_NONE ) {
		pm->ps->weaponstate = WEAPON_READY;
		pm->ps->weaponTime = 0;
		pm->ps->weaponAnimTime = -1;
		pm->ps->pm_flags &= ~PMF_PENDING_MAG;
	} else {
		BG_BeginWeaponDraw( pm->ps );
	}
}

// Whether step 1 may begin a weapon change this command. A shot's fire lock
// holds a swap (MW2's CheckForChangeWeapon refuses FIRING), but not a knife or
// grenade still to come: MW2's melee and offhand checks take FIRING, and its
// offhand check MELEE_FIRE, the knife's hold after its hit, as well.
// MW2 refuses only while the shot has time left (578c0a-578c31): a change
// asked for during the shot begins on the shot's last command, before the
// rechamber can start (575b77: only from READY), and leaves the action owed.
// On a gun with a fire clip that command is the one its clock reaches the open
// note (PM_ShotOver). A change first asked for on the command after it takes the
// READY gun step 4f left (MW2's change check runs before its rechamber check,
// 44c4d7), so it too is a whole drop with the action owed.
static qboolean PM_WeaponChangeOpen( void ) {
	return pm->ps->weaponTime <= 0 || pm->ps->weaponstate != WEAPON_FIRING || PM_ShotOver() ||
		( ( BG_IsActionWeapon( pm->ps->weapon ) || ( pm->ps->weaponAction & WA_TYPE_MASK ) ) &&
		  !( pm->ps->weaponAction & WA_FIRED ) );
}

/*
===============
PM_UpdateGrenadeThrow

MW2's (577bc0), for an offhand in hand and not yet thrown. HOLD entry wrote
its fuseTime into grenadeTimeLeft; only a cookOffHold offhand (the frag)
counts it down, by each command's msec, so it explodes fuseTime after HOLD
entry whenever it is let go. Run out in hand, it is MW2's grenade suicide: -1,
the predictable EV_GRENADE_SUICIDE with the grenade as its parm (577c37
passes offHandIndex: the server kills its holder, and the death drop sets that
grenade off at once) and the grenade spent (577c37-577c75). The next Pmove step
ends the offhand, as a Y cancel does (OffHandEnd, 577bf7), and keeps the -1.
That step may be a later one of this same command, run before the server
reads the event, which is why the event names the grenade. Either step is
over at once: returns qtrue.

The throw is Peace's release command (MW2's fireDelay is not modelled), so
the countdown stops there: the server reads what is left and zeroes it. In
hand and ready with its latch unfired is HOLD, the only place the server ever
holds a fuse; a client still showing a thrown frag's fuse until the snapshot
that zeroed it never counts it down in the next one's drop or prepare.
===============
*/
static qboolean PM_UpdateGrenadeThrow( void ) {
	int weapon = pm->ps->weapon;
	if ( !pm->ps->grenadeTimeLeft || !BG_OffhandHeldToThrow( weapon ) ||
	     PM_ActionWeapon() != weapon || ( pm->ps->weaponAction & WA_FIRED ) ||
	     pm->ps->weaponstate != WEAPON_READY ) {
		return qfalse;
	}
	if ( pm->ps->grenadeTimeLeft < 0 ) {
		if ( BG_OffhandCooks( weapon ) ) {
			PM_OffhandEnd();
			return qtrue;
		}
		pm->ps->grenadeTimeLeft = 0;
		return qfalse;
	}
	if ( !BG_OffhandCooks( weapon ) ) {
		return qfalse;
	}
	pm->ps->grenadeTimeLeft -= pml.msec;
	if ( pm->ps->grenadeTimeLeft > 0 ) {
		return qfalse;
	}
	pm->ps->grenadeTimeLeft = -1;
	BG_AddPredictableEventToPlayerstate( EV_GRENADE_SUICIDE, weapon, pm->ps );
	if ( pm->ps->ammo[weapon] > 0 ) {
		pm->ps->ammo[weapon]--;
	}
	return qtrue;
}

// Latch a press through holster/deploy. Releasing the button cannot lose a tap,
// and holding it cannot turn a quick action into a permanently selected weapon.
static void PM_FinishWeaponChange( void );

// The command asks for the other firing mode of the gun in hand: MW2's
// BG_IsAltSwitch (479b80), which here is one inventory instance, so the slot
// asked for is the one in hand as well.
static qboolean PM_OtherModeRequested( void ) {
	int want = BG_RequestedWeapon( pm->ps, pm->cmd.weapon );
	return want != WP_NONE && pm->ps->weapon != WP_NONE && want != pm->ps->weapon &&
		BG_BaseWeapon( want ) == BG_BaseWeapon( pm->ps->weapon ) &&
		BG_RequestedSlot( pm->ps, pm->cmd.weapon ) == pm->ps->stats[STAT_ACTIVE_SLOT];
}

static void PM_UpdateWeaponAction( void ) {
	// MW2's knife check refuses every raise and drop, a quick action's return
	// and the command it ends on included. A drop the requested slot has come
	// back from is not refused: YY readies the gun in this same command (below),
	// as MW2's weapon change runs before its knife. For the same reason a swap
	// step 1 begins on this very command is a drop already. The gun's other
	// mode is another weapon to MW2: asking for it is a change, not a return.
	qboolean otherMode = PM_OtherModeRequested();
	qboolean yyReturn = pm->ps->weaponstate == WEAPON_DROPPING &&
		!BG_IsActionWeapon( pm->ps->weapon ) &&
		pm->ps->weapon == BG_ActiveSlotWeapon( pm->ps ) && !otherMode &&
		BG_RequestedSlot( pm->ps, pm->cmd.weapon ) == pm->ps->stats[STAT_ACTIVE_SLOT];
	qboolean swapping = pm->ps->weaponstate == WEAPON_RAISING ||
		( pm->ps->weaponstate == WEAPON_DROPPING && !yyReturn ) ||
		( pm->ps->weaponstate != WEAPON_DROPPING && PM_WeaponChangeOpen() &&
		  !( pm->ps->weaponAction & ( WA_RETURNING | WA_RECOVERING ) ) &&
		  ( otherMode ||
		    BG_RequestedSlot( pm->ps, pm->cmd.weapon ) != pm->ps->stats[STAT_ACTIVE_SLOT] ) );
	int held = PM_HeldActionButtons();
	int heldBefore = (pm->ps->weaponAction & WA_HELD_MASK) >> WA_HELD_SHIFT;
	// A burst under way takes no knife and no equipment (MW2 skips its melee
	// and offhand checks, 44c4b3): the press is spent in it, since the held
	// record below is still written, as MW2's oldcmd is every step.
	int pressed = pml.burstPending ? 0 : held & ~heldBefore;
	int action = pm->ps->weaponAction & (WA_TYPE_MASK | WA_FIRED);
	int returning = pm->ps->weaponAction & WA_RETURNING;
	int recovering = pm->ps->weaponAction & WA_RECOVERING;
	qboolean swap = (pm->cmd.buttons & BUTTON_WEAPON_SWAP) != 0;
	qboolean swapPressed = swap && !(pm->ps->weaponAction & WA_SWAP_HELD);
	qboolean cancelDraw = qfalse;
	// MW2's OFFHAND_END: the gun's quick raise after equipment, a Semtex
	// cancel's included, read before the latch clears on its last command.
	qboolean offhandEnd = ( ( action & WA_TYPE_MASK ) == WA_LETHAL || ( action & WA_TYPE_MASK ) == WA_TACTICAL ) &&
		( action & WA_FIRED ) && !BG_IsActionWeapon( pm->ps->weapon ) &&
		pm->ps->weaponstate == WEAPON_RAISING;
	qboolean prepare = qfalse;
	int leftEmpty = pm->ps->weaponAction & WA_LEFT_EMPTY;
	// The hand is empty with nothing in it, or with the knife drawn out of an
	// empty hand: MW2's knife is the hand's own melee states written over
	// what is in it (MeleeInit never changes the weapon), so under that knife
	// every check reads weapon 0 (CheckForOffHand 5791bc, OffHandInit 578e70,
	// OffHandEnd 577a10). Read before the action is replaced.
	qboolean emptyHand = pm->ps->weapon == WP_NONE ||
		( BG_QuickActionInPlace( pm->ps->weapon ) && leftEmpty );
	// MW2's ladder drop is a weapon change (CheckForChangeWeapon's ladder
	// branch, 578c72), and that check refuses every melee and offhand state,
	// the quick raise after one included (578bc0-578c04). So a ladder grabbed
	// with a quick action latched takes nothing from it: the knife lands, a
	// frag cooks on and is thrown or cooks out, a Y cancel is still a cancel,
	// and the gun comes back on its quick raise. PM_LadderWeapon puts the gun
	// away for the ladder once the latch has cleared. Nothing new starts on a
	// ladder (whether MW2 sends the buttons there is unsettled), and a ladder
	// that has the hands drops the return and recovery latches.
	qboolean ladder = (pm->ps->stats[STAT_LADDER] & (LADDER_ATTACHED | LADDER_HOLSTER)) ||
		pm->ps->weaponstate == WEAPON_LADDER;
	if (BG_RequestedSlot(pm->ps, pm->cmd.weapon) == pm->ps->stats[STAT_ACTIVE_SLOT]) returning = 0;
	// A requested slot change waits for the ORIGINAL gun to finish recovery.
	// Clear on the ready boundary; its normal holster starts on the command after
	// (pml.recoveryEnds holds it on this one).
	pml.recoveryEnds = qfalse;
	if (recovering && pm->ps->weapon == BG_ActiveSlotWeapon(pm->ps) &&
		pm->ps->weaponstate == WEAPON_RAISING && pm->ps->weaponTime <= 0) {
		recovering = 0;		// the latch clears below on this command too
	}
	if ( ladder && !( action & WA_TYPE_MASK ) ) {
		action = 0;
		returning = 0;
		recovering = 0;
	} else {
		// A quick action is not over when it fires. It is over when the gun is
		// back in hand and fully drawn: that whole recovery keeps the latch, and
		// the latch is what blocks sprint (PM_CheckSprint) - MW2's recovery draw
		// is the normal draw, except you cannot sprint through it. A holster out
		// of that draw that YY returns is the gun ready again this same command.
		// The command the gun's quick raise runs out is still MW2's MELEE_END or
		// OFFHAND_END: its state switch ends it (PM_Weapon_Idle, 579279) and
		// its change check refuses those states whatever their time
		// (578bc9-578bf2, the ladder's drop included), so no weapon change
		// begins on it (pml.recoveryEnds). Equipment does: MW2's offhand
		// check takes both (579086-579096). An empty hand's return is the
		// same: MW2's OffHandEnd with weapon 0 stamps no raise, only a
		// one-command weaponDelay in OFFHAND_END (577a1a-577a2a), and on the
		// command that delay runs out the change check still refuses the state
		// before the switch ends it, so the latch clearing here, the command
		// after the hand emptied, is that command. The knife's quick raise ended
		// under the held trigger's lock is READY already (PM_WeaponTimeAdjust:
		// MW2's lock readies MELEE_END before every check, 578b25-578b39), so
		// its change check takes that command (578c0a-578c47): no recoveryEnds.
		// Nor the knife's return to an empty hand, which is Peace's own (MW2
		// always has a gun under its knife): with no gun to raise it is
		// MW2's MeleeEnd with no knife model, PM_Weapon_Idle on the knife's
		// last command (578df3-578df7: READY, no time, no delay, 5777c7-5777d8),
		// so the command after is an ordinary READY command, no delay running out
		// on it (PM_WeaponDelayEnds) and nothing refused: a knife pressed on
		// it comes out, a gun asked for is drawn, equipment comes out as from
		// any empty hand.
		if ( (action & WA_FIRED) && !BG_IsActionWeapon( pm->ps->weapon ) &&
			((pm->ps->weaponstate != WEAPON_RAISING && pm->ps->weaponstate != WEAPON_DROPPING) ||
			 (pm->ps->weaponstate == WEAPON_RAISING && pm->ps->weaponTime <= 0) || yyReturn) ) {
			if ( pm->ps->weaponstate == WEAPON_RAISING ||
			     ( pm->ps->weapon == WP_NONE && ( action & WA_TYPE_MASK ) != WA_MELEE ) ) pml.recoveryEnds = qtrue;
			action = 0;
		}
		// Only a gun the Semtex left is recovered before a queued slot. An
		// empty hand is back the command after it empties, as after any
		// equipment (above).
		if (pm->ps->weapon == WP_SEMTEX && (action & WA_FIRED) && !leftEmpty &&
			pm->ps->weaponstate == WEAPON_FIRING && pm->ps->weaponTime <= 0) recovering = WA_RECOVERING;
		// A press during the recovery DRAW: equipment starts the next quick
		// action, as MW2 lets a grenade come out of the gun's return. Equipment
		// also cuts the knife at any point, as MW2's offhand check takes every
		// melee state: pressed before the knife lands, the knife never lands. A
		// knife is only ever started from no quick action at all (MW2's knife
		// check refuses the melee and offhand states and every raise and drop).
		// While a grenade is still out, presses are lost.
		if ( !ladder && ( !(action & WA_TYPE_MASK) || (action & WA_TYPE_MASK) == WA_MELEE ||
			( (action & WA_FIRED) && !BG_IsActionWeapon( pm->ps->weapon ) ) ) ) {
			int nextAction = 0;
			// MW2 also starts no knife while a scoped gun is aimed at all. The gun
			// in hand is aimed only if PM_CheckADS let it be. Nor while the action
			// is still open (PM_ActionOpen): MW2's knife waits out the
			// rechamber's bolt-close, so a press before WNOTE_BOLT_CLOSED is lost
			// and one after it cuts the rest of the cycle short; the SF,
			// worked as a bolt, waits for its click the same way. Nor on
			// any command a weapon delay runs out (5776ed-5776f2: MW2 passes its
			// knife check the command's delayedAction, 44c4e3-44c4fc): on a
			// reload's round or its settle
			// the press is lost and the round seats or the action is paid, and
			// on the command equipment's return to an empty hand ends (its
			// OFFHAND_END, refused by its state as well, 5776ae-5776b6).
			// Equipment pressed with the knife wins: MW2 checks its offhands first.
			qboolean boltOpen = PM_ActionOpen();
			if ( (pressed & 2) && pm->ps->ammo[BG_LethalWeapon(pm->ps)] > 0 ) nextAction = WA_LETHAL;
			else if ( (pressed & 4) && pm->ps->ammo[WP_FLASH] > 0 ) nextAction = WA_TACTICAL;
			else if ( (pressed & 1) && !(action & WA_TYPE_MASK) && !swapping && !boltOpen && !pml.delayedAction &&
				!( (pm->ps->pm_flags & PMF_ADS) && BG_WeaponScopeOverlay( pm->ps->weapon ) ) ) {
				nextAction = WA_MELEE;
				// every knife gate passed: MW2 takes the command's lunge
				// here, just before MeleeInit (0x577779, 0x577787)
				PM_SetMeleeCharge();
			}
			if (nextAction) {
				int nextWeapon = PM_QuickActionWeapon( nextAction );
				// MW2's OffHandInit out of a melee state stamps the gun's whole
				// quickDropTime. Nothing was put down for the knife, so that is
				// simply the drop step 1 stamps: the knife in hand, or the gun's
				// quick raise after it, goes away on the gun's quick drop. Out of
				// a knife drawn from an empty hand it is weapon 0's 100 ms
				// (578ed3, BG_HolsterTime).
				// MW2's CheckForOffHand (5791b0-5791ce): with no use hint at
				// all and either no gun in hand (the knife drawn out of an
				// empty hand included) or the gun's quick raise after
				// equipment, the equipment comes straight out (OffHandPrepare)
				// and the gun is never lowered. The hint is server state; pmove
				// only reads it. The throwing knife comes out at once anyway,
				// and so does the knife, which never reads the hint: MW2's
				// MeleeInit writes the melee state straight over the gun's.
				qboolean straightOut = nextAction != WA_MELEE &&
					pm->ps->cursorHintEntIndex == ENTITYNUM_NONE &&
					( emptyHand || offhandEnd );
				prepare = straightOut ||
					BG_OffhandPreparesAtOnce( nextWeapon ) || BG_QuickActionInPlace( nextWeapon );
				// MW2's events for the offhand, in its order: CheckForOffHand's
				// EV_SWITCH_OFFHAND (579168), then OffHandInit's start of the
				// switch and its ADS reset (578e10, 578e5e) unless the offhand
				// comes straight out. OffHandPrepare adds EV_PREP_OFFHAND when
				// its pull begins (PM_FinishWeaponChange): this command for one
				// coming straight out or the throwing knife, after the quick
				// drop for the rest. The knife is MeleeInit, not an offhand.
				if ( nextAction != WA_MELEE ) {
					BG_AddPredictableEventToPlayerstate( EV_SWITCH_OFFHAND, nextWeapon, pm->ps );
					if ( !straightOut ) {
						BG_AddPredictableEventToPlayerstate( EV_WEAPON_SWITCH_STARTED, nextWeapon, pm->ps );
						PM_AddEvent( EV_RESET_ADS );
					}
				}
				action = nextAction;
				returning = recovering = 0;
				// Equipment that cuts a knife drawn out of an empty hand goes
				// back to that hand: MW2's OffHandEnd with weapon 0 (577a1a).
				leftEmpty = emptyHand ? WA_LEFT_EMPTY : 0;
				// MW2's OffHandInit (578e00) clamps a negative fuse: a
				// cook-out's -1 is cleared by the next offhand's start.
				if ( BG_OffhandHeldToThrow( nextWeapon ) && pm->ps->grenadeTimeLeft < 0 ) {
					pm->ps->grenadeTimeLeft = 0;
				}
			}
		}
		// Only an offhand whose data says offhandHoldIsCancelable takes the
		// cancel (MW2's 59d5f0-59d622 sends the cancel bit for no other): the
		// frag and flash cannot be cancelled. MW2 takes it in INIT and PREPARE
		// (the drop and the pull) whatever the buttons (577daa-577dde), but
		// HOLD (in hand and ready) throws first unless an offhand button is
		// held across this command and the last (PM_OffhandHeld): a release
		// and Y on one command, or a Y on HOLD's first command after a tap, is
		// the throw, as the release says.
		if (swapPressed && !(action & WA_FIRED) && BG_OffhandCancelable(PM_QuickActionWeapon(action)) &&
			( pm->ps->weapon != PM_QuickActionWeapon( action ) ||
			  pm->ps->weaponstate != WEAPON_READY || PM_OffhandHeld( heldBefore ) ) ) {
			// Equipment never changes the active slot. Do not refund a throw
			// already emitted. Use the same gun raise as the melee return, and
			// the same recovery: the latch holds until that gun is fully drawn.
			// From an empty hand it is MW2's OffHandEnd with no gun: the hand
			// is empty again, and the selection brings a gun as from any.
			action = (action & WA_TYPE_MASK) | WA_FIRED;
			returning = leftEmpty ? 0 : WA_RETURNING;
			cancelDraw = qtrue;
		}
	}
	if ( !( action & WA_TYPE_MASK ) ) leftEmpty = 0;
	pm->ps->weaponAction = action | (held << WA_HELD_SHIFT) | returning | recovering |
		(swap ? WA_SWAP_HELD : 0) | leftEmpty |
		( ( pm->cmd.buttons & BUTTON_ATTACK ) ? WA_ATTACK_HELD : 0 );
	// Drawn once the latch says it is a return, so it is the quick raise.
	// The cancel leaves no fuse: IW4x's bg_weaponOffHandFix zeroes
	// grenadeTimeLeft after the HOLD cancel's OffHandEnd (0x578F52), where
	// stock MW2 left one for the death drop to fire; in INIT and PREPARE there
	// is none yet.
	if ( cancelDraw ) {
		pm->ps->grenadeTimeLeft = 0;
		PM_OffhandEnd();
	}
	if ( prepare ) {
		PM_FinishWeaponChange();
		// On a command a weapon delay runs out (the one after an empty hand's
		// return, OFFHAND_END's one-command delay), MW2's hand switch runs
		// whatever the lock (579474) on the OFFHAND_PREPARE its offhand check
		// left (OffHandPrepare, 5791ce or 578ef2), and that state's case is
		// OffHandHold (the table's entry for state 17, 5792da -> 577920): in
		// hand and ready, the fuse written, the prepare never played. Step 6
		// does that on this command. A prepare step 3 begins after a drop is
		// OFFHAND_INIT's case on the switch's one pass, and plays.
		if ( pml.delayedAction && BG_OffhandHeldToThrow( pm->ps->weapon ) ) {
			pm->ps->weaponTime = 0;
		}
	}
	if ( action & WA_TYPE_MASK ) {
		// A sprint the action ends waits for its button (PM_CheckSprint).
		if ( ( pm->ps->pm_flags & PMF_SPRINTING ) && ( pm->cmd.buttons & BUTTON_SPRINT ) )
			pm->ps->weapFlags |= PWF_SPRINT_RELEASE;
		pm->ps->pm_flags &= ~(PMF_ADS | PMF_SPRINTING);
	}
}

/*
===============
BG_UpdateActivate

MW2's Player_UpdateActivate, run by the server after each command's Pmove and
never by the client. Use and use/reload are server buttons: a press that finds
nothing to use becomes PWF_USE_RELOAD, which the weapon reads on the next
command as a reload press (PM_Weapon). The bit lives for that one command: it
is cleared here every time, and set again while the button is held, because a
press that used nothing is never "done". A press over a hold-to-use usable is
held for it, and released early it asks for the reload instead.

The client never sets the bit. It learns it from the snapshot, like any other
field, and its own commands consume it.
===============
*/
void BG_UpdateActivate( playerState_t *ps, bg_activate_t *use, int buttons,
	qboolean holdUsable, qboolean usedAtOnce ) {
	const int useButtons = BUTTON_USE | BUTTON_USE_RELOAD;
	int old = use->buttons, latched;
	if ( !use->done ) old &= ~useButtons;
	if ( !(buttons & useButtons) ) use->done = qfalse;
	latched = buttons & ~old;
	ps->weapFlags &= ~PWF_USE_RELOAD;
	if ( use->hold && (old & BUTTON_USE_RELOAD) && !(buttons & BUTTON_USE_RELOAD) ) {
		ps->weapFlags |= PWF_USE_RELOAD;
	} else {
		qboolean used = qfalse;
		if ( latched & useButtons ) {
			// MW2's Player_ActivateCmd takes a press made while sprinting, or
			// while equipment is coming out or going, and does nothing with it:
			// no use, no hold, no reload, and none while it stays held. The
			// gun's return after a throw (MW2's OFFHAND_END) is not refused.
			qboolean busy = (ps->pm_flags & PMF_SPRINTING) || BG_OffhandOut( ps );
			use->hold = holdUsable && !busy;
			used = busy || holdUsable || usedAtOnce;
		}
		if ( use->hold || used ) use->done = qtrue;
		else if ( latched & BUTTON_USE_RELOAD ) ps->weapFlags |= PWF_USE_RELOAD;
	}
	// A released press holds nothing. (CoD4 keeps its hold entity until the
	// next press, which marks the idle button "done" and lets the next held
	// press ask for its reload only once.)
	if ( !(buttons & useButtons) ) use->hold = qfalse;
	use->buttons = buttons;
}

/*
===============
PM_DesiredWeapon

What the player wants in their hands this command. Normally that is whatever the
client selected (cmd.weapon, which weapnext toggles between the two slots), but
a latched melee or equipment press requests that instead.

A tap is enough: once a special weapon is out we keep requesting it until it has
finished its swing/throw, then fall back to cmd.weapon - which is still pointing
at the slot weapon, so the gun comes back on its own.

This only chooses a NUMBER. The switch itself still goes through
PM_BeginWeaponChange unchanged, so a holster always stamps a real drop time
and the NAC is untouched. What puts nothing down - the knife, coming out on
its press and going after its meleeTime, and equipment pulled straight out -
stamps no holster at all, rather than a zero one.
===============
*/
// MW2's CheckForChangeWeapon refuses every melee and offhand state, the gun's
// quick raise after one included. So while a quick action is latched it wants
// its knife or equipment, and once that has fired, the gun it left: a slot
// asked for meanwhile waits until that gun is fully drawn (the latch clears
// on the ready boundary), then its ordinary holster starts on the next command
// (step 1 holds it on the boundary itself, pml.recoveryEnds).
static int PM_DesiredWeapon( void ) {
	int special = PM_ActionWeapon();
	// MW2's OffHandEnd with no gun leaves none (weapon 0): a quick action
	// that left an empty hand comes back to one.
	if ( ( pm->ps->weaponAction & WA_LEFT_EMPTY ) &&
	     ( pm->ps->weaponAction & ( WA_RETURNING | WA_RECOVERING | WA_FIRED ) ) ) return WP_NONE;
	if (pm->ps->weaponAction & (WA_RETURNING | WA_RECOVERING | WA_FIRED)) return BG_ActiveSlotWeapon(pm->ps);
	// Nothing leaves early: step 1 holds the holster until the knife or
	// grenade's lock has run out.
	if ( special != WP_NONE && (pm->ps->stats[STAT_WEAPONS] & (1 << special)) ) {
		return special;
	}
	// A slot command sent before the client saw that slot's pickup names the
	// gun just dropped, so it names no gun the player has: MW2's
	// CheckForChangeWeapon ignores it, a running drop runs on, and one that
	// ends meanwhile leaves the hand empty (its FinishWeaponChange takes an
	// unowned selection as weapon 0) until the selection catches up, about a
	// round trip, as MW2's select hand-off does.
	if ( !BG_SlotCommandCurrent( pm->ps, pm->cmd.weapon ) ) return WP_NONE;
	return BG_RequestedWeapon(pm->ps, pm->cmd.weapon);
}

static int PM_DesiredSlot(void) {
	if ((pm->ps->weaponAction & (WA_RETURNING | WA_RECOVERING | WA_TYPE_MASK)) ||
		BG_IsActionWeapon(PM_DesiredWeapon()) || !BG_SlotCommandCurrent(pm->ps, pm->cmd.weapon))
		return pm->ps->stats[STAT_ACTIVE_SLOT];
	return BG_RequestedSlot(pm->ps, pm->cmd.weapon);
}

/*
===============
PM_BeginWeaponChange

Always stamps the real shared holster time. Changing to a faster destination
may shorten a drop already in progress; it never skips the drop. If a note
clears the lock in the same command, the drop finishes early on its own.

A change between the two firing modes of the gun in hand is MW2's alt switch
(PM_BeginWeaponChange 5760b2-576104, BG_IsAltSwitch 479b80): its drop is the
gun's altDropTime and its raise the new mode's altRaiseTime, and a sprinting
player gets the ordinary drop and raise instead. Nothing here knows the times:
MW2's data makes the drop 0, so step 3 finishes it on this command.
===============
*/
static void PM_BeginWeaponChange( int weapon ) {
	qboolean alt;

	// Only a quick action that left an empty hand is put down to none (MW2's
	// OffHandEnd with weapon 0); a gun is never lowered toward no gun, so an
	// unowned selection changes nothing (MW2's CheckForChangeWeapon).
	if ( weapon == WP_NONE && BG_IsActionWeapon( pm->ps->weapon ) ) {
		// the equipment's own drop, below
	} else if ( weapon <= WP_NONE || weapon >= WP_NUM_WEAPONS ) {
		return;
	} else if ( !( pm->ps->stats[STAT_WEAPONS] & ( 1 << weapon ) ) ) {
		return;
	}

	if ( pm->ps->weaponstate == WEAPON_DROPPING ) {
		// Already going down. If where we are going now has a quicker holster,
		// finish as that one (a ladder is no such place: it leaves a running
		// drop its time, PM_LadderKeepsDrop). Shortened only, never
		// lengthened. A drop a pickup's take
		// emptied keeps running to its end (MW2's BeginWeaponChange returns
		// for any drop before it looks at the weapon); only a quick action
		// asked for out of it takes its own time.
		if ( ( pm->ps->weapon != WP_NONE || BG_IsActionWeapon( weapon ) ) &&
		     pm->ps->weaponTime > BG_HolsterTime( pm->ps ) ) {
			pm->ps->weaponTime = BG_HolsterTime( pm->ps );
		}
		return;
	}

	// Nothing to put down: no gun in hand (MW2's weapon 0, after a pickup's
	// swap), or the knife, whose end MW2's MeleeEnd writes the gun's quick raise
	// straight over. The gun is simply drawn (MW2 stamps no drop for either).
	if ( ( pm->ps->weapon == WP_NONE || BG_QuickActionInPlace( pm->ps->weapon ) ) &&
	     !BG_IsActionWeapon( weapon ) ) {
		PM_FinishWeaponChange();
		return;
	}

	// The drop for equipment is MW2's OffHandInit, whose events the press
	// raised (PM_UpdateWeaponAction); it puts nothing else on the ring.
	if ( !BG_OffhandHeldToThrow( weapon ) ) {
		PM_AddEvent( EV_CHANGE_WEAPON );
	}
	// The kind of drop goes with it to its finish, which takes the kind of
	// raise from it. Another kind of draw's mark is left as it was.
	alt = !( pm->ps->pm_flags & PMF_SPRINTING ) && !BG_IsActionWeapon( weapon ) &&
		weapon != pm->ps->weapon && BG_BaseWeapon( weapon ) == BG_BaseWeapon( pm->ps->weapon ) &&
		PM_DesiredSlot() == pm->ps->stats[STAT_ACTIVE_SLOT];
	if ( alt ) {
		pm->ps->weaponDraw = WDRAW_ALT;
	} else if ( pm->ps->weaponDraw == WDRAW_ALT ) {
		pm->ps->weaponDraw = WDRAW_NORMAL;
	}
	// Read before the state flips: a raise's lock is not a drop to keep.
	pm->ps->weaponTime  = BG_HolsterTime( pm->ps );
	pm->ps->weaponstate = WEAPON_DROPPING;
	PM_StartTorsoAnim( TORSO_DROP );
	// MW2's drop (0x576096); a drop is quiet, so the next command lets it go
	PM_SetProneMoveOverride();
}


/*
===============
PM_FinishWeaponChange
===============
*/
static void PM_FinishWeaponChange( void ) {
	int		weapon;
	// MW2's FinishWeaponChange takes the kind of raise from the kind of drop
	// that ended (5765a8), not from the guns: an alt drop ends in the alt raise.
	qboolean alt = pm->ps->weaponstate == WEAPON_DROPPING && pm->ps->weaponDraw == WDRAW_ALT &&
		!( pm->ps->stats[STAT_LADDER] & LADDER_HOLSTER );

	weapon = PM_DesiredWeapon();
	if ( weapon < WP_NONE || weapon >= WP_NUM_WEAPONS ) {
		weapon = WP_NONE;
	}

	if ( !( pm->ps->stats[STAT_WEAPONS] & ( 1 << weapon ) ) ) {
		weapon = WP_NONE;
	}

	// Save the old instance before loading the new slot's working registers.
	// Quick actions keep the same slot; their ammo occupies separate entries.
	if (!BG_IsActionWeapon(weapon)) {
		BG_SelectSlot(pm->ps, PM_DesiredSlot());
		if (weapon != WP_NONE) {
			pm->ps->slotFlags[pm->ps->stats[STAT_ACTIVE_SLOT]] &= ~BG_GUN_ALTERNATE;
			if (weapon != BG_BaseWeapon(weapon))
				pm->ps->slotFlags[pm->ps->stats[STAT_ACTIVE_SLOT]] |= BG_GUN_ALTERNATE;
		}
	}
	pm->ps->weapon      = weapon;
	// No gun to draw: the hand stays empty and ready, as a pickup's take leaves
	// it, and no slot's first deployment is spent on it.
	if ( weapon == WP_NONE ) {
		pm->ps->weaponstate    = WEAPON_READY;
		pm->ps->weaponDraw     = WDRAW_NORMAL;	// no draw: the knife's kind ends here too
		pm->ps->weaponTime     = 0;
		pm->ps->weaponAnimTime = -1;
		pm->ps->pm_flags      &= ~PMF_PENDING_MAG;
		return;
	}
	BG_BeginWeaponDraw(pm->ps);
	if ( alt && !BG_IsActionWeapon( weapon ) ) {
		pm->ps->weaponDraw = WDRAW_ALT;
		pm->ps->weaponTime = BG_WeaponDrawTime( pm->ps );
	}
	// MW2's raise and OffHandPrepare stop a prone crawl (0x57627D, 0x577865):
	// a gun's raise only until the next command (it is quiet), a knife or an
	// offhand through its quick raise
	PM_SetProneMoveOverride();
	// An offhand's draw is its prepare, MW2's OffHandPrepare (5778e6): its
	// pullback, with the offhand as the parm.
	if ( BG_OffhandHeldToThrow( weapon ) ) {
		BG_AddPredictableEventToPlayerstate( EV_PREP_OFFHAND, weapon, pm->ps );
	}
}

// An alternate holster DESTINATION, not an alternate reload or swap. Leave the
// animation clock live until the ordinary note pass has run this command.
// Like any weapon change it waits for a latched quick action, the gun's quick
// raise after it included (PM_UpdateWeaponAction): the drop starts on the
// command after the latch clears, if the ladder is still held (MW2's change
// check, the ladder's branch included, refuses MELEE_END and OFFHAND_END on
// the command they end, 578bc9-578bf2; it starts from READY on the next). The
// knife's quick raise that ends under the held trigger's lock is READY to that
// check already (PM_WeaponTimeAdjust, 578b25-578b39), which takes READY with
// time and no delay (578c0a-578c47): the drop starts on that command.
//
// The holster is MW2's ladder drop, an ordinary weapon change to weapon 0
// with the command still naming the gun (CheckForChangeWeapon's ladder
// branch, 578c72-578c78 into 578c54-578c67: PM_BeginWeaponChange( pm, 0,
// quick )). So it is behind the change gate like a swap (578c0a-578c41,
// PM_WeaponChangeOpen): a ladder grabbed during a shot takes the gun on the
// shot's last command, not before, and leaves its action owed (the drop comes
// before the rechamber check, 44c4d7). It begins only on a command the weapon
// code finds the ladder held: MW2's PM_Weapon reads PMF_LADDER as the move
// left it, and a jump off on the grab's own command has cleared it by then
// (Jump_PushOffLadder, 56db85), so that command drops nothing. It ends only at
// weaponTime 0 (FinishWeaponChange on a ladder makes the weapon 0, 576388:
// WEAPON_LADDER), which the held trigger's lock never lets it reach
// (PM_LockGun). And it is the ladder's only while the ladder is held
// (PM_LadderLeft).
// Like every check of MW2's PM_Weapon it is not run while a burst is pending
// (44c444-44c4b3; pml.burstPending): a burst gun's other shots leave on the
// ladder, and the drop begins on the command the last one's time runs out, the
// burst cooldown's READY, which the gate takes (578c0a-578c47).
//
// A gun's drop already running on a command that finds the ladder held is not
// begun again: MW2's PM_BeginWeaponChange returns for any drop state before
// it looks at anything else (575f96-575fb1), so a swap's drop keeps the time
// and the kind it had. While the ladder is held it is the ladder's all the
// same: the branch returns before the double-tap cancel is reached (578c67
// before 578d00), so a command back on the gun in hand cancels nothing there,
// and its end is the ladder's empty hands (FinishWeaponChange with PMF_LADDER
// makes the weapon 0, 576388: WEAPON_LADDER), from which the gun the command
// names is raised when the ladder is left, on its ordinary raise. The lock
// asks it like any drop (the command names another gun unless it came back).
// Left before it ends it is the swap's drop again, with the time it has left
// (PM_LadderKeepsDrop reads the ladder each command; nothing is marked).
// Equipment's drop is none of this: MW2's offhand states are refused by the
// change check, the ladder's branch included (578bcf-578c04), and the grenade
// comes out on the ladder.
static qboolean PM_LadderKeepsDrop( void ) {
	return ( pm->ps->stats[STAT_LADDER] & LADDER_ATTACHED ) && !( pm->ps->stats[STAT_LADDER] & LADDER_HOLSTER ) &&
		pm->ps->weaponstate == WEAPON_DROPPING && !( pm->ps->weaponAction & WA_TYPE_MASK );
}

static qboolean PM_LadderWeapon( void ) {
	int state = pm->ps->stats[STAT_LADDER];
	if ( PM_LadderKeepsDrop() ) {
		return qtrue;
	}
	if ( (state & LADDER_ATTACHED) &&
		!( pm->ps->weaponAction & WA_TYPE_MASK ) && !pml.recoveryEnds && !pml.burstPending &&
		!(state & LADDER_HOLSTER) && pm->ps->weaponstate != WEAPON_LADDER && PM_WeaponChangeOpen() ) {
		pm->ps->stats[STAT_LADDER] |= LADDER_HOLSTER;
		pm->ps->weaponstate = WEAPON_DROPPING;
		pm->ps->weaponTime = BG_LADDER_DROP_TIME;
		pm->ps->pm_flags &= ~PMF_ADS;
		PM_StartTorsoAnim( TORSO_DROP );
	}
	if ( pm->ps->weaponstate == WEAPON_LADDER && !(state & LADDER_ATTACHED) ) {
		PM_FinishWeaponChange();
		return qtrue;
	}
	return (pm->ps->stats[STAT_LADDER] & LADDER_HOLSTER) ||
		pm->ps->weaponstate == WEAPON_LADDER;
}

/*
===============
PM_LadderLeft

A ladder's holster still going down, or hung under the held trigger's lock,
on a command that finds the ladder left. Nothing in MW2's drop remembers the
ladder: every command on it takes the ladder branch again, where
PM_BeginWeaponChange returns for a running drop (575f96-575fb1), and the first
command with PMF_LADDER clear does not take it (578c72-578c78). What is left is
an ordinary drop of the gun in hand: with the command still naming that gun
MW2's double-tap cancel makes it READY with no time on that command
(578d00-578d41, PM_Weapon_Idle 5777c7-5777d8), the cancel YY takes, with no
raise anywhere on it; with the command naming another gun the drop runs out
its time and raises that one (575f96, 57928c). So the mark goes here, before
any check of the command reads it, and the rest is the code a swap's drop has
already: an owed pump or bolt starts from that READY on that command (step 4d),
a held trigger fires (the lock was only the time), a knife pressed on it comes
out and equipment takes the drop.

The drop it leaves is no mode change either, whatever the gun's last draw was.
===============
*/
static void PM_LadderLeft( void ) {
	if ( !( pm->ps->stats[STAT_LADDER] & LADDER_HOLSTER ) || ( pm->ps->stats[STAT_LADDER] & LADDER_ATTACHED ) ) {
		return;
	}
	pm->ps->stats[STAT_LADDER] &= ~LADDER_HOLSTER;
	if ( pm->ps->weaponDraw == WDRAW_ALT ) {
		pm->ps->weaponDraw = WDRAW_NORMAL;
	}
}

/*
===============
PM_WeaponTimeRanOut

MW2's crossing: the command on which the state's weaponTime runs out
(PM_Weapon_WeaponTimeAdjust, 578914-578933). A shot with a fire clip runs out
on the command its clock reaches the open note (PM_ShotOver: MW2's fireTime),
its action on the command the clock reaches the clip's length (step 4c: MW2's
rechamberTime); anything else on the command its lock goes from above 0 to 0 or
below. A reload's segments end on their own clock and never meet the lock
(the reload began a new pull, PM_BeginReload), and the knife's draw is MW2's
meleeDelay, no weaponTime at all.
===============
*/
static qboolean PM_WeaponTimeRanOut( int oldTime ) {
	switch ( pm->ps->weaponstate ) {
	case WEAPON_RELOADING:
	case WEAPON_LADDER:
		return qfalse;
	case WEAPON_BOLTING:
		return pm->ps->weaponAnimTime >= 0 && pm->ps->weaponAnimTime >= BG_ActionLength( pm->ps );
	case WEAPON_FIRING:
		if ( pm->ps->weaponAnimSeq == ASEQ_FIRE && pm->ps->weaponAnimTime >= 0 &&
		     PM_ShotLength( pm->ps->weapon ) >= 0 ) {
			return PM_ShotOver();
		}
		break;
	case WEAPON_RAISING:
		if ( BG_QuickActionInPlace( pm->ps->weapon ) ) {
			return qfalse;
		}
		break;
	default:
		break;
	}
	return oldTime > 0 && pm->ps->weaponTime <= 0;
}

/*
===============
PM_LockGun

The gun MW2's held-trigger lock asks about (5789dd-578ae1): the gun in hand,
or, at the knife's end, the gun the knife was written over (MW2's knife is the
gun's own melee states, MELEE_FIRE). Equipment, the gun going down for it and
the gun's quick raise after it are MW2's offhand states, which it never locks
(578a94). The ladder's holster is asked like any other state: it is MW2's drop
to weapon 0 with the gun still in hand and still named by the command
(578c54-578c67), so the lock takes it and keeps it a drop (578b25-578b28).
===============
*/
static int PM_LockGun( void ) {
	int action = pm->ps->weaponAction & WA_TYPE_MASK;
	if ( BG_QuickActionInPlace( pm->ps->weapon ) ) {
		if ( pm->ps->weaponstate != WEAPON_FIRING || ( pm->ps->weaponAction & WA_LEFT_EMPTY ) ) {
			return WP_NONE;
		}
		return BG_ActiveSlotWeapon( pm->ps );
	}
	if ( BG_IsActionWeapon( pm->ps->weapon ) || action == WA_LETHAL || action == WA_TACTICAL ) {
		return WP_NONE;
	}
	return pm->ps->weapon;
}

/*
===============
PM_WeaponTimeAdjust

MW2's held trigger, against a press (PM_Weapon_WeaponTimeAdjust 5788b0,
5789dd-578b71), asked on the command a state's time runs out and before anything
else in the command. MW2's fire is a level test of the trigger (ShouldBeFiring
576cc0); what makes a gun fire once a pull is this lock. With the trigger down
(578a2b-578a52), the pull's shots all fired (ShotLimitReached 5769e0, counted
in weaponShotCount), the command still naming the gun (578abc-578aca) and a
round in its magazine (BG_GetAmmoInClip 43aad0, 578ad0-578ae1), the gun's time
becomes 1 (578ae6). The shot over and the knife's end leave the gun READY
(578b16-578b39), the action over leaves it READY as well (FinishRechamber
578b06-578b0f), and anything else keeps its state with the 1 (a raise
stays a raise, 578b25-578b28). The 1 runs out on the next command, which asks
again, so the gun does nothing for as long as the trigger stays down. A command
that asks with the trigger up ends the pull: its count goes back to 0
(578b51-578b67). Any crossing the lock does not take drops what the time
overshot by (578b71): MW2 never leaves a weaponTime below 0, and every state
that follows assigns its own whole time.

The ladder's holster is one of the states that keep their state with the 1: it
is MW2's drop to weapon 0, the gun still in hand (PM_LadderWeapon), and a drop
ends only at 0 (step 3 and the ladder's block; MW2's ProcessHand, 579474). So
it never ends, however long the trigger is held, and the gun stays in hand for
PM_LadderLeft to give back.

The lock is only ever that time, so whatever zeroes the time lets the gun
fire: YY's return, a grenade's, a change or a reload (MW2's PM_Weapon_Idle
and PM_BeginWeaponReload). An action's end is READY here, at the top of the
command, as MW2's FinishRechamber makes it, before any of the command's notes:
so a close note that crosses on this same command (the action's tail after it
no longer than the Pmove step: the SPAS's 18ms, at 24 command lengths from
26 to 64ms, or on a hitch) neither gives the lock away nor pays the action.
MW2's CheckForRechamber pays only a gun still RECHAMBERING (575abd-575acc),
and this one is READY, still owing it with its delay spent: it starts the
whole rechamber again from READY (575b07-575ba9), which is step 4d here, the
trigger still held. Its delay ran out all the same (578b7b), so the command
is still a delay command (PM_Weapon reads it before the lock).

A burst gun (fireType 2-, 3- or 4-Round Burst) meets MW2's cooldown first
(578939-5789cd): on the command its shot's time runs out with no burst pending
(BG_BurstFirePending: the pull's shots all fired, or the clip run dry), the
gun is READY with BG_BURST_FIRE_COOLDOWN on its time, whatever the trigger
does, and nothing else is asked. Between a burst's shots a burst is pending:
nothing is locked (the count is below its limit), nothing is reset (578b5e)
and the time is dropped to 0, so the fire test below fires the next shot. The
cooldown's own crossing, READY, is any other gun's: a trigger held since the
burst's first shot is locked, one let go ends the pull. A fresh press made
since the pull's first shot (PWF_PENDING_PULL, PM_UpdatePendingTriggerPull)
keeps the lock off (5789dd), and with the trigger down it ends the pull as a
release would (578b51-578b67): the next burst starts on that command.
===============
*/
static void PM_WeaponTimeAdjust( int oldTime ) {
	int gun;
	qboolean attack = ( pm->cmd.buttons & BUTTON_ATTACK ) != 0;
	qboolean pendingPull = ( pm->ps->weapFlags & PWF_PENDING_PULL ) != 0;

	if ( !PM_WeaponTimeRanOut( oldTime ) ) {
		return;
	}
	// The knife in WEAPON_FIRING is no shot of the gun's (MW2's MELEE_FIRE).
	if ( pm->ps->weaponstate == WEAPON_FIRING && !BG_IsActionWeapon( pm->ps->weapon ) &&
	     PM_BurstFireType( pm->ps->weapon ) && !BG_BurstFirePending( pm->ps ) ) {
		pm->ps->weaponTime = BG_BURST_FIRE_COOLDOWN;
		pm->ps->weaponstate = WEAPON_READY;
		return;
	}
	gun = PM_LockGun();
	if ( gun <= WP_NONE || gun >= MAX_WEAPONS || !attack || pendingPull ||
	     !BG_ShotLimitReached( PM_SlotFireType( gun ), pm->ps->weaponShotCount ) ||
	     BG_RequestedWeapon( pm->ps, pm->cmd.weapon ) != gun ||
	     BG_RequestedSlot( pm->ps, pm->cmd.weapon ) != pm->ps->stats[STAT_ACTIVE_SLOT] ||
	     !pm->ps->ammo[gun] ) {
		if ( ( !attack || pendingPull ) && !BG_BurstFirePending( pm->ps ) ) {
			pm->ps->weaponShotCount = 0;
		}
		// MW2's crossing drops what the time overshot by, in every state the
		// lock does not take (578b71): the state that follows starts its
		// whole time from 0. A raise's READY, the ladder's holster and a
		// released lock are left at 0, and equipment's prepare hands its
		// HOLD a 0 (OffHandHold zeroes it again, 577934), so the throw gets
		// its whole hold (the HOLD handler assigns it, 578f82).
		if ( pm->ps->weaponTime < 0 ) {
			pm->ps->weaponTime = 0;
		}
		return;
	}
	pm->ps->weaponTime = 1;
	switch ( pm->ps->weaponstate ) {
	case WEAPON_FIRING:
		if ( BG_QuickActionInPlace( pm->ps->weapon ) ) {
			// The knife's end: MW2 makes the gun under it READY there, with
			// none of MeleeEnd's quick raise.
			pm->ps->weapon = gun;
			pm->ps->weaponDraw = WDRAW_NORMAL;	// no draw: the knife's kind ends with it
			pm->ps->weaponAnimTime = -1;
			pm->ps->pm_flags &= ~PMF_PENDING_MAG;
			pm->ps->weaponAction &= ~( WA_TYPE_MASK | WA_FIRED | WA_RETURNING | WA_RECOVERING );
			PM_StartTorsoAnim( TORSO_STAND );
		}
		// The shot keeps its clock at the open note, where step 4d starts
		// the action from this READY on this same command (MW2's
		// CheckForRechamber, 575b07-575ba9: READY, no weaponDelay).
		pm->ps->weaponstate = WEAPON_READY;
		break;
	case WEAPON_BOLTING:
		// The action's end: MW2's FinishRechamber (578b06-578b0f), the action
		// over before any note of this command could run. One that still owes
		// it (its close note on this same command) works it again from step 4d.
		pm->ps->weaponstate = WEAPON_READY;
		pm->ps->weaponAnimTime = -1;
		break;
	case WEAPON_RAISING:
		// The gun's quick raise after the knife is MW2's MELEE_END.
		if ( ( pm->ps->weaponAction & WA_TYPE_MASK ) == WA_MELEE ) {
			pm->ps->weaponstate = WEAPON_READY;
			PM_StartTorsoAnim( TORSO_STAND );
		}
		break;
	default:
		break;
	}
}

/*
===============
PM_UpdatePendingTriggerPull

MW2's PM_Weapon_UpdatePendingTriggerPull (576ad0), run each command just before
the time step (44c40a): with a burst gun (576ae9-576af1), a trigger that is
down on this command and was up on the last (pm->oldcmd, 576b1f-576b27) is a
pending pull (576b29). It asks about MW2's ps->weapon, which its knife and its
offhands never replace: the gun in hand here, or the slot's gun under the knife
or equipment. With no gun there is nothing to latch (576ad3-576adb): an empty
hand, and the gun the ladder has put away (MW2's ladder drop ends at weapon 0).
Nothing but the first shot of a pull ever clears it (PM_Weapon's shot count):
not a reload, a change, the knife, equipment, a sprint or a ladder.
===============
*/
static void PM_UpdatePendingTriggerPull( qboolean attackBefore ) {
	int gun = pm->ps->weapon;

	if ( BG_IsActionWeapon( gun ) ) {
		gun = ( pm->ps->weaponAction & WA_LEFT_EMPTY ) ? WP_NONE : BG_ActiveSlotWeapon( pm->ps );
	}
	if ( gun <= WP_NONE || pm->ps->weaponstate == WEAPON_LADDER || !PM_BurstFireType( gun ) ) {
		return;
	}
	if ( ( pm->cmd.buttons & BUTTON_ATTACK ) && !attackBefore ) {
		pm->ps->weapFlags |= PWF_PENDING_PULL;
	}
}


/*
==============
PM_TorsoAnimation

==============
*/
static void PM_TorsoAnimation( void ) {
	// The READY command between a shot and its owed action (step 4f) keeps the
	// attack torso, as the action after it does: the Quake 3 torso is Peace's
	// picture, and it leaves the attack pose when the whole cycle is over.
	if ( pm->ps->weaponstate == WEAPON_READY && !BG_ShotAwaitsAction( pm->ps ) ) {
		if ( pm->ps->weapon == WP_GAUNTLET ) {
			PM_ContinueTorsoAnim( TORSO_STAND2 );
		} else {
			PM_ContinueTorsoAnim( TORSO_STAND );
		}
		return;
	}
}


/*
==============
PM_CheckSprint

Sets or clears PMF_SPRINTING every Pmove step, as MW2's PM_UpdateSprint:
  - a press of BUTTON_SPRINT starts a sprint, unless the button is still
    down from a sprint it started or ended (MW2's sprintButtonUpRequired)
  - a sprint latches: it goes on with the button let go or held, and a
    fresh press ends it (PC MW2)
  - MW2's sprint-ending conditions end one and keep one from starting:
    ladder, a quick action, the trigger, aiming, a reload or use/reload
    button, the knife or equipment buttons, holding jump, too little
    forward, deep water, running out of sprint time; a crouch or prone bit
    ends one but does not keep one from starting, which needs room to stand
    (PM_CheckDuck stands the player up right after, MW2's 0x570B7B)
  - MW2's sprint time: BG_SPRINT_TIME of it, used while sprinting and
    refilled 1:1 while not; a start needs more than BG_SPRINT_MIN_TIME left
  - on the ground or in the air alike (MW2)

It runs before the stance and the move, as MW2's PmoveSingle runs
PM_UpdateSprint (0x574A26), so it reads what the last command left (the
ladder, the stance, the jump, the weapon) with this command's buttons and
moves, and this command already moves with what it decides. ADS is cleared
on sprint entry. PM_Weapon orders the timed sprint posture against reload
notes so the same-frame completion rules still apply.
==============
*/
static void PM_CheckSprint( void ) {
	qboolean held = ( pm->cmd.buttons & BUTTON_SPRINT ) != 0;
	qboolean sprinting = ( pm->ps->pm_flags & PMF_SPRINTING ) != 0;
	qboolean quick = ( pm->ps->weaponAction & WA_TYPE_MASK ) || BG_IsActionWeapon( pm->ps->weapon );
	qboolean blocked, ended, wantSprint;

	// The sprint time: the last command was sprinted or rested, counted in this
	// command's time, as MW2 measures its sprint from the start command's
	// serverTime (0x56EEFA-0x56EF09): a sprint started with L left moves
	// ceil(L / msec) commands. Spent, the sprint ends like any other and its
	// held button waits to come up.
	if ( sprinting ) {
		pm->ps->sprintUsed += pml.msec;
		if ( pm->ps->sprintUsed > BG_SPRINT_TIME ) pm->ps->sprintUsed = BG_SPRINT_TIME;
	} else if ( pm->ps->sprintUsed > 0 ) {
		pm->ps->sprintUsed -= pml.msec;
		if ( pm->ps->sprintUsed < 0 ) pm->ps->sprintUsed = 0;
	}

	// MW2's sprint-ending conditions: they end a sprint and keep one from
	// starting. The trigger counts (the gun fires once it is back up), and so
	// do the aim button, a reload press, use/reload's included, the knife and
	// equipment buttons whether or not anything comes out, holding jump
	// (PM_CheckJump clears a held jump's upmove, PMF_JUMP_HELD keeps it), and
	// pushing forward less than MW2's player_sprintForwardMinimum.
	// MW2 has no ground test: a sprint goes on and can start in the air (its
	// speed waits for the ground, PM_CmdScale). MW2 has no swimming; deep water
	// ends a sprint like the rest. A prone crawl stop counts as no forward
	// (pml.forwardmove).
	blocked = ( pm->ps->stats[STAT_LADDER] & LADDER_ATTACHED ) ||
	        ( pm->cmd.buttons & ( BUTTON_ATTACK | BUTTON_ADS | BUTTON_RELOAD | BUTTON_USE_RELOAD |
	                              BUTTON_MELEE | BUTTON_LETHAL | BUTTON_TACTICAL ) ) ||
	        pm->cmd.upmove > 0 || ( pm->ps->pm_flags & PMF_JUMP_HELD ) ||
	        pml.forwardmove <= BG_SPRINT_FORWARD_MINIMUM || pm->waterlevel > 1 ||
	        pm->ps->sprintUsed >= BG_SPRINT_TIME;
	// MW2's start gate (0x56ED10, mask 0xCC35) takes no stance bit, so a
	// toggled crouch or prone can start a sprint; its end gate (0x56ED80,
	// 0xCF35) adds the crouch and prone bits, so a stance still asked for on
	// the next command ends it.
	ended = blocked || ( pm->cmd.buttons & ( BUTTON_CROUCH | BUTTON_PRONE ) );

	// PWF_SPRINT_RELEASE: the button has stayed down since it started this
	// sprint or a sprint ended under it, and only letting it go clears it -
	// MW2's previous-buttons test and its sprintButtonUpRequired in one bit.
	// So a sprint never needs its button held, a fresh press ends it, and a
	// sprint ended under the button waits for it to come up.
	if ( !held ) {
		pm->ps->weapFlags &= ~PWF_SPRINT_RELEASE;
	} else if ( sprinting ) {
		if ( !( pm->ps->weapFlags & PWF_SPRINT_RELEASE ) ) {
			ended = qtrue;
		}
		pm->ps->weapFlags |= PWF_SPRINT_RELEASE;
	}

	// A quick action, knife or equipment, ends a sprint and keeps one from
	// starting - except that MW2's start gate skips that test in the air after
	// a jump. Such a sprint lasts one command (PM_UpdateWeaponAction ends it, as
	// MW2's end gate does the next), and its held button then waits to come up.
	// Out of a crouch or prone it needs room to stand (MW2's PM_CanStand,
	// 0x56EDE0); PM_CheckDuck, next, stands the player up on the spot
	// (PM_StanceForceStand, before the move): the client's stance is reset
	// before its next command, which would otherwise ask for the stance again
	// and end the sprint.
	if ( sprinting ) {
		wantSprint = !ended && !quick;
	} else {
		wantSprint = held && !blocked && ( !quick || pm->ps->jumpLand < 0 ) &&
		             !( pm->ps->weapFlags & PWF_SPRINT_RELEASE ) &&
		             BG_SPRINT_TIME - pm->ps->sprintUsed > BG_SPRINT_MIN_TIME &&
		             ( !( pm->ps->pm_flags & ( PMF_DUCKED | PMF_PRONE ) ) || PM_StanceFits( DEFAULT_HEIGHT ) );
		if ( wantSprint ) {
			pm->ps->weapFlags |= PWF_SPRINT_RELEASE;
		}
	}

	if ( wantSprint ) {
		pm->ps->pm_flags |= PMF_SPRINTING;
		pm->ps->pm_flags &= ~PMF_ADS;
	} else {
		pm->ps->pm_flags &= ~PMF_SPRINTING;
	}

	// Deliberately does NOT touch the weapon here. Lowering the gun into the
	// sprint carry is a timed weapon action and belongs in PM_Weapon, where it
	// is ordered against the animation notes - cancelling the reload from here
	// would kill the mag-in note before it could ever fire.
}

// Physical aim eligibility, independent of the input buttons. Pmove evaluates
// this before weapon transitions; presentation consumes that calculated flag
// before distinguishing a voluntary aim release from a forced interruption.
//
// Listed as "what physically stops you aiming" rather than "only when READY".
// The whitelist version was too strict: any state the weapon got stuck in
// silently disabled aiming with no way to see why.
//
// Reloading IS blocked, and that is correct - you should never be able to aim
// through a reload. The ZOOMload trick is not this rule being relaxed; it is a
// client/server desync where the reload animation starts on the client and the
// server never agrees one is happening, so there is no reload here to aim
// through. It is a network artefact, not a permission, and must not be
// reproduced by loosening this gate.
//
// The sprint's own weapon states do not stop aim: the aim button ends the
// sprint (PM_CheckSprint, first) and aim starts that same command while the gun
// comes out of the carry, as MW2's ADS check never tests them. The sprint-out
// still holds the trigger.
qboolean BG_CanAimDownSights( const playerState_t *ps ) {
	return ps->weapon != WP_NONE &&	// an empty hand has nothing to aim
		!(ps->weaponAction & WA_TYPE_MASK) &&
		!BG_IsActionWeapon(ps->weapon) &&
		!(ps->stats[STAT_LADDER] & LADDER_ATTACHED) &&
		ps->weaponstate != WEAPON_LADDER &&
		!(ps->pm_flags & PMF_SPRINTING) &&
		ps->weaponstate != WEAPON_RELOADING &&
		ps->weaponstate != WEAPON_DROPPING &&
		ps->weaponstate != WEAPON_RAISING;
}

/*
==============
PM_CheckADS

Sets or clears PMF_ADS. ADS is active while BUTTON_ADS is held and
the player is not sprinting, reloading, or in a raise or drop, and
not holding the sprint button with an unscoped gun.
==============
*/
static void PM_CheckADS( void ) {
	qboolean canADS;

	// The buttons are tested here; what physically stops aim is shared with
	// presentation (BG_CanAimDownSights).
	//
	// MW2: holding the sprint button keeps a gun from aiming, except a scoped
	// one, where MW2's shared sprint key holds breath instead. A sprint never
	// needs its button held (PM_CheckSprint), so only a held press stops aim.
	// It is a button, not a physical state, so presentation eases it out like
	// letting go of aim.
	canADS = ( pm->cmd.buttons & BUTTON_ADS ) &&
	         !( ( pm->cmd.buttons & BUTTON_SPRINT ) && !BG_WeaponScopeOverlay( pm->ps->weapon ) ) &&
	         BG_CanAimDownSights( pm->ps );

	// MW2's prone aim (PM_UpdateAimDownSightFlag 0x4BDDC0): lying down with an
	// unscoped gun, an aim held since the command before does not start while
	// crawling, and an aim stops the crawl (PMF_PRONEMOVE_OVERRIDDEN, read by
	// the next command). A scoped gun aims and crawls. As MW2's, it reads the
	// stance the last command left: PM_CheckDuck comes after.
	if ( canADS && ( pm->ps->pm_flags & PMF_PRONE ) && !PM_UsingSniperScope() ) {
		if ( BG_PREVCMD_ADS( pm->ps ) && ( pml.forwardmove || pml.rightmove ) ) {
			canADS = qfalse;
		} else {
			pm->ps->pm_flags |= PMF_PRONEMOVE_OVERRIDDEN;
		}
	}

	if ( canADS ) {
		pm->ps->pm_flags |= PMF_ADS;
	} else {
		pm->ps->pm_flags &= ~PMF_ADS;
	}
}

/*
==============
PM_Weapon

Generates weapon events and modifes the weapon counter
==============
*/
static void PM_Weapon( void ) {
	int		addTime;
	int		oldElapsed;
	int		oldWeaponTime;
	int		heldBefore;
	qboolean attackBefore;
	qboolean ladderWeapon;
	qboolean reload;
	qboolean chamberClosed = qfalse;
	qboolean reloadSettled = qfalse;
	qboolean paid = qfalse;
	qboolean actionEnded = qfalse;
	qboolean yyReturned = qfalse;
	int buttons = (pm->ps->pm_flags & PMF_FROZEN) ? pm_rawButtons : pm->cmd.buttons;
	qboolean selectorPress = (pm->cmd.buttons & BUTTON_SELECTFIRE) && !(pm->ps->weapFlags & PWF_SELECTOR_HELD);

	if (buttons & BUTTON_SELECTFIRE) pm->ps->weapFlags |= PWF_SELECTOR_HELD;
	else pm->ps->weapFlags &= ~PWF_SELECTOR_HELD;

	// don't allow attack until all buttons are up
	if ( pm->ps->pm_flags & PMF_RESPAWNED ) {
		return;
	}

	// ignore if spectator
	if ( pm->ps->persistant[PERS_TEAM] == TEAM_SPECTATOR ) {
		return;
	}

	// check for dead player
	if ( pm->ps->stats[STAT_HEALTH] <= 0 ) {
		pm->ps->weapon = WP_NONE;
		return;
	}
	if ( pm->ps->pm_flags & PMF_FROZEN ) {
		// A frozen command holds nothing and reloads nothing: a hold neither
		// counts nor, its button let go, reloads (the mask would read a held
		// button as one let go, and a reload tap). A hold let go is over.
		if ( !( pm_rawButtons & ( BUTTON_RELOAD | BUTTON_USE_RELOAD | BUTTON_USE ) ) ) {
			pm->ps->pickupHeld = 0;
			pm->ps->pickupTime = 0;
		}
		reload = qfalse;
	} else {
		reload = BG_UpdateWeaponPickup(pm->ps, &pm->cmd, pm->pickupItem, pml.msec);
	}
	// The server's use/reload request is a reload press (BG_UpdateActivate).
	// Like MW2's reload check, a quick action does not read it at all, from the
	// press to the end of the recovery draw; everywhere else it is taken now,
	// and a gun that cannot reload yet simply drops it.
	// Nor is it read while a burst is under way: MW2's PM_Weapon runs no
	// reload check then (44c444-44c4b3), and that check is the only place
	// its Pmove reads or clears the bit (PM_Weapon_CheckForReload,
	// 5786e3-5786f6), so a pending burst leaves the bit exactly as it found
	// it, for the first command after the burst's last shot to take.
	// (BG_BurstFirePending answers here as it will after the time step, which
	// changes neither the gun nor its magazine and zeroes the count only when
	// no burst is pending.) A reload press of the weapon's own is not read
	// either (the same check's button test, 5786cd): asked again on every
	// command, it is taken once the burst's last shot has left if it is still
	// down then.
	if ( BG_BurstFirePending( pm->ps ) ) {
		reload = qfalse;
	} else
	if ( (pm->ps->weapFlags & PWF_USE_RELOAD) && !(pm->ps->weaponAction & WA_TYPE_MASK) ) {
		pm->ps->weapFlags &= ~PWF_USE_RELOAD;
		reload = qtrue;
	}
	// MW2 asks a reloading gun nothing, even when its reload ends on this
	// command: its reload's last command ends READY and fires nothing
	// (PM_Weapon_StateSwitch, 579246), and a held trigger fires on the command
	// after. Peace's own rule: the trigger may fire on that command, so a held
	// trigger and reload alternate. (A held trigger also stops MW2's segmented
	// reload at the end of the segment it is in: PM_AdvanceReloadSegments.)
	if ( pm->ps->weaponstate == WEAPON_RELOADING ) {
		reload = qfalse;
	}

	// check for item using
	if ( (pm->cmd.buttons & BUTTON_USE_HOLDABLE) &&
		!(pm->ps->stats[STAT_LADDER] & (LADDER_ATTACHED | LADDER_HOLSTER)) &&
		pm->ps->weaponstate != WEAPON_LADDER ) {
		if ( ! ( pm->ps->pm_flags & PMF_USE_ITEM_HELD ) ) {
			if ( bg_itemlist[pm->ps->stats[STAT_HOLDABLE_ITEM]].giTag == HI_MEDKIT
				&& pm->ps->stats[STAT_HEALTH] >= (pm->ps->stats[STAT_MAX_HEALTH] + 25) ) {
				// don't use medkit if at max health
			} else {
				pm->ps->pm_flags |= PMF_USE_ITEM_HELD;
				PM_AddEvent( EV_USE_ITEM0 + bg_itemlist[pm->ps->stats[STAT_HOLDABLE_ITEM]].giTag );
				pm->ps->stats[STAT_HOLDABLE_ITEM] = 0;
			}
			return;
		}
	} else {
		pm->ps->pm_flags &= ~PMF_USE_ITEM_HELD;
	}


	// --- two clocks ---------------------------------------------------------
	// Anim elapsed counts UP and is what notes fire off. Busy weaponTime counts
	// DOWN and is only a fire / holster lock. They are deliberately independent:
	// mag-in zeroes the lock without touching elapsed, so the settle note still
	// arrives at its own time.
	oldElapsed = pm->ps->weaponAnimTime;
	oldWeaponTime = pm->ps->weaponTime;

	// Reload and fire/bolt actions advance the animation clock. The
	// note runner below deliberately does NOT gate on weaponstate: step 1 may
	// have already flipped us to DROPPING and the mag-in note still has to land.
	if ( ( pm->ps->weaponstate == WEAPON_RELOADING ||
	       pm->ps->weaponstate == WEAPON_FIRING ||
	       pm->ps->weaponstate == WEAPON_BOLTING ) &&
	     pm->ps->weaponAnimTime >= 0 ) {
		pm->ps->weaponAnimTime += pml.msec;		// no clamp - overshoot carries
		// ...but not from the shot into the action. MW2's shot ends READY on
		// its last command (ShouldBeFiring, 576d99-576da3) and its rechamber
		// starts only from READY, on the command after (CheckForRechamber,
		// 575b77-575ba9), so nothing of the action can happen on the shot's
		// last command, whatever takes the gun there. The action here is the
		// rest of the fire clip: the shot's clock stops at the open note, step
		// 4f leaves the gun READY there, and step 4d starts the action from
		// that note on a later command.
		if ( pm->ps->weaponstate == WEAPON_FIRING && pm->ps->weaponAnimSeq == ASEQ_FIRE ) {
			int shot = PM_ShotLength( pm->ps->weapon );
			if ( shot >= 0 && pm->ps->weaponAnimTime > shot ) {
				pm->ps->weaponAnimTime = shot;
			}
		}
	}
	if ( pm->ps->weaponTime > 0 ) {
		pm->ps->weaponTime -= pml.msec;
	}
	// Only a reload is ever asked to stop (MW2's two INTERUPT states are
	// reload states): whatever took the gun out of one ended the request, and
	// the delay it took or re-armed (MW2's weaponDelay is a reload's only in a
	// reload state).
	if ( pm->ps->weaponstate != WEAPON_RELOADING ) {
		pm->ps->weapFlags &= ~( PWF_RELOAD_INTERRUPT | PWF_RELOAD_TOOK_DELAY );
		pm->ps->reloadSettleClock = 0;
	}

	// MW2 counts a cooking grenade down here, after the timers and before
	// any of its checks, and a command it ends is over (PM_UpdateGrenadeThrow,
	// 44c3f7). That command's buttons are still the last ones the next command
	// compares with, as MW2's oldcmd always is.
	if ( PM_UpdateGrenadeThrow() ) {
		pm->ps->weaponAction = ( pm->ps->weaponAction & ~( WA_HELD_MASK | WA_SWAP_HELD | WA_ATTACK_HELD ) ) |
			( PM_HeldActionButtons() << WA_HELD_SHIFT ) |
			( ( pm->cmd.buttons & BUTTON_WEAPON_SWAP ) ? WA_SWAP_HELD : 0 ) |
			( ( pm->cmd.buttons & BUTTON_ATTACK ) ? WA_ATTACK_HELD : 0 );
		return;
	}

	// MW2's held-trigger lock, decided here, after the timers and before any
	// check of the command (PM_Weapon_WeaponTimeAdjust, 44c42b). A burst gun's
	// pending pull is latched just before it (44c40a).
	attackBefore = ( pm->ps->weaponAction & WA_ATTACK_HELD ) != 0;
	PM_UpdatePendingTriggerPull( attackBefore );
	// MW2 latches its delayedAction in the same call, after the timers and
	// before every check (44c42b), so its checks see the delay of the state
	// they found. It is MW2's own counter, run out whatever the lock did to the
	// state (578b7b, after the lock): Peace's delays are on the anim clock,
	// which the lock's end of an action stops, so it is read before the lock.
	pml.delayedAction = PM_WeaponDelayEnds( oldElapsed );
	// The debt MW2's reload check finds (needsRechamber): its hand step pays it
	// after every check of the command, and step 4 here after the transitions.
	pml.actionOwed = pm->ps->weapon > WP_NONE && pm->ps->weapon < MAX_WEAPONS &&
		( pm->ps->stats[STAT_UNCHAMBERED] & ( 1 << pm->ps->weapon ) ) != 0;
	PM_WeaponTimeAdjust( oldWeaponTime );
	// The ladder left with its holster unfinished: an ordinary drop from here,
	// before any check reads it (MW2's change check finds no PMF_LADDER, 578c72).
	PM_LadderLeft();

	heldBefore = ( pm->ps->weaponAction & WA_HELD_MASK ) >> WA_HELD_SHIFT;
	// Whether a burst is under way is asked once, after the time step and
	// before the checks (44c444-44c4b3): while one is, MW2 runs none of them.
	// No knife or equipment starts (PM_UpdateWeaponAction), no ladder holster
	// (below), no weapon change (step 1), no sprint posture (1b) and no
	// reload (neither the use/reload bit nor the reload button is read, at
	// the top, and an empty magazine is no pending burst): whatever was asked
	// waits for the burst's last shot, and a press let go before then is
	// lost. (YY's cancel, part of MW2's change
	// check, needs a drop under way, and no drop begins or counts a shot
	// while a burst is pending.) The sprint's flag, speed and meter are not
	// weapon checks and run on (PM_CheckSprint). No burst gun has a fire
	// clip, so step 4f never meets a burst.
	pml.burstPending = BG_BurstFirePending( pm->ps );
	PM_UpdateWeaponAction();
	// The ladder's holster is MW2's change check too (its ladder branch,
	// 578c72): a burst under way holds its start back (PM_LadderWeapon), and
	// the burst plays out on the ladder. One already going down, or down, is
	// the ladder's.
	ladderWeapon = PM_LadderWeapon();

	// The requested destination came back to the gun still in our hands.
	// Cancel the unfinished holster, without inserting a new deploy or delay.
	// Ladder holsters and latched quick actions have their own destinations.
	if ( !ladderWeapon && pm->ps->weaponstate == WEAPON_DROPPING &&
		pm->ps->weapon != WP_NONE && !BG_IsActionWeapon( pm->ps->weapon ) &&
		PM_DesiredWeapon() == pm->ps->weapon &&
		PM_DesiredSlot() == pm->ps->stats[STAT_ACTIVE_SLOT] ) {
		pm->ps->weaponstate = WEAPON_READY;
		pm->ps->weaponTime = 0;
		pm->ps->weaponAnimTime = -1;
		pm->ps->pm_flags &= ~PMF_PENDING_MAG;
		PM_StartTorsoAnim( TORSO_STAND );
		// Continue into the normal fire gate this command. Chamber debt, ammo
		// and ladder rules remain authoritative. The sprint pose waits for the
		// next command: MW2's double-tap cancel is in its change check
		// (578d00-578d41), which runs after its sprint check (44c4ca, 44c4d7),
		// and that check refused the drop it found (5780c6).
		yyReturned = qtrue;
	}

	// 1. Weapon change ALWAYS stamps a real holster first. MW2 begins none for
	//    a frozen player with a gun in hand (CheckForChangeWeapon, 578cbf); a
	//    swap already going down finishes, and so does a knife or grenade
	//    already asked for, which are no weapon change in MW2. Nor on the
	//    command the return from a knife or equipment ends, the gun's quick
	//    raise or, after equipment, an empty hand's one command
	//    (pml.recoveryEnds): MW2's change
	//    check refuses MELEE_END and OFFHAND_END whatever their time
	//    (578bc9-578bf2), so a swap queued behind it begins from READY on the
	//    next command; equipment pressed on that command is no weapon change and
	//    comes out.
	if ( !ladderWeapon && !pml.burstPending && PM_WeaponChangeOpen() &&
	     !( ( pm->ps->pm_flags & PMF_FROZEN ) && pm->ps->weapon != WP_NONE &&
	        !BG_IsActionWeapon( pm->ps->weapon ) && !( pm->ps->weaponAction & WA_TYPE_MASK ) ) &&
	     !( pml.recoveryEnds && !( pm->ps->weaponAction & WA_TYPE_MASK ) ) ) {
		int want = PM_DesiredWeapon();
		if ( want != pm->ps->weapon || PM_DesiredSlot() != pm->ps->stats[STAT_ACTIVE_SLOT] ) {
			PM_BeginWeaponChange( want );
		}
	}
	// An empty hand has nothing to fire, reload or lower; only equipment
	// going out of it (DROPPING) carries on to finish.
	if ( pm->ps->weapon == WP_NONE && pm->ps->weaponstate != WEAPON_DROPPING ) {
		return;
	}

	// 1b. Sprint posture. Lowering into and rising out of the sprint carry are
	//     timed weapon actions that ALWAYS stamp a real per-weapon time, exactly
	//     like a holster. Stamped here - before the notes - so the mag-in note
	//     can take the lock away in the same command. Nothing here knows that is
	//     possible; it just stamps honestly and lets step 3b notice.
	//     This is MW2's PM_Weapon_CheckForSprint (578060): no sprint pose out
	//     of the shot or the action (FIRING 6, RECHAMBERING 7), nor out of a
	//     raise or drop, so a switch resolves first. The sprint flag, its speed
	//     and its meter still run (PM_CheckSprint: MW2's start and end gates,
	//     56ED10/56ED80, never test those states).
	//     MW2's shot ends READY, owing its action, at the end of its last command
	//     (ShouldBeFiring, 576d99-576da3), and on the next the sprint check
	//     runs before the rechamber can start (575A30 starts it only from
	//     READY), so a sprint that is on then takes the READY gun first and
	//     the action stays owed; step 4d works all of it once the gun is back
	//     up. Here the shot's last command is the one its clock reaches the open
	//     note (PM_ShotOver): still FIRING, it does not lower; step 4f leaves
	//     it READY, and the command after lowers before step 4d. Once the action
	//     is under way the sprint waits: you run while it finishes, and the
	//     gun lowers on the command after step 4c ends it, already chambered. So
	//     no sprint lock is ever stamped while BOLTING, and the close note
	//     never has one to take away.
	//     A sprint on again during the sprint-out changes nothing (MW2's check
	//     does nothing while sprinting in SPRINT_RAISE, _LOOP or _DROP,
	//     5780f4-578107): the gun comes all the way up, and the command after
	//     the sprint-out ends lowers it again from READY. Nor does the command YY
	//     returns the gun lower it (its double-tap cancel comes after this
	//     check, 44c4d7).
	if ( !ladderWeapon && !yyReturned && pm->ps->weaponstate != WEAPON_DROPPING && pm->ps->weaponstate != WEAPON_RAISING &&
	     pm->ps->weaponstate != WEAPON_FIRING && pm->ps->weaponstate != WEAPON_BOLTING &&
	     !pml.burstPending ) {
		if ( pm->ps->pm_flags & PMF_SPRINTING ) {
			if ( pm->ps->weaponstate != WEAPON_SPRINT_IN &&
			     pm->ps->weaponstate != WEAPON_SPRINTING &&
			     pm->ps->weaponstate != WEAPON_SPRINT_OUT ) {
				pm->ps->weaponstate = WEAPON_SPRINT_IN;
				pm->ps->weaponTime  = BG_WeaponSprintInTime( pm->ps->weapon );
			}
		} else if ( pm->ps->weaponstate == WEAPON_SPRINT_IN ||
		            pm->ps->weaponstate == WEAPON_SPRINTING ) {
			pm->ps->weaponstate = WEAPON_SPRINT_OUT;
			pm->ps->weaponTime  = BG_WeaponSprintOutTime( pm->ps->weapon );
		}
	}

	// 2. Then the anim's notes run. Gated on the anim clock being live, not on
	//    weaponstate - step 1 may have just flipped us to DROPPING, and the
	//    reload's mag-in note still has to land on this command for the race to
	//    exist at all. MAG_IN zeroes the lock the holster just stamped.
	if ( pm->ps->weaponAnimTime >= 0 ) {
		chamberClosed = PM_RunWeaponNotes( oldElapsed, pm->ps->weaponAnimTime );
	}
	// 2b. The reload's delayed action on a gun that owes its pump or bolt lands
	//     like any note: the lock goes on that command, so a holster stamped in
	//     step 1 is spent and finishes in step 3. What it settles waits for
	//     step 4, with the fill.
	reloadSettled = PM_ReloadSettleCrossed( oldElapsed );
	if ( reloadSettled ) {
		pm->ps->weaponTime = 0;
	}
	// 2c. On any command a weapon delay runs out, MW2's state switch runs on
	//     whatever state its checks left, whatever its time (ProcessHand,
	//     579474), so a drop begun on it finishes on it: path A. The notes
	//     and the settle above have taken its lock already. The knife's draw
	//     has no note: it is MW2's meleeDelay, and equipment pressed on the
	//     command it ends (MW2's offhand check takes MELEE_INIT, 579086-579096;
	//     OffHandInit's quick drop, 578ea0-578ea6) is prepared on that command
	//     (OFFHAND_INIT's case, 5792c7 -> OffHandPrepare 577800), the knife
	//     never hitting. Nor has an empty hand's return from equipment, the
	//     one-command delay of MW2's OFFHAND_END with weapon 0 (577a1a-577a2a):
	//     equipment pressed on the command it runs out with a use hint is
	//     prepared on it, its empty hand's drop spent (with no hint it comes
	//     straight out and is in hand at once, PM_UpdateWeaponAction). So
	//     their drop's lock goes here, and step 3 finishes it.
	if ( pml.delayedAction && pm->ps->weaponstate == WEAPON_DROPPING ) {
		pm->ps->weaponTime = 0;
	}

	// Same finish-before-fill ordering as any holster. No knowledge of reload
	// timing: the shared note runner above is the only thing that can clear the
	// freshly stamped positive lock on the grab's command.
	if ( ladderWeapon ) {
		// the ladder's own holster, or a drop it found running (PM_LadderKeepsDrop)
		if ( pm->ps->weaponstate == WEAPON_DROPPING && pm->ps->weaponTime <= 0 ) {
			pm->ps->stats[STAT_LADDER] &= ~LADDER_HOLSTER;
			pm->ps->weaponstate = WEAPON_LADDER;
			pm->ps->weaponAnimTime = -1;
			pm->ps->pm_flags &= ~PMF_PENDING_MAG;
		}
		return;
	}

	// 3. A holster whose lock is already spent finishes NOW, this command, and
	//    returns - so the queued fill in step 4 is never reached. Nothing here
	//    knows what a NAC is; it is just a drop that had its lock taken away.
	if ( pm->ps->weaponstate == WEAPON_DROPPING && pm->ps->weaponTime <= 0 ) {
		PM_FinishWeaponChange();
		return;
	}

	// 3b. A sprint transition whose lock is already spent completes NOW and
	//     returns - so the queued fill below is never reached. Identical shape
	//     to the holster above: if the mag-in note cleared the lock this command,
	//     the lower-into-sprint collapses to nothing and the rounds are lost.
	//     The sprint-out returns too: MW2's SPRINT_DROP ends in its state
	//     switch (PM_Weapon_Idle, 0x5793D8 entry 25 -> 579279 -> 5777a0) and
	//     the command is over (5794b4-5794b6). Its rechamber check ran first and
	//     starts nothing out of SPRINT_DROP (575b77), and its auto reload
	//     refuses it (578872-57887a), so the shot, an owed pump or bolt and an
	//     empty magazine's reload all wait for the next command, from READY. A
	//     reload asked for on this command is taken: MW2's reload check runs
	//     before the switch and takes the sprint states (575e8e-575ea8).
	//     Either end leaves no time over: MW2's crossing drops what the time
	//     overshot by (WeaponTimeAdjust, 578b71), and the switch's
	//     Sprint_State_Loop and PM_Weapon_Idle zero it again (577f82,
	//     5777ce-5777d8).
	if ( pm->ps->weaponstate == WEAPON_SPRINT_IN && pm->ps->weaponTime <= 0 ) {
		pm->ps->weaponstate    = WEAPON_SPRINTING;
		pm->ps->weaponTime     = 0;
		pm->ps->weaponAnimTime = -1;			// any interrupted reload is gone
		pm->ps->pm_flags      &= ~PMF_PENDING_MAG;
		PM_StartTorsoAnim( TORSO_STAND );
		return;
	}
	if ( pm->ps->weaponstate == WEAPON_SPRINT_OUT && pm->ps->weaponTime <= 0 ) {
		pm->ps->weaponstate    = WEAPON_READY;
		pm->ps->weaponTime     = 0;
		// Releasing sprint before the lower-in finished leaves the abandoned
		// reload's clock parked at a stale positive value. It is inert (the
		// clock only advances while RELOADING, so no note can cross), but park
		// it at idle so the only live anim clock is one we are actually playing.
		pm->ps->weaponAnimTime = -1;
		pm->ps->pm_flags      &= ~PMF_PENDING_MAG;
		PM_StartTorsoAnim( TORSO_STAND );
		if ( reload && !BG_IsActionWeapon( pm->ps->weapon ) && BG_WeaponMagSize( pm->ps->weapon ) > 0 &&
		     pm->ps->ammoReserve[pm->ps->weapon] > 0 &&
		     pm->ps->ammo[pm->ps->weapon] < BG_WeaponMagSize( pm->ps->weapon ) ) {
			PM_BeginReload();
		}
		return;
	}

	// 4. No transition finished first, so commit the queued action completion
	//    and ammo fill. Both a close note and a reload's delayed action settle
	//    chamber debt here. A holster, sprint or ladder that finished above
	//    skipped all of it - that is the NAC: the swap is instant, the round is
	//    not loaded and the pump or bolt is still owed. (What a sprint skips
	//    here is only ever a reload's: step 1b lowers the gun at the shot's end
	//    or after the action, never in it, so the close note never meets a
	//    sprint lock.)
	//    Still RELOADING afterwards: the settle note has not arrived yet, and
	//    the state alone is what keeps the gun from firing during the tail.
	//    The selector's click is the SF's close note: what it commits
	//    here is the slot's mode, so a swap, equipment or a ladder that took
	//    the gun on its command (the SF NAC) left the mode as it was, and
	//    one a command later keeps it (owner's rule: the SF is a bolt).
	if ( chamberClosed || reloadSettled ) {
		paid = ( pm->ps->stats[STAT_UNCHAMBERED] & ( 1 << pm->ps->weapon ) ) != 0;
		pm->ps->stats[STAT_UNCHAMBERED] &= ~( 1 << pm->ps->weapon );
	}
	if ( chamberClosed && BG_IS_SELECT_SEQ( pm->ps->weaponAnimSeq ) ) {
		int *flags = &pm->ps->slotFlags[pm->ps->stats[STAT_ACTIVE_SLOT]];
		if ( pm->ps->weaponAnimSeq == ASEQ_SELECT_AUTO ) *flags |= BG_GUN_AUTO;
		else *flags &= ~BG_GUN_AUTO;
	}
	// MW2 raises the reload delayed action's event only for an action it pays
	// (5768d8); the delay a reload kept after taking it pays nothing. Where it
	// pays, it re-arms the delay for the first round from this command
	// (57691c-57697b), whose reload clock is kept for it (PM_ReloadNoteTime).
	if ( reloadSettled && paid ) {
		pm->ps->reloadSettleClock = pm->ps->weaponAnimTime;
		PM_AddEvent( EV_WEAPON_NOTETRACK );
	}
	if ( pm->ps->pm_flags & PMF_PENDING_MAG ) {
		PM_ReloadFillClip( pm->ps->weapon, PM_PendingMagAmount() );
		pm->ps->pm_flags &= ~PMF_PENDING_MAG;
	}

	// 4b. Walk the reload forward if the clock ran past this segment. Must sit
	//     after the fill: whether the loop repeats depends on whether those
	//     rounds just went in.
	if ( pm->ps->weaponstate == WEAPON_RELOADING && pm->ps->weaponAnimTime >= 0 ) {
		PM_AdvanceReloadSegments( ( pm->cmd.buttons & BUTTON_ATTACK ) && !attackBefore );
	}

	// 4c. The fire cycle ends on the ANIM clock, not the busy lock - the lock
	//     was already given away by the chamber note, and the settle after it
	//     still has to play. Same shape as advancing a reload segment. The
	//     SF ends here too, at its own segment's length
	//     (BG_ActionLength), and its last command goes on as a bolt's does: a
	//     reload or the trigger asked for on it is taken on it, unless its
	//     close note crossed on that same command (below, after step 4e).
	//     Ended with the trigger still down from the shot, the gun was made
	//     READY under MW2's lock at the top of this command (FinishRechamber
	//     with weaponTime 1, 578b06-578b0f; PM_WeaponTimeAdjust) and never
	//     gets here: step 5 holds it, and it fires nothing until the trigger
	//     is let go.
	if ( pm->ps->weaponstate == WEAPON_BOLTING && pm->ps->weaponAnimTime >= 0 &&
	     pm->ps->weaponAnimTime >= BG_ActionLength( pm->ps ) ) {
		pm->ps->weaponstate    = WEAPON_READY;
		pm->ps->weaponAnimTime = -1;
		actionEnded = qtrue;
	}

	// 4d. The mirror of 4c. A gun sitting READY with its action still open has
	//     to work it before it can fire, and works ALL of it: the action, from
	//     its own start, the open note, to the fire clip's end, exactly as a
	//     reload starts from 0 and never resumes. The shot is not played again.
	//     This is MW2's CheckForRechamber from READY (575b77): RECHAMBERING
	//     (575ba9) for rechamberTime (575bd2), the fire clip's length after its
	//     open note, with the bolt rechamberBoltTime in, or 1 when that is 0
	//     (575bd8-575c03): the close note's place after the open note. So the
	//     bolt is taken on the command after this one at the earliest, and the
	//     gun is READY ceil(rechamberTime / msec) commands after this one.
	//
	//     Nothing here knows why the bit is set. The shot that just ended (4f
	//     left it READY on its last command, or the held trigger's lock on that
	//     very command, PM_WeaponTimeAdjust), a swap, a sprint, a knife or
	//     equipment, a death, a dropped weapon picked back up - they all leave
	//     the same bit, so they all get the same answer without being
	//     enumerated. The one way to not end up here is to have let the close
	//     note's completion commit before leaving. Interrupting on the note
	//     itself still abandons the action.
	if ( pm->ps->weaponstate == WEAPON_READY &&
	     ( pm->ps->stats[STAT_UNCHAMBERED] & ( 1 << pm->ps->weapon ) ) &&
	     BG_WeaponFireLength( pm->ps->weapon ) > 0 ) {
		int open = PM_ShotLength( pm->ps->weapon );
		if ( open < 0 ) open = 0;
		pm->ps->weaponstate    = WEAPON_BOLTING;
		pm->ps->weaponAnimSeq  = ASEQ_FIRE;
		pm->ps->weaponAnimTime = open;
		pm->ps->weaponTime     = BG_WeaponFireLength( pm->ps->weapon ) - open;
	}

	// 4e. Reload is taken out of the shot, out of the pump or bolt and out of
	//     the rise from a sprint at once, as MW2's PM_BeginWeaponReload takes it
	//     out of READY, FIRING, RECHAMBERING and the sprint states. The fire
	//     cycle is simply abandoned, its debt still owed. An empty gun reloads
	//     itself out of the pump, never out of the shot. A READY gun is asked
	//     here too, before the busy lock: MW2's PM_Weapon_CheckForReload
	//     (578670) runs before ProcessHand's weaponTime gate (579474), so a dry
	//     pull's BG_DRY_FIRE_TIME holds no reload of a gun that has been given
	//     rounds since (578845-578889: an empty magazine with a reserve, or X).
	if ( ( pm->ps->weaponstate == WEAPON_FIRING || pm->ps->weaponstate == WEAPON_BOLTING ||
	       pm->ps->weaponstate == WEAPON_SPRINT_OUT || pm->ps->weaponstate == WEAPON_READY ) &&
	     !BG_IsActionWeapon( pm->ps->weapon ) && BG_WeaponMagSize( pm->ps->weapon ) > 0 &&
	     pm->ps->ammoReserve[pm->ps->weapon] > 0 &&
	     ( ( reload && pm->ps->ammo[pm->ps->weapon] < BG_WeaponMagSize( pm->ps->weapon ) ) ||
	       ( ( pm->ps->weaponstate == WEAPON_BOLTING || pm->ps->weaponstate == WEAPON_READY ) &&
	         pm->ps->ammo[pm->ps->weapon] <= 0 ) ) ) {
		PM_BeginReload();
		return;
	}

	//     The close note and the action's end in one Pmove step (a tail after
	//     the note no longer than the step: the SPAS's 18ms, or a hitch), the
	//     trigger let go: the command is over, and a trigger pressed on it
	//     fires on the next. MW2's CheckForRechamber pays the action on the
	//     command its delay runs out, finds its time run out too, finishes the
	//     rechamber and returns 1 for the delay (575abd-575acc, 575b07,
	//     575b51-575b6b), and its hand step returns before its fire check
	//     (57946e). The reload above is still taken: MW2's reload check comes
	//     first (44c4de). Held from the shot, the lock ended the action at the
	//     top of the command instead (PM_WeaponTimeAdjust).
	if ( chamberClosed && actionEnded ) {
		return;
	}

	// 4f. The shot's last command (PM_ShotOver), the trigger let go, ends READY,
	//     owing the action, and nothing more happens on it: MW2's
	//     ShouldBeFiring makes the shot READY once its weaponTime has run out
	//     (576d99-576da3), after every check of that command, and fires nothing.
	//     So a change, a knife, equipment or a reload already took the gun out
	//     of the shot above, the sprint waits for the next command (MW2's sprint
	//     check refuses FIRING), and the action is not started on this command:
	//     step 4d starts it from READY on the next (MW2's rechamber, 575b77),
	//     unless a change, a sprint, a knife, equipment or a reload takes the
	//     READY gun first and leaves it owed (MW2 checks all of them before its
	//     rechamber). The fire clip's clock stays at the open note
	//     (BG_ShotAwaitsAction). A frozen player's hand step returns before
	//     ShouldBeFiring (579505): the shot stays over and FIRING, its action
	//     not started, until the freeze lifts.
	//     The trigger still down from the shot: a gun with a round was locked
	//     READY at the top of this command, and step 4d has started its action
	//     already (MW2's CheckForRechamber from that READY, 575b07-575ba9, a
	//     command sooner than with the trigger let go). One still here has
	//     nothing in its magazine, or nothing left to lock (no single shot):
	//     MW2's ShouldBeFiring holds it FIRING and fires it on this command
	//     (576d3f-576d62), so it goes on to the fire gates, where an empty
	//     magazine reloads from the shot, the action still owed, or, with
	//     nothing in reserve, dry-fires (PM_Weapon_CheckFiringAmmo, 576fe0).
	//     So does a shot that ran out frozen, the trigger down as the freeze
	//     lifts: the frozen command found the trigger up (it keeps
	//     none) and ended the pull, so nothing locks, and it fires again,
	//     its action still owed, as MW2's.
	if ( PM_ShotOver() ) {
		if ( pm->ps->pm_flags & PMF_FROZEN ) {
			return;
		}
		pm->ps->weaponTime = 0;
		if ( !( pm->cmd.buttons & BUTTON_ATTACK ) ) {
			pm->ps->weaponstate = WEAPON_READY;
			return;
		}
	}

	// 5. Busy.
	if ( pm->ps->weaponTime > 0 ) {
		return;
	}

	// 6. Stock transitions. A raise that ends is ready from the next command,
	//    with no time over (PM_WeaponTimeAdjust dropped it, MW2's 578b71
	//    before FinishWeaponRaise, 576720). The knife's draw is no raise but
	//    MW2's meleeDelay, which ends in the hit on the command it runs out
	//    (MeleeFire), so the knife goes on to fire.
	if ( pm->ps->weaponstate == WEAPON_RAISING ) {
		pm->ps->weaponstate = WEAPON_READY;
		if ( pm->ps->weapon == WP_GAUNTLET ) {
			PM_StartTorsoAnim( TORSO_STAND2 );
		} else {
			PM_StartTorsoAnim( TORSO_STAND );
		}
		// An offhand's prepare that ends is MW2's OffHandHold (577920): in
		// hand, waiting for the release, with its fuse (577958-577961). Only
		// a cooking one counts it down from the next command.
		if ( BG_OffhandHeldToThrow( pm->ps->weapon ) && PM_ActionWeapon() == pm->ps->weapon &&
		     !( pm->ps->weaponAction & WA_FIRED ) ) {
			pm->ps->grenadeTimeLeft = BG_OffhandFuseTime( pm->ps->weapon );
		}
		if ( !BG_QuickActionInPlace( pm->ps->weapon ) ) {
			return;
		}
	}

	// 7. The settle note ends a reload, not the busy clock. While the tail is
	//    still playing the lock reads 0 but the state is RELOADING, so we stop
	//    here and the fire code below stays unreachable.
	if ( pm->ps->weaponstate == WEAPON_RELOADING ||
	     pm->ps->weaponstate == WEAPON_BOLTING ||
	     pm->ps->weaponstate == WEAPON_SPRINTING ) {
		return;			// gun is not up: the state blocks firing, not the clock
	}

	// Auto-reload: magazine empty and reserve available. Not out of the shot
	// with the trigger up, on the command its lock runs out (a gun with no fire
	// clip): MW2's auto reload refuses FIRING (57886d) and its trigger-up
	// ShouldBeFiring only makes the gun READY (576d99-576da3), so the reload
	// comes on the next command (step 4e). A held trigger reloads on this one,
	// through the fire path's ammo check below (FireWeapon's, 5770c0-5770c9).
	if ( BG_WeaponMagSize( pm->ps->weapon ) > 0 &&
	     pm->ps->ammo[pm->ps->weapon] <= 0 &&
	     pm->ps->ammoReserve[pm->ps->weapon] > 0 &&
	     pm->ps->weaponstate != WEAPON_FIRING ) {
		PM_BeginReload();
		return;
	}

	// Fire is a no-op while reloading. During the tail the busy lock reads 0, so
	// the state - not the clock - is what keeps the gun quiet until the settle
	// note lands. (Step 7 above already returns; this states the invariant here
	// too, where the fire code can see it.)
	if ( pm->ps->weaponstate == WEAPON_RELOADING ) {
		return;
	}

	// A quick action fires once from its own button, never from the trigger.
	// Release-to-throw. A short tap stays queued through holster and deploy,
	// and is thrown on HOLD's first command, a button pressed again on that
	// command included: MW2's HOLD keeps it in hand only for a button down on
	// this command and the last (PM_OffhandHeld).
	if (BG_OffhandHeldToThrow(pm->ps->weapon) &&
		PM_OffhandHeld( heldBefore )) return;	// held: raised until it is let go
	if ( BG_IsActionWeapon( pm->ps->weapon ) &&
		(PM_ActionWeapon() != pm->ps->weapon || (pm->ps->weaponAction & WA_FIRED)) ) {
		return;
	}
	// Manual reload. MW2 checks for a reload before it fires, so a reload
	// press beats the trigger on the same command.
	if ( reload && PM_ActionWeapon() != pm->ps->weapon ) {
		int magSize = BG_WeaponMagSize( pm->ps->weapon );
		if ( magSize > 0 &&
		     pm->ps->ammo[pm->ps->weapon] < magSize &&
		     pm->ps->ammoReserve[pm->ps->weapon] > 0 ) {
			PM_BeginReload();
			return;
		}
	}
	// The selector's press is a check like the others: none is run while a
	// burst is under way (MW2's PM_Weapon, 44c444-44c4b3), and the press is
	// spent there. No gun with a selector bursts today (the G19 is semi or
	// full auto by its slot's mode, BG_SlotFireType, and neither is ever
	// pending), so this changes nothing of it.
	if ( pml.burstPending ) {
		selectorPress = qfalse;
	}
	// The press starts the SF as step 4d starts an owed action: worked in
	// WEAPON_BOLTING on its own clock from 0, its segment's whole length on
	// the lock, which its close note, the click, releases. Everything after
	// is the bolt's code (owner's rule). Nothing is owed: an SF taken out
	// of its hands before the click is simply lost, never worked again.
	if (selectorPress && BG_HasSelector( pm->ps, pm->ps->weapon ) &&
	    !(pm->ps->weaponAction & WA_TYPE_MASK) &&
	    (pm->ps->weaponstate == WEAPON_READY || pm->ps->weaponstate == WEAPON_FIRING)) {
		pm->ps->weaponAnimSeq = (pm->ps->slotFlags[pm->ps->stats[STAT_ACTIVE_SLOT]] & BG_GUN_AUTO)
			? ASEQ_SELECT_SEMI : ASEQ_SELECT_AUTO;
		pm->ps->weaponstate = WEAPON_BOLTING;
		pm->ps->weaponTime = BG_ActionLength( pm->ps );
		pm->ps->weaponAnimTime = 0;
		return;
	}
	// check for fire. MW2's PM_Weapon_ShouldBeFiring (576cc0) fires on the
	// trigger, a level, or on a burst under way (576d3f-576d62): once its
	// first shot has left, a burst fires its other shots as each one's time
	// runs out, the trigger let go or not. A frozen player's hand step
	// returns before it is asked at all (579505): a frozen burst waits where
	// it is, still pending, and goes on when the freeze lifts. (The frozen
	// command's trigger is masked, which is all that holds any other gun.)
	if ( BG_BurstFirePending( pm->ps ) ) {
		if ( pm->ps->pm_flags & PMF_FROZEN ) {
			return;
		}
	} else if ( !(pm->cmd.buttons & BUTTON_ATTACK) && PM_ActionWeapon() != pm->ps->weapon ) {
		if ( !reload ) {
			pm->ps->weaponTime = 0;
			pm->ps->weaponstate = WEAPON_READY;
		}
		return;
	}

	// MW2's PM_Weapon_CheckFiringAmmo (576fe0), asked before anything of the
	// shot starts (FireWeapon, 57725b): a gun with nothing in its magazine and
	// nothing in reserve is a dry fire. It starts no shot and opens no action.
	// It raises MW2's out-of-ammo event (0xc, 577080), which takes the
	// player's own cgame to a gun with ammo (CG_OutOfAmmoChange), and adds
	// BG_DRY_FIRE_TIME to the weapon's time (5770af), which MW2 has at 0 by
	// then (WeaponTimeAdjust zeroes a spent time, 578b71), so a held trigger
	// raises it again on the first command that has run out. The state is left
	// as it is: with the trigger down MW2's ShouldBeFiring (576cc0) has not
	// touched it, so out of the shot (step 4f) it stays FIRING, which takes
	// no change and no sprint until the time has run out. MW2 also clears the
	// rechamber here (BG_ClearRechamber, 577094) and plays the idle (5770a0):
	// a gun that dry-fires on its last round's last command, the trigger held
	// from the shot, never works that action. Out of READY there is never one
	// owed (step 4d has started it first). Equipment keeps its own count and
	// never gets here empty.
	if ( !BG_IsActionWeapon( pm->ps->weapon ) && BG_WeaponMagSize( pm->ps->weapon ) > 0 &&
	     pm->ps->ammo[pm->ps->weapon] <= 0 && pm->ps->ammoReserve[pm->ps->weapon] <= 0 ) {
		PM_AddEvent( EV_NOAMMO );
		pm->ps->stats[STAT_UNCHAMBERED] &= ~( 1 << pm->ps->weapon );
		pm->ps->weaponAnimTime = -1;
		pm->ps->weaponTime = BG_DRY_FIRE_TIME;
		return;
	}

	// start the animation even if out of ammo
	if ( pm->ps->weapon == WP_GAUNTLET ) {
		// the guantlet only "fires" when it actually hits something
		if ( !pm->gauntletHit ) {
			pm->ps->weaponTime = 0;
			pm->ps->weaponstate = WEAPON_READY;
			return;
		}
		PM_StartTorsoAnim( TORSO_ATTACK2 );
	} else {
		PM_StartTorsoAnim( TORSO_ATTACK );
	}

	pm->ps->weaponstate = WEAPON_FIRING;

	// Start the fire animation's clock so its notes have something to fire off,
	// and mark the action open. The round has left; nothing is chambered until
	// the close note says so. A weapon with no modelled fire animation has no
	// action to work, so it gets neither the clock nor the bit and behaves
	// exactly as it always did.
	if ( BG_WeaponFireLength( pm->ps->weapon ) > 0 ) {
		pm->ps->weaponAnimSeq   = ASEQ_FIRE;
		pm->ps->weaponAnimTime  = 0;
		pm->ps->stats[STAT_UNCHAMBERED] |= ( 1 << pm->ps->weapon );
	} else {
		pm->ps->weaponAnimTime = -1;
	}

	// Ammo check. Magazine weapons consume from the loaded mag and auto-reload
	// when empty if reserve is available. Non-magazine weapons (gauntlet, grapple)
	// use ammo[] as a raw count / -1 sentinel.
	if ( BG_WeaponMagSize( pm->ps->weapon ) > 0 ) {
		if ( pm->ps->ammo[pm->ps->weapon] <= 0 ) {
			if ( pm->ps->ammoReserve[pm->ps->weapon] > 0 ) {
				PM_BeginReload();
			}
			return;
		}
		pm->ps->ammo[pm->ps->weapon]--;
	} else {
		if ( ! pm->ps->ammo[ pm->ps->weapon ] ) {
			PM_AddEvent( EV_NOAMMO );
			pm->ps->weaponTime += 500;
			return;
		}
		if ( pm->ps->ammo[ pm->ps->weapon ] != -1 ) {
			pm->ps->ammo[ pm->ps->weapon ]--;
		}
	}
	// The shot counts toward this pull of the trigger, but a full-auto one
	// (MW2's PM_Weapon_StartFiring, 576f93-576fc5, capped at 4). The first
	// shot of a pull, and no other, clears the pending pull (576fa9-576fb0):
	// a press made after it is the next pull's.
	if ( PM_SlotFireType( pm->ps->weapon ) != BG_FIRE_FULLAUTO && !pm->ps->weaponShotCount ) {
		pm->ps->weapFlags &= ~PWF_PENDING_PULL;
	}
	if ( PM_SlotFireType( pm->ps->weapon ) != BG_FIRE_FULLAUTO &&
	     pm->ps->weaponShotCount < BG_SHOT_COUNT_MAX ) {
		pm->ps->weaponShotCount++;
	}

	// fire weapon. The parm names the gun that fired: the ring can still hold
	// the shot after an offhand has taken the hand (MW2's es.weapon stays the
	// gun through an offhand; Peace's ps.weapon does not).
	BG_AddPredictableEventToPlayerstate( EV_FIRE_WEAPON, pm->ps->weapon, pm->ps );
	if ( BG_IsActionWeapon( pm->ps->weapon ) ) {
		pm->ps->weaponAction |= WA_FIRED;
	}
	// MW2's BG_SwitchWeaponsIfEmpty (576320), the shot's last step (5773c6):
	// the round that left was the gun's last, magazine and reserve both, so
	// the out-of-ammo event follows the shot (0xc, 576359) and cgame asks for
	// a gun with ammo while this one is still firing.
	if ( !BG_IsActionWeapon( pm->ps->weapon ) && BG_WeaponMagSize( pm->ps->weapon ) > 0 &&
	     pm->ps->ammo[pm->ps->weapon] <= 0 && pm->ps->ammoReserve[pm->ps->weapon] <= 0 ) {
		PM_AddEvent( EV_NOAMMO );
	}
	// MW2's fire and melee hit stop a prone crawl (0x576F8B, 0x5774CF)
	PM_SetProneMoveOverride();

	// One hold: every piece of equipment recovers alike. The knife has its own
	// time instead: MW2's meleeTime (or meleeChargeTime) runs from the press,
	// of which its draw, meleeDelay (or meleeChargeDelay), is gone.
	if ( BG_QuickActionInPlace( pm->ps->weapon ) ) {
		addTime = BG_MeleeTime( pm->ps ) - BG_MeleeDelay( pm->ps );
	} else if ( BG_IsActionWeapon( pm->ps->weapon ) ) {
		addTime = BG_QUICK_ACTION_HOLD;
	} else switch( pm->ps->weapon ) {
	default:
	case WP_GAUNTLET:
		addTime = 400;
		break;
	case WP_LIGHTNING:
		addTime = 50;
		break;
	case WP_SHOTGUN:
	case WP_M40A3:
	case WP_MASTERKEY:
		addTime = BG_WeaponFireLength(pm->ps->weapon);
		break;
	case WP_MACHINEGUN:
		addTime = 100;
		break;
	case WP_G19:
		addTime = G19_FIRE_MS;
		break;
	case WP_M16:
		addTime = M16_FIRE_MS;
		break;
	case WP_GRENADE_LAUNCHER:
		addTime = 800;
		break;
	case WP_ROCKET_LAUNCHER:
		addTime = 800;
		break;
	case WP_PLASMAGUN:
		addTime = 100;
		break;
	case WP_RAILGUN:
		addTime = 1500;
		break;
	case WP_BFG:
		addTime = 200;
		break;
	case WP_GRAPPLING_HOOK:
		addTime = 400;
		break;
#ifdef MISSIONPACK
	case WP_NAILGUN:
		addTime = 1000;
		break;
	case WP_PROX_LAUNCHER:
		addTime = 800;
		break;
	case WP_CHAINGUN:
		addTime = 30;
		break;
#endif
	}

#ifdef MISSIONPACK
	if( bg_itemlist[pm->ps->stats[STAT_PERSISTANT_POWERUP]].giTag == PW_SCOUT ) {
		addTime /= 1.5;
	}
	else
	if( bg_itemlist[pm->ps->stats[STAT_PERSISTANT_POWERUP]].giTag == PW_AMMOREGEN ) {
		addTime /= 1.3;
	}
	else
#endif
	if ( pm->ps->powerups[PW_HASTE] ) {
		addTime /= 1.3;
	}

	// A gun's shot is given its whole time (MW2's PM_Weapon_StartFiring
	// assigns iFireTime, 576e9c-576e9f): the command the last one's ran out,
	// PM_Weapon_WeaponTimeAdjust dropped what it overshot by (578b71). So a
	// held full-auto gun fires every ceil(fireTime / msec) commands. The knife's
	// time is MW2's one meleeTime from the press, of which its draw has
	// counted down the part already gone (its draw is MW2's meleeDelay, no
	// crossing, PM_WeaponTimeRanOut). Equipment's time starts at 0: its
	// prepare's crossing dropped the overshoot (578b71, OffHandHold 577934),
	// so the throw is given its whole hold (the HOLD handler, 578f82).
	if ( pm->ps->weaponTime < 0 && !BG_IsActionWeapon( pm->ps->weapon ) ) {
		pm->ps->weaponTime = 0;
	}
	pm->ps->weaponTime += addTime;
}

/*
================
PM_Animate
================
*/

static void PM_Animate( void ) {
	if ( pm->cmd.buttons & BUTTON_GESTURE ) {
		if ( pm->ps->torsoTimer == 0 ) {
			PM_StartTorsoAnim( TORSO_GESTURE );
			pm->ps->torsoTimer = TIMER_GESTURE;
			PM_AddEvent( EV_TAUNT );
		}
#ifdef MISSIONPACK
	} else if ( pm->cmd.buttons & BUTTON_GETFLAG ) {
		if ( pm->ps->torsoTimer == 0 ) {
			PM_StartTorsoAnim( TORSO_GETFLAG );
			pm->ps->torsoTimer = 600;	//TIMER_GESTURE;
		}
	} else if ( pm->cmd.buttons & BUTTON_GUARDBASE ) {
		if ( pm->ps->torsoTimer == 0 ) {
			PM_StartTorsoAnim( TORSO_GUARDBASE );
			pm->ps->torsoTimer = 600;	//TIMER_GESTURE;
		}
	} else if ( pm->cmd.buttons & BUTTON_PATROL ) {
		if ( pm->ps->torsoTimer == 0 ) {
			PM_StartTorsoAnim( TORSO_PATROL );
			pm->ps->torsoTimer = 600;	//TIMER_GESTURE;
		}
	} else if ( pm->cmd.buttons & BUTTON_FOLLOWME ) {
		if ( pm->ps->torsoTimer == 0 ) {
			PM_StartTorsoAnim( TORSO_FOLLOWME );
			pm->ps->torsoTimer = 600;	//TIMER_GESTURE;
		}
	} else if ( pm->cmd.buttons & BUTTON_AFFIRMATIVE ) {
		if ( pm->ps->torsoTimer == 0 ) {
			PM_StartTorsoAnim( TORSO_AFFIRMATIVE);
			pm->ps->torsoTimer = 600;	//TIMER_GESTURE;
		}
	} else if ( pm->cmd.buttons & BUTTON_NEGATIVE ) {
		if ( pm->ps->torsoTimer == 0 ) {
			PM_StartTorsoAnim( TORSO_NEGATIVE );
			pm->ps->torsoTimer = 600;	//TIMER_GESTURE;
		}
#endif
	}
}


/*
================
PM_DropTimers
================
*/
static void PM_DropTimers( void ) {
	// drop misc timing counter
	if ( pm->ps->pm_time ) {
		if ( pml.msec >= pm->ps->pm_time ) {
			pm->ps->pm_flags &= ~PMF_ALL_TIMES;
			pm->ps->pm_time = 0;
		} else {
			pm->ps->pm_time -= pml.msec;
		}
	}

	// MW2's jump timers: the landing slowdown ends when its time runs out, as
	// does the wait before the next jump. An airborne jump (-1) waits to land.
	if ( pm->ps->jumpLand > 0 ) {
		pm->ps->jumpLand -= pml.msec;
		if ( pm->ps->jumpLand <= 0 ) {
			pm->ps->jumpLand = 0;
			pm->ps->jumpOriginZ = 0;
		}
	}
	if ( pm->ps->jumpWait > 0 ) {
		pm->ps->jumpWait -= pml.msec;
		if ( pm->ps->jumpWait < 0 ) {
			pm->ps->jumpWait = 0;
		}
	}

	// drop animation counter
	if ( pm->ps->legsTimer > 0 ) {
		pm->ps->legsTimer -= pml.msec;
		if ( pm->ps->legsTimer < 0 ) {
			pm->ps->legsTimer = 0;
		}
	}

	if ( pm->ps->torsoTimer > 0 ) {
		pm->ps->torsoTimer -= pml.msec;
		if ( pm->ps->torsoTimer < 0 ) {
			pm->ps->torsoTimer = 0;
		}
	}
}

/*
================
PM_UpdateViewAngles

This can be used as another entry point when only the viewangles
are being updated instead of a full move
================
*/
void PM_UpdateViewAngles( playerState_t *ps, const usercmd_t *cmd ) {
	short		temp;
	int		i;

	if ( ps->pm_type == PM_INTERMISSION || ps->pm_type == PM_SPINTERMISSION) {
		return;		// no view changes at all
	}

	if ( ps->pm_type != PM_SPECTATOR && ps->stats[STAT_HEALTH] <= 0 ) {
		return;		// no view changes at all
	}

	// circularly clamp the angles with deltas
	for (i=0 ; i<3 ; i++) {
		temp = cmd->angles[i] + ps->delta_angles[i];
		if ( i == PITCH ) {
			// MW2's pitch clamp (0x5718D0): down to player_view_pitch_down
			// and up to player_view_pitch_up, the excess taken out of
			// delta_angles so the mouse never winds up past it
			if ( temp > BG_PITCH_SHORT( BG_VIEW_PITCH_DOWN ) ) {
				ps->delta_angles[i] = BG_PITCH_SHORT( BG_VIEW_PITCH_DOWN ) - cmd->angles[i];
				temp = BG_PITCH_SHORT( BG_VIEW_PITCH_DOWN );
			} else if ( temp < -BG_PITCH_SHORT( BG_VIEW_PITCH_UP ) ) {
				ps->delta_angles[i] = -BG_PITCH_SHORT( BG_VIEW_PITCH_UP ) - cmd->angles[i];
				temp = -BG_PITCH_SHORT( BG_VIEW_PITCH_UP );
			}
		}
		ps->viewangles[i] = SHORT2ANGLE(temp);
	}

	// MW2's ladder yaw clamp (0x571B60): the view stays within
	// bg_ladder_yawcap of facing into the ladder, the excess taken out of
	// delta_angles as for the pitch.
	if ( ps->pm_type == PM_NORMAL && (ps->stats[STAT_LADDER] & LADDER_ATTACHED) ) {
		float facing = LADDER_FACING( ps->stats[STAT_LADDER] );
		float delta = AngleSubtract( ps->viewangles[YAW], facing );
		if ( delta > BG_LADDER_YAW_CAP || delta < -BG_LADDER_YAW_CAP ) {
			ps->viewangles[YAW] = facing + (delta > 0 ? BG_LADDER_YAW_CAP : -BG_LADDER_YAW_CAP);
			ps->delta_angles[YAW] = ANGLE2SHORT( ps->viewangles[YAW] ) - cmd->angles[YAW];
		}
	}

}


/*
================
PmoveSingle

================
*/
void trap_SnapVector( float *v );

void PmoveSingle (pmove_t *pmove) {
	float	oldViewYaw;

	pm = pmove;

	// this counter lets us debug movement problems with a journal
	// by setting a conditional breakpoint fot the previous frame
	c_pmove++;

	// clear results
	pm->numtouch = 0;
	pm->watertype = 0;
	pm->waterlevel = 0;

	// MW2's lunge drives the player full forward (PmoveSingle 0x5743FC-0x574409,
	// before the freeze's mask, which then zeroes it): written into the command
	// itself, as MW2 writes it and as the freeze, the talk and death overwrite
	// it here, so a chopped command's later Pmove steps keep it. An overwrite,
	// not a scale: replayed or chopped, it cannot compound. The lunge's move
	// reads only the velocity (PM_MeleeChargeMove); the forced forward is what
	// a ladder grabbed in it climbs with, and what the legs and the bob see.
	if ( BG_MeleeCharging( pm->ps ) ) {
		pm->cmd.forwardmove = 127;
		pm->cmd.rightmove = 0;
	}

	// MW2's PMF_FROZEN (PmoveSingle 57440d-57445d): the command keeps only its
	// stance buttons, which PM_CheckDuck then does not read, and its moves and
	// the player's velocity are zeroed. Everything else runs on: the eye, the
	// aim and the sprint (which end, nothing asking for them), the weapon's
	// timers, and a reload, a swap or a throw already under way. The talk
	// button is Peace's own and only draws the balloon.
	// What is still held stays held across it (PM_KeepHeldThroughFreeze).
	if ( pm->ps->pm_flags & PMF_FROZEN ) {
		pm->cmd.buttons &= BUTTON_STANCE_MASK | BUTTON_TALK;
		pm->cmd.forwardmove = 0;
		pm->cmd.rightmove = 0;
		pm->cmd.upmove = 0;
		VectorClear( pm->ps->velocity );
		pm->ps->weapFlags &= ~PWF_USE_RELOAD;
	}

	if ( pm->ps->stats[STAT_HEALTH] <= 0 ) {
		pm->tracemask &= ~CONTENTS_BODY;	// corpses can fly through bodies
	}

	// make sure walking button is clear if they are running, to avoid
	// proxy no-footsteps cheats
	if ( abs( pm->cmd.forwardmove ) > 64 || abs( pm->cmd.rightmove ) > 64 ) {
		pm->cmd.buttons &= ~BUTTON_WALKING;
	}

	// set the talk balloon flag
	if ( pm->cmd.buttons & BUTTON_TALK ) {
		pm->ps->eFlags |= EF_TALK;
	} else {
		pm->ps->eFlags &= ~EF_TALK;
	}

	// set the firing flag for continuous beam weapons
	{
		int hasAmmo = ( BG_WeaponMagSize( pm->ps->weapon ) > 0 )
		              ? ( pm->ps->ammo[ pm->ps->weapon ] > 0 )
		              : ( pm->ps->ammo[ pm->ps->weapon ] != 0 );
		if ( !(pm->ps->pm_flags & PMF_RESPAWNED) && pm->ps->pm_type != PM_INTERMISSION && pm->ps->pm_type != PM_NOCLIP
			&& ( pm->cmd.buttons & BUTTON_ATTACK ) && hasAmmo
			&& pm->ps->weaponstate != WEAPON_RELOADING
			&& !( pm->ps->pm_flags & PMF_SPRINTING ) ) {
			pm->ps->eFlags |= EF_FIRING;
		} else {
			pm->ps->eFlags &= ~EF_FIRING;
		}
	}

	// clear the respawned flag once attack and prone are up (MW2 0x574617:
	// a held trigger, or a client still asking for prone, waits; the client
	// resets its stance to stand every frame meanwhile)
	if ( pm->ps->stats[STAT_HEALTH] > 0 && 
		!( pm->cmd.buttons & (BUTTON_ATTACK | BUTTON_PRONE) ) ) {
		if ( pm->ps->pm_flags & PMF_RESPAWNED ) {
			// A spawn clears the action latch, not the player's physical buttons.
			// Seed their held state so carrying a button through death/countdown
			// cannot become a new knife or grenade press in the next life.
			pm->ps->weaponAction = (pm->ps->weaponAction & ~WA_HELD_MASK) |
				(PM_HeldActionButtons() << WA_HELD_SHIFT);
		}
		pm->ps->pm_flags &= ~PMF_RESPAWNED;
	}

	// if talk button is down, dissallow all other input
	// this is to prevent any possible intercept proxy from
	// adding fake talk balloons
	if ( pmove->cmd.buttons & BUTTON_TALK ) {
		// keep the talk button set tho for when the cmd.serverTime > 66 msec
		// and the same cmd is used multiple times in Pmove. The stance stays:
		// it is the client's state (MW2's), not a press.
		pmove->cmd.buttons = BUTTON_TALK | ( pmove->cmd.buttons & BUTTON_STANCE_MASK );
		pmove->cmd.forwardmove = 0;
		pmove->cmd.rightmove = 0;
		pmove->cmd.upmove = 0;
	}

	// clear all pmove local vars
	memset (&pml, 0, sizeof(pml));

	// determine the time
	pml.msec = pmove->cmd.serverTime - pm->ps->commandTime;
	if ( pml.msec < 1 ) {
		pml.msec = 1;
	} else if ( pml.msec > 200 ) {
		pml.msec = 200;
	}
	pm->ps->commandTime = pmove->cmd.serverTime;

	// save old org in case we get stuck
	VectorCopy (pm->ps->origin, pml.previous_origin);

	// save old velocity for crashlanding
	VectorCopy (pm->ps->velocity, pml.previous_velocity);

	// the aim and the stance the last Pmove step left, as the walk reads them
	pml.aimedBefore = ( pm->ps->pm_flags & PMF_ADS ) != 0;
	pml.proneBefore = ( pm->ps->pm_flags & PMF_PRONE ) != 0;

	// MW2's frame time: the ms times the float 0.001, widened, stored as a
	// float (PmoveSingle 0x5746F3-0x5746FD); the product is exact in a double,
	// so this is MW2's to the bit native and in a QVM (whose double is a
	// float). A double 0.001 gives another float at 32 of the lengths from 1
	// to 66ms (5, 9, 10, 20 and 30 among them; never 8, 16, 33, 50 or 66).
	pml.frametime = (float)( (double)pml.msec * (double)0.001f );
	if ( pm->ps->pm_type != PM_NORMAL || pm->ps->stats[STAT_HEALTH] <= 0 ) {
		pm->ps->stats[STAT_LADDER] = 0;
	}

	// update the viewangles (the prone view, which MW2 runs inside its view
	// update, runs once below, after the crawl rules it reads)
	oldViewYaw = pm->ps->viewangles[YAW];
	PM_UpdateViewAngles( pm->ps, &pm->cmd );

	if ( pm->cmd.upmove < 10 ) {
		// not holding jump
		pm->ps->pm_flags &= ~PMF_JUMP_HELD;
	}

	// decide if backpedaling animations should be used
	if ( pm->cmd.forwardmove < 0 ) {
		pm->ps->pm_flags |= PMF_BACKWARDS_RUN;
	} else if ( pm->cmd.forwardmove > 0 || ( pm->cmd.forwardmove == 0 && pm->cmd.rightmove ) ) {
		pm->ps->pm_flags &= ~PMF_BACKWARDS_RUN;
	}

	if ( pm->ps->pm_type >= PM_DEAD ) {
		pm->cmd.forwardmove = 0;
		pm->cmd.rightmove = 0;
		pm->cmd.upmove = 0;
	}

	// this Pmove step's moves, which the walk's sprint strafe may scale and a
	// prone crawl stop zeroes
	pml.rightmove = pm->cmd.rightmove;
	pml.forwardmove = pm->cmd.forwardmove;

	// MW2's order (PmoveSingle 0x57448B-0x574782): the crawl rules, the view
	// (with the prone turn and clamps), then a stopped crawl's zeroing, all
	// on the stance the last command left. A dead player waiting for a round
	// (PM_FREEZE) and the intermission move nothing at all; MW2's frozen
	// player (PMF_FROZEN) is PM_NORMAL and runs all of it.
	if ( pm->ps->pm_type != PM_FREEZE && pm->ps->pm_type != PM_INTERMISSION &&
	     pm->ps->pm_type != PM_SPINTERMISSION ) {
		PM_ProneMoveOverride();
		PM_ProneViewAngles( oldViewYaw );
	}
	AngleVectors (pm->ps->viewangles, pml.forward, pml.right, pml.up);
	if ( ( pm->ps->pm_flags & PMF_PRONE ) && ( pm->ps->pm_flags & PMF_PRONEMOVE_OVERRIDDEN ) ) {
		pml.forwardmove = 0;
		pml.rightmove = 0;
	}

	if ( pm->ps->pm_type == PM_SPECTATOR ) {
		PM_CheckDuck ();
		PM_FlyMove ();
		PM_DropTimers ();
		return;
	}

	if ( pm->ps->pm_type == PM_NOCLIP ) {
		PM_NoclipMove ();
		PM_DropTimers ();
		return;
	}

	if (pm->ps->pm_type == PM_FREEZE) {
		return;		// no movement at all
	}

	if ( pm->ps->pm_type == PM_INTERMISSION || pm->ps->pm_type == PM_SPINTERMISSION) {
		return;		// no movement at all
	}

	// set watertype, and waterlevel
	PM_SetWaterLevel();
	pml.previous_waterlevel = pmove->waterlevel;

	// MW2's order (PmoveSingle 0x574A20-0x574A39): the sprint and the aim are
	// decided before the stance and the move, from what the last command left
	// (the ladder, the stance, the jump, the weapon), the water just sampled,
	// and this command's buttons and moves, so this command already moves with
	// them. MW2 decides the aim (0x4BDDC0) first; Peace decides the sprint
	// first and gets MW2's flags: the sprint reads only the aim button (MW2's
	// 0xCC35 and 0xCF35 hold 0x800, which MW2's aim needs), and MW2's aim never
	// tests the sprint (PM_IsAdsAllowed, 0x5755A0) where BG_CanAimDownSights
	// does, so the aim decided first would refuse an aim pressed out of a
	// sprint for a command.
	PM_CheckSprint();
	PM_CheckADS();
	// MW2's walking flag (PM_UpdatePlayerWalkingFlag, called at 0x574A2D)
	pml.adsWalking = ( pm->ps->pm_flags & PMF_ADS ) && !pml.proneBefore;

	// set mins, maxs, and viewheight
	PM_CheckDuck ();

	// set groundentity
	PM_CheckLadder();
	if ( !(pm->ps->stats[STAT_LADDER] & LADDER_ATTACHED) ) PM_GroundTrace();

	// MW2 0x574ACC: the prone body against the ground just traced
	if ( pm->ps->pm_flags & PMF_PRONE ) {
		PM_UpdatePronePitch();
	}

	if ( pm->ps->pm_type == PM_DEAD ) {
		PM_DeadMove ();
	}

	PM_DropTimers();

	// MW2's PM_MeleeChargeStart (0x574AFE), then its move order (0x574B06-
	// 0x574B45): the ladder, then the lunge, then the walk and the air. A
	// ladder grabbed in a lunge takes the move and holds the lunge's time.
	PM_MeleeChargeStart();

#ifdef MISSIONPACK
	if ( pm->ps->powerups[PW_INVULNERABILITY] ) {
		PM_InvulnerabilityMove();
	} else
#endif
	if ( pm->ps->stats[STAT_LADDER] & LADDER_ATTACHED ) {
		PM_LadderMove();
	} else if ( BG_MeleeCharging( pm->ps ) ) {
		PM_MeleeChargeMove();
	} else if ( pm->ps->powerups[PW_FLIGHT] ) {
		// flight powerup doesn't allow jump and has different friction
		PM_FlyMove();
	} else if (pm->ps->pm_flags & PMF_GRAPPLE_PULL) {
		PM_GrappleMove();
		// We can wiggle a bit
		PM_AirMove();
	} else if (pm->ps->pm_flags & PMF_TIME_WATERJUMP) {
		PM_WaterJumpMove();
	} else if ( pm->waterlevel > 1 ) {
		// swimming
		PM_WaterMove();
	} else if ( pml.walking ) {
		// walking on ground
		PM_WalkMove();
	} else {
		// airborne
		PM_AirMove();
	}

	PM_Animate();

	// set groundentity, watertype, and waterlevel
	PM_SetWaterLevel();
	PM_CheckLadder();
	if ( !(pm->ps->stats[STAT_LADDER] & LADDER_ATTACHED) ) PM_GroundTrace();
	// Clamp on the command that grabs the ladder too; delta_angles prevents mouse wind-up.
	PM_UpdateViewAngles( pm->ps, &pm->cmd );

	// weapons
	PM_Weapon();
	// PM_CheckSprint's airborne start under a quick action ends this same command
	// (PM_UpdateWeaponAction), also when PM_Weapon returned before it ran (the
	// use-item press, or a command a cooking frag ends, PM_UpdateGrenadeThrow).
	if ( ( pm->ps->pm_flags & PMF_SPRINTING ) &&
	     ( ( pm->ps->weaponAction & WA_TYPE_MASK ) || BG_IsActionWeapon( pm->ps->weapon ) ) ) {
		if ( pm->cmd.buttons & BUTTON_SPRINT ) pm->ps->weapFlags |= PWF_SPRINT_RELEASE;
		pm->ps->pm_flags &= ~PMF_SPRINTING;
	}
	if ( (pm->ps->stats[STAT_LADDER] & (LADDER_ATTACHED | LADDER_HOLSTER)) ||
		pm->ps->weaponstate == WEAPON_LADDER ) {
		pm->ps->eFlags &= ~EF_FIRING;
	}

	// torso animation
	PM_TorsoAnimation();

	// footstep events / legs animations
	PM_Footsteps();

	// entering / leaving water splashes
	PM_WaterEvents();

	// snap some parts of playerstate to save network bandwidth
	trap_SnapVector( pm->ps->velocity );
}


/*
================
PM_KeepHeldThroughFreeze

MW2's oldcmd is the command as it came, frozen or not: a button held through
a freeze was down on the last command, so when the freeze lifts it is no new
press. Peace keeps that record in the player state, written from every
command; a frozen command wrote it from the mask, which reads every held
button as let go. So after a frozen command the record is written again from
the command as it came: the knife and equipment buttons, Y and the trigger
(weaponAction) and jump (PMF_JUMP_HELD). A knife, grenade or jump held through
the countdown waits for a fresh press, as MW2's does, and a trigger held
through it is no fresh press to a reload. The sprint's record is not one of
them: MW2's sprint start reads no oldcmd, only its sprintButtonUpRequired
(0x56EFB0), which PM_UpdateSprint clears on every command its masked command
lacks the button (0x56EE4D-0x56EE5B; the mask, 0x574419, always takes it), so
a sprint held through the freeze starts on the first command after it, and
PWF_SPRINT_RELEASE stays as the frozen command left it.
================
*/
static void PM_KeepHeldThroughFreeze( playerState_t *ps ) {
	ps->weaponAction = ( ps->weaponAction & ~( WA_HELD_MASK | WA_SWAP_HELD | WA_ATTACK_HELD ) ) |
		( ( ( pm_rawButtons >> 15 ) & 7 ) << WA_HELD_SHIFT ) |
		( ( pm_rawButtons & BUTTON_WEAPON_SWAP ) ? WA_SWAP_HELD : 0 ) |
		( ( pm_rawButtons & BUTTON_ATTACK ) ? WA_ATTACK_HELD : 0 );
	if ( pm_rawUpmove >= 10 ) {
		ps->pm_flags |= PMF_JUMP_HELD;
	}
}

/*
================
Pmove

Can be called by either the server or the client
================
*/
void Pmove (pmove_t *pmove) {
	int			finalTime;
	// MW2's pm->oldcmd for the next command, as prone reads it: this one as it
	// came, written once a command (never per chopped step, so each step
	// compares with the command before; MW2's Pmove copies it after every
	// step, 4cff61, as WA_ATTACK_HELD is) and only if a step ran
	int			prevCmd = BG_PrevCmdPack( &pmove->cmd );
	qboolean	stepped = qfalse;

	pm_rawButtons = pmove->cmd.buttons;
	pm_rawUpmove = pmove->cmd.upmove;
	finalTime = pmove->cmd.serverTime;

	if ( finalTime < pmove->ps->commandTime ) {
		return;	// should not happen
	}

	if ( finalTime > pmove->ps->commandTime + 1000 ) {
		pmove->ps->commandTime = finalTime - 1000;
	}

	pmove->ps->pmove_framecount = (pmove->ps->pmove_framecount+1) & ((1<<PS_PMOVEFRAMECOUNTBITS)-1);

	// chop the move up if it is too long, to prevent framerate
	// dependent behavior
	while ( pmove->ps->commandTime != finalTime ) {
		int		msec;

		msec = finalTime - pmove->ps->commandTime;

		if ( pmove->pmove_fixed ) {
			if ( msec > pmove->pmove_msec ) {
				msec = pmove->pmove_msec;
			}
		}
		else {
			if ( msec > 66 ) {
				msec = 66;
			}
		}
		pmove->cmd.serverTime = pmove->ps->commandTime + msec;
		PmoveSingle( pmove );
		stepped = qtrue;

		if ( pmove->ps->pm_flags & PMF_JUMP_HELD ) {
			pmove->cmd.upmove = 20;
		}
	}
	if ( stepped ) {
		pmove->ps->prevCmd = prevCmd;
		if ( pmove->ps->pm_flags & PMF_FROZEN ) {
			PM_KeepHeldThroughFreeze( pmove->ps );
		}
	}

	//PM_CheckStuck();

}
