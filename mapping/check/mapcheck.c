/* mapcheck: Peace's map checker.
 *
 *   mapcheck [--gametype sd|ffa|tdm|all] [--map FILE.map] [--grid N] FILE.bsp
 *   mapcheck --timings FILE.json [--gametype sd|ffa|tdm] [--map FILE.map] [--grid N] FILE.bsp
 *
 * Loads a compiled map with the engine's own collision loader (cm_load.c,
 * cm_trace.c, cm_test.c, cm_patch.c) and drives the game's own player
 * movement (bg_pmove.c, bg_slidemove.c) against it, then checks every
 * entity the game would use the way the game uses it. Every rule below is
 * read from the game code and cites it; nothing is a style rule. The glue
 * that stands in for the engine (allocators, file reading, cvars) is the
 * one dev/tests/sd_map_test.c uses.
 *
 * Output, one line a finding, then a verdict:
 *   ERROR|WARN|OK <ent#> <classname> (<x> <y> <z>): [<gametypes>] <message>
 *   PASS (<n> checks)  |  FAIL (<e> errors, <w> warnings)
 * Exit 0 pass (warnings allowed), 1 fail, 2 the BSP cannot be loaded or the
 * command line is wrong.
 *
 * Entity numbers are the order of the BSP's entity lump, worldspawn 0. That
 * is not Radiant's numbering: q3map2 -game quake3 drops func_group (its
 * brushes go into the world) and group_info (map.cpp ParseMapEntity), every light* entity
 * (writebsp.cpp SetLightStyles) and misc_model, _decal and _skybox
 * (bspfile_abstract.cpp UnparseEntities). With --map the source .map is read,
 * the same entities are dropped from it, and when what is left matches the
 * BSP's entities one for one (classname and origin), the lines carry the
 * .map's numbers instead.
 *
 * What it checks, for the gametypes asked (default sd):
 *  - only entities the game spawns in that gametype (g_spawn.c:411-464);
 *  - spawn points the gametype uses: the player box fits where the server
 *    puts it, it lands on a floor and stands still there; spots that
 *    block each other (g_client.c, g_team.c);
 *  - items: the drop to the floor FinishSpawningItem does (g_items.c);
 *  - S&D: peace_bombsite as g_snd.c uses it (site keys, the floor the bomb
 *    rests on, a standing spot in reach and in sight of the site, of the
 *    planted bomb for the defuse and of the bomb returned to the first site),
 *    which team spawns where, and the counts;
 *  - ladder markers: an entity whose targetname starts with check_ladder,
 *    with an angle facing a ladder; a player walking that way from it must
 *    attach (PM_CheckLadder) and climb;
 *  - reachability, on the movement graph navgraph.c builds with the real
 *    Pmove: S&D sites from each side's starts and each start to every site,
 *    FFA/TDM spawns to one another both ways, and floor that can be entered
 *    but not left (a WARN).
 * Collision is the world plus the solid movers that sit still at round
 * start (func_static, a closed func_door, func_button, func_plat at rest).
 * Moving ones (func_train, func_rotating, func_bobbing, func_pendulum) and
 * other players are not part of it.
 *
 * --timings writes the movement graph of one gametype, each side's arrival
 * time everywhere and the routes (each replayed running and sprinting as one
 * continuous Pmove run) to a JSON file, and prints only the reachability
 * lines; peacemap.py timings turns it into a table and a picture. */
#include "../../code/game/bg_pmove.c"
#include "../../code/qcommon/cm_local.h"
#include <time.h>

static playerState_t ps;
static pmove_t move;

/* --- engine glue (as dev/tests/sd_map_test.c) ----------------------------- */
void QDECL Com_Printf( const char *fmt, ... ) { (void)fmt; }
void QDECL Com_DPrintf( const char *fmt, ... ) { (void)fmt; }
/* The collision loader reports a file it cannot use through Com_Error. */
void QDECL Com_Error( int level, const char *fmt, ... ) {
	va_list args;
	(void)level;
	fprintf( stderr, "mapcheck: cannot load the map: " );
	va_start( args, fmt ); vfprintf( stderr, fmt, args ); va_end( args );
	fprintf( stderr, "\n" );
	exit( 2 );
}
/* the engine rounds to nearest (Q_SnapVector), as MW2 does: never q_shared's
 * truncating SnapVector */
void trap_SnapVector( float *v ) { v[0] = rintf( v[0] ); v[1] = rintf( v[1] ); v[2] = rintf( v[2] ); }
/* The checker has no renderer or bot debug drawing. cm_patch.c's unused
 * CM_DrawDebugSurface calls this, and MSVC's linker resolves every external
 * of every object before /OPT:REF drops the function (as
 * dev/tests/ladder_test.c says), so it must exist. */
void BotDrawDebugPolygons( void (*drawPoly)( int, int, float * ), int value ) { (void)drawPoly; (void)value; }
#ifdef HUNK_DEBUG
void *Hunk_AllocDebug( int size, ha_pref preference, char *label, char *file, int line ) {
	(void)label; (void)file; (void)line; (void)preference;
	return calloc( 1, size );
}
#else
void *Hunk_Alloc( int size, ha_pref preference ) { (void)preference; return calloc( 1, size ); }
#endif
#ifdef ZONE_DEBUG
void *Z_MallocDebug( int size, char *label, char *file, int line ) {
	(void)label; (void)file; (void)line;
	return calloc( 1, size );
}
#else
void *Z_Malloc( int size ) { return calloc( 1, size ); }
#endif
void Z_Free( void *p ) { free( p ); }
void *Hunk_AllocateTempMemory( int size ) { return malloc( size ); }
void Hunk_FreeTempMemory( void *p ) { free( p ); }
/* A file that cannot be read returns -1 and no buffer; CM_LoadMap then
 * raises "Couldn't load" through Com_Error, as the engine does. */
long FS_ReadFile( const char *name, void **buffer ) {
	FILE *f = fopen( name, "rb" );
	long size;
	*buffer = NULL;
	if ( !f ) return -1;
	fseek( f, 0, SEEK_END ); size = ftell( f ); rewind( f );
	if ( size <= 0 ) { fclose( f ); return -1; }
	*buffer = malloc( size + 1 );
	if ( !*buffer || (long)fread( *buffer, 1, size, f ) != size ) {
		fclose( f ); free( *buffer ); *buffer = NULL;
		return -1;
	}
	((char *)*buffer)[size] = 0;
	fclose( f );
	return size;
}
void FS_FreeFile( void *buffer ) { free( buffer ); }
/* cm_noAreas 0, cm_noCurves 0, cm_playerCurveClip 1: the engine's defaults */
cvar_t *Cvar_Get( const char *name, const char *value, int flags ) {
	static cvar_t vars[8];
	static int count;
	cvar_t *v;
	(void)name; (void)flags;
	if ( count >= (int)ARRAY_LEN( vars ) ) count = (int)ARRAY_LEN( vars ) - 1;
	v = &vars[count++];
	v->integer = atoi( value ); v->value = (float)atof( value );
	return v;
}

/* --- numbers read from the game ------------------------------------------- */
#define MC_SPAWN_VARS        64    /* MAX_SPAWN_VARS, g_local.h:351 */
#define MC_SPAWN_VARS_CHARS  4096  /* MAX_SPAWN_VARS_CHARS, g_local.h:352 */
#define MC_KEEP_PAIRS        256   /* pairs kept per entity, to report the overflow */
#define MC_SPAWN_LIFT        9     /* origin[2] += 9: g_client.c:247,256,294,330; g_team.c:1028 */
#define MC_SPAWN_PUTDOWN     32    /* down[2] -= 32: g_client.c:1261 */
#define MC_LINK_EPSILON      1     /* SV_LinkEntity widens absmin/absmax by 1: sv_world.c:274 */
#define MC_ITEM_DROP         4096  /* g_items.c:1060 */
#define MC_BOMB_FLOOR        128   /* SND_ShowBomb's trace, g_snd.c:172 */
#define MC_BOMB_LIFT         0.5f  /* g_snd.c:175 */
#define MC_SITE_RADIUS_MIN   32    /* Com_Clamp(32, 160), g_snd.c:133 */
#define MC_SITE_RADIUS_MAX   160
#define MC_DEFUSE_RADIUS     72    /* SND_Near(ent, snd.bombOrigin, 72), g_snd.c:487 */
#define MC_PICKUP_RADIUS     48    /* SND_Near(..., snd.bombOrigin, 48), g_snd.c:736 */
#define MC_SND_DOC_STARTS    4     /* dev/SEARCH_AND_DESTROY.md:167-169: four or more a side */
/* how the checker searches; not game numbers */
#define MC_MSEC              8     /* one command at 125 fps */
#define MC_SETTLE_MS         3000
#define MC_GRID              8     /* spacing of the standing-spot search */
#define MC_VERIFY            16    /* nearest spots confirmed with the real Pmove */
#define MC_LADDER_REACH_MS   5000
#define MC_LADDER_CLIMB_MS   20000

static const vec3_t playerMins = { -PLAYER_WIDTH, -PLAYER_WIDTH, MINS_Z };	/* g_client.c:27-28 */
static const vec3_t playerMaxs = { PLAYER_WIDTH, PLAYER_WIDTH, DEFAULT_HEIGHT };
static const vec3_t itemMins = { -ITEM_RADIUS, -ITEM_RADIUS, -ITEM_RADIUS };	/* g_items.c:1043-1044 */
static const vec3_t itemMaxs = { ITEM_RADIUS, ITEM_RADIUS, ITEM_RADIUS };

/* gametypes the checker knows, and the names the "gametype" key is matched
 * against (gametypeNames, g_spawn.c:402, indexed by g_gametype) */
