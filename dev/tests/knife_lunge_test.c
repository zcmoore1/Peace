/* MW2's knife lunge (its melee charge) through the real Pmove.
 *
 * The client's auto melee puts a yaw and a distance into the command that
 * presses the knife; Pmove takes them as the knife starts (PM_SetMeleeCharge,
 * iw4x.exe 0x470ED0), starts the lunge on the next Pmove step
 * (PM_MeleeChargeStart, 0x572740) and moves the player with it in place of
 * the walk and the air move (PM_MeleeChargeMove, 0x572850) until its time,
 * the knife's delay, runs out on the hit's own command. The command's move is
 * forced full forward meanwhile (PmoveSingle 0x5743FC-0x574409). A charge
 * further than player_meleeRange takes the charge's times (MeleeInit
 * 0x5774E0: meleeChargeDelay 100, meleeChargeTime 1159), a nearer one the
 * plain knife's (79, 800) and still lunges.
 *
 * Every position and velocity is checked against MW2's arithmetic as its
 * disassembly does it, written out here apart from the code (the x87 at 53
 * bits: doubles where MW2 keeps a value on its stack, floats where it stores
 * one; the engine's snap rounds the velocity to nearest after every Pmove
 * step), and every count of commands is ceil(time / msec) from the press,
 * every time and distance read from the constants (BG_MELEE_*), at 8, 16 and
 * 33ms commands, a 132ms command (two Pmove steps) and pmove_fixed, and the
 * whole lunge at every command length from 1 to 66ms. Built on
 * the stance suite's brush world (stance_test.c): floors, walls, a ledge, a
 * ladder, steep ground, another player's body; the codec is the real one. */
#define main StanceTests
#include "stance_test.c"
#undef main
#include "../../code/qcommon/qcommon.h"

cvar_t *cl_shownet;

/* ---------------------------------------------- MW2's arithmetic, apart */

/* the lunge as MW2 keeps it: the player's origin and velocity, and its three
 * playerstate fields (ps+0x41C..0x424; the flag is the distance) */
typedef struct { float o[3], v[3]; int dist, time; float yaw; } lunge_t;

/* MW2's pml.frametime: the ms times the float 0.001 widened, stored as a
 * float (PmoveSingle 0x5746F3-0x5746FD) */
static float MW2Frametime(int msec) { return (float)( (double)msec * (double)0.001f ); }
/* the yaw as MW2's server reads it: 16 bits times 360/65536 (0x49235F-0x49237D) */
static float MW2Yaw(int yaw16) { return (float)( (double)( yaw16 & 0xffff ) * 0.0054931640625 ); }
/* MeleeInit's and PM_MeleeChargeStart's choice: (float)dist > player_meleeRange */
static int MW2Delay(int dist) {
	return (float)dist > (float)BG_MELEE_RANGE ? BG_MELEE_CHARGE_DELAY : BG_MELEE_DELAY;
}
static int MW2Time(int dist) {
	return (float)dist > (float)BG_MELEE_RANGE ? BG_MELEE_CHARGE_TIME : BG_MELEE_TIME;
}

/* PM_MeleeChargeStart (0x572740) */
static void ModelStart(lunge_t *l) {
	float T, speed, angle;
	if (!l->dist) { l->yaw = 0; l->time = 0; return; }		/* 0x572750-0x57276A */
	if (l->time) return;						/* 0x572779 */
	T = (float)( (double)MW2Delay(l->dist) * (double)0.001f );	/* 0x5727B7-0x5727CB */
	if (T <= 0) { l->dist = 0; l->yaw = 0; return; }		/* 0x5727CF-0x5727E9 */
	speed = (float)( 2.0 * ( (double)(float)l->dist / (double)T ) );	/* 0x5727F2-0x5727FC */
	/* YawVectors (0x426010): times the double at 0x6E6360, stored; fsincos, stored */
	angle = (float)( (double)l->yaw * 0.01745329238474369 );
	l->v[0] = (float)cos(angle) * speed;				/* 0x57280E-0x572826 */
	l->v[1] = (float)sin(angle) * speed;
	l->time = (int)( (double)T * 1000.0 );				/* 0x572829-0x572838 */
}
/* Vec3NormalizeTo (0x402570): the squares summed at 53 bits and stored, the
 * root stored, one over it (or over 1) stored, the products stored */
static float ModelNormalize(const float v[3], float dir[3]) {
	float lenSq = (float)( ( (double)v[0] * v[0] + (double)v[1] * v[1] ) + (double)v[2] * v[2] );
	float len = (float)sqrt( (double)lenSq );
	float inv = (float)( 1.0 / (double)( len > 0 ? len : 1.0f ) );
	int i;
	for (i = 0; i < 3; i++) dir[i] = v[i] * inv;
	return len;
}
/* PM_MeleeChargeMove (0x572850) on open level ground, where the projection
 * leaves a level velocity as it is and the slide reaches its end: the trace's
 * end is start + (end - start), end = origin + frametime * velocity */
static void ModelMove(lunge_t *l, int msec, float frametime, qboolean wall, float wallX) {
	float dir[3], speed = ModelNormalize(l->v, dir), ns = speed, ms;
	int i;
	if (speed > 0) {							/* 0x57287D */
		ns = (float)( (double)speed - (double)speed /
			( (double)l->time * (double)0.001f ) * (double)frametime );	/* 0x572888-0x57289D */
		if (ns < 0) ns = 0;						/* 0x5728A1-0x5728AC */
		ms = (float)( ( (double)speed + (double)ns ) * 0.5 );		/* 0x5728B4-0x5728BE */
		for (i = 0; i < 3; i++) l->v[i] = dir[i] * ms;
	}
	if (l->v[0] || l->v[1]) {						/* 0x5728F3-0x572915 */
		for (i = 0; i < 2; i++) {
			float end = l->o[i] + frametime * l->v[i];
			l->o[i] = l->o[i] + ( end - l->o[i] );
		}
		if (wall && l->o[0] > wallX) l->o[0] = wallX;	/* a wall ahead: there and no further */
	}
	for (i = 0; i < 3; i++) l->v[i] = dir[i] * ns;			/* 0x57291F-0x57293C */
	l->time -= msec;							/* 0x57293F */
	if (l->time <= 0) {							/* 0x572948-0x572973 */
		l->v[0] = l->v[1] = 0; l->dist = 0; l->time = 0; l->yaw = 0;
	}
}
static void ModelSnap(lunge_t *l) { int i; for (i = 0; i < 3; i++) l->v[i] = rintf(l->v[i]); }
/* one Pmove step of the lunge: a frozen step's velocity zeroed first
 * (0x57444F-0x57445D), the start, the move, the snap */
static void ModelStep(lunge_t *l, int msec, qboolean frozen, qboolean wall, float wallX) {
	if (frozen) { l->v[0] = l->v[1] = l->v[2] = 0; }
	ModelStart(l);
	if (l->dist) ModelMove(l, msec, MW2Frametime(msec), wall, wallX);
	ModelSnap(l);
}
static void ModelFrom(lunge_t *l) {
	VectorCopy(ps.origin, l->o); VectorCopy(ps.velocity, l->v);
	l->dist = ps.meleeChargeDist; l->time = ps.meleeChargeTime; l->yaw = ps.meleeChargeYaw;
}
static int SameAsModel(const lunge_t *l) {
	return ps.origin[0] == l->o[0] && ps.origin[1] == l->o[1] &&
		ps.velocity[0] == l->v[0] && ps.velocity[1] == l->v[1] && ps.velocity[2] == l->v[2] &&
		ps.meleeChargeDist == l->dist && ps.meleeChargeTime == l->time && ps.meleeChargeYaw == l->yaw;
}

