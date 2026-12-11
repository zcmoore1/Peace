/* The public binds, played through the game.
 *
 * Players wrote these lines for MW2 at com_maxfps 57 (one of them, spasnac125,
 * at 125): each is the buttons of
 * one trick, timed in the command buffer's waits (macro_player.h has how a
 * bind's text becomes commands, in MW2 and in ioquake3 alike). They are not a
 * source for what MW2 does; MW2's code is. But a line that lands in MW2 names
 * the command its Y has to be first seen on, to the command, so the lines are
 * a check from outside on the tables and on the order of PM_Weapon: here each
 * one is played through the real client selection (cg_weapons.c), the real
 * full Pmove and the server's real use/reload step (BG_UpdateActivate) at the
 * 17ms of a 57 a second frame (spasnac125 at the 8 of 125), and has to land
 * on the command the game's own
 * tables give for its trick. A frame either side of it is a whole drop.
 *
 * The server's run is every command in order with the use step after each. A
 * client is the same commands through the same Pmove with no use step: it
 * never sets X's bit itself, and has it only from the server's state it
 * predicts from, so the tricks that live on that difference (the fake shot,
 * the M NAC's shot, the skree, the zoomload) are a replay from a state before
 * or after X's command.
 *
 * Every command is worked out from the bind's own text (the frame each token
 * ran in) and from the game's tables; nothing in the game names a trick, and
 * the test only presses the bind's buttons. Left out, with the reason, in
 * dev/MACROS.md: the binds whose numbers MW2's code as read does not give. */
#include "../../code/cgame/cg_weapons.c"
#include "masterkey_selection_stubs.h"
#include "../../code/qcommon/qcommon.h"
#include "macro_player.h"

cg_t cg;
cgs_t cgs;
cvar_t *cl_shownet;
static snapshot_t snapshot;
static int checks;
static int msec = MACRO_MSEC;
static char weaponArgument[16];
static pmove_t move;
static bg_activate_t use;
static int cmdValue;

/* A class: slot 0's gun is in hand (in its other mode for the Masterkey), slot
 * 1's is the gun Y goes to. */
typedef struct {
	int slot0, slot1, attachment;
	qboolean alternate;
	int perk, lethal;
	int roundDown;	/* the magazine starts this many rounds short, so a reload is open */
} class_t;
static const class_t *cls;
static int held, other;
static const char *where = "";

#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL %d (%s, gun %d, perk %d): %s\n", \
	__LINE__, where, held, cls ? cls->perk : 0, #x); exit(1); } } while (0)
void QDECL Com_Printf(const char *fmt, ...) { (void)fmt; }
void QDECL Com_Error(int code, const char *fmt, ...) { (void)code; (void)fmt; abort(); }
void trap_SnapVector(float *v) { int i; for (i=0;i<3;i++) v[i]=rintf(v[i]); }
void trap_SendConsoleCommand(const char *text) { (void)text; abort(); }	/* the selection sends no console text */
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

static class_t Class(int slot0, int slot1, int perk) {
	class_t c;
	memset(&c, 0, sizeof(c));
	c.slot0 = slot0; c.slot1 = slot1; c.perk = perk; c.lethal = WP_FRAG;
	return c;
}

/* The gun behind the class's own, as the shipped config's classes pair them. */
static int Behind(int gun) { return gun == WP_SHOTGUN ? WP_M40A3 : WP_SHOTGUN; }

/* ---- the shipped config ----
 * assets/baseq3/peace-macros.cfg is these lines ready to exec: each one under
 * Peace's button names in a variable of the bind's own name, the frame rate
 * they are written for, and the classes they need ("set class_<name>", whose
 * text sets that loadout). A line is listed under the class it needs; one
 * listed before the first class is one any class plays. The lines the tests
 * play are checked against the config's own text, and the class each is played
 * with against the class the config lists it under (the class strings carry
 * baseq3's weapon numbers, so that half is checked in that numbering only). */
#define CFG_PATH	"assets/baseq3/peace-macros.cfg"
#define CFG_SETS	64
typedef struct { char name[32], value[MAX_CVAR_VALUE_STRING]; int group, played; } cfgSet_t;
static cfgSet_t cfgSets[CFG_SETS];
static int nCfgSets;
static int IsClassSet(const cfgSet_t *s) { return !strncmp(s->name, "class_", 6); }
static int ConfigSet(const char *name) {
	int i;
	for (i = 0; i < nCfgSets; i++) if (!Q_stricmp(cfgSets[i].name, name)) return i;
	return -1;
}
/* Its "set <name> <value>" lines, in order. */
static void ReadConfig(void) {
	FILE *f = fopen(CFG_PATH, "r");
	char line[1024];
	int group = -1;
	where = "the shipped config";
	CHECK(f != NULL);
	while (fgets(line, sizeof(line), f)) {
		char *name = line + strspn(line, " \t"), *value, *end;
		cfgSet_t *s;
		if (strncmp(name, "set ", 4)) continue;
		name += 4;
		value = strchr(name, ' ');
		CHECK(value != NULL);
		*value++ = 0;
		if (*value == '"') { end = strchr(++value, '"'); CHECK(end != NULL); }
		else end = value + strcspn(value, "\r\n");
		*end = 0;
		CHECK(nCfgSets < CFG_SETS);
		s = &cfgSets[nCfgSets];
		CHECK(strlen(name) < sizeof(s->name) && strlen(value) < sizeof(s->value));
		strcpy(s->name, name); strcpy(s->value, value);
		s->played = 0;
		if (IsClassSet(s)) { group = nCfgSets; s->group = -1; }
		else s->group = group;
		nCfgSets++;
	}
	fclose(f);
	where = "";
}
#ifndef MISSIONPACK
/* The class a line is played with is the class the config lists it under. */
static void ShippedClass(const bg_class_t *cl) {
	static const char set[] = "set peace_loadout ";
	int i = ConfigSet(where), k;
	const cfgSet_t *g;
	bg_class_t shipped;
	if (i < 0 || cfgSets[i].group < 0) return;	/* not a line's play, or a line any class plays */
	g = &cfgSets[cfgSets[i].group];
	CHECK(!strncmp(g->value, set, sizeof(set) - 1) && BG_ParseClass(g->value + sizeof(set) - 1, &shipped));
	for (k = 0; k < SLOT_COUNT; k++) CHECK(shipped.slot[k] == cl->slot[k] && shipped.attachments[k] == cl->attachments[k]);
	for (k = 0; k < BG_PERK_SLOTS; k++) CHECK(shipped.perk[k] == cl->perk[k]);
	CHECK(shipped.lethal == cl->lethal && shipped.lethalCount == cl->lethalCount);
	CHECK(shipped.tactical == cl->tactical && shipped.tacticalCount == cl->tacticalCount);
	cfgSets[i].played = cfgSets[cfgSets[i].group].played = 1;
}
#endif

