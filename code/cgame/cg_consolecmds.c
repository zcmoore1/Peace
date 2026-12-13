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
// cg_consolecmds.c -- text commands typed in at the local console, or
// executed by a key binding

#include "cg_local.h"
#ifdef MISSIONPACK
#include "../ui/ui_shared.h"
extern menuDef_t *menuScoreboard;
#endif



void CG_TargetCommand_f( void ) {
	int		targetNum;
	char	test[4];

	targetNum = CG_CrosshairPlayer();
	if ( targetNum == -1 ) {
		return;
	}

	trap_Argv( 1, test, 4 );
	trap_SendClientCommand( va( "gc %i %i", targetNum, atoi( test ) ) );
}



/*
=================
CG_SizeUp_f

Keybinding command
=================
*/
static void CG_SizeUp_f (void) {
	trap_Cvar_Set("cg_viewsize", va("%i",(int)(cg_viewsize.integer+10)));
}


/*
=================
CG_SizeDown_f

Keybinding command
=================
*/
static void CG_SizeDown_f (void) {
	trap_Cvar_Set("cg_viewsize", va("%i",(int)(cg_viewsize.integer-10)));
}


/*
=============
CG_Viewpos_f

Debugging command to print the current position
=============
*/
static void CG_Viewpos_f (void) {
	CG_Printf ("(%i %i %i) : %i\n", (int)cg.refdef.vieworg[0],
		(int)cg.refdef.vieworg[1], (int)cg.refdef.vieworg[2],
		(int)cg.refdefViewAngles[YAW]);
}


/*
=============
CG_HelloWorld_f

Sanity check command to confirm the cgame module built and loaded
=============
*/
static void CG_HelloWorld_f (void) {
	CG_Printf ("Hello World!!\n");
}


static void CG_ScoresDown_f( void ) {

#ifdef MISSIONPACK
		CG_BuildSpectatorString();
#endif
	if ( cg.scoresRequestTime + 2000 < cg.time ) {
		// the scores are more than two seconds out of data,
		// so request new ones
		cg.scoresRequestTime = cg.time;
		trap_SendClientCommand( "score" );

		// leave the current scores up if they were already
		// displayed, but if this is the first hit, clear them out
		if ( !cg.showScores ) {
			cg.showScores = qtrue;
			cg.numScores = 0;
		}
	} else {
		// show the cached contents even if they just pressed if it
		// is within two seconds
		cg.showScores = qtrue;
	}
}

static void CG_ScoresUp_f( void ) {
	if ( cg.showScores ) {
		cg.showScores = qfalse;
		cg.scoreFadeTime = cg.time;
	}
}

#ifdef MISSIONPACK
extern menuDef_t *menuScoreboard;
void Menu_Reset( void );			// FIXME: add to right include file

static void CG_LoadHud_f( void) {
  char buff[1024];
	const char *hudSet;
  memset(buff, 0, sizeof(buff));

	String_Init();
	Menu_Reset();
	
	trap_Cvar_VariableStringBuffer("cg_hudFiles", buff, sizeof(buff));
	hudSet = buff;
	if (hudSet[0] == '\0') {
		hudSet = "ui/hud.txt";
	}

	CG_LoadMenus(hudSet);
  menuScoreboard = NULL;
}


static void CG_scrollScoresDown_f( void) {
	if (menuScoreboard && cg.scoreBoardShowing) {
		Menu_ScrollFeeder(menuScoreboard, FEEDER_SCOREBOARD, qtrue);
		Menu_ScrollFeeder(menuScoreboard, FEEDER_REDTEAM_LIST, qtrue);
		Menu_ScrollFeeder(menuScoreboard, FEEDER_BLUETEAM_LIST, qtrue);
	}
}


static void CG_scrollScoresUp_f( void) {
	if (menuScoreboard && cg.scoreBoardShowing) {
		Menu_ScrollFeeder(menuScoreboard, FEEDER_SCOREBOARD, qfalse);
		Menu_ScrollFeeder(menuScoreboard, FEEDER_REDTEAM_LIST, qfalse);
		Menu_ScrollFeeder(menuScoreboard, FEEDER_BLUETEAM_LIST, qfalse);
	}
}


static void CG_spWin_f( void) {
	trap_Cvar_Set("cg_cameraOrbit", "2");
	trap_Cvar_Set("cg_cameraOrbitDelay", "35");
	trap_Cvar_Set("cg_thirdPerson", "1");
	trap_Cvar_Set("cg_thirdPersonAngle", "0");
	trap_Cvar_Set("cg_thirdPersonRange", "100");
	CG_AddBufferedSound(cgs.media.winnerSound);
	//trap_S_StartLocalSound(cgs.media.winnerSound, CHAN_ANNOUNCER);
	CG_CenterPrint("YOU WIN!", SCREEN_HEIGHT * .30, 0);
}

