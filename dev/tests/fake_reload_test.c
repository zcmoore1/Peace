/* Fake reload, fake bullet and friends, end to end over a modelled network.
 *
 * Nothing in the game names these tricks. They come from MW2's use/reload:
 *  - use/reload (+usereload, the gamepad's X) is a server button. After each
 *    command the server's use code (BG_UpdateActivate) turns a press with
 *    nothing to use into a reload request bit on the playerState, and the
 *    weapon takes the bit as a reload press on the next command. The weapon
 *    does not read the bit during a quick action, and the server clears it
 *    after every command. The client never sets it: it gets it from a snapshot
 *    and replays its own commands over it;
 *  - the viewmodel never un-plays an action of the held gun that prediction
 *    later takes back (cg_weappicture.c).
 * A plain reload (+reload) is read by the weapon itself on both sides, so it
 * is predicted exactly and none of this happens with it.
 *
 * The network is ioquake3's transport with MW2's client clock and MW2's host:
 * the server ticks level.time in sv_fps frames and snapshots each frame; the
 * client keeps cl.serverTime one snapshot interval plus 16ms behind the newest
 * snapshot (CL_SetCGameTime, and CL_AdjustTimeDelta through the REAL
 * CL_DriftTimeDelta of code/client/cl_timedelta.c) and stamps commands with it;
 * cgame keeps the snapshots either side of that time and predicts from the
 * later one, nextSnap (CG_ProcessSnapshots, CG_PredictPlayerState); the server
 * runs each command on arrival (ClientThink_real clamps), then the use code.
 * At 0ms ping the client is your own host, and everything happens in
 * Com_Frame's order, with each snapshot read a frame after the server sent it
 * (HostFrame); with ping it is a remote server's client, by the millisecond.
 * The server sends snapshots as Peace's does, which is MW2's rule
 * (SV_SnapshotDue): your own host one every server frame, an internet client
 * one every 100ms while the server is an online game (sv_onlineGame, MW2's
 * onlinegame, on by default), else every 50ms.
 * The run-fakereload.sh build runs every own-host case through the REAL
 * Com_Frame and loopback as well (fake_reload_engine.c) and requires the same
 * outcome. Both sides run the REAL Pmove; the client draws with the REAL
 * cg_anim through the REAL picture rule. Gameplay timings come from the
 * shipped tables; only the network (frame rate, ping, offsets) and MW2's clock
 * constants are set here.
 *
 * FAKERELOAD_PROBE=1 prints the outcome of every tap time instead of checking.
 * FAKERELOAD_PHASES=1 prints the fake reload success rate against when X is
 * let go, over every snapshot phase.
 * FAKERELOAD_TRACE="action rtt-index tap knife-delay" (FAKERELOAD_GUN=m300 for
 * the rifle) prints one reload-then-knife chain frame by frame, both sides.
 * FAKERELOAD_SVFPS sets the server frame and snapshot rate (MW2's is 20, the
 * default and the shipped autoexec's sv_fps).
 * FAKERELOAD_CLOCK=1 prints the client's clock frame by frame, with no input.
 * FAKERELOAD_MAXPACKETS batches commands as cl_maxpackets does over the
 * internet; by default every frame sends, as on loopback and LAN (your own
 * host always does).
 * FAKERELOAD_BULLETS=1 prints the fake bullet's success over every snapshot
 * phase at every ping. With it (or the other print modes) FAKERELOAD_CLFRAME
 * sets the client frame (com_maxfps 85 is 12), FAKERELOAD_ONLINEGAME=0 gives
 * an internet client a snapshot every 50ms (sv_onlineGame 0) and
 * FAKERELOAD_HOSTHOLD=0 gives ioquake3's own host, which read its snapshots
 * without the held frame.
 * FAKERELOAD_SKREE=check runs the skree's checks alone (Skrees, below).
 * FAKERELOAD_MNAC=check runs the M NAC's checks alone (MNacs, below).
 * FAKERELOAD_HELD=check runs the withheld press checks alone
 * (TestWithheldPressKeepsHeld, TestWithheldShotKeepsSprintBlocked,
 * TestOffhandHandsBack, HeldThroughWithheld). */
#include "../../code/qcommon/q_shared.h"
#include "../../code/qcommon/qcommon.h"
#include "../../code/game/bg_public.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

void FakeReloadModel(pmove_t *move);
void FakeReloadPmove(pmove_t *move);
void FakeReloadPictureInit(void);
int  FakeReloadPicture(playerState_t *ps, int now, int msec);
int  FakeReloadIsReloadClip(int clip);
void FakeReloadMove(int weapon, int *drop, int *draw, int *ret, float *time, float *weight, float *dropLength);
void FakeReloadPictureReset(void);
int  FakeReloadNoteTime(int weapon, int seq, int kind);
void CG_WeapPicture_Reset(void);
int  CL_TimeDeltaGap(int delta, int newest, int prev, int realtime);
int  CL_DriftTimeDelta(int delta, int newest, int prev, int realtime, qboolean *extrapolated);
void CG_WeapPicture_BeginReplay(const playerState_t *base);
void CG_WeapPicture_ReplayStep(const playerState_t *before, const playerState_t *after, const entityState_t *item);
void CG_WeapPicture_Update(const playerState_t *predicted, const pmove_t *model, int first, int last,
	qboolean (*getCmd)(int, usercmd_t *));
const playerState_t *CG_WeapPicture_State(const playerState_t *predicted);
qboolean CG_WeapPicture_Auto(const playerState_t *picture, const playerState_t *predicted);

static int checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#ifndef FAKERELOAD_ENGINE	/* else the real ones, common.c's */
void QDECL Com_Printf(const char *fmt, ...) { (void)fmt; }
void QDECL Com_Error(int level, const char *fmt, ...) { (void)level; fprintf(stderr, "Com_Error %s\n", fmt); exit(1); }
#endif

static int SV_FRAME = 50;	/* sv_fps 20, MW2's; FAKERELOAD_SVFPS overrides */
#define SV_FRAME_FAST	8	/* sv_fps 125: your own host gets every frame */
static int CL_FRAME = 8;	/* 125 fps, one command per frame; FAKERELOAD_CLFRAME in the print modes */
/* MW2's client clock (iw4x.exe), kept here so the engine is checked against
 * MW2 and not against itself. */
#define CL_TIME_BACKOFF	16	/* target behind newest - interval, CL_AdjustTimeDelta 0x5a1aee */
#define CL_EXTRAP_GUARD	8	/* extrapolating at newest - 8, CL_SetCGameTime 0x5031ed */
#define CL_TIME_RESET	500	/* reset beyond this gap, 0x5a1b8a */
#define CL_TIME_FAST	100	/* halve beyond this gap, 0x5a1bcc */
#define CL_EXTRAP_BACK	2	/* back this much after an extrapolation, 0x5a1b36 */
#define RS_BACKUP	32		/* received snapshots kept (ioquake3's PACKET_BACKUP) */
#define MAXQ		4096
static int GUN = WP_SHOTGUN;	/* the gun in hand; the SPAS and the M300 have authored clips */
#define X			BUTTON_USE_RELOAD
#define R			BUTTON_RELOAD
#define TAP			16

enum { ACT_KNIFE, ACT_FRAG, ACT_SEMTEX_CANCEL, ACT_NONE, ACT_COUNT };
static const char *actName[ACT_COUNT] = { "knife", "frag", "semtex cancel", "gun at rest" };
#define NONE (-100000)
typedef struct {
	int action, button;					/* the reload button: X (use/reload) or R (+reload) */
	int reloadAt, reloadLen, knifeAt, knifeLen, adsAt, fireAt, fireLen;	/* ms after the gun is back */
	int reload2At, reload2Len;
	int fire2At, fire2Len;				/* a second pull of the trigger */
	int selectAt, selectLen;			/* the selector (the G19's Select Fire) */
	int swapAt;							/* the frame Y is pressed on: its command carries the
										 * swap button, the next ones slot 1 (cg_weapons.c) */
	int sprintAt, sprintLen;			/* sprint pressed */
	int adsUntil;						/* aim let go (NONE: held from adsAt on) */
	int forwardAt;						/* moving forward from here (NONE: standing) */
	int cancelHold;						/* the Semtex cancel's lethal button, kept down this long after its Y (0: 100ms) */
	int lethal;							/* the class's lethal equipment (0: the action's) */
	int lethalAt, lethalLen;			/* the lethal button pressed */
	int lungeDist, lungeYaw16;			/* the auto melee's answer on a knife press: MW2's lunge (0: none) */
} script_t;
typedef struct {
	int anchor;							/* client time the gun was seen back */
	int predReload, svReload, predReloadCmd, svReloadCmd;
	int svKnife, svShot, predShot, predShotCmd, svShotCmd;
	int reloadPicMs, knifePicMs, adsUnderReloadMs, adsUnderKnifeMs, detachedMs;
	int knifePicWithoutGunAction;		/* a knife drawn detached, with no gun action shown since rest */
	int detachedWhileFiring;			/* the picture kept the fake running over a real shot */
	int converged;						/* client prediction equals the server at the end */
	int svMinAmmo;						/* the server's fewest rounds in the magazine */
	int predHadReload, predHadKnife;	/* prediction showed one since the gun last rested */
	int unpredictedPic;					/* the picture drew a reload or knife prediction never had */
	int svShots, svRoundCmd[4];			/* rounds the server's magazine lost, and the commands the first four left on */
	int predAdsWhileReloading;			/* prediction aimed while prediction was reloading */
	int firstDetached, lastDetached;	/* the first and last frames the picture ran alone (ms from base; NONE: never) */
	int detachedNotReloading;			/* the picture ran alone showing anything but the reload */
	int pictureSprintedAlone;			/* the picture ran alone sprinting, prediction not */
	int pictureKeptFromPrediction;		/* the picture ran alone while prediction was not at rest */
	int pictureForgedButtons;			/* the picture's run recorded buttons other than prediction's */
	int pictureLunged;					/* the picture ran alone with a lunge prediction never had */
	int predHadLunge;					/* prediction lunged since the gun last rested */
	float predShift, svShift;			/* the furthest prediction and the server took the player from the start */
	int originConverged;				/* prediction's origin and velocity are the server's at the end */
} outcome_t;

static script_t S;
static outcome_t O;
static playerState_t svPs, clPred;
static bg_activate_t svUse;
static int levelTime, oneWay, startPress, startShift, base, startAmmo, curNow, recordFrom, lastPacket;
static int runAfter = 7500;	/* how long a run goes on after its press */
static int maxPackets;	/* 0: a packet every frame (loopback, LAN); else cl_maxpackets */
#define PENDING (-1)
static struct { int arrive; usercmd_t cmd; } cq[MAXQ];
static struct { int arrive, serverTime; playerState_t ps; } sq[MAXQ];
static usercmd_t cmds[MAXQ];
static int cqHead, cqTail, sqHead, sqTail, numCmds;
static int clDelta, clServerTime, clOldServerTime, clActive, clNewSnap, clSnapTime, clPrevSnapTime;
static qboolean clExtrap;
/* The client's received snapshots, numbered from 1, and cgame's snap and
 * nextSnap among them (0: none). */
static struct { int serverTime; playerState_t ps; } rs[RS_BACKUP];
static int rsLatest, cgProcessed, cgSnap, cgNext;
static const playerState_t *clBase;		/* what prediction starts from */
static int settle;						/* ms for the clock to reach its target */
static int snapInterval;				/* measured between received snapshots */
/* The clock seen at every client frame once it has settled. */
static struct { int leadMin, leadMax, ageMin, ageMax, intervalMin, intervalMax; } clk;
static int pictureDetached, sawGunActionInPicture;
static int clSeen;						/* the client has seen the gun go away */
static int onlineGame = 1;				/* sv_onlineGame; FAKERELOAD_ONLINEGAME in the print modes */
static int ownHost;						/* this run's client is the server's own host */
static int lastSnapTime;				/* the server's lastSnapshotTime for its one client */
static int codecSnapshots;				/* snapshots cross the real playerstate codec (MNacs) */
cvar_t *cl_shownet;						/* msg.c's */
/* SV_ClientSnapshotMsec, on the server's frames: what an internet client waits. */
static int RemoteInterval(void) {
	int msec = onlineGame ? 100 : 50;
	return (msec + SV_FRAME - 1) / SV_FRAME * SV_FRAME;
}
/* The interval the client of this ping gets: your own host every frame. */
static int SnapInterval(int rtt) { return rtt ? RemoteInterval() : SV_FRAME; }
/* The slow drift moves the delta at least 1ms a snapshot, from exactly on the
 * first snapshot to one interval plus the backoff behind. */
static int Settle(int rtt) { return (CL_TIME_BACKOFF + SnapInterval(rtt)) * SnapInterval(rtt); }
#ifdef FAKERELOAD_ENGINE
static int engineRuns;					/* runs on your own host also run through the real Com_Frame */
#endif
#define OTHER_GUN	WP_MACHINEGUN		/* slot 1: the gun Y goes to */
static int gunAttachment;				/* the gun's own attachment (else the class's) */
static int fullMag;						/* the gun starts with a full magazine */
static int otherPartial;				/* the slot-1 gun's magazine is not full (the skree) */
/* Command by command, by its index in cmds: the server after running it (the
 * gun's action closed, its magazine), and the client's frame that built it
 * (prediction, the picture, and the time of the last command its base had
 * run). */
typedef struct { int ran, weapon, state, closed, ammo, took; vec3_t origin, velocity; } svCmd_t;
typedef struct {
	int predWeapon, predState, predTime, picWeapon, picState, detached, baseTime;
	vec3_t predOrigin, predVelocity;	/* prediction after this command, in the frame that made it */
	int moveDrop, moveDraw, moveReturn;	/* the move layer drawn: the drop clip, a draw clip, easing home */
	float moveTime, moveWeight, dropLength;	/* where in its clip, how much of the picture; the drop clip's length */
} clFrame_t;
static svCmd_t svAt[MAXQ];
static clFrame_t clAt[MAXQ];
/* What the gun's action closes is closed: its pump or bolt paid, or, with
 * Select Fire, the SF's mode committed (the G19 starts semi-automatic). */
static int ActionClosed(const playerState_t *ps) {
	bg_weaponInstance_t g;
	BG_GetSlot(ps, SLOT_PRIMARY, &g);
	return gunAttachment == BG_ATTACHMENT_SWITCH ? (g.flags & BG_GUN_AUTO) != 0 : !(g.flags & BG_GUN_UNCHAMBERED);
}

static int Buttons(int now) {
	int b = 0, t;
	if (S.action == ACT_KNIFE && now >= startPress && now < startPress + TAP) b |= BUTTON_MELEE;
	if (S.action == ACT_FRAG && now >= startPress && now < startPress + TAP) b |= BUTTON_LETHAL;
	if (S.action == ACT_SEMTEX_CANCEL) {
		/* hold until the Semtex is out (the gun's quick drop and the
		   Semtex's prepare), then Y cancels it back to the gun: one press,
		   from the times of the press, not the state the server is in now */
		int out = BG_WeaponQuickDropTime(GUN) + BG_WeaponRaiseTime(WP_SEMTEX) + 200;
		if (now >= startPress && now < startPress + out + (S.cancelHold ? S.cancelHold : 100)) b |= BUTTON_LETHAL;
		if (now >= startPress + out && now < startPress + out + CL_FRAME) b |= BUTTON_WEAPON_SWAP;
	}
	if (base == NONE) return b;
	t = now - base;
	if (t >= S.reloadAt && t < S.reloadAt + S.reloadLen) b |= S.button;
	if (t >= S.reload2At && t < S.reload2At + S.reload2Len) b |= S.button;
	if (t >= S.knifeAt && t < S.knifeAt + S.knifeLen) b |= BUTTON_MELEE;
	if (S.adsAt != NONE && t >= S.adsAt && (S.adsUntil == NONE || t < S.adsUntil)) b |= BUTTON_ADS;
	if (S.sprintAt != NONE && t >= S.sprintAt && t < S.sprintAt + S.sprintLen) b |= BUTTON_SPRINT;
	if (S.lethalAt != NONE && t >= S.lethalAt && t < S.lethalAt + S.lethalLen) b |= BUTTON_LETHAL;
	if (t >= S.fireAt && t < S.fireAt + S.fireLen) b |= BUTTON_ATTACK;
	if (t >= S.fire2At && t < S.fire2At + S.fire2Len) b |= BUTTON_ATTACK;
	if (t >= S.selectAt && t < S.selectAt + S.selectLen) b |= BUTTON_SELECTFIRE;
	if (S.swapAt != NONE && t >= S.swapAt && t < S.swapAt + CL_FRAME) b |= BUTTON_WEAPON_SWAP;
	return b;
}

/* A knife counts from the probe's own press: the quick action under test may
 * itself be a knife, and with a short quick raise it can still be out when
 * recording starts. */
static int ProbeKnifeLive(void) { return S.knifeAt == NONE || base == NONE || curNow - base >= S.knifeAt; }
static int SvKnifeOut(void) { return svPs.weapon == WP_KNIFE || (svPs.weaponAction & (WA_TYPE_MASK | WA_FIRED)) == WA_MELEE; }
static void RunOnServer(int index) {
	usercmd_t *ucmd = &cq[index].cmd;
	pmove_t pm; int msec, wasKnife, rounds;
	if (ucmd->serverTime > levelTime + 200) ucmd->serverTime = levelTime + 200;
	if (ucmd->serverTime < levelTime - 1000) ucmd->serverTime = levelTime - 1000;
	msec = ucmd->serverTime - svPs.commandTime;
	if (msec < 1) return;
	if (msec > 200) svPs.commandTime = ucmd->serverTime - 200;
	memset(&pm, 0, sizeof(pm)); pm.ps = &svPs; pm.cmd = *ucmd;
	wasKnife = SvKnifeOut();
	rounds = svPs.weapon == GUN ? svPs.ammo[GUN] : -1;
	FakeReloadPmove(&pm);
	{
		bg_weaponInstance_t g;
		BG_GetSlot(&svPs, SLOT_PRIMARY, &g);
		svAt[index].ran = 1; svAt[index].weapon = svPs.weapon; svAt[index].state = svPs.weaponstate;
		svAt[index].closed = ActionClosed(&svPs); svAt[index].ammo = g.ammo;
		svAt[index].took = ( svPs.weapFlags & PWF_RELOAD_TOOK_DELAY ) != 0;
		VectorCopy(svPs.origin, svAt[index].origin); VectorCopy(svPs.velocity, svAt[index].velocity);
	}
	{	/* how far the server ever took the player from where it started */
		float shift = sqrtf(svPs.origin[0] * svPs.origin[0] + svPs.origin[1] * svPs.origin[1]);
		if (shift > O.svShift) O.svShift = shift;
	}
	if (curNow >= recordFrom) {	/* every command, so a one-command shot is seen */
		if (svPs.weapon == GUN && svPs.ammo[GUN] < rounds) {	/* a round left the magazine */
			if (O.svShots < 4) O.svRoundCmd[O.svShots] = svPs.commandTime;
			O.svShots++;
		}
		if (svPs.weaponstate == WEAPON_RELOADING && !O.svReload) { O.svReload = 1; O.svReloadCmd = svPs.commandTime - svPs.weaponAnimTime; }
		/* A knife the server starts from a knife press in the window: the
		 * quick action under test may itself be a knife still out then. */
		if (SvKnifeOut() && (!wasKnife || S.knifeAt == NONE) && (ucmd->buttons & BUTTON_MELEE || S.knifeAt == NONE)) O.svKnife = 1;
		if (svPs.weapon == GUN && svPs.ammo[GUN] < O.svMinAmmo) O.svMinAmmo = svPs.ammo[GUN];
		if (svPs.weapon == GUN && svPs.weaponstate == WEAPON_FIRING && !O.svShot) { O.svShot = 1; O.svShotCmd = svPs.commandTime - svPs.weaponAnimTime; }
	}
	if (getenv("FAKERELOAD_TRACE") && base != NONE)
		printf("      SV cmd st%d msec%d b%06x -> s%d wt%d A%d act%03x\n", ucmd->serverTime, msec, ucmd->buttons,
			svPs.weaponstate, svPs.weaponTime, !!(svPs.pm_flags & PMF_ADS), svPs.weaponAction & 0x107);
	BG_UpdateActivate(&svPs, &svUse, ucmd->buttons, qfalse, qfalse);	/* nothing to use here */
}

/* CL_SetCGameTime: the clock, then the drift when a snapshot came in. */
static void SetCGameTime(int realtime) {
	if (!clActive) {	/* CL_FirstSnapshot (MW2 0x5a1cd0): exactly on it */
		clActive = 1; clNewSnap = 0;
		clDelta = clSnapTime - realtime; clOldServerTime = clSnapTime;
	}
	clServerTime = realtime + clDelta;
	if (clServerTime < clOldServerTime) clServerTime = clOldServerTime;
	clOldServerTime = clServerTime;
	if (realtime + clDelta >= clSnapTime - CL_EXTRAP_GUARD) clExtrap = qtrue;
	if (clNewSnap) {	/* CL_AdjustTimeDelta */
		int gap = CL_TimeDeltaGap(clDelta, clSnapTime, clPrevSnapTime, realtime);
		clNewSnap = 0;
		clDelta = CL_DriftTimeDelta(clDelta, clSnapTime, clPrevSnapTime, realtime, &clExtrap);
		if (gap > CL_TIME_RESET) clOldServerTime = clServerTime = clSnapTime;
	}
}
/* CG_ProcessSnapshots with cg.time = cl.serverTime: read snapshots in order,
 * one at a time, until nextSnap is past the clock; predict from nextSnap, or
 * from snap when there is none yet (CG_PredictPlayerState). */
static void ProcessSnapshots(void) {
	if (!cgSnap) {
		if (cgProcessed >= rsLatest) return;
		cgSnap = ++cgProcessed;
	}
	for (;;) {
		if (!cgNext) {
			if (cgProcessed >= rsLatest) break;
			cgNext = ++cgProcessed;
		}
		if (clServerTime >= rs[cgSnap % RS_BACKUP].serverTime && clServerTime < rs[cgNext % RS_BACKUP].serverTime) break;
		cgSnap = cgNext; cgNext = 0;
	}
	clBase = &rs[(cgNext ? cgNext : cgSnap) % RS_BACKUP].ps;
}
static qboolean GetCmd(int n, usercmd_t *out) {
	if (n < 0 || n >= numCmds) return qfalse;
	*out = cmds[n]; return qtrue;
}
static void Predict(void) {
	int i; pmove_t model;
	clPred = *clBase;
	CG_WeapPicture_BeginReplay(&clPred);
	for (i = 0; i < numCmds; i++) {
		pmove_t pm; playerState_t before;
		if (cmds[i].serverTime <= clPred.commandTime) continue;
		memset(&pm, 0, sizeof(pm)); pm.ps = &clPred; pm.cmd = cmds[i];
		before = clPred;
		FakeReloadPmove(&pm);
		CG_WeapPicture_ReplayStep(&before, &clPred, NULL);
	}
	memset(&model, 0, sizeof(model)); FakeReloadModel(&model);
	CG_WeapPicture_Update(&clPred, &model, numCmds > 64 ? numCmds - 64 : 0, numCmds - 1, GetCmd);
}

