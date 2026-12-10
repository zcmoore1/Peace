/* navgraph.c: mapcheck's movement graph, built from the player's real
 * movement. #included by mapcheck.c (one translation unit, as mapcheck.c
 * includes bg_pmove.c), never compiled on its own.
 *
 * The graph:
 *  - nodes: where a standing player's box (30 x 30 x 70) rests on walkable
 *    floor (normal z >= MIN_WALK_NORMAL), found by dropping the box down
 *    columns NAV_SUB apart over the whole map (the outside of a sealed map,
 *    its sky's back, is left out). The columns of one grid cell (navGrid
 *    units, default 32) that touch at a height (STEPSIZE apart at most) are
 *    one node, at the column with the most floor around it at its height
 *    (away from the edges of drops), then the one nearest the cell's
 *    centre. A gap the box fits through by NAV_SUB is always found: 38 units
 *    for the player's 30.
 *  - edges: between nodes of neighbouring cells, only where the real Pmove
 *    gets from one to the other: the player put on the first node already
 *    running toward the second at BG_PLAYER_SPEED, forward held and the view
 *    turned at the target every command (no sprint), until it stands there
 *    or runs out of time. Stairs, slopes, steps and drops come out of that
 *    (a drop is one-way: the way up is tried separately and fails). Ledges
 *    up to BG_JUMP_HEIGHT are tried again with one jump press (kind "jump").
 *    Gaps (NavExpandGaps): from a spot with no move out a way at its own
 *    height or higher (a drop, a pit, a wall), floor up to NAV_GAP_REACH off
 *    that way, from BG_JUMP_HEIGHT above to NAV_GAP_BELOW below, is tried
 *    running off the edge and with a jump pressed on the last command on the
 *    floor (at run speed: no sprint jumps).
 *    Ladders: each ladder face (a brush side with surfaceparm ladder, as
 *    PM_LadderTrace finds them) pairs the floor in front of its foot with
 *    the floor behind its top, climbed with forward held (back to climb
 *    down: PM_LadderMove climbs with forwardmove, whatever the view).
 *    A node's moves are tried once a player can get to it from a start
 *    (NavExpandAll): floor nobody reaches has no moves out.
 *  - an edge's time is the measured time to cross the target's line (the
 *    line through it across the way it was walked), within a command, in
 *    the air too (a drop or jump lands past it: the ground after the line is
 *    the next edge's), plus
 *    what arriving below full speed costs before running at full speed again
 *    (NavRecovery: a step up, a hard landing, a jump's landing slowdown), so
 *    the times along a path add up to what running it costs.
 *
 * Arrival times are Dijkstra over the edge times; routes are the best paths,
 * replayed as one continuous Pmove run from a standing start by a steering
 * controller (NavReplay: after a landing it goes on from the nearest
 * waypoint at the landing's height, or, off its path, along the best way from
 * where it landed), once running and once sprinting as a player does
 * (MW2's meter: PM_CheckSprint, a press to start, pressed again as soon as
 * the meter allows). Speeds are a class speed of 1.0 (MOVECLASS_NONE: SMG,
 * pistol, sniper classes); the rifle and shotgun classes' 0.95 take 1/0.95
 * as long on the ground. Crouch-only and prone-only spaces, water and
 * moving brushes are not part of the graph. */

#define NAV_SUB             8      /* spacing of the floor columns */
#define NAV_GRID_DEFAULT    32     /* a cell: one node per floor level and cell */
#define NAV_GRID_MIN        16
#define NAV_GRID_MAX        64
#define NAV_LATERAL         8.0f   /* arrival: within this of the target's line */
#define NAV_ZTOL            10.0f  /* ... and this of its height */
#define NAV_NEAR            4.0f   /* ... or this near it */
#define NAV_STUCK_MS        320    /* an edge run that gets no nearer for this long stops */
#define NAV_STUCK_MOVE      1.0f
#define NAV_LADDER_DOWN     8.0f   /* on a ladder, a target this far below is climbed down to */
#define NAV_LADDER_LEAVE    8      /* commands a player backs away from a ladder it let go of */
#define NAV_LADDER_PICK     2      /* floor spots tried at each end of a ladder face */
#define NAV_LOOKAHEAD       12     /* waypoints the route controller may cut across */
#define NAV_RECOVER_MS      400    /* a replay no nearer its next waypoint this long goes back onto the path */
#define NAV_RECOVER_HOLD_MS 1000   /* ... and follows its waypoints, no cutting across, this long */
#define NAV_RECOVERIES      4      /* ... and stops after this many in a row with no waypoint passed */
#define NAV_DIRECT_MARGIN   12.0f  /* cutting across keeps this much more room than the box */
#define NAV_CUT_COS         0.7071f /* ... toward a waypoint within 45 degrees of the way it runs */
#define NAV_JUMP_COS        0.9397f /* a replay jumps running within 20 degrees of the ledge's way */
#define NAV_LEDGE_NEAR_MAX  2.0f    /* ... and meets the face at its rise's top, a ledge this near BG_JUMP_HEIGHT */
#define NAV_BLOCKED_SPEED   60.0f  /* a replay this slow on the ground is held up: it slides along the face */
#define NAV_TRAP_MIN        3      /* one-way regions smaller than this many nodes are not reported */
#define NAV_GAP_REACH       160.0f /* gap moves: floor at most this far off (a running jump clears about 150) */
#define NAV_GAP_BELOW       64.0f  /* ... and at most this far below (farther down, the floor between is the way) */
#define NAV_INF             1e30f

typedef enum { NAV_WALK, NAV_DROP, NAV_JUMP, NAV_LADDER, NAV_KINDS } navKind_t;
static const char *navKindNames[NAV_KINDS] = { "walk", "drop", "jump", "ladder" };

typedef struct {
	vec3_t at;			/* the player's origin standing there */
	int cell;			/* its cell, -1 outside the grid */
	qboolean special;	/* a start, a site's plant spot or a marker (after the grid nodes) */
	int ent;			/* special: the entity it stands for */
	int firstEdge;		/* the outgoing list while building (navEdge_t.next) */
} navNode_t;

/* takeoff: for a jump, how far from the target (horizontally) the edge's run
 * pressed it; a negative one: pressed on the last command on the floor (a
 * gap), as the replay does. faceMs: for a jump up a ledge, how long the edge's
 * run had left to the ledge's face when it pressed (NavFaceMs), -1 when it saw
 * none (the replay then presses where the edge's run did) */
typedef struct { int from, to, next; float ms; int kind; float takeoff, faceMs; } navEdge_t;
typedef struct { float z; int node; } navFloor_t;

static int navGrid = NAV_GRID_DEFAULT;
static int navDebug;		/* MAPCHECK_NAV_DEBUG: print every replay command */
static navNode_t *navNodes;
static int navNumNodes, navMaxNodes, navGridNodes;
static navEdge_t *navEdges;
static int navNumEdges, navMaxEdges;
/* columns: x = ( colX0 + i ) * NAV_SUB + NAV_SUB / 2 */
static int colX0, colY0, colW, colH;
static int *colFirst, *colCount;
static navFloor_t *colFloors;
static int numColFloors, maxColFloors;
/* cells: x from ( cellX0 + i ) * navGrid */
static int cellX0, cellY0, cellW, cellH;
static int *cellFirst, *cellCount;
/* the finished graph: edges by source and by target */
static int *outStart, *outList, *inStart, *inList;
/* statistics */
static int navSims, navPmoves, navLadderFaces, navJumpTries, navGapTries, navFailedSims, navFailedPmoves, navExpanded;
static double navBuildSeconds;

/* the entities the graph is asked about (NavEntities) */
typedef struct { int ent, node, pool; } navStart_t;
typedef struct { int ent, index, node; float radius; } navSite_t;
typedef struct { int ent, node; } navMarker_t;

static navStart_t *navStarts;
static int navNumStarts;
static navSite_t navSites[SND_MAX_SITES];
static navMarker_t *navMarkers;
static int navNumMarkers;

static float Horizontal( const vec3_t a, const vec3_t b ) {
	float dx = a[0] - b[0], dy = a[1] - b[1];
	return (float)sqrt( dx * dx + dy * dy );
}

static int FloorDiv( int a, int b ) {
	int q = a / b;
	if ( ( a % b ) && ( ( a < 0 ) != ( b < 0 ) ) ) q--;
	return q;
}

static int NavNewNode( const vec3_t at, int cell, int ent ) {
	navNode_t *n;
	if ( navNumNodes == navMaxNodes ) {
		navMaxNodes = navMaxNodes ? navMaxNodes * 2 : 1024;
		navNodes = realloc( navNodes, navMaxNodes * sizeof( *navNodes ) );
	}
	n = &navNodes[navNumNodes];
	VectorCopy( at, n->at );
	n->cell = cell;
	n->special = qfalse;
	n->ent = ent;
	n->firstEdge = -1;
	return navNumNodes++;
}

static int NavFindEdge( int from, int to ) {
	int e;
	for ( e = navNodes[from].firstEdge; e >= 0; e = navEdges[e].next ) {
		if ( navEdges[e].to == to ) return e;
	}
	return -1;
}

static void NavAddEdge( int from, int to, float ms, int kind, float takeoff, float faceMs ) {
	navEdge_t *e;
	if ( NavFindEdge( from, to ) >= 0 ) return;
	if ( navNumEdges == navMaxEdges ) {
		navMaxEdges = navMaxEdges ? navMaxEdges * 2 : 4096;
		navEdges = realloc( navEdges, navMaxEdges * sizeof( *navEdges ) );
	}
	e = &navEdges[navNumEdges];
	e->from = from;
	e->to = to;
	e->ms = ms;
	e->kind = kind;
	e->takeoff = takeoff;
	e->faceMs = faceMs;
	e->next = navNodes[from].firstEdge;
	navNodes[from].firstEdge = navNumEdges++;
}

/* --- the floor: columns, then nodes ----------------------------------------- */

/* Where the box comes to rest on the floor of an interior: q3map2 fills the
 * outside of a sealed map (opaque leaves, cluster -1); a hand-written BSP
 * with one cluster has no outside to tell. */
static qboolean NavInside( const vec3_t at ) {
	vec3_t eye;
	if ( CM_NumClusters() <= 1 ) return qtrue;
	VectorCopy( at, eye );
	eye[2] += DEFAULT_VIEWHEIGHT;
	return CM_LeafCluster( CM_PointLeafnum( eye ) ) >= 0;
}

/* Every floor a standing box rests on down one column, top to bottom (as
 * FindReach drops it). The first floor a box dropped from above the map
 * meets is the outside of its top (the sky's or roof's back) and is skipped. */
static void NavColumn( float x, float y, float zTop, float zBottom ) {
	vec3_t start, end;
	trace_t tr;
	float z = zTop;
	int guard;
	qboolean outside = qtrue;

	for ( guard = 0; z > zBottom && guard < 512; guard++ ) {
		VectorSet( start, x, y, z );
		VectorSet( end, x, y, zBottom );
		Trace( &tr, start, playerMins, playerMaxs, end, ENTITYNUM_NONE, MASK_PLAYERSOLID );
		if ( tr.allsolid ) { z -= NAV_SUB; outside = qfalse; continue; }
		if ( tr.fraction == 1.0f ) break;
		if ( !outside && tr.plane.normal[2] >= MIN_WALK_NORMAL &&
			( !tr.startsolid || BoxClear( tr.endpos, playerMins, playerMaxs, MASK_PLAYERSOLID ) ) &&
			NavInside( tr.endpos ) ) {
			if ( numColFloors == maxColFloors ) {
				maxColFloors = maxColFloors ? maxColFloors * 2 : 4096;
				colFloors = realloc( colFloors, maxColFloors * sizeof( *colFloors ) );
			}
			colFloors[numColFloors].z = tr.endpos[2];
			colFloors[numColFloors].node = -1;
			numColFloors++;
		}
		outside = qfalse;
		/* on below this floor: the box's top under its surface */
		z = tr.endpos[2] + MINS_Z - DEFAULT_HEIGHT - 1;
	}
}

static float ColX( int i ) { return (float)( ( colX0 + i ) * NAV_SUB + NAV_SUB / 2 ); }
static float ColY( int j ) { return (float)( ( colY0 + j ) * NAV_SUB + NAV_SUB / 2 ); }

static void NavScanColumns( void ) {
	vec3_t mins, maxs;
	int i, j, c;
	CM_ModelBounds( 0, mins, maxs );
	colX0 = FloorDiv( (int)floor( mins[0] ), NAV_SUB );
	colY0 = FloorDiv( (int)floor( mins[1] ), NAV_SUB );
	colW = FloorDiv( (int)ceil( maxs[0] ), NAV_SUB ) - colX0 + 1;
	colH = FloorDiv( (int)ceil( maxs[1] ), NAV_SUB ) - colY0 + 1;
	/* whole cells */
	c = navGrid / NAV_SUB;
	cellX0 = FloorDiv( colX0, c );
	cellY0 = FloorDiv( colY0, c );
	cellW = FloorDiv( colX0 + colW - 1, c ) - cellX0 + 1;
	cellH = FloorDiv( colY0 + colH - 1, c ) - cellY0 + 1;
	colX0 = cellX0 * c;
	colY0 = cellY0 * c;
	colW = cellW * c;
	colH = cellH * c;
	colFirst = calloc( (size_t)colW * colH, sizeof( int ) );
	colCount = calloc( (size_t)colW * colH, sizeof( int ) );
	for ( j = 0; j < colH; j++ ) {
		for ( i = 0; i < colW; i++ ) {
			int k = j * colW + i;
			colFirst[k] = numColFloors;
			NavColumn( ColX( i ), ColY( j ), maxs[2] + 1 - MINS_Z, mins[2] - DEFAULT_HEIGHT - 1 );
			colCount[k] = numColFloors - colFirst[k];
		}
	}
}

static int UfFind( int *parent, int a ) {
	while ( parent[a] != a ) { parent[a] = parent[parent[a]]; a = parent[a]; }
	return a;
}

/* How many of a column's eight neighbours have a floor at about its height */
static int ColumnSupport( int i, int j, float z ) {
	int di, dj, k, n = 0;
	for ( dj = -1; dj <= 1; dj++ ) {
		for ( di = -1; di <= 1; di++ ) {
			int c;
			if ( ( !di && !dj ) || i + di < 0 || j + dj < 0 || i + di >= colW || j + dj >= colH ) continue;
			c = ( j + dj ) * colW + i + di;
			for ( k = colFirst[c]; k < colFirst[c] + colCount[c]; k++ ) {
				if ( fabs( colFloors[k].z - z ) <= STEPSIZE ) { n++; break; }
			}
		}
	}
	return n;
}