static void CG_spLose_f( void) {
	trap_Cvar_Set("cg_cameraOrbit", "2");
	trap_Cvar_Set("cg_cameraOrbitDelay", "35");
	trap_Cvar_Set("cg_thirdPerson", "1");
	trap_Cvar_Set("cg_thirdPersonAngle", "0");
	trap_Cvar_Set("cg_thirdPersonRange", "100");
	CG_AddBufferedSound(cgs.media.loserSound);
	//trap_S_StartLocalSound(cgs.media.loserSound, CHAN_ANNOUNCER);
	CG_CenterPrint("YOU LOSE...", SCREEN_HEIGHT * .30, 0);
}

#endif

static void CG_TellTarget_f( void ) {
	int		clientNum;
	char	command[128];
	char	message[128];

	clientNum = CG_CrosshairPlayer();
	if ( clientNum == -1 ) {
		return;
	}

	trap_Args( message, 128 );
	Com_sprintf( command, 128, "tell %i %s", clientNum, message );
	trap_SendClientCommand( command );
}

static void CG_TellAttacker_f( void ) {
	int		clientNum;
	char	command[128];
	char	message[128];

	clientNum = CG_LastAttacker();
	if ( clientNum == -1 ) {
		return;
	}

	trap_Args( message, 128 );
	Com_sprintf( command, 128, "tell %i %s", clientNum, message );
	trap_SendClientCommand( command );
}

#ifdef MISSIONPACK
static void CG_VoiceTellTarget_f( void ) {
	int		clientNum;
	char	command[128];
	char	message[128];

	clientNum = CG_CrosshairPlayer();
	if ( clientNum == -1 ) {
		return;
	}

	trap_Args( message, 128 );
	Com_sprintf( command, 128, "vtell %i %s", clientNum, message );
	trap_SendClientCommand( command );
}

static void CG_VoiceTellAttacker_f( void ) {
	int		clientNum;
	char	command[128];
	char	message[128];

	clientNum = CG_LastAttacker();
	if ( clientNum == -1 ) {
		return;
	}

	trap_Args( message, 128 );
	Com_sprintf( command, 128, "vtell %i %s", clientNum, message );
	trap_SendClientCommand( command );
}

static void CG_NextTeamMember_f( void ) {
  CG_SelectNextPlayer();
}

static void CG_PrevTeamMember_f( void ) {
  CG_SelectPrevPlayer();
}

// ASS U ME's enumeration order as far as task specific orders, OFFENSE is zero, CAMP is last
//
static void CG_NextOrder_f( void ) {
	clientInfo_t *ci = cgs.clientinfo + cg.snap->ps.clientNum;
	if (ci) {
		if (!ci->teamLeader && sortedTeamPlayers[cg_currentSelectedPlayer.integer] != cg.snap->ps.clientNum) {
			return;
		}
	}
	if (cgs.currentOrder < TEAMTASK_CAMP) {
		cgs.currentOrder++;

		if (cgs.currentOrder == TEAMTASK_RETRIEVE) {
			if (!CG_OtherTeamHasFlag()) {
				cgs.currentOrder++;
			}
		}

		if (cgs.currentOrder == TEAMTASK_ESCORT) {
			if (!CG_YourTeamHasFlag()) {
				cgs.currentOrder++;
			}
		}

	} else {
		cgs.currentOrder = TEAMTASK_OFFENSE;
	}
	cgs.orderPending = qtrue;
	cgs.orderTime = cg.time + 3000;
}


static void CG_ConfirmOrder_f (void ) {
	trap_SendConsoleCommand(va("cmd vtell %d %s\n", cgs.acceptLeader, VOICECHAT_YES));
	trap_SendConsoleCommand("+button5; wait; -button5");
	if (cg.time < cgs.acceptOrderTime) {
		trap_SendClientCommand(va("teamtask %d\n", cgs.acceptTask));
		cgs.acceptOrderTime = 0;
	}
}

static void CG_DenyOrder_f (void ) {
	trap_SendConsoleCommand(va("cmd vtell %d %s\n", cgs.acceptLeader, VOICECHAT_NO));
	trap_SendConsoleCommand("+button6; wait; -button6");
	if (cg.time < cgs.acceptOrderTime) {
		cgs.acceptOrderTime = 0;
	}
}