/* Slot 0's gun in hand and ready, drawn before, standing on the floor. */
static void Setup(const class_t *c) {
	bg_class_t cl = *BG_Class(0);
	playerState_t *ps = &snapshot.ps;
	cls = c;
	held = c->alternate ? WP_MASTERKEY : c->slot0;
	other = c->slot1;
	memset(&cg, 0, sizeof(cg)); memset(&snapshot, 0, sizeof(snapshot));
	memset(&move, 0, sizeof(move)); memset(&use, 0, sizeof(use));
	cl.slot[0] = c->slot0; cl.slot[1] = c->slot1;
	cl.attachments[0] = c->attachment; cl.attachments[1] = 0;
	cl.lethal = c->lethal; cl.lethalCount = BG_ClassEquipmentCount(c->lethal);
	cl.tactical = WP_FLASH; cl.tacticalCount = BG_ClassEquipmentCount(WP_FLASH);
	cl.perk[0] = c->perk; cl.perk[1] = cl.perk[2] = PERK_NONE;
	CHECK(BG_ValidateClass(&cl));
#ifndef MISSIONPACK
	ShippedClass(&cl);
#endif
	BG_ApplyClass(ps, &cl);
	BG_SpawnStance(ps);
	ps->stats[STAT_HEALTH] = 100;
	ps->pm_type = PM_NORMAL; ps->speed = BG_PLAYER_SPEED; ps->gravity = 800;
	ps->origin[2] = 24; ps->groundEntityNum = ENTITYNUM_WORLD; ps->commandTime = 1000;
	ps->slotFlags[0] &= ~BG_GUN_FIRST_DRAW; ps->slotFlags[1] &= ~BG_GUN_FIRST_DRAW;
	if (c->alternate) ps->slotFlags[0] |= BG_GUN_ALTERNATE;
	BG_SelectSlot(ps, 0);
	ps->weapon = BG_ActiveSlotWeapon(ps);
	ps->weaponstate = WEAPON_READY; ps->weaponTime = 0; ps->weaponAnimTime = -1; ps->weaponDraw = WDRAW_NORMAL;
	ps->ammo[held] -= c->roundDown;
	cg.snap = &snapshot; cg.predictedPlayerState = *ps; cg.time = 1000;
	CG_Respawn();
	move.ps = PS; move.trace = FloorTrace; move.pointcontents = NoContents;
	move.tracemask = MASK_PLAYERSOLID;
	CG_ValidateWeaponSelect();
	cmdValue = CG_UserCmdValue();
	CHECK(PS->weapon == held && PS->ammo[held] == BG_WeaponMagSize(held) - c->roundDown);
}

/* What a command left, and the state and the command it ran on. owes and ammo
 * are slot 0's gun's, in the mode it started in, wherever that gun is; latch is
 * a quick action's fired latch (its throw, or its cancel); fired counts the
 * gun's shots and threw anything else's (a throw, a knife's hit). */
typedef struct {
	int weapon, state, wt, at, seq, owes, ammo, action, latch, fired, threw, sprint, ads, took, bit;
	playerState_t before, after;
	usercmd_t cmd;
} rec_t;
#define MAXREC 420
static rec_t R[MAXREC];	/* the server's run */
static rec_t P[MAXREC];	/* a client's prediction of the same commands */
static int nR;

static void Note(rec_t *r, const playerState_t *ps, int seq) {
	bg_weaponInstance_t gun;
	BG_GetSlot(ps, 0, &gun);
	r->after = *ps;
	r->weapon = ps->weapon; r->state = ps->weaponstate; r->wt = ps->weaponTime; r->at = ps->weaponAnimTime;
	r->seq = ps->weaponAnimSeq;
	r->owes = ( gun.flags & ( cls->alternate ? BG_GUN_ALT_UNCHAMBERED : BG_GUN_UNCHAMBERED ) ) != 0;
	r->ammo = cls->alternate ? gun.altAmmo : gun.ammo;
	r->action = ps->weaponAction & WA_TYPE_MASK;
	r->latch = ( ps->weaponAction & WA_FIRED ) != 0;
	r->sprint = ( ps->pm_flags & PMF_SPRINTING ) != 0;
	r->ads = ( ps->pm_flags & PMF_ADS ) != 0;
	r->took = ( ps->weapFlags & PWF_RELOAD_TOOK_DELAY ) != 0;
	r->bit = ( ps->weapFlags & PWF_USE_RELOAD ) != 0;
	r->fired = r->threw = 0;
	for (; seq < ps->eventSequence; seq++) {
		if ((ps->events[seq & (MAX_PS_EVENTS - 1)] & ~EV_EVENT_BITS) != EV_FIRE_WEAPON) continue;
		if (ps->eventParms[seq & (MAX_PS_EVENTS - 1)] == held) r->fired++; else r->threw++;
	}
}

/* One client frame: the command, built from this frame's buttons and from what
 * the last frame's draw handed the client (the selection, and a Y's cancel of
 * equipment with it, for this command only: CL_SetUserCmdValue, CL_FinishMove),
 * the server running it and its use step, then the draw. */
static void Frame(int buttons, int forwardmove) {
	int seq;
	rec_t *r;
	CHECK(nR < MAXREC);
	r = &R[nR++];
	memset(&move.cmd, 0, sizeof(move.cmd));
	move.cmd.forwardmove = forwardmove;
	move.cmd.buttons = buttons | ((cmdValue & USERCMD_VALUE_SWAP_PRESS) ? BUTTON_WEAPON_SWAP : 0);
	move.cmd.weapon = cmdValue & ~USERCMD_VALUE_SWAP_PRESS;
	move.cmd.serverTime = PS->commandTime + msec;
	r->before = *PS; r->cmd = move.cmd;
	seq = PS->eventSequence;
	Pmove(&move);
	BG_UpdateActivate(PS, &use, move.cmd.buttons, qfalse, qfalse);
	cg.time += msec;
	snapshot.ps = *PS;	/* own host: the next snapshot is this state */
	CG_ValidateWeaponSelect();
	cmdValue = CG_UserCmdValue();
	Note(r, PS, seq);
}

/* The bind. Its key is read on command start: before that, the trigger alone
 * on command 0 (the shot the binds that begin with Y, Y are pressed after). */
static macro_t M;
static int start;
static int optWait, optDelta, optFirstRuns, optPressForward;
static void Plain(void) { optWait = -1; optDelta = 0; optFirstRuns = 2; optPressForward = MACRO_FORWARD; }
static void Weapnext(void) { CG_NextWeapon_f(); }
static void Play(const class_t *c, const char *text, int startCmd, int tail) {
	int n;
	Setup(c);
	start = startCmd;
	Macro_Begin(&M, text, Weapnext);
	M.waitIndex = optWait; M.waitDelta = optDelta; M.firstRuns = optFirstRuns; M.pressForward = optPressForward;
	nR = 0;
	for (n = 0; n < start || !Macro_Over(&M) || tail-- > 0; n++) {
		int buttons = 0, forwardmove = 0;
		if (n >= start) Macro_Frame(&M, &buttons, &forwardmove);
		else if (n == 0) buttons = BUTTON_ATTACK;
		Frame(buttons, forwardmove);
	}
	CHECK(!M.unknown);
}
/* The command the i-th weapnext's selection is first in: the one after its
 * frame's. The command a button is first in, and the first it is no longer in:
 * its own frames'. */
static int YCmd(int i) { CHECK(i < M.nY); return start + M.yFrame[i] + 1; }
static int Down(int bit) { CHECK(M.downFrame[Macro_BitIndex(bit)] >= 0); return start + M.downFrame[Macro_BitIndex(bit)]; }
static int Up(int bit) { CHECK(M.upFrame[Macro_BitIndex(bit)] >= 0); return start + M.upFrame[Macro_BitIndex(bit)]; }

