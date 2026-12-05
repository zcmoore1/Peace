/* Exercise real prediction/weapon code against the shipped BSP, using the real
 * engine collision loader and traces. Only filesystem/allocator/cvar glue is
 * mocked; no ladder detection or physics is duplicated in this test. */
#include "../../code/game/bg_pmove.c"
#include "../../code/qcommon/cm_local.h"

static playerState_t ps;
static pmove_t move;
static int checks;
static void *allocations[128];
static int numAllocations;

#define CHECK(x) do { checks++; if (!(x)) { \
    fprintf(stderr, "FAIL %s:%d: %s (pos %.2f %.2f %.2f, vel %.2f %.2f %.2f, ladder %d, weapon %d, lock %d)\n", \
    __FILE__, __LINE__, #x, ps.origin[0], ps.origin[1], ps.origin[2], ps.velocity[0], ps.velocity[1], ps.velocity[2], \
    ps.stats[STAT_LADDER], ps.weaponstate, ps.weaponTime); exit(1); } } while (0)

void QDECL Com_Printf(const char *fmt, ...) { (void)fmt; }
void QDECL Com_DPrintf(const char *fmt, ...) { (void)fmt; }
void QDECL Com_Error(int level, const char *fmt, ...) {
    va_list args;
    (void)level;
    va_start(args, fmt); vfprintf(stderr, fmt, args); va_end(args);
    exit(1);
}
/* The engine's Q_SnapVector rounds to nearest, as MW2's does; q_shared's macro truncates. */
void trap_SnapVector(float *v) { v[0] = rintf(v[0]); v[1] = rintf(v[1]); v[2] = rintf(v[2]); }
/* The collision harness has no renderer or bot debug drawing. MSVC still
   resolves this unused cm_patch reference before discarding its function. */
void BotDrawDebugPolygons(void (*drawPoly)(int, int, float *), int value) {
    (void)drawPoly; (void)value;
}
#ifdef HUNK_DEBUG
void *Hunk_AllocDebug(int size, ha_pref preference, char *label, char *file, int line) {
    (void)label; (void)file; (void)line;
#else
void *Hunk_Alloc(int size, ha_pref preference) {
#endif
    void *p = calloc(1, size);
    (void)preference;
    CHECK(p && numAllocations < ARRAY_LEN(allocations));
    allocations[numAllocations++] = p;
    return p;
}
#ifdef ZONE_DEBUG
void *Z_MallocDebug(int size, char *label, char *file, int line) {
    (void)label; (void)file; (void)line;
    return calloc(1, size);
}
#else
void *Z_Malloc(int size) { return calloc(1, size); }
#endif
void Z_Free(void *p) { free(p); }
void *Hunk_AllocateTempMemory(int size) { return malloc(size); }
void Hunk_FreeTempMemory(void *p) { free(p); }
long FS_ReadFile(const char *name, void **buffer) {
    FILE *f = fopen(name, "rb");
    long size;
    CHECK(f != NULL);
    fseek(f, 0, SEEK_END); size = ftell(f); rewind(f);
    *buffer = malloc(size);
    CHECK(*buffer && fread(*buffer, 1, size, f) == size);
    fclose(f);
    return size;
}
void FS_FreeFile(void *buffer) { free(buffer); }
cvar_t *Cvar_Get(const char *name, const char *value, int flags) {
    static cvar_t vars[8];
    static int count;
    cvar_t *v = &vars[count++];
    (void)name; (void)flags;
    CHECK(count <= ARRAY_LEN(vars));
    v->integer = atoi(value); v->value = atof(value);
    return v;
}

static void Trace(trace_t *tr, const vec3_t start, const vec3_t mins,
                  const vec3_t maxs, const vec3_t end, int pass, int mask) {
    vec3_t lo, hi;
    (void)pass;
    VectorCopy(mins, lo); VectorCopy(maxs, hi);
    CM_BoxTrace(tr, start, end, lo, hi, 0, mask, qfalse);
    tr->entityNum = tr->fraction < 1 ? ENTITYNUM_WORLD : ENTITYNUM_NONE;
}
static int Contents(const vec3_t point, int pass) {
    (void)pass;
    return CM_PointContents(point, 0);
}
static void Reset(float x, float y, float z) {
    memset(&ps, 0, sizeof(ps));
    memset(&move, 0, sizeof(move));
    memset(&pml, 0, sizeof(pml));
    move.ps = &ps;
    move.cmd.weapon = ps.weapon = WP_SHOTGUN;
    move.trace = Trace; move.pointcontents = Contents;
    move.tracemask = MASK_PLAYERSOLID;
    ps.pm_type = PM_NORMAL;
    ps.speed = BG_PLAYER_SPEED; ps.gravity = 800;
    ps.groundEntityNum = ENTITYNUM_NONE;
    ps.weaponstate = WEAPON_READY;
    ps.weaponAnimTime = -1;
    ps.stats[STAT_HEALTH] = ps.stats[STAT_MAX_HEALTH] = 100;
    ps.stats[STAT_WEAPONS] = (1 << WP_SHOTGUN) | (1 << WP_MACHINEGUN);
    ps.stats[STAT_SLOT_PRIMARY] = WP_SHOTGUN;
    ps.stats[STAT_SLOT_SECONDARY] = WP_MACHINEGUN;
    ps.ammo[WP_SHOTGUN] = 3; ps.ammoReserve[WP_SHOTGUN] = 10;
    ps.ammo[WP_MACHINEGUN] = 10; ps.ammoReserve[WP_MACHINEGUN] = 60;
    VectorSet(ps.origin, x, y, z);
    BG_SpawnStance(&ps);	/* MW2's spawn eye, as ClientSpawn: standing, no leg */
    pm = &move;
}
static void Tick(int dt) {
    move.cmd.serverTime = ps.commandTime + dt;
    Pmove(&move);
}
static void Run(int ms, int step) {
    while (ms > 0) {
        int dt = ms < step ? ms : step;
        Tick(dt); ms -= dt;
    }
}
static qboolean Attached(void) { return !!(ps.stats[STAT_LADDER] & LADDER_ATTACHED); }

static void TestGrabAndHang(int dt) {
    int yaw;
    for (yaw = 0; yaw < 360; yaw += 45) {
        Reset(111, 0, 220);
        move.cmd.angles[YAW] = ANGLE2SHORT(yaw);
        VectorSet(ps.velocity, 80, 40, -100);
        Tick(dt);
        CHECK(Attached());
        CHECK(ps.velocity[0] == 0);
        CHECK(ps.velocity[1] > 0 && ps.velocity[2] < 0);
        CHECK(ps.origin[1] > 0 && ps.origin[2] < 220);
        CHECK(fabs(AngleSubtract(ps.viewangles[YAW], LADDER_FACING(ps.stats[STAT_LADDER]))) <= BG_LADDER_YAW_CAP + 0.01f);
        CHECK(ps.weaponstate == WEAPON_DROPPING);
        CHECK(ps.weaponTime == BG_LADDER_DROP_TIME);
        Run(BG_LADDER_DROP_TIME, dt);
        CHECK(ps.weaponstate == WEAPON_LADDER);
        Run(1000, dt);
        CHECK(Attached() && VectorLength(ps.velocity) == 0);
        {
            vec3_t held;
            VectorCopy(ps.origin, held);
            Run(200, dt);
            CHECK(VectorCompare(held, ps.origin));
        }
    }
    Reset(106, 0, 220);
    ps.velocity[0] = 300;
    Run(64, dt);
    CHECK(Attached()); /* airborne contact part-way through movement */
    Reset(111, 140, 220); /* platform wall, not ladder */
    Run(64, dt);
    CHECK(!Attached());
    Reset(-368, 0, 220); /* ordinary room wall */
    Tick(dt);
    CHECK(!Attached());
}

static void TestTraverseAndExit(int dt) {
    Reset(111, 0, 180);
    Tick(dt);
    move.cmd.forwardmove = 127;
    Run(240, dt);
    CHECK(ps.origin[2] > 190 && Attached());
    move.cmd.forwardmove = -127;
    Run(480, dt);
    CHECK(ps.origin[2] < 190 && Attached());
    move.cmd.forwardmove = 0; move.cmd.rightmove = 127;
    Run(180, dt);
    CHECK(ps.origin[1] < -5 && Attached());
    Run(800, dt);
    CHECK(!Attached()); /* walk off side without a jump button */

    Reset(111, 45, 180);
    ps.velocity[1] = 500;
    Run(160, dt);
    CHECK(!Attached() && ps.origin[1] > 72); /* momentum can leave the edge */
    CHECK(ps.velocity[1] > 0 && ps.velocity[2] < 0);

    Reset(111, 0, 300);
    move.cmd.forwardmove = 127;
    Run(1000, dt);
    CHECK(ps.origin[0] > 155 && ps.origin[2] >= 343);
    CHECK(!Attached()); /* climbed onto the platform, not stuck at its lip */
}

static void TestJump(int dt) {
    Reset(111, 0, 180);
    ps.pm_flags |= PMF_JUMP_HELD;
    move.cmd.upmove = 127;
    Tick(dt);
    CHECK(Attached()); /* holding the approach jump is not a new jump press */
    move.cmd.upmove = 0; Tick(dt);
    move.cmd.upmove = 127; Tick(dt);
    CHECK(!Attached());
    CHECK(ps.velocity[0] < 0 && ps.velocity[2] > 0);
    CHECK(ps.pm_flags & PMF_JUMP_HELD);
    move.cmd.upmove = 0;
    Run(160, dt);
    CHECK(!Attached());
    VectorSet(ps.origin, 111, 0, 180);
    VectorClear(ps.velocity);
    Tick(dt);
    CHECK(Attached()); /* actual separation re-arms the next grab */

    Reset(111, 0, 180);
    Tick(1);
    move.cmd.upmove = 127; Tick(1);
    CHECK(!Attached() && (ps.stats[STAT_LADDER] & LADDER_JUMP_OFF));
    VectorClear(ps.velocity);
    move.cmd.upmove = 0; Tick(1);
    CHECK(!Attached()); /* still within reach: must not immediately re-stick */
}

static void TestBottomExit(int dt) {
    float bottom;
    int t;
    Reset(111, 0, 100);
    Tick(dt);
    CHECK(Attached());
    move.cmd.forwardmove = -127;
    Run(1200, dt);
    CHECK(!Attached() && ps.groundEntityNum == ENTITYNUM_WORLD);
    CHECK(ps.origin[0] < 100); /* down becomes normal backpedaling on the floor */
    Run(BG_WeaponRaiseTime(WP_SHOTGUN), dt);
    CHECK(ps.weaponstate == WEAPON_READY);

    /* Contact while standing still must not re-holster on every command. */
    Reset(111, 0, 24.125f); /* collision hull rests an epsilon above the floor */
    Run(200, dt);
    CHECK(!Attached() && ps.weaponstate == WEAPON_READY);
    bottom = ps.origin[2];
    move.cmd.rightmove = 127;
    Run(100, dt);
    CHECK(!Attached() && ps.origin[1] < -1);

    /* No cooldown: forward climbs straight back up from the same contact. */
    move.cmd.rightmove = 0;
    move.cmd.forwardmove = 127;
    Run(200, dt);
    CHECK(Attached() && ps.origin[2] > bottom + 5);

    /* An airborne, no-input grab still slides; only floor contact releases. */
    Reset(111, 0, 35);
    ps.velocity[2] = -200;
    Tick(1);
    CHECK(Attached() && ps.weaponstate == WEAPON_DROPPING && (ps.stats[STAT_LADDER] & LADDER_HOLSTER));
    /* The floor is reached inside the holster: the gun is back on the command
     * the ladder lets go, with no raise (MW2's cancel of a drop the command
     * still names, 0x578D00-0x578D41). */
    for (t = 0; t < 300 && Attached(); t += dt) {
        CHECK(ps.weaponstate == WEAPON_DROPPING && (ps.stats[STAT_LADDER] & LADDER_HOLSTER));
        Tick(dt);
    }
    CHECK(!Attached() && ps.groundEntityNum == ENTITYNUM_WORLD);
    CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 0 && !(ps.stats[STAT_LADDER] & LADDER_HOLSTER));
    Run(300, dt);
    CHECK(!Attached() && ps.weaponstate == WEAPON_READY);
}

static int Note(int weapon, int seq, weaponNote_t kind) {
    const bg_weaponNote_t *n = PM_SegNotes(weapon, seq);
    for (; n->note != WNOTE_NONE; n++) if (n->note == kind) return n->time;
    CHECK(0);
    return 0;
}
static void WeaponTick(int dt) { pml.msec = dt; PM_Weapon(); }
static void TestWeaponOrdering(void) {
    int weapon, offset;
    for (weapon = WP_MACHINEGUN; weapon <= WP_SHOTGUN; weapon++) {
        for (offset = -1; offset <= 1; offset++) {
            int note = Note(weapon, RSEQ_LOOP, WNOTE_MAG_IN);
            Reset(111, 0, 180);
            move.cmd.weapon = ps.weapon = weapon;
            ps.weaponstate = WEAPON_RELOADING;
            ps.weaponAnimSeq = RSEQ_LOOP;
            ps.weaponAnimTime = note + offset - 1;
            ps.weaponTime = BG_WeaponReloadSegLength(weapon, RSEQ_LOOP) - ps.weaponAnimTime;
            Tick(1); /* actual movement contact, then the normal weapon pass */
            CHECK(Attached());
            CHECK(ps.weaponstate == (offset == 0 ? WEAPON_LADDER : WEAPON_DROPPING));
            CHECK(ps.weaponTime == (offset == 0 ? 0 : BG_LADDER_DROP_TIME));
            CHECK(ps.ammo[weapon] == (weapon == WP_SHOTGUN ? 3 : 10));
            CHECK(ps.ammoReserve[weapon] == (weapon == WP_SHOTGUN ? 10 : 60));
            CHECK(!(ps.pm_flags & PMF_PENDING_MAG));
            if (offset != 0) WeaponTick(BG_LADDER_DROP_TIME);
            CHECK(ps.weaponstate == WEAPON_LADDER && ps.weaponAnimTime == -1);
            move.cmd.buttons = BUTTON_ATTACK | BUTTON_RELOAD | BUTTON_ADS | BUTTON_SPRINT | BUTTON_MELEE;
            move.cmd.weapon = weapon == WP_SHOTGUN ? WP_MACHINEGUN : WP_SHOTGUN;
            WeaponTick(BG_LADDER_DROP_TIME);
            CHECK(ps.weaponstate == WEAPON_LADDER && ps.weapon == weapon);
            PM_CheckADS(); pml.forwardmove = move.cmd.forwardmove; PM_CheckSprint();
            CHECK(!(ps.pm_flags & (PMF_ADS | PMF_SPRINTING)));
            ps.stats[STAT_LADDER] = 0;
            move.cmd.buttons = 0;
            WeaponTick(1);
            CHECK(ps.weaponstate == WEAPON_RAISING && ps.weapon == move.cmd.weapon);
            CHECK(ps.weaponTime == BG_WeaponRaiseTime(ps.weapon));
        }
    }
    /* Exact-note ladder entry finishes before chamber completion, just like
       a holster. Late entry keeps an already committed chambered round. */
    for (offset = -1; offset <= 1; offset++) {
        Reset(111, 0, 180);
        ps.weaponstate = WEAPON_BOLTING;
        ps.weaponAnimSeq = ASEQ_FIRE;
        ps.weaponAnimTime = Note(WP_SHOTGUN, ASEQ_FIRE, WNOTE_BOLT_CLOSED) - 1;
        ps.weaponTime = BG_WeaponFireLength(WP_SHOTGUN) - ps.weaponAnimTime;
        ps.stats[STAT_UNCHAMBERED] = 1 << WP_SHOTGUN;
        if (offset > 0) WeaponTick(1); /* really commit the close before grabbing */
        else ps.weaponAnimTime += offset;
        ps.stats[STAT_LADDER] = LADDER_ATTACHED;
        WeaponTick(1);
        CHECK(!!ps.stats[STAT_UNCHAMBERED] == (offset <= 0));
        CHECK(ps.weaponstate == (offset == 0 ? WEAPON_LADDER : WEAPON_DROPPING));
        CHECK(ps.weaponTime == (offset == 0 ? 0 : BG_LADDER_DROP_TIME));
        if (offset) WeaponTick(BG_LADDER_DROP_TIME);
        ps.stats[STAT_LADDER] = 0;
        WeaponTick(1);
        WeaponTick(BG_WeaponRaiseTime(WP_SHOTGUN));
        CHECK(ps.weaponstate == WEAPON_READY);
        WeaponTick(1);
        CHECK(ps.weaponstate == (offset <= 0 ? WEAPON_BOLTING : WEAPON_READY));
        /* the owed pump alone, from its open note (MW2's rechamber from READY) */
        if (offset <= 0) CHECK(ps.weaponAnimTime == Note(WP_SHOTGUN, ASEQ_FIRE, WNOTE_BOLT_OPEN) &&
            ps.weaponTime == BG_WeaponFireLength(WP_SHOTGUN) - Note(WP_SHOTGUN, ASEQ_FIRE, WNOTE_BOLT_OPEN));
    }
}

/* MW2's bg_ladder_yawcap (100, clamp 0x571B60): the view turns freely to
 * BG_LADDER_YAW_CAP either side of facing into the ladder and stops there,
 * the excess taken out of delta_angles, so turning back moves it at once. */
static void TestViewAndModes(void) {
    int yaw, mode, side;
    CHECK(BG_LADDER_YAW_CAP == 100.0f);
    for (yaw = 0; yaw < 360; yaw++) for (side = -1; side <= 1; side += 2) {
        float facing;
        Reset(111, 0, 180);
        ps.stats[STAT_LADDER] = LADDER_ATTACHED |
            ((ANGLE2SHORT(yaw) >> 4) << LADDER_YAW_SHIFT);
        CHECK((short)ps.stats[STAT_LADDER] == ps.stats[STAT_LADDER]);
        facing = LADDER_FACING(ps.stats[STAT_LADDER]);
        /* inside the cap, past Peace's old 90: free, nothing wound up */
        move.cmd.angles[YAW] = ANGLE2SHORT(facing + side * (BG_LADDER_YAW_CAP - 5));
        PM_UpdateViewAngles(&ps, &move.cmd);
        CHECK(fabs(AngleSubtract(ps.viewangles[YAW], facing) - side * (BG_LADDER_YAW_CAP - 5)) < 0.02f);
        CHECK(ps.delta_angles[YAW] == 0);
        move.cmd.angles[YAW] = ANGLE2SHORT(facing + side * (BG_LADDER_YAW_CAP + 20));
        PM_UpdateViewAngles(&ps, &move.cmd);
        CHECK(fabs(AngleSubtract(ps.viewangles[YAW], facing) - side * BG_LADDER_YAW_CAP) < 0.02f);
        move.cmd.angles[YAW] -= side * ANGLE2SHORT(10);
        PM_UpdateViewAngles(&ps, &move.cmd);
        CHECK(fabs(AngleSubtract(ps.viewangles[YAW], facing) - side * (BG_LADDER_YAW_CAP - 10)) < 0.02f);
    }
    for (mode = PM_NOCLIP; mode <= PM_SPINTERMISSION; mode++) {
        Reset(111, 0, 180);
        Tick(8); CHECK(Attached());
        ps.pm_type = mode;
        Tick(8); CHECK(!Attached());
    }
    Reset(111, 0, 180);
    ps.stats[STAT_HEALTH] = 0;
    Tick(8); CHECK(!Attached());

    Reset(111, 0, 180);
    move.cmd.buttons = BUTTON_ATTACK | BUTTON_RELOAD | BUTTON_ADS | BUTTON_SPRINT | BUTTON_USE_HOLDABLE;
    move.cmd.forwardmove = 127;
    Tick(8);
    CHECK(ps.weaponstate == WEAPON_DROPPING && ps.weaponTime == BG_LADDER_DROP_TIME);
    Run(BG_LADDER_DROP_TIME, 8);
    CHECK(ps.weaponstate == WEAPON_LADDER && ps.ammo[WP_SHOTGUN] == 3);
    CHECK(!(ps.eFlags & EF_FIRING));
    CHECK(!(ps.pm_flags & (PMF_ADS | PMF_SPRINTING | PMF_USE_ITEM_HELD)));
}

static void TestPredictionReplay(int dt) {
    playerState_t start, expected;
    int i, j;
    Reset(111, 0, 180);
    Tick(dt);
    start = ps;
    for (j = 0; j < 2; j++) {
        ps = start;
        /* Simulate signed-short stat snapshot serialization. */
        for (i = 0; i < MAX_STATS; i++) ps.stats[i] = (short)ps.stats[i];
        for (i = 0; i < 50; i++) {
            move.cmd.forwardmove = i < 20 ? 127 : 0;
            move.cmd.rightmove = i >= 20 && i < 35 ? 127 : 0;
            move.cmd.upmove = i == 35 ? 127 : 0;
            Tick(dt);
        }
        if (!j) expected = ps;
        else CHECK(memcmp(&expected, &ps, sizeof(ps)) == 0);
    }
}

/* A ladder ends a sprint, and with sprint held it waits for the button to
 * come up before the next one (MW2, CoD4's PM_EndSprint). MW2 decides the
 * sprint before the move (0x574A26), from the ladder the last command left
 * (PMF_LADDER in its end gate's 0x8018, its start gate's 0x801C, read before
 * PM_CheckLadderMove sets it, 0x574AF4): the grab's command sprints on and
 * the next ends it; the command that leaves the ladder starts no sprint, and
 * the next, the button still held, does. */
