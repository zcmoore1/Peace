/* Real quick-action renderer, clip loader, shipped MD3 tags and PM_Weapon.
 * Art must follow the hit/release/cancel, never change gameplay to fit itself. */
#include "../../code/cgame/cg_weapons.c"
cg_t cg;
cgs_t cgs;
static refEntity_t rendered[2];
static orientation_t grips[1024], sampledGrip;
static int draws, checks, hasGrip, frameCount;
static FILE *input;
static weaponInfo_t weapon;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); exit(1); } } while(0)
#define NEAR(a,b) CHECK(fabs((a)-(b))<.001f)
void QDECL Com_Printf(const char *fmt,...) { (void)fmt; }
void QDECL CG_Printf(const char *fmt,...) { (void)fmt; }
void QDECL Com_Error(int code,const char *fmt,...) { (void)code; (void)fmt; abort(); }
/* What the real CG_AddViewWeapon links beyond the equipment's own picture
 * (TestLadderView): the gun's table and cvars, and a renderer that draws
 * frames (no model poses here: the layers' frame path). The rest is only
 * linked because CG_RegisterWeapon and the gun's effects name it, and is never
 * reached. Everything cg_weapons.c names is defined here, so the test links
 * without dead-section removal as well (MSVC resolves symbols before it
 * discards unreferenced functions; ladder_test.c does the same). */
