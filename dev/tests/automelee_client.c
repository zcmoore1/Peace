/* The client half of the auto melee test (automelee_test.c): the real
 * cl_input.c (CL_CreateNewCommands, CL_CreateCmd, CL_AutoMelee, the mouse and
 * the pad's look, CL_SetAutoMelee), cmd.c's buffer and cvar.c, as
 * run-stanceinput.sh links them. Its CG_AUTO_MELEE call reaches the real
 * cg_automelee.c in the cgame half (automelee_cgame.c), whose
 * trap_SetAutoMelee comes back to the real CL_SetAutoMelee here. Its own TU:
 * client.h and cg_local.h cannot share one. */
#include "../../code/client/client.h"

void CL_InitInput( void );
void CL_CreateNewCommands( void );

clientActive_t cl;
clientConnection_t clc;
clientStatic_t cls;
int com_frameTime;
static cvar_t zero, one = { .value = 1.0f, .integer = 1 }, yawScale = { .value = 0.022f };
static cvar_t yawAxis = { .value = 0.0f, .integer = 0 }, pitchAxis = { .value = 1.0f, .integer = 1 };
cvar_t *cl_freelook = &one, *cl_sensitivity = &one, *cl_mouseAccel = &zero, *cl_mouseAccelStyle = &zero,
	*cl_mouseAccelOffset = &zero, *cl_showMouseRate = &zero, *m_pitch = &yawScale, *m_yaw = &yawScale,
	*m_forward = &zero, *m_side = &zero, *m_filter = &zero, *j_pitch = &one, *j_yaw = &one,
	*j_forward = &zero, *j_side = &zero, *j_up = &zero, *j_pitch_axis = &pitchAxis, *j_yaw_axis = &yawAxis,
	*j_forward_axis = &zero, *j_side_axis = &zero, *j_up_axis = &zero, *cl_debugMove, *cl_nodelta,
	*com_cl_running, *com_sv_running, *con_autochat = &zero;
static char fakeCgame;	/* vm_t is opaque here: only its address is compared */
vm_t *cgvm, *uivm;
int g_console_field_width = 78;
qboolean com_errorEntered;
static int cgameCalls;

#ifdef ZONE_DEBUG
void *Z_MallocDebug( int size, char *label, char *file, int line ) { (void)label; (void)file; (void)line; return calloc( 1, size ); }
void *S_MallocDebug( int size, char *label, char *file, int line ) { (void)label; (void)file; (void)line; return calloc( 1, size ); }
#else
void *Z_Malloc( int size ) { return calloc( 1, size ); }
void *S_Malloc( int size ) { return calloc( 1, size ); }
#endif
void Z_Free( void *p ) { free( p ); }
char *CopyString( const char *in ) { char *out = malloc( strlen( in ) + 1 ); strcpy( out, in ); return out; }
void SCR_DebugGraph( float value ) { (void)value; }
qboolean CL_GameCommand( void ) { return qfalse; }
qboolean SV_GameCommand( void ) { return qfalse; }
qboolean UI_GameCommand( void ) { return qfalse; }
void CL_ForwardCommandToServer( const char *string ) { (void)string; abort(); }
void Con_ToggleConsole_f( void ) { }
void Con_Bottom( void ) { } void Con_Top( void ) { } void Con_PageDown( void ) { } void Con_PageUp( void ) { }
void CL_Disconnect_f( void ) { abort(); }
void CL_AddReliableCommand( const char *cmd, qboolean isDisconnectCmd ) { (void)cmd; (void)isDisconnectCmd; abort(); }
void S_StopAllSounds( void ) { }
void SCR_UpdateScreen( void ) { }
void Field_Clear( field_t *edit ) { memset( edit, 0, sizeof( *edit ) ); }
void Field_AutoComplete( field_t *edit ) { (void)edit; }
char *Sys_GetClipboardData( void ) { return NULL; }
fileHandle_t FS_FOpenFileWrite_HomeState( const char *path ) { (void)path; return 0; }
int FS_Write( const void *buffer, int len, fileHandle_t f ) { (void)buffer; (void)f; return len; }
void FS_FCloseFile( fileHandle_t f ) { (void)f; }