static void TestLadderEndsSprint(int dt) {
    int t, sprinted = 0;
    Reset(-150, 0, 24.125f); move.cmd.buttons = BUTTON_SPRINT; move.cmd.forwardmove = 127;
    for (t = 0; t < 3200 && !Attached(); t += dt) { Tick(dt); sprinted |= !Attached() && (ps.pm_flags & PMF_SPRINTING); }
    CHECK(sprinted && Attached() && (ps.pm_flags & PMF_SPRINTING));
    Tick(dt);
    CHECK(Attached() && !(ps.pm_flags & PMF_SPRINTING) && (ps.weapFlags & PWF_SPRINT_RELEASE));
    for (t = 0; t < 4800; t += dt) { Tick(dt); CHECK(!(ps.pm_flags & PMF_SPRINTING)); }
    CHECK(!Attached() && ps.groundEntityNum != ENTITYNUM_NONE);
    move.cmd.buttons = 0; Tick(dt); move.cmd.buttons = BUTTON_SPRINT; Tick(dt);
    CHECK(ps.pm_flags & PMF_SPRINTING);
    /* pressed on the ladder (no sprint, the button not made to wait), held
     * while climbing off the top */
    Reset(111, 0, 300); move.cmd.forwardmove = 127; Tick(dt);
    CHECK(Attached());
    move.cmd.buttons = BUTTON_SPRINT;
    for (t = 0; t < 2000 && Attached(); t += dt) {
        Tick(dt);
        CHECK(!(ps.pm_flags & PMF_SPRINTING) && !(ps.weapFlags & PWF_SPRINT_RELEASE));
    }
    CHECK(!Attached());
    Tick(dt);
    CHECK(!Attached() && (ps.pm_flags & PMF_SPRINTING));
    /* standing at the foot of the ladder, let go (feet on the floor, no
     * forward: no ladder), forward and a sprint pressed on one command: that
     * command's own ladder check takes the ladder, after the sprint has
     * started (MW2's one ladder check, 0x574AF4, comes after its sprint) */
    Reset(-150, 0, 24.125f); move.cmd.forwardmove = 127;
    for (t = 0; t < 3200 && !Attached(); t += dt) Tick(dt);
    CHECK(Attached());
    move.cmd.forwardmove = 0;
    for (t = 0; t < 200; t += dt) Tick(dt);
    CHECK(!Attached() && ps.groundEntityNum != ENTITYNUM_NONE && !(ps.pm_flags & PMF_SPRINTING));
    move.cmd.forwardmove = 127; move.cmd.buttons = BUTTON_SPRINT; Tick(dt);
    CHECK(Attached() && (ps.pm_flags & PMF_SPRINTING) && (ps.weapFlags & PWF_SPRINT_RELEASE));
    Tick(dt);
    CHECK(Attached() && !(ps.pm_flags & PMF_SPRINTING) && (ps.weapFlags & PWF_SPRINT_RELEASE));
    move.cmd.buttons = 0; move.cmd.forwardmove = 0;
}
/* A jump ends a sprint but never makes its button come up first (MW2's
 * Jump_Start clears sprintButtonUpRequired, 0x56D9E6): with sprint held it is
 * back as soon as jump is let go, in the air. The jump button ends it before
 * the move (MW2's end gate 0xCF35 holds the jump), so the take-off command is
 * not sprinting and its take-off has cleared the wait. Holding jump keeps one
 * from starting, on the floor as well. */
static void TestJumpSprint(int dt) {
    int t;
    Reset(-300, -230, 24.125f); move.cmd.angles[YAW] = ANGLE2SHORT(90);
    move.cmd.buttons = BUTTON_SPRINT; move.cmd.forwardmove = 127;
    for (t = 0; t < 48; t += dt) Tick(dt);
    CHECK((ps.pm_flags & PMF_SPRINTING) && ps.groundEntityNum != ENTITYNUM_NONE);
    move.cmd.upmove = 127; Tick(dt);
    CHECK(ps.groundEntityNum == ENTITYNUM_NONE && ps.jumpLand < 0 && !(ps.pm_flags & PMF_SPRINTING));
    CHECK(!(ps.weapFlags & PWF_SPRINT_RELEASE));
    Tick(dt);
    CHECK(ps.groundEntityNum == ENTITYNUM_NONE && !(ps.pm_flags & PMF_SPRINTING));
    move.cmd.upmove = 0; Tick(dt);
    CHECK(ps.groundEntityNum == ENTITYNUM_NONE && (ps.pm_flags & PMF_SPRINTING));
    Reset(-300, -230, 24.125f); move.cmd.angles[YAW] = ANGLE2SHORT(90);
    move.cmd.buttons = BUTTON_SPRINT; move.cmd.upmove = 127;
    for (t = 0; t < 1600 && !(t > 80 && ps.groundEntityNum != ENTITYNUM_NONE); t += dt) Tick(dt);
    CHECK(ps.groundEntityNum != ENTITYNUM_NONE && (ps.pm_flags & PMF_JUMP_HELD));
    move.cmd.forwardmove = 127; for (t = 0; t < 40; t += dt) Tick(dt);
    CHECK(!(ps.pm_flags & PMF_SPRINTING));
    move.cmd.upmove = 0; Tick(dt);
    CHECK(ps.pm_flags & PMF_SPRINTING);
    move.cmd.buttons = 0; move.cmd.forwardmove = 0;
}
static float FlatSpeed(void) { return sqrt(ps.velocity[0] * ps.velocity[0] + ps.velocity[1] * ps.velocity[1]); }
/* MW2's landing, on real collision: a jump's touchdown keeps 0.67 of the
 * velocity (PM_CrashLand), the first command on the ground 0.65 more and starts an
 * 1800ms slowdown (Jump_ApplySlowdown), whose friction and next jump are
 * scaled by BG_JumpLandFactor; a jump within BG_JUMP_WAIT of the last is
 * refused, and the press is spent. */
static void TestLanding(void) {
    float air, v, top; int t, landed;
    Reset(-300, -240, 24.125f); move.cmd.angles[YAW] = ANGLE2SHORT(90);
    move.cmd.forwardmove = 127;
    for (t = 0; t < 40; t++) Tick(8);
    CHECK(ps.groundEntityNum != ENTITYNUM_NONE && fabs(FlatSpeed() - ps.speed) < 2);
    v = ps.origin[2];
    move.cmd.upmove = 127; Tick(8); move.cmd.upmove = 0;
    CHECK(ps.groundEntityNum == ENTITYNUM_NONE && ps.jumpLand == -1 &&
          ps.jumpWait > 0 && ps.velocity[2] > 0);
    /* MW2's jump_height, whatever the speed: BG_JUMP_HEIGHT, and a little more
     * at 8ms commands, where rounding the speed every command lifts it, as
     * MW2's at 125fps (6.4 u/s of gravity a command rounds back up by 0.4). */
    for (t = 0, top = ps.origin[2]; t < 200 && ps.groundEntityNum == ENTITYNUM_NONE; t++) {
        air = FlatSpeed(); Tick(8); if (ps.origin[2] > top) top = ps.origin[2];
    }
    CHECK(top - v > BG_JUMP_HEIGHT + 1.5f && top - v < BG_JUMP_HEIGHT + 3);
    CHECK(ps.groundEntityNum != ENTITYNUM_NONE && ps.jumpLand == -1);
    CHECK(fabs(FlatSpeed() - air * 0.67f) < 2);               /* touchdown */
    v = FlatSpeed(); Tick(8);
    CHECK(ps.jumpLand == BG_JUMP_LAND_TIME && FlatSpeed() < v * 0.65f + 10);
    for (t = 0; t < 60; t++) Tick(8);                          /* about half a second */
    CHECK(FlatSpeed() < ps.speed * 0.85f && ps.origin[1] < 250);
    move.cmd.forwardmove = 0;
    for (t = 0; t < 300 && ps.jumpLand; t++) Tick(8);
    CHECK(ps.jumpLand == 0 && t * 8 <= BG_JUMP_LAND_TIME - 60 * 8 + 8);
    /* A jump right after a landing is lower, by the slowdown's factor. */
    Reset(-300, -230, 24.125f); move.cmd.angles[YAW] = ANGLE2SHORT(90);
    move.cmd.upmove = 127; Tick(8); move.cmd.upmove = 0;
    for (t = 0; t < 200 && ps.groundEntityNum == ENTITYNUM_NONE; t++) Tick(8);
    landed = ps.groundEntityNum != ENTITYNUM_NONE;
    CHECK(landed && ps.jumpWait == 0);
    Tick(8); CHECK(ps.jumpLand == BG_JUMP_LAND_TIME);
    move.cmd.upmove = 127; Tick(8); move.cmd.upmove = 0;
    CHECK(ps.groundEntityNum == ENTITYNUM_NONE &&
          ps.velocity[2] < BG_JumpVelocity(&ps) / sqrt(BG_JumpLandFactor(BG_JUMP_LAND_TIME - 8)) + 1 &&
          ps.velocity[2] > BG_JumpVelocity(&ps) / sqrt(2.5f) - 10);
    /* That low hop lands inside the wait: the press there is spent, held or
     * not, and only a fresh press after the wait jumps. */
    for (t = 0; t < 200 && ps.groundEntityNum == ENTITYNUM_NONE; t++) Tick(8);
    CHECK(ps.groundEntityNum != ENTITYNUM_NONE && ps.jumpWait > 0);
    for (t = 0; t < 30; t++) { move.cmd.upmove = 127; Tick(8); CHECK(ps.groundEntityNum != ENTITYNUM_NONE); }
    CHECK(ps.jumpWait == 0);
    move.cmd.upmove = 0; Tick(8); move.cmd.upmove = 127; Tick(8); move.cmd.upmove = 0;
    CHECK(ps.groundEntityNum == ENTITYNUM_NONE);
    /* A press made in the air is spent by touchdown (MW2's Jump_Check reads
     * the command before): held through the landing it never jumps. */
    for (t = 0; t < 300; t++) Tick(8);
    CHECK(ps.groundEntityNum != ENTITYNUM_NONE && ps.jumpWait == 0 && ps.jumpLand == 0);
    move.cmd.upmove = 127; Tick(8); move.cmd.upmove = 0; Tick(8); Tick(8);
    CHECK(ps.groundEntityNum == ENTITYNUM_NONE);
    move.cmd.upmove = 127;
    for (t = 0; t < 200 && ps.groundEntityNum == ENTITYNUM_NONE; t++) Tick(8);
    CHECK(ps.groundEntityNum != ENTITYNUM_NONE && ps.jumpWait == 0);
    for (t = 0; t < 30; t++) { Tick(8); CHECK(ps.groundEntityNum != ENTITYNUM_NONE); }
    move.cmd.upmove = 0; Tick(8); move.cmd.upmove = 127; Tick(8); move.cmd.upmove = 0;
    CHECK(ps.groundEntityNum == ENTITYNUM_NONE);
    /* A landing a step above the take-off cuts to 0.5 and slows for 1200ms. */
    for (t = 0; t < 2; t++) {
        Reset(-300, -230, 24.125f); Tick(8);
        CHECK(ps.groundEntityNum != ENTITYNUM_NONE);
        ps.jumpLand = -1; ps.jumpOriginZ = ps.origin[2] - (t ? BG_JUMP_LAND_STEP : 0);
        ps.velocity[0] = 200; move.cmd.forwardmove = 0; Tick(8);
        CHECK(ps.jumpLand == (t ? BG_JUMP_LAND_HIGH : BG_JUMP_LAND_TIME));
        CHECK(ps.velocity[0] < (t ? 0.5f : 0.65f) * 200 + 0.5f && ps.velocity[0] > (t ? 0.5f : 0.65f) * 200 - 30);
    }
    /* A ladder clears the jump state. */
    Reset(-150, 0, 24.125f); move.cmd.forwardmove = 127;
    for (t = 0; t < 400 && !Attached(); t++) Tick(8);
    CHECK(Attached());
    ps.jumpLand = 900; ps.jumpOriginZ = 1; Tick(8);
    CHECK(Attached() && ps.jumpLand == 0 && ps.jumpOriginZ == 0);
    move.cmd.forwardmove = 0;
}
/* MW2's step down (PM_StepSlideMove): from the ground, a drop of up to 9
 * units is walked, not flown - so stairs and curbs cost no landing cut and
 * keep a landing's slowdown. Higher drops still fly. Brushes are the engine's
 * own temporary box models, so the clipping is Q3's. */
/* A box may stand for a player (its entity number, CONTENTS_BODY), for water
 * (pointcontents only), or carry one sloped face along y. A sloped box is
 * traced as CM_TraceThroughBrush traces a brush: its six axial planes are
 * the bevels, so the box clip is exact. */
typedef struct { vec3_t mn, mx, n; float d; int ent, contents; qboolean sloped; } stairBox_t;
static stairBox_t stairBoxes[24]; static int numStairBoxes;
static void AddStairBox(float x0, float y0, float z0, float x1, float y1, float z1) {
    stairBox_t *b = &stairBoxes[numStairBoxes++];
    CHECK(numStairBoxes <= ARRAY_LEN(stairBoxes));
    memset(b, 0, sizeof(*b)); b->ent = ENTITYNUM_WORLD; b->contents = CONTENTS_SOLID;
    VectorSet(b->mn, x0, y0, z0); VectorSet(b->mx, x1, y1, z1);
}
static void AddPlayerBox(int ent, float x0, float y0, float z0, float x1, float y1, float z1) {
    AddStairBox(x0, y0, z0, x1, y1, z1);
    stairBoxes[numStairBoxes - 1].ent = ent; stairBoxes[numStairBoxes - 1].contents = CONTENTS_BODY;
}
static void AddWaterBox(float x0, float y0, float z0, float x1, float y1, float z1) {
    AddStairBox(x0, y0, z0, x1, y1, z1); stairBoxes[numStairBoxes - 1].contents = CONTENTS_WATER;
}
/* Solid below the face through (y = 0, zAtY0) whose normal is (0, ny, nz). */
static void AddSlopeBox(float x0, float y0, float z0, float x1, float y1, float z1,
    float ny, float nz, float zAtY0) {
    stairBox_t *b = &stairBoxes[numStairBoxes];
    AddStairBox(x0, y0, z0, x1, y1, z1);
    VectorSet(b->n, 0, ny, nz); VectorNormalize(b->n);
    b->d = b->n[2] * zAtY0; b->sloped = qtrue;
}
static void SlopeBoxTrace(trace_t *t, const stairBox_t *b, const vec3_t start, const vec3_t mins,
    const vec3_t maxs, const vec3_t end) {
    float enter = -1, leave = 1; int i, k, clip = -1; qboolean startout = qfalse, getout = qfalse;
    memset(t, 0, sizeof(*t)); t->fraction = 1;
    for (i = 0; i < 7; i++) {
        vec3_t n = { 0, 0, 0 }; float d, off = 0, d1, d2, f;
        if (i < 6) { n[i >> 1] = (i & 1) ? -1 : 1; d = (i & 1) ? -b->mn[i >> 1] : b->mx[i >> 1]; }
        else { VectorCopy(b->n, n); d = b->d; }
        for (k = 0; k < 3; k++) off += n[k] * (n[k] < 0 ? maxs[k] : mins[k]);
        d1 = DotProduct(start, n) - (d - off); d2 = DotProduct(end, n) - (d - off);
        if (d2 > 0) getout = qtrue;
        if (d1 > 0) startout = qtrue;
        if (d1 > 0 && (d2 >= SURFACE_CLIP_EPSILON || d2 >= d1)) return;
        if (d1 <= 0 && d2 <= 0) continue;
        if (d1 > d2) {
            f = (d1 - SURFACE_CLIP_EPSILON) / (d1 - d2); if (f < 0) f = 0;
            if (f > enter) { enter = f; clip = i; VectorCopy(n, t->plane.normal); }
        } else {
            f = (d1 + SURFACE_CLIP_EPSILON) / (d1 - d2); if (f > 1) f = 1;
            if (f < leave) leave = f;
        }
    }
    if (!startout) { t->startsolid = qtrue; if (!getout) { t->allsolid = qtrue; t->fraction = 0; } return; }
    if (enter < leave && enter > -1 && clip >= 0) t->fraction = enter < 0 ? 0 : enter;
}
static void StairTrace(trace_t *tr, const vec3_t start, const vec3_t mins, const vec3_t maxs,
    const vec3_t end, int pass, int mask) {
    int i, k, ent = ENTITYNUM_NONE, contents = 0; trace_t t; vec3_t lo, hi; (void)pass;
    memset(tr, 0, sizeof(*tr)); tr->fraction = 1; VectorCopy(end, tr->endpos);
    VectorCopy(mins, lo); VectorCopy(maxs, hi);
    for (i = 0; i < numStairBoxes; i++) {
        if (!(stairBoxes[i].contents & mask)) continue;
        if (stairBoxes[i].sloped) {
            SlopeBoxTrace(&t, &stairBoxes[i], start, lo, hi, end);
            for (k = 0; k < 3; k++) t.endpos[k] = start[k] + t.fraction * (end[k] - start[k]);
        } else {
            /* the engine's temporary box is CONTENTS_BODY whatever the box
             * stands for; the box's own contents were matched just above */
            clipHandle_t h = CM_TempBoxModel(stairBoxes[i].mn, stairBoxes[i].mx, qfalse);
            CM_BoxTrace(&t, start, end, lo, hi, h, CONTENTS_BODY, qfalse);
        }
        if (t.allsolid) tr->allsolid = qtrue;
        if (t.startsolid) tr->startsolid = qtrue;
        if (t.fraction < tr->fraction) {
            qboolean a = tr->allsolid, st = tr->startsolid; *tr = t; tr->allsolid = a; tr->startsolid = st;
            ent = stairBoxes[i].ent; contents = stairBoxes[i].contents;
        }
    }
    tr->entityNum = tr->fraction < 1 ? ent : tr->startsolid ? ENTITYNUM_WORLD : ENTITYNUM_NONE;
    if (tr->fraction < 1) tr->contents = contents;
}
static int StairContents(const vec3_t p, int pass) {
    int i, c = 0; (void)pass;
    for (i = 0; i < numStairBoxes; i++) {
        const stairBox_t *b = &stairBoxes[i];
        if (p[0] >= b->mn[0] && p[0] <= b->mx[0] && p[1] >= b->mn[1] && p[1] <= b->mx[1] &&
            p[2] >= b->mn[2] && p[2] <= b->mx[2] && (!b->sloped || DotProduct(p, b->n) <= b->d)) c |= b->contents;
    }
    return c;
}
static void StairReset(float x, float y, float z) {
    Reset(x, y, z); move.trace = StairTrace; move.pointcontents = StairContents;
}
/* Step events of one command, as cgame's eye smoothing reads them: n[0] up,
 * n[1] EV_STEP_DOWN_4, n[2] EV_STEP_DOWN_8. */
static void StepTick(int dt, int n[3]) {
    int i, seq = ps.eventSequence;
    Tick(dt);
    CHECK(ps.eventSequence - seq <= MAX_PS_EVENTS);
    for (i = seq; i < ps.eventSequence; i++) {
        int ev = ps.events[i & (MAX_PS_EVENTS - 1)] & ~EV_EVENT_BITS;
        n[0] += ev >= EV_STEP_4 && ev <= EV_STEP_16;
        n[1] += ev == EV_STEP_DOWN_4; n[2] += ev == EV_STEP_DOWN_8;
    }
}
static void TestStairs(void) {
    const float risers[] = { 4, 6, 8, 16 };
    int r, k, t, lifts, cuts;
    for (r = 0; r < ARRAY_LEN(risers); r++) {
        numStairBoxes = 0;
        AddStairBox(-1000, -1000, -1000, 1000, 0, 0);
        for (k = 1; k <= 12; k++) AddStairBox(-1000, 16 * (k - 1), -1000, 1000, 16 * k, -risers[r] * k);
        AddStairBox(-1000, 16 * 12, -1000, 1000, 4000, -risers[r] * 12);
        Reset(0, -200, 24.125f); move.trace = StairTrace; move.pointcontents = StairContents;
        move.cmd.angles[YAW] = ANGLE2SHORT(90); move.cmd.forwardmove = 127;
        for (t = 0; t < 400 && ps.origin[1] < -64; t++) Tick(8);
        CHECK(ps.groundEntityNum != ENTITYNUM_NONE);
        lifts = cuts = 0;
        for (t = 0; t < 2000 && ps.origin[1] < 16 * 12 + 32; t++) {
            int wasAir = ps.groundEntityNum == ENTITYNUM_NONE; float before = FlatSpeed();
            Tick(8);
            if (!wasAir && ps.groundEntityNum == ENTITYNUM_NONE) lifts++;
            if (wasAir && ps.groundEntityNum != ENTITYNUM_NONE && FlatSpeed() < before * 0.75f) cuts++;
        }
        CHECK(ps.origin[1] >= 16 * 12 + 32);
        if (risers[r] <= 8) CHECK(lifts == 0 && cuts == 0);
        else CHECK(lifts > 0);
    }
    /* A landing's slowdown survives walking down a 6-unit curb. */
    numStairBoxes = 0;
    AddStairBox(-1000, -1000, -1000, 1000, 0, 0);
    AddStairBox(-1000, 0, -1000, 1000, 4000, -6);
    Reset(0, -250, 24.125f); move.trace = StairTrace; move.pointcontents = StairContents;
    move.cmd.angles[YAW] = ANGLE2SHORT(90); move.cmd.forwardmove = 127;
    for (t = 0; t < 20; t++) Tick(8);
    move.cmd.upmove = 127; Tick(8); move.cmd.upmove = 0;
    for (t = 0; t < 200 && ps.jumpLand <= 0; t++) Tick(8);
    CHECK(ps.jumpLand > 0 && ps.origin[1] < 0);
    for (t = 0; t < 200 && ps.origin[1] < 40; t++) { Tick(8); CHECK(ps.jumpLand > 0 || ps.origin[1] >= 40); }
    move.cmd.forwardmove = 0;
    /* The same stairs are walked up without leaving the ground. */
    numStairBoxes = 0;
    AddStairBox(-1000, -1000, -1000, 1000, 0, 0);
    for (k = 1; k <= 12; k++) AddStairBox(-1000, 16 * (k - 1), -1000, 1000, 16 * k, -16 * k);
    AddStairBox(-1000, 16 * 12, -1000, 1000, 4000, -16 * 12);
    Reset(0, 16 * 12 + 100, 24.125f - 16 * 12); move.trace = StairTrace; move.pointcontents = StairContents;
    move.cmd.angles[YAW] = ANGLE2SHORT(-90); move.cmd.forwardmove = 127;
    for (t = 0; t < 4; t++) Tick(8);
    CHECK(ps.groundEntityNum != ENTITYNUM_NONE);
    lifts = 0;
    for (t = 0; t < 2000 && ps.origin[1] > -32; t++) { Tick(8); if (ps.groundEntityNum == ENTITYNUM_NONE) lifts++; }
    CHECK(ps.origin[1] <= -32 && lifts == 0 && fabs(ps.origin[2] - 24.125f) < 0.5f);
    move.cmd.forwardmove = 0;
}
/* MW2's air step (Jump_GetStepHeight): in the air only a jump steps up, and
 * only to its own height above the take-off. A fall never climbs the ledge. */
