/* The bind player (macro_player.h) held to the real client.
 *
 * macro_test.c plays the public binds through macro_player.h's reading of how
 * a bind's text becomes commands. This holds that reading to the code it
 * describes: the real command buffer, its wait and vstr (cmd.c), the real key
 * path (cl_keys.c: CL_KeyEvent, CL_ParseBinding), the real button commands and
 * command builder (cl_input.c: IN_KeyDown, IN_KeyUp, CL_KeyState,
 * CL_CmdButtons, CL_KeyMove, CL_FinishMove) and the real hand-over of cgame's
 * selection and Y press (cl_cgame.c: CL_SetUserCmdValue). Only the rest of the
 * engine is stubbed.
 *
 * A frame is Com_Frame's: IN_Frame queues the frame's key events and the first
 * Com_EventLoop reads them; Cbuf_Execute; the server's frame; Com_EventLoop
 * and Cbuf_Execute again; then CL_Frame builds the frame's command
 * (CL_SendCmd) and, after it, draws (SCR_UpdateScreen), where cgame hands the
 * client its selection. weapnext is cgame's command: here it is a recorder,
 * and the draw hands over how many have run, so a command's weapon says which
 * weapnexts it has seen.
 *
 * Checked: every public line, typed and through a key bound to "vstr <name>"
 * (as the public configs bind them), is frame for frame the player's commands:
 * the buttons, the stick, the frame each weapnext ran in and the command its
 * selection is first in; the forms of wait; a wait left at a line's end, which
 * holds back the next text; a line bound to the key itself, whose +forward is
 * a part of the key's own frame and whose +buttons the key's release lets go;
 * and the Y press cgame hands over, in the next command and no other. */
#include "../../code/client/client.h"
#include "macro_player.h"

void CL_InitInput( void );
void CL_CreateNewCommands( void );
void CL_SetUserCmdValue( int userCmdValue, float sensitivityScale, float aimFraction );	/* cl_cgame.c's */
void Cmd_Wait_f( void );
void Cmd_Vstr_f( void );
void Cvar_Set_f( void );
void Key_Bind_f( void );
extern kbutton_t in_left, in_right, in_forward, in_back, in_lookup, in_lookdown, in_moveleft, in_moveright,
	in_strafe, in_speed, in_up, in_down, in_jump, in_buttons[32];
extern int cmd_wait;

clientActive_t cl;
clientConnection_t clc;
clientStatic_t cls;
int com_frameTime;
static cvar_t zero;
cvar_t *cl_freelook = &zero, *cl_sensitivity = &zero, *cl_mouseAccel = &zero, *cl_mouseAccelStyle = &zero,
	*cl_mouseAccelOffset = &zero, *cl_showMouseRate = &zero, *m_pitch = &zero, *m_yaw = &zero,
	*m_forward = &zero, *m_side = &zero, *m_filter = &zero, *j_pitch = &zero, *j_yaw = &zero,
	*j_forward = &zero, *j_side = &zero, *j_up = &zero, *j_pitch_axis = &zero, *j_yaw_axis = &zero,
	*j_forward_axis = &zero, *j_side_axis = &zero, *j_up_axis = &zero, *cl_debugMove, *cl_nodelta,
	*com_cl_running, *com_sv_running;

static int checks;
static const char *where = "";
#define CHECK(x) do { checks++; if (!(x)) { fprintf( stderr, "FAIL line %d (%s): %s\n", __LINE__, where, #x ); exit( 1 ); } } while (0)

/* ---- the rest of the engine (stance_input_test.c's) ---- */
void QDECL Com_Printf( const char *fmt, ... ) { (void)fmt; }
void QDECL Com_DPrintf( const char *fmt, ... ) { (void)fmt; }
void QDECL Com_Error( int code, const char *fmt, ... ) {
	va_list a; (void)code; va_start( a, fmt ); vfprintf( stderr, fmt, a ); va_end( a ); exit( 1 );
}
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
/* a command the client does not have goes to cgame (cl_cgame.c's
 * CL_GameCommand: no cgame is loaded here), then to the server */
static int unknownCommands;
qboolean SV_GameCommand( void ) { return qfalse; }
qboolean UI_GameCommand( void ) { return qfalse; }
void CL_ForwardCommandToServer( const char *string ) { (void)string; unknownCommands++; }
vm_t *cgvm, *uivm;
int g_console_field_width = 78;
cvar_t *con_autochat = &zero;
qboolean com_errorEntered;
intptr_t QDECL VM_Call( vm_t *vm, int callNum, ... ) { (void)vm; (void)callNum; return 0; }
void Con_ToggleConsole_f( void ) { Key_SetCatcher( Key_GetCatcher() ^ KEYCATCH_CONSOLE ); }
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

