/* Verify the real playerstate delta format preserves all eleven action bits, MW2's grenadeTimeLeft
 * and the spawn's move class, including a tap released while holstering, through prediction
 * corrections. Protocol 88: MW2's stance on the wire - the usercmd's stance bits, pm_flags'
 * PMF_PRONE and PMF_PRONEMOVE_OVERRIDDEN, the float eye and its leg, the prone body, prevCmd,
 * and an ET_PLAYER's stance flags, eye and prone body (BG_PlayerStateToEntityState).
 * Protocol 89 also carries per-instance underbarrel pools, selected mode and pump debt.
 * Protocol 90 widens weaponDraw to the three kinds of draw (WDRAW_*).
 * Protocol 91 widens pm_flags for MW2's PMF_FROZEN (bit 18).
 * Protocol 92 is MW2's held trigger: weaponShotCount (MW2's netfield 0x742600, 3 bits), the
 * trigger's last step in weaponAction (WA_ATTACK_HELD, eleven bits) and the reload's stop
 * request in weapFlags (PWF_RELOAD_INTERRUPT, three bits).
 * Protocol 93 carries the selector button, its animation direction and each slot's committed mode. */
/* Protocol 94 is MW2's burst fire: the pending trigger pull in weapFlags (PWF_PENDING_PULL,
 * MW2's weapHandFlags bit 0, netfield 0x7427E0 {0x1FC, 1}; five bits, above protocol 93's
 * PWF_SELECTOR_HELD).
 * Protocol 95 is a reload that took its gun's action delay (PWF_RELOAD_TOOK_DELAY, the sixth
 * weapFlags bit: MW2 nets the delay itself, weapState[0].weaponDelay, netfield 0x7422F0), and
 * the reload clock an owed reload's delayed action paid on (reloadSettleClock, 16 bits), from
 * which MW2 re-arms that delay for the first round.
 * Protocol 96 is MW2's lunge: the command's charge yaw (a 16-bit angle) and distance (8 bits),
 * on the wire only with BUTTON_MELEE (MSG_WriteDeltaUsercmdKey 0x60E7CA), the reader keeping
 * the last command's otherwise (0x491F00, 0x49232C); the playerstate's yaw (a float), distance
 * and time (8 bits each; MW2's netfields 0x742900, 0x742910, 0x7428D0); and weaponDraw's fourth
 * kind, the charging knife (WDRAW_MELEE_CHARGE, MW2's weapAnim 9). */
#include "../../code/qcommon/q_shared.h"
#include "../../code/qcommon/qcommon.h"
#include "../../code/game/bg_public.h"

static int checks;
cvar_t *cl_shownet;
void QDECL Com_Printf(const char *fmt,...) { (void)fmt; }
void QDECL Com_Error(int level,const char *fmt,...) {
 va_list args; (void)level; va_start(args,fmt); vfprintf(stderr,fmt,args);
 va_end(args); exit(1);
}
#define CHECK(x) do { checks++; if (!(x)) { \
 fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); exit(1); } } while(0)
static playerState_t RoundTrip(playerState_t *from, playerState_t *to) {
 byte data[MAX_MSGLEN]; msg_t msg; playerState_t decoded;
 MSG_Init(&msg,data,sizeof(data)); MSG_WriteDeltaPlayerstate(&msg,from,to);
 CHECK(!msg.overflowed); MSG_BeginReading(&msg);
 MSG_ReadDeltaPlayerstate(&msg,from,&decoded);
 return decoded;
}
/* Protocol 88 (GAME_VERSION -17): MW2's stance in the playerstate. pm_flags is 19 bits
 * (PMF_PRONE 16, PMF_PRONEMOVE_OVERRIDDEN 17, and protocol 91's PMF_FROZEN 18); the eye is a float; the leg's target,
 * elapsed ms and direction, the prone body's three angles and prevCmd are new fields. */