/* One node per set of a cell's column floors that touch (8-neighbour
 * columns, STEPSIZE apart at most), at the column nearest the cell's centre. */
static void NavMakeNodes( void ) {
	int c = navGrid / NAV_SUB, cx, cy, i, j, a, b, n, k;
	int maxEntries = 0, numEntries;
	int *entCol = NULL, *entFloor = NULL, *parent = NULL, *best = NULL;
	float *bestDist = NULL;

	cellFirst = calloc( (size_t)cellW * cellH, sizeof( int ) );
	cellCount = calloc( (size_t)cellW * cellH, sizeof( int ) );
	for ( cy = 0; cy < cellH; cy++ ) {
		for ( cx = 0; cx < cellW; cx++ ) {
			int cell = cy * cellW + cx;
			float centreX = (float)( ( cellX0 + cx ) * navGrid ) + navGrid * 0.5f;
			float centreY = (float)( ( cellY0 + cy ) * navGrid ) + navGrid * 0.5f;
			numEntries = 0;
			for ( j = 0; j < c; j++ ) {
				for ( i = 0; i < c; i++ ) {
					int col = ( cy * c + j ) * colW + cx * c + i;
					for ( k = 0; k < colCount[col]; k++ ) {
						if ( numEntries == maxEntries ) {
							maxEntries = maxEntries ? maxEntries * 2 : 64;
							entCol = realloc( entCol, maxEntries * sizeof( int ) );
							entFloor = realloc( entFloor, maxEntries * sizeof( int ) );
							parent = realloc( parent, maxEntries * sizeof( int ) );
							best = realloc( best, maxEntries * sizeof( int ) );
							bestDist = realloc( bestDist, maxEntries * sizeof( float ) );
						}
						entCol[numEntries] = col;
						entFloor[numEntries] = colFirst[col] + k;
						parent[numEntries] = numEntries;
						numEntries++;
					}
				}
			}
			cellFirst[cell] = navNumNodes;
			for ( a = 0; a < numEntries; a++ ) {
				int ax = entCol[a] % colW, ay = entCol[a] / colW;
				for ( b = a + 1; b < numEntries; b++ ) {
					int bx = entCol[b] % colW, by = entCol[b] / colW;
					if ( entCol[a] == entCol[b] || abs( ax - bx ) > 1 || abs( ay - by ) > 1 ) continue;
					if ( fabs( colFloors[entFloor[a]].z - colFloors[entFloor[b]].z ) > STEPSIZE ) continue;
					parent[UfFind( parent, a )] = UfFind( parent, b );
				}
			}
			for ( a = 0; a < numEntries; a++ ) best[a] = -1;
			for ( a = 0; a < numEntries; a++ ) {
				int r = UfFind( parent, a );
				float dx = ColX( entCol[a] % colW ) - centreX, dy = ColY( entCol[a] / colW ) - centreY;
				/* the column with the most floor around it at its height (away
				 * from the edges of drops), then the one nearest the centre */
				float d = dx * dx + dy * dy - 4.0f * navGrid * navGrid *
					ColumnSupport( entCol[a] % colW, entCol[a] / colW, colFloors[entFloor[a]].z );
				if ( best[r] < 0 || d < bestDist[r] ) { best[r] = a; bestDist[r] = d; }
			}
			/* nodes in the order of their first entry: top floors first */
			for ( a = 0; a < numEntries; a++ ) {
				int r = UfFind( parent, a );
				vec3_t at;
				if ( best[r] < 0 ) continue;
				n = best[r];
				VectorSet( at, ColX( entCol[n] % colW ), ColY( entCol[n] / colW ), colFloors[entFloor[n]].z );
				best[r] = -1 - NavNewNode( at, cell, 0 );	/* now the node, encoded */
			}
			for ( a = 0; a < numEntries; a++ ) {
				int r = UfFind( parent, a );
				colFloors[entFloor[a]].node = -1 - best[r];
			}
			cellCount[cell] = navNumNodes - cellFirst[cell];
		}
	}
	navGridNodes = navNumNodes;
	free( entCol ); free( entFloor ); free( parent ); free( best ); free( bestDist );
}

static int NavCellOf( const vec3_t at ) {
	int cx = FloorDiv( (int)floor( at[0] ), navGrid ) - cellX0;
	int cy = FloorDiv( (int)floor( at[1] ), navGrid ) - cellY0;
	if ( cx < 0 || cy < 0 || cx >= cellW || cy >= cellH ) return -1;
	return cy * cellW + cx;
}

/* --- driving the real Pmove ------------------------------------------------- */

static qboolean OnLadder( void ) { return ( ps.stats[STAT_LADDER] & LADDER_ATTACHED ) != 0; }
static qboolean Grounded( void ) { return ps.groundEntityNum != ENTITYNUM_NONE && !OnLadder(); }

static int navLadderNear;		/* commands left of leaving a ladder backward */
static float navLadderFacing;	/* the inward yaw of the last ladder (LADDER_FACING) */

/* A command: the view turned level at target, forward held. On a ladder
 * (PM_LadderMove: forwardmove climbs, rightmove goes along the face, whatever
 * the view): up while the target is above or beyond the face (over its top),
 * else down, which lets go of the ladder once the feet stand (PM_CheckLadder),
 * stepping along the face toward a target beside it. Just off a ladder, a
 * target that is not up it is walked to backward, facing the ladder, as a
 * player leaves one: forward would grab it again (PM_LadderTrace attaches
 * within BG_LADDER_REACH whatever the view) and climb. */
static void NavSteer( const vec3_t target, int buttons, int upmove ) {
	vec3_t d;
	float yaw, beyond, along;
	VectorSubtract( target, ps.origin, d );
	yaw = ( d[0] != 0 || d[1] != 0 ) ? (float)( atan2( d[1], d[0] ) * ( 180.0 / M_PI ) ) : ps.viewangles[YAW];
	move.cmd.forwardmove = 127;
	move.cmd.rightmove = 0;
	if ( OnLadder() ) {
		navLadderNear = NAV_LADDER_LEAVE;
		navLadderFacing = LADDER_FACING( ps.stats[STAT_LADDER] );
	} else if ( navLadderNear > 0 ) {
		navLadderNear--;
	}
	if ( navLadderNear > 0 ) {
		float facing = DEG2RAD( navLadderFacing );
		/* the face's inward direction, and PM_LadderMove's right along it */
		beyond = d[0] * (float)cos( facing ) + d[1] * (float)sin( facing );
		along = d[0] * (float)sin( facing ) - d[1] * (float)cos( facing );
		if ( !( d[2] > NAV_LADDER_DOWN || ( beyond > 0 && d[2] > -NAV_LADDER_DOWN ) ) ) {
			move.cmd.forwardmove = -127;
			if ( OnLadder() ) {
				if ( along > NAV_LATERAL ) move.cmd.rightmove = 127;
				else if ( along < -NAV_LATERAL ) move.cmd.rightmove = -127;
			} else {
				yaw += 180;
			}
		} else if ( OnLadder() ) {
			/* climbing: toward the target's side of the face, and holding
			 * against the sideways speed an arrival at a slant brought, so
			 * the player does not slide off the ladder's side */
			float va = ps.velocity[0] * (float)sin( facing ) - ps.velocity[1] * (float)cos( facing );
			if ( along > NAV_LATERAL && va < 2 * NAV_LATERAL ) move.cmd.rightmove = 127;
			else if ( along < -NAV_LATERAL && va > -2 * NAV_LATERAL ) move.cmd.rightmove = -127;
			else if ( va > NAV_LATERAL ) move.cmd.rightmove = -127;
			else if ( va < -NAV_LATERAL ) move.cmd.rightmove = 127;
		} else if ( !Grounded() ) {
			/* popped over the top: straight in over it, as a player climbs
			 * over, not slanting off its side toward a target beside it */
			yaw = navLadderFacing;
		}
	}
	move.cmd.angles[YAW] = ( ANGLE2SHORT( yaw ) - ps.delta_angles[YAW] ) & 65535;
	move.cmd.angles[PITCH] = ( 0 - ps.delta_angles[PITCH] ) & 65535;
	move.cmd.angles[ROLL] = 0;
	move.cmd.upmove = (signed char)upmove;
	move.cmd.buttons = buttons;
}

static void NavStep( void ) {
	move.cmd.serverTime = ps.commandTime + MC_MSEC;
	Pmove( &move );
	navPmoves++;
}

/* A world of one floor at z 0 and nothing else, traced the way cm_trace.c
 * traces a brush face (CM_TraceThroughBrush: SURFACE_CLIP_EPSILON off it) */
static void FlatTrace( trace_t *tr, const vec3_t start, const vec3_t mins, const vec3_t maxs,
		const vec3_t end, int pass, int mask ) {
	float lo = mins ? mins[2] : 0, d1 = start[2] + lo, d2 = end[2] + lo, f;
	(void)maxs; (void)pass; (void)mask;
	memset( tr, 0, sizeof( *tr ) );
	tr->fraction = 1.0f;
	tr->entityNum = ENTITYNUM_NONE;
	VectorCopy( end, tr->endpos );
	if ( d1 <= 0 ) {
		tr->startsolid = qtrue;
		if ( d2 <= 0 ) { tr->allsolid = qtrue; tr->fraction = 0; VectorCopy( start, tr->endpos ); }
		return;
	}
	if ( d2 >= SURFACE_CLIP_EPSILON || d2 >= d1 ) return;
	f = ( d1 - SURFACE_CLIP_EPSILON ) / ( d1 - d2 );
	if ( f < 0 ) f = 0;
	tr->fraction = f;
	VectorSet( tr->endpos, start[0] + f * ( end[0] - start[0] ), start[1] + f * ( end[1] - start[1] ),
		start[2] + f * ( end[2] - start[2] ) );
	VectorSet( tr->plane.normal, 0, 0, 1 );
	tr->plane.type = PLANE_Z;
	tr->contents = CONTENTS_SOLID;
	tr->entityNum = ENTITYNUM_WORLD;
}

static int FlatContents( const vec3_t point, int pass ) { (void)point; (void)pass; return 0; }

/* What arriving below full speed costs (a step up the stairs, a drop's hard
 * landing, a jump's landing slowdown, MW2's Jump_ApplySlowdown): the player as
 * the move left it, run on with forward held on open flat floor with the real
 * Pmove until at BG_PLAYER_SPEED with no slowdown left; the time lost against
 * running at BG_PLAYER_SPEED all along. An edge's time includes it, so the
 * times along a path add up to what running it costs. */
static float NavRecovery( void ) {
	float speed = (float)sqrt( ps.velocity[0] * ps.velocity[0] + ps.velocity[1] * ps.velocity[1] ), lost;
	int ms;
	vec3_t far;
	if ( speed >= BG_PLAYER_SPEED - 0.5f && ps.jumpLand <= 0 ) return 0;
	ps.jumpOriginZ += -MINS_Z + SURFACE_CLIP_EPSILON - ps.origin[2];
	VectorSet( ps.origin, 0, 0, -MINS_Z + SURFACE_CLIP_EPSILON );
	VectorSet( ps.velocity, speed, 0, 0 );
	ps.groundEntityNum = ENTITYNUM_WORLD;
	ps.stats[STAT_LADDER] = 0;
	move.trace = FlatTrace;
	move.pointcontents = FlatContents;
	navLadderNear = 0;
	VectorSet( far, 1e6f, 0, ps.origin[2] );
	for ( ms = 0; ms < 4000; ) {
		NavSteer( far, 0, 0 );
		NavStep();
		ms += MC_MSEC;
		speed = (float)sqrt( ps.velocity[0] * ps.velocity[0] + ps.velocity[1] * ps.velocity[1] );
		if ( ps.jumpLand <= 0 && speed >= BG_PLAYER_SPEED - 0.5f ) break;
	}
	move.trace = Trace;
	move.pointcontents = Contents;
	lost = ms - 1000.0f * ps.origin[0] / BG_PLAYER_SPEED;
	return lost > 0 ? lost : 0;
}

typedef struct {
	qboolean ok;
	float ms;
	int kind;
	qboolean flat;		/* on the ground all the way at one height: the way back is the same */
	float takeoff;		/* a jump: how far from b (horizontally) it was pressed */
	float faceMs;		/* ... and how long it had to the face in its way (navEdge_t) */
} navSim_t;

/* How long the box, at its speed along its way (dir when it stands), has to
 * run to the first thing in that way, raised a step less one (a ledge, not
 * a stair), in ms: -1 when nothing is within reachMs */
static float navApexMs;	/* a standing jump's highest point, ms after the press (NavJumpApex) */
static vec3_t navFaceAt;	/* where NavFaceMs met the face */

static float NavFaceMs( const vec3_t dir, float reachMs ) {
	vec3_t v, from, end;
	trace_t tr;
	float speed = (float)sqrt( ps.velocity[0] * ps.velocity[0] + ps.velocity[1] * ps.velocity[1] );
	if ( speed > 1 ) VectorSet( v, ps.velocity[0] / speed, ps.velocity[1] / speed, 0 );
	else return -1;
	VectorCopy( ps.origin, from );
	from[2] += STEPSIZE - 1;
	VectorMA( from, speed * reachMs * 0.001f, v, end );
	(void)dir;
	Trace( &tr, from, playerMins, playerMaxs, end, ENTITYNUM_NONE, MASK_PLAYERSOLID );
	if ( tr.startsolid || tr.allsolid || tr.fraction == 1.0f ) return -1;
	VectorCopy( tr.endpos, navFaceAt );
	return tr.fraction * reachMs;
}

/* Whether the face NavFaceMs met is the jump's: the box stopped there
 * within a cell of the jump's waypoint, sideways of the way */
static qboolean NavFaceNear( const vec3_t wp ) {
	vec3_t v;
	float speed = (float)sqrt( ps.velocity[0] * ps.velocity[0] + ps.velocity[1] * ps.velocity[1] ), side;
	if ( speed <= 1 ) return qfalse;
	VectorSet( v, ps.velocity[0] / speed, ps.velocity[1] / speed, 0 );
	side = (float)fabs( ( wp[0] - navFaceAt[0] ) * v[1] - ( wp[1] - navFaceAt[1] ) * v[0] );
	return side <= navGrid * 0.5f;
}

/* Whether the box leaves the floor on the next command, running as it runs
 * now (toward dir when it stands): no walkable floor within a step under where
 * the command takes it, and nothing in the way there. */