/* ---- the frame ---- */
#define KEY	K_F6
/* every button a bind can name */
#define BIND_BITS ( BUTTON_ATTACK | BUTTON_USE_RELOAD | BUTTON_RELOAD | BUTTON_MELEE | BUTTON_ADS | BUTTON_SPRINT | \
	BUTTON_LETHAL | BUTTON_TACTICAL )
static int frame;			/* frames played */
static int yFrames[MACRO_YS], nY;	/* the frame each weapnext ran in */
static int press;			/* the next draw hands cgame's Y press over with the selection */
static usercmd_t lastCmd;

static void Y_f( void ) { CHECK( nY < MACRO_YS ); yFrames[nY++] = frame; }

static void Reset( void ) {
	int i;
	for ( i = 0; i < 64; i++ ) { cmd_wait = 0; Cbuf_Execute(); }	/* nothing left of the last text */
	memset( &cl, 0, sizeof( cl ) );	/* CL_ClearState's memset */
	memset( in_buttons, 0, sizeof( kbutton_t ) * 32 );
	memset( &in_left, 0, sizeof( kbutton_t ) ); memset( &in_right, 0, sizeof( kbutton_t ) );
	memset( &in_forward, 0, sizeof( kbutton_t ) ); memset( &in_back, 0, sizeof( kbutton_t ) );
	memset( &in_lookup, 0, sizeof( kbutton_t ) ); memset( &in_lookdown, 0, sizeof( kbutton_t ) );
	memset( &in_moveleft, 0, sizeof( kbutton_t ) ); memset( &in_moveright, 0, sizeof( kbutton_t ) );
	memset( &in_strafe, 0, sizeof( kbutton_t ) ); memset( &in_speed, 0, sizeof( kbutton_t ) );
	memset( &in_up, 0, sizeof( kbutton_t ) ); memset( &in_down, 0, sizeof( kbutton_t ) ); memset( &in_jump, 0, sizeof( kbutton_t ) );
	Key_SetCatcher( 0 );
	Key_SetBinding( KEY, "" );
	clc.state = CA_ACTIVE;
	com_frameTime += 1000;	/* a fresh time, well clear of the last test */
	CL_CreateNewCommands();
	frame = 0; nY = 0; press = 0; unknownCommands = 0;
}
/* the next frame starts: its time; then the caller's events for it */
static void Begin( void ) { com_frameTime += MACRO_MSEC; }
/* the buffer's two runs, the frame's command, then the draw */
static void End( void ) {
	Cbuf_Execute();
	Cbuf_Execute();
	CL_CreateNewCommands();
	lastCmd = cl.cmds[cl.cmdNumber & CMD_MASK];
	CL_SetUserCmdValue( nY | ( press ? USERCMD_VALUE_SWAP_PRESS : 0 ), 1.0f, 0.0f );
	press = 0;
	frame++;
}
static void Run( const char *text ) { Cbuf_AddText( text ); Cbuf_AddText( "\n" ); }
/* a key event some milliseconds before the time its frame's event loop ends on */
static void Press( int key, int before ) { CL_KeyEvent( key, qtrue, com_frameTime - before ); }
static void Release( int key, int before ) { CL_KeyEvent( key, qfalse, com_frameTime - before ); }

/* The player's next frame beside the frame the client just built. */
static void Same( macro_t *m ) {
	int b, f, i, seen;
	Macro_Frame( m, &b, &f );
	CHECK( m->frame == frame && !m->unknown );
	CHECK( ( lastCmd.buttons & BIND_BITS ) == b );
	CHECK( !( lastCmd.buttons & ~( BIND_BITS | BUTTON_ANY ) ) );	/* and nothing else, bar "a key is down" */
	CHECK( lastCmd.forwardmove == f && !lastCmd.rightmove && !lastCmd.upmove );
	CHECK( nY == m->nY );
	for ( i = 0, seen = 0; i < nY; i++ ) {
		CHECK( yFrames[i] == m->yFrame[i] );
		if ( m->yFrame[i] < frame - 1 ) seen++;	/* handed over at an earlier frame's draw */
	}
	CHECK( lastCmd.weapon == seen );
}