static void TestStanceWire(void) {
 playerState_t from,to,decoded; int i,j,k;
 const float eyes[]={ (float)MINS_Z, (float)DEAD_VIEWHEIGHT, (float)PRONE_VIEWHEIGHT, 0.0f,
  (float)CROUCH_VIEWHEIGHT, 35.73f, (float)DEFAULT_VIEWHEIGHT, -0.4375f, 21.0f/3.0f };
 const int targets[]={ 0, BG_EYE_DEAD, BG_EYE_PRONE, BG_EYE_CROUCH, BG_EYE_STAND };
 const int legMs[]={ 0, 1, BG_PRONE_LERP_MS/2, BG_PRONE_LERP_MS-1, (1<<PS_EYE_LEG_BITS)-1 };
 const float angles[]={ 0.0f, -0.5f, 123.456f, 359.99f, -BG_PRONE_PITCH_CAP, BG_PRONE_YAW_CAP, 1e-3f };
 const int moves[]={ -128, -127, -1, 0, 1, 64, 127 };
 CHECK(PMF_PRONE==(1<<16) && PMF_PRONEMOVE_OVERRIDDEN==(1<<17) && PMF_FROZEN==(1<<18));
 CHECK(PMF_PENDING_MAG==(1<<15));	/* the old top bit, so the two new ones are the next */
 CHECK(BG_PRONE_LERP_MS<(1<<PS_EYE_LEG_BITS));	/* a running leg's elapsed ms always fits */
 CHECK(BG_EYE_STAND<256 && BG_EYE_DEAD>0);	/* targets fit their 8 unsigned bits; 0 is MW2's "never set" */
 CHECK(BG_EYE_PRONE==PRONE_VIEWHEIGHT-(MINS_Z) && BG_EYE_CROUCH==CROUCH_VIEWHEIGHT-(MINS_Z));
 /* every pm_flags bit, alone and with all the others, set and cleared */
 for(i=0;i<19;i++) {
  memset(&from,0,sizeof(from)); to=from; to.pm_flags=1<<i;
  decoded=RoundTrip(&from,&to); CHECK(decoded.pm_flags==(1<<i));
  from.pm_flags=(1<<19)-1; to.pm_flags=((1<<19)-1)&~(1<<i);
  decoded=RoundTrip(&from,&to); CHECK(decoded.pm_flags==to.pm_flags);
  decoded=RoundTrip(&to,&from); CHECK(decoded.pm_flags==(1<<19)-1);
 }
 /* the float eye: Peace's eyes, MW2's never-set sentinel (MINS_Z), mid-leg fractions */
 for(i=0;i<ARRAY_LEN(eyes);i++) for(j=0;j<ARRAY_LEN(eyes);j++) {
  memset(&from,0,sizeof(from)); to=from; from.viewheight=eyes[i]; to.viewheight=eyes[j];
  decoded=RoundTrip(&from,&to); CHECK(decoded.viewheight==eyes[j]);
 }
 /* the leg: every target from every other, its ms at both ends, both directions */
 for(i=0;i<ARRAY_LEN(targets);i++) for(j=0;j<ARRAY_LEN(targets);j++) for(k=0;k<ARRAY_LEN(legMs);k++) {
  memset(&from,0,sizeof(from)); to=from;
  from.viewHeightTarget=targets[i]; to.viewHeightTarget=targets[j];
  from.viewHeightLerpTarget=targets[j]; to.viewHeightLerpTarget=targets[i];
  from.viewHeightLerpTime=legMs[ARRAY_LEN(legMs)-1-k]; to.viewHeightLerpTime=legMs[k];
  from.viewHeightLerpDown=k&1; to.viewHeightLerpDown=(k+i)&1;
  decoded=RoundTrip(&from,&to);
  CHECK(decoded.viewHeightTarget==targets[j] && decoded.viewHeightLerpTarget==targets[i]);
  CHECK(decoded.viewHeightLerpTime==legMs[k] && decoded.viewHeightLerpDown==((k+i)&1));
 }
 /* the prone body's angles, full floats, each alone */
 for(i=0;i<ARRAY_LEN(angles);i++) for(j=0;j<ARRAY_LEN(angles);j++) {
  memset(&from,0,sizeof(from)); to=from;
  to.proneDirection=angles[i]; to.proneDirectionPitch=angles[j]; to.proneTorsoPitch=angles[(i+j)%ARRAY_LEN(angles)];
  decoded=RoundTrip(&from,&to);
  CHECK(decoded.proneDirection==to.proneDirection && decoded.proneDirectionPitch==to.proneDirectionPitch);
  CHECK(decoded.proneTorsoPitch==to.proneTorsoPitch);
  from=to; memset(&to,0,sizeof(to)); decoded=RoundTrip(&from,&to);
  CHECK(decoded.proneDirection==0 && decoded.proneDirectionPitch==0 && decoded.proneTorsoPitch==0);
 }
 /* prevCmd: every move byte and the aim, packed, sent and read back by the macros */
 for(i=0;i<ARRAY_LEN(moves);i++) for(j=0;j<ARRAY_LEN(moves);j++) for(k=0;k<2;k++) {
  usercmd_t cmd; memset(&cmd,0,sizeof(cmd));
  cmd.forwardmove=(signed char)moves[i]; cmd.rightmove=(signed char)moves[j];
  cmd.buttons=(k ? BUTTON_ADS : 0)|BUTTON_ATTACK|BUTTON_STANCE_MASK|BUTTON_SPRINT;
  memset(&from,0,sizeof(from)); to=from; to.prevCmd=BG_PrevCmdPack(&cmd);
  CHECK(to.prevCmd>=0 && to.prevCmd<(1<<17));	/* the netfield's 17 bits */
  decoded=RoundTrip(&from,&to); CHECK(decoded.prevCmd==to.prevCmd);
  CHECK(BG_PREVCMD_FORWARD(&decoded)==cmd.forwardmove && BG_PREVCMD_RIGHT(&decoded)==cmd.rightmove);
  CHECK(BG_PREVCMD_ADS(&decoded)==k);
 }
 /* everything at once, from a full state back to nothing */
 memset(&from,0,sizeof(from)); to=from;
 to.pm_flags=PMF_PRONE|PMF_PRONEMOVE_OVERRIDDEN|PMF_ADS; to.viewheight=-12.6875f;
 to.viewHeightTarget=BG_EYE_PRONE; to.viewHeightLerpTarget=BG_EYE_PRONE; to.viewHeightLerpTime=BG_PRONE_LERP_MS-1;
 to.viewHeightLerpDown=1; to.proneDirection=271.5f; to.proneDirectionPitch=-7.25f; to.proneTorsoPitch=3.5f;
 to.prevCmd=BG_PREVCMD_ADS_BIT|0x7f;
 decoded=RoundTrip(&from,&to); CHECK(!memcmp(&decoded,&to,sizeof(to)));
 decoded=RoundTrip(&to,&from); CHECK(!memcmp(&decoded,&from,sizeof(from)));
}
/* The stance bits ride in usercmd_t.buttons (32 bits on the wire): bits 22..24, above
 * BUTTON_USE_RELOAD, every combination with the other buttons. */