static qboolean NavFloorEnds( const vec3_t dir ) {
	vec3_t v, p, q;
	trace_t tr;
	float speed = (float)sqrt( ps.velocity[0] * ps.velocity[0] + ps.velocity[1] * ps.velocity[1] );
	if ( speed > 1 ) VectorSet( v, ps.velocity[0] / speed, ps.velocity[1] / speed, 0 );
	else VectorCopy( dir, v );
	if ( speed < BG_PLAYER_SPEED ) speed = BG_PLAYER_SPEED;
	VectorMA( ps.origin, speed * MC_MSEC * 0.001f, v, p );
	if ( !BoxClear( p, playerMins, playerMaxs, MASK_PLAYERSOLID ) ) return qfalse;
	VectorCopy( p, q );
	q[2] -= STEPSIZE;
	Trace( &tr, p, playerMins, playerMaxs, q, ENTITYNUM_NONE, MASK_PLAYERSOLID );
	return tr.fraction == 1.0f || tr.plane.normal[2] < MIN_WALK_NORMAL;
}

/* The real Pmove from a toward b, already running at BG_PLAYER_SPEED: whether
 * and when it stands at b. jump: NAV_JUMP_FIRST, one jump press on the first
 * command; NAV_JUMP_EDGE, on the last command on the floor (NavFloorEnds);
 * with NAV_FROM_REST, from a standing start. */
#define NAV_JUMP_FIRST 1
#define NAV_JUMP_EDGE  2
#define NAV_FROM_REST  4
static void NavSim( const vec3_t a, const vec3_t b, int how, navSim_t *r ) {
	vec3_t dir, d;
	float D, proj, prevProj, lat, best, dist, limit, zLow, zHigh, dz, crossMs = -1;
	int ms, lastBetter, airMs, jump = how & ( NAV_JUMP_FIRST | NAV_JUMP_EDGE );
	qboolean ladder = qfalse, pressed = qfalse, arrived = qfalse;

	memset( r, 0, sizeof( *r ) );
	r->faceMs = -1;
	navSims++;
	VectorSubtract( b, a, dir );
	dz = dir[2];
	dir[2] = 0;
	D = VectorNormalize( dir );
	Reset( a );
	navLadderNear = 0;
	ps.groundEntityNum = ENTITYNUM_WORLD;
	if ( D > NAV_NEAR && !( how & NAV_FROM_REST ) ) VectorScale( dir, BG_PLAYER_SPEED, ps.velocity );
	limit = 3000.0f * D / BG_PLAYER_SPEED + 500;
	if ( dz < 0 ) limit += 1000.0f * (float)sqrt( -2 * dz / DEFAULT_GRAVITY ) + 500;
	else limit += 3000.0f * dz / BG_LADDER_SPEED;
	prevProj = 0;
	best = VectorLength( dir ) > 0 ? (float)sqrt( D * D + dz * dz ) : (float)fabs( dz );
	lastBetter = 0;
	airMs = 0;
	zLow = zHigh = a[2];
	for ( ms = 0; ms < limit; ) {
		int up = 0;
		if ( jump && !pressed && Grounded() && !ps.jumpWait &&
			( jump == NAV_JUMP_FIRST || NavFloorEnds( dir ) ) ) {
			up = 127;
			pressed = qtrue;
			r->takeoff = jump == NAV_JUMP_EDGE ? -1 : Horizontal( ps.origin, b );
			r->faceMs = jump == NAV_JUMP_EDGE ? -1 : NavFaceMs( dir, 1000 );
		}
		NavSteer( b, 0, up );
		NavStep();
		ms += MC_MSEC;
		if ( OnLadder() ) ladder = qtrue;
		if ( !Grounded() && !OnLadder() ) airMs += MC_MSEC;
		if ( ps.origin[2] < zLow ) zLow = ps.origin[2];
		if ( ps.origin[2] > zHigh ) zHigh = ps.origin[2];
		VectorSubtract( ps.origin, a, d );
		proj = d[0] * dir[0] + d[1] * dir[1];
		lat = (float)fabs( d[0] * dir[1] - d[1] * dir[0] );
		VectorSubtract( ps.origin, b, d );
		dist = VectorLength( d );
		/* the target's line crossed in the air (a drop, a jump, a ladder's
		 * pop-over): the landing comes past it, and the next move counts that
		 * ground again from the target, so the move ends where the line was
		 * crossed (NavRecovery still charges the landing) */
		if ( crossMs < 0 && !Grounded() && !OnLadder() && D > NAV_NEAR && proj >= D && prevProj < D &&
			proj > prevProj && lat <= NAV_LATERAL ) {
			crossMs = (float)( ms - MC_MSEC ) + MC_MSEC * ( D - prevProj ) / ( proj - prevProj );
		}
		if ( ( Grounded() || OnLadder() ) && fabs( d[2] ) <= NAV_ZTOL ) {
			float h = (float)sqrt( d[0] * d[0] + d[1] * d[1] );
			if ( h <= NAV_NEAR || ( D > NAV_NEAR && proj >= D && lat <= NAV_LATERAL ) ) {
				arrived = qtrue;
				r->ms = (float)ms;
				/* within the command: where the line was crossed, on the ground all the way */
				if ( airMs == 0 && D > NAV_NEAR && proj > prevProj && prevProj < D ) {
					r->ms = (float)( ms - MC_MSEC ) + MC_MSEC * ( D - prevProj ) / ( proj - prevProj );
				} else if ( crossMs >= 0 ) {
					r->ms = crossMs;
				}
				break;
			}
		}
		prevProj = proj;
		if ( dist < best - NAV_STUCK_MOVE ) {
			best = dist;
			lastBetter = ms;
		} else if ( ms - lastBetter > NAV_STUCK_MS && ( Grounded() || OnLadder() ) ) {
			break;
		}
		/* fell, and landed below both ends */
		if ( airMs > 0 && Grounded() && ps.origin[2] < b[2] - 2 * STEPSIZE && ps.origin[2] < a[2] - STEPSIZE ) break;
	}
	if ( !arrived ) {
		navFailedSims++;
		navFailedPmoves += ms / MC_MSEC;
		return;
	}
	r->ok = qtrue;
	if ( ladder && fabs( dz ) > STEPSIZE ) r->kind = NAV_LADDER;	/* up or down one, not brushing past */
	else if ( jump && pressed ) r->kind = NAV_JUMP;
	else if ( airMs > 0 && a[2] - b[2] > STEPSIZE ) r->kind = NAV_DROP;
	else r->kind = NAV_WALK;
	r->flat = !ladder && !jump && airMs == 0 && zHigh - zLow < 0.5f && fabs( dz ) < 0.5f &&
		r->ms <= 1100.0f * D / BG_PLAYER_SPEED + MC_MSEC;
	r->ms += NavRecovery();
}

/* Walk, then (a ledge too high to step onto) jump; the edge if either gets there. */
static void NavTry( int from, int to ) {
	navSim_t r;
	float dz = navNodes[to].at[2] - navNodes[from].at[2];
	if ( from == to || NavFindEdge( from, to ) >= 0 ) return;
	NavSim( navNodes[from].at, navNodes[to].at, 0, &r );
	if ( !r.ok && dz > STEPSIZE / 2 && dz <= BG_JUMP_HEIGHT + STEPSIZE ) {
		navJumpTries++;
		NavSim( navNodes[from].at, navNodes[to].at, NAV_JUMP_FIRST, &r );
	}
	if ( !r.ok ) return;
	NavAddEdge( from, to, r.ms, r.kind, r.takeoff, r.faceMs );
	if ( r.flat ) NavAddEdge( to, from, r.ms, NAV_WALK, 0, -1 );
}

/* Which of eight ways (45 degrees each, 0 east, counterclockwise) an offset is */
static int NavOctant( float dx, float dy ) {
	int o = (int)floor( atan2( dy, dx ) / ( M_PI / 4 ) + 0.5 );
	return ( o + 8 ) & 7;
}

/* Across a gap: run off the edge (lower floor), else jump at the last command
 * on the floor. Only where the air between is open at the higher end's height
 * (a wall in between is no gap: the way round is the graph's), and only where
 * the same move makes it from a standing start at the spot too: a gap that
 * needs more run-up than the floor before it gives, or one way into it, is
 * left to the spots farther back, so every gap move works whichever way the
 * player came (the replays come every way). Timed running, as every move. */
static void NavTryGap( int from, int to ) {
	navSim_t r, rest;
	const float *a = navNodes[from].at, *b = navNodes[to].at;
	vec3_t p, q;
	trace_t tr;
	if ( NavFindEdge( from, to ) >= 0 ) return;
	VectorSet( p, a[0], a[1], ( a[2] > b[2] ? a[2] : b[2] ) + STEPSIZE );
	VectorSet( q, b[0], b[1], p[2] );
	Trace( &tr, p, playerMins, playerMaxs, q, ENTITYNUM_NONE, MASK_PLAYERSOLID );
	if ( tr.startsolid || tr.allsolid || tr.fraction < 1.0f ) return;
	navGapTries++;
	r.ok = qfalse;
	if ( b[2] < a[2] - STEPSIZE ) {
		NavSim( a, b, 0, &r );
		if ( r.ok ) NavSim( a, b, NAV_FROM_REST, &rest );
		if ( r.ok && !rest.ok ) r.ok = qfalse;
	}
	if ( !r.ok ) {
		NavSim( a, b, NAV_JUMP_EDGE, &r );
		if ( r.ok ) NavSim( a, b, NAV_JUMP_EDGE | NAV_FROM_REST, &rest );
		if ( r.ok && !rest.ok ) r.ok = qfalse;
	}
	if ( r.ok ) NavAddEdge( from, to, r.ms, r.kind, r.takeoff, r.faceMs );
}

/* Gap moves out of a grid node: the ways (NavOctant) its moves to the cells
 * around it leave open at its own height or higher (a drop, a pit, a wall),
 * toward the floor NAV_GAP_REACH off them. Run once its other moves are made. */
static void NavExpandGaps( int a ) {
	const navNode_t *na = &navNodes[a];
	int covered = 0, e, r, dx, dy, b, cx, cy;
	if ( na->special || na->cell < 0 ) return;
	cx = na->cell % cellW;
	cy = na->cell / cellW;
	for ( e = na->firstEdge; e >= 0; e = navEdges[e].next ) {
		const navNode_t *nb = &navNodes[navEdges[e].to];
		int ex, ey;
		if ( nb->special || nb->cell < 0 || nb->at[2] < na->at[2] - STEPSIZE ) continue;
		ex = nb->cell % cellW - cx;
		ey = nb->cell / cellW - cy;
		if ( ( ex || ey ) && abs( ex ) <= 1 && abs( ey ) <= 1 ) covered |= 1 << NavOctant( (float)ex, (float)ey );
	}
	if ( covered == 0xff ) return;
	r = (int)ceil( NAV_GAP_REACH / navGrid );
	for ( dy = -r; dy <= r; dy++ ) {
		for ( dx = -r; dx <= r; dx++ ) {
			int cell;
			if ( ( abs( dx ) <= 1 && abs( dy ) <= 1 ) || cx + dx < 0 || cy + dy < 0 || cx + dx >= cellW ||
				cy + dy >= cellH || ( covered & ( 1 << NavOctant( (float)dx, (float)dy ) ) ) ) continue;
			cell = ( cy + dy ) * cellW + cx + dx;
			for ( b = cellFirst[cell]; b < cellFirst[cell] + cellCount[cell]; b++ ) {
				float dz = navNodes[b].at[2] - na->at[2];
				if ( dz > BG_JUMP_HEIGHT || dz < -NAV_GAP_BELOW ) continue;
				if ( Horizontal( na->at, navNodes[b].at ) > NAV_GAP_REACH ) continue;
				NavTryGap( a, b );
			}
		}
	}
}

/* Whether b is worth trying from a: walking (up as far as a slope or stairs
 * rise, or a jump), and of the floors more than two steps below only the
 * highest one, where a drop lands. */
static qboolean NavCandidate( int a, int b, int cell ) {
	float h, dz, rise;
	int k, highest = -1;
	vec3_t d;
	VectorSubtract( navNodes[b].at, navNodes[a].at, d );
	dz = d[2];
	h = (float)sqrt( d[0] * d[0] + d[1] * d[1] );
	rise = h * 1.15f + STEPSIZE;
	if ( dz > rise ) return qfalse;
	if ( dz >= -2 * STEPSIZE ) return qtrue;
	for ( k = cellFirst[cell]; k < cellFirst[cell] + cellCount[cell]; k++ ) {
		if ( k == a ) continue;
		if ( navNodes[k].at[2] < navNodes[a].at[2] - 2 * STEPSIZE &&
			( highest < 0 || navNodes[k].at[2] > navNodes[highest].at[2] ) ) highest = k;
	}
	return highest == b;
}

/* --- ladders ------------------------------------------------------------------ */

typedef struct { int node; float score; } navPick_t;
typedef struct { int from, to; } navPair_t;
static navPair_t *navLadderPairs;
static int navNumLadderPairs;

static void NavPick( navPick_t *picks, int node, float score ) {
	int i, j;
	for ( i = 0; i < NAV_LADDER_PICK; i++ ) {
		if ( picks[i].node < 0 || score < picks[i].score ) {
			for ( j = NAV_LADDER_PICK - 1; j > i; j-- ) picks[j] = picks[j - 1];
			picks[i].node = node;
			picks[i].score = score;
			return;
		}
	}
}

/* Every ladder face PM_LadderTrace attaches to (surfaceparm ladder, within
 * 0.1 of vertical): the nearest floor in front of its foot and behind its
 * top, paired both ways (tried when a player can get to either end). */