/* ---- 1. the public lines ---- */
enum { TYPED, VSTR, HOWS };
static void TestLines( void ) {
	int i, how, k;
	for ( i = 0; i < L_COUNT; i++ ) for ( how = 0; how < HOWS; how++ ) {
		macro_t m;
		int tail = 4;
		where = macroLines[i].name;
		Reset();
		Macro_Begin( &m, macroLines[i].mw2, NULL );
		if ( how == VSTR ) {
			Cvar_Set( "macro", macroLines[i].peace );	/* set macro "<line>"; bind F6 "vstr macro" */
			Key_SetBinding( KEY, "vstr macro" );
		}
		for ( k = 0; !Macro_Over( &m ) || tail-- > 0; k++ ) {
			CHECK( k < 400 );
			Begin();
			if ( k == 0 ) { if ( how == TYPED ) Run( macroLines[i].peace ); else Press( KEY, 5 ); }
			if ( k == 3 && how == VSTR ) Release( KEY, 9 );	/* the key's release runs nothing */
			End();
			Same( &m );
		}
		CHECK( !unknownCommands && m.nTok > 0 );
		if ( how == VSTR ) Release( KEY, 0 );
	}
	where = "";
}

/* ---- 2. wait ---- */
static void TestWaits( void ) {
	macro_t m;
	char text[128];
	int s, k;
	where = "wait";
	/* text behind waits that add up to S runs in buffer run S: frame S / 2 */
	for ( s = 0; s <= 9; s++ ) {
		sprintf( text, "wait %d;+attack;-attack", s );
		Reset();
		Macro_Begin( &m, text, NULL );
		for ( k = 0; k < s / 2 + 3; k++ ) {
			Begin();
			if ( k == 0 ) Run( text );
			End();
			CHECK( ( ( lastCmd.buttons & BUTTON_ATTACK ) != 0 ) == ( k == s / 2 ) );
			Same( &m );
		}
	}
	/* no number is 1, 0 is none, one below 0 is 1 */
	Reset();
	strcpy( text, "wait;wait 0;wait -4;wait 2;weapnext;+usereload;wait 3;-usereload" );
	Macro_Begin( &m, text, NULL );
	for ( k = 0; k < 8; k++ ) {
		Begin();
		if ( k == 0 ) Run( text );
		End();
		Same( &m );
	}
	CHECK( nY == 1 && yFrames[0] == 2 && !unknownCommands );
	/* A wait is only counted down while text is waiting behind it: one left at a
	 * line's end stays, and holds back whatever text comes next by its runs. */
	Reset();
	Begin(); Run( "weapnext;wait 3" ); End();
	CHECK( nY == 1 && cmd_wait == 3 );
	for ( k = 0; k < 5; k++ ) { Begin(); End(); CHECK( cmd_wait == 3 ); }
	Begin(); Run( "+attack;-attack" ); End();
	CHECK( !( lastCmd.buttons & BUTTON_ATTACK ) && cmd_wait == 1 );	/* this frame's two runs took two of the three */
	Begin(); End();
	CHECK( ( lastCmd.buttons & BUTTON_ATTACK ) && cmd_wait == 0 );	/* the third, then the text: a frame late */
	Begin(); End();
	CHECK( !( lastCmd.buttons & BUTTON_ATTACK ) && !unknownCommands );
	where = "";
}

/* ---- 3. a line bound to the key itself ----
 * CL_ParseBinding gives each +button of the line the key and the event's time,
 * so its +forward counts only the part of the key's own frame it was down for
 * (CL_KeyState), where a typed one, or one run through vstr, is the whole
 * frame. The key's release sends each of those buttons its -button, but into
 * the same buffer: let go while the line waits, they wait behind the line's
 * own releases, and let go after it there is nothing left for them to let go.
 * So whenever the key comes up, the line's frames are the player's but for
 * that first frame's stick. */
