/* MW2's auto melee end to end (owner's decision 4.1, cgame's third exception):
 * the real client command builder (cl_input.c's CL_CreateCmd: the mouse, the
 * pad's look, CL_AutoMelee and CL_SetAutoMelee; automelee_client.c), the real
 * cg_automelee.c over the cgame state a frame leaves (automelee_cgame.c), and
 * the real Pmove on every command, whose state is the next frame's predicted
 * state and snapshot (zero ping). Each frame, as the engine's: the frame's
 * console commands, the command built (asking cgame), the command run, the
 * cgame frame (the target lists). The world is a floor and the boxes a test
 * puts up; the other players are entities the test places.
 *
 * Every number is read from the cvars' defaults (cg_local.h's AIM_*), the
 * melee constants (BG_MELEE_*), the box rule and the FOV, and every
 * expectation is worked out here from MW2's rules (iw4x.exe, VA = file offset
 * + 0x400000), apart from the code: the target nearest the crosshair in range
 * and region (0x56A130), the kept target found anywhere on the screen list
 * (0x56A0F0), the distance less 30, truncated and held to 255 (0x56A461-
 * 0x56A4D2), the yaw as the codec's 16-bit angle (0x60E7D4), prone and
 * d <= 0 sending nothing, teammates, players behind, out of sight or dead
 * refused, a held press sending nothing, nothing frozen, in a killcam, a demo
 * or while following, the pull TARGETED -> UPDATING -> reset command by
 * command at aim_automelee_lerp per second (DiffTrack, 0x4FBCF0), reset too
 * when equipment cuts the knife in its draw (0x56A52E-0x56A542), the pad's
 * look held back and the mouse not (IW4x's), at 8, 16 and 33 ms frames.
 * Then the owner's stored lunge: a press Pmove refuses (in a raise, or aimed
 * through the M300's scope) keeps its target TARGETED, and the next fresh
 * press Pmove takes lunges toward it however far (255 at most) while it is
 * on the screen list; a target gone off the list is forgotten, and a plain
 * knife moves the state on so nothing stays stored. */
#include "../../code/qcommon/q_shared.h"
#include "../../code/game/bg_public.h"
#include "automelee_harness.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define NEAR(a, b, e) CHECK( fabs( (double)(a) - (double)(b) ) <= (e) )
void QDECL Com_DPrintf( const char *fmt, ... ) { (void)fmt; }
void QDECL Com_Error( int code, const char *fmt, ... ) {
	va_list a; (void)code; va_start( a, fmt ); vfprintf( stderr, fmt, a ); va_end( a ); exit( 1 );
}
/* the engine's Q_SnapVector rounds to nearest, as MW2's does */
void trap_SnapVector( float *v ) { v[0] = rintf( v[0] ); v[1] = rintf( v[1] ); v[2] = rintf( v[2] ); }

/* ---- the world: a floor at the feet (z 0) and up to four boxes ---- */
static vec3_t boxLo[4], boxHi[4];
static int boxes;
static void Sweep( trace_t *t, const vec3_t s, const vec3_t e, const vec3_t mins, const vec3_t maxs,
	const vec3_t lo, const vec3_t hi ) {
	static const vec3_t zero = { 0, 0, 0 };
	float enter = -1, leave = 1;
	vec3_t normal = { 0, 0, 0 }, a, b;
	int k;
	qboolean inside = qtrue;
	if ( !mins ) mins = zero;
	if ( !maxs ) maxs = zero;
	for ( k = 0; k < 3; k++ ) {
		a[k] = lo[k] - maxs[k]; b[k] = hi[k] - mins[k];
		if ( !( s[k] > a[k] && s[k] < b[k] ) ) inside = qfalse;
	}
	if ( inside ) {
		t->startsolid = qtrue; t->fraction = 0; t->entityNum = ENTITYNUM_WORLD; VectorClear( t->plane.normal );
		return;
	}
	for ( k = 0; k < 3; k++ ) {
		float d = e[k] - s[k], t0, t1, side = -1;
		if ( d == 0 ) { if ( s[k] <= a[k] || s[k] >= b[k] ) return; continue; }
		t0 = ( a[k] - s[k] ) / d; t1 = ( b[k] - s[k] ) / d;
		if ( t0 > t1 ) { float x = t0; t0 = t1; t1 = x; side = 1; }
		if ( t0 > enter ) { enter = t0; VectorClear( normal ); normal[k] = side; }
		if ( t1 < leave ) leave = t1;
		if ( enter >= leave ) return;
	}
	if ( enter < 0 || enter > 1 ) return;
	enter -= 0.125f / ( Distance( s, e ) > 1 ? Distance( s, e ) : 1 );	/* the engine's SURFACE_CLIP_EPSILON */
	if ( enter < 0 ) enter = 0;
	if ( enter < t->fraction ) {
		t->fraction = enter; VectorCopy( normal, t->plane.normal ); t->entityNum = ENTITYNUM_WORLD;
	}
}
void AmWorldTrace( trace_t *t, const vec3_t start, const vec3_t mins, const vec3_t maxs, const vec3_t end, int mask ) {
	static const vec3_t floorLo = { -100000, -100000, -1000 }, floorHi = { 100000, 100000, 0 };
	int i;
	memset( t, 0, sizeof( *t ) ); t->fraction = 1; t->entityNum = ENTITYNUM_NONE;
	if ( mask & CONTENTS_SOLID ) {
		Sweep( t, start, end, mins, maxs, floorLo, floorHi );
		for ( i = 0; i < boxes; i++ ) Sweep( t, start, end, mins, maxs, boxLo[i], boxHi[i] );
	}
	for ( i = 0; i < 3; i++ ) t->endpos[i] = start[i] + t->fraction * ( end[i] - start[i] );
}
static void ServerTrace( trace_t *t, const vec3_t start, const vec3_t mins, const vec3_t maxs, const vec3_t end,
	int pass, int mask ) {
	(void)pass; AmWorldTrace( t, start, mins, maxs, end, mask );
}
static int NoContents( const vec3_t p, int pass ) { (void)p; (void)pass; return 0; }

