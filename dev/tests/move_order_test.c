/* MW2's order, through the real Pmove: the sprint and the aim are decided
 * before the stance and the move (PmoveSingle 0x5743E0: the aim 0x574A20, the
 * sprint 0x574A26, PM_CheckDuck 0x574A39, the ground 0x574A44, the walk
 * 0x574B38, the air 0x574B45), from what the last command left and this
 * command's buttons and moves, so the command that starts or ends either
 * already moves with what it decided. At 8, 16 and 33ms commands, every speed
 * is MW2's walk arithmetic on the code's own numbers (BG_PLAYER_SPEED, the
 * class's and the gun's scales, BG_SPRINT_SPEED_SCALE, BG_ADS_SPEED_SCALE,
 * pm_accelerate, pm_friction, pm_stopspeed), rounded as the engine snaps.
 * Built on the loadout suite's flat floor and open air (loadout_test.c), with
 * the real codec for the prediction replay. The stance's half is
 * stance_test.c's TestSprintStanceOrder; the ladder's and the jump's on real
 * collision are ladder_test.c's TestLadderEndsSprint and TestJumpSprint. */
#define main LoadoutTests
#include "loadout_test.c"
#undef main
#include "../../code/qcommon/qcommon.h"

cvar_t *cl_shownet;

static const int rates[] = { 8, 16, 33 };

/* MW2's ground command on a straight line, PM_Friction then PM_Accelerate:
 * the friction cuts a speed v by at least stopspeed's share (nothing under
 * 1), then the push toward the wish is at least as hard as at stopspeed and
 * never past the wish; the engine snaps the result. */
static float Ground(float v, float wish, float accel, float dt) {
 const float control=v<pm_stopspeed ? pm_stopspeed : v;
 const float push=accel*dt*(wish<pm_stopspeed ? pm_stopspeed : wish);
 v=v<1 ? 0 : v-control*pm_friction*dt;
 if(v<0) v=0;
 if(v<wish) v=v+push>wish ? wish : v+push;
 return rintf(v);
}
static int Sprinting(void) { return (ps.pm_flags&PMF_SPRINTING)!=0; }
static int Aimed(void) { return (ps.pm_flags&PMF_ADS)!=0; }
/* run on the flat floor to a steady speed: forward held for two seconds, with
 * the buttons of its first command and those of the rest */
static void Run2s(int first, int rest, int m) {
 int t;
 for(t=0;t<2000;t+=m) FlatMove(127,0,0,t ? rest : first,m);
}
/* the walk's speeds for the gun in hand and the class (PM_WalkScale) */
static float walk, sprint, aim;
static void Speeds(void) {
 walk=BG_PLAYER_SPEED*BG_MoveClassScale(&ps);
 sprint=walk*BG_SPRINT_SPEED_SCALE;
 aim=walk*BG_ADS_SPEED_SCALE*BG_WeaponAdsMoveScale(ps.weapon);
}

/* The command that starts or ends a sprint or an aim moves with what it
 * decided: from rest one push at the new wish (the aim's under stopspeed, so
 * the floor's); from a steady run the friction's cut, then the new wish's
 * push. The sprint is ended by a fresh press (the latch), by the aim button
 * (the sprint reads the button first, MW2's 0xCF35 holds 0x800; aim refuses a
 * sprint still on, so it is aimed on that command), and by its time running
 * out (ceil(BG_SPRINT_TIME / msec) commands sprinted from the press, as MW2
 * counts from lastSprintStart, 0x56EEFA); the aim by letting go and by a held
 * sprint button with an unscoped gun (MW2's 0x4BDDF3). */
