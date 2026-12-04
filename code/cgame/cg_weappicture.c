/*
===========================================================================
cg_weappicture.c  --  which player state the viewmodel is drawn from

Picture only. Gameplay, aiming, the HUD and the camera never read this.

Normally the viewmodel is drawn from the predicted player state. Prediction is
sometimes corrected: the server never did something the client predicted.
When the correction removes an action of the gun in your hands that you were
already shown (a reload, a shot, a pump), the gun does not un-play it. From
that moment the picture keeps running YOUR OWN commands through the real
Pmove, uncorrected, until that run comes to rest or a real action takes over.
The run only finishes what you were shown: it never detaches into an action
it began itself, and once detached it withholds whatever in your commands
would begin something new. Anything that still begins one hands the picture
back to prediction.

A correction that only removes a swap (a knife or a grenade you never really
got out) is followed at once: a weapon you never held is never shown on its
own, only as the continuation of a gun action already playing. When the gun
a corrected prediction puts down is not the one you were shown (a gun change
taken back, or a knife or equipment taken back with the gun then going
down), that drop is drawn as MW2 draws it, from its first frame
(CG_WeapAnim_CutIn; the owner's choice): the picture was showing another
gun, so there is no pose of this one to flow from.

The G19's fitted mode model is the one thing the picture never takes from its
own run: it is the gun's real mode, prediction's (CG_WeapPicture_Auto).

Nothing here names a trick. Whatever a real desync does to the weapon, this
draws the same way.
===========================================================================
*/

#include "cg_local.h"

#define PICTURE_MAX_DETACH	4000	// a run that never settles is dropped

static playerState_t	pic;			// the picture's own run
static qboolean		picValid, picDetached;
static int			picShot = -1;	// command time the run's gun last began an action since rest
static int			picDetachTime;
static qboolean		picBegan;		// this frame's run began an action of its own

// What this frame's prediction replay saw, so a correction can be judged.
static playerState_t	replayBase;
static int			replayShot = -1;
// The floor gun prediction chose for each recent command, so the picture's run
// reads the reload button exactly as prediction did.
#define PICTURE_ITEMS	64
static struct { int serverTime; const entityState_t *item; } replayItems[PICTURE_ITEMS];

// The G19's offhand blends between grip poses on the same commands that move
// the gun. A sprint holster starts turning the knife, releasing sprint opens
// the wrist, and taking the gun back blends around to the original grip.
typedef enum { KNIFE_REST, KNIFE_CARRY, KNIFE_RELEASE, KNIFE_CATCH } knifeGrip_t;
static knifeGrip_t knifeGrip;
static qboolean knifeSprintButton;

static void CG_ResetKnifeGrip(void) {
	knifeGrip = KNIFE_REST;
	cg.knifeTurnWeight = 0;
}

static void CG_UpdateKnifeGrip(const playerState_t *before, const playerState_t *after,
	const usercmd_t *cmd) {
	int slot = after->stats[STAT_ACTIVE_SLOT];
	float goal, step;
	if (after->weapon != WP_G19 || before->weapon != WP_G19 || slot < 0 || slot >= SLOT_COUNT ||
		slot != before->stats[STAT_ACTIVE_SLOT] || !(after->slotAttachments[slot] & BG_ATTACHMENT_TACTICAL_KNIFE) ||
		((before->slotFlags[slot] ^ after->slotFlags[slot]) & BG_GUN_GENERATION) ||
		after->pm_type != PM_NORMAL || after->stats[STAT_HEALTH] <= 0 ||
		(after->weaponAction & WA_TYPE_MASK) || (after->stats[STAT_LADDER] & (LADDER_ATTACHED | LADDER_HOLSTER)) ||
		after->weaponstate == WEAPON_LADDER) {
		CG_ResetKnifeGrip();
		return;
	}

	if (after->weaponstate == WEAPON_DROPPING && before->weaponstate != WEAPON_DROPPING &&
		(before->pm_flags & PMF_SPRINTING) && knifeGrip != KNIFE_CATCH) {
		knifeGrip = KNIFE_CARRY;
		knifeSprintButton = (cmd->buttons & BUTTON_SPRINT) != 0;
	}
	if (knifeGrip == KNIFE_CARRY && before->weaponstate == WEAPON_DROPPING &&
		((knifeSprintButton && !(cmd->buttons & BUTTON_SPRINT)) ||
		 cmd->forwardmove <= BG_SPRINT_FORWARD_MINIMUM)) {
		knifeGrip = KNIFE_RELEASE;
	}
	if ((knifeGrip == KNIFE_CARRY || knifeGrip == KNIFE_RELEASE) && after->weaponstate != WEAPON_DROPPING) {
		knifeGrip = knifeGrip == KNIFE_RELEASE && before->weaponstate == WEAPON_DROPPING &&
			after->weaponstate == WEAPON_READY ? KNIFE_CATCH : KNIFE_REST;
	}

	switch (knifeGrip) {
	case KNIFE_CARRY:   goal = .18f; break;
	case KNIFE_RELEASE: goal = .36f; break;
	case KNIFE_CATCH:   goal = 1.0f; break;
	default:            goal = 0.0f; break;
	}
	step = (after->commandTime - before->commandTime) / (float)BG_WeaponSprintOutTime(WP_G19);
	if (cg.knifeTurnWeight < goal) cg.knifeTurnWeight = MIN(goal, cg.knifeTurnWeight + step);
	else cg.knifeTurnWeight = MAX(goal, cg.knifeTurnWeight - step);
	if (cg.knifeTurnWeight == 1.0f) CG_ResetKnifeGrip(); // 360 and 0 are the same grip
}

