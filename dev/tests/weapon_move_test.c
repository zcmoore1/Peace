/* MW2's weapon movement: the first-person gun moved and turned by the stance,
 * the speed and the strafe, from the weapon file's standMove, strafeMove,
 * duckedOfs, proneMove and the rest, at its posMoveRate and posRotRate
 * (BG_WeaponMovement, BG_WeaponMoveOffsets; MW2's 0x57c6b0, 0x57c2b0, 0x57c3e0,
 * 0x57c580, 0x57d020 and 0x57d120). Every number is read from the table the
 * code keeps (BG_WeaponMoveDef) and from the game's own constants; the
 * arithmetic the code is held to is written out here apart from it.
 *
 * The owner's gflip is in here with no name in any code: go prone on the move
 * during a swap, and sprint out of it as the next gun starts to come up. The
 * move made lying down throws the gun wide at the prone rates; the sprint
 * stands the player up on its first command, so from there the gun comes
 * home at the standing rates, four and five times slower, turning back as it
 * rises. Only buttons are pressed, through the real Pmove on the loadout
 * suite's flat floor. */
#define main LoadoutTests
#include "loadout_test.c"
#undef main

static const int rates[] = { 8, 16, 33 };
static const int twins[] = { WP_MACHINEGUN, WP_SHOTGUN, WP_ROCKET_LAUNCHER, WP_M40A3, WP_M16, WP_MASTERKEY, WP_G19 };
static const int plain[] = { WP_NONE, WP_GAUNTLET, WP_RAILGUN, WP_LIGHTNING, WP_FRAG, WP_FLASH, WP_SEMTEX, WP_KNIFE,
 WP_THROWING_KNIFE, WP_TACTICAL_INSERTION };

/* MW2's arithmetic, a frame of it. The stance picks the minimum speed. Lying
 * down or crouched the target has the stance's own offset, the crouch's read
 * first (0x57c34d), and adsAimPitch times the aim fraction on its pitch
 * (0x57c3bf). Moving (both speeds above the minimum, 0x57c726-0x57c73b), off a
 * ladder (0x57c7b7) and not reloading (0x57c7bb), it has the stance's move and
 * turn times how fast, and the strafe's times how much of the speed is
 * sideways; the turns are scaled by how far from aimed the gun is
 * (0x57c471-0x57c4a7). Then each kept value closes its rate times the frame of
 * what is left, at most all of it (0x57c5d8-0x57c69a). */
typedef struct { float ang[3], org[3]; } kept_t;
static void Model(kept_t *k, const bg_weaponMoveDef_t *d, int prone, int crouch, int ladder, int reloading,
  float xy, float speed, float side, float ads, float dt) {
 float posT[3]={0,0,0}, rotT[3]={0,0,0}, min, frac, strafe, pr, rr;
 const float *mv, *rt;
 int i;
 min=prone ? d->proneMoveMinSpeed : crouch ? d->duckedMoveMinSpeed : d->standMoveMinSpeed;
 if(prone || crouch) {
  for(i=0;i<3;i++) posT[i]+=crouch ? d->duckedOfs[i] : d->proneOfs[i];
  rotT[0]+=d->adsAimPitch*ads;
 }
 if(xy>min && speed>min && !ladder && !reloading) {
  mv=prone ? d->proneMove : crouch ? d->duckedMove : d->standMove;
  rt=prone ? d->proneRot : crouch ? d->duckedRot : d->standRot;
  frac=(xy-min)/(speed-min);
  if(frac>1) frac=1;
  strafe=side*frac/xy;
  for(i=0;i<3;i++) {
   posT[i]+=mv[i]*frac+d->strafeMove[i]*strafe;
   rotT[i]+=(rt[i]*frac+d->strafeRot[i]*strafe)*(1-ads);
  }
 }
 pr=(prone ? d->posProneMoveRate : d->posMoveRate)*dt;
 rr=(prone ? d->posProneRotRate : d->posRotRate)*dt;
 if(pr>1) pr=1;
 if(rr>1) rr=1;
 for(i=0;i<3;i++) {
  k->org[i]+=(posT[i]-k->org[i])*pr;
  k->ang[i]+=(rotT[i]-k->ang[i])*rr;
 }
}
static int Close(float a, float b) { return fabs(a-b)<=.002f+.0005f*fabs(b); }
static int Same(const bg_weaponMove_t *m, const kept_t *k) {
 int i;
 for(i=0;i<3;i++) if(!Close(m->ang[i],k->ang[i]) || !Close(m->org[i],k->org[i])) return 0;
 return 1;
}
static int Zero3(const float *v) { return v[0]==0 && v[1]==0 && v[2]==0; }

