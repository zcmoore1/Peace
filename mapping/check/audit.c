/* audit.c: mapcheck's S&D map audit (mapcheck --audit FILE.json): what a
 * player sees and where a jump takes one, on navgraph.c's movement graph.
 * #included by mapcheck.c after navgraph.c (one translation unit, as
 * mapcheck.c includes bg_pmove.c), never compiled on its own.
 *
 * Sight lines. What blocks a line is what blocks a bullet: the shot trace's
 * MASK_SHOT (Bullet_Fire and G_ShotTrace, g_weapon.c: CONTENTS_SOLID, and
 * players and corpses, which a map has none of), through the world and the
 * solid movers that sit still at round start, as mapcheck's Trace. Player
 * clip (common/clip, ladderclip) is CONTENTS_PLAYERCLIP and lets it through;
 * common/weapclip is solid and stops it. A line is traced from the eye that
 * looks to what it looks at (a patch collides one way, and a bullet meets it
 * so), and one that is clear only through a seam (the shared edge of two
 * brushes that touch, which a point trace slips through and nobody sees
 * through) is not clear: it must stay clear moved AUD_SEAM to one side or the
 * other, and AUD_SEAM up or down (AudClear). The points, in units above the
 * feet, from bg_public.h's body: the eyes BG_EYE_STAND (60), BG_EYE_CROUCH (40)
 * and BG_EYE_PRONE (11); and the body a bullet hits, the box (BG_PlayerBox:
 * PLAYER_WIDTH each way, up to DEFAULT_HEIGHT - MINS_Z = 70 standing and
 * CROUCH_HEIGHT - MINS_Z = 50 crouched, BG_HIT_HEAD_ALLOWANCE above the eye),
 * at eleven points inside it: up its middle its top less a unit (69, 49), the
 * eye (60, 40), the chest (half way between the eye and the waist: 47.5,
 * 32.5), the waist (half the height: 35, 25) and the knee (a quarter: 17.5,
 * 12.5); and at the top, the chest and the knee its two vertical edges
 * farthest left and right of the line as the viewer sees it (the box is axis
 * aligned, so seen along a diagonal they are its corners), PLAYER_WIDTH - 1
 * out each way. A line counts when any eye sees any of those points:
 *  - between two spots (first contact, the start areas, the starts, site to
 *    site, the cross-front lines): either spot's three eyes to the other's
 *    standing body (66 segments; a crouched body is inside the standing box);
 *  - into a plant zone (exposure): the viewer's three eyes to a crouched
 *    planter's body (33).
 * A prone body (MW2's, longer than the box) is not a target.
 * The spots are navgraph.c's floor spots (one per floor height and grid
 * cell, at a standing player's origin), reached from a start by either side.
 * Pair work (the cross-front lines, the longest lines into a plant zone)
 * samples every other cell each way (AUD_COARSE, 64 units with the default
 * 32 grid): a line seen only from a strip narrower than that (a slit, a door
 * jamb, a corner peek) can be missed there. First contact, the start areas and
 * the plant zones use every spot (plant zones: every AUD_PLANT_STEP units).
 * Pairs the map's PVS says cannot see each other are not traced (CM_ClusterPVS
 * of every cluster the body's box touches, eyes and sides included, both
 * ways; q3map2's vis is conservative): a BSP compiled without vis has no PVS
 * (or one cluster), and every pair is traced.
 *
 * Perches, shortcuts and escapes (AudJumps): from the reached floor at every
 * edge (the floor ends within AUD_EDGE_PROBE ahead) and in front of every
 * rise (unreached floor up to the highest jump above, AUD_UP_CELLS away, or
 * farther across a gap from an edge), the real Pmove runs, holds forward at a
 * target and jumps at every command length of audRates (velocity is rounded
 * every command, so how high and far a jump goes depends on the command's
 * length): running and sprinting with the meter full, pressed on the last
 * command on the floor (or the first against a face) and 1 to AUD_EARLY
 * commands before it, running off without a jump; the press at the edge and
 * the run off held straight in the air, air-steered at the target, or
 * air-strafed (the view AUD_STRAFE_DEG left or right of the velocity: the
 * Quake 2 air accelerate gains speed, a strafe jump); and a standing jump.
 * Where it comes to rest decides (a box resting where the grid has no spot is
 * walked out with the real Pmove to find the floor it is on, AudWalkOut):
 *  - PERCH: on floor no side reaches in the graph (WARN), unless an info_null
 *    targetname perch_<label> stands on that floor (or, off the grid, within
 *    AUD_PERCH_MARK of the landing): then it is listed as intended;
 *  - SHORTCUT: on reached floor at least AUD_SHORTCUT_MS sooner than the
 *    graph's own best way from the take-off spot (WARN);
 *  - ESCAPE: outside the play space (ERROR): its eye outside the sealed map;
 *    in an outside cell (AudOutside: unreached floor at the sides' own level
 *    under open air, a patch of them); on top of a sky brush; or, from floor
 *    nobody reaches, in sight of an outside cell (over the outer wall).
 * Findings are grouped by the floor they land on (AudRegions), a shortcut by
 * the level floor it lands on and the region it leaves. */

#define AUD_START_AREA_MS   1500    /* a side's start area: the spots it reaches this soon, running */
#define AUD_START_INFO_MS   3000    /* ... and the wider one counted for information */
#define AUD_LONG_LINE       1400.0f /* a cross-front line this long or longer */
#define AUD_LIST            8       /* lines listed in the JSON and the report */
#define AUD_COARSE          64      /* pair work samples every spot of this grid (units) */
#define AUD_DEDUP           256     /* listed lines: one per pair of squares this big */
#define AUD_PLANT_STEP      16      /* plant spots: one every this many units */
#define AUD_MARKER_NEAR     64.0f   /* a timing marker's neighbourhood: spots this near on its floor */
#define AUD_FAR_WATCH       1200.0f /* a plant zone watched from afar: from this far from the site ... */
#define AUD_WATCH_SHARE     0.25f   /* ... at least this share of its plant spots in sight */
#define AUD_MAX_CL          16      /* clusters a body's box touches (more: the spot is never culled) */
#define AUD_MAX_LEAVES      64      /* ... from this many leaves */
#define AUD_SEAM            0.5f    /* a clear line must stay clear moved this far (AudClear) */
#define AUD_SPRINT_LABELS   16      /* sprint labels kept a spot (time, meter) */
#define AUD_SPRINT_SLACK    100.0f  /* ... one with at most this much more meter left and no sooner is not kept */

/* the eyes, in units above the feet (filled from bg_public.h) */
#define AUD_EYE_STAND       0
#define AUD_EYE_CROUCH      1
#define AUD_EYE_PRONE       2
#define AUD_EYES            3
/* the body's points: heights above the feet up its middle, and its two
 * edges as seen (left and right of the line) at three of those heights */
#define AUD_TOP             0
#define AUD_HEAD            1
#define AUD_CHEST           2
#define AUD_WAIST           3
#define AUD_KNEE            4
#define AUD_HEIGHTS         5
#define AUD_POINTS          ( AUD_HEIGHTS + 6 )
#define AUD_STANDING_BODY   0
#define AUD_CROUCHED_BODY   1
static float audEye[AUD_EYES], audBodyH[2][AUD_HEIGHTS], audSide, audLow, audHigh;
static const char *audEyeNames[AUD_EYES] = { "standing", "crouched", "prone" };
static const char *audPointNames[AUD_HEIGHTS] = { "top", "eye", "chest", "waist", "knee" };
/* each point: its height and side (1 the left edge, -1 the right, 0 the
 * middle), the likeliest first */
static const int audPointHeight[AUD_POINTS] = { AUD_HEAD, AUD_CHEST, AUD_TOP, AUD_WAIST, AUD_CHEST, AUD_CHEST, AUD_TOP,
	AUD_TOP, AUD_KNEE, AUD_KNEE, AUD_KNEE };
static const int audPointSide[AUD_POINTS] = { 0, 0, 0, 0, 1, -1, 1, -1, 0, 1, -1 };

typedef struct {
	vec3_t at;		/* the standing player's origin */
	int node;		/* the graph spot, or -1 */
	int numCl;
	int cl[AUD_MAX_CL];
	qboolean noCull;	/* an eye outside every cluster, or too many clusters: always traced */
} audSpot_t;

static qboolean audCull;	/* the BSP has a PVS */
static double audTraces, audPairs, audPvsPairs;	/* counts: past an int's range at --grid 16 on a big map */

static void AudBody( void ) {
	float top[2], eye[2];
	int b;
	top[AUD_STANDING_BODY] = (float)( DEFAULT_HEIGHT - MINS_Z );
	top[AUD_CROUCHED_BODY] = (float)( CROUCH_HEIGHT - MINS_Z );
	eye[AUD_STANDING_BODY] = (float)BG_EYE_STAND;
	eye[AUD_CROUCHED_BODY] = (float)BG_EYE_CROUCH;
	audEye[AUD_EYE_STAND] = (float)BG_EYE_STAND;
	audEye[AUD_EYE_CROUCH] = (float)BG_EYE_CROUCH;
	audEye[AUD_EYE_PRONE] = (float)BG_EYE_PRONE;
	for ( b = 0; b < 2; b++ ) {
		audBodyH[b][AUD_TOP] = top[b] - 1;
		audBodyH[b][AUD_HEAD] = eye[b];
		audBodyH[b][AUD_WAIST] = top[b] * 0.5f;
		audBodyH[b][AUD_CHEST] = ( eye[b] + audBodyH[b][AUD_WAIST] ) * 0.5f;
		audBodyH[b][AUD_KNEE] = top[b] * 0.25f;
	}
	audSide = (float)( PLAYER_WIDTH - 1 );
	audLow = audEye[AUD_EYE_PRONE] < audBodyH[AUD_CROUCHED_BODY][AUD_KNEE] ? audEye[AUD_EYE_PRONE] :
		audBodyH[AUD_CROUCHED_BODY][AUD_KNEE];
	audHigh = audBodyH[AUD_STANDING_BODY][AUD_TOP];
}

static void AudEyePoint( const audSpot_t *s, int e, vec3_t p ) {
	VectorCopy( s->at, p );
	p[2] += MINS_Z + audEye[e];
}

/* Point k (audPointHeight, audPointSide) of a body (standing or crouched) at
 * a spot, as a viewer whose eye is at from sees it. An edge is the box's
 * vertical edge farthest to the left or the right of the horizontal line from
 * the eye (the box is axis aligned: seen along a diagonal its corners stick
 * out farthest), a unit inside the box */
static void AudBodyPoint( const audSpot_t *s, int body, int k, const vec3_t from, vec3_t p ) {
	VectorCopy( s->at, p );
	p[2] += MINS_Z + audBodyH[body][audPointHeight[k]];
	if ( audPointSide[k] ) {
		float dx = s->at[0] - from[0], dy = s->at[1] - from[1], nx, ny;
		if ( dx == 0 && dy == 0 ) dx = 1;
		nx = -dy * audPointSide[k];	/* the side's way, across the line */
		ny = dx * audPointSide[k];
		p[0] += nx > 0 ? audSide : nx < 0 ? -audSide : 0;
		p[1] += ny > 0 ? audSide : ny < 0 ? -audSide : 0;
	}
}

static void AudSpotInit( audSpot_t *s, const vec3_t at, int node ) {
	int e, k, c, i, n, last, leaves[AUD_MAX_LEAVES];
	vec3_t p, lo, hi;
	VectorCopy( at, s->at );
	s->node = node;
	s->numCl = 0;
	s->noCull = qfalse;
	/* an eye in no cluster (out of the sealed map): never culled */
	for ( e = 0; e < AUD_EYES; e++ ) {
		AudEyePoint( s, e, p );
		if ( CM_LeafCluster( CM_PointLeafnum( p ) ) < 0 ) s->noCull = qtrue;
	}
	/* every cluster the body's box touches, where any of its points can be */
	VectorSet( lo, at[0] - audSide, at[1] - audSide, at[2] + MINS_Z + audLow );
	VectorSet( hi, at[0] + audSide, at[1] + audSide, at[2] + MINS_Z + audHigh );
	n = CM_BoxLeafnums( lo, hi, leaves, AUD_MAX_LEAVES, &last );
	if ( n >= AUD_MAX_LEAVES ) s->noCull = qtrue;
	for ( i = 0; i < n && !s->noCull; i++ ) {
		c = CM_LeafCluster( leaves[i] );
		if ( c < 0 ) continue;
		for ( k = 0; k < s->numCl; k++ ) if ( s->cl[k] == c ) break;
		if ( k < s->numCl ) continue;
		if ( s->numCl == AUD_MAX_CL ) { s->noCull = qtrue; break; }
		s->cl[s->numCl++] = c;
	}
}

/* Whether the PVS lets any point of a see any of b's, either way */
static qboolean AudPvs( const audSpot_t *a, const audSpot_t *b ) {
	int i, j;
	if ( !audCull || a->noCull || b->noCull ) return qtrue;
	for ( i = 0; i < a->numCl; i++ ) {
		const byte *v = CM_ClusterPVS( a->cl[i] );
		for ( j = 0; j < b->numCl; j++ ) if ( v[b->cl[j] >> 3] & ( 1 << ( b->cl[j] & 7 ) ) ) return qtrue;
	}
	for ( j = 0; j < b->numCl; j++ ) {
		const byte *v = CM_ClusterPVS( b->cl[j] );
		for ( i = 0; i < a->numCl; i++ ) if ( v[a->cl[i] >> 3] & ( 1 << ( a->cl[i] & 7 ) ) ) return qtrue;
	}
	return qfalse;
}

static qboolean AudTraceClear( const vec3_t p, const vec3_t q ) {
	trace_t tr;
	audTraces++;
	Trace( &tr, p, NULL, NULL, q, ENTITYNUM_NONE, MASK_SHOT );
	return !tr.startsolid && !tr.allsolid && tr.fraction == 1.0f;
}

/* the line moved off either way: clear one way or the other */
static qboolean AudShiftedClear( const vec3_t p, const vec3_t q, const vec3_t off ) {
	vec3_t a, b;
	int s;
	for ( s = -1; s <= 1; s += 2 ) {
		VectorMA( p, (float)s, off, a );
		VectorMA( q, (float)s, off, b );
		if ( AudTraceClear( a, b ) ) return qtrue;
	}
	return qfalse;
}

/* A clear line for a bullet (MASK_SHOT) from p to q. A point trace slips
 * through the shared edge of two brushes that touch (the grid's spots line up
 * with brush corners, so a diagonal can run exactly through one), so a clear
 * line must stay clear moved AUD_SEAM to one side or the other and AUD_SEAM up
 * or down: a line past a corner or just over a cover top stays clear, one
 * through a seam does not */
static qboolean AudClear( const vec3_t p, const vec3_t q ) {
	vec3_t d, side, up;
	if ( !AudTraceClear( p, q ) ) return qfalse;
	VectorSubtract( q, p, d );
	VectorSet( side, -d[1], d[0], 0 );
	if ( VectorNormalize( side ) < 0.001f ) VectorSet( side, 1, 0, 0 );
	CrossProduct( d, side, up );
	if ( VectorNormalize( up ) < 0.001f ) VectorSet( up, 0, 0, 1 );
	VectorScale( side, AUD_SEAM, side );
	VectorScale( up, AUD_SEAM, up );
	return AudShiftedClear( p, q, side ) && AudShiftedClear( p, q, up );
}

/* v's eye e sees point k of t's body (standing or crouched), traced from the eye */
static qboolean AudSegment( const audSpot_t *v, int e, const audSpot_t *t, int body, int k ) {
	vec3_t p, q;
	AudEyePoint( v, e, p );
	AudBodyPoint( t, body, k, p, q );
	return AudClear( p, q );
}

/* Two spots see each other: either one's eyes see the other's standing body
 * (each eye and point both ways, the likeliest first) */
static qboolean AudSees( const audSpot_t *a, const audSpot_t *b ) {
	int e, k;
	audPairs++;
	if ( !AudPvs( a, b ) ) return qfalse;
	audPvsPairs++;
	for ( e = 0; e < AUD_EYES; e++ ) {
		for ( k = 0; k < AUD_POINTS; k++ ) {
			if ( AudSegment( a, e, b, AUD_STANDING_BODY, k ) ) return qtrue;
			if ( AudSegment( b, e, a, AUD_STANDING_BODY, k ) ) return qtrue;
		}
	}
	return qfalse;
}

/* A viewer sees a crouched planter: the viewer's eyes to the planter's body */
static qboolean AudSeesPlanter( const audSpot_t *viewer, const audSpot_t *planter ) {
	int e, k;
	audPairs++;
	if ( !AudPvs( viewer, planter ) ) return qfalse;
	audPvsPairs++;
	for ( e = 0; e < AUD_EYES; e++ ) {
		for ( k = 0; k < AUD_POINTS; k++ ) if ( AudSegment( viewer, e, planter, AUD_CROUCHED_BODY, k ) ) return qtrue;
	}
	return qfalse;
}

/* the floor spot (graph node) under a standing origin: its column's floor
 * within a step of it, or -1 */
static int AudNodeAt( const vec3_t at ) {
	int i = FloorDiv( (int)floor( at[0] ), NAV_SUB ) - colX0, j = FloorDiv( (int)floor( at[1] ), NAV_SUB ) - colY0;
	int c, k, best = -1;
	float bestDz = STEPSIZE + 0.01f;
	if ( i < 0 || j < 0 || i >= colW || j >= colH ) return -1;
	c = j * colW + i;
	for ( k = colFirst[c]; k < colFirst[c] + colCount[c]; k++ ) {
		float dz = (float)fabs( colFloors[k].z - at[2] );
		if ( colFloors[k].node >= 0 && dz < bestDz ) { bestDz = dz; best = colFloors[k].node; }
	}
	return best;
}

/* --- the sides' times ----------------------------------------------------------- */

/* MW2's sprint along one edge, from a time t and meter m (ms of BG_SPRINT_TIME
 * used): a walk or drop edge is covered BG_SPRINT_SPEED_SCALE as fast while
 * sprinting; a sprint starts as soon as more than BG_SPRINT_MIN_TIME of the
 * meter is left (as the replays press it) and runs until the meter is spent;
 * the meter refills 1:1 while not sprinting (PM_CheckSprint). A jump ends a
 * sprint (its upmove, PM_CheckSprint) and a ladder keeps one from running:
 * both at run speed, the meter refilling. */
#define AUD_SPRINT_START ( (float)( BG_SPRINT_TIME - BG_SPRINT_MIN_TIME ) )
static void AudSprintEdge( float t, float m, int s, const navEdge_t *e, float *outT, float *outM, int *outS ) {
	float r = e->ms, can, cover, need;
	if ( !s && m < AUD_SPRINT_START ) s = 1;
	if ( e->kind == NAV_JUMP || e->kind == NAV_LADDER ) {
		t += r;
		m = m > r ? m - r : 0;
		s = 0;
	} else {
		while ( r > 0.001f ) {
			if ( s ) {
				can = BG_SPRINT_TIME - m;
				cover = can * BG_SPRINT_SPEED_SCALE;
				if ( r <= cover ) {
					t += r / BG_SPRINT_SPEED_SCALE;
					m += r / BG_SPRINT_SPEED_SCALE;
					r = 0;
				} else {
					t += can;
					m = (float)BG_SPRINT_TIME;
					r -= cover;
					s = 0;
				}
			} else {
				need = m - AUD_SPRINT_START;
				if ( r <= need ) {
					t += r;
					m -= r;
					r = 0;
				} else {
					t += need;
					m -= need;
					r -= need;
					s = 1;
				}
			}
		}
	}
	if ( !s && m < AUD_SPRINT_START ) s = 1;
	*outT = t;
	*outM = m;
	*outS = s;
}

typedef struct { float t, m; int node, next, sprinting, dead; } audLabel_t;
static int audLabelsCapped;

/* Each spot's earliest arrival sprinting from the sources (a full meter at
 * the start): labels (time, meter) per spot, the ones no other beats on both
 * kept (at most AUD_SPRINT_LABELS a spot), in time order. A label no sooner
 * than one already there and with at most AUD_SPRINT_SLACK ms more meter is
 * dropped: it could save at most a third of that later (the meter's sprint
 * covers half as much again as running). */
static void AudSprintDijkstra( const int *src, int numSrc, float *best ) {
	audLabel_t *lab = NULL;
	int numLab = 0, maxLab = 0, *head = malloc( navNumNodes * sizeof( int ) ), i, k, size = 0, maxHeap;
	navHeap_t *heap;
	maxHeap = navNumEdges * 4 + numSrc + 16;
	heap = malloc( maxHeap * sizeof( *heap ) );
	for ( i = 0; i < navNumNodes; i++ ) { head[i] = -1; best[i] = NAV_INF; }
	for ( i = 0; i < numSrc; i++ ) {
		if ( src[i] < 0 || head[src[i]] >= 0 ) continue;
		if ( numLab == maxLab ) { maxLab = maxLab ? maxLab * 2 : 4096; lab = realloc( lab, maxLab * sizeof( *lab ) ); }
		lab[numLab].t = 0; lab[numLab].m = 0; lab[numLab].node = src[i]; lab[numLab].next = -1;
		lab[numLab].sprinting = 1; lab[numLab].dead = 0;
		head[src[i]] = numLab;
		HeapPush( heap, &size, 0, numLab++ );
	}
	while ( size ) {
		navHeap_t top = HeapPop( heap, &size );
		audLabel_t cur = lab[top.n];
		if ( cur.dead ) continue;
		if ( cur.t < best[cur.node] ) best[cur.node] = cur.t;
		for ( k = outStart[cur.node]; k < outStart[cur.node + 1]; k++ ) {
			const navEdge_t *e = &navEdges[outList[k]];
			float t, m;
			int s, live = 0, l, rejected = 0;
			AudSprintEdge( cur.t, cur.m, cur.sprinting, e, &t, &m, &s );
			for ( l = head[e->to]; l >= 0; l = lab[l].next ) {
				if ( lab[l].dead ) continue;
				if ( lab[l].t <= t + 0.01f && lab[l].m <= m + AUD_SPRINT_SLACK && ( lab[l].sprinting || !s ) ) {
					rejected = 1;
					break;
				}
			}
			if ( rejected ) continue;
			for ( l = head[e->to]; l >= 0; l = lab[l].next ) {
				if ( lab[l].dead ) continue;
				if ( t <= lab[l].t && m <= lab[l].m && ( s || !lab[l].sprinting ) ) lab[l].dead = 1;
				else live++;
			}
			if ( live >= AUD_SPRINT_LABELS ) { audLabelsCapped++; continue; }
			if ( numLab == maxLab ) { maxLab = maxLab ? maxLab * 2 : 4096; lab = realloc( lab, maxLab * sizeof( *lab ) ); }
			lab[numLab].t = t; lab[numLab].m = m; lab[numLab].node = e->to; lab[numLab].next = head[e->to];
			lab[numLab].sprinting = s; lab[numLab].dead = 0;
			head[e->to] = numLab;
			if ( size == maxHeap ) { maxHeap *= 2; heap = realloc( heap, maxHeap * sizeof( *heap ) ); }
			HeapPush( heap, &size, t, numLab++ );
		}
	}
	free( lab ); free( head ); free( heap );
}