/* --------------------------------------------------------------- driver */

static const int rates[] = { 8, 16, 33 };
static const int dists[] = { 0, 1, BG_MELEE_RANGE, BG_MELEE_RANGE + 1, 98, 146, BG_MELEE_CHARGE_DIST_MAX };
/* the lunge's yaw (16 bits) against the view's 0: along it, 45 degrees off,
 * an odd angle, behind and to the right */
static const int yaws[] = { 0, 0x2000, 0x1234, 0xa000 };

#define MAX_SENT 600
static usercmd_t sent[MAX_SENT];
static playerState_t after[MAX_SENT];
static int numSent;

/* one command, the lunge's two fields given; the command as sent is kept */
static void KCmd(int msec, int buttons, int forward, int right, int up, int yaw16, int dist) {
	evSeq = ps.eventSequence;
	move.cmd.buttons = buttons; move.cmd.forwardmove = forward; move.cmd.rightmove = right;
	move.cmd.upmove = up; move.cmd.meleeChargeYaw = yaw16; move.cmd.meleeChargeDist = (byte)dist;
	move.cmd.serverTime = ps.commandTime + msec;
	if (numSent < MAX_SENT) sent[numSent] = move.cmd;
	Pmove(&move);
	if (numSent < MAX_SENT) after[numSent++] = ps;
}
/* a command with no knife; its lunge fields junk, which only a knife press reads */
static void Quiet(int msec, int buttons) { KCmd(msec, buttons, 0, 0, 0, 0x7777, 200); }
static int Fired(void) { return Raised(EV_FIRE_WEAPON, WP_KNIFE); }
static int Knife(void) { return ps.weapon == WP_KNIFE; }
static void Open(float x) { Floor(); Spawn(x, 0, STAND_Z, 0); Settle(8); numSent = 0; }

/* The press: the knife out on it with the command's lunge in the playerstate,
 * the time 0 until the next step, the kind of knife (WDRAW_MELEE_CHARGE past
 * player_meleeRange) and its draw, the delay, as the knife's time. */
static void Press(int msec, int buttons, int yaw16, int dist) {
	KCmd(msec, buttons | BUTTON_MELEE, 0, 0, 0, yaw16, dist);
	CHECK(Knife() && ps.weaponstate == WEAPON_RAISING && (ps.weaponAction & WA_TYPE_MASK) == WA_MELEE);
}
static void PressChecks(int yaw16, int dist) {
	CHECK(ps.meleeChargeDist == dist && ps.meleeChargeTime == 0);
	CHECK(ps.meleeChargeYaw == (dist ? MW2Yaw(yaw16) : 0));
	CHECK(BG_MeleeCharging(&ps) == (dist != 0));
	CHECK(ps.weaponDraw == (dist > BG_MELEE_RANGE ? WDRAW_MELEE_CHARGE : WDRAW_NORMAL));
	CHECK(ps.weaponTime == MW2Delay(dist) && BG_MeleeDelay(&ps) == MW2Delay(dist) && BG_MeleeTime(&ps) == MW2Time(dist));
}

/* ---------------------------------------------------------------- tests */

/* MW2's own numbers, and the threshold (dist > player_meleeRange) */
static void TestData(void) {
	CHECK(BG_MELEE_DELAY == 79 && BG_MELEE_TIME == 800);
	CHECK(BG_MELEE_CHARGE_DELAY == 100 && BG_MELEE_CHARGE_TIME == 1159);
	CHECK(BG_MELEE_RANGE == 64 && BG_MELEE_WIDTH == 10 && BG_MELEE_HEIGHT == 10);
	CHECK(BG_MELEE_CHARGE_TARGET_GAP == 30 && BG_MELEE_CHARGE_DIST_MAX == 255);
	CHECK(MW2Delay(BG_MELEE_RANGE) == BG_MELEE_DELAY && MW2Delay(BG_MELEE_RANGE + 1) == BG_MELEE_CHARGE_DELAY);
}

/* Pmove's frame time is MW2's (the ms times the float 0.001, widened, stored
 * as a float), and the whole lunge with it, command for command, at every
 * command length from 1 to 66ms: at 32 of them (10 and 20 among them) a
 * double 0.001 gives another frame time, and the lunge parts from MW2's
 * (at 10ms the 98-unit lunge's ninth command snaps to 177 where MW2's is 176). */
static void TestFrameTimes(void) {
	static const int fdists[] = { BG_MELEE_RANGE, BG_MELEE_RANGE + 1, 98, 146, BG_MELEE_CHARGE_DIST_MAX };
	int m, d, n, differ = 0;
	for (m = 1; m <= 66; m++) {
		differ += MW2Frametime(m) != (float)( m * 0.001 );
		for (d = 0; d < ARRAY_LEN(fdists); d++) {
			const int dist = fdists[d], K = Ceil(MW2Delay(dist), m);
			lunge_t l;
			Open(0);
			Press(m, 0, 0x1234, dist); PressChecks(0x1234, dist);
			CHECK(pml.frametime == MW2Frametime(m));
			ModelFrom(&l);
			for (n = 1; n <= K; n++) {
				KCmd(m, 0, 0, 0, 0, 0x7777, 200);
				ModelStep(&l, m, qfalse, qfalse, 0);
				CHECK(SameAsModel(&l) && Fired() == (n == K));
			}
			CHECK(!BG_MeleeCharging(&ps));
		}
	}
	CHECK(differ == 32);	/* where a double 0.001 is not MW2's: the lengths this pins */
	CHECK(MW2Frametime(10) != (float)( 10 * 0.001 ) && MW2Frametime(20) != (float)( 20 * 0.001 ));
}

/* The whole lunge on open ground for every distance and yaw: the press, every
 * command's origin, velocity and fields against MW2's arithmetic (the first
 * command's velocity is 2d/T along the yaw, decelerated over its step), the
 * forced command, the last move and the hit on P + ceil(T / msec), the
 * distance covered, the knife's end on P + ceil(time / msec) into the quick
 * raise, sprint and aim refused throughout. Non-press commands carry junk in
 * the lunge's fields, which Pmove never reads. */