/* ---- the player, the others, and the frame ---- */
#define VIEWER 0
#define TARGET 1
#define OTHER 2
static playerState_t sv;
static usercmd_t cmd;
static amPlayer_t players[3];
static int numPlayers, now, frameMsec, snapFlags, hits;
static void Spawn( int team ) {
	bg_class_t loadout = *BG_Class( 0 );
	loadout.slot[SLOT_PRIMARY] = WP_SHOTGUN;	/* the SPAS */
	loadout.slot[SLOT_SECONDARY] = WP_M40A3;	/* the M300, scoped */
	loadout.attachments[SLOT_PRIMARY] = loadout.attachments[SLOT_SECONDARY] = 0;
	memset( &sv, 0, sizeof( sv ) );
	CHECK( BG_ValidateClass( &loadout ) );
	BG_ApplyClass( &sv, &loadout );
	sv.clientNum = VIEWER;
	sv.persistant[PERS_TEAM] = team;
	sv.stats[STAT_HEALTH] = sv.stats[STAT_MAX_HEALTH] = 100; sv.pm_type = PM_NORMAL;
	sv.origin[2] = -MINS_Z; sv.groundEntityNum = ENTITYNUM_WORLD; sv.gravity = DEFAULT_GRAVITY; sv.speed = BG_PLAYER_SPEED;
	sv.weapon = WP_SHOTGUN; sv.weaponstate = WEAPON_READY; sv.weaponAnimTime = -1; sv.commandTime = now;
	BG_SpawnStance( &sv );
}
/* another player standing at (x, y) on the floor, its eye the standing eye */
static void Place( int which, float x, float y, int team ) {
	amPlayer_t *p = &players[which - 1];
	memset( p, 0, sizeof( *p ) );
	p->number = which;
	VectorSet( p->origin, x, y, -MINS_Z );
	p->eye = DEFAULT_VIEWHEIGHT;
	p->team = team;
	p->inSnapshot = qtrue;
	if ( which > numPlayers ) numPlayers = which;
}
static void Move( int which, float x, float y ) { players[which - 1].origin[0] = x; players[which - 1].origin[1] = y; }
/* The viewer back where it started and looking where the test turned it,
 * after a lunge has moved it and the pull has turned it. */
static void Settle( void );
static float homePitch, homeYaw;
static void View( float pitch, float yaw ) { homePitch = pitch; homeYaw = yaw; AmClientSetView( pitch, yaw ); }
static void Home( void ) {
	VectorSet( sv.origin, 0, 0, -MINS_Z ); VectorClear( sv.velocity );
	AmClientSetView( homePitch, homeYaw );
	Settle();
}
static void Start( int msec ) {
	boxes = 0; numPlayers = 0; now = 100000; frameMsec = msec; snapFlags = 0; hits = 0;
	AmClientInit( qtrue );
	AmCgameInit();
	Spawn( TEAM_FREE );
	AmClientSetWeapon( BG_SlotCommand( &sv, SLOT_PRIMARY ) );
	View( 0, 0 );
}
static void Begin( void ) { now += frameMsec; AmClientBegin( frameMsec ); }
/* the frame's command: built (cgame answers from the last frame), run, then the cgame frame */
static void Frame( void ) {
	pmove_t pm;
	int seq = sv.eventSequence;
	AmClientSnap( sv.pm_flags, snapFlags );
	AmClientEnd( &cmd, now );
	memset( &pm, 0, sizeof( pm ) );
	pm.ps = &sv; pm.cmd = cmd; pm.trace = ServerTrace; pm.pointcontents = NoContents;
	pm.tracemask = MASK_PLAYERSOLID; pm.pmove_msec = 8;
	Pmove( &pm );
	for ( ; seq < sv.eventSequence; seq++ ) {
		if ( sv.events[seq & ( MAX_PS_EVENTS - 1 )] == EV_FIRE_WEAPON && sv.weapon == WP_KNIFE ) hits++;
	}
	AmCgameFrame( &sv, players, numPlayers );
}
static void Next( void ) { Begin(); Frame(); }
static void Settle( void ) { int i; for ( i = 0; i < 4 * 1000 / frameMsec; i++ ) Next(); }	/* everything at rest */
/* a knife press on the next frame, and the release on the one after */
static void Press( void ) { Begin(); AmClientCommand( "+melee" ); Frame(); }
static void Release( void ) { Begin(); AmClientCommand( "-melee" ); Frame(); }
static int Ceil( int ms, int msec ) { return ( ms + msec - 1 ) / msec; }
static float Eye( void ) { return sv.viewheight; }

/* ---- MW2's rules, worked out apart from the code ---- */
/* the lunge for a target D away, feet to feet: D - 30 truncated, 0 at or under 0, 255 at most */
static int HandDist( float D ) {
	float d = (float)sqrt( (double)( D * D ) ) - BG_MELEE_CHARGE_TARGET_GAP;
	if ( !( d > 0 ) ) return 0;
	return d > BG_MELEE_CHARGE_DIST_MAX ? BG_MELEE_CHARGE_DIST_MAX : (int)d;
}
/* the yaw to (dx, dy), as the 16-bit angle MW2's codec rounds it to */
static int HandYaw16( double dx, double dy ) {
	double deg = atan2( dy, dx ) * 180.0 / M_PI;
	if ( deg < 0 ) deg += 360.0;
	return (int)floor( deg * 65536.0 / 360.0 + 0.5 ) & 0xFFFF;
}
/* DiffTrack: the step closes rate * dt of what is left, the goal once it
 * would pass it or the gap is 0.001 or less */
static float HandTrack( float goal, float cur, int msec ) {
	float d = goal - cur, step = d * (float)AmDefaultLerp() * ( msec * 0.001f );
	if ( fabs( d ) <= 0.001f ) return goal;
	return fabs( step ) <= fabs( d ) ? cur + step : goal;
}
/* A target box's nearest edge to the crosshair, across the screen: the
 * column AIM_TARGET_SENTIENT_RADIUS about a target at (x, -y), y > 0, to the
 * right of a viewer at the origin looking along +x, an eye at its height. Its
 * nearest corner is (x + r, -y + r): MW2's clip x there, with its projection's
 * 1 - 2^-11 (0x4AC130), against the region's half width, the virtual 320 of
 * a 640-wide 4:3 view times the FOV scale (0x569A09). */
