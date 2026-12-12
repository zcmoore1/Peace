/* The cgame side of the auto melee's QVM boundary test (automelee_qvm_test.c).
 * q3lcc compiles it with the real cg_automelee.c, q_math.c, q_shared.c and
 * bg_lib.c, and q3asm links them with the real cg_syscalls.asm, so
 * cg_automelee.c's trap_SetAutoMelee is the call a shipped cgame.qvm makes,
 * and its vmMain answers CG_AUTO_MELEE as cg_main.c's does. The engine side
 * is the real vm.c, vm_interpreted.c and CL_CgameSystemCalls.
 *
 * Only the knife's two predicates and the world are stubbed: automelee_test.c
 * checks the choice and the pull through the real Pmove. This file checks
 * that what cgame answers is what the client receives. vmMain must stay the
 * first function: a QVM starts at code 0. */
/* q3cpp looks for a quoted include under the source file's directory and
 * under each directory an earlier include named, joined as written. Naming
 * q_shared.h first gives cg_local.h's "../qcommon/" and "../game/" a base. */
#include "../../code/qcommon/q_shared.h"
#include "../../code/cgame/cg_local.h"

/* the driver's own commands, past every cgame export */
#define AQ_SETUP	1000	/* a target AQ_RANGE ahead at the eye's height, the view turned arg0 degrees; returns AQ_RANGE */
#define AQ_STATE	1001	/* the predicted state: 0 the gun at rest, 1 the knife's draw, 2 its hit */
#define AQ_LERP		1002	/* returns the pull's rate the cgame's cvar starts at, AIM_AUTOMELEE_LERP */
#define AQ_RANGE	100	/* the target's distance, feet to feet: in range and in the region */

cg_t cg;
cgs_t cgs;
centity_t cg_entities[MAX_GENTITIES];
vmCvar_t cg_fov;
static snapshot_t aqSnap;
static void AQ_Setup( int viewYaw );
static void AQ_State( int which );

Q_EXPORT intptr_t vmMain( int command, int arg0, int arg1, int arg2, int arg3, int arg4, int arg5, int arg6, int arg7, int arg8, int arg9, int arg10, int arg11 ) {
	switch ( command ) {
	case CG_AUTO_MELEE:	// as cg_main.c's vmMain
		CG_AutoMelee( arg0, arg1 );
		return 0;
	case AQ_SETUP:
		AQ_Setup( arg0 );
		return AQ_RANGE;
	case AQ_STATE:
		AQ_State( arg0 );
		return 0;
	case AQ_LERP:
		return AIM_AUTOMELEE_LERP;
	}
	return -1;
}

static void AQ_Setup( int viewYaw ) {
	centity_t *cent = &cg_entities[1];
	entityState_t *es = &aqSnap.entities[0];
	memset( &cg, 0, sizeof( cg ) );
	memset( &cgs, 0, sizeof( cgs ) );
	cg_fov.value = CG_FOV_DEFAULT;
	aim_automelee_enabled.integer = 1;
	aim_automelee_range.value = AIM_AUTOMELEE_RANGE;
	aim_automelee_lerp.value = AIM_AUTOMELEE_LERP;
	aim_automelee_region_width.value = AIM_AUTOMELEE_REGION_WIDTH;
	aim_automelee_region_height.value = AIM_AUTOMELEE_REGION_HEIGHT;
	perk_extendedMeleeRange.value = PERK_EXTENDED_MELEE_RANGE;
	aim_target_sentient_radius.value = AIM_TARGET_SENTIENT_RADIUS;
	CG_AutoMeleeReset();
	cg.snap = &aqSnap;
	aqSnap.ps.clientNum = 0;
	aqSnap.ps.pm_type = PM_NORMAL;
	aqSnap.ps.weapon = WP_SHOTGUN;
	aqSnap.ps.weaponstate = WEAPON_READY;
	aqSnap.ps.origin[2] = -MINS_Z;
	aqSnap.ps.viewheight = DEFAULT_VIEWHEIGHT;
	aqSnap.ps.viewangles[YAW] = viewYaw;
	aqSnap.numEntities = 1;
	memset( es, 0, sizeof( *es ) );
	es->number = es->clientNum = 1;
	es->eType = ET_PLAYER;
	es->origin2[2] = DEFAULT_VIEWHEIGHT;
	cent->currentState = *es;
	cent->currentValid = qtrue;
	VectorSet( cent->lerpOrigin, AQ_RANGE, 0, -MINS_Z );
	cgs.clientinfo[0].infoValid = cgs.clientinfo[1].infoValid = qtrue;
	cg.predictedPlayerState = aqSnap.ps;
	CG_AutoMeleeInit();
	AQ_State( 0 );
}

/* a frame against the state given: the view at the hip at 4:3, the list built */
static void AQ_State( int which ) {
	vec3_t eye;
	cg.predictedPlayerState.weapon = which ? WP_KNIFE : WP_SHOTGUN;
	cg.predictedPlayerState.weaponstate = which == 1 ? WEAPON_RAISING : which == 2 ? WEAPON_FIRING : WEAPON_READY;
	cg.refdef.width = 640;
	cg.refdef.height = 480;
	cg.refdef.fov_y = atan2( 0.75f * tan( CG_FOV_DEFAULT * M_PI / 360.0f ), 1.0f ) * 360.0f / M_PI;
	cg.refdef.fov_x = CG_FOV_DEFAULT;
	VectorCopy( cg.predictedPlayerState.origin, eye );
	eye[2] += cg.predictedPlayerState.viewheight;
	VectorCopy( cg.predictedPlayerState.viewangles, cg.refdefViewAngles );
	CG_AutoMeleeView( eye, cg.refdefViewAngles );
	VectorCopy( eye, cg.refdef.vieworg );
	AnglesToAxis( cg.refdefViewAngles, cg.refdef.viewaxis );
	CG_AutoMeleeFrame();
}

/* cg_automelee.c's other calls: the knife's predicates, the world (empty:
 * everything in sight) and the killcam's gate */
int BG_ViewmodelWeapon( const playerState_t *ps ) {
	return ps->weapon == WP_KNIFE ? WP_SHOTGUN : ps->weapon;
}
qboolean BG_QuickActionInPlace( int weapon ) {
	return weapon == WP_KNIFE;
}
void CG_Trace( trace_t *result, const vec3_t start, const vec3_t mins, const vec3_t maxs, const vec3_t end,
	int skipNumber, int mask ) {
	memset( result, 0, sizeof( *result ) );
	result->fraction = 1.0f;
	result->entityNum = ENTITYNUM_NONE;
	VectorCopy( end, result->endpos );
}
qboolean CG_Killcam_Active( void ) {
	return qfalse;
}

/* q_shared.c's, which bg_lib.c needs: through the engine, as cg_main.c's */
void QDECL Com_Error( int level, const char *error, ... ) {
	va_list argptr;
	char text[1024];
	va_start( argptr, error );
	Q_vsnprintf( text, sizeof( text ), error, argptr );
	va_end( argptr );
	trap_Error( text );
}
void QDECL Com_Printf( const char *msg, ... ) {
	va_list argptr;
	char text[1024];
	va_start( argptr, msg );
	Q_vsnprintf( text, sizeof( text ), msg, argptr );
	va_end( argptr );
	trap_Print( text );
}
