/* Perks exercise the real shared class, movement and weapon code. */
#include "../../code/game/bg_pmove.c"
static playerState_t ps;
static pmove_t move;
static int checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); exit(1); } } while (0)
void QDECL Com_Printf(const char *fmt,...) { (void)fmt; }
void QDECL Com_Error(int level,const char *fmt,...) {
 va_list args; (void)level; va_start(args,fmt); vfprintf(stderr,fmt,args); va_end(args); exit(1);
}
/* The engine's Q_SnapVector rounds to nearest, as MW2's does; q_shared's macro truncates. */
void trap_SnapVector(float *v) { v[0] = rintf(v[0]); v[1] = rintf(v[1]); v[2] = rintf(v[2]); }
static void Ready(int weapon,int perk) {
 bg_class_t cl=*BG_Class(0);
 memset(&ps,0,sizeof(ps)); memset(&move,0,sizeof(move)); memset(&pml,0,sizeof(pml));
 cl.slot[0]=weapon; cl.slot[1]=weapon==WP_MACHINEGUN ? WP_SHOTGUN : WP_MACHINEGUN;
 cl.perk[0]=perk; BG_ApplyClass(&ps,&cl); ps.stats[STAT_HEALTH]=100;
 BG_SpawnStance(&ps);	/* MW2's spawn eye, as ClientSpawn */
 move.ps=&ps; move.cmd.weapon=weapon; pm=&move;
}
/* A stance as PM_CheckDuck leaves it: the flags follow the eye's target,
 * which the stance's speed reads (BG_StanceScale). */
static void SetFlags(int flags) {
 ps.pm_flags=flags;
 ps.viewHeightTarget=(flags&PMF_PRONE) ? BG_EYE_PRONE : (flags&PMF_DUCKED) ? BG_EYE_CROUCH : BG_EYE_STAND;
}
static void Step(int ms) { pml.msec=ms; PM_Weapon(); }
static void TestCatalog(void) {
 bg_class_t cl,copy,before; char text[BG_CLASS_STRING_SIZE]; int a,b,c,valid,i;
 CHECK(!strcmp(BG_Perk(PERK_NO_FALL_DAMAGE)->name,"9 Lives"));
 CHECK(!strcmp(BG_Perk(PERK_SILENT_FOOTSTEPS)->name,"Inaudible"));
 CHECK(!strcmp(BG_Perk(PERK_LIGHTWEIGHT)->name,"Lightweight"));
 CHECK(BG_Perk(PERK_LIGHTWEIGHT)->movementPercent==107);	/* MW2's moveSpeedScaler 1.07 */
 for(a=0;a<BG_PERK_COUNT;a++) for(b=0;b<BG_PERK_COUNT;b++) for(c=0;c<BG_PERK_COUNT;c++) {
  cl=*BG_Class(0); cl.perk[0]=a; cl.perk[1]=b; cl.perk[2]=c;
  valid=!(a && (a==b || a==c)) && !(b && b==c);
  CHECK(BG_ValidateClass(&cl)==valid); if(!valid)continue;
  CHECK(BG_SerializeClass(&cl,text,sizeof(text)) && BG_ParseClass(text,&copy));
  CHECK(!memcmp(&cl,&copy,sizeof(cl)));
  BG_ApplyClass(&ps,&copy);
  CHECK(ps.stats[STAT_SLOT_SECONDARY]==((a==PERK_DEADWEIGHT || b==PERK_DEADWEIGHT || c==PERK_DEADWEIGHT) ? WP_DEADWEIGHT : copy.slot[1]));
  for(i=1;i<BG_PERK_COUNT;i++) CHECK(BG_HasPerk(&ps,i)==(i==a || i==b || i==c));
  /* Lightweight multiplies the spawn class's speed (the Assault preset's
   * Machinegun: rifle, 0.95), as MW2's setMoveSpeedScale(0.95 * 1.07) */
  CHECK(ps.moveClass==MOVECLASS_RIFLE);
  CHECK(fabs(BG_MoveClassScale(&ps)-0.95f*((a==PERK_LIGHTWEIGHT || b==PERK_LIGHTWEIGHT || c==PERK_LIGHTWEIGHT) ? 1.07f : 1.0f))<.0001f);
  CHECK(BG_AttachmentLimit(&ps)==((a==PERK_SECOND_NATURE || b==PERK_SECOND_NATURE || c==PERK_SECOND_NATURE) ? 2 : 1));
  /* the aim's speed: MW2's Sleight of Hand Pro, Muscle Memory's alone */
  CHECK(BG_AdsSpeedScale(&ps)==((a==PERK_MUSCLE_MEMORY || b==PERK_MUSCLE_MEMORY || c==PERK_MUSCLE_MEMORY) ? BG_QUICKDRAW_SPEED_SCALE : 1.0f));
  BG_ApplyLoadout(&ps,0); CHECK(ps.perks==0 && BG_AdsSpeedScale(&ps)==1.0f);
 }
 CHECK(BG_AdsSpeedScale(NULL)==1.0f);
 Com_sprintf(text,sizeof(text),"1|%i|%i|%i|2|%i|2|0|0|0|Legacy",WP_MACHINEGUN,WP_SHOTGUN,WP_FRAG,WP_FLASH);
 CHECK(BG_ParseClass(text,&cl));
 CHECK(cl.attachments[0]==-1 && cl.attachments[1]==-1);
 cl.attachments[0]=BG_ATTACHMENT_REDDOT; cl.attachments[1]=0;
 CHECK(BG_SerializeClass(&cl,text,sizeof(text)) && BG_ParseClass(text,&copy));
 CHECK(copy.attachments[0]==BG_ATTACHMENT_REDDOT && copy.attachments[1]==0);
 BG_ApplyClass(&ps,&copy); CHECK(ps.slotAttachments[0]==BG_ATTACHMENT_REDDOT && ps.slotAttachments[1]==0);
 cl.perk[0]=BG_PERK_COUNT; CHECK(!BG_ValidateClass(&cl));
 cl.perk[0]=-1; CHECK(!BG_ValidateClass(&cl));
 cl.perk[0]=PERK_SECOND_NATURE; cl.attachments[0]=2;
 CHECK(!BG_ValidateClass(&cl)); /* extra capacity cannot invent unsupported attachments */
 cl=*BG_Class(1); cl.attachments[0]=BG_ATTACHMENT_REDDOT; CHECK(!BG_ValidateClass(&cl));
 before=copy;
 Com_sprintf(text,sizeof(text),"2|%i|%i|%i|2|%i|2|1|1|0|0|0|Duplicate",WP_MACHINEGUN,WP_SHOTGUN,WP_FRAG,WP_FLASH);
 CHECK(!BG_ParseClass(text,&copy));
 CHECK(!memcmp(&before,&copy,sizeof(copy)));
 CHECK(BG_AttachmentCount(3)==2 && BG_AttachmentCount(0)==0);
 CHECK(!BG_HasPerk(&ps,-1) && !BG_HasPerk(&ps,0) && !BG_HasPerk(&ps,BG_PERK_COUNT));
}
/* Muscle Memory is Quick Reload under the ID classes were saved with, plus
 * MW2's Sleight of Hand Pro aim. A class saved before the rename, in either
 * format, has it: half its reload, and the aim 1.5 times as fast. */
