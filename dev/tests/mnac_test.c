/* MW2's reload that takes its gun's action delay, and what comes out of it.
 *
 * MW2 asks for a reload before its hand step works the gun's pump or bolt
 * (PM_Weapon 0x44C380: the reload check at 44c4de, the hand step at 44c571).
 * So a reload begun on the command the action's delay runs out (C), on a gun
 * that owed the action, begins owing it, and the reload's own delayed action
 * runs on that command: it pays the action there and arms the reload's next
 * delay from it (576850): the reload's first round the action's
 * rechamberBoltTime early (57691c-57697b), or, with no round in the reload's
 * first segment, the owed delay kept (5768ef-576900). A Y first seen on the
 * command that delay runs out (D) is an instant swap with the action paid and
 * the round lost (the drop begun on a delay command finishes on it, 57928c).
 * That is the owner's M NAC (X, RT, Y: the client, which never has X's bit,
 * also fires a shot the server never fires, which the fake reload harness
 * shows) and, without RT, his C NAC; +reload on C is the same on the server.
 *
 * The real client selection (cg_weapons.c), the real full Pmove and the
 * server's real use/reload step (BG_UpdateActivate), in moni_test.c's frame
 * order, at 8, 16 and 33ms commands, with and without Sleight of Hand: the
 * SPAS's pump and the M300's bolt (the window), the Masterkey's (its bolt 1ms
 * into its pump: nothing moves) and the G19's SF (it owes nothing, so there is
 * no window). X is first seen by pmove on the command after its own (the
 * server's use step sets the bit after the command), a Y's selection likewise.
 *
 * Every command is counted from the action's landmarks, read off a run with
 * nothing else pressed and checked against the tables, and every time from
 * the game's tables. The test only presses buttons; nothing in the game names
 * what it finds. */
#include "../../code/cgame/cg_weapons.c"
#include "masterkey_selection_stubs.h"
#include "../../code/qcommon/qcommon.h"

cg_t cg;
cgs_t cgs;
cvar_t *cl_shownet;
static snapshot_t snapshot;
static int checks, swapQueued, msec;
static int oddCmd = -1, oddMsec;	/* one command of another length (a frame's own time) */
static char weaponArgument[16];
static pmove_t move;
static bg_activate_t use;
static int cmdValue;
static int forward;	/* the move a command carries (a sprint needs forward) */
static int frozen;	/* the server freezes the player on this command */

/* slot 0's gun as the class gives it, the gun in hand, the attachment, whether
 * it is the slot's other mode, and the gun Y goes to (slot 1). */
typedef struct { int base, weapon, attachment; qboolean alternate; int other; const char *name; } gun_t;
static const gun_t guns[] = {
	{ WP_SHOTGUN, WP_SHOTGUN, 0, qfalse, WP_M16, "SPAS pump" },
	{ WP_M40A3, WP_M40A3, 0, qfalse, WP_M16, "M300 bolt" },
	{ WP_M16, WP_MASTERKEY, 0, qtrue, WP_SHOTGUN, "Masterkey pump" },
	{ WP_G19, WP_G19, BG_ATTACHMENT_SWITCH, qfalse, WP_M16, "G19 SF" }
};
enum { GUN_SPAS, GUN_M300, GUN_MASTERKEY, GUN_G19 };
static const gun_t *G;
static const char *where = "";
static int perk;	/* the class's first perk: Sleight of Hand times the reload clock */

#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL %d (%s, %d ms commands, %s, perk %d): %s\n", \
	__LINE__, G ? G->name : "-", msec, where, perk, #x); exit(1); } } while (0)
void QDECL Com_Printf(const char *fmt, ...) { (void)fmt; }
void QDECL Com_Error(int code, const char *fmt, ...) { (void)code; (void)fmt; abort(); }
void trap_SnapVector(float *v) { int i; for (i=0;i<3;i++) v[i]=rintf(v[i]); }
void trap_SendConsoleCommand(const char *text) {
	if (strcmp(text, "_peaceWeaponSwap\n")) abort();
	swapQueued = 1;	/* IN_WeaponSwap: this frame's command carries the bit */
}
const char *CG_Argv(int arg) { (void)arg; return weaponArgument; }
int PickupNoteTime(int weapon, int seq, int kind);

/* loadout_test.c's flat floor at z=0, for the full Pmove on the ground. */
static void FloorTrace(trace_t *tr, const vec3_t start, const vec3_t mins,
	const vec3_t maxs, const vec3_t end, int pass, int mask) {
	float s = start[2] + mins[2], e = end[2] + mins[2];
	(void)maxs; (void)pass; (void)mask;
	memset(tr, 0, sizeof(*tr)); tr->fraction = 1; VectorCopy(end, tr->endpos); tr->entityNum = ENTITYNUM_NONE;
	if (s < -0.01f) { tr->startsolid = qtrue; tr->allsolid = e < 0; tr->fraction = 0; VectorCopy(start, tr->endpos);
		tr->entityNum = ENTITYNUM_WORLD; tr->plane.normal[2] = 1; return; }
	if (e < 0) {
		float f = (s - 0.03125f) / (s - e); if (f < 0) f = 0;
		tr->fraction = f; tr->endpos[0] = start[0] + f * (end[0] - start[0]);
		tr->endpos[1] = start[1] + f * (end[1] - start[1]); tr->endpos[2] = start[2] + f * (end[2] - start[2]);
		tr->plane.normal[2] = 1; tr->entityNum = ENTITYNUM_WORLD; tr->contents = CONTENTS_SOLID;
	}
}
static int NoContents(const vec3_t p, int pass) { (void)p; (void)pass; return 0; }

#define PS (&cg.predictedPlayerState)
#define IN_Y 1	/* Y to slot 1's gun: from the underbarrel, the second press of the frame */