/* A client's prediction of the commands from command n on, from the server's
 * state before it: the same Pmove with no use step. */
static void Replay(int from) {
	playerState_t ps = R[from].before;
	pmove_t pm;
	int n;
	memset(&pm, 0, sizeof(pm));
	pm.ps = &ps; pm.trace = FloorTrace; pm.pointcontents = NoContents; pm.tracemask = MASK_PLAYERSOLID;
	for (n = 0; n < from; n++) P[n] = R[n];
	for (n = from; n < nR; n++) {
		int seq = ps.eventSequence;
		P[n].before = ps; P[n].cmd = R[n].cmd;
		pm.cmd = R[n].cmd;
		Pmove(&pm);
		Note(&P[n], &ps, seq);
	}
}
static int First(const rec_t *r, int from, int weapon) {
	int n;
	for (n = from; n < nR; n++) if (r[n].weapon == weapon) return n;
	return -1;
}
static int Fired(const rec_t *r, int from) {
	int n, fired = 0;
	for (n = from; n < nR; n++) fired += r[n].fired;
	return fired;
}
static int Reloads(const rec_t *r, int from) {
	int n;
	for (n = from; n < nR; n++) if (r[n].state == WEAPON_RELOADING) return n;
	return -1;
}

/* ---- the tables ---- */
/* Whole commands a timer of that length keeps a gun busy. */
static int Frames(int ms) { return (ms + msec - 1) / msec; }
static int open_, close_, length_;
/* The class's gun in hand and its action: the fire clip's open and close notes
 * and the action's end. */
static void Use(const class_t *c) {
	playerState_t ps;
	Setup(c);
	memset(&ps, 0, sizeof(ps)); ps.weapon = held; ps.weaponAnimSeq = ASEQ_FIRE;
	open_ = PickupNoteTime(held, ASEQ_FIRE, WNOTE_BOLT_OPEN);
	close_ = PickupNoteTime(held, ASEQ_FIRE, WNOTE_BOLT_CLOSED);
	length_ = BG_ActionLength(&ps);
}
static int HasAction(void) { return open_ >= 0 && close_ > open_ && length_ > close_; }
/* A shot fired on command 0: its last command (READY at its end, the trigger let
 * go), the action's first, its close note's and its end. */
static int ShotEnd(void) { return Frames(open_); }
static int Bolt(void) { return close_ - open_; }
static int RawBolt(void) { return Bolt() == 1 ? 0 : Bolt(); }	/* MW2's rechamberBoltTime: the table carries its 0 as 1 */
static int FirstSeq(void) { return BG_WeaponReloadSegLength(held, RSEQ_START) > 0 ? RSEQ_START : RSEQ_LOOP; }
static int RoundTime(void) { return PickupNoteTime(held, FirstSeq(), WNOTE_MAG_IN); }
static int ReloadFrames(int t) { return Frames(BG_ReloadTime(&snapshot.ps, t)); }
/* MW2's reload delayed action re-arms the first round's delay as the round's
 * time less the action's (0x57691C-0x57697B). */
static int Rearm(void) {
	int round = RoundTime(), t = round - (RawBolt() < round ? RawBolt() : 1);
	return t < 1 ? 1 : t;
}
/* A reload begun on command b. Ordinary: its first round's command. Owing the
 * action: its settle, the action's delay into the reload capped by the first
 * round and the first segment, and its first round, re-armed from the settle. */
static int OrdinaryRound(int b) { return b + ReloadFrames(RoundTime()); }
static int Settle(int b) {
	int t = Bolt();
	if (RoundTime() > 0 && RoundTime() < t) t = RoundTime();
	if (BG_WeaponReloadSegLength(held, FirstSeq()) < t) t = BG_WeaponReloadSegLength(held, FirstSeq());
	return b + ReloadFrames(t);
}
static int OwedRound(int b) { return Settle(b) + ReloadFrames(Rearm()); }
/* The rounds the first magazine-in note puts in: a shell, or the whole magazine. */
static int AfterRound(int ammo) {
	const bg_weaponNote_t *n = BG_WeaponReload(held)->seg[FirstSeq()].notes;
	for (; n && n->note != WNOTE_NONE; n++) if (n->note == WNOTE_MAG_IN) {
		int full = BG_WeaponMagSize(held);
		return n->param > 0 ? MIN(full, ammo + n->param) : full;
	}
	return ammo;
}
/* A gun's whole holster on command y, and the other gun in hand when it is over. */
static void WholeDrop(int y) {
	CHECK(R[y].weapon == held && R[y].state == WEAPON_DROPPING && R[y].wt == BG_WeaponDropTime(held));
	CHECK(First(R, y, other) - y == Frames(BG_WeaponDropTime(held)));
}
static int Instant(const rec_t *r, int y) { return r[y].weapon == other && r[y].state == WEAPON_RAISING; }

/* ---- 0. the player's own rules, worked out by hand from Cbuf_Execute ---- */
static int yRan;
static void CountY(void) { yRan++; }
static void TestPlayer(void) {
	macro_t m;
	int b, f, s;
	char text[64];
	where = "the player";
	/* text behind waits that add up to S runs in buffer run S: frame S / 2 */
	for (s = 0; s <= 9; s++) {
		sprintf(text, "wait %d;+attack;-attack", s);
		Macro_Begin(&m, text, NULL);
		do { Macro_Frame(&m, &b, &f); } while (!Macro_Over(&m));
		CHECK(m.downFrame[0] == s / 2 && m.frame == s / 2 + 1 && !m.unknown);
		CHECK(b == BUTTON_ATTACK);	/* pressed and let go in one frame: still in its command */
		Macro_Frame(&m, &b, &f);
		CHECK(b == 0);
	}
	/* waits add up; "wait" is 1, "wait 0" none, a negative one 1 */
	Macro_Begin(&m, "wait;wait 0;wait -4;wait 2;weapnext;+usereload;wait 3;-usereload", CountY);
	yRan = 0;
	for (s = 0; s < 8; s++) {
		Macro_Frame(&m, &b, &f);
		/* the Y in run 4 (frame 2), X down in it and up in run 7 (frame 3) */
		CHECK(yRan == (s >= 2) && b == ((s == 2) ? BUTTON_USE_RELOAD : 0));
	}
	CHECK(m.nY == 1 && m.yFrame[0] == 2 && m.downFrame[Macro_BitIndex(BUTTON_USE_RELOAD)] == 2);
	CHECK(m.upFrame[Macro_BitIndex(BUTTON_USE_RELOAD)] == 3 && m.yWait[0] == 3 && Macro_Over(&m) && !m.unknown);
	/* a held button is in every command until the frame its release ran in */
	Macro_Begin(&m, "+speed_throw;wait 4;-speed_throw;+forward;wait 2;-forward", NULL);
	for (s = 0; s < 5; s++) {
		Macro_Frame(&m, &b, &f);
		CHECK(b == (s < 2 ? BUTTON_ADS : 0) && f == (s == 2 ? MACRO_FORWARD : 0));
	}
	/* MW2's names and Peace's press the same buttons; a name it does not know is flagged */
	Macro_Begin(&m, "+ads;+sprint;+lethal;+tactical;+melee;+reload", NULL);
	Macro_Frame(&m, &b, &f);
	CHECK(b == (BUTTON_ADS | BUTTON_SPRINT | BUTTON_LETHAL | BUTTON_TACTICAL | BUTTON_MELEE | BUTTON_RELOAD) && !m.unknown);
	Macro_Begin(&m, "+breath_sprint;+frag;+smoke;+speed_throw", NULL);
	Macro_Frame(&m, &b, &f);
	CHECK(b == (BUTTON_ADS | BUTTON_SPRINT | BUTTON_LETHAL | BUTTON_TACTICAL) && !m.unknown);
	Macro_Begin(&m, "+attack;+actionslot 4", NULL);
	Macro_Frame(&m, &b, &f);
	CHECK(m.unknown);
	/* a bound key's first frame of +forward can be a part of a frame; typed, it is all of it */
	Macro_Begin(&m, "+forward;wait 4;-forward", NULL);
	m.pressForward = 0;
	Macro_Frame(&m, &b, &f); CHECK(f == 0);
	Macro_Frame(&m, &b, &f); CHECK(f == MACRO_FORWARD);
	Macro_Frame(&m, &b, &f); CHECK(f == 0);
	where = "";
}