#define QUICK_RELOAD_SAVED_ID 1	/* the number a class saved with Quick Reload holds */
static void TestMuscleMemory(void) {
 const bg_perkDef_t *perk=BG_Perk(PERK_MUSCLE_MEMORY);
 bg_class_t cl; char text[BG_CLASS_STRING_SIZE]; int version,seq,base;
 CHECK(PERK_MUSCLE_MEMORY==QUICK_RELOAD_SAVED_ID);
 CHECK(!strcmp(perk->name,"Muscle Memory"));
 CHECK(strstr(perk->description,"Half reload time") && strstr(perk->description,"Aims in and out 1.5x as fast"));
 /* MW2's numbers: perk_weapReloadMultiplier 0.5 (0x7BDDAC) and
  * perk_quickDrawSpeedScale 1.5 (0x72E79C) */
 CHECK(perk->reloadPercent==50 && perk->adsSpeedScale==BG_QUICKDRAW_SPEED_SCALE && BG_QUICKDRAW_SPEED_SCALE==1.5f);
 for(version=1;version<=2;version++) {
  if(version==1) Com_sprintf(text,sizeof(text),"1|%i|%i|%i|2|%i|2|%i|0|0|Saved",
   WP_MACHINEGUN,WP_SHOTGUN,WP_FRAG,WP_FLASH,QUICK_RELOAD_SAVED_ID);
  else Com_sprintf(text,sizeof(text),"2|%i|%i|%i|2|%i|2|0|%i|0|0|0|Saved",
   WP_MACHINEGUN,WP_SHOTGUN,WP_FRAG,WP_FLASH,QUICK_RELOAD_SAVED_ID);
  CHECK(BG_ParseClass(text,&cl) && cl.perk[version-1]==PERK_MUSCLE_MEMORY);
  memset(&ps,0,sizeof(ps)); BG_ApplyClass(&ps,&cl);
  CHECK(BG_HasPerk(&ps,PERK_MUSCLE_MEMORY) && BG_AdsSpeedScale(&ps)==BG_QUICKDRAW_SPEED_SCALE);
  /* every reload segment of the SPAS halved, rounded up, as before the rename */
  ps.weapon=WP_SHOTGUN;
  for(seq=0;seq<RSEQ_COUNT;seq++) {
   ps.perks=0; base=BG_ReloadSegmentTime(&ps,seq);
   BG_ApplyClass(&ps,&cl); ps.weapon=WP_SHOTGUN;
   CHECK(BG_ReloadSegmentTime(&ps,seq)==(base+1)/2);
  }
 }
}
static int Reload(int weapon,int perk,int step) {
 int total=0,stock,elapsed=0;
 Ready(weapon,perk); ps.ammo[weapon]=0; stock=ps.ammoReserve[weapon]; PM_BeginReload();
 while(ps.weaponstate==WEAPON_RELOADING && total<30000) {
  Step(step); total+=step;
  CHECK(ps.ammo[weapon]+ps.ammoReserve[weapon]==stock);
  CHECK(ps.ammo[weapon]>=0 && ps.ammo[weapon]<=BG_WeaponMagSize(weapon));
  elapsed=ps.weaponAnimTime;
 }
 CHECK(total<30000 && ps.weaponstate==WEAPON_READY && elapsed==-1);
 CHECK(ps.ammo[weapon]==BG_WeaponMagSize(weapon)); return total;
}
static void TestReload(void) {
 const int steps[]={1,7,16,33};
 int i,j,weapon,base,fast,seat,mode,perk;
 const bg_weaponNote_t *n;
 for(i=0;i<BG_ClassWeaponCount();i++) {
  weapon=BG_ClassWeapon(i);
  base=Reload(weapon,PERK_NONE,1); fast=Reload(weapon,PERK_MUSCLE_MEMORY,1);
  CHECK(abs(base-2*fast)<=BG_WeaponMagSize(weapon)+RSEQ_COUNT);
  for(j=1;j<ARRAY_LEN(steps);j++) Reload(weapon,PERK_MUSCLE_MEMORY,steps[j]);
  for(perk=PERK_NONE;perk<=PERK_MUSCLE_MEMORY;perk++) for(mode=0;mode<3;mode++) {
   Ready(weapon,perk); ps.ammo[weapon]=1; PM_BeginReload();
   ps.weaponAnimSeq=RSEQ_LOOP; n=PM_SegNotes(weapon,RSEQ_LOOP);
   while(n->note!=WNOTE_NONE && n->note!=WNOTE_MAG_IN)n++;
   CHECK(n->note==WNOTE_MAG_IN); seat=BG_ReloadTime(&ps,n->time); CHECK(seat>0);
   ps.weaponAnimTime=seat-1; ps.weaponTime=BG_ReloadSegmentTime(&ps,RSEQ_LOOP);
   if(mode==0)move.cmd.weapon=ps.stats[STAT_SLOT_SECONDARY];
   else if(mode==1)ps.pm_flags|=PMF_SPRINTING;
   else ps.stats[STAT_LADDER]=LADDER_ATTACHED;
   Step(1);
   CHECK(ps.weaponTime==0 || ps.weaponstate==WEAPON_RAISING);
   CHECK(ps.ammo[weapon]==1); /* the same finish-before-fill ordering */
   if(mode==0)CHECK(ps.weapon==ps.stats[STAT_SLOT_SECONDARY]);
   if(mode==1)CHECK(ps.weaponstate==WEAPON_SPRINTING);
   if(mode==2)CHECK(ps.weaponstate==WEAPON_LADDER);
  }
  Ready(weapon,PERK_MUSCLE_MEMORY);
  move.cmd.weapon=ps.stats[STAT_SLOT_SECONDARY]; Step(1);
  CHECK(ps.weaponTime==BG_WeaponDropTime(weapon));
  move.cmd.weapon=weapon; Step(1); CHECK(ps.weaponstate==WEAPON_READY && ps.weaponTime==0);
 }
 /* Fire-cycle notes are not reload notes even on bolt/pump weapons. */
 for(i=0;i<2;i++) {
  weapon=i ? WP_M40A3 : WP_SHOTGUN; Ready(weapon,PERK_MUSCLE_MEMORY);
  ps.weaponstate=WEAPON_BOLTING; ps.weaponAnimSeq=ASEQ_FIRE;
  ps.stats[STAT_UNCHAMBERED]=1<<weapon;
  for(n=PM_SegNotes(weapon,ASEQ_FIRE);n->note!=WNOTE_BOLT_CLOSED && n->note!=WNOTE_NONE;n++);
  CHECK(n->note==WNOTE_BOLT_CLOSED);
  ps.weaponAnimTime=n->time/2; Step(1); CHECK(ps.stats[STAT_UNCHAMBERED]&(1<<weapon));
  ps.weaponAnimTime=n->time-1; Step(1); CHECK(!(ps.stats[STAT_UNCHAMBERED]&(1<<weapon)));
 }
}
static void TestFootsteps(void) {
 int silent,water,metal,seq,bob=0;
 for(water=0;water<3;water++) for(metal=0;metal<2;metal++) for(silent=0;silent<2;silent++) {
  Ready(WP_MACHINEGUN,silent ? PERK_SILENT_FOOTSTEPS : PERK_NONE);
  ps.groundEntityNum=ENTITYNUM_WORLD; ps.velocity[0]=200; move.cmd.forwardmove=pml.forwardmove=127;
  ps.speed=BG_PLAYER_SPEED;	/* g_speed: MW2's cycle rate is speed over the posture's most */
  move.waterlevel=water; pml.groundTrace.surfaceFlags=metal ? SURF_METALSTEPS : 0;
  ps.bobCycle=63; pml.msec=10; seq=ps.eventSequence; PM_Footsteps();
  CHECK(ps.eventSequence-seq==(silent ? 0 : 1));
  if(!silent)bob=ps.bobCycle; else CHECK(ps.bobCycle==bob);
 }
 Ready(WP_MACHINEGUN,PERK_SILENT_FOOTSTEPS);
 seq=ps.eventSequence; PM_AddEvent(EV_FOOTSPLASH); PM_AddEvent(EV_FOOTWADE); PM_AddEvent(EV_SWIM);
 CHECK(ps.eventSequence==seq);
 PM_AddEvent(EV_FIRE_WEAPON); CHECK(ps.eventSequence==seq+1);
 PM_AddEvent(EV_FALL_FAR); CHECK(ps.eventSequence==seq+2); /* never suppress the damage event */
 /* A landing under MW2's hard height is a footstep, which Inaudible filters;
  * from it up it is the landing event, which it does not. */
 Ready(WP_MACHINEGUN,PERK_SILENT_FOOTSTEPS); ps.gravity=800;
 pml.previous_velocity[2]=-sqrt(2*ps.gravity*(BG_HARD_LAND_HEIGHT-3));
 PM_CrashLand(); CHECK(ps.eventSequence==0 && ps.legsTimer==TIMER_LAND);
 Ready(WP_MACHINEGUN,PERK_SILENT_FOOTSTEPS); ps.gravity=800;
 pml.previous_velocity[2]=-sqrt(2*ps.gravity*(BG_HARD_LAND_HEIGHT+3));
 PM_CrashLand(); CHECK(ps.eventSequence==1 && ps.events[0]==EV_FALL_SHORT);
}
static void ClearTrace(trace_t *tr,const vec3_t start,const vec3_t mins,
 const vec3_t maxs,const vec3_t end,int pass,int mask) {
 (void)start;(void)mins;(void)maxs;(void)pass;(void)mask;
 memset(tr,0,sizeof(*tr));tr->fraction=1;VectorCopy(end,tr->endpos);
 tr->entityNum=ENTITYNUM_NONE;
}
static int NoContents(const vec3_t point,int pass) { (void)point;(void)pass;return 0; }
static void MovementReady(int perk) {
 Ready(WP_MACHINEGUN,perk);ps.speed=BG_PLAYER_SPEED;ps.gravity=800;
 move.trace=ClearTrace;move.pointcontents=NoContents;move.cmd.forwardmove=pml.forwardmove=127;
 pml.frametime=.01f;pml.msec=10;
 VectorSet(pml.forward,1,0,0);VectorSet(pml.right,0,-1,0);
 VectorSet(pml.groundTrace.plane.normal,0,0,1);
 pml.walking=pml.groundPlane=qtrue;ps.groundEntityNum=ENTITYNUM_WORLD;
}
/* Lightweight is MW2's: 1.07 on the class speed, which only the walk reads
 * (and Peace's wading clamp, a fraction of that walk). The air, a ladder,
 * swimming, the jump and gravity never see it. */