static int startMode;
static int Mode(void) { return ( PS->slotFlags[0] & BG_GUN_AUTO ) != 0; }
static int Owes(void) {
	bg_weaponInstance_t gun;
	BG_GetSlot(PS, 0, &gun);
	return ( gun.flags & ( G->alternate ? BG_GUN_ALT_UNCHAMBERED : BG_GUN_UNCHAMBERED ) ) != 0;
}
static int Ammo(void) {
	bg_weaponInstance_t gun;
	BG_GetSlot(PS, 0, &gun);
	return G->alternate ? gun.altAmmo : gun.ammo;
}
/* What the action closes is committed: the pump or bolt paid, the SF's mode. */
static int Closed(void) { return G->attachment ? Mode() != startMode : !Owes(); }

/* Slot 0's gun in hand and ready, slot 1's the other, a frag, standing on the
 * floor. The G19 starts a round down, as the pump's and the bolt's shot leaves
 * them, so a reload is open to every gun. */
static void Setup(void) {
	bg_class_t cl = *BG_Class(0);
	playerState_t *ps = &snapshot.ps;
	memset(&cg, 0, sizeof(cg)); memset(&snapshot, 0, sizeof(snapshot));
	memset(&move, 0, sizeof(move)); memset(&use, 0, sizeof(use));
	cl.slot[0] = G->base; cl.slot[1] = G->other;
	cl.attachments[0] = G->attachment; cl.attachments[1] = 0;
	cl.lethal = WP_FRAG; cl.lethalCount = BG_ClassEquipmentCount(WP_FRAG);
	cl.perk[0] = perk;
	CHECK(BG_ValidateClass(&cl));
	BG_ApplyClass(ps, &cl);
	BG_SpawnStance(ps);
	ps->stats[STAT_HEALTH] = 100;
	ps->pm_type = PM_NORMAL; ps->speed = BG_PLAYER_SPEED; ps->gravity = 800;
	ps->origin[2] = 24; ps->groundEntityNum = ENTITYNUM_WORLD; ps->commandTime = 1000;
	ps->slotFlags[0] &= ~BG_GUN_FIRST_DRAW; ps->slotFlags[1] &= ~BG_GUN_FIRST_DRAW;
	if (G->alternate) ps->slotFlags[0] |= BG_GUN_ALTERNATE;
	BG_SelectSlot(ps, 0);
	ps->weapon = BG_ActiveSlotWeapon(ps);
	ps->weaponstate = WEAPON_READY; ps->weaponTime = 0; ps->weaponAnimTime = -1; ps->weaponDraw = WDRAW_NORMAL;
	if (G->attachment) ps->ammo[G->weapon]--;
	cg.snap = &snapshot; cg.predictedPlayerState = *ps; cg.time = 1000;
	CG_Respawn();
	move.ps = PS; move.trace = FloorTrace; move.pointcontents = NoContents;
	move.tracemask = MASK_PLAYERSOLID;
	CG_ValidateWeaponSelect();
	cmdValue = BG_WeaponCommand(&snapshot.ps, cg.weaponSelectSlot, cg.weaponSelectAlternate);
	swapQueued = 0; forward = 0; frozen = 0;
	startMode = Mode();
	CHECK(PS->weapon == G->weapon && BG_HasSelector(ps, G->weapon) == (G->attachment != 0));
}

/* What each command left, and the state and the command it ran on. */
typedef struct {
	int weapon, state, wt, at, seq, owes, ammo, took, settleClock, closed, action, fired, notetrack;
	playerState_t before, after;
	usercmd_t cmd;
} rec_t;
#define MAXREC 1200
static rec_t R[MAXREC];
static int nR;

/* One client frame: bound commands, the command, the server running it, the draw. */
static void Frame(int buttons, int keys) {
	int seq, m;
	rec_t *r;
	CHECK(nR < MAXREC);
	r = &R[nR++];
	m = nR - 1 == oddCmd ? oddMsec : msec;
	if (keys & IN_Y) {
		if (G->alternate && cg.weaponSelectAlternate) CG_NextWeapon_f();
		CG_NextWeapon_f();
	}
	memset(&move.cmd, 0, sizeof(move.cmd));
	move.cmd.forwardmove = forward;
	move.cmd.buttons = buttons | (swapQueued ? BUTTON_WEAPON_SWAP : 0);
	move.cmd.weapon = cmdValue;
	move.cmd.serverTime = PS->commandTime + m;
	swapQueued = 0;
	if (frozen) PS->pm_flags |= PMF_FROZEN; else PS->pm_flags &= ~PMF_FROZEN;
	r->before = *PS; r->cmd = move.cmd;
	seq = PS->eventSequence;
	Pmove(&move);
	BG_UpdateActivate(PS, &use, move.cmd.buttons, qfalse, qfalse);
	cg.time += m;
	snapshot.ps = *PS;	/* own host: the next snapshot is this state */
	CG_ValidateWeaponSelect();
	cmdValue = BG_WeaponCommand(&snapshot.ps, cg.weaponSelectSlot, cg.weaponSelectAlternate);
	r->after = *PS;
	r->weapon = PS->weapon; r->state = PS->weaponstate; r->wt = PS->weaponTime; r->at = PS->weaponAnimTime;
	r->seq = PS->weaponAnimSeq; r->owes = Owes(); r->ammo = Ammo(); r->closed = Closed();
	r->took = ( PS->weapFlags & PWF_RELOAD_TOOK_DELAY ) != 0;
	r->settleClock = PS->reloadSettleClock;
	r->action = PS->weaponAction & WA_TYPE_MASK;
	r->fired = r->notetrack = 0;
	for (; seq < PS->eventSequence; seq++) {
		int ev = PS->events[seq & (MAX_PS_EVENTS - 1)] & ~EV_EVENT_BITS;
		if (ev == EV_FIRE_WEAPON && PS->eventParms[seq & (MAX_PS_EVENTS - 1)] == G->weapon) r->fired++;
		if (ev == EV_WEAPON_NOTETRACK) r->notetrack++;
	}
}

/* Whole commands a timer of that length keeps a gun busy. */
static int Frames(int ms) { return (ms + msec - 1) / msec; }

/* A script: buttons on a command, keys on its frame (a key's selection is
 * first seen on the next command), buttons held from a command on, a sprint's
 * forward from a command on, and a freeze. Command 0 begins the action: the
 * trigger for the pump and the bolt, the selector for the SF. */