weaponInfo_t cg_weapons[MAX_WEAPONS];
itemInfo_t cg_items[MAX_ITEMS];
centity_t cg_entities[MAX_GENTITIES];
vmCvar_t cg_drawGun, cg_gun_frame, cg_gun_x, cg_gun_y, cg_gun_z;
vmCvar_t cg_noProjectileTrail, cg_brassTime, cg_oldPlasma, cg_trueLightning;
qboolean trap_R_BuildModelPose(qhandle_t model,int frame,int oldframe,float blend,modelPose_t *out) {
 (void)model; (void)frame; (void)oldframe; (void)blend; (void)out; return qfalse;
}
void trap_R_BlendModelPoses(modelPose_t *out,const modelPose_t *a,float wa,const modelPose_t *b,float wb) {
 (void)out; (void)a; (void)wa; (void)b; (void)wb; abort();
}
void CG_Sights_Apply(int gun,refEntity_t *hand) { (void)gun; (void)hand; }
qboolean CG_Sights_HideViewModel(void) { return qfalse; }
void CG_Sights_AddOptic(int gun,const refEntity_t *hand) { (void)gun; (void)hand; }
void CG_Sights_Register(int gun,const char *path) { (void)gun; (void)path; abort(); }
void QDECL CG_Error(const char *fmt,...) { (void)fmt; abort(); }
qhandle_t trap_R_RegisterModel(const char *name) { (void)name; abort(); return 0; }
qhandle_t trap_R_RegisterShader(const char *name) { (void)name; abort(); return 0; }
sfxHandle_t trap_S_RegisterSound(const char *name,qboolean compressed) { (void)name; (void)compressed; abort(); return 0; }
void trap_R_ModelBounds(clipHandle_t model,vec3_t mins,vec3_t maxs) { (void)model; (void)mins; (void)maxs; abort(); }
void trap_R_AddLightToScene(const vec3_t o,float i,float r,float g,float b) { (void)o;(void)i;(void)r;(void)g;(void)b; abort(); }
void trap_S_AddLoopingSound(int n,const vec3_t o,const vec3_t v,sfxHandle_t sfx) { (void)n;(void)o;(void)v;(void)sfx; abort(); }
void trap_S_StartSound(vec3_t o,int n,int channel,sfxHandle_t sfx) { (void)o;(void)n;(void)channel;(void)sfx; abort(); }
int CG_PointContents(const vec3_t point,int pass) { (void)point; (void)pass; abort(); return 0; }
void CG_Trace(trace_t *tr,const vec3_t a,const vec3_t mins,const vec3_t maxs,const vec3_t b,int skip,int mask) {
 (void)tr;(void)a;(void)mins;(void)maxs;(void)b;(void)skip;(void)mask; abort();
}
void CG_BubbleTrail(vec3_t a,vec3_t b,float spacing) { (void)a; (void)b; (void)spacing; abort(); }
localEntity_t *CG_AllocLocalEntity(void) { abort(); return NULL; }
localEntity_t *CG_SmokePuff(const vec3_t at,const vec3_t vel,float radius,float r,float g,float b,float a,
 float duration,int startTime,int fadeInTime,int leFlags,qhandle_t hShader) {
 (void)at;(void)vel;(void)radius;(void)r;(void)g;(void)b;(void)a;(void)duration;(void)startTime;
 (void)fadeInTime;(void)leFlags;(void)hShader; abort(); return NULL;
}
void CG_PositionRotatedEntityOnTag(refEntity_t *entity,const refEntity_t *parent,qhandle_t parentModel,char *tagName) {
 (void)entity;(void)parent;(void)parentModel;(void)tagName; abort();
}
vmCvar_t cg_tracerChance, cg_tracerWidth, cg_tracerLength, cg_railTrailTime, cg_oldRocket, cg_oldRail;
void trap_CM_BoxTrace(trace_t *tr,const vec3_t a,const vec3_t b,const vec3_t mins,const vec3_t maxs,clipHandle_t model,int mask) {
 (void)tr;(void)a;(void)b;(void)mins;(void)maxs;(void)model;(void)mask; abort();
}
void trap_CM_TransformedBoxTrace(trace_t *tr,const vec3_t a,const vec3_t b,const vec3_t mins,const vec3_t maxs,
 clipHandle_t model,int mask,const vec3_t origin,const vec3_t angles) {
 (void)tr;(void)a;(void)b;(void)mins;(void)maxs;(void)model;(void)mask;(void)origin;(void)angles; abort();
}
clipHandle_t trap_CM_TempBoxModel(const vec3_t mins,const vec3_t maxs) { (void)mins; (void)maxs; abort(); return 0; }
void trap_R_SetColor(const float *rgba) { (void)rgba; abort(); }
void trap_R_AddPolyToScene(qhandle_t shader,int numVerts,const polyVert_t *verts) { (void)shader;(void)numVerts;(void)verts; abort(); }
void trap_SendConsoleCommand(const char *text) { (void)text; abort(); }
void CG_DrawPic(float x,float y,float w,float h,qhandle_t shader) { (void)x;(void)y;(void)w;(void)h;(void)shader; abort(); }
void CG_DrawBigStringColor(int x,int y,const char *text,vec4_t color) { (void)x;(void)y;(void)text;(void)color; abort(); }
int CG_DrawStrlen(const char *text) { (void)text; abort(); return 0; }
float *CG_FadeColor(int start,int total) { (void)start; (void)total; abort(); return NULL; }
const char *CG_Argv(int arg) { (void)arg; abort(); return ""; }
void CG_Bleed(vec3_t origin,int entity) { (void)origin; (void)entity; abort(); }
void CG_ImpactMark(qhandle_t shader,const vec3_t origin,const vec3_t dir,float orientation,float r,float g,float b,float a,
 qboolean alphaFade,float radius,qboolean temporary) {
 (void)shader;(void)origin;(void)dir;(void)orientation;(void)r;(void)g;(void)b;(void)a;(void)alphaFade;(void)radius;
 (void)temporary; abort();
}
localEntity_t *CG_MakeExplosion(vec3_t origin,vec3_t dir,qhandle_t model,qhandle_t shader,int msec,qboolean sprite) {
 (void)origin;(void)dir;(void)model;(void)shader;(void)msec;(void)sprite; abort(); return NULL;
}
void CG_ParticleExplosion(char *anim,vec3_t origin,vec3_t vel,int duration,int sizeStart,int sizeEnd) {
 (void)anim;(void)origin;(void)vel;(void)duration;(void)sizeStart;(void)sizeEnd; abort();
}
void CG_ShotHitVolumes(trace_t *tr,const vec3_t start,const vec3_t end,int skip) { (void)tr;(void)start;(void)end;(void)skip; abort(); }
qboolean CG_EventPlayerView(const centity_t *cent) { (void)cent; abort(); return qfalse; }
void trap_SnapVector(float *v) { int i; for(i=0;i<3;i++) v[i]=rintf(v[i]); }
int trap_FS_FOpenFile(const char *path,fileHandle_t *handle,fsMode_t mode) {
 long size; (void)mode; input=fopen(path,"rb"); CHECK(input!=NULL);
 fseek(input,0,SEEK_END); size=ftell(input); rewind(input); *handle=1; return size;
}
void trap_FS_Read(void *buffer,int size,fileHandle_t handle) {
 (void)handle; CHECK(fread(buffer,1,size,input)==(size_t)size);
}
void trap_FS_FCloseFile(fileHandle_t handle) { (void)handle; fclose(input); }
void trap_R_AddRefEntityToScene(const refEntity_t *entity) {
 CHECK(draws<2); rendered[draws++]=*entity;
}
#define VIEW_HANDS 5	/* the hands a gun with no view model hangs on: tag_weapon at their origin */
int trap_R_LerpTag(orientation_t *tag,clipHandle_t model,int start,int end,float fraction,const char *name) {
 int i,j;
 if(model==VIEW_HANDS) { CHECK(!strcmp(name,"tag_weapon")); memset(tag,0,sizeof(*tag)); AxisClear(tag->axis); return 1; }
 CHECK(model==2 && !strcmp(name,"tag_weapon"));
 CHECK(start>=0 && end>=0 && start<frameCount && end<frameCount && fraction>=0 && fraction<=1);
 if(!hasGrip) { CHECK(start==0 && end==0); return 0; }
 /* The renderer's linear tag interpolation, using the exported binary. */
 for(i=0;i<3;i++) {
  tag->origin[i]=grips[start].origin[i]*(1-fraction)+grips[end].origin[i]*fraction;
  for(j=0;j<3;j++) tag->axis[i][j]=grips[start].axis[i][j]*(1-fraction)+grips[end].axis[i][j]*fraction;
  VectorNormalize(tag->axis[i]);
 }
 sampledGrip=*tag; return 1;
}
static void Draw(playerState_t *ps,int expected) {
 playerState_t before=*ps;
 vec3_t origin,axis[3]; int i,j;
 hasGrip=ps->weapon!=WP_SEMTEX;
 draws=0;CG_EquipmentView(ps,&weapon);
 CHECK(draws==expected && !memcmp(&before,ps,sizeof(before)));
 CHECK(rendered[0].hModel==weapon.handsModel);
 CHECK(rendered[0].renderfx==(RF_DEPTHHACK|RF_FIRST_PERSON|RF_MINLIGHT));
 if(expected!=2) return;
 CHECK(rendered[1].hModel==weapon.weaponModel);
 CHECK(rendered[1].frame==0 && rendered[1].oldframe==0 && rendered[1].backlerp==0 && !rendered[1].pose);
 VectorCopy(rendered[0].origin,origin); AxisCopy(rendered[0].axis,axis);
 if(hasGrip) {
  for(i=0;i<3;i++) VectorMA(origin,sampledGrip.origin[i],rendered[0].axis[i],origin);
  MatrixMultiply(sampledGrip.axis,rendered[0].axis,axis);
 }
 for(i=0;i<3;i++) {
  NEAR(rendered[1].origin[i],origin[i]); NEAR(rendered[1].oldorigin[i],origin[i]);
  for(j=0;j<3;j++) NEAR(rendered[1].axis[i][j],axis[i][j]);
 }
}
static void SameBlade(const refEntity_t *a,const refEntity_t *b) {
 int i,j;
 for(i=0;i<3;i++) {
  NEAR(a->origin[i],b->origin[i]);
  for(j=0;j<3;j++) NEAR(a->axis[i][j],b->axis[i][j]);
 }
}
static void TestHeld(int gun) {
 playerState_t ps; refEntity_t first,ready; vec3_t previous; int t;
 memset(&ps,0,sizeof(ps)); ps.weapon=gun; ps.weaponAction=WA_LETHAL;
 if(BG_WeaponRaiseTime(gun)>0) {
  ps.weaponstate=WEAPON_RAISING;ps.weaponTime=BG_WeaponRaiseTime(gun);
  Draw(&ps,2); first=rendered[1]; VectorCopy(first.origin,previous);
  for(t=BG_WeaponRaiseTime(gun)-1;t>=0;t--) {
   ps.weaponTime=t; Draw(&ps,2);
   CHECK(Distance(previous,rendered[1].origin)<1);
   if(gun==WP_SEMTEX) CHECK(rendered[1].origin[2]>=previous[2]);
   VectorCopy(rendered[1].origin,previous);
  }
  ready=rendered[1]; CHECK(ready.origin[2]>first.origin[2]+15);
 } else {
  /* holdFireTime 0 (the throwing knife's): it is in HOLD, ready, on its press
   * command, so it is never drawn raising. The picture still plays the authored
   * pull-out at its own length from when it is first shown, smoothly, then
   * holds where the pull ends. */
  int start;
  CHECK(gun==WP_THROWING_KNIFE);
  ps.weapon=WP_KNIFE; ps.weaponstate=WEAPON_RAISING; ps.weaponTime=BG_MELEE_DELAY; Draw(&ps,2);
  ps.weapon=gun; ps.weaponstate=WEAPON_READY; ps.weaponTime=0; start=cg.time;
  Draw(&ps,2); first=rendered[1]; VectorCopy(first.origin,previous);
  for(t=1;t<=400;t++) {
   cg.time=start+t; Draw(&ps,2);
   CHECK(Distance(previous,rendered[1].origin)<1); VectorCopy(rendered[1].origin,previous);
  }
  ready=rendered[1]; CHECK(Distance(ready.origin,first.origin)>5);	/* it did move */
  ps.weaponstate=WEAPON_RAISING; ps.weaponTime=0; Draw(&ps,2); SameBlade(&ready,&rendered[1]);	/* where the pull ends */
 }
 ps.weaponstate=WEAPON_READY; Draw(&ps,2); SameBlade(&ready,&rendered[1]);
 cg.time+=1000; Draw(&ps,2); SameBlade(&ready,&rendered[1]);
 ps.weaponstate=WEAPON_DROPPING;ps.weaponTime=BG_HolsterTime(&ps); Draw(&ps,2);
 ps.weaponAction|=WA_FIRED;ps.weaponstate=WEAPON_FIRING;
 for(t=BG_QUICK_ACTION_HOLD;t>=0;t-=8) { ps.weaponTime=t;Draw(&ps,1); }
 ps.weaponAction|=WA_RECOVERING;ps.weaponstate=WEAPON_DROPPING;
 ps.weaponTime=BG_HolsterTime(&ps);Draw(&ps,1);
}
static void TestSlash(void) {
 playerState_t ps; refEntity_t contact,first; vec3_t previous; int t;
 memset(&ps,0,sizeof(ps)); ps.weapon=WP_KNIFE; ps.weaponAction=WA_MELEE;
 ps.weaponstate=WEAPON_RAISING;ps.weaponTime=BG_MELEE_DELAY;
 Draw(&ps,2); first=rendered[1]; VectorCopy(first.origin,previous);
 for(t=BG_MELEE_DELAY-1;t>=0;t--) {
  ps.weaponTime=t;Draw(&ps,2); CHECK(Distance(previous,rendered[1].origin)<1);
  CHECK(rendered[1].origin[1]>=previous[1]); VectorCopy(rendered[1].origin,previous);
 }
 contact=rendered[1]; CHECK(contact.origin[1]>first.origin[1]+18);
 CHECK(contact.axis[0][1]>.8f && fabs(contact.axis[0][2])<.15f); /* horizontal */
 ps.weaponstate=WEAPON_FIRING;ps.weaponAction|=WA_FIRED;
 ps.weaponTime=BG_MELEE_TIME-BG_MELEE_DELAY; Draw(&ps,2); SameBlade(&contact,&rendered[1]);
 for(t=ps.weaponTime-1;t>=0;t--) {
  ps.weaponTime=t;Draw(&ps,2); CHECK(Distance(previous,rendered[1].origin)<1);
  VectorCopy(rendered[1].origin,previous);
 }
 CHECK(rendered[1].origin[2]<-30); /* hand clears the screen for the gun's raise */
}
/* MW2's lunge on the knife's picture: the knife's kind (WDRAW_MELEE_CHARGE,
 * MW2's weapAnim 9) fits its draw and the rest after the hit to the charge's
 * times, BG_MeleeDelay and BG_MeleeTime (100 and 1059), so with no charge
 * clips the slash is the plain knife's at the same fraction of each, whole
 * from the draw's first frame to the hand clearing the screen, no snap at
 * the hit. With charge clips in the config (charge_raise, charge_fire: the
 * loader names no weapon), those are played instead, the plain knife keeping
 * its own. */