static void TestStanceUsercmd(void) {
 usercmd_t from,to,decoded; byte data[MAX_MSGLEN]; msg_t msg; int i,key;
 CHECK(BUTTON_PRONE==(1<<22) && BUTTON_CROUCH==(1<<23) && BUTTON_TEMP_STANCE==(1<<24));
 CHECK(BUTTON_USE_RELOAD==(1<<21) && !(BUTTON_STANCE_MASK&((1<<22)-1)));
 for(key=0;key<2;key++) for(i=0;i<16;i++) {
  memset(&from,0,sizeof(from)); to=from; to.serverTime=1000+i;
  to.buttons=(i&1 ? BUTTON_PRONE : 0)|(i&2 ? BUTTON_CROUCH : 0)|(i&4 ? BUTTON_TEMP_STANCE : 0)
   |(i&8 ? BUTTON_ATTACK|BUTTON_ADS|BUTTON_USE_RELOAD|BUTTON_SPRINT : 0);
  to.forwardmove=127; to.rightmove=-127; to.upmove=(i&8) ? -127 : 0;
  MSG_Init(&msg,data,sizeof(data)); MSG_WriteDeltaUsercmdKey(&msg,key*0x1234,&from,&to);
  CHECK(!msg.overflowed); MSG_BeginReading(&msg);
  MSG_ReadDeltaUsercmdKey(&msg,key*0x1234,&from,&decoded);
  CHECK(decoded.buttons==to.buttons && decoded.upmove==to.upmove && decoded.forwardmove==to.forwardmove);
  CHECK((decoded.buttons&BUTTON_STANCE_MASK)==(to.buttons&BUTTON_STANCE_MASK));
 }
}
/* MW2's lunge on the wire. The command: with BUTTON_MELEE its charge yaw (16 bits) and
 * distance (8 bits) arrive, every value, each from every other, whatever else the command
 * carries; without it, the reader keeps the last command's whatever the writer had (MW2's
 * reader starts from a copy of the last command and reads them only with the melee bit,
 * 0x491F0F-0x491F18, 0x49232C), in the branch that reads the command and in the one that
 * finds nothing changed; a command that differs only in them, without the bit, is still sent
 * as changed and still keeps the last command's. The playerstate: the yaw a full float, the
 * distance every byte and the time every ms a lunge has (to BG_MELEE_CHARGE_DELAY), each
 * from every other and alone in a delta. */