typedef struct { int n, buttons, keys; } press_t;
static press_t script[8];
static int nScript, holdFrom, holdButtons, forwardFrom, frozenFrom, frozenTo;
static void Clear(void) { nScript = 0; holdFrom = forwardFrom = oddCmd = -1; holdButtons = 0; frozenFrom = frozenTo = 0; }
static void Press(int n, int buttons, int keys) {
	CHECK(nScript < (int)ARRAY_LEN(script));
	script[nScript].n = n; script[nScript].buttons = buttons; script[nScript].keys = keys; nScript++;
}
static void Seen(int n, int keys) { Press(n - 1, 0, keys); }	/* a key first seen on command n */
static void X(int n) { Press(n - 1, BUTTON_USE_RELOAD, 0); }	/* X first seen on command n */
static void Script(int len) {
	int n, i;
	Setup();
	nR = 0;
	for (n = 0; n < len; n++) {
		int b = n == 0 ? ( G->attachment ? BUTTON_SELECTFIRE : BUTTON_ATTACK ) : 0, k = 0;
		if (holdFrom >= 0 && n >= holdFrom) b |= holdButtons;
		for (i = 0; i < nScript; i++) if (script[i].n == n) { b |= script[i].buttons; k |= script[i].keys; }
		forward = forwardFrom >= 0 && n >= forwardFrom ? 127 : 0;
		frozen = n >= frozenFrom && n < frozenTo;
		Frame(b, k);
	}
	frozen = 0;
}
static int First(int from, int weapon, int state) {
	int n;
	for (n = from; n < nR; n++) if ((weapon < 0 || R[n].weapon == weapon) && (state < 0 || R[n].state == state)) return n;
	return -1;
}
static int FiredAfter(int from) {
	int n, fired = 0;
	for (n = from; n < nR; n++) fired += R[n].fired;
	return fired;
}

/* The landmarks, from a run with nothing else pressed (the trigger held from
 * the shot with held), checked against the tables: S the action's first
 * command, C its close note's (the delay runs out: the pump or bolt paid, the
 * SF's mode committed), E its end, READY. */
static int S, C, E, RUN;
static int open_, close_, length_;
static void Landmarks(qboolean held) {
	playerState_t ps;
	int n;
	where = held ? "baseline, trigger held" : "baseline";
	RUN = Frames(5000);
	Clear();
	if (held) { holdFrom = 0; holdButtons = BUTTON_ATTACK; }
	Script(RUN);
	S = C = E = -1;
	for (n = 0; n < nR; n++) {
		if (S < 0 && R[n].state == WEAPON_BOLTING) S = n;
		if (S >= 0 && C < 0 && R[n].closed) C = n;
		if (S >= 0 && E < 0 && R[n].state != WEAPON_BOLTING) { E = n; break; }
	}
	memset(&ps, 0, sizeof(ps)); ps.weapon = G->weapon;
	ps.weaponAnimSeq = G->attachment ? ASEQ_SELECT_AUTO : ASEQ_FIRE;
	open_ = G->attachment ? 0 : PickupNoteTime(G->weapon, ASEQ_FIRE, WNOTE_BOLT_OPEN);
	close_ = PickupNoteTime(G->weapon, ps.weaponAnimSeq, WNOTE_BOLT_CLOSED);
	length_ = BG_ActionLength(&ps);
	CHECK(open_ >= 0 && close_ > open_ && length_ > close_);
	/* the trigger let go, the action starts from READY on the command after the
	 * shot's last; held, from the lock's READY on the shot's last itself */
	CHECK(S == (G->attachment ? 0 : Frames(open_) + (held ? 0 : 1)));
	CHECK(C == S + Frames(close_ - open_) && E == S + Frames(length_ - open_) && C <= E);
	for (n = 0; n <= E; n++) {
		CHECK(R[n].notetrack == (n == C) && R[n].closed == (n >= C) && !R[n].took);
		if (n >= S && n < E) CHECK(R[n].state == WEAPON_BOLTING && R[n].weapon == G->weapon);
	}
	CHECK(R[E].state == WEAPON_READY);
	for (n = E; n < nR; n++) CHECK(R[n].state == WEAPON_READY && !R[n].fired);
}

/* The reload's tables: its first segment (a magazine's loop where there is no
 * start), that segment's first round, and the action's delay, open to close. */
static int FirstSeq(void) { return BG_WeaponReloadSegLength(G->weapon, RSEQ_START) > 0 ? RSEQ_START : RSEQ_LOOP; }
static int RoundTime(void) { return PickupNoteTime(G->weapon, FirstSeq(), WNOTE_MAG_IN); }
static int Bolt(void) { return close_ - open_; }
/* MW2's rechamberBoltTime as its weapon file has it: the table carries a 0 as a
 * 1ms bolt (the rechamber arms 0 as 1, 0x575BD8-0x575C03). */
static int RawBolt(void) { return Bolt() == 1 ? 0 : Bolt(); }
/* MW2's arithmetic, from the tables (0x576850): the reload's delayed action,
 * paying an owed action, re-arms its delay for the first round as the round's
 * time less the raw bolt (or 1 where that is not less), never under 1
 * (0x57691C-0x57697B), counted from the command it ran on, its overshoot
 * dropped (0x578B89-0x578B9C). */
static int Rearm(void) {
	int round = RoundTime(), t = round - (RawBolt() < round ? RawBolt() : 1);
	return t < 1 ? 1 : t;
}
/* A reload begun on C takes the delay: its delayed action runs on C, where the
 * reload's clock is 0, and the first round comes Rearm() later; with no round
 * in the first segment, the owed delay it was armed with stays, min(bolt,
 * segment). D is the command it runs out on. */
static int Window(int c) {
	int t;
	if (RoundTime() > 0) {
		t = Rearm();
	} else {
		t = Bolt();
		if (t > BG_WeaponReloadSegLength(G->weapon, FirstSeq())) t = BG_WeaponReloadSegLength(G->weapon, FirstSeq());
	}
	return c + Frames(BG_ReloadTime(&snapshot.ps, t));
}
/* An ordinary reload begun on command b: its first round's command. */
static int OrdinaryRound(int b) { return b + Frames(BG_ReloadTime(&snapshot.ps, RoundTime())); }
/* MW2's ordinary owed reload begun on command b: its settle, the action's delay
 * into the reload capped by the first round and the first segment (0x575CD9-
 * 0x575D43), and its first round, re-armed from the settle's command. */