static void AirStepV(int jumpLand, float originAbove, float ledgeAbove, float vz, int fmove) {
    numStairBoxes = 0;
    AddStairBox(-1000, -1000, -1000, 1000, 0, 0);
    AddStairBox(-1000, 0, -1000, 1000, 1000, 100);
    Reset(0, -15.5f, 24.125f); move.trace = StairTrace; move.pointcontents = StairContents;
    ps.origin[2] = 100 + 24 - ledgeAbove;
    ps.groundEntityNum = ENTITYNUM_NONE; VectorSet(ps.velocity, 0, 200, vz);
    ps.jumpLand = jumpLand; ps.jumpOriginZ = ps.origin[2] - originAbove;
    move.cmd.angles[YAW] = ANGLE2SHORT(90); move.cmd.forwardmove = fmove;
    Tick(8);
    move.cmd.forwardmove = 0;
}
static void AirStep(int jumpLand, float originAbove, float ledgeAbove) { AirStepV(jumpLand, originAbove, ledgeAbove, 0, 127); }
static void TestAirStep(void) {
    const float jumpHeight = BG_JUMP_HEIGHT;
    int t; float z;
    AirStep(-1, 4, 10);                  /* a jump reaches the lip: up onto it */
    CHECK(ps.origin[1] > -15 && ps.origin[2] > 124);
    AirStep(0, 4, 10);                   /* a fall into the same lip does not climb it */
    CHECK(ps.origin[1] < -15 && ps.origin[2] < 115);
    AirStep(-1, jumpHeight - 5, 10);     /* past the jump's height: 5 of 10, no step */
    CHECK(ps.origin[1] < -15 && ps.origin[2] < 115);
    AirStep(-1, jumpHeight - 15, 10);    /* inside it: 15 of 10 */
    CHECK(ps.origin[1] > -15 && ps.origin[2] > 124);
    /* Pressed along a wall off a drop, the step's push down finds nothing:
     * never STEPSIZE_DOWN more than the lift in one move. (That only the
     * lift is undone is TestStepRules' lip: here both slides are the same.) */
    numStairBoxes = 0;
    AddStairBox(-1000, -1000, -1000, 1000, 0, 0);
    AddStairBox(-1000, 0, -1000, 1000, 1000, -200);
    AddStairBox(16, -1000, -1000, 1000, 1000, 200);
    Reset(0.5f, -40, 24.125f); move.trace = StairTrace; move.pointcontents = StairContents;
    move.cmd.angles[YAW] = ANGLE2SHORT(80); move.cmd.forwardmove = 127;
    Tick(8); CHECK(ps.groundEntityNum != ENTITYNUM_NONE);
    for (t = 0; t < 400 && ps.groundEntityNum != ENTITYNUM_NONE; t++) {
        z = ps.origin[2]; Tick(8);
        CHECK(ps.origin[2] > z - 0.5f || ps.groundEntityNum == ENTITYNUM_NONE);
        if (ps.groundEntityNum == ENTITYNUM_NONE) CHECK(ps.origin[2] > z - 1);
    }
    CHECK(ps.groundEntityNum == ENTITYNUM_NONE && ps.origin[1] > 15);
    move.cmd.forwardmove = 0;
}
/* MW2's progress check (PM_StepSlideMove 0x4b1bbe): the step is kept only if
 * it got farther along the move than the unstepped slide, which is otherwise
 * pushed down instead. A lifted box meeting a header the player fits under
 * never stops the walk: along a wall under a lintel 8 above the head,
 * standing or crouched, or down a 30 degree ramp (a step on every move) into
 * an opening 2 to STEPSIZE above the head. */
static void TestStepProgress(void) {
    const int frames[] = { 8, 33, 66 };
    const float clear[] = { 2, STEPSIZE / 2, STEPSIZE }, ny = 0.5f, nz = 0.866f;
    int i, c, t;
    for (i = 0; i < ARRAY_LEN(frames); i++) {
        for (c = 0; c < 2; c++) {
            numStairBoxes = 0;
            AddStairBox(-1000, -1000, -1000, 2000, 1000, 0);
            AddStairBox(-1000, PLAYER_WIDTH + 1, -1000, 2000, 1000, 1000);
            AddStairBox(100, -1000, -MINS_Z + (c ? CROUCH_HEIGHT : DEFAULT_HEIGHT) + 8, 2000, 1000, 1000);
            StairReset(0, 0, 24.125f);
            move.cmd.angles[YAW] = ANGLE2SHORT(20); move.cmd.forwardmove = 127; move.cmd.buttons = c ? BUTTON_CROUCH : 0;
            for (t = 0; t < 3000 / frames[i]; t++) Tick(frames[i]);
            CHECK(ps.origin[0] > 100 + PLAYER_WIDTH && ps.groundEntityNum != ENTITYNUM_NONE);
        }
        move.cmd.buttons = 0;
        for (c = 0; c < ARRAY_LEN(clear); c++) {
            /* the head where the front face meets the opening at y = 100 */
            float head = -MINS_Z + DEFAULT_HEIGHT - ny / nz * (100 - 2 * PLAYER_WIDTH);
            numStairBoxes = 0;
            AddSlopeBox(-1000, -1000, -2000, 1000, 2000, 2000, ny, nz, 0);
            AddStairBox(-1000, 100, head + clear[c], 1000, 2000, 3000);
            StairReset(0, -100, -MINS_Z + ny / nz * (100 + PLAYER_WIDTH) + 1);
            move.cmd.angles[YAW] = ANGLE2SHORT(90); move.cmd.forwardmove = 127;
            for (t = 0; t < 2000 / frames[i]; t++) Tick(frames[i]);
            CHECK(ps.origin[1] > 200 && ps.groundEntityNum != ENTITYNUM_NONE);
        }
    }
    move.cmd.forwardmove = 0;
}
/* MW2's Jump_IsPlayerAboveMax: a jump's step never ends at its own height
 * above the take-off, so at no frame rate does a run-up jump end on a ledge
 * its arc does not reach. Jump_ClampVelocity: what the step gains comes off
 * the rise left, so a step onto ground rising away (a walkable slope) keeps
 * no more upward speed than takes it to BG_JUMP_HEIGHT. */
static void TestJumpStepCap(void) {
    const int frames[] = { 8, 16, 33, 66 };
    const float over[] = { 0.25f, 1, 2 }, feet = 26;
    int i, h, t; float d, room, peak, top;
    for (i = 0; i < ARRAY_LEN(frames); i++) {
        /* What the jump's own arc reaches at this frame rate (TestLanding
         * pins it); a ledge above that is reached only by a step. */
        numStairBoxes = 0;
        AddStairBox(-1000, -2000, -1000, 1000, 2000, 0);
        StairReset(0, 0, 24.125f); Tick(frames[i]);
        move.cmd.upmove = 127; Tick(frames[i]); move.cmd.upmove = 0;
        for (t = 0, peak = 0; t < 2000 / frames[i] && ps.groundEntityNum == ENTITYNUM_NONE; t++) {
            Tick(frames[i]); if (ps.origin[2] - ps.jumpOriginZ > peak) peak = ps.origin[2] - ps.jumpOriginZ;
        }
        CHECK(peak > BG_JUMP_HEIGHT - 1 && peak < BG_JUMP_HEIGHT + 3);
        if (peak < BG_JUMP_HEIGHT) peak = BG_JUMP_HEIGHT;
        /* full speed at the take-off, the jump a quarter unit later each run */
        for (h = 0; h < ARRAY_LEN(over); h++) {
            for (d = 0; d < 160; d += 0.25f) {
                top = 24.125f + MINS_Z + peak + over[h];
                numStairBoxes = 0;
                AddStairBox(-1000, -2000, -1000, 1000, 0, 0);
                AddStairBox(-1000, 0, -1000, 1000, 1000, top);
                StairReset(0, -d - PLAYER_WIDTH - 1, 24.125f); ps.velocity[1] = ps.speed;
                move.cmd.angles[YAW] = ANGLE2SHORT(90); move.cmd.forwardmove = 127;
                Tick(frames[i]); CHECK(ps.groundEntityNum != ENTITYNUM_NONE);
                move.cmd.upmove = 127; Tick(frames[i]); move.cmd.upmove = 0;
                CHECK(ps.jumpLand == -1);
                for (t = 0; t < 2000 / frames[i] && ps.groundEntityNum == ENTITYNUM_NONE; t++) Tick(frames[i]);
                CHECK(ps.groundEntityNum != ENTITYNUM_NONE && ps.origin[2] < top);
            }
        }
    }
    numStairBoxes = 0;
    AddStairBox(-1000, -1000, -1000, 1000, 0, 0);
    AddSlopeBox(-1000, 0, -1000, 1000, 1000, 2000, -0.6f, 0.8f, 30);
    StairReset(0, -15.5f, 24.125f + feet);
    ps.jumpLand = -1; ps.jumpOriginZ = 24.125f; ps.jumpWait = BG_JUMP_WAIT; ps.pm_flags |= PMF_JUMP_HELD;
    VectorSet(ps.velocity, 0, ps.speed, sqrt(BG_JumpVelocity(&ps) * BG_JumpVelocity(&ps) - 2 * ps.gravity * feet));
    move.cmd.angles[YAW] = ANGLE2SHORT(90); move.cmd.forwardmove = 0;
    Tick(8);
    room = ps.jumpOriginZ + BG_JUMP_HEIGHT - ps.origin[2];
    CHECK(ps.origin[1] > -15 && room > 0 && ps.velocity[2] > 0);
    CHECK(ps.velocity[2] <= sqrt(2 * ps.gravity * room) + 1);
}
/* MW2's step slowdown (PM_StepSlideMove 0x4b1d19): a walked step keeps
 * 0.2 + 0.8 * (1 - height / STEPSIZE) of the speed, up a stair or down one;
 * flat ground keeps all of it. */
static void TestStepSlowdown(void) {
    const int frames[] = { 8, 33 };
    const float riser = 8;
    int i, up, k, t; float z;
    for (i = 0; i < ARRAY_LEN(frames); i++) {
        for (up = 0; up < 2; up++) {
            float r = up ? riser : -riser;
            numStairBoxes = 0;
            AddStairBox(-1000, -1000, -1000, 1000, 0, 0);
            for (k = 1; k <= 6; k++) AddStairBox(-1000, 16 * (k - 1), -1000, 1000, 16 * k, r * k);
            AddStairBox(-1000, 96, -1000, 1000, 2000, r * 6);
            StairReset(0, -200, 24.125f);
            move.cmd.angles[YAW] = ANGLE2SHORT(90); move.cmd.forwardmove = 127;
            for (t = 0; t < 400 && ps.origin[1] < -100; t++) Tick(frames[i]);
            CHECK(ps.groundEntityNum != ENTITYNUM_NONE && fabs(FlatSpeed() - ps.speed) < 1);
            for (t = 0; t < 400; t++) {
                z = ps.origin[2]; Tick(frames[i]);
                if (fabs(ps.origin[2] - z) > 0.5f) break;
                CHECK(fabs(FlatSpeed() - ps.speed) < 1);
            }
            CHECK(fabs(ps.origin[2] - z - r) < 0.5f && ps.groundEntityNum != ENTITYNUM_NONE);
            CHECK(fabs(FlatSpeed() - ps.speed * (STEP_SPEED_KEEP + (1 - STEP_SPEED_KEEP) * (1 - riser / STEPSIZE))) < 1);
        }
    }
    move.cmd.forwardmove = 0;
}
/* MW2 has neither mode, so the step's push down must hold neither to the
 * ground: a water jump from a pool's floor leaves it as a jump does, and
 * flight takes off from the floor with up held. */
static void TestWaterJumpAndFlight(void) {
    const int frames[] = { 8, 16, 33, 50 };
    int i, t, jumped;
    for (i = 0; i < ARRAY_LEN(frames); i++) {
        numStairBoxes = 0;
        AddStairBox(-1000, -1000, -1000, 16, 1000, 0);
        AddStairBox(16, -1000, -1000, 1000, 1000, 36);
        AddWaterBox(-1000, -1000, -1000, 16, 1000, 40);
        StairReset(-100, 0, 24.125f); move.cmd.forwardmove = 127;
        for (t = jumped = 0; t < 3000 / frames[i]; t++) {
            Tick(frames[i]);
            if (ps.pm_flags & PMF_TIME_WATERJUMP) jumped++;
            else if (!jumped) CHECK(ps.groundEntityNum != ENTITYNUM_NONE && ps.origin[2] < 24.25f);
        }
        CHECK(jumped > 0);
        CHECK(ps.origin[0] > 16 + PLAYER_WIDTH && ps.origin[2] > 36 - MINS_Z && ps.groundEntityNum != ENTITYNUM_NONE);
        move.cmd.forwardmove = 0;
        numStairBoxes = 0;
        AddStairBox(-1000, -1000, -1000, 1000, 1000, 0);
        StairReset(0, 0, 24.125f); Tick(frames[i]);
        CHECK(ps.groundEntityNum != ENTITYNUM_NONE);
        ps.powerups[PW_FLIGHT] = 1; move.cmd.upmove = 127;
        Run(1000, frames[i]);
        CHECK(ps.origin[2] > 24.125f + STEPSIZE && ps.velocity[2] > 0 && ps.groundEntityNum == ENTITYNUM_NONE);
        move.cmd.upmove = 0;
    }
}
/* MW2's PM_ProjectVelocity on the step's landing: a jump that steps onto a
 * flat ledge while still rising lays the rise along the ground, keeping the
 * speed's length; a falling one keeps its ground speed. */
static void TestStepProjection(void) {
    const float vz = 120;
    float rise;
    AirStepV(-1, 4, 10, vz, 0);
    rise = vz - ps.gravity * 8 * 0.001f;    /* what the 8ms command's gravity leaves */
    CHECK(ps.origin[1] > -15 && ps.origin[2] > 124 && ps.velocity[2] == 0);
    CHECK(fabs(FlatSpeed() - sqrt(200 * 200 + rise * rise)) < 1);
    AirStepV(-1, 4, 10, -vz, 0);
    CHECK(ps.origin[1] > -15 && ps.origin[2] > 124 && fabs(ps.velocity[2]) < 1 && fabs(FlatSpeed() - 200) < 1);
}
/* MW2's PM_GroundTrace: another player is never ground. Dropped onto one's
 * head the player rests there in the air (no landing), and a jump press
 * there does not jump. */
static void TestPlayerNotGround(void) {
    const int frames[] = { 8, 16, 33 };
    int i, t;
    for (i = 0; i < ARRAY_LEN(frames); i++) {
        numStairBoxes = 0;
        AddStairBox(-1000, -1000, -1000, 1000, 1000, 0);
        AddPlayerBox(1, -PLAYER_WIDTH, -PLAYER_WIDTH, 0, PLAYER_WIDTH, PLAYER_WIDTH, DEFAULT_HEIGHT - MINS_Z);
        StairReset(0, 0, 200);
        for (t = 0; t < 2000 / frames[i]; t++) { Tick(frames[i]); CHECK(ps.groundEntityNum == ENTITYNUM_NONE); }
        CHECK(fabs(ps.origin[2] - (DEFAULT_HEIGHT - 2 * MINS_Z)) < 1);
        move.cmd.upmove = 127;
        for (t = 0; t < 500 / frames[i]; t++) {
            Tick(frames[i]);
            CHECK(ps.groundEntityNum == ENTITYNUM_NONE && ps.jumpLand != -1 && ps.velocity[2] <= 0);
        }
        move.cmd.upmove = 0;
    }
}
/* MW2's Jump_PushOffLadder: a jump off a ladder keeps BG_LADDER_JUMP_SCALE of
 * a jump's take-off speed, so it rises that squared of BG_JUMP_HEIGHT. */
static void TestLadderJumpHeight(int dt) {
    const float rise = BG_JUMP_HEIGHT * BG_LADDER_JUMP_SCALE * BG_LADDER_JUMP_SCALE;
    float v, top; int t;
    Reset(111, 0, 180);
    v = BG_JumpVelocity(&ps) * BG_LADDER_JUMP_SCALE;
    Tick(dt); CHECK(Attached());
    Tick(dt);
    move.cmd.upmove = 127; Tick(dt); move.cmd.upmove = 0;
    CHECK(!Attached() && ps.jumpLand == -1);
    CHECK(ps.velocity[2] <= v + 0.5f && ps.velocity[2] >= v - ps.gravity * dt * 0.001f - 1);
    for (t = 0, top = ps.origin[2]; t < 2000 / dt && ps.velocity[2] > 0; t++) { Tick(dt); if (ps.origin[2] > top) top = ps.origin[2]; }
    CHECK(fabs(top - ps.jumpOriginZ - rise) < 3);  /* the 8ms rounding adds what TestLanding allows */
}
/* MW2's jump_ladderPushVel: a jump off a still hang, looking straight at the
 * ladder (where MW2's push along the view, reflected off the ladder, is the
 * same), leaves at BG_LADDER_JUMP_PUSH (128) away from the face, with nothing
 * sideways. */
static void TestLadderPush(int dt) {
    vec3_t angles, out;
    CHECK(BG_LADDER_JUMP_PUSH == 128.0f);
    Reset(111, 0, 180);
    Tick(dt); CHECK(Attached());
    Run(1000, dt); CHECK(Attached() && VectorLength(ps.velocity) == 0);
    VectorSet(angles, 0, LADDER_FACING(ps.stats[STAT_LADDER]), 0);
    AngleVectors(angles, out, NULL, NULL);
    VectorNegate(out, out);
    move.cmd.upmove = 127; Tick(dt); move.cmd.upmove = 0;
    CHECK(!Attached() && ps.jumpLand == -1);
    CHECK(fabs(ps.velocity[0] * out[0] + ps.velocity[1] * out[1] - BG_LADDER_JUMP_PUSH) <= 0.5f);
    CHECK(fabs(ps.velocity[0] * out[1] - ps.velocity[1] * out[0]) <= 0.5f);
}
/* MW2's ladder drop is a weapon change, which CheckForChangeWeapon refuses in
 * every melee and offhand state and in the quick raise after one
 * (578bc0-578c04): a ladder grabbed with the knife, a frag or a Semtex out
 * takes nothing from it. The knife lands; the frag cooks on, and is thrown on
 * its release or goes off in the hand at the end of its fuse; the Semtex is
 * thrown, or Y cancels it; the gun comes back on its quick raise; and the
 * ladder drop starts on the command after the latch clears, never before (that
 * command is still the quick raise's: 578bc9-578bf2). Nothing new starts on the
 * ladder meanwhile. The grab is real contact with the shipped
 * BSP, through the real Pmove. */
static int fired[MAX_WEAPONS], suicides, pictureAsks;
/* The picture's hang never disagrees with pmove's. cgame stows the gun of a
 * ladder's drop that has run its time when BG_LadderHolsterDown says the
 * held trigger's lock keeps it (MW2's drop animation has played out); pmove
 * keeps it when PM_WeaponTimeAdjust locks it. After every command that leaves a
 * drop on the ladder at weaponTime 1 or less, the trigger down, one more
 * command on a copy with the same input (still on the ladder, still naming
 * the gun in hand: what the playerState cannot carry) hangs it, a drop at
 * weaponTime 1, exactly when BG_LadderHolsterDown said so: the lock's terms
 * as pmove asks them, the burst's pending pull and the slot's mode
 * included. */
static void PictureAgrees(int dt) {
    const playerState_t save = ps;
    const pmove_t saveMove = move;
    qboolean down, hung, still;
    if (ps.weaponstate != WEAPON_DROPPING || ps.weaponTime > 1 || !Attached() ||
        !(move.cmd.buttons & BUTTON_ATTACK) || move.cmd.upmove > 0 ||
        BG_RequestedWeapon(&ps, move.cmd.weapon) != ps.weapon ||
        BG_RequestedSlot(&ps, move.cmd.weapon) != ps.stats[STAT_ACTIVE_SLOT]) {
        return;
    }
    down = BG_LadderHolsterDown(&ps);
    Tick(dt);
    still = Attached();
    hung = ps.weaponstate == WEAPON_DROPPING && ps.weaponTime == 1;
    ps = save; move = saveMove;
    if (still) { CHECK(down == hung); pictureAsks++; }
}
static void QuickTick(int dt) {
    int seq = ps.eventSequence;
    Tick(dt);
    for (; seq < ps.eventSequence; seq++) {
        int ev = ps.events[seq & (MAX_PS_EVENTS - 1)];
        if (ev == EV_FIRE_WEAPON) fired[ps.eventParms[seq & (MAX_PS_EVENTS - 1)]]++;
        if (ev == EV_GRENADE_SUICIDE) suicides++;
    }
    PictureAgrees(dt);
}
static void QuickReset(int lethal, int dt) {
    bg_class_t cl = *BG_Class(0);
    int t;
    Reset(-150, 0, 24.125f);  /* the floor, well away from the ladder */
    cl.slot[0] = WP_SHOTGUN; cl.slot[1] = WP_MACHINEGUN;
    cl.lethal = lethal; cl.lethalCount = BG_ClassEquipmentCount(lethal);
    CHECK(BG_ValidateClass(&cl));
    BG_ApplyClass(&ps, &cl);
    memset(fired, 0, sizeof(fired)); suicides = 0;
    for (t = 0; t < 200; t += dt) QuickTick(dt);
    CHECK(!Attached() && ps.groundEntityNum == ENTITYNUM_WORLD);
    CHECK(ps.weapon == WP_SHOTGUN && ps.weaponstate == WEAPON_READY && !ps.weaponAction);
}
static qboolean LadderHasHands(void) {
    return (ps.stats[STAT_LADDER] & LADDER_HOLSTER) || ps.weaponstate == WEAPON_LADDER;
}
static void GrabWithAction(int dt) {
    int latch = ps.weaponAction & (WA_TYPE_MASK | WA_FIRED), weapon = ps.weapon;
    VectorSet(ps.origin, 111, 0, 180); VectorClear(ps.velocity);
    ps.groundEntityNum = ENTITYNUM_NONE;
    QuickTick(dt);
    CHECK(Attached() && !LadderHasHands());
    CHECK((ps.weaponAction & WA_TYPE_MASK) == (latch & WA_TYPE_MASK) && ps.weapon == weapon);
}
/* hang on until the ladder takes the hands: never while the latch holds, nor
 * on the command it clears (the gun's quick raise's last, MW2's OFFHAND_END or
 * MELEE_END, whose change check, the ladder's branch included, refuses it:
 * 0x578BC9-0x578BF2), and on the command after that, from READY. press: an
 * offhand button pressed once in the gun's quick raise, which starts nothing
 * on a ladder. */