static void NavLadders( void ) {
	int bi, si, k, i, j;
	free( navLadderPairs );
	navLadderPairs = NULL;
	navNumLadderPairs = 0;
	for ( bi = 0; bi < cm.numBrushes; bi++ ) {
		cbrush_t *br = &cm.brushes[bi];
		for ( si = 0; si < br->numsides; si++ ) {
			cbrushside_t *side = &br->sides[si];
			vec3_t n, u, corner;
			float dist, uMin = 1e9f, uMax = -1e9f, uMid, zMin = br->bounds[0][2], zMax = br->bounds[1][2];
			navPick_t foot[NAV_LADDER_PICK], top[NAV_LADDER_PICK];
			if ( !( side->surfaceFlags & SURF_LADDER ) || !side->plane ) continue;
			if ( fabs( side->plane->normal[2] ) >= 0.1f ) continue;
			VectorSet( n, side->plane->normal[0], side->plane->normal[1], 0 );
			if ( VectorNormalize( n ) < 0.5f ) continue;
			dist = side->plane->dist;
			VectorSet( u, -n[1], n[0], 0 );
			for ( k = 0; k < 4; k++ ) {
				float p;
				VectorSet( corner, br->bounds[k & 1][0], br->bounds[k >> 1][1], 0 );
				p = DotProduct( corner, u );
				if ( p < uMin ) uMin = p;
				if ( p > uMax ) uMax = p;
			}
			uMid = ( uMin + uMax ) * 0.5f;
			navLadderFaces++;
			for ( k = 0; k < NAV_LADDER_PICK; k++ ) foot[k].node = top[k].node = -1;
			for ( k = 0; k < navGridNodes; k++ ) {
				const float *at = navNodes[k].at;
				float s = DotProduct( at, side->plane->normal ) - dist;
				float lu = DotProduct( at, u ), feet = at[2] + MINS_Z;
				if ( lu < uMin - navGrid * 0.5f || lu > uMax + navGrid * 0.5f ) continue;
				/* in front of the face, the box overlapping its height, below its top */
				if ( s >= PLAYER_WIDTH - 1 && s <= PLAYER_WIDTH + 2 * navGrid &&
					at[2] + DEFAULT_HEIGHT > zMin && feet < zMax - 2 * STEPSIZE ) {
					NavPick( foot, k, feet - zMin + s + (float)fabs( lu - uMid ) );
				}
				/* behind the face's top (over the brush), standing near its height;
				 * the whole box over it first: a spot overhanging the face is the
				 * edge a climber pops over, not where one stands after it */
				if ( s <= PLAYER_WIDTH && s >= -( 2 * navGrid + PLAYER_WIDTH ) &&
					feet >= zMax - 2 * STEPSIZE && feet <= zMax + STEPSIZE ) {
					NavPick( top, k, (float)fabs( s + PLAYER_WIDTH ) + ( s > -PLAYER_WIDTH ? 2.0f * navGrid : 0 ) +
						(float)fabs( lu - uMid ) + (float)fabs( feet - zMax ) );
				}
			}
			for ( i = 0; i < NAV_LADDER_PICK; i++ ) {
				for ( j = 0; j < NAV_LADDER_PICK; j++ ) {
					if ( foot[i].node < 0 || top[j].node < 0 ) continue;
					navLadderPairs = realloc( navLadderPairs, ( navNumLadderPairs + 2 ) * sizeof( *navLadderPairs ) );
					navLadderPairs[navNumLadderPairs].from = foot[i].node;
					navLadderPairs[navNumLadderPairs++].to = top[j].node;
					navLadderPairs[navNumLadderPairs].from = top[j].node;
					navLadderPairs[navNumLadderPairs++].to = foot[i].node;
				}
			}
		}
	}
}

/* --- special nodes: starts, plant spots, markers --------------------------- */

/* A special node at a standing spot: tied to the grid nodes of its cell and
 * the cells around it, both ways, when a player can get to it or them. */
static int NavAddSpecial( const vec3_t at, int ent ) {
	int s = NavNewNode( at, NavCellOf( at ), ent );
	navNodes[s].special = qtrue;
	return s;
}

static qboolean NavNearCells( int a, int b ) {
	int ca = navNodes[a].cell, cb = navNodes[b].cell;
	if ( ca < 0 || cb < 0 ) return qfalse;
	return abs( ca % cellW - cb % cellW ) <= 1 && abs( ca / cellW - cb / cellW ) <= 1;
}

/* Every move out of a node: to the floor of the cells around it (NavCandidate),
 * to and from the special nodes there, and up or down its ladders. */
static void NavExpand( int a ) {
	int dx, dy, b, cx, cy, cell, k;
	const navNode_t *na = &navNodes[a];
	if ( na->cell >= 0 ) {
		cx = na->cell % cellW;
		cy = na->cell / cellW;
		for ( dy = -1; dy <= 1; dy++ ) {
			for ( dx = -1; dx <= 1; dx++ ) {
				if ( cx + dx < 0 || cy + dy < 0 || cx + dx >= cellW || cy + dy >= cellH ) continue;
				cell = ( cy + dy ) * cellW + cx + dx;
				for ( b = cellFirst[cell]; b < cellFirst[cell] + cellCount[cell]; b++ ) {
					if ( b == a ) continue;
					if ( na->special ) {
						if ( fabs( navNodes[b].at[2] - na->at[2] ) <= navGrid * 2 + STEPSIZE ) NavTry( a, b );
					} else if ( NavCandidate( a, b, cell ) ) {
						NavTry( a, b );
					}
				}
			}
		}
	}
	if ( !na->special ) {
		for ( k = navGridNodes; k < navNumNodes; k++ ) {
			if ( NavNearCells( a, k ) && fabs( navNodes[k].at[2] - na->at[2] ) <= navGrid * 2 + STEPSIZE ) NavTry( a, k );
		}
	}
	for ( k = 0; k < navNumLadderPairs; k++ ) {
		if ( navLadderPairs[k].from == a ) NavTry( a, navLadderPairs[k].to );
	}
	NavExpandGaps( a );
}

/* The moves, out from the starts: a node's moves are tried once a player can
 * get to it, so floor nobody reaches (the tops of walls, sealed rooms) costs
 * nothing and has no moves out. */
static void NavExpandAll( void ) {
	char *queued = calloc( navNumNodes + 1, 1 );
	int *queue = malloc( ( navNumNodes + 1 ) * sizeof( int ) ), head = 0, tail = 0, i, e;
	clock_t t0 = clock();
	for ( i = 0; i < navNumStarts; i++ ) {
		int n = navStarts[i].node;
		if ( n >= 0 && !queued[n] ) { queued[n] = 1; queue[tail++] = n; }
	}
	while ( head < tail ) {
		int a = queue[head++];
		NavExpand( a );
		for ( e = navNodes[a].firstEdge; e >= 0; e = navEdges[e].next ) {
			int m = navEdges[e].to;
			if ( !queued[m] ) { queued[m] = 1; queue[tail++] = m; }
		}
	}
	navExpanded = tail;
	free( queued );
	free( queue );
	navBuildSeconds += (double)( clock() - t0 ) / CLOCKS_PER_SEC;
}

/* Where a player stands after spawning at a spot (PutDown, then the real
 * Pmove settling), or qfalse when the spot is broken (CheckSpawn says why). */
static qboolean NavStandPoint( const mcEnt_t *e, vec3_t out ) {
	vec3_t start;
	if ( PutDown( e->origin, start ) ) return qfalse;
	Reset( start );
	if ( !Settle() ) return qfalse;
	VectorCopy( ps.origin, out );
	return qtrue;
}

/* A timing marker's spot: a standing player on the floor under it, at most
 * 128 below the origin, or qfalse. The floor is found as a ladder marker's
 * is (CheckLadders): a point dropped from the origin, so a marker resting on
 * the floor (Radiant's info_null box is 8 tall) counts; then a box dropped
 * from the origin, for a marker over a floor the point misses. */
#define NAV_MARKER_FLOOR 128
static qboolean NavMarkerPoint( const mcEnt_t *e, vec3_t out ) {
	vec3_t start, end;
	trace_t tr;
	VectorCopy( e->origin, start );
	start[2] += 1;
	VectorCopy( start, end );
	end[2] -= NAV_MARKER_FLOOR;
	Trace( &tr, start, NULL, NULL, end, ENTITYNUM_NONE, MASK_PLAYERSOLID );
	if ( !tr.startsolid && tr.fraction < 1.0f && tr.plane.normal[2] >= MIN_WALK_NORMAL ) {
		VectorCopy( tr.endpos, out );
		out[2] += -MINS_Z + 0.25f;
		if ( BoxClear( out, playerMins, playerMaxs, MASK_PLAYERSOLID ) ) {
			VectorCopy( out, end );
			end[2] -= 1;
			Trace( &tr, out, playerMins, playerMaxs, end, ENTITYNUM_NONE, MASK_PLAYERSOLID );
			VectorCopy( tr.endpos, out );
			return qtrue;
		}
	}
	Trace( &tr, start, playerMins, playerMaxs, end, ENTITYNUM_NONE, MASK_PLAYERSOLID );
	if ( tr.startsolid || tr.allsolid || tr.fraction == 1.0f || tr.plane.normal[2] < MIN_WALK_NORMAL ) {
		return qfalse;
	}
	VectorCopy( tr.endpos, out );
	return qtrue;
}

static qboolean IsTimingMarker( const mcEnt_t *e ) {
	return !Q_stricmpn( e->targetname, "timing_", 7 ) && e->targetname[7];
}

/* --- the finished graph --------------------------------------------------------- */

static void NavFinish( void ) {
	int i, *fill;
	outStart = calloc( navNumNodes + 1, sizeof( int ) );
	inStart = calloc( navNumNodes + 1, sizeof( int ) );
	outList = malloc( ( navNumEdges + 1 ) * sizeof( int ) );
	inList = malloc( ( navNumEdges + 1 ) * sizeof( int ) );
	for ( i = 0; i < navNumEdges; i++ ) {
		outStart[navEdges[i].from + 1]++;
		inStart[navEdges[i].to + 1]++;
	}
	for ( i = 0; i < navNumNodes; i++ ) {
		outStart[i + 1] += outStart[i];
		inStart[i + 1] += inStart[i];
	}
	fill = calloc( navNumNodes + 1, sizeof( int ) );
	for ( i = 0; i < navNumEdges; i++ ) outList[outStart[navEdges[i].from] + fill[navEdges[i].from]++] = i;
	memset( fill, 0, ( navNumNodes + 1 ) * sizeof( int ) );
	for ( i = 0; i < navNumEdges; i++ ) inList[inStart[navEdges[i].to] + fill[navEdges[i].to]++] = i;
	free( fill );
}

static void NavFree( void ) {
	free( navNodes ); navNodes = NULL; navNumNodes = navMaxNodes = navGridNodes = 0;
	free( navEdges ); navEdges = NULL; navNumEdges = navMaxEdges = 0;
	free( colFirst ); free( colCount ); free( colFloors );
	colFirst = colCount = NULL; colFloors = NULL; numColFloors = maxColFloors = 0;
	free( cellFirst ); free( cellCount ); cellFirst = cellCount = NULL;
	free( outStart ); free( outList ); free( inStart ); free( inList );
	outStart = outList = inStart = inList = NULL;
}

/* When a standing jump at MC_MSEC commands is highest, after its press, on
 * the flat world (FlatTrace) */
static void NavJumpApex( void ) {
	float top;
	int ms;
	Reset( vec3_origin );
	VectorSet( ps.origin, 0, 0, -MINS_Z + SURFACE_CLIP_EPSILON );
	ps.groundEntityNum = ENTITYNUM_WORLD;
	move.trace = FlatTrace;
	move.pointcontents = FlatContents;
	top = ps.origin[2];
	navApexMs = 0;
	for ( ms = 0; ms < 2000; ms += MC_MSEC ) {
		move.cmd.upmove = ms ? 0 : 127;
		NavStep();
		if ( ps.origin[2] > top ) { top = ps.origin[2]; navApexMs = (float)( ms + MC_MSEC ); }
		if ( ms && ps.groundEntityNum != ENTITYNUM_NONE ) break;
	}
	move.trace = Trace;
	move.pointcontents = Contents;
}

/* The floor and its ladders (the solid movers are set); the moves come with
 * NavExpandAll, once the starts are known (NavEntities). */
static void NavBuild( void ) {
	clock_t t0 = clock();
	navDebug = getenv( "MAPCHECK_NAV_DEBUG" ) != NULL;
	NavJumpApex();
	navSims = navPmoves = navLadderFaces = navJumpTries = navGapTries = navFailedSims = navFailedPmoves = navExpanded = 0;
	NavScanColumns();
	NavMakeNodes();
	NavLadders();
	navBuildSeconds = (double)( clock() - t0 ) / CLOCKS_PER_SEC;
}

/* --- shortest times ------------------------------------------------------------- */

typedef struct { float d; int n; } navHeap_t;

static void HeapPush( navHeap_t *h, int *size, float d, int n ) {
	int i = ( *size )++;
	while ( i > 0 ) {
		int p = ( i - 1 ) / 2;
		if ( h[p].d < d || ( h[p].d == d && h[p].n < n ) ) break;
		h[i] = h[p];
		i = p;
	}
	h[i].d = d;
	h[i].n = n;
}

static navHeap_t HeapPop( navHeap_t *h, int *size ) {
	navHeap_t top = h[0], last = h[--( *size )];
	int i = 0;
	for ( ;; ) {
		int c = 2 * i + 1;
		if ( c >= *size ) break;
		if ( c + 1 < *size && ( h[c + 1].d < h[c].d || ( h[c + 1].d == h[c].d && h[c + 1].n < h[c].n ) ) ) c++;
		if ( last.d < h[c].d || ( last.d == h[c].d && last.n < h[c].n ) ) break;
		h[i] = h[c];
		i = c;
	}
	h[i] = last;
	return top;
}

/* Times from the sources (forward), or to them (reverse: over the edges
 * backwards). via[n]: the edge that leads to n from the sources (forward) or
 * from n toward them (reverse); -1 at a source or where unreached. */
static void NavDijkstra( const int *src, int numSrc, qboolean reverse, float *dist, int *via ) {
	navHeap_t *heap = malloc( ( navNumEdges + numSrc + 1 ) * sizeof( *heap ) );
	int size = 0, i, k;
	for ( i = 0; i < navNumNodes; i++ ) { dist[i] = NAV_INF; via[i] = -1; }
	for ( i = 0; i < numSrc; i++ ) {
		if ( src[i] < 0 || dist[src[i]] == 0 ) continue;
		dist[src[i]] = 0;
		HeapPush( heap, &size, 0, src[i] );
	}
	while ( size ) {
		navHeap_t top = HeapPop( heap, &size );
		const int *list = reverse ? inList : outList;
		int start = reverse ? inStart[top.n] : outStart[top.n];
		int end = reverse ? inStart[top.n + 1] : outStart[top.n + 1];
		if ( top.d > dist[top.n] ) continue;
		for ( k = start; k < end; k++ ) {
			const navEdge_t *e = &navEdges[list[k]];
			int m = reverse ? e->from : e->to;
			float d = top.d + e->ms;
			if ( d < dist[m] ) {
				dist[m] = d;
				via[m] = list[k];
				HeapPush( heap, &size, d, m );
			}
		}
	}
	free( heap );
}

/* --- strongly connected parts (Kosaraju, iterative) ------------------------- */

static int *navComp;	/* the part of each node */
static int navNumComps;