static void CG_TaskOffense_f (void ) {
	if (cgs.gametype == GT_CTF || cgs.gametype == GT_1FCTF) {
		trap_SendConsoleCommand(va("cmd vsay_team %s\n", VOICECHAT_ONGETFLAG));
	} else {
		trap_SendConsoleCommand(va("cmd vsay_team %s\n", VOICECHAT_ONOFFENSE));
	}
	trap_SendClientCommand(va("teamtask %d\n", TEAMTASK_OFFENSE));
}

static void CG_TaskDefense_f (void ) {
	trap_SendConsoleCommand(va("cmd vsay_team %s\n", VOICECHAT_ONDEFENSE));
	trap_SendClientCommand(va("teamtask %d\n", TEAMTASK_DEFENSE));
}

static void CG_TaskPatrol_f (void ) {
	trap_SendConsoleCommand(va("cmd vsay_team %s\n", VOICECHAT_ONPATROL));
	trap_SendClientCommand(va("teamtask %d\n", TEAMTASK_PATROL));
}

static void CG_TaskCamp_f (void ) {
	trap_SendConsoleCommand(va("cmd vsay_team %s\n", VOICECHAT_ONCAMPING));
	trap_SendClientCommand(va("teamtask %d\n", TEAMTASK_CAMP));
}

static void CG_TaskFollow_f (void ) {
	trap_SendConsoleCommand(va("cmd vsay_team %s\n", VOICECHAT_ONFOLLOW));
	trap_SendClientCommand(va("teamtask %d\n", TEAMTASK_FOLLOW));
}

static void CG_TaskRetrieve_f (void ) {
	trap_SendConsoleCommand(va("cmd vsay_team %s\n", VOICECHAT_ONRETURNFLAG));
	trap_SendClientCommand(va("teamtask %d\n", TEAMTASK_RETRIEVE));
}

static void CG_TaskEscort_f (void ) {
	trap_SendConsoleCommand(va("cmd vsay_team %s\n", VOICECHAT_ONFOLLOWCARRIER));
	trap_SendClientCommand(va("teamtask %d\n", TEAMTASK_ESCORT));
}

static void CG_TaskOwnFlag_f (void ) {
	trap_SendConsoleCommand(va("cmd vsay_team %s\n", VOICECHAT_IHAVEFLAG));
}

static void CG_TauntKillInsult_f (void ) {
	trap_SendConsoleCommand("cmd vsay kill_insult\n");
}

static void CG_TauntPraise_f (void ) {
	trap_SendConsoleCommand("cmd vsay praise\n");
}

static void CG_TauntTaunt_f (void ) {
	trap_SendConsoleCommand("cmd vtaunt\n");
}

static void CG_TauntDeathInsult_f (void ) {
	trap_SendConsoleCommand("cmd vsay death_insult\n");
}

static void CG_TauntGauntlet_f (void ) {
	trap_SendConsoleCommand("cmd vsay kill_gauntlet\n");
}

static void CG_TaskSuicide_f (void ) {
	int		clientNum;
	char	command[128];

	clientNum = CG_CrosshairPlayer();
	if ( clientNum == -1 ) {
		return;
	}

	Com_sprintf( command, 128, "tell %i suicide", clientNum );
	trap_SendClientCommand( command );
}



/*
==================
CG_TeamMenu_f
==================
*/
/*
static void CG_TeamMenu_f( void ) {
  if (trap_Key_GetCatcher() & KEYCATCH_CGAME) {
    CG_EventHandling(CGAME_EVENT_NONE);
    trap_Key_SetCatcher(0);
  } else {
    CG_EventHandling(CGAME_EVENT_TEAMMENU);
    //trap_Key_SetCatcher(KEYCATCH_CGAME);
  }
}
*/

/*
==================
CG_EditHud_f
==================
*/
/*
static void CG_EditHud_f( void ) {
  //cls.keyCatchers ^= KEYCATCH_CGAME;
  //VM_Call (cgvm, CG_EVENT_HANDLING, (cls.keyCatchers & KEYCATCH_CGAME) ? CGAME_EVENT_EDITHUD : CGAME_EVENT_NONE);
}
*/

#endif

/*
==================
CG_StartOrbit_f
==================
*/

static void CG_StartOrbit_f( void ) {
	char var[MAX_TOKEN_CHARS];

	trap_Cvar_VariableStringBuffer( "developer", var, sizeof( var ) );
	if ( !atoi(var) ) {
		return;
	}
	if (cg_cameraOrbit.value != 0) {
		trap_Cvar_Set ("cg_cameraOrbit", "0");
		trap_Cvar_Set("cg_thirdPerson", "0");
	} else {
		trap_Cvar_Set("cg_cameraOrbit", "5");
		trap_Cvar_Set("cg_thirdPerson", "1");
		trap_Cvar_Set("cg_thirdPersonAngle", "0");
		trap_Cvar_Set("cg_thirdPersonRange", "100");
	}
}