static int GunAtRest(const playerState_t *ps) {
	return ps->weapon == GUN && ps->weaponstate == WEAPON_READY &&
		!(ps->weaponAction & (WA_TYPE_MASK | WA_RETURNING | WA_RECOVERING));
}
static void Record(const playerState_t *pic, int clip) {
	int detached = pic != &clPred;
	if (clPred.weaponstate == WEAPON_RELOADING && !O.predReload) { O.predReload = 1; O.predReloadCmd = clPred.commandTime - clPred.weaponAnimTime; }
	if (clPred.weapon == GUN && clPred.weaponstate == WEAPON_FIRING && !O.predShot) { O.predShot = 1; O.predShotCmd = clPred.commandTime - clPred.weaponAnimTime; }
	/* The picture never shows a reload or a knife that prediction never had. */
	if (GunAtRest(&clPred) && GunAtRest(pic)) O.predHadReload = O.predHadKnife = O.predHadLunge = 0;
	if (clPred.meleeChargeDist) O.predHadLunge = 1;
	if (clPred.weapon == GUN && clPred.weaponstate == WEAPON_RELOADING) O.predHadReload = 1;
	if (clPred.weaponstate == WEAPON_RELOADING && (clPred.pm_flags & PMF_ADS)) O.predAdsWhileReloading = 1;
	if (clPred.weapon == WP_KNIFE || (clPred.weaponAction & (WA_TYPE_MASK | WA_FIRED)) == WA_MELEE) O.predHadKnife = 1;
	if ((pic->weapon == GUN && FakeReloadIsReloadClip(clip) && !O.predHadReload) ||
		(pic->weapon == WP_KNIFE && !O.predHadKnife)) O.unpredictedPic = 1;
	if (pic->weapon == GUN && FakeReloadIsReloadClip(clip)) {
		O.reloadPicMs += CL_FRAME;
		if (clPred.pm_flags & PMF_ADS) O.adsUnderReloadMs += CL_FRAME;
	}
	/* Has the picture shown the held gun doing something since it last rested? */
	if (GunAtRest(pic)) sawGunActionInPicture = 0;
	if (pic->weapon == GUN && (pic->weaponstate == WEAPON_RELOADING ||
		pic->weaponstate == WEAPON_FIRING || pic->weaponstate == WEAPON_BOLTING)) sawGunActionInPicture = 1;
	if (pic->weapon == WP_KNIFE && ProbeKnifeLive()) {
		O.knifePicMs += CL_FRAME;
		if (clPred.weapon == GUN && (clPred.pm_flags & PMF_ADS)) O.adsUnderKnifeMs += CL_FRAME;
		if (detached && !sawGunActionInPicture) O.knifePicWithoutGunAction = 1;
	}
	if (detached) O.detachedMs += CL_FRAME;
	if (detached && clPred.weaponstate == WEAPON_FIRING) O.detachedWhileFiring = 1;
	if (detached) {
		const int records = WA_HELD_MASK | WA_SWAP_HELD | WA_ATTACK_HELD;
		if (O.firstDetached == NONE) O.firstDetached = curNow - base;
		O.lastDetached = curNow - base;
		if (pic->weaponstate != WEAPON_RELOADING) O.detachedNotReloading = 1;
		/* It never sprints unless prediction does: it finishes what you saw. */
		if (((pic->pm_flags & PMF_SPRINTING) ||
			(pic->weaponstate >= WEAPON_SPRINT_IN && pic->weaponstate <= WEAPON_SPRINT_OUT)) &&
			!(clPred.pm_flags & PMF_SPRINTING)) O.pictureSprintedAlone = 1;
		/* It follows any real action of your own: prediction anywhere but at rest. */
		if (clPred.weaponstate != WEAPON_READY || BG_ShotAwaitsAction(&clPred) || BG_IsActionWeapon(clPred.weapon) ||
			(clPred.weaponAction & (WA_TYPE_MASK | WA_RETURNING | WA_RECOVERING))) O.pictureKeptFromPrediction = 1;
		/* Its own run withholds presses, never the buttons: it has run your
		 * commands, so its record of them is prediction's. */
		if ((pic->weaponAction & records) != (clPred.weaponAction & records)) O.pictureForgedButtons = 1;
		/* It never lunges by itself: it withholds the knife's press, so never
		 * takes a lunge from it; it only finishes a knife it showed, lunge and
		 * all, from prediction (its position is never drawn). */
		if (pic->meleeChargeDist && !O.predHadLunge) O.pictureLunged = 1;
	}
	pictureDetached = detached;
}

/* CL_ParseSnapshot: keep it, and the time of the one before (MW2 0x5ac0ce) */
static void ReceiveSnapshot(int i) {
	if (!rsLatest || sq[i].serverTime > clSnapTime) {
		rsLatest++;
		rs[rsLatest % RS_BACKUP].serverTime = sq[i].serverTime; rs[rsLatest % RS_BACKUP].ps = sq[i].ps;
		clPrevSnapTime = clSnapTime; clSnapTime = sq[i].serverTime; clNewSnap = 1;
	}
}
/* The snapshot after a server frame (SV_SendClientMessages and
 * SV_SnapshotDue): your own host's every frame, an internet client's once its
 * interval has run out. */
static int Snapshot(void) {
	if (!ownHost && lastSnapTime && levelTime - lastSnapTime < RemoteInterval()) return -1;
	lastSnapTime = levelTime;
	sq[sqTail].arrive = PENDING; sq[sqTail].serverTime = levelTime; sq[sqTail].ps = svPs;
	if (codecSnapshots) {	/* what a real client gets: the playerstate through the real codec */
		static byte data[MAX_MSGLEN];
		msg_t msg; playerState_t zero;
		memset(&zero, 0, sizeof(zero));
		MSG_Init(&msg, data, sizeof(data)); MSG_WriteDeltaPlayerstate(&msg, &zero, &svPs);
		CHECK(!msg.overflowed); MSG_BeginReading(&msg);
		MSG_ReadDeltaPlayerstate(&msg, &zero, &sq[sqTail].ps);
	}
	return sqTail++;
}

/* CL_Frame: a command stamped with the clock (CL_CreateNewCommands, before
 * CL_SetCGameTime), then the clock and cgame's frame. Returns the command. */
static int ClientFrame(int now) {
	usercmd_t *c;
	const playerState_t *pic; playerState_t copy; int clip;
	if (!rsLatest) return -1;	/* nothing until the first snapshot */
	c = &cmds[numCmds++];
	memset(c, 0, sizeof(*c));
	c->serverTime = clServerTime ? clServerTime : clSnapTime;
	c->buttons = Buttons(now); c->weapon = BG_SLOT_COMMAND + SLOT_PRIMARY;
	/* The auto melee answers the knife press under test with the lunge (MW2's
	 * AimAssist_ApplyAutoMelee: the press's command only, 0 after; the quick
	 * action before the gun is back is never given one). */
	if ((c->buttons & BUTTON_MELEE) && !(numCmds > 1 && (cmds[numCmds - 2].buttons & BUTTON_MELEE)) &&
		base != NONE && now - base >= S.knifeAt && now - base < S.knifeAt + S.knifeLen) {
		c->meleeChargeDist = (byte)S.lungeDist; c->meleeChargeYaw = S.lungeYaw16;
	}
	if (base != NONE && S.forwardAt != NONE && now - base >= S.forwardAt) c->forwardmove = 127;
	/* Y's selection is first seen on the command after the frame it was pressed on */
	if (base != NONE && S.swapAt != NONE && now - base > S.swapAt)
		c->weapon = BG_WeaponCommand(&rs[rsLatest % RS_BACKUP].ps, SLOT_SECONDARY, qfalse);
	cq[cqTail].arrive = PENDING; cq[cqTail].cmd = *c;
	SetCGameTime(now);
	ProcessSnapshots();
	Predict();
	if (getenv("FAKERELOAD_CLOCK") && base == NONE)
		printf("clock t%5d lead %3d age %3d delta %d\n", now, clSnapTime - clServerTime, clServerTime - clBase->commandTime, clDelta);
	if (now >= settle) {
		int lead = clSnapTime - clServerTime, age = clServerTime - clBase->commandTime, iv = clSnapTime - clPrevSnapTime;
		if (lead < clk.leadMin) clk.leadMin = lead;
		if (lead > clk.leadMax) clk.leadMax = lead;
		if (age < clk.ageMin) clk.ageMin = age;
		if (age > clk.ageMax) clk.ageMax = age;
		if (iv < clk.intervalMin) clk.intervalMin = iv;
		if (iv > clk.intervalMax) clk.intervalMax = iv;
	}
	if (!clSeen && clPred.weapon != GUN) clSeen = 1;
	if (S.action == ACT_NONE ? now >= startPress : clSeen && GunAtRest(&clPred)) {
		if (O.anchor == NONE) O.anchor = now;
	}
	pic = CG_WeapPicture_State(&clPred);
	copy = *pic; clip = FakeReloadPicture(&copy, now, CL_FRAME);
	VectorCopy(clPred.origin, clAt[numCmds - 1].predOrigin); VectorCopy(clPred.velocity, clAt[numCmds - 1].predVelocity);
	if (base != NONE) {	/* how far prediction ever took the player from where it started */
		float shift = sqrtf(clPred.origin[0] * clPred.origin[0] + clPred.origin[1] * clPred.origin[1]);
		if (shift > O.predShift) O.predShift = shift;
	}
	if (base != NONE ? now >= recordFrom : O.anchor != NONE) Record(pic, clip);
	clAt[numCmds - 1].predWeapon = clPred.weapon; clAt[numCmds - 1].predState = clPred.weaponstate;
	clAt[numCmds - 1].picWeapon = pic->weapon; clAt[numCmds - 1].picState = pic->weaponstate;
	clAt[numCmds - 1].detached = pic != &clPred; clAt[numCmds - 1].baseTime = clBase->commandTime;
	clAt[numCmds - 1].predTime = clPred.weaponTime;
	FakeReloadMove(pic->weapon, &clAt[numCmds - 1].moveDrop, &clAt[numCmds - 1].moveDraw, &clAt[numCmds - 1].moveReturn,
		&clAt[numCmds - 1].moveTime, &clAt[numCmds - 1].moveWeight, &clAt[numCmds - 1].dropLength);
	if (getenv("FAKERELOAD_TRACE") && base != NONE && now >= base - 120 && now <= base + 400)
		printf("t%+5d st%d b%06x | cl w%2d s%2d A%d act%03x ws%d | pic w%2d s%2d %s | sv w%2d s%2d A%d act%03x wf%d | snap ct%d\n",
			now - base, c->serverTime, Buttons(now), clPred.weapon, clPred.weaponstate, !!(clPred.pm_flags & PMF_ADS), clPred.weaponAction & 0x107,
			clPred.weapFlags, pic->weapon, pic->weaponstate, pic != &clPred ? "DET" : "   ",
			svPs.weapon, svPs.weaponstate, !!(svPs.pm_flags & PMF_ADS), svPs.weaponAction & 0x107, svPs.weapFlags, clBase->commandTime);
	return cqTail++;
}

/* Your own host is ioquake3's Com_Frame (code/qcommon/common.c), one frame a
 * command. Its first event loop gives the client the snapshots its server
 * sent last frame, then gives the server the commands its client sent last
 * frame (the server runs each as it arrives); SV_Frame runs the server frames
 * the elapsed time owes and sends the snapshot; the second event loop gives
 * the client nothing of that snapshot, which waits for the next frame (as
 * MW2's host reads its server thread's snapshot a frame late); CL_Frame makes
 * the next command. A loopback client sends every frame (CL_ReadyToSendPacket)
 * and gets every snapshot (no rate). The engine build runs the same halves
 * through the REAL Com_Frame and loopback (fake_reload_engine.c). */
static int svResidual;
/* How long the host holds its snapshots: a frame, Com_Frame's. 0 (only in
 * the print modes, FAKERELOAD_HOSTHOLD=0) is ioquake3's own Com_Frame, whose
 * second event loop read them at once. */
static int hostHold = -1;
/* SV_Frame: the frames the time owes, then their snapshot. */
static int HostServerFrame(int msec) {
	int ran = 0;
	svResidual += msec;
	while (svResidual >= SV_FRAME) { svResidual -= SV_FRAME; levelTime += SV_FRAME; ran = 1; }
	return ran ? Snapshot() : -1;
}
static void HostFrame(int now) {
	int snap, cmd;
	curNow = now;
	while (sqHead < sqTail && sq[sqHead].arrive <= now) ReceiveSnapshot(sqHead++);	/* first event loop */
	while (cqHead < cqTail && cq[cqHead].arrive <= now) RunOnServer(cqHead++);
	snap = HostServerFrame(CL_FRAME);
	if (snap >= 0) sq[snap].arrive = now + hostHold;
	while (sqHead < sqTail && sq[sqHead].arrive <= now) ReceiveSnapshot(sqHead++);	/* second */
	cmd = ClientFrame(now);
	if (cmd >= 0) cq[cmd].arrive = now + CL_FRAME;
}

/* A client of a remote server, by the millisecond: the server ticks its own
 * frames, and every packet takes oneWay. */
static void NetworkMs(int now) {
	int cmd;
	curNow = now;
	while (cqHead < cqTail && cq[cqHead].arrive != PENDING && cq[cqHead].arrive <= now) RunOnServer(cqHead++);
	while (sqHead < sqTail && sq[sqHead].arrive <= now) ReceiveSnapshot(sqHead++);
	if (now % SV_FRAME == 0) {
		int snap;
		levelTime += SV_FRAME;
		if ((snap = Snapshot()) >= 0) sq[snap].arrive = now + oneWay;
	}
	if (now % CL_FRAME == 0 && (cmd = ClientFrame(now)) >= 0) {
		if (!maxPackets || now - lastPacket >= 1000 / maxPackets) {	/* CL_ReadyToSendPacket */
			int q;
			for (q = cmd; q >= cqHead && cq[q].arrive == PENDING; q--) cq[q].arrive = now + oneWay;
			lastPacket = now;
		}
	}
}

#ifdef FAKERELOAD_ENGINE
/* The REAL Com_Frame and loopback run the host's halves (fake_reload_engine.c).
 * They hand over what crosses the loopback, and the harness checks that it
 * arrives exactly when HostFrame says. */
void FakeReloadEngineRun(int frameMsec, int end);
int  FakeReloadEngineLoopback(int frameMsec);
static int engineFrame = NONE, enginePhase;
static void EngineStep(int now, int phase) {
	if (now != engineFrame) { CHECK(now == engineFrame + CL_FRAME || engineFrame == NONE); engineFrame = now; enginePhase = 0; }
	CHECK(phase >= enginePhase); enginePhase = phase; curNow = now;
}
void FakeReloadHostSnapshot(int i, int now) {	/* CL_PacketEvent */
	EngineStep(now, 0);
	CHECK(i == sqHead && sq[i].arrive == now); sqHead++;
	ReceiveSnapshot(i);
}
void FakeReloadHostCommand(int i, int now) {	/* SV_PacketEvent */
	EngineStep(now, 1);
	CHECK(i == cqHead && cq[i].arrive == now); cqHead++;
	RunOnServer(i);
}
int FakeReloadHostServer(int msec, int now) {	/* SV_Frame */
	int snap;
	EngineStep(now, 2);
	CHECK(msec == CL_FRAME && now % CL_FRAME == 0);
	snap = HostServerFrame(msec);
	if (snap >= 0) sq[snap].arrive = now + hostHold;
	return snap;
}
int FakeReloadHostClient(int msec, int now) {	/* CL_Frame */
	int cmd;
	EngineStep(now, 3);
	CHECK(msec == CL_FRAME);
	cmd = ClientFrame(now);
	if (cmd >= 0) cq[cmd].arrive = now + CL_FRAME;
	return cmd;
}
static int viaEngine;	/* run the host through the real Com_Frame */
#endif

static void Run1(int rtt, const script_t *sc, int at) {
	bg_class_t cl = *BG_Class(0);
	int now, end;
	memset(&O, 0, sizeof(O)); O.anchor = NONE; O.svMinAmmo = 1000; S = *sc; base = at; O.firstDetached = O.lastDetached = NONE;
	/* From well before the gun is back, so a press that changes when it comes back is still seen. */
	recordFrom = base != NONE ? base - 400 : 1 << 30; lastPacket = -1000;
	/* Pressed once the client's clock has settled, and run as long after. */
	settle = Settle(rtt);
	oneWay = rtt / 2; startPress = (settle > 1500 ? settle : 1500) + startShift; end = startPress + runAfter;
	ownHost = rtt == 0; svResidual = 0; clSeen = 0; lastSnapTime = 0;
	cqHead = cqTail = sqHead = sqTail = numCmds = 0;
	clDelta = clServerTime = clOldServerTime = clActive = clNewSnap = clSnapTime = clPrevSnapTime = 0;
	clExtrap = qfalse; rsLatest = cgProcessed = cgSnap = cgNext = 0; clBase = NULL;
	clk.leadMin = clk.ageMin = clk.intervalMin = 1 << 30; clk.leadMax = clk.ageMax = clk.intervalMax = -(1 << 30);
	pictureDetached = sawGunActionInPicture = 0;
	CG_WeapPicture_Reset(); FakeReloadPictureReset();
	memset(svAt, 0, sizeof(svAt)); memset(clAt, 0, sizeof(clAt));
	memset(&svPs, 0, sizeof(svPs)); memset(&svUse, 0, sizeof(svUse));
	cl.slot[0] = GUN; cl.slot[1] = OTHER_GUN;
	if (gunAttachment) { cl.attachments[0] = gunAttachment; cl.attachments[1] = 0; }
	cl.lethal = S.lethal ? S.lethal : S.action == ACT_SEMTEX_CANCEL ? WP_SEMTEX : WP_FRAG; cl.lethalCount = BG_ClassEquipmentCount(cl.lethal);
	BG_ApplyClass(&svPs, &cl);
	svPs.ammo[cl.lethal] = 2;	/* as before MW2's counts: a scenario may use one before its own */
	svPs.stats[STAT_HEALTH] = 100; svPs.pm_type = PM_NORMAL; svPs.weapon = GUN; svPs.weaponstate = WEAPON_READY;
	svPs.ammo[GUN] = svPs.slotAmmo[SLOT_PRIMARY] = startAmmo = BG_WeaponMagSize(GUN) - (fullMag ? 0 : 2);
	if (otherPartial) svPs.ammo[OTHER_GUN] = svPs.slotAmmo[SLOT_SECONDARY] = BG_WeaponMagSize(OTHER_GUN) - 2;
	svPs.viewheight = DEFAULT_VIEWHEIGHT; svPs.origin[2] = 24.125f; svPs.groundEntityNum = ENTITYNUM_WORLD;
	levelTime = 1000;
#ifdef FAKERELOAD_ENGINE
	if (ownHost && viaEngine) {
		engineFrame = NONE;
		FakeReloadEngineRun(CL_FRAME, end);
		CHECK(engineFrame + CL_FRAME >= end && engineFrame < end);
	} else
#endif
	if (ownHost) for (now = 0; now < end; now += CL_FRAME) HostFrame(now);
	else for (now = 0; now < end; now++) NetworkMs(now);
	CHECK(O.anchor != NONE);
	CHECK(!O.unpredictedPic);
	CHECK(!O.pictureSprintedAlone && !O.pictureKeptFromPrediction && !O.pictureForgedButtons);
	CHECK(!O.pictureLunged);
	O.originConverged = VectorCompare(clPred.origin, svPs.origin) && VectorCompare(clPred.velocity, svPs.velocity);
	O.converged = clPred.weapon == svPs.weapon && clPred.weaponstate == svPs.weaponstate &&
		clPred.ammo[GUN] == svPs.ammo[GUN] && CG_WeapPicture_State(&clPred) == &clPred;
}

/* In the engine build every run on your own host goes through the REAL
 * Com_Frame too, and must end exactly as HostFrame's did. */
static void Run(int rtt, const script_t *sc, int at) {
#ifdef FAKERELOAD_ENGINE
	if (rtt == 0 && hostHold == CL_FRAME) {
		static svCmd_t modelSvAt[MAXQ];
		static clFrame_t modelClAt[MAXQ];
		outcome_t model; playerState_t modelSv, modelCl;
		Run1(rtt, sc, at);
		model = O; modelSv = svPs; modelCl = clPred;
		memcpy(modelSvAt, svAt, sizeof(svAt)); memcpy(modelClAt, clAt, sizeof(clAt));
		viaEngine = 1; Run1(rtt, sc, at); viaEngine = 0;
		CHECK(!memcmp(&model, &O, sizeof(O)) && !memcmp(&modelSv, &svPs, sizeof(svPs)) && !memcmp(&modelCl, &clPred, sizeof(clPred)));
		CHECK(!memcmp(modelSvAt, svAt, sizeof(svAt)) && !memcmp(modelClAt, clAt, sizeof(clAt)));
		engineRuns++;
		return;
	}
#endif
	Run1(rtt, sc, at);
}

static script_t Script(int action, int button) {
	script_t s = { 0, 0, NONE, 0, NONE, 0, NONE, NONE, 0, NONE, 0, NONE, 0, NONE, 0, NONE };
	s.action = action; s.button = button;
	s.sprintAt = s.adsUntil = s.forwardAt = s.lethalAt = NONE; s.sprintLen = s.cancelHold = s.lethal = s.lethalLen = 0;
	return s;
}
static int Fake(void) { return O.predReload && !O.svReload && O.reloadPicMs >= BG_ReloadSegmentTime(&svPs, RSEQ_START); }
static int FakeBullet(void) { return O.predShot && !O.svShot && O.svReload && O.svMinAmmo >= startAmmo && O.converged; }

static int anchorAt[ACT_COUNT][4];
static const int rtts[] = { 0, 50, 100, 200 };

/* When the client sees the gun back, with no other input. */
static void MeasureAnchors(void) {
	int a, r;
	for (a = 0; a < ACT_COUNT; a++) for (r = 0; r < 4; r++) {
		script_t s = Script(a, X); Run(rtts[r], &s, NONE);
		anchorAt[a][r] = a == ACT_NONE ? startPress : O.anchor;
	}
}

static char Classify(void) {
	if (Fake()) return 'F';
	if (O.predReload && !O.svReload) return 'f';	/* predicted, too short to show */
	if (O.svReload) return 'R';
	return '.';
}

static void Probe(void) {
	int a, r, t, d, len, button;
	for (button = 0; button < 2; button++) for (len = TAP; len <= 112; len += 32) {
		printf("%s tap %dms, press t = -400..200 ms from the gun at rest: F fake reload, R real, . nothing\n",
			button ? "+reload" : "use/reload", len);
		for (a = 0; a < ACT_NONE; a++) for (r = 0; r < 4; r++) {
			printf("  %-13s RTT %3d: ", actName[a], rtts[r]);
			for (t = -400; t <= 200; t += 8) {
				script_t s = Script(a, button ? R : X); s.reloadAt = t; s.reloadLen = len;
				Run(rtts[r], &s, anchorAt[a][r]);
				putchar(Classify());
			}
			putchar('\n');
		}
	}
	printf("fake bullet: tap at 0, fire tap at d = -40..300; B fake bullet, S shot, R reload only\n");
	for (button = 0; button < 2; button++) for (r = 0; r < 4; r++) {
		printf("  %-10s RTT %3d: ", button ? "+reload" : "use/reload", rtts[r]);
		for (d = -40; d <= 300; d += 8) {
			script_t s = Script(ACT_NONE, button ? R : X);
			s.reloadAt = 0; s.reloadLen = TAP; s.fireAt = d; s.fireLen = TAP;
			Run(rtts[r], &s, anchorAt[ACT_NONE][r]);
			putchar(FakeBullet() ? 'B' : O.svShot && O.predShot ? 'S' : O.svReload ? 'R' : O.predShot ? 'b' : '.');
		}
		putchar('\n');
	}
	printf("knife tap d = 8..48ms after a 48ms use/reload tap at t = -240..96, ADS after: W fake knife aimed, K knife\n");
	for (a = 0; a < ACT_NONE; a++) for (r = 0; r < 4; r++) {
		printf("  %-13s RTT %3d: ", actName[a], rtts[r]);
		for (t = -240; t <= 96; t += 8) {
			char c = '.';
			for (d = CL_FRAME; d <= 48; d += CL_FRAME) {
				script_t s = Script(a, X);
				s.reloadAt = t; s.reloadLen = 48; s.knifeAt = t + 48 + d; s.knifeLen = TAP; s.adsAt = t + 48 + d + CL_FRAME;
				Run(rtts[r], &s, anchorAt[a][r]);
				if (!O.svKnife && O.knifePicMs > 0 && O.adsUnderKnifeMs > 0) c = 'W';
				else if (c == '.' && O.svKnife) c = 'K';
			}
			putchar(c);
		}
		putchar('\n');
	}
}

