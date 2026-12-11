/* A bind's text as MW2's client, and ioquake3's, turns it into commands, and
 * the public binds the macro tests play.
 *
 * MW2 (iw4x.exe): the frame (0x47DCA0) runs the command buffer twice (0x47DF95,
 * 0x47DFD5) before it builds the frame's command. "wait" (0x4969F0) sets
 * cmd_wait, and the executor (0x6096B0) takes one off it at the top of each
 * line and stops that run (0x6096E0, 0x6097A2). So text after waits that add up
 * to S runs in buffer run S, counted from the run that read the bind's key, and
 * that run is in frame S / 2: the key is read by the frame's first run. A
 * +button is in the command of the frame it ran in, also when its -button ran
 * in that frame. A weapnext changes cgame's selection, which the frame's draw
 * hands to the client (0x4EB3B0) for the next frame's command (CL_FinishMove,
 * 0x5A66E0); a Y's cancel of equipment goes the same way (0x59D5F0-0x59D622,
 * 0x4EB3B5-0x4EB3C2, 0x5A677D-0x5A6785). A frame is no shorter than
 * 1000 / com_maxfps, whole milliseconds (0x47DD39-0x47DD3F, 0x47DD80-0x47DDB0):
 * 17 at the 57 the public binds are written for.
 *
 * ioquake3 has the same rules, and they are Peace's: Com_Frame runs
 * Cbuf_Execute twice before CL_Frame builds the command, Cmd_Wait_f and
 * Cbuf_Execute count the same way (a wait is only counted down while text is
 * waiting behind it), IN_KeyDown and CL_CmdButtons keep a press made and
 * released in one frame, and cgame's selection reaches the client at the draw
 * (trap_SetUserCmdValue). macro_client_test.c holds this player to the real
 * cmd.c, cl_keys.c, cl_input.c and cl_cgame.c, frame for frame.
 *
 * The lines are public IW4x binds, written by players for MW2 at
 * com_maxfps 57 (spasnac125 at 125). They are not a source for what MW2 does (its code is): they
 * are the inputs players press, and the tests check that those inputs land on
 * the commands the game's own tables give. Each has its text under MW2's
 * button names and under Peace's. dev/MACROS.md says what each is. */
#ifndef MACRO_PLAYER_H
#define MACRO_PLAYER_H

#define MACRO_MAXFPS	57
#define MACRO_MSEC	( 1000 / MACRO_MAXFPS )
#define MACRO_FORWARD	127	/* a held +forward's forwardmove */
#define MACRO_TEXT	512
#define MACRO_TOKENS	64
#define MACRO_YS	8

/* The buttons a bind can name: MW2's name and Peace's for each. */
typedef struct { const char *name; int bit; int forward; } macroButton_t;
static const macroButton_t macroButtons[] = {
	{ "attack", BUTTON_ATTACK, 0 },
	{ "usereload", BUTTON_USE_RELOAD, 0 },
	{ "reload", BUTTON_RELOAD, 0 },
	{ "melee", BUTTON_MELEE, 0 },
	{ "speed_throw", BUTTON_ADS, 0 }, { "ads", BUTTON_ADS, 0 },
	{ "breath_sprint", BUTTON_SPRINT, 0 }, { "sprint", BUTTON_SPRINT, 0 },
	{ "frag", BUTTON_LETHAL, 0 }, { "lethal", BUTTON_LETHAL, 0 },
	{ "smoke", BUTTON_TACTICAL, 0 }, { "tactical", BUTTON_TACTICAL, 0 },
	{ "forward", 0, 1 }
};
#define MACRO_BUTTONS ( (int)( sizeof( macroButtons ) / sizeof( macroButtons[0] ) ) )