static qboolean CG_WeapPicture_GunAction( const playerState_t *ps ) {
	if ( ps->weapon <= WP_NONE || ps->weapon >= WP_NUM_WEAPONS || BG_IsActionWeapon( ps->weapon ) ) {
		return qfalse;
	}
	// The shot's READY command (BG_ShotAwaitsAction) is still the shot: its
	// pump or bolt follows on the next command.
	return ps->weaponstate == WEAPON_RELOADING || ps->weaponstate == WEAPON_FIRING ||
		ps->weaponstate == WEAPON_BOLTING || BG_ShotAwaitsAction( ps );
}

// A new action of the held gun, not the pump continuing the same shot, across
// the shot's READY command or straight over it. The SF (the G19's select-fire
// switch), also worked in WEAPON_BOLTING, is no pump: begun out of a shot it is
// a new action.
static qboolean CG_WeapPicture_BeganAction( const playerState_t *before, const playerState_t *after ) {
	qboolean shot = before->weaponstate == WEAPON_FIRING || BG_ShotAwaitsAction( before );
	if ( !CG_WeapPicture_GunAction( after ) ) return qfalse;
	if ( after->weaponstate == before->weaponstate && after->weapon == before->weapon ) return qfalse;
	if ( shot && after->weapon == before->weapon &&
		( ( after->weaponstate == WEAPON_BOLTING && after->weaponAnimSeq == ASEQ_FIRE ) ||
		  BG_ShotAwaitsAction( after ) ) ) return qfalse;
	return qtrue;
}

// A knife or a grenade asked for on this command.
static qboolean CG_WeapPicture_BeganQuick( const playerState_t *before, const playerState_t *after ) {
	const int mask = WA_TYPE_MASK | WA_FIRED;
	return ( after->weaponAction & WA_TYPE_MASK ) && !( after->weaponAction & WA_FIRED ) &&
		( after->weaponAction & mask ) != ( before->weaponAction & mask );
}

static qboolean CG_WeapPicture_AtRest( const playerState_t *ps ) {
	return ps->weaponstate == WEAPON_READY && !BG_ShotAwaitsAction( ps ) && !BG_IsActionWeapon( ps->weapon ) &&
		!( ps->weaponAction & ( WA_TYPE_MASK | WA_RETURNING | WA_RECOVERING ) );
}

static qboolean CG_WeapPicture_Same( const playerState_t *a, const playerState_t *b ) {
	return a->weapon == b->weapon && a->weaponstate == b->weaponstate &&
		a->weaponAnimSeq == b->weaponAnimSeq && a->weaponAnimTime == b->weaponAnimTime &&
		a->weaponTime == b->weaponTime &&
		( a->weaponAction & ( WA_TYPE_MASK | WA_FIRED | WA_RETURNING | WA_RECOVERING ) ) ==
		( b->weaponAction & ( WA_TYPE_MASK | WA_FIRED | WA_RETURNING | WA_RECOVERING ) ) &&
		a->stats[STAT_ACTIVE_SLOT] == b->stats[STAT_ACTIVE_SLOT];
}

static void CG_WeapPicture_Follow( const playerState_t *predicted ) {
	pic = *predicted;
	picDetached = qfalse;
	if ( CG_WeapPicture_AtRest( predicted ) ) {
		picShot = -1;
	} else if ( replayShot >= 0 ) {
		picShot = replayShot;
	}
}