static void NavComponents( void ) {
	int *order = malloc( navNumNodes * sizeof( int ) ), numOrder = 0;
	int *stack = malloc( ( navNumNodes + 1 ) * sizeof( int ) ), *pos = malloc( navNumNodes * sizeof( int ) );
	char *seen = calloc( navNumNodes, 1 );
	int i, top;
	free( navComp );
	navComp = malloc( navNumNodes * sizeof( int ) );
	for ( i = 0; i < navNumNodes; i++ ) {
		if ( seen[i] ) continue;
		top = 0;
		stack[top++] = i;
		seen[i] = 1;
		pos[i] = outStart[i];
		while ( top ) {
			int n = stack[top - 1];
			if ( pos[n] < outStart[n + 1] ) {
				int m = navEdges[outList[pos[n]++]].to;
				if ( !seen[m] ) { seen[m] = 1; pos[m] = outStart[m]; stack[top++] = m; }
			} else {
				order[numOrder++] = n;
				top--;
			}
		}
	}
	for ( i = 0; i < navNumNodes; i++ ) navComp[i] = -1;
	navNumComps = 0;
	for ( i = numOrder - 1; i >= 0; i-- ) {
		int root = order[i];
		if ( navComp[root] >= 0 ) continue;
		top = 0;
		stack[top++] = root;
		navComp[root] = navNumComps;
		while ( top ) {
			int n = stack[--top], k;
			for ( k = inStart[n]; k < inStart[n + 1]; k++ ) {
				int m = navEdges[inList[k]].from;
				if ( navComp[m] < 0 ) { navComp[m] = navNumComps; stack[top++] = m; }
			}
		}
		navNumComps++;
	}
	free( order ); free( stack ); free( pos ); free( seen );
}

/* --- the entities the graph is asked about --------------------------------- */


static float SiteRadius( const mcEnt_t *e ) {
	return Com_Clamp( MC_SITE_RADIUS_MIN, MC_SITE_RADIUS_MAX, (float)atof( SpawnString( e, "radius", "72" ) ) );
}

/* SND_Near's test for the plant (g_snd.c:370-378): the origin within radius,
 * the standing eye's clear line to the site */
static qboolean NavInZone( const navSite_t *s, const vec3_t at ) {
	vec3_t d, eye;
	const mcEnt_t *e = &ents[s->ent];
	VectorSubtract( at, e->origin, d );
	if ( VectorLength( d ) > s->radius ) return qfalse;
	VectorCopy( at, eye );
	eye[2] += DEFAULT_VIEWHEIGHT;
	return Sees( eye, e->origin );
}

/* Special nodes for every start a gametype of the group spawns on, the S&D
 * sites' plant spots (FindReach's nearest confirmed spot) and the timing
 * markers. */
static void NavEntities( int group ) {
	int i, gi, sdMask = 0;
	vec3_t at;
	free( navStarts ); navStarts = NULL; navNumStarts = 0;
	free( navMarkers ); navMarkers = NULL; navNumMarkers = 0;
	for ( i = 0; i < SND_MAX_SITES; i++ ) { navSites[i].ent = -1; navSites[i].node = -1; }
	for ( gi = 0; gi < MC_NUM_GT; gi++ ) {
		if ( ( group & ( 1 << gi ) ) && mcGametypes[gi].gametype == GT_SND ) sdMask |= 1 << gi;
	}
	navStarts = calloc( numEnts + 1, sizeof( *navStarts ) );
	navMarkers = calloc( numEnts + 1, sizeof( *navMarkers ) );
	for ( i = 1; i < numEnts; i++ ) {
		mcEnt_t *e = &ents[i];
		int pool = Pool( e ), used = 0;
		for ( gi = 0; gi < MC_NUM_GT; gi++ ) {
			if ( ( group & ( 1 << gi ) ) && ( e->present & ( 1 << gi ) ) && PoolUsed( gi, pool ) ) used = 1;
		}
		if ( used ) {
			navStarts[navNumStarts].ent = i;
			navStarts[navNumStarts].pool = pool;
			navStarts[navNumStarts].node = NavStandPoint( e, at ) ? NavAddSpecial( at, i ) : -1;
			navNumStarts++;
		}
		if ( ( e->present & sdMask ) && Is( e, "peace_bombsite" ) ) {
			int index = atoi( SpawnString( e, "site", "0" ) );
			mcReach_t plant;
			if ( index < 0 || index >= SND_MAX_SITES || navSites[index].ent >= 0 ) continue;	/* freed: CheckSites */
			navSites[index].ent = i;
			navSites[index].index = index;
			navSites[index].radius = SiteRadius( e );
			if ( Contents( e->origin, ENTITYNUM_NONE ) & MASK_SOLID ) continue;
			FindReach( e->origin, navSites[index].radius, &plant );
			if ( plant.found ) navSites[index].node = NavAddSpecial( plant.spot, i );
		}
		if ( IsTimingMarker( e ) ) {
			int k;
			for ( k = 0; k < navNumMarkers; k++ ) {
				if ( !Q_stricmp( ents[navMarkers[k].ent].targetname, e->targetname ) ) {
					Report( MC_WARN, e, 0, "timing marker \"%s\": entity %i has the same targetname, so the "
						"timings list two places under one name - give each marker its own timing_<label>",
						e->targetname, ents[navMarkers[k].ent].label );
					break;
				}
			}
			navMarkers[navNumMarkers].ent = i;
			if ( NavMarkerPoint( e, at ) ) {
				navMarkers[navNumMarkers].node = NavAddSpecial( at, i );
			} else {
				navMarkers[navNumMarkers].node = -1;
				Report( MC_WARN, e, 0, "timing marker \"%s\": no floor a standing player fits on within %i units "
					"below its origin, so its timings are not measured - put it on or just above the floor, in "
					"the open (%i units clear on every side)", e->targetname, NAV_MARKER_FLOOR, PLAYER_WIDTH );
			}
			navNumMarkers++;
		}
	}
}

/* Every node in a site's plant zone (the plant spot among them) */
static int NavZone( const navSite_t *s, int *out ) {
	int n, count = 0;
	for ( n = 0; n < navNumNodes; n++ ) {
		if ( n == s->node || NavInZone( s, navNodes[n].at ) ) out[count++] = n;
	}
	return count;
}

static const char *TeamWord( int pool ) {
	return pool == POOL_RED ? "attackers" : pool == POOL_BLUE ? "defenders" : "players";
}

static const char *Seconds( float ms ) {
	static char buf[4][32];
	static int n;
	char *b = buf[n++ & 3];
	Com_sprintf( b, 32, "%.1f s", ms / 1000.0f );
	return b;
}

/* --- the checks --------------------------------------------------------------- */

/* The main part of the map: the largest strongly connected part (most grid
 * spots) that a player can get to from a start; the largest of all when
 * nothing starts anywhere. One-way spawn platforms and unreachable roofs are
 * never it. */
static int NavMainComp( void ) {
	int *size = calloc( navNumComps + 1, sizeof( int ) ), *queue = malloc( navNumNodes * sizeof( int ) );
	char *reached = calloc( navNumNodes, 1 );
	int i, k, head = 0, tail = 0, best = -1;
	for ( i = 0; i < navNumStarts; i++ ) {
		int n = navStarts[i].node;
		if ( n >= 0 && !reached[n] ) { reached[n] = 1; queue[tail++] = n; }
	}
	while ( head < tail ) {
		int n = queue[head++];
		for ( k = outStart[n]; k < outStart[n + 1]; k++ ) {
			int m = navEdges[outList[k]].to;
			if ( !reached[m] ) { reached[m] = 1; queue[tail++] = m; }
		}
	}
	for ( i = 0; i < navGridNodes; i++ ) if ( reached[i] || !tail ) size[navComp[i]]++;
	for ( i = 0; i < navNumComps; i++ ) if ( size[i] && ( best < 0 || size[i] > size[best] ) ) best = i;
	free( size ); free( queue ); free( reached );
	return best;
}

/* Floor that can be reached from the main part (NavMainComp) but has no way
 * back into it. */
static void NavCheckTraps( int group ) {
	int mainComp = NavMainComp(), i, k, *queue, head = 0, tail = 0, *parent, *count;
	char *reached;
	if ( mainComp < 0 ) return;
	reached = calloc( navNumNodes, 1 );
	queue = malloc( navNumNodes * sizeof( int ) );
	for ( i = 0; i < navNumNodes; i++ ) if ( navComp[i] == mainComp ) { reached[i] = 1; queue[tail++] = i; }
	while ( head < tail ) {
		int n = queue[head++];
		for ( k = outStart[n]; k < outStart[n + 1]; k++ ) {
			int m = navEdges[outList[k]].to;
			if ( !reached[m] ) { reached[m] = 1; queue[tail++] = m; }
		}
	}
	parent = malloc( navNumNodes * sizeof( int ) );
	count = calloc( navNumNodes, sizeof( int ) );
	for ( i = 0; i < navNumNodes; i++ ) parent[i] = i;
	for ( i = 0; i < navNumEdges; i++ ) {
		int a = navEdges[i].from, b = navEdges[i].to;
		if ( reached[a] && reached[b] && navComp[a] != mainComp && navComp[b] != mainComp ) {
			parent[UfFind( parent, a )] = UfFind( parent, b );
		}
	}
	for ( i = 0; i < navGridNodes; i++ ) if ( reached[i] && navComp[i] != mainComp ) count[UfFind( parent, i )]++;
	numChecks++;
	for ( i = 0; i < navGridNodes; i++ ) {
		vec3_t lo, hi, mid;
		int r = UfFind( parent, i ), n = 0, j;
		if ( !reached[i] || navComp[i] == mainComp || count[r] < NAV_TRAP_MIN || r < 0 ) continue;
		VectorCopy( navNodes[i].at, lo );
		VectorCopy( navNodes[i].at, hi );
		VectorClear( mid );
		for ( j = 0; j < navGridNodes; j++ ) {
			if ( !reached[j] || navComp[j] == mainComp || UfFind( parent, j ) != r ) continue;
			for ( k = 0; k < 3; k++ ) {
				if ( navNodes[j].at[k] < lo[k] ) lo[k] = navNodes[j].at[k];
				if ( navNodes[j].at[k] > hi[k] ) hi[k] = navNodes[j].at[k];
			}
			VectorAdd( mid, navNodes[j].at, mid );
			n++;
		}
		VectorScale( mid, 1.0f / n, mid );
		mid[2] = lo[2] + MINS_Z;
		lo[2] += MINS_Z;
		hi[2] += MINS_Z;
		Report( MC_WARN, NULL, group, "the floor around (%.0f %.0f %.0f) (%i spots of the %i-unit grid, x %.0f to "
			"%.0f, y %.0f to %.0f, floor z %.0f to %.0f) can be reached from where the players start but has no "
			"way back: a drop with no stairs, ladder or ledge low enough (a step of %i units, a jump of %.0f) to "
			"return by - give it a way back, or keep players out with common/clip", mid[0], mid[1], mid[2], n,
			navGrid, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], STEPSIZE, BG_JUMP_HEIGHT );
		count[r] = 0;	/* reported */
	}
	free( reached ); free( queue ); free( parent ); free( count );
}

/* S&D: each site from each side's starts */
static void NavCheckSites( int gi ) {
	int bit = 1 << gi, si, i, team, pools[2] = { POOL_RED, POOL_BLUE };
	float *dist = malloc( navNumNodes * sizeof( float ) );
	int *via = malloc( navNumNodes * sizeof( int ) ), *zone = malloc( navNumNodes * sizeof( int ) );
	for ( si = 0; si < SND_MAX_SITES; si++ ) {
		navSite_t *s = &navSites[si];
		const mcEnt_t *site;
		int numZone, reached[2], total[2];
		float bestT[2];
		if ( s->ent < 0 || !( ents[s->ent].present & bit ) ) continue;
		site = &ents[s->ent];
		numZone = NavZone( s, zone );
		if ( !numZone ) continue;	/* cannot be planted: CheckSites says so */
		NavDijkstra( zone, numZone, qtrue, dist, via );
		for ( team = 0; team < 2; team++ ) {
			reached[team] = total[team] = 0;
			bestT[team] = NAV_INF;
			for ( i = 0; i < navNumStarts; i++ ) {
				if ( navStarts[i].pool != pools[team] || !( ents[navStarts[i].ent].present & bit ) ||
					navStarts[i].node < 0 ) continue;
				total[team]++;
				if ( dist[navStarts[i].node] < NAV_INF ) {
					reached[team]++;
					if ( dist[navStarts[i].node] < bestT[team] ) bestT[team] = dist[navStarts[i].node];
				}
			}
			if ( !total[team] ) continue;
			numChecks++;
			if ( !reached[team] ) {
				Report( MC_ERROR, site, bit, "site %c cannot be reached from any of the %s' %i starts (%s): "
					"no way the real Pmove walks, steps, drops, jumps (at run speed, gaps too) or climbs standing up "
					"leads into its plant "
					"zone (within radius %s of the origin, in sight of it; a way that needs crouching does not "
					"count) - connect it to the %s' side of the map",
					'A' + si, TeamWord( pools[team] ), total[team], pools[team] == POOL_RED ? "team_CTF_redplayer" :
					"team_CTF_blueplayer", Num( s->radius ), TeamWord( pools[team] ) );
				continue;
			}
			for ( i = 0; i < navNumStarts; i++ ) {
				if ( navStarts[i].pool != pools[team] || !( ents[navStarts[i].ent].present & bit ) ||
					navStarts[i].node < 0 ) continue;
				numChecks++;
				if ( dist[navStarts[i].node] >= NAV_INF ) {
					Report( MC_ERROR, &ents[navStarts[i].ent], bit, "a player spawned here cannot reach site %c "
						"(entity %i), which %i other %s' starts reach: the start is cut off (walking, stepping, "
						"dropping, jumping at run speed and climbing standing up) - move it, or connect its floor to the rest of "
						"the map", 'A' + si, site->label, reached[team],
						TeamWord( pools[team] ) );
				}
			}
		}
		if ( total[0] && total[1] && reached[0] && reached[1] ) {
			Report( MC_OK, site, bit, "site %c is reached by the attackers in %s and the defenders in %s from "
				"their nearest starts (running, along the movement graph; peacemap timings has the routes)",
				'A' + si, Seconds( bestT[0] ), Seconds( bestT[1] ) );
		}
	}
	free( dist ); free( via ); free( zone );
}