typedef struct {
	char	text[MACRO_TEXT];
	char	*tok[MACRO_TOKENS];
	int	nTok, at;
	int	wait;		/* cmd_wait */
	int	firstRuns;	/* the buffer runs the text gets in the frame its key is read: 2, the frame's first run reads it */
	int	pressForward;	/* that frame's forwardmove if +forward ran in it (a bound key's first frame is a part of one) */
	int	waitIndex, waitDelta;	/* one wait made longer or shorter, for the frames either side of a line */
	int	nWaits;
	int	frame;		/* frames played */
	int	held, pressed;	/* buttons down, and those that went down this frame */
	int	forward, forwardDown, forwardUp;
	int	unknown;	/* a token the player does not know ran */
	void	( *weapnext )( void );
	int	yFrame[MACRO_YS], nY;	/* the frame each weapnext ran in */
	int	downFrame[32], upFrame[32];	/* by button bit: the first frame it went down in, the last it came up in */
	/* the wait each of those ran after (-1: none before it), to move it by a frame */
	int	yWait[MACRO_YS], downWait[32], upWait[32], forwardDownWait, forwardUpWait;
} macro_t;

static int Macro_BitIndex( int bit ) {
	int i;
	for ( i = 0; i < 32; i++ ) if ( bit == ( 1 << i ) ) return i;
	return 0;
}

/* The text split at its semicolons, as CL_ParseBinding and Cbuf_Execute split it. */
static void Macro_Begin( macro_t *m, const char *text, void ( *weapnext )( void ) ) {
	char *p, *end;
	int i;
	memset( m, 0, sizeof( *m ) );
	m->firstRuns = 2;
	m->pressForward = MACRO_FORWARD;
	m->waitIndex = -1;
	m->weapnext = weapnext;
	m->forwardDown = m->forwardUp = -1;
	m->forwardDownWait = m->forwardUpWait = -1;
	for ( i = 0; i < 32; i++ ) m->downFrame[i] = m->upFrame[i] = m->downWait[i] = m->upWait[i] = -1;
	if ( strlen( text ) >= sizeof( m->text ) ) { m->unknown = 1; return; }
	strcpy( m->text, text );
	for ( p = m->text; p; p = end ) {
		char *last;
		end = strchr( p, ';' );
		if ( end ) *end++ = 0;
		while ( *p == ' ' ) p++;
		last = p + strlen( p );
		while ( last > p && last[-1] == ' ' ) *--last = 0;
		if ( !*p ) continue;	/* an empty line runs nothing and takes no buffer run */
		if ( m->nTok == MACRO_TOKENS ) { m->unknown = 1; return; }
		m->tok[m->nTok++] = p;
	}
}

static int Macro_Over( const macro_t *m ) { return m->at >= m->nTok; }

/* One run of the command buffer (Cbuf_Execute; MW2's 0x6096B0). */
static void Macro_Run( macro_t *m ) {
	while ( m->at < m->nTok ) {
		char *t;
		int i;
		if ( m->wait > 0 ) { m->wait--; break; }
		t = m->tok[m->at++];
		if ( !strncmp( t, "wait", 4 ) && ( !t[4] || t[4] == ' ' ) ) {
			/* Cmd_Wait_f: no number is 1, and so is one below 0 */
			const char *arg = t + 4;
			int n;
			while ( *arg == ' ' ) arg++;
			n = *arg ? atoi( arg ) : 1;
			if ( n < 0 ) n = 1;
			if ( m->nWaits == m->waitIndex ) n += m->waitDelta;
			if ( n < 0 ) n = 0;
			m->nWaits++;
			m->wait = n;
			continue;
		}
		if ( !strcmp( t, "weapnext" ) ) {
			if ( m->nY < MACRO_YS ) { m->yWait[m->nY] = m->nWaits - 1; m->yFrame[m->nY++] = m->frame; } else m->unknown = 1;
			if ( m->weapnext ) m->weapnext();
			continue;
		}
		for ( i = 0; i < MACRO_BUTTONS; i++ ) if ( ( *t == '+' || *t == '-' ) && !strcmp( t + 1, macroButtons[i].name ) ) break;
		if ( i == MACRO_BUTTONS ) { m->unknown = 1; continue; }
		if ( macroButtons[i].forward ) {
			m->forward = *t == '+';
			if ( *t == '+' ) { if ( m->forwardDown < 0 ) { m->forwardDown = m->frame; m->forwardDownWait = m->nWaits - 1; } }
			else { m->forwardUp = m->frame; m->forwardUpWait = m->nWaits - 1; }
		} else if ( *t == '+' ) {
			int b = Macro_BitIndex( macroButtons[i].bit );
			m->held |= macroButtons[i].bit; m->pressed |= macroButtons[i].bit;
			if ( m->downFrame[b] < 0 ) { m->downFrame[b] = m->frame; m->downWait[b] = m->nWaits - 1; }
		} else {
			int b = Macro_BitIndex( macroButtons[i].bit );
			m->held &= ~macroButtons[i].bit;	/* typed, so it lets go whatever holds the button (IN_KeyUp) */
			m->upFrame[b] = m->frame; m->upWait[b] = m->nWaits - 1;
		}
	}
}