static usercmd_t CmdTrip(int key, usercmd_t *from, usercmd_t *to, int *changed) {
 byte data[MAX_MSGLEN]; msg_t msg; usercmd_t decoded;
 MSG_Init(&msg,data,sizeof(data)); MSG_WriteDeltaUsercmdKey(&msg,key,from,to);
 CHECK(!msg.overflowed); MSG_BeginReading(&msg);
 /* the bit after the time (1 + 8 bits for a short step) says whether anything changed */
 if(changed) { msg_t peek=msg; MSG_ReadBits(&peek,1); MSG_ReadBits(&peek,8); *changed=MSG_ReadBits(&peek,1); }
 memset(&decoded,0x5a,sizeof(decoded));
 MSG_ReadDeltaUsercmdKey(&msg,key,from,&decoded);
 return decoded;
}
static void TestMeleeChargeWire(void) {
 static const int yaws[]={0,1,182,0x7fff,0x8000,0xc000,0xfffe,0xffff};
 static const int dists[]={0,1,BG_MELEE_RANGE,BG_MELEE_RANGE+1,98,146,BG_MELEE_CHARGE_DIST_MAX};
 usercmd_t from,to,decoded; playerState_t pfrom,pto,pdecoded; int i,j,k,key,changed;
 CHECK(BG_MELEE_CHARGE_DIST_MAX==255 && BUTTON_MELEE==(1<<15));
 for(key=0;key<2;key++) for(i=0;i<ARRAY_LEN(yaws);i++) for(j=0;j<ARRAY_LEN(dists);j++) for(k=0;k<4;k++) {
  memset(&from,0,sizeof(from)); from.serverTime=1000;
  from.meleeChargeYaw=yaws[ARRAY_LEN(yaws)-1-i]; from.meleeChargeDist=(byte)dists[ARRAY_LEN(dists)-1-j];
  to=from; to.serverTime=1008;
  to.meleeChargeYaw=yaws[i]; to.meleeChargeDist=(byte)dists[j];
  to.buttons=(k&1 ? BUTTON_MELEE : 0)|(k&2 ? BUTTON_ATTACK|BUTTON_SPRINT : 0);
  to.forwardmove=(k&2) ? 127 : 0;
  decoded=CmdTrip(key*0x5678,&from,&to,NULL);
  CHECK(decoded.buttons==to.buttons && decoded.forwardmove==to.forwardmove);
  if(k&1) CHECK(decoded.meleeChargeYaw==yaws[i] && decoded.meleeChargeDist==dists[j]);
  else CHECK(decoded.meleeChargeYaw==from.meleeChargeYaw && decoded.meleeChargeDist==from.meleeChargeDist);
  /* the melee bit already down on the last command and on this one: still read */
  from.buttons=to.buttons|BUTTON_MELEE; to.buttons|=BUTTON_MELEE;
  decoded=CmdTrip(key*0x5678,&from,&to,NULL);
  CHECK(decoded.meleeChargeYaw==yaws[i] && decoded.meleeChargeDist==dists[j]);
 }
 /* nothing changed: the no-change branch, which keeps the last command's */
 memset(&from,0,sizeof(from)); from.serverTime=1000; from.buttons=BUTTON_MELEE;
 from.meleeChargeYaw=0x4321; from.meleeChargeDist=97; to=from; to.serverTime=1008;
 decoded=CmdTrip(0,&from,&to,&changed);
 CHECK(!changed && decoded.meleeChargeYaw==0x4321 && decoded.meleeChargeDist==97 && decoded.buttons==BUTTON_MELEE);
 /* only the lunge differs, without the bit: sent as changed, read as the last command's */
 from.buttons=to.buttons=0; to.meleeChargeYaw=0x1234; to.meleeChargeDist=12;
 decoded=CmdTrip(0,&from,&to,&changed);
 CHECK(changed && decoded.meleeChargeYaw==0x4321 && decoded.meleeChargeDist==97);
 /* ... and with it, read */
 to.buttons=BUTTON_MELEE; decoded=CmdTrip(0,&from,&to,&changed);
 CHECK(changed && decoded.meleeChargeYaw==0x1234 && decoded.meleeChargeDist==12);
 /* a packet as CL_WritePacket writes it and SV_UserMove reads it: one message, the writer
  * chaining each command from the one before it as the client built it, the reader from the
  * one it decoded before (both from nothing first), and a byte after them read back as
  * written, so no command's lunge bits can be written without being read or read without
  * being written */
 {
  enum { N=11 };
  static byte data[MAX_MSGLEN];
  usercmd_t sent[N], got[N], null; const usercmd_t *prev; msg_t msg; int n;
  memset(sent,0,sizeof(sent)); memset(&null,0,sizeof(null));
  for(n=0;n<N;n++) sent[n].serverTime=1000+8*n;
  sent[0].buttons=BUTTON_MELEE; sent[0].meleeChargeYaw=0x2000; sent[0].meleeChargeDist=80;	/* a press */
  sent[1]=sent[0]; sent[1].serverTime=1008; sent[1].meleeChargeDist=81;	/* only the distance differs */
  sent[2]=sent[1]; sent[2].serverTime=1016; sent[2].meleeChargeYaw=0x2001;	/* only the yaw differs */
  sent[3].buttons=BUTTON_MELEE;	/* held: the client sends no lunge, read as none */
  sent[4].meleeChargeYaw=0x0f0f; sent[4].meleeChargeDist=50;	/* no bit: the writer's junk never sent */
  sent[5].buttons=BUTTON_MELEE; sent[5].meleeChargeYaw=0x0100; sent[5].meleeChargeDist=5;	/* a press */
  sent[6].buttons=BUTTON_MELEE|BUTTON_ADS; sent[6].meleeChargeYaw=0x3000; sent[6].meleeChargeDist=98;	/* A */
  /* sent[7]: B, let go, the client's 0 and 0 */
  sent[8].buttons=BUTTON_MELEE;	/* C: a fresh press the client sends with no lunge */
  sent[9].forwardmove=127;
  sent[10].buttons=BUTTON_MELEE; sent[10].meleeChargeYaw=0xffff; sent[10].meleeChargeDist=255;
  MSG_Init(&msg,data,sizeof(data));
  for(n=0,prev=&null;n<N;n++) { MSG_WriteDeltaUsercmdKey(&msg,0x77,(usercmd_t *)prev,&sent[n]); prev=&sent[n]; }
  MSG_WriteBits(&msg,0xa5,8); CHECK(!msg.overflowed);
  MSG_BeginReading(&msg);
  for(n=0,prev=&null;n<N;n++) { MSG_ReadDeltaUsercmdKey(&msg,0x77,(usercmd_t *)prev,&got[n]); prev=&got[n]; }
  CHECK(MSG_ReadBits(&msg,8)==0xa5);
  for(n=0;n<N;n++) {
   CHECK(got[n].serverTime==sent[n].serverTime && got[n].buttons==sent[n].buttons && got[n].forwardmove==sent[n].forwardmove);
   /* with the bit, every command's own lunge but C's (below); without it, the one decoded before */
   if(n!=8 && (sent[n].buttons&BUTTON_MELEE)) CHECK(got[n].meleeChargeYaw==sent[n].meleeChargeYaw && got[n].meleeChargeDist==sent[n].meleeChargeDist);
   if(!(sent[n].buttons&BUTTON_MELEE)) CHECK(got[n].meleeChargeYaw==got[n-1].meleeChargeYaw && got[n].meleeChargeDist==got[n-1].meleeChargeDist);
  }
  CHECK(got[1].meleeChargeDist==81 && got[2].meleeChargeYaw==0x2001 && got[4].meleeChargeDist==0);
  /* MW2's carry: C's lunge, the same 0 and 0 as B's as the client built them, goes as
   * unchanged, and the reader, whose B carries A's, reads A's (MW2's writer 0x60E7FD-0x60E865
   * against from, its reader 0x491F18 and 0x492332-0x49238F) */
  CHECK(got[7].meleeChargeYaw==0x3000 && got[7].meleeChargeDist==98);
  CHECK(sent[8].meleeChargeDist==0 && got[8].meleeChargeYaw==0x3000 && got[8].meleeChargeDist==98);
  /* ... and in a packet of its own, C is read as sent */
  MSG_Init(&msg,data,sizeof(data)); MSG_WriteDeltaUsercmdKey(&msg,0x77,&null,&sent[8]); MSG_WriteBits(&msg,0xa5,8);
  MSG_BeginReading(&msg); MSG_ReadDeltaUsercmdKey(&msg,0x77,&null,&got[8]); CHECK(MSG_ReadBits(&msg,8)==0xa5);
  CHECK(got[8].meleeChargeYaw==0 && got[8].meleeChargeDist==0 && got[8].buttons==BUTTON_MELEE);
 }
 /* the playerstate's three fields */
 CHECK(BG_MELEE_CHARGE_DELAY>=BG_MELEE_DELAY && BG_MELEE_CHARGE_DELAY<256);
 {
  static const float pyaws[]={0.0f,0.0054931640625f,45.0f,179.99451f,359.99451f,-1.5f};
  for(i=0;i<ARRAY_LEN(pyaws);i++) for(j=0;j<ARRAY_LEN(pyaws);j++) {
   memset(&pfrom,0,sizeof(pfrom)); pto=pfrom; pfrom.meleeChargeYaw=pyaws[i]; pto.meleeChargeYaw=pyaws[j];
   pdecoded=RoundTrip(&pfrom,&pto); CHECK(pdecoded.meleeChargeYaw==pyaws[j] && !memcmp(&pdecoded,&pto,sizeof(pto)));
  }
  for(i=0;i<=BG_MELEE_CHARGE_DIST_MAX;i++) {
   memset(&pfrom,0,sizeof(pfrom)); pto=pfrom; pto.meleeChargeDist=i;
   pdecoded=RoundTrip(&pfrom,&pto); CHECK(pdecoded.meleeChargeDist==i && !memcmp(&pdecoded,&pto,sizeof(pto)));
   pfrom.meleeChargeDist=BG_MELEE_CHARGE_DIST_MAX-i; pdecoded=RoundTrip(&pfrom,&pto); CHECK(pdecoded.meleeChargeDist==i);
  }
  for(i=0;i<=BG_MELEE_CHARGE_DELAY;i++) for(j=0;j<=BG_MELEE_CHARGE_DELAY;j+=7) {
   memset(&pfrom,0,sizeof(pfrom)); pto=pfrom; pfrom.meleeChargeTime=j; pto.meleeChargeTime=i;
   pto.meleeChargeDist=i ? 1+i : 0;
   pdecoded=RoundTrip(&pfrom,&pto); CHECK(pdecoded.meleeChargeTime==i && !memcmp(&pdecoded,&pto,sizeof(pto)));
  }
  /* eight bits and no more */
  memset(&pfrom,0,sizeof(pfrom)); pto=pfrom; pto.meleeChargeTime=256; pto.meleeChargeDist=256;
  pdecoded=RoundTrip(&pfrom,&pto); CHECK(pdecoded.meleeChargeTime==0 && pdecoded.meleeChargeDist==0);
 }
}
/* An ET_PLAYER entity (BG_PlayerStateToEntityState and ...ExtraPolate) carries MW2's stance
 * (EF_CROUCHING, EF_PRONE from the flags, never from ps.eFlags), the eye unsnapped in
 * origin2[2], and while prone the body's yaw and pitch in origin2[0..1]; all of it survives
 * the entity delta. These are what others' drawn bullets and the bullet-only hit volumes
 * read (BG_PlayerHitVolumes). */