typedef struct { const char *cli; int gametype; } mcGametype_t;
static const mcGametype_t mcGametypes[] = {
	{ "sd", GT_SND }, { "ffa", GT_FFA }, { "tdm", GT_TEAM }
};
#define MC_NUM_GT ( (int)ARRAY_LEN( mcGametypes ) )
static const char *gametypeKeyNames[] = {
	"ffa", "tournament", "single", "team", "ctf", "oneflag", "obelisk", "harvester", "snd"
};

/* --- entities ------------------------------------------------------------- */
typedef struct {
	int num;			/* BSP entity lump order, worldspawn 0 */
	int label;			/* the number printed: num, or the .map's with --map */
	int numPairs, varChars;
	char *key[MC_KEEP_PAIRS], *value[MC_KEEP_PAIRS];
	/* G_ParseField's view (g_spawn.c:344-381): the last key wins */
	const char *classname, *targetname, *model;
	vec3_t origin, angles;
	int spawnflags;
	int present;		/* bit per mcGametypes[]: the game spawns it there */
	/* filled in by the checks */
	qboolean stood;		/* spawn point: where a player stands after spawning */
	vec3_t standAt;
} mcEnt_t;

static mcEnt_t *ents;
static int numEnts;
static const char *bspName;

static char *MC_CopyString( const char *s ) {
	char *c = malloc( strlen( s ) + 1 );
	strcpy( c, s );
	return c;
}

/* G_SpawnString: the first key that matches, case-insensitively (g_spawn.c:25-42) */
static const char *SpawnString( const mcEnt_t *e, const char *key, const char *def ) {
	int i;
	for ( i = 0; i < e->numPairs && i < MC_KEEP_PAIRS; i++ ) {
		if ( !Q_stricmp( key, e->key[i] ) ) return e->value[i];
	}
	return def;
}

/* --- report ----------------------------------------------------------------- */
typedef enum { MC_OK, MC_WARN, MC_ERROR } mcLevel_t;
typedef struct { int ent, seq, mask; mcLevel_t level; char *msg; } mcLine_t;
static mcLine_t *lines;
static int numLines, maxLines;
static int numChecks, numErrors, numWarnings;
static int selected;	/* bit per mcGametypes[] asked for */

static const char *Num( float f ) {
	static char buf[8][32];
	static int n;
	char *b = buf[n++ & 7];
	if ( fabs( f ) < 0.005f ) f = 0;	/* no "-0" */
	if ( f == (float)(int)f ) Com_sprintf( b, 32, "%i", (int)f );
	else {
		int len;
		Com_sprintf( b, 32, "%.2f", f );
		len = (int)strlen( b );
		while ( len > 0 && b[len - 1] == '0' ) b[--len] = 0;
		if ( len > 0 && b[len - 1] == '.' ) b[--len] = 0;
	}
	return b;
}

static const char *Vec( const vec3_t v ) {
	static char buf[4][100];
	static int n;
	char *b = buf[n++ & 3];
	Com_sprintf( b, 100, "%s %s %s", Num( v[0] ), Num( v[1] ), Num( v[2] ) );
	return b;
}

/* e NULL: the map as a whole, reported on worldspawn. gtMask 0: no tag. The
 * same finding for the same entity in several gametypes is one line. */
static void Report( mcLevel_t level, const mcEnt_t *e, int gtMask, const char *fmt, ... ) {
	char msg[2048];
	va_list args;
	int i, ent = e ? e->num : 0;

	va_start( args, fmt );
	Q_vsnprintf( msg, sizeof( msg ), fmt, args );
	va_end( args );
	for ( i = 0; i < numLines; i++ ) {
		if ( lines[i].ent == ent && lines[i].level == level && !strcmp( lines[i].msg, msg ) ) {
			lines[i].mask |= gtMask;
			return;
		}
	}
	if ( numLines == maxLines ) {
		maxLines = maxLines ? maxLines * 2 : 256;
		lines = realloc( lines, maxLines * sizeof( *lines ) );
	}
	lines[numLines].ent = ent;
	lines[numLines].seq = numLines;
	lines[numLines].level = level;
	lines[numLines].mask = gtMask;
	lines[numLines].msg = MC_CopyString( msg );
	numLines++;
}

static int QDECL CompareLines( const void *a, const void *b ) {
	const mcLine_t *x = a, *y = b;
	if ( x->ent != y->ent ) return x->ent - y->ent;
	return x->seq - y->seq;
}

/* ERROR|WARN|OK <ent#> <classname> (<x> <y> <z>): [<gametypes>] <message> */
static void PrintLines( void ) {
	static const char *names[] = { "OK", "WARN", "ERROR" };
	char tag[64];
	int i, gi;
	const mcEnt_t *at;

	if ( numLines ) qsort( lines, numLines, sizeof( *lines ), CompareLines );
	for ( i = 0; i < numLines; i++ ) {
		at = lines[i].ent < numEnts ? &ents[lines[i].ent] : NULL;
		tag[0] = 0;
		if ( lines[i].mask ) {
			Q_strcat( tag, sizeof( tag ), "[" );
			for ( gi = 0; gi < MC_NUM_GT; gi++ ) if ( lines[i].mask & ( 1 << gi ) ) {
				if ( tag[1] ) Q_strcat( tag, sizeof( tag ), "," );
				Q_strcat( tag, sizeof( tag ), mcGametypes[gi].cli );
			}
			Q_strcat( tag, sizeof( tag ), "] " );
		}
		printf( "%s %i %s (%s): %s%s\n", names[lines[i].level], at ? at->label : 0,
			at && at->classname[0] ? at->classname : "worldspawn", at ? Vec( at->origin ) : "0 0 0",
			tag, lines[i].msg );
		if ( lines[i].level == MC_ERROR ) numErrors++;
		else if ( lines[i].level == MC_WARN ) numWarnings++;
	}
}

/* --- parsing ---------------------------------------------------------------- */
static mcEnt_t *NewEntity( void ) {
	static int maxEnts;
	mcEnt_t *e;
	if ( numEnts == maxEnts ) {
		maxEnts = maxEnts ? maxEnts * 2 : 64;
		ents = realloc( ents, maxEnts * sizeof( *ents ) );
	}
	e = &ents[numEnts];
	memset( e, 0, sizeof( *e ) );
	e->num = e->label = numEnts++;
	e->classname = e->targetname = e->model = "";
	return e;
}

/* The game reads the entity string token by token with COM_Parse
 * (SV_GetEntityToken), in G_ParseSpawnVars (g_spawn.c:510-552). A malformed
 * lump is a G_Error there; q3map2 never writes one, so it is reported and the
 * rest is skipped. */
static void ParseEntities( char *p ) {
	char *tok, key[MAX_TOKEN_CHARS];
	mcEnt_t *e;
	for ( ;; ) {
		tok = COM_Parse( &p );
		if ( !tok[0] ) return;
		if ( tok[0] != '{' ) {
			Report( MC_ERROR, NULL, 0, "the entity lump has '%s' where '{' belongs: the game stops "
				"with G_Error (g_spawn.c:523) - recompile the map", tok );
			return;
		}
		e = NewEntity();
		for ( ;; ) {
			tok = COM_Parse( &p );
			if ( !tok[0] || tok[0] == '}' ) break;
			Q_strncpyz( key, tok, sizeof( key ) );
			tok = COM_Parse( &p );
			if ( !tok[0] || tok[0] == '}' ) {
				Report( MC_ERROR, e, 0, "the entity lump ends or closes inside a key/value pair: "
					"the game stops with G_Error (g_spawn.c:528-544) - recompile the map" );
				return;
			}
			if ( e->numPairs < MC_KEEP_PAIRS ) {
				e->key[e->numPairs] = MC_CopyString( key );
				e->value[e->numPairs] = MC_CopyString( tok );
			}
			e->numPairs++;
			e->varChars += (int)strlen( key ) + 1 + (int)strlen( tok ) + 1;
		}
	}
}

static void ParseFields( mcEnt_t *e ) {
	int i;
	vec3_t v;
	for ( i = 0; i < e->numPairs && i < MC_KEEP_PAIRS; i++ ) {
		const char *k = e->key[i], *val = e->value[i];
		if ( !Q_stricmp( k, "classname" ) ) e->classname = val;
		else if ( !Q_stricmp( k, "targetname" ) ) e->targetname = val;
		else if ( !Q_stricmp( k, "model" ) ) e->model = val;
		else if ( !Q_stricmp( k, "spawnflags" ) ) e->spawnflags = atoi( val );
		else if ( !Q_stricmp( k, "origin" ) || !Q_stricmp( k, "angles" ) ) {
			VectorClear( v );
			sscanf( val, "%f %f %f", &v[0], &v[1], &v[2] );
			if ( !Q_stricmp( k, "origin" ) ) VectorCopy( v, e->origin );
			else VectorCopy( v, e->angles );
		} else if ( !Q_stricmp( k, "angle" ) ) {	/* F_ANGLEHACK */
			VectorSet( e->angles, 0, (float)atof( val ), 0 );
		}
	}
}

/* G_SpawnGEntityFromSpawnVars (g_spawn.c:398-472): which entities the game
 * keeps in a gametype. Peace's game is the baseq3 build, so "notq3a" frees. */