static double HandClipNear( float x, float y ) {
	float tanX, tanY, r = AmDefaultRadius();
	AmCgameProjection( &tanX, &tanY );
	return 0.99951171875 * ( y - r ) / ( ( x + r ) * tanX );
}
static double HandRegion( void ) {
	return (double)AmDefaultRegionWidth() / 640.0 * AmCgameFovScaleInv();
}
/* The same up the screen: a box straight ahead x away, `rise` above the eye at
 * its feet (or, below it, its top `rise` under the eye) has its nearest corner
 * on its far side, x + r ahead: MW2's clip y there (0x4AC130) against the
 * region's half height, the virtual 240 of a 480-high view times the FOV
 * scale (0x569A33). */
static double HandClipNearUp( float x, float rise ) {
	float tanX, tanY, r = AmDefaultRadius();
	AmCgameProjection( &tanX, &tanY );
	return 0.99951171875 * rise / ( ( x + r ) * tanY );
}
static double HandRegionUp( void ) {
	return (double)AmDefaultRegionHeight() / 480.0 * AmCgameFovScaleInv();
}

/* ---- the auto melee's choice ---- */
static const int rates[] = { 8, 16, 33 };

/* A fresh press with targets placed: what the press command carries. Pmove
 * takes the knife and lunges, so the viewer goes home after. */
static void Choose( int *dist, int *yaw16 ) {
	Press(); *dist = cmd.meleeChargeDist; *yaw16 = cmd.meleeChargeYaw;
	Release();
	Settle();
	Home();
}

static void TestChoice( void ) {
	int r, dist, yaw16;
	for ( r = 0; r < 3; r++ ) {
		float range = AmDefaultRange();
		/* the target nearest the crosshair, not the nearest in space: A off to
		 * the side and nearer, B straight ahead */
		Start( rates[r] ); Settle();
		Place( TARGET, 60, -25, TEAM_FREE ); Place( OTHER, 100, 0, TEAM_FREE ); Settle();
		CHECK( 0.99951171875 * ( 25 - AmDefaultRadius() ) / ( 70 * tan( AmCgameFovDefault() * M_PI / 360 ) ) < HandRegion() );
		Choose( &dist, &yaw16 );
		CHECK( dist == HandDist( 100 ) && yaw16 == HandYaw16( 100, 0 ) );
		Move( OTHER, 60, 80 ); Settle();	/* B off the crosshair, A on its side but nearer it */
		CHECK( 0.99951171875 * ( 80 - AmDefaultRadius() ) / ( 70 * tan( AmCgameFovDefault() * M_PI / 360 ) ) > HandRegion() );
		Choose( &dist, &yaw16 );
		CHECK( dist == HandDist( sqrtf( 60 * 60 + 25 * 25 ) ) && yaw16 == HandYaw16( 60, -25 ) );

		/* range: a target at exactly aim_automelee_range is taken, one past it not */
		Start( rates[r] ); Settle();
		Place( TARGET, range, 0, TEAM_FREE ); Settle();
		Choose( &dist, &yaw16 );
		CHECK( dist == HandDist( range ) && dist == (int)range - BG_MELEE_CHARGE_TARGET_GAP && yaw16 == 0 );
		Move( TARGET, range + 0.5f, 0 ); Settle();
		Choose( &dist, &yaw16 ); CHECK( dist == 0 && yaw16 == 0 );
		/* the truncation: 100.75 away lunges 70 */
		Move( TARGET, 100.75f, 0 ); Settle();
		Choose( &dist, &yaw16 ); CHECK( dist == 70 && dist == HandDist( 100.75f ) );
		/* d <= 0: at 30 or nearer nothing is sent */
		Move( TARGET, BG_MELEE_CHARGE_TARGET_GAP, 0 ); Settle();
		Choose( &dist, &yaw16 ); CHECK( dist == 0 && yaw16 == 0 );
		Move( TARGET, BG_MELEE_CHARGE_TARGET_GAP + 1, 0 ); Settle();
		Choose( &dist, &yaw16 ); CHECK( dist == 1 );
		/* the yaw's rounding: a fraction over a half goes up, under it down */
		{
			double up = ( 1000 + 0.6 ) * 360.0 / 65536.0 * M_PI / 180.0, down = ( 1000 + 0.4 ) * 360.0 / 65536.0 * M_PI / 180.0;
			Move( TARGET, (float)( 100 * cos( up ) ), (float)( 100 * sin( up ) ) ); Settle();
			Choose( &dist, &yaw16 ); CHECK( yaw16 == 1001 && yaw16 == HandYaw16( 100 * cos( up ), 100 * sin( up ) ) );
			Move( TARGET, (float)( 100 * cos( down ) ), (float)( 100 * sin( down ) ) ); Settle();
			Choose( &dist, &yaw16 ); CHECK( yaw16 == 1000 );
			/* behind and to the right: 0x10000 less the angle */
			Move( TARGET, -10, -60 ); View( 0, -100 ); Settle();
			Choose( &dist, &yaw16 ); CHECK( yaw16 == HandYaw16( -10, -60 ) && yaw16 > 0x8000 );
			View( 0, 0 ); Settle();
		}
	}
}

/* The region, at the hip and zoomed: a box whose nearest edge is half a unit
 * inside it is taken, half a unit outside not. MW2's region keeps its
 * angular size when zoomed (its FOV scale), so the edge is the same place. */