static void TestStanceEntity(void) {
 const int flags[4]={ 0, PMF_DUCKED, PMF_PRONE, PMF_PRONE|PMF_PRONEMOVE_OVERRIDDEN };
 const float eyes[4]={ (float)DEFAULT_VIEWHEIGHT, 35.73f, -12.6875f, (float)PRONE_VIEWHEIGHT };
 int i,way,dead;
 /* above every older flag (EF_TEAMVOTED is the top one), apart, inside the entity's 22 bits */
 CHECK(!((EF_CROUCHING|EF_PRONE)&(EF_TEAMVOTED*2-1)) && EF_CROUCHING!=EF_PRONE && (EF_CROUCHING|EF_PRONE)<(1<<22));
 for(way=0;way<2;way++) for(dead=0;dead<2;dead++) for(i=0;i<4;i++) {
  playerState_t ps; entityState_t es,base,decoded; byte data[MAX_MSGLEN]; msg_t msg;
  memset(&ps,0,sizeof(ps)); memset(&es,0,sizeof(es)); memset(&base,0,sizeof(base));
  ps.clientNum=3; ps.pm_type=dead ? PM_DEAD : PM_NORMAL; ps.stats[STAT_HEALTH]=dead ? 0 : 100;
  ps.origin[0]=10.25f; ps.origin[1]=-3.5f; ps.origin[2]=24.125f;
  ps.pm_flags=flags[i]|PMF_ADS; ps.viewheight=eyes[i];
  ps.proneDirection=271.5f; ps.proneDirectionPitch=-7.25f; ps.proneTorsoPitch=3.5f;
  ps.eFlags=(i==0) ? EF_CROUCHING|EF_PRONE : 0;	/* never the playerstate's: overwritten */
  es.origin2[0]=es.origin2[1]=99;	/* a stale entity: overwritten */
  if(way) BG_PlayerStateToEntityStateExtraPolate(&ps,&es,5000,qtrue);
  else BG_PlayerStateToEntityState(&ps,&es,qtrue);
  CHECK(es.eType==ET_PLAYER && es.origin2[2]==eyes[i]);	/* unsnapped */
  CHECK(es.pos.trBase[2]==24.0f);	/* the origin is snapped as before */
  CHECK(!!(es.eFlags&EF_CROUCHING)==!!(flags[i]&PMF_DUCKED) && !!(es.eFlags&EF_PRONE)==!!(flags[i]&PMF_PRONE));
  CHECK(!!(es.eFlags&EF_DEAD)==dead);
  if(flags[i]&PMF_PRONE) CHECK(es.origin2[0]==ps.proneDirection && es.origin2[1]==ps.proneDirectionPitch);
  else CHECK(es.origin2[0]==0 && es.origin2[1]==0);
  es.number=3;
  MSG_Init(&msg,data,sizeof(data)); MSG_WriteDeltaEntity(&msg,&base,&es,qtrue);
  CHECK(!msg.overflowed); MSG_BeginReading(&msg);
  memset(&decoded,0,sizeof(decoded));
  MSG_ReadDeltaEntity(&msg,&base,&decoded,MSG_ReadBits(&msg,GENTITYNUM_BITS));
  CHECK(decoded.number==3 && decoded.eFlags==es.eFlags);
  CHECK(decoded.origin2[0]==es.origin2[0] && decoded.origin2[1]==es.origin2[1] && decoded.origin2[2]==es.origin2[2]);
 }
}
int main(void) {
 playerState_t from,to,decoded;
 byte data[MAX_MSGLEN]; msg_t msg; int i,j;
 CHECK(WA_ATTACK_HELD==1024 && WA_LEFT_EMPTY==512);	/* the eleventh bit, above the other ten */
 /* every value of the low ten bits from every other, the eleventh both ways with each */
 for(i=0;i<1024;i++) for(j=0;j<1024;j++) {
  memset(&from,0,sizeof(from)); from.weaponAction=i|((j&1) ? WA_ATTACK_HELD : 0); from.perks=i&((1<<PS_PERK_BITS)-1);
  from.moveClass=i%MOVECLASS_COUNT;
  to=from; to.weaponAction=j|((i&1) ? WA_ATTACK_HELD : 0); to.perks=j&((1<<PS_PERK_BITS)-1);
  to.moveClass=j%MOVECLASS_COUNT;	/* every move class, from every other */
  to.ammo[3]=7; to.ammoReserve[3]=24;
  to.stats[PS_STAT_WEAPONS]=(1<<14)|(1<<17)|(1<<(MAX_WEAPONS-1));
  to.stats[PS_STAT_UNCHAMBERED]=(1<<15)|(1<<18)|(1<<(MAX_WEAPONS-1));
  to.ammo[17]=2; to.ammo[MAX_WEAPONS-1]=3; to.ammoReserve[MAX_WEAPONS-1]=99;
  to.weapon=(j&1)?WP_G19:3; to.weaponstate=(j&1)?WEAPON_LADDER:2; to.weaponTime=37;
  to.weaponDraw=j%3; to.slotAmmo[0]=7; to.slotAmmo[1]=2;
  to.slotReserve[0]=29; to.slotReserve[1]=40;
  to.slotAttachments[0]=i&3; to.slotAttachments[1]=j&3;
  to.slotFlags[0]=i&63; to.slotFlags[1]=j&63; /* generation, mode and both chamber debts */
  to.slotAltAmmo[0]=i&3; to.slotAltAmmo[1]=j&3;
  to.slotAltReserve[0]=i&15; to.slotAltReserve[1]=j&15;
  { const int hints[4]={0,37,ENTITYNUM_WORLD,ENTITYNUM_NONE}; to.cursorHintEntIndex=hints[(i+j)&3]; }
  from.cursorHint=i%CURSOR_HINT_COUNT; to.cursorHint=j%CURSOR_HINT_COUNT;	/* every hint type, from every other */
  to.pickupTarget=1023; to.pickupSerial=2147483000; to.pickupTime=1000;
  to.pickupSlot=j&1; to.pickupHeld=j&3;
  from.weapFlags=i&63; to.weapFlags=j&63;	/* protocol 93's four bits, 94's PWF_PENDING_PULL and 95's PWF_RELOAD_TOOK_DELAY */
  from.weaponAnimSeq=i%6; to.weaponAnimSeq=j%6;
  from.weaponShotCount=i%(BG_SHOT_COUNT_MAX+1); to.weaponShotCount=j%(BG_SHOT_COUNT_MAX+1);
  /* MW2's jump and sprint state: an airborne jump (-1), the longest landing
   * slowdown, the full jump wait, a fractional take-off height, the meter. */
  to.jumpLand=(j&1) ? -1 : BG_JUMP_LAND_TIME; to.jumpWait=(i&1) ? BG_JUMP_WAIT : 0;
  to.jumpOriginZ=-123.375f; to.sprintUsed=(j&2) ? BG_SPRINT_TIME : 0;
  /* MW2's grenadeTimeLeft: none, cooked out (-1), every offhand's whole
   * fuse, a cooked frag part way, from every other */
  { const int fuses[8]={0,-1,3500,1500,2000,BG_THROWING_KNIFE_LIFE,50,1};
    from.grenadeTimeLeft=fuses[i&7]; to.grenadeTimeLeft=fuses[j&7]; }
  MSG_Init(&msg,data,sizeof(data)); MSG_WriteDeltaPlayerstate(&msg,&from,&to);
  CHECK(!msg.overflowed); MSG_BeginReading(&msg);
  MSG_ReadDeltaPlayerstate(&msg,&from,&decoded);
  CHECK(decoded.weaponAction==to.weaponAction);
  CHECK(decoded.perks==to.perks);
  CHECK(decoded.moveClass==to.moveClass);
  CHECK(decoded.ammo[3]==7 && decoded.ammoReserve[3]==24);
  CHECK(decoded.stats[PS_STAT_WEAPONS]==to.stats[PS_STAT_WEAPONS]);
  CHECK(decoded.stats[PS_STAT_UNCHAMBERED]==to.stats[PS_STAT_UNCHAMBERED]);
  CHECK(decoded.ammo[17]==2 && decoded.ammo[MAX_WEAPONS-1]==3 && decoded.ammoReserve[MAX_WEAPONS-1]==99);
  CHECK(decoded.weapon==to.weapon && decoded.weaponstate==to.weaponstate && decoded.weaponTime==37);
  CHECK(decoded.weaponDraw==to.weaponDraw && decoded.slotAmmo[0]==7 && decoded.slotAmmo[1]==2);
  CHECK(decoded.slotReserve[0]==29 && decoded.slotReserve[1]==40);
  CHECK(decoded.slotFlags[0]==to.slotFlags[0] && decoded.slotFlags[1]==to.slotFlags[1]);
  CHECK(decoded.slotAltAmmo[0]==to.slotAltAmmo[0] && decoded.slotAltAmmo[1]==to.slotAltAmmo[1]);
  CHECK(decoded.slotAltReserve[0]==to.slotAltReserve[0] && decoded.slotAltReserve[1]==to.slotAltReserve[1]);
  CHECK(decoded.slotAttachments[0]==to.slotAttachments[0] && decoded.slotAttachments[1]==to.slotAttachments[1]);
  CHECK(decoded.pickupTarget==1023 && decoded.pickupSerial==to.pickupSerial && decoded.pickupTime==1000);
  CHECK(decoded.pickupSlot==to.pickupSlot && decoded.pickupHeld==to.pickupHeld);
  CHECK(decoded.weapFlags==to.weapFlags && decoded.weaponShotCount==to.weaponShotCount);
  CHECK(decoded.weaponAnimSeq==to.weaponAnimSeq);
  CHECK(decoded.jumpLand==to.jumpLand && decoded.jumpWait==to.jumpWait);
  CHECK(decoded.jumpOriginZ==to.jumpOriginZ && decoded.sprintUsed==to.sprintUsed);
  CHECK(decoded.cursorHintEntIndex==to.cursorHintEntIndex);
  CHECK(decoded.cursorHint==to.cursorHint);
  CHECK(decoded.grenadeTimeLeft==to.grenadeTimeLeft);
 }
 /* the use hint's six types in PS_CURSOR_HINT_BITS (3, protocol 84): both
  * Tactical Insertion types, the top one included, each from every other.
  * Protocol 85 adds grenadeTimeLeft; protocol 87 adds moveClass, 88 stance,
  * and 89 the underbarrel inventory fields. */
 CHECK(CURSOR_HINT_COUNT==6 && PS_CURSOR_HINT_BITS==3 && CURSOR_HINT_INSERTION_ENEMY==5 && PROTOCOL_VERSION==96);
 /* MW2's shot count in its three bits: every value it takes (to BG_SHOT_COUNT_MAX, MW2's cap
  * of 4) and the rest of the field, each from every other and alone in a delta; and the three
  * low weapFlags bits used by the trigger and reload. */
 /* Above them the selector's held bit (PWF_SELECTOR_HELD, protocol 93), a burst gun's pending
  * trigger pull (PWF_PENDING_PULL, protocol 94) and, the top one, a reload that took its gun's
  * action delay (PWF_RELOAD_TOOK_DELAY, protocol 95): all six bits, every combination from
  * every other. */
 CHECK(BG_SHOT_COUNT_MAX==4 && PWF_RELOAD_INTERRUPT==4 && PWF_SPRINT_RELEASE==2 && PWF_USE_RELOAD==1);
 CHECK(PWF_SELECTOR_HELD==8 && PWF_PENDING_PULL==16 && PWF_RELOAD_TOOK_DELAY==32);
 for(i=0;i<64;i++) for(j=0;j<64;j++) {
  memset(&from,0,sizeof(from)); to=from; from.weaponShotCount=i&7; to.weaponShotCount=j&7;
  from.weapFlags=i; to.weapFlags=j; from.weaponAction=WA_ATTACK_HELD*(i&1); to.weaponAction=WA_ATTACK_HELD*(j&1);
  MSG_Init(&msg,data,sizeof(data)); MSG_WriteDeltaPlayerstate(&msg,&from,&to);
  CHECK(!msg.overflowed); MSG_BeginReading(&msg);
  MSG_ReadDeltaPlayerstate(&msg,&from,&decoded);
  CHECK(decoded.weaponShotCount==(j&7) && decoded.weapFlags==j && decoded.weaponAction==to.weaponAction);
  CHECK(!memcmp(&decoded,&to,sizeof(to)));
 }
 /* six bits and no more: the reload's taken delay alone in a delta arrives, as the pending
  * pull and the selector's held bit do beside it, and a seventh bit does not */
 memset(&from,0,sizeof(from)); to=from; to.weapFlags=PWF_RELOAD_TOOK_DELAY;
 MSG_Init(&msg,data,sizeof(data)); MSG_WriteDeltaPlayerstate(&msg,&from,&to);
 MSG_BeginReading(&msg); MSG_ReadDeltaPlayerstate(&msg,&from,&decoded);
 CHECK(decoded.weapFlags==PWF_RELOAD_TOOK_DELAY);
 to.weapFlags=PWF_PENDING_PULL;
 MSG_Init(&msg,data,sizeof(data)); MSG_WriteDeltaPlayerstate(&msg,&from,&to);
 MSG_BeginReading(&msg); MSG_ReadDeltaPlayerstate(&msg,&from,&decoded);
 CHECK(decoded.weapFlags==PWF_PENDING_PULL);
 to.weapFlags=PWF_SELECTOR_HELD;
 MSG_Init(&msg,data,sizeof(data)); MSG_WriteDeltaPlayerstate(&msg,&from,&to);
 MSG_BeginReading(&msg); MSG_ReadDeltaPlayerstate(&msg,&from,&decoded);
 CHECK(decoded.weapFlags==PWF_SELECTOR_HELD);
 to.weapFlags=PWF_RELOAD_TOOK_DELAY<<1;
 MSG_Init(&msg,data,sizeof(data)); MSG_WriteDeltaPlayerstate(&msg,&from,&to);
 MSG_BeginReading(&msg); MSG_ReadDeltaPlayerstate(&msg,&from,&decoded);
 CHECK(decoded.weapFlags==0);
 /* the settle's reload clock: every value a reload's first segment and one Pmove step can
  * reach and the field's top, from every other and alone in a delta, beside the bit */
 {
  static const int clocks[]={0,1,7,8,449,456,600,2267,2333,4095,32767,65535};
  for(i=0;i<(int)ARRAY_LEN(clocks);i++) for(j=0;j<(int)ARRAY_LEN(clocks);j++) {
   memset(&from,0,sizeof(from)); to=from; from.reloadSettleClock=clocks[i]; to.reloadSettleClock=clocks[j];
   to.weapFlags=PWF_RELOAD_TOOK_DELAY*(j&1);
   decoded=RoundTrip(&from,&to);
   CHECK(decoded.reloadSettleClock==clocks[j] && !memcmp(&decoded,&to,sizeof(to)));
  }
  memset(&from,0,sizeof(from)); to=from; to.reloadSettleClock=65536;
  decoded=RoundTrip(&from,&to);
  CHECK(decoded.reloadSettleClock==0);
 }
 /* MW2's jump state, jumpLand (signed, 12 bits): every value it takes, -1 in the air and
  * every ms of the longer landing slowdown, from none and from the command before. A
  * signed width that is not whole bytes is extended from its own top bit: read from the
  * byte's, 200 came back as -56 and a client replayed the landing on every snapshot
  * whose slowdown had bit 7 set. */
 CHECK(BG_JUMP_LAND_TIME>=BG_JUMP_LAND_HIGH && BG_JUMP_LAND_TIME<(1<<11));
 for(i=-1;i<=BG_JUMP_LAND_TIME;i++) {
  memset(&from,0,sizeof(from)); to=from; to.jumpLand=i;
  decoded=RoundTrip(&from,&to);
  CHECK(decoded.jumpLand==i && !memcmp(&decoded,&to,sizeof(to)));
  from.jumpLand=i+1; decoded=RoundTrip(&from,&to);
  CHECK(decoded.jumpLand==i);
 }
 CHECK(WDRAW_NORMAL==0 && WDRAW_FIRST==1 && WDRAW_ALT==2 && WDRAW_MELEE_CHARGE==3);
 /* weaponDraw's two bits hold all four kinds, each from every other */
 for(i=0;i<4;i++) for(j=0;j<4;j++) {
  memset(&from,0,sizeof(from)); to=from; from.weaponDraw=i; to.weaponDraw=j;
  decoded=RoundTrip(&from,&to); CHECK(decoded.weaponDraw==j && !memcmp(&decoded,&to,sizeof(to)));
 }
 /* moveClass is MW2's nine weapon classes in PS_MOVECLASS_BITS (4): every one,
  * the last included, from every other, and alone in a delta. */
 CHECK(MOVECLASS_COUNT==9 && MOVECLASS_COUNT<=(1<<PS_MOVECLASS_BITS));
 for(i=0;i<MOVECLASS_COUNT;i++) for(j=0;j<MOVECLASS_COUNT;j++) {
  memset(&from,0,sizeof(from)); to=from; from.moveClass=i; to.moveClass=j;
  MSG_Init(&msg,data,sizeof(data)); MSG_WriteDeltaPlayerstate(&msg,&from,&to);
  CHECK(!msg.overflowed); MSG_BeginReading(&msg);
  MSG_ReadDeltaPlayerstate(&msg,&from,&decoded);
  CHECK(decoded.moveClass==j && decoded.perks==0 && decoded.weaponAction==0);
 }
 for(i=0;i<CURSOR_HINT_COUNT;i++) for(j=0;j<CURSOR_HINT_COUNT;j++) {
  memset(&from,0,sizeof(from)); to=from; from.cursorHint=i; to.cursorHint=j;
  to.cursorHintEntIndex=MAX_CLIENTS+j;
  MSG_Init(&msg,data,sizeof(data)); MSG_WriteDeltaPlayerstate(&msg,&from,&to);
  CHECK(!msg.overflowed); MSG_BeginReading(&msg);
  MSG_ReadDeltaPlayerstate(&msg,&from,&decoded);
  CHECK(decoded.cursorHint==j && decoded.cursorHintEntIndex==MAX_CLIENTS+j);
 }
 /* grenadeTimeLeft is MW2's signed 16 bits (0x742550): every fuse an offhand
  * has fits (the throwing knife's 30000 the longest), as do both ends */
 { const int fuses[6]={-32768,-1,0,1,BG_THROWING_KNIFE_LIFE,32767};
   CHECK(BG_THROWING_KNIFE_LIFE<32768);
   for(i=0;i<6;i++) for(j=0;j<6;j++) {
    memset(&from,0,sizeof(from)); to=from; from.grenadeTimeLeft=fuses[i]; to.grenadeTimeLeft=fuses[j];
    MSG_Init(&msg,data,sizeof(data)); MSG_WriteDeltaPlayerstate(&msg,&from,&to);
    CHECK(!msg.overflowed); MSG_BeginReading(&msg);
    MSG_ReadDeltaPlayerstate(&msg,&from,&decoded);
    CHECK(decoded.grenadeTimeLeft==fuses[j]);
   } }
 TestStanceWire();
 TestStanceUsercmd();
 TestStanceEntity();
 TestMeleeChargeWire();
 printf("PASS: %d action wire checks\n",checks); return 0;
}