/* Each bind under Peace's button names is the same commands as under MW2's. */
static void TestNames(void) {
	int i, f;
	for (i = 0; i < L_COUNT; i++) {
		macro_t a, b;
		where = macroLines[i].name;
		Macro_Begin(&a, macroLines[i].mw2, NULL);
		Macro_Begin(&b, macroLines[i].peace, NULL);
		for (f = 0; f < 200 && !(Macro_Over(&a) && Macro_Over(&b)); f++) {
			int ba, fa, bb, fb;
			Macro_Frame(&a, &ba, &fa);
			Macro_Frame(&b, &bb, &fb);
			CHECK(ba == bb && fa == fb && a.nY == b.nY);
		}
		CHECK(Macro_Over(&a) && Macro_Over(&b) && !a.unknown && !b.unknown && a.nTok == b.nTok);
	}
	where = "";
}

/* ---- 1. the NACs ----
 * Shoot and reload: the reload begins owing the pump or bolt, and its delayed
 * action settles the debt the action's delay into the reload. Y first seen on
 * that command is the NAC (instant, the action owed); equipment pressed on it
 * is in hand at once, its drop spent. The reload NACs wait for a round
 * instead: Y first seen on its command is instant, the round lost. An owed
 * reload's first round is re-armed from its settle; an ordinary reload's is
 * where the table has it; and a shotgun's later shells come a pass apart, each
 * pass counted afresh from the command the one before it ended on. +reload
 * begins the reload on its own command, X on the command after it (the
 * server's use step sets the bit after the command). */
enum { ON_SETTLE, ON_SETTLE_EQUIPMENT, ON_OWED_ROUND, ON_ROUND, ON_PASS };
typedef struct { int line, gun, perk, roundDown, kind, passes, maxfps; } nac_t;
static const nac_t nacs[] = {
	{ L_SPASNAC, WP_SHOTGUN, PERK_MUSCLE_MEMORY, 0, ON_SETTLE, 0, MACRO_MAXFPS },
	{ L_SPASMARANAC, WP_SHOTGUN, PERK_NONE, 0, ON_SETTLE, 0, MACRO_MAXFPS },
	{ L_SPASNACM, WP_SHOTGUN, PERK_NONE, 0, ON_SETTLE, 0, MACRO_MAXFPS },
	{ L_SPASNACEQ, WP_SHOTGUN, PERK_MUSCLE_MEMORY, 0, ON_SETTLE_EQUIPMENT, 0, MACRO_MAXFPS },
	{ L_SPASRELOADNAC, WP_SHOTGUN, PERK_MUSCLE_MEMORY, 0, ON_OWED_ROUND, 0, MACRO_MAXFPS },
	/* the same trick at 125 a second: its 39 commands are the settle's 29 and the
	 * re-armed round's 10, where a round left on the reload's own clock is 38 */
	{ L_SPASNAC125, WP_SHOTGUN, PERK_MUSCLE_MEMORY, 0, ON_OWED_ROUND, 0, 125 },
	/* the third pass's shell: the start's 30 commands and three passes of 20,
	 * where the reload's times end to end are a command less */
	{ L_3SPASNAC, WP_SHOTGUN, PERK_MUSCLE_MEMORY, 3, ON_PASS, 3, MACRO_MAXFPS },
	{ L_INTERNAC, WP_M40A3, PERK_MUSCLE_MEMORY, 0, ON_SETTLE, 0, MACRO_MAXFPS },
	{ L_INTERNACM, WP_M40A3, PERK_NONE, 0, ON_SETTLE, 0, MACRO_MAXFPS },
	{ L_INTERRELOADNAC, WP_M40A3, PERK_MUSCLE_MEMORY, 1, ON_ROUND, 0, MACRO_MAXFPS },
	{ L_INTERMARARNAC, WP_M40A3, PERK_NONE, 1, ON_ROUND, 0, MACRO_MAXFPS }
};
#define NACS ((int)ARRAY_LEN(nacs))
static int nacB, nacW, nacY, nacShoots;
static class_t nacClass;
/* The rounds a magazine-in note of that segment puts in: a shell, or the whole magazine. */
static int AfterNote(int seq, int ammo) {
	const bg_weaponNote_t *n = BG_WeaponReload(held)->seg[seq].notes;
	for (; n && n->note != WNOTE_NONE; n++) if (n->note == WNOTE_MAG_IN) {
		int full = BG_WeaponMagSize(held);
		return n->param > 0 ? MIN(full, ammo + n->param) : full;
	}
	return ammo;
}
static int PlayNac(const nac_t *t) {
	int reload = Macro_BitIndex(BUTTON_RELOAD);
	msec = 1000 / t->maxfps;
	nacClass = Class(t->gun, Behind(t->gun), t->perk);
	nacClass.roundDown = t->roundDown;
	Use(&nacClass);
	Play(&nacClass, macroLines[t->line].mw2, 0, Frames(BG_WeaponDropTime(held)) + 8);
	nacShoots = M.downFrame[Macro_BitIndex(BUTTON_ATTACK)] >= 0;
	nacB = M.downFrame[reload] >= 0 ? M.downFrame[reload] : Down(BUTTON_USE_RELOAD) + 1;
	switch (t->kind) {
	case ON_OWED_ROUND: nacW = OwedRound(nacB); break;
	case ON_ROUND: nacW = OrdinaryRound(nacB); break;
	case ON_PASS:
		nacW = nacB + ReloadFrames(BG_WeaponReloadSegLength(held, RSEQ_START)) +
			t->passes * ReloadFrames(PickupNoteTime(held, RSEQ_LOOP, WNOTE_MAG_IN));
		break;
	default: nacW = Settle(nacB); break;
	}
	if (t->kind == ON_SETTLE_EQUIPMENT) {
		nacY = Down(BUTTON_TACTICAL);
		return R[nacY].weapon == WP_FLASH && R[nacY].action == WA_TACTICAL && !R[nacY].latch;
	}
	nacY = YCmd(0);
	return Instant(R, nacY);
}
static void TestNacs(void) {
	int i, d, k;
	for (i = 0; i < NACS; i++) {
		const nac_t *t = &nacs[i];
		int left, atW, landed, wait, settles = t->kind == ON_SETTLE || t->kind == ON_SETTLE_EQUIPMENT;
		where = macroLines[t->line].name;
		Plain();
		landed = PlayNac(t);
		wait = t->kind == ON_SETTLE_EQUIPMENT ? M.downWait[Macro_BitIndex(BUTTON_TACTICAL)] : M.yWait[0];
		/* the rounds left by the bind's shot, and the rounds in the magazine as its
		 * trick lands: a shotgun's earlier shells are in, the one that lands is not */
		left = BG_WeaponMagSize(held) - t->roundDown - nacShoots;
		atW = left;
		if (t->kind == ON_PASS) for (atW = AfterNote(RSEQ_START, left), k = 1; k < t->passes; k++) atW = AfterNote(RSEQ_LOOP, atW);
		CHECK(HasAction() && RoundTime() > 0);
		if (nacShoots) {
			/* the shot on the command the trigger is in, and nothing else fired */
			CHECK(Down(BUTTON_ATTACK) == 0 && R[0].fired == 1 && R[0].ammo == left && Fired(R, 1) == 0);
			CHECK(nacB <= ShotEnd() + 1);	/* the reload is taken out of the shot or its READY command */
		} else {
			CHECK(Fired(R, 0) == 0);
		}
		CHECK(R[nacB].state == WEAPON_RELOADING && Reloads(R, 0) == nacB && R[nacB].owes == nacShoots);
		/* the bind's Y is first seen on the command the tables give, and it is instant there */
		CHECK(nacY == nacW);
		CHECK(landed && R[nacW - 1].weapon == held && R[nacW - 1].state == WEAPON_RELOADING);
		CHECK(R[nacW].ammo == atW && R[nacW].owes == settles && R[nacW - 1].ammo == atW);
		if (t->kind == ON_PASS) CHECK(atW == left + t->passes && atW < BG_WeaponMagSize(held));	/* the reload was not over */
		/* a frame earlier or later: the whole drop (equipment's quick drop) */
		for (d = -2; d <= 2; d += 4) {
			Plain(); optWait = wait; optDelta = d;
			CHECK(!PlayNac(t) && nacY == nacW + d / 2);
			if (t->kind == ON_SETTLE_EQUIPMENT) {
				CHECK(R[nacY].weapon == held && R[nacY].state == WEAPON_DROPPING && R[nacY].wt == BG_WeaponQuickDropTime(held));
			} else {
				WholeDrop(nacY);
			}
			if (d < 0) CHECK(R[nacY].ammo == atW && R[nacY].owes == settles);
			else CHECK(R[nacY].ammo == (settles ? atW : AfterNote(t->kind == ON_PASS ? RSEQ_LOOP : FirstSeq(), atW)) && !R[nacY].owes);
		}
	}
	msec = MACRO_MSEC;
	where = "";
}