static void TestRegion( void ) {
	int r, zoom, dist, yaw16;
	for ( r = 0; r < 3; r++ ) for ( zoom = 0; zoom < 2; zoom++ ) {
		float x = 100, y, lo = AmDefaultRadius(), hi = 100;
		Start( rates[r] );
		AmCgameView( zoom ? 50 : AmCgameFovDefault(), 640, 480, qfalse );
		Settle();
		Place( TARGET, x, -60, TEAM_FREE ); Settle();
		/* the edge, found by halving MW2's own test */
		while ( hi - lo > 0.01f ) {
			y = ( lo + hi ) / 2;
			if ( HandClipNear( x, y ) <= HandRegion() ) lo = y; else hi = y;
		}
		CHECK( sqrtf( x * x + hi * hi ) < AmDefaultRange() );	/* in range either way */
		Move( TARGET, x, -( lo - 0.5f ) ); Settle();
		Choose( &dist, &yaw16 ); CHECK( dist == HandDist( sqrtf( x * x + ( lo - 0.5f ) * ( lo - 0.5f ) ) ) && dist > 0 );
		Move( TARGET, x, -( hi + 0.5f ) ); Settle();
		Choose( &dist, &yaw16 ); CHECK( dist == 0 );
		printf( "region edge at %2i ms, %s: %.2f units to the side of a target 100 ahead\n", rates[r], zoom ? "zoomed" : "hip   ", lo );
	}
	/* and up and down the screen (0x56A18D-0x56A1B8): a target straight ahead
	 * raised until its feet are at the region's top edge, or sunk until its
	 * top is at its bottom edge, half a unit inside taken, half outside not */
	for ( r = 0; r < 3; r++ ) for ( zoom = 0; zoom < 2; zoom++ ) {
		int below;
		for ( below = 0; below < 2; below++ ) {
			float x = 60, lo = 0, hi = 100, rise, eyeZ;
			Start( rates[r] );
			AmCgameView( zoom ? 50 : AmCgameFovDefault(), 640, 480, qfalse );
			Settle();
			eyeZ = -MINS_Z + Eye();	/* the viewer's eye over the floor, the target's top over its feet */
			while ( hi - lo > 0.01f ) {
				rise = ( lo + hi ) / 2;
				if ( HandClipNearUp( x, rise ) <= HandRegionUp() ) lo = rise; else hi = rise;
			}
			for ( rise = lo - 0.5f; rise <= hi + 0.5f + 0.01f; rise += hi - lo + 1.0f ) {
				/* above: the feet `rise` over the eye; below: the top `rise` under it */
				float dz = below ? -rise : eyeZ + rise, D = sqrtf( x * x + dz * dz );
				Place( TARGET, x, 0, TEAM_FREE ); players[0].origin[2] += dz; Settle();
				CHECK( D <= AmDefaultRange() && HandDist( D ) > 0 );	/* in range either way */
				Choose( &dist, &yaw16 );
				CHECK( dist == ( rise < lo ? HandDist( D ) : 0 ) );
			}
			if ( !below ) printf( "region's top edge at %2i ms, %s: the feet %.2f over the eye of a target 60 ahead\n",
				rates[r], zoom ? "zoomed" : "hip   ", lo );
		}
	}
}