static void HandClip(int first,int count) {
 CHECK(rendered[0].frame>=first && rendered[0].frame<first+count);
 CHECK(rendered[0].oldframe>=first && rendered[0].oldframe<first+count);
}
static void TestCharge(void) {
 playerState_t ps,plain; refEntity_t contact; vec3_t previous; int t;
 const int draw=BG_MELEE_CHARGE_DELAY, rest=BG_MELEE_CHARGE_TIME-BG_MELEE_CHARGE_DELAY;
 const int plainDraw=BG_MELEE_DELAY, plainRest=BG_MELEE_TIME-BG_MELEE_DELAY;
 FILE *cfg;
 memset(&ps,0,sizeof(ps)); ps.weapon=WP_KNIFE; ps.weaponAction=WA_MELEE; ps.weaponDraw=WDRAW_MELEE_CHARGE;
 ps.meleeChargeDist=BG_MELEE_RANGE+1;
 CHECK(BG_MeleeDelay(&ps)==draw && BG_MeleeTime(&ps)==BG_MELEE_CHARGE_TIME && BG_WeaponDrawTime(&ps)==draw);
 plain=ps; plain.weaponDraw=WDRAW_NORMAL; plain.meleeChargeDist=0;
 ps.weaponstate=plain.weaponstate=WEAPON_RAISING;
 for(t=draw;t>=0;t--) {
  vec3_t charged;
  ps.weaponTime=t; Draw(&ps,2); VectorCopy(rendered[1].origin,charged);
  if(t<draw) CHECK(Distance(previous,charged)<1);
  VectorCopy(charged,previous);
  /* the plain knife at the same fraction of its own draw, to the nearest ms */
  plain.weaponTime=(int)floor((double)t*plainDraw/draw+0.5); Draw(&plain,2);
  CHECK(Distance(rendered[1].origin,charged)<.5f);
 }
 ps.weaponTime=0; Draw(&ps,2); contact=rendered[1];
 ps.weaponstate=plain.weaponstate=WEAPON_FIRING; ps.weaponAction|=WA_FIRED; plain.weaponAction|=WA_FIRED;
 ps.weaponTime=rest; Draw(&ps,2); SameBlade(&contact,&rendered[1]);	/* the hit: no snap */
 for(t=rest;t>=0;t--) {
  vec3_t charged;
  ps.weaponTime=t; Draw(&ps,2); VectorCopy(rendered[1].origin,charged);
  if(t<rest) CHECK(Distance(previous,charged)<1);
  VectorCopy(charged,previous);
  plain.weaponTime=(int)floor((double)t*plainRest/rest+0.5); Draw(&plain,2);
  CHECK(Distance(rendered[1].origin,charged)<.5f);
 }
 CHECK(previous[2]<-30);	/* the hand clears the screen for the gun's raise */
 /* charge clips: the slash's frames swapped round, so each is told apart */
 cfg=fopen("out/charge-melee.cfg","w"); CHECK(cfg!=NULL);
 fprintf(cfg,"idle 0 1 1 0\nraise 14 7 88.607595 0\nfire 21 37 51.317614 0\n"
  "charge_raise 21 37 51.317614 0\ncharge_fire 14 7 88.607595 0\n");
 fclose(cfg);
 CG_WeapAnim_RegisterClips(WP_KNIFE,2,"out/charge-melee.cfg");
 for(t=draw;t>=0;t-=draw/4) {
  ps.weaponstate=WEAPON_RAISING; ps.weaponTime=t; Draw(&ps,2); HandClip(21,37);
  plain.weaponstate=WEAPON_RAISING; plain.weaponTime=t*plainDraw/draw; Draw(&plain,2); HandClip(14,7);
 }
 ps.weaponstate=WEAPON_RAISING; ps.weaponTime=draw; Draw(&ps,2); CHECK(rendered[0].oldframe==21 && rendered[0].backlerp==1);
 ps.weaponTime=0; Draw(&ps,2); CHECK(rendered[0].frame==21+36 && rendered[0].oldframe==21+36);
 for(t=rest;t>=0;t-=rest/8) {
  ps.weaponstate=WEAPON_FIRING; ps.weaponTime=t; Draw(&ps,2); HandClip(14,7);
  plain.weaponstate=WEAPON_FIRING; plain.weaponTime=t*plainRest/rest; Draw(&plain,2); HandClip(21,37);
 }
 CG_WeapAnim_RegisterClips(WP_KNIFE,2,"assets/baseq3/models/weapons2/throwingknife/melee.cfg");
}
void PickupWeaponStep(pmove_t *move,int msec);
static void TestGameplay(void) {
 playerState_t ps; pmove_t move; bg_class_t cl=*BG_Class(0);
 int t,seq,hit=0,cancel;
 cl.slot[0]=WP_SHOTGUN;cl.slot[1]=WP_M40A3;cl.lethal=WP_THROWING_KNIFE;cl.lethalCount=1;
 for(cancel=0;cancel<2;cancel++) {
  memset(&ps,0,sizeof(ps));memset(&move,0,sizeof(move)); BG_ApplyClass(&ps,&cl);
  ps.stats[STAT_HEALTH]=100;ps.weapon=WP_SHOTGUN;ps.weaponstate=WEAPON_READY;
  move.ps=&ps;move.cmd.weapon=BG_SlotCommand(&ps,SLOT_PRIMARY);move.cmd.buttons=BUTTON_MELEE;
  PickupWeaponStep(&move,1); CHECK(ps.weapon==WP_KNIFE && ps.weaponTime==BG_MELEE_DELAY);
  Draw(&ps,2);hit=0;
  for(t=1;t<=BG_MELEE_TIME;t++) {
   move.cmd.buttons=cancel && t>=40 ? BUTTON_LETHAL : 0;
   seq=ps.eventSequence; PickupWeaponStep(&move,1);
   for(;seq<ps.eventSequence;seq++) if(ps.events[seq&(MAX_PS_EVENTS-1)]==EV_FIRE_WEAPON) {
    CHECK(!cancel && t==BG_MELEE_DELAY && ps.weapon==WP_KNIFE);hit++;
   }
   if(ps.weapon==WP_KNIFE || ps.weapon==WP_THROWING_KNIFE) Draw(&ps,2);
   if(!cancel && t<BG_MELEE_TIME) CHECK(ps.weapon==WP_KNIFE);
  }
  CHECK(hit==!cancel && ps.ammo[WP_THROWING_KNIFE]==1);
  if(cancel) CHECK(ps.weapon==WP_THROWING_KNIFE && ps.weaponstate==WEAPON_READY);
  else CHECK(ps.weapon==WP_SHOTGUN && ps.weaponstate==WEAPON_RAISING && ps.weaponTime==BG_WeaponQuickRaiseTime(WP_SHOTGUN));
 }
 /* a lunge (the command's auto melee answer past player_meleeRange): its
  * draw 100 to the hit, on the command ceil(100 / msec) after the press, the
  * knife over on the command ceil(1159 / msec) after it, at 1ms (drawn every
  * ms with the blade never jumping) and at 8, 16 and 33ms commands */
 {
  static const int msecs[]={1,8,16,33};
  int r;
  for(r=0;r<(int)(sizeof(msecs)/sizeof(msecs[0]));r++) {
   const int m=msecs[r], K=(BG_MELEE_CHARGE_DELAY+m-1)/m, E=(BG_MELEE_CHARGE_TIME+m-1)/m;
   vec3_t previous;
   memset(&ps,0,sizeof(ps));memset(&move,0,sizeof(move)); BG_ApplyClass(&ps,&cl);
   ps.stats[STAT_HEALTH]=100;ps.weapon=WP_SHOTGUN;ps.weaponstate=WEAPON_READY;
   move.ps=&ps;move.cmd.weapon=BG_SlotCommand(&ps,SLOT_PRIMARY);move.cmd.buttons=BUTTON_MELEE;
   move.cmd.meleeChargeDist=BG_MELEE_RANGE+34;
   PickupWeaponStep(&move,m);
   CHECK(ps.weapon==WP_KNIFE && ps.weaponDraw==WDRAW_MELEE_CHARGE && ps.weaponTime==BG_MELEE_CHARGE_DELAY);
   Draw(&ps,2); VectorCopy(rendered[1].origin,previous); hit=0;
   move.cmd.buttons=0; move.cmd.meleeChargeDist=0;
   for(t=1;t<=E;t++) {
    seq=ps.eventSequence; PickupWeaponStep(&move,m);
    for(;seq<ps.eventSequence;seq++) if(ps.events[seq&(MAX_PS_EVENTS-1)]==EV_FIRE_WEAPON) {
     CHECK(t==K && ps.weapon==WP_KNIFE);hit++;
    }
    if(t<E) {
     CHECK(ps.weapon==WP_KNIFE && ps.weaponDraw==WDRAW_MELEE_CHARGE);
     CHECK(ps.weaponstate==(t<K ? WEAPON_RAISING : WEAPON_FIRING));
     Draw(&ps,2);
     if(m==1) CHECK(Distance(previous,rendered[1].origin)<1);
     VectorCopy(rendered[1].origin,previous);
    }
   }
   CHECK(hit==1 && ps.weapon==WP_SHOTGUN && ps.weaponDraw!=WDRAW_MELEE_CHARGE);
   CHECK(ps.weaponstate==WEAPON_RAISING && ps.weaponTime==BG_WeaponQuickRaiseTime(WP_SHOTGUN));
  }
 }
}
/* The real CG_AddViewWeapon on a ladder, with the SPAS's own clips, the real
 * layers and the real PM_Weapon at 8ms (the ladder's mark set and cleared as a
 * grab and a jump leave it; ladder_test.c drives the real ladder). The holster
 * lowers the gun 24 units over its own time on top of its drop clip. Run out,
 * the gun is not drawn: in WEAPON_LADDER, and just the same in a holster hung
 * under the held trigger's lock, however long (MW2's drop animation has played
 * out and holds its last frame, the gun stowed; the state is still the drop).
 * The layers keep running under it. Left with the trigger still down, the gun
 * is drawn in hand on that frame, firing; let go on that command, it is READY
 * at once and drawn coming home from the bottom, never snapped up. */