static void UntilLadderDrop(int dt, int press) {
    int t, cleared = 0;
    for (t = 0; t < 10000 && !LadderHasHands(); t += dt) {
        if (!(ps.weaponAction & WA_TYPE_MASK)) {
            /* the command before cleared the latch and took nothing */
            CHECK(!cleared && ps.weapon == WP_SHOTGUN && ps.weaponstate == WEAPON_READY);
            cleared = 1;
        }
        CHECK(Attached() && ((ps.weaponAction & WA_TYPE_MASK) || cleared));
        if (press && (ps.weaponAction & WA_FIRED) && !BG_IsActionWeapon(ps.weapon)) {
            /* the gun's quick raise: equipment pressed here would start the
             * next throw off a ladder; on one it starts nothing */
            int flashes = ps.ammo[WP_FLASH], latch = ps.weaponAction & (WA_TYPE_MASK | WA_FIRED);
            CHECK(flashes > 0);
            move.cmd.buttons = press; QuickTick(dt); move.cmd.buttons = 0;
            CHECK(ps.ammo[WP_FLASH] == flashes && ps.weapon == WP_SHOTGUN);
            CHECK(!(ps.weaponAction & WA_TYPE_MASK) || (ps.weaponAction & (WA_TYPE_MASK | WA_FIRED)) == latch);
            press = 0;
            continue;
        }
        QuickTick(dt);
    }
    CHECK(t < 10000 && !press && cleared && Attached() && !(ps.weaponAction & WA_TYPE_MASK));
    CHECK(ps.weapon == WP_SHOTGUN && ps.weaponstate == WEAPON_DROPPING &&
          (ps.stats[STAT_LADDER] & LADDER_HOLSTER) && ps.weaponTime == BG_LADDER_DROP_TIME);
    CHECK(BG_HolsterTime(&ps) == BG_LADDER_DROP_TIME);
    for (; ps.weaponstate != WEAPON_LADDER && t < 20000; t += dt) QuickTick(dt);
    CHECK(ps.weaponstate == WEAPON_LADDER && ps.weapon == WP_SHOTGUN && Attached());
}
static void TestOffhandGrab(int dt) {
    const int fuse = BG_OffhandFuseTime(WP_FRAG);
    int k, t, left;
    /* the frag: k 0 thrown on the ladder, 1 cooked out on it, 2 the ladder
     * left again before its release */
    for (k = 0; k < 3; k++) {
        QuickReset(WP_FRAG, dt);
        move.cmd.buttons = BUTTON_LETHAL;
        for (t = 0; t < 5000 && !(ps.weapon == WP_FRAG && ps.weaponstate == WEAPON_READY); t += dt) QuickTick(dt);
        CHECK(ps.grenadeTimeLeft == fuse && (ps.weaponAction & (WA_TYPE_MASK | WA_FIRED)) == WA_LETHAL);
        for (t = 0; t < 1000; t += dt) QuickTick(dt);
        left = ps.grenadeTimeLeft;
        CHECK(left < fuse && left > 0);
        GrabWithAction(dt);
        /* the fuse runs on through the grab */
        CHECK(ps.grenadeTimeLeft == left - dt && ps.weapon == WP_FRAG && ps.weaponstate == WEAPON_READY);
        for (t = 0; t < 400; t += dt) {
            left = ps.grenadeTimeLeft; QuickTick(dt);
            CHECK(Attached() && !LadderHasHands() && ps.grenadeTimeLeft == left - dt);
        }
        CHECK(!fired[WP_FRAG] && !suicides && ps.ammo[WP_FRAG] == 1);
        if (k == 2) {
            move.cmd.upmove = 127; QuickTick(dt); move.cmd.upmove = 0;
            CHECK(!Attached() && !LadderHasHands() && ps.weapon == WP_FRAG);
            move.cmd.buttons = 0; QuickTick(dt);
            CHECK(fired[WP_FRAG] == 1);
            for (t = 0; t < 10000 && (ps.weaponAction & WA_TYPE_MASK); t += dt) {
                QuickTick(dt); CHECK(!LadderHasHands());
            }
            CHECK(ps.weapon == WP_SHOTGUN && !LadderHasHands() && !(ps.weaponAction & WA_TYPE_MASK));
            continue;
        }
        if (k == 1) {
            /* held to the end of its fuse: MW2's grenade suicide, on the ladder */
            for (t = 0; t < fuse && ps.grenadeTimeLeft > 0; t += dt) QuickTick(dt);
            CHECK(suicides == 1 && ps.grenadeTimeLeft == -1 && !fired[WP_FRAG] && ps.ammo[WP_FRAG] == 0);
            move.cmd.buttons = 0;
        } else {
            move.cmd.buttons = 0; QuickTick(dt);
            CHECK(fired[WP_FRAG] == 1 && ps.ammo[WP_FRAG] == 0 && (ps.weaponAction & WA_FIRED));
            CHECK(Attached() && !LadderHasHands());
        }
        UntilLadderDrop(dt, k == 0 ? BUTTON_TACTICAL : 0);
        CHECK(fired[WP_FRAG] == (k == 0) && suicides == (k == 1));
    }
    /* the knife: out on its press, the grab, then its hit on the ladder */
    QuickReset(WP_FRAG, dt);
    move.cmd.buttons = BUTTON_MELEE; QuickTick(dt); move.cmd.buttons = 0;
    CHECK(ps.weapon == WP_KNIFE && !fired[WP_KNIFE]);
    GrabWithAction(dt);
    for (t = 0; t < BG_MELEE_DELAY && !fired[WP_KNIFE]; t += dt) {
        CHECK(!LadderHasHands()); QuickTick(dt);
    }
    CHECK(fired[WP_KNIFE] == 1 && Attached() && !LadderHasHands());
    /* a frag pressed after the hit would cut the knife off a ladder; on one
     * it starts nothing */
    move.cmd.buttons = BUTTON_LETHAL; QuickTick(dt); move.cmd.buttons = 0;
    CHECK(ps.weapon == WP_KNIFE && (ps.weaponAction & (WA_TYPE_MASK | WA_FIRED)) == (WA_MELEE | WA_FIRED));
    CHECK(ps.ammo[WP_FRAG] == BG_ClassEquipmentCount(WP_FRAG) && !LadderHasHands());
    UntilLadderDrop(dt, BUTTON_TACTICAL);
    CHECK(fired[WP_KNIFE] == 1 && !fired[WP_SHOTGUN]);
    /* the Semtex: k 0 thrown on the ladder, 1 cancelled there with Y */
    for (k = 0; k < 2; k++) {
        QuickReset(WP_SEMTEX, dt);
        move.cmd.buttons = BUTTON_LETHAL;
        for (t = 0; t < 5000 && !(ps.weapon == WP_SEMTEX && ps.weaponstate == WEAPON_READY); t += dt) QuickTick(dt);
        CHECK(ps.weapon == WP_SEMTEX && ps.weaponstate == WEAPON_READY && !fired[WP_SEMTEX]);
        GrabWithAction(dt);
        for (t = 0; t < 300; t += dt) { QuickTick(dt); CHECK(Attached() && !LadderHasHands()); }
        if (k) {
            move.cmd.buttons |= BUTTON_WEAPON_SWAP; QuickTick(dt);
            CHECK(ps.weapon == WP_SHOTGUN && ps.weaponstate == WEAPON_RAISING &&
                  ps.weaponTime == BG_WeaponQuickRaiseTime(WP_SHOTGUN));
            move.cmd.buttons = 0;
        } else {
            move.cmd.buttons = 0; QuickTick(dt);
            CHECK(fired[WP_SEMTEX] == 1);
        }
        CHECK(Attached() && !LadderHasHands() && ps.grenadeTimeLeft >= 0);
        UntilLadderDrop(dt, 0);
        CHECK(fired[WP_SEMTEX] == !k && ps.ammo[WP_SEMTEX] == BG_ClassEquipmentCount(WP_SEMTEX) - !k);
    }
}
/* MW2's Jump_Start ends any running timer (pm_time = 0): a hop right after a
 * landing fast enough to start Q3's landing timer has no timer left, so a
 * ceiling clips it at once instead of holding it pressed under it. */
static void TestJumpEndsTimers(void) {
    const int frames[] = { 8, 16 };
    const float ceiling = -MINS_Z + DEFAULT_HEIGHT + 12;
    int i, t, pressed;
    for (i = 0; i < ARRAY_LEN(frames); i++) {
        numStairBoxes = 0;
        AddStairBox(-1000, -1000, -1000, 1000, 1000, 0);
        StairReset(0, 0, 24.125f + BG_JUMP_HEIGHT);
        for (t = 0; t < 200 && ps.groundEntityNum == ENTITYNUM_NONE; t++) Tick(frames[i]);
        CHECK(ps.groundEntityNum != ENTITYNUM_NONE && (ps.pm_flags & PMF_TIME_LAND) && ps.pm_time > 0 && ps.jumpWait == 0);
        AddStairBox(-1000, -1000, ceiling, 1000, 1000, 1000);
        move.cmd.upmove = 127; Tick(frames[i]); move.cmd.upmove = 0;
        CHECK(ps.groundEntityNum == ENTITYNUM_NONE && ps.jumpLand == -1);
        CHECK(!(ps.pm_flags & PMF_ALL_TIMES) && ps.pm_time == 0);
        for (t = pressed = 0; t < 2000 / frames[i] && ps.groundEntityNum == ENTITYNUM_NONE; t++) {
            Tick(frames[i]);
            pressed += ps.origin[2] + DEFAULT_HEIGHT > ceiling - 0.5f && ps.velocity[2] > 0;
        }
        CHECK(pressed == 0 && ps.groundEntityNum != ENTITYNUM_NONE);
    }
}
/* MW2's Jump_Check: no jump from a stance that cannot stand (crouched under a
 * ceiling too low to stand under). The press is spent: walking out from
 * under it still holding jump never jumps; a fresh press does. */
static void TestCrouchedJump(void) {
    int t;
    numStairBoxes = 0;
    AddStairBox(-1000, -1000, -1000, 1000, 1000, 0);
    AddStairBox(-1000, -1000, -MINS_Z + CROUCH_HEIGHT + 8, 100, 1000, 1000);
    StairReset(0, 0, 24.125f); move.cmd.buttons = BUTTON_CROUCH;	/* MW2's crouch bit */
    for (t = 0; t < 60; t++) Tick(8);
    CHECK((ps.pm_flags & PMF_DUCKED) && ps.groundEntityNum != ENTITYNUM_NONE);
    move.cmd.buttons = 0; move.cmd.upmove = 127; Tick(8);	/* stand, under it, and jump */
    CHECK((ps.pm_flags & PMF_DUCKED) && (ps.pm_flags & PMF_JUMP_HELD));
    CHECK(ps.groundEntityNum != ENTITYNUM_NONE && ps.jumpLand != -1 && ps.velocity[2] <= 0);
    move.cmd.forwardmove = 127;
    for (t = 0; t < 600 && ps.origin[0] < 100 + PLAYER_WIDTH + 32; t++) { Tick(8); CHECK(ps.groundEntityNum != ENTITYNUM_NONE); }
    CHECK(!(ps.pm_flags & PMF_DUCKED) && ps.origin[0] >= 100 + PLAYER_WIDTH + 32);
    move.cmd.upmove = 0; Tick(8); move.cmd.upmove = 127; Tick(8); move.cmd.upmove = move.cmd.forwardmove = 0;
    CHECK(ps.groundEntityNum == ENTITYNUM_NONE && ps.jumpLand == -1 && ps.velocity[2] > 0);
}
static void WalkY(float yaw) { move.cmd.angles[YAW] = ANGLE2SHORT(yaw); move.cmd.forwardmove = 127; }
/* MW2's step rules (PM_StepSlideMove 0x4b1810) one at a time, each against
 * the mutation it rules out. */
static void TestStepRules(void) {
    const int frames[] = { 8, 33, 66 };
    int t, i, r, n[3];
    /* A push-down that finds nothing undoes only the lift (0x4b1ba1), never
     * the whole stepped move: met fast, a thin lip on a cliff's edge is
     * cleared. */
    numStairBoxes = 0;
    AddStairBox(-1000, -1000, -1000, 1000, 0, 0);
    AddStairBox(-1000, 0, -1000, 1000, 4, 10);
    AddStairBox(-1000, 4, -1000, 1000, 1000, -500);
    StairReset(0, -15.875f, 24.125f); WalkY(90); move.cmd.forwardmove = 0;
    Tick(8); CHECK(ps.groundEntityNum != ENTITYNUM_NONE);
    move.cmd.forwardmove = 127; VectorSet(ps.velocity, 0, 2000, 0); Tick(50);
    CHECK(ps.origin[1] > 4 + PLAYER_WIDTH && fabs(ps.origin[2] - 24.125f) < 0.01f);
    /* Never onto a player: walking off a curb above one does not step down
     * onto it, and one low enough to step onto blocks instead. */
    numStairBoxes = 0;
    AddStairBox(-1000, -1000, -1000, 1000, 0, 0);
    AddPlayerBox(3, -1000, 0, -1000, 1000, 1000, -8);
    StairReset(0, -20, 24.125f); WalkY(90);
    for (t = 0; t < 100 && ps.origin[1] < PLAYER_WIDTH; t++) Tick(8);
    CHECK(ps.origin[1] >= PLAYER_WIDTH && ps.groundEntityNum != 3 && ps.origin[2] > 24);
    numStairBoxes = 0;
    AddStairBox(-1000, -1000, -1000, 1000, 1000, 0);
    AddPlayerBox(3, -1000, 0, -1000, 1000, 30, 10);
    StairReset(0, -20, 24.125f); WalkY(90);
    for (t = 0; t < 30; t++) Tick(8);
    CHECK(ps.origin[1] < -PLAYER_WIDTH + 1 && ps.origin[2] < 25);
    /* A ground step lands on ground as steep as STEP_LAND_NORMAL: off a curb
     * onto a 0.5 slope, and up onto a block whose top is one. */
    numStairBoxes = 0;
    AddStairBox(-1000, -1000, -1000, 1000, 0, 0);
    AddSlopeBox(-1000, 0, -1000, 1000, 1000, -2, 0.866f, 0.5f, -2);
    StairReset(0, -20, 24.125f); WalkY(90);
    for (t = 0; t < 100 && ps.origin[1] < PLAYER_WIDTH; t++) Tick(8);
    CHECK(ps.origin[1] >= PLAYER_WIDTH && ps.origin[2] < 24);
    numStairBoxes = 0;
    AddStairBox(-1000, -1000, -1000, 1000, 1000, 0);
    AddSlopeBox(-1000, 0, -1000, 1000, 1000, 40, -0.866f, 0.5f, 10);
    StairReset(0, -20, 24.125f); WalkY(90);
    for (t = 0; t < 20; t++) Tick(8);
    CHECK(ps.origin[1] > -PLAYER_WIDTH && ps.origin[2] > 34);
    /* A jump's step lands only on walkable ground: not onto that slope. */
    numStairBoxes = 0;
    AddStairBox(-1000, -1000, -1000, 1000, 0, 0);
    AddSlopeBox(-1000, 0, -1000, 1000, 1000, 140, -0.866f, 0.5f, 100);
    StairReset(0, -15.5f, 124 - 10); WalkY(90);
    ps.groundEntityNum = ENTITYNUM_NONE; VectorSet(ps.velocity, 0, 200, 0);
    ps.jumpLand = -1; ps.jumpOriginZ = ps.origin[2] - 4;
    Tick(8);
    CHECK(ps.origin[1] < -PLAYER_WIDTH && ps.origin[2] < 115);
    /* Step events measure what the step added to the unstepped slide
     * (0x4b1d4a), so a ramp is never a stair, at any frame rate. */
    for (i = 0; i < ARRAY_LEN(frames); i++) {
        numStairBoxes = 0;
        AddSlopeBox(-1000, -1000, -2000, 1000, 1000, 2000, -0.75f, 1, 0);
        StairReset(0, 0, 24.125f + 11.25f + 0.5f); WalkY(90); move.cmd.forwardmove = 0;
        for (t = 0; t < 10 && ps.groundEntityNum == ENTITYNUM_NONE; t++) Tick(8);
        CHECK(ps.groundEntityNum != ENTITYNUM_NONE);
        move.cmd.forwardmove = 127; n[0] = n[1] = n[2] = 0;
        /* ...and costs no speed: only a walked step does (|dz| over 0.5). */
        for (t = 0; t < 1000 / frames[i]; t++) {
            StepTick(frames[i], n);
            if (t * frames[i] >= 500) CHECK(fabs(VectorLength(ps.velocity) - ps.speed) < 1);
        }
        move.cmd.angles[YAW] = ANGLE2SHORT(-90);
        for (t = 0; t < 1000 / frames[i]; t++) {
            StepTick(frames[i], n);
            if (t * frames[i] >= 500) CHECK(fabs(VectorLength(ps.velocity) - ps.speed) < 1);
        }
        CHECK(ps.groundEntityNum != ENTITYNUM_NONE && ps.origin[1] < 100 && !n[0] && !n[1] && !n[2]);
    }
    /* Walking down a 4- or 8-unit stair smooths the eye down each riser with
     * its own event, EV_STEP_DOWN_4 or EV_STEP_DOWN_8. */
    for (r = 4; r <= 8; r += 4) {
        numStairBoxes = 0;
        AddStairBox(-1000, -1000, -1000, 1000, 0, 0);
        for (t = 1; t <= 6; t++) AddStairBox(-1000, 16 * (t - 1), -1000, 1000, 16 * t, -r * t);
        AddStairBox(-1000, 96, -1000, 1000, 2000, -r * 6);
        StairReset(0, -60, 24.125f); WalkY(90);
        n[0] = n[1] = n[2] = 0;
        for (t = 0; t < 300 && ps.origin[1] < 130; t++) StepTick(8, n);
        CHECK(!n[0] && n[r == 4 ? 1 : 2] == 6 && n[r == 4 ? 2 : 1] == 0 && ps.groundEntityNum != ENTITYNUM_NONE);
    }
    move.cmd.forwardmove = 0;
}
/* MW2's ladder with the trigger held, through the real Pmove on the shipped
 * ladder BSP. Its ladder drop is an ordinary weapon change to weapon 0 with the
 * gun still in hand and still named by the command (CheckForChangeWeapon's
 * ladder branch, 0x578C72-0x578C78 into 0x578C54-0x578C67), so:
 *  - it waits out a shot like any change (the gate, 0x578C0A-0x578C41) and
 *    comes before the rechamber check (0x44C4D7): grabbed in the shot it
 *    begins on the shot's last command and the action stays owed;
 *  - the held trigger's lock takes its crossing (WeaponTimeAdjust
 *    0x578A94-0x578AE6: the pull spent, the command naming the gun, a round
 *    in it) and keeps it a drop with weaponTime 1 (0x578B25-0x578B28), every
 *    command, for as long as the trigger is held; it ends only at 0
 *    (ProcessHand 0x579474, FinishWeaponChange 0x576370: weapon 0, here
 *    WEAPON_LADDER), so only once the trigger is let go;
 *  - the command the ladder is left with the drop unfinished it is an ordinary
 *    drop of the gun the command names, which MW2's double-tap cancel makes
 *    READY with no time (0x578D00-0x578D41, PM_Weapon_Idle 0x5777C7-0x5777D8):
 *    no raise of any length. The rest of that command is the READY gun's: an
 *    owed pump or bolt starts (CheckForRechamber from READY, 0x575B77), or
 *    the held trigger fires (ShouldBeFiring, a level test, 0x576CC0).
 * Every command number below is worked out from the game's own tables. */
typedef struct { int gun, dt, open, close, len, F, B, E, H; } held_t;
static int Commands(int ms, int dt) { return (ms + dt - 1) / dt; }
static held_t Held(int gun, int dt) {
    held_t h;
    h.gun = gun; h.dt = dt;
    h.open = PM_ShotLength(gun);                    /* MW2's fireTime: the shot ends at the open note */
    h.close = Note(gun, ASEQ_FIRE, WNOTE_BOLT_CLOSED);
    h.len = BG_WeaponFireLength(gun);
    CHECK(h.open > 0 && h.close > h.open && h.len > h.close);
    h.F = Commands(h.open, dt);                     /* the shot's last command; held, the action starts on it */
    h.B = h.F + Commands(h.close - h.open, dt);     /* the bolt's command */
    h.E = h.F + Commands(h.len - h.open, dt);       /* the action's last command: READY under the lock */
    h.H = Commands(BG_LADDER_DROP_TIME, dt);        /* the holster's crossing, counted from its first command */
    return h;
}
static qboolean Owed(int gun) { return (ps.stats[STAT_UNCHAMBERED] & (1 << gun)) != 0; }
static qboolean Holstering(void) { return (ps.stats[STAT_LADDER] & LADDER_HOLSTER) != 0; }
/* The gun in the first slot, in hand and ready, on the floor away from the
 * ladder (the Masterkey as the M16's other mode), a frag and a flash with it. */
static void HeldReset(int gun, int dt) {
    bg_class_t cl = *BG_Class(0);
    int t;
    Reset(-150, 0, 24.125f);
    cl.slot[0] = BG_BaseWeapon(gun);
    cl.slot[1] = cl.slot[0] == WP_MACHINEGUN ? WP_SHOTGUN : WP_MACHINEGUN;
    cl.lethal = WP_FRAG; cl.lethalCount = BG_ClassEquipmentCount(WP_FRAG);
    CHECK(BG_ValidateClass(&cl));
    BG_ApplyClass(&ps, &cl);
    memset(fired, 0, sizeof(fired)); suicides = 0;
    move.cmd.weapon = gun;
    for (t = 0; t < 5000 && !(t >= 200 && ps.weapon == gun && ps.weaponstate == WEAPON_READY); t += dt) QuickTick(dt);
    CHECK(!Attached() && ps.groundEntityNum == ENTITYNUM_WORLD && !ps.weaponAction);
    CHECK(ps.weapon == gun && ps.weaponstate == WEAPON_READY && ps.weaponTime == 0 && !ps.weaponShotCount);
    CHECK(ps.ammo[gun] > 2 && !Owed(gun));
}
/* The shot on command 0, the trigger held from it. Returns the time a shot is
 * stamped with. */
static int HeldShot(const held_t *h) {
    HeldReset(h->gun, h->dt);
    move.cmd.buttons = BUTTON_ATTACK; QuickTick(h->dt);
    CHECK(fired[h->gun] == 1 && ps.weaponShotCount == 1 && ps.weaponstate == WEAPON_FIRING);
    CHECK(ps.weaponAnimTime == 0 && Owed(h->gun) && ps.weaponTime > 0);
    return ps.weaponTime;
}
static void HeldTo(const held_t *h, int *n, int target) { while (*n < target) { QuickTick(h->dt); ++*n; } }
/* Into contact: the next command's PM_Weapon is the first to find the ladder. */
static void ToLadder(void) {
    VectorSet(ps.origin, 111, 0, 180); VectorClear(ps.velocity);
    ps.groundEntityNum = ENTITYNUM_NONE;
}
static void HeldGrab(const held_t *h, int *n) { ToLadder(); QuickTick(h->dt); ++*n; CHECK(Attached()); }
/* A fresh press of jump: the push off the ladder, on this command. */
static void HeldJump(const held_t *h, int *n) {
    move.cmd.upmove = 127; QuickTick(h->dt); move.cmd.upmove = 0; ++*n;
    CHECK(!Attached() && !Holstering() && ps.velocity[0] < 0 && ps.velocity[2] > 0 && ps.jumpLand == -1);
}
/* Hung: the gun in hand, still a drop, weaponTime 1, and down on screen. */
static void CheckHung(const held_t *h, qboolean owed, int shots) {
    CHECK(Attached() && ps.weapon == h->gun && ps.weaponstate == WEAPON_DROPPING && Holstering());
    CHECK(ps.weaponTime == 1 && BG_LadderHolsterDown(&ps) && BG_HolsterTime(&ps) == BG_LADDER_DROP_TIME);
    CHECK(fired[h->gun] == shots && ps.weaponShotCount == 1 && Owed(h->gun) == owed);
    CHECK((move.cmd.buttons & BUTTON_ATTACK) && !(ps.weaponAction & WA_TYPE_MASK));
}
/* The holster began on this command; hold the trigger through it and for ms
 * more. It goes down over its own time and never ends. */