/* Who is refused, and when nothing at all runs. */
static void TestRefused( void ) {
	int r, dist, yaw16, calls;
	for ( r = 0; r < 3; r++ ) {
		/* a teammate in a team game; the other team is taken */
		Start( rates[r] ); Spawn( TEAM_RED ); Settle();
		Place( TARGET, 100, 0, TEAM_RED ); Settle();
		Choose( &dist, &yaw16 ); CHECK( dist == 0 );
		players[0].team = TEAM_BLUE; Settle();
		Choose( &dist, &yaw16 ); CHECK( dist == HandDist( 100 ) );
		/* behind the view plane by more than the radius (in range, and turned to, it is taken) */
		Start( rates[r] ); Settle();
		Place( TARGET, -( AmDefaultRadius() + 1.0f ) - 60, 0, TEAM_FREE ); Settle();
		Choose( &dist, &yaw16 ); CHECK( dist == 0 );
		View( 0, 180 ); Settle();
		Choose( &dist, &yaw16 ); CHECK( dist == HandDist( AmDefaultRadius() + 1.0f + 60 ) && yaw16 == HandYaw16( -1, 0 ) );
		View( 0, 0 ); Settle();
		/* beside the viewer, in range but off the screen: its corners behind
		 * the eye are left out (0x569BE5-0x569BE8), and those in front are
		 * far off to the side */
		Start( rates[r] ); Settle();
		Place( TARGET, 0, -40, TEAM_FREE ); Settle();
		Choose( &dist, &yaw16 ); CHECK( dist == 0 );
		/* In third person the camera is behind the player, so a target just
		 * behind the player can be on the screen; the view plane through the
		 * player's own origin refuses it, within the radius (0x56AE35-0x56AEAD).
		 * Kept from a refused press, it would be found anywhere on the screen
		 * list: it is not on it. */
		{
			float bx = -( AmDefaultRadius() + 1.0f ), by = -sqrtf( 31 * 31 - bx * bx ) - 0.1f;
			int k;
			Start( rates[r] ); Settle();
			Place( TARGET, 100, 0, TEAM_FREE ); Settle();
			AmClientSetWeapon( BG_SlotCommand( &sv, SLOT_SECONDARY ) );
			for ( k = 0; k < 400 && !( sv.weapon == WP_M40A3 && sv.weaponstate == WEAPON_RAISING ); k++ ) Next();
			Press(); Release();	/* refused in the raise: kept */
			Move( TARGET, bx, by ); AmCgameView( AmCgameFovDefault(), 640, 480, qtrue ); Settle();
			CHECK( HandDist( sqrtf( bx * bx + by * by ) ) > 0 );
			Choose( &dist, &yaw16 ); CHECK( dist == 0 );
			AmCgameView( AmCgameFovDefault(), 640, 480, qfalse ); Settle();
		}
		/* ... and one behind the player's view plane by less than the radius is
		 * on it, and found kept, out of the region as it is */
		{
			float bx = -( AmDefaultRadius() - 1.0f ), by = -sqrtf( 31 * 31 - bx * bx ) - 0.1f;
			int k;
			Start( rates[r] ); Settle();
			Place( TARGET, 100, 0, TEAM_FREE ); Settle();
			AmClientSetWeapon( BG_SlotCommand( &sv, SLOT_SECONDARY ) );
			for ( k = 0; k < 400 && !( sv.weapon == WP_M40A3 && sv.weaponstate == WEAPON_RAISING ); k++ ) Next();
			Press(); Release();	/* refused in the raise: kept */
			Move( TARGET, bx, by ); AmCgameView( AmCgameFovDefault(), 640, 480, qtrue ); Settle();
			Choose( &dist, &yaw16 );
			CHECK( dist == HandDist( sqrtf( bx * bx + by * by ) ) && dist > 0 && yaw16 == HandYaw16( bx, by ) );
			AmCgameView( AmCgameFovDefault(), 640, 480, qfalse ); Settle();
		}
		/* out of sight behind a wall, in sight over a low one */
		Start( rates[r] ); Settle();
		Place( TARGET, 100, 0, TEAM_FREE );
		VectorSet( boxLo[0], 50, -100, 0 ); VectorSet( boxHi[0], 52, 100, 200 ); boxes = 1; Settle();
		Choose( &dist, &yaw16 ); CHECK( dist == 0 );
		boxHi[0][2] = Eye() - MINS_Z - 1; Settle();	/* under the eyes */
		Choose( &dist, &yaw16 ); CHECK( dist == HandDist( 100 ) );
		boxes = 0;
		/* dead, and off the snapshot */
		players[0].eFlags = EF_DEAD; Settle();
		Choose( &dist, &yaw16 ); CHECK( dist == 0 );
		players[0].eFlags = 0; players[0].inSnapshot = qfalse; Settle();
		Choose( &dist, &yaw16 ); CHECK( dist == 0 );
		players[0].inSnapshot = qtrue; Settle();
		/* a held press is not a fresh one: only its first command carries the lunge */
		Press(); CHECK( cmd.meleeChargeDist == HandDist( 100 ) );
		Next(); CHECK( cmd.meleeChargeDist == 0 && ( cmd.buttons & BUTTON_MELEE ) );
		Release(); Settle(); Home();
		/* off: aim_automelee_enabled 0 */
		AmCgameEnabled( 0 ); Choose( &dist, &yaw16 ); CHECK( dist == 0 ); AmCgameEnabled( 1 );
		/* prone sends nothing (the view is still pulled: TestPull) */
		Begin(); AmClientCommand( "goprone" ); Frame(); Settle();
		CHECK( sv.pm_flags & PMF_PRONE );
		Choose( &dist, &yaw16 ); CHECK( dist == 0 );
		Begin(); AmClientCommand( "_peaceSetStance 0" ); Frame(); Settle();
		CHECK( !( sv.pm_flags & ( PMF_PRONE | PMF_DUCKED ) ) );
		Choose( &dist, &yaw16 ); CHECK( dist == HandDist( 100 ) );
		/* a demo or a killcam: cgame answers nothing */
		AmCgameGates( qtrue, qfalse ); Choose( &dist, &yaw16 ); CHECK( dist == 0 );
		AmCgameGates( qfalse, qtrue ); Choose( &dist, &yaw16 ); CHECK( dist == 0 );
		AmCgameGates( qfalse, qfalse );
		/* following: no targets at all (MW2's POF_FOLLOW) */
		sv.pm_flags |= PMF_FOLLOW; AmCgameFrame( &sv, players, numPlayers );
		Press(); CHECK( cmd.meleeChargeDist == 0 );
		sv.pm_flags &= ~PMF_FOLLOW; Release(); Settle();
		/* nor a target kept from the player's own life (a press refused in a
		 * raise): following a player whose knife is in its draw, cgame answers
		 * nothing, no pull and the pad's look free (the owner's scope: the
		 * player's own live view only; MW2's would pull) */
		{
			playerState_t followed;
			float yaw;
			int k;
			AmClientSetWeapon( BG_SlotCommand( &sv, SLOT_SECONDARY ) );
			for ( k = 0; k < 400 && !( sv.weapon == WP_M40A3 && sv.weaponstate == WEAPON_RAISING ); k++ ) Next();
			View( 0, 15 );
			Press(); CHECK( cmd.meleeChargeDist == HandDist( 100 ) && sv.weapon == WP_M40A3 );	/* refused: kept */
			Release();
			followed = sv;
			followed.pm_flags |= PMF_FOLLOW;
			followed.weapon = WP_KNIFE; followed.weaponstate = WEAPON_RAISING; followed.weaponAction = WA_MELEE;
			followed.weaponTime = BG_MELEE_DELAY;
			for ( k = 0; k < 4; k++ ) {
				AmCgameFrame( &followed, players, numPlayers );
				yaw = AmClientView( YAW );
				Begin(); AmClientEnd( &cmd, now );
				CHECK( !AmClientPulling() && cmd.meleeChargeDist == 0 );
				NEAR( AmClientView( YAW ), yaw, 1e-6 );
			}
			Begin(); AmClientStick( 32767 ); yaw = AmClientView( YAW ); AmClientEnd( &cmd, now ); AmClientStick( 0 );
			CHECK( fabs( AmClientView( YAW ) - yaw ) > 0.01f );
			/* back to the player's own life: the target was forgotten */
			AmCgameFrame( &sv, players, numPlayers ); View( 0, 0 ); Settle();
			Move( TARGET, 600, 0 ); Settle();
			Press(); CHECK( cmd.meleeChargeDist == 0 ); Release(); Settle(); Home();
			Move( TARGET, 100, 0 ); AmClientSetWeapon( BG_SlotCommand( &sv, SLOT_PRIMARY ) ); Settle();
		}
		/* frozen, or a killcam's snapshot: the client does not ask at all */
		calls = AmClientCgameCalls();
		snapFlags = SNAPFLAG_REPLAY; Press(); CHECK( cmd.meleeChargeDist == 0 && AmClientCgameCalls() == calls );
		Release(); snapFlags = 0; Settle();
		calls = AmClientCgameCalls();
		Begin(); AmClientSnap( PMF_FROZEN, 0 ); AmClientCommand( "+melee" ); AmClientEnd( &cmd, now );
		CHECK( cmd.meleeChargeDist == 0 && AmClientCgameCalls() == calls );
		/* MW2 skips everything frozen, the record of the last buttons too: the
		 * press held into the first command after is fresh to the auto melee,
		 * though not to Pmove, which reads the last command */
		Begin(); AmClientSnap( 0, 0 ); AmClientEnd( &cmd, now );
		CHECK( cmd.meleeChargeDist == HandDist( 100 ) && AmClientCgameCalls() == calls + 1 );
		Begin(); AmClientCommand( "-melee" ); AmClientEnd( &cmd, now );
		/* an empty hand (both slots empty): off */
		Start( rates[r] );
		sv.stats[STAT_SLOT_PRIMARY] = sv.stats[STAT_SLOT_SECONDARY] = WP_NONE; sv.stats[STAT_WEAPONS] = 0;
		sv.weapon = WP_NONE; AmClientSetWeapon( BG_SlotCommand( &sv, SLOT_PRIMARY ) ); Settle();
		Place( TARGET, 100, 0, TEAM_FREE ); Settle();
		CHECK( sv.weapon == WP_NONE );
		Press(); CHECK( cmd.meleeChargeDist == 0 && sv.meleeChargeDist == 0 );
		Release(); Settle(); CHECK( sv.weapon == WP_NONE );
	}
}