/* The run that reads the key. Every bind above has its shot and its X in the
 * key's own run, so its Y lands only if text behind waits that add up to S runs
 * S runs after the key's, and the key's run is the frame's first. Were it the
 * frame's second (one run left in the key's frame), the binds whose only wait
 * is odd would be a frame late; were the text a run early (three in the key's
 * frame), those whose only wait is even would be a frame early. (spasnac,
 * spasmaranac, spasnac125 and spasnaceq have their reload behind a wait too,
 * so it moves with their Y.) */
static void TestKeyRun(void) {
	int runs, i, lands[4][NACS];
	where = "the key's run";
	for (runs = 1; runs <= 3; runs++) {
		for (i = 0; i < NACS; i++) {
			Plain(); optFirstRuns = runs;
			lands[runs][i] = PlayNac(&nacs[i]) && nacY == nacW;
		}
	}
	for (i = 0; i < NACS; i++) {
		int line = nacs[i].line;
		CHECK(lands[2][i]);
		CHECK(lands[1][i] == !(line == L_SPASNACM || line == L_INTERNAC));
		CHECK(lands[3][i] == !(line == L_SPASRELOADNAC || line == L_3SPASNAC || line == L_INTERNACM ||
			line == L_INTERRELOADNAC || line == L_INTERMARARNAC));
	}
	msec = MACRO_MSEC;
	where = "";
}

/* ---- 2. the binds pressed after a shot: Y, Y, then the trick ----
 * The shot is fired by hand; the bind's first Y puts the gun down out of its
 * action, or on the shot's last command, with the action owed, and its second
 * takes the drop back: the gun is ready on that command and works the whole
 * action again from its start. From there the bind counts the action's delay.
 * y1 is the command the first Y is first seen on: the commands either side of
 * the shot's last, the action's first, one in the middle of it, and the last
 * before its close note. */
static int Y1s(int *list) {
	int s0 = ShotEnd() + 1, c0 = s0 + Frames(Bolt()), n = 0;
	list[n++] = ShotEnd() - 1;
	list[n++] = ShotEnd();
	list[n++] = s0;
	list[n++] = (s0 + c0) / 2;
	list[n++] = c0 - 1;
	return n;
}
/* The second Y's command: the drop the first began taken back, the gun in its
 * action from the action's start. */
static int Restart(void) {
	int y2 = YCmd(1);
	CHECK(y2 > ShotEnd() && YCmd(0) <= ShotEnd() + Frames(Bolt()));
	CHECK(R[y2 - 1].weapon == held && R[y2 - 1].state == WEAPON_DROPPING && R[y2 - 1].owes);
	CHECK(R[y2].weapon == held && R[y2].state == WEAPON_BOLTING && R[y2].owes);
	return y2;
}

/* The titty NAC: Y first seen on the restarted action's close note's command is
 * instant, the action owed. With equipment for the Y, the flash is in hand on
 * that command, its drop spent. */
typedef struct { int line, gun, equipment; } titty_t;
static const titty_t titties[] = {
	{ L_INTERTITTY, WP_M40A3, 0 }, { L_SPASTITTY, WP_SHOTGUN, 0 },
	{ L_INTERTITTYEQ, WP_M40A3, 1 }, { L_SPASTITTYEQ, WP_SHOTGUN, 1 }
};
static void TestTitty(void) {
	int i, k, d, y1s[8], n;
	for (i = 0; i < (int)ARRAY_LEN(titties); i++) {
		const titty_t *t = &titties[i];
		const char *text = macroLines[t->line].mw2;
		class_t c = Class(t->gun, Behind(t->gun), PERK_NONE);
		int tactical = Macro_BitIndex(BUTTON_TACTICAL);
		where = macroLines[t->line].name;
		Use(&c);
		CHECK(HasAction());
		n = Y1s(y1s);
		for (k = 0; k < n; k++) {
			int tail = Frames(BG_WeaponDropTime(held)) + 8, w, wait, shot;
			Plain();
			Play(&c, text, y1s[k] - 1, tail);
			CHECK(YCmd(0) == y1s[k] && R[0].fired == 1 && Fired(R, 1) == 0);
			shot = R[0].ammo;
			w = Restart() + Frames(Bolt());
			if (!t->equipment) {
				wait = M.yWait[2];
				CHECK(YCmd(2) == w && Instant(R, w) && R[w].owes && R[w].ammo == shot);
			} else {
				wait = M.downWait[tactical];
				CHECK(Down(BUTTON_TACTICAL) == w);
				CHECK(R[w].weapon == WP_FLASH && R[w].action == WA_TACTICAL && !R[w].latch && R[w].owes);
			}
			CHECK(R[w - 1].weapon == held && R[w - 1].state == WEAPON_BOLTING);
			for (d = -2; d <= 2; d += 4) {
				int y = w + d / 2;
				Plain(); optWait = wait; optDelta = d;
				Play(&c, text, y1s[k] - 1, tail);
				CHECK(Restart() + Frames(Bolt()) == w);
				if (!t->equipment) {
					CHECK(YCmd(2) == y);
					WholeDrop(y);
				} else {
					CHECK(Down(BUTTON_TACTICAL) == y);
					CHECK(R[y].weapon == held && R[y].state == WEAPON_DROPPING && R[y].wt == BG_WeaponQuickDropTime(held));
				}
				CHECK(R[y].owes == (d < 0));	/* the close note a command before a late one paid the action */
			}
		}
	}
	where = "";
}