/* The table: each gun that models an MW2 gun has that gun's row; anything
 * else is moved toward nothing. Every row is thrown furthest, and comes back
 * fastest, lying down: the prone rates are above the standing ones, and the
 * prone move and turn are the largest the row has. */
static void TestTable(void) {
 int i;
 for(i=0;i<ARRAY_LEN(twins);i++) {
  const bg_weaponMoveDef_t *d=BG_WeaponMoveDef(twins[i]);
  CHECK(d->weapon==twins[i]);
  CHECK(d->posMoveRate>0 && d->posRotRate>0);
  CHECK(d->posProneMoveRate>d->posMoveRate && d->posProneRotRate>d->posRotRate);
  CHECK(VectorLength(d->proneMove)>VectorLength(d->duckedMove) && VectorLength(d->proneMove)>VectorLength(d->standMove));
  CHECK(VectorLength(d->proneRot)>90 && Zero3(d->standRot) && Zero3(d->duckedRot));
  CHECK(d->standMoveMinSpeed>=0 && d->duckedMoveMinSpeed>=0 && d->proneMoveMinSpeed>=0);
 }
 for(i=0;i<ARRAY_LEN(plain);i++) {
  const bg_weaponMoveDef_t *d=BG_WeaponMoveDef(plain[i]);
  CHECK(d->weapon==WP_NONE && d==BG_WeaponMoveDef(WP_NUM_WEAPONS+3));
  CHECK(Zero3(d->standMove) && Zero3(d->standRot) && Zero3(d->strafeMove) && Zero3(d->strafeRot));
  CHECK(Zero3(d->duckedOfs) && Zero3(d->duckedMove) && Zero3(d->duckedRot));
  CHECK(Zero3(d->proneOfs) && Zero3(d->proneMove) && Zero3(d->proneRot) && d->adsAimPitch==0);
  CHECK(d->posMoveRate>0 && d->posRotRate>0 && d->posProneMoveRate>0 && d->posProneRotRate>0);
 }
}

/* A state as the movement reads it: the stance's flags, the velocity, the
 * view, the player's speed, the ladder; and the gun's own state. */
static void Still(playerState_t *s, int weapon, int stance, float xy, float yaw, float dir, float pitch, int ladder) {
 memset(s,0,sizeof(*s));
 s->weapon=weapon; s->weaponstate=WEAPON_READY; s->speed=BG_PLAYER_SPEED;
 s->pm_flags=stance==2 ? PMF_PRONE : stance==1 ? PMF_DUCKED : 0;
 s->viewangles[PITCH]=pitch; s->viewangles[YAW]=yaw;
 s->velocity[0]=xy*cos((yaw+dir)*M_PI/180); s->velocity[1]=xy*sin((yaw+dir)*M_PI/180);
 if(ladder) s->stats[STAT_LADDER]=LADDER_ATTACHED;
}

/* The arithmetic, against the model: every gun's row and a gun with none, in
 * each stance, from rest to a sprint's speed, moving ahead, back, to either
 * side and between, from the hip to fully aimed, on and off a ladder, in and
 * out of a reload, at frames from 1 to 66ms (at 40ms and over the prone rates
 * close all of what is left). `dir` is the move's direction left of the view's;
 * the model takes the speed to the right from it and the code from the
 * velocity and the view's angles (0x41d760, the view's right). */