/* The pull: TARGETED on the press, UPDATING once the predicted state shows
 * the knife's draw, each command closing aim_automelee_lerp * dt of what is
 * left of the angle to the target's eye, reset once it shows the hit. The
 * pad's look waits meanwhile (from the command after the pull starts, as
 * IW4x reads the state before the auto melee runs); the mouse turns. */
static void TestPull( void ) {
	int r, k, way;
	for ( r = 0; r < 3; r++ ) for ( way = 0; way < 5; way++ ) {
		/* 0 plain, 1 the mouse turning too, 2 the stick, 3 prone, 4 third person */
		int msec = rates[r], steps = 0, delay;
		float trackYaw, trackPitch, viewYaw, viewPitch, yaw0 = 15, pitch0 = 10;
		Start( msec ); Settle();
		/* straight ahead along x at the eye's height, nearer than the gap: no
		 * lunge (the eye stays put, so the goal does too), the plain knife */
		Place( TARGET, BG_MELEE_CHARGE_TARGET_GAP - 5, 0, TEAM_FREE );
		if ( way == 3 ) { Begin(); AmClientCommand( "goprone" ); Frame(); Settle(); CHECK( sv.pm_flags & PMF_PRONE ); }
		if ( way == 4 ) AmCgameView( AmCgameFovDefault(), 640, 480, qtrue );
		AmClientSetView( pitch0, yaw0 ); Settle();
		trackYaw = sv.viewangles[YAW]; trackPitch = sv.viewangles[PITCH];
		delay = BG_MELEE_DELAY;
		Press();
		CHECK( cmd.meleeChargeDist == 0 && !AmClientPulling() );	/* TARGETED: no pull yet */
		CHECK( sv.weapon == WP_KNIFE && sv.weaponstate == WEAPON_RAISING );
		NEAR( AmClientView( YAW ), yaw0, 1e-6 ); NEAR( AmClientView( PITCH ), pitch0, 1e-6 );
		AmClientCommand( "-melee" );
		for ( k = 1; k <= Ceil( delay, msec ) + 1; k++ ) {
			/* the angles from the eye to the target's eye: straight ahead, and
			 * up as far as the eye is under it (prone's) */
			double rise = ( players[0].origin[2] + players[0].eye ) - ( sv.origin[2] + sv.viewheight );
			float goalYaw = 0, goalPitch = (float)( -atan2( rise, players[0].origin[0] - sv.origin[0] ) * 180.0 / M_PI );
			/* MW2 pulls 15 degrees less pitch in third person (0x56A325-0x56A343) */
			if ( way == 4 ) goalPitch -= 15;
			float newYaw, newPitch;
			int stickTurns;
			viewYaw = AmClientView( YAW ); viewPitch = AmClientView( PITCH );
			stickTurns = way == 2 && !AmClientPulling();
			Begin();
			if ( way == 1 ) AmClientMouse( 10 );
			if ( way == 2 ) AmClientStick( 32767 );
			Frame();
			if ( k <= Ceil( delay, msec ) ) {
				/* the predicted state the command was built against was the draw */
				newYaw = HandTrack( goalYaw, trackYaw, msec ); newPitch = HandTrack( goalPitch, trackPitch, msec );
				CHECK( AmClientPulling() );
				if ( way == 2 && stickTurns ) {
					CHECK( fabs( AmClientView( YAW ) - viewYaw - ( newYaw - trackYaw ) ) > 0.01f );	/* the stick turned */
				} else {
					NEAR( AmClientView( YAW ) - viewYaw - ( way == 1 ? -10 * AmClientMouseYawScale() : 0 ), newYaw - trackYaw, 2e-4 );
				}
				NEAR( AmClientView( PITCH ) - viewPitch, newPitch - trackPitch, 2e-4 );
				trackYaw = newYaw; trackPitch = newPitch; steps++;
			} else {
				/* the hit: the predicted state shows MELEE_FIRE, the pull resets */
				CHECK( !AmClientPulling() && sv.weaponstate == WEAPON_FIRING );
				if ( way != 2 ) NEAR( AmClientView( YAW ) - viewYaw, way == 1 ? -10 * AmClientMouseYawScale() : 0, 1e-5 );
				NEAR( AmClientView( PITCH ), viewPitch, 1e-6 );
			}
			if ( way == 2 ) AmClientStick( 0 );
		}
		CHECK( steps == Ceil( delay, msec ) && hits == 1 );
		/* the first step: 0.32 of what is left at 8ms, 0.64 at 16, all of it at 33 */
		if ( way == 0 ) {
			printf( "pull at %2i ms: %d steps over the knife's draw, the yaw %.4f from %.4f\n", msec, steps,
				AmClientView( YAW ), yaw0 );
		}
		/* once the hit has reset it, the stick turns again */
		Begin(); AmClientStick( 32767 ); viewYaw = AmClientView( YAW ); Frame(); AmClientStick( 0 );
		CHECK( fabs( AmClientView( YAW ) - viewYaw ) > 0.01f );
	}
}

/* Equipment cuts the knife in its draw: the predicted state is then neither
 * MELEE_INIT nor MELEE_END, so UPDATING resets (0x56A52E-0x56A542) on the
 * command after the frag's, the pull and the pad's wait with it, and the
 * next fresh press picks a target again. */
static void TestPullCut( void ) {
	int r;
	for ( r = 0; r < 3; r++ ) {
		float yaw;
		Start( rates[r] ); Settle();
		Place( TARGET, BG_MELEE_CHARGE_TARGET_GAP - 5, 0, TEAM_FREE );	/* no lunge: the plain knife */
		AmClientSetView( 0, 15 ); Settle();
		Press(); CHECK( sv.weapon == WP_KNIFE && sv.weaponstate == WEAPON_RAISING && !AmClientPulling() );
		AmClientCommand( "-melee" );
		/* the frag, on the draw's next command: that command pulls, built
		 * against the draw, and its Pmove cuts the knife */
		CHECK( rates[r] < BG_MELEE_DELAY );
		Begin(); AmClientCommand( "+lethal" ); Frame();
		CHECK( AmClientPulling() && ( sv.weaponAction & WA_TYPE_MASK ) == WA_LETHAL && hits == 0 );
		/* the next: reset, no pull, the stick turning again */
		yaw = AmClientView( YAW );
		Begin(); AmClientCommand( "-lethal" ); Frame();
		CHECK( !AmClientPulling() );
		NEAR( AmClientView( YAW ), yaw, 1e-6 );
		Begin(); AmClientStick( 32767 ); yaw = AmClientView( YAW ); Frame(); AmClientStick( 0 );
		CHECK( !AmClientPulling() && fabs( AmClientView( YAW ) - yaw ) > 0.01f );
		Settle(); CHECK( hits == 0 );
		/* a later press picks again */
		Move( TARGET, 100, 0 ); View( 0, 0 ); Settle();
		Press(); CHECK( cmd.meleeChargeDist == HandDist( 100 ) && sv.weapon == WP_KNIFE );
		Release(); Settle();
	}
}