/* FFA and TDM: every deathmatch spot reaches every other one */
static void NavCheckSpawns( int gi ) {
	int bit = 1 << gi, i, j, n = 0, best = -1, bestCount = 0, *count;
	float worst = 0, *dist;
	int *via, worstFrom = -1, worstTo = -1;
	for ( i = 0; i < navNumStarts; i++ ) {
		if ( navStarts[i].pool == POOL_DM && ( ents[navStarts[i].ent].present & bit ) && navStarts[i].node >= 0 ) n++;
	}
	if ( n < 2 ) return;
	count = calloc( navNumComps + 1, sizeof( int ) );
	for ( i = 0; i < navNumStarts; i++ ) {
		int c;
		if ( navStarts[i].pool != POOL_DM || !( ents[navStarts[i].ent].present & bit ) || navStarts[i].node < 0 ) continue;
		c = navComp[navStarts[i].node];
		if ( ++count[c] > bestCount ) { bestCount = count[c]; best = c; }
	}
	for ( i = 0; i < navNumStarts; i++ ) {
		int reaches = 0, reachedBy = 0, node = navStarts[i].node;
		if ( navStarts[i].pool != POOL_DM || !( ents[navStarts[i].ent].present & bit ) || node < 0 ) continue;
		numChecks++;
		if ( navComp[node] == best ) continue;
		{
			/* which way it is cut off */
			int k, *src = &node;
			float *d = malloc( navNumNodes * sizeof( float ) );
			int *v = malloc( navNumNodes * sizeof( int ) );
			NavDijkstra( src, 1, qfalse, d, v );
			reaches = 0;
			for ( k = 0; k < navNumStarts; k++ ) {
				if ( k != i && navStarts[k].pool == POOL_DM && ( ents[navStarts[k].ent].present & bit ) &&
					navStarts[k].node >= 0 && d[navStarts[k].node] < NAV_INF ) reaches++;
			}
			NavDijkstra( src, 1, qtrue, d, v );
			reachedBy = 0;
			for ( k = 0; k < navNumStarts; k++ ) {
				if ( k != i && navStarts[k].pool == POOL_DM && ( ents[navStarts[k].ent].present & bit ) &&
					navStarts[k].node >= 0 && d[navStarts[k].node] < NAV_INF ) reachedBy++;
			}
			free( d ); free( v );
		}
		Report( MC_ERROR, &ents[navStarts[i].ent], bit, "this spawn is cut off from the rest of the map: a player "
			"spawned here, moving standing up, reaches %i of the %i other info_player_deathmatch and can be "
			"reached from %i%s - "
			"connect its floor both ways (a one-way drop needs stairs, a ladder or a jumpable ledge back), or "
			"move it", reaches, n - 1, reachedBy, reaches > reachedBy ? " (a one-way drop leads out of it)" :
			reachedBy > reaches ? " (it can be dropped into, but not left)" : "" );
	}
	free( count );
	/* the farthest pair, for the OK line */
	dist = malloc( navNumNodes * sizeof( float ) );
	via = malloc( navNumNodes * sizeof( int ) );
	for ( i = 0; i < navNumStarts; i++ ) {
		if ( navStarts[i].pool != POOL_DM || !( ents[navStarts[i].ent].present & bit ) || navStarts[i].node < 0 ||
			navComp[navStarts[i].node] != best ) continue;
		NavDijkstra( &navStarts[i].node, 1, qfalse, dist, via );
		for ( j = 0; j < navNumStarts; j++ ) {
			if ( j == i || navStarts[j].pool != POOL_DM || !( ents[navStarts[j].ent].present & bit ) ||
				navStarts[j].node < 0 || dist[navStarts[j].node] >= NAV_INF ) continue;
			if ( dist[navStarts[j].node] > worst ) {
				worst = dist[navStarts[j].node];
				worstFrom = i;
				worstTo = j;
			}
		}
	}
	free( dist ); free( via );
	if ( bestCount == n && worstFrom >= 0 ) {
		Report( MC_OK, NULL, bit, "every info_player_deathmatch reaches every other one; the farthest apart are "
			"entity %i to entity %i, %s running", ents[navStarts[worstFrom].ent].label,
			ents[navStarts[worstTo].ent].label, Seconds( worst ) );
	}
}

/* Grid spots a player gets to from a start (each has its moves out, or is a start's) */
static int NavReachedGridNodes( void ) {
	char *reached = calloc( navNumNodes + 1, 1 );
	int *queue = malloc( ( navNumNodes + 1 ) * sizeof( int ) ), head = 0, tail = 0, i, k, count = 0;
	for ( i = 0; i < navNumStarts; i++ ) {
		int n = navStarts[i].node;
		if ( n >= 0 && !reached[n] ) { reached[n] = 1; queue[tail++] = n; }
	}
	while ( head < tail ) {
		int n = queue[head++];
		if ( n < navGridNodes ) count++;
		for ( k = outStart[n]; k < outStart[n + 1]; k++ ) {
			int m = navEdges[outList[k]].to;
			if ( !reached[m] ) { reached[m] = 1; queue[tail++] = m; }
		}
	}
	free( reached );
	free( queue );
	return count;
}

static void NavReportGraph( int group ) {
	int k, kinds[NAV_KINDS];
	memset( kinds, 0, sizeof( kinds ) );
	for ( k = 0; k < navNumEdges; k++ ) kinds[navEdges[k].kind]++;
	Report( MC_OK, NULL, group, "movement graph: %i floor spots on a %i-unit grid, %i of them reached from the "
		"starts, and %i moves the real Pmove makes between them (%i walk, %i drop, %i jump, %i ladder, from %i "
		"ladder faces)", navGridNodes, navGrid, NavReachedGridNodes(), navNumEdges, kinds[NAV_WALK],
		kinds[NAV_DROP], kinds[NAV_JUMP], kinds[NAV_LADDER], navLadderFaces );
	printf( "mapcheck: movement graph: %i spots (%i reached from the starts), %i moves, %i Pmove runs (%i jumps "
		"and %i gaps tried, %i failed), %i Pmove commands (%i in failed runs), %.1f s\n", navNumNodes, navExpanded,
		navNumEdges, navSims, navJumpTries, navGapTries, navFailedSims, navPmoves, navFailedPmoves, navBuildSeconds );
}

/* The reachability checks for the gametypes of a group (movers set). */
static void NavCheck( int group ) {
	int gi;
	NavBuild();
	NavEntities( group );
	NavExpandAll();
	NavFinish();
	NavComponents();
	NavReportGraph( group );
	for ( gi = 0; gi < MC_NUM_GT; gi++ ) {
		if ( !( group & ( 1 << gi ) ) ) continue;
		if ( mcGametypes[gi].gametype == GT_SND ) NavCheckSites( gi );
		else NavCheckSpawns( gi );
	}
	NavCheckTraps( group );
	NavFree();
}

/* --- route replays: one continuous Pmove run along a path ----------------------- */

typedef struct {
	qboolean ok;
	float ms;
	int recoveries;		/* times the controller went back onto the path */
	vec3_t end;
	char why[256];
} navRun_t;

/* Whether a player can run straight from one standing spot to another of
 * about the same height: the box raised a step clears the way, and over the
 * line there is floor all the way (the box finds walkable ground within a
 * step below it every 16 units). The route controller cuts across the grid's
 * waypoints this way, as a player would. */
static qboolean NavDirect( const vec3_t from, const vec3_t to, float margin ) {
	vec3_t a, b, p, q, lo, hi, side;
	trace_t tr;
	float len;
	int i, n;
	if ( fabs( to[2] - from[2] ) > STEPSIZE ) return qfalse;
	VectorCopy( from, a );
	a[2] += STEPSIZE;
	VectorCopy( to, b );
	b[2] += STEPSIZE;
	VectorSet( lo, playerMins[0] - margin, playerMins[1] - margin, playerMins[2] );
	VectorSet( hi, playerMaxs[0] + margin, playerMaxs[1] + margin, playerMaxs[2] );
	Trace( &tr, a, lo, hi, b, ENTITYNUM_NONE, MASK_PLAYERSOLID );
	if ( tr.startsolid || tr.allsolid || tr.fraction < 1.0f ) return qfalse;
	len = Distance( from, to );
	n = (int)( len / 16 ) + 1;
	VectorSet( side, -( b[1] - a[1] ), b[0] - a[0], 0 );
	VectorNormalize( side );
	for ( i = 1; i <= n; i++ ) {
		float f = (float)i / n;
		int k;
		/* on the line and margin either side of it: a drift never meets a drop */
		for ( k = -1; k <= 1; k++ ) {
			VectorSet( p, a[0] + ( b[0] - a[0] ) * f, a[1] + ( b[1] - a[1] ) * f, a[2] + ( b[2] - a[2] ) * f );
			VectorMA( p, k * margin, side, p );
			VectorCopy( p, q );
			q[2] -= 2 * STEPSIZE + 1;
			Trace( &tr, p, playerMins, playerMaxs, q, ENTITYNUM_NONE, MASK_PLAYERSOLID );
			if ( tr.startsolid || tr.fraction == 1.0f || tr.plane.normal[2] < MIN_WALK_NORMAL ) return qfalse;
		}
	}
	return qtrue;
}

/* The kind of the move into waypoint k of a path */
static int PathKind( const int *edges, int k ) {
	return k > 0 && edges[k] >= 0 ? navEdges[edges[k]].kind : NAV_WALK;
}

/* Where to steer, held up against a face on the way to wp: along the face
 * (the box traced a little toward wp finds it), to the side wp is on, or the
 * waypoint after it when wp is square behind the face. */
static void NavAlongFace( const vec3_t wp, const vec3_t next, vec3_t aim ) {
	vec3_t to, end, n, along;
	trace_t tr;
	float d;
	VectorSubtract( wp, ps.origin, to );
	to[2] = 0;
	if ( VectorNormalize( to ) < 1 ) return;
	VectorMA( ps.origin, 4, to, end );
	Trace( &tr, ps.origin, playerMins, playerMaxs, end, ENTITYNUM_NONE, MASK_PLAYERSOLID );
	if ( tr.fraction == 1.0f || tr.startsolid || fabs( tr.plane.normal[2] ) >= MIN_WALK_NORMAL ) return;
	VectorSet( n, tr.plane.normal[0], tr.plane.normal[1], 0 );
	VectorNormalize( n );
	d = DotProduct( to, n );
	VectorMA( to, -d, n, along );
	if ( VectorNormalize( along ) < 0.25f ) {
		VectorSubtract( next, ps.origin, to );
		to[2] = 0;
		VectorMA( to, -DotProduct( to, n ), n, along );
		if ( VectorNormalize( along ) < 0.01f ) VectorSet( along, -n[1], n[0], 0 );
	}
	VectorMA( ps.origin, 64, along, aim );
}

/* Runs the path from a standing start: path[k] the nodes, edges[k] the edge
 * into node k. site >= 0: arrived on the first command on the ground in its
 * plant zone; else at the last node (its line crossed, as an edge's).
 * sprint: MW2's sprint as a player works it (PM_CheckSprint): pressed on a
 * command it can start, let go while it runs, pressed again as soon as the
 * meter allows (more than BG_SPRINT_MIN_TIME of BG_SPRINT_TIME left). */