static void TestLunge(void) {
	int r, d, y, n, k, end;
	for (r = 0; r < ARRAY_LEN(rates); r++) for (d = 0; d < ARRAY_LEN(dists); d++) for (y = 0; y < ARRAY_LEN(yaws); y++) {
		const int m = rates[r], dist = dists[d], yaw16 = yaws[y];
		const int K = Ceil(MW2Delay(dist), m), E = Ceil(MW2Time(dist), m);
		lunge_t l; float start[3], moved, lastStep = 0;
		Open(0); VectorCopy(ps.origin, start);
		Press(m, 0, yaw16, dist); PressChecks(yaw16, dist);
		CHECK(!Fired() && ps.velocity[0] == 0 && ps.velocity[1] == 0);
		ModelFrom(&l);
		for (n = 1; n <= K; n++) {
			float before[3];
			VectorCopy(ps.origin, before);
			/* sprint, aim and (lunging) a backward strafe asked for throughout:
			 * refused, and the move forced */
			KCmd(m, BUTTON_SPRINT | BUTTON_ADS, dist ? -127 : 0, dist ? 100 : 0, 0, 0x7777, 200);
			ModelStep(&l, m, qfalse, qfalse, 0);
			CHECK(SameAsModel(&l) && NEAR(ps.origin[2], start[2], 1e-3));
			CHECK(!(ps.pm_flags & (PMF_SPRINTING | PMF_ADS | PMF_BACKWARDS_RUN)) && ps.groundEntityNum == ENTITYNUM_WORLD);
			if (dist) {
				CHECK(move.cmd.forwardmove == 127 && move.cmd.rightmove == 0);	/* MW2 writes the command */
				CHECK(BG_PREVCMD_FORWARD(&ps) == -127 && BG_PREVCMD_RIGHT(&ps) == 100);	/* the oldcmd as it came */
				CHECK(ps.movementDir == 0);
				lastStep = Distance(before, ps.origin);
			}
			/* the last move and the hit on one command */
			CHECK(Fired() == (n == K));
			CHECK(BG_MeleeCharging(&ps) == (dist && n < K));
			if (n == K) CHECK(ps.weaponstate == WEAPON_FIRING && Knife());
		}
		CHECK(ps.velocity[0] == 0 && ps.velocity[1] == 0 && ps.meleeChargeYaw == 0 && ps.meleeChargeTime == 0);
		moved = sqrt((ps.origin[0] - start[0]) * (ps.origin[0] - start[0]) + (ps.origin[1] - start[1]) * (ps.origin[1] - start[1]));
		if (dist) {
			/* A deceleration to 0 over the time covers the distance, along the
			 * lunge's yaw (not the view's): the last step, its new speed held at
			 * 0, moves half its speed over a whole step where less than a step
			 * of the time was left, so it is over by no more than that step's
			 * move (half a step of what was left); and the snap, which rounds each step's
			 * velocity (each axis by up to half a unit a second, which the
			 * steps after carry on at their speed), off by no more than
			 * sqrt(1/2) for every step left at each step. */
			const float a = DEG2RAD(MW2Yaw(yaw16)), snap = sqrtf(0.5f) * K * (K + 1) / 2 * MW2Frametime(m);
			const float along = (ps.origin[0] - start[0]) * cos(a) + (ps.origin[1] - start[1]) * sin(a);
			const float across = (ps.origin[1] - start[1]) * cos(a) - (ps.origin[0] - start[0]) * sin(a);
			CHECK(along >= dist - snap - 0.01f && along <= dist + lastStep + snap + 0.01f);
			CHECK(fabs(across) <= snap + 0.01f);
		} else {
			CHECK(moved == 0);
		}
		/* the knife then runs to its time: the last command in hand, then the quick raise */
		for (k = K + 1; k < E; k++) {
			Quiet(m, BUTTON_SPRINT | BUTTON_ADS);
			CHECK(Knife() && !(ps.pm_flags & (PMF_SPRINTING | PMF_ADS)) && ps.velocity[0] == 0 && ps.velocity[1] == 0);
			CHECK(ps.weaponDraw == (dist > BG_MELEE_RANGE ? WDRAW_MELEE_CHARGE : WDRAW_NORMAL));
		}
		Quiet(m, BUTTON_SPRINT | BUTTON_ADS);
		CHECK(ps.weapon == WP_MACHINEGUN && ps.weaponstate == WEAPON_RAISING && ps.weaponDraw == WDRAW_NORMAL);
		CHECK(ps.weaponTime == BG_WeaponQuickRaiseTime(WP_MACHINEGUN) && !(ps.pm_flags & (PMF_SPRINTING | PMF_ADS)));
		end = Ceil(BG_WeaponQuickRaiseTime(WP_MACHINEGUN), m);
		for (k = 0; k < end; k++) { Quiet(m, 0); CHECK(!(ps.pm_flags & PMF_SPRINTING)); }
		CHECK(ps.weapon == WP_MACHINEGUN && ps.weaponstate == WEAPON_READY);
		KCmd(m, BUTTON_SPRINT, 127, 0, 0, 0, 0);
		CHECK((ps.pm_flags & PMF_SPRINTING) && !(ps.weaponAction & WA_TYPE_MASK));
	}
}

/* On a walkable slope the move is laid on the ground (PM_ProjectVelocity,
 * 0x5728EE), keeping its length: up the slope and down it the lunge covers its
 * distance along the ground, as on the flat. */
static void TestSlope(void) {
	int r, y, n;
	for (r = 0; r < ARRAY_LEN(rates); r++) for (y = 0; y < 2; y++) {
		const int m = rates[r], dist = 98, yaw16 = y ? 0x8000 : 0, K = Ceil(MW2Delay(dist), m);
		const float rise = 20, nx = -sin(DEG2RAD(rise)), nz = cos(DEG2RAD(rise));
		const float snap = sqrtf(0.5f) * K * (K + 1) / 2 * MW2Frametime(m);
		vec3_t p = { 0, 0, 0 }, start, before;
		float lastStep = 0, along;
		numBrushes = 0; AddSlope(-4000, -4000, -4000, 4000, 4000, 4000, nx, 0, nz, p);
		CHECK(nz >= MIN_WALK_NORMAL && nz >= 0.9f);	/* walkable, and no step taken on it */
		Spawn(0, 0, -MINS_Z + PLAYER_WIDTH * -nx / nz + 1, 0);
		for (n = 0; n < 50 && ps.groundEntityNum == ENTITYNUM_NONE; n++) Cmd(m, 0, 0, 0);
		Settle(m);
		VectorCopy(ps.origin, start);
		Press(m, 0, yaw16, dist);
		for (n = 1; n <= K; n++) {
			VectorCopy(ps.origin, before);
			KCmd(m, 0, 0, 0, 0, 0, 0);
			CHECK(ps.groundEntityNum == ENTITYNUM_WORLD && BG_MeleeCharging(&ps) == (n < K));
			lastStep = Distance(before, ps.origin);
		}
		along = Distance(start, ps.origin);
		CHECK(along >= dist - snap - 0.01f && along <= dist + lastStep + snap + 0.01f);
		CHECK(y ? ps.origin[2] < start[2] - 30 : ps.origin[2] > start[2] + 30);
	}
}

/* The knife drawn out of an empty hand lunges as any: it goes back to the
 * empty hand on its last command, the kind of knife ended with it, and the
 * gun the hand was emptied for (a pickup's, its first deployment still to
 * come) is drawn on the next with that first deployment: the charging knife's
 * kind is written after BG_BeginWeaponDraw spends a first draw, never
 * spending the gun's. */
static void TestEmptyHand(void) {
	int r, n, k;
	for (r = 0; r < ARRAY_LEN(rates); r++) {
		const int m = rates[r], dist = 146, K = Ceil(MW2Delay(dist), m), E = Ceil(MW2Time(dist), m);
		lunge_t l;
		Open(0); ps.weapon = WP_NONE;	/* as a pickup's take leaves the hand */
		ps.slotFlags[ps.stats[STAT_ACTIVE_SLOT]] |= BG_GUN_FIRST_DRAW;
		Press(m, 0, 0x2000, dist); PressChecks(0x2000, dist);
		CHECK(ps.weaponAction & WA_LEFT_EMPTY);
		ModelFrom(&l);
		for (n = 1; n <= K; n++) {
			KCmd(m, 0, 0, 0, 0, 0, 0);
			ModelStep(&l, m, qfalse, qfalse, 0);
			CHECK(SameAsModel(&l) && Fired() == (n == K));
		}
		for (k = K + 1; k < E; k++) { Quiet(m, 0); CHECK(Knife() && ps.weaponDraw == WDRAW_MELEE_CHARGE); }
		Quiet(m, 0);
		CHECK(ps.weapon == WP_NONE && ps.weaponstate == WEAPON_READY && ps.weaponDraw == WDRAW_NORMAL);
		Quiet(m, 0);
		CHECK(ps.weapon == WP_MACHINEGUN && ps.weaponstate == WEAPON_RAISING && ps.weaponDraw == WDRAW_FIRST);
		CHECK(ps.weaponTime == BG_WeaponFirstRaiseTime(WP_MACHINEGUN));
	}
}