static int Settle(int b) {
	int t = Bolt();
	if (RoundTime() > 0 && RoundTime() < t) t = RoundTime();
	if (BG_WeaponReloadSegLength(G->weapon, FirstSeq()) < t) t = BG_WeaponReloadSegLength(G->weapon, FirstSeq());
	return b + Frames(BG_ReloadTime(&snapshot.ps, t));
}
static int OwedRound(int b) { return Settle(b) + Frames(BG_ReloadTime(&snapshot.ps, Rearm())); }
/* Whether the reload's first segment loads a round: the branch of 576850 the
 * reload takes, read from the table (every shipped gun with an action has one;
 * a start with none keeps its delay, which loads nothing). */
static int HasRound(void) { return RoundTime() > 0; }
/* The first segment's whole length, on the reload clock. */
static int FirstLength(void) { return BG_ReloadTime(&snapshot.ps, BG_WeaponReloadSegLength(G->weapon, FirstSeq())); }
/* The rounds a magazine-in note puts in: a shell, or the whole magazine. */
static int AfterRound(int ammo) {
	const bg_weaponNote_t *n = BG_WeaponReload(G->weapon)->seg[FirstSeq()].notes;
	for (; n && n->note != WNOTE_NONE; n++) if (n->note == WNOTE_MAG_IN) {
		int full = BG_WeaponMagSize(G->weapon);
		return n->param > 0 ? MIN(full, ammo + n->param) : full;
	}
	return ammo;
}
/* What D loads: the first round, or with no round in the first segment nothing. */
static int Loaded(int ammo) { return HasRound() ? AfterRound(ammo) : ammo; }

/* 1. X first seen on C-1, nothing else: the reload begins on C out of the action
 * whose close note crossed on it, takes the delay (the bit), and the action is
 * paid on C with the close note's one event. Its first round comes on D, the
 * action's delay early (with no round in the first segment, D is a delay
 * command that loads nothing and raises no event); nothing else of the reload
 * moves: from where an ordinary reload's first round is in (or its first
 * segment over), every command is the ordinary reload's (X first seen on C:
 * begun on C+1), counted from each one's begin. */
static int D;
static void TestTakesTheDelay(void) {
	static rec_t ordinary[MAXREC];
	int n, nOrd, ammo, rel, rounds;
	where = "X on C-1";
	Clear(); X(C);
	Script(RUN);
	ammo = R[C - 1].ammo;
	CHECK(R[C - 1].owes && R[C - 1].state == WEAPON_BOLTING && !R[C - 1].took);
	CHECK(R[C].state == WEAPON_RELOADING && R[C].seq == RSEQ_START && R[C].at == 0 && R[C].took);
	CHECK(!R[C].owes && R[C].notetrack == 1 && R[C].ammo == ammo);
	D = Window(C);
	CHECK(D > C && D < nR);
	for (n = C; n < D; n++) CHECK(R[n].ammo == ammo && R[n].state == WEAPON_RELOADING && !R[n].owes);
	CHECK(R[D].ammo == Loaded(ammo) && R[D].notetrack == HasRound());
	/* the lock goes on it, unless the first segment ends there and the next one's is stamped */
	if (D < C + Frames(FirstLength())) CHECK(R[D].wt == 0);
	/* the round is earlier than an ordinary reload's would be by the action's delay */
	if (HasRound()) CHECK(R[D].ammo > ammo && D < OrdinaryRound(C));
	/* the bit lives through the reload's first segment only, and never on the wire after it */
	for (n = C; n < nR && R[n].state == WEAPON_RELOADING; n++) {
		if (R[n].seq != FirstSeq() && R[n].seq != RSEQ_START) CHECK(!R[n].took);
	}
	for (; n < nR; n++) CHECK(!R[n].took && R[n].state != WEAPON_RELOADING);
	CHECK(FiredAfter(1) == 0);
	nOrd = nR;
	memcpy(ordinary, R, sizeof(R[0]) * nR);
	/* the ordinary reload: X first seen on C */
	where = "X on C (ordinary)";
	Clear(); X(C + 1);
	Script(RUN);
	CHECK(R[C].state == WEAPON_BOLTING && !R[C].owes && R[C + 1].state == WEAPON_RELOADING && !R[C + 1].took);
	if (HasRound()) CHECK(R[OrdinaryRound(C + 1)].ammo == AfterRound(ammo) && R[OrdinaryRound(C + 1) - 1].ammo == ammo);
	/* from where the ordinary round is in, the two are the same reload */
	rounds = 0;
	for (rel = HasRound() ? Frames(BG_ReloadTime(&snapshot.ps, RoundTime())) : Frames(FirstLength());
	     C + rel < nOrd && C + 1 + rel < nR; rel++) {
		const rec_t *m = &ordinary[C + rel], *o = &R[C + 1 + rel];
		CHECK(m->state == o->state && m->seq == o->seq && m->at == o->at && m->wt == o->wt);
		CHECK(m->ammo == o->ammo && m->owes == o->owes && m->weapon == o->weapon);
		CHECK(m->after.ammoReserve[G->weapon] == o->after.ammoReserve[G->weapon]);
		if (m->state != WEAPON_RELOADING) rounds++;
		if (rounds > 2) break;
	}
	CHECK(rounds > 2);
	where = "";
}

/* 2. Y first seen on D (X on C-1): the next gun in hand on D, nothing put down,
 * the action paid and the round lost. A command earlier or later, and on any
 * command between C and D, a whole drop with the action paid (on D+1 the round
 * is in). On C itself the plain NAC: instant, the action owed. */
