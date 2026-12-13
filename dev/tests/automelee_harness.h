/* What the auto melee test's three translation units share
 * (automelee_test.c, automelee_client.c, automelee_cgame.c): the client and
 * the cgame cannot share a TU (client.h, cg_local.h), so each half is driven
 * through plain functions. */
#ifndef AUTOMELEE_HARNESS_H
#define AUTOMELEE_HARNESS_H

/* another player as the snapshot shows it */
typedef struct {
	int		number;		/* entity and client number */
	vec3_t	origin;		/* lerpOrigin */
	float	yaw;		/* lerpAngles' yaw */
	float	eye;		/* origin2[2]: the eye above the origin */
	int		team;
	int		eFlags;
	int		inSnapshot;	/* in the snapshot (currentValid) */
} amPlayer_t;

/* the client half (automelee_client.c) */
void AmClientInit( qboolean withCgame );
void AmClientBegin( int msec );
void AmClientCommand( const char *text );
void AmClientEnd( usercmd_t *cmd, int serverTime );
void AmClientSnap( int pmFlags, int snapFlags );
void AmClientSetWeapon( int weaponCommand );
float AmClientView( int axis );
void AmClientSetView( float pitch, float yaw );
void AmClientMouse( int dx );
void AmClientStick( int yaw );
float AmClientMouseYawScale( void );
qboolean AmClientPulling( void );
int AmClientCgameCalls( void );

/* the cgame half (automelee_cgame.c) */
void AmCgameInit( void );
void AmCgameFrame( const playerState_t *predicted, const amPlayer_t *players, int count );
void AmCgameView( float fov, int width, int height, qboolean thirdPerson );
void AmCgameGates( qboolean demo, qboolean killcam );
void AmCgameEnabled( int enabled );
int AmCgameFovDefault( void );
float AmCgameFovScaleInv( void );	/* 0.75 tan( cg_fov / 2 ) / tan( fovY / 2 ) of the view the harness set */
void AmCgameProjection( float *tanX, float *tanY );
/* the cvars' defaults, cg_local.h's */
int AmDefaultRange( void );
int AmDefaultLerp( void );
int AmDefaultRegionWidth( void );
int AmDefaultRegionHeight( void );
int AmDefaultRadius( void );

/* the world (automelee_test.c), as CG_Trace and pmove see it */
void AmWorldTrace( trace_t *t, const vec3_t start, const vec3_t mins, const vec3_t maxs, const vec3_t end, int mask );

#endif