static void TestArithmetic(void) {
 static const float speeds[]={ 0, 1, 12, 0.15f*BG_PLAYER_SPEED, 0.5f*BG_PLAYER_SPEED, BG_PLAYER_SPEED, 1.5f*BG_PLAYER_SPEED };
 static const float dirs[]={ 0, 45, 90, 180, 270 };
 static const float aims[]={ 0, 0.25f, 0.5f, 0.75f, 1 };
 static const int frames[]={ 1, 8, 16, 17, 33, 40, 50, 66 };
 int g, stance, sp, di, ai, fr, flags, n;
 for(g=0;g<=ARRAY_LEN(twins);g++) {
  int weapon=g<ARRAY_LEN(twins) ? twins[g] : WP_RAILGUN;
  const bg_weaponMoveDef_t *d=BG_WeaponMoveDef(weapon);
  for(stance=0;stance<3;stance++) for(sp=0;sp<ARRAY_LEN(speeds);sp++) for(di=0;di<ARRAY_LEN(dirs);di++)
  for(ai=0;ai<ARRAY_LEN(aims);ai++) for(fr=0;fr<ARRAY_LEN(frames);fr++) for(flags=0;flags<4;flags++) {
   playerState_t s;
   bg_weaponMove_t m={ { 5, -30, 20 }, { 1, -2, 3 } };
   kept_t k={ { 5, -30, 20 }, { 1, -2, 3 } };
   float xy=speeds[sp], dt=frames[fr]*0.001f, side=-xy*sin(dirs[di]*M_PI/180);
   Still(&s,weapon,stance,xy,37,dirs[di],di==1 ? -40 : 15,flags&1);
   if(flags&2) { s.weaponstate=WEAPON_RELOADING; s.weaponAnimSeq=RSEQ_LOOP; }
   xy=sqrt(s.velocity[0]*s.velocity[0]+s.velocity[1]*s.velocity[1]);
   for(n=0;n<3;n++) {
    BG_WeaponMovement(&m,&s,&s,xy,aims[ai],dt);
    Model(&k,d,stance==2,stance==1,flags&1,(flags&2)!=0,xy,BG_PLAYER_SPEED,side,aims[ai],dt);
    if(!Same(&m,&k)) fprintf(stderr,"weapon %d stance %d speed %.0f dir %.0f aim %.2f %dms flags %d frame %d: "
     "ang %.4f %.4f %.4f / %.4f %.4f %.4f org %.4f %.4f %.4f / %.4f %.4f %.4f\n",weapon,stance,xy,dirs[di],aims[ai],
     frames[fr],flags,n,m.ang[0],m.ang[1],m.ang[2],k.ang[0],k.ang[1],k.ang[2],m.org[0],m.org[1],m.org[2],k.org[0],k.org[1],k.org[2]);
    CHECK(Same(&m,&k));
   }
  }
 }
}

/* The same against rows no gun has, so that every field is told from every
 * other: three different minimum speeds, none of them 0, a turn for the
 * crouch and for standing, a strafe along every axis, an aim pitch. With a
 * minimum the gun is moved only above it, by how far above it the speed is
 * of how far above it the player's speed is; a player whose own speed is at
 * or under the minimum is never moved (0x57c731-0x57c73b). */
static void TestEveryField(void) {
 static const bg_weaponMoveDef_t made={ WP_NONE,
  { 1, -2, 3 }, { -4, 5, -6 }, { 7, -8, 9 }, { -10, 11, -12 },
  { 13, -14, 15 }, { -16, 17, -18 }, { 19, -20, 21 },
  { -22, 23, -24 }, { 25, -26, 27 }, { -28, 29, -30 },
  5, 21, 40, 60, 20, 7, 33, -3 };
 static const float speeds[]={ 0, 10, 20, 21, 40, 41, 60, 61, 0.5f*BG_PLAYER_SPEED, BG_PLAYER_SPEED, 1.5f*BG_PLAYER_SPEED };
 static const float dirs[]={ 0, 45, 90, 180, 270 };
 static const float aims[]={ 0, 0.3f, 1 };
 static const int frames[]={ 8, 33, 50 };
 static const int own[]={ BG_PLAYER_SPEED, 60, 30, 0 };
 int stance, sp, di, ai, fr, ow, flags, n;
 for(stance=0;stance<3;stance++) for(sp=0;sp<ARRAY_LEN(speeds);sp++) for(di=0;di<ARRAY_LEN(dirs);di++)
 for(ai=0;ai<ARRAY_LEN(aims);ai++) for(fr=0;fr<ARRAY_LEN(frames);fr++) for(ow=0;ow<ARRAY_LEN(own);ow++) for(flags=0;flags<4;flags++) {
  playerState_t s;
  bg_weaponMove_t m={ { 5, -30, 20 }, { 1, -2, 3 } };
  kept_t k={ { 5, -30, 20 }, { 1, -2, 3 } };
  float xy=speeds[sp], dt=frames[fr]*0.001f, side=-xy*sin(dirs[di]*M_PI/180);
  Still(&s,WP_SHOTGUN,stance,xy,-110,dirs[di],0,flags&1);
  s.speed=own[ow];
  xy=sqrt(s.velocity[0]*s.velocity[0]+s.velocity[1]*s.velocity[1]);
  for(n=0;n<3;n++) {
   BG_WeaponMoveStep(&m,&made,&s,(flags&2)!=0,xy,aims[ai],dt);
   Model(&k,&made,stance==2,stance==1,flags&1,(flags&2)!=0,xy,own[ow],side,aims[ai],dt);
   if(!Same(&m,&k)) fprintf(stderr,"made row: stance %d speed %.0f of %d dir %.0f aim %.2f %dms flags %d frame %d\n",
    stance,xy,own[ow],dirs[di],aims[ai],frames[fr],flags,n);
   CHECK(Same(&m,&k));
  }
 }
}