static void HeldHang(const held_t *h, int *n, qboolean owed, int ms) {
    int k, t;
    CHECK(Attached() && ps.weapon == h->gun && ps.weaponstate == WEAPON_DROPPING && Holstering());
    CHECK(ps.weaponTime == BG_LADDER_DROP_TIME && BG_HolsterTime(&ps) == BG_LADDER_DROP_TIME);
    CHECK(Owed(h->gun) == owed && ps.weaponShotCount == 1 && fired[h->gun] == 1);
    for (k = 1; k < h->H; k++) {
        HeldTo(h, n, *n + 1);
        CHECK(Attached() && ps.weaponstate == WEAPON_DROPPING && Holstering() && ps.weapon == h->gun);
        CHECK(ps.weaponTime == BG_LADDER_DROP_TIME - k * h->dt && ps.weaponTime > 0);
    }
    HeldTo(h, n, *n + 1); CheckHung(h, owed, 1);      /* the crossing: MW2's lock, not weapon 0 */
    for (t = 0; t < ms; t += h->dt) { HeldTo(h, n, *n + 1); CheckHung(h, owed, 1); }
}
/* The owed action, started on command j0 from READY (MW2's rechamber: the
 * whole action from its open note), the trigger still down: the bolt and the
 * end on their commands, then READY under the lock, and no shot. */
static void HeldAction(const held_t *h, int *n, int shots) {
    int j0 = *n, bolt = j0 + Commands(h->close - h->open, h->dt), end = j0 + Commands(h->len - h->open, h->dt);
    CHECK(ps.weapon == h->gun && ps.weaponstate == WEAPON_BOLTING && ps.weaponAnimSeq == ASEQ_FIRE);
    CHECK(ps.weaponAnimTime == h->open && ps.weaponTime == h->len - h->open && Owed(h->gun));
    CHECK(fired[h->gun] == shots && !Holstering() && !Attached());
    while (*n < end) {
        HeldTo(h, n, *n + 1);
        CHECK(Owed(h->gun) == (*n < bolt) && fired[h->gun] == shots);
        CHECK(ps.weaponstate == (*n < end ? WEAPON_BOLTING : WEAPON_READY));
    }
    CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 1);
    HeldTo(h, n, *n + Commands(300, h->dt));
    CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 1 && fired[h->gun] == shots);
}
/* The gun's draw from the empty hands of WEAPON_LADDER, begun on this
 * command: its length, read from the game. */
static int HeldRaise(const held_t *h) {
    int raise = ps.weaponTime;
    CHECK(ps.weapon == h->gun && ps.weaponstate == WEAPON_RAISING && raise == BG_WeaponDrawTime(&ps));
    CHECK(raise == BG_WeaponRaiseTime(h->gun) || raise == BG_WeaponFirstRaiseTime(h->gun));
    CHECK(raise > BG_LADDER_DROP_TIME && !Holstering() && !Attached());
    return raise;
}

/* The gun's quick raise after the knife, ended under the held trigger's
 * lock: on the command that raise's time runs out with the trigger down, the
 * gun's pull spent (the SPAS's shot), the command naming the gun and a round
 * in it, MW2's WeaponTimeAdjust makes MELEE_END READY with weaponTime 1
 * before every check (0x578B25 -> 0x578B2A-0x578B39). Its change check then
 * finds READY, with time and no delay, which it takes (0x578C0A-0x578C47), so
 * a ladder grabbed during that raise drops the gun on the raise's last command
 * (its ladder branch: PMF_LADDER, 0x578C72-0x578C78, the drop to weapon 0,
 * 0x578C54-0x578C67), not on the command after, as with the
 * trigger let go (MELEE_END refused, 0x578BC9-0x578BE4). A Y during the knife
 * keeps the knife's own end unlocked (the command names the machinegun,
 * 0x578ABC), and a Y back during the quick raise names the SPAS again. */
static void TestHeldTriggerGrab(int dt) {
    int held, t;
    for (held = 0; held < 2; held++) {
        QuickReset(WP_FRAG, dt);
        move.cmd.buttons = BUTTON_ATTACK; QuickTick(dt);
        CHECK(fired[WP_SHOTGUN] == 1 && ps.weaponShotCount == 1);
        move.cmd.buttons = BUTTON_ATTACK | BUTTON_MELEE; QuickTick(dt);
        CHECK(ps.weapon == WP_KNIFE);
        move.cmd.buttons = BUTTON_ATTACK; move.cmd.weapon = WP_MACHINEGUN;
        for (t = 0; t < 5000 && ps.weapon == WP_KNIFE; t += dt) QuickTick(dt);
        CHECK(ps.weapon == WP_SHOTGUN && ps.weaponstate == WEAPON_RAISING && (ps.weaponAction & WA_FIRED));
        CHECK(ps.weaponTime == BG_WeaponQuickRaiseTime(WP_SHOTGUN) && ps.weaponShotCount == 1);
        move.cmd.weapon = WP_SHOTGUN;
        if (!held) move.cmd.buttons = 0;
        GrabWithAction(dt);
        while (ps.weaponstate == WEAPON_RAISING && ps.weaponTime > dt) {
            QuickTick(dt);
            CHECK(Attached() && !LadderHasHands() && ps.weapon == WP_SHOTGUN);
        }
        CHECK(ps.weaponstate == WEAPON_RAISING && ps.weaponTime > 0);
        QuickTick(dt);  /* the quick raise's last command */
        if (held) {
            CHECK(ps.weaponstate == WEAPON_DROPPING && (ps.stats[STAT_LADDER] & LADDER_HOLSTER));
        } else {
            CHECK(ps.weaponstate == WEAPON_READY && !LadderHasHands());
            QuickTick(dt);
            CHECK(ps.weaponstate == WEAPON_DROPPING && (ps.stats[STAT_LADDER] & LADDER_HOLSTER));
        }
        CHECK(ps.weaponTime == BG_LADDER_DROP_TIME && fired[WP_SHOTGUN] == 1 && Attached());
    }
    /* The knife's own end under the lock: no Y, so the command names the
     * SPAS throughout and the knife pressed in its shot ends with the pull
     * spent. MW2's lock readies MELEE_FIRE before every check (0x578B2A-
     * 0x578B39), none of MeleeEnd's quick raise, and its change check takes
     * READY with time and no delay (0x578C0A-0x578C47), so a ladder grabbed
     * during the knife drops the gun on the knife's last command: READY, then
     * the drop, on that command. The drop comes before the rechamber check
     * (0x44C4D7), so the pump stays owed. */
    QuickReset(WP_FRAG, dt);
    move.cmd.buttons = BUTTON_ATTACK; QuickTick(dt);
    CHECK(fired[WP_SHOTGUN] == 1 && ps.weaponShotCount == 1 && ps.weaponstate == WEAPON_FIRING);
    move.cmd.buttons = BUTTON_ATTACK | BUTTON_MELEE; QuickTick(dt);
    CHECK(ps.weapon == WP_KNIFE && (ps.stats[STAT_UNCHAMBERED] & (1 << WP_SHOTGUN)));
    move.cmd.buttons = BUTTON_ATTACK;
    GrabWithAction(dt);
    for (t = 0; t < 5000 && ps.weapon == WP_KNIFE; t += dt) {
        CHECK(Attached() && !LadderHasHands());
        QuickTick(dt);
    }
    CHECK(ps.weapon == WP_SHOTGUN && ps.weaponstate == WEAPON_DROPPING && (ps.stats[STAT_LADDER] & LADDER_HOLSTER));
    CHECK(ps.weaponTime == BG_LADDER_DROP_TIME && !(ps.weaponAction & WA_TYPE_MASK) && fired[WP_KNIFE] == 1);
    CHECK((ps.stats[STAT_UNCHAMBERED] & (1 << WP_SHOTGUN)) && fired[WP_SHOTGUN] == 1 && Attached());
    /* That drop then hangs under the same lock, and the jump gives the gun
     * back to start the pump it still owes (TestHeldTriggerHolster). */
    {
        held_t h = Held(WP_SHOTGUN, dt);
        int n = 0;
        HeldHang(&h, &n, qtrue, 1000);
        HeldJump(&h, &n);
        HeldAction(&h, &n, 1);
    }
}
/* The grab after the action (nothing owed): the holster hangs for ms, and
 * then one of four ways off. */
enum { OFF_JUMP_HELD, OFF_LET_GO_ON_LADDER, OFF_LET_GO_ON_JUMP, OFF_JUMP_IN_HOLSTER };
static void HeldAfterAction(int gun, int dt, int ms, int off) {
    held_t h = Held(gun, dt);
    int n = 0, stamp = HeldShot(&h), raise, k;
    HeldTo(&h, &n, h.F);
    CHECK(ps.weaponstate == WEAPON_BOLTING && ps.weaponAnimTime == h.open && ps.weaponTime == h.len - h.open);
    HeldTo(&h, &n, h.B - 1); CHECK(Owed(gun));
    HeldTo(&h, &n, h.B); CHECK(!Owed(gun));
    HeldTo(&h, &n, h.E - 1); CHECK(ps.weaponstate == WEAPON_BOLTING);
    HeldTo(&h, &n, h.E); CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 1 && !Owed(gun));
    HeldTo(&h, &n, h.E + 2); CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 1 && fired[gun] == 1);
    HeldGrab(&h, &n);
    if (off == OFF_JUMP_IN_HOLSTER) {
        /* still going down: the same cancel, the shot on the jump's command */
        CHECK(h.H >= 2 && ps.weaponstate == WEAPON_DROPPING && Holstering() && ps.weaponTime == BG_LADDER_DROP_TIME);
        HeldJump(&h, &n);
        CHECK(fired[gun] == 2 && ps.weaponstate == WEAPON_FIRING && ps.weaponTime == stamp && ps.weaponShotCount == 2);
        return;
    }
    HeldHang(&h, &n, qfalse, ms);
    switch (off) {
    case OFF_JUMP_HELD:
        /* the shot is on the jump's own command: no raise, however long the hang */
        HeldJump(&h, &n);
        CHECK(fired[gun] == 2 && ps.weapon == gun && ps.weaponstate == WEAPON_FIRING);
        CHECK(ps.weaponTime == stamp && ps.weaponAnimTime == 0 && ps.weaponShotCount == 2 && Owed(gun));
        /* and that shot is the pull's last: its action, then the lock */
        HeldTo(&h, &n, n + h.F); HeldAction(&h, &n, 2);
        break;
    case OFF_LET_GO_ON_LADDER:
        /* the drop ends on the command the trigger is let go: empty hands */
        move.cmd.buttons = 0; HeldTo(&h, &n, n + 1);
        CHECK(Attached() && ps.weaponstate == WEAPON_LADDER && ps.weapon == gun && ps.weaponTime == 0);
        CHECK(!Holstering() && !BG_LadderHolsterDown(&ps) && ps.weaponShotCount == 0 && ps.weaponAnimTime == -1);
        /* a new pull does nothing there */
        move.cmd.buttons = BUTTON_ATTACK;
        for (k = 0; k < Commands(500, dt); k++) {
            HeldTo(&h, &n, n + 1);
            CHECK(Attached() && ps.weaponstate == WEAPON_LADDER && fired[gun] == 1 && ps.weaponShotCount == 0);
        }
        /* and the way back is the gun's whole raise; the pull was ended, so
         * nothing hangs it and the held trigger fires the command after */
        HeldJump(&h, &n); raise = HeldRaise(&h);
        for (k = 1; k < Commands(raise, dt); k++) {
            HeldTo(&h, &n, n + 1);
            CHECK(ps.weaponstate == WEAPON_RAISING && ps.weaponTime == raise - k * dt && fired[gun] == 1);
        }
        HeldTo(&h, &n, n + 1); CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 0 && fired[gun] == 1);
        HeldTo(&h, &n, n + 1); CHECK(ps.weaponstate == WEAPON_FIRING && fired[gun] == 2 && ps.weaponShotCount == 1);
        break;
    case OFF_LET_GO_ON_JUMP:
        /* let go on the jump's own command: the gun is READY on it, the pull over */
        move.cmd.buttons = 0; HeldJump(&h, &n);
        CHECK(ps.weapon == gun && ps.weaponstate == WEAPON_READY && ps.weaponTime == 0);
        CHECK(ps.weaponShotCount == 0 && fired[gun] == 1);
        move.cmd.buttons = BUTTON_ATTACK; HeldTo(&h, &n, n + 1);
        CHECK(fired[gun] == 2 && ps.weaponstate == WEAPON_FIRING && ps.weaponTime == stamp);
        break;
    }
}
/* The grab during the shot and during the action. where: 0 in the shot, 1 in
 * the action before the bolt, 2 on the bolt's own command, 3 the command after
 * the bolt, 4 the command before the bolt's. */
static void HeldGrabDuring(int gun, int dt, int where, int ms) {
    held_t h = Held(gun, dt);
    int n = 0, stamp = HeldShot(&h), raise, k;
    switch (where) {
    case 0:
        /* MW2's change check refuses a shot with time left (0x578C31): the
         * gun stays up and FIRING on the ladder until the shot's last command.
         * A shot of one command (the M300's, cheytac_mp's 50ms, at 66ms
         * commands) has no command inside it to grab on. */
        if (h.F < 2) return;
        HeldGrab(&h, &n);
        for (;;) {
            CHECK(Attached() && ps.weapon == gun && ps.weaponstate == WEAPON_FIRING && !Holstering());
            CHECK(fired[gun] == 1 && n < h.F);
            if (n == h.F - 1) break;
            HeldTo(&h, &n, n + 1);
        }
        /* ...and on it the drop takes the lock's READY before the action can
         * start (the change check comes first, 0x44C4D7): owed */
        HeldTo(&h, &n, h.F);
        CHECK(ps.weaponAnimTime == h.open);
        HeldHang(&h, &n, qtrue, ms);
        break;
    case 1:
    case 4:
        /* RECHAMBERING passes the gate (0x578C2C): the drop begins on the
         * grab's command and the bolt is never taken. The command before the
         * bolt's is no different: the empty hands of the bolt's own command
         * (below) are one command wide. */
        if (h.B - h.F < 2) return;      /* the bolt is the action's first command after it starts */
        HeldTo(&h, &n, where == 1 ? h.F : h.B - 2); CHECK(ps.weaponstate == WEAPON_BOLTING);
        HeldGrab(&h, &n); CHECK(where == 1 ? n < h.B : n == h.B - 1);
        HeldHang(&h, &n, qtrue, ms);
        break;
    case 2:
        /* On the bolt's own command the delayed action finishes the drop begun
         * on it (MW2's path A, 0x579474, 0x57928C): empty hands at once, the
         * action owed. This drop never had a crossing, so nothing hangs. */
        HeldTo(&h, &n, h.B - 1); CHECK(ps.weaponstate == WEAPON_BOLTING && Owed(gun));
        HeldGrab(&h, &n); CHECK(n == h.B);
        for (k = 0; k <= Commands(ms, dt); k++) {
            CHECK(Attached() && ps.weaponstate == WEAPON_LADDER && ps.weapon == gun && ps.weaponTime == 0);
            CHECK(Owed(gun) && !Holstering() && ps.weaponShotCount == 1 && fired[gun] == 1);
            if (k < Commands(ms, dt)) HeldTo(&h, &n, n + 1);
        }
        /* The one way a held trigger pays a raise, in MW2 as here: the gun
         * is drawn, and the draw's crossing is the lock's (0x578B25-0x578B28). */
        HeldJump(&h, &n); raise = HeldRaise(&h);
        for (k = 1; k < Commands(raise, dt); k++) {
            HeldTo(&h, &n, n + 1);
            CHECK(ps.weaponstate == WEAPON_RAISING && ps.weaponTime == raise - k * dt);
        }
        for (k = 0; k < Commands(300, dt); k++) {
            HeldTo(&h, &n, n + 1);
            CHECK(ps.weaponstate == WEAPON_RAISING && ps.weaponTime == 1 && fired[gun] == 1 && Owed(gun));
        }
        move.cmd.buttons = 0; HeldTo(&h, &n, n + 1);
        CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 0 && ps.weaponShotCount == 0);
        HeldTo(&h, &n, n + 1);
        CHECK(ps.weaponstate == WEAPON_BOLTING && ps.weaponAnimTime == h.open && ps.weaponTime == h.len - h.open);
        return;
    default:
        /* a command later the bolt is paid, and the rest of the action is given up */
        HeldTo(&h, &n, h.B); CHECK(!Owed(gun));
        HeldGrab(&h, &n);
        HeldHang(&h, &n, qfalse, ms);
        break;
    }
    HeldJump(&h, &n);
    if (where == 3) {
        CHECK(fired[gun] == 2 && ps.weaponstate == WEAPON_FIRING && ps.weaponTime == stamp && ps.weaponShotCount == 2);
        return;
    }
    /* owed: the pump or bolt starts on the jump's command, from READY, whole */
    HeldAction(&h, &n, 1);
    move.cmd.buttons = 0; HeldTo(&h, &n, n + 1);
    CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 0 && ps.weaponShotCount == 0);
    move.cmd.buttons = BUTTON_ATTACK; HeldTo(&h, &n, n + 1);
    CHECK(fired[gun] == 2 && ps.weaponstate == WEAPON_FIRING && ps.weaponTime == stamp);
}
/* Full auto is never locked (ShotLimitReached, 0x5769E9): grabbed while
 * firing, the drop begins on the running shot's crossing instead of the next
 * shot and ends on its time, the trigger still down. Left after it, the gun is
 * raised and fires the command after the raise; left inside it, the same
 * cancel, and the held trigger fires on that command. */
static void TestFullAutoLadder(int dt) {
    const int gun = WP_MACHINEGUN;
    held_t h;
    int n, stamp, shot, raise, k, inside;
    CHECK(BG_WeaponFireType(gun) == BG_FIRE_FULLAUTO);
    h.gun = gun; h.dt = dt; h.H = Commands(BG_LADDER_DROP_TIME, dt);
    for (inside = 0; inside < 2; inside++) {
        HeldReset(gun, dt); n = 0;
        move.cmd.buttons = BUTTON_ATTACK; QuickTick(dt);
        CHECK(fired[gun] == 1 && ps.weaponstate == WEAPON_FIRING && ps.weaponShotCount == 0);
        stamp = ps.weaponTime; shot = Commands(stamp, dt);
        CHECK(stamp > 0 && shot >= 2);
        HeldGrab(&h, &n);
        for (;;) {
            CHECK(Attached() && ps.weaponstate == WEAPON_FIRING && !Holstering() && fired[gun] == 1);
            CHECK(ps.weaponTime == stamp - n * dt && n < shot);
            if (n == shot - 1) break;
            HeldTo(&h, &n, n + 1);
        }
        HeldTo(&h, &n, shot);
        CHECK(Attached() && ps.weapon == gun && ps.weaponstate == WEAPON_DROPPING && Holstering());
        CHECK(ps.weaponTime == BG_LADDER_DROP_TIME && fired[gun] == 1);
        if (inside) {
            CHECK(h.H >= 2);
            HeldJump(&h, &n);
            CHECK(fired[gun] == 2 && ps.weaponstate == WEAPON_FIRING && ps.weaponTime == stamp);
            continue;
        }
        for (k = 1; k < h.H; k++) {
            HeldTo(&h, &n, n + 1);
            CHECK(ps.weaponstate == WEAPON_DROPPING && Holstering() && ps.weaponTime == BG_LADDER_DROP_TIME - k * dt);
        }
        HeldTo(&h, &n, n + 1);
        CHECK(Attached() && ps.weaponstate == WEAPON_LADDER && ps.weapon == gun && ps.weaponTime == 0 && !Holstering());
        CHECK(!BG_LadderHolsterDown(&ps));
        for (k = 0; k < Commands(1000, dt); k++) {
            HeldTo(&h, &n, n + 1);
            CHECK(Attached() && ps.weaponstate == WEAPON_LADDER && fired[gun] == 1);
        }
        HeldJump(&h, &n); raise = HeldRaise(&h);
        HeldTo(&h, &n, n + Commands(raise, dt) - 1); CHECK(ps.weaponstate == WEAPON_RAISING && fired[gun] == 1);
        HeldTo(&h, &n, n + 1); CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 0 && fired[gun] == 1);
        HeldTo(&h, &n, n + 1); CHECK(ps.weaponstate == WEAPON_FIRING && fired[gun] == 2 && ps.weaponTime == stamp);
    }
}
/* The trigger up. A ladder left inside the holster gives the gun back on that
 * command whatever the trigger (MW2's cancel reads no button): READY, and an
 * owed action starts on it. One touched and jumped off on a single command is
 * never found by the weapon code at all (MW2's jump clears PMF_LADDER before
 * PM_Weapon, Jump_PushOffLadder 0x56DB85): nothing is put down, and a trigger
 * down on that command fires. */