/* The M NAC: X down on the command before the restarted action's close note's
 * (C), so the reload begins on C and takes the action's delay; its first round
 * comes that delay early, on D, and Y first seen on D is instant, the action
 * paid and the round lost. The trigger is down from X's command: the server,
 * reloading, fires nothing; a client that never had X's bit fires one shot, on
 * the first command the action lets it (its end, E). */
static void TestMNac(void) {
	const char *text = macroLines[L_SPASMNAC].mw2;
	class_t c = Class(WP_SHOTGUN, Behind(WP_SHOTGUN), PERK_MUSCLE_MEMORY);
	int k, d, y1s[8], n;
	where = macroLines[L_SPASMNAC].name;
	Use(&c);
	CHECK(HasAction());
	n = Y1s(y1s);
	for (k = 0; k < n; k++) {
		int tail = Frames(BG_WeaponDropTime(held)) + 8, y2, C, E, D, F, shot, wait;
		Plain();
		Play(&c, text, y1s[k] - 1, tail);
		CHECK(YCmd(0) == y1s[k] && R[0].fired == 1);
		shot = R[0].ammo;
		wait = M.yWait[2];
		y2 = Restart();
		C = y2 + Frames(Bolt());
		E = y2 + Frames(length_ - open_);
		CHECK(Down(BUTTON_USE_RELOAD) == C - 1 && Up(BUTTON_USE_RELOAD) > C - 1);
		CHECK(R[C - 1].state == WEAPON_BOLTING && R[C - 1].owes && !R[C - 1].took);
		CHECK(R[C].state == WEAPON_RELOADING && R[C].took && !R[C].owes && Reloads(R, 0) == C);
		D = C + ReloadFrames(Rearm());
		CHECK(YCmd(2) == D && D < OrdinaryRound(C));
		CHECK(Instant(R, D) && !R[D].owes && R[D].ammo == shot);
		CHECK(R[D - 1].weapon == held && R[D - 1].state == WEAPON_RELOADING && R[D - 1].ammo == shot);
		CHECK(Fired(R, 1) == 0);
		/* the client with no bit: no reload, and the trigger, down since before the
		 * action's end, fires on the first command it can */
		Replay(0);
		F = C == E ? E + 1 : E;
		CHECK(Down(BUTTON_ATTACK) < F && Up(BUTTON_ATTACK) > F);
		CHECK(Reloads(P, 0) < 0 && P[F].fired == 1 && Fired(P, 1) == 1);
		/* a frame either side of D: the whole drop, the action paid */
		for (d = -2; d <= 2; d += 4) {
			Plain(); optWait = wait; optDelta = d;
			Play(&c, text, y1s[k] - 1, tail);
			CHECK(Restart() == y2 && YCmd(2) == D + d / 2);
			WholeDrop(D + d / 2);
			CHECK(!R[D + d / 2].owes && R[D + d / 2].ammo == (d < 0 ? shot : AfterRound(shot)));
		}
	}
	where = "";
}

/* The skree: X down two commands before the restarted action's close note's
 * (C), so the server begins the reload on C - 1, out of the action and owing
 * it, and the Y first seen on C is to it a whole holster out of a reload: the
 * action owed, the reload lost. A client that never had X's bit is still in the
 * action on C: its Y is the NAC, the next gun in hand at once. */
typedef struct { int line, gun, y; } skree_t;
static const skree_t skrees[] = { { L_INTERSKREE, WP_M40A3, 4 }, { L_SPASSNACYY, WP_SHOTGUN, 2 } };
static void TestSkree(void) {
	int i, k, y1s[8], n;
	for (i = 0; i < (int)ARRAY_LEN(skrees); i++) {
		const skree_t *t = &skrees[i];
		class_t c = Class(t->gun, Behind(t->gun), PERK_NONE);
		where = macroLines[t->line].name;
		Use(&c);
		CHECK(HasAction());
		n = Y1s(y1s);
		for (k = 0; k < n; k++) {
			int y2, C, shot;
			Plain();
			Play(&c, macroLines[t->line].mw2, y1s[k] - 1, Frames(BG_WeaponDropTime(held)) + 8);
			CHECK(YCmd(0) == y1s[k] && R[0].fired == 1 && Fired(R, 1) == 0);
			shot = R[0].ammo;
			y2 = Restart();
			C = y2 + Frames(Bolt());
			CHECK(Down(BUTTON_USE_RELOAD) == C - 2 && YCmd(t->y) == C);
			/* two Ys in one frame name the gun in hand again: no change is asked for */
			if (t->y == 4) CHECK(M.yFrame[2] == M.yFrame[3] && R[YCmd(3)].weapon == held && R[YCmd(3)].state != WEAPON_DROPPING);
			CHECK(R[C - 2].state == WEAPON_BOLTING && R[C - 1].state == WEAPON_RELOADING && R[C - 1].owes && !R[C - 1].took);
			if (t->y == 4) {
				/* the bind's last Y takes that holster back: ready, and the action again */
				int back = YCmd(5);
				CHECK(R[C].weapon == held && R[C].state == WEAPON_DROPPING && R[C].wt == BG_WeaponDropTime(held));
				CHECK(back - C < Frames(BG_WeaponDropTime(held)));
				CHECK(R[back].weapon == held && R[back].state == WEAPON_BOLTING && R[back].owes && R[back].ammo == shot);
			} else {
				WholeDrop(C);
				CHECK(R[First(R, C, other)].owes && R[First(R, C, other)].ammo == shot);
			}
			Replay(0);
			CHECK(Reloads(P, 0) < 0 && P[C - 1].state == WEAPON_BOLTING && Instant(P, C) && P[C].owes && P[C].ammo == shot);
		}
	}
	where = "";
}

/* ---- 3. the Moni ----
 * The Masterkey's bolt is 1ms into its pump, so a reload that begins owing the
 * pump settles it on its first command after it begins. The bind's two Ys ask
 * for the other gun during the shot, which waits for the shot's end; X's reload
 * begins out of the shot, and on its settle the waiting swap is instant, the
 * pump owed, before the shot would have been over. Whenever the bind's presses
 * fall, so long as the reload begins inside the shot. */