/* MW2's RELOADING is a magazine's reload and a shell's loop: a segmented
 * reload's start and end are other states of MW2's, and the gun is moved
 * through them. The gun's row is the one of the gun the view shows: the gun
 * under the knife, and none with equipment in hand. */
static void TestStates(void) {
 playerState_t s, gun;
 bg_weaponMove_t loop, start, end, ready;
 const bg_weaponMoveDef_t *d=BG_WeaponMoveDef(WP_SHOTGUN);
 int seq;
 CHECK(BG_WeaponReloadSegLength(WP_SHOTGUN,RSEQ_START)>0 && BG_WeaponReloadSegLength(WP_SHOTGUN,RSEQ_END)>0);
 Still(&s,WP_SHOTGUN,2,0.15f*BG_PLAYER_SPEED,0,0,0,0);
 for(seq=-1;seq<3;seq++) {
  bg_weaponMove_t *m=seq<0 ? &ready : seq==RSEQ_START ? &start : seq==RSEQ_LOOP ? &loop : &end;
  gun=s;
  if(seq>=0) { gun.weaponstate=WEAPON_RELOADING; gun.weaponAnimSeq=seq; }
  memset(m,0,sizeof(*m));
  BG_WeaponMovement(m,&s,&gun,0.15f*BG_PLAYER_SPEED,0,0.008f);
 }
 CHECK(!memcmp(&start,&ready,sizeof(ready)) && !memcmp(&end,&ready,sizeof(ready)));
 CHECK(fabs(ready.ang[YAW])>1 && loop.ang[YAW]==0 && fabs(loop.org[0]-d->proneOfs[0]*d->posProneMoveRate*0.008f)<.0001f);
 /* the M300's one segment is MW2's RELOADING */
 gun=s; gun.weapon=WP_M40A3; gun.weaponstate=WEAPON_RELOADING; gun.weaponAnimSeq=RSEQ_LOOP;
 memset(&loop,0,sizeof(loop)); BG_WeaponMovement(&loop,&s,&gun,0.15f*BG_PLAYER_SPEED,0,0.008f);
 CHECK(loop.ang[YAW]==0);
 /* the knife is drawn over the gun: the gun's row moves it; a frag in hand has none */
 FlatReady(WP_SHOTGUN,WP_M40A3);
 FlatMove(0,0,0,BUTTON_MELEE,8);
 CHECK(ps.weapon==WP_KNIFE && BG_WeaponMoveDef(BG_ViewmodelWeapon(&ps))->weapon==WP_SHOTGUN);
 memset(&ready,0,sizeof(ready)); memset(&loop,0,sizeof(loop));
 BG_WeaponMovement(&ready,&s,&ps,0.15f*BG_PLAYER_SPEED,0,0.008f);
 BG_WeaponMoveStep(&loop,d,&s,qfalse,0.15f*BG_PLAYER_SPEED,0,0.008f);
 CHECK(fabs(ready.ang[YAW])>1 && !memcmp(&ready,&loop,sizeof(ready)));
 FlatReady(WP_SHOTGUN,WP_M40A3);
 while(ps.weapon!=WP_FRAG && ps.commandTime<2000) FlatMove(0,0,0,BUTTON_LETHAL,8);
 CHECK(ps.weapon==WP_FRAG && BG_WeaponMoveDef(BG_ViewmodelWeapon(&ps))->weapon==WP_NONE);
 memset(&ready,0,sizeof(ready)); BG_WeaponMovement(&ready,&s,&ps,0.15f*BG_PLAYER_SPEED,0,0.008f);
 CHECK(VectorCompare(ready.ang,vec3_origin) && VectorCompare(ready.org,vec3_origin));
}