/*
static void CG_Camera_f( void ) {
	char name[1024];
	trap_Argv( 1, name, sizeof(name));
	if (trap_loadCamera(name)) {
		cg.cameraMode = qtrue;
		trap_startCamera(cg.time);
	} else {
		CG_Printf ("Unable to load camera %s\n",name);
	}
}
*/


typedef struct {
	char	*cmd;
	void	(*function)(void);
} consoleCommand_t;


/*
=================
CG_PeaceDump_f

One command that prints everything worth knowing about the local player's
weapon state in a single pasteable block. Beats scrolling the console when
something misbehaves - and pairs with "condump" to get it into a file.

  peacedump                  print to console
  peacedump; condump out.txt print, then write the whole console to a file
=================
*/
static const char *CG_PD_StateName( int st ) {
	switch ( st ) {
	case WEAPON_READY:			return "READY";
	case WEAPON_RAISING:		return "RAISING";
	case WEAPON_DROPPING:		return "DROPPING";
	case WEAPON_LADDER:		return "LADDER";
	case WEAPON_FIRING:			return "FIRING";
	case WEAPON_BOLTING:         return "BOLTING";
	case WEAPON_RELOADING:		return "RELOADING";
	case WEAPON_SPRINT_IN:		return "SPRINT_IN";
	case WEAPON_SPRINTING:		return "SPRINTING";
	case WEAPON_SPRINT_OUT:		return "SPRINT_OUT";
	default:					return "?";
	}
}

const char *CG_WeaponSequenceName( int seq ) {
	switch ( seq ) {
	case RSEQ_START:	return "START";
	case RSEQ_LOOP:		return "LOOP";
	case RSEQ_END:		return "END";
	case ASEQ_FIRE:        return "FIRE";
	case ASEQ_SELECT_AUTO: return "SELECT_AUTO";
	case ASEQ_SELECT_SEMI: return "SELECT_SEMI";
	default:			return "?";
	}
}