// The picture leaves what it was drawing ('shown', last frame's picture) for
// a corrected prediction. When that prediction is putting down a gun other
// than the one you were shown, it took back what you saw happen (a gun
// change, or a knife or equipment with the gun then going down), and there is
// no pose of that gun on screen: its drop is cut in as MW2 starts one, from
// its first frame at the whole drop's rate (CG_WeapAnim_CutIn), not fitted to
// the part of it the server has already run. Every other drop flows from the
// pose on screen.
static void CG_WeapPicture_FollowCorrection( const playerState_t *shown, const playerState_t *predicted ) {
	if ( predicted->weaponstate == WEAPON_DROPPING && ( shown->weapon != predicted->weapon ||
		shown->stats[STAT_ACTIVE_SLOT] != predicted->stats[STAT_ACTIVE_SLOT] ) ) {
		CG_WeapAnim_CutIn( predicted );
	}
	CG_WeapPicture_Follow( predicted );
}

void CG_WeapPicture_Reset( void ) {
	CG_ResetKnifeGrip();
	picValid = picDetached = qfalse;
	picShot = replayShot = -1;
}

// Prediction restarts from the newest snapshot each frame.
void CG_WeapPicture_BeginReplay( const playerState_t *base ) {
	replayBase = *base;
	replayShot = -1;
}

void CG_WeapPicture_ReplayStep( const playerState_t *before, const playerState_t *after,
	const entityState_t *item ) {
	int slot = after->commandTime & ( PICTURE_ITEMS - 1 );
	replayItems[slot].serverTime = after->commandTime;
	replayItems[slot].item = item;
	if ( CG_WeapPicture_BeganAction( before, after ) ) {
		replayShot = after->commandTime;
	}
}

static const entityState_t *CG_WeapPicture_Item( int serverTime ) {
	int slot = serverTime & ( PICTURE_ITEMS - 1 );
	return replayItems[slot].serverTime == serverTime ? replayItems[slot].item : NULL;
}

// Did the corrected prediction keep the gun action the picture began at 'shot'
// and was showing ('shown', the picture's state before this frame's commands)?
static qboolean CG_WeapPicture_PredictionKept( int shot, const playerState_t *shown ) {
	if ( replayShot == shot ) return qtrue;
	if ( shot <= replayBase.commandTime ) {
		// Begun before the snapshot: the server's own state there must show
		// it. It must show that action, not another one: a reload you were
		// shown is kept only by a server that is reloading, and a shot only
		// by one in a shot or its pump or bolt. A server still in an earlier
		// shot when the reload you saw began never began that reload.
		if ( ( shown->weaponstate == WEAPON_RELOADING ) != ( replayBase.weaponstate == WEAPON_RELOADING ) ) {
			return qfalse;
		}
		return CG_WeapPicture_GunAction( &replayBase );
	}
	return qfalse;
}

// Run the picture's own state over every command it has not seen yet.
static void CG_WeapPicture_Advance( const pmove_t *model, int first, int last,
	qboolean (*getCmd)( int, usercmd_t * ) ) {
	pmove_t move;
	usercmd_t cmd;
	playerState_t before;
	int n;

	for ( n = first; n <= last; n++ ) {
		if ( !getCmd( n, &cmd ) || cmd.serverTime <= pic.commandTime ) {
			continue;
		}
		move = *model;
		move.ps = &pic;
		move.cmd = cmd;
		if ( move.pmove_fixed ) {
			move.cmd.serverTime = ( ( move.cmd.serverTime + move.pmove_msec - 1 ) / move.pmove_msec ) * move.pmove_msec;
		}
		move.pickupItem = CG_WeapPicture_Item( move.cmd.serverTime );
		before = pic;
		Pmove( &move );
		if ( !picDetached ) CG_UpdateKnifeGrip( &before, &pic, &cmd );
		if ( picDetached && ( CG_WeapPicture_BeganAction( &before, &pic ) ||
			CG_WeapPicture_BeganQuick( &before, &pic ) ) ) {
			// Finish, never begin: the same command without what began it.
			pic = before;
			move.ps = &pic;
			move.cmd.buttons &= ~( BUTTON_ATTACK | BUTTON_RELOAD | BUTTON_MELEE | BUTTON_LETHAL |
				BUTTON_TACTICAL | BUTTON_WEAPON_SWAP );
			move.cmd.weapon = BG_SlotCommand( &pic, pic.stats[STAT_ACTIVE_SLOT] );
			Pmove( &move );
		}
		if ( CG_WeapPicture_BeganAction( &before, &pic ) || CG_WeapPicture_BeganQuick( &before, &pic ) ) {
			picBegan = qtrue;
			if ( picDetached ) return;
		}
		if ( CG_WeapPicture_BeganAction( &before, &pic ) ) {
			picShot = pic.commandTime;
		} else if ( CG_WeapPicture_AtRest( &pic ) ) {
			picShot = -1;
		}
	}
}