static void TestLadderLeftInHolster(int dt) {
    held_t h = Held(WP_SHOTGUN, dt);
    int n, pressed;
    /* nothing owed */
    HeldReset(h.gun, dt); n = 0;
    HeldGrab(&h, &n);
    CHECK(h.H >= 2 && ps.weaponstate == WEAPON_DROPPING && Holstering() && ps.weaponTime == BG_LADDER_DROP_TIME);
    HeldJump(&h, &n);
    CHECK(ps.weapon == h.gun && ps.weaponstate == WEAPON_READY && ps.weaponTime == 0 && ps.weaponAnimTime == -1);
    move.cmd.buttons = BUTTON_ATTACK; HeldTo(&h, &n, n + 1);
    CHECK(fired[h.gun] == 1 && ps.weaponstate == WEAPON_FIRING);
    /* a tapped shot, the ladder grabbed in it: the drop begins on the shot's
     * last command, its trigger up (the pull ends there), and the pump is owed */
    n = 0; HeldShot(&h);
    move.cmd.buttons = 0;
    HeldGrab(&h, &n);
    HeldTo(&h, &n, h.F - 1); CHECK(ps.weaponstate == WEAPON_FIRING && !Holstering() && Attached());
    HeldTo(&h, &n, h.F);
    CHECK(ps.weaponstate == WEAPON_DROPPING && Holstering() && ps.weaponTime == BG_LADDER_DROP_TIME);
    CHECK(Owed(h.gun) && ps.weaponShotCount == 0);
    HeldJump(&h, &n);
    CHECK(ps.weaponstate == WEAPON_BOLTING && ps.weaponAnimTime == h.open && ps.weaponTime == h.len - h.open);
    /* and with the trigger up the holster simply runs out on the ladder */
    HeldReset(h.gun, dt); n = 0;
    HeldGrab(&h, &n);
    HeldTo(&h, &n, n + h.H - 1); CHECK(ps.weaponstate == WEAPON_DROPPING && Holstering());
    HeldTo(&h, &n, n + 1); CHECK(ps.weaponstate == WEAPON_LADDER && ps.weaponTime == 0 && !Holstering());
    /* the grab and the jump on one command */
    for (pressed = 0; pressed < 2; pressed++) {
        HeldReset(h.gun, dt); n = 0;
        ToLadder();
        move.cmd.buttons = pressed ? BUTTON_ATTACK : 0;
        move.cmd.upmove = 127; QuickTick(dt); move.cmd.upmove = 0;
        CHECK(!Attached() && ps.velocity[0] < 0 && ps.velocity[2] > 0 && ps.jumpLand == -1);
        CHECK(!Holstering() && ps.weapon == h.gun && fired[h.gun] == pressed);
        CHECK(ps.weaponstate == (pressed ? WEAPON_FIRING : WEAPON_READY));
    }
}
/* Every way off is the same cancel (MW2's PM_CheckLadderMove clears PMF_LADDER
 * before PM_Weapon for the top, the bottom and a turn away, as the jump does):
 * climbed off the top with the trigger still held from the shot, the gun fires
 * on the command the ladder lets go of, with no raise. */
static void TestHeldTopExit(int dt) {
    held_t h = Held(WP_SHOTGUN, dt);
    int n = 0, stamp = HeldShot(&h), t;
    HeldTo(&h, &n, h.E + 2);
    VectorSet(ps.origin, 111, 0, 300); VectorClear(ps.velocity);
    ps.groundEntityNum = ENTITYNUM_NONE;
    HeldTo(&h, &n, n + 1); CHECK(Attached());
    HeldHang(&h, &n, qfalse, 500);
    move.cmd.forwardmove = 127;
    for (t = 0; t < 1000 && Attached(); t += dt) {
        CheckHung(&h, qfalse, 1);
        HeldTo(&h, &n, n + 1);
    }
    move.cmd.forwardmove = 0;
    CHECK(t > 0 && t < 1000 && !Attached() && !Holstering() && ps.origin[2] > 300 && ps.jumpLand != -1);
    CHECK(fired[h.gun] == 2 && ps.weapon == h.gun && ps.weaponstate == WEAPON_FIRING);
    CHECK(ps.weaponTime == stamp && ps.weaponShotCount == 2);
}
/* What else the leaving command asks for, the holster hung (MW2's order:
 * the offhand check, the change check with its cancel, the reload check, the
 * knife check, 0x44C4D1-0x44C4FC). */
static void TestLadderLeavingCommand(int dt) {
    held_t h = Held(WP_SHOTGUN, dt);
    const int other = WP_MACHINEGUN;
    int n, k, raise, left;
    for (k = 0; k < 5; k++) {
        n = 0; HeldShot(&h);
        HeldTo(&h, &n, h.E + 1);
        HeldGrab(&h, &n);
        HeldHang(&h, &n, qfalse, 400);
        switch (k) {
        case 0:
            /* the knife: the cancel has readied the gun first, so it comes out */
            move.cmd.buttons |= BUTTON_MELEE; HeldJump(&h, &n);
            CHECK(ps.weapon == WP_KNIFE && (ps.weaponAction & WA_TYPE_MASK) == WA_MELEE && fired[h.gun] == 1);
            break;
        case 1:
            /* equipment: its check comes first and takes the drop as it is
             * (OffHandInit keeps a running drop's time, the hung 1), so
             * nothing is cancelled and the frag is in hand on the next command */
            move.cmd.buttons |= BUTTON_LETHAL; HeldJump(&h, &n);
            CHECK(ps.weapon == h.gun && ps.weaponstate == WEAPON_DROPPING && ps.weaponTime == 1);
            CHECK((ps.weaponAction & (WA_TYPE_MASK | WA_FIRED)) == WA_LETHAL && fired[h.gun] == 1);
            HeldTo(&h, &n, n + 1);
            CHECK(ps.weapon == WP_FRAG && ps.weaponstate == WEAPON_RAISING && fired[h.gun] == 1);
            break;
        case 2:
            /* a reload: taken from the cancel's READY, and it ends the pull */
            CHECK(ps.ammo[h.gun] < BG_WeaponMagSize(h.gun) && ps.ammoReserve[h.gun] > 0);
            move.cmd.buttons |= BUTTON_RELOAD; HeldJump(&h, &n);
            CHECK(ps.weapon == h.gun && ps.weaponstate == WEAPON_RELOADING && ps.weaponShotCount == 0 && fired[h.gun] == 1);
            break;
        case 3:
            /* Y on the ladder (Peace sends it there; MW2's client does not,
             * 0x59D590): the command names another gun, so the lock lets go
             * (0x578AC4) and the drop ends on that command, the pull still
             * spent; leaving raises the gun named */
            move.cmd.weapon = other; HeldTo(&h, &n, n + 1);
            CHECK(Attached() && ps.weaponstate == WEAPON_LADDER && ps.weapon == h.gun && ps.weaponTime == 0);
            CHECK(ps.weaponShotCount == 1 && !Holstering());
            HeldJump(&h, &n);
            CHECK(ps.weapon == other && ps.weaponstate == WEAPON_RAISING && ps.weaponTime == BG_WeaponDrawTime(&ps));
            break;
        default:
            /* Y on the jump's own command: no cancel, the drop is over (the
             * lock let go) and the other gun is raised on that command */
            move.cmd.weapon = other; HeldJump(&h, &n);
            CHECK(ps.weapon == other && ps.weaponstate == WEAPON_RAISING && ps.weaponTime == BG_WeaponDrawTime(&ps));
            CHECK(fired[h.gun] == 1);
            break;
        }
    }
    /* Y inside the running holster, then the jump: the drop is no longer the
     * ladder's and is not cancelled (the command names another gun); it runs
     * out the time it had and the other gun is raised with its own draw. The
     * Masterkey, whose last draw was the alt switch's, is the same: the drop
     * it leaves is no mode change (no 0ms alt drop, no alt raise). */
    for (k = 0; k < 2; k++) {
        h.gun = k ? WP_MASTERKEY : WP_SHOTGUN;
        HeldReset(h.gun, dt); n = 0;
        if (k) CHECK(ps.weaponDraw == WDRAW_ALT);
        HeldGrab(&h, &n);
        CHECK(h.H >= 2 && ps.weaponstate == WEAPON_DROPPING && Holstering() && ps.weaponTime == BG_LADDER_DROP_TIME);
        move.cmd.weapon = other; HeldJump(&h, &n);
        left = BG_LADDER_DROP_TIME - dt;
        CHECK(ps.weapon == h.gun && ps.weaponstate == WEAPON_DROPPING && ps.weaponTime == left && left > 0);
        CHECK(ps.weaponDraw != WDRAW_ALT && BG_HolsterTime(&ps) == BG_WeaponDropTime(h.gun));
        HeldTo(&h, &n, n + Commands(left, dt) - 1); CHECK(ps.weapon == h.gun && ps.weaponstate == WEAPON_DROPPING);
        HeldTo(&h, &n, n + 1);
        raise = ps.weaponTime;
        CHECK(ps.weapon == other && ps.weaponstate == WEAPON_RAISING && ps.weaponDraw != WDRAW_ALT);
        CHECK(raise == BG_WeaponDrawTime(&ps) && (raise == BG_WeaponRaiseTime(other) || raise == BG_WeaponFirstRaiseTime(other)));
    }
}
/* The hang and the cancel are playerstate alone (the drop, the ladder's mark,
 * weaponTime 1, the shot count): replayed from a snapshot taken in the hang,
 * a client predicts what the server ran. */
static void TestHeldPredictionReplay(int dt) {
    held_t h = Held(WP_SHOTGUN, dt);
    playerState_t start, expected;
    int n = 0, i, j, jump = Commands(700, dt);
    HeldShot(&h);
    HeldTo(&h, &n, h.E + 1);
    HeldGrab(&h, &n);
    HeldHang(&h, &n, qfalse, 300);
    start = ps;
    for (j = 0; j < 2; j++) {
        ps = start;
        /* Simulate signed-short stat snapshot serialization. */
        for (i = 0; i < MAX_STATS; i++) ps.stats[i] = (short)ps.stats[i];
        memset(fired, 0, sizeof(fired));
        for (i = 0; i < jump + Commands(400, dt); i++) {
            move.cmd.upmove = i == jump ? 127 : 0;
            QuickTick(dt);
            if (i < jump) CHECK(ps.weaponstate == WEAPON_DROPPING && ps.weaponTime == 1 && !fired[h.gun]);
            if (i == jump) CHECK(fired[h.gun] == 1 && ps.weaponstate == WEAPON_FIRING && !Attached());
        }
        move.cmd.upmove = 0;
        if (!j) expected = ps;
        else CHECK(memcmp(&expected, &ps, sizeof(ps)) == 0);
    }
}
/* MW2's burst gun on the ladder: the M16 rifle (m16_shotgun_mp, a 3-Round
 * Burst). Nothing here is the rifle's own or the ladder's own; it is the rules
 * above meeting the burst's, read from MW2's code and watched by nobody in a
 * running MW2:
 *  - while a burst is pending MW2 runs no change check, the ladder's branch
 *    included (PM_Weapon, 0x44C444-0x44C4B3; BurstFirePending 0x576A70), so a
 *    ladder grabbed inside a burst takes nothing from it: its other shots
 *    leave by themselves, a shot's time apart, whatever the trigger does;
 *  - the last shot's crossing is the burst's cooldown, READY with time on it
 *    (WeaponTimeAdjust 0x578939-0x5789CD), which the change gate takes
 *    (0x578C0A-0x578C47): the drop begins on that command, its time in the
 *    cooldown's place;
 *  - with the trigger held since the burst's first shot the pull is spent
 *    (ShotLimitReached 0x5769E0: the count at the burst's limit), so the
 *    drop's crossing is the lock's and it hangs like a single-shot gun's, for
 *    as long as the trigger is held;
 *  - the jump's cancel zeroes the time with no crossing (PM_Weapon_Idle,
 *    0x5777C7-0x5777D8), so nothing has reset the count: no burst is pending
 *    (the count is at its limit), the held trigger fires ONE round
 *    (ShouldBeFiring, 0x576CC0) and StartFiring counts it past the limit
 *    (0x576FB7-0x576FC5: 3 to 4, its cap). That round's crossing is the
 *    cooldown again, and the cooldown's the lock: nothing more until a
 *    release, and the next pull is a whole burst;
 *  - the trigger let go ends the pull at the drop's crossing (0x578B51-
 *    0x578B67) and the drop finishes: empty hands, and leaving costs the
 *    raise. A fresh press made inside the burst (UpdatePendingTriggerPull,
 *    0x576AD0) does the same with the trigger down (the pending pull keeps
 *    the lock off, 0x5789DD, and ends the pull, 0x578B55); the pull it
 *    latched is a whole burst on the command after the raise. A press made
 *    with the gun put away latches nothing (0x576AD3: weapon 0).
 * Every command number is worked out from the game's own tables. */
enum { BURST_HELD, BURST_TAPPED, BURST_PRESSED_AGAIN };
typedef struct { held_t h; int c, cool, limit, n; } burst_t;
static burst_t Burst(int dt) {
    const int type = BG_WeaponFireType(WP_M16);
    burst_t b;
    memset(&b, 0, sizeof(b));
    b.h.gun = WP_M16; b.h.dt = dt; b.h.H = Commands(BG_LADDER_DROP_TIME, dt);
    b.c = Commands(M16_FIRE_MS, dt);                /* the commands a shot takes */
    b.cool = Commands(BG_BURST_FIRE_COOLDOWN, dt);  /* ... and the cooldown */
    for (b.limit = 1; !BG_ShotLimitReached(type, b.limit); b.limit++) CHECK(b.limit < BG_SHOT_COUNT_MAX);
    CHECK(type != BG_FIRE_FULLAUTO && b.limit > 1 && b.limit < BG_SHOT_COUNT_MAX);
    CHECK(BG_WeaponFireLength(WP_M16) == 0 && b.cool >= 2);
    return b;
}
static qboolean Latched(void) { return (ps.weapFlags & PWF_PENDING_PULL) != 0; }
/* The trigger on a burst's command: held from the first shot, let go after its
 * command, or let go for command 1 and down again from command 2 (a fresh
 * press inside the burst). */
static int BurstButtons(int mode, int cmd) {
    return (mode == BURST_TAPPED || (mode == BURST_PRESSED_AGAIN && cmd == 1)) ? 0 : BUTTON_ATTACK;
}
/* The pull, on command 0, on the floor. */
static void BurstPull(burst_t *b) {
    HeldReset(WP_M16, b->h.dt); b->n = 0;
    move.cmd.buttons = BUTTON_ATTACK; QuickTick(b->h.dt);
    CHECK(fired[WP_M16] == 1 && ps.weaponShotCount == 1 && ps.weaponstate == WEAPON_FIRING);
    CHECK(ps.weaponTime == M16_FIRE_MS && ps.weaponAnimTime == -1 && BG_BurstFirePending(&ps) && !Latched());
}
/* The burst's commands up to `to` (its last is limit * c - 1): the other shots
 * leave on c, 2c, ... whatever the trigger does, the gun is in its shot, and
 * no ladder takes it. */
static void BurstTo(burst_t *b, int mode, int to) {
    CHECK(to < b->limit * b->c);
    while (b->n < to) {
        int cmd = b->n + 1;
        move.cmd.buttons = BurstButtons(mode, cmd);
        QuickTick(b->h.dt); b->n = cmd;
        CHECK(ps.weapon == WP_M16 && ps.weaponstate == WEAPON_FIRING && !Holstering());
        CHECK(fired[WP_M16] == 1 + cmd / b->c && ps.weaponShotCount == fired[WP_M16]);
        CHECK(BG_BurstFirePending(&ps) == (fired[WP_M16] < b->limit));
        if (cmd % b->c == 0) CHECK(ps.weaponTime == M16_FIRE_MS);
        CHECK(Latched() == (mode == BURST_PRESSED_AGAIN && cmd >= 2));
    }
}
/* The ladder's drop began on this command, the burst's shots all fired. */
static void BurstDropBegan(const burst_t *b) {
    CHECK(Attached() && ps.weapon == WP_M16 && ps.weaponstate == WEAPON_DROPPING && Holstering());
    CHECK(ps.weaponTime == BG_LADDER_DROP_TIME && BG_HolsterTime(&ps) == BG_LADDER_DROP_TIME);
    CHECK(fired[WP_M16] == b->limit && ps.weaponShotCount == b->limit && !BG_BurstFirePending(&ps));
}
/* ... and goes down over its own time: the commands before its crossing. */
static void BurstDropRuns(burst_t *b) {
    int k;
    for (k = 1; k < b->h.H; k++) {
        QuickTick(b->h.dt);
        CHECK(Attached() && ps.weapon == WP_M16 && ps.weaponstate == WEAPON_DROPPING && Holstering());
        CHECK(ps.weaponTime == BG_LADDER_DROP_TIME - k * b->h.dt && ps.weaponTime > 0);
        CHECK(fired[WP_M16] == b->limit && ps.weaponShotCount == b->limit);
    }
}
/* Hung: the rifle in hand, still a drop, weaponTime 1, the count at its limit. */
static void BurstHung(const burst_t *b) {
    CHECK(Attached() && ps.weapon == WP_M16 && ps.weaponstate == WEAPON_DROPPING && Holstering());
    CHECK(ps.weaponTime == 1 && BG_LadderHolsterDown(&ps) && BG_HolsterTime(&ps) == BG_LADDER_DROP_TIME);
    CHECK(fired[WP_M16] == b->limit && ps.weaponShotCount == b->limit && !BG_BurstFirePending(&ps));
    CHECK((move.cmd.buttons & BUTTON_ATTACK) && !(ps.weaponAction & WA_TYPE_MASK) && !Latched());
}
/* Empty hands on the ladder: the drop finished, the pull ended. */
static void BurstPutAway(const burst_t *b) {
    CHECK(Attached() && ps.weapon == WP_M16 && ps.weaponstate == WEAPON_LADDER && ps.weaponTime == 0);
    CHECK(!Holstering() && ps.weaponShotCount == 0 && fired[WP_M16] == b->limit && !BG_BurstFirePending(&ps));
}
/* A whole burst from a press on the next command, `before` rounds fired so far. */
static void BurstWhole(burst_t *b, int before) {
    int k;
    move.cmd.buttons = BUTTON_ATTACK; QuickTick(b->h.dt);
    CHECK(fired[WP_M16] == before + 1 && ps.weaponShotCount == 1 && ps.weaponstate == WEAPON_FIRING && !Latched());
    move.cmd.buttons = 0;
    for (k = 1; k < b->limit * b->c; k++) QuickTick(b->h.dt);
    CHECK(fired[WP_M16] == before + b->limit && ps.weaponShotCount == b->limit && ps.weaponstate == WEAPON_FIRING);
}
/* The jump's command, the trigger still held from the burst's first shot: the
 * rifle is back with no raise and has fired one round, the count past the
 * burst's limit and no burst pending. Then that round's time, the cooldown,
 * and the lock; let go, the next pull is a whole burst. */
static void BurstRound(burst_t *b) {
    const int dt = b->h.dt, shots = b->limit + 1;
    int k;
    CHECK(fired[WP_M16] == shots && ps.weapon == WP_M16 && ps.weaponstate == WEAPON_FIRING);
    CHECK(ps.weaponTime == M16_FIRE_MS && ps.weaponShotCount == shots && !BG_BurstFirePending(&ps) && !Latched());
    for (k = 1; k < b->c; k++) { QuickTick(dt); CHECK(ps.weaponstate == WEAPON_FIRING && fired[WP_M16] == shots); }
    QuickTick(dt);
    CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == BG_BURST_FIRE_COOLDOWN && fired[WP_M16] == shots);
    for (k = 1; k < b->cool; k++) {
        QuickTick(dt);
        CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == BG_BURST_FIRE_COOLDOWN - k * dt && ps.weaponTime > 0);
    }
    for (k = 0; k < Commands(600, dt); k++) {
        QuickTick(dt);
        CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 1 && ps.weaponShotCount == shots && fired[WP_M16] == shots);
    }
    move.cmd.buttons = 0; QuickTick(dt);
    CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 0 && ps.weaponShotCount == 0);
    BurstWhole(b, shots);
}
/* Off the ladder with the gun put away: the rifle's whole raise, nothing fired
 * in it or on its last command. Returns on that command. */