/* --- the audit's state -------------------------------------------------------- */

#define AUD_MAX_TEAMS 2
typedef struct {
	const char *name;
	int pool;
	int starts;		/* its starts on the graph's floor */
	float *run;		/* arrival running, every spot (navgraph's Dijkstra) */
	float *sprint;	/* ... sprinting (AudSprintDijkstra) */
} audTeam_t;

static audTeam_t audTeams[AUD_MAX_TEAMS];
static int audNumTeams;
static audSpot_t *audNodes;		/* a spot per graph node */
static char *audReached;		/* a side gets there */
static int audCoarse;			/* pair work: every audCoarse-th cell each way */

/* A side's arrival at a spot, running, or -1 */
static float AudTime( int team, int node ) {
	if ( team >= audNumTeams || node < 0 || audTeams[team].run[node] >= NAV_INF ) return -1;
	return audTeams[team].run[node];
}

typedef struct {
	vec3_t a, b;		/* the standing origins */
	float ta[AUD_MAX_TEAMS], tb[AUD_MAX_TEAMS];	/* each side's time at a and at b, running (-1: none) */
	float len;
} audLine_t;

typedef struct { audLine_t *l; int num, max; } audLines_t;

static void AudAddLine( audLines_t *ls, const audSpot_t *a, const audSpot_t *b ) {
	audLine_t *l;
	int t;
	if ( ls->num == ls->max ) {
		ls->max = ls->max ? ls->max * 2 : 64;
		ls->l = realloc( ls->l, ls->max * sizeof( *ls->l ) );
	}
	l = &ls->l[ls->num++];
	VectorCopy( a->at, l->a );
	VectorCopy( b->at, l->b );
	for ( t = 0; t < AUD_MAX_TEAMS; t++ ) {
		l->ta[t] = AudTime( t, a->node );
		l->tb[t] = AudTime( t, b->node );
	}
	l->len = Distance( a->at, b->at );
}

static int QDECL AudLongestFirst( const void *x, const void *y ) {
	const audLine_t *a = x, *b = y;
	int k;
	if ( a->len != b->len ) return a->len > b->len ? -1 : 1;
	for ( k = 0; k < 3; k++ ) {
		if ( a->a[k] != b->a[k] ) return a->a[k] < b->a[k] ? -1 : 1;
		if ( a->b[k] != b->b[k] ) return a->b[k] < b->b[k] ? -1 : 1;
	}
	return 0;
}

static int QDECL AudEarliestFirst( const void *x, const void *y ) {
	const audLine_t *a = x, *b = y;
	/* the later of the attackers' time at a and the defenders' at b */
	float ka = a->ta[0] > a->tb[1] ? a->ta[0] : a->tb[1], kb = b->ta[0] > b->tb[1] ? b->ta[0] : b->tb[1];
	if ( ka != kb ) return ka < kb ? -1 : 1;
	return AudLongestFirst( x, y );
}

/* Sorted, then one line per pair of AUD_DEDUP squares (its first), at most
 * AUD_LIST of them kept */
static void AudPickLines( audLines_t *ls, int ( QDECL *order )( const void *, const void * ) ) {
	int i, j, kept = 0;
	if ( !ls->num ) return;
	qsort( ls->l, ls->num, sizeof( *ls->l ), order );
	for ( i = 0; i < ls->num && kept < AUD_LIST; i++ ) {
		const audLine_t *l = &ls->l[i];
		for ( j = 0; j < kept; j++ ) {
			const audLine_t *k = &ls->l[j];
			if ( FloorDiv( (int)floor( l->a[0] ), AUD_DEDUP ) == FloorDiv( (int)floor( k->a[0] ), AUD_DEDUP ) &&
				FloorDiv( (int)floor( l->a[1] ), AUD_DEDUP ) == FloorDiv( (int)floor( k->a[1] ), AUD_DEDUP ) &&
				FloorDiv( (int)floor( l->b[0] ), AUD_DEDUP ) == FloorDiv( (int)floor( k->b[0] ), AUD_DEDUP ) &&
				FloorDiv( (int)floor( l->b[1] ), AUD_DEDUP ) == FloorDiv( (int)floor( k->b[1] ), AUD_DEDUP ) ) break;
		}
		if ( j < kept ) continue;
		ls->l[kept++] = *l;
	}
	ls->num = kept;
}

static const char *Feet( const vec3_t at ) {
	vec3_t f;
	VectorCopy( at, f );
	f[2] += MINS_Z;
	f[0] = (float)floor( f[0] + 0.5f );
	f[1] = (float)floor( f[1] + 0.5f );
	f[2] = (float)floor( f[2] * 10 + 0.5f ) / 10;
	return Vec( f );
}

/* The nearest timing marker's label (horizontally), or NULL */
static int AudNearestMarker( const vec3_t at, float *dist ) {
	int k, best = -1;
	float d;
	*dist = NAV_INF;
	for ( k = 0; k < navNumMarkers; k++ ) {
		if ( navMarkers[k].node < 0 ) continue;
		d = Horizontal( navNodes[navMarkers[k].node].at, at );
		if ( d < *dist ) { *dist = d; best = k; }
	}
	return best;
}

static int AudGridCoarse( int n ) {
	int c = navNodes[n].cell, cx, cy;
	if ( c < 0 ) return 0;
	cx = cellX0 + c % cellW;
	cy = cellY0 + c / cellW;
	return ( ( cx % audCoarse + audCoarse ) % audCoarse ) == 0 && ( ( cy % audCoarse + audCoarse ) % audCoarse ) == 0;
}

/* --- first contact ------------------------------------------------------------- */

typedef struct { int found; int a, b; float ta, tb; double pairs; } audContact_t;

static const float *audKey;
static int QDECL AudByKey( const void *x, const void *y ) {
	int i = *(const int *)x, j = *(const int *)y;
	if ( audKey[i] != audKey[j] ) return audKey[i] < audKey[j] ? -1 : 1;
	return i - j;
}

/* The earliest moment a spot one side has reached (time ta) sees a spot the
 * other has (tb): every pair taken in the order of the later of its two
 * times, so the first that sees is the earliest. Grid spots only. */
static void AudFirstContact( const float *ta, const float *tb, audContact_t *c ) {
	int *A = malloc( ( navGridNodes + 1 ) * sizeof( int ) ), *B = malloc( ( navGridNodes + 1 ) * sizeof( int ) );
	int nA = 0, nB = 0, iA = 0, iB = 0, i, n;
	memset( c, 0, sizeof( *c ) );
	for ( n = 0; n < navGridNodes; n++ ) {
		if ( ta[n] < NAV_INF ) A[nA++] = n;
		if ( tb[n] < NAV_INF ) B[nB++] = n;
	}
	audKey = ta;
	if ( nA ) qsort( A, nA, sizeof( int ), AudByKey );
	audKey = tb;
	if ( nB ) qsort( B, nB, sizeof( int ), AudByKey );
	while ( iA < nA || iB < nB ) {
		if ( iB >= nB || ( iA < nA && ta[A[iA]] <= tb[B[iB]] ) ) {
			int a = A[iA++];
			for ( i = 0; i < iB; i++ ) {
				c->pairs++;
				if ( AudSees( &audNodes[a], &audNodes[B[i]] ) ) { c->a = a; c->b = B[i]; c->found = 1; break; }
			}
		} else {
			int b = B[iB++];
			for ( i = 0; i < iA; i++ ) {
				c->pairs++;
				if ( AudSees( &audNodes[A[i]], &audNodes[b] ) ) { c->a = A[i]; c->b = b; c->found = 1; break; }
			}
		}
		if ( c->found ) break;
	}
	if ( c->found ) {
		c->ta = ta[c->a];
		c->tb = tb[c->b];
	}
	free( A ); free( B );
}

/* --- areas: spots a side reaches soon, a marker's neighbourhood, plant spots --- */

typedef struct { const audSpot_t **s; int num, max; } audSet_t;

static void AudSetAdd( audSet_t *set, const audSpot_t *s ) {
	if ( set->num == set->max ) {
		set->max = set->max ? set->max * 2 : 64;
		set->s = realloc( set->s, set->max * sizeof( *set->s ) );
	}
	set->s[set->num++] = s;
}

/* A side's start area: the grid spots it reaches within ms running, and its starts */
static void AudStartArea( int team, float ms, audSet_t *set ) {
	int n, i;
	set->num = 0;
	for ( i = 0; i < navNumStarts; i++ ) {
		if ( navStarts[i].pool == audTeams[team].pool && navStarts[i].node >= 0 ) AudSetAdd( set, &audNodes[navStarts[i].node] );
	}
	for ( n = 0; n < navGridNodes; n++ ) if ( audTeams[team].run[n] <= ms ) AudSetAdd( set, &audNodes[n] );
}

/* A timing marker's neighbourhood: its spot and the reached grid spots
 * within AUD_MARKER_NEAR of it on its floor */
static void AudMarkerArea( int k, audSet_t *set ) {
	int n, m = navMarkers[k].node;
	set->num = 0;
	if ( m < 0 ) return;
	AudSetAdd( set, &audNodes[m] );
	for ( n = 0; n < navGridNodes; n++ ) {
		if ( audReached[n] && Horizontal( navNodes[n].at, navNodes[m].at ) <= AUD_MARKER_NEAR &&
			fabs( navNodes[n].at[2] - navNodes[m].at[2] ) <= STEPSIZE ) AudSetAdd( set, &audNodes[n] );
	}
}

/* Where a planter stands: every AUD_PLANT_STEP units, each floor a standing
 * box rests on (as FindReach drops it) within the site's radius whose
 * standing eye sees the site (navgraph's NavInZone, SND_Near), on floor a
 * side reaches */
static int AudPlantSpots( const navSite_t *s, audSpot_t **out ) {
	const float *o = ents[s->ent].origin;
	float r = s->radius, x, y, z, bottom;
	vec3_t start, end;
	trace_t tr;
	int num = 0, max = 0, node;
	*out = NULL;
	for ( x = (float)floor( ( o[0] - r ) / AUD_PLANT_STEP ) * AUD_PLANT_STEP + AUD_PLANT_STEP * 0.5f; x <= o[0] + r; x += AUD_PLANT_STEP ) {
		for ( y = (float)floor( ( o[1] - r ) / AUD_PLANT_STEP ) * AUD_PLANT_STEP + AUD_PLANT_STEP * 0.5f; y <= o[1] + r; y += AUD_PLANT_STEP ) {
			z = o[2] + r;
			bottom = o[2] - r - 1;
			while ( z > bottom ) {
				VectorSet( start, x, y, z );
				VectorSet( end, x, y, bottom );
				Trace( &tr, start, playerMins, playerMaxs, end, ENTITYNUM_NONE, MASK_PLAYERSOLID );
				if ( tr.startsolid || tr.allsolid ) { z -= MC_GRID; continue; }
				if ( tr.fraction == 1.0f ) break;
				if ( tr.plane.normal[2] >= MIN_WALK_NORMAL && NavInZone( s, tr.endpos ) ) {
					node = AudNodeAt( tr.endpos );
					if ( node >= 0 && audReached[node] ) {
						if ( num == max ) { max = max ? max * 2 : 64; *out = realloc( *out, max * sizeof( **out ) ); }
						AudSpotInit( &( *out )[num++], tr.endpos, node );
					}
				}
				z = tr.endpos[2] + MINS_Z - DEFAULT_HEIGHT - 1;
			}
		}
	}
	return num;
}

/* How many planters any viewer of the set sees */
static int AudExposure( const audSet_t *viewers, const audSpot_t *planters, int numPlanters ) {
	int p, v, seen = 0;
	for ( p = 0; p < numPlanters; p++ ) {
		for ( v = 0; v < viewers->num; v++ ) if ( AudSeesPlanter( viewers->s[v], &planters[p] ) ) break;
		if ( v < viewers->num ) seen++;
	}
	return seen;
}

/* --- jumps: perches, shortcuts, escapes --------------------------------------- */

#define AUD_MAX_RATES       12
#define AUD_RATE_MAX_MSEC   33      /* the command lengths measured: 30 fps and faster */
#define AUD_EARLY           4       /* jumps pressed up to this many commands before the edge */
#define AUD_UP_CELLS        1       /* a rise is tried from the reached floor this many cells from it */
#define AUD_EDGE_PROBE      48.0f   /* a take-off: the floor ends this near, the way of the target */
#define AUD_BINS            16      /* aims a take-off: one per kind and 22.5 degrees */
#define AUD_MAX_FALL        512.0f  /* lower floor tried down to this far below */
#define AUD_MAX_AIR_MS      3000
#define AUD_SETTLE_MS       600
#define AUD_SHORTCUT_MS     1500.0f /* a shortcut saves at least this much on the graph's way */
#define AUD_PERCH_MARK      128.0f  /* a perch_<label> marker this near a landing (horizontally) marks it intended */
#define AUD_PERCH_MARK_Z    96.0f   /* ... and this near in height */
#define AUD_ESCAPE_RAYS     16      /* sight over the outer wall: this many ways ... */
#define AUD_BLOCKED         0.5f    /* a run against a face: forward speed under this much of the start's */

/* the command lengths: the ones the task needs (125 fps 8 ms, 333 fps 3 ms,
 * 250 fps 4 ms, 144 fps 7 ms, 90 fps 11 ms, 60 fps 16 ms, 30 fps 33 ms) and the
 * ones that jump highest and farthest (AudMeasureRates) */
static const int audWantRates[] = { 3, 4, 7, 8, 11, 16, 33 };
static int audRates[AUD_MAX_RATES], audNumRates;
static float audRise[AUD_RATE_MAX_MSEC + 1], audSprintDist[AUD_RATE_MAX_MSEC + 1], audRunDist[AUD_RATE_MAX_MSEC + 1];
static float audMaxRise;
static int audPmoves, audRuns, audAims, audTakeoffs;

static void AudStep( int msec ) {
	move.cmd.serverTime = ps.commandTime + msec;
	Pmove( &move );
	audPmoves++;
}

static void AudCmd( float yaw, int forward, int up, int buttons ) {
	move.cmd.angles[YAW] = ( ANGLE2SHORT( yaw ) - ps.delta_angles[YAW] ) & 65535;
	move.cmd.angles[PITCH] = ( 0 - ps.delta_angles[PITCH] ) & 65535;
	move.cmd.angles[ROLL] = 0;
	move.cmd.forwardmove = (signed char)forward;
	move.cmd.rightmove = 0;
	move.cmd.upmove = (signed char)up;
	move.cmd.buttons = buttons;
}

static float AudSpeed( void ) {
	return (float)sqrt( ps.velocity[0] * ps.velocity[0] + ps.velocity[1] * ps.velocity[1] );
}

/* On navgraph's flat world (FlatTrace): a standing jump's rise and a running
 * and a sprinting jump's length (taken off on the first command, back down at
 * the take-off's height), at each command length */
static float AudFlatJump( int msec, float speed, int sprint, float *dist ) {
	float top, z0;
	int ms;
	Reset( vec3_origin );
	VectorSet( ps.origin, 0, 0, -MINS_Z + SURFACE_CLIP_EPSILON );
	ps.groundEntityNum = ENTITYNUM_WORLD;
	VectorSet( ps.velocity, speed, 0, 0 );
	move.trace = FlatTrace;
	move.pointcontents = FlatContents;
	z0 = top = ps.origin[2];
	AudCmd( 0, speed > 0 ? 127 : 0, 127, sprint ? BUTTON_SPRINT : 0 );
	AudStep( msec );
	for ( ms = msec; ms < AUD_MAX_AIR_MS; ms += msec ) {
		if ( ps.origin[2] > top ) top = ps.origin[2];
		if ( ps.groundEntityNum != ENTITYNUM_NONE ) break;
		AudCmd( 0, speed > 0 ? 127 : 0, 0, 0 );
		AudStep( msec );
	}
	*dist = ps.origin[0];
	move.trace = Trace;
	move.pointcontents = Contents;
	return top - z0;
}

static void AudMeasureRates( void ) {
	int m, k, bestRise = 0, bestDist = 0;
	float d;
	audMaxRise = 0;
	for ( m = 1; m <= AUD_RATE_MAX_MSEC; m++ ) {
		audRise[m] = AudFlatJump( m, 0, 0, &d );
		AudFlatJump( m, BG_PLAYER_SPEED, 0, &audRunDist[m] );
		AudFlatJump( m, BG_PLAYER_SPEED * BG_SPRINT_SPEED_SCALE, 1, &audSprintDist[m] );
		if ( !bestRise || audRise[m] > audRise[bestRise] ) bestRise = m;
		if ( !bestDist || audSprintDist[m] > audSprintDist[bestDist] ) bestDist = m;
	}
	audNumRates = 0;
	for ( k = 0; k < (int)ARRAY_LEN( audWantRates ); k++ ) audRates[audNumRates++] = audWantRates[k];
	for ( k = 0; k < audNumRates && audRates[k] != bestRise; k++ ) {}
	if ( k == audNumRates ) audRates[audNumRates++] = bestRise;
	for ( k = 0; k < audNumRates && audRates[k] != bestDist; k++ ) {}
	if ( k == audNumRates ) audRates[audNumRates++] = bestDist;
	for ( k = 1; k < audNumRates; k++ ) {	/* sorted */
		int j, v = audRates[k];
		for ( j = k; j > 0 && audRates[j - 1] > v; j-- ) audRates[j] = audRates[j - 1];
		audRates[j] = v;
	}
	for ( k = 0; k < audNumRates; k++ ) if ( audRise[audRates[k]] > audMaxRise ) audMaxRise = audRise[audRates[k]];
}

/* How far across a jump can carry the box to floor dz above the take-off:
 * the highest rise's take-off speed (sqrt(2 g rise)) and the sprint's ground
 * speed, the box's width either end and a cell for where the spots sit */
static float AudReach( float dz ) {
	float g = DEFAULT_GRAVITY, up = (float)sqrt( 2 * g * audMaxRise ), h = BG_PLAYER_SPEED * BG_SPRINT_SPEED_SCALE, t;
	if ( dz > audMaxRise ) return 0;
	t = ( up + (float)sqrt( up * up - 2 * g * dz ) ) / g;
	return h * t + 4 * PLAYER_WIDTH + navGrid;
}

/* --- the play space ---------------------------------------------------------- */

static char *audOutsideCell;	/* a grid cell out of the play space (AudOutside) */
static int audOutsideCells;

/* Out of the play space: floor no side reaches at the sides' own level (no
 * higher than a step above the nearest reached floor: not a roof, a cover top
 * or a wall top, which are perches), under open air at a standing eye's height
 * above it, in a patch of AUD_OUTSIDE_MIN cells or more - the ground beyond a
 * low outer wall, a yard nobody is let into. */