/* The press times (8ms steps from -400) of a use/reload tap that give a fake reload. */
static int FakeWindow(int a, int r, int len, int *first, int *last) {
	int t, n = 0;
	*first = *last = NONE;
	for (t = -400; t <= 200; t += 8) {
		script_t s = Script(a, X); s.reloadAt = t; s.reloadLen = len;
		Run(rtts[r], &s, anchorAt[a][r]);
		CHECK(O.converged);
		if (Fake()) { n++; if (*first == NONE) *first = t; *last = t; }
		/* Pressed once the gun is at rest, it is an ordinary reload. */
		if (t >= 0) CHECK(O.svReload && !O.detachedMs);
	}
	return n;
}

static void FakeReloads(void) {
	int a, r, x, len, first, last, count[ACT_NONE][4], held[ACT_NONE][4], firstAt[ACT_NONE][4], lastAt[ACT_NONE][4];
	for (a = 0; a < ACT_NONE; a++) for (r = 0; r < 4; r++) {
		script_t s;
		/* A use/reload TAP as the gun comes back plays the reload and reloads
		 * nothing: the press reaches the client in a snapshot taken while the
		 * server's gun was still away, and the client replays it onto the gun's
		 * return; the server dropped it a command after it was made. */
		for (len = TAP; len <= 112; len += 32) {
			x = FakeWindow(a, r, len, &first, &last);
			CHECK(x > 0);
			if (len == 48) { count[a][r] = x; firstAt[a][r] = first; lastAt[a][r] = last; }
			if (len == 112) held[a][r] = x;
		}
		/* The window grows with ping, for a press held across one of the
		 * server's snapshots: online they come every 100ms, so a shorter tap
		 * is seen only at some phases. */
		CHECK(112 > SnapInterval(rtts[r]));
		if (r) CHECK(held[a][r] >= held[a][r - 1]);
		/* A HOLD is a real reload: the server asks again on every command. */
		s = Script(a, X); s.reloadAt = firstAt[a][r]; s.reloadLen = 600; Run(rtts[r], &s, anchorAt[a][r]);
		CHECK(O.svReload && O.converged);
		/* During the fake you can aim (no gate is loosened: the server is not reloading) ... */
		s = Script(a, X); s.reloadAt = firstAt[a][r]; s.reloadLen = 48; s.adsAt = 48; Run(rtts[r], &s, anchorAt[a][r]);
		CHECK(Fake() && O.adsUnderReloadMs > 0);
		/* ... shoot, and the shot takes the picture over ... */
		s = Script(a, X); s.reloadAt = firstAt[a][r]; s.reloadLen = 48; s.fireAt = 400; s.fireLen = TAP;
		Run(rtts[r], &s, anchorAt[a][r]);
		CHECK(!O.svReload && O.svShot && O.converged && O.detachedMs > 0 && !O.detachedWhileFiring);
		/* ... or start a real reload. */
		s = Script(a, X); s.reloadAt = firstAt[a][r]; s.reloadLen = 48; s.reload2At = 400; s.reload2Len = 48;
		Run(rtts[r], &s, anchorAt[a][r]);
		CHECK(O.svReload && O.detachedMs > 0 && O.svReloadCmd - O.predReloadCmd >= 300 && O.converged);
		/* A plain reload is the weapon's own button: predicted, never fake. */
		for (x = -400; x <= 200; x += 8) {
			s = Script(a, R); s.reloadAt = x; s.reloadLen = 48; Run(rtts[r], &s, anchorAt[a][r]);
			CHECK(!Fake() && O.svReload == O.predReload && !O.detachedMs && O.converged);
		}
		/* No fake shot: nothing holds the trigger. A fire tap anywhere around
		 * the return is a real shot on the same command. */
		for (x = -200; x <= 200; x += 8) {
			s = Script(a, X); s.fireAt = x; s.fireLen = TAP; Run(rtts[r], &s, anchorAt[a][r]);
			if (O.predShot) CHECK(O.svShot && O.svShotCmd == O.predShotCmd && !O.detachedMs && O.converged);
			if (x >= 0) CHECK(O.predShot);
		}
		/* A knife alone is never a knife you can scope through: while the gun is
		 * coming back it is nothing, once it is back it is a knife hip-fired
		 * and nothing aimed through a scope. */
		for (x = -200; x <= 200; x += 8) {
			s = Script(a, X); s.knifeAt = x; s.knifeLen = TAP; s.adsAt = x + 8; Run(rtts[r], &s, anchorAt[a][r]);
			CHECK(!O.knifePicWithoutGunAction && O.converged);
			CHECK(O.svKnife || !O.detachedMs);
			s = Script(a, X); s.knifeAt = x; s.knifeLen = TAP; s.adsAt = -400; Run(rtts[r], &s, anchorAt[a][r]);
			CHECK(!O.knifePicWithoutGunAction && O.converged && (O.svKnife || !O.detachedMs));
			/* Once the gun is back and aimed (a command after it is back). */
			if (x >= 16) CHECK(O.svKnife == !BG_WeaponScopeOverlay(GUN) && (O.svKnife || !O.knifePicMs));
			/* While it is still coming back, a knife is nothing (MW2's knife
			 * check skips the quick raise, the command it ends on included). */
			if (x <= 0) CHECK(!O.svKnife && !O.knifePicMs);
		}
		printf("  %-4s fake reload after %-13s RTT %3d: a 48ms tap pressed %4d..%4dms before the gun is at rest (%d of 8ms steps)\n",
			GUN == WP_M40A3 ? "M300" : "SPAS", actName[a], rtts[r], -firstAt[a][r], -lastAt[a][r], count[a][r]);
	}
}

/* The fake bullet: a use/reload tap just before a shot. The server takes the
 * reload first and never fires; the client, not yet told, shows the shot. */
static void FakeBullets(void) {
	int r, x, bullets[4];
	for (r = 0; r < 4; r++) {
		int button, lastBullet = 0, firstBullet = NONE;
		bullets[r] = 0;
		for (button = 0; button < 2; button++) for (x = -40; x <= 300; x += 8) {
			script_t s = Script(ACT_NONE, button ? R : X);
			s.reloadAt = 0; s.reloadLen = TAP; s.fireAt = x; s.fireLen = TAP;
			Run(rtts[r], &s, anchorAt[ACT_NONE][r]);
			CHECK(O.converged && O.svReload);
			if (button || x <= 0) {
				/* +reload, or a trigger pulled first: what the client shows, happened */
				CHECK(O.predShot == O.svShot && O.svShotCmd == O.predShotCmd);
				if (button) CHECK(O.predReloadCmd == O.svReloadCmd);	/* use/reload's is a round trip late */
				/* Shoot, then reload at once. Pressed together, +reload beats the
				 * trigger; use/reload is not the weapon's button, so the shot goes. */
				CHECK(O.svShot == (x < 0 || (!button && x == 0)));
			} else if (FakeBullet()) {
				bullets[r]++; lastBullet = x;
				if (firstBullet == NONE) firstBullet = x;
			} else {
				CHECK(!O.predShot && !O.svShot);	/* later: the reload is on screen first */
			}
		}
		CHECK(bullets[r] > 0 && (!r || bullets[r] >= bullets[r - 1]));
		/* from the very next command after the tap */
		CHECK(firstBullet == CL_FRAME);
		printf("  %-4s fake bullet RTT %3d: a shot 8..%dms after the use/reload tap\n",
			GUN == WP_M40A3 ? "M300" : "SPAS", rtts[r], lastBullet);
	}
}

/* The owner's fake bullet: a one-command X tap, then a one-command trigger
 * pull `gap` ms later, over every phase of the server's frames and snapshots
 * against the tap (the player cannot see that phase). The percentage that
 * fake. */
static int FakeBulletRate(int r, int gap) {
	int ok = 0, n = 0, shift, period = SnapInterval(rtts[r]) * CL_FRAME, wait = Settle(rtts[r]);
	for (shift = 0; shift < period; shift += CL_FRAME) {
		script_t sc = Script(ACT_NONE, X);
		int at;
		startShift = shift;
		at = ((wait > 1500 ? wait : 1500) + shift + CL_FRAME - 1) / CL_FRAME * CL_FRAME;	/* a frame */
		sc.reloadAt = 0; sc.reloadLen = CL_FRAME; sc.fireAt = gap; sc.fireLen = CL_FRAME;
		Run(rtts[r], &sc, at);
		CHECK(O.converged && O.svReload);
		/* on the same command the shot is real (FakeBullet also requires no round spent) */
		if (!gap) CHECK(O.svShot && O.predShot);
		ok += FakeBullet(); n++;
	}
	startShift = 0;
	return 100 * ok / n;
}
/* On your own host: sure while the trigger goes out within the clock's backoff
 * and the host's held frame of X, then falling across one snapshot interval
 * as the base's age runs over one, and gone a frame past that. The held frame
 * moves the whole window exactly one frame later than ioquake3's own host. */
static void FakeBulletWindows(void) {
	int k, gap, expect, keep = hostHold, hold[14], nohold[14];
	if (maxPackets || SV_FRAME < 50 || CL_FRAME != 8) return;	/* the shipped rates, a packet a frame */
	for (k = 0; k < 14; k++) hold[k] = FakeBulletRate(0, k * CL_FRAME);
	hostHold = 0;
	for (k = 1; k < 11; k++) nohold[k] = FakeBulletRate(0, k * CL_FRAME);
	hostHold = keep;
	CHECK(!hold[0]);	/* X and the trigger in one command: a real shot */
	for (k = 1; k * CL_FRAME <= CL_TIME_BACKOFF + hostHold; k++) CHECK(hold[k] == 100);
	gap = CL_TIME_BACKOFF + hostHold + snapInterval / 2;
	k = gap / CL_FRAME; gap = k * CL_FRAME;
	expect = 100 * (CL_TIME_BACKOFF + hostHold + snapInterval - gap) / snapInterval;
	CHECK(hold[k] >= expect - 20 && hold[k] <= expect + 20);
	for (k = (CL_TIME_BACKOFF + hostHold + snapInterval + 2 * CL_FRAME - 1) / CL_FRAME; k < 14; k++) CHECK(!hold[k]);
	/* exactly a frame later than ioquake3's own host, at every gap */
	for (k = 1; k < 11; k++) CHECK(hold[k + 1] == nohold[k]);
	printf("  %-4s fake bullet over every phase, your own host:", GUN == WP_M40A3 ? "M300" : "SPAS");
	for (k = 1; k < 14; k++) { printf(" %d:%d%%", k * CL_FRAME, hold[k]); if (!hold[k]) break; }
	printf("\n       (ioquake3's own host, without the held frame:");
	for (k = 1; k < 11; k++) { printf(" %d:%d%%", k * CL_FRAME, nohold[k]); if (!nohold[k]) break; }
	printf(")\n");
}
/* FAKERELOAD_BULLETS=1: FakeBulletRate for every RTT, at FAKERELOAD_CLFRAME,
 * FAKERELOAD_ONLINEGAME, FAKERELOAD_MAXPACKETS and FAKERELOAD_HOSTHOLD. */
static void FakeBulletTable(void) {
	int r, gap, last = (CL_TIME_BACKOFF + 2 * CL_FRAME + 3 * RemoteInterval() + 200) / CL_FRAME * CL_FRAME;
	printf("fake bullet over every snapshot phase: %dms frames, sv frame %dms, a snapshot every %dms to your own host and %dms online, %s, host hold %dms\n",
		CL_FRAME, SV_FRAME, SV_FRAME, RemoteInterval(), maxPackets ? "cl_maxpackets batching (not your own host)" : "a packet a frame", hostHold);
	for (r = 0; r < 4; r++) {
		printf("  RTT %3d%s:", rtts[r], r ? "" : " (your own host)");
		for (gap = CL_FRAME; gap <= last; gap += CL_FRAME) {
			int rate = FakeBulletRate(r, gap);
			printf(" %d:%d%%", gap, rate);
			fflush(stdout);
			if (!rate) break;
		}
		putchar('\n');
	}
}

/* The wild scope. MW2 starts no knife while a scoped gun is aimed. Through a
 * fake reload the client is not aiming - it thinks the gun is reloading - so a
 * knife pressed then starts on the client and not on the server: the gun stays
 * scoped, and the picture, which never un-plays the reload, plays that knife.
 * Aiming is held throughout, as the scope must already be in on the server. */
static void WildScopes(void) {
	int a, r, t, e;
	float lungeMost[4] = { 0, 0, 0, 0 };
	int lungeRuns[4] = { 0, 0, 0, 0 }, lungeMoved[4] = { 0, 0, 0, 0 };
	for (a = 0; a < ACT_NONE; a++) for (r = 0; r < 4; r++) {
		int lastKnife = NONE, firstKnife = NONE, fakeTaps = 0;
		for (t = -400; t <= -48; t += 8) {
			script_t s = Script(a, X);
			int shown;
			s.reloadAt = t; s.reloadLen = 48; s.adsAt = t; Run(rtts[r], &s, anchorAt[a][r]);
			if (!Fake()) continue;
			fakeTaps++;
			shown = O.reloadPicMs;
			/* A knife pressed after the gun is back, while the fake reload plays. */
			for (e = 0; e <= 1500; e += e < 400 ? 8 : 100) {
				s.knifeAt = e; s.knifeLen = TAP; Run(rtts[r], &s, anchorAt[a][r]);
				CHECK(O.converged);
				/* On the command the gun is back, aim is not in yet: a real knife. */
				if (O.svKnife) { CHECK(e < 2 * CL_FRAME); continue; }
				if (O.knifePicMs > 0 && O.adsUnderKnifeMs > 0) {
					CHECK(!O.svReload);
					if (lastKnife == NONE || e > lastKnife) lastKnife = e;
					if (firstKnife == NONE || e < firstKnife) firstKnife = e;
					/* The owner's fake lunge: the same knife with a lunge stored
					 * (the auto melee's answer, 255 toward a far target). The
					 * client, not aiming, predicts the knife and lunges for as
					 * long as its prediction keeps the knife; the server,
					 * scoped, refuses it and never moves; prediction is
					 * corrected back to where the server is. */
					if (a == ACT_KNIFE || e % 40 == 0) {
						script_t l = s;
						l.lungeDist = BG_MELEE_CHARGE_DIST_MAX; l.lungeYaw16 = 0x1234;
						Run(rtts[r], &l, anchorAt[a][r]);
						CHECK(!O.svKnife && O.svShift == 0 && O.originConverged);
						CHECK(O.predShift <= BG_MELEE_CHARGE_DIST_MAX + BG_MELEE_CHARGE_DIST_MAX / 2);
						if (O.predShift > lungeMost[r]) lungeMost[r] = O.predShift;
						lungeRuns[r]++; lungeMoved[r] += O.predShift > 0;
					}
				} else {
					/* refused on both sides: the reload you saw plays out in full */
					CHECK(!O.knifePicMs && O.reloadPicMs == shown);
				}
			}
		}
		CHECK(fakeTaps > 0);
		/* Snapshots every 8ms on your own host leave it little room (24ms
		 * with the host's held frame, none without). */
		CHECK(lastKnife != NONE || (rtts[r] == 0 && SV_FRAME < 50));
		/* from the command aim is in, the one after the gun is back */
		CHECK(lastKnife == NONE || firstKnife == 2 * CL_FRAME);
		if (lastKnife == NONE) printf("  M300 wild scope after %-13s RTT %3d: none\n", actName[a], rtts[r]);
		else printf("  M300 wild scope after %-13s RTT %3d: a knife up to %3dms after the gun is back\n",
			actName[a], rtts[r], lastKnife);
	}
	for (r = 0; r < 4; r++) {
		CHECK(lungeRuns[r] > 0 || (rtts[r] == 0 && SV_FRAME < 50));
		CHECK(rtts[r] < 100 || lungeMoved[r] > 0);	/* on a bad connection the client moves */
		printf("  M300 fake lunge (a stored %d) RTT %3d: the client moved in %3d of %3d runs, up to %5.1f units, "
			"and was corrected back\n", BG_MELEE_CHARGE_DIST_MAX, rtts[r], lungeMoved[r], lungeRuns[r], lungeMost[r]);
	}
	/* Without the fake reload, a knife while scoped is nothing, on both sides. */
	for (a = 0; a < ACT_NONE; a++) for (r = 0; r < 4; r++) for (e = 16; e <= 400; e += 8) {
		script_t s = Script(a, X);
		s.adsAt = -400; s.knifeAt = e; s.knifeLen = TAP; Run(rtts[r], &s, anchorAt[a][r]);
		CHECK(O.converged && !O.svKnife && !O.knifePicMs && !O.detachedMs);
	}
}

/* MW2's lunge through prediction: the knife pressed with the gun at rest and
 * the auto melee's answer in its command (a plain knife's lunge, a charge, the
 * most a lunge can be), at 0, 50 and 100ms of ping, each knife time over a
 * snapshot interval. The server lunges, and prediction predicts every command
 * exactly as the server runs it: the position and velocity after each command
 * as the frame that made it predicted them, from whatever snapshot it had.
 * The picture never lunges by itself (Record). */
static void Lunges(void) {
	static const int dists[] = { BG_MELEE_RANGE - 4, 98, BG_MELEE_CHARGE_DIST_MAX };
	int r, d, e, i;
	for (r = 0; r < 3; r++) for (d = 0; d < 3; d++) {
		int runs = 0, compared = 0;
		for (e = 200; e < 200 + SnapInterval(rtts[r]); e += CL_FRAME) {
			script_t s = Script(ACT_NONE, X);
			s.knifeAt = e; s.knifeLen = TAP; s.lungeDist = dists[d]; s.lungeYaw16 = 0x2000;
			Run(rtts[r], &s, anchorAt[ACT_NONE][r]);
			CHECK(O.svKnife && O.converged && O.originConverged);
			CHECK(O.svShift >= dists[d] - 0.5f && O.svShift <= dists[d] + dists[d] / 2.0f);
			for (i = 0; i < numCmds; i++) {
				if (!svAt[i].ran) continue;
				CHECK(VectorCompare(clAt[i].predOrigin, svAt[i].origin) && VectorCompare(clAt[i].predVelocity, svAt[i].velocity));
				compared++;
			}
			runs++;
		}
		CHECK(runs > 0 && compared > 0);
		printf("  lunge of %3d at RTT %3d: predicted command for command in %d runs (%d commands compared)\n",
			dists[d], rtts[r], runs, compared);
	}
}

/* A correction that removes only a swap - a knife the server never started -
 * is followed at once: the picture never shows a weapon you never held. No
 * network desync in this model removes a lone knife, so drive the picture
 * directly: one frame predicts the knife, the next is corrected without it. */
static void TestSwapOnlyCorrection(void) {
	playerState_t rest, first, corrected;
	pmove_t pm, model;
	script_t idle = Script(ACT_NONE, X);
	Run(0, &idle, NONE);
	rest = svPs;
	CHECK(GunAtRest(&rest));
	numCmds = 2; memset(cmds, 0, 2 * sizeof(cmds[0]));
	cmds[0].serverTime = rest.commandTime + 8; cmds[0].buttons = BUTTON_MELEE; cmds[0].weapon = BG_SLOT_COMMAND;
	cmds[1].serverTime = rest.commandTime + 16; cmds[1].weapon = BG_SLOT_COMMAND;
	memset(&model, 0, sizeof(model)); FakeReloadModel(&model);
	CG_WeapPicture_Reset();
	CG_WeapPicture_BeginReplay(&rest);
	first = rest; memset(&pm, 0, sizeof(pm)); pm.ps = &first; pm.cmd = cmds[0]; FakeReloadPmove(&pm);
	CG_WeapPicture_ReplayStep(&rest, &first, NULL);
	CG_WeapPicture_Update(&first, &model, 0, 0, GetCmd);
	CG_WeapPicture_Update(&first, &model, 0, 0, GetCmd);
	CHECK((first.weaponAction & WA_TYPE_MASK) == WA_MELEE && CG_WeapPicture_State(&first) == &first);
	/* the server refused it: the corrected replay has no knife */
	CG_WeapPicture_BeginReplay(&rest);
	corrected = rest; cmds[0].buttons = 0;
	memset(&pm, 0, sizeof(pm)); pm.ps = &corrected; pm.cmd = cmds[0]; FakeReloadPmove(&pm);
	CG_WeapPicture_ReplayStep(&rest, &corrected, NULL);
	memset(&pm, 0, sizeof(pm)); pm.ps = &corrected; pm.cmd = cmds[1]; FakeReloadPmove(&pm);
	CG_WeapPicture_ReplayStep(&rest, &corrected, NULL);
	CG_WeapPicture_Update(&corrected, &model, 0, 1, GetCmd);
	CHECK(!(corrected.weaponAction & WA_TYPE_MASK) && CG_WeapPicture_State(&corrected) == &corrected);
}

/* A detached picture only finishes what you saw. If its own run would begin
 * something that no input of yours began - here the empty gun reloading
 * itself after a shot the server never fired - it hands back to prediction
 * instead of drawing it. */
static void TestPictureHandsBack(void) {
	playerState_t rest, base2, shot, pred, before;
	pmove_t pm, model;
	script_t idle = Script(ACT_NONE, X);
	int i, j, detached = 0, handed = 0;
	Run(0, &idle, NONE);
	rest = svPs; rest.ammo[GUN] = 1;
	CHECK(GunAtRest(&rest));
	memset(cmds, 0, sizeof(cmds));
	for (i = 0; i < 600; i++) { cmds[i].serverTime = rest.commandTime + 8 * (i + 1); cmds[i].weapon = BG_SLOT_COMMAND; }
	cmds[0].buttons = BUTTON_ATTACK;
	memset(&model, 0, sizeof(model)); FakeReloadModel(&model);
	CG_WeapPicture_Reset();
	/* frame 1: prediction fires the last round */
	numCmds = 1;
	CG_WeapPicture_BeginReplay(&rest);
	shot = rest; memset(&pm, 0, sizeof(pm)); pm.ps = &shot; pm.cmd = cmds[0]; FakeReloadPmove(&pm);
	CG_WeapPicture_ReplayStep(&rest, &shot, NULL);
	CG_WeapPicture_Update(&shot, &model, 0, 0, GetCmd);
	CG_WeapPicture_Update(&shot, &model, 0, 0, GetCmd);
	CHECK(shot.weaponstate == WEAPON_FIRING && shot.ammo[GUN] == 0 && CG_WeapPicture_State(&shot) == &shot);
	/* then the server's snapshot: it never fired, and prediction rests */
	base2 = rest; base2.commandTime = cmds[0].serverTime;
	for (i = 1; i < 600 && !handed; i++) {
		const playerState_t *pic;
		numCmds = i + 1;
		CG_WeapPicture_BeginReplay(&base2);
		pred = base2;
		for (j = 1; j <= i; j++) {
			before = pred; memset(&pm, 0, sizeof(pm)); pm.ps = &pred; pm.cmd = cmds[j]; FakeReloadPmove(&pm);
			CG_WeapPicture_ReplayStep(&before, &pred, NULL);
		}
		CG_WeapPicture_Update(&pred, &model, 0, i, GetCmd);
		pic = CG_WeapPicture_State(&pred);
		if (pic != &pred) { detached = 1; CHECK(pic->weaponstate != WEAPON_RELOADING); }
		else if (detached) handed = 1;
	}
	CHECK(detached && handed && GunAtRest(&pred));
}