/* One client frame: the buffer's two runs, then what the frame's command
 * carries. A press let go in the frame it was made in is still in its command
 * (CL_CmdButtons); a +forward typed in a bind is the whole frame from the frame
 * it ran in, and nothing in the frame its -forward ran in (CL_KeyState). */
static void Macro_Frame( macro_t *m, int *buttons, int *forwardmove ) {
	int runs = m->frame == 0 ? m->firstRuns : 2;
	while ( runs-- > 0 ) Macro_Run( m );
	*buttons = m->held | m->pressed;
	m->pressed = 0;
	*forwardmove = !m->forward ? 0 : ( m->frame == 0 && m->forwardDown == 0 ) ? m->pressForward : MACRO_FORWARD;
	m->frame++;
}

/* ---- the public binds ---- */
typedef struct { const char *name, *mw2, *peace; } macroLine_t;
enum {
	L_SPASNAC, L_SPASMARANAC, L_SPASNACM, L_SPASRELOADNAC, L_SPASNAC125, L_3SPASNAC, L_SPASNACEQ,
	L_INTERNAC, L_INTERNACM, L_INTERRELOADNAC, L_INTERMARARNAC,
	L_INTERTITTY, L_SPASTITTY, L_INTERTITTYEQ, L_SPASTITTYEQ,
	L_SPASMNAC, L_INTERSKREE, L_SPASSNACYY, L_MONINAC,
	L_FAKESHOT, L_FAKE, L_ZOOMLOADTK,
	L_SHOTROLL, L_GLIDE, L_TACFLIP,
	L_COUNT
};
static const macroLine_t macroLines[L_COUNT] = {
	{ "spasnac",
		"+attack;-attack;wait 3;+reload;-reload;wait 26;weapnext",
		"+attack;-attack;wait 3;+reload;-reload;wait 26;weapnext" },
	{ "spasmaranac",
		"+attack;-attack;wait 3;+reload;-reload;wait 52;weapnext",
		"+attack;-attack;wait 3;+reload;-reload;wait 52;weapnext" },
	{ "spasnacm",
		"+attack;-attack;+usereload;-usereload;wait 55;weapnext",
		"+attack;-attack;+usereload;-usereload;wait 55;weapnext" },
	{ "spasreloadnac",
		"+attack;-attack;+usereload;-usereload;wait 38;weapnext",
		"+attack;-attack;+usereload;-usereload;wait 38;weapnext" },
	{ "spasnac125",	/* the one line written for com_maxfps 125 */
		"+attack;-attack;wait 5;+usereload;-usereload;wait 78;weapnext",
		"+attack;-attack;wait 5;+usereload;-usereload;wait 78;weapnext" },
	{ "3spasnac",
		"+attack;-attack;+usereload;-usereload;wait 180;weapnext",
		"+attack;-attack;+usereload;-usereload;wait 180;weapnext" },
	{ "spasnaceq",
		"+attack;-attack;wait 10;+usereload;-usereload;wait 30;+smoke;-smoke",
		"+attack;-attack;wait 10;+usereload;-usereload;wait 30;+tactical;-tactical" },
	{ "internac",
		"+attack;-attack;+usereload;-usereload;wait 37;weapnext",
		"+attack;-attack;+usereload;-usereload;wait 37;weapnext" },
	{ "internacm",
		"+attack;-attack;+usereload;-usereload;wait 72;weapnext",
		"+attack;-attack;+usereload;-usereload;wait 72;weapnext" },
	{ "interreloadnac",
		"+usereload;-usereload;wait 106;weapnext",
		"+usereload;-usereload;wait 106;weapnext" },
	{ "intermararnac",
		"+usereload;-usereload;wait 212;weapnext",
		"+usereload;-usereload;wait 212;weapnext" },
	{ "intertittynac",
		"weapnext;wait 10;weapnext;wait 72;weapnext;wait 3",
		"weapnext;wait 10;weapnext;wait 72;weapnext;wait 3" },
	{ "spastittynac",	/* Peace's name for it: its own is missing from the configs (the line after spasmaranac's) */
		"weapnext;wait 10;weapnext;+speed_throw;wait 55;weapnext;wait 3;-speed_throw",
		"weapnext;wait 10;weapnext;+ads;wait 55;weapnext;wait 3;-ads" },
	{ "intertittynaceq",
		"weapnext;wait 10;weapnext;wait 74;+smoke;-smoke",
		"weapnext;wait 10;weapnext;wait 74;+tactical;-tactical" },
	{ "spastittynaceq",
		"weapnext;wait 10;weapnext;+speed_throw;wait 56;-speed_throw;+smoke;-smoke",
		"weapnext;wait 10;weapnext;+ads;wait 56;-ads;+tactical;-tactical" },
	{ "spasmnac",
		"+speed_throw;weapnext;wait 5;weapnext;wait 53;+usereload;wait 1;+attack;wait 10;weapnext;-attack;-usereload;-speed_throw",
		"+ads;weapnext;wait 5;weapnext;wait 53;+usereload;wait 1;+attack;wait 10;weapnext;-attack;-usereload;-ads" },
	{ "interskree",
		"weapnext;wait 5;weapnext;+speed_throw;wait 69;weapnext;+usereload;weapnext;-usereload;wait 2;weapnext;wait 10;weapnext;-speed_throw",
		"weapnext;wait 5;weapnext;+ads;wait 69;weapnext;+usereload;weapnext;-usereload;wait 2;weapnext;wait 10;weapnext;-ads" },
	{ "spassnacyy",
		"weapnext;wait 5;weapnext;wait 52;+usereload;-usereload;wait 2;weapnext",
		"weapnext;wait 5;weapnext;wait 52;+usereload;-usereload;wait 2;weapnext" },
	{ "moninac",
		"+attack;-attack;wait 10;weapnext;wait 10;weapnext;wait 10;+usereload;-usereload",
		"+attack;-attack;wait 10;weapnext;wait 10;weapnext;wait 10;+usereload;-usereload" },
	{ "fakeshot",	/* its start: the configs' copies are cut short after it */
		"+usereload;wait 1;-usereload;wait 2;+attack;-attack",
		"+usereload;wait 1;-usereload;wait 2;+attack;-attack" },
	{ "fake",
		"+usereload;wait 2;+attack;wait 1;-attack;-usereload;wait 20;weapnext;wait 20;weapnext",
		"+usereload;wait 2;+attack;wait 1;-attack;-usereload;wait 20;weapnext;wait 20;weapnext" },
	{ "zoomloadtk",
		"-speed_throw;+frag;wait 2;weapnext;wait 7;-frag;+speed_throw;wait 20;+usereload;wait 5;-usereload;wait 33;-speed_throw",
		"-ads;+lethal;wait 2;weapnext;wait 7;-lethal;+ads;wait 20;+usereload;wait 5;-usereload;wait 33;-ads" },
	{ "shotroll",
		"+attack;-attack;wait 2;+usereload;-usereload;wait 37;weapnext;wait 4;+forward;wait 2;+breath_sprint;wait 15;weapnext;wait 10;weapnext;wait 2;-forward;-breath_sprint",
		"+attack;-attack;wait 2;+usereload;-usereload;wait 37;weapnext;wait 4;+forward;wait 2;+sprint;wait 15;weapnext;wait 10;weapnext;wait 2;-forward;-sprint" },
	{ "glide",
		"+forward;wait 2;+breath_sprint;wait 10;weapnext;wait 5;weapnext;wait 2;-forward;-breath_sprint",
		"+forward;wait 2;+sprint;wait 10;weapnext;wait 5;weapnext;wait 2;-forward;-sprint" },
	{ "Tacflip",
		"+forward;+breath_sprint;weapnext;wait 5;-forward;-breath_sprint;weapnext",
		"+forward;+sprint;weapnext;wait 5;-forward;-sprint;weapnext" }
};

#endif