/* A press MW2's PM_SetMeleeCharge refuses: in the air (the plain knife's
 * times however far), with no distance, and on a ladder (Peace's knife never
 * starts there). Allowed with no ground entity but a ground plane: ground too
 * steep to walk on, and another player underfoot. */
static void TestRefusals(void) {
	int r, t;
	for (r = 0; r < ARRAY_LEN(rates); r++) {
		const int m = rates[r];
		brush_t *b;
		/* in the air, a jump's command after */
		Open(0);
		CmdUp(m, 0, 0, 127); CHECK(ps.groundEntityNum == ENTITYNUM_NONE);
		KCmd(m, BUTTON_MELEE, 0, 0, 0, 0, 98);
		CHECK(Knife() && ps.meleeChargeDist == 0 && ps.weaponDraw == WDRAW_NORMAL && ps.weaponTime == BG_MELEE_DELAY);
		Quiet(m, 0); CHECK(!BG_MeleeCharging(&ps));
		/* no distance: the plain knife, no lunge */
		Open(0); KCmd(m, BUTTON_MELEE, 0, 0, 0, 0x2000, 0);
		CHECK(Knife() && ps.meleeChargeDist == 0 && ps.meleeChargeYaw == 0 && ps.weaponTime == BG_MELEE_DELAY);
		/* on a ladder nothing new starts */
		Ladder(); Spawn(40 - PLAYER_WIDTH - 1, 0, STAND_Z, 0); Settle(m);
		for (t = 0; t < 50 && !OnLadder(); t++) Cmd(m, 0, 127, 0);
		CHECK(OnLadder());
		KCmd(m, BUTTON_MELEE, 127, 0, 0, 0, 98);
		CHECK(!Knife() && ps.meleeChargeDist == 0);
		/* steep ground: no ground entity, a plane */
		{ vec3_t p = { 0, 0, 0 }; numBrushes = 0; AddSlope(-4000, -4000, -4000, 4000, 4000, 4000, 1, 0, 0.5f, p); }
		CHECK(brushes[0].n[2] < MIN_WALK_NORMAL);
		Spawn(-10, 0, 80, 0);
		for (t = 0; t < 20; t++) Cmd(m, 0, 0, 0);
		CHECK(ps.groundEntityNum == ENTITYNUM_NONE && pml.groundPlane);
		KCmd(m, BUTTON_MELEE, 0, 0, 0, 0x8000, 98);
		CHECK(Knife() && ps.meleeChargeDist == 98 && ps.weaponDraw == WDRAW_MELEE_CHARGE);
		Quiet(m, 0); CHECK(BG_MeleeCharging(&ps) && ps.meleeChargeTime == BG_MELEE_CHARGE_DELAY - m);
		/* another player underfoot: a body is never ground, but is a plane */
		Floor(); b = AddBrush(-16, -16, 0, 16, 16, 40, CONTENTS_BODY); b->ent = 1;
		Spawn(0, 0, 40 + STAND_Z, 0);
		for (t = 0; t < 5; t++) Cmd(m, 0, 0, 0);
		CHECK(ps.groundEntityNum == ENTITYNUM_NONE && NEAR(ps.origin[2], 40 + STAND_Z, 0.01));
		KCmd(m, BUTTON_MELEE, 0, 0, 0, 0, BG_MELEE_RANGE + 1);
		CHECK(Knife() && ps.meleeChargeDist == BG_MELEE_RANGE + 1 && ps.weaponDraw == WDRAW_MELEE_CHARGE);
	}
}

/* No stance in the rules (MW2's PM_SetMeleeCharge and its move test none):
 * crouched and prone it lunges as standing (the move has no stance scale; a
 * prone player is sent no lunge by MW2's client, 0x56A457, but Pmove would
 * take one); out of a sprint and out of an aim the press ends them before the
 * move and the lunge is the same; a knife the gun is not allowed (a scoped gun
 * aimed) takes no lunge. */
static void TestStances(void) {
	static const int held[4] = { BUTTON_CROUCH, BUTTON_SPRINT, BUTTON_ADS, BUTTON_PRONE };
	int r, n, s;
	for (r = 0; r < ARRAY_LEN(rates); r++) for (s = 0; s < 4; s++) {
		const int m = rates[r], dist = 98, K = Ceil(MW2Delay(dist), m);
		lunge_t l;
		Open(0);
		if (s == 0) GoCrouch(m);
		if (s == 1) { Hold(500, m, BUTTON_SPRINT, 127, 0); CHECK(ps.pm_flags & PMF_SPRINTING); Hold(200, m, 0, 127, 0); }
		if (s == 2) { Hold(300, m, BUTTON_ADS, 0, 0); CHECK(ps.pm_flags & PMF_ADS); }
		if (s == 3) ProneRested(m);
		Press(m, s == 1 ? 0 : held[s], 0x1234, dist);
		PressChecks(0x1234, dist);
		CHECK(!(ps.pm_flags & (PMF_SPRINTING | PMF_ADS)));
		ModelFrom(&l);
		for (n = 1; n <= K; n++) {
			KCmd(m, held[s], s == 1 ? 127 : 0, 0, 0, 0, 0);
			ModelStep(&l, m, qfalse, qfalse, 0);
			CHECK(SameAsModel(&l) && Fired() == (n == K));
			if (s == 0) CHECK(ps.pm_flags & PMF_DUCKED);
			if (s == 3) CHECK(ps.pm_flags & PMF_PRONE);
		}
	}
	/* the M300 aimed: no knife, no lunge */
	Open(0); Gun(WP_M40A3); Hold(2000, 8, BUTTON_ADS, 0, 0); CHECK(ps.pm_flags & PMF_ADS);
	KCmd(8, BUTTON_ADS | BUTTON_MELEE, 0, 0, 0, 0, 98);
	CHECK(!Knife() && ps.meleeChargeDist == 0);
}

/* A wall or the target's body in the way: the player stops against it, the
 * velocity is the lunge's all the same (the direction before the move times
 * the new speed), and the time runs out on the same command. */
/* PM_MeleeChargeStart writes the velocity across the ground only, keeping
 * what it has up and down (0x57280E-0x572826), and the move then takes its
 * direction from all three (0x402570) and leaves the velocity along it
 * (0x57291F-0x57293C): a rise given between the press and the lunge's first
 * step (as G_Damage's knockback pushes a client, too little to lift it off the
 * ground: PM_GroundTrace keeps a ground under a rise of 10 or less) is carried
 * along the lunge, command for command as MW2's arithmetic has it. The
 * projection lays the move on the ground keeping its length (0x5728EE), so
 * the position is the model's within a hundredth. */