/* A fresh press while the pull runs (UPDATING) picks nothing (0x56A3CB):
 * the knife's own press carried the lunge, the second carries none. */
static void TestPressInPull( void ) {
	int r;
	for ( r = 0; r < 3; r++ ) {
		Start( rates[r] ); Settle();
		Place( TARGET, 100, 0, TEAM_FREE ); Settle();
		Press(); CHECK( cmd.meleeChargeDist == HandDist( 100 ) && sv.weapon == WP_KNIFE );
		Release(); CHECK( AmClientPulling() );
		Press(); CHECK( cmd.meleeChargeDist == 0 && AmClientPulling() );
		Release(); Settle();
	}
}

/* The pull follows its target off the screen list while it is still a
 * player in the snapshot (0x56A28E-0x56A2C7), and resets once it is not. */
static void TestPullOffList( void ) {
	int r;
	for ( r = 0; r < 3; r++ ) {
		float yaw;
		Start( rates[r] ); Settle();
		Place( TARGET, 100, 0, TEAM_FREE ); View( 0, 15 ); Settle();
		Press(); CHECK( cmd.meleeChargeDist == HandDist( 100 ) );
		Release(); CHECK( AmClientPulling() );
		/* out of sight now: the next frame's list has no target */
		VectorSet( boxLo[0], 95, -100, 0 ); VectorSet( boxHi[0], 96, 100, 200 ); boxes = 1;
		Next(); CHECK( AmClientPulling() );
		yaw = AmClientView( YAW );
		/* still pulled toward it (at 33ms the first step already reached it) */
		Next(); CHECK( AmClientPulling() && ( AmClientView( YAW ) < yaw || rates[r] == 33 ) );
		/* out of the snapshot: the frame after drops it, the command after resets
		 * (at 8 and 16ms well before the hit's own reset) */
		players[0].inSnapshot = qfalse;
		Next();
		Next(); CHECK( !AmClientPulling() );
		CHECK( rates[r] == 33 || sv.weaponstate == WEAPON_RAISING );
		Settle();
	}
}

/* ---- the owner's stored lunge ---- */

/* MW2's PM_MeleeChargeStart and PM_MeleeChargeMove on level open ground, as
 * knife_lunge_test.c writes them out: the distance a lunge covers */
static double HandLungeDistance( int dist, int msec ) {
	float T = (float)( (double)( (float)dist > (float)BG_MELEE_RANGE ? BG_MELEE_CHARGE_DELAY : BG_MELEE_DELAY ) * (double)0.001f );
	float v = (float)( 2.0 * ( (double)(float)dist / (double)T ) ), ft = (float)( (double)msec * (double)0.001f );
	int time = (int)( (double)T * 1000.0 );
	double covered = 0;
	while ( time > 0 ) {
		float ns = (float)( (double)v - (double)v / ( (double)time * (double)0.001f ) * (double)ft ), ms;
		if ( ns < 0 ) ns = 0;
		ms = (float)( ( (double)v + (double)ns ) * 0.5 );
		covered += (double)( ft * ms );
		v = rintf( ns );
		time -= msec;
	}
	return covered;
}

/* The lunge the next press Pmove takes: its fields in the command and the
 * playerstate, the charge's times, and how far it goes. */
static void Lunge( int expectDist, int expectYaw16, const char *what ) {
	int msec = frameMsec, k, press;
	float x0 = sv.origin[0], y0 = sv.origin[1];
	double covered, want;
	hits = 0;
	Press();
	press = now;
	CHECK( cmd.meleeChargeDist == expectDist && cmd.meleeChargeYaw == expectYaw16 );
	CHECK( sv.weapon == WP_KNIFE && sv.meleeChargeDist == expectDist );
	CHECK( sv.meleeChargeYaw == SHORT2ANGLE( expectYaw16 ) );
	CHECK( sv.weaponDraw == ( expectDist > BG_MELEE_RANGE ? WDRAW_MELEE_CHARGE : WDRAW_NORMAL ) );
	AmClientCommand( "-melee" );
	for ( k = 1; k <= Ceil( expectDist > BG_MELEE_RANGE ? BG_MELEE_CHARGE_DELAY : BG_MELEE_DELAY, msec ); k++ ) {
		CHECK( hits == 0 );
		Next();
	}
	/* the hit on the command the lunge's last move is, the lunge over */
	CHECK( hits == 1 && sv.meleeChargeDist == 0 && sv.velocity[0] == 0 && sv.velocity[1] == 0 );
	covered = sqrt( ( sv.origin[0] - x0 ) * ( sv.origin[0] - x0 ) + ( sv.origin[1] - y0 ) * ( sv.origin[1] - y0 ) );
	want = HandLungeDistance( expectDist, msec );
	NEAR( covered, want, 0.05 );
	CHECK( covered >= expectDist - 0.05 );
	/* the knife is over a charge's time after the press */
	while ( sv.weapon == WP_KNIFE ) Next();
	CHECK( now - press >= ( expectDist > BG_MELEE_RANGE ? BG_MELEE_CHARGE_TIME : BG_MELEE_TIME ) &&
		now - press - msec < ( expectDist > BG_MELEE_RANGE ? BG_MELEE_CHARGE_TIME : BG_MELEE_TIME ) );
	printf( "stored lunge at %2i ms (%s): %d toward 0x%04x, %.2f units in %d commands\n", msec, what, expectDist,
		expectYaw16, covered, Ceil( expectDist > BG_MELEE_RANGE ? BG_MELEE_CHARGE_DELAY : BG_MELEE_DELAY, msec ) );
}