static void TestFirstCommands(void) {
 int i,n; float v;
 for(i=0;i<ARRAY_LEN(rates);i++) {
  const int m=rates[i]; const float dt=m*.001f;
  /* the M300's class, MW2's 190 */
  FlatReady(WP_M40A3,WP_MACHINEGUN); Speeds();
  CHECK(walk==BG_PLAYER_SPEED && aim<pm_stopspeed && BG_WeaponScopeOverlay(WP_M40A3));
  FlatMove(127,0,0,BUTTON_SPRINT,m);
  CHECK(Sprinting() && FlatSpeed()==Ground(0,sprint,pm_accelerate,dt));
  FlatReady(WP_M40A3,WP_MACHINEGUN); FlatMove(127,0,0,BUTTON_ADS,m);
  CHECK(Aimed() && FlatSpeed()==Ground(0,aim,pm_accelerate,dt));
  /* from a steady walk */
  FlatReady(WP_M40A3,WP_MACHINEGUN); Run2s(0,0,m); v=FlatSpeed(); CHECK(v==rintf(walk));
  FlatMove(127,0,0,BUTTON_SPRINT,m);
  CHECK(Sprinting() && FlatSpeed()==Ground(v,sprint,pm_accelerate,dt));
  FlatReady(WP_M40A3,WP_MACHINEGUN); Run2s(0,0,m); v=FlatSpeed();
  FlatMove(127,0,0,BUTTON_ADS,m);
  CHECK(Aimed() && FlatSpeed()==Ground(v,aim,pm_accelerate,dt));
  /* from a steady sprint, latched with the button up: the aim pressed */
  FlatReady(WP_M40A3,WP_MACHINEGUN); Run2s(BUTTON_SPRINT,0,m); v=FlatSpeed(); CHECK(Sprinting() && v==rintf(sprint));
  FlatMove(127,0,0,BUTTON_ADS,m);
  CHECK(!Sprinting() && Aimed() && FlatSpeed()==Ground(v,aim,pm_accelerate,dt));
  /* a fresh press ends it: that command walks */
  FlatReady(WP_M40A3,WP_MACHINEGUN); Run2s(BUTTON_SPRINT,0,m); v=FlatSpeed();
  FlatMove(127,0,0,BUTTON_SPRINT,m);
  CHECK(!Sprinting() && (ps.weapFlags&PWF_SPRINT_RELEASE) && FlatSpeed()==Ground(v,walk,pm_accelerate,dt));
  /* its time runs out: the press command and the next ceil(L / msec) - 1
   * commands sprint, the one after walks */
  FlatReady(WP_M40A3,WP_MACHINEGUN); CHECK(ps.sprintUsed==0);
  FlatMove(127,0,0,BUTTON_SPRINT,m);
  for(n=1,v=0;n<1000 && Sprinting();n++) { v=FlatSpeed(); FlatMove(127,0,0,0,m); }
  CHECK(n==(BG_SPRINT_TIME+m-1)/m+1 && !Sprinting() && ps.sprintUsed==BG_SPRINT_TIME);
  CHECK(v==rintf(sprint) && FlatSpeed()==Ground(v,walk,pm_accelerate,dt));
  /* a steady aimed walk let go: that command walks */
  FlatReady(WP_M40A3,WP_MACHINEGUN); Run2s(BUTTON_ADS,BUTTON_ADS,m); v=FlatSpeed(); CHECK(Aimed() && v==rintf(aim));
  FlatMove(127,0,0,0,m);
  CHECK(!Aimed() && FlatSpeed()==Ground(v,walk,pm_accelerate,dt));
  /* an unscoped gun aimed, sprint pressed with the aim still held: the aim
   * ends on that command and the sprint does not start (the aim button) */
  FlatReady(WP_MACHINEGUN,WP_SHOTGUN); Speeds(); CHECK(!BG_WeaponScopeOverlay(WP_MACHINEGUN));
  Run2s(BUTTON_ADS,BUTTON_ADS,m); v=FlatSpeed(); CHECK(Aimed() && v==rintf(aim));
  FlatMove(127,0,0,BUTTON_ADS|BUTTON_SPRINT,m);
  CHECK(!Aimed() && !Sprinting() && FlatSpeed()==Ground(v,walk,pm_accelerate,dt));
 }
}