static void BurstRaise(burst_t *b) {
    int raise, k;
    HeldJump(&b->h, &b->n); raise = HeldRaise(&b->h);
    for (k = 1; k < Commands(raise, b->h.dt); k++) {
        QuickTick(b->h.dt);
        CHECK(ps.weaponstate == WEAPON_RAISING && ps.weaponTime == raise - k * b->h.dt && fired[WP_M16] == b->limit);
    }
    QuickTick(b->h.dt);
    CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 0 && fired[WP_M16] == b->limit && ps.weaponShotCount == 0);
}
static void TestHeldTriggerBurst(int dt) {
    const int holds[] = { 0, 3000, 10000 };
    burst_t b = Burst(dt);
    int k, t, where;

    /* The trigger held from the burst's first shot, the ladder grabbed inside
     * the burst, hung for no time, 3 seconds or 10, and the jump off still
     * holding: one round on the jump's own command. */
    for (k = 0; k < ARRAY_LEN(holds); k++) {
        BurstPull(&b);
        ToLadder(); BurstTo(&b, BURST_HELD, 1); CHECK(Attached());
        while (b.n < b.limit * b.c - 1) { BurstTo(&b, BURST_HELD, b.n + 1); CHECK(Attached()); }
        QuickTick(dt);      /* the last shot's crossing: the cooldown's command, and the drop's first */
        BurstDropBegan(&b);
        BurstDropRuns(&b);
        QuickTick(dt); BurstHung(&b);       /* the drop's crossing: MW2's lock, not weapon 0 */
        for (t = 0; t < holds[k]; t += dt) { QuickTick(dt); BurstHung(&b); }
        HeldJump(&b.h, &b.n);
        BurstRound(&b);
    }
    /* The jump inside the running drop: the same cancel, the same one round. */
    CHECK(b.h.H >= 2);
    BurstPull(&b);
    ToLadder(); BurstTo(&b, BURST_HELD, b.limit * b.c - 1); CHECK(Attached());
    QuickTick(dt); BurstDropBegan(&b);
    HeldJump(&b.h, &b.n);
    BurstRound(&b);
    /* Grabbed after the burst: in the cooldown (READY with time, which the
     * change gate takes) and under the lock that follows it. The drop begins
     * on the grab's command, hangs, and the jump fires the one round. */
    for (where = 0; where < 2; where++) {
        BurstPull(&b); BurstTo(&b, BURST_HELD, b.limit * b.c - 1);
        QuickTick(dt);
        CHECK(!Attached() && ps.weaponstate == WEAPON_READY && ps.weaponTime == BG_BURST_FIRE_COOLDOWN);
        CHECK(fired[WP_M16] == b.limit && ps.weaponShotCount == b.limit);
        if (where) {
            for (k = 1; k < b.cool; k++) QuickTick(dt);
            CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime > 0);
            for (k = 0; k < 3; k++) {
                QuickTick(dt);
                CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 1 && ps.weaponShotCount == b.limit);
            }
        }
        ToLadder(); QuickTick(dt);
        BurstDropBegan(&b);
        BurstDropRuns(&b);
        QuickTick(dt); BurstHung(&b);
        for (t = 0; t < 1000; t += dt) { QuickTick(dt); BurstHung(&b); }
        HeldJump(&b.h, &b.n);
        BurstRound(&b);
    }
    /* Hung, and the trigger let go on the ladder: the drop ends on that
     * command. A new pull there fires nothing and latches nothing (the gun is
     * put away); held to the jump and through the raise, it is a whole burst
     * on the command after the raise. */
    BurstPull(&b);
    ToLadder(); BurstTo(&b, BURST_HELD, b.limit * b.c - 1); CHECK(Attached());
    QuickTick(dt); BurstDropBegan(&b);
    BurstDropRuns(&b);
    QuickTick(dt); BurstHung(&b);
    for (t = 0; t < 500; t += dt) { QuickTick(dt); BurstHung(&b); }
    move.cmd.buttons = 0; QuickTick(dt);
    BurstPutAway(&b); CHECK(!Latched());
    move.cmd.buttons = BUTTON_ATTACK;
    for (t = 0; t < 500; t += dt) { QuickTick(dt); BurstPutAway(&b); CHECK(!Latched()); }
    BurstRaise(&b);
    QuickTick(dt);
    CHECK(fired[WP_M16] == b.limit + 1 && ps.weaponShotCount == 1 && ps.weaponstate == WEAPON_FIRING);
    for (k = 1; k < b.limit * b.c; k++) QuickTick(dt);
    CHECK(fired[WP_M16] == 2 * b.limit && ps.weaponShotCount == b.limit);
    /* The trigger let go after the first shot: the burst plays out on the
     * ladder by itself, the drop begins on the last shot's crossing and ends
     * on its own (the pull ends there, the trigger up), and leaving raises
     * the gun; nothing is instant. */
    BurstPull(&b);
    ToLadder(); BurstTo(&b, BURST_TAPPED, b.limit * b.c - 1); CHECK(Attached());
    QuickTick(dt); BurstDropBegan(&b);
    BurstDropRuns(&b);
    QuickTick(dt); BurstPutAway(&b);
    for (t = 0; t < 500; t += dt) { QuickTick(dt); BurstPutAway(&b); }
    BurstRaise(&b);
    QuickTick(dt); CHECK(ps.weaponstate == WEAPON_READY && fired[WP_M16] == b.limit);
    BurstWhole(&b, b.limit);
    /* A fresh press inside the burst, held from there: the pending pull keeps
     * the lock off the drop's crossing and ends the pull, so the drop ends
     * with the trigger down; the pull it latched is a whole burst on the
     * command after the raise, whose first shot clears it (0x576FB0). */
    CHECK(b.limit * b.c - 1 >= 2);
    BurstPull(&b);
    ToLadder(); BurstTo(&b, BURST_PRESSED_AGAIN, b.limit * b.c - 1); CHECK(Attached() && Latched());
    QuickTick(dt); BurstDropBegan(&b); CHECK(Latched());
    BurstDropRuns(&b);
    /* The drop's last command before its crossing: at 33ms a step lands on
     * its last millisecond (100 - 3 * 33). The pending pull keeps the lock
     * off, so that is no hang, and the picture says so (BG_LadderHolsterDown
     * asks the latch as the lock does; PictureAgrees in QuickTick runs the
     * next command on a copy). */
    CHECK((ps.weaponTime == 1) == ((BG_LADDER_DROP_TIME - 1) % dt == 0));
    CHECK(Latched() && (ps.weaponAction & WA_ATTACK_HELD) && ps.weaponShotCount == b.limit && !BG_LadderHolsterDown(&ps));
    QuickTick(dt); BurstPutAway(&b);
    CHECK(Latched() && (move.cmd.buttons & BUTTON_ATTACK));
    for (t = 0; t < 500; t += dt) { QuickTick(dt); BurstPutAway(&b); CHECK(Latched()); }
    BurstRaise(&b);
    CHECK(Latched());
    QuickTick(dt);
    CHECK(fired[WP_M16] == b.limit + 1 && ps.weaponShotCount == 1 && ps.weaponstate == WEAPON_FIRING && !Latched());
    for (k = 1; k < b.limit * b.c; k++) QuickTick(dt);
    CHECK(fired[WP_M16] == 2 * b.limit && ps.weaponShotCount == b.limit);
    move.cmd.buttons = 0;
}
/* The burst and a swap's drop the ladder finds running, together (both are
 * MW2's rules above, nothing new): Y asked for inside the M16 rifle's burst
 * waits for it (no change check while a burst is pending, 0x44C444-0x44C4B3),
 * and the swap's drop begins on the last shot's crossing, over the cooldown
 * (0x578C0A-0x578C47), with its own time (BG_WeaponDropTime, MW2's 449). The
 * ladder grabbed inside that drop keeps it (0x575F96-0x575FB1) and its end
 * is weapon 0 (0x576388): WEAPON_LADDER. With Y back on the rifle the lock
 * asks it like the ladder's own holster: the trigger held since the burst's
 * first shot hangs it, and the jump's command fires one round (the count past
 * the burst's limit), then the cooldown and the lock; a fresh press made
 * inside the burst (the pending pull, 0x5789DD) keeps the lock off, so the
 * drop ends with the trigger down and the pull it latched is a whole burst on
 * the command after the rifle's raise; let go, the drop ends and the raise
 * fires nothing. Without Y back the command names the machinegun, which the
 * lock never takes (0x578AC4): the drop ends, and the jump raises the
 * machinegun. At 8 and 16ms a step lands on the drop's last millisecond
 * (449 - 1 is 56 * 8), where PictureAgrees holds the picture to the lock,
 * pending pull included. Commands are counted from the drop's first. */
static void TestSwapDropBurst(int dt) {
    burst_t b = Burst(dt);
    const int drop = BG_WeaponDropTime(WP_M16), D = Commands(drop, dt), g = 3;
    int mode, back, n, k, raise;
    CHECK(drop > BG_LADDER_DROP_TIME && D > g + 2);
    for (mode = BURST_HELD; mode <= BURST_PRESSED_AGAIN; mode++) {
        for (back = 0; back < 2; back++) {
            const qboolean latched = mode == BURST_PRESSED_AGAIN, held = mode != BURST_TAPPED;
            BurstPull(&b);
            move.cmd.weapon = WP_MACHINEGUN;            /* Y, on command 1 */
            BurstTo(&b, mode, b.limit * b.c - 1);
            move.cmd.buttons = BurstButtons(mode, 2);
            QuickTick(dt); n = 0;                       /* the last shot's crossing: the swap's drop */
            CHECK(!Attached() && ps.weapon == WP_M16 && ps.weaponstate == WEAPON_DROPPING && !Holstering());
            CHECK(ps.weaponTime == drop && BG_HolsterTime(&ps) == drop);
            CHECK(fired[WP_M16] == b.limit && ps.weaponShotCount == b.limit && Latched() == latched);
            while (n < g - 1) { QuickTick(dt); n++; }
            ToLadder(); QuickTick(dt); n++;             /* the grab: kept, its own time */
            for (;;) {
                CHECK(Attached() && ps.weapon == WP_M16 && ps.weaponstate == WEAPON_DROPPING && !Holstering());
                CHECK(ps.weaponTime == drop - n * dt && ps.weaponTime > 0 && BG_HolsterTime(&ps) == drop);
                CHECK(fired[WP_M16] == b.limit && ps.weaponShotCount == b.limit && Latched() == latched);
                if (n == D - 1) break;
                if (back && n == g) move.cmd.weapon = WP_M16;   /* Y back on the ladder */
                QuickTick(dt); n++;
            }
            CHECK(!BG_LadderHolsterDown(&ps) || ps.weaponTime == 1);
            QuickTick(dt); n++;                         /* the drop's crossing */
            if (back && mode == BURST_HELD) {
                /* hung under the lock, for as long as the trigger is held */
                for (k = 0; k <= Commands(500, dt); k++) {
                    CHECK(Attached() && ps.weapon == WP_M16 && ps.weaponstate == WEAPON_DROPPING && !Holstering());
                    CHECK(ps.weaponTime == 1 && BG_LadderHolsterDown(&ps) && ps.weaponShotCount == b.limit);
                    CHECK(fired[WP_M16] == b.limit && !Latched() && (move.cmd.buttons & BUTTON_ATTACK));
                    QuickTick(dt);
                }
                HeldJump(&b.h, &b.n);
                BurstRound(&b);
                continue;
            }
            CHECK(Attached() && ps.weapon == WP_M16 && ps.weaponstate == WEAPON_LADDER && ps.weaponTime == 0);
            CHECK(!BG_LadderHolsterDown(&ps) && fired[WP_M16] == b.limit && Latched() == latched);
            CHECK(ps.weaponShotCount == (back || mode != BURST_HELD ? 0 : b.limit));
            for (k = 0; k < Commands(300, dt); k++) {
                QuickTick(dt);
                CHECK(Attached() && ps.weaponstate == WEAPON_LADDER && fired[WP_M16] == b.limit && Latched() == latched);
            }
            if (back) {
                /* the rifle's raise; the latched pull is a whole burst on the command after it */
                BurstRaise(&b);
                CHECK(Latched() == latched && (move.cmd.buttons & BUTTON_ATTACK) == (held ? BUTTON_ATTACK : 0));
                QuickTick(dt);
                if (latched) {
                    CHECK(fired[WP_M16] == b.limit + 1 && ps.weaponShotCount == 1 && ps.weaponstate == WEAPON_FIRING && !Latched());
                    for (k = 1; k < b.limit * b.c; k++) QuickTick(dt);
                    CHECK(fired[WP_M16] == 2 * b.limit && ps.weaponShotCount == b.limit);
                } else {
                    CHECK(fired[WP_M16] == b.limit && ps.weaponstate == WEAPON_READY && ps.weaponTime == 0);
                }
            } else {
                /* the machinegun the command names, on its own draw */
                HeldJump(&b.h, &b.n);
                raise = ps.weaponTime;
                CHECK(ps.weapon == WP_MACHINEGUN && ps.weaponstate == WEAPON_RAISING && raise == BG_WeaponDrawTime(&ps));
                CHECK(raise == BG_WeaponRaiseTime(WP_MACHINEGUN) || raise == BG_WeaponFirstRaiseTime(WP_MACHINEGUN));
                CHECK(fired[WP_M16] == b.limit && Latched() == latched);
            }
            move.cmd.buttons = 0;
        }
    }
}
/* A swap's drop already running when the ladder is grabbed. MW2's ladder
 * branch asks for the change to weapon 0 on every command (0x578C54-0x578C67),
 * and PM_BeginWeaponChange returns for any drop state before it looks at
 * anything else (0x575F96-0x575FB1): the swap's drop keeps the time it had.
 * On the ladder nothing cancels it, a command back on the gun in hand
 * included (the branch returns before the double-tap cancel, 0x578D00, is
 * reached; MW2's client cannot send that Y on a ladder, 0x59D590, Peace's
 * does), and it ends in weapon 0 (FinishWeaponChange with PMF_LADDER,
 * 0x576388): WEAPON_LADDER. Off the ladder the gun the command names is
 * raised from those empty hands on its ordinary raise (the 0ms drop is state
 * 3: iRaiseTime, 0x576643-0x57664D, or the first raise, 0x576616). Left
 * inside the drop it is the swap's drop again: it runs out the time it has
 * left and raises that gun, or, the command back on the gun in hand, it is
 * cancelled on the leaving command. The lock asks it like any drop: with the
 * command back on the gun, the trigger held and the pull spent, it hangs and
 * the jump's command fires. (Peace restamped this drop as its 100ms ladder
 * holster before.) Commands are counted from the drop's own, the grab on the
 * third after it; every number comes from the game's tables. */
static void TestSwapDropOnLadder(int dt) {
    held_t h = Held(WP_SHOTGUN, dt);
    const int other = WP_MACHINEGUN, drop = BG_WeaponDropTime(WP_SHOTGUN), D = Commands(drop, dt), g = 3;
    int n, k, way, raise;
    CHECK(BG_WeaponDropTime(WP_SHOTGUN) > BG_LADDER_DROP_TIME && D > g + 6);
    /* 0: held to the drop's end and after it. 1: the jump inside the drop.
     * 2: Y back on the ladder, held to the end. 3: Y back on the ladder, the
     * jump inside the drop. 4: the trigger held from a spent pull, Y back on
     * the ladder: hung, and the jump fires. 5: the same pull, no Y back. */
    for (way = 0; way < 6; way++) {
        if (way >= 4) {
            n = 0; HeldShot(&h); HeldTo(&h, &n, h.E + 1);
            CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 1 && ps.weaponShotCount == 1 && !Owed(h.gun));
        } else {
            HeldReset(h.gun, dt);
        }
        /* Y: the swap's drop, command 0 */
        move.cmd.weapon = other; QuickTick(dt); n = 0;
        CHECK(ps.weapon == h.gun && ps.weaponstate == WEAPON_DROPPING && ps.weaponTime == drop && !Holstering());
        HeldTo(&h, &n, g - 1);
        CHECK(!Attached() && ps.weaponstate == WEAPON_DROPPING && ps.weaponTime == drop - (g - 1) * dt);
        /* the grab: the drop is not begun again, and its time is its own */
        HeldGrab(&h, &n);
        for (;;) {
            CHECK(Attached() && ps.weapon == h.gun && ps.weaponstate == WEAPON_DROPPING && !Holstering());
            CHECK(ps.weaponTime == drop - n * dt && ps.weaponTime > 0 && BG_HolsterTime(&ps) == drop);
            CHECK(!BG_LadderHolsterDown(&ps) && fired[h.gun] == (way >= 4));
            if (n == g + 1 && (way == 2 || way == 3 || way == 4)) move.cmd.weapon = h.gun;  /* Y back, found on g + 2 */
            if (n == g + 3 && (way == 1 || way == 3)) break;
            if (n == D - 1) break;
            HeldTo(&h, &n, n + 1);
        }
        switch (way) {
        case 0:
        case 2:
        case 5:
            /* the drop's own end, on the ladder: empty hands, and nothing raised there */
            HeldTo(&h, &n, D);
            CHECK(Attached() && ps.weapon == h.gun && ps.weaponstate == WEAPON_LADDER && ps.weaponTime == 0 && !Holstering());
            CHECK(ps.weaponShotCount == (way == 5) && ps.stats[STAT_ACTIVE_SLOT] == SLOT_PRIMARY);
            for (k = 0; k < Commands(500, dt); k++) {
                HeldTo(&h, &n, n + 1);
                CHECK(Attached() && ps.weapon == h.gun && ps.weaponstate == WEAPON_LADDER && ps.weaponTime == 0);
            }
            /* the ladder left: the gun the command names, on its own draw */
            HeldJump(&h, &n);
            raise = ps.weaponTime;
            CHECK(ps.weapon == (way == 2 ? h.gun : other) && ps.weaponstate == WEAPON_RAISING);
            CHECK(raise == BG_WeaponDrawTime(&ps) && ps.weaponDraw != WDRAW_ALT &&
                  (raise == BG_WeaponRaiseTime(ps.weapon) || raise == BG_WeaponFirstRaiseTime(ps.weapon)));
            if (way == 5) {
                /* the pull is still spent and the trigger still down: the
                 * raise's own crossing is the lock's (a raise stays a raise) */
                break;
            }
            HeldTo(&h, &n, n + Commands(raise, dt) - 1); CHECK(ps.weaponstate == WEAPON_RAISING);
            HeldTo(&h, &n, n + 1); CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 0);
            break;
        case 1:
            /* left inside the drop, the command on the other gun: the swap's
             * drop again, ending on the command it always would have */
            HeldJump(&h, &n);
            for (;;) {
                CHECK(!Attached() && ps.weapon == h.gun && ps.weaponstate == WEAPON_DROPPING && !Holstering());
                CHECK(ps.weaponTime == drop - n * dt && ps.weaponTime > 0 && BG_HolsterTime(&ps) == drop);
                if (n == D - 1) break;
                HeldTo(&h, &n, n + 1);
            }
            HeldTo(&h, &n, D);
            raise = ps.weaponTime;
            CHECK(ps.weapon == other && ps.weaponstate == WEAPON_RAISING && raise == BG_WeaponDrawTime(&ps));
            CHECK(raise == BG_WeaponRaiseTime(other) || raise == BG_WeaponFirstRaiseTime(other));
            break;
        case 3:
            /* left inside the drop, the command back on the gun in hand: the
             * ordinary cancel, on the leaving command, with no raise */
            HeldJump(&h, &n);
            CHECK(ps.weapon == h.gun && ps.weaponstate == WEAPON_READY && ps.weaponTime == 0 && ps.weaponAnimTime == -1);
            move.cmd.buttons = BUTTON_ATTACK; HeldTo(&h, &n, n + 1);
            CHECK(fired[h.gun] == 1 && ps.weaponstate == WEAPON_FIRING);
            break;
        default:
            /* the command names the gun again, the trigger is down and the
             * pull spent: the drop's crossing is the lock's. Hung, however
             * long; and the jump's command is the cancel and the shot. */
            HeldTo(&h, &n, D);
            for (k = 0; k <= Commands(1000, dt); k++) {
                CHECK(Attached() && ps.weapon == h.gun && ps.weaponstate == WEAPON_DROPPING && !Holstering());
                CHECK(ps.weaponTime == 1 && ps.weaponShotCount == 1 && fired[h.gun] == 1 && BG_LadderHolsterDown(&ps));
                HeldTo(&h, &n, n + 1);
            }
            HeldJump(&h, &n);
            CHECK(fired[h.gun] == 2 && ps.weaponstate == WEAPON_FIRING && ps.weaponShotCount == 2 && ps.weaponAnimTime == 0);
            break;
        }
        move.cmd.buttons = 0;
    }
    /* Equipment's drop is not the ladder's (MW2's offhand states are refused
     * by the change check, the ladder's branch included, 0x578BCF-0x578C04):
     * with the same trigger held from the same spent pull it is never locked,
     * its last millisecond on the ladder is no hang (the time is set here only
     * so that a command lands on it), and the frag comes out. */
    n = 0; HeldShot(&h); HeldTo(&h, &n, h.E + 1);
    move.cmd.buttons |= BUTTON_LETHAL; HeldTo(&h, &n, n + 1);
    CHECK(ps.weapon == h.gun && ps.weaponstate == WEAPON_DROPPING && (ps.weaponAction & WA_TYPE_MASK) == WA_LETHAL);
    CHECK(ps.weaponTime == BG_HolsterTime(&ps) && ps.weaponTime > 2 * dt);
    HeldGrab(&h, &n);
    CHECK(ps.weaponstate == WEAPON_DROPPING && (ps.weaponAction & WA_TYPE_MASK) == WA_LETHAL && !Holstering());
    ps.weaponTime = 1 + dt; HeldTo(&h, &n, n + 1);
    CHECK(Attached() && ps.weapon == h.gun && ps.weaponstate == WEAPON_DROPPING && ps.weaponTime == 1);
    CHECK((ps.weaponAction & WA_ATTACK_HELD) && ps.weaponShotCount == 1 && !BG_LadderHolsterDown(&ps));
    HeldTo(&h, &n, n + 1);
    CHECK(Attached() && ps.weapon == WP_FRAG && ps.weaponstate == WEAPON_RAISING && fired[h.gun] == 1);
    move.cmd.buttons = 0;
}
/* The G19 with Select Fire on a ladder (tests only: nothing here is G19
 * code). Its fire type is its slot's committed mode (PM_SlotFireType), so the
 * same gun is both of MW2's cases:
 *  - semi (Single Shot), the pull spent and the trigger never let go: the
 *    ladder's holster hangs under the lock for as long as it is held, and the
 *    jump's command fires (no bolt: nothing is ever owed);
 *  - auto (Full Auto): never locked. Firing, the holster begins at the running
 *    shot's end and runs out its time with the trigger down; the hands are
 *    empty, the way back is the raise, and the gun fires on after it. Left
 *    inside the holster it fires on that command.
 * And a ladder grabbed during an SF (the G19's select-fire switch). The
 * owner's rule, not MW2's (MW2 has no selector): the SF is worked as a bolt
 * is, WEAPON_BOLTING playing its own segment with the click as its close
 * note, so a ladder grabbed in it is the ladder grabbed in a pump
 * (HeldGrabDuring): the change gate is open and the holster begins on the
 * grab's command, which ends the SF. Its clock stops with the state, so
 *  - grabbed before the click's command, the click never lands: the mode is
 *    not changed, on the ladder or after it, and a ladder left inside that
 *    holster gives the gun back READY in the mode it had (nothing is owed);
 *  - grabbed on the click's own command, the click lands (the note pass does
 *    not read the state) and takes the holster's lock away, so the hands are
 *    empty on that command, as a swap on the click's command is instant; the
 *    mode is not committed, because the ladder's block ends the command before
 *    step 4's commit, as it leaves a pump owed;
 *  - grabbed after the click, the mode is the new one already and stays. */