#define VIEW_GUN 3
#define VIEW_WORLD_GUN 4	/* the world model a gun with no view model is drawn with */
static pmove_t view;
static playerState_t viewPs;
static int viewGun=WP_SHOTGUN,viewHandle=VIEW_GUN;
static void ViewBegin(void) {
 bg_class_t cl=*BG_Class(0); int t;
 cl.slot[0]=viewGun; cl.slot[1]=WP_M40A3; cl.lethal=WP_FRAG; cl.lethalCount=1;
 memset(&viewPs,0,sizeof(viewPs)); memset(&view,0,sizeof(view)); BG_ApplyClass(&viewPs,&cl);
 viewPs.stats[STAT_HEALTH]=100; viewPs.weapon=viewGun; viewPs.weaponstate=WEAPON_READY;
 view.ps=&viewPs; view.cmd.weapon=BG_SlotCommand(&viewPs,SLOT_PRIMARY);
 cg.predictedPlayerEntity.currentState.weapon=viewGun;	/* CG_AddPlayerWeapon draws the entity's gun */
 CG_WeapAnim_Reset();
 for(t=0;t<400;t+=8) PickupWeaponStep(&view,8);
 CHECK(viewPs.weapon==viewGun && viewPs.weaponstate==WEAPON_READY && viewPs.weaponTime==0);
}
/* One command, then one rendered frame. Returns how low the gun was drawn
 * below where it is carried, or -1 when no gun was drawn at all. */
static float ViewStepMs(int msec) {
 playerState_t before;
 view.cmd.serverTime+=msec; PickupWeaponStep(&view,msec);
 before=viewPs; cg.time+=msec; cg.frametime=msec; draws=0; CG_AddViewWeapon(&viewPs);
 CHECK(!memcmp(&before,&viewPs,sizeof(before)) && draws<=1);
 if(!draws) return -1;
 CHECK(rendered[0].hModel==viewHandle && rendered[0].renderfx==(RF_DEPTHHACK|RF_FIRST_PERSON|RF_MINLIGHT));
 CHECK(rendered[0].origin[0]==0 && rendered[0].origin[1]==0 && rendered[0].origin[2]<=0);
 CHECK(fabs(rendered[0].origin[2]+24*CG_WeapAnim_LadderLower())<.001f);
 return -rendered[0].origin[2];
}
static float ViewStep(void) { return ViewStepMs(8); }
/* The trigger held from the SPAS's shot until the pull is spent and the action
 * done: READY under the lock. */