static void TestStoredLunge( void ) {
	int r, k, way;
	for ( r = 0; r < 3; r++ ) for ( way = 0; way < 2; way++ ) {
		int msec = rates[r];
		float far = 600;
		Start( msec ); Settle();
		Place( TARGET, 100, 0, TEAM_FREE ); Settle();
		if ( way == 0 ) {
			/* a press while the M300 comes up: Pmove refuses it (no knife in a raise) */
			AmClientSetWeapon( BG_SlotCommand( &sv, SLOT_SECONDARY ) );
			for ( k = 0; k < 400 && !( sv.weapon == WP_M40A3 && sv.weaponstate == WEAPON_RAISING ); k++ ) Next();
			CHECK( sv.weapon == WP_M40A3 && sv.weaponstate == WEAPON_RAISING && sv.weaponTime > 2 * msec );
		} else {
			/* a press aimed through the M300's scope: Pmove refuses it (no knife while scoped) */
			AmClientSetWeapon( BG_SlotCommand( &sv, SLOT_SECONDARY ) ); Settle();
			Begin(); AmClientCommand( "+ads" ); Frame(); Settle();
			CHECK( sv.weapon == WP_M40A3 && ( sv.pm_flags & PMF_ADS ) && BG_WeaponScopeOverlay( sv.weapon ) );
		}
		Press();
		/* the press carried the lunge, and Pmove took nothing */
		CHECK( cmd.meleeChargeDist == HandDist( 100 ) && sv.weapon == WP_M40A3 && sv.meleeChargeDist == 0 );
		Release();
		/* the target walks far away, still in sight and on the screen */
		for ( k = 1; k <= 50; k++ ) { Move( TARGET, 100 + ( far - 100 ) * k / 50, 0 ); Next(); }
		if ( way == 1 ) { Begin(); AmClientCommand( "-ads" ); Frame(); }
		Settle();
		CHECK( sv.weaponstate == WEAPON_READY && !( sv.pm_flags & PMF_ADS ) );
		/* nothing else in range: the search would find nothing; the kept target is still found */
		Lunge( HandDist( far ), HandYaw16( far, 0 ), way ? "after the scope" : "after the raise" );
		CHECK( HandDist( far ) == BG_MELEE_CHARGE_DIST_MAX );
		/* it moves the state on: the next press finds nothing */
		Settle();
		Press(); CHECK( cmd.meleeChargeDist == 0 ); Release(); Settle();
	}
	/* the same far target to one side of the crosshair, out of the region: the
	 * kept target is found anywhere on the screen list */
	for ( r = 0; r < 3; r++ ) {
		Start( rates[r] ); Settle();
		Place( TARGET, 100, 0, TEAM_FREE ); Settle();
		AmClientSetWeapon( BG_SlotCommand( &sv, SLOT_SECONDARY ) );
		for ( k = 0; k < 400 && !( sv.weapon == WP_M40A3 && sv.weaponstate == WEAPON_RAISING ); k++ ) Next();
		Press(); Release();
		Move( TARGET, 300, -150 ); Settle();
		CHECK( 0.99951171875 * ( 150 - AmDefaultRadius() ) / ( ( 300 + AmDefaultRadius() ) *
			tan( AmCgameFovDefault() * M_PI / 360 ) ) > HandRegion() );
		Lunge( HandDist( sqrtf( 300 * 300 + 150 * 150 ) ), HandYaw16( 300, -150 ), "off the crosshair" );
	}
	/* a kept target gone off the list is forgotten: the press searches in
	 * range and region again, and with nothing there sends nothing */
	for ( r = 0; r < 3; r++ ) for ( way = 0; way < 3; way++ ) {
		/* 0 behind a wall, 1 out of the snapshot, 2 off the screen */
		Start( rates[r] ); Settle();
		Place( TARGET, 100, 0, TEAM_FREE ); Settle();
		AmClientSetWeapon( BG_SlotCommand( &sv, SLOT_SECONDARY ) );
		for ( k = 0; k < 400 && !( sv.weapon == WP_M40A3 && sv.weaponstate == WEAPON_RAISING ); k++ ) Next();
		Press(); Release();
		Move( TARGET, 600, 0 );
		if ( way == 0 ) { VectorSet( boxLo[0], 300, -100, 0 ); VectorSet( boxHi[0], 302, 100, 200 ); boxes = 1; }
		if ( way == 1 ) players[0].inSnapshot = qfalse;
		if ( way == 2 ) Move( TARGET, 100, 600 );
		Settle();
		Press(); CHECK( cmd.meleeChargeDist == 0 && sv.weapon == WP_KNIFE && sv.meleeChargeDist == 0 ); Release(); Settle();
		/* with another in range, the search takes it */
		Start( rates[r] ); Settle();
		Place( TARGET, 100, 0, TEAM_FREE ); Settle();
		AmClientSetWeapon( BG_SlotCommand( &sv, SLOT_SECONDARY ) );
		for ( k = 0; k < 400 && !( sv.weapon == WP_M40A3 && sv.weaponstate == WEAPON_RAISING ); k++ ) Next();
		Press(); Release();
		Move( TARGET, 600, 0 ); Place( OTHER, 90, 5, TEAM_FREE );
		if ( way == 0 ) { VectorSet( boxLo[0], 300, -100, 0 ); VectorSet( boxHi[0], 302, 100, 200 ); boxes = 1; }
		if ( way == 1 ) players[0].inSnapshot = qfalse;
		if ( way == 2 ) Move( TARGET, 100, 600 );
		Settle();
		Lunge( HandDist( sqrtf( 90 * 90 + 5 * 5 ) ), HandYaw16( 90, 5 ), "the search after one forgotten" );
	}
	/* a plain knife Pmove takes moves the state on: TARGETED, UPDATING through
	 * the draw, reset at the hit; nothing stays stored */
	for ( r = 0; r < 3; r++ ) {
		Start( rates[r] ); Settle();
		Place( TARGET, 100, 0, TEAM_FREE ); Settle();
		Lunge( HandDist( 100 ), 0, "a plain knife's own" );
		Move( TARGET, 600, 0 ); Settle();
		Press(); CHECK( cmd.meleeChargeDist == 0 && sv.weapon == WP_KNIFE && sv.meleeChargeDist == 0 ); Release(); Settle();
	}
}

int main( void ) {
	TestChoice();
	TestRegion();
	TestRefused();
	TestPull();
	TestPullCut();
	TestPressInPull();
	TestPullOffList();
	TestStoredLunge();
	printf( "PASS: %i auto melee checks (the choice, the region, the refusals, the pull, the stored lunge)\n", checks );
	return 0;
}