static void Swap(int k, int *instant, int *paid, int *ammo) {
	int up;
	Clear(); X(C); Seen(k, IN_Y);
	Script(k + Frames(BG_WeaponDropTime(G->weapon)) + Frames(BG_WeaponRaiseTime(G->other)) + 4);
	up = First(k, G->other, -1);
	CHECK(up >= k);
	*instant = R[k].weapon == G->other && R[k].state == WEAPON_RAISING;
	if (!*instant) {
		CHECK(R[k].weapon == G->weapon && R[k].state == WEAPON_DROPPING && R[k].wt == BG_WeaponDropTime(G->weapon));
		CHECK(up - k == Frames(BG_WeaponDropTime(G->weapon)));
	}
	*paid = !R[up].owes;
	*ammo = R[up].ammo;
	CHECK(FiredAfter(1) == 0);
}
static void TestTheWindow(void) {
	int k, instant, paid, ammo, shot;
	Clear(); Script(C + 1);
	shot = R[C].ammo;
	for (k = C; k <= D + 1; k++) {
		where = "X on C-1, Y on k";
		Swap(k, &instant, &paid, &ammo);
		CHECK(instant == (k == C || k == D));
		CHECK(paid == (k > C));
		CHECK(ammo == (k > D ? Loaded(shot) : shot));
		/* the delay the reload took is the reload's: there while it reloads, gone
		 * once the gun is put away */
		if (k == D) CHECK(R[D - 1].took && !R[D + 1].took);
	}
	where = "";
}

/* 3. +reload pressed on C is the same reload: the bit, and the swap on D. X
 * first seen on C-2 begins the reload out of the action a command before its
 * close note, owing it: MW2's ordinary owed reload, settled the action's delay
 * into the reload (capped by the first round), where Y is the fastest NAC
 * (instant, owed), and Y on C the owner's skree (a whole drop, owed, the reload
 * lost); its first round is re-armed from the settle's command (kept as
 * reloadSettleClock through the first segment), so it can come a command
 * after an ordinary reload's would. X first seen on C begins an ordinary
 * reload on C+1: no window before its own first round. */
static void TestNeighbours(void) {
	int k, settle, round, owedStart = C - 1;
	where = "+reload on C";
	Clear(); Press(C, BUTTON_RELOAD, 0); Seen(D, IN_Y);
	Script(D + 4);
	CHECK(R[C].state == WEAPON_RELOADING && R[C].took && !R[C].owes && R[C].notetrack == 1);
	CHECK(R[D].weapon == G->other && R[D].state == WEAPON_RAISING && !R[D].owes && R[D].ammo == R[C].ammo);

	where = "X on C-2";
	Clear(); X(C - 1);
	Script(RUN);
	CHECK(R[owedStart].state == WEAPON_RELOADING && R[owedStart].owes && !R[owedStart].took);
	settle = Settle(owedStart);
	round = OwedRound(owedStart);
	for (k = owedStart; k < settle; k++) CHECK(R[k].owes && !R[k].took && !R[k].settleClock);
	CHECK(!R[settle].owes && R[settle].notetrack >= 1 && R[settle].settleClock == R[settle].at && R[settle].at > 0);
	/* kept through the first segment (its clock never restarts in it), then gone */
	for (k = settle; k < nR && R[k].state == WEAPON_RELOADING && R[k].seq == R[settle].seq && R[k].at >= R[settle].at; k++)
		CHECK(!R[k].took && R[k].settleClock == R[settle].at);
	CHECK(k < nR);
	for (; k < nR; k++) CHECK(!R[k].settleClock && !R[k].took);
	if (HasRound()) CHECK(R[round].ammo == AfterRound(R[owedStart].ammo) && R[round - 1].ammo == R[owedStart].ammo);
	/* the fastest NAC on the settle: instant, the action owed */
	Clear(); X(C - 1); Seen(settle, IN_Y);
	Script(settle + 4);
	CHECK(R[settle].weapon == G->other && R[settle].state == WEAPON_RAISING && R[settle].owes);
	/* a command later a whole drop, the action paid: the settle's clock is the
	 * reload's, gone with it */
	Clear(); X(C - 1); Seen(settle + 1, IN_Y);
	Script(settle + 4);
	CHECK(R[settle + 1].state == WEAPON_DROPPING && !R[settle + 1].owes && !R[settle + 2].settleClock);
	/* the skree: Y on C, a whole drop, the action owed, nothing loaded */
	Clear(); X(C - 1); Seen(C, IN_Y);
	Script(C + Frames(BG_WeaponDropTime(G->weapon)) + 4);
	CHECK(R[C].weapon == G->weapon && R[C].state == WEAPON_DROPPING && R[C].wt == BG_WeaponDropTime(G->weapon));
	k = First(C, G->other, -1);
	CHECK(k - C == Frames(BG_WeaponDropTime(G->weapon)) && R[k].owes && R[k].ammo == R[owedStart].ammo);

	where = "X on C";
	for (k = C + 2; k <= (HasRound() ? OrdinaryRound(C + 1) : C + Frames(FirstLength())); k++) {
		Clear(); X(C + 1); Seen(k, IN_Y);
		Script(k + 2);
		CHECK(R[C + 1].state == WEAPON_RELOADING && !R[C + 1].took);
		CHECK((R[k].weapon == G->other) == (HasRound() && k == OrdinaryRound(C + 1)));
	}
	where = "";
}

/* 4. On D the round's command is a delay command (MW2's): a knife pressed on it
 * is lost and the round seats; equipment's quick drop and a sprint's lowering
 * are spent on it (MW2's path A), so the frag is prepared on D and the gun is
 * lowered for the sprint on D, the round lost. On D-1 each is ordinary. And it
 * is the reload's only delay command in its first segment after C: a knife
 * pressed on any other is taken (the settle an owed reload would have, the
 * action's delay into it, is no delay of this one, which owes nothing). */