static qboolean SpawnedIn( const mcEnt_t *e, int gametype ) {
	const char *value;
	if ( e->num == 0 ) return qtrue;
	if ( gametype >= GT_TEAM ) {
		if ( atoi( SpawnString( e, "notteam", "0" ) ) ) return qfalse;	/* g_spawn.c:421-427 */
	} else if ( atoi( SpawnString( e, "notfree", "0" ) ) ) return qfalse;	/* g_spawn.c:428-434 */
	if ( atoi( SpawnString( e, "notq3a", "0" ) ) ) return qfalse;			/* g_spawn.c:445-450 */
	value = SpawnString( e, "gametype", NULL );								/* g_spawn.c:453-464 */
	if ( value && !strstr( value, gametypeKeyNames[gametype] ) ) return qfalse;
	return qtrue;
}

/* G_CallSpawn matches classnames exactly (strcmp, g_spawn.c:280,288) */
static qboolean Is( const mcEnt_t *e, const char *classname ) {
	return !strcmp( e->classname, classname );
}

static const gitem_t *ItemFor( const mcEnt_t *e ) {
	const gitem_t *item;
	for ( item = bg_itemlist + 1; item->classname; item++ ) {	/* g_spawn.c:279-284 */
		if ( !strcmp( item->classname, e->classname ) ) return item;
	}
	return NULL;
}

/* --- collision: the world and the movers that stand still --------------- */
typedef struct { clipHandle_t h; vec3_t origin; int entityNum; } mcMover_t;
static mcMover_t *movers;
static int numMovers;

static clipHandle_t InlineModel( const mcEnt_t *e ) {
	int index;
	if ( e->model[0] != '*' ) return -1;
	index = atoi( e->model + 1 );
	if ( index <= 0 || index >= CM_NumInlineModels() ) return -1;
	return CM_InlineModel( index );
}

/* Whether a brush entity is solid at round start, and where (g_mover.c).
 * func_static: at its origin (1474-1478). func_door and func_button: at pos1,
 * the origin (InitMover, 760-767), unless a door has START_OPEN (988-994).
 * func_plat: at rest at pos1, height below its origin (1131-1143). */
static qboolean MoverAtRest( const mcEnt_t *e, vec3_t origin ) {
	clipHandle_t h = InlineModel( e );
	vec3_t mins, maxs;
	float height, lip;
	if ( h < 0 ) return qfalse;
	VectorCopy( e->origin, origin );
	if ( Is( e, "func_static" ) || Is( e, "func_button" ) ) return qtrue;
	if ( Is( e, "func_door" ) ) return !( e->spawnflags & 1 );
	if ( Is( e, "func_plat" ) ) {
		lip = (float)atof( SpawnString( e, "lip", "8" ) );
		CM_ModelBounds( h, mins, maxs );
		height = SpawnString( e, "height", NULL ) ? (float)atof( SpawnString( e, "height", "0" ) ) :
			( maxs[2] - mins[2] ) - lip;
		origin[2] -= height;
		return qtrue;
	}
	return qfalse;
}

static void SetMovers( int gi ) {
	int i;
	vec3_t origin;
	numMovers = 0;
	free( movers );
	movers = calloc( numEnts + 1, sizeof( *movers ) );
	for ( i = 1; i < numEnts; i++ ) {
		if ( !( ents[i].present & ( 1 << gi ) ) || !MoverAtRest( &ents[i], origin ) ) continue;
		movers[numMovers].h = InlineModel( &ents[i] );
		VectorCopy( origin, movers[numMovers].origin );
		movers[numMovers].entityNum = MAX_CLIENTS + i;
		numMovers++;
	}
}

/* Whether two gametypes keep the same solid movers (then one run of the
 * physics serves both). */
static qboolean SameMovers( int gi, int gj ) {
	int i;
	vec3_t origin;
	for ( i = 1; i < numEnts; i++ ) {
		if ( !MoverAtRest( &ents[i], origin ) ) continue;
		if ( !( ents[i].present & ( 1 << gi ) ) != !( ents[i].present & ( 1 << gj ) ) ) return qfalse;
	}
	return qtrue;
}

/* SV_Trace: the world, then every entity, keeping the nearest hit and any
 * start in solid (SV_ClipMoveToEntities, sv_world.c:565-583) */
static void Trace( trace_t *tr, const vec3_t start, const vec3_t mins, const vec3_t maxs,
		const vec3_t end, int pass, int mask ) {
	trace_t t;
	vec3_t lo, hi;
	int i;
	qboolean oldStart;
	(void)pass;
	VectorCopy( mins ? mins : vec3_origin, lo );
	VectorCopy( maxs ? maxs : vec3_origin, hi );
	CM_BoxTrace( tr, start, end, lo, hi, 0, mask, qfalse );
	tr->entityNum = tr->fraction != 1.0f ? ENTITYNUM_WORLD : ENTITYNUM_NONE;
	for ( i = 0; i < numMovers; i++ ) {
		CM_TransformedBoxTrace( &t, start, end, lo, hi, movers[i].h, mask,
			movers[i].origin, vec3_origin, qfalse );
		if ( t.allsolid ) {
			tr->allsolid = qtrue;
			t.entityNum = movers[i].entityNum;
		} else if ( t.startsolid ) {
			tr->startsolid = qtrue;
			t.entityNum = movers[i].entityNum;
		}
		if ( t.fraction < tr->fraction ) {
			oldStart = tr->startsolid;
			t.entityNum = movers[i].entityNum;
			*tr = t;
			tr->startsolid |= oldStart;
		}
	}
}

static int Contents( const vec3_t point, int pass ) {	/* SV_PointContents, sv_world.c:653-685 */
	int i, contents = CM_PointContents( point, 0 );
	(void)pass;
	for ( i = 0; i < numMovers; i++ ) {
		contents |= CM_TransformedPointContents( point, movers[i].h, movers[i].origin, vec3_origin );
	}
	return contents;
}

static qboolean BoxClear( const vec3_t at, const vec3_t mins, const vec3_t maxs, int mask ) {
	trace_t tr;
	Trace( &tr, at, mins, maxs, at, ENTITYNUM_NONE, mask );
	return !tr.startsolid && !tr.allsolid;
}

/* SND_Near's sight line: a point trace from the eye, MASK_SOLID, clear all
 * the way (g_snd.c:375-377) */
static qboolean Sees( const vec3_t eye, const vec3_t point ) {
	trace_t tr;
	Trace( &tr, eye, NULL, NULL, point, ENTITYNUM_NONE, MASK_SOLID );
	return !tr.startsolid && tr.fraction == 1.0f;
}

/* --- the real player movement -------------------------------------------- */
static void Reset( const vec3_t at ) {
	memset( &ps, 0, sizeof( ps ) );
	memset( &move, 0, sizeof( move ) );
	memset( &pml, 0, sizeof( pml ) );
	move.ps = &ps;
	move.cmd.weapon = ps.weapon = WP_SHOTGUN;
	move.trace = Trace; move.pointcontents = Contents;
	move.tracemask = MASK_PLAYERSOLID;
	ps.pm_type = PM_NORMAL;
	ps.speed = BG_PLAYER_SPEED; ps.gravity = DEFAULT_GRAVITY;
	ps.groundEntityNum = ENTITYNUM_NONE;
	ps.weaponstate = WEAPON_READY;
	ps.weaponAnimTime = -1;
	ps.stats[STAT_HEALTH] = ps.stats[STAT_MAX_HEALTH] = 100;
	ps.stats[STAT_WEAPONS] = 1 << WP_SHOTGUN;
	ps.stats[STAT_SLOT_PRIMARY] = WP_SHOTGUN;
	BG_SpawnStance( &ps );	/* ClientSpawn's standing eye, g_client.c:1275 */
	VectorCopy( at, ps.origin );
	pm = &move;
}

static void Run( int ms ) {
	while ( ms > 0 ) {
		move.cmd.serverTime = ps.commandTime + MC_MSEC;
		Pmove( &move );
		ms -= MC_MSEC;
	}
}

/* Until the player has been on the ground for 100ms straight (stock
 * PM_WalkMove's landing hop dies out in a bounce or two; see sd_map_test.c). */
static qboolean Settle( void ) {
	int t, grounded = 0;
	for ( t = 0; t < MC_SETTLE_MS; t += MC_MSEC ) {
		Run( MC_MSEC );
		grounded = ps.groundEntityNum != ENTITYNUM_NONE ? grounded + MC_MSEC : 0;
		if ( grounded >= 100 ) return qtrue;
	}
	return qfalse;
}

/* --- standing spots in reach of a point (SND_Near) ----------------------- */
typedef struct {
	int standing;		/* floors a standing player's origin is within reach on */
	int seeing;			/* ... whose standing eye also sees the point */
	qboolean found;		/* one of those confirmed by the real Pmove */
	vec3_t spot;
	float dist;
} mcReach_t;

typedef struct { vec3_t at; float dist; int seq; } mcSpot_t;

/* Nearest first; spots as near as each other in the order they were found,
 * so every C library's qsort gives the same order (glibc's merge sort keeps
 * it, MSVC's does not) and Windows reports the spot Linux does. */
static int QDECL CompareSpots( const void *a, const void *b ) {
	const mcSpot_t *x = a, *y = b;
	if ( x->dist != y->dist ) return x->dist < y->dist ? -1 : 1;
	return x->seq - y->seq;
}

/* Every place a standing player's box comes to rest within radius of point,
 * found by dropping the box down columns MC_GRID apart; then the nearest that
 * see the point from the standing eye are confirmed with the real Pmove:
 * standing still on the ground (G_SNDUse wants the ground, g_snd.c:508), still
 * within radius and in sight (SND_Near, g_snd.c:370-378). */