#define NAV_REROUTES 3  /* times a replay that fell off its path goes on from where it landed */
static void NavReplay( const int *path, const int *edges, int len, int site, qboolean sprint, float graphMs,
		const float *dist, const int *via, navRun_t *r ) {
	int cur = 1, base = 0, ms = 0, k, j, recheck = 0, limit, bestFor = -1, lastBetter = 0, recoveries = 0, jcur;
	int direct = 0, blocked = 0;
	vec3_t aim;
	qboolean pressedSprint = qfalse, pressedJump = qfalse, wasAir = qfalse, landed;
	float prevProj = 0, best = NAV_INF;
	int *own = NULL, reroutes = 0;
	vec3_t from, dir, d;

	memset( r, 0, sizeof( *r ) );
	Reset( navNodes[path[0]].at );
	navLadderNear = 0;
	ps.groundEntityNum = ENTITYNUM_WORLD;
	VectorCopy( ps.origin, from );
	limit = (int)( graphMs * 3 ) + 10000;
	if ( navDebug ) printf( "replay from %s to %s, %i waypoints, %s\n", Vec( navNodes[path[0]].at ),
		Vec( navNodes[path[len - 1]].at ), len, sprint ? "sprinting" : "running" );
	if ( len == 1 || ( site >= 0 && NavInZone( &navSites[site], ps.origin ) ) ) {
		r->ok = qtrue;
		VectorCopy( ps.origin, r->end );
		return;
	}
	VectorSubtract( navNodes[path[1]].at, from, dir );
	dir[2] = 0;
	VectorNormalize( dir );
	while ( ms < limit ) {
		int buttons = 0, up = 0;
		const float *wp;
		/* just landed (a drop, a fall off an edge, a jump, a ladder's pop-over):
		 * the landing can come down past waypoints, or beside them; on from the
		 * nearest waypoint ahead at this height, never back to the ones the
		 * fall went over */
		landed = wasAir && Grounded();
		wasAir = !Grounded();
		if ( landed ) {
			int nearest = -1;
			float nd = NAV_INF;
			/* from the last waypoint passed: a fall off a ladder's side lands
			 * back at its foot */
			for ( k = base; k < len && k <= cur + NAV_LOOKAHEAD; k++ ) {
				if ( fabs( ps.origin[2] - navNodes[path[k]].at[2] ) > STEPSIZE ) continue;
				if ( Horizontal( ps.origin, navNodes[path[k]].at ) < nd ) {
					nd = Horizontal( ps.origin, navNodes[path[k]].at );
					nearest = k;
				}
			}
			/* a drop, jump or climb into that waypoint is done once the
			 * player stands at its height: on to the one after it */
			if ( nearest >= 0 && nearest + 1 < len && nearest > base && PathKind( edges, nearest ) != NAV_WALK ) nearest++;
			if ( nearest >= 0 && nearest != cur ) {
				base = nearest > 0 ? nearest - 1 : 0;
				cur = nearest > 0 ? nearest : 1;
				VectorCopy( ps.origin, from );
				VectorSubtract( navNodes[path[cur]].at, from, dir );
				dir[2] = 0;
				VectorNormalize( dir );
			} else if ( nearest < 0 && dist && reroutes < NAV_REROUTES ) {
				/* fell off the path to floor none of its waypoints is on (a jump
				 * taken at a slant, a sprint over an edge): on from the floor's
				 * spot here, along its own best way to the target */
				int cell = NavCellOf( ps.origin ), n = -1, m;
				float nd2 = NAV_INF;
				if ( cell >= 0 ) {
					for ( m = cellFirst[cell]; m < cellFirst[cell] + cellCount[cell]; m++ ) {
						if ( fabs( navNodes[m].at[2] - ps.origin[2] ) > STEPSIZE || dist[m] >= NAV_INF ) continue;
						if ( Horizontal( navNodes[m].at, ps.origin ) < nd2 ) { nd2 = Horizontal( navNodes[m].at, ps.origin ); n = m; }
					}
				}
				if ( n >= 0 ) {
					int *p2, *e2;
					if ( !own ) own = malloc( 2 * ( navNumNodes + 1 ) * sizeof( int ) );
					p2 = own;
					e2 = own + navNumNodes + 1;
					len = 0;
					p2[len] = n;
					e2[len++] = -1;
					while ( dist[n] > 0 && via[n] >= 0 && len < navNumNodes ) {
						e2[len] = via[n];
						n = navEdges[via[n]].to;
						p2[len++] = n;
					}
					path = p2;
					edges = e2;
					reroutes++;
					r->recoveries++;
					base = 0;
					cur = len > 1 ? 1 : 0;
					bestFor = -1;
					VectorCopy( ps.origin, from );
					VectorSubtract( navNodes[path[cur]].at, from, dir );
					dir[2] = 0;
					VectorNormalize( dir );
					if ( navDebug ) printf( "replay %i ms: fell off the path at %s, on from node %i (%i waypoints)\n", ms,
						Vec( ps.origin ), path[0], len );
				}
			}
			recheck = 0;
		}
		/* waypoints passed (on the ground, off the ladder, at their height) */
		while ( cur < len - 1 ) {
			float h;
			wp = navNodes[path[cur]].at;
			if ( OnLadder() || fabs( ps.origin[2] - wp[2] ) > 24 ) break;
			if ( !Grounded() && PathKind( edges, cur ) != NAV_WALK ) break;
			h = Horizontal( ps.origin, wp );
			VectorSubtract( ps.origin, wp, d );
			if ( h > NAV_NEAR * 2 && ( d[0] * dir[0] + d[1] * dir[1] < 0 ||
				fabs( d[0] * dir[1] - d[1] * dir[0] ) > 24 ) ) break;
			VectorCopy( wp, from );
			base = cur++;
			recoveries = 0;
			VectorSubtract( navNodes[path[cur]].at, from, dir );
			dir[2] = 0;
			VectorNormalize( dir );
			recheck = 0;
		}
		/* cut across: the farthest waypoint ahead reached straight over walked
		 * floor, with room to spare (not after a recovery, for a while) */
		if ( --recheck <= 0 && Grounded() && ms >= direct ) {
			float speed = (float)sqrt( ps.velocity[0] * ps.velocity[0] + ps.velocity[1] * ps.velocity[1] );
			/* a drop, jump or climb into the waypoint ahead is done once the
			 * player stands at its height: only walking may be cut across */
			int first = cur;
			recheck = 4;
			if ( PathKind( edges, cur ) != NAV_WALK && fabs( ps.origin[2] - navNodes[path[cur]].at[2] ) <= STEPSIZE ) {
				first = cur + 1;
			}
			for ( j = cur + NAV_LOOKAHEAD < len - 1 ? cur + NAV_LOOKAHEAD : len - 1; j > cur; j-- ) {
				vec3_t to;
				float side = 0, ahead = speed;
				for ( k = first; k <= j; k++ ) if ( PathKind( edges, k ) != NAV_WALK ) break;
				if ( k <= j ) continue;
				/* only roughly ahead; the sideways speed carries the player off
				 * the line (friction takes it in about 1 / pm_friction s), so
				 * the way must be that much wider */
				VectorSubtract( navNodes[path[j]].at, ps.origin, to );
				to[2] = 0;
				if ( VectorNormalize( to ) < 1 ) continue;
				if ( speed > 1 ) {
					ahead = ps.velocity[0] * to[0] + ps.velocity[1] * to[1];
					side = (float)fabs( ps.velocity[0] * to[1] - ps.velocity[1] * to[0] );
				}
				/* on the landing command any way the floor allows: the fall,
				 * not the path, gave the velocity its direction */
				if ( !landed && ahead < speed * NAV_CUT_COS ) continue;
				if ( NavDirect( ps.origin, navNodes[path[j]].at, NAV_DIRECT_MARGIN + side / pm_friction ) ) break;
			}
			if ( j > cur ) {
				base = cur - 1;
				cur = j;
				VectorCopy( ps.origin, from );
				VectorSubtract( navNodes[path[cur]].at, from, dir );
				dir[2] = 0;
				VectorNormalize( dir );
			}
		}
		wp = navNodes[path[cur]].at;
		if ( sprint ) {
			/* the meter after this command's rest, as PM_CheckSprint counts it */
			int used = ps.sprintUsed - MC_MSEC < 0 ? 0 : ps.sprintUsed - MC_MSEC;
			if ( !( ps.pm_flags & PMF_SPRINTING ) && !pressedSprint && !OnLadder() &&
				BG_SPRINT_TIME - used > BG_SPRINT_MIN_TIME ) buttons |= BUTTON_SPRINT;
		}
		/* a jump: always on the last command on the floor (a gap); up a
		 * ledge, about where the edge's run pressed it (takeoff), running at
		 * the ledge, or standing against it at once. A ledge within
		 * NAV_LEDGE_NEAR_MAX of the jump's height clears only near the top of
		 * the rise: running at it, its face is met then (navApexMs), at this
		 * speed and so as early as that needs, before the waypoint ahead if
		 * the jump's waypoint is the one after (the way across costs the same:
		 * no friction in the air) */
		jcur = PathKind( edges, cur ) == NAV_JUMP ? cur : PathKind( edges, cur ) == NAV_WALK && cur + 1 < len &&
			PathKind( edges, cur + 1 ) == NAV_JUMP ? cur + 1 : -1;
		if ( jcur >= 0 && !pressedJump && Grounded() && !ps.jumpWait ) {
			const navEdge_t *je = &navEdges[edges[jcur]];
			const float *jwp = navNodes[path[jcur]].at;
			float speed = (float)sqrt( ps.velocity[0] * ps.velocity[0] + ps.velocity[1] * ps.velocity[1] );
			float near = Horizontal( ps.origin, jwp ), rise = jwp[2] - ps.origin[2];
			qboolean aligned;
			vec3_t to;
			VectorSubtract( jwp, ps.origin, to );
			to[2] = 0;
			VectorNormalize( to );
			aligned = speed >= 20 && ps.velocity[0] * to[0] + ps.velocity[1] * to[1] >= speed * NAV_JUMP_COS;
			if ( jcur == cur && NavFloorEnds( to ) ) up = 127;
			else if ( rise <= STEPSIZE || je->takeoff < 0 ) {}	/* up there already, or a gap */
			else if ( jcur == cur && speed < 20 && near <= je->takeoff + 2 ) up = 127;
			else if ( rise >= BG_JUMP_HEIGHT - NAV_LEDGE_NEAR_MAX && je->faceMs >= 0 && aligned &&
				near <= speed * navApexMs * 0.001f + navGrid + 2 * PLAYER_WIDTH ) {
				/* when the face ahead is the one before the jump's waypoint */
				float face = NavFaceMs( to, navApexMs + MC_MSEC );
				if ( face >= 0 && face <= navApexMs + MC_MSEC * 0.5f && NavFaceNear( jwp ) ) up = 127;
				else if ( face < 0 && jcur == cur && near <= je->takeoff + 2 ) up = 127;
			} else if ( jcur == cur && near <= je->takeoff + 2 && aligned ) up = 127;
		}
		/* a drop that grabbed a ladder on the way down: jump off it, as a
		 * player who means to drop does (PM_LadderMove's jump lets go) */
		if ( OnLadder() && PathKind( edges, cur ) == NAV_DROP && !pressedJump && !ps.jumpWait &&
			ps.origin[2] > wp[2] + STEPSIZE ) {
			up = 127;
		}
		pressedSprint = ( buttons & BUTTON_SPRINT ) != 0;
		pressedJump = up != 0;
		/* held up on the ground (pressed square against a corner the way
		 * clips): along the face, toward the side the waypoint is on */
		VectorCopy( wp, aim );
		if ( Grounded() && Horizontal( ps.velocity, vec3_origin ) < NAV_BLOCKED_SPEED ) blocked++;
		else blocked = 0;
		if ( blocked >= 2 ) NavAlongFace( wp, cur + 1 < len ? navNodes[path[cur + 1]].at : wp, aim );
		NavSteer( aim, buttons, up );
		NavStep();
		ms += MC_MSEC;
		if ( navDebug ) printf( "replay %i ms: at %s vel %s cur %i (%s) flags %x ladder %i ground %i\n", ms,
			Vec( ps.origin ), Vec( ps.velocity ), cur, Vec( wp ), ps.pm_flags, OnLadder(), Grounded() );
		/* arrived? */
		if ( site >= 0 ) {
			if ( Grounded() && NavInZone( &navSites[site], ps.origin ) ) {
				r->ok = qtrue;
				r->ms = (float)ms;
				break;
			}
		} else if ( cur == len - 1 && ( Grounded() || OnLadder() ) && fabs( ps.origin[2] - wp[2] ) <= NAV_ZTOL ) {
			float proj, lat, D;
			VectorSubtract( wp, from, d );
			d[2] = 0;
			D = VectorLength( d );
			VectorSubtract( ps.origin, from, d );
			proj = d[0] * dir[0] + d[1] * dir[1];
			lat = (float)fabs( d[0] * dir[1] - d[1] * dir[0] );
			if ( Horizontal( ps.origin, wp ) <= NAV_NEAR || ( D > NAV_NEAR && proj >= D && lat <= NAV_LATERAL ) ) {
				r->ok = qtrue;
				r->ms = (float)ms;
				if ( D > NAV_NEAR && proj > prevProj && prevProj < D ) {
					r->ms = (float)( ms - MC_MSEC ) + MC_MSEC * ( D - prevProj ) / ( proj - prevProj );
				}
				break;
			}
			prevProj = proj;
		}
		/* no nearer to the waypoint ahead for a while (a new one starts
		 * afresh): back onto the path at the waypoint nearest, its waypoints
		 * one by one (each one an edge the real Pmove walked) for a while */
		VectorSubtract( ps.origin, wp, d );
		if ( cur != bestFor || !Grounded() ) {	/* in the air or on a ladder: no stall */
			bestFor = cur;
			best = VectorLength( d );
			lastBetter = ms;
		} else if ( VectorLength( d ) < best - NAV_STUCK_MOVE ) {
			best = VectorLength( d );
			lastBetter = ms;
		} else if ( ms - lastBetter > NAV_RECOVER_MS ) {
			int nearest = cur;
			float nearestDist = NAV_INF;
			for ( k = base + 1; k <= cur; k++ ) {
				VectorSubtract( ps.origin, navNodes[path[k]].at, d );
				if ( VectorLength( d ) < nearestDist ) { nearestDist = VectorLength( d ); nearest = k; }
			}
			cur = nearest;
			VectorCopy( ps.origin, from );
			VectorSubtract( navNodes[path[cur]].at, from, dir );
			dir[2] = 0;
			VectorNormalize( dir );
			bestFor = -1;
			direct = ms + NAV_RECOVER_HOLD_MS;
			r->recoveries++;
			if ( ++recoveries > NAV_RECOVERIES ) break;
		}
	}
	VectorCopy( ps.origin, r->end );
	if ( !r->ok ) {
		Com_sprintf( r->why, sizeof( r->why ), "stuck at %s after %s, heading for waypoint %i of %i at %s%s",
			Vec( ps.origin ), Seconds( (float)ms ), cur, len - 1, Vec( navNodes[path[cur]].at ),
			reroutes ? " (after falling off the route)" : "" );
	}
	free( own );
}

/* --- timings (mapcheck --timings FILE.json) ----------------------------------- */

#define NAV_MAX_TEAMS 2

typedef struct {
	const char *name;
	int pool;
	float *arrival;		/* from the team's starts, every node */
	int *via;
} navTeam_t;

typedef struct {
	char name[96];
	const char *kind;	/* "site", "starts", "marker" */
	int ent;			/* the site or marker entity, -1 for starts */
	int site;			/* the site index, or -1 */
	int pool;			/* starts: whose */
	int *nodes;
	int numNodes;
	float *dist;		/* to the target, every node */
	int *via;
} navTarget_t;

static int Ms( float t ) { return (int)( t + 0.5f ); }

static void JsonString( FILE *f, const char *s ) {
	fputc( '"', f );
	for ( ; *s; s++ ) {
		if ( *s == '"' || *s == '\\' ) fprintf( f, "\\%c", *s );
		else if ( (unsigned char)*s < 32 ) fprintf( f, "\\u%04x", (unsigned char)*s );
		else fputc( *s, f );
	}
	fputc( '"', f );
}

static void JsonVec( FILE *f, const vec3_t v ) {
	fprintf( f, "[%s,%s,%s]", Num( v[0] ), Num( v[1] ), Num( v[2] ) );
}

/* The path from node s along a target's via[] (edges[k]: the edge into path[k]) */
static int NavPath( const navTarget_t *t, int s, int *path, int *edges ) {
	int len = 0, n = s;
	path[len] = n;
	edges[len++] = -1;
	while ( t->dist[n] > 0 && t->via[n] >= 0 && len < navNumNodes ) {
		edges[len] = t->via[n];
		n = navEdges[t->via[n]].to;
		path[len++] = n;
	}
	return len;
}

static void JsonRun( FILE *f, const char *key, const navRun_t *r ) {
	fprintf( f, "\"%s_ms\":", key );
	if ( r->ok ) fprintf( f, "%i", Ms( r->ms ) );
	else fprintf( f, "null" );
	fprintf( f, ",\"%s_recoveries\":%i,\"%s_status\":", key, r->recoveries, key );
	JsonString( f, r->ok ? "ok" : r->why );
}

static void JsonWaypoints( FILE *f, const int *path, const int *edges, int len ) {
	int k;
	float t = 0;
	fprintf( f, "\"waypoints\":[" );
	for ( k = 0; k < len; k++ ) {
		const float *at = navNodes[path[k]].at;
		if ( k ) t += navEdges[edges[k]].ms;
		fprintf( f, "%s[%s,%s,%s,%i,\"%s\"]", k ? "," : "", Num( at[0] ), Num( at[1] ), Num( at[2] ), Ms( t ),
			navKindNames[PathKind( edges, k )] );
	}
	fprintf( f, "]" );
}

/* One start's route to a target, replayed running and sprinting */
static void JsonStartRoute( FILE *f, const navTarget_t *t, int start, int *path, int *edges ) {
	int len = NavPath( t, navStarts[start].node, path, edges );
	navRun_t run, sprint;
	float graph = t->dist[navStarts[start].node];
	NavReplay( path, edges, len, t->site, qfalse, graph, t->dist, t->via, &run );
	NavReplay( path, edges, len, t->site, qtrue, graph, t->dist, t->via, &sprint );
	fprintf( f, "{\"entity\":%i,\"graph_ms\":%i,", ents[navStarts[start].ent].label, Ms( graph ) );
	JsonRun( f, "run", &run );
	fprintf( f, "," );
	JsonRun( f, "sprint", &sprint );
	fprintf( f, "," );
	JsonWaypoints( f, path, edges, len );
	fprintf( f, "}" );
}

static void NavTargetDistances( navTarget_t *t ) {
	t->dist = malloc( navNumNodes * sizeof( float ) );
	t->via = malloc( navNumNodes * sizeof( int ) );
	NavDijkstra( t->nodes, t->numNodes, qtrue, t->dist, t->via );
}