/* A shot the server never fired, on a gun with rounds left: the detached
 * picture plays the shot you were shown, the READY command after it (MW2's,
 * owing the action, the fire clock parked at the open note) and the whole
 * pump or bolt from there - one fire clip - and hands back only once the gun
 * is at rest. The READY command is not rest, and the action that follows it is
 * not something the picture's own run began. */
static void TestPictureFinishesTheAction(void) {
	playerState_t rest, base2, shot, pred, before;
	pmove_t pm, model;
	script_t idle = Script(ACT_NONE, X);
	int i, j, sawReady = 0, sawAction = 0, handed = 0;
	Run(0, &idle, NONE);
	rest = svPs;
	CHECK(GunAtRest(&rest) && rest.ammo[GUN] > 1);
	memset(cmds, 0, sizeof(cmds));
	for (i = 0; i < 600; i++) { cmds[i].serverTime = rest.commandTime + 8 * (i + 1); cmds[i].weapon = BG_SLOT_COMMAND; }
	cmds[0].buttons = BUTTON_ATTACK;
	memset(&model, 0, sizeof(model)); FakeReloadModel(&model);
	CG_WeapPicture_Reset();
	/* frame 1: prediction fires */
	numCmds = 1;
	CG_WeapPicture_BeginReplay(&rest);
	shot = rest; memset(&pm, 0, sizeof(pm)); pm.ps = &shot; pm.cmd = cmds[0]; FakeReloadPmove(&pm);
	CG_WeapPicture_ReplayStep(&rest, &shot, NULL);
	CG_WeapPicture_Update(&shot, &model, 0, 0, GetCmd);
	CG_WeapPicture_Update(&shot, &model, 0, 0, GetCmd);
	CHECK(shot.weaponstate == WEAPON_FIRING && CG_WeapPicture_State(&shot) == &shot);
	/* then the server's snapshot: it never fired, and prediction rests */
	base2 = rest; base2.commandTime = cmds[0].serverTime;
	for (i = 1; i < 600 && !handed; i++) {
		const playerState_t *pic;
		numCmds = i + 1;
		CG_WeapPicture_BeginReplay(&base2);
		pred = base2;
		for (j = 1; j <= i; j++) {
			before = pred; memset(&pm, 0, sizeof(pm)); pm.ps = &pred; pm.cmd = cmds[j]; FakeReloadPmove(&pm);
			CG_WeapPicture_ReplayStep(&before, &pred, NULL);
		}
		CG_WeapPicture_Update(&pred, &model, 0, i, GetCmd);
		pic = CG_WeapPicture_State(&pred);
		CHECK(GunAtRest(&pred));
		if (pic != &pred) {
			if (BG_ShotAwaitsAction(pic)) sawReady = 1;
			if (pic->weaponstate == WEAPON_BOLTING) { CHECK(sawReady); sawAction = 1; }
		} else handed = 1;
	}
	/* handed back at rest, with the whole action drawn and no round spent */
	CHECK(handed && sawReady && sawAction && pred.ammo[GUN] == rest.ammo[GUN]);
}

/* Driving the picture directly, a command a frame (cmds[]): prediction is
 * `base` run over the client's commands up to `last`, as CG_PredictPlayerState
 * runs them; then the picture rule, and cg_anim draws the picture, `msec` on.
 * The frame is recorded in clAt[last]; prediction is returned. */
static int directNow;
static playerState_t DirectFrame(const playerState_t *base, int last, int msec) {
	playerState_t pred = *base, before, copy;
	pmove_t pm, model;
	clFrame_t *f = &clAt[last];
	int j;
	CG_WeapPicture_BeginReplay(base);
	for (j = 0; j <= last; j++) {
		if (cmds[j].serverTime <= pred.commandTime) continue;
		before = pred; memset(&pm, 0, sizeof(pm)); pm.ps = &pred; pm.cmd = cmds[j]; FakeReloadPmove(&pm);
		CG_WeapPicture_ReplayStep(&before, &pred, NULL);
	}
	memset(&model, 0, sizeof(model)); FakeReloadModel(&model);
	numCmds = last + 1;
	CG_WeapPicture_Update(&pred, &model, 0, last, GetCmd);
	copy = *CG_WeapPicture_State(&pred);
	f->predWeapon = pred.weapon; f->predState = pred.weaponstate; f->predTime = pred.weaponTime;
	f->picWeapon = copy.weapon; f->picState = copy.weaponstate; f->detached = CG_WeapPicture_State(&pred) != &pred;
	f->baseTime = base->commandTime;
	directNow += msec;
	FakeReloadPicture(&copy, directNow, msec);
	FakeReloadMove(copy.weapon, &f->moveDrop, &f->moveDraw, &f->moveReturn, &f->moveTime, &f->moveWeight, &f->dropLength);
	return pred;
}
/* The gun (now GUN) at rest in slot 0, OTHER_GUN in slot 1, a command every
 * `msec` from it. */
static int directLethal = WP_FRAG;	/* the class's lethal equipment */
static playerState_t DirectRest(int gun, int attachment, int msec) {
	bg_class_t cl = *BG_Class(0);
	playerState_t rest;
	int i;
	GUN = gun;
	memset(&rest, 0, sizeof(rest));
	cl.slot[0] = gun; cl.slot[1] = OTHER_GUN; cl.attachments[0] = attachment; cl.attachments[1] = 0;
	cl.lethal = directLethal; cl.lethalCount = BG_ClassEquipmentCount(directLethal);
	CHECK(BG_ValidateClass(&cl));
	BG_ApplyClass(&rest, &cl);
	rest.stats[STAT_HEALTH] = 100; rest.pm_type = PM_NORMAL; rest.weapon = gun;
	rest.weaponstate = WEAPON_READY; rest.weaponAnimTime = -1; rest.commandTime = 1000;
	rest.viewheight = DEFAULT_VIEWHEIGHT; rest.origin[2] = 24.125f; rest.groundEntityNum = ENTITYNUM_WORLD;
	rest.ammo[OTHER_GUN] = rest.slotAmmo[SLOT_SECONDARY] = BG_WeaponMagSize(OTHER_GUN);
	CHECK(GunAtRest(&rest));
	memset(cmds, 0, sizeof(cmds)); memset(clAt, 0, sizeof(clAt));
	for (i = 0; i < MAXQ; i++) { cmds[i].serverTime = rest.commandTime + msec * (i + 1); cmds[i].weapon = BG_SLOT_COMMAND; }
	CG_WeapPicture_Reset(); FakeReloadPictureReset();
	return rest;
}
/* Y on command `at`: its command carries the swap button, the ones after it
 * the other slot (cg_weapons.c); back to slot 0 (the second Y) from `back`. */
static void DirectY(const playerState_t *rest, int at, int back) {
	int i;
	cmds[at].buttons |= BUTTON_WEAPON_SWAP;
	for (i = at + 1; i < MAXQ; i++) cmds[i].weapon = i < back ? BG_WeaponCommand(rest, SLOT_SECONDARY, qfalse) : BG_SLOT_COMMAND;
	if (back < MAXQ) cmds[back - 1].buttons |= BUTTON_WEAPON_SWAP;
}

/* The server's run of the client's commands through `through`, had it seen
 * Y (DirectY at 0) `late` commands after the client did. */
static playerState_t LateServer(const playerState_t *rest, int late, int through) {
	playerState_t sv = *rest;
	int j;
	for (j = 0; j <= through; j++) {
		pmove_t pm; usercmd_t c = cmds[j];
		if (j < late) { c.buttons &= ~BUTTON_WEAPON_SWAP; c.weapon = BG_SLOT_COMMAND; }
		if (j == late) c.buttons |= BUTTON_WEAPON_SWAP;
		memset(&pm, 0, sizeof(pm)); pm.ps = &sv; pm.cmd = c; FakeReloadPmove(&pm);
	}
	return sv;
}

/* Prediction corrected so that it takes back a gun change you were shown:
 * the picture drew the next gun coming up, and the server's snapshot has the
 * old gun still going down. The next gun is OTHER_GUN, or with `twin` another
 * gun of the same kind in slot 1 (a pickup's): a gun change all the same. MW2 draws its viewmodel from the predicted state
 * (owner's choice, 1b): the old gun's drop is cut in from its first frame, the
 * whole picture, at the rate of the whole drop, however much of it the server
 * has run, and the next gun's draw takes over where prediction ends the drop.
 * And a correction that takes nothing back (the same gun going down, its drop
 * restamped later by the server) flows on from the pose on screen: the cut is
 * for a gun the picture was not showing. The server here saw Y `late`
 * commands after the client did; nothing else differs. Driven directly, every
 * command `msec` long, the SPAS and the M300. */
static void TestCorrectionCut(int gun, int twin, int msec) {
	playerState_t rest = DirectRest(gun, 0, msec), sv, pred;
	int drop = BG_WeaponDropTime(gun), n = drop / msec, i, j, k, late, other = 0;
	if (twin) {
		rest.stats[STAT_SLOT_SECONDARY] = gun; rest.slotAttachments[SLOT_SECONDARY] = rest.slotAttachments[SLOT_PRIMARY];
		rest.slotAmmo[SLOT_SECONDARY] = BG_WeaponMagSize(gun); rest.slotReserve[SLOT_SECONDARY] = rest.ammoReserve[gun];
	}
	DirectY(&rest, 0, MAXQ);
	/* frames until the client has drawn the next gun coming up for two */
	for (i = 0; i < 4 * n + 20 && other < 2; i++) {
		pred = DirectFrame(&rest, i, msec);
		CHECK(!clAt[i].detached && clAt[i].picWeapon == pred.weapon);
		if (pred.stats[STAT_ACTIVE_SLOT] == SLOT_SECONDARY) {
			CHECK(pred.weapon == (twin ? gun : OTHER_GUN) && pred.weaponstate == WEAPON_RAISING); other++;
		}
	}
	CHECK(other == 2);
	k = i;
	/* the server saw Y `late` commands after the client did: at k its drop
	 * is about half run; the snapshot is a command into it */
	late = k - n / 2;
	sv = LateServer(&rest, late, late + 1);
	CHECK(sv.weapon == gun && sv.stats[STAT_ACTIVE_SLOT] == SLOT_PRIMARY && sv.weaponstate == WEAPON_DROPPING);
	for (i = k; i < 4 * n + 40 + k; i++) {
		pred = DirectFrame(&sv, i, msec);
		if (pred.stats[STAT_ACTIVE_SLOT] != SLOT_PRIMARY) break;
		CHECK(pred.weapon == gun && pred.weaponstate == WEAPON_DROPPING && !clAt[i].detached);
	}
	CHECK(i > k + 1 && pred.weapon == (twin ? gun : OTHER_GUN) && pred.weaponstate == WEAPON_RAISING);
	/* the cut: at k the drop's first frame, though the server's drop is under way */
	CHECK(clAt[k].predTime < drop && clAt[k].moveDrop && clAt[k].moveTime == 0 && clAt[k].moveWeight == 1);
	for (j = k + 1; j < i; j++)
		CHECK(clAt[j].moveDrop && clAt[j].moveWeight == 1 &&
			fabs(clAt[j].moveTime - (float)(j - k) * msec * clAt[k].dropLength / drop) < .01f);
	/* prediction ends the drop before the clip; the next gun's draw takes over */
	CHECK(clAt[i - 1].moveTime < clAt[k].dropLength && clAt[i].moveDraw);

	if (twin) return;
	/* The same gun corrected: the client shown its drop, the server's later. */
	rest = DirectRest(gun, 0, msec);
	DirectY(&rest, 0, MAXQ);
	k = n / 2;
	for (i = 0; i < k; i++) {
		pred = DirectFrame(&rest, i, msec);
		CHECK(pred.weapon == gun && (i < 2 || pred.weaponstate == WEAPON_DROPPING));
	}
	CHECK(clAt[k - 1].moveDrop && clAt[k - 1].moveTime > 2.0f * msec * clAt[k - 1].dropLength / drop);
	sv = LateServer(&rest, 4, 5);
	pred = DirectFrame(&sv, k, msec);
	CHECK(pred.weapon == gun && pred.weaponstate == WEAPON_DROPPING && pred.weaponTime > clAt[k - 1].predTime);
	/* no cut: the drop flows on from where it was drawn */
	CHECK(clAt[k].moveDrop && fabs(clAt[k].moveTime - clAt[k - 1].moveTime) <= (float)msec * clAt[k].dropLength / drop + .01f);
}

/* The same rule for a knife or equipment you were shown and the server never
 * began, with Y pressed behind it (`button`, the weapon it shows `quick`): the
 * corrected prediction has the gun going down for the swap while the picture
 * was showing the knife or the frag, so that drop is cut in from its first
 * frame at the whole drop's rate, as after a gun change taken back, and the
 * next gun's draw takes over where prediction ends it. Nothing in the rule
 * names a knife or equipment: it reads only what was shown and what
 * prediction puts down. Driven directly, every command `msec` long. */
static void TestCorrectionCutAfterQuick(int button, int quick, int msec) {
	playerState_t rest = DirectRest(WP_SHOTGUN, 0, msec), sv, pred;
	int drop = BG_WeaponDropTime(WP_SHOTGUN), n = drop / msec, first = -1, i, j, k;
	cmds[0].buttons |= button;
	DirectY(&rest, 3, MAXQ);
	/* the client shows the knife, or the frag once the gun's quick drop is
	 * over, for a few frames */
	for (i = 0; i < 4 * n && (first < 0 || i < first + 4 || i < 8); i++) {
		pred = DirectFrame(&rest, i, msec);
		CHECK(!clAt[i].detached && clAt[i].picWeapon == pred.weapon);
		if (first < 0 && pred.weapon == quick) first = i;
		if (first >= 0) CHECK(pred.weapon == quick);
	}
	CHECK(first >= 0);
	k = i;
	/* the server never began it: its snapshot, three commands back, has run Y
	 * alone, and the gun is going down for the swap */
	sv = rest;
	for (j = 0; j <= k - 3; j++) {
		pmove_t pm; usercmd_t c = cmds[j];
		c.buttons &= ~button;
		memset(&pm, 0, sizeof(pm)); pm.ps = &sv; pm.cmd = c; FakeReloadPmove(&pm);
	}
	CHECK(sv.weapon == WP_SHOTGUN && sv.weaponstate == WEAPON_DROPPING);
	for (i = k; i < 4 * n + 40 + k; i++) {
		pred = DirectFrame(&sv, i, msec);
		if (pred.stats[STAT_ACTIVE_SLOT] != SLOT_PRIMARY) break;
		CHECK(pred.weapon == WP_SHOTGUN && pred.weaponstate == WEAPON_DROPPING && !clAt[i].detached);
	}
	CHECK(i > k + 1 && pred.weapon == OTHER_GUN && pred.weaponstate == WEAPON_RAISING);
	/* the cut: at k the drop's first frame, the whole picture, though the
	 * server's drop is under way */
	CHECK(clAt[k - 1].picWeapon == quick && clAt[k].picWeapon == WP_SHOTGUN);
	CHECK(clAt[k].predTime < drop && clAt[k].moveDrop && clAt[k].moveTime == 0 && clAt[k].moveWeight == 1);
	for (j = k + 1; j < i; j++)
		CHECK(clAt[j].moveDrop && clAt[j].moveWeight == 1 &&
			fabs(clAt[j].moveTime - (float)(j - k) * msec * clAt[k].dropLength / drop) < .01f);
	CHECK(clAt[i - 1].moveTime < clAt[k].dropLength && clAt[i].moveDraw);
}

/* The fake reload driven directly: `rest` with its magazine short, the
 * use/reload bit on it (the server's request, a press with nothing to use),
 * from which prediction reloads on command 0; frames 0..c-1 predict from it,
 * and from frame c the server's snapshot, which dropped the bit and never
 * reloaded (the server's run of commands 0..c-2), corrects prediction, and the
 * picture plays the reload you saw on by itself. Returns prediction. */
static playerState_t DirectFakeFrame(const playerState_t *rest, int c, int i, int msec) {
	playerState_t base = *rest;
	int j;
	if (i < c) {
		base.weapFlags |= PWF_USE_RELOAD;
		return DirectFrame(&base, i, msec);
	}
	for (j = 0; j < c - 1; j++) {
		pmove_t pm;
		memset(&pm, 0, sizeof(pm)); pm.ps = &base; pm.cmd = cmds[j]; FakeReloadPmove(&pm);
	}
	return DirectFrame(&base, i, msec);
}

/* A press the picture withholds is lost, but its button is still down: the
 * picture's run records the buttons as they came (CG_WeapPicture_KeepHeld),
 * as prediction does, so a button held through the withheld press is no
 * fresh press on the next command. The M300's fake reload, driven directly,
 * aimed throughout (the scope is in on the server); the knife pressed once
 * the picture runs alone: prediction refuses it (no knife while scoped), the
 * picture's run, reloading and not aimed, would begin it, so it is withheld.
 * `held` is down through it from before: the lethal button (a Semtex
 * cancelled with the button kept down), the tactical, the trigger (a spent
 * pull: nothing fires), or the knife's own button kept down; or Y's own
 * command, which carries the swap button before the selection (cg_weapons.c),
 * is the knife's. Then, with a button held, aim let go and sprint pressed,
 * moving forward: the held button keeps prediction from sprinting (MW2's
 * sprint-ending buttons). The picture is exactly what it is with nothing
 * pressed: the reload you saw, out in full, never a sprint and never
 * equipment, and the run's record of the buttons is prediction's on every
 * command. Every command `msec` long. */
static void TestWithheldPressKeepsHeld(int held, int msec) {
	static clFrame_t plain[MAXQ];
	playerState_t rest, pred;
	const int records = WA_HELD_MASK | WA_SWAP_HELD | WA_ATTACK_HELD;
	int pass, i, c = 100 / msec + 2, m = c + 2, aimOff = m + 2, sprintAt = m + 4, frames, detached, sawWithheld;
	for (pass = 0; pass < 2; pass++) {
		rest = DirectRest(WP_M40A3, 0, msec);
		rest.ammo[WP_M40A3] = rest.slotAmmo[SLOT_PRIMARY] = BG_WeaponMagSize(WP_M40A3) - 2;
		frames = (BG_WeaponReloadTime(WP_M40A3) + 1000) / msec;
		if (held == BUTTON_LETHAL) rest.weaponAction |= 2 << WA_HELD_SHIFT;
		if (held == BUTTON_TACTICAL) rest.weaponAction |= 4 << WA_HELD_SHIFT;
		if (held == BUTTON_ATTACK) {	/* under the held trigger's lock: the pull spent */
			rest.weaponAction |= WA_ATTACK_HELD; rest.weaponShotCount = 1; rest.weaponTime = 1;
		}
		for (i = 0; i < frames; i++) {
			cmds[i].buttons = i < aimOff ? BUTTON_ADS : 0;
			if (held != BUTTON_MELEE && held != BUTTON_WEAPON_SWAP) cmds[i].buttons |= held;
			if (i >= aimOff) cmds[i].forwardmove = 127;
			if (pass && i >= m && (i == m || held == BUTTON_MELEE)) cmds[i].buttons |= BUTTON_MELEE;
			if (pass && i == m && held == BUTTON_WEAPON_SWAP) cmds[i].buttons |= BUTTON_WEAPON_SWAP;
			if (pass && i >= sprintAt && i < sprintAt + 3 && held != BUTTON_WEAPON_SWAP) cmds[i].buttons |= BUTTON_SPRINT;
		}
		detached = sawWithheld = 0;
		for (i = 0; i < frames; i++) {
			const playerState_t *pic;
			pred = DirectFakeFrame(&rest, c, i, msec);
			pic = CG_WeapPicture_State(&pred);
			CHECK(!(pred.weaponAction & WA_TYPE_MASK) && !(pred.pm_flags & PMF_SPRINTING));
			if (clAt[i].detached) {
				detached++;
				CHECK((pic->weaponAction & records) == (pred.weaponAction & records));
				if (i == m) { CHECK(pic->weaponstate == WEAPON_RELOADING && (pred.pm_flags & PMF_ADS)); sawWithheld = 1; }
			}
			if (!pass) { plain[i] = clAt[i]; continue; }
			/* the press and the sprint change nothing on screen */
			CHECK(clAt[i].detached == plain[i].detached && clAt[i].picState == plain[i].picState &&
				clAt[i].picWeapon == plain[i].picWeapon && clAt[i].moveDrop == plain[i].moveDrop);
		}
		/* it ran alone from the correction to the reload's end: begun on
		 * command 0, the reload ends ceil(its time / msec) commands later, and
		 * the picture comes back at rest on that command */
		CHECK(detached == (BG_WeaponReloadTime(WP_M40A3) + msec - 1) / msec - c && !clAt[frames - 1].detached);
		CHECK(!pass || sawWithheld);
	}
}

/* The trigger held through a fake reload with its pull spent (the held
 * trigger's lock: prediction fires nothing), sprint and forward held too:
 * the trigger keeps prediction from sprinting (MW2's sprint-ending buttons).
 * Once the picture's own reload is over its run would fire (a reload zeroes
 * the count) on every command, and it withholds the shot by running the
 * command without the trigger, which would let the sprint through: the run
 * must not begin that sprint alone. The picture is the same as with sprint
 * let go: the reload you saw (the SPAS's stopped at a segment's end by the
 * held trigger, MW2's), and back to prediction at rest. Driven directly, the
 * SPAS and the M300, every command `msec` long. */
static void TestWithheldShotKeepsSprintBlocked(int gun, int msec) {
	static clFrame_t plain[MAXQ];
	playerState_t rest, pred;
	int pass, i, c = 100 / msec + 2, frames = 0, back = 0;
	for (pass = 0; pass < 2; pass++) {
		rest = DirectRest(gun, 0, msec);
		rest.ammo[gun] = rest.slotAmmo[SLOT_PRIMARY] = BG_WeaponMagSize(gun) - 2;
		rest.weaponAction |= WA_ATTACK_HELD; rest.weaponShotCount = 1; rest.weaponTime = 1;
		frames = (BG_WeaponReloadTime(gun) + 1000) / msec;
		for (i = 0; i < frames; i++) {
			cmds[i].buttons = BUTTON_ATTACK | (pass ? BUTTON_SPRINT : 0);
			cmds[i].forwardmove = 127;
		}
		for (i = 0; i < frames; i++) {
			const playerState_t *pic;
			pred = DirectFakeFrame(&rest, c, i, msec);
			pic = CG_WeapPicture_State(&pred);
			if (i >= c) CHECK(pred.weaponstate == WEAPON_READY && !(pred.pm_flags & PMF_SPRINTING) &&
				pred.ammo[gun] == rest.ammo[gun]);
			CHECK(!(pic->pm_flags & PMF_SPRINTING) && pic->weaponstate < WEAPON_SPRINT_IN);
			if (!pass) { plain[i] = clAt[i]; if (clAt[i].detached) back = i + 1; continue; }
			CHECK(clAt[i].detached == plain[i].detached && clAt[i].picState == plain[i].picState &&
				clAt[i].picWeapon == plain[i].picWeapon);
		}
		CHECK(back > c && back < frames);	/* it ran alone, and came back */
	}
}