static void ViewSpendPull(void) {
 int t;
 view.cmd.buttons=BUTTON_ATTACK;
 for(t=0;t<10000 && !(viewPs.weaponstate==WEAPON_READY && viewPs.weaponTime==1 &&
  !(viewPs.stats[STAT_UNCHAMBERED]&(1<<WP_SHOTGUN)));t+=8) CHECK(ViewStep()==0);
 CHECK(t<10000 && viewPs.weaponShotCount==1);
}
static void TestLadderView(void) {
 float low,last,shown,down; int way,t,n;
 memset(cg_weapons,0,sizeof(cg_weapons));
 cg_weapons[WP_SHOTGUN].registered=qtrue; cg_weapons[WP_SHOTGUN].viewModel=VIEW_GUN;
 CG_WeapAnim_RegisterClips(WP_SHOTGUN,VIEW_GUN,"assets/baseq3/models/weapons2/spas12/view.cfg");
 cg_drawGun.integer=1; VectorClear(cg.refdef.vieworg); AxisClear(cg.refdef.viewaxis);
 viewGun=WP_SHOTGUN; viewHandle=VIEW_GUN;
 /* 0: hung, the jump with the trigger held. 1: hung, the trigger let go on the
  * jump's command. 2: hung, let go on the ladder. 3: the trigger never down.
  * 4: as 1, and the ladder grabbed again while the gun is still coming home.
  * 5: the trigger never down, the ladder left inside the holster and grabbed
  * again inside the return. */
 for(way=0;way<6;way++) {
  ViewBegin();
  CHECK(ViewStep()==0);
  if(way<3 || way==4) ViewSpendPull();
  viewPs.stats[STAT_LADDER]|=LADDER_ATTACHED;	/* PM_CheckLadder's grab, ahead of PM_Weapon */
  last=ViewStep();
  CHECK(viewPs.weaponstate==WEAPON_DROPPING && (viewPs.stats[STAT_LADDER]&LADDER_HOLSTER) && last==0);
  for(n=0;viewPs.weaponstate==WEAPON_DROPPING && viewPs.weaponTime>1;n++) {
   if(way==5 && viewPs.weaponTime<=BG_LADDER_DROP_TIME/2) break;
   low=ViewStep();
   if(viewPs.weaponstate!=WEAPON_DROPPING || viewPs.weaponTime<=1) break;
   CHECK(low>last && fabs(low-24*(1.0f-(float)viewPs.weaponTime/BG_LADDER_DROP_TIME))<.001f);
   last=low;
  }
  if(way==5) CHECK(n>=4 && last>10 && last<16);	/* part-way down, on screen */
  else CHECK(n>=8 && last>20 && low==-1);	/* all the way down, then out of view */
  if(way==3) {
   CHECK(viewPs.weaponstate==WEAPON_LADDER && viewPs.weapon==WP_SHOTGUN);
   for(t=0;t<1000;t+=8) CHECK(ViewStep()==-1 && viewPs.weaponstate==WEAPON_LADDER);
   /* the ladder left with the hands empty: the gun's raise, its own clip,
    * with none of the ladder's lowering under it */
   viewPs.stats[STAT_LADDER]&=~LADDER_ATTACHED;
   for(t=0;t<200;t+=8) CHECK(ViewStep()==0 && viewPs.weaponstate==WEAPON_RAISING);
   continue;
  }
  for(t=0;way!=5 && t<3000;t+=8) {
   CHECK(viewPs.weapon==WP_SHOTGUN && viewPs.weaponstate==WEAPON_DROPPING && viewPs.weaponTime==1);
   CHECK(BG_LadderHolsterDown(&viewPs) && CG_WeapAnim_LadderLower()>=.99f);	/* the layers ran on, hidden */
   CHECK(ViewStep()==-1);
  }
  if(way==2) {
   view.cmd.buttons=0;
   CHECK(ViewStep()==-1 && viewPs.weaponstate==WEAPON_LADDER && !BG_LadderHolsterDown(&viewPs));
   for(t=0;t<1000;t+=8) CHECK(ViewStep()==-1 && viewPs.weaponstate==WEAPON_LADDER);
   continue;
  }
  viewPs.stats[STAT_LADDER]&=~LADDER_ATTACHED;	/* the jump: PM_LadderMove's, ahead of PM_Weapon */
  if(way==0) {
   CHECK(ViewStep()==0 && viewPs.weaponstate==WEAPON_FIRING && viewPs.weaponShotCount==2);
   for(t=0;t<100;t+=8) CHECK(ViewStep()==0);
   continue;
  }
  view.cmd.buttons=0; low=ViewStep();
  if(way==5) CHECK(viewPs.weaponstate==WEAPON_READY && viewPs.weaponTime==0 && low>last-4 && low<=last);
  else CHECK(viewPs.weaponstate==WEAPON_READY && viewPs.weaponTime==0 && low>22 && low<=24);
  /* it goes with the drop's weight through MW2's forced idle, 500ms */
  for(n=0;low>0 && n<80 && !(way>=4 && n==3);n++) {
   last=low; low=ViewStep();
   CHECK(viewPs.weaponstate==WEAPON_READY && low>=0 && low<=last && last-low<4);
  }
  if(way<4) { CHECK(low==0 && n>=8 && n*8<=500+16); continue; }
  /* Grabbed again while the gun is still coming home: the new holster takes
   * it down from where it is on screen, over its own time, and no frame moves
   * it more than that holster's step. (It never starts again from the top.) */
  shown=low; down=(24-shown)*8/BG_LADDER_DROP_TIME+.001f;
  CHECK(n==3 && shown>(way==5 ? 8 : 20) && shown<24);
  viewPs.stats[STAT_LADDER]|=LADDER_ATTACHED; low=ViewStep();
  CHECK(viewPs.weaponstate==WEAPON_DROPPING && (viewPs.stats[STAT_LADDER]&LADDER_HOLSTER));
  CHECK(viewPs.weaponTime==BG_LADDER_DROP_TIME && low==shown);
  for(n=0,last=low;;n++) {
   low=ViewStep();
   if(viewPs.weaponstate!=WEAPON_DROPPING) break;
   CHECK(low>=last && low-last<=down);
   CHECK(fabs(low-(shown+(24-shown)*(1.0f-(float)viewPs.weaponTime/BG_LADDER_DROP_TIME)))<.001f);
   last=low;
  }
  /* the trigger is up: it runs out, the hands empty, nothing drawn; and the
   * ladder left on the next command draws the raise with no lowering */
  CHECK(n>=8 && last>22 && low==-1 && viewPs.weaponstate==WEAPON_LADDER);
  viewPs.stats[STAT_LADDER]&=~LADDER_ATTACHED;
  for(t=0;t<200;t+=8) CHECK(ViewStep()==0 && viewPs.weaponstate==WEAPON_RAISING);
 }
}
/* The edges of "run out and hung" (BG_LadderHolsterDown, CG_WeapAnim_LadderStowed),
 * through the real PM_Weapon and CG_AddViewWeapon. */