static void NavTimings( int gi, const char *file ) {
	FILE *f;
	navTeam_t teams[NAV_MAX_TEAMS];
	navTarget_t *targets;
	int numTeams = 0, numTargets = 0, i, k, t, n, bit = 1 << gi, *path, *edges, *src;
	qboolean sd = mcGametypes[gi].gametype == GT_SND;
	vec3_t mins, maxs;

	NavBuild();
	NavEntities( bit );
	NavExpandAll();
	NavFinish();
	NavComponents();
	NavReportGraph( bit );
	if ( sd ) NavCheckSites( gi );
	else NavCheckSpawns( gi );
	NavCheckTraps( bit );

	f = fopen( file, "wb" );
	if ( !f ) {
		fprintf( stderr, "mapcheck: cannot write %s\n", file );
		exit( 2 );
	}
	path = malloc( ( navNumNodes + 1 ) * sizeof( int ) );
	edges = malloc( ( navNumNodes + 1 ) * sizeof( int ) );
	src = malloc( ( navNumNodes + 1 ) * sizeof( int ) );

	/* the teams and their arrival times */
	if ( sd ) {
		teams[numTeams].name = "attackers"; teams[numTeams++].pool = POOL_RED;
		teams[numTeams].name = "defenders"; teams[numTeams++].pool = POOL_BLUE;
	} else {
		teams[numTeams].name = "players"; teams[numTeams++].pool = POOL_DM;
	}
	for ( t = 0; t < numTeams; t++ ) {
		n = 0;
		for ( i = 0; i < navNumStarts; i++ ) {
			if ( navStarts[i].pool == teams[t].pool && ( ents[navStarts[i].ent].present & bit ) &&
				navStarts[i].node >= 0 ) src[n++] = navStarts[i].node;
		}
		teams[t].arrival = malloc( navNumNodes * sizeof( float ) );
		teams[t].via = malloc( navNumNodes * sizeof( int ) );
		NavDijkstra( src, n, qfalse, teams[t].arrival, teams[t].via );
	}

	/* the targets: the sites, each side's starts, the markers */
	targets = calloc( SND_MAX_SITES + NAV_MAX_TEAMS + navNumMarkers + 1, sizeof( *targets ) );
	if ( sd ) {
		for ( k = 0; k < SND_MAX_SITES; k++ ) {
			navTarget_t *tg = &targets[numTargets];
			if ( navSites[k].ent < 0 || !( ents[navSites[k].ent].present & bit ) ) continue;
			Com_sprintf( tg->name, sizeof( tg->name ), "%c", 'A' + k );
			tg->kind = "site";
			tg->ent = navSites[k].ent;
			tg->site = k;
			tg->nodes = malloc( ( navNumNodes + 1 ) * sizeof( int ) );
			tg->numNodes = NavZone( &navSites[k], tg->nodes );
			if ( !tg->numNodes ) {
				/* nobody gets there because nothing is there to get to: an
				 * error, as check calls it (CheckSites says why) */
				Report( MC_ERROR, &ents[navSites[k].ent], bit, "site %c cannot be planted: no standing spot within "
					"its radius %s sees its origin, so neither side has a time to it - run check for what is "
					"wrong", 'A' + k, Num( navSites[k].radius ) );
			}
			NavTargetDistances( tg );
			numTargets++;
		}
		for ( t = 0; t < numTeams; t++ ) {
			navTarget_t *tg = &targets[numTargets];
			Com_sprintf( tg->name, sizeof( tg->name ), "%s' starts", teams[t].name );
			tg->kind = "starts";
			tg->ent = -1;
			tg->site = -1;
			tg->pool = teams[t].pool;
			tg->nodes = malloc( ( navNumStarts + 1 ) * sizeof( int ) );
			for ( i = 0; i < navNumStarts; i++ ) {
				if ( navStarts[i].pool == teams[t].pool && ( ents[navStarts[i].ent].present & bit ) &&
					navStarts[i].node >= 0 ) tg->nodes[tg->numNodes++] = navStarts[i].node;
			}
			NavTargetDistances( tg );
			numTargets++;
		}
	}
	for ( k = 0; k < navNumMarkers; k++ ) {
		navTarget_t *tg = &targets[numTargets];
		if ( navMarkers[k].node < 0 ) continue;
		Q_strncpyz( tg->name, ents[navMarkers[k].ent].targetname, sizeof( tg->name ) );
		tg->kind = "marker";
		tg->ent = navMarkers[k].ent;
		tg->site = -1;
		tg->nodes = malloc( sizeof( int ) );
		tg->nodes[0] = navMarkers[k].node;
		tg->numNodes = 1;
		NavTargetDistances( tg );
		numTargets++;
	}

	/* the file */
	CM_ModelBounds( 0, mins, maxs );
	fprintf( f, "{\"format\":\"peace-timings\",\"version\":1,\"bsp\":" );
	{
		/* the file's name alone: the same map gives the same file wherever it is */
		const char *name = bspName, *c;
		for ( c = bspName; *c; c++ ) if ( *c == '/' || *c == '\\' ) name = c + 1;
		JsonString( f, name );
	}
	fprintf( f, ",\"gametype\":\"%s\",\"grid\":%i,\"column\":%i,\"msec\":%i,\"speed\":%i,\"sprint_scale\":%s,"
		"\"sprint_ms\":%i,\"sprint_min_ms\":%i,\"jump_height\":%s,\"stepsize\":%i,\"player_mins_z\":%i,",
		mcGametypes[gi].cli, navGrid, NAV_SUB, MC_MSEC, BG_PLAYER_SPEED, Num( BG_SPRINT_SPEED_SCALE ),
		BG_SPRINT_TIME, BG_SPRINT_MIN_TIME, Num( BG_JUMP_HEIGHT ), STEPSIZE, MINS_Z );
	fprintf( f, "\"bounds\":[" );
	JsonVec( f, mins );
	fprintf( f, "," );
	JsonVec( f, maxs );
	fprintf( f, "],\"kinds\":[\"walk\",\"drop\",\"jump\",\"ladder\"],\"teams\":[" );
	for ( t = 0; t < numTeams; t++ ) fprintf( f, "%s\"%s\"", t ? "," : "", teams[t].name );
	fprintf( f, "],\n\"starts\":[" );
	for ( i = n = 0; i < navNumStarts; i++ ) {
		const mcEnt_t *e = &ents[navStarts[i].ent];
		const char *team = NULL;
		for ( t = 0; t < numTeams; t++ ) if ( teams[t].pool == navStarts[i].pool ) team = teams[t].name;
		if ( !team || !( e->present & bit ) ) continue;
		fprintf( f, "%s{\"entity\":%i,\"classname\":\"%s\",\"team\":\"%s\",\"node\":%i,\"origin\":", n++ ? "," : "",
			e->label, e->classname, team, navStarts[i].node );
		JsonVec( f, e->origin );
		fprintf( f, "}" );
	}
	fprintf( f, "],\n\"sites\":[" );
	for ( k = n = 0; sd && k < SND_MAX_SITES; k++ ) {
		const mcEnt_t *e;
		if ( navSites[k].ent < 0 || !( ents[navSites[k].ent].present & bit ) ) continue;
		e = &ents[navSites[k].ent];
		fprintf( f, "%s{\"entity\":%i,\"site\":\"%c\",\"radius\":%s,\"node\":%i,\"origin\":", n++ ? "," : "",
			e->label, 'A' + k, Num( navSites[k].radius ), navSites[k].node );
		JsonVec( f, e->origin );
		fprintf( f, "}" );
	}
	fprintf( f, "],\n\"markers\":[" );
	for ( k = 0; k < navNumMarkers; k++ ) {
		const mcEnt_t *e = &ents[navMarkers[k].ent];
		fprintf( f, "%s{\"entity\":%i,\"label\":", k ? "," : "", e->label );
		JsonString( f, e->targetname + 7 );
		fprintf( f, ",\"targetname\":" );
		JsonString( f, e->targetname );
		fprintf( f, ",\"node\":%i,\"origin\":", navMarkers[k].node );
		JsonVec( f, e->origin );
		fprintf( f, "}" );
	}

	/* routes: each team to each target, from its fastest and slowest start */
	fprintf( f, "],\n\"routes\":[" );
	n = 0;
	for ( t = 0; t < numTeams; t++ ) {
		for ( k = 0; k < numTargets; k++ ) {
			navTarget_t *tg = &targets[k];
			int fastest = -1, slowest = -1, total = 0, unreached = 0;
			if ( !strcmp( tg->kind, "starts" ) && tg->pool == teams[t].pool ) continue;
			for ( i = 0; i < navNumStarts; i++ ) {
				float d;
				if ( navStarts[i].pool != teams[t].pool || !( ents[navStarts[i].ent].present & bit ) ||
					navStarts[i].node < 0 ) continue;
				total++;
				d = tg->dist[navStarts[i].node];
				if ( d >= NAV_INF ) { unreached++; continue; }
				if ( fastest < 0 || d < tg->dist[navStarts[fastest].node] ) fastest = i;
				if ( slowest < 0 || d > tg->dist[navStarts[slowest].node] ) slowest = i;
			}
			fprintf( f, "%s\n{\"team\":\"%s\",\"to\":", n++ ? "," : "", teams[t].name );
			JsonString( f, tg->name );
			fprintf( f, ",\"kind\":\"%s\",\"entity\":%i,\"starts\":%i,\"unreached\":%i,\"fastest\":", tg->kind,
				tg->ent >= 0 ? ents[tg->ent].label : -1, total, unreached );
			if ( fastest < 0 ) {
				fprintf( f, "null,\"slowest\":null,\"contact\":null}" );
				continue;
			}
			JsonStartRoute( f, tg, fastest, path, edges );
			fprintf( f, ",\"slowest\":" );
			JsonStartRoute( f, tg, slowest, path, edges );
			/* contact: the first node of the fastest route the other side reaches no later */
			fprintf( f, ",\"contact\":" );
			if ( numTeams < 2 ) {
				fprintf( f, "null}" );
				continue;
			}
			{
				int len = NavPath( tg, navStarts[fastest].node, path, edges ), other = 1 - t;
				float c = 0;
				for ( i = 0; i < len; i++ ) {
					if ( i ) c += navEdges[edges[i]].ms;
					if ( teams[other].arrival[path[i]] <= c ) break;
				}
				if ( i == len ) {
					fprintf( f, "null}" );
					continue;
				}
				fprintf( f, "{\"waypoint\":%i,\"node\":%i,\"at\":", i, path[i] );
				JsonVec( f, navNodes[path[i]].at );
				fprintf( f, ",\"team_ms\":%i,\"other_ms\":%i}}", Ms( c ), Ms( teams[other].arrival[path[i]] ) );
			}
		}
	}

	/* rotations: from one site's plant spot to the other's plant zone */
	fprintf( f, "],\n\"rotations\":[" );
	n = 0;
	for ( k = 0; sd && k < numTargets; k++ ) {
		int j;
		if ( strcmp( targets[k].kind, "site" ) ) continue;
		for ( j = 0; j < numTargets; j++ ) {
			int from, len;
			navRun_t run, sprint;
			if ( j == k || strcmp( targets[j].kind, "site" ) ) continue;
			from = navSites[targets[k].site].node;
			fprintf( f, "%s\n{\"from\":\"%s\",\"to\":\"%s\",", n++ ? "," : "", targets[k].name, targets[j].name );
			if ( from < 0 || targets[j].dist[from] >= NAV_INF ) {
				fprintf( f, "\"graph_ms\":null}" );
				continue;
			}
			len = NavPath( &targets[j], from, path, edges );
			NavReplay( path, edges, len, targets[j].site, qfalse, targets[j].dist[from], targets[j].dist, targets[j].via, &run );
			NavReplay( path, edges, len, targets[j].site, qtrue, targets[j].dist[from], targets[j].dist, targets[j].via, &sprint );
			fprintf( f, "\"graph_ms\":%i,", Ms( targets[j].dist[from] ) );
			JsonRun( f, "run", &run );
			fprintf( f, "," );
			JsonRun( f, "sprint", &sprint );
			fprintf( f, "," );
			JsonWaypoints( f, path, edges, len );
			fprintf( f, "}" );
		}
	}

	/* the graph: nodes (with each team's arrival), edges, and the floor seen from above */
	fprintf( f, "],\n\"nodes\":[" );
	for ( i = 0; i < navNumNodes; i++ ) {
		fprintf( f, "%s[%s,%s,%s,%i", i ? "," : "", Num( navNodes[i].at[0] ), Num( navNodes[i].at[1] ),
			Num( navNodes[i].at[2] ), navNodes[i].special ? ents[navNodes[i].ent].label : -1 );
		for ( t = 0; t < numTeams; t++ ) fprintf( f, ",%i", teams[t].arrival[i] < NAV_INF ? Ms( teams[t].arrival[i] ) : -1 );
		fprintf( f, "]" );
		if ( i % 64 == 63 ) fprintf( f, "\n" );
	}
	fprintf( f, "],\n\"node_fields\":[\"x\",\"y\",\"z\",\"entity\"" );
	for ( t = 0; t < numTeams; t++ ) fprintf( f, ",\"%s_ms\"", teams[t].name );
	fprintf( f, "],\n\"edges\":[" );
	for ( i = 0; i < navNumEdges; i++ ) {
		fprintf( f, "%s[%i,%i,%i,%i]", i ? "," : "", navEdges[i].from, navEdges[i].to, Ms( navEdges[i].ms ),
			navEdges[i].kind );
		if ( i % 64 == 63 ) fprintf( f, "\n" );
	}
	/* each column's floor as seen from above: the highest one either side
	 * reaches, else the highest one; run-length coded, rows from the south */
	fprintf( f, "],\n\"columns\":{\"x0\":%i,\"y0\":%i,\"step\":%i,\"w\":%i,\"h\":%i,\"rle\":[",
		colX0 * NAV_SUB, colY0 * NAV_SUB, NAV_SUB, colW, colH );
	{
		int run = 0, value = -2, first = 1, c;
		for ( c = 0; c <= colW * colH; c++ ) {
			int shown = -1;
			if ( c < colW * colH ) {
				for ( k = colFirst[c]; k < colFirst[c] + colCount[c]; k++ ) {
					int node = colFloors[k].node, reached = 0;
					if ( node < 0 ) continue;
					for ( t = 0; t < numTeams; t++ ) if ( teams[t].arrival[node] < NAV_INF ) reached = 1;
					if ( reached ) { shown = node; break; }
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

	for ( t = 0; t < numTeams; t++ ) { free( teams[t].arrival ); free( teams[t].via ); }
	for ( k = 0; k < numTargets; k++ ) { free( targets[k].nodes ); free( targets[k].dist ); free( targets[k].via ); }
	free( targets ); free( path ); free( edges ); free( src );
	NavFree();
}
