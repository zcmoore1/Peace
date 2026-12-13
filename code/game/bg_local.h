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
// bg_local.h -- local definitions for the bg (both games) files

#define	MIN_WALK_NORMAL	0.7f		// can't walk on very steep slopes

#define	STEPSIZE		18
#define	STEPSIZE_PRONE	10		// MW2's prone step (PM_StepSlideMove 0x4B18B3: 0x6FD688)
// MW2's prone bend (BG_CheckProneValid): the torso's pitch less the legs' may
// lie in PRONE_BEND_MIN..PRONE_BEND_MAX (0x421A6C, 0x421A79), and the legs'
// pitch is first held to the torso's + PRONE_WAIST_HOLD (0x4219F9), so the
// bend is never below -PRONE_WAIST_HOLD and the minimum never fails
#define	PRONE_BEND_MIN		(-50.0f)	// 0x6E5388
#define	PRONE_BEND_MAX		70.0f	// 0x6FC914
#define	PRONE_WAIST_HOLD	10.0f	// 0x721550
#define	STEPSIZE_DOWN	9		// MW2's push down past a ground move, every stance (0x4B1ACC, 0x4B1C8D)
#define	STEP_SPEED_KEEP	0.2f	// MW2: a walked step as high as STEPSIZE keeps this much speed

#define	TIMER_LAND		130
#define	TIMER_GESTURE	(34*66+50)

#define	OVERCLIP		1.001f

// all of the locals will be zeroed before each
// pmove, just to make damn sure we don't have
// any differences when running on client or server
typedef struct {
	vec3_t		forward, right, up;
	float		frametime;

	int			msec;

	qboolean	walking;
	qboolean	groundPlane;
	trace_t		groundTrace;

	float		impactSpeed;

	vec3_t		previous_origin;
	vec3_t		previous_velocity;
	int			previous_waterlevel;

	vec3_t		ladderNormal;

	// This Pmove step's copy of the command's rightmove, which MW2's sprint strafe
	// scales in PM_WalkMove (MW2 writes it into the command; Pmove's substeps
	// reuse the command, so here it is a per-step copy that cannot compound).
	// The walk, the take-off's air move and the bob read it.
	int			rightmove;
	// This Pmove step's copy of the command's forwardmove. MW2's prone crawl stops
	// (PmoveSingle 0x574570, 0x574769) zero the command; Peace zeroes these
	// copies, so a chopped command's next step still reads the real one.
	int			forwardmove;

	// The aim as the walk reads it (PM_WalkAimed). aimedBefore and proneBefore
	// are the aim and the stance the last Pmove step left; the aim stands in
	// for MW2's aim fraction (fWeaponPosFrac), which only PM_Weapon moves.
	// adsWalking is MW2's walking flag (PM_UpdatePlayerWalkingFlag, 0x5726C0),
	// set once the aim is decided, before the stance.
	qboolean	aimedBefore;
	qboolean	proneBefore;
	qboolean	adsWalking;

	// PM_Weapon's own facts about this Pmove step, set by it before
	// anything reads them. delayedAction is MW2's (PM_Weapon_WeaponTimeAdjust's
	// return, 0x578B7B-0x578BAB): a weapon delay runs out on this command.
	// recoveryEnds: the return from a knife or equipment (MW2's MELEE_END or
	// OFFHAND_END: the gun's quick raise, or an empty hand's one command after
	// equipment) ends on this command.
	qboolean	delayedAction;
	qboolean	recoveryEnds;
	// actionOwed: the gun in hand owed its pump or bolt as the command's checks
	// began (MW2's needsRechamber, which its reload check, 44c4de, still finds
	// set on the command the action's delay runs out: its hand step, 44c571,
	// pays it after). With delayedAction, a reload begun on this command takes
	// that delay as its own (PM_BeginReload).
	qboolean	actionOwed;
	// burstPending: MW2's BurstFirePending (576a70) as PM_Weapon asks it once
	// a Pmove step, after the time step and before its checks (44c444-44c4b3): a
	// burst is under way and none of the checks is run.
	qboolean	burstPending;
} pml_t;

extern	pmove_t		*pm;
extern	pml_t		pml;

// movement parameters
extern	float	pm_stopspeed;
extern	float	pm_swimScale;

extern	float	pm_accelerate;
extern	float	pm_duckaccelerate;
extern	float	pm_proneaccelerate;
extern	float	pm_noclipaccelerate;
extern	float	pm_airaccelerate;
extern	float	pm_wateraccelerate;
extern	float	pm_flyaccelerate;

extern	float	pm_friction;
extern	float	pm_noclipfriction;
extern	float	pm_waterfriction;
extern	float	pm_flightfriction;

extern	int		c_pmove;

void PM_ClipVelocity( vec3_t in, vec3_t normal, vec3_t out, float overbounce );
void PM_AddTouchEnt( int entityNum );
void PM_AddEvent( int newEvent );

qboolean	PM_SlideMove( qboolean gravity );
void		PM_StepSlideMove( qboolean gravity );
void		PM_ProjectVelocity( const vec3_t in, const vec3_t normal, vec3_t out );	// MW2's 0x417A80
qboolean	PM_VerifyPronePosition( const vec3_t startOrigin, const vec3_t startVelocity );