static void TestRise(void) {
	int r, n;
	for (r = 0; r < ARRAY_LEN(rates); r++) {
		const int m = rates[r], dist = 146, K = Ceil(MW2Delay(dist), m);
		lunge_t l;
		Open(0); Press(m, 0, 0x1234, dist); ModelFrom(&l);
		ps.velocity[2] = l.v[2] = 5;
		ps.pm_time = 50; ps.pm_flags |= PMF_TIME_KNOCKBACK;
		for (n = 1; n <= K; n++) {
			KCmd(m, 0, 0, 0, 0, 0, 0);
			ModelStep(&l, m, qfalse, qfalse, 0);
			CHECK(ps.velocity[0] == l.v[0] && ps.velocity[1] == l.v[1] && ps.velocity[2] == l.v[2]);
			CHECK(ps.meleeChargeDist == l.dist && ps.meleeChargeTime == l.time && ps.meleeChargeYaw == l.yaw);
			CHECK(NEAR(ps.origin[0], l.o[0], 0.01f) && NEAR(ps.origin[1], l.o[1], 0.01f));
			CHECK(ps.groundEntityNum == ENTITYNUM_WORLD && Fired() == (n == K));
			if (n == 1) CHECK(ps.velocity[2] > 0);	/* the rise kept, along the lunge */
		}
	}
}
/* The move sets the movement direction as it goes (PM_SetMovementDir,
 * 0x4433C0, at the end of PM_MeleeChargeMove), from the forced full forward:
 * walking backward or sideways into the press, the direction is the walk's on
 * the press command and forward on the lunge's first step. */
static void TestMovementDir(void) {
	static const int moves[][3] = { { -127, 0, 4 }, { 0, 127, 6 }, { 0, -127, 2 }, { -127, 127, 5 } };
	int r, w, n;
	for (r = 0; r < ARRAY_LEN(rates); r++) for (w = 0; w < ARRAY_LEN(moves); w++) {
		const int m = rates[r], dist = 98, K = Ceil(MW2Delay(dist), m);
		const int f = moves[w][0], s = moves[w][1];
		lunge_t l;
		Open(0);
		for (n = 0; n < 10; n++) KCmd(m, 0, f, s, 0, 0, 0);
		CHECK(ps.movementDir == moves[w][2]);
		KCmd(m, BUTTON_MELEE, f, s, 0, 0x2000, dist);
		CHECK(Knife() && BG_MeleeCharging(&ps) && ps.movementDir == moves[w][2]);
		ModelFrom(&l);
		for (n = 1; n <= K; n++) {
			KCmd(m, 0, f, s, 0, 0x7777, 200);
			ModelStep(&l, m, qfalse, qfalse, 0);
			CHECK(SameAsModel(&l) && ps.movementDir == 0 && Fired() == (n == K));
		}
	}
}
static void TestBlocked(void) {
	int r, w, n;
	for (r = 0; r < ARRAY_LEN(rates); r++) for (w = 0; w < 2; w++) {
		const int m = rates[r], dist = 146, K = Ceil(MW2Delay(dist), m);
		const float face = 60;
		lunge_t l; brush_t *b;
		Open(0);
		b = AddBrush(face, -16, 0, face + 32, 16, w ? 56 : 4000, w ? CONTENTS_BODY : CONTENTS_SOLID);
		if (w) b->ent = 1;
		Press(m, 0, 0, dist);
		ModelFrom(&l);
		for (n = 1; n <= K; n++) {
			KCmd(m, 0, 0, 0, 0, 0, 0);
			ModelStep(&l, m, qfalse, qtrue, face - PLAYER_WIDTH);
			CHECK(ps.velocity[0] == l.v[0] && ps.velocity[1] == l.v[1] && ps.meleeChargeTime == l.time);
			CHECK(ps.origin[0] <= face - PLAYER_WIDTH && NEAR(ps.origin[0], l.o[0], 2 * SURFACE_CLIP_EPSILON));
			CHECK(Fired() == (n == K));
		}
		CHECK(!BG_MeleeCharging(&ps) && NEAR(ps.origin[0], face - PLAYER_WIDTH, 2 * SURFACE_CLIP_EPSILON));
	}
}

/* Off a ledge the lunge goes on level (no gravity), and the player falls only
 * once its time is out. */
static void TestLedge(void) {
	int r, n;
	for (r = 0; r < ARRAY_LEN(rates); r++) {
		const int m = rates[r], dist = 146, K = Ceil(MW2Delay(dist), m);
		lunge_t l;
		numBrushes = 0; AddBox(-4000, -4000, -1000, 20, 4000, 0); AddBox(20, -4000, -1000, 4000, 4000, -200);
		Spawn(0, 0, STAND_Z, 0); Settle(m);
		Press(m, 0, 0, dist);
		ModelFrom(&l);
		for (n = 1; n <= K; n++) {
			KCmd(m, 0, 0, 0, 0, 0, 0);
			ModelStep(&l, m, qfalse, qfalse, 0);
			CHECK(SameAsModel(&l) && NEAR(ps.origin[2], STAND_Z, 1e-3));
		}
		CHECK(ps.origin[0] - PLAYER_WIDTH > 20 && ps.groundEntityNum == ENTITYNUM_NONE);
		Quiet(m, 0);
		CHECK(ps.origin[2] < STAND_Z && ps.velocity[2] < 0);
	}
}

/* A ladder reached in the lunge takes the move (MW2's order: the ladder before
 * the lunge), the forced forward climbs it, the lunge's time held; off the
 * ladder its time runs on from where it was. */
static void TestLadder(void) {
	int r, t, held;
	for (r = 0; r < ARRAY_LEN(rates); r++) {
		const int m = rates[r];
		float z;
		Ladder(); Spawn(-60, 0, STAND_Z, 0); Settle(m);
		Press(m, 0, 0, 146);
		for (t = 0; t < 50 && !OnLadder(); t++) KCmd(m, 0, 0, 0, 0, 0, 0);
		CHECK(OnLadder() && BG_MeleeCharging(&ps) && ps.meleeChargeTime > 0);
		held = ps.meleeChargeTime; z = ps.origin[2];
		for (t = 0; t < Ceil(300, m); t++) {
			KCmd(m, 0, 0, 0, 0, 0, 0);	/* no forward asked: the lunge's climbs */
			CHECK(OnLadder() && ps.meleeChargeTime == held && ps.meleeChargeDist == 146);
		}
		CHECK(ps.origin[2] > z + 10);
		/* jumped off: the time runs from where it was */
		KCmd(m, 0, 0, 0, 127, 0, 0);
		CHECK(!OnLadder());
		for (t = 0; t < 30 && BG_MeleeCharging(&ps); t++) {
			KCmd(m, 0, 0, 0, 0, 0, 0);
			if (BG_MeleeCharging(&ps)) CHECK(ps.meleeChargeTime == held - (t + 1) * m);
		}
		CHECK(t == Ceil(held, m) && ps.velocity[0] == 0 && ps.velocity[1] == 0);
	}
}

/* Equipment cuts the knife (no hit), but not the lunge, which runs to its
 * time as MW2's (its own fields); pressed on the hit's own command the last
 * move is made and the equipment prepared there, no hit. */