/* What is drawn of the kept movement: all of it at the hip, half a quarter
 * aimed, none from half aimed on (1 - 2 * the aim fraction, 0x57d036-0x57d054
 * and 0x57d130-0x57d14d). */
static void TestOffsets(void) {
 static const float aims[]={ 0, 0.125f, 0.25f, 0.4f, 0.5f, 0.75f, 1 };
 bg_weaponMove_t m={ { 3, 100, -90 }, { -20, 2, -100 } };
 vec3_t ang, off;
 int i, k;
 for(i=0;i<ARRAY_LEN(aims);i++) {
  float hip=aims[i]<0.5f ? 1-2*aims[i] : 0;
  BG_WeaponMoveOffsets(&m,aims[i],ang,off);
  for(k=0;k<3;k++) CHECK(fabs(ang[k]-m.ang[k]*hip)<.0001f && fabs(off[k]-m.org[k]*hip)<.0001f);
 }
}

/* A steady crawl holds the gun at the prone offset and the prone move and
 * turn times the crawl's share of the player's speed; stopped, it is back at
 * the prone offset within a fifth of a second, at the prone rates. */
static void TestCrawl(void) {
 int g, t, i;
 for(g=0;g<ARRAY_LEN(twins);g++) {
  const bg_weaponMoveDef_t *d=BG_WeaponMoveDef(twins[g]);
  playerState_t s;
  bg_weaponMove_t m;
  float crawl=0.15f*BG_PLAYER_SPEED, frac=crawl/BG_PLAYER_SPEED;
  memset(&m,0,sizeof(m));
  Still(&s,twins[g],2,crawl,0,0,0,0);
  for(t=0;t<2000;t+=8) BG_WeaponMovement(&m,&s,&s,crawl,0,0.008f);
  for(i=0;i<3;i++) {
   CHECK(fabs(m.org[i]-(d->proneOfs[i]+d->proneMove[i]*frac))<.01f);
   CHECK(fabs(m.ang[i]-d->proneRot[i]*frac)<.01f);
  }
  Still(&s,twins[g],2,0,0,0,0,0);
  for(t=0;t<200;t+=8) BG_WeaponMovement(&m,&s,&s,0,0,0.008f);
  for(i=0;i<3;i++) CHECK(fabs(m.org[i]-d->proneOfs[i])<.02f*(1+fabs(d->proneMove[i]*frac)) && fabs(m.ang[i])<.02f*(1+fabs(d->proneRot[i]*frac)));
 }
}

/* Inputs' times, not the game's: how long before the next gun's raise the
 * player is lying down, and how long after the raise begins the sprint is
 * pressed. */
#define FLIP_PRONE_BEFORE_MS 40
#define FLIP_SPRINT_AFTER_MS 16

typedef struct {
 float widest;		/* the furthest the gun was turned, lying down, before the sprint (degrees of yaw) */
 float yaw, roll, up;	/* where it was on the sprint's command */
 float after100;	/* how much of that yaw was left 100ms later */
 int home;		/* ms after the sprint that its yaw was within a degree of home */
 int proneMoving;	/* commands lying down and moving before the sprint */
} flip_t;
static int Events(int id, int from) {
 int n=0, seq;
 for(seq=from;seq<ps.eventSequence;seq++) if(ps.events[seq&(MAX_PS_EVENTS-1)]==id) n++;
 return n;
}
/* ms from the command the stance level becomes prone, running, to the first
 * command the player is lying down (the eye's target goes through a crouch) */
static int ToProne(int from, int msec, int run) {
 int t, n;
 FlatReady(from,WP_M40A3);
 for(t=0;t<1500;t+=msec) FlatMove(run ? 127 : 0,0,0,0,msec);
 for(n=0;n<200 && !(ps.pm_flags&PMF_PRONE);n++) FlatMove(run ? 127 : 0,0,0,BUTTON_PRONE,msec);
 CHECK(ps.pm_flags&PMF_PRONE);
 return n*msec;
}
/* The swap from `from` to the M300 (Y pressed at yAt), the stance level prone
 * from proneAt, and forward with sprint pressed FLIP_SPRINT_AFTER_MS into the
 * M300's raise. With `run` the stick is forward throughout. The kept movement
 * is run a frame a command, and held to the model on every one. */