/* In the air (MW2's air move, PM_AirScale: the base speed over the stick,
 * x BG_ADS_SPEED_SCALE aimed, no sprint), at 8, 16 and 33ms: a sprint
 * pressed while an unscoped gun is aimed drops the aim before that command's
 * air move, so it already pushes at the base speed (MW2's "a sprint trick
 * throws off your jump"); one pressed unaimed starts in the air and pushes as
 * the walk-less air does. Off a sprint, the jump button ends the sprint
 * before the take-off (MW2's 0xCF35 holds the jump), the take-off clears the
 * button's wait (Jump_Start, 0x56D9E6), and the sprint, still held, is back
 * on the command jump is let go. */
static void AirReady(void) {
 Ready(WP_MACHINEGUN,WP_SHOTGUN);
 move.trace=RespawnTrace; move.pointcontents=RespawnContents; move.tracemask=MASK_PLAYERSOLID;
 ps.speed=BG_PLAYER_SPEED; ps.gravity=800; ps.pm_type=PM_NORMAL;
 ps.origin[2]=4000; ps.groundEntityNum=ENTITYNUM_NONE;
}
static void TestAirOrder(void) {
 int i; float v;
 for(i=0;i<ARRAY_LEN(rates);i++) {
  const int m=rates[i]; const float dt=m*.001f;
  const float floor=pm_stopspeed*dt, base=BG_PLAYER_SPEED*dt;
  CHECK(BG_PLAYER_SPEED*BG_ADS_SPEED_SCALE<pm_stopspeed);
  AirReady(); FlatMove(127,0,0,BUTTON_ADS,m); CHECK(Aimed());
  v=ps.velocity[0]; FlatMove(127,0,0,BUTTON_ADS,m);
  CHECK(Aimed() && ps.velocity[0]-v==rintf(floor));
  v=ps.velocity[0]; FlatMove(127,0,0,BUTTON_ADS|BUTTON_SPRINT,m);
  CHECK(!Aimed() && !Sprinting() && ps.velocity[0]-v==rintf(base));
  AirReady(); FlatMove(127,0,0,0,m);
  v=ps.velocity[0]; FlatMove(127,0,0,BUTTON_SPRINT,m);
  CHECK(Sprinting() && ps.groundEntityNum==ENTITYNUM_NONE && ps.velocity[0]-v==rintf(base));
  /* off a steady sprint on the floor, the button held through a jump */
  FlatReady(WP_M40A3,WP_MACHINEGUN); Speeds(); Run2s(BUTTON_SPRINT,BUTTON_SPRINT,m);
  CHECK(Sprinting() && (ps.weapFlags&PWF_SPRINT_RELEASE));
  FlatMove(127,0,127,BUTTON_SPRINT,m);
  CHECK(ps.groundEntityNum==ENTITYNUM_NONE && ps.jumpLand<0 && !Sprinting() && !(ps.weapFlags&PWF_SPRINT_RELEASE));
  CHECK(FlatSpeed()==rintf(sprint));	/* the air keeps it: no friction, no push past the base */
  FlatMove(127,0,0,BUTTON_SPRINT,m);
  CHECK(ps.groundEntityNum==ENTITYNUM_NONE && Sprinting() && FlatSpeed()==rintf(sprint));
 }
}

/* MW2's freeze masks the command before the decisions (0x57440D, before
 * 0x574A20): a frozen command ends the sprint and the aim, and the first
 * command after it lifts moves with what it decides. A sprint held through
 * the freeze starts on that first command (MW2's masked commands clear its
 * sprintButtonUpRequired, 0x56EE4D-0x56EE5B, and its start reads no oldcmd),
 * and the aim, a level, is aimed on it. */