static void TestOnTheWindow(void) {
	int k, shot;
	Clear(); Script(C + 1);
	shot = R[C].ammo;
	where = "knife in the first segment";
	for (k = C + 1; k < C + Frames(FirstLength()); k++) {
		Clear(); X(C); Press(k, BUTTON_MELEE, 0);
		Script(k + 1);
		CHECK((R[k].weapon == WP_KNIFE) == (k != D));
	}
	for (k = D - 1; k <= D; k++) {
		if (k <= C) continue;	/* C is a delay command itself */
		where = "knife";
		Clear(); X(C); Press(k, BUTTON_MELEE, 0);
		Script(k + 4);
		if (k == D) {
			CHECK(R[D].weapon == G->weapon && !R[D].action && R[D].state == WEAPON_RELOADING);
			CHECK(R[D].ammo == Loaded(shot));
		} else {
			CHECK(R[k].weapon == WP_KNIFE && R[k].action == WA_MELEE);
		}
		where = "frag";
		Clear(); X(C); Press(k, BUTTON_LETHAL, 0);
		Script(k + Frames(BG_WeaponQuickDropTime(G->weapon)) + 4);
		if (k == D) {
			CHECK(R[D].weapon == WP_FRAG && R[D].action == WA_LETHAL);
		} else {
			CHECK(R[k].weapon == G->weapon && R[k].state == WEAPON_DROPPING);
			CHECK(R[k].wt == BG_WeaponQuickDropTime(G->weapon));
		}
		CHECK(R[First(k, WP_FRAG, -1)].ammo == shot && !R[k].owes);
		where = "sprint";
		Clear(); X(C); Press(k, BUTTON_SPRINT, 0); forwardFrom = k;
		Script(k + 4);
		CHECK(PS->pm_flags & PMF_SPRINTING);
		if (k == D) {
			CHECK(R[D].state == WEAPON_SPRINTING && R[D].ammo == shot);
		} else {
			CHECK(R[k].state == WEAPON_SPRINT_IN && R[k].wt == BG_WeaponSprintInTime(G->weapon));
		}
	}
	where = "";
}

/* 5. The trigger. Pressed fresh on E, where the client's own gun (which never
 * has X's bit) is READY: the server fires nothing, and the reload and its window
 * are unchanged (a press in the start's first 0.4 is forgotten; a magazine's
 * reload is never stopped). Held from the shot: the action starts a command
 * sooner (the lock's READY), so does C, and the window is the same from it. */
static void TestTrigger(void) {
	int c = C, d = D, shot, e = E;
	Clear(); Script(C + 1);
	shot = R[C].ammo;
	where = "RT on E";
	if (e < d) {
		Clear(); X(c); Press(e, BUTTON_ATTACK, 0); Seen(d, IN_Y);
		Script(d + 4);
		CHECK(FiredAfter(1) == 0 && R[e].state == WEAPON_RELOADING && R[e].took);
		CHECK(R[d].weapon == G->other && R[d].state == WEAPON_RAISING && !R[d].owes && R[d].ammo == shot);
		Clear(); X(c); Press(e, BUTTON_ATTACK, 0);
		Script(d + 2);
		CHECK(FiredAfter(1) == 0 && R[d].ammo == Loaded(shot) && R[d - 1].ammo == shot);
	}
	where = "trigger held";
	Landmarks(qtrue);
	CHECK(C == c - 1);
	d = Window(C);
	Clear(); holdFrom = 0; holdButtons = BUTTON_ATTACK; X(C); Seen(d, IN_Y);
	Script(d + 2);
	CHECK(R[C].state == WEAPON_RELOADING && R[C].took && !R[C].owes);
	CHECK(R[d].weapon == G->other && R[d].state == WEAPON_RAISING && !R[d].owes && R[d].ammo == shot);
	CHECK(FiredAfter(1) == 0);
	Clear(); holdFrom = 0; holdButtons = BUTTON_ATTACK; X(C); Seen(d - 1, IN_Y);
	Script(d + 2);
	CHECK(R[d - 1].state == WEAPON_DROPPING && R[d].state == WEAPON_DROPPING);
	Landmarks(qfalse);
	where = "";
}

/* 6. Freeze. A frozen command takes no reload (the bit is dropped), so frozen
 * from C nothing begins at all; a reload begun on C and frozen from the next
 * command keeps its clock, and its round lands on D. */
static void TestFreeze(void) {
	int n, shot;
	Clear(); Script(C + 1);
	shot = R[C].ammo;
	where = "frozen from C";
	Clear(); X(C); frozenFrom = C; frozenTo = D + 4;
	Script(D + 8);
	for (n = C; n < nR; n++) CHECK(R[n].state != WEAPON_RELOADING && !R[n].took);
	where = "frozen after C";
	Clear(); X(C); frozenFrom = C + 1; frozenTo = D + 4;
	Script(D + 4);
	CHECK(R[C].took && R[D].ammo == Loaded(shot) && R[D - 1].ammo == shot);
	where = "";
}

/* 7. The snapshot carries the fact. The server's state after a command between
 * C and D, written and read through the real codec, is a client's base; its own
 * commands replayed from it through the real Pmove reach the same D: the instant
 * swap with the action paid. So does an owed reload's settle clock: from a base
 * between the settle and the first round, the round lands where the server's
 * did. */