static void TestEquipment(void) {
	int r, at, n;
	for (r = 0; r < ARRAY_LEN(rates); r++) for (at = 1; at <= 2; at++) {
		const int m = rates[r], dist = 98, K = Ceil(MW2Delay(dist), m);
		const int press = at == 1 ? 2 : K;
		lunge_t l; int hits = 0;
		Open(0); Press(m, 0, 0, dist); ModelFrom(&l);
		for (n = 1; n <= K; n++) {
			KCmd(m, n == press ? BUTTON_LETHAL : 0, 0, 0, 0, 0, 0);
			ModelStep(&l, m, qfalse, qfalse, 0);
			CHECK(SameAsModel(&l));
			hits += Fired();
			CHECK((ps.weaponAction & WA_TYPE_MASK) == (n >= press ? WA_LETHAL : WA_MELEE));
		}
		CHECK(hits == 0 && !BG_MeleeCharging(&ps) && (ps.weaponAction & WA_TYPE_MASK) == WA_LETHAL);
		if (at == 2) CHECK(ps.weapon == WP_FRAG);
	}
}

/* MW2's held trigger at the knife's end: a single-shot gun's pull spent, the
 * trigger still down, the knife's end is the gun READY under the lock with no
 * quick raise: 1159 after the press for a charge, 800 for the plain knife. */
static void TestHeldTriggerEnd(void) {
	int r, d, t;
	for (r = 0; r < ARRAY_LEN(rates); r++) for (d = 0; d < 2; d++) {
		const int m = rates[r], dist = d ? 98 : BG_MELEE_RANGE, E = Ceil(MW2Time(dist), m);
		Open(0); Gun(WP_M40A3);
		for (t = 0; t < 400 && ps.weaponstate != WEAPON_READY; t++) Quiet(m, 0);
		KCmd(m, BUTTON_ATTACK, 0, 0, 0, 0, 0);
		CHECK(ps.weaponstate == WEAPON_FIRING && ps.weaponShotCount == 1);
		KCmd(m, BUTTON_ATTACK | BUTTON_MELEE, 0, 0, 0, 0, dist);
		CHECK(Knife() && ps.meleeChargeDist == dist);
		for (t = 1; t < E; t++) { Quiet(m, BUTTON_ATTACK); CHECK(Knife()); }
		Quiet(m, BUTTON_ATTACK);
		CHECK(ps.weapon == WP_M40A3 && ps.weaponstate != WEAPON_RAISING && !(ps.weaponAction & WA_TYPE_MASK));
		CHECK(ps.weaponDraw == WDRAW_NORMAL);
	}
}

/* MW2's freeze masks the command and zeroes the velocity on every frozen
 * command (0x57440D-0x57445D, after the lunge's forced forward): the lunge
 * stops where it is and its time runs out on its own command. */
static void TestFreeze(void) {
	int r, n, f;
	for (r = 0; r < ARRAY_LEN(rates); r++) for (f = 1; f <= 2; f++) {
		const int m = rates[r], dist = 98, K = Ceil(MW2Delay(dist), m);
		lunge_t l;
		Open(0); Press(m, 0, 0x2000, dist); ModelFrom(&l);
		for (n = 1; n <= K; n++) {
			const qboolean frozen = n >= f;
			if (frozen) ps.pm_flags |= PMF_FROZEN;
			KCmd(m, 0, 127, 0, 0, 0, 0);
			ModelStep(&l, m, frozen, qfalse, 0);
			CHECK(SameAsModel(&l));
			if (frozen) CHECK(move.cmd.forwardmove == 0 && (n == f || ps.velocity[0] == 0));
		}
		CHECK(!BG_MeleeCharging(&ps) && Fired());
	}
}

/* Knockback in the lunge is added to its velocity: the lunge goes on along
 * the sum, at its speed, over the time left (the next step's direction and
 * speed are the velocity's). */
static void TestKnockback(void) {
	int r, n;
	for (r = 0; r < ARRAY_LEN(rates); r++) {
		const int m = rates[r], dist = 146, K = Ceil(MW2Delay(dist), m);
		lunge_t l;
		if (K < 3) continue;
		Open(0); Press(m, 0, 0, dist); ModelFrom(&l);
		for (n = 1; n <= K; n++) {
			if (n == 2) {	/* as G_Damage pushes a client */
				ps.velocity[1] += 300; l.v[1] += 300;
				ps.pm_time = 50; ps.pm_flags |= PMF_TIME_KNOCKBACK;
			}
			KCmd(m, 0, 0, 0, 0, 0, 0);
			ModelStep(&l, m, qfalse, qfalse, 0);
			CHECK(SameAsModel(&l));
		}
		CHECK(ps.origin[1] > 1);
	}
}

/* A jump pressed in the lunge is spent there (MW2's Jump_Check reads the last
 * command, and only the walk asks it): held across the lunge's end it never
 * jumps; let go and pressed again it does. */
static void TestJumpHeld(void) {
	int r, n;
	for (r = 0; r < ARRAY_LEN(rates); r++) {
		const int m = rates[r], dist = 98, K = Ceil(MW2Delay(dist), m);
		Open(0); Press(m, 0, 0, dist);
		for (n = 1; n <= K; n++) { KCmd(m, 0, 0, 0, 127, 0, 0); CHECK(ps.groundEntityNum == ENTITYNUM_WORLD); }
		for (n = 0; n < 10; n++) { KCmd(m, 0, 0, 0, 127, 0, 0); CHECK(ps.groundEntityNum == ENTITYNUM_WORLD && !Raised(EV_JUMP, -1)); }
		KCmd(m, 0, 0, 0, 0, 0, 0);
		KCmd(m, 0, 0, 0, 127, 0, 0);
		CHECK(ps.groundEntityNum == ENTITYNUM_NONE && Raised(EV_JUMP, -1));
	}
}

/* A dead player's lunge (MW2's player_die zeroes the velocity across the
 * ground, 0x42BC9A): its move runs out on the corpse, which goes nowhere. */
static void TestCorpse(void) {
	int r, n;
	for (r = 0; r < ARRAY_LEN(rates); r++) {
		const int m = rates[r], dist = 146, K = Ceil(MW2Delay(dist), m);
		float x;
		Open(0); Press(m, 0, 0, dist);
		KCmd(m, 0, 0, 0, 0, 0, 0);
		ps.velocity[0] = ps.velocity[1] = 0; ps.stats[STAT_HEALTH] = 0; ps.pm_type = PM_DEAD;
		x = ps.origin[0];
		for (n = 2; n <= K; n++) {
			KCmd(m, 0, 0, 0, 0, 0, 0);
			CHECK(ps.origin[0] == x && ps.meleeChargeTime == (n < K ? MW2Delay(dist) - n * m : 0));
		}
		CHECK(!BG_MeleeCharging(&ps));
	}
}

/* A command Pmove chops into steps: the press on the first step, the lunge
 * started and moved on the next; a lunge that ends on a step leaves the
 * forced forward in the command for the steps after it (MW2 writes the
 * command itself), so the command walks forward whatever it asked. The same
 * with pmove_fixed, every step against MW2's arithmetic. */