static void Flip(int from, int msec, int run, int proneAt, int yAt, flip_t *out) {
 const bg_weaponMoveDef_t *d=BG_WeaponMoveDef(WP_M40A3), *first=BG_WeaponMoveDef(from);
 bg_weaponMove_t m;
 kept_t k;
 float dt=msec*0.001f, yaw0=0, last=0;
 int t, raise=-1, sprint=-1, ready=-1, entry=-1, seq;
 memset(out,0,sizeof(*out)); out->home=-1;
 memset(&m,0,sizeof(m)); memset(&k,0,sizeof(k));
 FlatReady(from,WP_M40A3);
 for(t=0;t<1500;t+=msec) FlatMove(run ? 127 : 0,0,0,0,msec);
 for(t=0;t<8000;t+=msec) {
  int buttons=0, forward=run ? 127 : 0, prone, crouch;
  float xy, side;
  if(t>=yAt) move.cmd.weapon=WP_M40A3;
  if(raise>=0 && sprint<0 && t-raise>=FLIP_SPRINT_AFTER_MS) sprint=t;
  /* the client's stance is still prone on the sprint's first command; the
   * force-stand event resets it before the next */
  if(t>=proneAt && (sprint<0 || sprint==t)) buttons|=BUTTON_PRONE;
  if(sprint>=0) { buttons|=BUTTON_SPRINT; forward=127; }
  seq=ps.eventSequence;
  FlatMove(forward,0,0,buttons,msec);
  if(raise<0 && ps.weapon==WP_M40A3 && ps.weaponstate==WEAPON_RAISING) raise=t;
  prone=(ps.pm_flags&PMF_PRONE)!=0; crouch=(ps.pm_flags&PMF_DUCKED)!=0;
  xy=FlatSpeed(); side=0;	/* straight ahead: nothing sideways */
  CHECK(fabs(ps.velocity[1])<.001f && ps.viewangles[YAW]==0);
  BG_WeaponMovement(&m,&ps,&ps,xy,0,dt);
  Model(&k,BG_ViewmodelWeapon(&ps)==WP_M40A3 ? d : first,prone,crouch,0,0,xy,BG_PLAYER_SPEED,side,0,dt);
  CHECK(Same(&m,&k));
  if(sprint<0) {
   if(prone && xy>0) out->proneMoving++;
   if(prone && fabs(m.ang[YAW])>out->widest) out->widest=fabs(m.ang[YAW]);
  } else if(t==sprint) {
   /* The sprint stands the player up on its first command (MW2's 0x570B7B
    * clears the stance's flags and its eFlags' bits together), with the
    * force-stand event; the gun goes on coming up. */
   CHECK((ps.pm_flags&PMF_SPRINTING) && !prone && !crouch && Events(EV_STANCE_FORCE_STAND,seq)==1);
   CHECK(ps.weapon==WP_M40A3 && ps.weaponstate==WEAPON_RAISING);
   out->yaw=m.ang[YAW]; out->roll=m.ang[ROLL]; out->up=m.org[2];
   yaw0=last=fabs(m.ang[YAW]);
  } else {
   int n=(t-sprint)/msec;
   CHECK(!prone && (ps.pm_flags&PMF_SPRINTING));
   /* From there it only comes home, at the standing rate: straight ahead
    * the standing gun has no turn to go to, so each frame leaves
    * 1 - posRotRate * dt of the turn it had. */
   CHECK(fabs(m.ang[YAW])<=last+.0001f);
   CHECK(fabs(fabs(m.ang[YAW])-yaw0*pow(1-d->posRotRate*dt,n))<=.002f+.002f*yaw0);
   last=fabs(m.ang[YAW]);
   if(n*msec>=100 && (n-1)*msec<100) out->after100=yaw0>0 ? last/yaw0 : 0;
   if(out->home<0 && last<1) out->home=t-sprint;
   if(ready<0 && ps.weaponstate==WEAPON_READY) ready=t;
   if(entry<0 && ps.weaponstate==WEAPON_SPRINT_IN) entry=t;
   if(t-sprint>1500) break;
  }
 }
 CHECK(raise>=0 && sprint>=0 && ps.weapon==WP_M40A3);
 /* the raise ran its whole time under all of it, and the sprint took the gun the command after */
 CHECK(ready-raise==((BG_WeaponRaiseTime(WP_M40A3)+msec-1)/msec)*msec && entry==ready+msec);
 CHECK(out->home>=0 && fabs(m.ang[YAW])<1 && fabs(m.ang[ROLL])<1 && fabs(m.org[2]-d->standMove[2])<1);
}