static void FindReach( const vec3_t point, float radius, mcReach_t *r ) {
	mcSpot_t *spots = NULL;
	int numSpots = 0, maxSpots = 0, i, steps;
	float dx, dy, z, bottom;
	vec3_t start, end, eye, d;
	trace_t tr;

	memset( r, 0, sizeof( *r ) );
	steps = (int)( radius / MC_GRID );
	for ( dx = (float)( -steps * MC_GRID ); dx <= radius; dx += MC_GRID ) {
		for ( dy = (float)( -steps * MC_GRID ); dy <= radius; dy += MC_GRID ) {
			if ( dx * dx + dy * dy > radius * radius ) continue;
			z = point[2] + radius;
			bottom = point[2] - radius - 1;
			while ( z > bottom ) {
				VectorSet( start, point[0] + dx, point[1] + dy, z );
				VectorSet( end, start[0], start[1], bottom );
				Trace( &tr, start, playerMins, playerMaxs, end, ENTITYNUM_NONE, MASK_PLAYERSOLID );
				if ( tr.startsolid || tr.allsolid ) { z -= MC_GRID; continue; }
				if ( tr.fraction == 1.0f ) break;
				if ( tr.plane.normal[2] >= MIN_WALK_NORMAL ) {
					VectorSubtract( tr.endpos, point, d );
					if ( VectorLength( d ) <= radius ) {
						r->standing++;
						VectorCopy( tr.endpos, eye );
						eye[2] += DEFAULT_VIEWHEIGHT;
						if ( Sees( eye, point ) ) {
							r->seeing++;
							if ( numSpots == maxSpots ) {
								maxSpots = maxSpots ? maxSpots * 2 : 256;
								spots = realloc( spots, maxSpots * sizeof( *spots ) );
							}
							VectorCopy( tr.endpos, spots[numSpots].at );
							spots[numSpots].dist = VectorLength( d );
							spots[numSpots].seq = numSpots;
							numSpots++;
						}
					}
				}
				/* on below this floor: the box's top under its surface */
				z = tr.endpos[2] + MINS_Z - DEFAULT_HEIGHT - 1;
			}
		}
	}
	if ( numSpots ) qsort( spots, numSpots, sizeof( *spots ), CompareSpots );
	for ( i = 0; i < numSpots && i < MC_VERIFY && !r->found; i++ ) {
		Reset( spots[i].at );
		if ( !Settle() ) continue;
		VectorSubtract( ps.origin, point, d );
		VectorCopy( ps.origin, eye );
		eye[2] += ps.viewheight;
		if ( VectorLength( d ) <= radius && Sees( eye, point ) ) {
			r->found = qtrue;
			VectorCopy( ps.origin, r->spot );
			r->dist = VectorLength( d );
		}
	}
	free( spots );
}

/* --- spawn points --------------------------------------------------------- */
enum { POOL_NONE, POOL_DM, POOL_RED, POOL_BLUE };

static int Pool( const mcEnt_t *e ) {
	/* info_player_start becomes info_player_deathmatch (g_client.c:54-57) */
	if ( Is( e, "info_player_deathmatch" ) || Is( e, "info_player_start" ) ) return POOL_DM;
	/* TEAM_BEGIN, the only state S&D spawns in (g_client.c:1129; g_team.c:975-981) */
	if ( Is( e, "team_CTF_redplayer" ) ) return POOL_RED;
	if ( Is( e, "team_CTF_blueplayer" ) ) return POOL_BLUE;
	return POOL_NONE;
}

static int CountIn( int gi, int pool ) {
	int i, n = 0;
	for ( i = 1; i < numEnts; i++ ) if ( ( ents[i].present & ( 1 << gi ) ) && Pool( &ents[i] ) == pool ) n++;
	return n;
}

static int CountClass( int gi, const char *classname ) {
	int i, n = 0;
	for ( i = 1; i < numEnts; i++ ) if ( ( ents[i].present & ( 1 << gi ) ) && Is( &ents[i], classname ) ) n++;
	return n;
}

/* The spawn points a gametype uses (ClientSpawn, g_client.c:1119-1148). S&D
 * uses the team starts; a team with none falls back to the deathmatch spots
 * (SelectCTFSpawnPoint, g_team.c:1018-1024). (A spectator on a map with no
 * intermission point takes a deathmatch spot's origin too, g_main.c:971-973,
 * but as a free-flying view: CheckCounts reports that.) FFA and TDM use the
 * deathmatch spots (GT_TEAM < GT_CTF). */
static qboolean PoolUsed( int gi, int pool ) {
	if ( pool == POOL_NONE ) return qfalse;
	if ( mcGametypes[gi].gametype >= GT_CTF ) {
		if ( pool != POOL_DM ) return qtrue;
		return !CountIn( gi, POOL_RED ) || !CountIn( gi, POOL_BLUE );
	}
	return pool == POOL_DM;
}

/* Where ClientSpawn puts a player for a spot at origin: lifted 9, then the
 * box traced down 32 onto whatever is below (g_client.c:1253-1266). 0: put
 * at *out; 1: the lifted box is in solid; 2: nothing within the 32 below. */
static int PutDown( const vec3_t origin, vec3_t out ) {
	vec3_t down;
	trace_t tr;
	VectorCopy( origin, out );
	out[2] += MC_SPAWN_LIFT;
	if ( !BoxClear( out, playerMins, playerMaxs, MASK_PLAYERSOLID ) ) return 1;
	VectorCopy( out, down );
	down[2] -= MC_SPAWN_PUTDOWN;
	Trace( &tr, out, playerMins, playerMaxs, down, ENTITYNUM_NONE, MASK_PLAYERSOLID );
	if ( tr.fraction == 1.0f ) return 2;
	VectorCopy( tr.endpos, out );
	return 0;
}

static void CheckSpawn( mcEnt_t *e, int mask ) {
	vec3_t start, d;
	int put;

	put = PutDown( e->origin, start );
	numChecks++;
	if ( put == 1 ) {
		Report( MC_ERROR, e, mask, "the player box (30 x 30 x 70, origin 24 above the feet) is in solid "
			"where the server puts it, 9 above the origin (g_client.c:256, g_team.c:1028, "
			"g_client.c:1253-1266): players spawn stuck - keep 15 units clear on every side, put the "
			"origin 24 above the floor with 46 clear above it" );
		return;
	}
	numChecks++;
	if ( put == 2 ) {
		Report( MC_ERROR, e, mask, "no floor within %i units below the origin: the server puts a spawn "
			"down at most %i after lifting it %i (g_client.c:1253-1266), so the player hangs in the air "
			"(frozen through the S&D countdown) and then falls - put the origin 24 above the floor",
			MC_SPAWN_PUTDOWN - MC_SPAWN_LIFT, MC_SPAWN_PUTDOWN, MC_SPAWN_LIFT );
		return;
	}
	Reset( start );
	numChecks++;
	if ( !Settle() ) {
		Report( MC_ERROR, e, mask, "a player spawned here never stands still on walkable ground "
			"within %i s (ends at %s): the floor is steeper than the game walks on (normal z < 0.7) "
			"- put it on flat floor", MC_SETTLE_MS / 1000, Vec( ps.origin ) );
		return;
	}
	e->stood = qtrue;
	VectorCopy( ps.origin, e->standAt );
	VectorSubtract( ps.origin, start, d );
	d[2] = 0;
	numChecks++;
	if ( VectorLength( d ) > 1 ) {
		Report( MC_WARN, e, mask, "a player spawned here slides %s units before standing still (at %s): "
			"the floor under it is uneven or too steep - put it on flat floor",
			Num( (float)(int)VectorLength( d ) ), Vec( ps.origin ) );
	} else if ( fabs( e->origin[2] - ps.origin[2] ) < 1 ) {
		Report( MC_OK, e, mask, "clear; the player stands where it is placed (%s)", Vec( ps.origin ) );
	} else {
		Report( MC_OK, e, mask, "clear; the player is put down onto the floor %s below the origin (%s)",
			Num( e->origin[2] - ps.origin[2] ), Vec( ps.origin ) );
	}
}

/* SpotWouldTelefrag (g_client.c:82-98): a spot is skipped while a player's
 * box (linked 1 unit wider, sv_world.c:274) touches the spot's box. */
static qboolean SpotsOverlap( const mcEnt_t *a, const mcEnt_t *b ) {
	const float *p = a->stood ? a->standAt : a->origin;
	return fabs( p[0] - b->origin[0] ) <= 2 * PLAYER_WIDTH + MC_LINK_EPSILON &&
		fabs( p[1] - b->origin[1] ) <= 2 * PLAYER_WIDTH + MC_LINK_EPSILON &&
		fabs( p[2] - b->origin[2] ) <= DEFAULT_HEIGHT - MINS_Z + MC_LINK_EPSILON;
}