/*
=================
CG_WeapPicture_Update

Called once per frame after prediction. 'model' carries the trace functions
and masks prediction used; commands [first, last] are the client's own.
=================
*/
void CG_WeapPicture_Update( const playerState_t *predicted, const pmove_t *model,
	int first, int last, qboolean (*getCmd)( int, usercmd_t * ) ) {
	playerState_t start;
	int startShot, slot = predicted->stats[STAT_ACTIVE_SLOT];

	if ( !picValid || predicted->pm_type != PM_NORMAL || predicted->stats[STAT_HEALTH] <= 0 ||
		pic.clientNum != predicted->clientNum ||
		pic.persistant[PERS_SPAWN_COUNT] != predicted->persistant[PERS_SPAWN_COUNT] ||
		( pic.eFlags & EF_TELEPORT_BIT ) != ( predicted->eFlags & EF_TELEPORT_BIT ) ) {
		picValid = qtrue;
		CG_ResetKnifeGrip();
		picShot = -1;
		CG_WeapPicture_Follow( predicted );
		return;
	}

	start = pic;
	startShot = picShot;
	picBegan = qfalse;
	CG_WeapPicture_Advance( model, first, last, getCmd );

	if (knifeGrip != KNIFE_REST || cg.knifeTurnWeight > 0.0f) {
		// A correction can replace the gun even on a frame with no new command.
		if (pic.weapon != predicted->weapon || slot < 0 || slot >= SLOT_COUNT ||
			pic.stats[STAT_ACTIVE_SLOT] != slot || pic.slotAttachments[slot] != predicted->slotAttachments[slot] ||
			((pic.slotFlags[slot] ^ predicted->slotFlags[slot]) & BG_GUN_GENERATION) ||
			(pic.weaponstate == WEAPON_DROPPING) != (predicted->weaponstate == WEAPON_DROPPING))
			CG_ResetKnifeGrip();
	}
	if ( !picDetached ) {
		if ( CG_WeapPicture_Same( &pic, predicted ) ) {
			CG_WeapPicture_Follow( predicted );
		} else if ( startShot >= 0 && !CG_WeapPicture_PredictionKept( startShot, &start ) ) {
			// The server never did an action you were shown: let it play out,
			// from where you saw it, beginning nothing of its own.
			pic = start;
			picShot = startShot;
			picDetached = qtrue;
			CG_ResetKnifeGrip();
			picDetachTime = predicted->commandTime;
			picBegan = qfalse;
			CG_WeapPicture_Advance( model, first, last, getCmd );
		} else {
			CG_WeapPicture_FollowCorrection( &start, predicted );
		}
	}

	if ( picDetached ) {
		// Home again, a real action of your own, one only the run would begin,
		// or a run that never settles.
		if ( ( CG_WeapPicture_AtRest( &pic ) && pic.weapon == predicted->weapon ) ||
			predicted->weaponstate != WEAPON_READY || picBegan ||
			predicted->commandTime - picDetachTime > PICTURE_MAX_DETACH ) {
			CG_WeapPicture_FollowCorrection( &start, predicted );
		}
	}
}

// The state the viewmodel draws this frame.
const playerState_t *CG_WeapPicture_State( const playerState_t *predicted ) {
	return picValid && picDetached ? &pic : predicted;
}

/*
=================
CG_WeapPicture_Auto

Which fitted mode model a select-fire gun is drawn with (the G19's semi.iqm
or auto.iqm): the gun's real mode, the one the HUD shows, read from
prediction for the slot of the gun the picture draws. MW2 draws its weapon
model from the predicted state every frame (BG_GetViewmodelWeaponIndex on
cg.predictedPlayerState, 0x47F555); only the animation runs on here. So an
SF the server never began plays through to its end (the gun never un-plays
an action it showed) in the mode the gun is really in, and a real one
changes the model on its click's command, where prediction commits the mode.
The owner's choice: MW2's rule, for now. If prediction has since put another
gun in that slot, the picture keeps its own gun's mode.
=================
*/
qboolean CG_WeapPicture_Auto( const playerState_t *picture, const playerState_t *predicted ) {
	int slot = picture->stats[STAT_ACTIVE_SLOT];
	if ( slot < 0 || slot >= SLOT_COUNT ) {
		return qfalse;
	}
	if ( predicted->stats[STAT_SLOT_PRIMARY + slot] != picture->stats[STAT_SLOT_PRIMARY + slot] ||
		( ( predicted->slotFlags[slot] ^ picture->slotFlags[slot] ) & BG_GUN_GENERATION ) ) {
		predicted = picture;
	}
	return ( predicted->slotFlags[slot] & BG_GUN_AUTO ) != 0;
}
