/* The cgame half of the auto melee test (automelee_test.c): the real
 * cg_automelee.c over a cgame state this file builds each frame as
 * CG_DrawActiveFrame leaves it for the next command: the newest snapshot with
 * the other players, the predicted state (here the server's, zero ping: the
 * test runs the real Pmove on each command), the view the harness sets
 * (cg_view.c's CG_CalcViewValues at the hip or zoomed, which run-view.sh
 * checks), the entities' positions, CG_AutoMeleeView and CG_AutoMeleeFrame.
 * Its answer goes through trap_SetAutoMelee to the client's real
 * CL_SetAutoMelee. */
#include "../../code/cgame/cg_local.h"
#include "automelee_harness.h"

cg_t cg;
cgs_t cgs;
centity_t cg_entities[MAX_GENTITIES];
vmCvar_t cg_fov;

void QDECL CG_Printf( const char *fmt, ... ) { (void)fmt; }
void QDECL CG_Error( const char *fmt, ... ) { va_list a; va_start( a, fmt ); vfprintf( stderr, fmt, a ); va_end( a ); exit( 1 ); }
void QDECL Com_Printf( const char *fmt, ... ) { (void)fmt; }

/* the client's CL_SetAutoMelee, as CL_CgameSystemCalls hands the trap on */
void AmClientSetAutoMelee( float pitch, float yaw, int chargeYaw, int chargeDist, int pulling );
void trap_SetAutoMelee( float pitchDelta, float yawDelta, int chargeYaw, int chargeDist, int pulling ) {
	AmClientSetAutoMelee( pitchDelta, yawDelta, chargeYaw, chargeDist, pulling );
}
/* the client's VM_Call into vmMain's CG_AUTO_MELEE */
void AmCgameAutoMelee( int buttons, int frameMsec ) { CG_AutoMelee( buttons, frameMsec ); }

/* CG_Trace against the world only: the players are not solid to MW2's
 * visibility mask (bodies are not in 0x803003) */
void CG_Trace( trace_t *result, const vec3_t start, const vec3_t mins, const vec3_t maxs, const vec3_t end,
	int skipNumber, int mask ) {
	(void)skipNumber;
	AmWorldTrace( result, start, mins, maxs, end, mask );
}
static qboolean killcam;
qboolean CG_Killcam_Active( void ) { return killcam; }

static snapshot_t snap;
static float viewFov = CG_FOV_DEFAULT;
static int viewWidth = 640, viewHeight = 480;
static qboolean viewThird;
static qboolean started;

void AmCgameInit( void ) {
	memset( &cg, 0, sizeof( cg ) ); memset( &cgs, 0, sizeof( cgs ) ); memset( cg_entities, 0, sizeof( cg_entities ) );
	memset( &snap, 0, sizeof( snap ) );
	cg_fov.value = CG_FOV_DEFAULT; cg_fov.integer = CG_FOV_DEFAULT;
	aim_automelee_enabled.integer = 1; aim_automelee_enabled.value = 1;
	aim_automelee_range.value = AIM_AUTOMELEE_RANGE;
	aim_automelee_lerp.value = AIM_AUTOMELEE_LERP;
	aim_automelee_region_width.value = AIM_AUTOMELEE_REGION_WIDTH;
	aim_automelee_region_height.value = AIM_AUTOMELEE_REGION_HEIGHT;
	perk_extendedMeleeRange.value = PERK_EXTENDED_MELEE_RANGE;
	aim_target_sentient_radius.value = AIM_TARGET_SENTIENT_RADIUS;
	viewFov = CG_FOV_DEFAULT; viewWidth = 640; viewHeight = 480; viewThird = qfalse;
	killcam = qfalse;
	started = qfalse;
	CG_AutoMeleeReset();	/* CG_Init's */
}
void AmCgameView( float fov, int width, int height, qboolean thirdPerson ) {
	viewFov = fov; viewWidth = width; viewHeight = height; viewThird = thirdPerson;
}
void AmCgameGates( qboolean demo, qboolean inKillcam ) { cg.demoPlayback = demo; killcam = inKillcam; }
void AmCgameEnabled( int enabled ) { aim_automelee_enabled.integer = enabled; aim_automelee_enabled.value = enabled; }
int AmCgameFovDefault( void ) { return CG_FOV_DEFAULT; }
int AmDefaultRange( void ) { return AIM_AUTOMELEE_RANGE; }
int AmDefaultLerp( void ) { return AIM_AUTOMELEE_LERP; }
int AmDefaultRegionWidth( void ) { return AIM_AUTOMELEE_REGION_WIDTH; }
int AmDefaultRegionHeight( void ) { return AIM_AUTOMELEE_REGION_HEIGHT; }
int AmDefaultRadius( void ) { return AIM_TARGET_SENTIENT_RADIUS; }