static void CheckSpawnSets( int group ) {
	int gi, i, j, pool, mask;
	for ( i = 1; i < numEnts; i++ ) {
		mask = 0;
		for ( gi = 0; gi < MC_NUM_GT; gi++ ) {
			if ( ( group & ( 1 << gi ) ) && ( ents[i].present & ( 1 << gi ) ) &&
				PoolUsed( gi, Pool( &ents[i] ) ) ) mask |= 1 << gi;
		}
		if ( mask ) CheckSpawn( &ents[i], mask );
	}
	/* overlaps between spots a gametype uses. SpotWouldTelefrag tests every
	 * client's box, whatever its team, so in S&D, where both teams spawn in
	 * one loop at the round start (SND_StartRound, g_snd.c:637), a red start
	 * on a blue one (or on a fallback deathmatch spot) counts as well. */
	for ( i = 1; i < numEnts; i++ ) {
		pool = Pool( &ents[i] );
		if ( pool == POOL_NONE ) continue;
		for ( j = i + 1; j < numEnts; j++ ) {
			int sdMask = 0;
			int otherPool = Pool( &ents[j] );
			if ( otherPool == POOL_NONE ) continue;
			mask = 0;
			for ( gi = 0; gi < MC_NUM_GT; gi++ ) {
				if ( !( group & ( 1 << gi ) ) || !( ents[i].present & ents[j].present & ( 1 << gi ) ) ) continue;
				if ( !PoolUsed( gi, pool ) || !PoolUsed( gi, otherPool ) ) continue;
				/* FFA and TDM draw from the deathmatch pool alone */
				if ( mcGametypes[gi].gametype < GT_CTF && otherPool != pool ) continue;
				if ( mcGametypes[gi].gametype == GT_SND ) sdMask |= 1 << gi;
				else mask |= 1 << gi;
			}
			if ( !mask && !sdMask ) continue;
			numChecks++;
			if ( !SpotsOverlap( &ents[i], &ents[j] ) && !SpotsOverlap( &ents[j], &ents[i] ) ) continue;
			if ( mask ) {
				Report( MC_WARN, &ents[j], mask, "overlaps spawn point %i: while a player stands on one, "
					"the game skips the other (SpotWouldTelefrag, g_client.c:82-98), and if every spot "
					"is taken it spawns onto one and kills whoever is there (G_KillBox) - keep spawn "
					"origins at least %i units apart", ents[i].label, 2 * PLAYER_WIDTH + MC_LINK_EPSILON + 1 );
			}
			if ( sdMask ) {
				/* S&D spawns only while nothing takes damage (SND_StartRound
				 * g_snd.c:605,637; G_SNDCanDamage g_snd.c:246-253): G_KillBox
				 * kills no one, so a side out of free starts stacks players */
				Report( MC_WARN, &ents[j], sdMask, "overlaps spawn point %i%s: while a player stands on one, "
					"the game skips the other (SpotWouldTelefrag, g_client.c:82-98), so a side can run out of "
					"free starts and then spawns a player inside another, both stuck (nothing takes damage "
					"before the round goes live, so G_KillBox kills no one) - keep spawn origins at least %i "
					"units apart", ents[i].label, otherPool != pool ? " (of another set of starts: both "
					"are spawned on at the round start)" : "",
					2 * PLAYER_WIDTH + MC_LINK_EPSILON + 1 );
			}
		}
	}
}

/* --- counts that belong to a gametype ------------------------------------ */
static void CheckCounts( int gi ) {
	int bit = 1 << gi, gt = mcGametypes[gi].gametype, i, n, dm, red, blue, inter, first;
	dm = CountIn( gi, POOL_DM );
	red = CountIn( gi, POOL_RED );
	blue = CountIn( gi, POOL_BLUE );
	inter = CountClass( gi, "info_player_intermission" );

	numChecks++;
	if ( gt >= GT_CTF ) {
		if ( !red || !blue ) {
			Report( MC_ERROR, NULL, bit, "no %s: in S&D the %s spawn on the deathmatch "
				"spots instead (SelectCTFSpawnPoint, g_team.c:1018-1024)%s - place team_CTF_redplayer starts "
				"for the attackers and team_CTF_blueplayer starts for the defenders",
				!red && !blue ? "team_CTF_redplayer or team_CTF_blueplayer" :
					( !red ? "team_CTF_redplayer" : "team_CTF_blueplayer" ),
				!red && !blue ? "attackers and defenders" : ( !red ? "attackers" : "defenders" ),
				dm ? "" : ", and there are none: the server stops with G_Error \"Couldn't find a spawn "
					"point\" (g_client.c:244)" );
		}
		if ( red && red < MC_SND_DOC_STARTS ) Report( MC_WARN, NULL, bit, "only %i team_CTF_redplayer "
			"(attackers' starts): S&D puts a team's every player on its own start at once - "
			"dev/SEARCH_AND_DESTROY.md asks for %i or more a side", red, MC_SND_DOC_STARTS );
		if ( blue && blue < MC_SND_DOC_STARTS ) Report( MC_WARN, NULL, bit, "only %i team_CTF_blueplayer "
			"(defenders' starts): S&D puts a team's every player on its own start at once - "
			"dev/SEARCH_AND_DESTROY.md asks for %i or more a side", blue, MC_SND_DOC_STARTS );
	} else {
		if ( !dm ) {
			Report( MC_ERROR, NULL, bit, "no info_player_deathmatch: the first player to spawn stops "
				"the server with G_Error \"Couldn't find a spawn point\" (g_client.c:241-245) - place some" );
		} else if ( dm == 1 ) {
			Report( MC_WARN, NULL, bit, "only one info_player_deathmatch: a second player spawns onto it "
				"and kills whoever stands there (SelectRandomFurthestSpawnPoint g_client.c:239-250, "
				"G_KillBox) - place more" );
		}
	}

	/* spectators and the intermission (FindIntermissionPoint, g_main.c:966-987) */
	numChecks++;
	if ( !inter ) {
		Report( dm ? MC_WARN : MC_ERROR, NULL, bit, "no info_player_intermission: spectators and the "
			"end-of-game view use a deathmatch spot instead (g_main.c:971-973)%s - place one",
			dm ? "" : ", and there are none, so the first spectator (in team games everyone joins as one, "
				"g_session.c:120-123) stops the server with G_Error \"Couldn't find a spawn point\" (g_client.c:244)" );
	}
	first = 0;
	for ( i = 1; i < numEnts; i++ ) {
		if ( !( ents[i].present & bit ) || !Is( &ents[i], "info_player_intermission" ) ) continue;
		if ( !first ) {
			first = i;
		} else {
			Report( MC_WARN, &ents[i], bit, "never used: the game takes the first "
				"info_player_intermission (entity %i, g_main.c:971) - remove it", ents[first].label );
		}
	}

	/* the 'initial' spot and nohumans (FFA/TDM: SelectInitialSpawnPoint,
	 * g_client.c:309-334; a local client's first spawn) */
	if ( gt < GT_CTF ) {
		first = 0; n = 0;
		for ( i = 1; i < numEnts; i++ ) {
			if ( !( ents[i].present & bit ) || Pool( &ents[i] ) != POOL_DM ) continue;
			if ( !atoi( SpawnString( &ents[i], "nohumans", "0" ) ) ) n++;
			else continue;
			if ( !( ents[i].spawnflags & 1 ) ) continue;
			if ( !first ) first = i;
			else Report( MC_WARN, &ents[i], bit, "flagged 'initial', but only the first such spot "
				"(entity %i) is ever used (SelectInitialSpawnPoint, g_client.c:313-323) - clear the flag",
				ents[first].label );
		}
		if ( dm && !n ) Report( MC_WARN, NULL, bit, "every info_player_deathmatch has \"nohumans\": players "
			"always get the first one (g_client.c:198-203,239-250) - remove the key" );
	}

	/* S&D's bomb sites (g_snd.c) */
	if ( gt == GT_SND ) {
		n = CountClass( gi, "peace_bombsite" );
		numChecks++;
		if ( !n ) {
			Report( MC_ERROR, NULL, bit, "no peace_bombsite: S&D never starts a round on this map "
				"(\"SND: map has no peace_bombsite\", g_snd.c:155,545-546) - place site A (\"site\" \"0\") "
				"and site B (\"site\" \"1\")" );
		} else if ( n == 1 ) {
			Report( MC_WARN, NULL, bit, "only one peace_bombsite: S&D plays with a single site "
				"(SND_MAX_SITES is 2: A and B) - place the other" );
		}
		Report( MC_OK, NULL, bit, "S&D: %i attackers' starts (team_CTF_redplayer), %i defenders' starts "
			"(team_CTF_blueplayer), %i peace_bombsite, %i info_player_intermission", red, blue, n, inter );
	} else {
		Report( MC_OK, NULL, bit, "%i info_player_deathmatch, %i info_player_intermission", dm, inter );
	}
}

/* The view FindIntermissionPoint takes, the first info_player_intermission
 * (g_main.c:971-976) */
static void CheckIntermission( int group ) {
	int i, gi, mask, taken = 0;
	for ( i = 1; i < numEnts; i++ ) {
		if ( !Is( &ents[i], "info_player_intermission" ) ) continue;
		mask = 0;
		for ( gi = 0; gi < MC_NUM_GT; gi++ ) {
			if ( ( group & ( 1 << gi ) ) && ( ents[i].present & ( 1 << gi ) ) && !( taken & ( 1 << gi ) ) ) {
				mask |= 1 << gi;
				taken |= 1 << gi;
			}
		}
		if ( !mask ) continue;
		numChecks++;
		if ( Contents( ents[i].origin, ENTITYNUM_NONE ) & MASK_SOLID ) {
			Report( MC_WARN, &ents[i], mask, "the intermission and spectator view starts inside solid: "
				"move it into open space" );
		} else {
			Report( MC_OK, &ents[i], mask, "the intermission and spectator view is in open space" );
		}
	}
}