/* Any real action of your own takes the picture back to prediction: the
 * throwing knife's pull is 0 (MW2's throwingknife_mp holdFireTime), so it is
 * in hand and READY on its press command, and a picture that waited for
 * prediction to leave READY drew the gun reloading on while you held the
 * knife. The SPAS's or M300's fake reload, driven directly, with a throwing
 * knife class: the knife pressed and held once the picture runs alone is
 * drawn from its press command, and the picture is prediction's from there
 * on, the throw included. Every command `msec` long. */
static void TestOffhandHandsBack(int gun, int msec) {
	playerState_t rest, pred;
	int i, c = 100 / msec + 2, m = c + 2, frames = m + 600 / msec;
	directLethal = WP_THROWING_KNIFE;
	rest = DirectRest(gun, 0, msec);
	directLethal = WP_FRAG;
	CHECK(rest.ammo[WP_THROWING_KNIFE] > 0);
	rest.ammo[gun] = rest.slotAmmo[SLOT_PRIMARY] = BG_WeaponMagSize(gun) - 2;
	for (i = m; i < m + 300 / msec; i++) cmds[i].buttons = BUTTON_LETHAL;
	for (i = 0; i < frames; i++) {
		pred = DirectFakeFrame(&rest, c, i, msec);
		if (i == m - 1) CHECK(clAt[i].detached && clAt[i].picState == WEAPON_RELOADING);
		if (i == m) CHECK(pred.weapon == WP_THROWING_KNIFE && pred.weaponstate == WEAPON_READY);
		if (i >= m) CHECK(!clAt[i].detached && clAt[i].picWeapon == pred.weapon);
	}
}

/* The first frame the picture runs alone in a fake reload of this script
 * (the tap swept as FakeWindow sweeps it, aimed with a scoped gun), the gun
 * seen back at `*at`; NONE where no tap fakes. */
static int FindFake(int r, script_t *s, int *at) {
	script_t back = *s;
	int t;
	back.reloadAt = NONE;
	Run(rtts[r], &back, NONE);
	*at = O.anchor;
	for (t = -400; t <= -24; t += CL_FRAME) {
		s->reloadAt = t; s->reloadLen = 48;
		if (BG_WeaponScopeOverlay(GUN)) s->adsAt = t;
		Run(rtts[r], s, *at);
		if (Fake() && O.firstDetached != NONE) return O.firstDetached;
	}
	return NONE;
}

/* A withheld press in real play, over the modelled network (your own host and
 * 100ms of ping, 8, 16 and 33ms commands), where every frame also checks that
 * the picture never sprints alone, never runs alone while prediction is not at
 * rest, and records the buttons as prediction does (Record). The M300 aimed,
 * its fake reload shown after a Semtex cancel with the lethal button kept
 * down, or after a knife; the knife pressed once the picture runs alone (no
 * knife while scoped, on the server and in prediction), its button tapped or
 * kept down; then aim let go and sprint pressed, moving forward: the reload
 * you saw plays out in full. With Y instead of sprint, the picture shows the
 * reload until the swap takes it: Y's own command, which carries the swap
 * button before the selection (cg_weapons.c), begins nothing on screen. And
 * the throwing knife pulled through the fake reload is drawn at once. */
static void HeldThroughWithheld(void) {
	static const int frames[] = { 8, 16, 33 };
	int f, r, a, kept, g, found = 0, keepGun = GUN, keepFrame = CL_FRAME, keepHold = hostHold;
	for (f = 0; f < 3; f++) {
		CL_FRAME = hostHold = frames[f];	/* your own host holds its snapshot a frame */
		GUN = WP_M40A3;
		for (r = 0; r < 4; r += 2) for (a = ACT_KNIFE; a <= ACT_SEMTEX_CANCEL; a += ACT_SEMTEX_CANCEL - ACT_KNIFE)
			for (kept = 0; kept < 2; kept++) {
			script_t s = Script(a, X);
			int d0, shown, e, at;
			if (a == ACT_KNIFE && !kept) continue;	/* nothing held through it */
			/* the knife's return at 100ms of ping is modelled at 8 and 16ms only */
			if (a == ACT_KNIFE && r && CL_FRAME > 16) continue;
			if (a == ACT_SEMTEX_CANCEL) s.cancelHold = runAfter;	/* the lethal button kept down */
			d0 = FindFake(r, &s, &at);
			CHECK(d0 != NONE);
			found++;
			s.adsUntil = d0 + 3 * CL_FRAME; s.forwardAt = d0;
			Run(rtts[r], &s, at);
			shown = O.reloadPicMs;
			CHECK(Fake() && !O.detachedNotReloading);
			e = d0 + CL_FRAME;
			s.knifeAt = e; s.knifeLen = kept ? runAfter : TAP;
			s.sprintAt = e + 4 * CL_FRAME; s.sprintLen = 3 * CL_FRAME;
			Run(rtts[r], &s, at);
			CHECK(!O.svKnife && O.reloadPicMs == shown && !O.detachedNotReloading && O.converged);
			/* Y instead of sprint, aim kept */
			s.sprintAt = NONE; s.adsUntil = NONE; s.forwardAt = NONE; s.swapAt = e + 4 * CL_FRAME;
			Run(rtts[r], &s, at);
			CHECK(!O.svKnife && !O.detachedNotReloading && O.converged);
		}
		/* the throwing knife pulled through the fake reload */
		for (r = 0; r < 4; r += 2) for (g = 0; g < 2; g++) {
			script_t s = Script(ACT_SEMTEX_CANCEL, X);
			int d0, at;
			GUN = g ? WP_M40A3 : WP_SHOTGUN;
			s.lethal = WP_THROWING_KNIFE;	/* its pull cancelled, then the fake */
			d0 = FindFake(r, &s, &at);
			CHECK(d0 != NONE);
			found++;
			s.lethalAt = d0 + CL_FRAME; s.lethalLen = 300;
			Run(rtts[r], &s, at);
			CHECK(O.lastDetached < s.lethalAt && O.converged);
		}
	}
	/* the knife's held button: own host at three rates, 100ms at two; the
	 * Semtex's, kept down, tapped or held over it, both pings at three rates;
	 * the throwing knife: both guns, both pings, three rates */
	CHECK(found == 5 + 12 + 12);
	GUN = keepGun; CL_FRAME = keepFrame; hostHold = keepHold;
	MeasureAnchors();
}

/* No correction, no cut: a swap from rest, YY and equipment's drop through the
 * real picture rule, every command `msec` long. The gun at rest fades into its
 * drop (it was on screen), YY brings it home up the drop, the next gun's draw
 * follows the drop, and a frag's quick drop fades in the same way. */
static void TestDropsFlow(int gun, int msec) {
	playerState_t rest = DirectRest(gun, 0, msec), pred;
	int i, first = -1, y2 = -1;
	/* a swap, played out */
	DirectY(&rest, 0, MAXQ);
	for (i = 0; i < 400; i++) {
		pred = DirectFrame(&rest, i, msec);
		CHECK(!clAt[i].detached);
		if (pred.weaponstate == WEAPON_DROPPING && first < 0) {
			first = i;
			CHECK(clAt[i].moveDrop && clAt[i].moveWeight > 0 && clAt[i].moveWeight < 1);
		}
		if (pred.weapon == OTHER_GUN) break;
	}
	CHECK(first >= 0 && i < 400 && clAt[i].moveDraw);
	/* YY: the second Y two commands into the drop */
	rest = DirectRest(gun, 0, msec);
	for (i = 0; i < 400; i++) {
		if (i == 0) DirectY(&rest, 0, MAXQ);
		pred = DirectFrame(&rest, i, msec);
		if (y2 < 0 && pred.weaponstate == WEAPON_DROPPING && pred.weaponTime <= BG_WeaponDropTime(gun) - 2 * msec) {
			y2 = i + 2;
			DirectY(&rest, 0, y2);
		}
		if (y2 >= 0 && i >= y2) break;
	}
	CHECK(y2 >= 0 && pred.weapon == gun && pred.weaponstate == WEAPON_READY);
	CHECK(clAt[i].moveDrop && clAt[i].moveReturn && clAt[i].moveWeight > 0 && clAt[i].moveTime > 0);
	/* a frag's quick drop */
	rest = DirectRest(gun, 0, msec);
	CHECK(rest.ammo[WP_FRAG] > 0);
	cmds[0].buttons |= BUTTON_LETHAL;
	for (i = 0; i < 40; i++) {
		pred = DirectFrame(&rest, i, msec);
		if (pred.weaponstate == WEAPON_DROPPING) break;
	}
	CHECK(i < 40 && pred.weapon == gun && clAt[i].moveDrop && clAt[i].moveWeight > 0 && clAt[i].moveWeight < 1);
}

/* The SF (the G19's select-fire switch) is worked as a bolt (WEAPON_BOLTING,
 * owner's rule), so the picture treats it as an action of the gun: one begun
 * on the command a G19 shot's time runs out, straight out of FIRING, is a new
 * action, not that shot's pump. A correction whose server fired but never
 * started the SF (the selector's press never reached it) then plays the SF you
 * were shown through, its own clip, to its end, and hands back at rest; it
 * never snaps it away because the shot was kept. The fitted mode model is the
 * gun's real mode (CG_WeapPicture_Auto, MW2's rule, the owner's choice): the
 * server's semi-automatic all through, though the picture's own run clicks to
 * automatic. Driven directly, as TestPictureFinishesTheAction: frame 1
 * predicts the shot and the SF; frame 2's snapshot is older than the shot, and
 * its replay has the shot and no SF. Every command `msec` long. */
static void TestSFOutOfAShot(int msec) {
	bg_class_t cl = *BG_Class(0);
	playerState_t rest, pred, before;
	pmove_t pm, model;
	int i, j, k = -1, m, keep = GUN, sawSF = 0, handed = 0, picAuto = 0;
	GUN = WP_G19;
	memset(&rest, 0, sizeof(rest));
	cl.slot[0] = WP_G19; cl.slot[1] = WP_MACHINEGUN;
	cl.attachments[0] = BG_ATTACHMENT_SWITCH; cl.attachments[1] = 0;
	CHECK(BG_ValidateClass(&cl));
	BG_ApplyClass(&rest, &cl);
	rest.stats[STAT_HEALTH] = 100; rest.pm_type = PM_NORMAL; rest.weapon = WP_G19;
	rest.weaponstate = WEAPON_READY; rest.weaponAnimTime = -1; rest.commandTime = 1000;
	rest.viewheight = DEFAULT_VIEWHEIGHT; rest.origin[2] = 24.125f; rest.groundEntityNum = ENTITYNUM_WORLD;
	CHECK(GunAtRest(&rest) && BG_HasSelector(&rest, WP_G19) && !(rest.slotFlags[SLOT_PRIMARY] & BG_GUN_AUTO));
	memset(cmds, 0, sizeof(cmds));
	for (i = 0; i < 600; i++) { cmds[i].serverTime = rest.commandTime + msec * (i + 1); cmds[i].weapon = BG_SLOT_COMMAND; }
	cmds[0].buttons = BUTTON_ATTACK;
	memset(&model, 0, sizeof(model)); FakeReloadModel(&model);
	/* the command the shot's time runs out on, the trigger let go */
	pred = rest;
	for (i = 0; i < 100 && k < 0; i++) {
		before = pred; memset(&pm, 0, sizeof(pm)); pm.ps = &pred; pm.cmd = cmds[i]; FakeReloadPmove(&pm);
		if (i > 0 && before.weaponstate == WEAPON_FIRING && pred.weaponstate != WEAPON_FIRING) k = i;
	}
	CHECK(k > 0);
	cmds[k].buttons = BUTTON_SELECTFIRE;
	m = k + (48 + msec - 1) / msec;
	/* frame 1: prediction fires, and starts the SF straight out of the shot */
	CG_WeapPicture_Reset();
	numCmds = m + 1;
	CG_WeapPicture_BeginReplay(&rest);
	pred = rest;
	for (j = 0; j <= m; j++) {
		before = pred; memset(&pm, 0, sizeof(pm)); pm.ps = &pred; pm.cmd = cmds[j]; FakeReloadPmove(&pm);
		if (j == k) CHECK(before.weaponstate == WEAPON_FIRING && pred.weaponstate == WEAPON_BOLTING &&
			pred.weaponAnimSeq == ASEQ_SELECT_AUTO);
		CG_WeapPicture_ReplayStep(&before, &pred, NULL);
	}
	CG_WeapPicture_Update(&pred, &model, 0, m, GetCmd);
	CG_WeapPicture_Update(&pred, &model, 0, m, GetCmd);
	CHECK(pred.weaponstate == WEAPON_BOLTING && CG_WeapPicture_State(&pred) == &pred);
	CHECK(!CG_WeapPicture_Auto(&pred, &pred));	/* before its click */
	/* then the server's: it fired and never started the SF */
	cmds[k].buttons = 0;
	for (i = m + 1; i < 600 && !handed; i++) {
		const playerState_t *pic;
		numCmds = i + 1;
		CG_WeapPicture_BeginReplay(&rest);
		pred = rest;
		for (j = 0; j <= i; j++) {
			before = pred; memset(&pm, 0, sizeof(pm)); pm.ps = &pred; pm.cmd = cmds[j]; FakeReloadPmove(&pm);
			CG_WeapPicture_ReplayStep(&before, &pred, NULL);
		}
		CG_WeapPicture_Update(&pred, &model, 0, i, GetCmd);
		pic = CG_WeapPicture_State(&pred);
		CHECK(pred.weaponstate != WEAPON_BOLTING && !(pred.slotFlags[SLOT_PRIMARY] & BG_GUN_AUTO));
		/* the model the view draws: the server's mode, all through */
		CHECK(!CG_WeapPicture_Auto(pic, &pred));
		if (pic != &pred) {
			CHECK(pic->weaponstate == WEAPON_BOLTING || GunAtRest(pic));
			if (pic->weaponstate == WEAPON_BOLTING) { CHECK(pic->weaponAnimSeq == ASEQ_SELECT_AUTO); sawSF = 1; }
			if (pic->slotFlags[SLOT_PRIMARY] & BG_GUN_AUTO) picAuto = 1;
		} else {
			CHECK(i > m + 1);	/* never snapped away on the correction */
			handed = 1;
		}
	}
	/* the picture's own run did click: its own mode would have drawn automatic */
	CHECK(sawSF && handed && picAuto);
	GUN = keep;
}

/* A real SF, nothing corrected: the fitted model is prediction's mode, and so
 * changes on the click's command, the one whose clock crosses the close note
 * (the click), where pmove commits the mode; semi before it, automatic from
 * it. Every command `msec` long, the picture drawn every frame. */
static void TestSFModel(int msec) {
	playerState_t rest = DirectRest(WP_G19, BG_ATTACHMENT_SWITCH, msec), pred, prev;
	int click = FakeReloadNoteTime(WP_G19, ASEQ_SELECT_AUTO, WNOTE_BOLT_CLOSED), i, flip = -1;
	CHECK(click > 0 && !(rest.slotFlags[SLOT_PRIMARY] & BG_GUN_AUTO));
	cmds[0].buttons = BUTTON_SELECTFIRE;
	prev = rest;
	for (i = 0; i < 200; i++) {
		int shown;
		pred = DirectFrame(&rest, i, msec);
		shown = CG_WeapPicture_Auto(CG_WeapPicture_State(&pred), &pred);
		CHECK(!clAt[i].detached && shown == !!(pred.slotFlags[SLOT_PRIMARY] & BG_GUN_AUTO));
		if (shown && flip < 0) {
			flip = i;
			CHECK(prev.weaponstate == WEAPON_BOLTING && prev.weaponAnimSeq == ASEQ_SELECT_AUTO && prev.weaponAnimTime < click);
			CHECK(pred.weaponstate != WEAPON_BOLTING || pred.weaponAnimTime >= click);
		}
		if (flip >= 0) CHECK(shown);
		if (GunAtRest(&pred) && flip >= 0) break;
		prev = pred;
	}
	CHECK(flip > 0 && i < 200);
}

/* The shot's READY command is still the shot (BG_ShotAwaitsAction): a correction
 * whose snapshot base lands exactly on it keeps the shot the picture began.
 * No network desync in this model moves a shot by a command (every action
 * after the READY command is longer than any base age it makes), so drive the
 * picture directly, as TestSwapOnlyCorrection does: frame 1 predicts the shot
 * a command late; frame 2's snapshot is the server's shot a command earlier,
 * its base exactly on that shot's READY command and newer than every command,
 * so prediction is that READY command while the picture's own run, a command
 * behind, is still in the shot. Prediction kept the shot: the picture follows
 * it, and does not detach. The timings are the command spacing and the gun's
 * own shot, found by running to the READY command. */
static void TestCorrectionOnTheReadyCommand(void) {
	playerState_t rest, sv, shot, before;
	pmove_t pm, model;
	script_t idle = Script(ACT_NONE, X);
	int i, k;
	Run(0, &idle, NONE);
	rest = svPs;
	CHECK(GunAtRest(&rest) && rest.ammo[GUN] > 1);
	memset(cmds, 0, sizeof(cmds));
	for (i = 0; i < 600; i++) { cmds[i].serverTime = rest.commandTime + CL_FRAME * (i + 1); cmds[i].weapon = BG_SLOT_COMMAND; }
	cmds[1].buttons = BUTTON_ATTACK;
	memset(&model, 0, sizeof(model)); FakeReloadModel(&model);
	CG_WeapPicture_Reset();
	/* frame 1: prediction fires on command 1 */
	numCmds = 2;
	CG_WeapPicture_BeginReplay(&rest);
	shot = rest;
	for (i = 0; i < numCmds; i++) {
		before = shot; memset(&pm, 0, sizeof(pm)); pm.ps = &shot; pm.cmd = cmds[i]; FakeReloadPmove(&pm);
		CG_WeapPicture_ReplayStep(&before, &shot, NULL);
	}
	CG_WeapPicture_Update(&shot, &model, 0, numCmds - 1, GetCmd);
	CG_WeapPicture_Update(&shot, &model, 0, numCmds - 1, GetCmd);
	CHECK(shot.weaponstate == WEAPON_FIRING && CG_WeapPicture_State(&shot) == &shot);
	/* the server fired on command 0: its run to that shot's READY command */
	sv = rest;
	for (k = 0; k < 600; k++) {
		memset(&pm, 0, sizeof(pm)); pm.ps = &sv; pm.cmd = cmds[k];
		if (k == 0) pm.cmd.buttons |= BUTTON_ATTACK;
		FakeReloadPmove(&pm);
		if (BG_ShotAwaitsAction(&sv)) break;
	}
	CHECK(k > 1 && k < 600 && sv.commandTime == cmds[k].serverTime);
	/* frame 2: that snapshot, with no command after it */
	numCmds = k + 1;
	CG_WeapPicture_BeginReplay(&sv);
	CG_WeapPicture_Update(&sv, &model, 0, numCmds - 1, GetCmd);
	CHECK(CG_WeapPicture_State(&sv) == &sv);
}

/* How often a use/reload tap released d ms before the gun is at rest gives a
 * fake reload, over every phase of the server's snapshots against the quick
 * action (the player cannot see that phase, so this is the success rate). */
static int allReal;	/* every run of the last SuccessRate reloaded on the server */
static int Gcd(int a, int b) { return b ? Gcd(b, a % b) : a; }
/* Over a server frame in `step` ms steps; on your own host, where everything
 * happens on a frame, over every frame of one cycle of the server's frames
 * against the client's. */
static int SuccessRate(int a, int r, int d, int hold, int step) {
	int ok = 0, n = 0, phase, span = 50;
	allReal = 1;
	if (rtts[r] == 0) { span = SV_FRAME / Gcd(SV_FRAME, CL_FRAME) * CL_FRAME; step = CL_FRAME; }
	else span = RemoteInterval();	/* every phase of an internet client's snapshots */
	for (phase = 0; phase < span; phase += step) {
		script_t s = Script(a, X);
		int at;
		startShift = phase;
		Run(rtts[r], &s, NONE); at = O.anchor;
		s.reloadAt = -d - hold; s.reloadLen = hold;
		Run(rtts[r], &s, at);
		CHECK(O.converged);
		ok += Fake(); n++;
		allReal &= O.svReload;
	}
	startShift = 0;
	return 100 * ok / n;
}
static void Phases(void) {
	const int ds[] = { -8, 0, 8, 16, 24, 32, 40, 48, 56, 64, 72, 80, 88 };
	int a, r, i, hold = 64;
	printf("fake reload success over snapshot phases: %dms X tap released d ms before the gun is at rest\n", hold);
	for (a = 0; a < ACT_NONE; a++) for (r = 0; r < 4; r++) {
		printf("  %-13s RTT %3d:", actName[a], rtts[r]);
		for (i = 0; i < (int)(sizeof(ds) / sizeof(ds[0])); i++)
			printf("  d%-2d %3d%%", ds[i], SuccessRate(a, r, ds[i], hold, 2));
		putchar('\n');
	}
}
/* MW2's window on your own host, from MW2's clock and MW2's host. The client
 * predicts from a snapshot one interval plus CL_TIME_BACKOFF behind, and the
 * host reads each snapshot a frame after its server sent it (hostHold), so a
 * tap let go within the backoff and that frame of the gun being up always
 * fakes; earlier, the chance falls across one snapshot interval, and past the
 * clock's whole lag it is gone. The player cannot see the snapshot phase, so
 * this is over all of them. With ping the base is older still, so the windows
 * only widen. */
static void Windows(void) {
	int a, d, rate, expect;
	/* The phase sweep is of snapshots against a packet every frame (your own
	 * host and LAN ignore cl_maxpackets); batched packets add a phase of their
	 * own that it does not cover. */
	if (maxPackets) return;
	for (a = 0; a < ACT_NONE; a++) {
		/* Online, X must be held across one of the server's snapshots to be
		 * seen at all: held longer than their interval, it always is, and
		 * the windows are wide. (A shorter tap is a gamble on the phase.) */
		CHECK(SuccessRate(a, 1, 40, RemoteInterval() + 2 * CL_FRAME, 5) == 100);
		CHECK(SuccessRate(a, 2, 72, RemoteInterval() + 2 * CL_FRAME, 5) == 100);
		for (d = 0; d <= CL_TIME_BACKOFF + hostHold - CL_FRAME; d += CL_FRAME) CHECK(SuccessRate(a, 0, d, 64, 5) == 100);
		/* the fall, where an interval spans more than a couple of commands */
		if (snapInterval > 2 * CL_FRAME) {
			d = CL_TIME_BACKOFF + hostHold + snapInterval / 2;
			rate = SuccessRate(a, 0, d, 64, 5);
			expect = 100 * (CL_TIME_BACKOFF + hostHold + snapInterval - d) / snapInterval;
			CHECK(rate >= expect - 20 && rate <= expect + 20);
		}
		for (d = CL_TIME_BACKOFF + hostHold + snapInterval + 2 * CL_FRAME; d <= CL_TIME_BACKOFF + hostHold + 2 * snapInterval; d += snapInterval / 2)
			CHECK(SuccessRate(a, 0, d, 64, 5) == 0);
		/* let go after it is up: a real reload */
		CHECK(SuccessRate(a, 0, -CL_FRAME, 64, 5) == 0 && allReal);
	}
}

/* MW2's CL_AdjustTimeDelta (0x5a1ad0), branch by branch, on the engine's own
 * CL_DriftTimeDelta. */