static void TestMoni(void) {
	class_t c = Class(WP_M16, WP_SHOTGUN, PERK_NONE);
	int wait, d;
	c.alternate = qtrue;
	where = macroLines[L_MONINAC].name;
	Use(&c);
	CHECK(HasAction() && Bolt() == 1);
	for (wait = -1; wait < 3; wait++) {
		for (d = -2; d <= 2; d += 4) {
			int b, w;
			if (wait < 0 && d > 0) continue;	/* the bind as it is, once */
			Plain();
			if (wait >= 0) { optWait = wait; optDelta = d; }
			Play(&c, macroLines[L_MONINAC].mw2, 0, 8);
			CHECK(R[0].fired == 1 && Fired(R, 1) == 0);
			/* the two Ys: the rifle that carries the Masterkey, then the other gun */
			CHECK(M.nY == 2 && YCmd(1) < Down(BUTTON_USE_RELOAD));
			b = Down(BUTTON_USE_RELOAD) + 1;
			CHECK(b < ShotEnd());
			CHECK(R[b - 1].weapon == held && R[b - 1].state == WEAPON_FIRING);	/* the swap is still waiting */
			CHECK(R[b].state == WEAPON_RELOADING && R[b].owes);
			w = Settle(b);
			CHECK(w == b + 1 && w < ShotEnd());
			CHECK(Instant(R, w) && R[w].owes && R[w].ammo == R[0].ammo);
		}
	}
	where = "";
}

/* ---- 4. the fake shot ----
 * X, then the trigger on the first command the server has X's bit on. A reload
 * comes before the trigger, so the server begins a reload and fires nothing; a
 * client that does not have the bit fires. The longer bind then takes the
 * reload back with Y, Y: the server's gun is as it was, nothing loaded. */
static void TestFakeShot(void) {
	static const int lines[] = { L_FAKESHOT, L_FAKE }, guns[] = { WP_SHOTGUN, WP_M40A3 };
	int i, g;
	for (i = 0; i < 2; i++) for (g = 0; g < 2; g++) {
		class_t c = Class(guns[g], WP_M16, PERK_NONE);
		int x, t, full;
		c.roundDown = 1;
		where = macroLines[lines[i]].name;
		Use(&c);
		Plain();
		Play(&c, macroLines[lines[i]].mw2, 0, 8);
		full = BG_WeaponMagSize(held);
		x = Down(BUTTON_USE_RELOAD); t = Down(BUTTON_ATTACK);
		CHECK(t == x + 1);
		CHECK(R[x].bit && R[t].state == WEAPON_RELOADING && Reloads(R, 0) == t && Fired(R, 0) == 0);
		Replay(0);
		CHECK(P[t].fired == 1 && P[t].state == WEAPON_FIRING && P[t].ammo == full - 2 && Reloads(P, 0) < 0);
		if (lines[i] == L_FAKE) {
			int y1 = YCmd(0), y2 = YCmd(1), n;
			/* Y before the reload's first round, Y back inside that holster */
			CHECK(y1 < OrdinaryRound(t) && y2 - y1 < Frames(BG_WeaponDropTime(held)));
			CHECK(R[y1].weapon == held && R[y1].state == WEAPON_DROPPING && R[y1].wt == BG_WeaponDropTime(held));
			for (n = y2; n < nR; n++) CHECK(R[n].weapon == held && R[n].state == WEAPON_READY && R[n].ammo == full - 1 && !R[n].owes);
			CHECK(Fired(P, t + 1) == 0);
		}
	}
	where = "";
}

/* ---- 5. the zoomload ----
 * The throwing knife is in hand on its press's command. The bind's Y, made a
 * frame later with the knife shown in hand and its button still down, is no
 * weapon change: it is the cancel, and it goes out with the selection in the
 * next command (MW2's 0x59D5F0-0x59D622, 0x5A677D-0x5A6785). The rifle comes
 * back on its quick raise, ready on r. X is held over the last commands of that
 * raise and let go on r: the server sets the bit after each command X is in,
 * but the weapon code does not read it until the raise is over, and by then
 * the use step has cleared it: the server never reloads. A client predicting
 * from any of the states that carry the bit begins a reload on r + 1, and the
 * aim button, down all the while, aims on the server and not on that client.
 * X held a frame longer is in r's command: a real reload on both. */
static void TestZoomload(void) {
	class_t c = Class(WP_M40A3, Behind(WP_M40A3), PERK_NONE);
	int p, y, r, xd, xu, ad, au, n, k, swaps, full, wait;
	c.lethal = WP_THROWING_KNIFE; c.roundDown = 1;
	where = macroLines[L_ZOOMLOADTK].name;
	Use(&c);
	Plain();
	Play(&c, macroLines[L_ZOOMLOADTK].mw2, 0, 8);
	full = BG_WeaponMagSize(held);
	p = Down(BUTTON_LETHAL);
	CHECK(p == 0 && R[p].weapon == WP_THROWING_KNIFE && R[p].action == WA_LETHAL && !R[p].latch);
	/* the Y's frame, and the one command that carries its cancel */
	y = YCmd(0);
	CHECK(M.yFrame[0] > p && Up(BUTTON_LETHAL) > y);
	for (n = 0, swaps = 0; n < nR; n++) if (R[n].cmd.buttons & BUTTON_WEAPON_SWAP) { swaps++; CHECK(n == y); }
	CHECK(swaps == 1);
	for (n = p; n < y; n++) CHECK(R[n].weapon == WP_THROWING_KNIFE && !R[n].latch);
	CHECK(R[y].weapon == held && R[y].state == WEAPON_RAISING && R[y].wt == BG_WeaponQuickRaiseTime(held));
	r = y + Frames(BG_WeaponQuickRaiseTime(held));
	CHECK(R[r - 1].state == WEAPON_RAISING && R[r].state == WEAPON_READY && R[r].weapon == held);
	/* nothing was thrown, and the Y changed no selection */
	for (n = 0; n < nR; n++) CHECK(!R[n].threw && R[n].weapon != other);
	CHECK(R[nR - 1].after.ammo[WP_THROWING_KNIFE] == BG_ClassEquipmentCount(WP_THROWING_KNIFE));
	xd = Down(BUTTON_USE_RELOAD); xu = Up(BUTTON_USE_RELOAD);
	wait = M.upWait[Macro_BitIndex(BUTTON_USE_RELOAD)];
	CHECK(xd > y && xd < r && xu == r);
	for (n = 0; n < nR; n++) CHECK(R[n].bit == (n >= xd && n < xu));
	CHECK(Reloads(R, 0) < 0 && R[nR - 1].ammo == full - 1 && Fired(R, 0) == 0);
	/* the aim: down before the raise is over, up long after */
	ad = Down(BUTTON_ADS); au = Up(BUTTON_ADS);
	CHECK(ad <= r && au > r + 8);
	for (n = r + 1; n < au; n++) CHECK(R[n].ads && R[n].state == WEAPON_READY);
	for (k = xd; k < xu; k++) {
		Replay(k + 1);
		CHECK(P[r].state == WEAPON_READY && P[r + 1].state == WEAPON_RELOADING && Reloads(P, 0) == r + 1);
		for (n = r + 2; n < au; n++) CHECK(P[n].state == WEAPON_RELOADING && !P[n].ads);
	}
	/* a client whose state is from before X: no reload */
	Replay(xd);
	CHECK(Reloads(P, 0) < 0);
	/* X a frame longer */
	Plain(); optWait = wait; optDelta = 2;
	Play(&c, macroLines[L_ZOOMLOADTK].mw2, 0, 8);
	CHECK(YCmd(0) == y && Up(BUTTON_USE_RELOAD) == r + 1);
	CHECK(R[r].state == WEAPON_READY && R[r + 1].state == WEAPON_RELOADING && Reloads(R, 0) == r + 1);
	where = "";
}