static void TestLadderViewEdges(void) {
 float low; int t,n;
 /* A holster still running passes through weaponTime 1 by itself when a step
  * lands on it (11ms commands: 100 - 9 * 11). With the trigger up that is a
  * holster in its last millisecond, still drawn; the next command empties the
  * hands. */
 CHECK((BG_LADDER_DROP_TIME-1)%11==0);
 ViewBegin(); CHECK(ViewStep()==0);
 viewPs.stats[STAT_LADDER]|=LADDER_ATTACHED;
 CHECK(ViewStepMs(11)==0 && viewPs.weaponstate==WEAPON_DROPPING && viewPs.weaponTime==BG_LADDER_DROP_TIME);
 for(n=0;viewPs.weaponTime>1 && n<64;n++) low=ViewStepMs(11);
 CHECK(n==(BG_LADDER_DROP_TIME-1)/11 && viewPs.weaponstate==WEAPON_DROPPING && viewPs.weaponTime==1);
 CHECK((viewPs.stats[STAT_LADDER]&LADDER_HOLSTER) && !BG_LadderHolsterDown(&viewPs) && low>23);
 CHECK(ViewStepMs(11)==-1 && viewPs.weaponstate==WEAPON_LADDER);
 /* With the trigger held and the pull spent the lock keeps that 1 on the
  * next command: it has run out, the gun out of view. */
 ViewBegin(); CHECK(ViewStep()==0); ViewSpendPull();
 viewPs.stats[STAT_LADDER]|=LADDER_ATTACHED;
 CHECK(ViewStepMs(11)==0 && viewPs.weaponstate==WEAPON_DROPPING && viewPs.weaponTime==BG_LADDER_DROP_TIME);
 for(n=0;viewPs.weaponTime>1 && n<64;n++) low=ViewStepMs(11);
 CHECK(n==(BG_LADDER_DROP_TIME-1)/11 && viewPs.weaponTime==1 && BG_LadderHolsterDown(&viewPs) && low==-1);
 for(t=0;t<110;t+=11) CHECK(ViewStepMs(11)==-1 && viewPs.weaponstate==WEAPON_DROPPING && viewPs.weaponTime==1);
 /* The same pull, the trigger let go inside the holster (no crossing has asked
  * about it yet, so the pull's count still stands): nothing will keep that 1,
  * and the holster's last millisecond is drawn. */
 ViewBegin(); CHECK(ViewStep()==0); ViewSpendPull();
 viewPs.stats[STAT_LADDER]|=LADDER_ATTACHED;
 CHECK(ViewStepMs(11)==0 && viewPs.weaponstate==WEAPON_DROPPING && viewPs.weaponTime==BG_LADDER_DROP_TIME);
 view.cmd.buttons=0;
 for(n=0;viewPs.weaponTime>1 && n<64;n++) low=ViewStepMs(11);
 CHECK(viewPs.weaponstate==WEAPON_DROPPING && viewPs.weaponTime==1 && viewPs.weaponShotCount==1);
 CHECK(!(viewPs.weaponAction&WA_ATTACK_HELD) && !BG_LadderHolsterDown(&viewPs) && low>23);
 CHECK(ViewStepMs(11)==-1 && viewPs.weaponstate==WEAPON_LADDER && viewPs.weaponShotCount==0);
 ViewBegin(); CHECK(ViewStep()==0); ViewSpendPull();
 viewPs.stats[STAT_LADDER]|=LADDER_ATTACHED;
 CHECK(ViewStepMs(11)==0 && viewPs.weaponstate==WEAPON_DROPPING && viewPs.weaponTime==BG_LADDER_DROP_TIME);
 for(n=0;viewPs.weaponTime>1 && n<64;n++) ViewStepMs(11);
 for(t=0;t<110;t+=11) CHECK(ViewStepMs(11)==-1 && viewPs.weaponstate==WEAPON_DROPPING && viewPs.weaponTime==1);
 /* Equipment pressed on the command the ladder is left, out of that hang: it
  * takes the drop as it is, its last 1ms, with the ladder's mark gone (MW2's
  * OffHandInit keeps a running drop's time), and is prepared on the next
  * command. The gun, stowed through the hang, is not drawn for that command. */
 viewPs.stats[STAT_LADDER]&=~LADDER_ATTACHED; view.cmd.buttons=BUTTON_ATTACK|BUTTON_LETHAL;
 CHECK(viewPs.ammo[WP_FRAG]>0);
 low=ViewStep();
 CHECK(viewPs.weapon==WP_SHOTGUN && viewPs.weaponstate==WEAPON_DROPPING && viewPs.weaponTime==1);
 CHECK(!(viewPs.stats[STAT_LADDER]&LADDER_HOLSTER) && (viewPs.weaponAction&WA_TYPE_MASK)==WA_LETHAL);
 CHECK(!BG_LadderHolsterDown(&viewPs) && CG_WeapAnim_LadderStowed(&viewPs) && low==-1);
 view.cmd.serverTime+=8; PickupWeaponStep(&view,8);
 CHECK(viewPs.weapon==WP_FRAG && viewPs.weaponstate==WEAPON_RAISING && !CG_WeapAnim_LadderStowed(&viewPs));
 /* An ordinary swap's drop is no ladder's holster: with the same trigger held
  * from the same spent pull it is drawn to its end, its last millisecond
  * included (4ms commands reach it: the SPAS's drop is 829). */
 CHECK((BG_WeaponDropTime(WP_SHOTGUN)-1)%4==0);
 ViewBegin(); CHECK(ViewStep()==0); ViewSpendPull();
 view.cmd.weapon=BG_SlotCommand(&viewPs,SLOT_SECONDARY);
 CHECK(ViewStepMs(4)==0 && viewPs.weaponstate==WEAPON_DROPPING && viewPs.weaponTime==BG_WeaponDropTime(WP_SHOTGUN));
 for(n=0;viewPs.weaponTime>1 && n<1000;n++) CHECK(ViewStepMs(4)==0 && viewPs.weapon==WP_SHOTGUN);
 CHECK(viewPs.weaponstate==WEAPON_DROPPING && viewPs.weaponTime==1 && viewPs.weaponShotCount==1);
 CHECK((viewPs.weaponAction&WA_ATTACK_HELD) && !(viewPs.stats[STAT_LADDER]&LADDER_HOLSTER));
 CHECK(!BG_LadderHolsterDown(&viewPs) && !CG_WeapAnim_LadderStowed(&viewPs));
 view.cmd.serverTime+=4; PickupWeaponStep(&view,4);
 CHECK(viewPs.weapon==WP_M40A3 && viewPs.weaponstate==WEAPON_RAISING);
 CG_WeapAnim_RegisterClips(WP_SHOTGUN,0,NULL);
}
/* A gun with no view model (the machinegun and the Quake 3 guns: the world
 * model on the hands' tag_weapon, no clips) has only the holster's 24-unit
 * lowering for a picture. It is the same eased value: down over the holster's
 * time, and when pmove gives the gun back with the holster unfinished it comes
 * home over the move layer's short fade, never in one frame; a ladder grabbed
 * again meanwhile takes it down from where it is. Run out, the gun is not
 * drawn, and it is back at rest when the ladder is left (it has no raise). */