/* --- items (FinishSpawningItem, g_items.c:1039-1072) -------------------- */
static void CheckItems( int group ) {
	int i, mask;
	vec3_t dest;
	trace_t tr;
	mcEnt_t *e;
	for ( i = 1; i < numEnts; i++ ) {
		e = &ents[i];
		mask = e->present & group;
		if ( !mask || !ItemFor( e ) ) continue;
		numChecks++;
		if ( e->spawnflags & 1 ) {	/* suspended: stays at its origin */
			if ( !BoxClear( e->origin, itemMins, itemMaxs, MASK_SOLID ) ) {
				Report( MC_WARN, e, mask, "suspended (spawnflags 1) with its 30 x 30 x 30 box in solid: "
					"a player can only take it by touching that box - move it into the open" );
			} else {
				Report( MC_OK, e, mask, "suspended in the open" );
			}
			continue;
		}
		VectorSet( dest, e->origin[0], e->origin[1], e->origin[2] - MC_ITEM_DROP );
		Trace( &tr, e->origin, itemMins, itemMaxs, dest, ENTITYNUM_NONE, MASK_SOLID );
		if ( tr.startsolid ) {
			Report( MC_ERROR, e, mask, "its box (%i units each way) starts in solid, so the game frees it "
				"(\"FinishSpawningItem: startsolid\", g_items.c:1061-1066) - raise it so the box clears the "
				"floor (origin at least %i above it) and walls", ITEM_RADIUS, ITEM_RADIUS + 1 );
			continue;
		}
		if ( tr.fraction == 1.0f ) {
			Report( MC_ERROR, e, mask, "no floor within %i units below: the item drops out of the world "
				"(g_items.c:1059-1071) - put a floor under it, or set spawnflags 1 (suspended)", MC_ITEM_DROP );
			continue;
		}
		Report( MC_OK, e, mask, "drops %s units to the floor and rests at %s",
			Num( e->origin[2] - tr.endpos[2] ), Vec( tr.endpos ) );
	}
}

/* --- S&D bomb sites --------------------------------------------------------- */
static void Centroid( int gi, int pool, vec3_t c ) {
	int i, n = 0;
	VectorClear( c );
	for ( i = 1; i < numEnts; i++ ) {
		if ( !( ents[i].present & ( 1 << gi ) ) || Pool( &ents[i] ) != pool ) continue;
		VectorAdd( c, ents[i].origin, c );
		n++;
	}
	if ( n ) VectorScale( c, 1.0f / (float)n, c );
}

static void CheckSites( int gi ) {
	int bit = 1 << gi, i, index, firstSite = -1;
	float radius, height;
	vec3_t end, rest, att, def, d;
	trace_t tr;
	mcReach_t plant, defuse, pickup;
	mcEnt_t *e, *bySite[SND_MAX_SITES];

	if ( mcGametypes[gi].gametype != GT_SND ) return;	/* freed elsewhere, g_snd.c:126 */
	memset( bySite, 0, sizeof( bySite ) );
	Centroid( gi, POOL_RED, att );
	Centroid( gi, POOL_BLUE, def );
	/* SP_peace_bombsite, in entity order (g_snd.c:124-138) */
	for ( i = 1; i < numEnts; i++ ) {
		e = &ents[i];
		if ( !( e->present & bit ) || !Is( e, "peace_bombsite" ) ) continue;
		index = atoi( SpawnString( e, "site", "0" ) );
		numChecks++;
		if ( index < 0 || index >= SND_MAX_SITES ) {
			Report( MC_ERROR, e, bit, "\"site\" is %i: only 0 (A) and 1 (B) exist, so the game frees it "
				"(\"SND: invalid or duplicate bomb site\", g_snd.c:129-131) - set \"site\" to 0 or 1", index );
			continue;
		}
		if ( bySite[index] ) {
			Report( MC_ERROR, e, bit, "site %c (\"site\" %i) is already entity %i, so the game frees this one "
				"(\"SND: invalid or duplicate bomb site\", g_snd.c:129-131) - give each site its own \"site\" "
				"(0 = A, 1 = B; a missing key is 0)", 'A' + index, index, bySite[index]->label );
			continue;
		}
		bySite[index] = e;
	}
	for ( index = 0; index < SND_MAX_SITES; index++ ) if ( bySite[index] && firstSite < 0 ) firstSite = index;

	for ( index = 0; index < SND_MAX_SITES; index++ ) {
		e = bySite[index];
		if ( !e ) continue;
		radius = (float)atof( SpawnString( e, "radius", "72" ) );	/* g_snd.c:128 */
		numChecks++;
		if ( radius < MC_SITE_RADIUS_MIN || radius > MC_SITE_RADIUS_MAX ) {
			Report( MC_WARN, e, bit, "\"radius\" %s is clamped to %s (g_snd.c:133) - use %i to %i",
				SpawnString( e, "radius", "72" ), Num( Com_Clamp( MC_SITE_RADIUS_MIN, MC_SITE_RADIUS_MAX, radius ) ),
				MC_SITE_RADIUS_MIN, MC_SITE_RADIUS_MAX );
			radius = Com_Clamp( MC_SITE_RADIUS_MIN, MC_SITE_RADIUS_MAX, radius );
		}
		numChecks++;
		if ( Contents( e->origin, ENTITYNUM_NONE ) & MASK_SOLID ) {
			Report( MC_ERROR, e, bit, "site %c's origin is inside solid: SND_Near's sight line from a "
				"player's eye ends in the brush (g_snd.c:370-378), so the bomb can never be planted here - "
				"move the origin into the open, a little above the floor", 'A' + index );
			continue;
		}
		/* where a planted bomb rests (SND_ShowBomb, g_snd.c:166-177) */
		VectorCopy( e->origin, end );
		end[2] -= MC_BOMB_FLOOR;
		Trace( &tr, e->origin, NULL, NULL, end, ENTITYNUM_NONE, MASK_SOLID );
		numChecks++;
		if ( tr.startsolid || tr.fraction == 1.0f ) {
			VectorCopy( e->origin, rest );
			Report( MC_ERROR, e, bit, "site %c has no floor within %i units below its origin: a bomb planted "
				"here hangs in the air at the marker (SND_ShowBomb, g_snd.c:166-177) and must be defused, or "
				"picked up when returned there, within %i (or %i) of it - lower the origin to just above "
				"the floor", 'A' + index, MC_BOMB_FLOOR, MC_DEFUSE_RADIUS, MC_PICKUP_RADIUS );
			height = -1;
		} else {
			VectorCopy( tr.endpos, rest );
			rest[2] += MC_BOMB_LIFT;
			height = e->origin[2] - tr.endpos[2];
		}

		/* the plant: a carrier standing within radius whose eye sees the origin */
		FindReach( e->origin, radius, &plant );
		numChecks++;
		if ( !plant.found ) {
			if ( !plant.standing ) {
				Report( MC_ERROR, e, bit, "site %c cannot be planted: nowhere within its radius %s can a "
					"player stand (a standing player's origin is 24 above the feet and must be within "
					"\"radius\" of the site origin, SND_Near g_snd.c:370-373) - put the origin 24 to 48 above "
					"the floor it marks, or raise \"radius\"", 'A' + index, Num( radius ) );
			} else if ( !plant.seeing ) {
				Report( MC_ERROR, e, bit, "site %c cannot be planted: %i standing spots are within its radius "
					"%s, but from none of them does the standing eye, 60 above the feet, have a clear "
					"MASK_SOLID line to the site origin (SND_Near, g_snd.c:374-377) - move the origin out "
					"from behind or under what blocks it", 'A' + index, plant.standing, Num( radius ) );
			} else {
				Report( MC_ERROR, e, bit, "site %c cannot be planted: of the %i standing spots within its "
					"radius %s that see the site origin, the %i nearest are not where a player comes to rest "
					"on walkable ground (G_SNDUse wants the ground, g_snd.c:508) - give the floor around the "
					"site room to stand", 'A' + index, plant.seeing, Num( radius ),
					plant.seeing < MC_VERIFY ? plant.seeing : MC_VERIFY );
			}
		}
		/* the defuse: a defender within 72 of the bomb, in sight of it (moot
		 * where nothing can be planted or the bomb hangs at the marker) */
		defuse.found = qfalse;
		defuse.seeing = 0;
		if ( plant.found && height >= 0 ) {
			FindReach( rest, MC_DEFUSE_RADIUS, &defuse );
			numChecks++;
		}
		if ( plant.found && height >= 0 && !defuse.found ) {
			Report( MC_ERROR, e, bit, "a bomb planted at site %c (it rests at %s) cannot be defused: no "
				"standing spot within %i of it sees it from the standing eye (SND_UseTarget/SND_Near, "
				"g_snd.c:486-488) - give the floor under the site room to stand and a clear view",
				'A' + index, Vec( rest ), MC_DEFUSE_RADIUS );
		}
		/* the bomb is returned to the first site, and shown there when nobody
		 * carries it (g_snd.c:196-205, 643-647); attackers take it within 48 */
		if ( index == firstSite && height >= 0 ) {
			FindReach( rest, MC_PICKUP_RADIUS, &pickup );
			numChecks++;
			if ( !pickup.found ) {
				Report( MC_WARN, e, bit, "a bomb returned to site %c (the first site, where a bomb dropped "
					"into the void or a nodrop/lava/slime volume goes, g_snd.c:196-205) cannot be picked up: "
					"no standing spot within %i of %s sees it (g_snd.c:734-737) - give the floor under the "
					"site room to stand", 'A' + index, MC_PICKUP_RADIUS, Vec( rest ) );
			}
		}
		/* which side: the attackers always spawn on the red starts and the
		 * defenders on the blue ones (G_SNDSpawnTeam, g_snd.c:259-262) */
		if ( CountIn( gi, POOL_RED ) && CountIn( gi, POOL_BLUE ) ) {
			float toAtt, toDef;
			VectorSubtract( e->origin, att, d ); toAtt = VectorLength( d );
			VectorSubtract( e->origin, def, d ); toDef = VectorLength( d );
			numChecks++;
			if ( toAtt < toDef ) {
				Report( MC_WARN, e, bit, "site %c is nearer the middle of the attackers' starts "
					"(team_CTF_redplayer, %s away) than the defenders' (team_CTF_blueplayer, %s): S&D always spawns "
					"attackers on the red starts and defenders on the blue ones (G_SNDSpawnTeam, "
					"g_snd.c:259-262) - the sites belong on the defenders' side",
					'A' + index, Num( (float)(int)toAtt ), Num( (float)(int)toDef ) );
			}
		}
		if ( plant.found && defuse.found ) {
			Report( MC_OK, e, bit, "site %c, radius %s, origin %s above the floor: planted from %i of %i "
				"standing spots in reach (nearest confirmed %s away at %s); the bomb rests at %s and is "
				"defused from %i spots", 'A' + index, Num( radius ), Num( height ), plant.seeing,
				plant.standing, Num( (float)(int)plant.dist ), Vec( plant.spot ), Vec( rest ), defuse.seeing );
		}
	}
}