static void TestDriftTimeDelta(void) {
	const int newest = 20000, prev = newest - 50, realtime = 9000;
	int interval = newest - prev, target = newest - realtime - interval - CL_TIME_BACKOFF;
	int reset = newest - realtime - CL_TIME_BACKOFF, odd;
	qboolean ex;
	/* behind the target: the whole gap counts */
	ex = qtrue; CHECK(CL_DriftTimeDelta(target + CL_TIME_RESET + 1, newest, prev, realtime, &ex) == reset && ex);
	ex = qtrue; CHECK(CL_DriftTimeDelta(target + CL_TIME_RESET, newest, prev, realtime, &ex) == target + CL_TIME_RESET / 2 && ex);
	ex = qtrue; CHECK(CL_DriftTimeDelta(target + CL_TIME_FAST + 1, newest, prev, realtime, &ex) == target + (CL_TIME_FAST + 1) / 2 && ex);
	ex = qfalse; CHECK(CL_DriftTimeDelta(target + CL_TIME_FAST, newest, prev, realtime, &ex) == target + CL_TIME_FAST - 1 && !ex);
	/* ahead of it: one interval of lead is free */
	ex = qtrue; CHECK(CL_DriftTimeDelta(target - interval - CL_TIME_RESET - 1, newest, prev, realtime, &ex) == reset && ex);
	odd = target - interval - CL_TIME_RESET;
	ex = qtrue; CHECK(CL_DriftTimeDelta(odd, newest, prev, realtime, &ex) == (odd + target) >> 1 && ex);
	odd = target - interval - CL_TIME_FAST - 1;
	ex = qfalse; CHECK(CL_DriftTimeDelta(odd, newest, prev, realtime, &ex) == (odd + target) >> 1);
	ex = qfalse; CHECK(CL_DriftTimeDelta(target - interval - CL_TIME_FAST, newest, prev, realtime, &ex) == target - interval - CL_TIME_FAST + 1);
	ex = qfalse; CHECK(CL_DriftTimeDelta(target - interval, newest, prev, realtime, &ex) == target - interval + 1);
	/* ... unless the interval is not sane (over the reset, or negative) */
	{
		int prevs[2], i;
		prevs[0] = newest - CL_TIME_RESET - 1; prevs[1] = newest + interval;
		for (i = 0; i < 2; i++) {
			int t = newest - realtime - (newest - prevs[i]) - CL_TIME_BACKOFF;
			ex = qfalse; CHECK(CL_DriftTimeDelta(t - CL_TIME_FAST - 1, newest, prevs[i], realtime, &ex) == (t - CL_TIME_FAST - 1 + t) >> 1);
			ex = qfalse; CHECK(CL_DriftTimeDelta(t - CL_TIME_FAST, newest, prevs[i], realtime, &ex) == t - CL_TIME_FAST + 1);
		}
	}
	/* slow: back after an extrapolation, whichever side, clearing it ... */
	ex = qtrue; CHECK(CL_DriftTimeDelta(target - 1, newest, prev, realtime, &ex) == target - 1 - CL_EXTRAP_BACK && !ex);
	ex = qtrue; CHECK(CL_DriftTimeDelta(target + 1, newest, prev, realtime, &ex) == target + 1 - CL_EXTRAP_BACK && !ex);
	/* ... else one toward the target, or none on it */
	ex = qfalse; CHECK(CL_DriftTimeDelta(target + 1, newest, prev, realtime, &ex) == target);
	ex = qfalse; CHECK(CL_DriftTimeDelta(target - 1, newest, prev, realtime, &ex) == target);
	ex = qfalse; CHECK(CL_DriftTimeDelta(target, newest, prev, realtime, &ex) == target && !ex);
	/* no slow drift without the flag (timescaled): reset and fast still run */
	CHECK(CL_DriftTimeDelta(target + 1, newest, prev, realtime, NULL) == target + 1);
	CHECK(CL_DriftTimeDelta(target + CL_TIME_RESET + 1, newest, prev, realtime, NULL) == reset);
	CHECK(CL_DriftTimeDelta(target + CL_TIME_FAST + 1, newest, prev, realtime, NULL) == target + (CL_TIME_FAST + 1) / 2);
	/* the reset is the gap the caller puts the clock on the newest snapshot for */
	CHECK(CL_TimeDeltaGap(target + CL_TIME_RESET + 1, newest, prev, realtime) > CL_TIME_RESET);
	CHECK(CL_TimeDeltaGap(target - interval - CL_TIME_RESET, newest, prev, realtime) <= CL_TIME_RESET);
}

/* The model of CL_SetCGameTime: a frame at newest - CL_EXTRAP_GUARD counts as
 * extrapolated (MW2 0x5031ed), one a millisecond earlier does not. */
static void TestExtrapolationGuard(void) {
	const int newest = 20000, realtime = 9000;
	int early;
	for (early = 0; early < 2; early++) {
		clActive = 1; clNewSnap = 0; clExtrap = qfalse; clOldServerTime = 0;
		clSnapTime = newest; clDelta = newest - CL_EXTRAP_GUARD - early - realtime;
		SetCGameTime(realtime);
		CHECK(clExtrap == !early && clServerTime == newest - CL_EXTRAP_GUARD - early);
	}
}

/* MW2's clock at rest: from one snapshot interval plus the backoff behind the
 * newest snapshot to the backoff behind it, and the snapshot prediction starts
 * from as old. Snapshots every frame do not take the floor away. */
static void TestClockBase(void) {
	int i, keep = SV_FRAME;
	for (i = 0; i < 2; i++) {
		script_t s = Script(ACT_NONE, X);
		SV_FRAME = i ? SV_FRAME_FAST : keep;
		Run(0, &s, NONE);
		printf("  clock at sv_fps %d: %d..%dms behind the newest snapshot, predicting from %d..%dms back\n",
			1000 / SV_FRAME, clk.leadMin, clk.leadMax, clk.ageMin, clk.ageMax);
		CHECK(clk.intervalMin == SV_FRAME && clk.intervalMax == SV_FRAME);
		CHECK(clk.leadMin >= CL_TIME_BACKOFF && clk.leadMax <= CL_TIME_BACKOFF + clk.intervalMax + CL_FRAME);
		/* plus a command's way to the server, a frame (your own host sends
		 * every frame, whatever cl_maxpackets says), and the frame the host
		 * holds its snapshot for */
		CHECK(clk.ageMin >= CL_TIME_BACKOFF + hostHold && clk.ageMax <= CL_TIME_BACKOFF + clk.intervalMax + 2 * CL_FRAME + hostHold);
		if (!i) snapInterval = clk.intervalMax;	/* the shipped rate, for the windows */
	}
	SV_FRAME = keep;
}


/* ---- MW2's burstload: the fake reload a burst makes -------------------------
 *
 * Nothing names it; no gun has a case of its own. While a burst is pending
 * MW2's PM_Weapon runs none of its checks (iw4x 0x44C444-0x44C4B3), and the
 * reload check is the only place its Pmove reads or clears the use/reload bit
 * (0x5786E3-0x5786F6). So an X pressed inside a burst is cleared, on the
 * server, only by the use code after the first command X is up on; the
 * client's copy, brought by a snapshot taken while X was down, rides the rest
 * of the burst through the replay and is taken on the command after the last
 * shot leaves, out of the shot (PM_BeginWeaponReload takes FIRING, 0x575E92).
 * X let go before the last shot's command: the server never reloads and the
 * client plays a reload as the burst finishes. X still down on it: a real
 * reload on that same command, on both sides. +reload is the weapon's own
 * button, read by the same check as a level (0x5786CD): never a fake.
 *
 * The gun here is the M16 rifle, a 3-Round Burst in its weapon.json; every
 * length is read from the game (the fire type's limit, the shot's own
 * commands, the reload's length), and every press is counted from the command
 * the burst's last shot left on at that snapshot phase, found by running the
 * phase once with the trigger alone (the client's clock drifts a millisecond
 * a snapshot, so the shots move by a command with the phase).
 *
 * FAKERELOAD_BURSTLOAD=1 prints the windows at 8, 16 and 33ms commands instead
 * of checking (FAKERELOAD_MAXPACKETS and FAKERELOAD_ONLINEGAME apply);
 * FAKERELOAD_BURSTLOAD=check runs these checks alone. */
static int BurstShots(void) {	/* the fire type's limit: the shots of one pull */
	int n = 1;
	while (!BG_ShotLimitReached(BG_WeaponFireType(GUN), n)) n++;
	return n;
}
static void SetFrame(int ms) { CL_FRAME = ms; hostHold = ms; }	/* your own host holds its snapshot a frame */
static int TrigIdx(void) { int i; for (i = 0; i < numCmds; i++) if (cmds[i].buttons & BUTTON_ATTACK) return i; return NONE; }
static int CmdIdx(int serverTime) { int i; for (i = 0; i < numCmds; i++) if (cmds[i].serverTime == serverTime) return i; return NONE; }
static int Lcm(int a, int b) { return a / Gcd(a, b) * b; }
/* The frame the trigger goes down on, `shift` into the snapshots' cycle. */
static int BurstAt(int r, int shift) {
	int wait = Settle(rtts[r]);
	startShift = shift;
	return ((wait > 1500 ? wait : 1500) + shift + CL_FRAME - 1) / CL_FRAME * CL_FRAME;
}
/* One run: the trigger down on the frame at `at` for fireCmds commands; the
 * reload button down on commands press..release-1, counted from the
 * trigger's (never, when release <= press); aim held from command adsCmd. */
static void BurstRun(int r, int at, int button, int press, int release, int fireCmds, int adsCmd) {
	script_t s = Script(ACT_NONE, button);
	s.fireAt = 0; s.fireLen = fireCmds * CL_FRAME;
	if (release > press) { s.reloadAt = press * CL_FRAME; s.reloadLen = (release - press) * CL_FRAME; }
	if (adsCmd != NONE) s.adsAt = adsCmd * CL_FRAME;
	Run(rtts[r], &s, at);
}
/* The snapshot phases a burst is tried over: every frame of one cycle of the
 * snapshots against the client's frames (a quarter of them where a cycle has
 * a hundred, online at 33ms). */
static int BurstSpan(int r) { return Lcm(SnapInterval(rtts[r]), CL_FRAME); }
static int BurstStep(int r) { int n = BurstSpan(r) / CL_FRAME; return n > 50 ? CL_FRAME * (n / 25) : CL_FRAME; }
/* The burst alone at this phase: the pull's shots and no more on the server,
 * the first on the trigger's own command; no reload on either side; the
 * picture never leaves prediction. Returns the command the last shot left on,
 * counted from the trigger's. */
#define BURST_PHASES 128
static int lastShotAt[BURST_PHASES], lastShotKnown[BURST_PHASES];
static int LastShot(int r, int shift) {
	int k = shift / CL_FRAME, t;
	CHECK(k < BURST_PHASES);
	if (!lastShotKnown[k]) {
		int n = BurstShots();
		BurstRun(r, BurstAt(r, shift), X, 0, 0, 1, NONE);
		t = TrigIdx();
		CHECK(n >= 2 && n <= 4 && O.svShots == n && CmdIdx(O.svRoundCmd[0]) == t);
		CHECK(!O.svReload && !O.predReload && !O.detachedMs && O.converged);
		CHECK(O.svMinAmmo == startAmmo - n && svPs.ammo[GUN] == startAmmo - n);
		lastShotAt[k] = CmdIdx(O.svRoundCmd[n - 1]) - t; lastShotKnown[k] = 1;
		CHECK(lastShotAt[k] >= n - 1);
	}
	return lastShotAt[k];
}
static void ForgetBursts(void) { memset(lastShotKnown, 0, sizeof(lastShotKnown)); }
/* A reload predicted that the server never began ... */
static int Appears(void) { return O.predReload && !O.svReload; }
/* ... and drawn for most of its length: the picture kept it. */
static int Sticks(void) { return Appears() && O.reloadPicMs >= BG_WeaponReloadTime(GUN) / 2; }
typedef struct {
	int n, appears, sticks, real, nothing;
	int stickShift;				/* a phase at which it stuck (NONE: none) */
	int shownMin;				/* the least a reload that stuck was drawn for */
	char outcome[BURST_PHASES];	/* each phase's: R real, F a fake that stuck, f one that did not, '.' nothing */
} burstRate_t;
static int Pct(int k, int n) { return 100 * k / n; }
/* What every run obeys, whatever was pressed when (the trigger on command 0;
 * the reload button on commands press..release-1; L the last shot's command):
 *  - the server reloads if and only if the button is down on the first
 *    command its reload check is run again: for X, whose bit the use code
 *    sets after a command, the last shot's own (L); for +reload, read as a
 *    level by the check itself, the one after (L + 1); and that reload begins
 *    on the command after the last shot's, on both sides;
 *  - a reload the server never began begins, in prediction, on that same
 *    command, the bit having ridden the burst (never with +reload);
 *  - with no reload of its own the server fired the pull's shots and no more
 *    and lost those rounds and no others;
 *  - both sides agree at the end, and prediction never aims while reloading. */
static void BurstRules(int button, int press, int release, int L) {
	int n = BurstShots(), t = TrigIdx(), U = cmds[t + L + 1].serverTime;
	qboolean down = release > press && press <= (button == X ? L : L + 1) && release > (button == X ? L : L + 1);
	CHECK(O.converged && !O.predAdsWhileReloading);
	CHECK(O.svShots >= n && CmdIdx(O.svRoundCmd[n - 1]) == t + L);	/* the burst was never held back or cut */
	CHECK(O.svReload == down);
	if (O.svReload) CHECK(O.svReloadCmd == U && O.predReload && O.predReloadCmd == U);
	else CHECK(O.svShots == n && O.svMinAmmo == startAmmo - n && svPs.ammo[GUN] == startAmmo - n);
	if (Appears()) CHECK(button == X && O.predReloadCmd == U);
	if (button == R) CHECK(O.predReload == O.svReload && !O.detachedMs);
}
/* Over every phase: the reload button down from command `press` after the
 * trigger's (mode 0) or for `press` commands (mode 1), first up `up` commands
 * after the last shot's (negative: before it); the trigger down for fireCmds
 * commands. */
static burstRate_t BurstRate(int r, int button, int mode, int press, int up, int fireCmds) {
	burstRate_t q;
	int shift, span = BurstSpan(r), step = BurstStep(r);
	memset(&q, 0, sizeof(q)); q.stickShift = NONE; q.shownMin = 1 << 30;
	for (shift = 0; shift < span; shift += step) {
		int L = LastShot(r, shift), at = BurstAt(r, shift), release = L + up, first = mode ? release - press : press;
		BurstRun(r, at, button, first, release, fireCmds, NONE);
		BurstRules(button, first, release, L);
		q.outcome[q.n++] = O.svReload ? 'R' : Sticks() ? 'F' : Appears() ? 'f' : '.';
		q.real += O.svReload; q.appears += Appears(); q.sticks += Sticks();
		q.nothing += !O.svReload && !O.predReload;
		if (Sticks()) { q.stickShift = shift; if (O.reloadPicMs < q.shownMin) q.shownMin = O.reloadPicMs; }
	}
	startShift = 0;
	return q;
}

/* The burstload at one command length: on your own host, then with ping. */
static void BurstloadsAt(int frame) {
	int r, j, c, n = BurstShots(), reload = BG_WeaponReloadTime(WP_M16);
	burstRate_t q, held, sure;

	SetFrame(frame);
	runAfter = reload + 1500;

	/* ---- your own host ---- */
	ForgetBursts();
	c = LastShot(0, 0) / (n - 1);	/* the commands a shot takes at this phase */
	/* X after the trigger, let go just before the last shot: the reload plays
	 * as the burst finishes, at every phase, and the server reloads nothing
	 * (BurstRules: it begins on the command after the last shot's, and the
	 * server fires its three and keeps its rounds). Sure for a release within
	 * the clock's backoff and the host's held frame of that command, as the
	 * fake reload after a knife is. */
	q = sure = BurstRate(0, X, 0, 1, 0, 1);
	CHECK(sure.appears == sure.n && !sure.real);
	for (j = 1; j * CL_FRAME <= CL_TIME_BACKOFF + hostHold - CL_FRAME; j++) {
		q = BurstRate(0, X, 0, 1, -j, 1);
		CHECK(q.appears == q.n);
	}
	/* earlier, it falls with the snapshot phase, and never rises again ... */
	for (; j <= c * (n - 1) - 2; j++) {
		burstRate_t before = q;
		q = BurstRate(0, X, 0, 1, -j, 1);
		CHECK(q.appears <= before.appears && q.sticks <= before.sticks && !q.real);
		/* ... to nothing at all, on either side, once the release is the
		 * clock's whole lag before it: a tap wholly inside the burst and up
		 * early is lost (the burst is long enough to show that at 8ms) */
		if (j * CL_FRAME >= CL_TIME_BACKOFF + hostHold + snapInterval + 2 * CL_FRAME) CHECK(q.nothing == q.n);
	}
	if (frame == 8) CHECK(q.nothing == q.n);	/* the last one tried: X down on the command after the trigger's alone */
	/* X with the trigger, on its command: the shot goes first (the use code
	 * runs after the command's Pmove), and from there it is the same. */
	q = BurstRate(0, X, 0, 0, 0, 1);
	CHECK(q.appears == q.n && !memcmp(q.outcome, sure.outcome, q.n));
	/* The trigger held throughout changes nothing: the lock and the pending
	 * pull are no part of the reload's read. */
	held = BurstRate(0, X, 0, 1, 0, 3000 / CL_FRAME);
	CHECK(!memcmp(held.outcome, sure.outcome, sure.n));
	/* X still down on the last shot's command is a real reload on the command
	 * after it, out of the shot, on both sides (BurstRules), and so is X held
	 * on: the reload as the burst ends. */
	q = BurstRate(0, X, 0, 1, 1, 1); CHECK(q.real == q.n);
	q = BurstRate(0, X, 0, 1, 2 * c, 1); CHECK(q.real == q.n);
	/* X before the trigger, the magazine not full: the reload, not the burst. */
	{
		int L = LastShot(0, 0);
		BurstRun(0, BurstAt(0, 0), X, -2, L, 1, NONE);
		CHECK(O.svReload && !O.svShots && O.predReload && O.converged);
		startShift = 0;
	}
	/* +reload is the weapon's own button, read by the same check as a level:
	 * down on the command after the last shot's it is a real reload there, on
	 * both sides at once; let go by then it is nothing; never a fake, never a
	 * picture of its own (BurstRules). */
	q = BurstRate(0, R, 0, 1, 2, 1); CHECK(q.real == q.n);
	q = BurstRate(0, R, 0, 1, 1, 1); CHECK(q.nothing == q.n);
	q = BurstRate(0, R, 0, 1, 0, 1); CHECK(q.nothing == q.n);
	q = BurstRate(0, R, 0, 1, -1, 1); CHECK(q.nothing == q.n);
	/* Whether the reload you were shown then plays out is the picture's
	 * rule, and here MW2's viewmodel's: a correction that finds prediction
	 * still in the last shot takes the picture back to it (MW2 restarts its
	 * fire animation over the reload's, WeaponRunXModelAnims 0x59B5E0), one
	 * that finds the gun READY in its cooldown leaves the reload playing. So
	 * the snapshot that brought the bit must stay the base until the last
	 * shot's time has run out: on your own host, where snapshots are closer
	 * together than a shot is long at 8ms, some of the time, never none. */
	CHECK(sure.sticks > 0 && sure.stickShift != NONE);
	if (frame == 8) CHECK(sure.sticks < sure.n && c * CL_FRAME > snapInterval);
	/* one that sticks is drawn from the frame it began to its end */
	CHECK(sure.shownMin >= reload - 2 * CL_FRAME);
	/* ... and you can aim through it: no gate is loosened (prediction, once
	 * corrected, is not reloading, and never aimed while it was) */
	{
		int L = LastShot(0, sure.stickShift), at = BurstAt(0, sure.stickShift);
		BurstRun(0, at, X, 1, L, 1, L + 2 * c);
		BurstRules(X, 1, L, L);
		CHECK(Sticks() && O.adsUnderReloadMs > reload / 2);
		startShift = 0;
	}
	printf("  burstload, %2dms commands, your own host: X let go on the last shot's command plays the reload at %d%% of phases, and it plays out at %d%%\n",
		CL_FRAME, Pct(sure.appears, sure.n), Pct(sure.sticks, sure.n));

	/* ---- with ping ---- */
	for (r = 1; r <= 2; r++) {
		int L, at, span;
		ForgetBursts();
		/* X down from the command after the trigger's to the last shot's:
		 * down across one of the server's snapshots (they come every 100ms,
		 * and the burst is two shot times long), it always appears, and the
		 * base that brought it is old enough to outlast the last shot: it
		 * always plays out. Where the commands make that press a hair
		 * shorter than a snapshot interval (33ms), nearly always. */
		q = BurstRate(r, X, 0, 1, 0, 1);
		span = (LastShot(r, 0) - 1) * CL_FRAME;
		if (span >= RemoteInterval()) CHECK(q.sticks == q.n);
		else CHECK(q.sticks * 10 >= q.n * 9 && q.sticks == q.appears);
		CHECK(q.shownMin >= reload - RemoteInterval() - rtts[r] - 4 * CL_FRAME);
		printf("  burstload, %2dms commands, RTT %3d: X from the command after the trigger's to the last shot's plays out at %d%% of phases",
			CL_FRAME, rtts[r], Pct(q.sticks, q.n));
		/* a tap one shot long is seen only where a snapshot falls in it */
		q = BurstRate(r, X, 1, c, 0, 1);
		CHECK(q.sticks > 0 && q.sticks < q.n);
		printf(", a %dms tap at %d%%\n", c * CL_FRAME, Pct(q.sticks, q.n));
		/* held past the last shot: the real reload as the burst ends */
		q = BurstRate(r, X, 0, 1, 1, 1); CHECK(q.real == q.n);
		/* +reload never fakes, with ping either */
		q = BurstRate(r, R, 0, 1, 2, 1); CHECK(q.real == q.n);
		q = BurstRate(r, R, 0, 1, 1, 1); CHECK(q.nothing == q.n);

		/* Through one that plays out (the first phase's does): */
		L = LastShot(r, 0); at = BurstAt(r, 0);
		runAfter = 2 * reload + 2500;
		/* ... you can aim. No gate is loosened: prediction, once corrected,
		 * is not reloading, and never aimed while it was. */
		BurstRun(r, at, X, 1, L, 1, L + 2 * c);
		BurstRules(X, 1, L, L);
		CHECK(Sticks() && O.adsUnderReloadMs > reload / 2);
		/* ... a pull of the trigger fires a real burst, which takes the picture ... */
		{
			script_t s = Script(ACT_NONE, X);
			s.fireAt = 0; s.fireLen = CL_FRAME; s.reloadAt = CL_FRAME; s.reloadLen = (L - 1) * CL_FRAME;
			s.fire2At = reload / 2; s.fire2Len = CL_FRAME;
			Run(rtts[r], &s, at);
			CHECK(Appears() && O.svShots == 2 * n && O.detachedMs > 0 && !O.detachedWhileFiring && O.converged);
			CHECK(svPs.ammo[GUN] == startAmmo - 2 * n);
			/* ... and X is a real reload. */
			s.fire2At = NONE; s.fire2Len = 0; s.reload2At = reload / 2; s.reload2Len = RemoteInterval();
			Run(rtts[r], &s, at);
			CHECK(O.svReload && O.detachedMs > 0 && O.svReloadCmd - O.predReloadCmd >= reload / 4 && O.converged);
			CHECK(O.svShots == n && svPs.ammo[GUN] == BG_WeaponMagSize(GUN));
		}
		runAfter = reload + 1500;
		startShift = 0;
	}
}
static void Burstloads(void) {
	int keepFrame = CL_FRAME, keepHold = hostHold, keepAfter = runAfter, keepGun = GUN;
	if (maxPackets || SV_FRAME != 50) return;	/* the shipped rates, a packet a frame */
	GUN = WP_M16;
	CHECK(BG_WeaponFireLength(GUN) == 0 && BurstShots() == 3);
	BurstloadsAt(8);
	BurstloadsAt(16);
	BurstloadsAt(33);
	CL_FRAME = keepFrame; hostHold = keepHold; runAfter = keepAfter; GUN = keepGun;
	startShift = 0;
}