static void TestLadderPlainGun(void) {
 float low,last,shown,down; int n,t;
 memset(cg_weapons,0,sizeof(cg_weapons));
 cg_weapons[WP_MACHINEGUN].registered=qtrue; cg_weapons[WP_MACHINEGUN].weaponModel=VIEW_WORLD_GUN;
 cg_weapons[WP_MACHINEGUN].handsModel=VIEW_HANDS;
 viewGun=WP_MACHINEGUN; viewHandle=VIEW_WORLD_GUN;
 ViewBegin(); CHECK(ViewStep()==0);
 viewPs.stats[STAT_LADDER]|=LADDER_ATTACHED; last=ViewStep();
 CHECK(viewPs.weaponstate==WEAPON_DROPPING && (viewPs.stats[STAT_LADDER]&LADDER_HOLSTER) && last==0);
 while(viewPs.weaponTime>BG_LADDER_DROP_TIME/2) {
  low=ViewStep();
  CHECK(low>last && fabs(low-24*(1.0f-(float)viewPs.weaponTime/BG_LADDER_DROP_TIME))<.001f);
  last=low;
 }
 CHECK(last>10 && last<16);
 /* left inside the holster, the trigger up: READY at once, the gun coming home */
 viewPs.stats[STAT_LADDER]&=~LADDER_ATTACHED; low=ViewStep();
 CHECK(viewPs.weaponstate==WEAPON_READY && viewPs.weaponTime==0 && low<last && low>last-6 && low>5);
 /* grabbed again on the next command: down from where it is */
 shown=low; down=(24-shown)*8/BG_LADDER_DROP_TIME+.001f;
 viewPs.stats[STAT_LADDER]|=LADDER_ATTACHED; low=ViewStep();
 CHECK(viewPs.weaponstate==WEAPON_DROPPING && viewPs.weaponTime==BG_LADDER_DROP_TIME && low==shown);
 for(n=0,last=low;;n++) {
  low=ViewStep();
  if(viewPs.weaponstate!=WEAPON_DROPPING) break;
  CHECK(low>=last && low-last<=down);
  CHECK(fabs(low-(shown+(24-shown)*(1.0f-(float)viewPs.weaponTime/BG_LADDER_DROP_TIME)))<.001f);
  last=low;
 }
 CHECK(n>=8 && last>22 && low==-1 && viewPs.weaponstate==WEAPON_LADDER);
 for(t=0;t<200;t+=8) CHECK(ViewStep()==-1 && viewPs.weaponstate==WEAPON_LADDER);
 /* the ladder left with the hands empty: at rest at once, nothing of the lowering left */
 viewPs.stats[STAT_LADDER]&=~LADDER_ATTACHED;
 CHECK(ViewStep()==0 && viewPs.weaponstate==WEAPON_RAISING);
 for(t=0;t<400;t+=8) CHECK(ViewStep()==0);
 CHECK(viewPs.weaponstate==WEAPON_READY);
 /* the whole way home out of a holster left at its bottom: several frames, none of them a jump */
 viewPs.stats[STAT_LADDER]|=LADDER_ATTACHED; last=ViewStep();
 while(viewPs.weaponTime>8) { low=ViewStep(); CHECK(low>last); last=low; }
 CHECK(viewPs.weaponstate==WEAPON_DROPPING && last>21);
 viewPs.stats[STAT_LADDER]&=~LADDER_ATTACHED;
 for(n=0,low=last;low>0 && n<64;n++) {
  last=low; low=ViewStep();
  CHECK(viewPs.weaponstate==WEAPON_READY && low>=0 && low<last && last-low<6);
 }
 CHECK(low==0 && n>=4 && n*8<=100);
 /* Full auto is never locked: firing, the holster begins at the running shot's
  * end, and its last millisecond (11ms commands) is drawn with the trigger down
  * (a full-auto shot is not counted toward the pull). */
 ViewBegin(); CHECK(ViewStep()==0);
 view.cmd.buttons=BUTTON_ATTACK; CHECK(ViewStepMs(11)==0 && viewPs.weaponstate==WEAPON_FIRING);
 viewPs.stats[STAT_LADDER]|=LADDER_ATTACHED;
 for(n=0;viewPs.weaponstate==WEAPON_FIRING && n<64;n++) CHECK(ViewStepMs(11)==0);
 CHECK(viewPs.weaponstate==WEAPON_DROPPING && viewPs.weaponTime==BG_LADDER_DROP_TIME);
 for(n=0;viewPs.weaponTime>1 && n<64;n++) low=ViewStepMs(11);
 CHECK(viewPs.weaponstate==WEAPON_DROPPING && viewPs.weaponTime==1 && (viewPs.weaponAction&WA_ATTACK_HELD));
 CHECK(viewPs.weaponShotCount==0 && viewPs.ammo[WP_MACHINEGUN]>0 && !BG_LadderHolsterDown(&viewPs) && low>23);
 CHECK(ViewStepMs(11)==-1 && viewPs.weaponstate==WEAPON_LADDER);
 viewGun=WP_SHOTGUN; viewHandle=VIEW_GUN;
}
/* The G19's fitted mode model, drawn by the real CG_AddViewWeapon: the gun's
 * real mode, prediction's (cg.predictedPlayerState, the HUD's), whatever mode
 * the state the picture draws is in (MW2 reads its viewmodel weapon from the
 * predicted state, 0x47F555; owner's choice). A slot prediction has filled
 * with another gun keeps the picture's own mode. The slot read is the one of
 * the gun the picture draws, wherever prediction's hand is. */
#define VIEW_SEMI 6
#define VIEW_AUTO 7
static void TestSelectorModel(void) {
 bg_class_t cl=*BG_Class(0); playerState_t picture; int shown,real,other;
 memset(cg_weapons,0,sizeof(cg_weapons));
 cg_weapons[WP_G19].registered=qtrue; cg_weapons[WP_G19].viewModel=VIEW_GUN;
 cg_weapons[WP_G19].selectorModel[0]=VIEW_SEMI; cg_weapons[WP_G19].selectorModel[1]=VIEW_AUTO;
 CG_WeapAnim_RegisterClips(WP_G19,VIEW_GUN,"assets/baseq3/models/weapons2/g19/view.cfg");
 cg_drawGun.integer=1; VectorClear(cg.refdef.vieworg); AxisClear(cg.refdef.viewaxis);
 cl.slot[0]=WP_G19; cl.slot[1]=WP_M40A3; cl.attachments[0]=BG_ATTACHMENT_SWITCH; cl.attachments[1]=0;
 CHECK(BG_ValidateClass(&cl));
 memset(&picture,0,sizeof(picture)); BG_ApplyClass(&picture,&cl);
 picture.stats[STAT_HEALTH]=100; picture.weapon=WP_G19; picture.weaponstate=WEAPON_READY;
 CHECK(BG_HasSelector(&picture,WP_G19));
 CG_WeapAnim_Reset();
 for(other=0;other<3;other++) for(shown=0;shown<2;shown++) for(real=0;real<2;real++) {
  playerState_t before;
  picture.slotFlags[SLOT_PRIMARY]=shown ? picture.slotFlags[SLOT_PRIMARY]|BG_GUN_AUTO : picture.slotFlags[SLOT_PRIMARY]&~BG_GUN_AUTO;
  cg.predictedPlayerState=picture;
  cg.predictedPlayerState.slotFlags[SLOT_PRIMARY]=real ? picture.slotFlags[SLOT_PRIMARY]|BG_GUN_AUTO : picture.slotFlags[SLOT_PRIMARY]&~BG_GUN_AUTO;
  /* 1: prediction has another gun in the slot; 2: another instance (a pickup) */
  if(other==1) cg.predictedPlayerState.stats[STAT_SLOT_PRIMARY]=WP_M16;
  if(other==2) cg.predictedPlayerState.slotFlags[SLOT_PRIMARY]^=BG_GUN_GENERATION;
  before=picture; cg.time+=8; cg.frametime=8; draws=0; CG_AddViewWeapon(&picture);
  CHECK(draws==1 && !memcmp(&before,&picture,sizeof(before)));
  CHECK(rendered[0].hModel==((other ? shown : real) ? VIEW_AUTO : VIEW_SEMI));
  CHECK(CG_WeapPicture_Auto(&picture,&cg.predictedPlayerState)==(other ? shown : real));
 }
 /* prediction's hand in the other slot: the G19's own slot is read, not
  * prediction's active one */
 for(real=0;real<2;real++) {
  playerState_t before;
  picture.slotFlags[SLOT_PRIMARY]&=~BG_GUN_AUTO;
  cg.predictedPlayerState=picture;
  cg.predictedPlayerState.weapon=WP_M40A3; cg.predictedPlayerState.stats[STAT_ACTIVE_SLOT]=SLOT_SECONDARY;
  if(real) cg.predictedPlayerState.slotFlags[SLOT_PRIMARY]|=BG_GUN_AUTO;
  before=picture; cg.time+=8; cg.frametime=8; draws=0; CG_AddViewWeapon(&picture);
  CHECK(draws==1 && !memcmp(&before,&picture,sizeof(before)));
  CHECK(rendered[0].hModel==(real ? VIEW_AUTO : VIEW_SEMI));
  CHECK(CG_WeapPicture_Auto(&picture,&cg.predictedPlayerState)==real);
 }
 for(real=0;real<3;real++) {
  picture.slotAttachments[0]=BG_ATTACHMENT_TACTICAL_KNIFE | (real ? BG_ATTACHMENT_SWITCH : 0);
  picture.slotFlags[0]=(real==2) ? BG_GUN_AUTO : 0;
  cg.predictedPlayerState=picture;
  cg_weapons[WP_G19].knifeModel[real]=8+real;
  cg.time+=8; draws=0; CG_AddViewWeapon(&picture);
  CHECK(draws==1 && rendered[0].hModel==8+real);
 }
 memset(&cg.predictedPlayerState,0,sizeof(cg.predictedPlayerState));
}
/* MW2's weapon movement in the real CG_AddViewWeapon (MW2's 0x4ab140). What
 * the gun has been moved and turned by is drawn along the view's axes, the
 * turn put before the gun's own axis (0x59ca90, 0x59c9b0): all of it at the
 * hip, none from half aimed on. Each frame moves it a frame, from the
 * predicted player's stance and speed and the drawn gun's row; a frame of no
 * time moves nothing (a second eye), and it runs on while the gun is not
 * drawn. For a view model and for a gun with none. The arithmetic itself is
 * weapon_move_test.c's. */