static void G19ResetWith(int dt, int other) {
    bg_class_t cl = *BG_Class(0);
    int t;
    Reset(-150, 0, 24.125f);
    cl.slot[0] = WP_G19; cl.slot[1] = other;
    cl.attachments[0] = BG_ATTACHMENT_SWITCH; cl.attachments[1] = 0;
    cl.lethal = WP_FRAG; cl.lethalCount = BG_ClassEquipmentCount(WP_FRAG);
    CHECK(BG_ValidateClass(&cl));
    BG_ApplyClass(&ps, &cl);
    memset(fired, 0, sizeof(fired)); suicides = 0;
    move.cmd.weapon = WP_G19;
    for (t = 0; t < 5000 && !(t >= 200 && ps.weapon == WP_G19 && ps.weaponstate == WEAPON_READY); t += dt) QuickTick(dt);
    CHECK(!Attached() && ps.groundEntityNum == ENTITYNUM_WORLD && !ps.weaponAction);
    CHECK(ps.weapon == WP_G19 && ps.weaponstate == WEAPON_READY && ps.weaponTime == 0 && !ps.weaponShotCount);
    CHECK(BG_HasSelector(&ps, WP_G19) && !(ps.slotFlags[SLOT_PRIMARY] & BG_GUN_AUTO) && ps.ammo[WP_G19] > 4);
}
static void G19Reset(int dt) { G19ResetWith(dt, WP_MACHINEGUN); }
static qboolean G19Auto(void) { return (ps.slotFlags[SLOT_PRIMARY] & BG_GUN_AUTO) != 0; }
/* The selector, pressed on command 0 of the count. */
static void G19Select(int dt, int seq) {
    move.cmd.buttons = BUTTON_SELECTFIRE; QuickTick(dt); move.cmd.buttons = 0;
    CHECK(ps.weaponstate == WEAPON_BOLTING && ps.weaponAnimSeq == seq && ps.weaponAnimTime == 0);
    CHECK(ps.weaponTime == G19_SWITCH_MS);
}
static void TestG19Ladder(int dt) {
    const int gun = WP_G19, click = Commands(G19_CLICK_MS, dt), done = Commands(G19_SWITCH_MS, dt);
    held_t h;
    int n, k, way, stamp, shot, raise, phase;
    h.gun = gun; h.dt = dt; h.H = Commands(BG_LADDER_DROP_TIME, dt);
    CHECK(BG_WeaponFireType(gun) == BG_FIRE_SINGLESHOT && PM_ShotLength(gun) < 0 && click < done && click >= 2);
    /* semi. 0: the jump with the trigger still held. 1: let go on the ladder. */
    for (way = 0; way < 2; way++) {
        G19Reset(dt); n = 0;
        move.cmd.buttons = BUTTON_ATTACK; QuickTick(dt);
        CHECK(fired[gun] == 1 && ps.weaponShotCount == 1 && ps.weaponstate == WEAPON_FIRING && !Owed(gun));
        stamp = ps.weaponTime; shot = Commands(stamp, dt);
        CHECK(stamp > 0);
        HeldTo(&h, &n, shot - 1); CHECK(ps.weaponstate == WEAPON_FIRING && fired[gun] == 1);
        HeldTo(&h, &n, shot + 2); CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 1 && fired[gun] == 1);
        HeldGrab(&h, &n);
        HeldHang(&h, &n, qfalse, 3000);
        if (way) {
            move.cmd.buttons = 0; HeldTo(&h, &n, n + 1);
            CHECK(Attached() && ps.weaponstate == WEAPON_LADDER && ps.weapon == gun && ps.weaponShotCount == 0);
            HeldJump(&h, &n); raise = HeldRaise(&h);
            HeldTo(&h, &n, n + Commands(raise, dt)); CHECK(ps.weaponstate == WEAPON_READY && fired[gun] == 1);
            continue;
        }
        HeldJump(&h, &n);
        CHECK(fired[gun] == 2 && ps.weaponstate == WEAPON_FIRING && ps.weaponShotCount == 2 && ps.weaponTime == stamp);
        CHECK(!G19Auto());
    }
    /* auto, through the real selector. 0: held on the ladder. 1: the jump inside the holster. */
    for (way = 0; way < 2; way++) {
        G19Reset(dt); n = 0;
        G19Select(dt, ASEQ_SELECT_AUTO);
        HeldTo(&h, &n, done);
        CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 0 && ps.weaponAnimTime == -1 && G19Auto());
        n = 0; move.cmd.buttons = BUTTON_ATTACK; QuickTick(dt);
        CHECK(fired[gun] == 1 && ps.weaponstate == WEAPON_FIRING && ps.weaponShotCount == 0);
        stamp = ps.weaponTime; shot = Commands(stamp, dt);
        CHECK(stamp > 0 && shot >= 2);
        HeldGrab(&h, &n);
        for (;;) {
            CHECK(Attached() && ps.weaponstate == WEAPON_FIRING && !Holstering() && fired[gun] == 1);
            CHECK(ps.weaponTime == stamp - n * dt && n < shot);
            if (n == shot - 1) break;
            HeldTo(&h, &n, n + 1);
        }
        HeldTo(&h, &n, shot);
        CHECK(Attached() && ps.weapon == gun && ps.weaponstate == WEAPON_DROPPING && Holstering());
        CHECK(ps.weaponTime == BG_LADDER_DROP_TIME && fired[gun] == 1);
        if (way) {
            CHECK(h.H >= 2);
            HeldJump(&h, &n);
            CHECK(fired[gun] == 2 && ps.weaponstate == WEAPON_FIRING && ps.weaponTime == stamp && G19Auto());
            continue;
        }
        for (k = 1; k < h.H; k++) {
            HeldTo(&h, &n, n + 1);
            CHECK(ps.weaponstate == WEAPON_DROPPING && Holstering() && ps.weaponTime == BG_LADDER_DROP_TIME - k * dt);
            CHECK(!BG_LadderHolsterDown(&ps));
        }
        HeldTo(&h, &n, n + 1);
        CHECK(Attached() && ps.weaponstate == WEAPON_LADDER && ps.weapon == gun && ps.weaponTime == 0 && !Holstering());
        for (k = 0; k < Commands(1000, dt); k++) {
            HeldTo(&h, &n, n + 1);
            CHECK(Attached() && ps.weaponstate == WEAPON_LADDER && fired[gun] == 1 && !BG_LadderHolsterDown(&ps));
        }
        HeldJump(&h, &n); raise = HeldRaise(&h);
        HeldTo(&h, &n, n + Commands(raise, dt) - 1); CHECK(ps.weaponstate == WEAPON_RAISING && fired[gun] == 1);
        HeldTo(&h, &n, n + 1); CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 0 && fired[gun] == 1);
        HeldTo(&h, &n, n + 1); CHECK(ps.weaponstate == WEAPON_FIRING && fired[gun] == 2 && G19Auto());
    }
    /* auto, with a pull's count standing at 1: the SPAS's shot, the trigger
     * never let go, and Y to the G19 in auto. Its raise ends unlocked (the
     * lock reads the slot's mode), it fires on (a full-auto shot is not
     * counted, and no crossing has found the trigger up), and on a ladder its
     * holster's last millisecond, where a command lands on it, is no hang:
     * BG_LadderHolsterDown reads the mode as the lock does. */
    G19ResetWith(dt, WP_SHOTGUN); n = 0;
    G19Select(dt, ASEQ_SELECT_AUTO);
    HeldTo(&h, &n, done);
    CHECK(ps.weaponstate == WEAPON_READY && G19Auto());
    move.cmd.weapon = WP_SHOTGUN;
    for (k = 0; k < Commands(5000, dt) && !(ps.weapon == WP_SHOTGUN && ps.weaponstate == WEAPON_READY); k++) QuickTick(dt);
    CHECK(ps.weapon == WP_SHOTGUN && ps.weaponstate == WEAPON_READY && !ps.weaponShotCount);
    move.cmd.buttons = BUTTON_ATTACK; QuickTick(dt);
    CHECK(fired[WP_SHOTGUN] == 1 && ps.weaponShotCount == 1);
    move.cmd.weapon = gun;
    for (k = 0; k < Commands(10000, dt) && fired[gun] < 2; k++) QuickTick(dt);
    CHECK(ps.weapon == gun && fired[gun] == 2 && ps.weaponstate == WEAPON_FIRING && G19Auto());
    CHECK(ps.weaponShotCount == 1 && fired[WP_SHOTGUN] == 1);
    n = 0; HeldGrab(&h, &n);
    for (k = 0; k < 64 && ps.weaponstate == WEAPON_FIRING; k++) HeldTo(&h, &n, n + 1);
    CHECK(Attached() && ps.weaponstate == WEAPON_DROPPING && Holstering() && ps.weaponTime == BG_LADDER_DROP_TIME);
    for (k = 1, way = 0; k < h.H; k++) {
        HeldTo(&h, &n, n + 1);
        CHECK(ps.weaponstate == WEAPON_DROPPING && Holstering() && ps.weaponTime == BG_LADDER_DROP_TIME - k * dt);
        CHECK((ps.weaponAction & WA_ATTACK_HELD) && ps.weaponShotCount == 1 && ps.ammo[gun] > 0);
        CHECK(!BG_LadderHolsterDown(&ps));
        if (ps.weaponTime == 1) way = 1;
    }
    CHECK(way == ((BG_LADDER_DROP_TIME - 1) % dt == 0));
    HeldTo(&h, &n, n + 1);
    CHECK(Attached() && ps.weapon == gun && ps.weaponstate == WEAPON_LADDER && ps.weaponTime == 0);
    move.cmd.buttons = 0;
    /* The ladder grabbed during the SF: found by the weapon code on the
     * command before the click's, on it, and the command after it. */
    for (phase = -1; phase <= 1; phase++) for (way = 0; way < 2; way++) {
        G19Reset(dt); n = 0;
        G19Select(dt, ASEQ_SELECT_AUTO);
        HeldTo(&h, &n, click + phase - 1);
        CHECK(ps.weaponstate == WEAPON_BOLTING && ps.weaponAnimTime == n * dt && G19Auto() == (phase > 0));
        HeldGrab(&h, &n);
        CHECK(n == click + phase && ps.weapon == gun && !fired[gun]);
        if (phase == 0) {
            /* on the click's command: the click took the holster's lock, the
             * hands are empty at once, and the mode was not committed */
            CHECK(Attached() && ps.weaponstate == WEAPON_LADDER && ps.weaponTime == 0 && !Holstering());
            CHECK(ps.weaponAnimTime == -1 && !G19Auto());
        } else {
            /* the holster, whole; the SF's clock stopped where it was */
            CHECK(Attached() && ps.weaponstate == WEAPON_DROPPING && Holstering() && ps.weaponTime == BG_LADDER_DROP_TIME);
            CHECK(ps.weaponAnimTime == n * dt && G19Auto() == (phase > 0));
        }
        if (way) {
            /* the ladder left on the next command: out of the holster the gun
             * is back at once, READY, in the mode it has; out of the empty
             * hands it is the raise */
            HeldJump(&h, &n);
            CHECK(ps.weapon == gun && ps.weaponAnimTime == -1 && G19Auto() == (phase > 0) && !fired[gun]);
            if (phase == 0) CHECK(ps.weaponstate == WEAPON_RAISING && ps.weaponTime == BG_WeaponDrawTime(&ps));
            else CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 0);
            continue;
        }
        /* held: the holster runs out (the click never lands in it), and the
         * mode on the ladder and after it is the one it had at the grab */
        for (k = 1; k < h.H && phase; k++) {
            HeldTo(&h, &n, n + 1);
            CHECK(ps.weaponstate == WEAPON_DROPPING && Holstering() && ps.weaponTime == BG_LADDER_DROP_TIME - k * dt);
            CHECK(G19Auto() == (phase > 0));
        }
        for (k = 0; k < Commands(G19_SWITCH_MS, dt) + 2; k++) {
            HeldTo(&h, &n, n + 1);
            CHECK(Attached() && ps.weaponstate == WEAPON_LADDER && ps.weaponTime == 0 && ps.weaponAnimTime == -1);
            CHECK(G19Auto() == (phase > 0));
        }
        HeldJump(&h, &n); raise = HeldRaise(&h);
        HeldTo(&h, &n, n + Commands(raise, dt));
        CHECK(ps.weaponstate == WEAPON_READY && ps.weaponTime == 0 && G19Auto() == (phase > 0) && !fired[gun]);
    }
}
/* The SF is worked as a bolt (owner's rule, the SF NAC), so a ladder
 * grabbed in it is a ladder grabbed in a pump: the SPAS's pump and the G19's
 * SF side by side, the trigger let go, grabbed on the command before the
 * close note (the pump's bolt, the SF's click), on it and after it, give
 * the same commands. Before it: the ladder's whole holster, nothing closed.
 * On it: the hands empty at once (the note took the holster's lock), nothing
 * closed (the ladder's block ends the command before step 4). After it: the
 * whole holster, closed. Left by a jump, the gun the command names is raised;
 * then the pump is owed and worked whole from its open note, and the SF
 * is lost (the owner's rule (e)): READY in the mode it had, nothing worked. */
static void TestSFLadderLikePump(int dt) {
    static const int guns[] = { WP_SHOTGUN, WP_G19 };
    int answers[2][3][4], g, phase, k;
    for (g = 0; g < 2; g++) for (phase = -1; phase <= 1; phase++) {
        int gun = guns[g], close, n = 0, *a = answers[g][phase + 1];
        held_t h;
        if (gun == WP_G19) {
            G19Reset(dt);
            h.gun = gun; h.dt = dt;
            G19Select(dt, ASEQ_SELECT_AUTO);
            close = Commands(Note(gun, ASEQ_SELECT_AUTO, WNOTE_BOLT_CLOSED), dt);
        } else {
            h = Held(gun, dt);
            HeldShot(&h);
            move.cmd.buttons = 0;
            close = h.F + 1 + Commands(h.close - h.open, dt);
        }
        HeldTo(&h, &n, close + phase - 1);
        CHECK(ps.weaponstate == WEAPON_BOLTING && ps.weapon == gun);
        HeldGrab(&h, &n);
        a[0] = ps.weaponstate == WEAPON_LADDER && ps.weaponTime == 0 && !Holstering();
        a[1] = ps.weaponstate == WEAPON_DROPPING && Holstering() && ps.weaponTime == BG_LADDER_DROP_TIME;
        a[2] = gun == WP_G19 ? G19Auto() : !Owed(gun);
        CHECK(Attached() && ps.weapon == gun && a[0] == (phase == 0) && a[1] == (phase != 0) && a[2] == (phase > 0));
        for (k = 0; k < Commands(BG_LADDER_DROP_TIME, dt) && ps.weaponstate != WEAPON_LADDER; k++) HeldTo(&h, &n, n + 1);
        CHECK(Attached() && ps.weaponstate == WEAPON_LADDER && ps.weapon == gun);
        HeldJump(&h, &n);
        for (k = 0; k < 1000 && !(ps.weapon == gun && ps.weaponstate == WEAPON_READY); k++) HeldTo(&h, &n, n + 1);
        CHECK(ps.weapon == gun && ps.weaponstate == WEAPON_READY);
        HeldTo(&h, &n, n + 1);
        a[3] = ps.weaponstate == WEAPON_BOLTING;
        if (gun == WP_G19) {
            CHECK(!a[3] && ps.weaponstate == WEAPON_READY && G19Auto() == (phase > 0));
        } else {
            CHECK(a[3] == (phase <= 0));
            if (a[3]) CHECK(ps.weaponAnimTime == h.open && Owed(gun));
        }
        CHECK(!fired[gun] || gun != WP_G19);
    }
    /* side by side: the same commands; only what is owed differs, by rule (e) */
    for (phase = 0; phase < 3; phase++) {
        CHECK(answers[0][phase][0] == answers[1][phase][0] && answers[0][phase][1] == answers[1][phase][1]);
        CHECK(answers[0][phase][2] == answers[1][phase][2]);
    }
}
/* MW2's reload that takes its gun's action delay: +reload pressed on the
 * command the pump's or bolt's close note crosses (C) begins a reload that pays
 * the action there and arms its first round the action's delay early
 * (0x576850): that round's command (D) is a delay command, so a ladder grabbed
 * on it finishes its holster at once (MW2's path A, 0x579474 -> 0x57928C): the
 * hands are empty on D, the round is lost and the action stays paid. Grabbed a
 * command earlier, the holster runs its own time and nothing is loaded either.
 * Every command from the tables: the reload's first segment (a magazine's loop
 * where it has no start), its first round, and the action's delay. */
static void TestGrabOnTheReloadsDelay(int dt) {
    static const int guns[] = { WP_SHOTGUN, WP_M40A3 };
    int g, early;
    for (g = 0; g < 2; g++) for (early = 0; early < 2; early++) {
        held_t h = Held(guns[g], dt);
        int first = BG_WeaponReloadSegLength(h.gun, RSEQ_START) > 0 ? RSEQ_START : RSEQ_LOOP;
        int round = Note(h.gun, first, WNOTE_MAG_IN), bolt = h.close - h.open, t, c, d, n = 0, ammo;
        HeldShot(&h);
        move.cmd.buttons = 0;
        c = h.F + 1 + Commands(bolt, dt);
        HeldTo(&h, &n, c - 1);
        CHECK(ps.weaponstate == WEAPON_BOLTING && Owed(h.gun));
        move.cmd.buttons = BUTTON_RELOAD; QuickTick(dt); ++n; move.cmd.buttons = 0;
        CHECK(n == c && ps.weaponstate == WEAPON_RELOADING && (ps.weapFlags & PWF_RELOAD_TOOK_DELAY) && !Owed(h.gun));
        ammo = ps.ammo[h.gun];
        t = round - (bolt < round ? bolt : 1);
        d = c + Commands(BG_ReloadTime(&ps, t > 1 ? t : 1), dt);
        CHECK(d > c + 1);
        HeldTo(&h, &n, d - 1 - early);
        CHECK(ps.weaponstate == WEAPON_RELOADING && ps.ammo[h.gun] == ammo);
        HeldGrab(&h, &n);
        if (!early) {
            CHECK(ps.weaponstate == WEAPON_LADDER && !Holstering() && ps.weapon == h.gun);
        } else {
            CHECK(ps.weaponstate == WEAPON_DROPPING && Holstering() && ps.weaponTime == BG_LADDER_DROP_TIME);
            HeldTo(&h, &n, n + Commands(BG_LADDER_DROP_TIME, dt));
            CHECK(ps.weaponstate == WEAPON_LADDER);
        }
        CHECK(ps.ammo[h.gun] == ammo && !Owed(h.gun) && fired[h.gun] == 1);
    }
}
/* The lock needs a round in the clip (0x578AD0-0x578AE1). The SPAS's last
 * round fired and the trigger never let go: the dry fire keeps the gun up on
 * the ladder until its time runs out (MW2's gate, 0x578C31), then the holster
 * runs out its own time whatever the trigger. Its last millisecond, where a
 * command lands on it (33ms: 100 - 3 * 33), is no hang, in pmove or in the
 * picture (BG_LadderHolsterDown), and the hands are empty on the next. */
static void TestEmptyClipHolster(int dt) {
    held_t h = Held(WP_SHOTGUN, dt);
    int n = 0, k, landed = 0;
    HeldReset(h.gun, dt);
    ps.ammo[h.gun] = 1; ps.ammoReserve[h.gun] = 0;     /* down to its last round */
    move.cmd.buttons = BUTTON_ATTACK; QuickTick(dt);
    CHECK(fired[h.gun] == 1 && ps.ammo[h.gun] == 0 && ps.weaponShotCount == 1);
    HeldTo(&h, &n, Commands(1500, dt));
    CHECK(ps.weaponstate == WEAPON_FIRING && BG_DryFiring(&ps) && ps.weaponShotCount == 1 && fired[h.gun] == 1);
    HeldGrab(&h, &n);
    for (k = 0; k < Commands(700, dt) && !Holstering(); k++) {
        CHECK(Attached() && ps.weaponstate == WEAPON_FIRING && ps.weaponTime > 0);
        HeldTo(&h, &n, n + 1);
    }
    CHECK(Attached() && ps.weaponstate == WEAPON_DROPPING && Holstering() && ps.weaponTime == BG_LADDER_DROP_TIME);
    for (k = 1; k < h.H; k++) {
        HeldTo(&h, &n, n + 1);
        CHECK(ps.weaponstate == WEAPON_DROPPING && Holstering() && ps.weaponTime == BG_LADDER_DROP_TIME - k * dt);
        CHECK((ps.weaponAction & WA_ATTACK_HELD) && ps.weaponShotCount == 1 && !ps.ammo[h.gun]);
        CHECK(!BG_LadderHolsterDown(&ps));
        if (ps.weaponTime == 1) landed = 1;
    }
    CHECK(landed == ((BG_LADDER_DROP_TIME - 1) % dt == 0));
    HeldTo(&h, &n, n + 1);
    CHECK(Attached() && ps.weapon == h.gun && ps.weaponstate == WEAPON_LADDER && ps.weaponTime == 0 && fired[h.gun] == 1);
    move.cmd.buttons = 0;
}
/* This test pinned Peace's old ladder holster, which took no lock, finished on
 * its time with the trigger held and cost the whole raise on leaving. It now
 * pins MW2's: the SPAS, the M300 and the Masterkey, Single Shot in MW2's
 * files, the pull spent and the trigger never let go. Held on the ladder for
 * no time, for 3 seconds or for 10, the gun is back on the jump's command. */
static void TestHeldTriggerHolster(int dt) {
    const int guns[] = { WP_SHOTGUN, WP_M40A3, WP_MASTERKEY };
    const int holds[] = { 0, 3000, 10000 };
    int g, k, where;
    for (g = 0; g < ARRAY_LEN(guns); g++) {
        CHECK(BG_WeaponFireType(guns[g]) == BG_FIRE_SINGLESHOT);
        for (k = 0; k < ARRAY_LEN(holds); k++) {
            HeldAfterAction(guns[g], dt, holds[k], OFF_JUMP_HELD);
            HeldGrabDuring(guns[g], dt, 0, holds[k]);
        }
        HeldAfterAction(guns[g], dt, 500, OFF_LET_GO_ON_LADDER);
        HeldAfterAction(guns[g], dt, 500, OFF_LET_GO_ON_JUMP);
        HeldAfterAction(guns[g], dt, 0, OFF_JUMP_IN_HOLSTER);
        for (where = 1; where <= 4; where++) HeldGrabDuring(guns[g], dt, where, 3000);
    }
    TestFullAutoLadder(dt);
    TestLadderLeftInHolster(dt);
    TestHeldTopExit(dt);
    TestLadderLeavingCommand(dt);
    TestSwapDropOnLadder(dt);
    TestSwapDropBurst(dt);
    TestEmptyClipHolster(dt);
    TestG19Ladder(dt);
    TestSFLadderLikePump(dt);
    TestHeldPredictionReplay(dt);
}
int main(void) {
    int checksum, i;
    const int steps[] = {8, 16, 33, 66};
    CM_LoadMap("assets/baseq3/maps/peace_ladder.bsp", qfalse, &checksum);
    CHECK(CM_NumInlineModels() == 1 && CM_NumClusters() == 1);
    for (i = 0; i < ARRAY_LEN(steps); i++) {
        TestGrabAndHang(steps[i]);
        TestTraverseAndExit(steps[i]);
        TestJump(steps[i]);
        TestLadderJumpHeight(steps[i]);
        TestLadderPush(steps[i]);
        TestOffhandGrab(steps[i]);
        TestHeldTriggerGrab(steps[i]);
        TestHeldTriggerHolster(steps[i]);
        TestHeldTriggerBurst(steps[i]);
        TestGrabOnTheReloadsDelay(steps[i]);
        TestBottomExit(steps[i]);
        TestPredictionReplay(steps[i]);
    }
    for (i = 0; i < 3; i++) {	/* 8, 16 and 33ms commands */
        TestLadderEndsSprint(steps[i]);
        TestJumpSprint(steps[i]);
    }
    TestWeaponOrdering();
    TestViewAndModes();
    TestLanding();
    TestStairs();
    TestAirStep();
    TestStepProgress();
    TestJumpStepCap();
    TestStepSlowdown();
    TestWaterJumpAndFlight();
    TestStepProjection();
    TestPlayerNotGround();
    TestJumpEndsTimers();
    TestCrouchedJump();
    TestStepRules();
    CHECK(pictureAsks > 0);
    for (i = 0; i < numAllocations; i++) free(allocations[i]);
    printf("PASS: ladder BSP collision, momentum, traversal, detach, yaw, push, offhand grabs, weapon ordering, prediction replay, steps and jumps (%d checks).\n", checks);
    return 0;
}