/* The gflip's inputs. Running, the swap and the stance timed so that the
 * player is lying down just before the M300 starts to come up (the stance is
 * asked for inside the first gun's drop, or before Y where that drop is
 * shorter than the way down to prone): the move made lying down throws the
 * gun more than a quarter of its prone turn round and far below the view, at
 * the prone rates. The sprint, pressed as the raise begins, stands the player
 * up: the gun is still wide on that command, and it comes home at the
 * standing rates, so a tenth of a second later more than twice as much of the
 * turn is left as the prone rate would have left, and it is a degree from
 * home only some two thirds of a second on, while the gun rises. Standing
 * still through the same buttons, nothing turns: there is no move to throw
 * it. The gun that is going down is moved by its own row until the M300 is
 * in hand, and what it had been moved by is the M300's to bring home. */
static void TestProneSprint(void) {
 static const int from[]={ WP_SHOTGUN, WP_MACHINEGUN };
 int r, f;
 for(r=0;r<ARRAY_LEN(rates);r++) for(f=0;f<ARRAY_LEN(from);f++) {
  const bg_weaponMoveDef_t *d=BG_WeaponMoveDef(WP_M40A3), *first=BG_WeaponMoveDef(from[f]);
  int msec=rates[r], drop=BG_WeaponDropTime(from[f]), lead=ToProne(from[f],msec,1)+FLIP_PRONE_BEFORE_MS;
  float stand=pow(1-d->posRotRate*msec*0.001f,(100+msec-1)/msec), lying=pow(1-d->posProneRotRate*msec*0.001f,(100+msec-1)/msec);
  float turn=fabs(d->proneRot[YAW])<fabs(first->proneRot[YAW]) ? fabs(d->proneRot[YAW]) : fabs(first->proneRot[YAW]);
  float low=fabs(d->proneMove[2])<fabs(first->proneMove[2]) ? fabs(d->proneMove[2]) : fabs(first->proneMove[2]);
  flip_t run, still;
  if(lying<0) lying=0;
  Flip(from[f],msec,1,drop>lead ? drop-lead : 0,drop>lead ? 0 : lead-drop,&run);
  if(getenv("WEAPON_MOVE_FLIP")) printf("%2dms commands, from weapon %2d: lying down and moving for %2d commands, the gun turned up to %5.1f; "
   "on the sprint's command yaw %6.1f roll %6.1f up %6.1f; %2.0f%% of the turn left 100ms on (the prone rate: %2.0f%%); home after %dms\n",
   msec,from[f],run.proneMoving,run.widest,run.yaw,run.roll,run.up,100*run.after100,100*lying,run.home);
  CHECK(run.proneMoving>=FLIP_PRONE_BEFORE_MS/msec);
  CHECK(run.widest>0.25f*turn && fabs(run.yaw)>0.25f*turn);
  CHECK(run.yaw*d->proneRot[YAW]>0 && run.roll*d->proneRot[ROLL]>0 && run.up<-0.25f*low);
  CHECK(fabs(run.after100-stand)<.01f && run.after100>2*lying);
  CHECK(run.home>400 && run.home<1200);
  Flip(from[f],msec,0,drop>lead ? drop-lead : 0,drop>lead ? 0 : lead-drop,&still);
  CHECK(still.proneMoving==0 && still.widest<1 && fabs(still.yaw)<1 && fabs(still.roll)<1 && fabs(still.up)<2);
 }
}

int main(void) {
 TestTable();
 TestArithmetic();
 TestEveryField();
 TestStates();
 TestOffsets();
 TestCrawl();
 TestProneSprint();
 printf("PASS: %d weapon movement checks (MW2's stance offsets and rates; the prone sprint at 8, 16 and 33ms commands)\n",checks);
 return 0;
}