static void TestMovement(void) {
 const int flags[]={0,PMF_SPRINTING,PMF_ADS,PMF_DUCKED,PMF_ADS|PMF_DUCKED,PMF_PRONE,PMF_ADS|PMF_PRONE};
 int i,j,boost,mode;
 float base,fast,normalSpeed=0,jump=0,scale,air;
 vec3_t falling={0,0,0};
 CHECK(BG_MoveClassScale(NULL)==1.0f);
 MovementReady(PERK_NONE);
 for(i=0;i<ARRAY_LEN(flags);i++) {
  SetFlags(flags[i]);ps.perks=0;base=PM_WalkScale(127,0);air=PM_AirScale(127,0);
  ps.perks=1<<(PERK_LIGHTWEIGHT-1);fast=PM_WalkScale(127,0);
  CHECK(fabs(fast-base*1.07f)<.0001f);
  CHECK(PM_AirScale(127,0)==air);			/* not in the air */
  for(j=0;j<1000;j++) { CHECK(PM_WalkScale(127,0)==fast);CHECK(ps.speed==BG_PLAYER_SPEED); }
  /* Diagonal input retains normalization; the perk is not per-axis. */
  scale=PM_WalkScale(127,127);
  CHECK(fabs(scale*sqrt(2.0f)-fast)<.0001f);
 }
 CHECK(PM_WalkScale(0,0)==0);
 /* Exercise real accelerators and caps, not just the scaling helper:
  * 0-4 the walk (run, sprint, aim, crouch, crouched aim), 5-6 wading,
  * 7 swimming, 8 a ladder, 9-10 MW2's crawl (prone, prone with a scope). */
 for(mode=0;mode<11;mode++) for(boost=0;boost<2;boost++) {
  MovementReady(boost ? PERK_LIGHTWEIGHT : PERK_NONE);
  if(mode<5)SetFlags(flags[mode]);
  if(mode>=9)SetFlags(flags[mode-4]);
  if(mode>=5 && mode<=7)move.waterlevel=mode-4;
  if(mode>=7 && mode<=8)pml.walking=pml.groundPlane=qfalse;
  if(mode==8)VectorSet(pml.ladderNormal,-1,0,0);
  for(j=0;j<300;j++) {
   /* this Pmove step's copies, as PmoveSingle sets them: the moves, and the
    * aim and the stance the last step left (PM_WalkAimed), a steady state */
   pml.rightmove=move.cmd.rightmove; pml.forwardmove=move.cmd.forwardmove;
   pml.aimedBefore=(ps.pm_flags&PMF_ADS)!=0; pml.proneBefore=(ps.pm_flags&PMF_PRONE)!=0;
   pml.adsWalking=pml.aimedBefore && !pml.proneBefore;
   if(mode==8)PM_LadderMove();else if(mode==7)PM_WaterMove();else PM_WalkMove();
   CHECK(ps.speed==BG_PLAYER_SPEED && ps.gravity==800);
   CHECK(ps.weaponstate==WEAPON_READY && ps.weaponTime==0);
  }
  scale=VectorLength(ps.velocity);
  if(!boost)normalSpeed=scale;
  else if(mode<=6 || mode>=9)CHECK(fabs(scale-normalSpeed*1.07f)<.01f);
  else CHECK(fabs(scale-normalSpeed)<.01f);
  if(mode>=9)CHECK(fabs(scale-BG_PLAYER_SPEED*BG_PRONE_SPEED_SCALE*(mode==10 ? BG_ADS_SPEED_SCALE : 1)*
   BG_MoveClassScale(&ps))<.01f);
 }
 /* The jump impulse and gravity are not speed multipliers, and neither is
  * an air push. With no movement input, an existing falling/knockback
  * velocity is also unchanged. */
 for(boost=0;boost<2;boost++) {
  MovementReady(boost ? PERK_LIGHTWEIGHT : PERK_NONE);move.cmd.upmove=127;
  CHECK(PM_CheckJump());CHECK(ps.velocity[2]==BG_JumpVelocity(&ps) && ps.velocity[2]>0);
  PM_AirMove();if(!boost)jump=ps.velocity[2];else CHECK(ps.velocity[2]==jump);
  if(!boost)air=ps.velocity[0];else CHECK(ps.velocity[0]==air && air>0);
  MovementReady(boost ? PERK_LIGHTWEIGHT : PERK_NONE);
  move.cmd.forwardmove=0;pml.walking=pml.groundPlane=qfalse;
  VectorSet(ps.velocity,100,200,-300);PM_AirMove();
  if(!boost)VectorCopy(ps.velocity,falling);else CHECK(VectorCompare(ps.velocity,falling));
  CHECK(BG_ReloadTime(&ps,1234)==1234);
 }
}
int main(void) {
 TestCatalog(); TestMuscleMemory(); TestReload(); TestFootsteps(); TestMovement();
 printf("PASS: %d perk catalog, persistence, timing, cancel, footstep and movement checks\n",checks);return 0;
}