/* cg_view.c's projection (CG_ProjectFov): horizontal at 4:3, Hor+ */
static void Project( float fov, float width, float height, float *fovX, float *fovY ) {
	float tanHalfY = 0.75f * tan( fov * M_PI / 360.0f );
	*fovY = atan2( tanHalfY, 1.0f ) * 360.0f / M_PI;
	*fovX = atan2( tanHalfY * width, height ) * 360.0f / M_PI;
}
void AmCgameProjection( float *tanX, float *tanY ) {
	*tanX = tan( cg.refdef.fov_x * M_PI / 360.0f );
	*tanY = tan( cg.refdef.fov_y * M_PI / 360.0f );
}
float AmCgameFovScaleInv( void ) {
	float tanX, tanY;
	AmCgameProjection( &tanX, &tanY );
	return 0.75f * tan( CG_FOV_DEFAULT * M_PI / 360.0f ) / tanY;
}

/* A rendered frame, after the command it follows has been predicted. */
void AmCgameFrame( const playerState_t *predicted, const amPlayer_t *players, int count ) {
	int i;
	vec3_t eye;
	snap.ps = *predicted;
	snap.serverTime = predicted->commandTime;
	snap.numEntities = 0;
	cg.snap = &snap;
	cg.clientNum = predicted->clientNum;
	cg.predictedPlayerState = *predicted;
	if ( !started ) {
		CG_AutoMeleeInit();	/* CG_SetInitialSnapshot's */
		started = qtrue;
	}
	for ( i = 0; i < count; i++ ) {
		const amPlayer_t *p = &players[i];
		centity_t *cent = &cg_entities[p->number];
		entityState_t *es = &snap.entities[snap.numEntities++];
		memset( es, 0, sizeof( *es ) );
		es->number = es->clientNum = p->number;
		es->eType = ET_PLAYER;
		es->eFlags = p->eFlags;
		es->origin2[2] = p->eye;
		VectorCopy( p->origin, es->pos.trBase );
		cent->currentState = *es;
		cent->currentValid = p->inSnapshot;
		VectorCopy( p->origin, cent->lerpOrigin );
		VectorSet( cent->lerpAngles, 0, p->yaw, 0 );
		cgs.clientinfo[p->number].infoValid = qtrue;
		cgs.clientinfo[p->number].team = p->team;
		if ( !p->inSnapshot ) {
			snap.numEntities--;
		}
	}
	cgs.clientinfo[predicted->clientNum].infoValid = qtrue;
	cgs.clientinfo[predicted->clientNum].team = predicted->persistant[PERS_TEAM];
	/* the view CG_CalcViewValues builds, its eye the playerstate's */
	memset( &cg.refdef, 0, sizeof( cg.refdef ) );
	cg.refdef.width = viewWidth; cg.refdef.height = viewHeight;
	Project( viewFov, viewWidth, viewHeight, &cg.refdef.fov_x, &cg.refdef.fov_y );
	VectorCopy( predicted->origin, eye );
	eye[2] += predicted->viewheight;
	VectorCopy( predicted->viewangles, cg.refdefViewAngles );
	cg.renderingThirdPerson = viewThird;
	CG_AutoMeleeView( eye, cg.refdefViewAngles );
	AnglesToAxis( cg.refdefViewAngles, cg.refdef.viewaxis );
	/* the third-person camera backs away from the eye, as CG_OffsetThirdPersonView's
	 * does by cg_thirdPersonRange (40) */
	VectorMA( eye, viewThird ? -40.0f : 0.0f, cg.refdef.viewaxis[0], cg.refdef.vieworg );
	CG_AutoMeleeFrame();
}