static void CG_PeaceDump_f( void ) {
	playerState_t			*ps = &cg.predictedPlayerState;
	const bg_weaponReload_t	*rl;
	const bg_weaponNote_t	*n;
	int						w, i;

	w  = ps->weapon;
	rl = BG_WeaponReload( w );

	CG_Printf( "---------------- peacedump ----------------\n" );
	if (cg.deadweightTicket) CG_Printf("deadweight picker\n");
	if (ps->stats[STAT_USE_TARGET] == BG_USE_CHANGE_KIT)
		CG_Printf("deadweight progress %i/1000\n", ps->stats[STAT_USE_PROGRESS]);
	CG_Printf( "perks    mask %i", ps->perks );
	for ( i = 1; i < BG_PERK_COUNT; i++ )
		if ( BG_HasPerk(ps, i) ) CG_Printf( "   %s", BG_Perk(i)->name );
	CG_Printf( "\n" );
	CG_Printf( "aim      clock %.3f   speed x%.2f\n", cg.adsFrac, BG_AdsSpeedScale( ps ) );
	CG_Printf( "replay   %i   viewer %i   camera %i   snapshot %i\n",
		!!CG_Killcam_Active(), cg.clientNum, ps->clientNum, cg.snap ? cg.snap->serverTime : 0 );
	CG_Printf( "position %.1f %.1f %.1f   ground %i   health %i\n",
		ps->origin[0], ps->origin[1], ps->origin[2], ps->groundEntityNum,
		ps->stats[STAT_HEALTH] );
	CG_Printf( "movement base %i   moveClass %i   classScale %.4f   velocity %.1f %.1f %.1f\n",
		ps->speed, ps->moveClass, BG_MoveClassScale(ps), ps->velocity[0], ps->velocity[1], ps->velocity[2] );
	if ( cgs.gametype == GT_SND ) {
		CG_Printf( "snd      %s\n", CG_ConfigString(CS_SND) );
		CG_Printf( "sites    %s\n", CG_ConfigString(CS_SND_SITES) );
		CG_Printf( "use      target %i   progress %i / 1000\n",
			ps->stats[STAT_USE_TARGET], ps->stats[STAT_USE_PROGRESS] );
	}
	CG_Printf( "weapon   %i   state %s   wTime %i\n",
		w, CG_PD_StateName( ps->weaponstate ), ps->weaponTime );
	CG_Printf( "anim     elapsed %i   seq %s   pendingMag %s\n",
		ps->weaponAnimTime, CG_WeaponSequenceName( ps->weaponAnimSeq ),
		( ps->pm_flags & PMF_PENDING_MAG ) ? "YES" : "no" );
	CG_Printf( "flags    sprint %s  ads %s  ducked %s  prone %s  crawlStopped %s\n",
		( ps->pm_flags & PMF_SPRINTING ) ? "Y" : "n",
		( ps->pm_flags & PMF_ADS )       ? "Y" : "n",
		( ps->pm_flags & PMF_DUCKED )    ? "Y" : "n",
		( ps->pm_flags & PMF_PRONE )     ? "Y" : "n",
		( ps->pm_flags & PMF_PRONEMOVE_OVERRIDDEN ) ? "Y" : "n" );
	// MW2's stance: the eye (Peace units) and its leg (MW2 units above the
	// feet), the prone body, and what the last command asked (the client's
	// stance itself is the client's: cl_debugButtons prints it)
	{
		usercmd_t	cmd;
		int			bits;
		trap_GetUserCmd( trap_GetCurrentCmdNumber(), &cmd );
		bits = cmd.buttons & BUTTON_STANCE_MASK;
		CG_Printf( "stance   eye %.3f   target %i   leg %i (%s) %i ms   cmd %s%s%s%s\n",
			ps->viewheight, ps->viewHeightTarget, ps->viewHeightLerpTarget,
			ps->viewHeightLerpDown ? "down" : "up", ps->viewHeightLerpTime,
			bits ? "" : "stand", ( bits & BUTTON_PRONE ) ? "PRONE " : "",
			( bits & BUTTON_CROUCH ) ? "CROUCH " : "", ( bits & BUTTON_TEMP_STANCE ) ? "TEMP" : "" );
		CG_Printf( "prone    direction %.2f   pitch %.2f   torsoPitch %.2f\n",
			ps->proneDirection, ps->proneDirectionPitch, ps->proneTorsoPitch );
	}

	if (BG_HasSelector(ps, ps->weapon)) CG_Printf("selector %s, action elapsed %i ms\n",
		(ps->slotFlags[ps->stats[STAT_ACTIVE_SLOT]] & BG_GUN_AUTO) ? "AUTO" : "SEMI", ps->weaponAnimTime);
	CG_Printf( "slots    primary %i   secondary %i   active %i\n",
		ps->stats[STAT_SLOT_PRIMARY], ps->stats[STAT_SLOT_SECONDARY],
		ps->stats[STAT_ACTIVE_SLOT] );
	CG_Printf("pickup   target %i   progress %i   slot %i   held %i   selection %i   firstDraw %i\n",
		ps->pickupTarget, ps->pickupTime, ps->pickupSlot, ps->pickupHeld, cg.weaponSelectSlot, ps->weaponDraw);
	// The server's use hint, as the snapshot gave it (pmove never writes either).
	// The index is sticky (MW2's cursorHintEntIndex); ENTITYNUM_NONE is the sea
	// lion: what it named was used and freed, and nothing has replaced it. The
	// type (MW2's cursorHint) says what is usable right now.
	if ( ps->cursorHintEntIndex == ENTITYNUM_NONE ) {
		CG_Printf( "usehint  none: SEA LION (equipment in a quick raise, or from empty hands, comes straight out)" );
	} else if ( ps->cursorHintEntIndex == ENTITYNUM_WORLD ) {
		CG_Printf( "usehint  %i: a bomb site or the bomb (no sea lion)", ps->cursorHintEntIndex );
	} else if ( ps->cursorHintEntIndex == 0 ) {
		CG_Printf( "usehint  0: nothing hinted this life yet (no sea lion)" );
	} else {
		const entityState_t *hint = &cg_entities[ps->cursorHintEntIndex].currentState;
		bg_weaponInstance_t gun;
		if ( hint->eType == ET_MISSILE && hint->weapon == WP_THROWING_KNIFE )
			CG_Printf( "usehint  %i: a throwing knife (no sea lion until it is taken)", ps->cursorHintEntIndex );
		else if ( hint->eType == ET_MISSILE && hint->weapon == WP_TACTICAL_INSERTION )
			CG_Printf( "usehint  %i: %s Tactical Insertion (no sea lion until it is picked up or smashed)",
				ps->cursorHintEntIndex, hint->clientNum == ps->clientNum ? "your" : "another player's" );
		else if ( BG_WeaponItem( hint, &gun ) )
			CG_Printf( "usehint  %i: a floor gun, weapon %i (no sea lion)", ps->cursorHintEntIndex, gun.weapon );
		else
			CG_Printf( "usehint  %i: last seen as entity type %i (no sea lion)", ps->cursorHintEntIndex, hint->eType );
	}
	CG_Printf( "   usable now: %s\n", CG_CursorHintName( ps->cursorHint ) );
	for (i = 0; i < SLOT_COUNT; i++) {
		bg_weaponInstance_t gun;
		BG_GetSlot(ps, i, &gun);
		CG_Printf("inventory %i   weapon %i   attachments %i   ammo %i / %i   flags %i\n",
			i, gun.weapon, gun.attachments, gun.ammo, gun.reserve, gun.flags);
		if (BG_AlternateWeapon(gun.weapon))
			CG_Printf("   underbarrel %i / %i   selected %s   requested %s\n",
				gun.altAmmo, gun.altReserve, gun.flags & BG_GUN_ALTERNATE ? "underbarrel" : "rifle",
				cg.weaponSelectSlot == i && cg.weaponSelectAlternate ? "underbarrel" : "rifle");
	}
	if (cg.snap) for (i = 0; i < cg.snap->numEntities; i++) {
		const entityState_t *item = &cg.snap->entities[i];
		bg_weaponInstance_t gun;
		vec3_t origin;
		if (!BG_WeaponItem(item, &gun)) continue;
		BG_EvaluateTrajectory(&item->pos, cg.snap->serverTime, origin);
		CG_Printf("floor    entity %i   weapon %i   attachments %i   ammo %i / %i   at %.1f %.1f %.1f\n",
			item->number, gun.weapon, gun.attachments, gun.ammo, gun.reserve, origin[0], origin[1], origin[2]);
		if (BG_AlternateWeapon(gun.weapon))
			CG_Printf("   underbarrel %i / %i   flags %i\n", gun.altAmmo, gun.altReserve, gun.flags);
	}
	if (cg.snap) for (i = 0; i < cg.snap->numEntities; i++) {
		const entityState_t *ti = &cg.snap->entities[i];
		if (ti->eType != ET_MISSILE || ti->weapon != WP_TACTICAL_INSERTION) continue;
		CG_Printf("insertion entity %i   owner %i%s   team %i   yaw %.1f   at %.1f %.1f %.1f\n",
			ti->number, ti->clientNum, ti->clientNum == ps->clientNum ? " (you)" : "", ti->generic1,
			ti->angles[YAW], ti->pos.trBase[0], ti->pos.trBase[1], ti->pos.trBase[2]);
	}
	CG_Printf( "ammo     mag %i / reserve %i        owned mask 0x%04x\n",
		ps->ammo[w], ps->ammoReserve[w], ps->stats[STAT_WEAPONS] );
	CG_Printf( "equip    lethal %i (weapon %i)   tactical %i   semtex %i   knife %i   insertion %i\n",
		ps->ammo[BG_LethalWeapon(ps)], BG_LethalWeapon(ps), ps->ammo[WP_FLASH], ps->ammo[WP_SEMTEX],
		ps->ammo[WP_THROWING_KNIFE], ps->ammo[WP_TACTICAL_INSERTION] );
	CG_Printf( "action   type %i   fired %i   held %i   fuse %i%s\n",
		ps->weaponAction & WA_TYPE_MASK, !!(ps->weaponAction & WA_FIRED),
		(ps->weaponAction & WA_HELD_MASK) >> WA_HELD_SHIFT, ps->grenadeTimeLeft,
		ps->grenadeTimeLeft < 0 ? " (cooked out)" : "" );
	CG_Printf("selection requested %i   cancelAck %i   recovering %i\n", cg.weaponSelect,
		!!(ps->weaponAction & WA_RETURNING), !!(ps->weaponAction & WA_RECOVERING));

	CG_Printf( "timings  drop %i  raise %i  sprintIn %i  sprintOut %i\n",
		BG_WeaponDropTime( w ), BG_WeaponRaiseTime( w ),
		BG_WeaponSprintInTime( w ), BG_WeaponSprintOutTime( w ) );
	CG_Printf( "ladder   attached %i  holster %i  detached %i  facing %.1f  drop %i\n",
		!!(ps->stats[STAT_LADDER] & LADDER_ATTACHED),
		!!(ps->stats[STAT_LADDER] & LADDER_HOLSTER),
		!!(ps->stats[STAT_LADDER] & LADDER_JUMP_OFF),
		LADDER_FACING( ps->stats[STAT_LADDER] ), BG_LADDER_DROP_TIME );

	for ( i = 0; i < RSEQ_COUNT; i++ ) {
		CG_Printf( "reload   %-5s len %4i  notes:", CG_WeaponSequenceName( i ), BG_ReloadSegmentTime(ps, i) );
		n = rl->seg[i].notes;
		if ( !n || n->note == WNOTE_NONE ) {
			CG_Printf( " (none)" );
		} else {
			for ( ; n->note != WNOTE_NONE; n++ ) {
				CG_Printf( " [%i:%s%s]", BG_ReloadTime(ps, n->time),
					( n->note == WNOTE_MAG_OUT )    ? "MAG_OUT"     :
					( n->note == WNOTE_MAG_IN )     ? "MAG_IN"      :
					( n->note == WNOTE_BOLT_CLOSED )? "BOLT_CLOSED" : "?",
					( n->note == WNOTE_MAG_IN || n->note == WNOTE_BOLT_CLOSED )
						? ( n->param > 0 ? " +n" : " fill" ) : "" );
			}
		}
		CG_Printf( "\n" );
	}
	CG_Printf( "-------------------------------------------\n" );
}