static void BurstloadTable(void) {
	static const int frames[] = { 8, 16, 33 };
	int f, r, j;
	for (f = 0; f < 3; f++) {
		SetFrame(frames[f]);
		printf("burstload, %dms commands (%s): X down from the command after the trigger's, first up j commands before the last shot's\n",
			CL_FRAME, maxPackets ? "cl_maxpackets batching online" : "a packet a frame");
		for (r = 0; r < 4; r++) {
			int L, c;
			ForgetBursts();
			L = LastShot(r, 0); c = L / (BurstShots() - 1);
			printf("  RTT %3d%s, %d phases:\n    j        ", rtts[r], r ? "" : " (your own host)", BurstSpan(r) / BurstStep(r));
			for (j = -1; j <= L - 2; j++) printf(" %4d", j);
			printf("\n    appears  ");
			for (j = -1; j <= L - 2; j++) {
				burstRate_t q = BurstRate(r, X, 0, 1, -j, 1);
				if (q.real) printf(" %4s", q.real == q.n ? "real" : "r/f"); else printf(" %4d", Pct(q.appears, q.n));
				fflush(stdout);
			}
			printf("\n    sticks   ");
			for (j = -1; j <= L - 2; j++) {
				burstRate_t q = BurstRate(r, X, 0, 1, -j, 1);
				if (q.real) printf(" %4s", q.real == q.n ? "real" : "r/f"); else printf(" %4d", Pct(q.sticks, q.n));
				fflush(stdout);
			}
			printf("\n    X with the trigger, held: tapped %d%% sticks, a %d-command tap up on the last shot's command %d%%, +reload down on the command after it: %d%% real\n",
				Pct(BurstRate(r, X, 0, 0, 0, 600).sticks, BurstRate(r, X, 0, 0, 0, 600).n), c,
				Pct(BurstRate(r, X, 1, c, 0, 1).sticks, BurstRate(r, X, 1, c, 0, 1).n),
				Pct(BurstRate(r, R, 0, 1, 2, 1).real, BurstRate(r, R, 0, 1, 2, 1).n));
		}
	}
}

/* ---- MW2's skree: the NAC that X takes away ---------------------------------
 *
 * The owner's name for it. Nothing names it; no gun has a case of its own.
 * During a bolt, a pump or the SF (the G19's select-fire switch, worked as a
 * bolt), X pressed at least a frame before the Y whose first command lands on
 * the close note's command: Y reaches the commands a frame after its press, so
 * X's command is two or more before Y's first. X is a reload only the server
 * hears. Its use code sets the bit after X's command (MW2's
 * Player_UpdateActivate, 0x4D78F0, called at 0x4939A1), and the next command
 * takes it out of the action (step 4e; MW2's PM_BeginWeaponReload takes
 * RECHAMBERING). So on Y's command no close note lands, and the change check
 * stamps a whole holster: a plain swap, the pump or bolt still owed (the SF
 * lost, its mode as it was), the reload lost, the magazine as it was. The
 * client, never told of the bit, predicts the close note and the NAC and draws
 * the next gun from Y's command until a snapshot taken after the server ran
 * X's command is its base; then prediction is the old gun going down, and the
 * picture follows at once (nothing detaches). X so early that this snapshot is
 * the base by Y's command draws no next gun, only a plain holster, with the
 * reload start before it once the snapshot is the base on the frame Y is
 * pressed on. X with Y (its command the one before Y's first) or after it is
 * a real NAC on both sides: the change check runs before the reload check
 * (MW2 0x44C4D7, 0x44C4DE), and the bit then finds a gun going down or coming
 * up, which takes no reload (the next gun has rounds to load: its magazine is
 * not full). A G19 with a full magazine has nothing to reload: every X is a
 * real SF NAC.
 *
 * Counted as the burstload is: every command from the action's own (the
 * trigger's, the selector's for the SF) at that snapshot phase, Y first seen
 * on its close note's command C, found by running the phase once with the
 * action alone. How the old gun's picture comes back is MW2's (the owner's
 * choice): its drop cut in from its first frame, at the whole drop's rate
 * (SkreeCut).
 *
 * FAKERELOAD_SKREE=check runs these checks alone. */
static const struct { int weapon, attachment, full; const char *name; } skreeGuns[] = {
	{ WP_M40A3, 0, 0, "M300 bolt" },
	{ WP_SHOTGUN, 0, 0, "SPAS pump" },
	{ WP_G19, BG_ATTACHMENT_SWITCH, 0, "G19 SF" },
	{ WP_G19, BG_ATTACHMENT_SWITCH, 1, "G19 SF, full magazine" }
};
#define SKREE_GUNS ((int)(sizeof(skreeGuns) / sizeof(skreeGuns[0])))
/* The action's own command: the trigger's, the selector's for the SF. */
static int ActionIdx(void) {
	int i;
	for (i = 0; i < numCmds; i++) if (cmds[i].buttons & (BUTTON_ATTACK | BUTTON_SELECTFIRE)) return i;
	return NONE;
}
/* One run: the action on the frame at `at`; Y first seen on command y,
 * pressed on the frame before (NONE: no Y); X down on commands x..x+xLen-1
 * (NONE: no X); every command counted from the action's. */
static void SkreeRun(int r, int at, int y, int x, int xLen) {
	script_t s = Script(ACT_NONE, X);
	if (gunAttachment) { s.selectAt = 0; s.selectLen = CL_FRAME; }
	else { s.fireAt = 0; s.fireLen = CL_FRAME; }
	if (y != NONE) s.swapAt = (y - 1) * CL_FRAME;
	if (x != NONE) { s.reloadAt = x * CL_FRAME; s.reloadLen = xLen * CL_FRAME; }
	Run(rtts[r], &s, at);
}
/* The action alone at this phase, as LastShot is for the burst: S, the first
 * command it is under way (the gun BOLTING), and C, the command its close
 * note crosses (the pump or bolt paid, the SF's mode committed), both counted
 * from the action's command; and how old prediction's base got. Nothing
 * reloads or detaches, and the action ends closed. */
static int skreeS[BURST_PHASES], skreeC[BURST_PHASES], skreeAge[BURST_PHASES], skreeKnown[BURST_PHASES];
static int CloseNote(int r, int shift, int *start, int *ageMax) {
	int k = shift / CL_FRAME;
	CHECK(k < BURST_PHASES);
	if (!skreeKnown[k]) {
		int a, i, open = NONE;
		SkreeRun(r, BurstAt(r, shift), NONE, NONE, 0);
		a = ActionIdx();
		CHECK(a != NONE && O.converged && !O.svReload && !O.predReload && !O.detachedMs);
		CHECK(svPs.weapon == GUN && svPs.weaponstate == WEAPON_READY && ActionClosed(&svPs));
		skreeS[k] = skreeC[k] = NONE;
		for (i = a; i < numCmds && skreeC[k] == NONE; i++) {
			if (!svAt[i].ran) continue;
			if (skreeS[k] == NONE && svAt[i].state == WEAPON_BOLTING) skreeS[k] = i - a;
			if (open == NONE && !svAt[i].closed) open = i;
			else if (open != NONE && svAt[i].closed) skreeC[k] = i - a;
		}
		CHECK(skreeS[k] != NONE && skreeC[k] != NONE && skreeS[k] < skreeC[k]);
		skreeAge[k] = clk.ageMax;
		skreeKnown[k] = 1;
	}
	*start = skreeS[k]; *ageMax = skreeAge[k];
	return skreeC[k];
}
static void ForgetSkrees(void) { memset(skreeKnown, 0, sizeof(skreeKnown)); }
/* Y alone at this phase, first seen on the close note's command: the server
 * command by command, which is what the client draws until it knows of X. */
static struct { int ran, weapon, state, serverTime; } yAlone[MAXQ];
typedef struct { int at, a, S, C, ageMax; } skreePhase_t;
static skreePhase_t SkreePhase(int r, int shift) {
	skreePhase_t p;
	int i;
	p.C = CloseNote(r, shift, &p.S, &p.ageMax);
	p.at = BurstAt(r, shift);
	SkreeRun(r, p.at, p.C, NONE, 0);
	p.a = ActionIdx();
	for (i = 0; i < numCmds; i++) {
		yAlone[i].ran = svAt[i].ran; yAlone[i].weapon = svAt[i].weapon; yAlone[i].state = svAt[i].state;
		yAlone[i].serverTime = cmds[i].serverTime;
	}
	return p;
}
typedef struct { int nac, flash, shownMs, reloadShown, cutIn; } skree_t;
/* The old gun coming back after the next gun was drawn, from frame k on: MW2
 * draws it (owner's choice, 1b). On the frame prediction takes the next gun
 * back, the old gun's drop clip is at its first frame, the whole picture, with
 * no blend, though the server's holster is already under way; from there it
 * runs at the rate that stretches it over the gun's whole drop time, as if the
 * drop began on that frame, until prediction ends the drop, before the clip
 * does, and the next gun's draw takes the picture. */
static void SkreeCut(int k) {
	int i, drop = BG_WeaponDropTime(GUN);
	float len = clAt[k].dropLength;
	CHECK(len > 0 && clAt[k].predTime < drop);
	CHECK(clAt[k].moveDrop && clAt[k].moveTime == 0 && clAt[k].moveWeight == 1);
	for (i = k + 1; i < numCmds && clAt[i].picWeapon == GUN; i++) {
		CHECK(clAt[i].picState == WEAPON_DROPPING && clAt[i].moveDrop && clAt[i].moveWeight == 1);
		CHECK(fabs(clAt[i].moveTime - (float)(i - k) * CL_FRAME * len / drop) < .01f);
	}
	CHECK(i < numCmds && clAt[i].picWeapon == OTHER_GUN && clAt[i].picState == WEAPON_RAISING);
	CHECK(clAt[i].moveDraw && clAt[i - 1].moveTime < len);
}
/* The old gun going down with no next gun drawn first (prediction knew of X
 * by Y's command, or showed the reload): it was on screen, so the drop flows
 * from its pose, faded in from the gun at rest as any drop is. */
static void SkreeFlows(int y) {
	int i;
	for (i = y; i < numCmds && !(clAt[i].picWeapon == GUN && clAt[i].picState == WEAPON_DROPPING); i++)
		CHECK(clAt[i].picWeapon == GUN);
	CHECK(i < numCmds && clAt[i].moveDrop && clAt[i].moveWeight > 0 && clAt[i].moveWeight < 1);
}
/* What every run with Y first seen on the close note's command obeys (y =
 * a + C, Y's first command; x, X's one command, or NONE):
 *  - Y is a swap: the next gun is in hand at the end, both sides agree, and
 *    the picture never leaves prediction;
 *  - the pump or bolt is still owed (the SF lost, its mode as it was: the
 *    owner's rule) and the gun's magazine is as the action left it;
 *  - the server: a NAC, the next gun in hand on Y's command, unless X's
 *    command is two or more before Y's and there is a round to load. Then it
 *    took the reload out of the action on the command after X's, and on Y's
 *    the change check put the gun down whole: the next gun once the gun's
 *    whole drop time has run, and nothing filled;
 *  - the client: on every frame whose prediction base the server took after
 *    X's command, it draws what the server did on that frame's command; on
 *    every frame before, what the server did with Y alone (it cannot know of
 *    X). So in a NAC it is never corrected; in the server's whole holster it
 *    draws the next gun on Y's command exactly when its base had not yet run
 *    X's command, and then, on the first frame whose base has, the old gun
 *    going down. */
static skree_t SkreeRules(const skreePhase_t *p, int x) {
	skree_t q;
	int i, k, y = p->a + p->C, xTime = x == NONE ? 1 << 30 : cmds[x].serverTime;
	bg_weaponInstance_t g;
	memset(&q, 0, sizeof(q));
	CHECK(ActionIdx() == p->a && O.converged && !O.detachedMs && svPs.weapon == OTHER_GUN);
	BG_GetSlot(&svPs, SLOT_PRIMARY, &g);
	CHECK(!ActionClosed(&svPs) && O.svShots == (gunAttachment ? 0 : 1) && g.ammo == startAmmo - O.svShots);
	CHECK(svAt[y].ran && svAt[y - 1].ran);
	for (i = p->a; i < numCmds; i++) {
		CHECK(cmds[i].serverTime == yAlone[i].serverTime);
		if (!svAt[i].ran || !yAlone[i].ran) continue;
		if (clAt[i].baseTime >= xTime) CHECK(clAt[i].picWeapon == svAt[i].weapon && clAt[i].picState == svAt[i].state);
		else CHECK(clAt[i].picWeapon == yAlone[i].weapon && clAt[i].picState == yAlone[i].state);
	}
	CHECK(yAlone[y].weapon == OTHER_GUN);	/* Y alone is the NAC */
	q.nac = svAt[y].weapon == OTHER_GUN;
	if (x == NONE || x >= y - 1 || fullMag) {
		CHECK(q.nac && !O.svReload && !O.predReload);
		return q;
	}
	/* the reload out of the action, then Y's whole holster */
	CHECK(!q.nac && x >= p->a + p->S && svAt[x].state == WEAPON_BOLTING);
	CHECK(svAt[x + 1].weapon == GUN && svAt[x + 1].state == WEAPON_RELOADING && O.svReload);
	CHECK(svAt[y - 1].state == WEAPON_RELOADING && svAt[y].weapon == GUN && svAt[y].state == WEAPON_DROPPING);
	for (i = y; i < numCmds && svAt[i].weapon == GUN; i++) CHECK(svAt[i].state == WEAPON_DROPPING);
	/* the next gun once the gun's whole drop time has run, within a command */
	CHECK((i - y + 1) * CL_FRAME >= BG_WeaponDropTime(GUN) && (i - y - 1) * CL_FRAME < BG_WeaponDropTime(GUN));
	q.flash = clAt[y].picWeapon == OTHER_GUN;
	if (q.flash) {
		for (k = y; clAt[k].picWeapon == OTHER_GUN; k++) ;
		CHECK(clAt[k].picWeapon == GUN && clAt[k].picState == WEAPON_DROPPING);
		CHECK(clAt[k].baseTime >= xTime && clAt[k - 1].baseTime < xTime);
		q.shownMs = (k - y) * CL_FRAME;
		/* prediction learned of the reload only once Y's command was made */
		CHECK(!O.predReload);
		SkreeCut(k);
		q.cutIn = BG_WeaponDropTime(GUN) - clAt[k].predTime;	/* how far into it the server's holster was */
	} else {
		q.reloadShown = clAt[y - 1].baseTime >= xTime;
		CHECK(q.reloadShown == O.predReload);
		SkreeFlows(y);
	}
	return q;
}

/* X a frame before Y (X's command two before Y's first): the server's whole
 * holster at every phase; the client's next gun on Y's command, drawn until
 * its base has run X's command: at least a frame, at least the round trip less
 * those two commands, no longer than the base was ever old less a command,
 * and no longer than MW2's clock lets the base lag (TestClockBase): its
 * backoff, a snapshot interval, and the round trip, or on your own host the
 * frame the host holds its snapshot. Returns how many phases drew it, and the
 * shortest and longest it was drawn. */
static int TestSkreeXAFrameBeforeY(int r, int *shownMin, int *shownMax, int *phases, int *cutMin, int *cutMax) {
	int shift, n = 0, flashes = 0, span = BurstSpan(r), step = BurstStep(r);
	*shownMin = *cutMin = 1 << 30; *shownMax = *cutMax = -1;
	for (shift = 0; shift < span; shift += step) {
		skreePhase_t p = SkreePhase(r, shift);
		int y = p.a + p.C;
		skree_t q;
		SkreeRun(r, p.at, p.C, p.C - 2, 1);
		q = SkreeRules(&p, y - 2);
		n++;
		CHECK(!q.nac);
		if (!q.flash) continue;
		flashes++;
		CHECK(q.shownMs >= CL_FRAME && q.shownMs >= rtts[r] - 2 * CL_FRAME);
		CHECK(q.shownMs + 2 * CL_FRAME <= p.ageMax + CL_FRAME);
		CHECK(q.shownMs <= CL_TIME_BACKOFF + SnapInterval(rtts[r]) + (rtts[r] ? rtts[r] : hostHold));
		if (q.shownMs < *shownMin) *shownMin = q.shownMs;
		if (q.shownMs > *shownMax) *shownMax = q.shownMs;
		if (q.cutIn < *cutMin) *cutMin = q.cutIn;
		if (q.cutIn > *cutMax) *cutMax = q.cutIn;
	}
	startShift = 0;
	*phases = n;
	return flashes;
}
/* Y alone, X with Y (its command the one before Y's first), and X one and two
 * frames after Y: a real NAC on both sides, at every phase. The next gun has
 * rounds to load (otherPartial), so X during its raise is refused by the
 * gun's state, not by a full magazine. */
static void TestSkreeXWithOrAfterY(int r) {
	int shift, dx, span = BurstSpan(r), step = BurstStep(r);
	for (shift = 0; shift < span; shift += step) {
		skreePhase_t p = SkreePhase(r, shift);
		CHECK(SkreeRules(&p, NONE).nac);
		for (dx = -1; dx <= 1; dx++) {
			SkreeRun(r, p.at, p.C, p.C + dx, 1);
			CHECK(SkreeRules(&p, p.a + p.C + dx).nac);
		}
	}
	startShift = 0;
}
/* The commands before Y's first that X must be for its snapshot to be the
 * base by the frame before Y's: more than the base is ever old, and that
 * frame. */
static int SkreeFar(const skreePhase_t *p) { return (p->ageMax + CL_FRAME - 1) / CL_FRAME + 2; }
/* How many commands after the one it starts on the gun's reload first does
 * something (pays the owed pump or bolt, as MW2's reload delayed action does,
 * or fills a round), at this phase: X on the action's first command, no Y. An
 * X so early that this lands by Y's command is a reload Y cuts short (or, on
 * Y's command, a NAC of its own), not the skree. */
static int ReloadEffect(int r, const skreePhase_t *p) {
	int i, start = NONE;
	SkreeRun(r, p->at, NONE, p->S, 1);
	CHECK(ActionIdx() == p->a && O.svReload && O.converged);
	for (i = p->a + p->S; i < numCmds; i++) {
		if (!svAt[i].ran) continue;
		if (start == NONE) { if (svAt[i].state == WEAPON_RELOADING) start = i; continue; }
		if (svAt[i].closed != svAt[start].closed || svAt[i].ammo != svAt[start].ammo) return i - start;
	}
	CHECK(!"a reload that neither pays the action nor fills a round");
	return 0;
}
/* X long before Y. At each phase, the earlier X is, the sooner the client
 * knows: once X is early enough that the next gun is not drawn, it is not
 * drawn for any earlier X. And X more than the base is ever old before the
 * frame before Y's draws the reload start, then a plain holster, at every
 * phase. With `sweep` every command from two before Y's to that one is tried;
 * else that one alone. Only where that X is inside the action and the reload
 * it starts has done nothing yet by Y's command (ReloadEffect). Returns how
 * many phases were tried and the earliest X tried, and with `sweep` the
 * first X that drew no next gun at the luckiest and the unluckiest phase,
 * all in ms before Y's press (the frame before Y's first command). */
static int TestSkreeXLongBeforeY(int r, int sweep, int *farMs, int *clearMin, int *clearMax) {
	int shift, n = 0, span = BurstSpan(r), step = BurstStep(r);
	*farMs = 0; *clearMin = 1 << 30; *clearMax = -1;
	for (shift = 0; shift < span; shift += step) {
		skreePhase_t p = SkreePhase(r, shift);
		int k, far = SkreeFar(&p), drawn = 1;
		if (p.C - far < p.S || ReloadEffect(r, &p) < far) continue;
		for (k = sweep ? 2 : far; k <= far; k++) {
			skree_t q;
			SkreeRun(r, p.at, p.C, p.C - k, 1);
			q = SkreeRules(&p, p.a + p.C - k);
			CHECK(!q.nac && (!q.flash || drawn));
			if (sweep && drawn && !q.flash) {
				if ((k - 1) * CL_FRAME < *clearMin) *clearMin = (k - 1) * CL_FRAME;
				if ((k - 1) * CL_FRAME > *clearMax) *clearMax = (k - 1) * CL_FRAME;
			}
			drawn = q.flash;
			if (k == far) CHECK(!q.flash && q.reloadShown);
		}
		if ((far - 1) * CL_FRAME > *farMs) *farMs = (far - 1) * CL_FRAME;
		n++;
	}
	startShift = 0;
	return n;
}
/* The G19 with a full magazine: X anywhere in the SF, before Y, with it or
 * after it, is a real SF NAC on both sides: there is nothing to reload. */
static void TestSkreeFullMagazineSF(int r) {
	int shift, dx, span = BurstSpan(r), step = BurstStep(r);
	CHECK(fullMag && gunAttachment == BG_ATTACHMENT_SWITCH);
	for (shift = 0; shift < span; shift += step) {
		skreePhase_t p = SkreePhase(r, shift);
		CHECK(SkreeRules(&p, NONE).nac);
		for (dx = -SkreeFar(&p); dx <= 1; dx++) {
			if (p.C + dx < p.S) continue;
			SkreeRun(r, p.at, p.C, p.C + dx, 1);
			CHECK(SkreeRules(&p, p.a + p.C + dx).nac && startAmmo == BG_WeaponMagSize(GUN));
		}
	}
	startShift = 0;
}

/* The skree at one command length, each gun: on your own host, then with
 * 100ms of ping, where the next gun is drawn longer. */