static void FreezeCmd(int frozen, int buttons, int m) {
 if(frozen) ps.pm_flags|=PMF_FROZEN; else ps.pm_flags&=~PMF_FROZEN;
 move.cmd.forwardmove=127; move.cmd.rightmove=0; move.cmd.upmove=0; move.cmd.buttons=buttons;
 move.cmd.serverTime=ps.commandTime+m; Pmove(&move);
}
static void TestFreezeOrder(void) {
 int i,t; float v;
 for(i=0;i<ARRAY_LEN(rates);i++) {
  const int m=rates[i]; const float dt=m*.001f;
  FlatReady(WP_M40A3,WP_MACHINEGUN); Speeds(); Run2s(BUTTON_SPRINT,0,m); CHECK(Sprinting());
  FreezeCmd(1,BUTTON_ADS,m);
  CHECK(!Sprinting() && !Aimed() && FlatSpeed()==0);
  for(t=0;t<3;t++) FreezeCmd(1,0,m);
  FreezeCmd(0,BUTTON_SPRINT,m);
  CHECK(Sprinting() && FlatSpeed()==Ground(0,sprint,pm_accelerate,dt));
  FlatReady(WP_M40A3,WP_MACHINEGUN);
  for(t=0;t<3;t++) { FreezeCmd(1,BUTTON_ADS,m); CHECK(!Aimed() && FlatSpeed()==0); }
  FreezeCmd(0,BUTTON_ADS,m);
  CHECK(Aimed() && FlatSpeed()==Ground(0,aim,pm_accelerate,dt));
  FlatReady(WP_M40A3,WP_MACHINEGUN);
  for(t=0;t<3;t++) FreezeCmd(1,BUTTON_SPRINT,m);
  CHECK(!Sprinting() && !(ps.weapFlags&PWF_SPRINT_RELEASE));
  FreezeCmd(0,BUTTON_SPRINT,m);
  CHECK(Sprinting() && FlatSpeed()==Ground(0,sprint,pm_accelerate,dt));
  /* out of a sprint the freeze ended, the button held throughout */
  FlatReady(WP_M40A3,WP_MACHINEGUN); Run2s(BUTTON_SPRINT,BUTTON_SPRINT,m); CHECK(Sprinting());
  for(t=0;t<3;t++) FreezeCmd(1,BUTTON_SPRINT,m);
  CHECK(!Sprinting() && FlatSpeed()==0);
  FreezeCmd(0,BUTTON_SPRINT,m);
  CHECK(Sprinting() && FlatSpeed()==Ground(0,sprint,pm_accelerate,dt));
  v=FlatSpeed(); FreezeCmd(0,BUTTON_SPRINT,m);
  CHECK(Sprinting() && FlatSpeed()==Ground(v,sprint,pm_accelerate,dt));
 }
}

/* A command Pmove chops into Pmove steps (132ms: two of 66) decides before
 * each step's move, so it ends where two 66ms commands with the same buttons
 * do, and its first step already moves with the press. */
static void TestSplitCommand(void) {
 const int presses[]={BUTTON_SPRINT,BUTTON_ADS};
 const float dt=66*.001f;
 playerState_t whole; float wish; int i;
 for(i=0;i<ARRAY_LEN(presses);i++) {
  FlatReady(WP_M40A3,WP_MACHINEGUN); Speeds(); wish=presses[i]==BUTTON_SPRINT ? sprint : aim;
  FlatMove(127,0,0,presses[i],132);
  CHECK((presses[i]==BUTTON_SPRINT ? Sprinting() : Aimed()));
  CHECK(FlatSpeed()==Ground(Ground(0,wish,pm_accelerate,dt),wish,pm_accelerate,dt));
  whole=ps;
  FlatReady(WP_M40A3,WP_MACHINEGUN);
  FlatMove(127,0,0,presses[i],66); FlatMove(127,0,0,presses[i],66);
  whole.pmove_framecount=ps.pmove_framecount;	/* one Pmove call against two */
  CHECK(!memcmp(&whole,&ps,sizeof(ps)));
 }
}

/* Prediction replays the client's commands over the snapshot's playerstate:
 * the decisions read only what the last command left in it (the ladder, the
 * stance, the jump, the weapon, the latch, the meter), so from the state after
 * any command, written and read through the real codec, the commands after it
 * reach the server's states exactly, at 8, 16 and 33ms commands. The script
 * runs every decision above: sprint and aim pressed and ended, the aim out of
 * a sprint, crouch and sprint on one command, a sprint out of the crouch, a
 * jump off a sprint and its landing. */