static void CG_Class_f( void ) {
	bg_class_t loadout;
	char text[BG_CLASS_STRING_SIZE], arg[32];
	int selected, i;
	int ticket = 0;
	if (cg.snap && !(cg.snap->ps.pm_flags & PMF_FOLLOW) &&
		!cg.demoPlayback && !(cg.snap->snapFlags & SNAPFLAG_REPLAY))
		ticket = cg.deadweightTicket;
	if ( trap_Argc() < 2 ) {
		if (ticket) {
#ifdef MISSIONPACK
			CG_Printf("Use class 0-%i to choose a kit or class back to cancel.\n",
				BG_ClassCount() + BG_CUSTOM_CLASS_COUNT - 1);
#else
			trap_SendConsoleCommand(va("ui_deadweight %i\n", ticket));
#endif
		} else trap_SendConsoleCommand("ui_classes\n");
		return;
	}
	Q_strncpyz(arg, CG_Argv(1), sizeof(arg));
	if (ticket && !Q_stricmp(arg, "back")) {
		trap_SendClientCommand(va("dwselect %i back", ticket));
		return;
	}
	if ( !arg[0] || strlen(arg) > 2 ) return;
	for ( i = 0; arg[i]; i++ ) {
		if ( arg[i] < '0' || arg[i] > '9' ) {
			CG_Printf("Use class 0-%i, or class to open Loadouts.\n", BG_ClassCount() + BG_CUSTOM_CLASS_COUNT - 1);
			return;
		}
	}
	selected = atoi(arg);
	if ( selected < 0 || selected >= BG_ClassCount() + BG_CUSTOM_CLASS_COUNT ) return;
	if ( selected < BG_ClassCount() ) loadout = *BG_Class(selected);
	else {
		Com_sprintf(arg, sizeof(arg), "peace_class_%i", selected - BG_ClassCount());
		trap_Cvar_VariableStringBuffer(arg, text, sizeof(text));
		if ( !BG_ParseClass(text, &loadout) ) {
			CG_Printf("Create this custom class in Loadouts first.\n");
			return;
		}
	}
	if ( !BG_SerializeClass(&loadout, text, sizeof(text)) ) return;
	if (ticket) {
		if (selected < BG_ClassCount()) trap_SendClientCommand(va("dwselect %i %i", ticket, selected));
		else trap_SendClientCommand(va("dwselect %i \"%s\"", ticket, text));
		return;
	}
	trap_Cvar_Set("peace_loadout", text);
	Com_sprintf(arg, sizeof(arg), "%i", selected);
	trap_Cvar_Set("peace_classSelected", arg);
	CG_Printf("Selected %s. Applies on your next spawn.\n", loadout.name);
}