static void SkreesAt(int frame) {
	int g;
	SetFrame(frame);
	for (g = 0; g < SKREE_GUNS; g++) {
		int r, ownMin = 0, ownMax = 0;
		GUN = skreeGuns[g].weapon; gunAttachment = skreeGuns[g].attachment; fullMag = skreeGuns[g].full;
		for (r = 0; r <= 2; r += 2) {
			int flashes, phases, shownMin, shownMax, far = 0, farPhases, clearMin, clearMax, cutMin, cutMax;
			ForgetSkrees();
			if (fullMag) {
				TestSkreeFullMagazineSF(r);
				printf("  skree, %-21s %2dms commands, %s: X anywhere, before Y or after it: a real SF NAC\n",
					skreeGuns[g].name, CL_FRAME, r ? "RTT 100" : "own host");
				continue;
			}
			flashes = TestSkreeXAFrameBeforeY(r, &shownMin, &shownMax, &phases, &cutMin, &cutMax);
			TestSkreeXWithOrAfterY(r);
			farPhases = TestSkreeXLongBeforeY(r, !r, &far, &clearMin, &clearMax);
			/* X a frame before Y draws the next gun at every phase online
			 * and at 8 and 16ms on your own host; at 33ms there, those two
			 * commands are sometimes longer than the base is old, and the
			 * client knows of X by Y's command (SkreeRules) */
			CHECK(flashes > 0);
			if (r || CL_FRAME <= 16) CHECK(flashes == phases);
			/* the long X fits in every action on your own host, and online
			 * in the bolt, the longest */
			if (!r || GUN == WP_M40A3) CHECK(farPhases == phases);
			if (!r) { ownMin = shownMin; ownMax = shownMax; }
			else CHECK(shownMin > ownMin && shownMax > ownMax);	/* longer online */
			printf("  skree, %-21s %2dms commands, %s: X a frame before Y draws the next gun at %3d%% of phases for %3d..%3dms,"
				" then the old gun's drop from its first frame (the server's %3d..%3dms into it)",
				skreeGuns[g].name, CL_FRAME, r ? "RTT 100" : "own host", Pct(flashes, phases), shownMin, shownMax, cutMin, cutMax);
			if (!r) printf("; none for X from %d..%dms before Y, by phase", clearMin, clearMax);
			if (farPhases) printf("; X %dms before, the reload, then a plain holster%s\n", far,
				farPhases < phases ? " (at the phases where that is inside the action)" : "");
			else printf("; no X that long before is inside the action and its reload's start\n");
		}
	}
	gunAttachment = fullMag = 0;
}
static void Skrees(void) {
	int keepFrame = CL_FRAME, keepHold = hostHold, keepAfter = runAfter, keepGun = GUN, g;
	if (maxPackets || SV_FRAME != 50) return;	/* the shipped rates, a packet a frame */
	/* a shot and its action, then a whole reload pass, and the client's
	   correction after it */
	for (runAfter = 0, g = 0; g < SKREE_GUNS; g++) {
		int t = BG_WeaponFireLength(skreeGuns[g].weapon) + BG_WeaponReloadTime(skreeGuns[g].weapon) + 2500;
		if (t > runAfter) runAfter = t;
	}
	otherPartial = 1;
	SkreesAt(8);
	SkreesAt(16);
	SkreesAt(33);
	otherPartial = 0;
	CL_FRAME = keepFrame; hostHold = keepHold; runAfter = keepAfter; GUN = keepGun;
	startShift = 0;
}

/* The owner's M NAC and C NAC, end to end. MW2 asks for a reload before its
 * hand step works the pump or bolt (PM_Weapon 44c4de, 44c571), so X down on
 * the command before the close note's (C) begins a reload on C that pays the
 * action there and takes its delay as its own: the reload's first round comes
 * the action's delay early (576850), and a Y first seen on that round's
 * command (D) is an instant swap, the action paid and the round lost. The
 * client never has X's bit (only the server's use step sets it): until its
 * prediction's base has run C it predicts the plain close on C and the gun
 * READY at the action's end (E), so the trigger pressed on the first command
 * it fires on (F: E, or E+1 where the close note and the end are one command,
 * MW2's CheckForRechamber returning 1 there, 575b51-575b6b) fires a shot only
 * the client sees (the owner's M NAC); without it, the same swap with no shot
 * (his C NAC). +reload on C is the same on the server, and predicted exactly.
 * Every snapshot crosses the real playerstate codec here, so prediction's base
 * carries the reload's taken delay (PWF_RELOAD_TOOK_DELAY) as a real client's
 * does. Nothing in the game names any of it.
 *
 * At every snapshot phase, on your own host and with 100ms of ping, at 8, 16
 * and 33ms commands, the SPAS and the M300, each command counted from the
 * action's and found by running the phase:
 *  - the server, whatever the trigger: the reload on C, taking the delay; D on
 *    the command its clock reaches the first round less the action's delay
 *    (the tables, BG_ReloadTime); Y on D the next gun on D, the action paid,
 *    nothing loaded; one shot fired in all;
 *  - the client: every frame whose base has run X's command predicts what
 *    the server did (the use bit, or after C the reload's taken delay, came
 *    with the base), and no frame before it predicts a reload; without the
 *    trigger no shot is predicted, with it on F the shot the server never
 *    fires, exactly where the base had not run X's command by F;
 *  - the picture: the next gun not before D, and once drawn never left; it
 *    never draws a reload prediction never had (Run1), and the run ends on
 *    prediction, converged;
 *  - +reload on C, the trigger on F: the same server, and a prediction that
 *    never differs from it, never detached; X with Y on C: the plain NAC on
 *    both sides, the action owed and nothing reloaded.
 * What the picture draws frame by frame (the fake shot, the reload's start,
 * the gun going down, the next gun) is counted and printed.
 *
 * FAKERELOAD_MNAC=check runs these checks alone. */
static const struct { int weapon; const char *name; } mnacGuns[] = {
	{ WP_SHOTGUN, "SPAS pump" },
	{ WP_M40A3, "M300 bolt" }
};
/* The shot on the frame at `at`; `button` down on command x alone (NONE: none);
 * Y first seen on command y (NONE: none); the trigger again on command rt
 * (NONE: none); every command counted from the shot's. */
static void MNacRun(int r, int at, int button, int x, int y, int rt) {
	script_t s = Script(ACT_NONE, button);
	s.fireAt = 0; s.fireLen = CL_FRAME;
	if (x != NONE) { s.reloadAt = x * CL_FRAME; s.reloadLen = CL_FRAME; }
	if (y != NONE) s.swapAt = (y - 1) * CL_FRAME;
	if (rt != NONE) { s.fire2At = rt * CL_FRAME; s.fire2Len = CL_FRAME; }
	Run(rtts[r], &s, at);
}
typedef struct { int at, a, S, C, E, F, D; } mnacPhase_t;
/* The reload's first round less the action's delay (or 1 where that is not
 * less), never under 1, on the reload clock (BG_ReloadTime): MW2's 576850,
 * which subtracts rechamberBoltTime as the weapon file has it (the table
 * carries a 0 as a 1ms bolt). */
static int MNacDelay(void) {
	int open = FakeReloadNoteTime(GUN, ASEQ_FIRE, WNOTE_BOLT_OPEN), close = FakeReloadNoteTime(GUN, ASEQ_FIRE, WNOTE_BOLT_CLOSED);
	int first = BG_WeaponReloadSegLength(GUN, RSEQ_START) > 0 ? RSEQ_START : RSEQ_LOOP;
	int round = FakeReloadNoteTime(GUN, first, WNOTE_MAG_IN), bolt = close - open, t;
	CHECK(open > 0 && close > open && round > 0);
	if (bolt == 1) bolt = 0;
	t = round - (bolt < round ? bolt : 1);
	return BG_ReloadTime(&svPs, t > 1 ? t : 1);
}
/* The phase's landmarks, from the shot alone (S, C, E: the action's first
 * command, its close note's, its end's; F the first a pressed trigger fires
 * on) and from X down on C-1 alone (D). */
static mnacPhase_t MNacPhase(int r, int shift) {
	mnacPhase_t p;
	int i, c, wait;
	p.at = BurstAt(r, shift);
	MNacRun(r, p.at, X, NONE, NONE, NONE);
	p.a = ActionIdx();
	CHECK(p.a != NONE && O.converged && !O.svReload && !O.predReload && !O.detachedMs && O.svShots == 1);
	p.S = p.C = p.E = p.D = NONE;
	for (i = p.a; i < numCmds && p.E == NONE; i++) {
		if (!svAt[i].ran) continue;
		if (p.S == NONE && svAt[i].state == WEAPON_BOLTING) p.S = i - p.a;
		if (p.S != NONE && p.C == NONE && svAt[i].closed) p.C = i - p.a;
		if (p.S != NONE && svAt[i].state == WEAPON_READY) p.E = i - p.a;
	}
	CHECK(p.S != NONE && p.C != NONE && p.E != NONE && p.S < p.C && p.C <= p.E);
	/* a trigger pressed on the action's last command fires on it, unless its
	 * close note crossed on it too: then on the next */
	p.F = p.E + (p.C == p.E);
	MNacRun(r, p.at, X, NONE, NONE, p.F);
	CHECK(ActionIdx() == p.a && O.svShots == 2 && O.svRoundCmd[1] == cmds[p.a + p.F].serverTime);
	if (p.F > p.E) {
		MNacRun(r, p.at, X, NONE, NONE, p.E);
		CHECK(ActionIdx() == p.a && O.svShots == 1);
	}
	MNacRun(r, p.at, X, p.C - 1, NONE, NONE);
	CHECK(ActionIdx() == p.a && O.svReload && O.converged && O.svShots == 1);
	c = p.a + p.C;
	CHECK(svAt[c - 1].state == WEAPON_BOLTING && !svAt[c - 1].closed);
	CHECK(svAt[c].state == WEAPON_RELOADING && svAt[c].took && svAt[c].closed && svAt[c].ammo == startAmmo - 1);
	for (i = c + 1; i < numCmds && svAt[i].ran && svAt[i].ammo == svAt[c].ammo; i++)
		CHECK(svAt[i].state == WEAPON_RELOADING);
	CHECK(i < numCmds && svAt[i].ran && svAt[i].ammo > svAt[c].ammo);
	p.D = i - p.a;
	/* on the command the reload's clock reaches the round less the delay */
	wait = MNacDelay();
	CHECK(cmds[p.a + p.D].serverTime - cmds[c].serverTime >= wait);
	CHECK(cmds[p.a + p.D - 1].serverTime - cmds[c].serverTime < wait);
	return p;
}
typedef struct { int fakeShot, firePicMs, reloadPic, dropPic, nextLate; } mnac_t;
/* What every run of X down on C-1 (or +reload on C) and Y first seen on D obeys. */
static mnac_t MNacRules(const mnacPhase_t *p, int exact) {
	mnac_t q;
	int i, c = p->a + p->C, d = p->a + p->D, next = NONE, xTime = cmds[c - 1].serverTime;
	bg_weaponInstance_t g;
	memset(&q, 0, sizeof(q));
	/* the server */
	CHECK(ActionIdx() == p->a && O.svShots == 1 && O.converged && svPs.weapon == OTHER_GUN);
	CHECK(svAt[c].state == WEAPON_RELOADING && svAt[c].took && svAt[c].closed);
	CHECK(svAt[d - 1].weapon == GUN && svAt[d - 1].state == WEAPON_RELOADING);
	CHECK(svAt[d].weapon == OTHER_GUN && svAt[d].state == WEAPON_RAISING);
	BG_GetSlot(&svPs, SLOT_PRIMARY, &g);
	CHECK(ActionClosed(&svPs) && g.ammo == startAmmo - 1);
	/* the client */
	for (i = p->a; i < numCmds; i++) {
		if (!svAt[i].ran) continue;
		if (clAt[i].baseTime >= xTime || exact) {
			CHECK(clAt[i].predWeapon == svAt[i].weapon && clAt[i].predState == svAt[i].state);
		} else {
			CHECK(clAt[i].predState != WEAPON_RELOADING);
		}
		if (i > p->a + p->S && clAt[i].predWeapon == GUN && clAt[i].predState == WEAPON_FIRING) q.fakeShot = 1;
		if (i > p->a + p->S && clAt[i].picWeapon == GUN && clAt[i].picState == WEAPON_FIRING) q.firePicMs += CL_FRAME;
		if (clAt[i].picWeapon == GUN && clAt[i].picState == WEAPON_RELOADING) q.reloadPic = 1;
		if (next == NONE && clAt[i].picWeapon == GUN && clAt[i].picState == WEAPON_DROPPING) q.dropPic = 1;
		if (next == NONE && clAt[i].picWeapon == OTHER_GUN) next = i;
		if (next != NONE) CHECK(clAt[i].picWeapon == OTHER_GUN);
	}
	CHECK(next != NONE && next >= d);
	q.nextLate = (next - d) * CL_FRAME;
	if (exact) CHECK(!O.detachedMs && !q.fakeShot);
	return q;
}
static void MNacsAt(int frame) {
	int g, r;
	SetFrame(frame);
	for (g = 0; g < (int)ARRAY_LEN(mnacGuns); g++) for (r = 0; r <= 2; r += 2) {
		int shift, span = BurstSpan(r), step = BurstStep(r), n = 0, fakes = 0, reloads = 0, drops = 0;
		int lateMin = 1 << 30, lateMax = -1, fireMin = 1 << 30, fireMax = -1, dMin = 1 << 30, dMax = -1, eMin = 1 << 30, eMax = -1;
		int fMin = 1 << 30, fMax = -1;
		GUN = mnacGuns[g].weapon;
		for (shift = 0; shift < span; shift += step) {
			mnacPhase_t p = MNacPhase(r, shift);
			mnac_t q;
			n++;
			if (p.D - p.C < dMin) dMin = p.D - p.C;
			if (p.D - p.C > dMax) dMax = p.D - p.C;
			if (p.E - p.C < eMin) eMin = p.E - p.C;
			if (p.E - p.C > eMax) eMax = p.E - p.C;
			if (p.F - p.C < fMin) fMin = p.F - p.C;
			if (p.F - p.C > fMax) fMax = p.F - p.C;
			/* the C NAC: no trigger */
			MNacRun(r, p.at, X, p.C - 1, p.D, NONE);
			q = MNacRules(&p, 0);
			CHECK(!q.fakeShot && !q.firePicMs);
			if (q.reloadPic) reloads++;
			if (q.dropPic) drops++;
			if (q.nextLate < lateMin) lateMin = q.nextLate;
			if (q.nextLate > lateMax) lateMax = q.nextLate;
			/* the M NAC: the trigger on F */
			MNacRun(r, p.at, X, p.C - 1, p.D, p.F);
			q = MNacRules(&p, 0);
			/* a shot only the client fires: predicted wherever the base had not run X's command by F */
			if (q.fakeShot) {
				fakes++;
				CHECK(q.firePicMs > 0);
				if (q.firePicMs < fireMin) fireMin = q.firePicMs;
				if (q.firePicMs > fireMax) fireMax = q.firePicMs;
			}
			CHECK(q.fakeShot == (clAt[p.a + p.F].baseTime < cmds[p.a + p.C - 1].serverTime));
			/* +reload on C, the trigger on F: the same server, predicted exactly */
			MNacRun(r, p.at, R, p.C, p.D, p.F);
			MNacRules(&p, 1);
			/* X with Y on C: the plain NAC, on both sides */
			MNacRun(r, p.at, X, p.C - 1, p.C, NONE);
			CHECK(svAt[p.a + p.C].weapon == OTHER_GUN && svAt[p.a + p.C].state == WEAPON_RAISING);
			CHECK(!ActionClosed(&svPs) && !O.svReload && !O.predReload && !O.detachedMs && O.converged);
		}
		startShift = 0;
		printf("  M NAC, %-9s %2dms commands, %s: D C+%d..%d, E C+%d..%d, F C+%d..%d; the server's instant swap, the action paid,"
			" at every phase; the trigger on F: a shot only the client fires at %3d%% of phases",
			mnacGuns[g].name, CL_FRAME, r ? "RTT 100" : "own host", dMin, dMax, eMin, eMax, fMin, fMax, Pct(fakes, n));
		if (fakes) printf(" (its fire clip drawn %d..%dms)", fireMin, fireMax);
		printf("; without it none; the reload's start drawn at %d%%, the gun going down at %d%%, the next gun %d..%dms after D\n",
			Pct(reloads, n), Pct(drops, n), lateMin, lateMax);
		if (GUN == WP_SHOTGUN) CHECK(fakes > 0);	/* MW2's 18ms tail: on your own host too */
	}
}
static void MNacs(void) {
	int keepFrame = CL_FRAME, keepHold = hostHold, keepAfter = runAfter, keepGun = GUN, g;
	if (maxPackets || SV_FRAME != 50) return;	/* the shipped rates, a packet a frame */
	for (runAfter = 0, g = 0; g < (int)ARRAY_LEN(mnacGuns); g++) {
		int t = BG_WeaponFireLength(mnacGuns[g].weapon) + BG_WeaponReloadTime(mnacGuns[g].weapon) + 2500;
		if (t > runAfter) runAfter = t;
	}
	codecSnapshots = 1;
	MNacsAt(8);
	MNacsAt(16);
	MNacsAt(33);
	codecSnapshots = 0;
	CL_FRAME = keepFrame; hostHold = keepHold; runAfter = keepAfter; GUN = keepGun;
	startShift = 0;
}

int main(void) {
	FakeReloadPictureInit();
	if (getenv("FAKERELOAD_SVFPS")) SV_FRAME = 1000 / atoi(getenv("FAKERELOAD_SVFPS"));
	if (getenv("FAKERELOAD_MAXPACKETS")) maxPackets = atoi(getenv("FAKERELOAD_MAXPACKETS"));
	/* The print modes only: another frame rate (com_maxfps), sv_onlineGame
	 * 0, and ioquake3's own host, which read its snapshots without the held
	 * frame. */
	if (getenv("FAKERELOAD_BULLETS") || getenv("FAKERELOAD_PHASES") || getenv("FAKERELOAD_PROBE") || getenv("FAKERELOAD_CLOCK")) {
		if (getenv("FAKERELOAD_CLFRAME")) CL_FRAME = atoi(getenv("FAKERELOAD_CLFRAME"));
		if (getenv("FAKERELOAD_ONLINEGAME")) onlineGame = atoi(getenv("FAKERELOAD_ONLINEGAME"));
	}
	hostHold = getenv("FAKERELOAD_HOSTHOLD") && (getenv("FAKERELOAD_BULLETS") || getenv("FAKERELOAD_PHASES") ||
		getenv("FAKERELOAD_PROBE") || getenv("FAKERELOAD_CLOCK")) ? atoi(getenv("FAKERELOAD_HOSTHOLD")) : CL_FRAME;
	if (getenv("FAKERELOAD_CLOCK")) { script_t sc = Script(ACT_NONE, X); Run(0, &sc, NONE); return 0; }
	if (getenv("FAKERELOAD_BULLETS")) { FakeBulletTable(); return 0; }
	if (getenv("FAKERELOAD_BURSTLOAD")) {
		if (!strcmp(getenv("FAKERELOAD_BURSTLOAD"), "check")) {	/* its checks alone */
			TestClockBase(); Burstloads();
			printf("PASS: %d burstload checks\n", checks);
			return 0;
		}
		if (getenv("FAKERELOAD_ONLINEGAME")) onlineGame = atoi(getenv("FAKERELOAD_ONLINEGAME"));
		GUN = WP_M16; runAfter = BG_WeaponReloadTime(GUN) + 1500; BurstloadTable(); return 0;
	}
	if (getenv("FAKERELOAD_SKREE") && !strcmp(getenv("FAKERELOAD_SKREE"), "check")) {	/* its checks alone */
		TestClockBase(); Skrees();
		printf("PASS: %d skree checks\n", checks);
		return 0;
	}
	if (getenv("FAKERELOAD_HELD") && !strcmp(getenv("FAKERELOAD_HELD"), "check")) {	/* its checks alone */
		static const int lengths[] = { 8, 16, 33 };
		int l;
		for (l = 0; l < 3; l++) {
			TestWithheldPressKeepsHeld(BUTTON_LETHAL, lengths[l]); TestWithheldPressKeepsHeld(BUTTON_TACTICAL, lengths[l]);
			TestWithheldPressKeepsHeld(BUTTON_ATTACK, lengths[l]); TestWithheldPressKeepsHeld(BUTTON_MELEE, lengths[l]);
			TestWithheldPressKeepsHeld(BUTTON_WEAPON_SWAP, lengths[l]);
			TestWithheldShotKeepsSprintBlocked(WP_SHOTGUN, lengths[l]); TestWithheldShotKeepsSprintBlocked(WP_M40A3, lengths[l]);
			TestOffhandHandsBack(WP_SHOTGUN, lengths[l]); TestOffhandHandsBack(WP_M40A3, lengths[l]);
		}
		HeldThroughWithheld();
		printf("PASS: %d withheld press checks\n", checks);
		return 0;
	}
	if (getenv("FAKERELOAD_MNAC") && !strcmp(getenv("FAKERELOAD_MNAC"), "check")) {	/* its checks alone */
		TestClockBase(); MNacs();
		printf("PASS: %d M NAC checks\n", checks);
		return 0;
	}
	MeasureAnchors();
	if (getenv("FAKERELOAD_PROBE")) { Probe(); return 0; }
	if (getenv("FAKERELOAD_PHASES")) { Phases(); return 0; }
	if (getenv("FAKERELOAD_TRACE")) {
		int a, r, t, d; script_t sc;
		sscanf(getenv("FAKERELOAD_TRACE"), "%d %d %d %d", &a, &r, &t, &d);
		if (getenv("FAKERELOAD_GUN") && !strcmp(getenv("FAKERELOAD_GUN"), "m300")) { GUN = WP_M40A3; MeasureAnchors(); }
		sc = Script(a, X); sc.reloadAt = t; sc.reloadLen = 48; sc.adsAt = t; sc.knifeAt = t + 48 + d; sc.knifeLen = TAP;
		Run(rtts[r], &sc, anchorAt[a][r]);
		return 0;
	}
#ifdef FAKERELOAD_ENGINE
	CHECK(FakeReloadEngineLoopback(CL_FRAME));
#endif
	TestDriftTimeDelta();
	TestExtrapolationGuard();
	TestClockBase();
	TestSwapOnlyCorrection();
	TestPictureHandsBack();
	TestPictureFinishesTheAction();
	TestCorrectionOnTheReadyCommand();
	{
		static const int lengths[] = { 8, 16, 33 };
		int l, keep = GUN;
		for (l = 0; l < 3; l++) {
			TestSFOutOfAShot(lengths[l]); TestSFModel(lengths[l]);
			TestCorrectionCut(WP_SHOTGUN, 0, lengths[l]); TestCorrectionCut(WP_M40A3, 0, lengths[l]);
			TestCorrectionCut(WP_SHOTGUN, 1, lengths[l]);
			TestCorrectionCutAfterQuick(BUTTON_MELEE, WP_KNIFE, lengths[l]);
			TestCorrectionCutAfterQuick(BUTTON_LETHAL, WP_FRAG, lengths[l]);
			TestDropsFlow(WP_SHOTGUN, lengths[l]); TestDropsFlow(WP_M40A3, lengths[l]);
			TestWithheldPressKeepsHeld(BUTTON_LETHAL, lengths[l]); TestWithheldPressKeepsHeld(BUTTON_TACTICAL, lengths[l]);
			TestWithheldPressKeepsHeld(BUTTON_ATTACK, lengths[l]); TestWithheldPressKeepsHeld(BUTTON_MELEE, lengths[l]);
			TestWithheldPressKeepsHeld(BUTTON_WEAPON_SWAP, lengths[l]);
			TestWithheldShotKeepsSprintBlocked(WP_SHOTGUN, lengths[l]); TestWithheldShotKeepsSprintBlocked(WP_M40A3, lengths[l]);
			TestOffhandHandsBack(WP_SHOTGUN, lengths[l]); TestOffhandHandsBack(WP_M40A3, lengths[l]);
		}
		GUN = keep;
	}
	Windows();
	FakeReloads(); FakeBullets(); FakeBulletWindows();
	GUN = WP_M40A3; MeasureAnchors();
	TestPictureFinishesTheAction();
	TestCorrectionOnTheReadyCommand();
	Windows();
	FakeReloads(); FakeBullets(); FakeBulletWindows(); WildScopes();
	Lunges();
	HeldThroughWithheld();
	Burstloads();
	Skrees();
	MNacs();
#ifdef FAKERELOAD_ENGINE
	printf("  %d runs on your own host also run through the real Com_Frame and loopback, identically\n", engineRuns);
#endif
	printf("PASS: %d fake reload, fake bullet, burstload, skree, M NAC, wild scope and withheld press checks\n", checks);
	return 0;
}