static void Replay(int k, int to) {
	byte data[MAX_MSGLEN]; msg_t msg; playerState_t zero, ps;
	pmove_t pmv;
	int n;
	memset(&zero, 0, sizeof(zero));
	MSG_Init(&msg, data, sizeof(data)); MSG_WriteDeltaPlayerstate(&msg, &zero, &R[k].after);
	CHECK(!msg.overflowed); MSG_BeginReading(&msg);
	MSG_ReadDeltaPlayerstate(&msg, &zero, &ps);
	CHECK(ps.weapFlags == R[k].after.weapFlags && ps.reloadSettleClock == R[k].after.reloadSettleClock);
	memset(&pmv, 0, sizeof(pmv));
	pmv.ps = &ps; pmv.trace = FloorTrace; pmv.pointcontents = NoContents; pmv.tracemask = MASK_PLAYERSOLID;
	for (n = k + 1; n <= to; n++) {
		pmv.cmd = R[n].cmd;
		Pmove(&pmv);
		CHECK(ps.weapon == R[n].after.weapon && ps.weaponstate == R[n].after.weaponstate);
		CHECK(ps.weaponTime == R[n].after.weaponTime && ps.weaponAnimTime == R[n].after.weaponAnimTime);
		CHECK(ps.weaponAnimSeq == R[n].after.weaponAnimSeq && ps.weapFlags == R[n].after.weapFlags);
		CHECK(ps.reloadSettleClock == R[n].after.reloadSettleClock);
		CHECK(ps.stats[STAT_UNCHAMBERED] == R[n].after.stats[STAT_UNCHAMBERED]);
		CHECK(ps.ammo[G->weapon] == R[n].after.ammo[G->weapon]);
		CHECK(!memcmp(ps.slotAmmo, R[n].after.slotAmmo, sizeof(ps.slotAmmo)));
		CHECK(!memcmp(ps.slotFlags, R[n].after.slotFlags, sizeof(ps.slotFlags)));
	}
}
static void TestReplay(void) {
	int bases[4], b, k, settle, round;
	where = "replay";
	Clear(); X(C); Seen(D, IN_Y);
	Script(D + 4);
	CHECK(R[D].weapon == G->other && R[D].state == WEAPON_RAISING && !R[D].owes);
	bases[0] = C; bases[1] = C + 1; bases[2] = (C + D) / 2; bases[3] = D - 1;
	for (b = 0; b < 4; b++) {
		k = bases[b];
		if (k < C || k >= D) continue;
		CHECK(( R[k].after.weapFlags & PWF_RELOAD_TOOK_DELAY ) && R[k].after.weaponstate == WEAPON_RELOADING);
		Replay(k, D);
		CHECK(R[D].weapon == G->other && R[D].state == WEAPON_RAISING);
	}
	where = "replay, owed";
	Clear(); X(C - 1);
	settle = Settle(C - 1); round = OwedRound(C - 1);
	Script(round + 2);
	CHECK(round > settle + 1 && R[settle].settleClock > 0);
	bases[0] = settle - 1; bases[1] = settle; bases[2] = (settle + round) / 2; bases[3] = round - 1;
	for (b = 0; b < 4; b++) {
		k = bases[b];
		CHECK(R[k].state == WEAPON_RELOADING && R[k].settleClock == (k >= settle ? R[settle].at : 0));
		Replay(k, round + 1);
	}
	CHECK(R[round].ammo > R[round - 1].ammo);
	where = "";
}

/* The pump and the bolt: the window. */
static void TestWindowGun(void) {
	Landmarks(qfalse);
	CHECK(S + 1 < C && C < E);
	TestTakesTheDelay();
	TestTheWindow();
	TestNeighbours();
	TestOnTheWindow();
	TestTrigger();
	TestFreeze();
	TestReplay();
}

/* The Masterkey: MW2's rechamberBoltTime 0, armed as 1 (the table's), so its
 * reload takes the delay, but the re-arm subtracts the raw 0 and its first
 * round comes where an ordinary reload's does: X first seen on its bolt's
 * command less one is, command for command, the ordinary reload begun a
 * command later, a command of another length that leaves the reload's clock a
 * millisecond short of the round does not load it, and the swap on its first
 * round is the ordinary reload NAC, the pump paid. X first seen on its
 * action's first command begins the reload owing it: it settles on the
 * reload's next command and its first round is re-armed from there, a command
 * after an ordinary reload's. */
static void TestMasterkey(void) {
	static rec_t taken[MAXREC];
	int n, nTaken, round, shot, b, target, whole, odd, at;
	Landmarks(qfalse);
	CHECK(C == S + 1);
	where = "X on C-1";
	Clear(); X(C);
	Script(RUN);
	CHECK(R[C].state == WEAPON_RELOADING && R[C].took && !R[C].owes && R[C].notetrack == 1);
	shot = R[C].ammo;
	D = Window(C);
	CHECK(D == OrdinaryRound(C));
	nTaken = nR; memcpy(taken, R, sizeof(R[0]) * nR);
	where = "X on C";
	Clear(); X(C + 1);
	Script(RUN);
	CHECK(R[C + 1].state == WEAPON_RELOADING && !R[C + 1].took);
	for (n = 0; C + n < nTaken && C + 1 + n < nR; n++) {
		const rec_t *m = &taken[C + n], *o = &R[C + 1 + n];
		CHECK(m->state == o->state && m->seq == o->seq && m->at == o->at && m->wt == o->wt);
		CHECK(m->ammo == o->ammo && m->owes == o->owes && m->weapon == o->weapon);
		/* the close note's event is on C, the reload's first command here */
		if (n > 0) CHECK(m->notetrack == o->notetrack);
	}
	round = D;
	where = "X on C-1, Y on the round";
	Clear(); X(C); Seen(round, IN_Y);
	Script(round + 4);
	CHECK(R[round].weapon == G->other && R[round].state == WEAPON_RAISING && !R[round].owes && R[round].ammo == shot);
	Clear(); X(C); Seen(round - 1, IN_Y);
	Script(round + 4);
	CHECK(R[round - 1].state == WEAPON_DROPPING && R[round].state == WEAPON_DROPPING);
	/* a command of another length: the reload's clock a millisecond short of
	 * the round on one command, the round on the next */
	where = "X on C-1, the clock 1ms short of the round";
	target = BG_ReloadTime(&snapshot.ps, RoundTime()) - 1;
	whole = target / msec; odd = target - whole * msec;
	at = C + whole + (odd > 0);
	Clear(); X(C); if (odd > 0) { oddCmd = at; oddMsec = odd; }
	Script(at + 3);
	CHECK(R[C].took && R[at].state == WEAPON_RELOADING && R[at].at == target);
	CHECK(R[at].ammo == shot && R[at + 1].ammo == AfterRound(shot));
	/* begun owing: settled on its next command, the round re-armed from there */
	where = "X on C-2";
	b = C - 1;
	Clear(); X(b);
	Script(OwedRound(b) + 2);
	CHECK(R[b].state == WEAPON_RELOADING && R[b].owes && !R[b].took && !R[b].settleClock);
	CHECK(Settle(b) == C && !R[C].owes && R[C].notetrack == 1 && R[C].settleClock == R[C].at);
	CHECK(OwedRound(b) == OrdinaryRound(b) + 1);
	CHECK(R[OwedRound(b)].ammo == AfterRound(shot) && R[OwedRound(b) - 1].ammo == shot);
	where = "";
}