/* ---- 6. the sprint binds: what the buttons leave the gun doing ----
 * (the picture that comes out of it, the roll, the glide and the flip, is
 * weapon_pose_test.c's.) Each ends the same way: a holster begun in a sprint,
 * and Y back on the command the stick is let go, which ends the sprint and
 * takes the holster back: the gun is ready on that command, not sprinting. */
static void EndsReady(int gun, int y1, int y2) {
	int n;
	CHECK(start + M.forwardUp == y2 && Up(BUTTON_SPRINT) == y2 && R[y2].cmd.forwardmove == 0);
	CHECK(R[y1].weapon == gun && R[y1].state == WEAPON_DROPPING && R[y1].sprint);
	for (n = y1; n < y2; n++) CHECK(R[n].weapon == gun && R[n].state == WEAPON_DROPPING && R[n].wt > 0 && R[n].sprint);
	CHECK(R[y2].weapon == gun && R[y2].state == WEAPON_READY && R[y2].wt == 0 && !R[y2].sprint);
	for (n = y2; n < nR; n++) CHECK(R[n].weapon == gun && R[n].state == WEAPON_READY && !R[n].sprint);
}
static void TestSprintBinds(void) {
	static const int guns[] = { WP_SHOTGUN, WP_M40A3 };
	class_t c;
	int g, b, w, sp, y1, y2, n, press;

	/* the barrel roll's bind: a NAC from the M300 to the SPAS, a sprint as it
	 * comes up, Y in the sprint with the raise unfinished, Y back with the stick */
	where = macroLines[L_SHOTROLL].name;
	c = Class(WP_M40A3, WP_SHOTGUN, PERK_MUSCLE_MEMORY);
	Use(&c);
	Plain();
	Play(&c, macroLines[L_SHOTROLL].mw2, 0, 8);
	CHECK(R[0].fired == 1 && Fired(R, 1) == 0);
	b = Down(BUTTON_USE_RELOAD) + 1;
	CHECK(b <= ShotEnd() + 1 && R[b].state == WEAPON_RELOADING && R[b].owes);
	w = Settle(b);
	CHECK(YCmd(0) == w && Instant(R, w) && R[w].owes);
	sp = Down(BUTTON_SPRINT);
	y1 = YCmd(1); y2 = YCmd(2);
	CHECK(start + M.forwardDown < sp && sp > w && sp < y1);
	for (n = w; n < y1; n++) CHECK(R[n].weapon == other && R[n].state == WEAPON_RAISING && R[n].wt > 0 && R[n].sprint == (n >= sp));
	CHECK(y1 < w + Frames(BG_WeaponRaiseTime(other)));	/* the raise is not over at the first Y */
	EndsReady(other, y1, y2);
	CHECK(R[y2].owes);	/* the M300's bolt, still owed in its slot */

	/* the glide's: a sprint, Y in it, Y back with the stick */
	for (g = 0; g < 2; g++) {
		where = macroLines[L_GLIDE].name;
		c = Class(guns[g], WP_M16, PERK_NONE);
		Use(&c);
		Plain();
		Play(&c, macroLines[L_GLIDE].mw2, 0, 8);
		sp = Down(BUTTON_SPRINT);
		y1 = YCmd(0); y2 = YCmd(1);
		CHECK(start + M.forwardDown < sp && sp < y1);
		for (n = 0; n < y1; n++) CHECK(R[n].weapon == held && R[n].sprint == (n >= sp));
		CHECK(R[y1 - 1].state == WEAPON_SPRINT_IN || R[y1 - 1].state == WEAPON_SPRINTING);
		EndsReady(held, y1, y2);
	}

	/* the tac flip's: the stick, the sprint and Y in the key's own frame, then the
	 * stick let go and Y. Typed (or through vstr) the stick is a whole frame's push
	 * at once and the sprint starts on the key's command; bound to the key itself
	 * its first frame is a part of one, under the sprint's least, and the sprint
	 * starts on the next command, the one the Y is first seen on. Either way the
	 * holster begins in the sprint. */
	for (press = 0; press < 2; press++) {
		where = macroLines[L_TACFLIP].name;
		c = Class(WP_G19, Behind(WP_G19), PERK_NONE);
		c.attachment = BG_ATTACHMENT_TACTICAL_KNIFE;
		Use(&c);
		Plain();
		optPressForward = press ? 0 : MACRO_FORWARD;
		Play(&c, macroLines[L_TACFLIP].mw2, 0, 8);
		sp = Down(BUTTON_SPRINT);
		y1 = YCmd(0); y2 = YCmd(1);
		CHECK(sp == 0 && M.forwardDown == 0 && y1 == 1);
		CHECK(R[0].cmd.forwardmove == (press ? 0 : MACRO_FORWARD) && R[0].sprint == !press && R[1].sprint);
		CHECK(y2 - y1 < Frames(BG_WeaponDropTime(held)));
		/* the stick is let go a command before the second Y is first seen: the sprint
		 * is over, the holster it began in still running */
		CHECK(start + M.forwardUp == y2 - 1 && Up(BUTTON_SPRINT) == y2 - 1);
		CHECK(R[y1].weapon == held && R[y1].state == WEAPON_DROPPING && R[y1].sprint);
		CHECK(R[y2 - 1].weapon == held && R[y2 - 1].state == WEAPON_DROPPING && !R[y2 - 1].sprint);
		for (n = y2; n < nR; n++) CHECK(R[n].weapon == held && R[n].state == WEAPON_READY && !R[n].sprint);
	}
	where = "";
}

/* ---- 7. the shipped config ----
 * It has the frame rate the lines count in, every line the tests play, under
 * its own name and as it is played, and nothing else but the classes; and (in
 * baseq3's numbering) every class in it is one a line was played with, every
 * line listed under a class was played with that class. */
static void TestShippedConfig(void) {
	int i, k;
	where = "the shipped config";
	cls = NULL;	/* the last play's class is gone */
	i = ConfigSet("com_maxfps");
	CHECK(i >= 0 && atoi(cfgSets[i].value) == MACRO_MAXFPS && cfgSets[i].group < 0);
	for (i = 0; i < L_COUNT; i++) {
		k = ConfigSet(macroLines[i].name);
		CHECK(k >= 0 && !strcmp(cfgSets[k].value, macroLines[i].peace));
	}
	for (i = 0; i < nCfgSets; i++) {
		const cfgSet_t *s = &cfgSets[i];
		int line = 0;
		for (k = 0; k < L_COUNT; k++) if (!Q_stricmp(s->name, macroLines[k].name)) line++;
		CHECK(ConfigSet(s->name) == i);	/* set once */
		CHECK(line == 1 || IsClassSet(s) || !strcmp(s->name, "com_maxfps"));
#ifndef MISSIONPACK
		if (IsClassSet(s) || (line && s->group >= 0)) CHECK(s->played);
#endif
	}
	where = "";
}

int main(void) {
	Plain();
	cls = NULL;
	ReadConfig();
	TestPlayer();
	TestNames();
	TestNacs();
	TestKeyRun();
	TestTitty();
	TestMNac();
	TestSkree();
	TestMoni();
	TestFakeShot();
	TestZoomload();
	TestSprintBinds();
	TestShippedConfig();
	printf("PASS: %d macro checks (the public binds through the real selection, Pmove and use step, %d ms commands, spasnac125 at %d)\n",
		checks, MACRO_MSEC, 1000 / 125);
	return 0;
}