/* the cgame's vmMain, for the one export this client asks: CG_AUTO_MELEE */
void AmCgameAutoMelee( int buttons, int frameMsec );
intptr_t QDECL VM_Call( vm_t *vm, int callNum, ... ) {
	va_list a;
	int buttons, msec;
	if ( vm != cgvm || callNum != CG_AUTO_MELEE ) {
		abort();
	}
	va_start( a, callNum );
	buttons = va_arg( a, int );
	msec = va_arg( a, int );
	va_end( a );
	cgameCalls++;
	AmCgameAutoMelee( buttons, msec );
	return 0;
}
/* the cgame's trap_SetAutoMelee, as CL_CgameSystemCalls hands it on */
void AmClientSetAutoMelee( float pitch, float yaw, int chargeYaw, int chargeDist, int pulling ) {
	CL_SetAutoMelee( pitch, yaw, chargeYaw, chargeDist, pulling != 0 );
}

/* ---- what the test drives ---- */
void AmClientInit( qboolean withCgame ) {
	static qboolean once;
	extern cvar_t *cl_run, *cl_yawspeed, *cl_pitchspeed, *cl_anglespeedkey;
	if ( !once ) {
		Cbuf_Init();
		cl_run = Cvar_Get( "cl_run", "1", 0 );
		cl_yawspeed = cl_pitchspeed = cl_anglespeedkey = &zero;
		CL_InitInput();
		once = qtrue;
	}
	Cbuf_AddText( "-melee\n-ads\n-attack\n" );
	Cbuf_Execute();
	memset( &cl, 0, sizeof( cl ) );	/* CL_ClearState's memset */
	cl.cgameSensitivity = 1.0f;
	clc.state = CA_ACTIVE;
	cgvm = withCgame ? (vm_t *)&fakeCgame : NULL;
	com_frameTime += 1000;
	cls.frametime = 0;
	cgameCalls = 0;
}
/* a frame: its time, then the caller's console commands and input, then its command */
void AmClientBegin( int msec ) { com_frameTime += msec; cls.frametime = msec; }
void AmClientCommand( const char *text ) { Cbuf_AddText( text ); Cbuf_AddText( "\n" ); }
void AmClientEnd( usercmd_t *cmd, int serverTime ) {
	Cbuf_Execute();
	cl.serverTime = serverTime;
	CL_CreateNewCommands();
	*cmd = cl.cmds[cl.cmdNumber & CMD_MASK];
}
/* the last snapshot as the client holds it (CL_CreateCmd reads pm_flags and snapFlags) */
void AmClientSnap( int pmFlags, int snapFlags ) { cl.snap.ps.pm_flags = pmFlags; cl.snap.snapFlags = snapFlags; }
/* cgame's trap_SetUserCmdValue: the selection each command carries */
void AmClientSetWeapon( int weaponCommand ) { cl.cgameUserCmdValue = weaponCommand; }
float AmClientView( int axis ) { return cl.viewangles[axis]; }
void AmClientSetView( float pitch, float yaw ) { cl.viewangles[PITCH] = pitch; cl.viewangles[YAW] = yaw; }
void AmClientMouse( int dx ) { cl.mouseDx[cl.mouseIndex] += dx; }
void AmClientStick( int yaw ) { cl.joystickAxis[yawAxis.integer] = yaw; }
float AmClientMouseYawScale( void ) { return yawScale.value; }
qboolean AmClientPulling( void ) { return cl.autoMeleePulling; }
int AmClientCgameCalls( void ) { return cgameCalls; }
/* the player's commands, as CL_GetUserCmd answers them, for prediction */
int AmClientCmdNumber( void ) { return cl.cmdNumber; }
qboolean AmClientGetCmd( int n, usercmd_t *cmd ) {
	if ( n > cl.cmdNumber || n <= cl.cmdNumber - CMD_BACKUP ) {
		return qfalse;
	}
	*cmd = cl.cmds[n & CMD_MASK];
	return qtrue;
}