static void TestChopped(void) {
	int d, n, msec;
	playerState_t a;
	lunge_t l;
	for (d = 0; d < 2; d++) {
		const int dist = d ? 98 : BG_MELEE_RANGE;
		/* the press on a 132ms command's first step, its second the lunge's first 66ms */
		Open(0);
		KCmd(132, BUTTON_MELEE, 0, 0, 0, 0x2000, dist);
		CHECK(Knife() && ps.meleeChargeTime == MW2Delay(dist) - 66 && BG_MeleeCharging(&ps));
		/* the same as two 66ms commands, the knife held */
		a = ps;
		Open(0); KCmd(66, BUTTON_MELEE, 0, 0, 0, 0x2000, dist); KCmd(66, BUTTON_MELEE, 0, 0, 0, 0, 0);
		a.pmove_framecount = ps.pmove_framecount;
		CHECK(!memcmp(&a, &ps, sizeof(ps)));
		/* a lunge that ends on the first step of a 132ms command asking for no move:
		 * its second step walks forward as one asking 127 does */
		Open(0); KCmd(66, BUTTON_MELEE, 0, 0, 0, 0, dist); KCmd(66, 0, 0, 0, 0, 0, 0);
		CHECK(BG_MeleeCharging(&ps) && ps.meleeChargeTime > 0 && ps.meleeChargeTime < 66);
		KCmd(132, 0, 0, 0, 0, 0, 0);
		CHECK(!BG_MeleeCharging(&ps) && move.cmd.forwardmove == 127 && BG_PREVCMD_FORWARD(&ps) == 0);
		CHECK(ps.velocity[0] > 0);
		a = ps;
		Open(0); KCmd(66, BUTTON_MELEE, 0, 0, 0, 0, dist); KCmd(66, 0, 0, 0, 0, 0, 0); KCmd(132, 0, 127, 0, 0, 0, 0);
		a.prevCmd = ps.prevCmd;
		CHECK(!memcmp(&a, &ps, sizeof(ps)));
		/* ... where a 66ms command asking for no move after the lunge stands */
		Open(0); KCmd(66, BUTTON_MELEE, 0, 0, 0, 0, dist); KCmd(66, 0, 0, 0, 0, 0, 0); KCmd(66, 0, 0, 0, 0, 0, 0);
		CHECK(!BG_MeleeCharging(&ps));
		KCmd(66, 0, 0, 0, 0, 0, 0);
		CHECK(ps.velocity[0] == 0);
	}
	/* pmove_fixed: a 33ms command in 8ms steps and a 1ms one is 8ms commands
	 * and a 1ms one, every step of the lunge MW2's */
	for (d = 0; d < 2; d++) {
		const int dist = d ? 146 : 40;
		int hit = 0;
		Open(0); move.pmove_fixed = 1; move.pmove_msec = 8;
		KCmd(8, BUTTON_MELEE, 0, 0, 0, 0x1234, dist);
		ModelFrom(&l);
		for (n = 0; n < 3; n++) { KCmd(8, BUTTON_MELEE, 0, 0, 0, 0, 0); ModelStep(&l, 8, qfalse, qfalse, 0); CHECK(SameAsModel(&l)); }
		KCmd(1, BUTTON_MELEE, 0, 0, 0, 0, 0); ModelStep(&l, 1, qfalse, qfalse, 0);
		CHECK(SameAsModel(&l));
		a = ps;
		Open(0); move.pmove_fixed = 1; move.pmove_msec = 8;
		KCmd(33, BUTTON_MELEE, 0, 0, 0, 0x1234, dist);
		a.pmove_framecount = ps.pmove_framecount;
		CHECK(!memcmp(&a, &ps, sizeof(ps)));
		/* and on to its end in 33ms commands, the hit once: a step that ends
		 * it leaves the forced forward to the command's later steps, which
		 * walk */
		ModelFrom(&l);
		for (n = 0; n < 10 && BG_MeleeCharging(&ps); n++) {
			int left = -1;
			KCmd(33, 0, 0, 0, 0, 0, 0);
			for (msec = 33; msec > 0; msec -= 8) {
				if (!l.dist && left < 0) left = msec;
				ModelStep(&l, msec > 8 ? 8 : msec, qfalse, qfalse, 0);
			}
			if (left < 0) CHECK(SameAsModel(&l));
			else CHECK(!BG_MeleeCharging(&ps) && ps.velocity[0] > 0 && move.cmd.forwardmove == 127);
			hit += Fired();
		}
		CHECK(hit == 1 && !BG_MeleeCharging(&ps));
		move.pmove_fixed = 0;
	}
}

/* Prediction replays the client's commands over the snapshot's playerstate,
 * and the server reads the client's commands through the codec, where a
 * command without the melee bit carries the last command's lunge fields:
 * from the state after any command of a run that lunges (a charge and a plain
 * one, along a wall, crouched, sprinting and jumping meanwhile), written and
 * read through the real codec, the client's own commands reach the server's
 * states exactly, at 8, 16 and 33ms commands. */
static void Codec(const playerState_t *in, playerState_t *out) {
	static byte data[MAX_MSGLEN]; msg_t msg; playerState_t zero;
	memset(&zero, 0, sizeof(zero));
	MSG_Init(&msg, data, sizeof(data)); MSG_WriteDeltaPlayerstate(&msg, &zero, (playerState_t *)in);
	CHECK(!msg.overflowed); MSG_BeginReading(&msg);
	MSG_ReadDeltaPlayerstate(&msg, &zero, out);
}
/* The client's commands as the server reads them: in packets, as
 * CL_WritePacket writes them (one message, each command a delta from the one
 * before it in the packet, the first from nothing) and SV_UserMove reads them
 * (each from the command decoded before it, the first from nothing). The first
 * packet holds `first` commands, every later one `per`; a byte after each
 * packet's commands must be read back as written, so a writer and a reader
 * that disagree on a command's bits cannot go unseen. */
static void Packets(const usercmd_t *in, usercmd_t *out, int total, int first, int per) {
	static byte data[MAX_MSGLEN];
	int k = 0, n, count;
	while (k < total) {
		msg_t msg; usercmd_t null; const usercmd_t *from;
		count = k ? per : first;
		if (count > total - k) count = total - k;
		memset(&null, 0, sizeof(null));
		MSG_Init(&msg, data, sizeof(data));
		for (n = 0, from = &null; n < count; n++) {
			MSG_WriteDeltaUsercmdKey(&msg, 0x1234, (usercmd_t *)from, (usercmd_t *)&in[k + n]);
			from = &in[k + n];
		}
		MSG_WriteBits(&msg, 0xa5, 8);
		CHECK(!msg.overflowed);
		MSG_BeginReading(&msg);
		for (n = 0, from = &null; n < count; n++) {
			MSG_ReadDeltaUsercmdKey(&msg, 0x1234, (usercmd_t *)from, &out[k + n]);
			from = &out[k + n];
		}
		CHECK(MSG_ReadBits(&msg, 8) == 0xa5);
		k += count;
	}
}
static void ServerRun(const playerState_t *spawned, const usercmd_t *cmds, playerState_t *states, int total) {
	pmove_t sv; playerState_t s = *spawned; int k;
	memset(&sv, 0, sizeof(sv));
	sv.trace = move.trace; sv.pointcontents = move.pointcontents; sv.tracemask = move.tracemask;
	sv.ps = &s;
	for (k = 0; k < total; k++) { sv.cmd = cmds[k]; Pmove(&sv); states[k] = s; }
}
static void TestReplay(void) {
	int r, k, n, c;
	for (r = 0; r < ARRAY_LEN(rates); r++) {
		const int m = rates[r];
		static usercmd_t server[MAX_SENT];
		static playerState_t serverAfter[MAX_SENT];
		playerState_t spawned;
		int total;
		Open(0); AddBox(300, -4000, 0, 340, 4000, 4000);
		spawned = ps; numSent = 0;
		/* the client's run */
		Press(m, 0, 0x1000, 146);
		for (c = 0; c < 30; c++) KCmd(m, c == 3 ? BUTTON_SPRINT : 0, 127, 0, c == 5 ? 127 : 0, 0, 0);
		for (c = 0; c < Ceil(BG_MELEE_CHARGE_TIME + 1000, m); c++) KCmd(m, 0, 127, 0, 0, 0, 0);
		KCmd(m, BUTTON_MELEE | BUTTON_CROUCH, 0, 0, 0, 0xfff0, 40);
		for (c = 0; c < 20; c++) KCmd(m, (c < 3 ? BUTTON_MELEE : 0) | BUTTON_CROUCH, 0, 50, 0, 0, 0);
		total = numSent;
		CHECK(total < MAX_SENT);
		/* the server's commands, through the codec in packets of four (cl_maxpackets
		 * 30 at 125fps) as CL_WritePacket writes them and SV_UserMove reads them */
		Packets(sent, server, total, 4, 4);
		/* the server's lunge fields differ from the client's where the bit is up */
		for (k = 1, c = 0; k < total; k++) c += !(sent[k].buttons & BUTTON_MELEE) && server[k].meleeChargeDist != sent[k].meleeChargeDist;
		CHECK(c > 0);
		ServerRun(&spawned, server, serverAfter, total);
		for (k = 0; k < total; k++) CHECK(!memcmp(&serverAfter[k], &after[k], sizeof(playerState_t)));
		/* from every snapshot, the client's own commands */
		for (k = 0; k < total; k++) {
			playerState_t base, mine, theirs;
			pmove_t client;
			memset(&client, 0, sizeof(client));
			client.trace = move.trace; client.pointcontents = move.pointcontents; client.tracemask = move.tracemask;
			Codec(&serverAfter[k], &base);
			client.ps = &base;
			for (n = k + 1; n < total; n++) {
				client.cmd = sent[n];
				Pmove(&client);
				Codec(&base, &mine); Codec(&serverAfter[n], &theirs);
				CHECK(!memcmp(&mine, &theirs, sizeof(mine)));
			}
		}
	}
}