/* --- ladder markers ------------------------------------------------------- */
static void CheckLadders( void ) {
	int i, t, attachedAt, still;
	float yaw, z0, zAttach, maxZ, walked;
	vec3_t start, d;
	trace_t tr;
	mcEnt_t *e;
	qboolean onGround;

	for ( i = 1; i < numEnts; i++ ) {
		e = &ents[i];
		if ( Q_stricmpn( e->targetname, "check_ladder", 12 ) ) continue;
		numChecks++;
		if ( !SpawnString( e, "angle", NULL ) && !SpawnString( e, "angles", NULL ) ) {
			Report( MC_ERROR, e, 0, "ladder marker without an angle: give it \"angle\", the yaw that "
				"faces the ladder" );
			continue;
		}
		yaw = e->angles[YAW];
		/* the walker stands on the floor under the marker, whatever size the
		 * editor draws it: feet on the first floor within 64 below */
		numChecks++;
		VectorCopy( e->origin, start );
		VectorCopy( e->origin, d );
		d[2] -= 64;
		Trace( &tr, start, NULL, NULL, d, ENTITYNUM_NONE, MASK_PLAYERSOLID );
		if ( tr.startsolid || tr.fraction == 1.0f ) {
			Report( MC_ERROR, e, 0, "ladder marker: its origin is %s - put it just above the floor in front of "
				"the ladder", tr.startsolid ? "inside solid" : "more than 64 units above any floor" );
			continue;
		}
		VectorCopy( tr.endpos, start );
		start[2] += -MINS_Z + 0.25f;
		if ( !BoxClear( start, playerMins, playerMaxs, MASK_PLAYERSOLID ) ) {
			Report( MC_ERROR, e, 0, "ladder marker: a standing player (30 x 30 x 70) does not fit on the floor "
				"under it (%s) - move it into the open", Vec( start ) );
			continue;
		}
		Reset( start );
		numChecks++;
		if ( !Settle() ) {
			Report( MC_ERROR, e, 0, "ladder marker: a player put here never stands on walkable ground "
				"(ends at %s) - put it on the floor in front of the ladder", Vec( ps.origin ) );
			continue;
		}
		z0 = ps.origin[2];
		VectorCopy( ps.origin, start );
		move.cmd.angles[YAW] = ANGLE2SHORT( yaw );
		move.cmd.forwardmove = 127;
		attachedAt = -1;
		for ( t = 0; t < MC_LADDER_REACH_MS && attachedAt < 0; t += MC_MSEC ) {
			Run( MC_MSEC );
			if ( ps.stats[STAT_LADDER] & LADDER_ATTACHED ) attachedAt = t + MC_MSEC;
		}
		numChecks++;
		if ( attachedAt < 0 ) {
			VectorSubtract( ps.origin, start, d );
			d[2] = 0;
			walked = VectorLength( d );
			Report( MC_ERROR, e, 0, "walking from here toward yaw %s for %i s (%s units, ending at %s) never "
				"attaches to a ladder (PM_CheckLadder, bg_pmove.c:982-1080: a face with surfaceparm ladder "
				"within %s units of the player's box, the face within 5.7 degrees of vertical) - aim the "
				"marker's angle at the ladder, or texture its face textures/common/ladderclip or "
				"textures/peace_dev/ladder", Num( yaw ), MC_LADDER_REACH_MS / 1000, Num( (float)(int)walked ),
				Vec( ps.origin ), Num( BG_LADDER_REACH ) );
			continue;
		}
		zAttach = maxZ = ps.origin[2];
		still = 0;
		onGround = qfalse;
		for ( t = 0; t < MC_LADDER_CLIMB_MS; t += MC_MSEC ) {
			Run( MC_MSEC );
			if ( ps.origin[2] > maxZ + 0.1f ) { maxZ = ps.origin[2]; still = 0; }
			else still += MC_MSEC;
			onGround = ps.groundEntityNum != ENTITYNUM_NONE && !( ps.stats[STAT_LADDER] & LADDER_ATTACHED );
			if ( still >= 1000 ) break;
		}
		numChecks++;
		if ( maxZ - zAttach <= STEPSIZE ) {
			Report( MC_ERROR, e, 0, "attaches to a ladder %i ms after setting off toward yaw %s, but holding "
				"forward climbs only %s units (z %s to %s) - the ladder face must run up the whole climb",
				attachedAt, Num( yaw ), Num( maxZ - zAttach ), Num( zAttach ), Num( maxZ ) );
			continue;
		}
		if ( !onGround ) {
			Report( MC_WARN, e, 0, "attaches %i ms after setting off toward yaw %s and climbs %s units "
				"(z %s to %s), but stays hanging at the top: there is no floor to step onto there",
				attachedAt, Num( yaw ), Num( maxZ - z0 ), Num( z0 ), Num( maxZ ) );
			continue;
		}
		Report( MC_OK, e, 0, "attaches %i ms after setting off toward yaw %s, climbs and steps off onto "
			"the floor at the top, %s units up (stands at %s)", attachedAt, Num( yaw ),
			Num( ps.origin[2] - z0 ), Vec( ps.origin ) );
	}
}

/* --- the .map's numbers (--map) -------------------------------------------- */
typedef struct { char classname[MAX_QPATH]; vec3_t origin; qboolean hasOrigin; int num; } mcMapEnt_t;

static qboolean keepLights, keepModels, keepGroups;

/* Whether q3map2 -game quake3 leaves a .map entity out of the BSP: func_group
 * and group_info (map.cpp ParseMapEntity, unless -nocollapsegroups), every
 * light* (writebsp.cpp SetLightStyles, unless -keeplights), misc_model
 * (unless -keepmodels), _decal and _skybox (bspfile_abstract.cpp
 * UnparseEntities). The two keep options leave "_keepLights" and
 * "_keepModels" in the BSP's worldspawn; kept groups leave func_group
 * entities in it. */
static qboolean DroppedByQ3map2( const char *classname ) {
	if ( !keepGroups && ( !Q_stricmp( classname, "func_group" ) || !Q_stricmp( classname, "group_info" ) ) ) {
		return qtrue;
	}
	if ( !keepLights && !Q_stricmpn( classname, "light", 5 ) ) return qtrue;
	if ( !keepModels && !Q_stricmp( classname, "misc_model" ) ) return qtrue;
	return !Q_stricmp( classname, "_decal" ) || !Q_stricmp( classname, "_skybox" );
}

/* Reads the entities' classnames and origins from a .map (brushes and patches
 * skipped) and, if what q3map2 keeps of them matches the BSP one for one,
 * labels the BSP's entities with the .map's numbers. A brush entity's origin
 * is compared only where the .map gives one (an origin brush sets it in the
 * BSP). */
static void LabelFromMap( const char *path ) {
	void *buf;
	char *p, *tok, key[MAX_TOKEN_CHARS];
	mcMapEnt_t *me = NULL, *cur = NULL;
	int numMe = 0, maxMe = 0, depth = 0, i, j, mapNum = 0;
	vec3_t d;

	keepLights = atoi( SpawnString( &ents[0], "_keepLights", "0" ) ) != 0;
	keepModels = atoi( SpawnString( &ents[0], "_keepModels", "0" ) ) != 0;
	for ( i = 1; i < numEnts; i++ ) {
		if ( !Q_stricmp( ents[i].classname, "func_group" ) || !Q_stricmp( ents[i].classname, "group_info" ) ) {
			keepGroups = qtrue;
		}
	}
	if ( FS_ReadFile( path, &buf ) < 0 ) {
		Report( MC_WARN, NULL, 0, "--map %s cannot be read: entity numbers are the BSP's", path );
		return;
	}
	p = buf;
	for ( ;; ) {
		tok = COM_Parse( &p );
		if ( !tok[0] ) break;
		if ( tok[0] == '{' && !tok[1] ) {
			if ( ++depth == 1 ) {
				if ( numMe == maxMe ) {
					maxMe = maxMe ? maxMe * 2 : 64;
					me = realloc( me, maxMe * sizeof( *me ) );
				}
				cur = &me[numMe++];
				memset( cur, 0, sizeof( *cur ) );
				cur->num = mapNum++;
			}
			continue;
		}
		if ( tok[0] == '}' && !tok[1] ) { depth--; continue; }
		if ( depth != 1 || !cur ) continue;	/* brush and patch bodies */
		Q_strncpyz( key, tok, sizeof( key ) );
		tok = COM_Parse( &p );
		if ( !Q_stricmp( key, "classname" ) ) {
			Q_strncpyz( cur->classname, tok, sizeof( cur->classname ) );
		} else if ( !Q_stricmp( key, "origin" ) ) {
			sscanf( tok, "%f %f %f", &cur->origin[0], &cur->origin[1], &cur->origin[2] );
			cur->hasOrigin = qtrue;
		}
	}
	FS_FreeFile( buf );
	/* walk both lists together; worldspawn is never dropped */
	for ( i = 0, j = 0; i < numEnts; i++, j++ ) {
		while ( j > 0 && j < numMe && DroppedByQ3map2( me[j].classname ) ) j++;
		if ( j >= numMe ) break;
		VectorSubtract( ents[i].origin, me[j].origin, d );
		if ( Q_stricmp( ents[i].classname, me[j].classname ) || ( me[j].hasOrigin && VectorLength( d ) > 0.5f ) ) {
			break;
		}
		ents[i].label = me[j].num;
	}
	while ( j > 0 && j < numMe && DroppedByQ3map2( me[j].classname ) ) j++;
	if ( i != numEnts || j != numMe ) {
		Report( MC_WARN, NULL, 0, "--map %s does not match the BSP's entities (first difference at BSP "
			"entity %i): it is not the .map this BSP was compiled from, or it changed since - recompile; "
			"entity numbers are the BSP's", path, i );
		for ( i = 0; i < numEnts; i++ ) ents[i].label = ents[i].num;
	}
	free( me );
}