typedef struct { int count, forward, right, up, buttons; } segment_t;
static const segment_t script[]={
 {10,127,0,0,0}, {1,127,0,0,BUTTON_SPRINT}, {15,127,0,0,0}, {6,127,0,0,BUTTON_ADS}, {4,127,0,0,0},
 {1,127,0,0,BUTTON_SPRINT}, {5,127,0,0,0}, {1,127,0,0,BUTTON_SPRINT}, {3,127,0,0,0},
 {1,127,0,0,BUTTON_CROUCH|BUTTON_SPRINT}, {6,127,0,0,BUTTON_CROUCH}, {1,127,0,0,BUTTON_CROUCH|BUTTON_SPRINT},
 {8,127,0,0,BUTTON_SPRINT}, {1,127,0,127,BUTTON_SPRINT}, {3,127,0,127,BUTTON_SPRINT},
 {100,127,0,0,BUTTON_SPRINT}, {5,127,127,0,0}, {5,127,0,0,BUTTON_ADS}, {5,0,0,0,0}
};
#define REPLAY_MAX 200
static playerState_t after[REPLAY_MAX+1];
static usercmd_t sent[REPLAY_MAX+1];
static void Codec(const playerState_t *in, playerState_t *out) {
 static byte data[MAX_MSGLEN]; msg_t msg; playerState_t zero;
 memset(&zero,0,sizeof(zero));
 MSG_Init(&msg,data,sizeof(data)); MSG_WriteDeltaPlayerstate(&msg,&zero,(playerState_t *)in);
 CHECK(!msg.overflowed); MSG_BeginReading(&msg);
 MSG_ReadDeltaPlayerstate(&msg,&zero,out);
}
static void TestReplay(void) {
 int i,s,c,n,k,total;
 for(i=0;i<ARRAY_LEN(rates);i++) {
  const int m=rates[i];
  int forceStand=0,crouchSprint=0,jumped=0,landed=0,aimOut=0;
  pmove_t client;
  FlatReady(WP_M40A3,WP_MACHINEGUN);
  after[0]=ps; total=0;
  for(s=0;s<ARRAY_LEN(script);s++) for(c=0;c<script[s].count;c++) {
   const int wasSprinting=Sprinting(), wasAir=ps.groundEntityNum==ENTITYNUM_NONE, seq=ps.eventSequence;
   CHECK(total<REPLAY_MAX);
   move.cmd.forwardmove=script[s].forward; move.cmd.rightmove=script[s].right;
   move.cmd.upmove=script[s].up; move.cmd.buttons=script[s].buttons;
   move.cmd.serverTime=ps.commandTime+m;
   sent[++total]=move.cmd;
   Pmove(&move);
   after[total]=ps;
   for(k=seq;k<ps.eventSequence;k++) forceStand+=ps.events[k&(MAX_PS_EVENTS-1)]==EV_STANCE_FORCE_STAND;
   crouchSprint|=Sprinting() && (ps.pm_flags&PMF_DUCKED);
   aimOut|=wasSprinting && Aimed();
   jumped|=ps.jumpLand<0;
   landed|=wasAir && jumped && ps.groundEntityNum!=ENTITYNUM_NONE;
  }
  /* the script reached every case it is for */
  CHECK(forceStand==1 && crouchSprint && aimOut && jumped && landed);
  memset(&client,0,sizeof(client));
  client.trace=move.trace; client.pointcontents=move.pointcontents; client.tracemask=move.tracemask;
  for(k=0;k<total;k++) {
   playerState_t base, mine, theirs;
   Codec(&after[k],&base);
   client.ps=&base;
   for(n=k+1;n<=total;n++) {
    client.cmd=sent[n];
    Pmove(&client);
    Codec(&base,&mine); Codec(&after[n],&theirs);
    CHECK(!memcmp(&mine,&theirs,sizeof(mine)));
   }
  }
 }
}

int main(void) {
 TestFirstCommands(); TestAirOrder(); TestFreezeOrder(); TestSplitCommand(); TestReplay();
 printf("PASS: %d sprint and aim order checks\n",checks);
 return 0;
}