/* MW2's codec lets the server run a lunge the client never made (an MW2
 * desync, nothing in the code names it). The writer deltas a command's lunge
 * against the command before it as the client built it, whose fields the
 * auto melee leaves 0 on every command but a fresh press (MW2's
 * 0x60E7FD-0x60E865 against from, CL_MouseMove's zeroed answer, 0x56A378);
 * the reader deltas it against the command it decoded before, which carries
 * the last melee command's (0x491F18, 0x492332-0x49238F). So within one
 * packet, a knife press Pmove refuses with a lunge (A: through the M300's
 * scope), a release (B), then a fresh press Pmove takes with no lunge (C: the
 * auto melee answers nothing, its kept target gone, prone or within 30) is
 * read with A's distance and yaw: the server lunges and runs the charge's
 * knife, the client a plain knife where it stands. With C in a packet of its
 * own (each packet's chain starts from nothing), or with a lunge of its own,
 * both sides run the same commands. Real codec, real Pmove on both lists, at
 * 8, 16 and 33ms commands. */
static void TestPacketCarry(void) {
	static usercmd_t server[MAX_SENT];
	static playerState_t serverAfter[MAX_SENT];
	int r, k, c, way;
	for (r = 0; r < ARRAY_LEN(rates); r++) for (way = 0; way < 3; way++) {
		const int m = rates[r], dist = 98, yaw16 = 0x2000;
		const int P = 2, KS = Ceil(BG_MELEE_CHARGE_DELAY, m);
		playerState_t spawned;
		int total, own = way == 2 ? 60 : 0;
		Open(0); Gun(WP_M40A3); Hold(2000, m, BUTTON_ADS, 0, 0); CHECK(ps.pm_flags & PMF_ADS);
		spawned = ps; numSent = 0;
		KCmd(m, BUTTON_ADS | BUTTON_MELEE, 0, 0, 0, yaw16, dist);	/* A: refused through the scope */
		CHECK(!Knife() && ps.meleeChargeDist == 0);
		KCmd(m, 0, 0, 0, 0, 0, 0);					/* B: both let go */
		KCmd(m, BUTTON_MELEE, 0, 0, 0, own ? 0x1000 : 0, own);		/* C: a fresh press */
		CHECK(Knife() && ps.meleeChargeDist == own && ps.weaponDraw == WDRAW_NORMAL);
		for (c = 0; c < Ceil(BG_MELEE_CHARGE_TIME, m) + 2; c++) KCmd(m, 0, 0, 0, 0, 0, 0);
		total = numSent;
		/* A, B and C in one packet (way 0, 2), or C first in a packet of its own (way 1) */
		Packets(sent, server, total, way == 1 ? P : 4, 4);
		for (k = 0; k < total; k++) {
			CHECK(server[k].buttons == sent[k].buttons && server[k].forwardmove == sent[k].forwardmove);
			if (sent[k].buttons & BUTTON_MELEE) CHECK(k == P || server[k].meleeChargeDist == sent[k].meleeChargeDist);
		}
		ServerRun(&spawned, server, serverAfter, total);
		if (way != 0) {
			CHECK(server[P].meleeChargeDist == sent[P].meleeChargeDist && server[P].meleeChargeYaw == sent[P].meleeChargeYaw);
			for (k = 0; k < total; k++) CHECK(!memcmp(&serverAfter[k], &after[k], sizeof(playerState_t)));
			continue;
		}
		/* the server reads C with A's lunge */
		CHECK(sent[P].meleeChargeDist == 0 && server[P].meleeChargeDist == dist && server[P].meleeChargeYaw == yaw16);
		CHECK(serverAfter[P].meleeChargeDist == dist && serverAfter[P].weaponDraw == WDRAW_MELEE_CHARGE);
		CHECK(after[P].meleeChargeDist == 0 && after[P].weaponDraw == WDRAW_NORMAL);
		/* the server lunges dist toward A's yaw, its hit on P + ceil(100 / msec); the client stays */
		for (k = P + 1; k < total; k++) {
			CHECK(after[k].origin[0] == spawned.origin[0] && after[k].origin[1] == spawned.origin[1]);
			CHECK(BG_MeleeCharging(&serverAfter[k]) == (k < P + KS));
		}
		{
			const float a = DEG2RAD(MW2Yaw(yaw16));
			const float along = ( serverAfter[total - 1].origin[0] - spawned.origin[0] ) * cos(a) +
				( serverAfter[total - 1].origin[1] - spawned.origin[1] ) * sin(a);
			CHECK(along > dist - 1 && along < dist + 20);
		}
		/* the knife's end: the client's at 800, the server's at 1159 */
		CHECK(after[P + Ceil(BG_MELEE_TIME, m)].weapon == WP_M40A3 && after[P + Ceil(BG_MELEE_TIME, m) - 1].weapon == WP_KNIFE);
		CHECK(serverAfter[P + Ceil(BG_MELEE_TIME, m)].weapon == WP_KNIFE);
		CHECK(serverAfter[P + Ceil(BG_MELEE_CHARGE_TIME, m)].weapon == WP_M40A3 &&
		      serverAfter[P + Ceil(BG_MELEE_CHARGE_TIME, m) - 1].weapon == WP_KNIFE);
	}
}

int main(void) {
	TestData();
	TestFrameTimes();
	TestLunge();
	TestSlope();
	TestEmptyHand();
	TestRefusals();
	TestStances();
	TestBlocked();
	TestLedge();
	TestLadder();
	TestEquipment();
	TestHeldTriggerEnd();
	TestFreeze();
	TestKnockback();
	TestRise();
	TestMovementDir();
	TestJumpHeld();
	TestCorpse();
	TestChopped();
	TestReplay();
	TestPacketCarry();
	printf("PASS: %d knife lunge checks\n", checks);
	return 0;
}