static void TestDirectBind( void ) {
	static const int parts[] = { 0, 8, MACRO_MSEC - 3, MACRO_MSEC - 2, MACRO_MSEC - 1 };
	const char *mw2 = macroLines[L_TACFLIP].mw2, *peace = macroLines[L_TACFLIP].peace;
	macro_t m;
	int p, up, k, least = 0;
	where = "a direct bind";
	for ( p = 0; p < (int)ARRAY_LEN( parts ); p++ ) for ( up = 0; up < 5; up++ ) {
		/* CL_KeyMove's product, truncated */
		int first = (int)( MACRO_FORWARD * ( (float)parts[p] / MACRO_MSEC ) );
		int tail = 4, released = 0;
		Reset();
		Key_SetBinding( KEY, peace );
		Macro_Begin( &m, mw2, NULL );
		m.pressForward = first;
		for ( k = 0; !Macro_Over( &m ) || tail-- > 0; k++ ) {
			Begin();
			if ( k == 0 ) Press( KEY, parts[p] );
			if ( k == up ) { Release( KEY, up == 0 ? 0 : 6 ); released = 1; }	/* in the key's own frame, while the line waits, after it */
			End();
			if ( k == 0 ) CHECK( lastCmd.forwardmove == first && ( lastCmd.buttons & BUTTON_SPRINT ) );
			Same( &m );
		}
		CHECK( released && nY == 2 && yFrames[0] == 0 && !unknownCommands );
		Begin(); End();
		CHECK( !( lastCmd.buttons & BIND_BITS ) && !lastCmd.forwardmove );
		if ( up == 0 && first > BG_SPRINT_FORWARD_MINIMUM ) least++;
	}
	/* only a key that went down in the first milliseconds of its frame pushes past the sprint's least in it */
	CHECK( least > 0 && least < (int)ARRAY_LEN( parts ) );
	where = "";
}

/* ---- 4. cgame's Y press ----
 * The draw hands it over with the selection (CL_SetUserCmdValue), and the next
 * command carries it, once (CL_FinishMove). No client command presses it. */
static void TestSwapPress( void ) {
	int k;
	where = "the Y press";
	Reset();
	Begin(); End();
	CHECK( !( lastCmd.buttons & BUTTON_WEAPON_SWAP ) && lastCmd.weapon == 0 );
	Begin(); Run( "weapnext" ); press = 1; End();	/* the Y's own frame: its command was built before the draw */
	CHECK( !( lastCmd.buttons & BUTTON_WEAPON_SWAP ) && lastCmd.weapon == 0 && cl.cgameUserCmdValue == 1 );
	Begin(); End();
	CHECK( ( lastCmd.buttons & BUTTON_WEAPON_SWAP ) && lastCmd.weapon == 1 );
	for ( k = 0; k < 4; k++ ) { Begin(); End(); CHECK( !( lastCmd.buttons & BUTTON_WEAPON_SWAP ) && lastCmd.weapon == 1 ); }
	/* a draw that comes again before a command is built keeps it */
	CL_SetUserCmdValue( 2 | USERCMD_VALUE_SWAP_PRESS, 1.0f, 0.0f );
	CL_SetUserCmdValue( 2, 1.0f, 0.0f );
	CHECK( cl.cgameUserCmdValue == 2 );
	nY = 2;
	Begin(); End();
	CHECK( ( lastCmd.buttons & BUTTON_WEAPON_SWAP ) && lastCmd.weapon == 2 );
	Begin(); End();
	CHECK( !( lastCmd.buttons & BUTTON_WEAPON_SWAP ) && lastCmd.weapon == 2 );
	/* the selection alone, whatever it is, presses nothing */
	CL_SetUserCmdValue( 0xff, 1.0f, 0.0f );
	Begin(); nY = 0xff; End();
	CHECK( !( lastCmd.buttons & BUTTON_WEAPON_SWAP ) && lastCmd.weapon == 0xff && !unknownCommands );
	/* the console command that used to press it is gone */
	Begin(); Run( "_peaceWeaponSwap" ); nY = 0; End();
	CHECK( unknownCommands == 1 );
	Begin(); End();
	CHECK( !( lastCmd.buttons & BUTTON_WEAPON_SWAP ) );
	where = "";
}

/* ---- 5. the shipped config ----
 * assets/baseq3/peace-macros.cfg through the real console, as exec runs a file:
 * its text put in the buffer and executed, with the real set and bind and the
 * buffer's own reading of quotes, semicolons and comments. After it the frame
 * rate is the one the lines count in; every public line is whole in a variable
 * of its own name; nothing in the file was a command the client does not have;
 * each class variable, run through vstr, leaves its loadout in peace_loadout;
 * and each key the file binds plays its line, frame for frame the player's. */