static consoleCommand_t	commands[] = {
	{ "class", CG_Class_f },
	{ "testgun", CG_TestGun_f },
	{ "testmodel", CG_TestModel_f },
	{ "nextframe", CG_TestModelNextFrame_f },
	{ "prevframe", CG_TestModelPrevFrame_f },
	{ "nextskin", CG_TestModelNextSkin_f },
	{ "prevskin", CG_TestModelPrevSkin_f },
	{ "viewpos", CG_Viewpos_f },
	{ "peacedump", CG_PeaceDump_f },
	{ "helloworld", CG_HelloWorld_f },
	{ "+scores", CG_ScoresDown_f },
	{ "-scores", CG_ScoresUp_f },
	{ "+zoom", CG_ZoomDown_f },
	{ "-zoom", CG_ZoomUp_f },
	{ "sizeup", CG_SizeUp_f },
	{ "sizedown", CG_SizeDown_f },
	{ "weapnext", CG_NextWeapon_f },
	{ "weapalt", CG_AltWeapon_f },
	{ "weapprev", CG_PrevWeapon_f },
	{ "weapon", CG_Weapon_f },
	{ "tcmd", CG_TargetCommand_f },
	{ "tell_target", CG_TellTarget_f },
	{ "tell_attacker", CG_TellAttacker_f },
#ifdef MISSIONPACK
	{ "vtell_target", CG_VoiceTellTarget_f },
	{ "vtell_attacker", CG_VoiceTellAttacker_f },
	{ "loadhud", CG_LoadHud_f },
	{ "nextTeamMember", CG_NextTeamMember_f },
	{ "prevTeamMember", CG_PrevTeamMember_f },
	{ "nextOrder", CG_NextOrder_f },
	{ "confirmOrder", CG_ConfirmOrder_f },
	{ "denyOrder", CG_DenyOrder_f },
	{ "taskOffense", CG_TaskOffense_f },
	{ "taskDefense", CG_TaskDefense_f },
	{ "taskPatrol", CG_TaskPatrol_f },
	{ "taskCamp", CG_TaskCamp_f },
	{ "taskFollow", CG_TaskFollow_f },
	{ "taskRetrieve", CG_TaskRetrieve_f },
	{ "taskEscort", CG_TaskEscort_f },
	{ "taskSuicide", CG_TaskSuicide_f },
	{ "taskOwnFlag", CG_TaskOwnFlag_f },
	{ "tauntKillInsult", CG_TauntKillInsult_f },
	{ "tauntPraise", CG_TauntPraise_f },
	{ "tauntTaunt", CG_TauntTaunt_f },
	{ "tauntDeathInsult", CG_TauntDeathInsult_f },
	{ "tauntGauntlet", CG_TauntGauntlet_f },
	{ "spWin", CG_spWin_f },
	{ "spLose", CG_spLose_f },
	{ "scoresDown", CG_scrollScoresDown_f },
	{ "scoresUp", CG_scrollScoresUp_f },
#endif
	{ "startOrbit", CG_StartOrbit_f },
	//{ "camera", CG_Camera_f },
	{ "loaddeferred", CG_LoadDeferredPlayers }	
};