static void MoveDraw(int msec) { cg.time+=msec; cg.frametime=msec; draws=0; CG_AddViewWeapon(&viewPs); }
static void TestWeaponMovement(void) {
 static const float aims[]={ 0, 0.25f, 0.5f, 1 };
 vec3_t base[3], want[3], turn[3], ang, off, origin, home;
 bg_weaponMove_t kept, e;
 playerState_t *mover=&cg.predictedPlayerState;
 int way, a, i, k;
 for(way=0;way<2;way++) {
  memset(cg_weapons,0,sizeof(cg_weapons));
  if(!way) {
   cg_weapons[WP_SHOTGUN].registered=qtrue; cg_weapons[WP_SHOTGUN].viewModel=VIEW_GUN;
   CG_WeapAnim_RegisterClips(WP_SHOTGUN,VIEW_GUN,"assets/baseq3/models/weapons2/spas12/view.cfg");
   viewGun=WP_SHOTGUN; viewHandle=VIEW_GUN;
  } else {
   cg_weapons[WP_MACHINEGUN].registered=qtrue; cg_weapons[WP_MACHINEGUN].weaponModel=VIEW_WORLD_GUN;
   cg_weapons[WP_MACHINEGUN].handsModel=VIEW_HANDS;
   viewGun=WP_MACHINEGUN; viewHandle=VIEW_WORLD_GUN;
  }
  cg_drawGun.integer=1; VectorClear(cg.refdef.vieworg); AxisClear(cg.refdef.viewaxis);
  memset(mover,0,sizeof(*mover)); cg.xyspeed=0; cg.adsFrac=0; memset(&cg.weaponMove,0,sizeof(cg.weaponMove));
  ViewBegin(); CHECK(ViewStep()==0);
  /* at rest, nothing kept: where the gun is carried */
  MoveDraw(0); CHECK(draws==1 && rendered[0].hModel==viewHandle);
  AxisCopy(rendered[0].axis,base); VectorCopy(rendered[0].origin,home);
  /* a kept movement, drawn */
  VectorSet(cg.weaponMove.ang,4,100,-90); VectorSet(cg.weaponMove.org,-20,2,-100); kept=cg.weaponMove;
  for(a=0;a<ARRAY_LEN(aims);a++) {
   cg.adsFrac=aims[a]; MoveDraw(0);
   CHECK(draws==1 && !memcmp(&kept,&cg.weaponMove,sizeof(kept)));
   BG_WeaponMoveOffsets(&kept,aims[a],ang,off);
   VectorCopy(home,origin);
   for(i=0;i<3;i++) VectorMA(origin,off[i],cg.refdef.viewaxis[i],origin);
   AnglesToAxis(ang,turn); MatrixMultiply(turn,base,want);
   for(i=0;i<3;i++) {
    CHECK(fabs(rendered[0].origin[i]-origin[i])<.001f);
    for(k=0;k<3;k++) CHECK(fabs(rendered[0].axis[i][k]-want[i][k])<.0001f);
   }
   /* at the hip the gun is far below and turned more than a quarter turn; half aimed it is where it is carried */
   if(!a) CHECK(rendered[0].origin[2]<home[2]-90 && DotProduct(rendered[0].axis[0],base[0])<0);
   if(aims[a]>=0.5f) CHECK(VectorCompare(rendered[0].origin,home) && DotProduct(rendered[0].axis[0],base[0])>.9999f);
  }
  cg.adsFrac=0;
  /* A frame moves it: lying down and moving is the predicted player's, the
   * row the drawn gun's (the predicted state names another gun here). */
  memset(&cg.weaponMove,0,sizeof(cg.weaponMove));
  mover->pm_flags=PMF_PRONE; mover->speed=BG_PLAYER_SPEED; mover->velocity[0]=0.5f*BG_PLAYER_SPEED; mover->weapon=WP_RAILGUN;
  cg.xyspeed=0.5f*BG_PLAYER_SPEED;
  memset(&e,0,sizeof(e)); BG_WeaponMovement(&e,mover,&viewPs,cg.xyspeed,0,0.008f);
  CHECK(BG_WeaponMoveDef(viewGun)->weapon==viewGun && fabs(e.ang[YAW])>1 && e.org[2]<-1);
  MoveDraw(8); CHECK(draws==1 && !memcmp(&e,&cg.weaponMove,sizeof(e)));
  MoveDraw(0); CHECK(draws==1 && !memcmp(&e,&cg.weaponMove,sizeof(e)));
  /* the picture's own stance is not read */
  viewPs.pm_flags|=PMF_DUCKED; BG_WeaponMovement(&e,mover,&viewPs,cg.xyspeed,0,0.008f); MoveDraw(8);
  CHECK(!memcmp(&e,&cg.weaponMove,sizeof(e))); viewPs.pm_flags&=~PMF_DUCKED;
  /* not drawn on a ladder, and moved all the same (a ladder has no move of its own: it comes home) */
  viewPs.weaponstate=WEAPON_LADDER; mover->stats[STAT_LADDER]=LADDER_ATTACHED;
  BG_WeaponMovement(&e,mover,&viewPs,cg.xyspeed,0,0.008f); MoveDraw(8);
  CHECK(draws==0 && !memcmp(&e,&cg.weaponMove,sizeof(e)));
  memset(mover,0,sizeof(*mover)); cg.xyspeed=0; memset(&cg.weaponMove,0,sizeof(cg.weaponMove));
 }
}

int main(void) {
 FILE *file=fopen("assets/baseq3/models/weapons2/throwingknife/knife_hand.md3","rb");
 char name[64];int offset,i;
 CHECK(file!=NULL && fseek(file,76,SEEK_SET)==0 && fread(&frameCount,4,1,file)==1);
 CHECK(frameCount>1 && frameCount<=1024 && fseek(file,96,SEEK_SET)==0 && fread(&offset,4,1,file)==1);
 CHECK(fseek(file,offset,SEEK_SET)==0);
 for(i=0;i<frameCount;i++) {
  CHECK(fread(name,1,64,file)==64 && !strcmp(name,"tag_weapon"));
  CHECK(fread(grips[i].origin,sizeof(float),3,file)==3 && fread(grips[i].axis,sizeof(float),9,file)==9);
 }
 fclose(file); AxisClear(cg.refdef.viewaxis);weapon.weaponModel=1;weapon.handsModel=2;
 CG_WeapAnim_RegisterClips(WP_THROWING_KNIFE,2,"assets/baseq3/models/weapons2/throwingknife/throw.cfg");
 CG_WeapAnim_RegisterClips(WP_KNIFE,2,"assets/baseq3/models/weapons2/throwingknife/melee.cfg");
 TestHeld(WP_THROWING_KNIFE);TestHeld(WP_SEMTEX);TestSlash();TestCharge();TestGameplay();
 TestLadderView(); TestLadderViewEdges(); TestLadderPlainGun(); TestSelectorModel(); TestWeaponMovement();
 printf("PASS: %i equipment/slash and lunge pose, tag, hit/release/cancel, ladder view, fitted mode model, weapon movement and gameplay-immutability checks\n",checks);
 return 0;
}