#define CFG_PATH	"assets/baseq3/peace-macros.cfg"
#define CFG_KEYS	16
static int echoes;
static void Echo_f( void ) { echoes++; }
static void TestShippedConfig( void ) {
	static const char set[] = "set peace_loadout ";
	static char text[32768];
	char bindings[CFG_KEYS][64], *at;
	int keys[CFG_KEYS], nKeys = 0, n, i, key, classes = 0;
	FILE *f = fopen( CFG_PATH, "rb" );
	where = "the shipped config";
	CHECK( f != NULL );
	n = (int)fread( text, 1, sizeof( text ) - 1, f );
	fclose( f );
	CHECK( n > 0 && n < (int)sizeof( text ) - 1 );
	text[n] = 0;
	Reset();
	echoes = 0;
	Cbuf_AddText( text );	/* Cmd_Exec_f */
	Cbuf_AddText( "\n" );
	Cbuf_Execute();
	CHECK( !unknownCommands && !cmd_wait && echoes > 0 && nY == 0 );
	CHECK( Cvar_VariableIntegerValue( "com_maxfps" ) == MACRO_MAXFPS );
	for ( i = 0; i < L_COUNT; i++ ) {
		where = macroLines[i].name;
		CHECK( !strcmp( Cvar_VariableString( macroLines[i].name ), macroLines[i].peace ) );
	}
	where = "the shipped config";
	/* its classes */
	for ( at = text; ( at = strstr( at, "set class_" ) ) != NULL; ) {
		char name[64], run[80];
		const char *value;
		for ( i = 0, at += 4; i < (int)sizeof( name ) - 1 && *at && *at != ' '; i++ ) name[i] = *at++;
		name[i] = 0;
		value = Cvar_VariableString( name );
		CHECK( !strncmp( value, set, sizeof( set ) - 1 ) && value[sizeof( set ) - 1] );
		Cvar_Set( "peace_loadout", "" );
		Com_sprintf( run, sizeof( run ), "vstr %s", name );
		Begin(); Run( run ); End();
		CHECK( !strcmp( Cvar_VariableString( "peace_loadout" ), value + sizeof( set ) - 1 ) && !unknownCommands );
		classes++;
	}
	CHECK( classes > 0 );
	/* its keys */
	for ( key = 0; key < MAX_KEYS; key++ ) {
		const char *b = Key_GetBinding( key );
		if ( !b || !b[0] ) continue;
		CHECK( nKeys < CFG_KEYS && strlen( b ) < sizeof( bindings[0] ) );
		keys[nKeys] = key;
		strcpy( bindings[nKeys++], b );
	}
	CHECK( nKeys > 0 );
	for ( n = 0; n < nKeys; n++ ) {
		macro_t m;
		int k, tail = 4, line;
		where = "the shipped config";
		CHECK( !strncmp( bindings[n], "vstr ", 5 ) );
		for ( line = 0; line < L_COUNT; line++ ) if ( !Q_stricmp( bindings[n] + 5, macroLines[line].name ) ) break;
		CHECK( line < L_COUNT );
		where = macroLines[line].name;
		Reset();
		Key_SetBinding( keys[n], bindings[n] );
		Macro_Begin( &m, macroLines[line].mw2, NULL );
		for ( k = 0; !Macro_Over( &m ) || tail-- > 0; k++ ) {
			CHECK( k < 400 );
			Begin();
			if ( k == 0 ) Press( keys[n], 5 );
			if ( k == 3 ) Release( keys[n], 9 );
			End();
			Same( &m );
		}
		CHECK( !unknownCommands && m.nTok > 0 );
		Key_SetBinding( keys[n], "" );
	}
	where = "";
}

int main( void ) {
	extern cvar_t *cl_run, *cl_yawspeed, *cl_pitchspeed, *cl_anglespeedkey;
	Cbuf_Init();
	Cmd_AddCommand( "vstr", Cmd_Vstr_f );	/* Cmd_Init's two, as it adds them; the rest of it reads files */
	Cmd_AddCommand( "wait", Cmd_Wait_f );
	Cmd_AddCommand( "echo", Echo_f );	/* Cmd_Init's echo prints; here it is counted */
	Cmd_AddCommand( "set", Cvar_Set_f );	/* Cvar_Init's */
	Cmd_AddCommand( "bind", Key_Bind_f );	/* CL_InitKeyCommands' */
	cl_run = Cvar_Get( "cl_run", "1", 0 );	/* cl_main.c's, which CL_KeyMove and CL_AdjustAngles read */
	cl_yawspeed = cl_pitchspeed = cl_anglespeedkey = &zero;
	CL_InitInput();
	Cmd_AddCommand( "weapnext", Y_f );
	TestLines();
	TestWaits();
	TestDirectBind();
	TestSwapPress();
	TestShippedConfig();
	printf( "PASS: the bind player against the real client (%d checks, %d ms frames)\n", checks, MACRO_MSEC );
	return 0;
}