/* The collision loader trusts the header's lump offsets (cm_load.c reads
 * cmod_base + fileofs unchecked), so a truncated or foreign file is refused
 * here, before it reads past the end. */
static void CheckBspHeader( const char *path ) {
	void *buf;
	long size = FS_ReadFile( path, &buf );
	dheader_t header;
	int i, ofs, len;
	if ( size < 0 ) return;	/* CM_LoadMap says "Couldn't load" */
	if ( size < (long)sizeof( header ) ) {
		fprintf( stderr, "mapcheck: cannot load the map: %s is %li bytes, too short for a BSP\n", path, size );
		exit( 2 );
	}
	memcpy( &header, buf, sizeof( header ) );
	FS_FreeFile( buf );
	if ( LittleLong( header.ident ) != BSP_IDENT || LittleLong( header.version ) != BSP_VERSION ) {
		fprintf( stderr, "mapcheck: cannot load the map: %s is not a Quake 3 BSP (IBSP version %i)\n",
			path, BSP_VERSION );
		exit( 2 );
	}
	for ( i = 0; i < HEADER_LUMPS; i++ ) {
		ofs = LittleLong( header.lumps[i].fileofs );
		len = LittleLong( header.lumps[i].filelen );
		if ( ofs < 0 || len < 0 || (long)ofs + len > size ) {
			fprintf( stderr, "mapcheck: cannot load the map: %s is cut short (lump %i runs past its end)\n",
				path, i );
			exit( 2 );
		}
	}
}

#include "navgraph.c"
#include "audit.c"

/* --- main ------------------------------------------------------------------- */
static void Usage( void ) {
	fprintf( stderr, "usage: mapcheck [--gametype sd|ffa|tdm|all] [--map FILE.map] [--grid N] FILE.bsp\n"
		"       mapcheck --timings FILE.json [--gametype sd|ffa|tdm] [--map FILE.map] [--grid N] FILE.bsp\n"
		"       mapcheck --audit FILE.json [--gametype sd|ffa|tdm] [--map FILE.map] [--grid N] FILE.bsp\n"
		"Checks a compiled Peace map against the game's own collision and movement.\n"
		"Prints ERROR|WARN|OK <ent#> <classname> (<origin>): ... lines and PASS or FAIL.\n"
		"--timings builds the movement graph for one gametype and writes its arrival times and\n"
		"routes to FILE.json, printing only the reachability lines. --audit does the same for the\n"
		"audit (sight lines, perches, shortcuts, escapes: audit.c). --grid: the graph's cell\n"
		"(16 to 64, a multiple of 8; default 32).\n"
		"Exit 0 pass, 1 problems found, 2 cannot load or bad arguments.\n" );
	exit( 2 );
}

int main( int argc, char **argv ) {
	const char *bsp = NULL, *mapFile = NULL, *timings = NULL, *audit = NULL;
	int i, gi, gj, checksum, done, group;
	qboolean ladders = qfalse;

	for ( i = 1; i < argc; i++ ) {
		if ( !strcmp( argv[i], "--gametype" ) && i + 1 < argc ) {
			const char *g = argv[++i];
			if ( !Q_stricmp( g, "all" ) ) selected = ( 1 << MC_NUM_GT ) - 1;
			else {
				for ( gi = 0; gi < MC_NUM_GT; gi++ ) if ( !Q_stricmp( g, mcGametypes[gi].cli ) ) break;
				if ( gi == MC_NUM_GT ) Usage();
				selected |= 1 << gi;
			}
		} else if ( !strcmp( argv[i], "--map" ) && i + 1 < argc ) {
			mapFile = argv[++i];
		} else if ( !strcmp( argv[i], "--timings" ) && i + 1 < argc ) {
			timings = argv[++i];
		} else if ( !strcmp( argv[i], "--audit" ) && i + 1 < argc ) {
			audit = argv[++i];
		} else if ( !strcmp( argv[i], "--grid" ) && i + 1 < argc ) {
			navGrid = atoi( argv[++i] );
			if ( navGrid < NAV_GRID_MIN || navGrid > NAV_GRID_MAX || navGrid % NAV_SUB ) Usage();
		} else if ( argv[i][0] == '-' && argv[i][1] ) {
			Usage();
		} else if ( !bsp ) {
			bsp = argv[i];
		} else {
			Usage();
		}
	}
	if ( !bsp ) Usage();
	if ( !selected ) selected = 1;	/* sd */
	if ( ( timings || audit ) && ( selected & ( selected - 1 ) ) ) Usage();	/* one gametype */
	if ( timings && audit ) Usage();
	bspName = bsp;

	CheckBspHeader( bsp );
	CM_LoadMap( bsp, qfalse, &checksum );
	ParseEntities( CM_EntityString() );
	for ( i = 0; i < numEnts; i++ ) ParseFields( &ents[i] );
	printf( "mapcheck: %s: %i entities, %i inline models, %i clusters\n", bsp, numEnts,
		CM_NumInlineModels(), CM_NumClusters() );
	if ( mapFile && numEnts ) LabelFromMap( mapFile );
	else printf( "mapcheck: entity numbers are the BSP's own order: Radiant's are larger by the lights, "
		"func_groups and misc_models before an entity - pass --map FILE.map for Radiant's\n" );

	/* the whole lump */
	numChecks++;
	if ( !numEnts ) {
		Report( MC_ERROR, NULL, 0, "the BSP has no entities: the game stops with G_Error (g_spawn.c:632-634)" );
	} else if ( Q_stricmp( SpawnString( &ents[0], "classname", "" ), "worldspawn" ) ) {
		Report( MC_ERROR, &ents[0], 0, "the first entity is not worldspawn: the game stops with G_Error "
			"(g_spawn.c:569-571)" );
	}
	for ( i = 0; i < numEnts; i++ ) {
		numChecks++;
		if ( ents[i].numPairs > MC_SPAWN_VARS ) {
			Report( MC_ERROR, &ents[i], 0, "%i keys: the game stops with G_Error \"MAX_SPAWN_VARS\" over %i "
				"(g_spawn.c:545-547) - remove keys", ents[i].numPairs, MC_SPAWN_VARS );
		} else if ( ents[i].varChars > MC_SPAWN_VARS_CHARS ) {
			Report( MC_ERROR, &ents[i], 0, "its keys and values take %i bytes: the game stops with G_Error "
				"\"MAX_SPAWN_VARS_CHARS\" over %i (g_spawn.c:487-490) - shorten them", ents[i].varChars,
				MC_SPAWN_VARS_CHARS );
		}
		for ( gi = 0; gi < MC_NUM_GT; gi++ ) {
			if ( SpawnedIn( &ents[i], mcGametypes[gi].gametype ) ) ents[i].present |= 1 << gi;
		}
	}

	if ( timings || audit ) {
		/* the movement graph of one gametype: its reachability lines and the file */
		for ( gi = 0; !( selected & ( 1 << gi ) ); gi++ ) {}
		SetMovers( gi );
		if ( timings ) NavTimings( gi, timings );
		else NavAudit( gi, audit );
		PrintLines();
		printf( "%s %s\n", timings ? "TIMINGS" : "AUDIT", timings ? timings : audit );
		if ( numErrors ) {
			printf( "FAIL (%i errors, %i warnings)\n", numErrors, numWarnings );
			return 1;
		}
		printf( "PASS (%i checks)\n", numChecks );
		return 0;
	}

	for ( gi = 0; gi < MC_NUM_GT; gi++ ) if ( selected & ( 1 << gi ) ) CheckCounts( gi );
	/* gametypes whose solid movers are the same share one run of the physics */
	done = 0;
	for ( gi = 0; gi < MC_NUM_GT; gi++ ) {
		if ( !( selected & ( 1 << gi ) ) || ( done & ( 1 << gi ) ) ) continue;
		group = 0;
		for ( gj = gi; gj < MC_NUM_GT; gj++ ) {
			if ( ( selected & ( 1 << gj ) ) && SameMovers( gi, gj ) ) group |= 1 << gj;
		}
		done |= group;
		SetMovers( gi );
		CheckSpawnSets( group );
		CheckIntermission( group );
		CheckItems( group );
		for ( gj = 0; gj < MC_NUM_GT; gj++ ) if ( group & ( 1 << gj ) ) CheckSites( gj );
		if ( !ladders ) { CheckLadders(); ladders = qtrue; }
		NavCheck( group );
	}

	PrintLines();
	if ( numErrors ) {
		printf( "FAIL (%i errors, %i warnings)\n", numErrors, numWarnings );
		return 1;
	}
	printf( "PASS (%i checks)\n", numChecks );
	return 0;
}