/* The G19's SF owes nothing (owner's rule), so a reload begun on its click's
 * command takes no delay: an ordinary reload, no delay command before its
 * magazine, and a Y on any command after the click and before the magazine a
 * whole drop. On the click itself, the SF NAC. */
static void TestSF(void) {
	int k, mag, round;
	Landmarks(qfalse);
	where = "X on the click less one";
	Clear(); X(C);
	Script(RUN);
	CHECK(R[C].state == WEAPON_RELOADING && !R[C].took && R[C].closed && R[C].notetrack == 1);
	for (k = 0; k < nR; k++) CHECK(!R[k].took);
	round = OrdinaryRound(C);
	mag = R[C].ammo;
	CHECK(R[round].ammo == AfterRound(mag) && R[round - 1].ammo == mag);
	for (k = C; k <= round; k++) {
		Clear(); X(C); Seen(k, IN_Y);
		Script(k + 2);
		CHECK((R[k].weapon == G->other && R[k].state == WEAPON_RAISING) == (k == C || k == round));
	}
	where = "";
}

/* 8. The close note and the action's end in one Pmove step: the SPAS's 18ms
 * tail, at every command length that puts both in one command. The trigger let
 * go, step 4c leaves the gun READY on that command, its close note having paid
 * the action, and a reload begun on it takes the delay. Held from the shot,
 * MW2's lock ends the action at the top of that command, before its close note
 * can pay it (FinishRechamber, 578b06-578b0f), but the delay ran out all the
 * same (578b7b): a reload begun on it finds the action still owed and its
 * delayed action pays it there (576850), taking the delay. Either way the
 * window is the same, counted from that command. Without X the held trigger
 * works the action again (trigger_test.c's TestHeldEndOnTheBolt), and the
 * trigger let go and pressed again on that command fires on the next: MW2's
 * CheckForRechamber pays, finishes the rechamber and returns 1 there
 * (575b51-575b6b), and its hand step returns before its fire check (57946e). */
static void TestSharedStep(void) {
	int rate, held, c, d, shot, shared = 0;
	G = &guns[GUN_SPAS]; perk = PERK_NONE;
	open_ = PickupNoteTime(G->weapon, ASEQ_FIRE, WNOTE_BOLT_OPEN);
	close_ = PickupNoteTime(G->weapon, ASEQ_FIRE, WNOTE_BOLT_CLOSED);
	length_ = BG_WeaponFireLength(G->weapon);
	for (rate = 8; rate <= 66; rate++) {
		msec = rate;
		if (Frames(close_ - open_) != Frames(length_ - open_)) continue;
		shared++;
		for (held = 0; held < 2; held++) {
			where = held ? "close and end in one step, trigger held" : "close and end in one step";
			c = Frames(open_) + (held ? 0 : 1) + Frames(close_ - open_);
			Clear(); if (held) { holdFrom = 0; holdButtons = BUTTON_ATTACK; }
			Script(c + 1);
			CHECK(R[c - 1].owes && R[c - 1].state == WEAPON_BOLTING);
			CHECK(R[c].owes == held && R[c].state == (held ? WEAPON_BOLTING : WEAPON_READY));
			if (!held) {
				Clear(); holdFrom = c; holdButtons = BUTTON_ATTACK;
				Script(c + 2);
				CHECK(!R[c].fired && R[c].state == WEAPON_READY && !R[c].owes && R[c + 1].fired == 1);
			}
			Clear(); if (held) { holdFrom = 0; holdButtons = BUTTON_ATTACK; } X(c);
			Script(c + 1);
			shot = R[c].ammo;
			CHECK(R[c].state == WEAPON_RELOADING && R[c].took && !R[c].owes && R[c].notetrack == 1);
			d = Window(c);
			Clear(); if (held) { holdFrom = 0; holdButtons = BUTTON_ATTACK; } X(c); Seen(d, IN_Y);
			Script(d + 2);
			CHECK(R[d].weapon == G->other && R[d].state == WEAPON_RAISING && !R[d].owes && R[d].ammo == shot);
			CHECK(FiredAfter(1) == 0);
			Clear(); if (held) { holdFrom = 0; holdButtons = BUTTON_ATTACK; } X(c); Seen(d - 1, IN_Y);
			Script(d + 2);
			CHECK(R[d - 1].state == WEAPON_DROPPING && R[d].state == WEAPON_DROPPING);
			Clear(); if (held) { holdFrom = 0; holdButtons = BUTTON_ATTACK; } X(c);
			Script(d + 2);
			CHECK(R[d].ammo == Loaded(shot) && R[d - 1].ammo == shot && R[d].state == WEAPON_RELOADING);
		}
	}
	CHECK(shared > 0);
	printf("%s: the close note and the action's end in one command at %d command lengths from 8 to 66ms\n", G->name, shared);
	where = "";
}

int main(void) {
	static const int rates[] = { 8, 16, 33 };
	int i, g;
	for (i = 0; i < (int)ARRAY_LEN(rates); i++) {
		msec = rates[i];
		for (perk = PERK_NONE; perk <= PERK_QUICK_RELOAD; perk += PERK_QUICK_RELOAD) {
			for (g = 0; g < (int)ARRAY_LEN(guns); g++) {
				G = &guns[g];
				switch (g) {
				case GUN_SPAS: case GUN_M300: TestWindowGun(); break;
				case GUN_MASTERKEY: TestMasterkey(); break;
				default: TestSF(); break;
				}
				if (g == GUN_SPAS || g == GUN_M300) {
					printf("%-15s %2d ms commands%s: C %3d, E %3d, D C+%d\n", G->name, msec,
						perk ? ", Sleight of Hand" : "", C, E, D - C);
				}
			}
		}
	}
	TestSharedStep();
	G = NULL;
	printf("PASS: %d checks of a reload that takes its gun's action delay (the M NAC's server half)\n", checks);
	return 0;
}