/*
=================
CG_ConsoleCommand

The string has been tokenized and can be retrieved with
Cmd_Argc() / Cmd_Argv()
=================
*/
qboolean CG_ConsoleCommand( void ) {
	const char	*cmd;
	int		i;

	cmd = CG_Argv(0);

	for ( i = 0 ; i < ARRAY_LEN( commands ) ; i++ ) {
		if ( !Q_stricmp( cmd, commands[i].cmd ) ) {
			commands[i].function();
			return qtrue;
		}
	}

	return qfalse;
}


/*
=================
CG_InitConsoleCommands

Let the client system know about all of our commands
so it can perform tab completion
=================
*/
void CG_InitConsoleCommands( void ) {
	int		i;

	for ( i = 0 ; i < ARRAY_LEN( commands ) ; i++ ) {
		trap_AddCommand( commands[i].cmd );
	}

	//
	// the game server will interpret these commands, which will be automatically
	// forwarded to the server after they are not recognized locally
	//
	trap_AddCommand ("kill");
	trap_AddCommand ("say");
	trap_AddCommand ("say_team");
	trap_AddCommand ("tell");
#ifdef MISSIONPACK
	trap_AddCommand ("vsay");
	trap_AddCommand ("vsay_team");
	trap_AddCommand ("vtell");
	trap_AddCommand ("vtaunt");
	trap_AddCommand ("vosay");
	trap_AddCommand ("vosay_team");
	trap_AddCommand ("votell");
#endif
	trap_AddCommand ("give");
	trap_AddCommand ("god");
	trap_AddCommand ("notarget");
	trap_AddCommand ("noclip");
	trap_AddCommand ("where");
	trap_AddCommand ("team");
	trap_AddCommand ("follow");
	trap_AddCommand ("follownext");
	trap_AddCommand ("followprev");
	trap_AddCommand ("levelshot");
	trap_AddCommand ("addbot");
	trap_AddCommand ("setviewpos");
	trap_AddCommand ("callvote");
	trap_AddCommand ("vote");
	trap_AddCommand ("callteamvote");
	trap_AddCommand ("teamvote");
	trap_AddCommand ("stats");
	trap_AddCommand ("teamtask");
	trap_AddCommand ("loaddefered");	// spelled wrong, but not changing for demo
}