#define AUD_OUTSIDE_MIN 4
static void AudOutside( void ) {
	int numCells = cellW * cellH, c, n, i, j, head, tail = 0, k, cols = navGrid / NAV_SUB;
	char *reached = calloc( numCells, 1 ), *cand = calloc( numCells, 1 );
	float *ref = malloc( numCells * sizeof( float ) );
	int *queue = malloc( ( numCells + 1 ) * sizeof( int ) ), *seen = calloc( numCells, sizeof( int ) );
	static const int d4[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
	audOutsideCell = calloc( numCells, 1 );
	audOutsideCells = 0;
	for ( n = 0; n < navGridNodes; n++ ) {
		c = navNodes[n].cell;
		if ( c < 0 || !audReached[n] ) continue;
		if ( !reached[c] || navNodes[n].at[2] > ref[c] ) ref[c] = navNodes[n].at[2];
		reached[c] = 1;
	}
	/* each cell's level: the nearest reached floor's, the lowest of those as
	 * near (breadth first; seen is the distance in cells, plus one) */
	for ( c = 0; c < numCells; c++ ) if ( reached[c] ) { seen[c] = 1; queue[tail++] = c; }
	head = 0;
	while ( head < tail ) {
		int cur = queue[head++], cx = cur % cellW, cy = cur / cellW;
		for ( k = 0; k < 4; k++ ) {
			int x = cx + d4[k][0], y = cy + d4[k][1], m;
			if ( x < 0 || y < 0 || x >= cellW || y >= cellH ) continue;
			m = y * cellW + x;
			if ( seen[m] ) {
				/* the lowest of the reached floors as near: a ledge under a
				 * roof's edge takes the ground's level, not the roof's */
				if ( seen[m] == seen[cur] + 1 && ref[cur] < ref[m] ) ref[m] = ref[cur];
				continue;
			}
			seen[m] = seen[cur] + 1;
			ref[m] = ref[cur];
			queue[tail++] = m;
		}
	}
	if ( !tail ) goto done;
	for ( c = 0; c < numCells; c++ ) {
		qboolean low = qfalse, open = qfalse;
		if ( reached[c] ) continue;
		for ( n = cellFirst[c]; n < cellFirst[c] + cellCount[c]; n++ ) {
			if ( navNodes[n].at[2] <= ref[c] + STEPSIZE ) low = qtrue;
		}
		if ( !low ) continue;
		for ( j = 0; j < cols && !open; j++ ) {
			for ( i = 0; i < cols && !open; i++ ) {
				vec3_t p;
				VectorSet( p, (float)( ( cellX0 + c % cellW ) * navGrid + i * NAV_SUB + NAV_SUB / 2 ),
					(float)( ( cellY0 + c / cellW ) * navGrid + j * NAV_SUB + NAV_SUB / 2 ), ref[c] + DEFAULT_VIEWHEIGHT );
				if ( Contents( p, ENTITYNUM_NONE ) & MASK_SHOT ) continue;
				if ( CM_NumClusters() > 1 && CM_LeafCluster( CM_PointLeafnum( p ) ) < 0 ) continue;
				open = qtrue;
			}
		}
		cand[c] = open;
	}
	/* patches of them */
	memset( seen, 0, numCells * sizeof( int ) );
	for ( c = 0; c < numCells; c++ ) {
		int size;
		if ( !cand[c] || seen[c] ) continue;
		head = tail = 0;
		seen[c] = 1;
		queue[tail++] = c;
		while ( head < tail ) {
			int cur = queue[head++], cx = cur % cellW, cy = cur / cellW;
			for ( k = 0; k < 4; k++ ) {
				int x = cx + d4[k][0], y = cy + d4[k][1], m;
				if ( x < 0 || y < 0 || x >= cellW || y >= cellH ) continue;
				m = y * cellW + x;
				if ( seen[m] || !cand[m] ) continue;
				seen[m] = 1;
				queue[tail++] = m;
			}
		}
		size = tail;
		if ( size < AUD_OUTSIDE_MIN ) continue;
		for ( k = 0; k < size; k++ ) audOutsideCell[queue[k]] = 1;
		audOutsideCells += size;
	}
done:
	free( reached ); free( cand ); free( ref ); free( queue ); free( seen );
}

static int AudOutsideAt( const vec3_t at ) {
	int c = NavCellOf( at );
	return c >= 0 && audOutsideCell[c];
}

/* Why a standing origin is out of the play space, or NULL: unreached says the
 * floor is one nobody reaches (then a look over the outer wall counts too) */
static const char *AudEscape( const vec3_t at, qboolean unreached ) {
	vec3_t eye, end, down;
	trace_t tr;
	int k, d;
	static const float dists[4] = { 64, 128, 256, 512 };
	VectorCopy( at, eye );
	eye[2] += DEFAULT_VIEWHEIGHT;
	if ( CM_NumClusters() > 1 && CM_LeafCluster( CM_PointLeafnum( eye ) ) < 0 ) return "outside the sealed map";
	if ( AudOutsideAt( at ) ) return "outside the play space (beyond the floor the sides reach)";
	VectorCopy( at, down );
	down[2] -= 2;
	Trace( &tr, at, playerMins, playerMaxs, down, ENTITYNUM_NONE, MASK_PLAYERSOLID );
	if ( tr.fraction < 1.0f && ( tr.surfaceFlags & SURF_SKY ) ) return "on top of a sky brush";
	if ( !unreached || !audOutsideCells ) return NULL;
	for ( k = 0; k < AUD_ESCAPE_RAYS; k++ ) {
		float a = (float)( 2 * M_PI * k / AUD_ESCAPE_RAYS );
		for ( d = 0; d < 4; d++ ) {
			VectorSet( end, eye[0] + dists[d] * (float)cos( a ), eye[1] + dists[d] * (float)sin( a ), eye[2] );
			if ( !AudOutsideAt( end ) || !AudClear( eye, end ) ) continue;
			return "in sight of the outside, over the outer wall";
		}
	}
	return NULL;
}

/* --- the graph's own way from a take-off spot (for shortcuts) -------------------- */

static float *audLocal, *audLocalSprint, *audLocalMeter;
static int *audLocalSprinting, *audTouched, audNumTouched;
static navHeap_t *audHeap;
static float audLocalCut;

/* Running and sprinting (a full meter, one label a spot) from src, as far as
 * audLocalCut; spots farther are left at NAV_INF */
static void AudLocal( int src ) {
	int k, size = 0, pass;
	for ( k = 0; k < audNumTouched; k++ ) {
		audLocal[audTouched[k]] = audLocalSprint[audTouched[k]] = NAV_INF;
	}
	audNumTouched = 0;
	for ( pass = 0; pass < 2; pass++ ) {
		float *dist = pass ? audLocalSprint : audLocal;
		if ( dist[src] >= NAV_INF && !pass ) audTouched[audNumTouched++] = src;
		dist[src] = 0;
		audLocalMeter[src] = 0;
		audLocalSprinting[src] = 1;
		HeapPush( audHeap, &size, 0, src );
		while ( size ) {
			navHeap_t top = HeapPop( audHeap, &size );
			if ( top.d > dist[top.n] ) continue;
			for ( k = outStart[top.n]; k < outStart[top.n + 1]; k++ ) {
				const navEdge_t *e = &navEdges[outList[k]];
				float t, m;
				int s;
				if ( pass ) AudSprintEdge( top.d, audLocalMeter[top.n], audLocalSprinting[top.n], e, &t, &m, &s );
				else { t = top.d + e->ms; m = 0; s = 0; }
				if ( t > audLocalCut || t >= dist[e->to] ) continue;
				if ( audLocal[e->to] >= NAV_INF && audLocalSprint[e->to] >= NAV_INF ) audTouched[audNumTouched++] = e->to;
				dist[e->to] = t;
				if ( pass ) { audLocalMeter[e->to] = m; audLocalSprinting[e->to] = s; }
				HeapPush( audHeap, &size, t, e->to );
			}
		}
	}
}

/* --- the jump runs -------------------------------------------------------------- */

typedef struct { playerState_t ps; pmove_t move; } audState_t;

static void AudSave( audState_t *s ) { s->ps = ps; s->move = move; }
static void AudLoad( const audState_t *s ) { ps = s->ps; move = s->move; pm = &move; }

#define AUD_RUN     1
#define AUD_SPRINT  2
#define AUD_STAND   4
#define AUD_RUNOFF  (-1)    /* how: ran off the edge, no jump */
#define AUD_STANDING 100    /* how: a standing jump from the spot */

#define AUD_STRAFE_DEG 55.0f	/* air-strafed: the view held this far off the velocity (PM_AirMove's gain) */

typedef struct {
	int from, aim;		/* the take-off spot and the spot aimed at */
	float yaw;
	int msec, speed, how, steered;
	int strafe;			/* air-strafed: the view AUD_STRAFE_DEG left (1) or right (-1) of the velocity, or 0 */
	int startMs;		/* commands run before this branch's own, in ms */
} audTry_t;

#define AUD_PERCH    0
#define AUD_SHORTCUT 1
#define AUD_ESCAPE   2
static const char *audFindNames[3] = { "perch", "shortcut", "escape" };

typedef struct {
	int kind, key, key2, count, rateMask, speedMask, landNode, marker;
	audTry_t ex;		/* the example */
	vec3_t from, land, lo, hi;
	float saved;		/* a shortcut: the time saved (at least, when beyond the graph's look) */
	int savedAtLeast;
	const char *why;	/* an escape: how */
	int walked;			/* an escape the graph walks into (no jump) */
} audFind_t;

static audFind_t *audFinds;
static int audNumFinds, audMaxFinds;
static int *audRegion;		/* grid spots: their floor's region (AudRegions); -1 elsewhere */
static int *audLevel;		/* grid spots: their level floor's region (AudRegions); -1 elsewhere */

static int AudRateIndex( int msec ) {
	int k;
	for ( k = 0; k < audNumRates; k++ ) if ( audRates[k] == msec ) return k;
	return 0;
}

/* the example a finding shows: the longest command first (the commonest
 * frame rates), running before sprinting before standing, unsteered and not
 * air-strafed, the press nearest the edge, then the take-off spot */
static int AudBetter( const audTry_t *a, const audTry_t *b ) {
	if ( a->msec != b->msec ) return a->msec > b->msec;
	if ( a->speed != b->speed ) return a->speed < b->speed;
	if ( !a->strafe != !b->strafe ) return !a->strafe;
	if ( a->steered != b->steered ) return a->steered < b->steered;
	if ( a->how != b->how ) return a->how < b->how;
	if ( a->from != b->from ) return a->from < b->from;
	return a->aim < b->aim;
}

/* kind, and the key (key2 too) it is grouped by */
static void AudRecord( int kind, int key, int key2, const audTry_t *t, const vec3_t land, int landNode, float saved,
		int atLeast, const char *why ) {
	audFind_t *f;
	int i, k;
	for ( i = 0; i < audNumFinds; i++ ) {
		if ( audFinds[i].kind == kind && audFinds[i].key == key && audFinds[i].key2 == key2 ) break;
	}
	if ( i == audNumFinds ) {
		if ( audNumFinds == audMaxFinds ) {
			audMaxFinds = audMaxFinds ? audMaxFinds * 2 : 32;
			audFinds = realloc( audFinds, audMaxFinds * sizeof( *audFinds ) );
		}
		f = &audFinds[audNumFinds++];
		memset( f, 0, sizeof( *f ) );
		f->kind = kind;
		f->key = key;
		f->key2 = key2;
		f->marker = -1;
		VectorCopy( land, f->lo );
		VectorCopy( land, f->hi );
		f->ex = *t;
		VectorCopy( navNodes[t->from].at, f->from );
		VectorCopy( land, f->land );
		f->landNode = landNode;
		f->saved = saved;
		f->savedAtLeast = atLeast;
		f->why = why;
	} else {
		f = &audFinds[i];
		if ( kind == AUD_SHORTCUT ? saved > f->saved + 0.5f || ( fabs( saved - f->saved ) <= 0.5f && AudBetter( t, &f->ex ) ) :
			AudBetter( t, &f->ex ) ) {
			f->ex = *t;
			VectorCopy( navNodes[t->from].at, f->from );
			VectorCopy( land, f->land );
			f->landNode = landNode;
			f->saved = saved;
			f->savedAtLeast = atLeast;
			f->why = why;
		}
	}
	f->count++;
	f->rateMask |= 1 << AudRateIndex( t->msec );
	f->speedMask |= t->speed;
	for ( k = 0; k < 3; k++ ) {
		if ( land[k] < f->lo[k] ) f->lo[k] = land[k];
		if ( land[k] > f->hi[k] ) f->hi[k] = land[k];
	}
}

/* The floor a box resting at an origin stands on: a grid spot at that
 * height in its cell or the cells around (the box can rest over an edge, its
 * middle off the floor), the nearest */
static int AudLandingNode( const vec3_t at ) {
	int c = NavCellOf( at ), cx, cy, dx, dy, n, best = -1, i, j, k;
	float bd = NAV_INF, d;
	if ( c < 0 ) return -1;
	/* the columns around the box's middle (NAV_SUB apart): one whose box
	 * rests at this height stands on this floor, and the column's floor
	 * belongs to a spot (a stair's steps are one spot); the nearest */
	i = FloorDiv( (int)floor( at[0] ), NAV_SUB ) - colX0;
	j = FloorDiv( (int)floor( at[1] ), NAV_SUB ) - colY0;
	for ( dy = -1; dy <= 1; dy++ ) {
		for ( dx = -1; dx <= 1; dx++ ) {
			int col;
			if ( i + dx < 0 || j + dy < 0 || i + dx >= colW || j + dy >= colH ) continue;
			col = ( j + dy ) * colW + i + dx;
			for ( k = colFirst[col]; k < colFirst[col] + colCount[col]; k++ ) {
				vec3_t p;
				if ( colFloors[k].node < 0 || fabs( colFloors[k].z - at[2] ) > 1.0f ) continue;
				VectorSet( p, ColX( i + dx ), ColY( j + dy ), at[2] );
				d = Horizontal( p, at );
				if ( d < bd ) { bd = d; best = colFloors[k].node; }
			}
		}
	}
	if ( best >= 0 ) return best;
	cx = c % cellW;
	cy = c / cellW;
	for ( dy = -1; dy <= 1; dy++ ) {
		for ( dx = -1; dx <= 1; dx++ ) {
			int cell;
			if ( cx + dx < 0 || cy + dy < 0 || cx + dx >= cellW || cy + dy >= cellH ) continue;
			cell = ( cy + dy ) * cellW + cx + dx;
			for ( n = cellFirst[cell]; n < cellFirst[cell] + cellCount[cell]; n++ ) {
				if ( fabs( navNodes[n].at[2] - at[2] ) > STEPSIZE * 0.5f ) continue;
				d = Horizontal( navNodes[n].at, at );
				if ( d < bd ) { bd = d; best = n; }
			}
		}
	}
	return best;
}

/* A landing area for grouping: 128-unit squares, 64-unit heights */
static int AudBlockKey( const vec3_t at ) {
	return FloorDiv( (int)floor( at[0] ), 128 ) + 64 * 1024 * FloorDiv( (int)floor( at[2] ), 64 ) +
		1024 * FloorDiv( (int)floor( at[1] ), 128 ) + 512 + 512 * 1024;
}

/* A landing where the column grid has no spot (a stair's step too shallow
 * for a box between the next step and a wall, a strip as wide as the box):
 * the real Pmove walks from it AUD_WALK_WAYS ways for up to AUD_WALK_MS each,
 * the box sliding along what it meets; it stands on reached floor when a walk
 * comes onto a reached spot with no drop of more than a step on the way (so
 * it walks back as well). The spot, and how long the walk took, or -1. One
 * walk a column and height (audWalkMemo). */
#define AUD_WALK_WAYS 8
#define AUD_WALK_MS   3000
typedef struct { long long key; int node; float ms; } audWalkMemo_t;
static audWalkMemo_t *audWalkMemo;
static int audWalkMemoSize, audWalkMemoUsed, audWalks;

static audWalkMemo_t *AudWalkSlot( long long key ) {
	unsigned h = (unsigned)( ( (unsigned long long)key * 0x9E3779B97F4A7C15ULL ) >> 40 ) & (unsigned)( audWalkMemoSize - 1 );
	while ( audWalkMemo[h].key != -1 && audWalkMemo[h].key != key ) h = ( h + 1 ) & (unsigned)( audWalkMemoSize - 1 );
	return &audWalkMemo[h];
}

static int AudWalkOut( const vec3_t at, float *walkMs ) {
	int w, ms, node, col, i;
	long long key;
	audWalkMemo_t *m;
	float groundZ;
	col = ( FloorDiv( (int)floor( at[1] ), NAV_SUB ) - colY0 ) * colW + FloorDiv( (int)floor( at[0] ), NAV_SUB ) - colX0;
	key = (long long)col * 262144 + (long long)( (int)floor( at[2] ) + 131072 );
	if ( 2 * ( audWalkMemoUsed + 1 ) > audWalkMemoSize ) {	/* grow: at most half full */
		audWalkMemo_t *old = audWalkMemo;
		int oldSize = audWalkMemoSize;
		audWalkMemoSize = audWalkMemoSize ? audWalkMemoSize * 2 : 1024;
		audWalkMemo = malloc( audWalkMemoSize * sizeof( *audWalkMemo ) );
		for ( i = 0; i < audWalkMemoSize; i++ ) audWalkMemo[i].key = -1;
		for ( i = 0; i < oldSize; i++ ) if ( old[i].key != -1 ) *AudWalkSlot( old[i].key ) = old[i];
		free( old );
	}
	m = AudWalkSlot( key );
	if ( m->key == key ) { *walkMs = m->ms; return m->node; }
	m->key = key;
	m->node = -1;
	m->ms = 0;
	audWalkMemoUsed++;
	audWalks++;
	for ( w = 0; w < AUD_WALK_WAYS && m->node < 0; w++ ) {
		float yaw = 360.0f * w / AUD_WALK_WAYS;
		Reset( at );
		ps.groundEntityNum = ENTITYNUM_WORLD;
		groundZ = at[2];
		for ( ms = MC_MSEC; ms <= AUD_WALK_MS; ms += MC_MSEC ) {
			AudCmd( yaw, 127, 0, 0 );
			AudStep( MC_MSEC );
			if ( OnLadder() ) break;
			if ( !Grounded() ) continue;
			if ( groundZ - ps.origin[2] > STEPSIZE ) break;	/* it dropped */
			groundZ = ps.origin[2];
			node = AudLandingNode( ps.origin );
			if ( node >= 0 && audReached[node] ) {
				m->node = node;
				m->ms = (float)ms;
				break;
			}
		}
	}
	*walkMs = m->ms;
	return m->node;
}

/* Where the run came down: classified and recorded */
static void AudClassify( const audTry_t *t, const vec3_t at, int landMs ) {
	int node = AudLandingNode( at ), key;
	const char *why;
	float graph, saved, walkMs = 0;
	qboolean unreached;
	audRuns++;
	if ( node < 0 ) node = AudWalkOut( at, &walkMs );	/* floor the grid has no spot for */
	unreached = node < 0 || !audReached[node];
	/* the landing area: the floor's region, else its square */
	key = node >= 0 && audRegion[node] >= 0 ? audRegion[node] : -1 - AudBlockKey( at );
	why = AudEscape( at, unreached );
	if ( why ) {
		AudRecord( AUD_ESCAPE, key, 0, t, at, node, 0, 0, why );
		return;
	}
	if ( unreached ) {
		AudRecord( AUD_PERCH, key, 0, t, at, node, 0, 0, NULL );
		return;
	}
	/* reached floor: much sooner than the graph's own way from the take-off? */
	graph = t->speed == AUD_SPRINT ? audLocalSprint[node] : audLocal[node];
	if ( graph >= NAV_INF ) graph = audLocalCut;
	saved = graph - landMs - walkMs;
	if ( saved < AUD_SHORTCUT_MS ) return;
	/* grouped by the level floor it lands on and the region it leaves */
	AudRecord( AUD_SHORTCUT, audLevel[node] >= 0 ? audLevel[node] : node, audRegion[t->from] >= 0 ? audRegion[t->from] :
		t->from, t, at, node, saved, graph >= audLocalCut, NULL );
}

/* The rest of a run from the state it is in (its jump pressed, or running
 * off): forward held (at the aim while in the air when steered; air-strafed,
 * with the view AUD_STRAFE_DEG off the velocity, PM_AirMove's Quake 2
 * accelerate gaining speed, as a strafe jump does) until it comes down, then
 * back held, as a player stops on a perch, until it stands still. qfalse: it never came down, grabbed a ladder, or fell back below
 * floor it meant to jump onto (upLimit). */
static qboolean AudFly( const audTry_t *t, const float *steer, float upLimit, vec3_t at, int *landMs ) {
	int ms = t->startMs, elapsed;
	qboolean air = !Grounded();
	float yaw = t->yaw;
	for ( elapsed = 0; elapsed < AUD_MAX_AIR_MS; elapsed += t->msec ) {
		float y = yaw;
		if ( t->strafe && !Grounded() && ( ps.velocity[0] != 0 || ps.velocity[1] != 0 ) ) {
			y = (float)( atan2( ps.velocity[1], ps.velocity[0] ) * ( 180.0 / M_PI ) ) + t->strafe * AUD_STRAFE_DEG;
		} else if ( steer && !Grounded() && ( steer[0] != ps.origin[0] || steer[1] != ps.origin[1] ) ) {
			y = (float)( atan2( steer[1] - ps.origin[1], steer[0] - ps.origin[0] ) * ( 180.0 / M_PI ) );
		}
		AudCmd( y, 127, 0, 0 );
		AudStep( t->msec );
		ms += t->msec;
		if ( OnLadder() ) return qfalse;
		if ( !Grounded() ) {
			air = qtrue;
			if ( ps.velocity[2] < 0 && ps.origin[2] < upLimit ) return qfalse;
			continue;
		}
		if ( air ) break;
		if ( elapsed >= 300 ) return qfalse;
	}
	if ( !Grounded() ) return qfalse;
	*landMs = ms;
	for ( elapsed = 0; elapsed < AUD_SETTLE_MS; elapsed += MC_MSEC ) {
		float speed = AudSpeed();
		if ( Grounded() && speed < 1 ) break;
		if ( speed >= 1 ) yaw = (float)( atan2( ps.velocity[1], ps.velocity[0] ) * ( 180.0 / M_PI ) );
		AudCmd( yaw, Grounded() ? -127 : 0, 0, 0 );
		AudStep( MC_MSEC );
		if ( OnLadder() ) return qfalse;
	}
	if ( !Grounded() ) return qfalse;
	VectorCopy( ps.origin, at );
	return qtrue;
}

static void AudBranch( audTry_t *t, const float *steer, float upLimit ) {
	vec3_t at;
	int landMs;
	if ( AudFly( t, steer, upLimit, at, &landMs ) ) AudClassify( t, at, landMs );
}

/* Every jump toward one aim: each command length, running and sprinting
 * (pressed on the run's first command, the meter full), pressed 0 to
 * AUD_EARLY commands before the edge (the last command on the floor) or the
 * face (the first command against it: a standing jump at the face), running
 * off with no jump; for the press at the edge and the run off, in the air
 * held straight, steered at the aim, or air-strafed left or right (the view
 * AUD_STRAFE_DEG off the velocity); and a standing jump from the spot */
#define AUD_AIR_STRAIGHT 0
#define AUD_AIR_STEERED  1
#define AUD_AIR_LEFT     2
#define AUD_AIR_RIGHT    3
#define AUD_AIR_WAYS     4
static void AudAim( int from, int aim ) {
	const float *a = navNodes[from].at, *b = navNodes[aim].at;
	float yaw = (float)( atan2( b[1] - a[1], b[0] - a[0] ) * ( 180.0 / M_PI ) );
	float upLimit = b[2] - a[2] > STEPSIZE ? a[2] + STEPSIZE : -NAV_INF, maxDist = Horizontal( a, b ) + 2 * navGrid;
	audState_t ring[AUD_EARLY + 2], after;
	audTry_t t;
	int r, sp, i, k, event, evCmd, p, air;
	audAims++;
	memset( &t, 0, sizeof( t ) );
	t.from = from;
	t.aim = aim;
	t.yaw = yaw;
	for ( r = 0; r < audNumRates; r++ ) {
		t.msec = audRates[r];
		for ( sp = AUD_RUN; sp <= AUD_SPRINT; sp <<= 1 ) {
			float speed = BG_PLAYER_SPEED * ( sp == AUD_SPRINT ? BG_SPRINT_SPEED_SCALE : 1.0f );
			t.speed = sp;
			Reset( a );
			ps.groundEntityNum = ENTITYNUM_WORLD;
			VectorSet( ps.velocity, speed * (float)cos( DEG2RAD( yaw ) ), speed * (float)sin( DEG2RAD( yaw ) ), 0 );
			event = 0;
			evCmd = -1;
			for ( i = 0; i * t.msec < 2000; i++ ) {
				qboolean before = Grounded();
				AudSave( &ring[i % ( AUD_EARLY + 2 )] );
				AudCmd( yaw, 127, 0, sp == AUD_SPRINT && i == 0 ? BUTTON_SPRINT : 0 );
				AudStep( t.msec );
				if ( OnLadder() ) break;
				if ( before && !Grounded() ) { event = 1; evCmd = i; break; }
				if ( Grounded() && i > 0 && ps.velocity[0] * (float)cos( DEG2RAD( yaw ) ) + ps.velocity[1] *
					(float)sin( DEG2RAD( yaw ) ) < AUD_BLOCKED * speed ) { event = 2; evCmd = i; break; }
				if ( Horizontal( ps.origin, a ) > maxDist ) break;
			}
			if ( !event ) continue;
			AudSave( &after );
			if ( event == 1 ) {	/* ran off the edge: no jump */
				t.how = AUD_RUNOFF;
				t.startMs = ( evCmd + 1 ) * t.msec;
				for ( air = 0; air < AUD_AIR_WAYS; air++ ) {
					AudLoad( &after );
					t.steered = air == AUD_AIR_STEERED;
					t.strafe = air == AUD_AIR_LEFT ? 1 : air == AUD_AIR_RIGHT ? -1 : 0;
					AudBranch( &t, t.steered ? b : NULL, upLimit );
				}
			}
			for ( k = 0; k <= AUD_EARLY; k++ ) {
				p = event == 1 ? evCmd - k : evCmd + 1 - k;
				if ( p < 0 || p < evCmd + 1 - ( AUD_EARLY + 1 ) ) continue;
				/* the press at the edge every way in the air; the earlier ones held straight */
				for ( air = 0; air < ( k == 0 ? AUD_AIR_WAYS : 1 ); air++ ) {
					if ( p == evCmd + 1 ) AudLoad( &after );
					else AudLoad( &ring[p % ( AUD_EARLY + 2 )] );
					if ( !Grounded() ) break;
					t.how = k;
					t.steered = air == AUD_AIR_STEERED;
					t.strafe = air == AUD_AIR_LEFT ? 1 : air == AUD_AIR_RIGHT ? -1 : 0;
					t.startMs = ( p + 1 ) * t.msec;
					AudCmd( yaw, 127, 127, sp == AUD_SPRINT && p == 0 ? BUTTON_SPRINT : 0 );
					AudStep( t.msec );
					AudBranch( &t, t.steered ? b : NULL, upLimit );
				}
			}
			t.steered = t.strafe = 0;
		}
		/* standing still at the spot */
		t.speed = AUD_STAND;
		t.how = AUD_STANDING;
		t.steered = 0;
		t.startMs = t.msec;
		Reset( a );
		ps.groundEntityNum = ENTITYNUM_WORLD;
		AudCmd( yaw, 127, 127, 0 );
		AudStep( t.msec );
		AudBranch( &t, NULL, upLimit );
	}
}

/* --- take-offs and aims ------------------------------------------------------- */

#define AUD_KEEP 4	/* candidates kept a way and kind, nearest first */
typedef struct { int node; float h; } audCand_t;

static int AudBin( float dx, float dy ) {
	return (int)floor( atan2( dy, dx ) / ( 2 * M_PI / AUD_BINS ) + 0.5 ) & ( AUD_BINS - 1 );
}

static qboolean AudBoxClear( const vec3_t from, const vec3_t to ) {
	trace_t tr;
	Trace( &tr, from, playerMins, playerMaxs, to, ENTITYNUM_NONE, MASK_PLAYERSOLID );
	return !tr.startsolid && !tr.allsolid && ( tr.fraction == 1.0f || Distance( tr.endpos, to ) <= 1.0f );
}

/* What the floor does a little way (AUD_EDGE_PROBE) from a spot, one of the
 * AUD_BINS ways: 1 it ends (a drop, a pit), 2 something a jump's rise clears
 * stands in the way, 0 neither (the floor goes on, or a wall) */
static int AudProbe( int a, int bin ) {
	const float *at = navNodes[a].at;
	float yaw = (float)( 2 * M_PI * bin / AUD_BINS ), d;
	vec3_t q, hi, top, down;
	trace_t tr;
	for ( d = NAV_SUB; d <= AUD_EDGE_PROBE; d += NAV_SUB ) {
		VectorSet( q, at[0] + d * (float)cos( yaw ), at[1] + d * (float)sin( yaw ), at[2] + STEPSIZE );
		if ( !BoxClear( q, playerMins, playerMaxs, MASK_PLAYERSOLID ) ) {
			VectorCopy( at, top );
			top[2] += audMaxRise;
			VectorCopy( q, hi );
			hi[2] = top[2];
			return AudBoxClear( at, top ) && AudBoxClear( top, hi ) ? 2 : 0;
		}
		VectorCopy( q, down );
		down[2] -= 2 * STEPSIZE;
		Trace( &tr, q, playerMins, playerMaxs, down, ENTITYNUM_NONE, MASK_PLAYERSOLID );
		if ( tr.fraction == 1.0f || tr.plane.normal[2] < MIN_WALK_NORMAL ) return 1;
	}
	return 0;
}

/* Whether a jump from a could plausibly come down at b: the box clears the
 * way up to the highest rise, across and down onto b, or (b no higher than a
 * step) across at a's height and down */
static qboolean AudFlightClear( int a, int b ) {
	const float *p = navNodes[a].at, *q = navNodes[b].at;
	vec3_t top, over;
	VectorCopy( p, top );
	top[2] += audMaxRise;
	VectorSet( over, q[0], q[1], top[2] );
	if ( AudBoxClear( p, top ) && AudBoxClear( top, over ) && AudBoxClear( over, q ) ) return qtrue;
	if ( q[2] - p[2] > STEPSIZE ) return qfalse;
	VectorSet( over, q[0], q[1], p[2] );
	return AudBoxClear( p, over ) && AudBoxClear( over, q );
}

static void AudKeep( audCand_t *list, int b, float h ) {
	int i, j;
	for ( i = 0; i < AUD_KEEP; i++ ) {
		if ( list[i].node < 0 || h < list[i].h ) {
			for ( j = AUD_KEEP - 1; j > i; j-- ) list[j] = list[j - 1];
			list[i].node = b;
			list[i].h = h;
			return;
		}
	}
}

/* Whether the floor goes on between two neighbouring spots: a box set down
 * halfway between them stands on floor at their height (two crate tops side
 * by side do not: the floor between them is lower) */
static qboolean AudFloorBetween( const float *p, const float *q ) {
	vec3_t mid, down;
	trace_t tr;
	float lo = p[2] < q[2] ? p[2] : q[2], hi = p[2] < q[2] ? q[2] : p[2];
	VectorSet( mid, ( p[0] + q[0] ) * 0.5f, ( p[1] + q[1] ) * 0.5f, hi + STEPSIZE );
	VectorSet( down, mid[0], mid[1], lo - STEPSIZE );
	Trace( &tr, mid, playerMins, playerMaxs, down, ENTITYNUM_NONE, MASK_PLAYERSOLID );
	return !tr.startsolid && tr.fraction < 1.0f && tr.plane.normal[2] >= MIN_WALK_NORMAL && tr.endpos[2] >= lo - 1.0f;
}

/* The floor's regions, for grouping findings: grid spots joined to the
 * spots of the cells around at their height (a step apart, the floor going
 * on between them) that a side reaches as they are, or does not. Reached
 * floor is mostly one region (stairs join a roof to the ground), so a
 * shortcut is grouped by the level floor it lands on: the same, its spots at
 * most AUD_LEVEL apart in height (a roof, a platform, the ground, a stair's
 * step), and the region it leaves */
#define AUD_LEVEL ( STEPSIZE * 0.5f )
static void AudRegions( void ) {
	int *parent = malloc( ( navGridNodes + 1 ) * sizeof( int ) ), a, b, cx, cy, dx, dy;
	int *level = malloc( ( navGridNodes + 1 ) * sizeof( int ) );
	audRegion = malloc( ( navNumNodes + 1 ) * sizeof( int ) );
	audLevel = malloc( ( navNumNodes + 1 ) * sizeof( int ) );
	for ( a = 0; a < navGridNodes; a++ ) parent[a] = level[a] = a;
	for ( a = 0; a < navGridNodes; a++ ) {
		if ( navNodes[a].cell < 0 ) continue;
		cx = navNodes[a].cell % cellW;
		cy = navNodes[a].cell / cellW;
		for ( dy = 0; dy <= 1; dy++ ) {
			for ( dx = -1; dx <= 1; dx++ ) {
				int cell;
				if ( ( !dy && dx < 0 ) || cx + dx < 0 || cy + dy >= cellH || cx + dx >= cellW ) continue;
				cell = ( cy + dy ) * cellW + cx + dx;
				for ( b = cellFirst[cell]; b < cellFirst[cell] + cellCount[cell]; b++ ) {
					if ( b == a || !audReached[b] != !audReached[a] ||
						fabs( navNodes[b].at[2] - navNodes[a].at[2] ) > STEPSIZE ) continue;
					if ( UfFind( parent, a ) == UfFind( parent, b ) &&
						( fabs( navNodes[b].at[2] - navNodes[a].at[2] ) > AUD_LEVEL || UfFind( level, a ) == UfFind( level, b ) ) ) {
						continue;
					}
					if ( !AudFloorBetween( navNodes[a].at, navNodes[b].at ) ) continue;
					parent[UfFind( parent, a )] = UfFind( parent, b );
					if ( fabs( navNodes[b].at[2] - navNodes[a].at[2] ) <= AUD_LEVEL ) level[UfFind( level, a )] = UfFind( level, b );
				}
			}
		}
	}
	for ( a = 0; a < navNumNodes; a++ ) {
		audRegion[a] = a < navGridNodes ? UfFind( parent, a ) : -1;
		audLevel[a] = a < navGridNodes ? UfFind( level, a ) : -1;
	}
	free( parent ); free( level );
}

static double audJumpSeconds;
static int audAimsUp, audAimsAcross, audAimsShort;

#define AUD_REGIONS 32	/* unreached regions in a take-off's reach (the nearest kept) */
typedef struct { int region; audCand_t c[AUD_KEEP]; } audRegionCands_t;

/* Every take-off and its aims (see the top of the file): each unreached
 * region in reach, at its nearest spot a jump could come down on; and in
 * each of the AUD_BINS ways, the nearest reached spot the graph's own way to
 * is a shortcut's worth longer */
static void AudJumps( void ) {
	int a, b, k, bin, dx, dy, rc, numRegions;
	audCand_t shortc[AUD_BINS][AUD_KEEP];
	audRegionCands_t regions[AUD_REGIONS];
	int probe[AUD_BINS];
	float far = AudReach( -AUD_MAX_FALL );
	clock_t t0 = clock();
	audLocal = malloc( ( navNumNodes + 1 ) * sizeof( float ) );
	audLocalSprint = malloc( ( navNumNodes + 1 ) * sizeof( float ) );
	audLocalMeter = malloc( ( navNumNodes + 1 ) * sizeof( float ) );
	audLocalSprinting = malloc( ( navNumNodes + 1 ) * sizeof( int ) );
	audTouched = malloc( ( navNumNodes + 1 ) * sizeof( int ) );
	audHeap = malloc( ( navNumEdges + navNumNodes + 16 ) * sizeof( *audHeap ) );
	for ( a = 0; a < navNumNodes; a++ ) audLocal[a] = audLocalSprint[a] = NAV_INF;
	audNumTouched = 0;
	audLocalCut = AUD_SHORTCUT_MS + AUD_MAX_AIR_MS;
	AudRegions();
	rc = (int)ceil( far / navGrid );
	for ( a = 0; a < navGridNodes; a++ ) {
		int covered = 0, e, cx, cy, localDone = 0, aims = 0;
		const navNode_t *na = &navNodes[a];
		if ( !audReached[a] || na->cell < 0 ) continue;
		cx = na->cell % cellW;
		cy = na->cell / cellW;
		/* the ways the graph walks on at this height or higher (NavExpandGaps) */
		for ( e = outStart[a]; e < outStart[a + 1]; e++ ) {
			const navNode_t *nb = &navNodes[navEdges[outList[e]].to];
			int ex, ey;
			if ( nb->special || nb->cell < 0 || nb->at[2] < na->at[2] - STEPSIZE ) continue;
			ex = nb->cell % cellW - cx;
			ey = nb->cell / cellW - cy;
			if ( ( ex || ey ) && abs( ex ) <= 1 && abs( ey ) <= 1 ) covered |= 1 << NavOctant( (float)ex, (float)ey );
		}
		for ( bin = 0; bin < AUD_BINS; bin++ ) {
			probe[bin] = -1;
			for ( k = 0; k < AUD_KEEP; k++ ) shortc[bin][k].node = -1;
		}
		numRegions = 0;
		for ( dy = -rc; dy <= rc; dy++ ) {
			for ( dx = -rc; dx <= rc; dx++ ) {
				int cell;
				if ( cx + dx < 0 || cy + dy < 0 || cx + dx >= cellW || cy + dy >= cellH ) continue;
				cell = ( cy + dy ) * cellW + cx + dx;
				for ( b = cellFirst[cell]; b < cellFirst[cell] + cellCount[cell]; b++ ) {
					float dz = navNodes[b].at[2] - na->at[2], h, ox, oy;
					qboolean up = dz > STEPSIZE, farUp;
					if ( b == a || dz > audMaxRise || dz < -AUD_MAX_FALL ) continue;
					h = Horizontal( na->at, navNodes[b].at );
					if ( h > AudReach( dz ) || h < 1 ) continue;
					farUp = up && ( abs( dx ) > AUD_UP_CELLS || abs( dy ) > AUD_UP_CELLS );
					ox = navNodes[b].at[0] - na->at[0];
					oy = navNodes[b].at[1] - na->at[1];
					bin = AudBin( ox, oy );
					if ( !up || farUp ) {
						/* across, down, or up across a gap: from an edge the graph does not walk on from */
						if ( covered & ( 1 << NavOctant( ox, oy ) ) ) continue;
						if ( probe[bin] < 0 ) probe[bin] = AudProbe( a, bin );
						if ( !probe[bin] || ( farUp && probe[bin] != 1 ) ) continue;
					}
					if ( audReached[b] ) {
						float graph;
						if ( !localDone ) { AudLocal( a ); localDone = 1; }
						graph = audLocal[b] < NAV_INF ? audLocal[b] : audLocalCut;
						if ( graph - 1000.0f * h / BG_PLAYER_SPEED < AUD_SHORTCUT_MS ) continue;
						AudKeep( shortc[bin], b, h );
					} else {
						int r;
						for ( r = 0; r < numRegions && regions[r].region != audRegion[b]; r++ ) {}
						if ( r == numRegions ) {
							if ( numRegions == AUD_REGIONS ) {
								/* full: the region whose nearest spot is farthest makes way */
								int far2 = 0;
								for ( r = 1; r < numRegions; r++ ) if ( regions[r].c[0].h > regions[far2].c[0].h ) far2 = r;
								if ( regions[far2].c[0].h <= h ) continue;
								r = far2;
							} else {
								numRegions++;
							}
							regions[r].region = audRegion[b];
							for ( k = 0; k < AUD_KEEP; k++ ) regions[r].c[k].node = -1;
						}
						AudKeep( regions[r].c, b, h );
					}
				}
			}
		}
		for ( k = 0; k < numRegions; k++ ) {
			int j;
			for ( j = 0; j < AUD_KEEP && regions[k].c[j].node >= 0; j++ ) {
				b = regions[k].c[j].node;
				if ( !AudFlightClear( a, b ) ) continue;
				if ( !localDone ) { AudLocal( a ); localDone = 1; }
				if ( navNodes[b].at[2] - na->at[2] > STEPSIZE ) audAimsUp++;
				else audAimsAcross++;
				AudAim( a, b );
				aims++;
				break;
			}
		}
		for ( bin = 0; bin < AUD_BINS; bin++ ) {
			for ( k = 0; k < AUD_KEEP && shortc[bin][k].node >= 0; k++ ) {
				b = shortc[bin][k].node;
				if ( !AudFlightClear( a, b ) ) continue;
				if ( !localDone ) { AudLocal( a ); localDone = 1; }
				audAimsShort++;
				AudAim( a, b );
				aims++;
				break;
			}
		}
		if ( aims ) audTakeoffs++;
	}
	audJumpSeconds = (double)( clock() - t0 ) / CLOCKS_PER_SEC;
	free( audLocal ); free( audLocalSprint ); free( audLocalMeter ); free( audLocalSprinting ); free( audTouched );
	free( audHeap );
}

/* --- the starts: a spawn sight line ------------------------------------------- */

/* S&D: a line between an attackers' start and a defenders' start (where a
 * player stands after spawning there, NavStandPoint), either one's eyes to
 * the other's standing body (AudSees): an ERROR of the audit's (not of
 * check's: the map still plays; and the bundled S&D starter, a tiny test map,
 * has some). lines: also kept there (or NULL). */
static int AudStartSight( int gi, audLines_t *lines ) {
	int bit = 1 << gi, i, j, *red = malloc( ( numEnts + 1 ) * sizeof( int ) ), numRed = 0, numBlue = 0, found = 0;
	int *blue = malloc( ( numEnts + 1 ) * sizeof( int ) );
	audSpot_t *spot = malloc( ( numEnts + 1 ) * sizeof( audSpot_t ) );
	vec3_t at;
	if ( mcGametypes[gi].gametype != GT_SND ) { free( red ); free( blue ); free( spot ); return 0; }
	AudBody();
	audCull = cm.vised && CM_NumClusters() > 1;
	for ( i = 1; i < numEnts; i++ ) {
		int pool = Pool( &ents[i] );
		if ( !( ents[i].present & bit ) || ( pool != POOL_RED && pool != POOL_BLUE ) || !PoolUsed( gi, pool ) ) continue;
		if ( !NavStandPoint( &ents[i], at ) ) continue;	/* CheckSpawn says why */
		AudSpotInit( &spot[i], at, navNumNodes ? AudNodeAt( at ) : -1 );
		if ( pool == POOL_RED ) red[numRed++] = i;
		else blue[numBlue++] = i;
	}
	for ( i = 0; i < numRed; i++ ) {
		for ( j = 0; j < numBlue; j++ ) {
			if ( !AudSees( &spot[red[i]], &spot[blue[j]] ) ) continue;
			found++;
			if ( lines ) AudAddLine( lines, &spot[red[i]], &spot[blue[j]] );
			Report( MC_ERROR, &ents[red[i]], bit, "a player spawned here and one spawned at the defenders' start entity %i "
				"(%s away, standing at %s) can see each other: S&D spawns both sides at once, and every round after "
				"the first starts live, with no countdown (SND_StartRound, g_snd.c:598-650), so they can shoot each "
				"other on spawning (a standing, crouched or prone eye to any of the points of the other's body box the "
				"audit tries, its top to its knee and its edges; what stops a bullet, MASK_SHOT, stops a line) - "
				"block the line with a wall or cover; common/clip lets it through",
				ents[blue[j]].label, Num( (float)(int)Distance( spot[red[i]].at, spot[blue[j]].at ) ),
				Feet( spot[blue[j]].at ) );
		}
	}
	free( red ); free( blue ); free( spot );
	return found;
}

/* --- the audit ------------------------------------------------------------------ */

typedef struct {
	int site;
	audSpot_t *spots;
	int numSpots;
	int fromStart[AUD_MAX_TEAMS];
	int fromOther;
	int *fromMarker;
	audLines_t longest;
	int lines;		/* coarse spots' lines into the zone */
	int farViewers;	/* coarse spots AUD_FAR_WATCH or more away seeing AUD_WATCH_SHARE of it */
	int farNode, farSeen;	/* the one that sees the most (the farthest of those) */
} audPlantZone_t;

static void JsonLine( FILE *f, const audLine_t *l ) {
	vec3_t a, b;
	float d;
	int ma, mb;
	VectorCopy( l->a, a );
	VectorCopy( l->b, b );
	a[2] += MINS_Z;
	b[2] += MINS_Z;
	fprintf( f, "{\"a\":" );
	JsonVec( f, a );
	fprintf( f, ",\"b\":" );
	JsonVec( f, b );
	fprintf( f, ",\"len\":%i,\"a_ms\":[%i,%i],\"b_ms\":[%i,%i]", (int)( l->len + 0.5f ), l->ta[0] < 0 ? -1 : Ms( l->ta[0] ),
		l->ta[1] < 0 ? -1 : Ms( l->ta[1] ), l->tb[0] < 0 ? -1 : Ms( l->tb[0] ), l->tb[1] < 0 ? -1 : Ms( l->tb[1] ) );
	ma = AudNearestMarker( l->a, &d );
	fprintf( f, ",\"a_marker\":" );
	if ( ma >= 0 ) { JsonString( f, ents[navMarkers[ma].ent].targetname ); fprintf( f, ",\"a_marker_dist\":%i", (int)d ); }
	else fprintf( f, "null" );
	mb = AudNearestMarker( l->b, &d );
	fprintf( f, ",\"b_marker\":" );
	if ( mb >= 0 ) { JsonString( f, ents[navMarkers[mb].ent].targetname ); fprintf( f, ",\"b_marker_dist\":%i", (int)d ); }
	else fprintf( f, "null" );
	fprintf( f, "}" );
}

static void JsonLines( FILE *f, const char *key, const audLines_t *ls ) {
	int i;
	fprintf( f, "\"%s\":[", key );
	for ( i = 0; i < ls->num; i++ ) {
		if ( i ) fprintf( f, "," );
		JsonLine( f, &ls->l[i] );
	}
	fprintf( f, "]" );
}

static void JsonContact( FILE *f, const audContact_t *c ) {
	vec3_t a, b;
	if ( !c->found ) { fprintf( f, "null" ); return; }
	VectorCopy( navNodes[c->a].at, a );
	VectorCopy( navNodes[c->b].at, b );
	a[2] += MINS_Z;
	b[2] += MINS_Z;
	fprintf( f, "{\"ms\":%i,\"attackers\":", Ms( c->ta > c->tb ? c->ta : c->tb ) );
	JsonVec( f, a );
	fprintf( f, ",\"attackers_ms\":%i,\"defenders\":", Ms( c->ta ) );
	JsonVec( f, b );
	fprintf( f, ",\"defenders_ms\":%i,\"len\":%i,\"pairs\":%.0f}", Ms( c->tb ), (int)( Distance( a, b ) + 0.5f ), c->pairs );
}

static const char *AudAirText( const audTry_t *t ) {
	static char buf[4][96];
	static int n;
	char *b = buf[n++ & 3];
	if ( t->strafe ) Com_sprintf( b, 96, ", air-strafed (the view held %.0f degrees %s of the way it flies)", AUD_STRAFE_DEG,
		t->strafe > 0 ? "left" : "right" );
	else Com_sprintf( b, 96, "%s", t->steered ? ", steered in the air" : "" );
	return b;
}

/* How the example jump was made (its command length is in AudRatesText) */
static const char *AudHow( const audTry_t *t ) {
	static char buf[4][256];
	static int n;
	char *b = buf[n++ & 3];
	const char *speed = t->speed == AUD_SPRINT ? "sprinting" : t->speed == AUD_RUN ? "running" : "standing";
	if ( t->how == AUD_STANDING ) Com_sprintf( b, 256, "a standing jump, forward held" );
	else if ( t->how == AUD_RUNOFF ) Com_sprintf( b, 256, "%s off the edge with no jump%s", speed, AudAirText( t ) );
	else if ( t->how == 0 ) Com_sprintf( b, 256, "%s, jump pressed on the last command on the floor or the first against "
		"the face%s", speed, AudAirText( t ) );
	else Com_sprintf( b, 256, "%s, jump pressed %i command%s before the edge or face", speed, t->how, t->how > 1 ? "s" : "" );
	return b;
}

static const char *AudRateList( int mask, qboolean in ) {
	static char buf[2][128];
	static int n;
	char *b = buf[n++ & 1];
	int k;
	b[0] = 0;
	for ( k = 0; k < audNumRates; k++ ) {
		if ( !( mask & ( 1 << k ) ) != !in ) continue;
		Q_strcat( b, 128, va( "%s%i", b[0] ? ", " : "", audRates[k] ) );
	}
	return b;
}

/* The example's command length, the others it works at and the ones it does not */
static const char *AudRatesText( const audFind_t *f ) {
	static char buf[2][256];
	static int n;
	char *b = buf[n++ & 1];
	const char *also = AudRateList( f->rateMask & ~( 1 << AudRateIndex( f->ex.msec ) ), qtrue );
	const char *not = AudRateList( f->rateMask, qfalse );
	Com_sprintf( b, 256, "at %i ms commands%s%s%s%s", f->ex.msec, also[0] ? "; also at " : "", also, not[0] ? "; not at " : "",
		not );
	return b;
}

static void AudReportFinds( int bit ) {
	int i;
	for ( i = 0; i < audNumFinds; i++ ) {
		audFind_t *f = &audFinds[i];
		const char *rates = AudRatesText( f );
		if ( f->kind == AUD_ESCAPE && f->walked ) {
			Report( MC_ERROR, NULL, bit, "ESCAPE: players walk onto a sky brush: floor the graph reaches stands on "
				"textures with surfaceparm sky at %s (%i spots, x %.0f to %.0f, y %.0f to %.0f) - nobody should get "
				"near the sky's walls: keep players out with common/clip or a wall", Feet( f->land ), f->count, f->lo[0],
				f->hi[0], f->lo[1], f->hi[1] );
		} else if ( f->kind == AUD_ESCAPE ) {
			Report( MC_ERROR, NULL, bit, "ESCAPE: a jump takes a player %s: it comes down at %s (%i runs; landings x %.0f to "
				"%.0f, y %.0f to %.0f), from the reached floor at %s, %s (%s) - keep players in with common/clip or a "
				"higher wall, and seal the play space", f->why, Feet( f->land ), f->count, f->lo[0], f->hi[0], f->lo[1],
				f->hi[1], Feet( f->from ), AudHow( &f->ex ), rates );
		} else if ( f->kind == AUD_PERCH ) {
			if ( f->marker >= 0 ) {
				Report( MC_OK, &ents[f->marker], bit, "perch %s: a jump lands on floor no side reaches in the graph at %s "
					"(%i runs), marked intended - from %s, %s (%s)", ents[f->marker].targetname, Feet( f->land ),
					f->count, Feet( f->from ), AudHow( &f->ex ), rates );
				continue;
			}
			Report( MC_WARN, NULL, bit, "PERCH: a jump lands on floor no side reaches in the graph (a cover top, a "
				"parapet, a roof): at %s (%i runs; landings x %.0f to %.0f, y %.0f to %.0f), from the reached floor at "
				"%s, %s (%s) - keep players off it with a common/clip cap, or mark it intended with an info_null "
				"\"targetname\" \"perch_<label>\" standing on it", Feet( f->land ), f->count, f->lo[0],
				f->hi[0], f->lo[1], f->hi[1], Feet( f->from ), AudHow( &f->ex ), rates );
		} else {
			Report( MC_WARN, NULL, bit, "SHORTCUT: a jump from the reached floor at %s comes down at %s %s%.1f s sooner "
				"than the graph's own best way there (%i runs), %s (%s) - if it is not meant, block it with common/clip; "
				"the timings do not have it", Feet( f->from ), Feet( f->land ), f->savedAtLeast ? "at least " : "",
				f->saved / 1000.0f, f->count, AudHow( &f->ex ), rates );
		}
	}
}

static void JsonFinds( FILE *f ) {
	int i;
	fprintf( f, "\"findings\":[" );
	for ( i = 0; i < audNumFinds; i++ ) {
		const audFind_t *x = &audFinds[i];
		vec3_t from;
		VectorCopy( x->from, from );
		from[2] += MINS_Z;
		fprintf( f, "%s\n{\"kind\":\"%s\",\"count\":%i,\"land\":", i ? "," : "", audFindNames[x->kind], x->count );
		{
			vec3_t l;
			VectorCopy( x->land, l );
			l[2] += MINS_Z;
			JsonVec( f, l );
		}
		fprintf( f, ",\"from\":" );
		JsonVec( f, from );
		fprintf( f, ",\"lo\":[%s,%s],\"hi\":[%s,%s],\"msec\":%i,\"speed\":\"%s\",\"how\":%i,\"steered\":%s,"
			"\"strafe\":%i,\"how_text\":", Num( x->lo[0] ), Num( x->lo[1] ), Num( x->hi[0] ), Num( x->hi[1] ), x->ex.msec,
			x->ex.speed == AUD_SPRINT ? "sprint" : x->ex.speed == AUD_RUN ? "run" : "standing", x->ex.how,
			x->ex.steered ? "true" : "false", x->ex.strafe );
		JsonString( f, AudHow( &x->ex ) );
		fprintf( f, ",\"rates\":[%s]", AudRateList( x->rateMask, qtrue ) );
		if ( x->kind == AUD_SHORTCUT ) fprintf( f, ",\"saved_ms\":%i,\"saved_at_least\":%s", Ms( x->saved ),
			x->savedAtLeast ? "true" : "false" );
		if ( x->kind == AUD_ESCAPE ) { fprintf( f, ",\"why\":" ); JsonString( f, x->why ); }
		fprintf( f, ",\"marker\":" );
		if ( x->marker >= 0 ) JsonString( f, ents[x->marker].targetname );
		else fprintf( f, "null" );
		fprintf( f, "}" );
	}
	fprintf( f, "]" );
}

/* perch_<label> markers: a perch on the floor a marker stands on is intended
 * (the same region of the floor: one cover top, not the crate beside it);
 * where the marker or the perch has no spot of the grid, one whose landings
 * come within AUD_PERCH_MARK of it (and AUD_PERCH_MARK_Z in height) */
static void AudPerchMarkers( void ) {
	int i, e;
	for ( i = 0; i < audNumFinds; i++ ) {
		audFind_t *f = &audFinds[i];
		if ( f->kind != AUD_PERCH ) continue;
		for ( e = 1; e < numEnts; e++ ) {
			const float *o = ents[e].origin;
			float dx, dy;
			vec3_t at;
			int node;
			if ( Q_stricmpn( ents[e].targetname, "perch_", 6 ) || !ents[e].targetname[6] ) continue;
			/* a marker on floor the grid has a spot for marks that floor (its region) only */
			if ( f->landNode >= 0 && audRegion[f->landNode] >= 0 && NavMarkerPoint( &ents[e], at ) &&
				( node = AudLandingNode( at ) ) >= 0 && audRegion[node] >= 0 ) {
				if ( audRegion[node] != audRegion[f->landNode] ) continue;
				f->marker = e;
				break;
			}
			/* else: within AUD_PERCH_MARK of the landings */
			dx = o[0] < f->lo[0] ? f->lo[0] - o[0] : o[0] > f->hi[0] ? o[0] - f->hi[0] : 0;
			dy = o[1] < f->lo[1] ? f->lo[1] - o[1] : o[1] > f->hi[1] ? o[1] - f->hi[1] : 0;
			if ( dx * dx + dy * dy > AUD_PERCH_MARK * AUD_PERCH_MARK ) continue;
			if ( o[2] < f->lo[2] + MINS_Z - AUD_PERCH_MARK_Z || o[2] > f->hi[2] + MINS_Z + AUD_PERCH_MARK_Z ) continue;
			f->marker = e;
			break;
		}
	}
}

/* Floor the graph reaches on top of a sky brush */
static void AudSkyFloor( void ) {
	int n;
	audTry_t t;
	memset( &t, 0, sizeof( t ) );
	t.how = AUD_STANDING;
	t.speed = AUD_RUN;
	t.msec = MC_MSEC;
	for ( n = 0; n < navGridNodes; n++ ) {
		vec3_t down;
		trace_t tr;
		if ( !audReached[n] ) continue;
		VectorCopy( navNodes[n].at, down );
		down[2] -= 2;
		Trace( &tr, navNodes[n].at, playerMins, playerMaxs, down, ENTITYNUM_NONE, MASK_PLAYERSOLID );
		if ( tr.fraction == 1.0f || !( tr.surfaceFlags & SURF_SKY ) ) continue;
		t.from = t.aim = n;
		AudRecord( AUD_ESCAPE, -1 - AudBlockKey( navNodes[n].at ), 0, &t, navNodes[n].at, n, 0, 0, "on top of a sky brush" );
		audFinds[audNumFinds - 1].walked = 1;
	}
}

/* --- watches: head-glitch watches and power positions (AudWatches) ------------- */

/* The routes a side runs (AudBuildRoutes): each of its starts' best graph path
 * to each site's plant zone (the timings' routes), and both rotations, from
 * one site's plant spot into the other's zone (the timings' rotations). Routes
 * to timing_ markers are not among them: a marker is the mapper's label, and
 * adding one must not change what the audit finds. Every spot on a route is
 * a point: its grid spots, one cell apart (the graph's own resolution), and
 * the special nodes it runs through (its start, a rotation's plant spot, a
 * marker the best path crosses, all standing spots). A point's times, running and
 * sprinting: on a start's route its side's earliest arrival there (from any
 * start, as every arrival in the audit); on a rotation its side's arrival at
 * the plant spot it leaves, then the path, run or sprinted with a full meter
 * (AudSprintEdge). A route's end is its last spot, in the plant zone.
 *
 * A watch: a spot of the other side's that sees a point of a route
 * (AudWatchRec: its standing or crouched eye to any of the runner's eleven
 * points), AUD_WATCH_NEAR to AUD_WATCH_FAR away (nearer is a corner fight,
 * farther the cross-front lines), with its side there audLeadMs before the
 * runners, running and sprinting both: time to stop from a run (measured with
 * the real Pmove), raise the slowest gun out of a sprint
 * (BG_WeaponSprintOutTime) and aim the slowest (AUD_AIM_MS, the M300's).
 *
 *  - HEAD-GLITCH WATCH (WARN): standing or crouched, the watcher sees the
 *    runner below the runner's eye, while the runner's eyes see the watcher's
 *    head band only (his top, its edges, his eye: audBandMask) and something
 *    of it (a runner who sees nothing has his eye behind a corner his body
 *    sticks out past: his own peek, not the watcher's); at least
 *    AUD_STRETCH_SHARE of the points (and AUD_STRETCH_MIN) of some
 *    AUD_STRETCH_MS (running) of one route (AudStretch); and the spot out of
 *    the runners' way: their side gets to it AUD_WAY_ROUND_MS or more after it
 *    gets to that route's end, running and sprinting (standing behind a site's
 *    own cover also shows the head band only, but the runners come to it). Such
 *    spots joined on one floor are an area: one finding an area and
 *    destination, or an OK line where an info_null "targetname" "watch_<label>"
 *    stands on the area's floor (one of its spots, or a neighbour joined to one).
 *  - power position (information): for each side and each of the other
 *    side's destinations, the spot with the largest sum, over the points it
 *    watches, of the share of its five middle points (top to knee) the
 *    runner's standing eye does not see, for the stance (standing or crouched)
 *    that hides the most.
 * A prone watcher is not looked at: the audit has no prone body. */

#define AUD_DESTS           4               /* site 0, site 1, the rotation from 0 to 1, from 1 to 0 */
#define AUD_WATCH_NEAR      ( (float)BG_PLAYER_SPEED )  /* a watch from this far (a second's run) ... */
#define AUD_WATCH_FAR       AUD_LONG_LINE   /* ... to under this (the cross-front lines) */
#define AUD_AIM_MS          M40_ADS_IN_MS   /* the slowest aim-in: the M300's */
#define AUD_STRETCH_MS      1000.0f         /* a stretch of a route: this long, running ... */
#define AUD_STRETCH_SHARE   0.5f            /* ... with at least this share of its points watched */
#define AUD_STRETCH_MIN     2               /* ... and at least this many */
#define AUD_WAY_ROUND_MS    AUD_SHORTCUT_MS /* out of the runners' way: they get there this much after the route's end */
#define AUD_MIDDLE          5               /* the middle points: top, eye, chest, waist, knee */

typedef struct {
	int team, dest, start;	/* the runners, the destination, their start (navStarts; -1: a rotation) */
	int first, num;			/* its points, in audRoutePts */
	float end[2];			/* the runners at its end, running and sprinting */
} audRoute_t;

typedef struct { int node; float cum, t[2]; } audRoutePt_t;	/* cum: ms into the route, running; t: the runners there */

typedef struct {
	int stamp;				/* the watcher it was looked at for (AudWatchRec) */
	short wsee[2];			/* the runner's points the watcher's standing and crouched eye see */
	short rsee[2];			/* the watcher's points, standing and crouched, the runner's eyes see (-1: not looked at) */
	signed char hidden[2];	/* the watcher's middle points the runner's standing eye does not see (-1: not looked at) */
} audWatchRec_t;

/* a stretch a spot watches (AudStretch), and what it shows */
typedef struct {
	int route, stance, i0, i1, watched;	/* the route, the stance, its first and last points, those watched */
	float lead, wayRound;	/* the least lead on it; the runners at the spot after the route's end (NAV_INF: never) */
	int rmask, wmask;		/* the watcher's points the runners see, the runners' he sees */
} audStretch_t;

typedef struct {
	int node, team, dest;	/* the watcher's spot and side, the runners' destination */
	audStretch_t ex;		/* its best stretch */
	int firstHit, numHit;	/* the routes it watches (audWatchHits) */
} audWatchSpot_t;

typedef struct {
	int team, dest, example, spots, routes, marker;	/* example: an audWatchSpots index */
	float lo[2], hi[2];
	int *list;				/* its spots (audWatchSpots indices) */
} audWatchArea_t;

typedef struct { int node, watched, standing; float score; } audPower_t;

static audRoute_t *audRoutes;
static int audNumRoutes, audMaxRoutes;
static audRoutePt_t *audRoutePts;
static int audNumRoutePts, audMaxRoutePts;
static int audDestFirst[AUD_MAX_TEAMS][AUD_DESTS], audDestNum[AUD_MAX_TEAMS][AUD_DESTS];
static audRoutePt_t *audDestPts[AUD_MAX_TEAMS][AUD_DESTS];	/* a destination's points, once each */
static int audDestNumPts[AUD_MAX_TEAMS][AUD_DESTS];
static int audBandMask, audBelowMask, audMiddleMask;
static int audStopMs, audSprintOutMs, audLeadMs;
static audWatchRec_t *audRec;
static int audRecStamp;
static audWatchSpot_t *audWatchSpots;
static int audNumWatchSpots, audMaxWatchSpots;
static int *audWatchHits, audNumWatchHits, audMaxWatchHits;
static audWatchArea_t *audWatchAreas;
static int audNumWatchAreas;
static audPower_t audPower[AUD_MAX_TEAMS][AUD_DESTS];
static int audCandidates[AUD_MAX_TEAMS][AUD_DESTS];	/* spots watching a stretch from the runners' way */
static float audCandidateLate[AUD_MAX_TEAMS][AUD_DESTS];	/* ... the latest of them, after the route's end */
static double audWatchPairs, audWatchPvsPairs, audWatchTraces, audWatchSeconds;

/* "A", "B", "A>B", "B>A" */
static const char *AudDestName( int d ) {
	static char buf[4][8];
	static int n;
	char *b = buf[n++ & 3];
	if ( d < 2 ) Com_sprintf( b, 8, "%c", 'A' + d );
	else Com_sprintf( b, 8, "%c>%c", 'A' + d - 2, 'B' - ( d - 2 ) );
	return b;
}

/* "route to A", "rotation from A to B" */
static const char *AudDestText( int d ) {
	static char buf[4][32];
	static int n;
	char *b = buf[n++ & 3];
	if ( d < 2 ) Com_sprintf( b, 32, "route to %c", 'A' + d );
	else Com_sprintf( b, 32, "rotation from %c to %c", 'A' + d - 2, 'B' - ( d - 2 ) );
	return b;
}

/* The lead a watcher needs, from the code: a stop from a run (the real Pmove,
 * no move held, on navgraph's flat world), the slowest raise out of a sprint
 * and the slowest aim-in. The masks of the body's points: the head band (its
 * top, the top's edges, the eye), below the eye, and the middle. */
static void AudWatchSetup( void ) {
	int ms, w, k;
	Reset( vec3_origin );
	VectorSet( ps.origin, 0, 0, -MINS_Z + SURFACE_CLIP_EPSILON );
	ps.groundEntityNum = ENTITYNUM_WORLD;
	VectorSet( ps.velocity, BG_PLAYER_SPEED, 0, 0 );
	move.trace = FlatTrace;
	move.pointcontents = FlatContents;
	for ( ms = 0; ms < AUD_MAX_AIR_MS && AudSpeed() > 0; ms += MC_MSEC ) {
		AudCmd( 0, 0, 0, 0 );
		move.cmd.serverTime = ps.commandTime + MC_MSEC;	/* not AudStep: the jumps' count of commands stays theirs */
		Pmove( &move );
	}
	move.trace = Trace;
	move.pointcontents = Contents;
	audStopMs = ms;
	audSprintOutMs = 0;
	for ( w = 1; w < WP_NUM_WEAPONS; w++ ) {
		if ( BG_WeaponSprintOutTime( w ) > audSprintOutMs ) audSprintOutMs = BG_WeaponSprintOutTime( w );
	}
	audLeadMs = audStopMs + audSprintOutMs + AUD_AIM_MS;
	audBandMask = audBelowMask = audMiddleMask = 0;
	for ( k = 0; k < AUD_POINTS; k++ ) {
		if ( audPointHeight[k] == AUD_TOP || audPointHeight[k] == AUD_HEAD ) audBandMask |= 1 << k;
		else audBelowMask |= 1 << k;
		if ( !audPointSide[k] ) audMiddleMask |= 1 << k;
	}
}

/* The names of the heights a mask of points covers, top down ("top, eye") */
static const char *AudMaskText( int mask ) {
	static char buf[4][64];
	static int n;
	char *b = buf[n++ & 3];
	int h, k;
	b[0] = 0;
	for ( h = 0; h < AUD_HEIGHTS; h++ ) {
		for ( k = 0; k < AUD_POINTS; k++ ) if ( ( mask & ( 1 << k ) ) && audPointHeight[k] == h ) break;
		if ( k < AUD_POINTS ) Q_strcat( b, 64, va( "%s%s", b[0] ? ", " : "", audPointNames[h] ) );
	}
	return b[0] ? b : "nothing";
}

static int AudBits( int mask ) {
	int n = 0;
	for ( ; mask; mask &= mask - 1 ) n++;
	return n;
}

/* The best path from a node along a reverse Dijkstra's via[] (as NavPath):
 * edges[k] is the edge into path[k] */
static int AudPath( const float *dist, const int *via, int from, int *path, int *edges ) {
	int len = 0, n = from;
	path[len] = n;
	edges[len++] = -1;
	while ( dist[n] > 0 && via[n] >= 0 && len < navNumNodes ) {
		edges[len] = via[n];
		n = navEdges[via[n]].to;
		path[len++] = n;
	}
	return len;
}

static void AudAddRoute( int team, int dest, int start, const int *path, const int *edges, int len ) {
	audRoute_t *r;
	const audTeam_t *tm = &audTeams[team];
	float cum = 0, st = 0, sm = 0, base[2];
	int k, ss = 1, n0 = path[0];
	if ( audNumRoutes == audMaxRoutes ) {
		audMaxRoutes = audMaxRoutes ? audMaxRoutes * 2 : 32;
		audRoutes = realloc( audRoutes, audMaxRoutes * sizeof( *audRoutes ) );
	}
	r = &audRoutes[audNumRoutes];
	r->team = team;
	r->dest = dest;
	r->start = start;
	r->first = audNumRoutePts;
	r->num = 0;
	base[0] = tm->run[n0];
	base[1] = tm->sprint[n0];
	for ( k = 0; k < len; k++ ) {
		int n = path[k];
		float t[2];
		if ( k ) {
			cum += navEdges[edges[k]].ms;
			AudSprintEdge( st, sm, ss, &navEdges[edges[k]], &st, &sm, &ss );
		}
		if ( start >= 0 ) { t[0] = tm->run[n]; t[1] = tm->sprint[n]; }
		else { t[0] = base[0] + cum; t[1] = base[1] + st; }
		if ( k == len - 1 ) { r->end[0] = t[0]; r->end[1] = t[1]; }
		if ( audNumRoutePts == audMaxRoutePts ) {
			audMaxRoutePts = audMaxRoutePts ? audMaxRoutePts * 2 : 1024;
			audRoutePts = realloc( audRoutePts, audMaxRoutePts * sizeof( *audRoutePts ) );
		}
		audRoutePts[audNumRoutePts].node = n;
		audRoutePts[audNumRoutePts].cum = cum;
		audRoutePts[audNumRoutePts].t[0] = t[0];
		audRoutePts[audNumRoutePts].t[1] = t[1];
		audNumRoutePts++;
		r->num++;
	}
	if ( r->num < AUD_STRETCH_MIN ) { audNumRoutePts -= r->num; return; }
	audNumRoutes++;
}

/* Every side's routes to every destination (see above); each destination's
 * points once each */
static void AudBuildRoutes( int bit ) {
	float *dist[SND_MAX_SITES];
	int *via[SND_MAX_SITES], *nodes = malloc( ( navNumNodes + 1 ) * sizeof( int ) ), num, k, t, i, d, len;
	int *path = malloc( ( navNumNodes + 1 ) * sizeof( int ) ), *edges = malloc( ( navNumNodes + 1 ) * sizeof( int ) );
	int *seen = malloc( ( navNumNodes + 1 ) * sizeof( int ) );
	audNumRoutes = audNumRoutePts = 0;
	for ( k = 0; k < SND_MAX_SITES; k++ ) {
		dist[k] = NULL;
		via[k] = NULL;
		if ( navSites[k].ent < 0 || !( ents[navSites[k].ent].present & bit ) ) continue;
		num = NavZone( &navSites[k], nodes );
		if ( !num ) continue;
		dist[k] = malloc( ( navNumNodes + 1 ) * sizeof( float ) );
		via[k] = malloc( ( navNumNodes + 1 ) * sizeof( int ) );
		NavDijkstra( nodes, num, qtrue, dist[k], via[k] );
	}
	for ( t = 0; t < audNumTeams; t++ ) {
		for ( d = 0; d < AUD_DESTS; d++ ) {
			int to = d < 2 ? d : 3 - d, from = d < 2 ? -1 : d - 2;
			audDestFirst[t][d] = audNumRoutes;
			if ( to >= SND_MAX_SITES || !dist[to] ) { audDestNum[t][d] = 0; continue; }
			if ( from < 0 ) {
				for ( i = 0; i < navNumStarts; i++ ) {
					int n = navStarts[i].node;
					if ( navStarts[i].pool != audTeams[t].pool || !( ents[navStarts[i].ent].present & bit ) || n < 0 ||
						dist[to][n] >= NAV_INF ) continue;
					len = AudPath( dist[to], via[to], n, path, edges );
					AudAddRoute( t, d, i, path, edges, len );
				}
			} else {
				int n = navSites[from].node;
				if ( dist[from] && n >= 0 && dist[to][n] < NAV_INF && audTeams[t].run[n] < NAV_INF &&
					audTeams[t].sprint[n] < NAV_INF ) {
					len = AudPath( dist[to], via[to], n, path, edges );
					AudAddRoute( t, d, -1, path, edges, len );
				}
			}
			audDestNum[t][d] = audNumRoutes - audDestFirst[t][d];
		}
	}
	/* each destination's points, once each, in the order the routes meet them */
	for ( i = 0; i < navNumNodes; i++ ) seen[i] = -1;
	for ( t = 0; t < audNumTeams; t++ ) {
		for ( d = 0; d < AUD_DESTS; d++ ) {
			int key = t * AUD_DESTS + d, r;
			audDestPts[t][d] = NULL;
			audDestNumPts[t][d] = 0;
			for ( r = audDestFirst[t][d]; r < audDestFirst[t][d] + audDestNum[t][d]; r++ ) {
				for ( k = audRoutes[r].first; k < audRoutes[r].first + audRoutes[r].num; k++ ) {
					if ( seen[audRoutePts[k].node] == key ) continue;
					seen[audRoutePts[k].node] = key;
					audDestPts[t][d] = realloc( audDestPts[t][d], ( audDestNumPts[t][d] + 1 ) * sizeof( audRoutePt_t ) );
					audDestPts[t][d][audDestNumPts[t][d]++] = audRoutePts[k];
				}
			}
		}
	}
	for ( k = 0; k < SND_MAX_SITES; k++ ) { free( dist[k] ); free( via[k] ); }
	free( nodes ); free( path ); free( edges ); free( seen );
}

/* What a watcher at w and a runner at p see of each other (the PVS first),
 * once a watcher: the runner's points the watcher's standing and crouched eye
 * see; the rest when asked (AudRunnerSees, AudHidden) */
static audWatchRec_t *AudWatchRec( int w, int p ) {
	audWatchRec_t *r = &audRec[p];
	int s, k;
	if ( r->stamp == audRecStamp ) return r;
	r->stamp = audRecStamp;
	r->wsee[0] = r->wsee[1] = 0;
	r->rsee[0] = r->rsee[1] = -1;
	r->hidden[0] = r->hidden[1] = -1;
	audWatchPairs++;
	if ( !AudPvs( &audNodes[w], &audNodes[p] ) ) {
		r->rsee[0] = r->rsee[1] = 0;
		return r;
	}
	audWatchPvsPairs++;
	for ( s = 0; s < 2; s++ ) {
		int mask = 0;
		for ( k = 0; k < AUD_POINTS; k++ ) if ( AudSegment( &audNodes[w], s, &audNodes[p], AUD_STANDING_BODY, k ) ) mask |= 1 << k;
		r->wsee[s] = (short)mask;
	}
	return r;
}

/* The watcher's points (stance s's body) any of the runner's eyes see: the
 * head band first (none: he sees nothing, and that is his own peek); then
 * below the eye, as far as the first it sees (then it is no head glitch, and
 * the rest need not be known) */
static int AudRunnerSees( audWatchRec_t *r, int w, int p, int s ) {
	int k, e, pass, mask = 0;
	if ( r->rsee[s] >= 0 ) return r->rsee[s];
	for ( pass = 0; pass < 2; pass++ ) {
		for ( k = 0; k < AUD_POINTS; k++ ) {
			if ( !( ( pass ? audBelowMask : audBandMask ) & ( 1 << k ) ) ) continue;
			for ( e = 0; e < AUD_EYES; e++ ) if ( AudSegment( &audNodes[p], e, &audNodes[w], s, k ) ) break;
			if ( e == AUD_EYES ) continue;
			mask |= 1 << k;
			if ( pass ) break;
		}
		if ( !mask ) break;
	}
	r->rsee[s] = (short)mask;
	return mask;
}

/* How many of the watcher's middle points (stance s's body) the runner's
 * standing eye does not see */
static int AudHidden( audWatchRec_t *r, int w, int p, int s ) {
	int k, n = 0;
	if ( r->hidden[s] >= 0 ) return r->hidden[s];
	for ( k = 0; k < AUD_POINTS; k++ ) {
		if ( ( audMiddleMask & ( 1 << k ) ) && !AudSegment( &audNodes[p], AUD_EYE_STAND, &audNodes[w], s, k ) ) n++;
	}
	r->hidden[s] = (signed char)n;
	return n;
}

/* A head glitch: standing or crouched (s), the watcher sees the runner below
 * his eye, and the runner sees the watcher's head band and nothing else */
static qboolean AudHeadGlitch( audWatchRec_t *r, int w, int p, int s ) {
	int rs;
	if ( !( r->wsee[s] & audBelowMask ) ) return qfalse;
	rs = AudRunnerSees( r, w, p, s );
	return rs && !( rs & ~audBandMask );
}

/* Whether a watcher at w (times tw) watches a point of a route at all: far
 * enough and near enough, and there audLeadMs before the runners, running and
 * sprinting */
static qboolean AudInWatch( int w, const float *tw, const audRoutePt_t *p ) {
	float dx = navNodes[w].at[0] - navNodes[p->node].at[0], dy = navNodes[w].at[1] - navNodes[p->node].at[1];
	float dz = navNodes[w].at[2] - navNodes[p->node].at[2], dd = dx * dx + dy * dy + dz * dz;
	if ( dd < AUD_WATCH_NEAR * AUD_WATCH_NEAR || dd >= AUD_WATCH_FAR * AUD_WATCH_FAR ) return qfalse;
	return tw[0] + audLeadMs <= p->t[0] && tw[1] + audLeadMs <= p->t[1];
}

/* The best stretch of a route whose points hit[] marks: every window of the
 * route AUD_STRETCH_MS long (running), from each point to the last within
 * that much of it (the ones from a later point to the route's end are inside
 * the first of them that reaches it), qualifies with AUD_STRETCH_SHARE of its
 * points and at least AUD_STRETCH_MIN; overlapping ones join, and each joined
 * stretch runs from its first watched point to its last. The best: the most
 * watched, then the largest share, then the first. Its points, or 0. */
static void AudStretchKeep( const char *hit, const int *sum, int lo, int hi, int *best, int *bestTotal, int *i0, int *i1 ) {
	int watched, total;
	while ( !hit[lo] ) lo++;
	while ( !hit[hi] ) hi--;
	watched = sum[hi + 1] - sum[lo];
	total = hi - lo + 1;
	if ( watched > *best || ( watched == *best && watched * *bestTotal > *best * total ) ) {
		*best = watched;
		*bestTotal = total;
		*i0 = lo;
		*i1 = hi;
	}
}

static int AudStretch( const audRoutePt_t *pts, int num, const char *hit, const int *sum, int *i0, int *i1 ) {
	int j, e = 0, lo = -1, hi = -1, best = 0, bestTotal = 1;
	for ( j = 0; j < num; j++ ) {
		int count, size;
		if ( e < j ) e = j;
		while ( e + 1 < num && pts[e + 1].cum - pts[j].cum <= AUD_STRETCH_MS ) e++;
		count = sum[e + 1] - sum[j];
		size = e - j + 1;
		if ( count >= AUD_STRETCH_MIN && count >= AUD_STRETCH_SHARE * size ) {
			if ( lo >= 0 && j > hi ) {
				AudStretchKeep( hit, sum, lo, hi, &best, &bestTotal, i0, i1 );
				lo = -1;
			}
			if ( lo < 0 ) { lo = j; hi = e; }
			else if ( e > hi ) hi = e;
		}
		if ( e == num - 1 ) break;	/* the windows from a later point lie inside this one */
	}
	if ( lo >= 0 ) AudStretchKeep( hit, sum, lo, hi, &best, &bestTotal, i0, i1 );
	return best;
}

/* The example an area shows: the most points watched, then the largest
 * share, then standing, then the largest lead, then the first spot */
static qboolean AudBetterWatch( const audStretch_t *a, int an, const audStretch_t *b, int bn ) {
	int at = a->i1 - a->i0 + 1, bt = b->i1 - b->i0 + 1;
	if ( a->watched != b->watched ) return a->watched > b->watched;
	if ( a->watched * bt != b->watched * at ) return a->watched * bt > b->watched * at;
	if ( a->stance != b->stance ) return a->stance < b->stance;
	if ( a->lead != b->lead ) return a->lead > b->lead;
	return an < bn;
}

static int audWatchDebug;	/* MAPCHECK_WATCH_DEBUG: print the spots watching a stretch from the runners' way */

/* Every reached grid spot, as a watcher for each side that gets there,
 * against every route of the other side: its stretches (head glitches) and
 * its power position scores */
static void AudWatchSpots( void ) {
	int maxPts = 0, r, w, t, d, k, s;
	char *hit[2];
	int *sum[2];
	for ( r = 0; r < audNumRoutes; r++ ) if ( audRoutes[r].num > maxPts ) maxPts = audRoutes[r].num;
	for ( s = 0; s < 2; s++ ) {
		hit[s] = malloc( maxPts + 1 );
		sum[s] = malloc( ( maxPts + 2 ) * sizeof( int ) );
	}
	for ( w = 0; w < navGridNodes; w++ ) {
		if ( !audReached[w] ) continue;
		audRecStamp++;
		for ( t = 0; t < audNumTeams; t++ ) {
			int ru = 1 - t;
			float tw[2], rw[2];
			tw[0] = audTeams[t].run[w];
			tw[1] = audTeams[t].sprint[w];
			rw[0] = audTeams[ru].run[w];
			rw[1] = audTeams[ru].sprint[w];
			if ( tw[0] >= NAV_INF || tw[1] >= NAV_INF ) continue;
			for ( d = 0; d < AUD_DESTS; d++ ) {
				audStretch_t best;
				int found = 0, firstHit = audNumWatchHits, candidate = 0, hidden = 0, watched = 0, standing = 0;
				float candidateLate = -NAV_INF;
				memset( &best, 0, sizeof( best ) );
				/* the head glitches: each route's best stretch, standing and crouched */
				for ( r = audDestFirst[ru][d]; r < audDestFirst[ru][d] + audDestNum[ru][d]; r++ ) {
					const audRoute_t *rt = &audRoutes[r];
					const audRoutePt_t *pts = &audRoutePts[rt->first];
					float late = NAV_INF;
					int any = 0;
					if ( rw[0] < NAV_INF ) late = rw[0] - rt->end[0];
					if ( rw[1] < NAV_INF && rw[1] - rt->end[1] < late ) late = rw[1] - rt->end[1];
					for ( k = 0; k < rt->num; k++ ) {
						hit[0][k] = hit[1][k] = 0;
						if ( AudInWatch( w, tw, &pts[k] ) ) {
							audWatchRec_t *rec = AudWatchRec( w, pts[k].node );
							for ( s = 0; s < 2; s++ ) hit[s][k] = (char)AudHeadGlitch( rec, w, pts[k].node, s );
						}
					}
					for ( s = 0; s < 2; s++ ) {
						audStretch_t c;
						sum[s][0] = 0;
						for ( k = 0; k < rt->num; k++ ) sum[s][k + 1] = sum[s][k] + hit[s][k];
						memset( &c, 0, sizeof( c ) );
						c.watched = AudStretch( pts, rt->num, hit[s], sum[s], &c.i0, &c.i1 );
						if ( !c.watched ) continue;
						if ( late < AUD_WAY_ROUND_MS ) {
							/* in the runners' way: a site's own cover, a lane they run along */
							candidate = 1;
							if ( late > candidateLate ) candidateLate = late;
							continue;
						}
						c.route = r;
						c.stance = s;
						c.wayRound = late;
						c.lead = NAV_INF;
						for ( k = c.i0; k <= c.i1; k++ ) {
							audWatchRec_t *rec;
							float lead;
							if ( !hit[s][k] ) continue;
							rec = AudWatchRec( w, pts[k].node );
							lead = pts[k].t[0] - tw[0] < pts[k].t[1] - tw[1] ? pts[k].t[0] - tw[0] : pts[k].t[1] - tw[1];
							if ( lead < c.lead ) c.lead = lead;
							c.rmask |= rec->rsee[s];
							c.wmask |= rec->wsee[s];
						}
						if ( !any ) {
							if ( audNumWatchHits == audMaxWatchHits ) {
								audMaxWatchHits = audMaxWatchHits ? audMaxWatchHits * 2 : 256;
								audWatchHits = realloc( audWatchHits, audMaxWatchHits * sizeof( int ) );
							}
							audWatchHits[audNumWatchHits++] = r;
							any = 1;
						}
						if ( !found || AudBetterWatch( &c, w, &best, w ) ) best = c;
						found = 1;
					}
				}
				if ( found ) {
					audWatchSpot_t *sp;
					if ( audNumWatchSpots == audMaxWatchSpots ) {
						audMaxWatchSpots = audMaxWatchSpots ? audMaxWatchSpots * 2 : 64;
						audWatchSpots = realloc( audWatchSpots, audMaxWatchSpots * sizeof( *audWatchSpots ) );
					}
					sp = &audWatchSpots[audNumWatchSpots++];
					sp->node = w;
					sp->team = t;
					sp->dest = d;
					sp->ex = best;
					sp->firstHit = firstHit;
					sp->numHit = audNumWatchHits - firstHit;
				} else if ( candidate ) {
					audCandidates[t][d]++;
					if ( candidateLate > audCandidateLate[t][d] ) audCandidateLate[t][d] = candidateLate;
					if ( audWatchDebug ) {
						printf( "mapcheck: watch: the %s at %s watch a stretch of the %s' %s from their way (they get "
							"there %.1f s after its end)\n", audTeams[t].name, Feet( navNodes[w].at ), audTeams[ru].name,
							AudDestText( d ), candidateLate / 1000.0f );
					}
				}
				/* the power position score: every point of the destination watched, by the stance that hides the most */
				for ( k = 0; k < audDestNumPts[ru][d]; k++ ) {
					const audRoutePt_t *p = &audDestPts[ru][d][k];
					audWatchRec_t *rec;
					int most = -1, mostS = 0;
					if ( !AudInWatch( w, tw, p ) ) continue;
					rec = AudWatchRec( w, p->node );
					for ( s = 0; s < 2; s++ ) {
						int h;
						if ( !rec->wsee[s] ) continue;
						h = AudHidden( rec, w, p->node, s );
						if ( h > most ) { most = h; mostS = s; }
					}
					if ( most < 0 ) continue;
					watched++;
					hidden += most;
					standing += !mostS;
				}
				if ( hidden > audPower[t][d].score || ( hidden == audPower[t][d].score && audPower[t][d].node >= 0 &&
					watched > audPower[t][d].watched ) ) {
					if ( hidden > 0 ) {
						audPower[t][d].node = w;
						audPower[t][d].score = (float)hidden;
						audPower[t][d].watched = watched;
						audPower[t][d].standing = standing;
					}
				}
			}
		}
	}
	for ( s = 0; s < 2; s++ ) { free( hit[s] ); free( sum[s] ); }
}

/* The spots joined on one floor: neighbouring cells, a step apart at most,
 * the floor going on between them (AudFloorBetween) */
static qboolean AudJoined( int a, int b ) {
	int ca = navNodes[a].cell, cb = navNodes[b].cell;
	if ( a == b ) return qtrue;
	if ( ca < 0 || cb < 0 || abs( ca % cellW - cb % cellW ) > 1 || abs( ca / cellW - cb / cellW ) > 1 ) return qfalse;
	if ( fabs( navNodes[a].at[2] - navNodes[b].at[2] ) > STEPSIZE ) return qfalse;
	return AudFloorBetween( navNodes[a].at, navNodes[b].at );
}

/* The watching spots, by side and destination, joined into areas on one
 * floor; each area's example, routes and watch_<label> marker */
static void AudWatchAreas( void ) {
	int *spotAt = malloc( ( navGridNodes + 1 ) * sizeof( int ) ), *parent = malloc( ( audNumWatchSpots + 1 ) * sizeof( int ) );
	int *markNode = malloc( ( numEnts + 1 ) * sizeof( int ) ), *markEnt = malloc( ( numEnts + 1 ) * sizeof( int ) );
	char *routeSeen = calloc( audNumRoutes + 1, 1 );
	int numMarks = 0, i, j, t, d, e, dx, dy;
	for ( e = 1; e < numEnts; e++ ) {
		vec3_t at;
		int node;
		if ( Q_stricmpn( ents[e].targetname, "watch_", 6 ) || !ents[e].targetname[6] ) continue;
		if ( !NavMarkerPoint( &ents[e], at ) || ( node = AudLandingNode( at ) ) < 0 || node >= navGridNodes ) continue;
		markNode[numMarks] = node;
		markEnt[numMarks++] = e;
	}
	for ( i = 0; i < navGridNodes; i++ ) spotAt[i] = -1;
	audNumWatchAreas = 0;
	audWatchAreas = calloc( audNumWatchSpots + 1, sizeof( *audWatchAreas ) );
	for ( t = 0; t < audNumTeams; t++ ) {
		for ( d = 0; d < AUD_DESTS; d++ ) {
			for ( i = 0; i < audNumWatchSpots; i++ ) {
				parent[i] = i;
				if ( audWatchSpots[i].team == t && audWatchSpots[i].dest == d ) spotAt[audWatchSpots[i].node] = i;
			}
			for ( i = 0; i < audNumWatchSpots; i++ ) {
				const navNode_t *n = &navNodes[audWatchSpots[i].node];
				int cx, cy, b;
				if ( audWatchSpots[i].team != t || audWatchSpots[i].dest != d ) continue;
				cx = n->cell % cellW;
				cy = n->cell / cellW;
				for ( dy = -1; dy <= 1; dy++ ) {
					for ( dx = -1; dx <= 1; dx++ ) {
						int cell;
						if ( cx + dx < 0 || cy + dy < 0 || cx + dx >= cellW || cy + dy >= cellH ) continue;
						cell = ( cy + dy ) * cellW + cx + dx;
						for ( b = cellFirst[cell]; b < cellFirst[cell] + cellCount[cell]; b++ ) {
							if ( spotAt[b] < 0 || spotAt[b] == i || UfFind( parent, i ) == UfFind( parent, spotAt[b] ) ) continue;
							if ( AudJoined( audWatchSpots[i].node, b ) ) parent[UfFind( parent, i )] = UfFind( parent, spotAt[b] );
						}
					}
				}
			}
			/* the areas, each from its first spot */
			for ( i = 0; i < audNumWatchSpots; i++ ) {
				audWatchArea_t *a;
				int root, m;
				if ( audWatchSpots[i].team != t || audWatchSpots[i].dest != d || UfFind( parent, i ) != i ) continue;
				root = i;
				a = &audWatchAreas[audNumWatchAreas++];
				a->team = t;
				a->dest = d;
				a->example = -1;
				a->marker = -1;
				a->list = malloc( ( audNumWatchSpots + 1 ) * sizeof( int ) );
				memset( routeSeen, 0, audNumRoutes + 1 );
				for ( j = 0; j < audNumWatchSpots; j++ ) {
					const audWatchSpot_t *sp = &audWatchSpots[j];
					const float *at = navNodes[sp->node].at;
					if ( sp->team != t || sp->dest != d || UfFind( parent, j ) != root ) continue;
					if ( !a->spots ) { a->lo[0] = a->hi[0] = at[0]; a->lo[1] = a->hi[1] = at[1]; }
					if ( at[0] < a->lo[0] ) a->lo[0] = at[0];
					if ( at[0] > a->hi[0] ) a->hi[0] = at[0];
					if ( at[1] < a->lo[1] ) a->lo[1] = at[1];
					if ( at[1] > a->hi[1] ) a->hi[1] = at[1];
					a->list[a->spots++] = j;
					for ( m = sp->firstHit; m < sp->firstHit + sp->numHit; m++ ) {
						if ( !routeSeen[audWatchHits[m]] ) { routeSeen[audWatchHits[m]] = 1; a->routes++; }
					}
					if ( a->example < 0 || AudBetterWatch( &sp->ex, sp->node, &audWatchSpots[a->example].ex,
						audWatchSpots[a->example].node ) ) a->example = j;
				}
				/* a watch_<label> marker on its floor: one of its spots, or a neighbour joined to one */
				for ( m = 0; m < numMarks && a->marker < 0; m++ ) {
					for ( j = 0; j < a->spots; j++ ) {
						if ( AudJoined( markNode[m], audWatchSpots[a->list[j]].node ) ) { a->marker = markEnt[m]; break; }
					}
				}
			}
			for ( i = 0; i < audNumWatchSpots; i++ ) {
				if ( audWatchSpots[i].team == t && audWatchSpots[i].dest == d ) spotAt[audWatchSpots[i].node] = -1;
			}
		}
	}
	free( spotAt ); free( parent ); free( markNode ); free( markEnt ); free( routeSeen );
}

/* "a defender", "an attacker" */
static const char *AudOne( int t ) {
	return t == 0 ? "an attacker" : t == 1 ? "a defender" : "a player";
}

/* The findings (an OK line for a marked one) and the power positions */
static void AudReportWatches( int bit ) {
	int i, t, d;
	for ( i = 0; i < audNumWatchAreas; i++ ) {
		const audWatchArea_t *a = &audWatchAreas[i];
		const audWatchSpot_t *sp = &audWatchSpots[a->example];
		const audStretch_t *x = &sp->ex;
		const audRoute_t *rt = &audRoutes[x->route];
		const audRoutePt_t *p0 = &audRoutePts[rt->first + x->i0], *p1 = &audRoutePts[rt->first + x->i1];
		const char *ru = audTeams[rt->team].name, *wt = audTeams[a->team].name;
		char whose[160], late[96], text[2048], away[32], eye[32], chest[32];
		float tw[2];
		/* Num's and Vec's buffers turn over: Feet takes three of Num's */
		Q_strncpyz( away, Num( (float)floor( Distance( navNodes[sp->node].at, navNodes[p0->node].at ) + 0.5f ) ), sizeof( away ) );
		Q_strncpyz( eye, Num( audBodyH[x->stance][AUD_HEAD] ), sizeof( eye ) );
		Q_strncpyz( chest, Num( audBodyH[x->stance][AUD_CHEST] ), sizeof( chest ) );
		tw[0] = audTeams[a->team].run[sp->node];
		tw[1] = audTeams[a->team].sprint[sp->node];
		if ( a->dest < 2 ) Com_sprintf( whose, sizeof( whose ), "its best way from %i of their %i starts", a->routes,
			audDestNum[rt->team][a->dest] );
		else Com_sprintf( whose, sizeof( whose ), "from site %c's plant spot", 'A' + a->dest - 2 );
		if ( x->wayRound >= NAV_INF ) Com_sprintf( late, sizeof( late ), "the %s never get to it", ru );
		else Com_sprintf( late, sizeof( late ), "the %s get to it only %.1f s after the end of that route", ru,
			x->wayRound / 1000.0f );
		Com_sprintf( text, sizeof( text ), "%s at %s (%s; %i spot%s of the area, x %.0f to %.0f, y %.0f to %.0f) "
			"watches the %s' %s (%s): %i of the %i points from %s to %s (%.1f s of it running), %.1f s or more before "
			"the %s get there (the %s there by %.1f s running, %.1f s sprinting; the %s at the first by %.1f s, %.1f s), "
			"%s away; the %s there see only his %s (%i of the %i points; nothing below his eye, %s above the feet), while "
			"he sees their %s; and %s", AudOne( a->team ), Feet( navNodes[sp->node].at ),
			audEyeNames[x->stance], a->spots, a->spots == 1 ? "" : "s", a->lo[0], a->hi[0], a->lo[1], a->hi[1], ru,
			AudDestText( a->dest ), whose, x->watched, x->i1 - x->i0 + 1, Feet( navNodes[p0->node].at ),
			Feet( navNodes[p1->node].at ), ( p1->cum - p0->cum ) / 1000.0f, x->lead / 1000.0f, ru, wt, tw[0] / 1000.0f,
			tw[1] / 1000.0f, ru, p0->t[0] / 1000.0f, p0->t[1] / 1000.0f,
			away, ru, AudMaskText( x->rmask ), AudBits( x->rmask ), AUD_POINTS, eye, AudMaskText( x->wmask ), late );
		if ( a->marker >= 0 ) {
			Report( MC_OK, &ents[a->marker], bit, "watch %s: a head-glitch watch, marked intended: %s",
				ents[a->marker].targetname, text );
			continue;
		}
		Report( MC_WARN, NULL, bit, "HEAD-GLITCH WATCH: %s - he sees them over cover or through a gap that shows them "
			"only his head, from out of their way and long before they come: raise it to his eye (screen the line: a "
			"wall, or common/weapclip; common/clip lets it through) or lower it to show his chest (%s above the feet), "
			"or mark it intended with an info_null \"targetname\" \"watch_<label>\" on its floor", text, chest );
	}
	for ( t = 0; t < audNumTeams; t++ ) {
		for ( d = 0; d < AUD_DESTS; d++ ) {
			const audPower_t *pw = &audPower[t][d];
			if ( pw->node < 0 ) continue;
			Report( MC_OK, NULL, bit, "power position: the %s over the %s' %s: %s, watching %i of its %i points while "
				"showing them on average %.0f%% of himself (top to knee; %i standing, %i crouched)", audTeams[t].name,
				audTeams[1 - t].name, AudDestText( d ), Feet( navNodes[pw->node].at ), pw->watched,
				audDestNumPts[1 - t][d], 100.0f - 100.0f * pw->score / ( pw->watched * AUD_MIDDLE ), pw->standing,
				pw->watched - pw->standing );
		}
	}
}

/* The watches: the routes, every spot as a watcher, the areas, the report */
static void AudWatches( int bit ) {
	clock_t t0 = clock();
	double traces = audTraces;
	int t, d;
	audWatchDebug = getenv( "MAPCHECK_WATCH_DEBUG" ) != NULL;
	AudWatchSetup();
	AudBuildRoutes( bit );
	audRec = calloc( navNumNodes + 1, sizeof( *audRec ) );
	audRecStamp = 0;
	audNumWatchSpots = audNumWatchHits = audNumWatchAreas = 0;
	audWatchPairs = audWatchPvsPairs = 0;
	for ( t = 0; t < AUD_MAX_TEAMS; t++ ) {
		for ( d = 0; d < AUD_DESTS; d++ ) {
			memset( &audPower[t][d], 0, sizeof( audPower[t][d] ) );
			audPower[t][d].node = -1;
			audCandidates[t][d] = 0;
			audCandidateLate[t][d] = -NAV_INF;
		}
	}
	AudWatchSpots();
	AudWatchAreas();
	AudReportWatches( bit );
	/* the sight lines' count of traces stays theirs */
	audWatchTraces = audTraces - traces;
	audTraces = traces;
	audWatchSeconds = (double)( clock() - t0 ) / CLOCKS_PER_SEC;
}

static void JsonFeet( FILE *f, const vec3_t at ) {
	vec3_t p;
	VectorCopy( at, p );
	p[2] += MINS_Z;
	JsonVec( f, p );
}

static void JsonMask( FILE *f, int mask ) {
	int h, k, n = 0;
	fprintf( f, "[" );
	for ( h = 0; h < AUD_HEIGHTS; h++ ) {
		for ( k = 0; k < AUD_POINTS; k++ ) if ( ( mask & ( 1 << k ) ) && audPointHeight[k] == h ) break;
		if ( k < AUD_POINTS ) fprintf( f, "%s\"%s\"", n++ ? "," : "", audPointNames[h] );
	}
	fprintf( f, "]" );
}

static void JsonWatches( FILE *f ) {
	int i, j, t, d, n;
	fprintf( f, "\"watches\":{\"lead_ms\":%i,\"stop_ms\":%i,\"sprint_out_ms\":%i,\"aim_ms\":%i,\"near\":%s,\"far\":%s,"
		"\"stretch_ms\":%i,\"stretch_share\":%s,\"stretch_min\":%i,\"way_round_ms\":%i,\"pairs\":%.0f,\"pvs_pairs\":%.0f,"
		"\"traces\":%.0f,\n\"routes\":[", audLeadMs, audStopMs, audSprintOutMs, AUD_AIM_MS, Num( AUD_WATCH_NEAR ),
		Num( AUD_WATCH_FAR ), (int)AUD_STRETCH_MS, Num( AUD_STRETCH_SHARE ), AUD_STRETCH_MIN, (int)AUD_WAY_ROUND_MS,
		audWatchPairs, audWatchPvsPairs, audWatchTraces );
	for ( t = n = 0; t < audNumTeams; t++ ) {
		for ( d = 0; d < AUD_DESTS; d++ ) {
			if ( !audDestNum[t][d] ) continue;
			fprintf( f, "%s{\"team\":\"%s\",\"to\":\"%s\",\"routes\":%i,\"points\":%i,\"watching_spots\":", n++ ? "," : "",
				audTeams[t].name, AudDestName( d ), audDestNum[t][d], audDestNumPts[t][d] );
			for ( i = j = 0; i < audNumWatchSpots; i++ ) j += audWatchSpots[i].team == 1 - t && audWatchSpots[i].dest == d;
			fprintf( f, "%i,\"candidate_spots\":%i,\"candidate_latest_ms\":", j, audCandidates[1 - t][d] );
			if ( audCandidates[1 - t][d] ) fprintf( f, "%i", (int)floor( audCandidateLate[1 - t][d] + 0.5f ) );
			else fprintf( f, "null" );
			fprintf( f, "}" );
		}
	}
	fprintf( f, "],\n\"head_glitch\":[" );
	for ( i = 0; i < audNumWatchAreas; i++ ) {
		const audWatchArea_t *a = &audWatchAreas[i];
		const audWatchSpot_t *sp = &audWatchSpots[a->example];
		const audStretch_t *x = &sp->ex;
		const audRoute_t *rt = &audRoutes[x->route];
		const audRoutePt_t *p0 = &audRoutePts[rt->first + x->i0], *p1 = &audRoutePts[rt->first + x->i1];
		fprintf( f, "%s\n{\"team\":\"%s\",\"runners\":\"%s\",\"to\":\"%s\",\"at\":", i ? "," : "", audTeams[a->team].name,
			audTeams[rt->team].name, AudDestName( a->dest ) );
		JsonFeet( f, navNodes[sp->node].at );
		fprintf( f, ",\"stance\":\"%s\",\"spots\":%i,\"lo\":[%s,%s],\"hi\":[%s,%s],\"routes\":%i,\"of\":%i,\"watched\":%i,"
			"\"points\":%i,\"first\":", audEyeNames[x->stance], a->spots, Num( a->lo[0] ), Num( a->lo[1] ), Num( a->hi[0] ),
			Num( a->hi[1] ), a->routes, audDestNum[rt->team][a->dest], x->watched, x->i1 - x->i0 + 1 );
		JsonFeet( f, navNodes[p0->node].at );
		fprintf( f, ",\"last\":" );
		JsonFeet( f, navNodes[p1->node].at );
		fprintf( f, ",\"stretch_ms\":%i,\"lead_ms\":%i,\"watcher_ms\":[%i,%i],\"runner_ms\":[%i,%i],\"dist\":%i,"
			"\"way_round_ms\":", Ms( p1->cum - p0->cum ), Ms( x->lead ), Ms( audTeams[a->team].run[sp->node] ),
			Ms( audTeams[a->team].sprint[sp->node] ), Ms( p0->t[0] ), Ms( p0->t[1] ),
			(int)floor( Distance( navNodes[sp->node].at, navNodes[p0->node].at ) + 0.5f ) );
		if ( x->wayRound >= NAV_INF ) fprintf( f, "null" );
		else fprintf( f, "%i", (int)floor( x->wayRound + 0.5f ) );
		fprintf( f, ",\"runners_see\":" );
		JsonMask( f, x->rmask );
		fprintf( f, ",\"runners_see_points\":%i,\"watcher_sees\":", AudBits( x->rmask ) );
		JsonMask( f, x->wmask );
		fprintf( f, ",\"marker\":" );
		if ( a->marker >= 0 ) JsonString( f, ents[a->marker].targetname );
		else fprintf( f, "null" );
		fprintf( f, ",\"spot_list\":[" );
		for ( j = 0; j < a->spots; j++ ) {
			const float *at = navNodes[audWatchSpots[a->list[j]].node].at;
			fprintf( f, "%s[%s,%s]", j ? "," : "", Num( at[0] ), Num( at[1] ) );
		}
		fprintf( f, "]}" );
	}
	fprintf( f, "],\n\"power\":[" );
	for ( t = n = 0; t < audNumTeams; t++ ) {
		for ( d = 0; d < AUD_DESTS; d++ ) {
			const audPower_t *pw = &audPower[t][d];
			if ( pw->node < 0 ) continue;
			fprintf( f, "%s\n{\"team\":\"%s\",\"over\":\"%s\",\"to\":\"%s\",\"at\":", n++ ? "," : "", audTeams[t].name,
				audTeams[1 - t].name, AudDestName( d ) );
			JsonFeet( f, navNodes[pw->node].at );
			fprintf( f, ",\"score\":%s,\"watched\":%i,\"of\":%i,\"standing\":%i,\"crouched\":%i,\"hidden_share\":%s}",
				Num( pw->score / AUD_MIDDLE ), pw->watched, audDestNumPts[1 - t][d], pw->standing, pw->watched - pw->standing,
				Num( (float)floor( 100.0f * pw->score / ( pw->watched * AUD_MIDDLE ) + 0.5f ) / 100.0f ) );
		}
	}
	fprintf( f, "]},\n" );
}

static void AudWatchesFree( void ) {
	int t, d, i;
	for ( i = 0; i < audNumWatchAreas; i++ ) free( audWatchAreas[i].list );
	for ( t = 0; t < AUD_MAX_TEAMS; t++ ) {
		for ( d = 0; d < AUD_DESTS; d++ ) { free( audDestPts[t][d] ); audDestPts[t][d] = NULL; audDestNumPts[t][d] = 0; }
	}
	free( audRoutes ); free( audRoutePts ); free( audRec ); free( audWatchSpots ); free( audWatchHits ); free( audWatchAreas );
	audRoutes = NULL; audRoutePts = NULL; audRec = NULL; audWatchSpots = NULL; audWatchHits = NULL; audWatchAreas = NULL;
	audNumRoutes = audMaxRoutes = audNumRoutePts = audMaxRoutePts = 0;
	audNumWatchSpots = audMaxWatchSpots = audNumWatchHits = audMaxWatchHits = audNumWatchAreas = 0;
}

static void NavAudit( int gi, const char *file ) {
	FILE *f;
	int bit = 1 << gi, t, i, k, n, *src, si, numZones = 0;
	qboolean sd = mcGametypes[gi].gametype == GT_SND;
	audContact_t contact[2];
	audLines_t spawnLines, startLines, siteLines, crossLines;
	audSet_t set, other;
	audPlantZone_t zones[SND_MAX_SITES];
	int startPairs = 0, startCount = 0, infoCount = 0, sitePairs = 0, siteCount = 0, crossCount = 0, crossPairs = 0;
	clock_t t0 = clock();
	double graphSeconds, sightSeconds = 0;
	vec3_t mins, maxs;
	char watchCost[192];

	memset( contact, 0, sizeof( contact ) );
	memset( &spawnLines, 0, sizeof( spawnLines ) );
	memset( &startLines, 0, sizeof( startLines ) );
	memset( &siteLines, 0, sizeof( siteLines ) );
	memset( &crossLines, 0, sizeof( crossLines ) );
	memset( &set, 0, sizeof( set ) );
	memset( &other, 0, sizeof( other ) );
	memset( zones, 0, sizeof( zones ) );

	NavBuild();
	NavEntities( bit );
	NavExpandAll();
	NavFinish();
	NavComponents();
	NavReportGraph( bit );
	if ( sd ) NavCheckSites( gi );
	else NavCheckSpawns( gi );
	NavCheckTraps( bit );
	AudBody();
	audCull = cm.vised && CM_NumClusters() > 1;

	/* the sides' times */
	src = malloc( ( navNumNodes + 1 ) * sizeof( int ) );
	audNumTeams = 0;
	if ( sd ) {
		audTeams[audNumTeams].name = "attackers"; audTeams[audNumTeams++].pool = POOL_RED;
		audTeams[audNumTeams].name = "defenders"; audTeams[audNumTeams++].pool = POOL_BLUE;
	} else {
		audTeams[audNumTeams].name = "players"; audTeams[audNumTeams++].pool = POOL_DM;
	}
	{
		int *via = malloc( ( navNumNodes + 1 ) * sizeof( int ) );
		for ( t = 0; t < audNumTeams; t++ ) {
			n = 0;
			for ( i = 0; i < navNumStarts; i++ ) {
				if ( navStarts[i].pool == audTeams[t].pool && ( ents[navStarts[i].ent].present & bit ) &&
					navStarts[i].node >= 0 ) src[n++] = navStarts[i].node;
			}
			audTeams[t].starts = n;
			audTeams[t].run = malloc( ( navNumNodes + 1 ) * sizeof( float ) );
			audTeams[t].sprint = malloc( ( navNumNodes + 1 ) * sizeof( float ) );
			NavDijkstra( src, n, qfalse, audTeams[t].run, via );
			AudSprintDijkstra( src, n, audTeams[t].sprint );
		}
		free( via );
	}
	audReached = calloc( navNumNodes + 1, 1 );
	for ( n = 0; n < navNumNodes; n++ ) {
		for ( t = 0; t < audNumTeams; t++ ) if ( audTeams[t].run[n] < NAV_INF ) audReached[n] = 1;
	}
	audNodes = malloc( ( navNumNodes + 1 ) * sizeof( audSpot_t ) );
	for ( n = 0; n < navNumNodes; n++ ) AudSpotInit( &audNodes[n], navNodes[n].at, n );
	/* an audit of nothing is no pass: a side with no start on the floor has
	 * no times, so no sight line and no jump of it is looked at */
	for ( t = 0; t < audNumTeams; t++ ) {
		if ( audTeams[t].starts ) continue;
		Report( MC_ERROR, NULL, bit, "nothing to audit for the %s: no %s start stands on the movement graph's floor, so "
			"no floor is theirs and none of their sight lines%s or jumps is looked at - add the starts (check says what "
			"is wrong with them)", audTeams[t].name, audTeams[t].pool == POOL_RED ? "team_CTF_redplayer" :
			audTeams[t].pool == POOL_BLUE ? "team_CTF_blueplayer" : "info_player_deathmatch",
			sd ? " (first contact, the start areas, the plant zones)" : "" );
	}
	audCoarse = AUD_COARSE / navGrid > 1 ? AUD_COARSE / navGrid : 1;
	graphSeconds = (double)( clock() - t0 ) / CLOCKS_PER_SEC;

	/* --- sight ---------------------------------------------------------------- */
	t0 = clock();
	audTraces = audPairs = audPvsPairs = 0;
	if ( sd && audNumTeams == 2 ) {
		/* a. first contact, running and sprinting */
		AudFirstContact( audTeams[0].run, audTeams[1].run, &contact[0] );
		AudFirstContact( audTeams[0].sprint, audTeams[1].sprint, &contact[1] );
		for ( k = 0; k < 2; k++ ) {
			if ( !contact[k].found ) continue;
			Report( MC_OK, NULL, bit, "first contact %s: %.1f s - the attackers at %s (by %.1f s) and the defenders "
				"at %s (by %.1f s) see each other, %s apart", k ? "sprinting (the sprint model)" : "running",
				( contact[k].ta > contact[k].tb ? contact[k].ta : contact[k].tb ) / 1000.0f, Feet( navNodes[contact[k].a].at ),
				contact[k].ta / 1000.0f, Feet( navNodes[contact[k].b].at ), contact[k].tb / 1000.0f,
				Num( (float)(int)Distance( navNodes[contact[k].a].at, navNodes[contact[k].b].at ) ) );
		}
		/* b. the starts and the start areas */
		AudStartSight( gi, &spawnLines );
		{
			audSet_t area[2];
			int p, q;
			memset( area, 0, sizeof( area ) );
			for ( t = 0; t < 2; t++ ) AudStartArea( t, AUD_START_INFO_MS, &area[t] );
			for ( p = 0; p < area[0].num; p++ ) {
				for ( q = 0; q < area[1].num; q++ ) {
					const audSpot_t *a = area[0].s[p], *b = area[1].s[q];
					float ta = audTeams[0].run[a->node], tb = audTeams[1].run[b->node];
					qboolean inner = ta <= AUD_START_AREA_MS && tb <= AUD_START_AREA_MS;
					if ( inner ) startPairs++;
					if ( !AudSees( a, b ) ) continue;
					infoCount++;
					if ( inner ) {
						startCount++;
						AudAddLine( &startLines, a, b );
					}
				}
			}
			AudPickLines( &startLines, AudEarliestFirst );
			if ( startCount ) {
				const audLine_t *l = &startLines.l[0];
				Report( MC_WARN, NULL, bit, "the start areas see each other: %i lines between floor the attackers reach "
					"within %.1f s of their starts and floor the defenders reach within %.1f s of theirs (running); "
					"the earliest: the attackers at %s (%.1f s) and the defenders at %s (%.1f s), %s apart - block it, "
					"so neither side is shot leaving its start", startCount, AUD_START_AREA_MS / 1000.0f,
					AUD_START_AREA_MS / 1000.0f, Feet( l->a ), l->ta[0] / 1000.0f, Feet( l->b ), l->tb[1] / 1000.0f,
					Num( (float)(int)l->len ) );
			}
			Report( MC_OK, NULL, bit, "start areas: %i lines within %.1f s of both sides' starts (of %i pairs), %i within "
				"%.1f s", startCount, AUD_START_AREA_MS / 1000.0f, startPairs, infoCount, AUD_START_INFO_MS / 1000.0f );
			for ( t = 0; t < 2; t++ ) free( area[t].s );
		}
		/* c, d. the plant zones */
		for ( si = 0; si < SND_MAX_SITES; si++ ) {
			audPlantZone_t *z = &zones[numZones];
			if ( navSites[si].ent < 0 || !( ents[navSites[si].ent].present & bit ) ) continue;
			z->site = si;
			z->numSpots = AudPlantSpots( &navSites[si], &z->spots );
			z->fromMarker = calloc( navNumMarkers + 1, sizeof( int ) );
			numZones++;
		}
		if ( !numZones ) {
			Report( MC_ERROR, NULL, bit, "nothing to audit at the sites: no peace_bombsite, so no plant zone's sight "
				"lines are looked at (and S&D never starts a round here) - place sites A and B" );
		} else if ( numZones == 1 ) {
			Report( MC_WARN, NULL, bit, "only one peace_bombsite: site %c's plant zone is audited, and nothing is site to "
				"site - place the other", 'A' + zones[0].site );
		}
		if ( numZones == 2 ) {
			int p, q;
			for ( p = 0; p < zones[0].numSpots; p++ ) {
				for ( q = 0; q < zones[1].numSpots; q++ ) {
					sitePairs++;
					if ( AudSees( &zones[0].spots[p], &zones[1].spots[q] ) ) {
						AudAddLine( &siteLines, &zones[0].spots[p], &zones[1].spots[q] );
					}
				}
			}
			siteCount = siteLines.num;
			AudPickLines( &siteLines, AudLongestFirst );
			if ( siteCount ) {
				Report( MC_WARN, NULL, bit, "the sites see each other: %i of %i lines between a player in site %c's plant "
					"zone and one in site %c's are clear; the longest %s to %s, %s - a defender should not hold both "
					"sites from one spot: block it", siteCount, sitePairs, 'A' + zones[0].site, 'A' + zones[1].site,
					Feet( siteLines.l[0].a ), Feet( siteLines.l[0].b ), Num( (float)(int)siteLines.l[0].len ) );
			}
		}
		for ( k = 0; k < numZones; k++ ) {
			audPlantZone_t *z = &zones[k];
			for ( t = 0; t < 2; t++ ) {
				AudStartArea( t, AUD_START_AREA_MS, &set );
				z->fromStart[t] = AudExposure( &set, z->spots, z->numSpots );
			}
			for ( i = 0; i < navNumMarkers; i++ ) {
				AudMarkerArea( i, &set );
				z->fromMarker[i] = set.num ? AudExposure( &set, z->spots, z->numSpots ) : -1;
			}
			if ( numZones == 2 ) {
				other.num = 0;
				for ( i = 0; i < zones[1 - k].numSpots; i++ ) AudSetAdd( &other, &zones[1 - k].spots[i] );
				z->fromOther = AudExposure( &other, z->spots, z->numSpots );
			}
			z->farNode = -1;
			for ( n = 0; n < navGridNodes; n++ ) {
				int seen = 0;
				float away;
				if ( !audReached[n] || !AudGridCoarse( n ) ) continue;
				for ( i = 0; i < z->numSpots; i++ ) {
					if ( AudSeesPlanter( &audNodes[n], &z->spots[i] ) ) {
						z->lines++;
						seen++;
						AudAddLine( &z->longest, &audNodes[n], &z->spots[i] );
					}
				}
				away = Distance( navNodes[n].at, ents[navSites[z->site].ent].origin );
				if ( away < AUD_FAR_WATCH || seen < AUD_WATCH_SHARE * z->numSpots || !seen ) continue;
				z->farViewers++;
				if ( z->farNode < 0 || seen > z->farSeen || ( seen == z->farSeen && away >
					Distance( navNodes[z->farNode].at, ents[navSites[z->site].ent].origin ) ) ) {
					z->farNode = n;
					z->farSeen = seen;
				}
			}
			AudPickLines( &z->longest, AudLongestFirst );
			if ( z->farNode >= 0 ) {
				float d;
				int m = AudNearestMarker( navNodes[z->farNode].at, &d );
				Report( MC_WARN, &ents[navSites[z->site].ent], bit, "site %c's plant zone is watched from afar: %i spots "
					"of the %i-unit grid at least %.0f units from the site see %.0f%% or more of its %i crouched plant "
					"spots; from %s (%s away%s%s) %i are in sight - a defender there holds the plant from far off: "
					"screen the line", 'A' + z->site, z->farViewers, navGrid * audCoarse, AUD_FAR_WATCH,
					AUD_WATCH_SHARE * 100.0f, z->numSpots,
					Feet( navNodes[z->farNode].at ), Num( (float)(int)Distance( navNodes[z->farNode].at,
					ents[navSites[z->site].ent].origin ) ), m >= 0 ? ", near " : "", m >= 0 ?
					va( "%s", ents[navMarkers[m].ent].targetname ) : "", z->farSeen );
			}
			Report( MC_OK, &ents[navSites[z->site].ent], bit, "site %c: %i crouched plant spots; seen from the attackers' "
				"start area %i, the defenders' %i, the other site's plant zone %i%s%s", 'A' + z->site, z->numSpots,
				z->fromStart[0], z->fromStart[1], z->fromOther, z->longest.num ? "; the longest line into it from " : "",
				z->longest.num ? va( "%s, %s long", Feet( z->longest.l[0].a ), Num( (float)(int)z->longest.l[0].len ) ) : "" );
		}
		/* e. long lines across the front */
		{
			int *att = malloc( ( navGridNodes + 1 ) * sizeof( int ) ), *def = malloc( ( navGridNodes + 1 ) * sizeof( int ) );
			int na = 0, nd = 0, p, q;
			for ( n = 0; n < navGridNodes; n++ ) {
				float ta = audTeams[0].run[n], tb = audTeams[1].run[n];
				if ( !AudGridCoarse( n ) ) continue;
				if ( ta < NAV_INF && ta < tb ) att[na++] = n;
				else if ( tb < NAV_INF && tb <= ta ) def[nd++] = n;
			}
			for ( p = 0; p < na; p++ ) {
				for ( q = 0; q < nd; q++ ) {
					if ( Distance( navNodes[att[p]].at, navNodes[def[q]].at ) < AUD_LONG_LINE ) continue;
					crossPairs++;
					if ( !AudSees( &audNodes[att[p]], &audNodes[def[q]] ) ) continue;
					crossCount++;
					AudAddLine( &crossLines, &audNodes[att[p]], &audNodes[def[q]] );
				}
			}
			AudPickLines( &crossLines, AudLongestFirst );
			Report( MC_OK, NULL, bit, "cross-front lines: %i of %i pairs of %i-unit spots, one the attackers reach first "
				"and one the defenders do, at least %.0f apart, see each other%s%s", crossCount, crossPairs,
				navGrid * audCoarse, AUD_LONG_LINE, crossLines.num ? "; the longest " : "",
				crossLines.num ? va( "%s to %s, %s", Feet( crossLines.l[0].a ), Feet( crossLines.l[0].b ),
					Num( (float)(int)crossLines.l[0].len ) ) : "" );
			free( att ); free( def );
		}
	}
	sightSeconds = (double)( clock() - t0 ) / CLOCKS_PER_SEC;

	/* --- watches: head glitches and power positions ---------------------------- */
	audWatchSeconds = audWatchPairs = audWatchPvsPairs = audWatchTraces = 0;
	if ( sd && audNumTeams == 2 ) AudWatches( bit );

	/* --- jumps ----------------------------------------------------------------- */
	AudMeasureRates();
	AudOutside();
	AudSkyFloor();
	AudJumps();
	AudPerchMarkers();
	AudReportFinds( bit );
	watchCost[0] = 0;
	if ( sd && audNumTeams == 2 ) {
		Com_sprintf( watchCost, sizeof( watchCost ), "watches %.1f s (%i routes, %.0f pairs, %.0f through the PVS, %.0f "
			"traces); ", audWatchSeconds, audNumRoutes, audWatchPairs, audWatchPvsPairs, audWatchTraces );
	}
	printf( "mapcheck: audit: graph %.1f s; sight %.1f s (%.0f pairs, %.0f through the PVS%s, %.0f traces); %sjumps %.1f s "
		"(%i take-off spots, %i aims: %i up, %i across or down, %i shortcuts; %i runs, %i landings off the grid walked "
		"out; %i Pmove commands)\n", graphSeconds, sightSeconds, audPairs, audPvsPairs,
		audCull ? "" : ": no PVS, every pair traced", audTraces, watchCost, audJumpSeconds, audTakeoffs, audAims,
		audAimsUp, audAimsAcross, audAimsShort, audRuns, audWalks, audPmoves );

	/* --- the file --------------------------------------------------------------- */
	f = fopen( file, "wb" );
	if ( !f ) {
		fprintf( stderr, "mapcheck: cannot write %s\n", file );
		exit( 2 );
	}
	CM_ModelBounds( 0, mins, maxs );
	fprintf( f, "{\"format\":\"peace-audit\",\"version\":1,\"bsp\":" );
	{
		const char *name = bspName, *c;
		for ( c = bspName; *c; c++ ) if ( *c == '/' || *c == '\\' ) name = c + 1;
		JsonString( f, name );
	}
	fprintf( f, ",\"gametype\":\"%s\",\"grid\":%i,\"column\":%i,\"coarse\":%i,\"pvs\":%s,\"player_mins_z\":%i,",
		mcGametypes[gi].cli, navGrid, NAV_SUB, navGrid * audCoarse, audCull ? "true" : "false", MINS_Z );
	fprintf( f, "\"bounds\":[" );
	JsonVec( f, mins );
	fprintf( f, "," );
	JsonVec( f, maxs );
	fprintf( f, "],\"teams\":[" );
	for ( t = 0; t < audNumTeams; t++ ) fprintf( f, "%s\"%s\"", t ? "," : "", audTeams[t].name );
	fprintf( f, "],\n\"points\":{\"eyes\":{" );
	for ( k = 0; k < AUD_EYES; k++ ) fprintf( f, "%s\"%s\":%s", k ? "," : "", audEyeNames[k], Num( audEye[k] ) );
	for ( t = 0; t < 2; t++ ) {
		fprintf( f, "},\"%s\":{", t == AUD_STANDING_BODY ? "standing" : "crouched" );
		for ( k = 0; k < AUD_HEIGHTS; k++ ) fprintf( f, "%s\"%s\":%s", k ? "," : "", audPointNames[k], Num( audBodyH[t][k] ) );
	}
	fprintf( f, "},\"edge\":%s,\"edges_at\":[", Num( audSide ) );
	for ( k = n = 0; k < AUD_POINTS; k++ ) {
		if ( audPointSide[k] > 0 ) fprintf( f, "%s\"%s\"", n++ ? "," : "", audPointNames[audPointHeight[k]] );
	}
	fprintf( f, "]},\n\"limits\":{\"start_area_ms\":%i,\"start_info_ms\":%i,\"long_line\":%s,\"shortcut_ms\":%i,"
		"\"perch_mark\":%s,\"plant_step\":%i,\"marker_near\":%s,\"far_watch\":%s,\"watch_share\":%s},\n",
		AUD_START_AREA_MS, AUD_START_INFO_MS, Num( AUD_LONG_LINE ), (int)AUD_SHORTCUT_MS,
		Num( AUD_PERCH_MARK ), AUD_PLANT_STEP, Num( AUD_MARKER_NEAR ), Num( AUD_FAR_WATCH ), Num( AUD_WATCH_SHARE ) );
	/* the work done, as counts (the seconds are on mapcheck's own line, so the file is the same every run) */
	fprintf( f, "\"cost\":{\"pairs\":%.0f,\"pvs_pairs\":%.0f,\"traces\":%.0f,\"takeoffs\":%i,\"aims\":%i,\"runs\":%i,"
		"\"pmoves\":%i},\n", audPairs, audPvsPairs, audTraces, audTakeoffs, audAims, audRuns, audPmoves );
	fprintf( f, "\"first_contact\":{\"run\":" );
	JsonContact( f, &contact[0] );
	fprintf( f, ",\"sprint\":" );
	JsonContact( f, &contact[1] );
	fprintf( f, "},\n\"start_areas\":{\"spawn_lines\":%i,", spawnLines.num );
	JsonLines( f, "spawn", &spawnLines );
	fprintf( f, ",\"pairs\":%i,\"lines\":%i,\"info_lines\":%i,", startPairs, startCount, infoCount );
	JsonLines( f, "examples", &startLines );
	fprintf( f, "},\n\"site_to_site\":{\"pairs\":%i,\"lines\":%i,", sitePairs, siteCount );
	JsonLines( f, "longest", &siteLines );
	fprintf( f, "},\n\"plant\":[" );
	for ( k = 0; k < numZones; k++ ) {
		const audPlantZone_t *z = &zones[k];
		const mcEnt_t *e = &ents[navSites[z->site].ent];
		fprintf( f, "%s\n{\"site\":\"%c\",\"entity\":%i,\"origin\":", k ? "," : "", 'A' + z->site, e->label );
		JsonVec( f, e->origin );
		fprintf( f, ",\"radius\":%s,\"spots\":%i,\"from_attackers_start\":%i,\"from_defenders_start\":%i,\"from_other_site\":%i,"
			"\"lines\":%i,\"far_viewers\":%i,\"far_seen\":%i,\"far_from\":", Num( navSites[z->site].radius ), z->numSpots,
			z->fromStart[0], z->fromStart[1], z->fromOther, z->lines, z->farViewers, z->farSeen );
		if ( z->farNode >= 0 ) {
			vec3_t ff;
			VectorCopy( navNodes[z->farNode].at, ff );
			ff[2] += MINS_Z;
			JsonVec( f, ff );
		} else {
			fprintf( f, "null" );
		}
		fprintf( f, ",\"from_markers\":{" );
		for ( i = n = 0; i < navNumMarkers; i++ ) {
			if ( z->fromMarker[i] < 0 ) continue;
			fprintf( f, "%s", n++ ? "," : "" );
			JsonString( f, ents[navMarkers[i].ent].targetname );
			fprintf( f, ":%i", z->fromMarker[i] );
		}
		fprintf( f, "}," );
		JsonLines( f, "longest", &z->longest );
		fprintf( f, ",\"spot_list\":[" );
		for ( i = 0; i < z->numSpots; i++ ) fprintf( f, "%s[%s,%s]", i ? "," : "", Num( z->spots[i].at[0] ), Num( z->spots[i].at[1] ) );
		fprintf( f, "]}" );
	}
	fprintf( f, "],\n\"cross_front\":{\"over\":%s,\"pairs\":%i,\"lines\":%i,", Num( AUD_LONG_LINE ), crossPairs, crossCount );
	JsonLines( f, "longest", &crossLines );
	fprintf( f, "},\n" );
	if ( sd && audNumTeams == 2 ) JsonWatches( f );
	fprintf( f, "\"jumps\":{\"rates\":[" );
	for ( k = 0; k < audNumRates; k++ ) fprintf( f, "%s%i", k ? "," : "", audRates[k] );
	fprintf( f, "],\"early\":%i,\"strafe_deg\":%s,\"graph_msec\":%i,\"max_rise\":%s,\"outside_cells\":%i,\"rise\":[",
		AUD_EARLY, Num( AUD_STRAFE_DEG ), MC_MSEC, Num( audMaxRise ), audOutsideCells );
	for ( k = 1; k <= AUD_RATE_MAX_MSEC; k++ ) fprintf( f, "%s%s", k > 1 ? "," : "", Num( (float)floor( audRise[k] * 100 + 0.5f ) / 100 ) );
	fprintf( f, "],\"sprint_length\":[" );
	for ( k = 1; k <= AUD_RATE_MAX_MSEC; k++ ) fprintf( f, "%s%s", k > 1 ? "," : "", Num( (float)floor( audSprintDist[k] + 0.5f ) ) );
	fprintf( f, "],\"run_length\":[" );
	for ( k = 1; k <= AUD_RATE_MAX_MSEC; k++ ) fprintf( f, "%s%s", k > 1 ? "," : "", Num( (float)floor( audRunDist[k] + 0.5f ) ) );
	fprintf( f, "]},\n" );
	JsonFinds( f );
	/* markers, sites, starts, for the picture */
	fprintf( f, ",\n\"markers\":[" );
	for ( k = 0; k < navNumMarkers; k++ ) {
		const mcEnt_t *e = &ents[navMarkers[k].ent];
		fprintf( f, "%s{\"label\":", k ? "," : "" );
		JsonString( f, e->targetname + 7 );
		fprintf( f, ",\"origin\":" );
		JsonVec( f, e->origin );
		fprintf( f, ",\"node\":%i", navMarkers[k].node );
		for ( t = 0; t < audNumTeams; t++ ) {
			int m = navMarkers[k].node;
			fprintf( f, ",\"%s_ms\":%i,\"%s_sprint_ms\":%i", audTeams[t].name, m >= 0 && audTeams[t].run[m] < NAV_INF ?
				Ms( audTeams[t].run[m] ) : -1, audTeams[t].name, m >= 0 && audTeams[t].sprint[m] < NAV_INF ?
				Ms( audTeams[t].sprint[m] ) : -1 );
		}
		fprintf( f, "}" );
	}
	fprintf( f, "],\n\"starts\":[" );
	for ( i = n = 0; i < navNumStarts; i++ ) {
		const mcEnt_t *e = &ents[navStarts[i].ent];
		const char *team = NULL;
		for ( t = 0; t < audNumTeams; t++ ) if ( audTeams[t].pool == navStarts[i].pool ) team = audTeams[t].name;
		if ( !team || !( e->present & bit ) ) continue;
		fprintf( f, "%s{\"entity\":%i,\"team\":\"%s\",\"origin\":", n++ ? "," : "", e->label, team );
		JsonVec( f, e->origin );
		fprintf( f, "}" );
	}
	fprintf( f, "],\n\"sites\":[" );
	for ( k = n = 0; sd && k < SND_MAX_SITES; k++ ) {
		const mcEnt_t *e;
		if ( navSites[k].ent < 0 || !( ents[navSites[k].ent].present & bit ) ) continue;
		e = &ents[navSites[k].ent];
		fprintf( f, "%s{\"entity\":%i,\"site\":\"%c\",\"radius\":%s,\"origin\":", n++ ? "," : "", e->label, 'A' + k,
			Num( navSites[k].radius ) );
		JsonVec( f, e->origin );
		fprintf( f, "}" );
	}
	/* the floor seen from above, as the timings' file: nodes with the sides' times */
	fprintf( f, "],\n\"nodes\":[" );
	for ( i = 0; i < navNumNodes; i++ ) {
		fprintf( f, "%s[%s,%s,%s,%i", i ? "," : "", Num( navNodes[i].at[0] ), Num( navNodes[i].at[1] ),
			Num( navNodes[i].at[2] ), navNodes[i].special ? ents[navNodes[i].ent].label : -1 );
		for ( t = 0; t < audNumTeams; t++ ) fprintf( f, ",%i", audTeams[t].run[i] < NAV_INF ? Ms( audTeams[t].run[i] ) : -1 );
		fprintf( f, "]" );
		if ( i % 64 == 63 ) fprintf( f, "\n" );
	}
	fprintf( f, "],\n\"columns\":{\"x0\":%i,\"y0\":%i,\"step\":%i,\"w\":%i,\"h\":%i,\"rle\":[",
		colX0 * NAV_SUB, colY0 * NAV_SUB, NAV_SUB, colW, colH );
	{
		int run = 0, value = -2, first = 1, c;
		for ( c = 0; c <= colW * colH; c++ ) {
			int shown = -1;
			if ( c < colW * colH ) {
				for ( k = colFirst[c]; k < colFirst[c] + colCount[c]; k++ ) {
					int node = colFloors[k].node;
					if ( node < 0 ) continue;
					if ( audReached[node] ) { shown = node; break; }
					if ( shown < 0 ) shown = node;
				}
			}
			if ( c < colW * colH && shown == value ) { run++; continue; }
			if ( run ) {
				fprintf( f, "%s%i,%i", first ? "" : ",", value, run );
				first = 0;
			}
			value = shown;
			run = 1;
		}
	}
	fprintf( f, "]}}\n" );
	fclose( f );

	for ( t = 0; t < audNumTeams; t++ ) { free( audTeams[t].run ); free( audTeams[t].sprint ); }
	for ( k = 0; k < numZones; k++ ) { free( zones[k].spots ); free( zones[k].fromMarker ); free( zones[k].longest.l ); }
	free( spawnLines.l ); free( startLines.l ); free( siteLines.l ); free( crossLines.l ); free( set.s ); free( other.s );
	free( src ); free( audReached ); free( audNodes ); free( audRegion ); free( audLevel ); free( audOutsideCell ); free( audFinds );
	free( audWalkMemo );
	AudWatchesFree();
	audReached = NULL; audNodes = NULL; audRegion = NULL; audLevel = NULL; audOutsideCell = NULL; audFinds = NULL;
	audWalkMemo = NULL;
	audNumFinds = audMaxFinds = audWalkMemoSize = audWalkMemoUsed = 0;
	NavFree();
}
