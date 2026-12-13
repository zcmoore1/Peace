/* Real presentation code, real clip definitions, no gameplay mutations.
 * Ownership follows action categories, not weapon IDs or named glitches. */
#include "../../code/cgame/cg_anim.c"
#include "../../code/game/bg_g19_data.h"	/* the knife model's joints, for TestKnifeTracks */
#include "macro_player.h"	/* the public bind for the roll, for TestGunTracks */
cg_t cg;
static int checks;
static FILE *input;
static modelPose_t authored[1024];	/* every frame of a shipped viewmodel: the M300 has 557 */
static int authoredFrames;
static qboolean nativePose;
#define CHECK(x) do { checks++; if (!(x)) { \
 fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); exit(1); } } while(0)
void QDECL Com_Printf(const char *fmt,...) { (void)fmt; }
void QDECL CG_Printf(const char *fmt,...) { (void)fmt; }
/* The engine's Q_SnapVector rounds to nearest, as MW2's does; q_shared's macro truncates. */
void trap_SnapVector(float *v) { v[0] = rintf(v[0]); v[1] = rintf(v[1]); v[2] = rintf(v[2]); }
void QDECL Com_Error(int level,const char *fmt,...) {
 va_list args; (void)level; va_start(args,fmt); vfprintf(stderr,fmt,args);
 va_end(args); exit(1);
}
int trap_FS_FOpenFile(const char *path,fileHandle_t *handle,fsMode_t mode) {
 long size; (void)mode; input=fopen(path,"rb"); CHECK(input!=NULL);
 fseek(input,0,SEEK_END); size=ftell(input); rewind(input); *handle=1; return size;
}
void trap_FS_Read(void *buffer,int size,fileHandle_t handle) {
 (void)handle; CHECK(fread(buffer,1,size,input)==(size_t)size);
}
void trap_FS_FCloseFile(fileHandle_t handle) { (void)handle; fclose(input); }
qboolean trap_R_BuildModelPose(qhandle_t model,int frame,int oldframe,float blend,modelPose_t *out) {
 (void)model;
 if(!nativePose)return qfalse;
 CHECK(frame>=0 && frame<authoredFrames && oldframe>=0 && oldframe<authoredFrames);
 trap_R_BlendModelPoses(out,&authored[frame],1-blend,&authored[oldframe],blend);
 return qtrue;
}
void trap_R_BlendModelPoses(modelPose_t *out,const modelPose_t *a,float wa,const modelPose_t *b,float wb) {
 int j,k;float t=wb/(wa+wb);
 out->numJoints=a->numJoints;
 CHECK(a->numJoints==b->numJoints);
 for(j=0;j<out->numJoints;j++) {
  for(k=0;k<3;k++) {
   out->joints[j].translate[k]=a->joints[j].translate[k]*(1-t)+b->joints[j].translate[k]*t;
   out->joints[j].scale[k]=a->joints[j].scale[k]*(1-t)+b->joints[j].scale[k]*t;
  }
  {
   float dot=0,sign=1,wa=1-t,wb=t;
   for(k=0;k<4;k++)dot+=a->joints[j].rotate[k]*b->joints[j].rotate[k];
   if(dot<0) { dot=-dot;sign=-1; }
   if(dot<.999999f) {
    float angle=acosf(dot),den=sinf(angle);
    wa=sinf((1-t)*angle)/den;wb=sinf(t*angle)/den;
   }
   for(k=0;k<4;k++)out->joints[j].rotate[k]=a->joints[j].rotate[k]*wa+b->joints[j].rotate[k]*wb*sign;
  }
 }
}

/* Decode the shipped IQM, independently of cgame's sampler. Both the native
 * pose and frame-only paths are checked against actual joint transforms. */
static void LoadAuthoredPoses(const char *path) {
 struct { int parent; unsigned mask; float offset[10],scale[10]; } poses[MAX_MODEL_JOINTS];
 unsigned h[27];char magic[16];FILE *f=fopen(path,"rb");int frame,j,k;
 CHECK(f!=NULL);CHECK(fread(magic,1,16,f)==16);CHECK(!memcmp(magic,"INTERQUAKEMODEL",14));
 CHECK(fread(h,sizeof(unsigned),27,f)==27);
 CHECK(h[19]<ARRAY_LEN(authored) && h[15]<=MAX_MODEL_JOINTS);
 CHECK(sizeof(poses[0])==88);
 fseek(f,h[16],SEEK_SET);CHECK(fread(poses,sizeof(poses[0]),h[15],f)==h[15]);
 fseek(f,h[21],SEEK_SET);authoredFrames=h[19];
 for(frame=0;frame<authoredFrames;frame++) {
  authored[frame].numJoints=h[15];
  for(j=0;j<(int)h[15];j++) {
   float c[10];
   for(k=0;k<10;k++) {
    unsigned short channel=0;
    if(poses[j].mask&(1<<k))CHECK(fread(&channel,2,1,f)==1);
    c[k]=poses[j].offset[k]+poses[j].scale[k]*channel;
   }
   VectorCopy(c,authored[frame].joints[j].translate);
   memcpy(authored[frame].joints[j].rotate,c+3,sizeof(quat_t));
   VectorCopy(c+7,authored[frame].joints[j].scale);
  }
 }
 fclose(f);
}
static float PoseDistance(const modelPose_t *a,const modelPose_t *b) {
 float distance=0;int j,k;
 CHECK(a->numJoints==b->numJoints);
 for(j=0;j<a->numJoints;j++)for(k=0;k<3;k++) {
  float d=fabs(a->joints[j].translate[k]-b->joints[j].translate[k]);
  if(d>distance)distance=d;
 }
 for(j=0;j<a->numJoints;j++)for(k=0;k<4;k++) {
  float d=fabs(a->joints[j].rotate[k]-b->joints[j].rotate[k]);
  if(d>distance)distance=d;
 }
 return distance;
}
static float GunRotationDistance(const modelPose_t *a,const modelPose_t *b) {
 float same=0,opposite=0;int k;
 for(k=0;k<4;k++) {
  float x=a->joints[0].rotate[k],y=b->joints[0].rotate[k];
  same+=(x-y)*(x-y);opposite+=(x+y)*(x+y);
 }
 return sqrtf(same<opposite ? same : opposite);
}
/* Clips may store a joint's rotation with either quaternion sign; q and -q
 * are the same rotation, so compare whichever sign is nearer. */
static float RigDistance(const modelPose_t *a,const modelPose_t *b) {
 float distance=0;int j,k;
 CHECK(a->numJoints==b->numJoints);
 for(j=0;j<a->numJoints;j++) {
  float same=0,opposite=0;
  for(k=0;k<3;k++) {
   float d=fabs(a->joints[j].translate[k]-b->joints[j].translate[k]);
   if(d>distance)distance=d;
  }
  for(k=0;k<4;k++) {
   float x=a->joints[j].rotate[k],y=b->joints[j].rotate[k];
   if(fabs(x-y)>same)same=fabs(x-y);
   if(fabs(x+y)>opposite)opposite=fabs(x+y);
  }
  if((same<opposite ? same : opposite)>distance)distance=same<opposite ? same : opposite;
 }
 return distance;
}
static float QuatDot4(const float *a,const float *b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]+a[3]*b[3]; }
/* degrees between two rotations, whichever sign each is stored with */
static float JointTurn(const float *a,const float *b) {
 float d=fabs(QuatDot4(a,b))/sqrtf(QuatDot4(a,a)*QuatDot4(b,b));
 return d>=1 ? 0 : 2*acosf(d)*180/M_PI;
}
/* MW2's mix of a clip over idle, by hand (XAnimCalc, iw4x 0x659060; the merge at
 * 0x6565f0): each rotation normalized, times its weight, added, with no test of
 * which of q and -q it was stored as. A sum of nothing is left unturned. */
static void TrackMix(const modelPose_t *idle,const modelPose_t *clip,float share,modelPose_t *out) {
 int j,k;
 out->numJoints=idle->numJoints;
 for(j=0;j<idle->numJoints;j++) {
  float q[4],n=0;
  for(k=0;k<3;k++) {
   out->joints[j].translate[k]=idle->joints[j].translate[k]*(1-share)+clip->joints[j].translate[k]*share;
   out->joints[j].scale[k]=idle->joints[j].scale[k]*(1-share)+clip->joints[j].scale[k]*share;
  }
  for(k=0;k<4;k++) {
   q[k]=idle->joints[j].rotate[k]/sqrtf(QuatDot4(idle->joints[j].rotate,idle->joints[j].rotate))*(1-share)+
    clip->joints[j].rotate[k]/sqrtf(QuatDot4(clip->joints[j].rotate,clip->joints[j].rotate))*share;
   n+=q[k]*q[k];
  }
  for(k=0;k<4;k++) out->joints[j].rotate[k]=n>0 ? q[k]/sqrtf(n) : (k==3);
 }
}
/* MW2's forced idle, worked out here from iw4x.exe and never by the code's own
 * formula. The animation on screen keeps a goal weight of 0 and idle one of 1
 * (StartWeaponAnim, 0x59b270); each weight goes to its goal in a straight line
 * over the transition (XAnimUpdateInfoInternal, 0x652b50); a weight of exactly
 * 0 first becomes FORCE_IDLE_FLOOR of its goal (0x652380); the pose is every
 * animation times its weight over the sum of the weights (XAnimCalc, 0x659060).
 * `from` is the weight the animation stood at, `elapsed` the ms since. */
static float ForcedIdleShare(float from,float elapsed) {
 float s=elapsed/FORCE_IDLE_MS,clip,idle;
 if(s>=1) return 0;
 clip=from+(0-from)*s;
 idle=from>=1 ? FORCE_IDLE_FLOOR*1 : 1-from;
 idle=idle+(1-idle)*s;
 return clip/(clip+idle);
}
/* A clip's pose at `ms`, from the decoded IQM and the clip table alone: a
 * one-shot holds its last authored frame, a loop wraps over its whole length. */
static void ClipPose(const weapAnimDef_t *def,int clip,float ms,modelPose_t *out) {
 const weapAnimClip_t *c=&def->clips[clip];
 float frames=ms*c->framerate/1000.0f,f;int a,b;
 if(c->loop) frames=fmodf(frames,(float)c->numFrames);
 else if(frames>c->numFrames-1) frames=(float)(c->numFrames-1);
 if(frames<0) frames=0;
 a=(int)frames;f=frames-a;b=a+1;
 if(b>=c->numFrames) b=c->loop ? 0 : c->numFrames-1;
 trap_R_BlendModelPoses(out,&authored[c->firstFrame+a],1-f,&authored[c->firstFrame+b],f);
}
/* The authored frame nearest `ms`, the earlier one on a tie. */
static void ClipNearestPose(const weapAnimDef_t *def,int clip,float ms,modelPose_t *out) {
 const weapAnimClip_t *c=&def->clips[clip];
 float frames=ms*c->framerate/1000.0f;int a;
 if(c->loop) frames=fmodf(frames,(float)c->numFrames);
 else if(frames>c->numFrames-1) frames=(float)(c->numFrames-1);
 if(frames<0) frames=0;
 a=(int)frames;
 if(frames-a>.5f) a++;
 if(a>=c->numFrames) a=c->loop ? 0 : c->numFrames-1;
 *out=authored[c->firstFrame+a];
}
/* What MW2 would have on screen: `share` of the clip at clipMs over idle at
 * idleMs. Native rendering mixes the two poses themselves: MW2's sum where the
 * model's config says its clips are continuous tracks, and the short way for a
 * model that does not, whose keys' signs mean nothing. `dir` is the way the clip
 * is running. A draw running back down (-1), and a clip kept through a holster
 * begun with the sprint over (0), are Peace's own pictures where MW2 cuts to
 * its drop animation: neither is an animation MW2 would be adding to idle, and
 * they go the short way. Over tracks that is the same sum with each joint
 * added on the side nearer idle's on the forced idle's first frame, and on
 * that side from then on (ForcedIdleBegins before that frame's pose): the clip
 * plays on, and where it passes half a turn from idle the nearer side would
 * change and the picture jump.
 * Frame-only rendering has one pair of frames to give the renderer: it shows
 * the clip's own pair while that is all but the whole picture, and after that
 * crossfades each clip's nearest authored frame. */
static qboolean forcedIdlePick;
static qboolean forcedIdleFlip[MAX_MODEL_JOINTS];
static void ForcedIdleBegins(void) { forcedIdlePick=qtrue; }
static void ForcedIdlePose(const weapAnimDef_t *def,int clip,float clipMs,float idleMs,float share,int dir,modelPose_t *out) {
 modelPose_t idle,source;
 if(nativePose) {
  ClipPose(def,WANIM_IDLE,idleMs,&idle);ClipPose(def,clip,clipMs,&source);
  if(def->tracks) {
   if(dir<=0) {
    int j,k;
    for(j=0;j<source.numJoints;j++) {
     if(forcedIdlePick) forcedIdleFlip[j]=QuatDot4(idle.joints[j].rotate,source.joints[j].rotate)<0;
     if(forcedIdleFlip[j]) for(k=0;k<4;k++) source.joints[j].rotate[k]=-source.joints[j].rotate[k];
    }
    forcedIdlePick=qfalse;
   }
   TrackMix(&idle,&source,share,out);return;
  }
 } else if(share>=.999f) {
  ClipPose(def,clip,clipMs,out);return;
 } else {
  ClipNearestPose(def,WANIM_IDLE,idleMs,&idle);ClipNearestPose(def,clip,clipMs,&source);
 }
 trap_R_BlendModelPoses(out,&idle,1-share,&source,share);
}
static void Picture(playerState_t *ps,int msec,modelPose_t *out) {
 refEntity_t entity;playerState_t before=*ps;
 memset(&entity,0,sizeof(entity));entity.hModel=1;
 cg.time+=msec;
 CHECK(CG_WeapAnim_Apply(ps,&entity,msec));
 CHECK(!memcmp(ps,&before,sizeof(*ps)));
 if(entity.pose)*out=*entity.pose;
 else trap_R_BlendModelPoses(out,&authored[entity.frame],1-entity.backlerp,
  &authored[entity.oldframe],entity.backlerp);
}

static void Ready(playerState_t *ps,int weapon) {
 memset(ps,0,sizeof(*ps)); ps->weapon=weapon; ps->stats[STAT_HEALTH]=100;
 CG_WeapAnim_WeaponChanged(weapon);
}
static void Update(weapAnimDef_t *def,playerState_t *ps,int msec) {
 playerState_t before=*ps;
 CG_WeapAnim_UpdateLayers(def,ps,msec);
 CHECK(!memcmp(ps,&before,sizeof(*ps)));
}

static void TestSprint(weapAnimDef_t *def, int weapon) {
 playerState_t ps;
 animLayer_t *sprint=&cg_weapLayers[LAYER_SPRINT];
 refEntity_t sample;
 float len, time;
 int i;
 CHECK(def->clips[WANIM_SPRINT_IN].numFrames>1 && !def->clips[WANIM_SPRINT_IN].loop);
 CHECK(def->clips[WANIM_SPRINT_LOOP].numFrames>1 && def->clips[WANIM_SPRINT_LOOP].loop);
 CHECK(def->clips[WANIM_SPRINT_OUT].numFrames>1 && !def->clips[WANIM_SPRINT_OUT].loop);
 CHECK(fabs(CG_WeapAnim_ClipLength(def,WANIM_SPRINT_IN)-BG_WeaponSprintInTime(weapon))<1);
 CHECK(fabs(CG_WeapAnim_ClipLength(def,WANIM_SPRINT_OUT)-BG_WeaponSprintOutTime(weapon))<1);

 Ready(&ps,weapon);
 ps.weaponstate=WEAPON_SPRINT_IN; ps.weaponTime=BG_WeaponSprintInTime(ps.weapon);
 Update(def,&ps,16);
 CHECK(sprint->clip==WANIM_SPRINT_IN && sprint->weight==1 && sprint->time==0);
 ps.weaponTime/=2; CG_WeapAnim_UpdateLayers(def,&ps,16);
 len=CG_WeapAnim_LastFrameTime(def,WANIM_SPRINT_IN);
 CHECK(fabs(sprint->time-len*.5f)<.01f);
 CHECK(CG_WeapAnim_SampleFrame(def,sprint,&sample));
 CHECK(sample.frame>def->clips[WANIM_SPRINT_IN].firstFrame);

 /* A short sprint release reverses the partial picture, not a full carry. */
 ps.weaponstate=WEAPON_SPRINT_OUT; ps.weaponTime=BG_WeaponSprintOutTime(ps.weapon);
 Update(def,&ps,1);
 CHECK(sprint->clip==WANIM_SPRINT_OUT && fabs(sprint->startFraction-.5f)<.01f);
 len=CG_WeapAnim_LastFrameTime(def,WANIM_SPRINT_OUT);
 CHECK(fabs(sprint->time-len*.5f)<.01f);
 ps.weaponTime/=2; CG_WeapAnim_UpdateLayers(def,&ps,16);
 CHECK(fabs(sprint->time-len*.75f)<.01f);
 ps.weaponstate=WEAPON_SPRINT_IN; ps.weaponTime=BG_WeaponSprintInTime(ps.weapon);
 CG_WeapAnim_UpdateLayers(def,&ps,1);
 CHECK(fabs(sprint->startFraction-.25f)<.01f);

 /* Instant completion is just a new state; no named cancel or note check. */
 ps.weaponstate=WEAPON_SPRINTING; ps.weaponTime=0;
 CG_WeapAnim_UpdateLayers(def,&ps,8);
 CHECK(sprint->clip==WANIM_SPRINT_LOOP && sprint->weight==1);
 len=CG_WeapAnim_ClipLength(def,WANIM_SPRINT_LOOP);
 time=sprint->time;
 for(i=0;i<100;i++) {
  CG_WeapAnim_UpdateLayers(def,&ps,33);
  CHECK(sprint->time>time); time=sprint->time;
  CHECK(CG_WeapAnim_SampleFrame(def,sprint,&sample));
  CHECK(sample.frame>=def->clips[WANIM_SPRINT_LOOP].firstFrame &&
        sample.frame<def->clips[WANIM_SPRINT_LOOP].firstFrame+def->clips[WANIM_SPRINT_LOOP].numFrames);
 }
 /* Stopping early in any loop exits immediately, not at the end of a lap. */
 sprint->time=len*.1f;
 ps.weaponstate=WEAPON_SPRINT_OUT; ps.weaponTime=BG_WeaponSprintOutTime(ps.weapon);
 CG_WeapAnim_UpdateLayers(def,&ps,8);
 CHECK(sprint->clip==WANIM_SPRINT_OUT && sprint->time==0);

 /* Gameplay-ready/fire releases even a still-busy sprint picture. */
 ps.weaponstate=WEAPON_FIRING; ps.weaponTime=100;
 sprint->time=1;
 CG_WeapAnim_UpdateLayers(def,&ps,60);
 CHECK(sprint->targetWeight==0 && sprint->weight==0);
 CHECK(cg_weapLayers[LAYER_BASE].clip==WANIM_FIRE);
 CG_WeapAnim_WeaponChanged(WP_MACHINEGUN);
 CHECK(sprint->weight==0 && sprint->time==0);
}

static int StateClip(int state) {
 switch(state) {
 case WEAPON_RAISING: return WANIM_RAISE;
 case WEAPON_DROPPING: return WANIM_DROP;
 case WEAPON_FIRING: case WEAPON_BOLTING: return WANIM_FIRE;
 case WEAPON_SPRINT_IN: return WANIM_SPRINT_IN;
 case WEAPON_SPRINTING: return WANIM_SPRINT_LOOP;
 case WEAPON_SPRINT_OUT: return WANIM_SPRINT_OUT;
 }
 return WANIM_IDLE;
}
static void BeginSource(weapAnimDef_t *def,playerState_t *ps,int weapon,int state) {
 Ready(ps,weapon); ps->weaponstate=state;
 switch(state) {
 case WEAPON_RAISING: ps->weaponTime=BG_WeaponRaiseTime(weapon)/2; break;
 case WEAPON_DROPPING: ps->weaponTime=BG_WeaponDropTime(weapon)/2; break;
 case WEAPON_FIRING: case WEAPON_BOLTING:
  ps->weaponAnimSeq=ASEQ_FIRE; ps->weaponAnimTime=BG_WeaponFireLength(weapon)/3; break;
 case WEAPON_SPRINT_IN: ps->weaponTime=BG_WeaponSprintInTime(weapon)/2; break;
 case WEAPON_SPRINT_OUT: ps->weaponTime=BG_WeaponSprintOutTime(weapon)/2; break;
 }
 Update(def,ps,1);
}

static void TestOwnership(weapAnimDef_t *def) {
 const int states[]={WEAPON_RAISING,WEAPON_DROPPING,WEAPON_FIRING,WEAPON_BOLTING,
  WEAPON_SPRINT_IN,WEAPON_SPRINTING,WEAPON_SPRINT_OUT};
 const int weapons[]={WP_SHOTGUN,WP_MACHINEGUN,WP_RAILGUN,WP_M40A3};
 animLayer_t *retained=&cg_weapLayers[LAYER_RETAINED];
 playerState_t ps;
 refEntity_t sample;
 int s,w,ladder,t,clip;
 float time;
 /* Reuse the same authored clips with several weapon IDs and both holster
  * destinations. This intentionally catches per-weapon/per-destination rules. */
 for(w=0;w<ARRAY_LEN(weapons);w++) for(s=0;s<ARRAY_LEN(states);s++) for(ladder=0;ladder<2;ladder++) {
  BeginSource(def,&ps,weapons[w],states[s]); clip=StateClip(states[s]);
  /* Pmove keeps the action under a sprint (MW2's CheckForSprint), as it
   * keeps a raise or a drop: the sprint flag alone acquires their clip. The
   * shot's end lowers the gun into the sprint entry. */
  ps.pm_flags|=PMF_SPRINTING;
  if(states[s]==WEAPON_FIRING) ps.weaponstate=WEAPON_SPRINT_IN;
  Update(def,&ps,1);
  /* Sprint clips acquire on the drop itself; other clips acquire on entry. */
  ps.weaponstate=WEAPON_DROPPING;
  ps.weaponTime=ladder ? BG_LADDER_DROP_TIME : BG_WeaponDropTime(ps.weapon);
  if(ladder) { ps.stats[STAT_LADDER]=LADDER_ATTACHED|LADDER_HOLSTER; ps.pm_flags&=~PMF_SPRINTING; }
  for(t=ps.weaponTime;t>0;t--) {
   ps.weaponTime=t; Update(def,&ps,1);
   if(!CG_WeapAnim_HoldsDrop()) fprintf(stderr,"ownership: weapon %d state %d ladder %d remaining %d source %d\n",
    weapons[w],states[s],ladder,t,clip);
   CHECK(CG_WeapAnim_HoldsDrop());
   CHECK(retained->clip==clip && retained->weight==1 && retained->targetWeight==1);
   CHECK(cg_weapLayers[LAYER_MOVE].weight==0 && cg_weapLayers[LAYER_SPRINT].weight==0);
   CHECK(CG_WeapAnim_LadderLower()==0);	/* a retained picture keeps its pose: no ladder lowering under it */
  }
  /* Even a short source stays the owner for arbitrarily long holsters.
   * Authored one-shots clamp; authored loops keep moving. */
  Update(def,&ps,(int)(CG_WeapAnim_ClipLength(def,clip)*3));
  CHECK(CG_WeapAnim_HoldsDrop());
  CHECK(CG_WeapAnim_SampleFrame(def,retained,&sample));
  if(!def->clips[clip].loop) {
   int end=def->clips[clip].firstFrame+def->clips[clip].numFrames-1;
   CHECK(sample.frame==end && sample.oldframe==end);
  } else CHECK(sample.frame!=sample.oldframe);
  if(ladder) {
   ps.weaponstate=WEAPON_LADDER; Update(def,&ps,1);
   CHECK(!CG_WeapAnim_HoldsDrop() && retained->weight==0);
  } else {
   ps.pm_flags=0; ps.weaponstate=WEAPON_READY; ps.weaponTime=0;
   Update(def,&ps,1);
   CHECK(!CG_WeapAnim_HoldsDrop() && retained->weight<1 && retained->targetWeight==0);
   ps.weaponstate=WEAPON_FIRING; Update(def,&ps,1);
   CHECK(retained->weight==0 && cg_weapLayers[LAYER_BASE].clip==WANIM_FIRE);
  }
 }
 /* Initial pullout and sprint may arrive in the same first rendered frame. */
 Ready(&ps,WP_SHOTGUN); ps.weaponstate=WEAPON_RAISING;
 ps.weaponTime=BG_WeaponRaiseTime(ps.weapon); ps.pm_flags=PMF_SPRINTING;
 Update(def,&ps,1);
 CHECK(cg_retainedActive && retained->clip==WANIM_RAISE);
 /* Without sprint, interrupting a draw is not retention either: that same draw
  * runs back down from the pose on screen, never from the drop's first frame. */
 BeginSource(def,&ps,WP_SHOTGUN,WEAPON_RAISING); time=cg_weapLayers[LAYER_MOVE].time;
 ps.weaponstate=WEAPON_DROPPING; ps.weaponTime=BG_WeaponDropTime(ps.weapon);
 Update(def,&ps,1);
 CHECK(!cg_retainedActive && cg_weapLayers[LAYER_MOVE].clip==WANIM_RAISE);
 CHECK(cg_weapLayers[LAYER_MOVE].fit==MOVE_FIT_REVERSE && fabs(cg_weapLayers[LAYER_MOVE].time-time)<1);
 /* With no holster, a finished one-shot releases to normal sprint entry: the
  * action ends READY under the sprint flag, and the entry follows. */
 BeginSource(def,&ps,WP_SHOTGUN,WEAPON_BOLTING);
 ps.pm_flags=PMF_SPRINTING; Update(def,&ps,1);
 CHECK(cg_retainedActive && retained->clip==WANIM_FIRE);
 Update(def,&ps,(int)CG_WeapAnim_ClipLength(def,WANIM_FIRE)*2);
 ps.weaponstate=WEAPON_READY; ps.weaponAnimTime=-1; Update(def,&ps,1);
 CHECK(!cg_retainedActive && cg_weapLayers[LAYER_SPRINT].weight==0);
 ps.weaponstate=WEAPON_SPRINT_IN; ps.weaponTime=BG_WeaponSprintInTime(ps.weapon); Update(def,&ps,1);
 CHECK(!cg_retainedActive && cg_weapLayers[LAYER_SPRINT].clip==WANIM_SPRINT_IN);
 CHECK(cg_weapLayers[LAYER_SPRINT].startFraction==0);
 ps.weaponstate=WEAPON_SPRINTING; ps.weaponTime=0; Update(def,&ps,1);
 CHECK(!cg_retainedActive && cg_weapLayers[LAYER_SPRINT].clip==WANIM_SPRINT_LOOP);
}

static void TestExclusions(weapAnimDef_t *def) {
 const int equipment[]={WP_KNIFE,WP_FRAG,WP_FLASH,WP_SEMTEX};
 const int actions[]={WA_MELEE,WA_LETHAL,WA_TACTICAL};
 playerState_t ps;
 int i;
 for(i=RSEQ_START;i<=RSEQ_END;i++) {
  Ready(&ps,WP_SHOTGUN); ps.weaponstate=WEAPON_RELOADING;
  ps.weaponAnimSeq=i; ps.weaponAnimTime=BG_WeaponReloadSegLength(ps.weapon,i)/2;
  Update(def,&ps,1);
  ps.pm_flags=PMF_SPRINTING; ps.weaponstate=WEAPON_SPRINT_IN; Update(def,&ps,1);
  CHECK(!cg_retainedActive);
  CHECK(cg_weapLayers[LAYER_RETAINED].weight==0);
 }
 for(i=0;i<ARRAY_LEN(equipment);i++) {
  BeginSource(def,&ps,equipment[i],WEAPON_RAISING);
  ps.pm_flags=PMF_SPRINTING; Update(def,&ps,1);
  ps.weaponstate=WEAPON_DROPPING; Update(def,&ps,1);
  CHECK(!cg_retainedActive && !cg_previousSprint);
 }
 for(i=0;i<ARRAY_LEN(actions);i++) {
  BeginSource(def,&ps,WP_SHOTGUN,WEAPON_RAISING);
  ps.pm_flags=PMF_SPRINTING; Update(def,&ps,1); CHECK(cg_retainedActive);
  ps.weaponAction=actions[i]; Update(def,&ps,1);
  CHECK(!cg_retainedActive && cg_weapLayers[LAYER_RETAINED].weight==0);
 }
 BeginSource(def,&ps,WP_SHOTGUN,WEAPON_RAISING);
 ps.pm_flags=PMF_SPRINTING; Update(def,&ps,1);
 ps.weaponstate=WEAPON_RELOADING; Update(def,&ps,1);
 CHECK(!cg_retainedActive && cg_weapLayers[LAYER_RETAINED].weight==0);
 BeginSource(def,&ps,WP_SHOTGUN,WEAPON_RAISING);
 ps.pm_flags=PMF_SPRINTING; Update(def,&ps,1);
 ps.stats[STAT_HEALTH]=0; Update(def,&ps,1);
 CHECK(!cg_retainedActive && cg_weapLayers[LAYER_RETAINED].weight==0);
}

static void TestRelease(weapAnimDef_t *def) {
 playerState_t ps;
 animLayer_t *retained=&cg_weapLayers[LAYER_RETAINED];
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE];
 float time,weight;
 int held,t;
 for(held=0;held<2;held++) {
  BeginSource(def,&ps,WP_SHOTGUN,WEAPON_SPRINT_IN);
  ps.weaponstate=WEAPON_DROPPING; ps.weaponTime=BG_WeaponDropTime(ps.weapon);
  Update(def,&ps,1); CHECK(CG_WeapAnim_HoldsDrop()); time=retained->time;
  ps.weaponstate=held ? WEAPON_SPRINT_IN : WEAPON_READY;
  ps.weaponTime=held ? BG_WeaponSprintInTime(ps.weapon) : 0;
  Update(def,&ps,1);
  CHECK(!cg_retainedActive && retained->targetWeight==0 && retained->weight<1);
  if(held) {
   CHECK(cg_weapLayers[LAYER_SPRINT].time>=time);
   CHECK(cg_weapLayers[LAYER_SPRINT].startFraction>0);
  } else {
   /* The entry was still running: the forced idle takes it, and it plays on. */
   CHECK(retained->weight==0 && move->fit==MOVE_FIT_FORCED_IDLE);
   CHECK(move->clip==WANIM_SPRINT_IN && fabs(move->weight-ForcedIdleShare(1,1))<.0001f);
   CHECK(fabs(move->time-(time+1))<.01f);
  }
  weight=retained->weight;
  for(t=0;t<100 && retained->weight>0;t++) {
   Update(def,&ps,1); CHECK(retained->weight<weight); weight=retained->weight;
  }
  CHECK(retained->weight==0);
 }
}

static void TestContext(weapAnimDef_t *def) {
 playerState_t ps;
 int i;
 for(i=0;i<6;i++) {
  Ready(&ps,WP_SHOTGUN); ps.weaponstate=WEAPON_RAISING;
  CG_WeapAnim_BuildPose(&ps,1,1);
  ps.pm_flags=PMF_SPRINTING; CG_WeapAnim_BuildPose(&ps,1,1);
  CHECK(cg_retainedActive);
  ps.weaponstate=WEAPON_READY; ps.pm_flags=0;
  switch(i) {
  case 0: ps.weapon=WP_MACHINEGUN; break;
  case 1: ps.clientNum++; break;
  case 2: ps.persistant[PERS_SPAWN_COUNT]++; break;
  case 3: ps.eFlags^=EF_TELEPORT_BIT; break;
  case 4: ps.stats[STAT_ACTIVE_SLOT]=SLOT_SECONDARY; break;
  case 5: ps.slotAttachments[SLOT_PRIMARY]=BG_ATTACHMENT_REDDOT; break;
  }
  CG_WeapAnim_BuildPose(&ps,1,1);
  CHECK(!cg_retainedActive && cg_weapLayers[LAYER_RETAINED].weight==0);
 }
 (void)def;
}
static void TestFirstDraw(weapAnimDef_t *def, int weapon) {
 playerState_t ps;
 refEntity_t sample;
 int t;
 Ready(&ps,weapon);
 ps.weaponDraw=1; ps.weaponstate=WEAPON_RAISING;
 ps.weaponTime=BG_WeaponDrawTime(&ps)/2;
 Update(def,&ps,16);
 CHECK(cg_weapLayers[LAYER_MOVE].clip==WANIM_FIRST_RAISE);
 CHECK(fabs(CG_WeapAnim_ClipLength(def,WANIM_FIRST_RAISE)-BG_WeaponFirstRaiseTime(ps.weapon))<1);
 ps.pm_flags=PMF_SPRINTING; Update(def,&ps,1);
 CHECK(cg_retainedActive && cg_weapLayers[LAYER_RETAINED].clip==WANIM_FIRST_RAISE);
 ps.weaponstate=WEAPON_DROPPING; ps.weaponTime=BG_HolsterTime(&ps);
 for(t=0;t<2000;t+=8) Update(def,&ps,8);
 CHECK(cg_retainedActive && cg_weapLayers[LAYER_RETAINED].clip==WANIM_FIRST_RAISE);
 CHECK(cg_weapLayers[LAYER_RETAINED].time>=CG_WeapAnim_ClipLength(def,WANIM_FIRST_RAISE));
 CHECK(CG_WeapAnim_SampleFrame(def,&cg_weapLayers[LAYER_RETAINED],&sample));
 CHECK(sample.frame==def->clips[WANIM_FIRST_RAISE].firstFrame+def->clips[WANIM_FIRST_RAISE].numFrames-1);
 ps.weaponstate=WEAPON_READY; ps.weaponTime=0; ps.pm_flags=0;
 Update(def,&ps,1); CHECK(!cg_retainedActive);
 for(t=0;t<100;t++) Update(def,&ps,1);
 CHECK(cg_weapLayers[LAYER_RETAINED].weight==0);
}
/* YY is one continuous motion, driven by the REAL PM_Weapon (no hand-built
 * states). Gameplay is READY the moment the drop is cancelled; the picture is
 * MW2's forced idle, and a shot takes it over at once. */
void PickupWeaponStep(pmove_t *move, int msec);
int PickupNoteTime(int weapon, int seq, int note);
static pmove_t flow;
static playerState_t flowPs;
static void FlowTrace(trace_t *t,const vec3_t a,const vec3_t b,const vec3_t c,const vec3_t d,int e,int f) {
 (void)a;(void)b;(void)c;(void)e;(void)f;
 memset(t,0,sizeof(*t)); t->fraction=1; VectorCopy(d,t->endpos); t->entityNum=ENTITYNUM_NONE;
}
static void FlowBeginWith(int secondary) {
 bg_class_t cl=*BG_Class(0);
 memset(&flowPs,0,sizeof(flowPs)); memset(&flow,0,sizeof(flow));
 cl.slot[0]=WP_MACHINEGUN; cl.slot[1]=secondary; BG_ApplyClass(&flowPs,&cl);
 flowPs.stats[STAT_HEALTH]=100; flowPs.pm_type=PM_NORMAL;
 flowPs.weapon=WP_MACHINEGUN; flowPs.weaponstate=WEAPON_READY;
 flow.ps=&flowPs; flow.trace=FlowTrace; flow.cmd.weapon=BG_SLOT_COMMAND+SLOT_PRIMARY;
 CG_WeapAnim_Reset();
}
static void FlowBegin(void) { FlowBeginWith(WP_SHOTGUN); }
/* One 8ms command, then one rendered frame of the real presentation. */
static int flowMsec=8;	/* the command and frame length FlowStep runs */
static void FlowStep(void) {
 playerState_t before;
 flow.cmd.serverTime+=flowMsec; PickupWeaponStep(&flow,flowMsec);
 before=flowPs; cg.time+=flowMsec; CG_WeapAnim_BuildPose(&flowPs,1,flowMsec);
 CHECK(!memcmp(&before,&flowPs,sizeof(flowPs)));
}
static void FlowSlot(int slot) { flow.cmd.weapon=BG_SLOT_COMMAND+slot; }
/* A forced idle from its first picture to its last, 8ms a frame. `from` is the
 * clip's clock and `weight` its layer's weight before the cancel, `shown` the ms
 * of it already drawn (the cancel's own frame), `dir` the way the clip was
 * running. The clip plays on at its authored speed, a one-shot holding its end
 * and a loop turning; the weight is MW2's on every frame; the gun stays ready;
 * and nothing is left of it once the transition is over. */
static void FlowForcedIdle(const weapAnimDef_t *def,int clip,float from,float weight,int dir,int shown) {
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE];
 float span=CG_WeapAnim_ClockSpan(def,clip),time=from+shown*dir;
 int elapsed;
 for(elapsed=shown;elapsed<FORCE_IDLE_MS;elapsed+=8) {
  if(!def->clips[clip].loop) {
   if(time>span) time=span;
   if(time<0) time=0;
  }
  CHECK(flowPs.weaponstate==WEAPON_READY && flowPs.weaponTime==0);
  CHECK(cg_returnTime==RETURN_BLEND_MSEC); /* no pose release over it */
  CHECK(move->clip==clip && move->fit==MOVE_FIT_FORCED_IDLE);
  if(fabs(move->time-time)>=.01f || fabs(move->weight-ForcedIdleShare(weight,(float)elapsed))>=.0001f)
   fprintf(stderr,"forced idle: clip %d at %dms: clock %.3f want %.3f, weight %.5f want %.5f\n",
    clip,elapsed,move->time,time,move->weight,ForcedIdleShare(weight,(float)elapsed));
  CHECK(fabs(move->time-time)<.01f);
  CHECK(fabs(move->weight-ForcedIdleShare(weight,(float)elapsed))<.0001f);
  FlowStep(); time+=8*dir;
 }
 CHECK(flowPs.weaponstate==WEAPON_READY && flowPs.weaponTime==0);
 CHECK(move->fit==MOVE_FIT_NONE && move->weight==0 && move->targetWeight==0);
}
/* A Y pressed during a forced idle starts the holster over, as MW2 starts its
 * drop animation over, but from the pose on screen: the fading clip is let go,
 * the drop fades in from its first frame, and the 100ms release covers it. */
static void FlowHolsterMidForcedIdle(int clip) {
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE];
 modelPose_t before,after;
 int t;
 for(t=0;t<FORCE_IDLE_MS/6;t+=8) { FlowStep(); }
 CHECK(move->fit==MOVE_FIT_FORCED_IDLE && move->clip==clip && move->weight>0 && move->weight<1);
 Picture(&flowPs,0,&before);
 FlowSlot(flowPs.stats[STAT_ACTIVE_SLOT]==SLOT_PRIMARY ? SLOT_SECONDARY : SLOT_PRIMARY); FlowStep();
 CHECK(flowPs.weaponstate==WEAPON_DROPPING);
 CHECK(move->clip==WANIM_DROP && move->fit==MOVE_FIT_FORWARD && move->startFraction==0);
 CHECK(move->weight>0 && move->weight<1 && move->targetWeight==1);
 CHECK(cg_returnTime==0);
 Picture(&flowPs,0,&after);
 CHECK(PoseDistance(&before,&after)<.001f);
}
static void TestFlow(weapAnimDef_t *def) {
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE];
 float raise=CG_WeapAnim_ClipLength(def,WANIM_RAISE), last;
 int sixth,t,native;
 /* MW2's numbers: the transition is the float at iw4x 0x711ddc, the floor the
  * double at 0x6f7d60. */
 CHECK(FORCE_IDLE_MS==500.0f && FORCE_IDLE_FLOOR==0.001f);
 for(sixth=1;sixth<=5;sixth+=2) {
  /* YY during the SPAS draw: Y reverses the same draw; Y again and the gun is
   * ready, with that draw still running down while idle takes its weight. */
  FlowBegin(); FlowSlot(SLOT_SECONDARY);
  for(t=0;t<10000 && !(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_RAISING &&
   flowPs.weaponTime<=BG_WeaponRaiseTime(WP_SHOTGUN)*(6-sixth)/6);t+=8) FlowStep();
  CHECK(move->clip==WANIM_RAISE && move->weight==1); last=move->time;
  FlowSlot(SLOT_PRIMARY);
  for(t=0;t<48;t+=8) {
   FlowStep(); CHECK(flowPs.weaponstate==WEAPON_DROPPING);
   /* Reverse the visible stretch over the holster lock, which need not equal
    * the draw's duration. Never traverse more than a whole draw in that time. */
   CHECK(move->clip==WANIM_RAISE && move->fit==MOVE_FIT_REVERSE && move->time<=last+.01f &&
    last-move->time<=8*raise/BG_WeaponDropTime(WP_SHOTGUN)+.01f);
   last=move->time;
  }
  FlowSlot(SLOT_SECONDARY); FlowStep();
  FlowForcedIdle(def,WANIM_RAISE,last,1,-1,8);
  /* YY cancelling the SPAS holster: the drop runs on while idle takes its weight. */
  for(t=0;t<200;t+=8) FlowStep();
  CHECK(flowPs.weaponstate==WEAPON_READY && move->weight==0);
  FlowSlot(SLOT_PRIMARY); FlowStep();
  /* A gun at rest fades into its holster instead of popping to frame 0. */
  CHECK(flowPs.weaponstate==WEAPON_DROPPING && move->clip==WANIM_DROP && move->weight>0 && move->weight<1);
  while(flowPs.weaponstate==WEAPON_DROPPING &&
   flowPs.weaponTime>BG_WeaponDropTime(WP_SHOTGUN)*(6-sixth)/6) FlowStep();
  CHECK(flowPs.weaponstate==WEAPON_DROPPING && move->clip==WANIM_DROP && move->weight==1);
  last=move->time;
  FlowSlot(SLOT_SECONDARY); FlowStep();
  FlowForcedIdle(def,WANIM_DROP,last,1,1,8);
 }
 /* A drop cancelled while it is still fading in from idle: its weight sets off
  * from where it stood, and idle's from what that left of it (no floor). */
 FlowBegin(); FlowSlot(SLOT_SECONDARY);
 for(t=0;t<10000 && !(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_READY && move->weight==0);t+=8) FlowStep();
 FlowSlot(SLOT_PRIMARY); FlowStep(); FlowStep();
 CHECK(flowPs.weaponstate==WEAPON_DROPPING && move->clip==WANIM_DROP && move->weight>0 && move->weight<1);
 last=move->time;
 { float weight=move->weight,idle=cg_weapLayers[LAYER_BASE].time;
   FlowSlot(SLOT_SECONDARY); FlowStep();
   /* idle is on screen under it, so its own clock runs on: MW2's restart of
    * idle is taken only where the clip hides it */
   CHECK(cg_weapLayers[LAYER_BASE].clip==WANIM_IDLE && cg_weapLayers[LAYER_BASE].time==idle+8);
   FlowForcedIdle(def,WANIM_DROP,last,weight,1,8); }
 /* Y again during either kind of forced idle, in both rendering paths. */
 LoadAuthoredPoses("assets/baseq3/models/weapons2/spas12/view.iqm");
 for(native=0;native<2;native++) {
  nativePose=native;
  FlowBegin(); FlowSlot(SLOT_SECONDARY);
  for(t=0;t<10000 && !(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_RAISING &&
   flowPs.weaponTime<=BG_WeaponRaiseTime(WP_SHOTGUN)/2);t+=8) FlowStep();
  FlowSlot(SLOT_PRIMARY); FlowStep(); FlowSlot(SLOT_SECONDARY); FlowStep();
  FlowHolsterMidForcedIdle(WANIM_RAISE);
  FlowBegin(); FlowSlot(SLOT_SECONDARY);
  for(t=0;t<10000 && !(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_READY && move->weight==0);t+=8) FlowStep();
  FlowSlot(SLOT_PRIMARY); FlowStep();
  while(flowPs.weaponstate==WEAPON_DROPPING && flowPs.weaponTime>BG_WeaponDropTime(WP_SHOTGUN)/2) FlowStep();
  CHECK(flowPs.weaponstate==WEAPON_DROPPING && move->clip==WANIM_DROP);
  FlowSlot(SLOT_SECONDARY); FlowStep();
  FlowHolsterMidForcedIdle(WANIM_DROP);
  /* Sprinting out of a forced idle carries nothing: it is on its way out, not
   * an action, and the entry starts over, released from the pose on screen. */
  FlowSlot(SLOT_SECONDARY); FlowStep();
  CHECK(flowPs.weaponstate==WEAPON_READY && move->fit==MOVE_FIT_FORCED_IDLE && move->clip==WANIM_DROP);
  flowPs.pm_flags|=PMF_SPRINTING; flowPs.weaponstate=WEAPON_SPRINT_IN;
  flowPs.weaponTime=BG_WeaponSprintInTime(flowPs.weapon);
  Update(def,&flowPs,8);
  CHECK(!cg_retainedActive && cg_weapLayers[LAYER_SPRINT].clip==WANIM_SPRINT_IN);
  CHECK(cg_weapLayers[LAYER_SPRINT].startFraction==0 && cg_weapLayers[LAYER_SPRINT].time==0);
  CHECK(move->weight==0 && move->fit==MOVE_FIT_NONE && cg_returnTime==0);
 }
 nativePose=qfalse;
 /* YY then fire: the shot owns the picture on its first frame. */
 FlowBegin(); FlowSlot(SLOT_SECONDARY);
 for(t=0;t<10000 && !(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_RAISING &&
  flowPs.weaponTime<=BG_WeaponRaiseTime(WP_SHOTGUN)/2);t+=8) FlowStep();
 FlowSlot(SLOT_PRIMARY); FlowStep(); FlowSlot(SLOT_SECONDARY); FlowStep();
 CHECK(flowPs.weaponstate==WEAPON_READY && move->fit==MOVE_FIT_FORCED_IDLE);
 flow.cmd.buttons=BUTTON_ATTACK; FlowStep();
 CHECK(flowPs.weaponstate==WEAPON_FIRING && move->targetWeight==0 && move->fit==MOVE_FIT_NONE);
 CHECK(cg_weapLayers[LAYER_BASE].clip==WANIM_FIRE);
 CHECK(cg_returnTime==RETURN_BLEND_MSEC);	/* a cut, not a release */
 /* A raise that runs its lock out is not a cancel: it ends on its last frame
  * and hands to idle with the short crossfade, never a forced idle. */
 FlowBegin(); FlowSlot(SLOT_SECONDARY);
 for(t=0;t<10000 && !(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_READY);t+=8) {
  FlowStep(); CHECK(move->fit!=MOVE_FIT_FORCED_IDLE);
 }
 CHECK(flowPs.weapon==WP_SHOTGUN && move->fit==MOVE_FIT_NONE && move->targetWeight==0);
 CHECK(move->clip==WANIM_RAISE && move->time==raise && move->weight>0 && move->weight<1);
 for(t=0;t<48;t+=8) { FlowStep(); CHECK(move->time==raise && move->fit==MOVE_FIT_NONE); }
 CHECK(move->weight==0);
}
/* The knife puts nothing down (MW2's MeleeInit and MeleeEnd write over the
 * gun's state): the press takes the gun away on that command, no drop is ever
 * fitted for it or after it, and the gun comes back up its draw clip fitted to
 * the quick raise pmove stamped at BG_MELEE_TIME, arriving with that lock. A
 * lunge's knife (the command's charge past player_meleeRange) is the same at
 * its own time, BG_MELEE_CHARGE_TIME. */
static void TestKnifePictureAt(weapAnimDef_t *def,int chargeDist,int msec) {
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE];
 float raise=CG_WeapAnim_ClipLength(def,WANIM_RAISE),last=0;
 int t,since,end=chargeDist>BG_MELEE_RANGE ? BG_MELEE_CHARGE_TIME : BG_MELEE_TIME;
 flowMsec=msec;
 FlowBegin(); FlowSlot(SLOT_SECONDARY);
 for(t=0;t<10000 && !(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_READY && move->weight==0);t+=msec) FlowStep();
 flow.cmd.buttons=BUTTON_MELEE; flow.cmd.meleeChargeDist=chargeDist; FlowStep(); flow.cmd.buttons=0; flow.cmd.meleeChargeDist=0;
 CHECK(flowPs.weapon==WP_KNIFE && flowPs.weaponstate==WEAPON_RAISING && (flowPs.weaponAction&WA_TYPE_MASK)==WA_MELEE);
 CHECK(flowPs.weaponDraw==(chargeDist>BG_MELEE_RANGE ? WDRAW_MELEE_CHARGE : WDRAW_NORMAL) && flowPs.weaponTime==BG_MeleeDelay(&flowPs));
 for(since=0;since<10000 && flowPs.weapon==WP_KNIFE;) {
  FlowStep(); since+=msec;
  CHECK(flowPs.weaponstate!=WEAPON_DROPPING && !(move->fit==MOVE_FIT_FORWARD && move->clip==WANIM_DROP));
 }
 /* the first command at or past the knife's time: straight into the quick raise */
 CHECK(since>=end && since-msec<end);
 CHECK(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_RAISING &&
  flowPs.weaponTime==BG_WeaponQuickRaiseTime(WP_SHOTGUN) && BG_WeaponDrawTime(&flowPs)==flowPs.weaponTime);
 CHECK(move->clip==WANIM_RAISE && move->fit==MOVE_FIT_FORWARD);
 while(flowPs.weaponstate==WEAPON_RAISING) {
  float want=(1.0f-(float)flowPs.weaponTime/BG_WeaponQuickRaiseTime(WP_SHOTGUN))*raise;
  CHECK(move->clip==WANIM_RAISE && fabs(move->time-want)<=.01f && move->time>=last-.01f);
  last=move->time; FlowStep();
 }
 CHECK(last>=raise*.9f && flowPs.weaponstate==WEAPON_READY);
 flowMsec=8;
}
/* the plain knife and a lunge, at 8, 16 and 33ms commands */
static void TestKnifePicture(weapAnimDef_t *def,int chargeDist) {
 TestKnifePictureAt(def,chargeDist,8);
 TestKnifePictureAt(def,chargeDist,16);
 TestKnifePictureAt(def,chargeDist,33);
}
/* A grenade pressed during a running holster keeps that drop: the picture runs
 * on at the gun's own rate, across BG_HolsterTime handing over to the quick
 * drop's fit, and arrives with the lock. */
static void TestKeptHolster(weapAnimDef_t *def) {
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE];
 float drop=CG_WeapAnim_ClipLength(def,WANIM_DROP),last=0;
 float rate=8*drop/BG_WeaponDropTime(WP_SHOTGUN)*1.02f+.01f;
 int t;
 FlowBegin(); FlowSlot(SLOT_SECONDARY);
 for(t=0;t<10000 && !(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_READY && move->weight==0);t+=8) FlowStep();
 FlowSlot(SLOT_PRIMARY); FlowStep();
 for(t=0;t<200;t+=8) FlowStep();
 flow.cmd.buttons=BUTTON_LETHAL; FlowStep(); flow.cmd.buttons=0;
 CHECK((flowPs.weaponAction&WA_TYPE_MASK)==WA_LETHAL && flowPs.weapon==WP_SHOTGUN &&
  flowPs.weaponstate==WEAPON_DROPPING && flowPs.weaponTime>BG_WeaponQuickDropTime(WP_SHOTGUN));
 while(flowPs.weaponstate==WEAPON_DROPPING && flowPs.weapon==WP_SHOTGUN) {
  last=move->time; FlowStep();
  if(flowPs.weaponstate==WEAPON_DROPPING && flowPs.weapon==WP_SHOTGUN) {
   CHECK(move->clip==WANIM_DROP && move->time>=last-.01f && move->time-last<=rate);
  }
 }
 CHECK(last>=drop*.95f);
}
/* A ladder grabbed inside a running holster restamps nothing: MW2's
 * PM_BeginWeaponChange returns for a drop already running (0x575F96-0x575FB1),
 * so the swap's drop, or the draw it reversed, keeps its time and its fit. The
 * picture runs on at the same rate to the drop's own end, never skipped ahead
 * and never stalled, with none of the ladder holster's lowering under it; at
 * that end the hands are the ladder's (FinishWeaponChange on a ladder, 0x576388:
 * WEAPON_LADDER) and the gun is out of view. (This test pinned Peace's old
 * restamp of that drop as the 100ms ladder holster.) */
static void TestLadderKeepsDrop(weapAnimDef_t *def,int gun) {
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE];
 float len,step,last;
 int reversed,t,lock,fit;
 for(reversed=0;reversed<2;reversed++) {
  FlowBeginWith(gun); FlowSlot(SLOT_SECONDARY);
  for(t=0;t<10000 && !(flowPs.weapon==gun && (reversed ? flowPs.weaponstate==WEAPON_RAISING &&
   flowPs.weaponTime<=BG_WeaponDrawTime(&flowPs)/2 : flowPs.weaponstate==WEAPON_READY && move->weight==0));t+=8) FlowStep();
  FlowSlot(SLOT_PRIMARY); FlowStep();
  while(flowPs.weaponstate==WEAPON_DROPPING && flowPs.weaponTime>BG_WeaponDropTime(gun)*(reversed ? 3 : 2)/4) FlowStep();
  CHECK(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_DROPPING && BG_HolsterTime(&flowPs)==BG_WeaponDropTime(gun));
  CHECK(move->fit==(reversed ? MOVE_FIT_REVERSE : MOVE_FIT_FORWARD) && move->weight==1);
  len=CG_WeapAnim_ClipLength(def,move->clip); step=8*len/BG_WeaponDropTime(gun)*1.02f+.01f; last=move->time;
  fit=move->fit; lock=flowPs.weaponTime;
  flowPs.stats[STAT_LADDER]|=LADDER_ATTACHED;	/* PM_CheckLadder's grab, ahead of PM_Weapon */
  FlowStep();
  CHECK(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_DROPPING && flowPs.weaponTime==lock-8);
  CHECK(!(flowPs.stats[STAT_LADDER]&LADDER_HOLSTER) && BG_HolsterTime(&flowPs)==BG_WeaponDropTime(gun));
  CHECK(fabs(move->time-last)<=step && (reversed ? move->time<last : move->time>last));
  while(flowPs.weaponstate==WEAPON_DROPPING && flowPs.weapon==gun) {
   last=move->time; lock=flowPs.weaponTime; FlowStep();
   if(flowPs.weaponstate==WEAPON_DROPPING && flowPs.weapon==gun) {
    CHECK(flowPs.weaponTime==lock-8 && !(flowPs.stats[STAT_LADDER]&LADDER_HOLSTER) && move->fit==fit);
    CHECK(fabs(move->time-last)<=step && (reversed ? move->time<=last+.01f : move->time>=last-.01f));
    CHECK(CG_WeapAnim_LadderLower()==0 && !BG_LadderHolsterDown(&flowPs) && !CG_WeapAnim_LadderStowed(&flowPs));
   }
  }
  CHECK(lock<=8 && flowPs.weapon==gun && flowPs.weaponstate==WEAPON_LADDER && CG_WeapAnim_LadderLower()==0);
  CHECK(reversed ? last<=len*.1f : last>=len*.9f);
 }
}
/* A holster keeps its sprint source through its whole duration. A grenade
 * pressed part way through leaves pmove running that same drop (MW2's
 * OffHandInit keeps a running drop), so the retained picture stays at full
 * weight until the weapon changes; it is never cut to idle mid-holster. */
static void TestRetainedKeptHolster(void) {
 animLayer_t *retained=&cg_weapLayers[LAYER_RETAINED];
 int quick,t,clip;
 for(quick=0;quick<2;quick++) {
  FlowBegin(); FlowSlot(SLOT_SECONDARY);
  for(t=0;t<10000 && !(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_READY &&
   cg_weapLayers[LAYER_MOVE].weight==0);t+=8) FlowStep();
  flowPs.pm_flags|=PMF_SPRINTING;	/* PM_CheckSprint's flag, ahead of PM_Weapon */
  for(t=0;t<10000 && flowPs.weaponstate!=WEAPON_SPRINTING;t+=8) FlowStep();
  FlowSlot(SLOT_PRIMARY); FlowStep();
  CHECK(flowPs.weaponstate==WEAPON_DROPPING && CG_WeapAnim_HoldsDrop()); clip=retained->clip;
  /* Half the gun's own holster left, or less than a quick drop (the fit hands over). */
  while(flowPs.weaponstate==WEAPON_DROPPING && flowPs.weaponTime>(quick ?
   BG_WeaponQuickDropTime(WP_SHOTGUN)*3/4 : BG_WeaponDropTime(WP_SHOTGUN)/2)) FlowStep();
  CHECK(CG_WeapAnim_HoldsDrop() && retained->weight==1);
  flowPs.pm_flags&=~PMF_SPRINTING;	/* PM_CheckSprint ends sprint for the grenade */
  flow.cmd.buttons=BUTTON_LETHAL; FlowStep(); flow.cmd.buttons=0;
  CHECK((flowPs.weaponAction&WA_TYPE_MASK)==WA_LETHAL && flowPs.weapon==WP_SHOTGUN);
  while(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_DROPPING) {
   CHECK(CG_WeapAnim_HoldsDrop() && retained->clip==clip && retained->weight==1 && retained->targetWeight==1);
   CHECK(cg_weapLayers[LAYER_MOVE].weight==0 && cg_weapLayers[LAYER_SPRINT].weight==0);
   FlowStep();
  }
  CHECK(BG_IsActionWeapon(flowPs.weapon) && !CG_WeapAnim_HoldsDrop() && retained->weight==0);
 }
}
/* Every drop starts from the pose on screen (owner's rule). A spectator, killcam
 * or demo sees one state per snapshot, so YY then Y in one snapshot reaches the
 * picture as the same drop restamped higher at the same BG_HolsterTime: it
 * carries on from the pose, never from frame 0, and still lands with the lock. */
static void TestSnapshotRestamp(weapAnimDef_t *def) {
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE];
 float drop=CG_WeapAnim_ClipLength(def,WANIM_DROP),last;
 int t,lock,duration;
 FlowBegin(); FlowSlot(SLOT_SECONDARY);
 for(t=0;t<10000 && !(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_READY && move->weight==0);t+=8) FlowStep();
 FlowSlot(SLOT_PRIMARY); FlowStep();
 while(flowPs.weaponstate==WEAPON_DROPPING && flowPs.weaponTime>BG_WeaponDropTime(WP_SHOTGUN)/2) FlowStep();
 CHECK(flowPs.weaponstate==WEAPON_DROPPING && move->clip==WANIM_DROP && move->fit==MOVE_FIT_FORWARD);
 last=move->time; lock=flowPs.weaponTime; duration=BG_HolsterTime(&flowPs);
 FlowSlot(SLOT_SECONDARY); flow.cmd.serverTime+=8; PickupWeaponStep(&flow,8);	/* no picture */
 CHECK(flowPs.weaponstate==WEAPON_READY);
 FlowSlot(SLOT_PRIMARY); FlowStep();
 CHECK(flowPs.weaponstate==WEAPON_DROPPING && flowPs.weaponTime>lock && BG_HolsterTime(&flowPs)==duration);
 CHECK(move->clip==WANIM_DROP && fabs(move->time-last)<=16*drop/duration+.01f);
 while(flowPs.weaponstate==WEAPON_DROPPING && flowPs.weapon==WP_SHOTGUN) {
  last=move->time; FlowStep();
  if(flowPs.weaponstate==WEAPON_DROPPING) CHECK(move->time>=last-.01f && move->time-last<=8*drop/duration+.01f);
 }
 CHECK(last>=drop*.9f);
}
/* MW2's OffHandInit keeps a running drop's time and its animation. On a gun
 * whose own drop is shorter than its quick drop (clips are data; any gun may get
 * them), a grenade hands the fit to the longer quick drop at the same lock: the
 * drop, or a late draw played back down, runs on at the gun's own rate. */
static void TestShortDropKept(void) {
 const int gun=WP_MACHINEGUN, drop=BG_WeaponDropTime(gun), quick=BG_WeaponQuickDropTime(gun);
 weapAnimDef_t *def=&bg_weapAnimDefs[gun];
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE];
 float len,rate=0,last=0;
 int reversed,pressed,t;
 CHECK(drop<quick);
 CG_WeapAnim_RegisterClips(gun,1,"assets/baseq3/models/weapons2/spas12/view.cfg");
 for(reversed=0;reversed<2;reversed++) {
  FlowBegin(); FlowStep(); FlowSlot(SLOT_SECONDARY);
  if(reversed) {
   for(t=0;t<10000 && !(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_READY);t+=8) FlowStep();
   /* Back down from above drop/quick of the draw: the longer fit needs an anchor above 1. */
   FlowSlot(SLOT_PRIMARY);
   for(t=0;t<10000 && !(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_RAISING &&
    flowPs.weaponTime<=BG_WeaponDrawTime(&flowPs)*(quick-drop)/quick/2);t+=8) FlowStep();
   FlowSlot(SLOT_SECONDARY);
  }
  FlowStep();
  CHECK(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_DROPPING && BG_HolsterTime(&flowPs)==drop);
  CHECK(move->fit==(reversed ? MOVE_FIT_REVERSE : MOVE_FIT_FORWARD));
  len=CG_WeapAnim_ClipLength(def,move->clip);
  if(reversed) CHECK(move->startFraction*quick>drop);
  for(pressed=0;flowPs.weapon==gun && flowPs.weaponstate==WEAPON_DROPPING;) {
   if(!pressed && flowPs.weaponTime<=drop/2) { flow.cmd.buttons=BUTTON_LETHAL; pressed=1; }
   last=move->time; FlowStep(); flow.cmd.buttons=0;
   if(flowPs.weapon!=gun || flowPs.weaponstate!=WEAPON_DROPPING) break;
   if(!rate) rate=fabs(move->time-last);
   CHECK(fabs(fabs(move->time-last)-rate)<=rate*.02f+.01f && (reversed ? move->time<=last+.01f : move->time>=last-.01f));
  }
  CHECK(pressed && (flowPs.weaponAction&WA_TYPE_MASK)==WA_LETHAL);
  if(!reversed) CHECK(fabs(rate-8*len/drop)<=rate*.02f && last>=len*.9f);
  rate=0;
 }
 CG_WeapAnim_RegisterClips(gun,0,NULL);
}
/* A short sprint, Y, end the sprint, Y: the real PM_Weapon cancels the
 * holster immediately. The entry or exit the holster kept is what the forced
 * idle takes: it plays on to its end while idle takes its weight, in both
 * native and frame-only rendering, with no gameplay lock.
 * PM_CheckSprint's flag is set and cleared directly here; how a sprint ends
 * (MW2's latch) is TestSprintReentry's and the loadout suite's. */
static void TestSprintFlow(weapAnimDef_t *def) {
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE], *retained=&cg_weapLayers[LAYER_RETAINED];
 modelPose_t after,want;
 int native,exiting,t,part,clip;
 float from;
 LoadAuthoredPoses("assets/baseq3/models/weapons2/spas12/view.iqm");
 for(native=0;native<2;native++)for(exiting=0;exiting<2;exiting++)for(part=1;part<4;part++) {
  nativePose=native;
  FlowBegin(); FlowSlot(SLOT_SECONDARY);
  for(t=0;t<10000 && !(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_READY &&
   move->weight==0);t+=8) FlowStep();
  flow.cmd.buttons=BUTTON_SPRINT; flowPs.pm_flags|=PMF_SPRINTING;
  for(t=0;t<BG_WeaponSprintInTime(flowPs.weapon)*part/4;t+=8) FlowStep();
  CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN);
  /* Ending it just before the first Y can also leave a partial exit as the
   * visible source. Both halves of a posture transition are cancellable. */
  if(exiting) {
   flow.cmd.buttons=0; flowPs.pm_flags&=~PMF_SPRINTING;
   FlowStep(); FlowStep(); CHECK(flowPs.weaponstate==WEAPON_SPRINT_OUT);
  }
  clip=exiting ? WANIM_SPRINT_OUT : WANIM_SPRINT_IN;
  FlowSlot(SLOT_PRIMARY); FlowStep();
  CHECK(flowPs.weaponstate==WEAPON_DROPPING && CG_WeapAnim_HoldsDrop());
  CHECK(retained->clip==clip && retained->weight==1);
  from=retained->time;
  flow.cmd.buttons=0; flowPs.pm_flags&=~PMF_SPRINTING;
  FlowSlot(SLOT_SECONDARY); flow.cmd.serverTime+=8; PickupWeaponStep(&flow,8);
  Picture(&flowPs,0,&after);
  CHECK(flowPs.weaponstate==WEAPON_READY && flowPs.weaponTime==0);
  CHECK(!CG_WeapAnim_HoldsDrop() && retained->weight==0);
  /* The same clip at the same place; all idle has yet is MW2's floor. */
  CHECK(move->fit==MOVE_FIT_FORCED_IDLE && move->clip==clip && fabs(move->time-from)<.01f);
  /* MW2's mix of it where the holster began in the sprint. Begun in the exit
   * with the sprint over, MW2 cuts to its drop animation; the exit Peace kept
   * on screen instead is blended as Peace blends. */
  CHECK(move->mixTracks==def->tracks && (move->mixSide==MIX_SIDE_STORED)==!exiting);
  if(native) {
   ForcedIdleBegins();
   ForcedIdlePose(def,clip,from,0,ForcedIdleShare(1,0),exiting ? 0 : 1,&want);
   CHECK(RigDistance(&after,&want)<.001f);
  }
  FlowForcedIdle(def,clip,from,1,1,0);
  CHECK(cg_weapLayers[LAYER_SPRINT].weight==0);

  /* A trigger after cancellation takes the picture immediately, even while
   * the entry is still fading. It must never preserve a delayed shot. */
  flow.cmd.buttons=BUTTON_SPRINT; flowPs.pm_flags|=PMF_SPRINTING;
  for(t=0;t<64;t+=8) FlowStep();
  FlowSlot(SLOT_PRIMARY); FlowStep();
  flow.cmd.buttons=0; flowPs.pm_flags&=~PMF_SPRINTING;
  FlowSlot(SLOT_SECONDARY); FlowStep(); CHECK(move->fit==MOVE_FIT_FORCED_IDLE);
  flow.cmd.buttons=BUTTON_ATTACK; FlowStep();
  CHECK(flowPs.weaponstate==WEAPON_FIRING && move->targetWeight==0 && move->fit==MOVE_FIT_NONE);
  CHECK(!cg_retainedActive && retained->weight==0);
 }
 nativePose=qfalse;
}

/* The glide's picture is MW2's forced idle, whatever sprint posture the holster
 * kept. Sprint, Y, end the sprint, Y: gameplay is ready at once, and
 * - the carry loop keeps turning,
 * - an exit already part way home plays on to its end,
 * - an entry still part way out plays on to its carry and holds it,
 * each losing its weight to idle in MW2's straight line over the transition.
 * An entry that has finished and is holding its carry is not running, so MW2
 * has nothing to blend and takes idle at once; here it is released as any
 * finished picture is. Shipped poses are compared frame by frame with MW2's
 * mix worked out by hand, in both rendering paths. */
#define POSTURE_CARRY   0	/* the entry finished and holding its carry */
#define POSTURE_EXITING 1	/* an exit already part way home */
#define POSTURE_LOOP    2	/* the carry loop, at its widest bob */
#define POSTURE_PARTIAL 3	/* an entry still part way out */
static void SprintPosture(playerState_t *ps,int weapon,int posture,int quarter) {
 modelPose_t pose;
 int in=BG_WeaponSprintInTime(weapon),out=BG_WeaponSprintOutTime(weapon);
 Ready(ps,weapon);
 ps->pm_flags=PMF_SPRINTING;ps->weaponstate=WEAPON_SPRINT_IN;ps->weaponTime=in;Picture(ps,0,&pose);
 if(posture==POSTURE_PARTIAL) {
  ps->weaponTime=in-in*quarter/4;Picture(ps,in*quarter/4,&pose);return;
 }
 ps->weaponTime=0;Picture(ps,in,&pose);
 if(posture==POSTURE_LOOP) {
  ps->weaponstate=WEAPON_SPRINTING;Picture(ps,0,&pose);
  Picture(ps,(int)CG_WeapAnim_ClipLength(&bg_weapAnimDefs[weapon],WANIM_SPRINT_LOOP)/4,&pose);
 } else if(posture==POSTURE_EXITING) {
  ps->pm_flags=0;ps->weaponstate=WEAPON_SPRINT_OUT;ps->weaponTime=out;Picture(ps,0,&pose);
  ps->weaponTime=out-out*quarter/4;Picture(ps,out*quarter/4,&pose);
 }
}
/* A sprint over the shot or the action, through the real PM_Weapon. Pmove
 * keeps the shot to its end and the action to its end (MW2's
 * PM_Weapon_CheckForSprint returns on FIRING/RECHAMBERING). MW2's shot ends
 * READY on its last command and its sprint check comes before the rechamber on
 * the next, so a sprint already on lowers the gun there, where the shot ended,
 * carrying the fire clip it was showing (the READY command between still shows
 * it), and the action is still owed: once the gun is back up it plays the
 * whole action from its open note. A sprint begun in the action lets the fire clip
 * play to its end with no sprint posture over it, and the entry starts from
 * rest on the command after the cycle ends READY: the gun never drops into a
 * carry over an unfinished pump or bolt. */
static void TestSprintAfterTheCycle(int gun) {
 animLayer_t *base=&cg_weapLayers[LAYER_BASE],*sprint=&cg_weapLayers[LAYER_SPRINT];
 animLayer_t *retained=&cg_weapLayers[LAYER_RETAINED];
 int press,t;
 /* pressed in the shot, in the action, and in the action after its close */
 for(press=0;press<3;press++) {
  FlowBeginWith(gun); FlowSlot(SLOT_SECONDARY);
  for(t=0;t<10000 && !(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_READY &&
   cg_weapLayers[LAYER_MOVE].weight==0);t+=8) FlowStep();
  CHECK(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_READY);
  flow.cmd.buttons=BUTTON_ATTACK; FlowStep(); flow.cmd.buttons=0;
  CHECK(flowPs.weaponstate==WEAPON_FIRING && base->clip==WANIM_FIRE);
  CHECK(flowPs.stats[STAT_UNCHAMBERED]&(1<<gun));
  for(t=0;t<10000 && press && !(flowPs.weaponstate==WEAPON_BOLTING &&
   (press==1 || !(flowPs.stats[STAT_UNCHAMBERED]&(1<<gun))));t+=8) FlowStep();
  CHECK(flowPs.weaponstate==(press ? WEAPON_BOLTING : WEAPON_FIRING));
  flowPs.pm_flags|=PMF_SPRINTING;
  if(!press) {
   /* the shot plays on to its end: its last command ends READY with the fire
    * clip still on screen at the open note, and the next lowers the gun
    * there, the action owed */
   for(t=0;t<10000;t+=8) {
    FlowStep();
    if(flowPs.weaponstate!=WEAPON_FIRING) break;
    CHECK(sprint->weight==0);
   }
   CHECK(flowPs.weaponstate==WEAPON_READY && BG_ShotAwaitsAction(&flowPs));
   CHECK(base->clip==WANIM_FIRE && sprint->weight==0);
   FlowStep();
   CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN && flowPs.weaponTime==BG_WeaponSprintInTime(gun));
   CHECK(flowPs.stats[STAT_UNCHAMBERED]&(1<<gun));
   /* the picture carries the fire clip it was showing into the sprint */
   CHECK(cg_retainedActive && retained->clip==WANIM_FIRE);
   for(t=0;t<BG_WeaponSprintInTime(gun)+8 && flowPs.weaponstate==WEAPON_SPRINT_IN;t+=8) FlowStep();
   CHECK(flowPs.weaponstate==WEAPON_SPRINTING && (flowPs.stats[STAT_UNCHAMBERED]&(1<<gun)));
   for(t=0;t<2000;t+=8) FlowStep();
   CHECK(!cg_retainedActive && sprint->clip==WANIM_SPRINT_LOOP && sprint->weight==1);
   /* back up: the sprint-out's last command ends READY and is over (MW2's
    * SPRINT_DROP ends in PM_Weapon_Idle, iw4x 0x5793D8 entry 25), and the
    * next starts the whole action, from its open note on the fire clip (MW2's
    * rechamber from READY), the shot not played again */
   flowPs.pm_flags&=~PMF_SPRINTING;
   for(t=0;t<BG_WeaponSprintOutTime(gun)+8 && flowPs.weaponstate==WEAPON_SPRINTING;t+=8) FlowStep();
   for(t=0;t<BG_WeaponSprintOutTime(gun)+8 && flowPs.weaponstate==WEAPON_SPRINT_OUT;t+=8) FlowStep();
   CHECK(flowPs.weaponstate==WEAPON_READY && (flowPs.stats[STAT_UNCHAMBERED]&(1<<gun)));
   FlowStep();
   CHECK(flowPs.weaponstate==WEAPON_BOLTING && flowPs.weaponAnimTime==PickupNoteTime(gun,ASEQ_FIRE,WNOTE_BOLT_OPEN));
   FlowStep();
   CHECK(flowPs.weaponstate==WEAPON_BOLTING && flowPs.weaponAnimTime==PickupNoteTime(gun,ASEQ_FIRE,WNOTE_BOLT_OPEN)+8);
   CHECK(base->clip==WANIM_FIRE && fabs(base->time-(float)(PickupNoteTime(gun,ASEQ_FIRE,WNOTE_BOLT_OPEN)+8)/BG_WeaponFireLength(gun)*
    CG_WeapAnim_ClipLength(&bg_weapAnimDefs[gun],WANIM_FIRE))<.01f);
   for(t=0;t<10000 && flowPs.weaponstate==WEAPON_BOLTING;t+=8) FlowStep();
   CHECK(flowPs.weaponstate==WEAPON_READY && !(flowPs.stats[STAT_UNCHAMBERED]&(1<<gun)));
   continue;
  }
  for(t=0;t<10000;t+=8) {
   FlowStep();
   if(flowPs.weaponstate==WEAPON_READY) break;
   CHECK(flowPs.weaponstate==WEAPON_BOLTING);
   CHECK(base->clip==WANIM_FIRE && sprint->weight==0);
   CHECK(!cg_retainedActive || (retained->clip==WANIM_FIRE && fabs(retained->time-base->time)<.5f));
  }
  /* The cycle's last command: chambered, still no sprint posture. */
  CHECK(flowPs.weaponstate==WEAPON_READY && !(flowPs.stats[STAT_UNCHAMBERED]&(1<<gun)));
  CHECK(sprint->weight==0);
  FlowStep();
  CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN && flowPs.weaponTime==BG_WeaponSprintInTime(gun));
  CHECK(!cg_retainedActive && retained->targetWeight==0);
  CHECK(sprint->clip==WANIM_SPRINT_IN && sprint->weight==1 && sprint->startFraction==0);
  for(t=0;t<BG_WeaponSprintInTime(gun)+8 && flowPs.weaponstate==WEAPON_SPRINT_IN;t+=8) FlowStep();
  CHECK(flowPs.weaponstate==WEAPON_SPRINTING && sprint->clip==WANIM_SPRINT_LOOP && sprint->weight==1);
 }
}
/* One fire clip from the shot to the action's end, through the real PM_Weapon
 * at 8ms. The shot's last command leaves the gun READY owing its action (MW2's
 * ShouldBeFiring) with the clip's clock at the open note, and the action
 * starts from there on the next command: the picture stays on the fire clip at
 * that clock across the READY command, with no base-action release eased over
 * it, and the release comes only when the action ends. */
static void TestShotPictureAcrossReady(int gun) {
 animLayer_t *base=&cg_weapLayers[LAYER_BASE];
 float len=CG_WeapAnim_ClipLength(&bg_weapAnimDefs[gun],WANIM_FIRE);
 int t,ready=0;
 CHECK(len>0);
 FlowBeginWith(gun); FlowSlot(SLOT_SECONDARY);
 for(t=0;t<10000 && !(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_READY &&
  cg_weapLayers[LAYER_MOVE].weight==0);t+=8) FlowStep();
 flow.cmd.buttons=BUTTON_ATTACK; FlowStep(); flow.cmd.buttons=0;
 CHECK(flowPs.weaponstate==WEAPON_FIRING && base->clip==WANIM_FIRE);
 for(t=0;t<10000;t+=8) {
  FlowStep();
  if(flowPs.weaponstate!=WEAPON_FIRING && flowPs.weaponstate!=WEAPON_BOLTING && !BG_ShotAwaitsAction(&flowPs)) break;
  if(BG_ShotAwaitsAction(&flowPs)) {
   ready++;
   CHECK(flowPs.weaponstate==WEAPON_READY && flowPs.weaponAnimTime==PickupNoteTime(gun,ASEQ_FIRE,WNOTE_BOLT_OPEN));
  }
  CHECK(base->clip==WANIM_FIRE && base->weight==1);
  CHECK(fabs(base->time-(float)flowPs.weaponAnimTime/BG_WeaponFireLength(gun)*len)<.01f);
  CHECK(cg_returnTime==RETURN_BLEND_MSEC && CG_WeapAnim_ReturnWeight()==0);
 }
 /* one READY command between the shot and its action, and the cycle's end is
  * the release */
 CHECK(ready==1 && flowPs.weaponstate==WEAPON_READY && !(flowPs.stats[STAT_UNCHAMBERED]&(1<<gun)));
 CHECK(cg_returnTime==0 && base->clip==WANIM_IDLE);
}
/* MW2's dry fire with the trigger held from the last round's shot and nothing
 * anywhere: the gun stays FIRING with no fire clock (BG_DryFiring) and plays its
 * idle (PM_Weapon_CheckFiringAmmo, 0x5770A0), so the picture plays the shot to
 * its end and then eases home, never the pump or bolt it does not work. */
static void TestDryFirePicture(int gun) {
 animLayer_t *base=&cg_weapLayers[LAYER_BASE];
 int t;
 FlowBeginWith(gun); FlowSlot(SLOT_SECONDARY);
 for(t=0;t<10000 && !(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_READY &&
  cg_weapLayers[LAYER_MOVE].weight==0);t+=8) FlowStep();
 flowPs.ammo[gun]=1; flowPs.ammoReserve[gun]=0;
 flow.cmd.buttons=BUTTON_ATTACK; FlowStep();
 CHECK(flowPs.weaponstate==WEAPON_FIRING && base->clip==WANIM_FIRE);
 for(t=0;t<10000 && flowPs.weaponstate==WEAPON_FIRING && !BG_DryFiring(&flowPs);t+=8) {
  CHECK(base->clip==WANIM_FIRE);
  FlowStep();
 }
 CHECK(BG_DryFiring(&flowPs) && !(flowPs.stats[STAT_UNCHAMBERED]&(1<<gun)));
 CHECK(base->clip==WANIM_IDLE && cg_returnTime==0);	/* the shot's pose eases home */
 for(t=0;t<3*BG_DRY_FIRE_TIME;t+=8) {
  FlowStep();
  CHECK(BG_DryFiring(&flowPs) && base->clip==WANIM_IDLE);
 }
 flow.cmd.buttons=0;
}
static void TestForcedIdlePicture(weapAnimDef_t *def,int weapon,const char *path) {
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE],*retained=&cg_weapLayers[LAYER_RETAINED];
 playerState_t ps;
 modelPose_t before,after,want,home;
 int native,posture,quarter,elapsed,t,clip,over;
 float from,time,span,off,worst=0;
 LoadAuthoredPoses(path);
 home=authored[def->clips[WANIM_SPRINT_IN].firstFrame];
 /* The holster begins in the sprint (an exit's: the sprint on again with it),
  * where MW2 starts no drop animation and what was playing plays on; or with
  * the sprint over on its command (over), where MW2 cuts to its drop
  * animation and Peace keeps the sprint's clip on screen in its place. Only
  * the first is MW2's picture, and only it is mixed MW2's way. */
 for(native=0;native<2;native++)for(over=0;over<2;over++)for(posture=POSTURE_CARRY;posture<=POSTURE_PARTIAL;posture++)
 for(quarter=1;quarter<4;quarter++) {
  if(posture!=POSTURE_EXITING && posture!=POSTURE_PARTIAL && quarter>1) continue;
  nativePose=native;
  SprintPosture(&ps,weapon,posture,quarter);
  ps.pm_flags=over ? 0 : PMF_SPRINTING;
  ps.weaponstate=WEAPON_DROPPING;ps.weaponTime=BG_WeaponDropTime(weapon);
  Picture(&ps,0,&before);CHECK(CG_WeapAnim_HoldsDrop());
  clip=retained->clip;from=retained->time;span=CG_WeapAnim_ClockSpan(def,clip);
  CHECK(clip==(posture==POSTURE_LOOP ? WANIM_SPRINT_LOOP : posture==POSTURE_EXITING ? WANIM_SPRINT_OUT : WANIM_SPRINT_IN));
  ps.pm_flags=0;ps.weaponstate=WEAPON_READY;ps.weaponTime=0;
  Picture(&ps,0,&after);
  CHECK(!CG_WeapAnim_HoldsDrop());
  if(posture==POSTURE_CARRY) {
   /* Finished: there is no forced idle. The held carry is let go in the
    * retained layer's own release, from the pose on screen. */
   CHECK(from>=span && move->fit==MOVE_FIT_NONE && move->weight==0);
   CHECK(retained->weight==1 && retained->targetWeight==0);
   CHECK(PoseDistance(&before,&after)<.001f);
   for(t=0;t*RETAINED_BLEND_SPEED<1;t+=8) {
    CHECK(retained->weight>0);Picture(&ps,8,&after);
    CHECK(ps.weaponstate==WEAPON_READY && ps.weaponTime==0 && move->fit==MOVE_FIT_NONE);
   }
   CHECK(retained->weight==0 && GunRotationDistance(&after,&home)<.02f); /* allow idle breathing */
   continue;
  }
  CHECK(from<span || def->clips[clip].loop);
  CHECK(move->fit==MOVE_FIT_FORCED_IDLE && move->clip==clip && retained->weight==0);
  CHECK(move->mixTracks==def->tracks && (move->mixSide==MIX_SIDE_STORED)==!over);
  time=from;
  ForcedIdleBegins();
  for(elapsed=0;elapsed<FORCE_IDLE_MS;elapsed+=8) {
   float share=ForcedIdleShare(1,(float)elapsed);
   if(!def->clips[clip].loop && time>span) time=span;
   CHECK(ps.weaponstate==WEAPON_READY && ps.weaponTime==0);
   CHECK(move->fit==MOVE_FIT_FORCED_IDLE && move->clip==clip);
   CHECK(fabs(move->time-time)<.01f && fabs(move->weight-share)<.0001f);
   ForcedIdlePose(def,clip,time,(float)elapsed,share,over ? 0 : 1,&want);
   /* RigDistance: a clip may store a joint's rotation with either sign. */
   off=RigDistance(&after,&want);
   if(off>worst) worst=off;
   if(off>=.002f)
    fprintf(stderr,"forced idle: gun %d native %d over %d posture %d quarter %d at %dms off %s by %.4f\n",
     weapon,native,over,posture,quarter,elapsed,over ? "the short way" : "MW2's mix",off);
   CHECK(off<.002f);
   Picture(&ps,8,&after);time+=8;
  }
  CHECK(move->fit==MOVE_FIT_NONE && move->weight==0 && move->targetWeight==0);
  CHECK(GunRotationDistance(&after,&home)<.02f); /* allow idle breathing */
  for(t=0;t<48;t+=8) {
   Picture(&ps,8,&after);
   CHECK(GunRotationDistance(&after,&home)<.02f);
  }
 }
 nativePose=qfalse;
}
/* MW2 counts a loop as finished on the update that wrapped it (XAnimHasFinished,
 * iw4x 0x4166b0: its time went back, or its cycle count went up), and a forced
 * idle that finds nothing still running starts idle with no transition. So a
 * holster cancelled on the picture after the carry loop wrapped is not
 * blended; cancelled one picture later, it is. */
static void TestLoopWrapIsFinished(weapAnimDef_t *def,int weapon) {
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE],*retained=&cg_weapLayers[LAYER_RETAINED];
 playerState_t ps;modelPose_t pose;
 float len=CG_WeapAnim_ClipLength(def,WANIM_SPRINT_LOOP);
 int late;
 for(late=0;late<2;late++) {
  SprintPosture(&ps,weapon,POSTURE_LOOP,1);
  ps.weaponstate=WEAPON_DROPPING;ps.weaponTime=BG_WeaponDropTime(weapon);
  Picture(&ps,0,&pose);CHECK(CG_WeapAnim_HoldsDrop() && retained->clip==WANIM_SPRINT_LOOP);
  /* run the kept loop to within 4ms of its end, then across it */
  Picture(&ps,(int)(len-fmodf(retained->time,len))-4,&pose);
  CHECK(fmodf(retained->time,len)>len-8);
  Picture(&ps,8,&pose);
  CHECK(fmodf(retained->time,len)<8);
  if(late) Picture(&ps,8,&pose);
  ps.pm_flags=0;ps.weaponstate=WEAPON_READY;ps.weaponTime=0;
  Picture(&ps,0,&pose);
  CHECK(!cg_retainedActive);
  if(late) {
   CHECK(move->fit==MOVE_FIT_FORCED_IDLE && move->clip==WANIM_SPRINT_LOOP && retained->weight==0);
  } else {
   CHECK(move->fit==MOVE_FIT_NONE && move->weight==0);
   CHECK(retained->weight==1 && retained->targetWeight==0);
  }
 }
}
/* Sprint and Y before the entry has visibly moved, then end the sprint and Y.
 * The entry is still running, so it is no different from any other: it plays
 * on at its authored speed toward its carry while idle takes its weight. The
 * gun leaves rest, gets most of the way to the carry, and is home when the
 * transition is over. */
static void TestForcedIdleFromUnmovedEntry(weapAnimDef_t *def,int weapon,const char *path) {
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE];
 playerState_t ps;
 modelPose_t before,after,want,home,carry;
 int native,elapsed;
 float span=CG_WeapAnim_ClockSpan(def,WANIM_SPRINT_IN),time,furthest;
 LoadAuthoredPoses(path);
 ClipPose(def,WANIM_SPRINT_IN,span,&carry);
 for(native=0;native<2;native++) {
  nativePose=native;Ready(&ps,weapon);
  ps.pm_flags=PMF_SPRINTING;ps.weaponstate=WEAPON_SPRINT_IN;
  ps.weaponTime=BG_WeaponSprintInTime(weapon);Picture(&ps,0,&home);
  ps.weaponstate=WEAPON_DROPPING;ps.weaponTime=BG_WeaponDropTime(weapon);
  Picture(&ps,0,&before);CHECK(CG_WeapAnim_HoldsDrop());
  ps.pm_flags=0;ps.weaponstate=WEAPON_READY;ps.weaponTime=0;
  Picture(&ps,0,&after);
  CHECK(move->fit==MOVE_FIT_FORCED_IDLE && move->clip==WANIM_SPRINT_IN && move->time==0);
  time=0;furthest=0;
  for(elapsed=0;elapsed<FORCE_IDLE_MS;elapsed+=8) {
   float share=ForcedIdleShare(1,(float)elapsed),d;
   if(time>span) time=span;
   CHECK(move->fit==MOVE_FIT_FORCED_IDLE && fabs(move->time-time)<.01f && fabs(move->weight-share)<.0001f);
   ForcedIdlePose(def,WANIM_SPRINT_IN,time,(float)elapsed,share,1,&want);
   CHECK(RigDistance(&after,&want)<.002f);
   d=GunRotationDistance(&after,&home);if(d>furthest) furthest=d;
   Picture(&ps,8,&after);time+=8;
  }
  CHECK(move->fit==MOVE_FIT_NONE && move->weight==0);
  CHECK(GunRotationDistance(&after,&home)<.015f);
  /* The entry reaches its carry with a good share of its weight left (MW2's
   * line, read at the entry's own length), so the gun got that far out. */
  CHECK(ForcedIdleShare(1,span)>.25f && furthest>GunRotationDistance(&carry,&home)*ForcedIdleShare(1,span)*.8f);
 }
 nativePose=qfalse;
}

/* A real floor and full Pmove keep landing in the sequence. A presentation
 * restart must depend on the picture still visible, never on old layer clocks
 * left behind by an airborne holster. */
static void FlowFloorTrace(trace_t *tr,const vec3_t start,const vec3_t mins,
 const vec3_t maxs,const vec3_t end,int pass,int mask) {
 float bottom=start[2]+(mins ? mins[2] : 0), endBottom=end[2]+(mins ? mins[2] : 0);
 (void)maxs;(void)pass;(void)mask;
 memset(tr,0,sizeof(*tr));tr->fraction=1;tr->entityNum=ENTITYNUM_NONE;
 VectorCopy(end,tr->endpos);
 if(bottom<-.01f) { tr->allsolid=tr->startsolid=qtrue;tr->fraction=0; }
 else if(endBottom<bottom && endBottom<=0) tr->fraction=bottom/(bottom-endBottom);
 if(tr->fraction<1) {
  int i;
  if(tr->fraction<0)tr->fraction=0;
  for(i=0;i<3;i++)tr->endpos[i]=start[i]+(end[i]-start[i])*tr->fraction;
  tr->plane.normal[2]=1;tr->entityNum=ENTITYNUM_WORLD;tr->contents=CONTENTS_SOLID;
 }
}
static int FlowFloorContents(const vec3_t point,int pass) {
 (void)pass;return point[2]<0 ? CONTENTS_SOLID : 0;
}
static void FlowWorldStep(qboolean render) {
 playerState_t before;
 flow.cmd.serverTime+=8;Pmove(&flow);cg.time+=8;
 if(render) {
  before=flowPs;CG_WeapAnim_BuildPose(&flowPs,1,8);
  CHECK(!memcmp(&before,&flowPs,sizeof(flowPs)));
 }
}
static void FlowWorldBegin(void) {
 int t;
 FlowBegin();FlowSlot(SLOT_SECONDARY);
 for(t=0;t<10000 && !(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_READY &&
  cg_weapLayers[LAYER_MOVE].weight==0);t+=8)FlowStep();
 CHECK(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_READY);
 flow.trace=FlowFloorTrace;flow.pointcontents=FlowFloorContents;flow.tracemask=MASK_PLAYERSOLID;
 flow.cmd.forwardmove=127;flowPs.commandTime=flow.cmd.serverTime;
 flowPs.speed=BG_PLAYER_SPEED;flowPs.gravity=800;flowPs.origin[2]=24;
 flowPs.groundEntityNum=ENTITYNUM_WORLD;FlowWorldStep(qtrue);
 CHECK(flowPs.groundEntityNum==ENTITYNUM_WORLD);
}
/* A sprint latches (MW2): letting go keeps it, and only a fresh press ends it.
 * Leaves the button up, so the next press starts a new sprint. */
static void FlowEndSprint(void) {
 flow.cmd.buttons=0;FlowWorldStep(qtrue);
 CHECK(flowPs.pm_flags&PMF_SPRINTING);
 flow.cmd.buttons=BUTTON_SPRINT;FlowWorldStep(qtrue);
 CHECK(!(flowPs.pm_flags&PMF_SPRINTING));
 flow.cmd.buttons=0;
}
static void TestSprintReentry(weapAnimDef_t *def) {
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE],*sprint=&cg_weapLayers[LAYER_SPRINT];
 modelPose_t before,after;
 int native,t,ammo,settle;
 float last,len=CG_WeapAnim_LastFrameTime(def,WANIM_SPRINT_IN);
 LoadAuthoredPoses("assets/baseq3/models/weapons2/spas12/view.iqm");
 for(native=0;native<2;native++) {
  nativePose=native;FlowWorldBegin();ammo=flowPs.ammo[WP_SHOTGUN];
  flow.cmd.upmove=127;FlowWorldStep(qtrue);flow.cmd.upmove=0;
  CHECK(flowPs.groundEntityNum==ENTITYNUM_NONE);
  flow.cmd.buttons=BUTTON_SPRINT;
  for(t=0;t<BG_WeaponSprintInTime(WP_SHOTGUN)*3/4;t+=8)FlowWorldStep(qtrue);
  CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN && flowPs.groundEntityNum==ENTITYNUM_NONE);
  FlowSlot(SLOT_PRIMARY);FlowWorldStep(qtrue);
  CHECK(flowPs.weaponstate==WEAPON_DROPPING && CG_WeapAnim_HoldsDrop());
  CHECK(flowPs.pm_flags&PMF_SPRINTING);	/* a swap does not end a sprint */
  FlowEndSprint();
  for(t=0;t<BG_WeaponDropTime(WP_SHOTGUN) && flowPs.groundEntityNum==ENTITYNUM_NONE;t+=8)
   FlowWorldStep(qtrue);
  CHECK(flowPs.groundEntityNum==ENTITYNUM_WORLD && flowPs.weaponstate==WEAPON_DROPPING);
  FlowSlot(SLOT_SECONDARY);FlowWorldStep(qtrue);
  /* The entry the holster kept finished while the player was in the air.
   * Nothing is still running, so there is no forced idle: the held carry is
   * let go as any finished picture is. */
  CHECK(flowPs.weaponstate==WEAPON_READY && flowPs.weaponTime==0 && !cg_retainedActive);
  CHECK(move->fit==MOVE_FIT_NONE && cg_weapLayers[LAYER_RETAINED].targetWeight==0);
  for(t=0;t<BG_WeaponSprintOutTime(WP_SHOTGUN)+100;t+=8)FlowWorldStep(qtrue);
  CHECK(move->weight==0 && sprint->weight==0 && !cg_retainedActive);
  CHECK(cg_weapLayers[LAYER_RETAINED].weight==0);
  flow.cmd.buttons=BUTTON_SPRINT;FlowWorldStep(qtrue);Picture(&flowPs,0,&after);
  CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN && flowPs.weaponTime==BG_WeaponSprintInTime(WP_SHOTGUN));
  CHECK(sprint->startFraction==0 && sprint->time==0);
  /* Idle breathes through its own loop; a new entry must start at its authored
   * ready pose rather than an arbitrary breathing frame or stale carry pose. */
  CHECK(PoseDistance(&after,&authored[def->clips[WANIM_SPRINT_IN].firstFrame])<.001f);
  for(t=0;t<BG_WeaponSprintInTime(WP_SHOTGUN)/2;t+=8) {
   last=sprint->time;FlowWorldStep(qtrue);
   CHECK(sprint->time>last && sprint->time-last<=len*8/BG_WeaponSprintInTime(WP_SHOTGUN)+.01f);
  }
  CHECK(flowPs.ammo[WP_SHOTGUN]==ammo);

  /* Re-request sprint while the cancelled entry is still in its forced idle.
   * MW2 starts the new entry's animation with no transition; here it starts
   * over too, never from the fading entry's old clock, but the picture is
   * released from the pose on screen. The full gameplay entry lock is stamped. */
  FlowSlot(SLOT_PRIMARY);FlowWorldStep(qtrue);FlowEndSprint();
  FlowSlot(SLOT_SECONDARY);FlowWorldStep(qtrue);
  CHECK(move->fit==MOVE_FIT_FORCED_IDLE && move->clip==WANIM_SPRINT_IN);
  for(t=0;t<32;t+=8)FlowWorldStep(qtrue);
  CHECK(move->fit==MOVE_FIT_FORCED_IDLE && fabs(move->weight-ForcedIdleShare(1,40))<.0001f);
  Picture(&flowPs,0,&before);
  flow.cmd.buttons=BUTTON_SPRINT;FlowWorldStep(qtrue);Picture(&flowPs,0,&after);
  CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN && flowPs.weaponTime==BG_WeaponSprintInTime(WP_SHOTGUN));
  CHECK(sprint->startFraction==0 && sprint->time==0 && sprint->weight==1);
  CHECK(move->fit==MOVE_FIT_NONE && move->weight==0 && cg_returnTime==0);
  CHECK(PoseDistance(&before,&after)<.001f);
  FlowWorldStep(qtrue);CHECK(sprint->time>0 && sprint->time<=len*8/BG_WeaponSprintInTime(WP_SHOTGUN)+.01f);

  /* One rendered entry frame still shows idle, but the next Y carries the
   * live transition forward before the second Y returns it. */
  FlowWorldBegin();flow.cmd.buttons=BUTTON_SPRINT;FlowWorldStep(qtrue);
  CHECK(sprint->clip==WANIM_SPRINT_IN && sprint->time==0);
  FlowSlot(SLOT_PRIMARY);FlowWorldStep(qtrue);
  CHECK(CG_WeapAnim_HoldsDrop() && cg_weapLayers[LAYER_RETAINED].clip==WANIM_SPRINT_IN);
  FlowEndSprint();FlowSlot(SLOT_SECONDARY);FlowWorldStep(qtrue);
  CHECK(flowPs.weaponstate==WEAPON_READY && move->fit==MOVE_FIT_FORCED_IDLE && move->clip==WANIM_SPRINT_IN);

  /* The glide out of a full sprint: the carry loop was the source, and it
   * keeps turning while idle takes its weight in MW2's straight line. No exit
   * clip is played. Gameplay is ready throughout. */
  for(settle=0;settle<2;settle++) {
   FlowWorldBegin();flow.cmd.buttons=BUTTON_SPRINT;
   for(t=0;t<BG_WeaponSprintInTime(WP_SHOTGUN)+32;t+=8)FlowWorldStep(qtrue);
   CHECK(flowPs.weaponstate==WEAPON_SPRINTING);
   FlowSlot(SLOT_PRIMARY);FlowWorldStep(qtrue);
   CHECK(CG_WeapAnim_HoldsDrop() && cg_weapLayers[LAYER_RETAINED].clip==WANIM_SPRINT_LOOP);
   FlowEndSprint();
   FlowSlot(SLOT_SECONDARY);FlowWorldStep(qtrue);
   CHECK(flowPs.weaponstate==WEAPON_READY && flowPs.weaponTime==0 && !cg_retainedActive);
   CHECK(cg_weapLayers[LAYER_RETAINED].weight==0);
   CHECK(move->fit==MOVE_FIT_FORCED_IDLE && move->clip==WANIM_SPRINT_LOOP);
   CHECK(fabs(move->weight-ForcedIdleShare(1,8))<.0001f);
   last=move->time;
   for(t=0;t<48;t+=8)FlowWorldStep(qtrue);
   CHECK(move->fit==MOVE_FIT_FORCED_IDLE && move->clip==WANIM_SPRINT_LOOP);
   CHECK(fabs(move->weight-ForcedIdleShare(1,56))<.0001f && fabs(move->time-(last+48))<.01f);
   if(settle) {
    /* Left alone, it is over with the transition and nothing is left of it. */
    for(t=56;t<FORCE_IDLE_MS+48;t+=8) {
     FlowWorldStep(qtrue);
     CHECK(flowPs.weaponstate==WEAPON_READY && flowPs.weaponTime==0);
     if(t+8<FORCE_IDLE_MS) CHECK(move->fit==MOVE_FIT_FORCED_IDLE && move->clip==WANIM_SPRINT_LOOP);
    }
    CHECK(move->fit==MOVE_FIT_NONE && move->weight==0);
    continue;
   }
   /* A sprint part way through starts its entry over, released from the pose
    * on screen, and still stamps the full entry lock. */
   Picture(&flowPs,0,&before);
   flow.cmd.buttons=BUTTON_SPRINT;FlowWorldStep(qtrue);Picture(&flowPs,0,&after);
   CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN && flowPs.weaponTime==BG_WeaponSprintInTime(WP_SHOTGUN));
   CHECK(sprint->startFraction==0 && sprint->time==0 && move->weight==0 && cg_returnTime==0);
   CHECK(PoseDistance(&before,&after)<.001f);
  }

  /* YY with the sprint still on: MW2's double-tap cancel is in its change
   * check, after its sprint check (iw4x 0x44C4CA, 0x44C4D7), so the YY command
   * readies the gun, the entry it showed going into its forced idle, and the
   * next command lowers it again with the whole entry lock. MW2 starts that
   * entry's animation over with no transition; here it starts over too,
   * released from the pose on screen. */
  FlowWorldBegin();flow.cmd.buttons=BUTTON_SPRINT;
  for(t=0;t<BG_WeaponSprintInTime(WP_SHOTGUN)/2;t+=8)FlowWorldStep(qtrue);
  CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN);
  FlowSlot(SLOT_PRIMARY);FlowWorldStep(qtrue);
  CHECK(flowPs.weaponstate==WEAPON_DROPPING && (flowPs.pm_flags&PMF_SPRINTING) && CG_WeapAnim_HoldsDrop());
  FlowSlot(SLOT_SECONDARY);FlowWorldStep(qtrue);
  CHECK(flowPs.weaponstate==WEAPON_READY && flowPs.weaponTime==0 && (flowPs.pm_flags&PMF_SPRINTING));
  CHECK(move->fit==MOVE_FIT_FORCED_IDLE && move->clip==WANIM_SPRINT_IN);
  CHECK(fabs(move->weight-ForcedIdleShare(1,8))<.0001f);
  Picture(&flowPs,0,&before);
  FlowWorldStep(qtrue);Picture(&flowPs,0,&after);
  CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN && flowPs.weaponTime==BG_WeaponSprintInTime(WP_SHOTGUN));
  CHECK(sprint->startFraction==0 && sprint->time==0 && sprint->weight==1);
  CHECK(move->fit==MOVE_FIT_NONE && move->weight==0 && cg_returnTime==0);
  CHECK(PoseDistance(&before,&after)<.001f);

  /* A sprint on again during the exit: MW2's sprint check does nothing while
   * sprinting in SPRINT_DROP (iw4x 0x5780F4-0x578107), so the exit plays to
   * its end, the gun is ready for a command, and the next command's entry starts
   * at its authored ready pose, where the exit left it, never reversing the
   * exit part way. */
  FlowWorldBegin();flow.cmd.buttons=BUTTON_SPRINT;
  for(t=0;t<BG_WeaponSprintInTime(WP_SHOTGUN)+32;t+=8)FlowWorldStep(qtrue);
  CHECK(flowPs.weaponstate==WEAPON_SPRINTING);
  FlowEndSprint();
  CHECK(flowPs.weaponstate==WEAPON_SPRINT_OUT);
  for(t=0;t<BG_WeaponSprintOutTime(WP_SHOTGUN)/2;t+=8)FlowWorldStep(qtrue);
  flow.cmd.buttons=BUTTON_SPRINT;FlowWorldStep(qtrue);
  CHECK((flowPs.pm_flags&PMF_SPRINTING) && flowPs.weaponstate==WEAPON_SPRINT_OUT && sprint->clip==WANIM_SPRINT_OUT);
  for(t=0;t<BG_WeaponSprintOutTime(WP_SHOTGUN) && flowPs.weaponstate==WEAPON_SPRINT_OUT;t+=8) {
   last=sprint->time;FlowWorldStep(qtrue);
   if(flowPs.weaponstate==WEAPON_SPRINT_OUT) CHECK(sprint->clip==WANIM_SPRINT_OUT && sprint->time>=last);
  }
  CHECK(flowPs.weaponstate==WEAPON_READY && (flowPs.pm_flags&PMF_SPRINTING));
  FlowWorldStep(qtrue);Picture(&flowPs,0,&after);
  CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN && flowPs.weaponTime==BG_WeaponSprintInTime(WP_SHOTGUN));
  CHECK(sprint->startFraction==0 && sprint->time==0);
  CHECK(PoseDistance(&after,&authored[def->clips[WANIM_SPRINT_IN].firstFrame])<.001f);
 }
 nativePose=qfalse;
}
/* The gun is coming up. Sprint: the flag goes on and the raise runs on (MW2's
 * PM_Weapon_CheckForSprint leaves a raising gun alone, as Peace's step 1b does).
 * Y: the holster starts, and because a sprint is on nothing replaces the raise
 * on screen (MW2's PM_BeginWeaponChange starts no drop animation while
 * sprinting, iw4x 0x57611e). End the sprint. Y: the gun is ready at once, and
 * the raise, still coming up at its own pace, is what the forced idle blends
 * into idle. Every picture is compared with MW2's mix worked out by hand from
 * the shipped poses, through the real PM_Weapon, early, half way and late in
 * the raise.
 *
 * With the sprint still on at the second Y the ready gun goes into its sprint
 * entry on the next command (MW2's sprint check comes before its change
 * check), and the entry takes the picture: the blend is only seen if the
 * sprint has ended. Without the sprint at all, Y turns the raise back down
 * (TestFlow), so it is that reversed draw the forced idle blends. */
static void TestRaiseKeptThroughSprintHolster(weapAnimDef_t *def,int gun,const char *path) {
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE],*retained=&cg_weapLayers[LAYER_RETAINED];
 animLayer_t *sprint=&cg_weapLayers[LAYER_SPRINT];
 modelPose_t before,after,want;
 float raise=CG_WeapAnim_ClipLength(def,WANIM_RAISE),from,time,last;
 int native,sixth,held,t,elapsed;
 LoadAuthoredPoses(path);
 CHECK(fabs(raise-BG_WeaponRaiseTime(gun))<.5f);	/* the kept raise runs at its authored speed */
 for(native=0;native<2;native++)for(sixth=1;sixth<=5;sixth+=2)for(held=0;held<3;held++) {
  /* held 2: the sprint ends on the first Y's own command. MW2's sprint check comes
   * before its change check (0x44c4ca, 0x44c4d7), so that change finds the sprint over
   * and starts its drop animation (PM_BeginWeaponChange skips it only while sprinting,
   * 0x57611e). The raise kept here stands in for that drop, and its forced idle is
   * blended the short way: no turn comes out of it. */
  qboolean with=held==2;
  nativePose=native;
  FlowBeginWith(gun); FlowSlot(SLOT_SECONDARY);
  for(t=0;t<10000 && !(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_RAISING &&
   flowPs.weaponTime<=BG_WeaponRaiseTime(gun)*(6-sixth)/6);t+=8) FlowStep();
  CHECK(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_RAISING);
  CHECK(move->clip==WANIM_RAISE && move->fit==MOVE_FIT_FORWARD && move->weight==1);
  last=move->time;
  /* Sprint. The gun is not lowered; the picture is still the raise. */
  flow.cmd.buttons=BUTTON_SPRINT; flowPs.pm_flags|=PMF_SPRINTING; FlowStep();
  CHECK(flowPs.weaponstate==WEAPON_RAISING && flowPs.weaponTime>0);
  CHECK(cg_retainedActive && retained->clip==WANIM_RAISE && retained->weight==1 && retained->time>last);
  CHECK(sprint->weight==0);
  last=retained->time;
  /* Y. The holster's lock is pmove's; no drop is drawn and the raise comes on up. */
  if(with) { flow.cmd.buttons=0; flowPs.pm_flags&=~PMF_SPRINTING; }
  FlowSlot(SLOT_PRIMARY); FlowStep();
  CHECK(flowPs.weaponstate==WEAPON_DROPPING && flowPs.weaponTime>0);
  CHECK(CG_WeapAnim_HoldsDrop() && retained->clip==WANIM_RAISE && retained->weight==1);
  CHECK(retained->time>last && move->weight==0 && sprint->weight==0);
  last=retained->time;
  /* End the sprint (or not). Nothing changes on screen. */
  if(!held) { flow.cmd.buttons=0; flowPs.pm_flags&=~PMF_SPRINTING; }
  FlowStep();
  CHECK(flowPs.weaponstate==WEAPON_DROPPING);
  CHECK(CG_WeapAnim_HoldsDrop() && retained->clip==WANIM_RAISE && retained->weight==1 && retained->time>last);
  CHECK(retained->time<raise);
  from=retained->time;
  Picture(&flowPs,0,&before);
  /* Y. Ready at once. */
  FlowSlot(SLOT_SECONDARY); FlowStep();
  CHECK(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_READY && flowPs.weaponTime==0);
  CHECK(!CG_WeapAnim_HoldsDrop() && retained->weight==0);
  CHECK(move->fit==MOVE_FIT_FORCED_IDLE && move->clip==WANIM_RAISE);
  CHECK(move->mixTracks==def->tracks && (move->mixSide==MIX_SIDE_STORED)==!with);
  ForcedIdleBegins();
  if(held==1) {
   /* The sprint takes the ready gun on the next command, and the picture with it. */
   Picture(&flowPs,0,&before);
   FlowStep();
   CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN && flowPs.weaponTime==BG_WeaponSprintInTime(gun));
   CHECK(move->fit==MOVE_FIT_NONE && move->weight==0 && !cg_retainedActive);
   CHECK(sprint->clip==WANIM_SPRINT_IN && sprint->weight==1 && sprint->startFraction==0 && sprint->time==0);
   CHECK(cg_returnTime==0);
   Picture(&flowPs,0,&after);
   /* the same pose, whichever sign the release hands a rotation back with */
   CHECK(RigDistance(&before,&after)<.001f);
   continue;
  }
  time=from+8;
  for(elapsed=8;elapsed<FORCE_IDLE_MS;elapsed+=8) {
   float share=ForcedIdleShare(1,(float)elapsed);
   if(time>raise) time=raise;
   CHECK(flowPs.weaponstate==WEAPON_READY && flowPs.weaponTime==0);
   CHECK(cg_returnTime==RETURN_BLEND_MSEC);
   CHECK(move->fit==MOVE_FIT_FORCED_IDLE && move->clip==WANIM_RAISE);
   CHECK(fabs(move->time-time)<.01f && fabs(move->weight-share)<.0001f);
   Picture(&flowPs,0,&after);
   ForcedIdlePose(def,WANIM_RAISE,time,(float)elapsed,share,with ? 0 : 1,&want);
   if(RigDistance(&after,&want)>=.002f)
    fprintf(stderr,"raise blend: gun %d native %d sixth %d held %d at %dms off %s by %.4f\n",gun,native,sixth,held,elapsed,
     with ? "the short way" : "MW2's mix",RigDistance(&after,&want));
   CHECK(RigDistance(&after,&want)<.002f);
   /* The holster's last picture was the raise alone, 8ms earlier. */
   if(elapsed==8) {
    ForcedIdlePose(def,WANIM_RAISE,from,0,1,1,&want);
    CHECK(RigDistance(&before,&want)<.002f);
   }
   FlowStep(); time+=8;
  }
  CHECK(flowPs.weaponstate==WEAPON_READY && move->fit==MOVE_FIT_NONE && move->weight==0);
  /* A shot during it takes the picture at once (MW2 starts the fire animation
   * with no transition). */
  FlowSlot(SLOT_PRIMARY);
  for(t=0;t<10000 && flowPs.weapon==gun;t+=8) FlowStep();
  FlowSlot(SLOT_SECONDARY);
  for(t=0;t<10000 && !(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_RAISING &&
   flowPs.weaponTime<=BG_WeaponRaiseTime(gun)*(6-sixth)/6);t+=8) FlowStep();
  flow.cmd.buttons=BUTTON_SPRINT; flowPs.pm_flags|=PMF_SPRINTING; FlowStep();
  FlowSlot(SLOT_PRIMARY); FlowStep();
  flow.cmd.buttons=0; flowPs.pm_flags&=~PMF_SPRINTING; FlowStep();
  FlowSlot(SLOT_SECONDARY); FlowStep();
  CHECK(flowPs.weaponstate==WEAPON_READY && move->fit==MOVE_FIT_FORCED_IDLE && move->clip==WANIM_RAISE);
  flow.cmd.buttons=BUTTON_ATTACK; FlowStep(); flow.cmd.buttons=0;
  CHECK(flowPs.weaponstate==WEAPON_FIRING && move->fit==MOVE_FIT_NONE && move->targetWeight==0);
  CHECK(cg_weapLayers[LAYER_BASE].clip==WANIM_FIRE && cg_returnTime==RETURN_BLEND_MSEC);
 }
 nativePose=qfalse;
}
static void TestReloadPerk(weapAnimDef_t *def,int weapon) {
 playerState_t ps;int seq,perk,duration;
 for(seq=0;seq<RSEQ_COUNT;seq++)for(perk=0;perk<2;perk++) {
  Ready(&ps,weapon);ps.perks=perk ? 1<<(PERK_MUSCLE_MEMORY-1) : 0;
  duration=BG_ReloadSegmentTime(&ps,seq);if(!duration)continue;
  ps.weaponstate=WEAPON_RELOADING;ps.weaponAnimSeq=seq;ps.weaponAnimTime=duration/2;
  Update(def,&ps,16);
  CHECK(cg_weapLayers[LAYER_BASE].clip==WANIM_RELOAD_START+seq);
  CHECK(fabs(cg_weapLayers[LAYER_BASE].time-
    (float)(duration/2)/duration*CG_WeapAnim_ClipLength(def,WANIM_RELOAD_START+seq))<.01f);
  CHECK(!cg_retainedActive);
 }
}
static void TestPictureContinuity(weapAnimDef_t *def,int weapon,const char *path) {
 playerState_t ps;modelPose_t before,after,middle,destination;
 int native,held,fraction,t;
 LoadAuthoredPoses(path);
 for(native=0;native<2;native++) {
  nativePose=native;
  /* The authored pump endpoint is not idle. A real sampled pose, not just
   * a layer flag, must survive the exact simulation-ready boundary. */
  Ready(&ps,weapon);ps.weaponstate=WEAPON_BOLTING;ps.weaponAnimSeq=ASEQ_FIRE;
  ps.weaponAnimTime=BG_WeaponFireLength(weapon)-1;
  Picture(&ps,0,&before);
  ps.weaponstate=WEAPON_READY;ps.weaponAnimTime=-1;
  Picture(&ps,0,&after);CHECK(PoseDistance(&before,&after)<.001f);
  Picture(&ps,50,&middle);Picture(&ps,50,&destination);
  CHECK(cg_returnTime==RETURN_BLEND_MSEC);
  CHECK(PoseDistance(&middle,&destination)<=PoseDistance(&before,&destination)+.01f);

  /* A new shot cancels the pump's cosmetic release immediately. */
  Ready(&ps,weapon);ps.weaponstate=WEAPON_BOLTING;ps.weaponAnimSeq=ASEQ_FIRE;
  ps.weaponAnimTime=BG_WeaponFireLength(weapon)-1;Picture(&ps,16,&before);
  ps.weaponstate=WEAPON_READY;ps.weaponAnimTime=-1;Picture(&ps,16,&after);
  CHECK(cg_returnTime==0);
  ps.weaponstate=WEAPON_FIRING;ps.weaponAnimSeq=ASEQ_FIRE;ps.weaponAnimTime=0;
  Picture(&ps,16,&after);
  CHECK(cg_returnTime==RETURN_BLEND_MSEC);
  CHECK(PoseDistance(&after,&authored[def->clips[WANIM_FIRE].firstFrame])<.001f);

  Ready(&ps,weapon);Picture(&ps,16,&before);
  ps.weaponstate=WEAPON_FIRING;ps.weaponAnimSeq=ASEQ_FIRE;ps.weaponAnimTime=0;
  Picture(&ps,16,&after);
  CHECK(cg_returnTime==RETURN_BLEND_MSEC);
  CHECK(PoseDistance(&after,&authored[def->clips[WANIM_FIRE].firstFrame])<.001f);

  /* Reload-ending YY releases the observed pose too; it never acquires the
   * retained action layer that owns sprint/holster presentation. The
   * reload's last segment: its end, or a magazine's one segment. */
  Ready(&ps,weapon);ps.weaponstate=WEAPON_RELOADING;
  ps.weaponAnimSeq=BG_WeaponReloadSegLength(weapon,RSEQ_END)>0 ? RSEQ_END : RSEQ_LOOP;
  ps.weaponAnimTime=BG_WeaponReloadSegLength(weapon,ps.weaponAnimSeq)/2;
  Picture(&ps,16,&before);
  ps.weaponstate=WEAPON_DROPPING;ps.weaponTime=BG_WeaponDropTime(weapon);
  Picture(&ps,0,&after);CHECK(PoseDistance(&before,&after)<.001f);
  CHECK(!cg_retainedActive);
  ps.weaponTime-=16;Picture(&ps,16,&before);
  ps.weaponstate=WEAPON_READY;ps.weaponTime=0;
  Picture(&ps,0,&after);CHECK(PoseDistance(&before,&after)<.001f);

  for(held=0;held<2;held++)for(fraction=1;fraction<4;fraction++) {
   Ready(&ps,weapon);ps.weaponstate=WEAPON_RAISING;
   ps.weaponTime=BG_WeaponRaiseTime(weapon)*fraction/4;
   Picture(&ps,16,&before);
   ps.weaponstate=WEAPON_DROPPING;ps.weaponTime=BG_WeaponDropTime(weapon);
   Picture(&ps,0,&after);CHECK(PoseDistance(&before,&after)<.001f);
   CHECK(cg_weapLayers[LAYER_MOVE].startFraction>0);
   for(t=0;t<4;t++) { ps.weaponTime-=8;Picture(&ps,8,&before); }
   /* Reverse again while the first visual blend is still in flight. A shot
    * holds the pose on screen for that frame; a cancel is MW2's mix from its
    * first one, where all idle has is the floor. */
   ps.weaponstate=held ? WEAPON_FIRING : WEAPON_READY;
   ps.weaponAnimSeq=ASEQ_FIRE;ps.weaponAnimTime=0;ps.weaponTime=held ? BG_WeaponFireLength(weapon) : 0;
   Picture(&ps,0,&after);
   if(held) CHECK(PoseDistance(&before,&after)<.001f);
   else {
    modelPose_t want;
    CHECK(cg_weapLayers[LAYER_MOVE].fit==MOVE_FIT_FORCED_IDLE && cg_weapLayers[LAYER_MOVE].clip==WANIM_RAISE);
    CHECK(fabs(cg_weapLayers[LAYER_MOVE].weight-ForcedIdleShare(1,0))<.0001f);
    ForcedIdleBegins();
    ForcedIdlePose(def,WANIM_RAISE,cg_weapLayers[LAYER_MOVE].time,0,ForcedIdleShare(1,0),-1,&want);
    CHECK(RigDistance(&after,&want)<.001f);
   }
   for(t=0;t<100;t+=10) {
    if(held)ps.weaponAnimTime+=10;
    Picture(&ps,10,&after);
   }
   CHECK(cg_returnTime==RETURN_BLEND_MSEC);
   CHECK(ps.weaponstate==(held ? WEAPON_FIRING : WEAPON_READY));
  }
  /* A second stereo submission is the same picture, not another tick. */
  Ready(&ps,weapon);ps.weaponstate=WEAPON_BOLTING;ps.weaponAnimSeq=ASEQ_FIRE;
  ps.weaponAnimTime=BG_WeaponFireLength(weapon)-1;Picture(&ps,16,&before);
  ps.weaponstate=WEAPON_READY;Picture(&ps,16,&before);Picture(&ps,16,&before);
  {
   refEntity_t second;float time=cg_returnTime;
   memset(&second,0,sizeof(second));second.hModel=1;
   CHECK(CG_WeapAnim_Apply(&ps,&second,16));CHECK(cg_returnTime==time);
   if(second.pose)after=*second.pose;
   else trap_R_BlendModelPoses(&after,&authored[second.frame],1-second.backlerp,
    &authored[second.oldframe],second.backlerp);
   CHECK(PoseDistance(&before,&after)<.001f);
  }
  /* The gameplay shot/bolt distinction shares one continuous fire clip. */
  Ready(&ps,weapon);ps.weaponstate=WEAPON_FIRING;ps.weaponAnimSeq=ASEQ_FIRE;
  ps.weaponAnimTime=BG_WeaponFireLength(weapon)/3;Picture(&ps,0,&before);
  ps.weaponstate=WEAPON_BOLTING;Picture(&ps,0,&after);
  CHECK(PoseDistance(&before,&after)<.001f && cg_returnTime==RETURN_BLEND_MSEC);
  ps.weaponstate=WEAPON_READY;Picture(&ps,0,&after);CHECK(cg_returnTime==0);
  ps.clientNum++;Picture(&ps,0,&after);CHECK(cg_returnTime==RETURN_BLEND_MSEC);
 }
 nativePose=qfalse;
}
/* The MD3 hand path must announce a real weapon change too: a gun coming back
 * from melee/equipment cannot inherit its hidden sprint, fire or retained pose. */
static void TestActionHandoff(int gun) {
 const int actions[]={WP_KNIFE,WP_THROWING_KNIFE,WP_SEMTEX};
 const int states[]={WEAPON_FIRING,WEAPON_SPRINTING};
 playerState_t ps,before; refEntity_t entity; int i,j;
 CG_WeapAnim_RegisterClips(WP_KNIFE,2,"assets/baseq3/models/weapons2/throwingknife/melee.cfg");
 CG_WeapAnim_RegisterClips(WP_THROWING_KNIFE,2,"assets/baseq3/models/weapons2/throwingknife/throw.cfg");
 for(i=0;i<ARRAY_LEN(actions);i++)for(j=0;j<ARRAY_LEN(states);j++) {
  Ready(&ps,gun); ps.weaponstate=states[j];ps.weaponAnimSeq=ASEQ_FIRE;ps.weaponAnimTime=100;
  memset(&entity,0,sizeof(entity));entity.hModel=1;CG_WeapAnim_Apply(&ps,&entity,16);
  ps.weapon=actions[i];ps.weaponstate=WEAPON_RAISING;ps.weaponTime=BG_WeaponRaiseTime(ps.weapon);
  before=ps;CG_WeapAnim_ActionFrame(&ps,&entity);
  CHECK(!memcmp(&before,&ps,sizeof(ps)) && cg_weapAnimWeapon==ps.weapon);
  ps.weapon=gun;ps.weaponstate=WEAPON_RAISING;ps.weaponAction=WA_MELEE|WA_FIRED;
  ps.weaponTime=BG_WeaponDrawTime(&ps);cg.time+=1000;CG_WeapAnim_Apply(&ps,&entity,16);
  CHECK(!cg_retainedActive && cg_weapLayers[LAYER_SPRINT].weight==0);
  CHECK(entity.oldframe==bg_weapAnimDefs[gun].clips[WANIM_RAISE].firstFrame);
  CHECK(entity.backlerp==1 && cg_weapLayers[LAYER_MOVE].weight==1);
 }
}

/* The throwing knife is ready on its press (throwingknife_mp holdFireTime 0),
 * but its authored pull-out still plays, as picture only, from when the
 * picture first showed it, then holds; a throw takes the picture at once, and
 * the player state is never touched. */
static void TestKnifePullPicture(void) {
 playerState_t ps,before; refEntity_t entity; const weapAnimDef_t *def; int start,len,first,last;
 CG_WeapAnim_RegisterClips(WP_THROWING_KNIFE,2,"assets/baseq3/models/weapons2/throwingknife/throw.cfg");
 def=&bg_weapAnimDefs[WP_THROWING_KNIFE];
 first=def->clips[WANIM_RAISE].firstFrame; last=first+def->clips[WANIM_RAISE].numFrames-1;
 len=(int)CG_WeapAnim_LastFrameTime(def,WANIM_RAISE);
 CHECK(len>0 && BG_THROWING_KNIFE_PULL_MS==0);
 Ready(&ps,WP_SHOTGUN); cg.time=50000; memset(&entity,0,sizeof(entity)); entity.hModel=1;
 ps.weapon=WP_THROWING_KNIFE; ps.weaponstate=WEAPON_READY; ps.weaponTime=0;
 start=cg.time; before=ps; CG_WeapAnim_ActionFrame(&ps,&entity);
 CHECK(!memcmp(&before,&ps,sizeof(ps)) && entity.oldframe==first);
 cg.time=start+len/2; CG_WeapAnim_ActionFrame(&ps,&entity);
 CHECK(entity.oldframe>first && entity.oldframe<last);
 cg.time=start+len+1; CG_WeapAnim_ActionFrame(&ps,&entity);
 CHECK(entity.oldframe<first || entity.oldframe>last);	/* held */
 /* a throw on the next command cuts the pull-out */
 ps.weapon=WP_SHOTGUN; CG_WeapAnim_ActionFrame(&ps,&entity);
 ps.weapon=WP_THROWING_KNIFE; ps.weaponstate=WEAPON_READY; cg.time+=16; CG_WeapAnim_ActionFrame(&ps,&entity);
 CHECK(entity.oldframe==first);
 ps.weaponstate=WEAPON_FIRING; ps.weaponTime=BG_QUICK_ACTION_HOLD; cg.time+=16; before=ps;
 { qboolean drawn=CG_WeapAnim_ActionFrame(&ps,&entity);
   CHECK(!memcmp(&before,&ps,sizeof(ps)));
   /* the throw's own clip, or (none authored) the caller's picture: never the pull-out */
   CHECK(def->clips[WANIM_FIRE].numFrames>0 ? drawn && entity.oldframe==def->clips[WANIM_FIRE].firstFrame : !drawn); }
}

/* MW2's mode switch: its raise is a clip of its own, fitted to the alt raise's
 * lock like any draw, and the clip tables are the gameplay timers. A gun with
 * no such clip falls back to its ordinary raise. */
static void TestModeSwitchPicture(void) {
 static const struct { int weapon; const char *cfg; } modes[]={
  {WP_M16,"assets/baseq3/models/weapons2/m16/view.cfg"},
  {WP_MASTERKEY,"assets/baseq3/models/weapons2/m16/masterkey.cfg"}};
 playerState_t ps; refEntity_t sample; weapAnimDef_t *def; int i;
 for(i=0;i<ARRAY_LEN(modes);i++) {
  int gun=modes[i].weapon, lock=BG_WeaponAltRaiseTime(gun);
  const weapAnimClip_t *clip;
  CG_WeapAnim_RegisterClips(gun,3,modes[i].cfg);
  def=&bg_weapAnimDefs[gun]; clip=&def->clips[WANIM_ALT_RAISE];
  CHECK(lock>0 && fabs(CG_WeapAnim_ClipLength(def,WANIM_ALT_RAISE)-lock)<.5f);
  CHECK(fabs(CG_WeapAnim_ClipLength(def,WANIM_RAISE)-BG_WeaponRaiseTime(gun))<.5f);
  CHECK(fabs(CG_WeapAnim_ClipLength(def,WANIM_DROP)-BG_WeaponDropTime(gun))<.5f);
  if(BG_WeaponFireLength(gun)>0)
   CHECK(fabs(CG_WeapAnim_ClipLength(def,WANIM_FIRE)-BG_WeaponFireLength(gun))<.5f);
  Ready(&ps,gun);
  ps.weaponstate=WEAPON_RAISING; ps.weaponDraw=WDRAW_ALT; ps.weaponTime=lock;
  CHECK(BG_WeaponDrawTime(&ps)==lock);
  Update(def,&ps,1);
  CHECK(cg_weapLayers[LAYER_MOVE].clip==WANIM_ALT_RAISE && cg_weapLayers[LAYER_MOVE].time==0);
  CHECK(CG_WeapAnim_SampleFrame(def,&cg_weapLayers[LAYER_MOVE],&sample));
  CHECK(sample.oldframe==clip->firstFrame);
  ps.weaponTime=lock/2; Update(def,&ps,lock/2);
  CHECK(fabs(cg_weapLayers[LAYER_MOVE].time-
   CG_WeapAnim_ClipLength(def,WANIM_ALT_RAISE)*(1.0f-(float)(lock/2)/lock))<1);
  ps.weaponTime=0; Update(def,&ps,lock/2);
  CHECK(CG_WeapAnim_SampleFrame(def,&cg_weapLayers[LAYER_MOVE],&sample));
  CHECK(sample.frame==clip->firstFrame+clip->numFrames-1);
  /* its lock run out, it ends on its last frame and hands to idle like any draw */
  Ready(&ps,gun); ps.weaponstate=WEAPON_RAISING; ps.weaponDraw=WDRAW_ALT; ps.weaponTime=lock/2;
  Update(def,&ps,1);
  ps.weaponstate=WEAPON_READY; ps.weaponTime=0; Update(def,&ps,1);
  CHECK(cg_weapLayers[LAYER_MOVE].clip==WANIM_ALT_RAISE && cg_weapLayers[LAYER_MOVE].fit==MOVE_FIT_NONE);
  CHECK(cg_weapLayers[LAYER_MOVE].time==CG_WeapAnim_ClipLength(def,WANIM_ALT_RAISE) &&
   cg_weapLayers[LAYER_MOVE].targetWeight==0);
  /* an ordinary raise of the same gun is its own clip */
  Ready(&ps,gun); ps.weaponstate=WEAPON_RAISING; ps.weaponDraw=WDRAW_NORMAL;
  ps.weaponTime=BG_WeaponDrawTime(&ps);
  CHECK(ps.weaponTime==BG_WeaponRaiseTime(gun));
  Update(def,&ps,1); CHECK(cg_weapLayers[LAYER_MOVE].clip==WANIM_RAISE);
  CG_WeapAnim_RegisterClips(gun,0,NULL);
 }
 def=&bg_weapAnimDefs[WP_SHOTGUN];
 Ready(&ps,WP_SHOTGUN); ps.weaponstate=WEAPON_RAISING; ps.weaponDraw=WDRAW_ALT;
 Update(def,&ps,1); CHECK(cg_weapLayers[LAYER_MOVE].clip==WANIM_RAISE);
}

/* MW2's ladder with the trigger held, as the picture shows it, through the real
 * PM_Weapon at 8ms (the ladder's mark is PM_CheckLadder's, set and cleared here
 * as a grab and a jump leave it; ladder_test.c drives the real ladder and pins
 * the commands). The holster takes the gun down its drop clip and a further
 * lowering over its own time. Hung under the lock (weaponTime 1 on every
 * command) the picture stays at the drop's end, neither stopped part-way nor
 * back up, and the gun is out of view there (BG_LadderHolsterDown: MW2's drop
 * animation is started once and holds its last frame, 0x576149, 0x59B5E0).
 * Left with the trigger still down the gun is in hand at once, already firing
 * or being pumped: nothing was on screen to flow from, and MW2 starts that
 * animation with no blend. Left with the trigger let go it is READY at once
 * and the drop goes into its forced idle, the lowering with its weight: YY
 * flows, it never snaps. Out of a holster still on screen a shot
 * takes the picture from the pose shown, and a drop that runs on toward
 * another gun keeps its lowering to its end.
 * The ladder grabbed again while a cancelled holster is still in its forced
 * idle (the two AGAIN ways): the new holster starts its drop over from the
 * pose on screen and takes the lowering down from where it is, over its own
 * time, never from the top; run out with the
 * trigger up it is WEAPON_LADDER, and the raise after it carries none of the
 * ladder's lowering, also when the ladder is left on the very next command. */
enum { LADDER_PIC_SHOT, LADDER_PIC_ACTION, LADDER_PIC_LET_GO, LADDER_PIC_SHOT_INSIDE, LADDER_PIC_UP_INSIDE,
 LADDER_PIC_OTHER_GUN, LADDER_PIC_LET_GO_AGAIN, LADDER_PIC_UP_AGAIN, LADDER_PIC_WAYS };
static void TestLadderHeldPicture(weapAnimDef_t *def,int gun) {
 animLayer_t *base=&cg_weapLayers[LAYER_BASE],*move=&cg_weapLayers[LAYER_MOVE];
 float drop=CG_WeapAnim_ClipLength(def,WANIM_DROP),fire=CG_WeapAnim_ClipLength(def,WANIM_FIRE);
 float last,lower,held;
 int open=PickupNoteTime(gun,ASEQ_FIRE,WNOTE_BOLT_OPEN),way,t,n;
 CHECK(drop>0 && fire>0 && open>0 && BG_WeaponFireType(gun)==BG_FIRE_SINGLESHOT);
 for(way=0;way<LADDER_PIC_WAYS;way++) {
  qboolean again=way==LADDER_PIC_LET_GO_AGAIN || way==LADDER_PIC_UP_AGAIN;
  qboolean hung=way==LADDER_PIC_SHOT || way==LADDER_PIC_ACTION || way==LADDER_PIC_LET_GO ||
   way==LADDER_PIC_LET_GO_AGAIN;
  FlowBeginWith(gun); FlowSlot(SLOT_SECONDARY);
  for(t=0;t<10000 && !(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_READY && move->weight==0);t+=8) FlowStep();
  CHECK(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_READY && CG_WeapAnim_LadderLower()==0);
  if(way!=LADDER_PIC_UP_INSIDE && way!=LADDER_PIC_OTHER_GUN && way!=LADDER_PIC_UP_AGAIN) {
   flow.cmd.buttons=BUTTON_ATTACK; FlowStep();
   CHECK(flowPs.weaponstate==WEAPON_FIRING && flowPs.weaponShotCount==1 && base->clip==WANIM_FIRE);
   if(way==LADDER_PIC_ACTION) {
    /* grabbed in the shot: the gun stays up and firing until the shot's last
     * command, where the holster takes the lock's READY and the action is owed */
    flowPs.stats[STAT_LADDER]|=LADDER_ATTACHED;
    for(t=0;t<10000 && flowPs.weaponstate==WEAPON_FIRING;t+=8) {
     CHECK(base->clip==WANIM_FIRE && move->weight==0 && CG_WeapAnim_LadderLower()==0 && !BG_LadderHolsterDown(&flowPs));
     FlowStep();
    }
    CHECK(flowPs.stats[STAT_UNCHAMBERED]&(1<<gun));
   } else {
    for(t=0;t<10000 && !(flowPs.weaponstate==WEAPON_READY && flowPs.weaponTime==1 &&
     !(flowPs.stats[STAT_UNCHAMBERED]&(1<<gun)));t+=8) FlowStep();
    for(t=0;t<200;t+=8) FlowStep();	/* the action's release has left the picture */
    CHECK(flowPs.weaponstate==WEAPON_READY && flowPs.weaponTime==1 && CG_WeapAnim_ReturnWeight()==0);
   }
  }
  if(way!=LADDER_PIC_ACTION) { flowPs.stats[STAT_LADDER]|=LADDER_ATTACHED; FlowStep(); }
  CHECK(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_DROPPING && (flowPs.stats[STAT_LADDER]&LADDER_HOLSTER));
  CHECK(flowPs.weaponTime==BG_LADDER_DROP_TIME && BG_HolsterTime(&flowPs)==BG_LADDER_DROP_TIME);
  CHECK(move->clip==WANIM_DROP && move->fit==MOVE_FIT_FORWARD && move->targetWeight==1);
  CHECK(CG_WeapAnim_LadderLower()==0 && !BG_LadderHolsterDown(&flowPs) && !CG_WeapAnim_HoldsDrop());
  /* down over the holster's own time: the clip and the lowering together */
  last=move->time; lower=0;
  while(flowPs.weaponTime>(hung ? 1 : BG_LADDER_DROP_TIME/2)) {
   FlowStep();
   CHECK(flowPs.weaponstate==WEAPON_DROPPING && (flowPs.stats[STAT_LADDER]&LADDER_HOLSTER) && move->clip==WANIM_DROP);
   CHECK(move->time>=last-.01f && CG_WeapAnim_LadderLower()>=lower);
   CHECK(fabs(CG_WeapAnim_LadderLower()-(1.0f-(float)flowPs.weaponTime/BG_LADDER_DROP_TIME))<.001f);
   CHECK(fabs(move->time-drop*(1.0f-(float)flowPs.weaponTime/BG_LADDER_DROP_TIME))<.01f);
   last=move->time; lower=CG_WeapAnim_LadderLower();
  }
  CHECK(move->weight==1 && lower>.4f);
  if(hung) {
   /* the lock's 1, every command, for as long as the trigger is held: stowed */
   CHECK((flow.cmd.buttons&BUTTON_ATTACK) && flowPs.weaponShotCount==1);
   CHECK(lower>=.99f && last>=drop*.98f);
   for(t=0;t<3000;t+=8) {
    FlowStep();
    CHECK(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_DROPPING && flowPs.weaponTime==1);
    CHECK(BG_LadderHolsterDown(&flowPs) && cg_ladderStowed);
    CHECK(move->clip==WANIM_DROP && move->fit==MOVE_FIT_FORWARD && move->weight==1 && move->targetWeight==1);
    CHECK(fabs(move->time-last)<.01f && CG_WeapAnim_LadderLower()==lower);
   }
  }
  flowPs.stats[STAT_LADDER]&=~LADDER_ATTACHED;	/* the jump: PM_LadderMove's, ahead of PM_Weapon */
  switch(way) {
  case LADDER_PIC_SHOT:
   FlowStep();
   CHECK(flowPs.weaponstate==WEAPON_FIRING && flowPs.weaponShotCount==2 && flowPs.weaponAnimTime==0);
   CHECK(base->clip==WANIM_FIRE && base->weight==1 && base->time==0 && CG_WeapAnim_ReturnWeight()==0);
   CHECK(move->weight==0 && cg_weapLayers[LAYER_RETAINED].weight==0 && CG_WeapAnim_LadderLower()==0);
   FlowStep();
   CHECK(move->weight==0 && CG_WeapAnim_LadderLower()==0 && base->clip==WANIM_FIRE);
   break;
  case LADDER_PIC_ACTION:
   FlowStep();
   CHECK(flowPs.weaponstate==WEAPON_BOLTING && flowPs.weaponAnimTime==open && flowPs.weaponShotCount==1);
   CHECK(base->clip==WANIM_FIRE && base->weight==1 && CG_WeapAnim_ReturnWeight()==0);
   CHECK(fabs(base->time-(float)open/BG_WeaponFireLength(gun)*fire)<.01f);
   CHECK(move->weight==0 && cg_weapLayers[LAYER_RETAINED].weight==0 && CG_WeapAnim_LadderLower()==0);
   break;
  case LADDER_PIC_LET_GO:
  case LADDER_PIC_UP_INSIDE:
  case LADDER_PIC_LET_GO_AGAIN:
  case LADDER_PIC_UP_AGAIN:
   flow.cmd.buttons=0; FlowStep();
   CHECK(flowPs.weaponstate==WEAPON_READY && flowPs.weaponTime==0 && flowPs.weaponShotCount==0);
   CHECK(!(flowPs.stats[STAT_LADDER]&LADDER_HOLSTER) && !BG_LadderHolsterDown(&flowPs));
   /* the drop goes into its forced idle: it plays on (the gun is down already
    * where the holster hung), and the lowering goes with its weight */
   CHECK(move->clip==WANIM_DROP && move->fit==MOVE_FIT_FORCED_IDLE && move->time>=last-.01f);
   for(held=8,n=0;move->fit==MOVE_FIT_FORCED_IDLE && held<=FORCE_IDLE_MS+16 && !(again && n==3);held+=8,n++) {
    CHECK(fabs(move->weight-ForcedIdleShare(1,held))<.0001f);
    CHECK(fabs(CG_WeapAnim_LadderLower()-lower*move->weight)<.001f);
    last=CG_WeapAnim_LadderLower(); FlowStep();
    CHECK(flowPs.weaponstate==WEAPON_READY && move->clip==WANIM_DROP);
    CHECK(CG_WeapAnim_LadderLower()<=last);
   }
   if(again) {
    /* the ladder grabbed again inside the forced idle: the new holster starts
     * its drop over, released from the pose on screen, and the lowering goes
     * down from what is on screen, no frame moving more than the holster's
     * own step */
    float shown=CG_WeapAnim_LadderLower(),at,down=(1.0f-shown)*8/BG_LADDER_DROP_TIME+.001f;
    CHECK(n==3 && shown>0 && shown<lower && move->fit==MOVE_FIT_FORCED_IDLE);
    flowPs.stats[STAT_LADDER]|=LADDER_ATTACHED; FlowStep();
    CHECK(flowPs.weaponstate==WEAPON_DROPPING && (flowPs.stats[STAT_LADDER]&LADDER_HOLSTER));
    CHECK(flowPs.weaponTime==BG_LADDER_DROP_TIME && !BG_LadderHolsterDown(&flowPs));
    CHECK(move->clip==WANIM_DROP && move->fit==MOVE_FIT_FORWARD && move->time==0);
    CHECK(move->weight>0 && move->weight<1 && cg_returnTime==0);
    CHECK(CG_WeapAnim_LadderLower()==shown);
    at=move->time;
    for(n=0,last=shown;;n++) {
     FlowStep();
     if(flowPs.weaponstate!=WEAPON_DROPPING) break;
     CHECK((flowPs.stats[STAT_LADDER]&LADDER_HOLSTER) && !BG_LadderHolsterDown(&flowPs) && !cg_ladderStowed);
     CHECK(CG_WeapAnim_LadderLower()>=last && CG_WeapAnim_LadderLower()-last<=down && move->time>=at-.01f);
     CHECK(fabs(CG_WeapAnim_LadderLower()-(shown+(1.0f-shown)*(1.0f-(float)flowPs.weaponTime/BG_LADDER_DROP_TIME)))<.001f);
     last=CG_WeapAnim_LadderLower(); at=move->time;
    }
    CHECK(n>=8 && last>.9f && at>drop*.9f);
    /* run out with the trigger up: empty hands. The raise is its own clip and
     * takes nothing of the ladder's lowering with it, though the ladder is left
     * on the next command */
    CHECK(flowPs.weaponstate==WEAPON_LADDER && flowPs.weaponShotCount==0 && CG_WeapAnim_LadderLower()==0);
    flowPs.stats[STAT_LADDER]&=~LADDER_ATTACHED; FlowStep();
    CHECK(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_RAISING && flowPs.weaponTime==BG_WeaponDrawTime(&flowPs));
    CHECK(move->clip==CG_WeapAnim_DrawClip(def,&flowPs) && CG_WeapAnim_LadderLower()==0);
    for(t=0;t<64;t+=8) {
     FlowStep();
     CHECK(flowPs.weaponstate==WEAPON_RAISING && move->fit==MOVE_FIT_FORWARD && CG_WeapAnim_LadderLower()==0);
    }
    break;
   }
   CHECK(move->fit==MOVE_FIT_NONE && move->weight==0 && CG_WeapAnim_LadderLower()==0 && n>=4);
   break;
  case LADDER_PIC_SHOT_INSIDE:
   FlowStep();
   CHECK(flowPs.weaponstate==WEAPON_FIRING && flowPs.weaponShotCount==2 && base->clip==WANIM_FIRE);
   /* the holster was on screen: the shot takes the picture from that pose */
   CHECK(move->targetWeight==0 && move->weight>.5f && move->weight<1);
   CHECK(CG_WeapAnim_LadderLower()>0 && CG_WeapAnim_LadderLower()<lower);
   for(t=0;t<48;t+=8) {
    last=CG_WeapAnim_LadderLower(); held=move->weight; FlowStep();
    CHECK(CG_WeapAnim_LadderLower()<=last && move->weight<=held);
   }
   CHECK(move->weight==0 && CG_WeapAnim_LadderLower()==0);
   break;
  default:
   /* Y on the leaving command: the drop is no longer the ladder's and runs out
    * the time it had toward the other gun, its picture and its lowering kept */
   FlowSlot(SLOT_PRIMARY); FlowStep();
   CHECK(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_DROPPING && !(flowPs.stats[STAT_LADDER]&LADDER_HOLSTER));
   CHECK(flowPs.weaponTime>0 && BG_HolsterTime(&flowPs)==BG_WeaponDropTime(gun));
   for(n=0;flowPs.weapon==gun && n<100;n++) {
    CHECK(flowPs.weaponstate==WEAPON_DROPPING && move->clip==WANIM_DROP && move->weight==1);
    CHECK(move->time>=last-.01f && CG_WeapAnim_LadderLower()==lower);
    last=move->time; FlowStep();
   }
   CHECK(n>=2 && flowPs.weapon==WP_MACHINEGUN && flowPs.weaponstate==WEAPON_RAISING && CG_WeapAnim_LadderLower()==0);
   break;
  }
  flow.cmd.buttons=0;
 }
 /* A camera cut (CG_WeapAnim_Reset) drops the ladder's picture with the rest:
  * out of a hung holster, the lowering and the stowed flag are gone at once. */
 FlowBeginWith(gun); FlowSlot(SLOT_SECONDARY);
 for(t=0;t<10000 && !(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_READY && move->weight==0);t+=8) FlowStep();
 flow.cmd.buttons=BUTTON_ATTACK;
 for(t=0;t<10000 && !(flowPs.weaponstate==WEAPON_READY && flowPs.weaponTime==1 &&
  !(flowPs.stats[STAT_UNCHAMBERED]&(1<<gun)));t+=8) FlowStep();
 flowPs.stats[STAT_LADDER]|=LADDER_ATTACHED;
 for(t=0;t<400;t+=8) FlowStep();
 CHECK(flowPs.weaponstate==WEAPON_DROPPING && flowPs.weaponTime==1 && BG_LadderHolsterDown(&flowPs));
 CHECK(CG_WeapAnim_LadderLower()>=.99f && cg_ladderLowerFrom>=.99f && cg_ladderStowed && cg_ladderHolster);
 CHECK(CG_WeapAnim_LadderStowed(&flowPs));
 CG_WeapAnim_Reset();
 CHECK(CG_WeapAnim_LadderLower()==0 && cg_ladderLowerFrom==0 && cg_ladderLowerStart==0);
 CHECK(!cg_ladderStowed && !cg_ladderHolster);
 flow.cmd.buttons=0;
}

/* The SF (the G19's select-fire switch) is worked as a bolt is (owner's rule,
 * the SF NAC), and the picture draws it as it draws a pump or a bolt: its clip
 * is the action's clip. Side by side, the SPAS's pump and the G19's SF,
 * through the real PM_Weapon at 8, 16 and 33ms, one rendered frame a command,
 * from the shipped poses. A swap inside the action releases the action's clip
 * from the pose on screen into the drop; a sprint begun inside it carries the
 * action's clip, which plays on at the action's own pace under no sprint
 * posture and fades over the entry after its end; a sprint and then a swap
 * (the sprint swap) leave the action's clip the picture through the whole
 * holster, the drop hidden; YY inside it eases home. Wherever the state
 * changes, the frame drawn with no time passed is the frame on screen:
 * nothing snaps. Begun while a sprint YY's cancelled drop still eases home,
 * the action takes the picture over at the move layer's crossfade, as the
 * SPAS's shot does. And once the gun is at rest, the idle is drawn: after an
 * action played out, after YY lost it, and on the next gun after a swap,
 * though the state still names the action's last segment (weaponAnimSeq). */
enum { SF_PIC_SWAP, SF_PIC_SPRINT, SF_PIC_SPRINT_SWAP, SF_PIC_YY, SF_PIC_FINISH, SF_PIC_WAYS };
static const struct { int gun, next; const char *model; } sfGuns[]={
 {WP_SHOTGUN,WP_G19,"assets/baseq3/models/weapons2/spas12/view.iqm"},
 {WP_G19,WP_SHOTGUN,"assets/baseq3/models/weapons2/g19/view.iqm"}};
static modelPose_t sfShown;
static int sfState, sfWeapon, sfFrames, sfMsec;
static int SFFrames(int ms) { return (ms+sfMsec-1)/sfMsec; }
static const char *SFModel(int gun) {
 int g;
 for(g=0;g<ARRAY_LEN(sfGuns);g++) if(sfGuns[g].gun==gun) return sfGuns[g].model;
 CHECK(0); return NULL;
}
/* The gun in slot 0 at rest, the other one of the two in slot 1. */
static void SFPictureBegin(int gun,int next) {
 bg_class_t cl=*BG_Class(0);
 int t;
 memset(&flowPs,0,sizeof(flowPs)); memset(&flow,0,sizeof(flow));
 cl.slot[0]=gun; cl.slot[1]=next;
 cl.attachments[0]=gun==WP_G19 ? BG_ATTACHMENT_SWITCH : 0;
 cl.attachments[1]=next==WP_G19 ? BG_ATTACHMENT_SWITCH : 0;
 CHECK(BG_ValidateClass(&cl));
 BG_ApplyClass(&flowPs,&cl);
 flowPs.slotFlags[0]&=~BG_GUN_FIRST_DRAW; flowPs.slotFlags[1]&=~BG_GUN_FIRST_DRAW;
 flowPs.stats[STAT_HEALTH]=100; flowPs.pm_type=PM_NORMAL;
 BG_SelectSlot(&flowPs,0);
 flowPs.weapon=gun; flowPs.weaponstate=WEAPON_READY; flowPs.weaponAnimTime=-1;
 flow.ps=&flowPs; flow.trace=FlowTrace; flow.cmd.weapon=BG_SLOT_COMMAND+SLOT_PRIMARY;
 LoadAuthoredPoses(SFModel(gun));
 CG_WeapAnim_Reset();
 for(t=0;t<80;t++) Picture(&flowPs,8,&sfShown);
 sfState=flowPs.weaponstate; sfWeapon=flowPs.weapon; sfFrames=0;
 CHECK(BG_HasSelector(&flowPs,gun)==(gun==WP_G19) && cg_weapLayers[LAYER_MOVE].weight==0);
}
/* One command, then the frame. Where the action begins out of READY, or the
 * action or its drop ends on the gun in hand (into the drop, READY or back
 * from a drop), the frame is drawn first with no time passed, and must be the
 * frame already on screen. (A shot takes the picture over at once, by design:
 * it is not checked.) A cancelled drop is MW2's forced idle from that frame,
 * where idle already has MW2's floor: that much of the way from the drop to
 * idle is allowed (slerp's at most pi/2 on a rotation component). The next
 * gun is drawn from its own model. */
static void SFPictureStep(int buttons) {
 modelPose_t now;
 flow.cmd.buttons=buttons; flow.cmd.serverTime+=sfMsec; PickupWeaponStep(&flow,sfMsec); sfFrames++;
 if(flowPs.weapon!=sfWeapon) {
  LoadAuthoredPoses(SFModel(flowPs.weapon));
  sfWeapon=flowPs.weapon;
 } else if(flowPs.weaponstate!=sfState && (((sfState==WEAPON_BOLTING || sfState==WEAPON_DROPPING) &&
  (flowPs.weaponstate==WEAPON_DROPPING || flowPs.weaponstate==WEAPON_READY)) ||
  (sfState==WEAPON_READY && flowPs.weaponstate==WEAPON_BOLTING))) {
  float floor=0;
  Picture(&flowPs,0,&now);
  if(cg_weapLayers[LAYER_MOVE].fit==MOVE_FIT_FORCED_IDLE && cg_weapLayers[LAYER_MOVE].fadeFrom>=1) {
   modelPose_t under,over;
   CHECK(CG_WeapAnim_SampleLayer(1,&bg_weapAnimDefs[flowPs.weapon],&cg_weapLayers[LAYER_BASE],&under) &&
    CG_WeapAnim_SampleLayer(1,&bg_weapAnimDefs[flowPs.weapon],&cg_weapLayers[LAYER_MOVE],&over));
   floor=FORCE_IDLE_FLOOR*PoseDistance(&under,&over)*1.6f;
  }
  CHECK(PoseDistance(&sfShown,&now)<.001f+floor);
 }
 Picture(&flowPs,sfMsec,&sfShown);
 sfState=flowPs.weaponstate;
}
/* At rest: READY and nothing pressed for a while, the idle alone drawn. */
static void SFPictureAtRest(void) {
 int n,l;
 for(n=0;n<SFFrames(10000) && flowPs.weaponstate!=WEAPON_READY;n++) SFPictureStep(0);
 for(n=0;n<SFFrames(1000);n++) SFPictureStep(0);
 CHECK(flowPs.weaponstate==WEAPON_READY);
 CHECK(cg_weapLayers[LAYER_BASE].clip==WANIM_IDLE && cg_weapLayers[LAYER_BASE].weight==1);
 for(l=LAYER_MOVE;l<ANIM_LAYER_COUNT;l++) CHECK(cg_weapLayers[l].weight==0);
}
/* The action begun d commands into the forced idle of a sprint YY's drop (a
 * sprint, Y, then Y back with the sprint let go): the cancelled holster's
 * picture, handed to the move layer for its forced idle, fades out under the
 * action at the move layer's crossfade (MOVE_BLEND_SPEED), never dropped. In the
 * pose: no frame moves further than the action's own frames (own) and the
 * ease's own frames (ease) do, plus that crossfade's share of the distance
 * between the two pictures being crossed (slerp's at most pi/2 on a rotation
 * component). Returns the largest frame-to-frame move. */
static float SFPictureEase(int gun,int d,int action,float own,float ease) {
 animLayer_t *base=&cg_weapLayers[LAYER_BASE],*move=&cg_weapLayers[LAYER_MOVE];
 const weapAnimDef_t *def=&bg_weapAnimDefs[gun];
 modelPose_t before,under,over;
 int n,next=gun==WP_G19 ? WP_SHOTGUN : WP_G19;
 float w,jump,gap,worst=0;
 SFPictureBegin(gun,next);
 flowPs.pm_flags|=PMF_SPRINTING;
 for(n=0;n<SFFrames(200);n++) SFPictureStep(0);
 CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN || flowPs.weaponstate==WEAPON_SPRINTING);
 FlowSlot(SLOT_SECONDARY); SFPictureStep(0);
 CHECK(flowPs.weaponstate==WEAPON_DROPPING && cg_retainedActive && cg_retainedDrop);
 flowPs.pm_flags&=~PMF_SPRINTING;
 FlowSlot(SLOT_PRIMARY); SFPictureStep(0);
 CHECK(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_READY && move->fit==MOVE_FIT_FORCED_IDLE && move->weight>0);
 for(n=1;n<d;n++) SFPictureStep(0);
 CHECK(flowPs.weaponstate==WEAPON_READY && move->weight>0);
 for(n=0;n<=SFFrames((int)FORCE_IDLE_MS);n++) {
  w=move->weight; before=sfShown; gap=0;
  if(w>0) {
   CHECK(CG_WeapAnim_SampleLayer(1,def,base,&under) && CG_WeapAnim_SampleLayer(1,def,move,&over));
   gap=PoseDistance(&under,&over);
  }
  SFPictureStep(!n && action ? (gun==WP_G19 ? BUTTON_SELECTFIRE : BUTTON_ATTACK) : 0);
  if(!n && action) CHECK(flowPs.weaponstate==(gun==WP_G19 ? WEAPON_BOLTING : WEAPON_FIRING));
  CHECK(move->weight>=w-MOVE_BLEND_SPEED*sfMsec-.0001f);
  jump=PoseDistance(&before,&sfShown); if(jump>worst) worst=jump;
  if(action) CHECK(jump<=own+ease+MOVE_BLEND_SPEED*sfMsec*gap*1.6f+.001f);
 }
 return worst;
}
/* The largest frame-to-frame move of the action begun at rest, over the same
 * stretch the ease is checked for. */
static float SFPictureOwn(int gun,int next) {
 modelPose_t before; float jump,own=0; int n;
 SFPictureBegin(gun,next);
 for(n=0;n<=SFFrames((int)FORCE_IDLE_MS);n++) {
  before=sfShown;
  SFPictureStep(!n ? (gun==WP_G19 ? BUTTON_SELECTFIRE : BUTTON_ATTACK) : 0);
  jump=PoseDistance(&before,&sfShown); if(jump>own) own=jump;
 }
 return own;
}
static void TestSFPicture(void) {
 static const int rates[]={8,16,33};
 animLayer_t *base=&cg_weapLayers[LAYER_BASE],*move=&cg_weapLayers[LAYER_MOVE];
 animLayer_t *sprint=&cg_weapLayers[LAYER_SPRINT],*retained=&cg_weapLayers[LAYER_RETAINED];
 int r,g,way,n,start,close,end,clip,dropped,d;
 playerState_t pic;
 CG_WeapAnim_RegisterClips(WP_G19,4,"assets/baseq3/models/weapons2/g19/view.cfg");
 /* the SF's clips are its segment's length (BG_ActionLength), as the fire clip is the fire table's */
 Ready(&pic,WP_G19); pic.weaponAnimSeq=ASEQ_SELECT_AUTO;
 CHECK(BG_ActionLength(&pic)>0 && fabs(CG_WeapAnim_ClipLength(&bg_weapAnimDefs[WP_G19],WANIM_SELECT_AUTO)-BG_ActionLength(&pic))<.5f);
 pic.weaponAnimSeq=ASEQ_SELECT_SEMI;
 CHECK(fabs(CG_WeapAnim_ClipLength(&bg_weapAnimDefs[WP_G19],WANIM_SELECT_SEMI)-BG_ActionLength(&pic))<.5f);
 nativePose=qtrue;
 for(r=0;r<ARRAY_LEN(rates);r++) for(g=0;g<ARRAY_LEN(sfGuns);g++) for(way=0;way<SF_PIC_WAYS;way++) {
  int gun=sfGuns[g].gun,next=sfGuns[g].next;
  sfMsec=rates[r];
  SFPictureBegin(gun,next);
  /* the action begins on command 0; its first command, its close note's and its end */
  SFPictureStep(gun==WP_G19 ? BUTTON_SELECTFIRE : BUTTON_ATTACK);
  for(n=0;n<10000 && flowPs.weaponstate!=WEAPON_BOLTING;n++) SFPictureStep(0);
  CHECK(flowPs.weaponstate==WEAPON_BOLTING);
  clip=base->clip; start=sfFrames;
  CHECK(clip==(gun==WP_G19 ? WANIM_SELECT_AUTO : WANIM_FIRE) && base->weight==1);
  close=start+SFFrames(PickupNoteTime(gun,flowPs.weaponAnimSeq,WNOTE_BOLT_CLOSED)-flowPs.weaponAnimTime);
  end=start+SFFrames(BG_ActionLength(&flowPs)-flowPs.weaponAnimTime);
  CHECK(close>start+SFFrames(64)+1 && end>close);
  if(way==SF_PIC_FINISH) {
   /* played out: at rest the idle, the SF's segment still on the state */
   SFPictureAtRest();
   if(gun==WP_G19) CHECK(BG_IS_SELECT_SEQ(flowPs.weaponAnimSeq) && (flowPs.slotFlags[0]&BG_GUN_AUTO));
   continue;
  }
  /* a few commands in */
  while(sfFrames<start+SFFrames(32)) SFPictureStep(0);
  if(way==SF_PIC_SPRINT || way==SF_PIC_SPRINT_SWAP) {
   flowPs.pm_flags|=PMF_SPRINTING;
   SFPictureStep(0);
   CHECK(flowPs.weaponstate==WEAPON_BOLTING && cg_retainedActive && retained->clip==clip);
   while(sfFrames<start+SFFrames(64)) SFPictureStep(0);
  }
  if(way==SF_PIC_SPRINT) {
   /* the action plays to its end, carried, under no sprint posture */
   for(n=0;n<10000 && flowPs.weaponstate==WEAPON_BOLTING;n++) {
    CHECK(cg_retainedActive && retained->clip==clip && fabs(retained->time-base->time)<.5f);
    CHECK(sprint->weight==0);
    SFPictureStep(0);
   }
   CHECK(sfFrames==end && flowPs.weaponstate==WEAPON_READY && cg_retainedActive && retained->clip==clip);
   SFPictureStep(0);
   CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN && !cg_retainedActive && retained->targetWeight==0);
   CHECK(retained->clip==clip && retained->weight>0 && sprint->clip==WANIM_SPRINT_IN);
   for(n=0;n<SFFrames(BG_WeaponSprintInTime(gun));n++) SFPictureStep(0);
   CHECK(retained->weight==0);
   continue;
  }
  /* Y, before the close note */
  FlowSlot(SLOT_SECONDARY); SFPictureStep(0);
  CHECK(sfFrames<close && flowPs.weaponstate==WEAPON_DROPPING && flowPs.weaponTime==BG_WeaponDropTime(gun));
  if(way==SF_PIC_SPRINT_SWAP) {
   /* the action's clip is the picture through the whole holster, the drop hidden */
   for(dropped=0;dropped<10000 && flowPs.weapon==gun;dropped++) {
    CHECK(flowPs.weaponstate==WEAPON_DROPPING && cg_retainedActive && cg_retainedDrop);
    CHECK(retained->clip==clip && retained->weight==1 && move->weight==0 && sprint->weight==0);
    SFPictureStep(0);
   }
   CHECK(dropped==SFFrames(BG_WeaponDropTime(gun)) && flowPs.weapon==next);
   continue;
  }
  /* released from the action's pose, the drop fading in under it */
  CHECK(!cg_retainedActive && CG_WeapAnim_ReturnWeight()>0 && move->clip==WANIM_DROP);
  if(way==SF_PIC_SWAP) {
   for(n=0;n<10000 && flowPs.weapon==gun;n++) SFPictureStep(0);
   CHECK(flowPs.weapon==next);
   /* the next gun, at rest, draws its idle */
   SFPictureAtRest();
   CHECK(flowPs.weapon==next);
   continue;
  }
  /* YY: back two commands later; the gun is ready (the pump owed and worked
   * again, the SF lost) and the drop goes into its forced idle */
  SFPictureStep(0);
  FlowSlot(SLOT_PRIMARY); SFPictureStep(0);
  CHECK(flowPs.weapon==gun && flowPs.weaponstate==(gun==WP_G19 ? WEAPON_READY : WEAPON_BOLTING));
  CHECK(move->clip==WANIM_DROP && move->weight>0);
  if(gun==WP_G19) CHECK((move->fit==MOVE_FIT_FORCED_IDLE || move->targetWeight==0) && !(flowPs.slotFlags[0]&BG_GUN_AUTO));
  for(n=0;n<SFFrames((int)FORCE_IDLE_MS+64);n++) SFPictureStep(0);
  CHECK(move->weight==0);
  /* at rest, the idle: the pump played out, the SF lost */
  SFPictureAtRest();
  CHECK(flowPs.weapon==gun);
  if(gun==WP_G19) CHECK(BG_IS_SELECT_SEQ(flowPs.weaponAnimSeq) && !(flowPs.slotFlags[0]&BG_GUN_AUTO));
 }
 /* The action begun 1 to 6 commands into a sprint YY's ease home: the
  * SPAS's shot, which the pump follows, and the G19's SF. Each beside
  * the same ease with nothing begun, and the action begun at rest. */
 for(r=0;r<ARRAY_LEN(rates);r++) for(g=0;g<ARRAY_LEN(sfGuns);g++) for(d=1;d<=6;d++) {
  int gun=sfGuns[g].gun;
  float own,ease;
  sfMsec=rates[r];
  own=SFPictureOwn(gun,sfGuns[g].next);
  ease=SFPictureEase(gun,d,0,0,0);
  SFPictureEase(gun,d,1,own,ease);
 }
 nativePose=qfalse;
 CG_WeapAnim_RegisterClips(WP_G19,0,NULL);
}

/* MW2's start of a drop, kept for a correction that puts down a gun other than
 * the one you were shown (cg_weappicture.c asks it with CG_WeapAnim_CutIn): the
 * frame that draws the state asked for puts the drop clip's first frame on
 * screen as the whole picture, every other layer let go (a retained clip and
 * the sprint included) and no release eased over it, then runs the clip at the
 * rate of the whole drop, whatever the lock says. The cut is made once: a
 * stereo pair's second eye finds it made, and so does a later frame that draws
 * the same command again. A sprint after it carries the drop on at the same
 * rate (the holster's ordinary retention); a request for another state (a
 * later command, another gun) is let go, and that drop flows in as any does. */
static float CutDropTime(void) {
 int i;
 for(i=LAYER_MOVE;i<ANIM_LAYER_COUNT;i++)
  if(cg_weapLayers[i].clip==WANIM_DROP && cg_weapLayers[i].weight==1) return cg_weapLayers[i].time;
 return -1;
}
static void TestCutIn(weapAnimDef_t *def) {
 playerState_t ps,other; modelPose_t pose; refEntity_t entity;
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE];
 static const int lengths[]={8,16,33};
 float len=CG_WeapAnim_ClipLength(def,WANIM_DROP); int drop,i,l,msec;
 for(l=0;l<3;l++) {
  msec=lengths[l];
  Ready(&ps,WP_SHOTGUN); ps.commandTime=1000; ps.weaponstate=WEAPON_READY;
  Picture(&ps,msec,&pose);
  /* a clip retained over a sprint's, and a release under way */
  cg_retainedActive=qtrue; cg_retainedDrop=qfalse;
  cg_weapLayers[LAYER_RETAINED].clip=WANIM_FIRE; cg_weapLayers[LAYER_RETAINED].weight=cg_weapLayers[LAYER_RETAINED].targetWeight=1;
  cg_weapLayers[LAYER_SPRINT].clip=WANIM_SPRINT_LOOP; cg_weapLayers[LAYER_SPRINT].weight=cg_weapLayers[LAYER_SPRINT].targetWeight=1;
  cg_returnTime=0; cg_returnPoseValid=qtrue;
  ps.weaponstate=WEAPON_DROPPING; drop=BG_HolsterTime(&ps); ps.weaponTime=drop/2; ps.commandTime+=msec;
  CG_WeapAnim_CutIn(&ps);
  Picture(&ps,msec,&pose);
  CHECK(move->clip==WANIM_DROP && move->fit==MOVE_FIT_CUT && move->time==0 && move->weight==1);
  CHECK(!cg_retainedActive && cg_weapLayers[LAYER_RETAINED].weight==0 && cg_weapLayers[LAYER_SPRINT].weight==0);
  CHECK(CG_WeapAnim_ReturnWeight()==0);
  /* the second eye: same frame, the cut made */
  memset(&entity,0,sizeof(entity)); entity.hModel=1; CHECK(CG_WeapAnim_Apply(&ps,&entity,msec));
  CHECK(move->fit==MOVE_FIT_CUT && move->time==0 && move->weight==1);
  /* a later frame drawing the same command: the cut is not made again */
  Picture(&ps,msec,&pose);
  CHECK(move->fit==MOVE_FIT_CUT && move->weight==1 && fabs(move->time-(float)msec*len/drop)<.01f);
  for(i=1;i<5;i++) {
   ps.commandTime+=msec; ps.weaponTime-=msec;
   Picture(&ps,msec,&pose);
   CHECK(move->clip==WANIM_DROP && move->fit==MOVE_FIT_CUT && move->weight==1 && fabs(move->time-(float)(i+1)*msec*len/drop)<.01f);
  }
  /* sprinting on from there: the drop on screen runs on at the same rate */
  ps.pm_flags|=PMF_SPRINTING;
  for(;i<9;i++) {
   ps.commandTime+=msec; ps.weaponTime-=msec;
   Picture(&ps,msec,&pose);
   CHECK(fabs(CutDropTime()-(float)(i+1)*msec*len/drop)<.01f);
  }
  /* a request for another state is let go: the drop of a gun at rest flows in */
  Ready(&ps,WP_SHOTGUN); ps.commandTime=1000; ps.weaponstate=WEAPON_READY;
  Picture(&ps,msec,&pose);
  other=ps; other.weaponstate=WEAPON_DROPPING; other.weaponTime=drop-msec; other.commandTime+=msec;
  CG_WeapAnim_CutIn(&other);
  other.commandTime+=msec; other.weaponTime-=msec;
  Picture(&other,msec,&pose);
  CHECK(move->clip==WANIM_DROP && move->fit==MOVE_FIT_FORWARD && move->weight>0 && move->weight<1);
  Ready(&ps,WP_SHOTGUN); ps.commandTime=1000; ps.weaponstate=WEAPON_READY;
  Picture(&ps,msec,&pose);
  other=ps; other.weaponstate=WEAPON_DROPPING; other.weaponTime=drop-msec; other.commandTime+=msec;
  other.weapon=WP_M40A3; CG_WeapAnim_CutIn(&other); other.weapon=WP_SHOTGUN;
  Picture(&other,msec,&pose);
  CHECK(move->clip==WANIM_DROP && move->fit==MOVE_FIT_FORWARD && move->weight>0 && move->weight<1);
 }
}
/* A sprint and a holster begun on one command, the gun at rest. MW2's sprint
 * check runs before its change check (PM_Weapon, iw4x 0x44c4ca and 0x44c4d7),
 * so the sprint's entry has started when the change begins, and the change
 * starts no drop animation while sprinting (PM_BeginWeaponChange, 0x57611e):
 * the entry plays on through the holster, from its first frame, exactly as it
 * does when the sprint came a command before Y. Y first and the sprint after
 * it is the drop animation, which a sprint leaves running (the sprint check
 * returns in DROPPING, 0x578060). Pmove's state is the holster's every time:
 * only the picture tells them apart. */
static void TestSprintWithHolster(weapAnimDef_t *def,int gun,const char *path) {
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE],*retained=&cg_weapLayers[LAYER_RETAINED];
 float rate=CG_WeapAnim_LastFrameTime(def,WANIM_SPRINT_IN)/BG_WeaponSprintInTime(gun);
 modelPose_t pose,want;
 int order,t,lead;
 enum { TOGETHER, SPRINT_FIRST, Y_FIRST, Y_LONG_FIRST, IN_A_RAISE, ORDERS };
 LoadAuthoredPoses(path);
 nativePose=qtrue;
 for(order=0;order<ORDERS;order++) {
  FlowBeginWith(gun); FlowSlot(SLOT_SECONDARY);
  for(t=0;t<10000 && !(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_READY && move->weight==0);t+=8) FlowStep();
  CHECK(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_READY);
  flowPs.slotFlags[SLOT_PRIMARY]&=~BG_GUN_FIRST_DRAW;
  flow.trace=FlowFloorTrace; flow.pointcontents=FlowFloorContents; flow.tracemask=MASK_PLAYERSOLID;
  flow.cmd.forwardmove=127; flowPs.commandTime=flow.cmd.serverTime;
  flowPs.speed=BG_PLAYER_SPEED; flowPs.gravity=800; flowPs.origin[2]=24;
  flowPs.groundEntityNum=ENTITYNUM_WORLD; FlowWorldStep(qtrue);
  CHECK(flowPs.groundEntityNum==ENTITYNUM_WORLD && !cg_retainedActive && move->weight==0);
  lead=0;
  switch(order) {
  case SPRINT_FIRST:
   flow.cmd.buttons=BUTTON_SPRINT; FlowWorldStep(qtrue); lead=8;
   CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN && cg_weapLayers[LAYER_SPRINT].time==0);
   break;
  case Y_FIRST: case Y_LONG_FIRST:
   FlowSlot(SLOT_PRIMARY);
   for(t=0;t<(order==Y_FIRST ? 8 : 80);t+=8) FlowWorldStep(qtrue);
   CHECK(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_DROPPING && !(flowPs.pm_flags&PMF_SPRINTING));
   CHECK(move->clip==WANIM_DROP && move->weight>0);
   break;
  case IN_A_RAISE:
   /* away and back: the gun is half way up */
   FlowSlot(SLOT_PRIMARY); for(t=0;t<10000 && flowPs.weapon==gun;t+=8) FlowWorldStep(qtrue);
   FlowSlot(SLOT_SECONDARY);
   for(t=0;t<10000 && !(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_RAISING &&
    flowPs.weaponTime<=BG_WeaponRaiseTime(gun)/2);t+=8) FlowWorldStep(qtrue);
   CHECK(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_RAISING && move->clip==WANIM_RAISE);
   break;
  }
  /* sprint and Y on this command (Y alone where the sprint is on; the sprint alone where Y is) */
  flow.cmd.buttons=BUTTON_SPRINT; FlowSlot(SLOT_PRIMARY); FlowWorldStep(qtrue);
  CHECK(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_DROPPING && (flowPs.pm_flags&PMF_SPRINTING));
  CHECK(CG_WeapAnim_HoldsDrop() && retained->weight==1 && move->weight==0);
  if(order==Y_FIRST || order==Y_LONG_FIRST) { CHECK(retained->clip==WANIM_DROP); continue; }
  if(order==IN_A_RAISE) { CHECK(retained->clip==WANIM_RAISE); continue; }
  /* The entry, at its first frame on the command that began it, and on from
   * there at the entry's own rate while the holster runs. */
  CHECK(retained->clip==WANIM_SPRINT_IN && fabs(retained->time-lead*rate)<.001f);
  for(t=8;t<=64;t+=8) {
   Picture(&flowPs,0,&pose);
   ClipPose(def,WANIM_SPRINT_IN,retained->time,&want);
   CHECK(RigDistance(&pose,&want)<.002f);
   FlowWorldStep(qtrue);
   CHECK(flowPs.weaponstate==WEAPON_DROPPING && CG_WeapAnim_HoldsDrop() && retained->clip==WANIM_SPRINT_IN);
   CHECK(fabs(retained->time-(t+lead)*rate)<.01f);
  }
  /* The stick let go and Y back on one command: ready, and MW2's forced idle
   * over the entry, from where it had got to. */
  t=(int)retained->time;
  flow.cmd.forwardmove=0; flow.cmd.buttons=0; FlowSlot(SLOT_SECONDARY); FlowWorldStep(qtrue);
  CHECK(flowPs.weapon==gun && flowPs.weaponstate==WEAPON_READY && !(flowPs.pm_flags&PMF_SPRINTING));
  CHECK(move->fit==MOVE_FIT_FORCED_IDLE && move->clip==WANIM_SPRINT_IN && !cg_retainedActive);
  CHECK(move->time>t && move->time<t+10);
 }
 /* Two commands between two pictures: the holster is 8ms in when it is first
  * seen, and the entry began with it. */
 {
  playerState_t ps;
  Ready(&ps,gun); Picture(&ps,8,&pose);
  ps.pm_flags=PMF_SPRINTING; ps.weaponstate=WEAPON_DROPPING; ps.weaponTime=BG_WeaponDropTime(gun)-8;
  Picture(&ps,16,&pose);
  CHECK(CG_WeapAnim_HoldsDrop() && retained->clip==WANIM_SPRINT_IN && fabs(retained->time-8*rate)<.001f);
  /* A holster the picture has already shown, though nothing of its drop is
   * drawn yet (a frame of no time): the sprint that follows leaves it be. */
  Ready(&ps,gun); Picture(&ps,8,&pose);
  ps.weaponstate=WEAPON_DROPPING; ps.weaponTime=BG_WeaponDropTime(gun); Picture(&ps,0,&pose);
  CHECK(move->clip==WANIM_DROP && move->weight==0 && move->targetWeight==1 && !cg_retainedActive);
  ps.pm_flags=PMF_SPRINTING; ps.weaponTime-=8; Picture(&ps,8,&pose);
  CHECK(!cg_retainedActive && move->clip==WANIM_DROP && move->weight>0);
 }
 nativePose=qfalse;
}
/* The tactical knife's flip. Nothing in cgame knows of it: it is MW2's forced
 * idle (the weights above) mixed MW2's way (XAnimCalc, iw4x 0x659060; the merge
 * at 0x6565f0: each animation's rotation normalized, times its weight, added,
 * with no test of which of q and -q it was stored as) over the G19's clips.
 *
 * The left hand hangs on its wrist. The blade has a joint of its own under the
 * gun's, as MW2's tag_knife hangs under j_gun, and every authored frame keys
 * it where the hand holds it (dev/tools/build_g19.py). That joint's zero is
 * just short of half a turn from where the blade rests, and the exporter
 * writes each clip as a continuous track from a first key within half a turn
 * of the zero (dev/tools/build_m40a3.py, tracks). Idle, the holster, the
 * shot, the reload, the SF and the sprint's three start at the rest, inside
 * that half turn, and are stored on idle's side. The draw starts with the
 * wrist cocked right over, past the half turn from the zero: it is stored on
 * the far side of idle on every frame, and ends in idle's hold written the
 * other way. That is how MW2's tactical knife pistol stores tag_knife
 * (usp_tactical_mp: its pullout on the far side of its idle throughout; its
 * putaway, its sprint's three, its shot and its reload on idle's side).
 *
 * So the flip has the barrel roll's inputs (TestGunTracks, below): while the
 * pistol is coming up, sprint (the raise runs on), Y (the holster starts and
 * nothing replaces the raise on screen), end the sprint, Y. The gun is ready
 * on that command, and the raise, still coming up, is added to idle: the
 * blade goes on round the way the cock took it, the rest of a full turn, out
 * of the hand and back into it, while the hand under it comes home the short
 * way. It goes round while the raise, playing on at its authored speed, still
 * has some way to go when idle takes half the weight. A raise that is over
 * by then hands idle its last key, idle's own hold, and nothing turns. A shot
 * takes the picture at once and the turn is not made. Every other way to a
 * forced idle goes the short way, the blade in the hand: out of the sprint's
 * clips, which are on idle's side; with the sprint still on at the second Y;
 * and out of Peace's stand-ins for MW2's drop animation, whatever they store
 * (the draw run back down by Y, Y with no sprint, and a clip kept through a
 * holster begun with the sprint over). */
#define KNIFE_MODEL "assets/baseq3/models/weapons2/g19/knife.iqm"
/* Inputs' times, not the game's. How long after the command with a sprint and
 * Y on it TOGETHER has the one with the stick let go and Y again: early in the
 * sprint's entry; and how long the carry runs before the next button. How long
 * a holster begun at rest runs before Y comes back. How long the stick is let
 * go before Y in the sprint's exit, and how long a holster begun with the
 * sprint over runs. */
#define KNIFE_EARLY_MS 80
#define KNIFE_DROP_MS 120
#define KNIFE_EXIT_MS 64
/* The wrist and the blade each turn about one axis, their pitch. How far one
 * turned from a to b in degrees, signed, by the shorter way; q and -q are one
 * rotation. */
static float WristStep(const float *a,const float *b) {
 float d=(atan2f(b[1],b[3])-atan2f(a[1],a[3]))*180/M_PI;
 while(d>90) d-=180;
 while(d<=-90) d+=180;
 return 2*d;
}
/* v turned by the rotation q */
static void KnifeRotate(const float *q,const float *v,float *out) {
 float n=sqrtf(QuatDot4(q,q)),x=q[0]/n,y=q[1]/n,z=q[2]/n,w=q[3]/n,t[3];
 t[0]=2*(y*v[2]-z*v[1]); t[1]=2*(z*v[0]-x*v[2]); t[2]=2*(x*v[1]-y*v[0]);
 out[0]=v[0]+w*t[0]+y*t[2]-z*t[1];
 out[1]=v[1]+w*t[1]+z*t[0]-x*t[2];
 out[2]=v[2]+w*t[2]+x*t[1]-y*t[0];
}
/* How far the blade is turned out of the hand: its pitch from where it rests
 * less the wrist's from where it rests, in degrees. */
static float KnifeOut(const modelPose_t *pose,const modelPose_t *rest) {
 float d=WristStep(rest->joints[G19_KNIFE_JOINT].rotate,pose->joints[G19_KNIFE_JOINT].rotate)-
  WristStep(rest->joints[G19_WRIST_JOINT].rotate,pose->joints[G19_WRIST_JOINT].rotate);
 while(d>180) d-=360;
 while(d<=-180) d+=360;
 return fabs(d);
}
/* How far the blade's joint is from where the hand holds it, in the model's
 * units. The arm never moves (TestKnifeTracks), so the wrist's own rotation
 * carries the grip, which is where the blade's joint rests. */
static float KnifeSlip(const modelPose_t *pose,const modelPose_t *rest) {
 float wrist[3],grip[3],held[3];
 int k;
 for(k=0;k<3;k++) {
  wrist[k]=rest->joints[G19_ARM_JOINT].translate[k]+rest->joints[G19_WRIST_JOINT].translate[k];
  grip[k]=rest->joints[G19_KNIFE_JOINT].translate[k]-wrist[k];
 }
 KnifeRotate(pose->joints[G19_WRIST_JOINT].rotate,grip,held);
 for(k=0;k<3;k++) held[k]+=wrist[k]-pose->joints[G19_KNIFE_JOINT].translate[k];
 return sqrtf(held[0]*held[0]+held[1]*held[1]+held[2]*held[2]);
}
/* The most a blend of idle's hold and another of the blade's places can leave
 * its joint off the grip: a blend moves the joint along the straight line
 * between the two and the wrist turns the grip along its arc. Set from the
 * data by TestKnifeTracks. */
static float knifeChord;
static int knifeMsec;	/* the command and frame length */
/* One command and its picture. */
static void KnifeCommand(void) {
 playerState_t before;
 flow.cmd.serverTime+=knifeMsec; Pmove(&flow); cg.time+=knifeMsec;
 before=flowPs; CG_WeapAnim_BuildPose(&flowPs,1,knifeMsec);
 CHECK(!memcmp(&before,&flowPs,sizeof(flowPs)));
}
/* A G19 in hand and at rest, on a floor, running forward, with or without the knife. */
static void KnifeBegin(int attachments) {
 bg_class_t cl=*BG_Class(0);
 int t;
 memset(&flowPs,0,sizeof(flowPs)); memset(&flow,0,sizeof(flow));
 cl.slot[0]=WP_G19; cl.slot[1]=WP_MACHINEGUN; cl.attachments[0]=attachments; cl.attachments[1]=0;
 CHECK(BG_ValidateClass(&cl));
 BG_ApplyClass(&flowPs,&cl);
 flowPs.slotFlags[0]&=~BG_GUN_FIRST_DRAW; flowPs.slotFlags[1]&=~BG_GUN_FIRST_DRAW;
 flowPs.stats[STAT_HEALTH]=100; flowPs.pm_type=PM_NORMAL;
 BG_SelectSlot(&flowPs,0);
 flowPs.weapon=WP_G19; flowPs.weaponstate=WEAPON_READY; flowPs.weaponAnimTime=-1;
 flow.ps=&flowPs; flow.cmd.weapon=BG_SLOT_COMMAND+SLOT_PRIMARY;
 flow.trace=FlowFloorTrace; flow.pointcontents=FlowFloorContents; flow.tracemask=MASK_PLAYERSOLID;
 flow.cmd.forwardmove=127; flowPs.commandTime=flow.cmd.serverTime;
 flowPs.speed=BG_PLAYER_SPEED; flowPs.gravity=800; flowPs.origin[2]=24;
 flowPs.groundEntityNum=ENTITYNUM_WORLD;
 CG_WeapAnim_Reset();
 for(t=0;t<200;t+=knifeMsec) KnifeCommand();
 CHECK(flowPs.weapon==WP_G19 && flowPs.weaponstate==WEAPON_READY && flowPs.groundEntityNum==ENTITYNUM_WORLD);
 CHECK(cg_weapLayers[LAYER_MOVE].weight==0);
}
/* The public line for the flip (macro_player.h's Tacflip, written for MW2 at
 * com_maxfps 57: +forward; +breath_sprint; weapnext; wait 5; -forward;
 * -breath_sprint; weapnext), as commands counted from its first, the one its
 * sprint and its stick are first in: the command its Y is first seen on, the
 * one the stick and the sprint are let go on, and the one its Y back is first
 * seen on. What commands a line makes is the client's doing, MW2's and
 * Peace's alike (macro_player.h; macro_client_test.c holds it to the real
 * client): the buffer runs twice a frame and each run takes one off a wait,
 * and a selection reaches the command a frame after a button pressed with it.
 * So four commands, a frame each: the sprint, the holster, the stick let go,
 * and the pistol named again. */
static int knifeMacroY,knifeMacroUp,knifeMacroBack;
static void KnifeMacro(void) {
 macro_t m;
 int b,f,sprint=Macro_BitIndex(BUTTON_SPRINT);
 Macro_Begin(&m,macroLines[L_TACFLIP].mw2,NULL);
 while(!Macro_Over(&m)) Macro_Frame(&m,&b,&f);
 CHECK(!m.unknown && m.nY==2);
 CHECK(m.forwardDown==0 && m.downFrame[sprint]==0);
 knifeMacroY=m.yFrame[0]+1;	/* a weapnext's selection is first in the next frame's command */
 knifeMacroUp=m.forwardUp;
 knifeMacroBack=m.yFrame[1]+1;
 CHECK(m.upFrame[sprint]==knifeMacroUp);
 CHECK(knifeMacroY>0 && knifeMacroUp>knifeMacroY && knifeMacroBack>knifeMacroUp);
}
/* The ways a holster is begun and taken back.
 * With the pistol at rest:
 * MACRO is the public line.
 * TOGETHER: sprint and Y on one command; KNIFE_EARLY_MS later the stick let go
 * and Y on one command. ENTRY_OVER is the same with Y back only once the entry
 * has run out.
 * IN_ENTRY: sprint, Y half way through the entry, the stick let go, Y.
 * CARRY and CARRY_AGAIN: sprint to the carry, Y, the sprint ended by the stick
 * or by a fresh press, Y. CARRY_ON: the same with the sprint still on.
 * CARRY_Y and IN_EXIT begin the holster with the sprint over: Y on the command
 * the stick is let go in the carry, and Y in the sprint's exit.
 * AT_REST: Y, Y.
 * With the pistol coming up, `sixth` sixths of the way:
 * UP and UP_AGAIN: sprint, Y, the sprint ended by the stick or by a fresh
 * press, Y. UP_MACRO is the public line, pressed as the raise begins.
 * UP_ON: sprint, Y, Y with the sprint still on.
 * UP_Y: sprint, then Y on the command the stick is let go: the holster begins
 * with the sprint over.
 * UP_NO_SPRINT: Y, Y. UP_Y_FIRST: Y, a sprint begun in that holster and ended, Y. */
enum { KNIFE_MACRO, KNIFE_TOGETHER, KNIFE_ENTRY_OVER, KNIFE_IN_ENTRY, KNIFE_CARRY, KNIFE_CARRY_AGAIN, KNIFE_CARRY_ON,
 KNIFE_CARRY_Y, KNIFE_IN_EXIT, KNIFE_AT_REST,
 KNIFE_UP, KNIFE_UP_AGAIN, KNIFE_UP_MACRO, KNIFE_UP_ON, KNIFE_UP_Y, KNIFE_UP_NO_SPRINT, KNIFE_UP_Y_FIRST, KNIFE_WAYS };
/* What the blade and the hand did over one holster and Y back. Degrees, and
 * the model's units. */
typedef struct {
 int clip;		/* the clip the forced idle took (-1 for none) */
 float left;		/* ms that clip still had to play, at its authored speed, to its last pose */
 qboolean round;	/* the blade came home from the other side: it went round, the long way */
 int cross;		/* ms after the gun was readied that the blade first passed half a turn from rest */
 float apart;		/* how far from where it rests the blade was, in the hand, when Y came back */
 float turned;		/* how far it turned in all after that */
 float net;		/* where it ended from where it began (signed: WristStep) */
 float fastest;		/* its largest turn in one command */
 int moving;		/* the commands it was turning in */
 float far;		/* the furthest from rest it got */
 float hand,handNet;	/* how far the hand turned in all, and where it ended from where it began */
 float out;		/* the furthest the blade was turned out of the hand */
 int wide;		/* ms it was more than a quarter turn out of the hand */
 float slip;		/* the furthest its joint was from the hand's grip */
 float shotAt;		/* where from rest the blade was when the trigger was pressed (signed) */
 float shotFar;		/* how far from rest that is */
 float afterShot;	/* the furthest from rest it got after that */
 float back,moved;	/* where it went from there (signed), and how far it turned in all */
} knifeTurn_t;
/* One holster and Y back, drawn every command. `sixth` is how far up the raise
 * the first button comes (the ways with the pistol coming up), `shoot` the ms
 * after Y back the trigger is pressed (-1: never). Every frame of a forced
 * idle is checked against MW2's mix by hand. */
static void KnifeYY(int way,int sixth,int shoot,knifeTurn_t *out) {
 const weapAnimDef_t *def=&bg_weapAnimDefs[WP_G19];
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE],*retained=&cg_weapLayers[LAYER_RETAINED];
 modelPose_t pose,last,rest,want,source;
 const float *home;
 qboolean up=way>=KNIFE_UP,macro=way==KNIFE_MACRO || way==KNIFE_UP_MACRO;
 qboolean together=way==KNIFE_TOGETHER || way==KNIFE_ENTRY_OVER;
 /* the holster begins with the sprint over */
 qboolean over=way==KNIFE_CARRY_Y || way==KNIFE_IN_EXIT || way==KNIFE_UP_Y;
 qboolean on=way==KNIFE_CARRY_ON || way==KNIFE_UP_ON,running;
 float q[4],r[4],time,span,side,step,away;
 int t,k,elapsed,shown,dir=1,mix,shotAt=-1,entry=BG_WeaponSprintInTime(WP_G19);
 KnifeBegin(BG_ATTACHMENT_TACTICAL_KNIFE);
 memset(out,0,sizeof(*out)); out->clip=out->cross=-1;
 ClipPose(def,WANIM_IDLE,0,&rest);
 home=rest.joints[G19_KNIFE_JOINT].rotate;
 if(up) {
  /* away and back: the pistol is coming up */
  FlowSlot(SLOT_SECONDARY); for(t=0;t<10000 && flowPs.weapon==WP_G19;t+=knifeMsec) KnifeCommand();
  FlowSlot(SLOT_PRIMARY);
  for(t=0;t<10000 && !(flowPs.weapon==WP_G19 && flowPs.weaponstate==WEAPON_RAISING);t+=knifeMsec) KnifeCommand();
  CHECK(flowPs.weapon==WP_G19 && flowPs.weaponstate==WEAPON_RAISING && flowPs.weaponDraw==WDRAW_NORMAL);
  for(t=0;t<10000 && flowPs.weaponTime>BG_WeaponDrawTime(&flowPs)*(6-sixth)/6;t+=knifeMsec) KnifeCommand();
  CHECK(flowPs.weaponstate==WEAPON_RAISING && move->clip==WANIM_RAISE && move->fit==MOVE_FIT_FORWARD);
 }
 /* what comes before Y */
 switch(way) {
 case KNIFE_MACRO: case KNIFE_UP_MACRO:
  /* the line's first command: the sprint; its selection is a frame behind */
  flow.cmd.buttons=BUTTON_SPRINT; KnifeCommand();
  CHECK(flowPs.pm_flags&PMF_SPRINTING);
  if(up) CHECK(flowPs.weaponstate==WEAPON_RAISING);
  else CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN && flowPs.weaponTime==entry);
  for(k=1;k<knifeMacroY;k++) KnifeCommand();
  break;
 case KNIFE_IN_ENTRY:
  flow.cmd.buttons=BUTTON_SPRINT;
  for(t=0;t<entry/2;t+=knifeMsec) KnifeCommand();
  CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN);
  break;
 case KNIFE_CARRY: case KNIFE_CARRY_AGAIN: case KNIFE_CARRY_ON: case KNIFE_CARRY_Y: case KNIFE_IN_EXIT:
  flow.cmd.buttons=BUTTON_SPRINT;
  for(t=0;t<entry+KNIFE_EARLY_MS;t+=knifeMsec) KnifeCommand();
  CHECK(flowPs.weaponstate==WEAPON_SPRINTING);
  if(way==KNIFE_IN_EXIT) {
   /* the stick let go: the sprint is over and its exit is on screen */
   flow.cmd.forwardmove=0; flow.cmd.buttons=0;
   for(t=0;t<KNIFE_EXIT_MS;t+=knifeMsec) KnifeCommand();
   CHECK(flowPs.weaponstate==WEAPON_SPRINT_OUT && !(flowPs.pm_flags&PMF_SPRINTING));
  }
  break;
 case KNIFE_UP: case KNIFE_UP_AGAIN: case KNIFE_UP_ON: case KNIFE_UP_Y:
  /* sprint: the flag goes on and the pistol comes on up */
  flow.cmd.buttons=BUTTON_SPRINT; KnifeCommand();
  CHECK((flowPs.pm_flags&PMF_SPRINTING) && flowPs.weaponstate==WEAPON_RAISING);
  CHECK(cg_retainedActive && retained->clip==WANIM_RAISE);
  break;
 }
 /* Y */
 FlowSlot(SLOT_SECONDARY);
 if(together) flow.cmd.buttons=BUTTON_SPRINT;	/* with the sprint, on one command */
 if(way==KNIFE_CARRY_Y || way==KNIFE_UP_Y) { flow.cmd.forwardmove=0; flow.cmd.buttons=0; }	/* with the stick let go: the sprint ends first */
 if(way==KNIFE_CARRY_AGAIN || way==KNIFE_UP_AGAIN) flow.cmd.buttons=0;	/* the button comes up: the sprint goes on */
 KnifeCommand();
 CHECK(flowPs.weapon==WP_G19 && flowPs.weaponstate==WEAPON_DROPPING);
 CHECK(!(flowPs.pm_flags&PMF_SPRINTING)==(over || way==KNIFE_AT_REST || way==KNIFE_UP_NO_SPRINT || way==KNIFE_UP_Y_FIRST));
 switch(way) {
 case KNIFE_AT_REST:
  /* from rest the holster draws its drop */
  CHECK(!cg_retainedActive && move->clip==WANIM_DROP && move->fit==MOVE_FIT_FORWARD);
  for(t=0;t<KNIFE_DROP_MS;t+=knifeMsec) KnifeCommand();
  break;
 case KNIFE_UP_NO_SPRINT:
  /* with no sprint the holster runs the draw back down */
  CHECK(!cg_retainedActive && move->clip==WANIM_RAISE && move->fit==MOVE_FIT_REVERSE);
  KnifeCommand();
  break;
 case KNIFE_UP_Y_FIRST:
  /* a sprint begun in that holster: the flag goes on, and the draw goes on down */
  CHECK(!cg_retainedActive && move->clip==WANIM_RAISE && move->fit==MOVE_FIT_REVERSE);
  flow.cmd.buttons=BUTTON_SPRINT; KnifeCommand();
  CHECK((flowPs.pm_flags&PMF_SPRINTING) && flowPs.weaponstate==WEAPON_DROPPING);
  CHECK(!cg_retainedActive && move->clip==WANIM_RAISE && move->fit==MOVE_FIT_REVERSE);
  flow.cmd.buttons=0; flow.cmd.forwardmove=0; KnifeCommand();
  CHECK(!(flowPs.pm_flags&PMF_SPRINTING) && !cg_retainedActive && move->fit==MOVE_FIT_REVERSE);
  break;
 default:
  /* Begun in a sprint the holster draws nothing, and what was on screen runs
   * on: the raise, or the sprint's own clip (a sprint and Y on one command is
   * the sprint's entry from its first frame: MW2's order, TestSprintWithHolster).
   * Begun with the sprint over, Peace keeps what was on screen all the same. */
  CHECK(CG_WeapAnim_HoldsDrop() && retained->weight==1 && move->weight==0);
  CHECK(retained->clip==(up ? WANIM_RAISE : macro || together || way==KNIFE_IN_ENTRY ? WANIM_SPRINT_IN :
   way==KNIFE_IN_EXIT ? WANIM_SPRINT_OUT : WANIM_SPRINT_LOOP));
  if(together) CHECK(retained->time==0);
  /* The sprint ends: the stick let go, a command before Y back or on its
   * command, or a fresh press; or it does not end; or it was over when the
   * holster began. */
  if(way==KNIFE_TOGETHER) for(t=knifeMsec;t<KNIFE_EARLY_MS;t+=knifeMsec) KnifeCommand();
  else if(way==KNIFE_ENTRY_OVER) for(t=knifeMsec;t<entry+2*knifeMsec;t+=knifeMsec) KnifeCommand();
  else if(macro) {
   /* the wait runs out: the line's second half, its selection a frame behind again */
   for(k=knifeMacroY+1;k<knifeMacroBack;k++) {
    if(k==knifeMacroUp) { flow.cmd.forwardmove=0; flow.cmd.buttons=0; }
    KnifeCommand();
   }
   CHECK(flowPs.weaponTime==BG_WeaponDropTime(WP_G19)-(knifeMacroBack-1-knifeMacroY)*knifeMsec);
  } else if(way==KNIFE_CARRY_AGAIN || way==KNIFE_UP_AGAIN) {
   CHECK(flowPs.pm_flags&PMF_SPRINTING);
   flow.cmd.buttons=BUTTON_SPRINT; KnifeCommand(); flow.cmd.buttons=0;
  } else if(on || way==KNIFE_UP_Y) KnifeCommand();
  else if(over) for(t=0;t<KNIFE_EXIT_MS;t+=knifeMsec) KnifeCommand();
  else { flow.cmd.forwardmove=0; flow.cmd.buttons=0; KnifeCommand(); }
  CHECK(CG_WeapAnim_HoldsDrop());
 }
 CHECK(flowPs.weaponstate==WEAPON_DROPPING);
 CHECK(!(flowPs.pm_flags&PMF_SPRINTING)==!(on || together));
 /* What is on screen, and its clock. */
 if(cg_retainedActive) { shown=retained->clip; time=retained->time; }
 else { shown=move->clip; time=move->time; if(move->fit==MOVE_FIT_REVERSE) dir=-1; }
 span=CG_WeapAnim_ClockSpan(def,shown);
 /* still playing: a one-shot short of its end (a draw running back down, of its start); a loop */
 running=def->clips[shown].loop || (dir<0 ? time>0 : time<span);
 if(!def->clips[shown].loop && dir>0) out->left=CG_WeapAnim_LastFrameTime(def,shown)-time;
 /* an entry kept through the holster runs out and holds its end */
 if(way==KNIFE_ENTRY_OVER) CHECK(!running);
 if(way==KNIFE_TOGETHER || way==KNIFE_MACRO) CHECK(time>0 && time<span/2);
 /* The line's clip began with the sprint's own command, the entry at its first
  * frame or the raise a command in: it has played, at the rate that fits it to
  * its time, for every command since. */
 if(way==KNIFE_MACRO) CHECK(fabs(time-(knifeMacroBack-1)*knifeMsec*span/entry)<.01f);
 if(way==KNIFE_UP_MACRO) CHECK(fabs(time-knifeMacroBack*knifeMsec*span/BG_WeaponRaiseTime(WP_G19))<.01f);
 /* MW2's mix adds the clip as it is stored. A draw running back down, and a
  * clip kept through a holster begun with the sprint over, are Peace's own
  * pictures where MW2 cuts to its drop animation: they go the short way, each
  * joint on the side nearer idle's from the first frame on (ForcedIdlePose). */
 mix=dir<0 ? -1 : over ? 0 : 1;
 Picture(&flowPs,0,&last);
 /* until Y comes back the blade is in the hand */
 CHECK(KnifeOut(&last,&rest)<.5f && KnifeSlip(&last,&rest)<=knifeChord);
 out->apart=JointTurn(last.joints[G19_KNIFE_JOINT].rotate,home);
 /* The turn is counted from the side the clip on screen stores the blade on. */
 ClipPose(def,shown,time,&source);
 memcpy(q,last.joints[G19_KNIFE_JOINT].rotate,sizeof(q));
 if(QuatDot4(q,source.joints[G19_KNIFE_JOINT].rotate)<0) for(k=0;k<4;k++) q[k]=-q[k];
 side=QuatDot4(q,home);
 /* Y back: ready at once */
 FlowSlot(SLOT_PRIMARY);
 if(together) { flow.cmd.forwardmove=0; flow.cmd.buttons=0; }	/* with the stick let go, on one command */
 KnifeCommand();
 CHECK(flowPs.weapon==WP_G19 && flowPs.weaponstate==WEAPON_READY && flowPs.weaponTime==0);
 CHECK(!(flowPs.pm_flags&PMF_SPRINTING)==!on);
 /* and MW2's forced idle over whatever is still playing; a clip that has run
  * out is not, and is let go as any finished clip is */
 CHECK(!CG_WeapAnim_HoldsDrop() && (move->fit==MOVE_FIT_FORCED_IDLE)==running);
 if(running) {
  out->clip=move->clip;
  CHECK(move->clip==shown && move->mixTracks && move->mixSide==(mix>0 ? MIX_SIDE_STORED : MIX_SIDE_HELD));
  CHECK((move->rate<0)==(dir<0));
 }
 time+=knifeMsec*dir;
 ForcedIdleBegins();
 for(elapsed=knifeMsec;elapsed<FORCE_IDLE_MS+3*knifeMsec;elapsed+=knifeMsec) {
  const float *blade,*hand;
  Picture(&flowPs,0,&pose);
  CHECK(pose.numJoints==G19_KNIFE_JOINT+1);
  blade=pose.joints[G19_KNIFE_JOINT].rotate; hand=pose.joints[G19_WRIST_JOINT].rotate;
  if(move->fit==MOVE_FIT_FORCED_IDLE) {
   float share=ForcedIdleShare(1,(float)elapsed);
   if(!def->clips[move->clip].loop) { if(time>span) time=span; if(time<0) time=0; }
   CHECK(flowPs.weaponstate==WEAPON_READY && flowPs.weaponTime==0);
   CHECK(fabs(move->weight-share)<.0001f && fabs(move->time-time)<.01f);
   ForcedIdlePose(def,move->clip,time,(float)elapsed,share,mix,&want);
   if(RigDistance(&pose,&want)>=.002f)
    fprintf(stderr,"knife turn: way %d sixth %d at %dms (%dms commands) off MW2's mix by %.4f\n",way,sixth,elapsed,knifeMsec,RigDistance(&pose,&want));
   CHECK(RigDistance(&pose,&want)<.002f);
  }
  /* both only pitch, so their turns have signs */
  CHECK(fabs(blade[0])<.0001f && fabs(blade[2])<.0001f && fabs(hand[0])<.0001f && fabs(hand[2])<.0001f);
  step=WristStep(last.joints[G19_KNIFE_JOINT].rotate,blade);
  CHECK(fabs(fabs(step)-JointTurn(blade,last.joints[G19_KNIFE_JOINT].rotate))<.05f);
  out->turned+=fabs(step); out->net+=step;
  if(fabs(step)>out->fastest) out->fastest=fabs(step);
  if(fabs(step)>.25f) out->moving++;
  if(shotAt>=0) { out->back+=step; out->moved+=fabs(step); }
  /* followed from the side the clip stored it on */
  memcpy(r,blade,sizeof(r));
  if(QuatDot4(r,q)<0) for(k=0;k<4;k++) r[k]=-r[k];
  memcpy(q,r,sizeof(q));
  away=JointTurn(q,home);
  if(away>out->far) out->far=away;
  if(shotAt>=0 && away>out->afterShot) out->afterShot=away;
  if(out->cross<0 && (QuatDot4(q,home)<0)!=(side<0)) out->cross=elapsed;
  step=WristStep(last.joints[G19_WRIST_JOINT].rotate,hand);
  out->hand+=fabs(step); out->handNet+=step;
  away=KnifeOut(&pose,&rest);
  if(away>out->out) out->out=away;
  if(away>90) out->wide+=knifeMsec;
  if(KnifeSlip(&pose,&rest)>out->slip) out->slip=KnifeSlip(&pose,&rest);
  /* the arm under them does not turn at all, here or in any clip */
  CHECK(JointTurn(pose.joints[G19_ARM_JOINT].rotate,last.joints[G19_ARM_JOINT].rotate)<.01f);
  /* the shot's crossfade is over: the move layer has let go */
  if(shotAt>=0 && (elapsed-shotAt-knifeMsec)*MOVE_BLEND_SPEED>=1) CHECK(move->weight==0);
  last=pose;
  if(shoot>=0 && shotAt<0 && elapsed>=shoot) {
   /* the trigger: the gun is ready, so it fires on this command, and the shot takes the picture */
   CHECK(flowPs.weaponstate==WEAPON_READY && move->fit==MOVE_FIT_FORCED_IDLE);
   shotAt=elapsed; out->shotAt=WristStep(home,blade); out->shotFar=JointTurn(q,home);
   flow.cmd.buttons=BUTTON_ATTACK; KnifeCommand(); flow.cmd.buttons=0;
   CHECK(flowPs.weaponstate==WEAPON_FIRING && move->fit==MOVE_FIT_NONE && move->targetWeight==0);
   CHECK(cg_weapLayers[LAYER_BASE].clip==WANIM_FIRE && cg_returnTime==RETURN_BLEND_MSEC);
  } else {
   KnifeCommand();
   if(on && elapsed==knifeMsec) {
    /* the sprint takes the ready gun on the next command, and the picture with it */
    CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN && move->fit==MOVE_FIT_NONE && move->weight==0);
   }
  }
  time+=knifeMsec*dir;
 }
 CHECK(move->fit==MOVE_FIT_NONE && move->weight==0);
 /* The turn was followed from the side the clip stored the blade on. A turn
  * that ends on the other side has passed half a turn from rest once more than
  * it has come back through it: the blade went all the way round. */
 out->round=(QuatDot4(q,home)<0)!=(side<0);
 if(!on) {
  /* home, and in the hand */
  CHECK(flowPs.weaponstate==WEAPON_READY);
  CHECK(JointTurn(last.joints[G19_KNIFE_JOINT].rotate,home)<.01f);
  CHECK(JointTurn(last.joints[G19_WRIST_JOINT].rotate,rest.joints[G19_WRIST_JOINT].rotate)<.01f);
  CHECK(KnifeOut(&last,&rest)<.01f && KnifeSlip(&last,&rest)<.001f);
 }
}
/* POSE_KNIFE_TURNS=1 prints what TestKnifeTracks measured, for tuning weapon.json's support_wrist and support_knife. */
static void KnifePrint(const char *when,const knifeTurn_t *t,float tuck) {
 static const char *names[WANIM_COUNT]={"idle","fire","raise","drop","reload_start","reload_loop","reload_end",
  "sprint_in","sprint_loop","sprint_out","first_raise","alt_raise","select_auto","select_semi","charge_raise","charge_fire"};
 if(!getenv("POSE_KNIFE_TURNS")) return;
 printf("%2dms commands, %-34s clip %-11s apart %5.1f, blade turned %5.1f net %+7.1f, fastest %5.1f a command over %2d; "
  "hand turned %5.1f net %+6.1f; out of the hand %5.1f, more than a quarter turn out for %3dms, off the grip %.2f; %s\n",
  knifeMsec,when,t->clip>=0 ? names[t->clip] : "none",t->apart,t->turned,t->net*tuck,t->fastest,t->moving,
  t->hand,t->handNet*tuck,t->out,t->wide,t->slip,t->round ? "round" : "the short way");
}
/* One command and its picture; how far the blade turned in it. Outside a
 * forced idle the blade is in the hand on every picture. */
static float KnifeStep(modelPose_t *last,const modelPose_t *rest) {
 modelPose_t pose; float turned;
 KnifeCommand();
 if(flowPs.weapon!=WP_G19) return 0;
 Picture(&flowPs,0,&pose);
 CHECK(KnifeOut(&pose,rest)<.5f && KnifeSlip(&pose,rest)<=knifeChord);
 turned=JointTurn(pose.joints[G19_KNIFE_JOINT].rotate,last->joints[G19_KNIFE_JOINT].rotate);
 *last=pose;
 return turned;
}
/* Everything that is not a forced idle is Peace's own blend, the short way:
 * the draw, stored on the far side of idle from its first key to its last,
 * plays, ends and hands over to idle with the blade in the hand, and so do an
 * ordinary holster and a sprint, the blade turning only as far as it is
 * authored to. */
static void KnifeOrdinary(float hold,float carry) {
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE];
 modelPose_t last,rest;
 float turned;
 int t;
 KnifeBegin(BG_ATTACHMENT_TACTICAL_KNIFE);
 ClipPose(&bg_weapAnimDefs[WP_G19],WANIM_IDLE,0,&rest);
 Picture(&flowPs,0,&last);
 /* down: out to the cocked hold as the hand leaves the view */
 FlowSlot(SLOT_SECONDARY);
 for(turned=0,t=0;t<10000 && flowPs.weapon==WP_G19;t+=knifeMsec) turned+=KnifeStep(&last,&rest);
 CHECK(flowPs.weapon!=WP_G19 && turned>hold-12 && turned<hold+2);
 /* up again: cocked right over as the hand comes into view, then home, and the
  * raise's end, idle's hold written the other way, hands to idle with the move
  * layer's crossfade: nothing turns in it */
 FlowSlot(SLOT_PRIMARY);
 for(t=0;t<10000 && !(flowPs.weapon==WP_G19 && flowPs.weaponstate==WEAPON_RAISING);t+=knifeMsec) KnifeCommand();
 Picture(&flowPs,0,&last);
 for(turned=0,t=0;t<10000 && !(flowPs.weaponstate==WEAPON_READY && move->weight==0);t+=knifeMsec) turned+=KnifeStep(&last,&rest);
 CHECK(flowPs.weaponstate==WEAPON_READY && turned>hold-12 && turned<hold+2);
 CHECK(JointTurn(last.joints[G19_KNIFE_JOINT].rotate,rest.joints[G19_KNIFE_JOINT].rotate)<.01f);
 /* a sprint: in, the loop, out, ready */
 flow.cmd.buttons=BUTTON_SPRINT;
 for(turned=0,t=0;t<BG_WeaponSprintInTime(WP_G19)+200;t+=knifeMsec) turned+=KnifeStep(&last,&rest);
 CHECK(flowPs.weaponstate==WEAPON_SPRINTING && fabs(turned-carry)<2);
 flow.cmd.forwardmove=0;
 for(t=0;t<BG_WeaponSprintOutTime(WP_G19)+200;t+=knifeMsec) turned+=KnifeStep(&last,&rest);
 CHECK(flowPs.weaponstate==WEAPON_READY && fabs(turned-2*carry)<2);
 CHECK(JointTurn(last.joints[G19_KNIFE_JOINT].rotate,rest.joints[G19_KNIFE_JOINT].rotate)<.01f);
}
static void TestKnifeTracks(void) {
 static const char *names[WANIM_COUNT]={"idle","fire","raise","drop","reload_start","reload_loop","reload_end",
  "sprint_in","sprint_loop","sprint_out","first_raise","alt_raise","select_auto","select_semi","charge_raise","charge_fire"};
 static const char *ways[KNIFE_WAYS]={"the line, the pistol at rest","sprint and Y together","together, the entry run out",
  "Y half way in the entry","carry, the stick let go","carry, sprint pressed again","carry, the sprint still on",
  "carry, the stick let go with Y","Y in the sprint's exit","at rest, no sprint",
  "raise","raise, sprint pressed again","the line, the pistol coming up","raise, the sprint still on",
  "raise, the stick let go with Y","raise, no sprint","raise, the sprint after Y"};
 static const int rates[]={8,16,33};
 weapAnimDef_t *def;
 const weapAnimClip_t *raise,*in,*loop,*out;
 const modelPose_t *held;
 const float *rest,*hand,*first,*lastKey;
 playerState_t ps; modelPose_t before,after,restPose;
 knifeTurn_t turn,early,mid,late;
 int clip,f,j,k,r,way,sprints=0;
 float hold,carry,tuck,reach;
 /* the config says what the exporter wrote; a model whose config does not say it is mixed the short way */
 CG_WeapAnim_RegisterClips(WP_G19,4,"assets/baseq3/models/weapons2/g19/view.cfg");
 def=&bg_weapAnimDefs[WP_G19];
 CHECK(def->tracks && !bg_weapAnimDefs[WP_M40A3].tracks);
 LoadAuthoredPoses(KNIFE_MODEL);
 CHECK(authored[0].numJoints==G19_KNIFE_JOINT+1 && G19_KNIFE_JOINT==G19_WRIST_JOINT+1 && G19_WRIST_JOINT==G19_ARM_JOINT+1);
 raise=&def->clips[WANIM_RAISE]; in=&def->clips[WANIM_SPRINT_IN];
 loop=&def->clips[WANIM_SPRINT_LOOP]; out=&def->clips[WANIM_SPRINT_OUT];
 held=&authored[def->clips[WANIM_IDLE].firstFrame];
 rest=held->joints[G19_KNIFE_JOINT].rotate; hand=held->joints[G19_WRIST_JOINT].rotate;
 /* The data. Every clip is a continuous track from a first key with w >= 0.
  * The blade is on the far side of idle on every frame of the draw, and in no
  * other clip; no other joint ever is. And every frame keys the blade into
  * the hand: turned as the wrist is, its joint on the grip the wrist carries,
  * on an arm that never moves. */
 for(clip=0;clip<WANIM_COUNT;clip++) {
  const weapAnimClip_t *c=&def->clips[clip];
  qboolean draw=c==raise;
  if(!c->numFrames) continue;
  sprints+=c==in || c==loop || c==out;
  for(j=0;j<authored[0].numJoints;j++) {
   CHECK(authored[c->firstFrame].joints[j].rotate[3]>=0);
   for(f=c->firstFrame;f<c->firstFrame+c->numFrames;f++) {
    float side=QuatDot4(authored[f].joints[j].rotate,held->joints[j].rotate);
    if(f>c->firstFrame) CHECK(QuatDot4(authored[f].joints[j].rotate,authored[f-1].joints[j].rotate)>0);
    if((side<=0) != (draw && j==G19_KNIFE_JOINT))
     fprintf(stderr,"knife tracks: clip %s joint %d frame %d is on the %s side of idle\n",names[clip],j,f,side<=0 ? "far" : "near");
    CHECK((side<=0) == (draw && j==G19_KNIFE_JOINT));
   }
  }
  for(f=c->firstFrame;f<c->firstFrame+c->numFrames;f++) {
   CHECK(KnifeOut(&authored[f],held)<.05f && KnifeSlip(&authored[f],held)<.001f);
   CHECK(JointTurn(authored[f].joints[G19_ARM_JOINT].rotate,held->joints[G19_ARM_JOINT].rotate)<.01f);
   for(k=0;k<3;k++) {
    CHECK(fabs(authored[f].joints[G19_ARM_JOINT].translate[k]-held->joints[G19_ARM_JOINT].translate[k])<.0001f);
    CHECK(fabs(authored[f].joints[G19_WRIST_JOINT].translate[k]-held->joints[G19_WRIST_JOINT].translate[k])<.0001f);
   }
  }
 }
 CHECK(sprints==3 && raise->numFrames>1 && in->numFrames>1 && out->numFrames>1 && !def->clips[WANIM_FIRST_RAISE].numFrames);
 /* The hand rests at its joint's zero. The blade rests just short of half a
  * turn from its own. The draw starts cocked right over, more than a quarter
  * turn from the rest and past the half turn from the zero, so it is written
  * the other way round, and it ends in idle's hold written that way. The
  * sprint's entry starts at the rest and its exit ends there, and the two meet
  * the loop at the carry. */
 first=authored[raise->firstFrame].joints[G19_KNIFE_JOINT].rotate;
 lastKey=authored[raise->firstFrame+raise->numFrames-1].joints[G19_KNIFE_JOINT].rotate;
 CHECK(hand[3]>.9999f);
 CHECK(rest[3]>0 && rest[3]<.05f && first[3]>0);
 CHECK(QuatDot4(first,rest)<0 && JointTurn(first,rest)>90 && JointTurn(first,rest)<170);
 CHECK(QuatDot4(lastKey,rest)<-.9999f && JointTurn(lastKey,rest)<.01f);
 CHECK(JointTurn(authored[in->firstFrame].joints[G19_KNIFE_JOINT].rotate,rest)<.01f);
 CHECK(JointTurn(authored[out->firstFrame+out->numFrames-1].joints[G19_KNIFE_JOINT].rotate,rest)<.01f);
 CHECK(JointTurn(authored[in->firstFrame+in->numFrames-1].joints[G19_KNIFE_JOINT].rotate,
  authored[loop->firstFrame].joints[G19_KNIFE_JOINT].rotate)<.01f);
 CHECK(JointTurn(authored[out->firstFrame].joints[G19_KNIFE_JOINT].rotate,
  authored[loop->firstFrame].joints[G19_KNIFE_JOINT].rotate)<.01f);
 /* The draw and the holster are authored over longer than they are played in
  * (MW2's pullout and putaway are, and MW2 fits them: GetWeaponAnimRate), so a
  * forced idle, which lets a clip run on at its authored speed, slows them. */
 CHECK(CG_WeapAnim_ClipLength(def,WANIM_RAISE)>BG_WeaponRaiseTime(WP_G19));
 CHECK(CG_WeapAnim_ClipLength(def,WANIM_DROP)>BG_WeaponDropTime(WP_G19));
 /* How far from where it rests the blade is tucked in the carry, and which
  * way; and how far it is held cocked in the draw, which is the other way. */
 carry=JointTurn(authored[loop->firstFrame].joints[G19_KNIFE_JOINT].rotate,rest);
 tuck=WristStep(rest,authored[loop->firstFrame].joints[G19_KNIFE_JOINT].rotate)>0 ? 1 : -1;
 CHECK(fabs(WristStep(rest,authored[loop->firstFrame].joints[G19_KNIFE_JOINT].rotate)*tuck-carry)<.01f);
 for(hold=0,f=raise->firstFrame;f<raise->firstFrame+raise->numFrames;f++) {
  float cocked=-WristStep(rest,authored[f].joints[G19_KNIFE_JOINT].rotate)*tuck;
  CHECK(cocked>-.01f);
  if(cocked>hold) hold=cocked;
 }
 CHECK(hold>90 && carry>20 && hold<180 && carry<180);
 /* the grip's reach from the wrist, across the pitch's axis */
 {
  float grip[3];
  for(k=0;k<3;k++) grip[k]=held->joints[G19_KNIFE_JOINT].translate[k]-
   held->joints[G19_ARM_JOINT].translate[k]-held->joints[G19_WRIST_JOINT].translate[k];
  reach=sqrtf(grip[0]*grip[0]+grip[2]*grip[2]);
  CHECK(reach>.1f);
 }
 knifeChord=reach*(1-cosf((hold>carry ? hold : carry)/2*M_PI/180))+.01f;
 restPose=*held;
 /* Through the real Pmove. */
 nativePose=qtrue;
 for(r=0;r<ARRAY_LEN(rates);r++) {
  knifeMsec=rates[r];
  KnifeOrdinary(hold,carry);
  /* The flip: the roll's inputs with the pistol coming up, a sixth of the way,
   * half way and five sixths. */
  for(way=KNIFE_UP;way<=KNIFE_UP_AGAIN;way++) {
   KnifeYY(way,1,-1,&early); KnifeYY(way,3,-1,&mid); KnifeYY(way,5,-1,&late);
   KnifePrint(way==KNIFE_UP ? "a sixth of the way up:" : "a sixth up, sprint pressed again:",&early,tuck);
   KnifePrint(way==KNIFE_UP ? "half way up:" : "half way up, sprint pressed again:",&mid,tuck);
   KnifePrint(way==KNIFE_UP ? "five sixths up:" : "five sixths up, sprint pressed again:",&late,tuck);
   CHECK(early.clip==WANIM_RAISE && mid.clip==WANIM_RAISE);
   /* Early in the draw the blade is cocked right over, and the draw has most
    * of its way to go at its own speed: the blade goes on round the way the
    * cock took it, the rest of a full turn, further from rest than it began
    * and more than a quarter turn out of the hand on the way, for more than a
    * frame, while the hand under it comes home the short way. A turn to watch,
    * not a jump: it is under way for most of the half second, and at 8ms
    * commands none takes it a sixteenth of the way round. Where Y comes back
    * in the draw's first third (8 and 16ms commands) it never goes back. */
   CHECK(early.round && early.apart>90 && early.apart<=hold+.01f);
   CHECK(fabs(-early.net*tuck-(360-early.apart))<1 && early.turned>fabs(early.net)-1);
   if(r<2) CHECK(fabs(early.turned-fabs(early.net))<1);
   CHECK(early.out>100 && early.wide>=2*knifeMsec && early.far>early.apart);
   CHECK(fabs(early.handNet*tuck-early.apart)<1 && early.hand<early.apart+2);
   CHECK(early.fastest*8/knifeMsec<360/16.0f && early.moving*knifeMsec>150);
   CHECK(early.slip<=knifeChord && mid.slip<=knifeChord && late.slip<=knifeChord);
   /* Half way up there is less of the draw left to play: the turn is made
    * later and faster, and at 33ms commands it falls between two frames. */
   CHECK(mid.apart<early.apart && mid.apart>20);
   if(!r) {
    CHECK(mid.round && fabs(-mid.net*tuck-(360-mid.apart))<1 && mid.out>150);
    CHECK(mid.fastest>early.fastest && mid.wide<early.wide);
   }
   CHECK(fabs(mid.handNet*tuck-mid.apart)<1 && mid.hand<mid.apart+2);
   /* Late, the draw is over before idle has half the weight (at 33ms commands
    * before Y is back at all, and nothing is blended), and it ends in idle's
    * hold: the blade finishes its draw in the hand and nothing turns. */
   CHECK(late.left<FORCE_IDLE_MS/2 && !late.round && late.apart<mid.apart);
   CHECK(fabs(late.turned-late.apart)<1 && fabs(late.net*tuck-late.apart)<1 && late.out<1);
  }
  /* A shot. The gun is ready, so it fires on the trigger's command and the
   * shot takes the picture: pressed before the blade has passed half a turn
   * from rest, it comes straight back the way it went out and no further;
   * pressed on the frame it has passed it, what is left of the turn is not
   * made either. Either way the blade is never again as far from rest, and it
   * ends in the hand (KnifeYY). */
  KnifeYY(KNIFE_UP,1,-1,&early);
  CHECK(early.cross>2*knifeMsec);
  KnifeYY(KNIFE_UP,1,early.cross/2,&turn);
  KnifePrint("a shot before the half turn:",&turn,tuck);
  CHECK(!turn.round && turn.cross<0 && turn.shotFar>45 && turn.shotFar<180 && turn.afterShot<turn.shotFar);
  CHECK(fabs(turn.back+turn.shotAt)<1 && fabs(turn.moved-fabs(turn.shotAt))<1);
  KnifeYY(KNIFE_UP,1,early.cross,&turn);
  KnifePrint("a shot past the half turn:",&turn,tuck);
  CHECK(turn.cross==early.cross && turn.shotFar>45 && turn.afterShot<turn.shotFar);
  /* Every other way to a forced idle. */
  for(way=0;way<KNIFE_WAYS;way++) {
   if(way==KNIFE_MACRO || way==KNIFE_UP_MACRO || way==KNIFE_UP || way==KNIFE_UP_AGAIN) continue;
   KnifeYY(way,way>=KNIFE_UP ? 1 : 0,-1,&turn);
   KnifePrint(ways[way],&turn,tuck);
   /* Never round, and the blade in the hand throughout. (With the sprint
    * still on at the second Y of a draw, the one picture of MW2's mix has
    * moved the blade a few degrees the far way before the sprint's entry is
    * released from that pose.) */
   if(turn.round || turn.out>=(way==KNIFE_UP_ON ? 15 : .5f))
    fprintf(stderr,"knife turn: way %d at %dms commands: round %d, %.1f out of the hand\n",way,knifeMsec,turn.round,turn.out);
   CHECK(!turn.round && turn.cross<0 && turn.out<(way==KNIFE_UP_ON ? 15 : .5f));
   CHECK(turn.slip<=knifeChord+(way==KNIFE_UP_ON ? .05f : 0));
   switch(way) {
   case KNIFE_TOGETHER: case KNIFE_IN_ENTRY: case KNIFE_CARRY: case KNIFE_CARRY_AGAIN:
    /* Out of a sprint clip kept through a holster begun in the sprint: MW2's
     * mix, and the sprint's clips are on idle's side. The entry runs on toward
     * the carry while idle takes its weight; the blade and the hand go out
     * with it and come home together. */
    CHECK(turn.clip==(way==KNIFE_CARRY || way==KNIFE_CARRY_AGAIN ? WANIM_SPRINT_LOOP : WANIM_SPRINT_IN));
    CHECK(turn.apart>1 && turn.apart<=carry+.5f && fabs(turn.net*tuck+turn.apart)<1 && turn.turned<2*carry);
    CHECK(fabs(turn.handNet-turn.net)<1);
    break;
   case KNIFE_ENTRY_OVER:
    /* The entry has run out under the holster: nothing is still playing, so
     * nothing is blended (MW2 takes idle at once). The clip is let go Peace's
     * way, and the blade comes back from the carry in the hand. */
    CHECK(turn.clip==-1 && fabs(turn.apart-carry)<.5f);
    CHECK(fabs(turn.turned-turn.apart)<1 && fabs(turn.net*tuck+turn.apart)<1);
    break;
   case KNIFE_CARRY_ON:
    /* the sprint still on: one picture of the forced idle, then the entry,
     * released from that pose: toward rest and out to the carry again */
    CHECK(turn.clip==WANIM_SPRINT_LOOP && turn.turned<2*turn.apart+2 && fabs(turn.net)<2);
    break;
   case KNIFE_CARRY_Y: case KNIFE_IN_EXIT:
    /* The holster began with the sprint over, where MW2 cuts to its drop
     * animation. Peace keeps the sprint's clip on screen instead and takes it
     * the short way: the blade comes back from the tuck in the hand. */
    CHECK(turn.clip==(way==KNIFE_IN_EXIT ? WANIM_SPRINT_OUT : WANIM_SPRINT_LOOP));
    CHECK(turn.apart>1 && turn.apart<=carry+.5f && fabs(turn.net*tuck+turn.apart)<1 && turn.turned<turn.apart+10);
    break;
   case KNIFE_AT_REST:
    /* no sprint: the holster drew its drop, which is on idle's side. It runs
     * on toward the cocked hold while it is blended: out and back, in the hand */
    CHECK(turn.clip==WANIM_DROP && turn.turned<2*hold && fabs(turn.net*tuck-turn.apart)<1);
    break;
   case KNIFE_UP_ON:
    /* the sprint still on at the second Y: one picture of the forced idle,
     * then the sprint's entry takes the ready gun, released from that pose */
    CHECK(turn.clip==WANIM_RAISE && turn.apart>90);
    break;
   case KNIFE_UP_Y: case KNIFE_UP_NO_SPRINT: case KNIFE_UP_Y_FIRST:
    /* Peace's stand-ins for MW2's drop animation, out of the draw: the draw
     * kept through a holster begun with the sprint over, and the draw run back
     * down. The draw is stored on the far side of idle, and they are taken on
     * the side nearer idle's all the same: the blade comes home the way the
     * cock took it out, in the hand, by no more than it was out and what the
     * draw still takes it. */
    CHECK(turn.clip==WANIM_RAISE && turn.apart>90 && turn.apart<=hold+.01f);
    CHECK(fabs(turn.net*tuck-turn.apart)<1 && turn.turned<2*hold-turn.apart+2 && turn.far<=hold+.5f);
    break;
   }
  }
 }
 /* The public line's own commands, at the 17ms of the 57 a second it was
  * written for. Pressed with the pistol at rest it is the sprint's entry that
  * is kept through the holster, three frames in when Y comes back: nothing of
  * it is on the far side, and the blade stays in the hand. Pressed as the
  * pistol comes up, its sprint lands in the draw, the draw is what is kept,
  * and the blade goes round. */
 knifeMsec=MACRO_MSEC;
 KnifeMacro();
 KnifeYY(KNIFE_MACRO,0,-1,&turn);
 KnifePrint(ways[KNIFE_MACRO],&turn,tuck);
 CHECK(turn.clip==WANIM_SPRINT_IN && !turn.round && turn.out<.5f && turn.slip<=knifeChord);
 CHECK(turn.apart>1 && turn.apart<carry && fabs(turn.net*tuck+turn.apart)<1 && turn.turned<2*carry);
 KnifeYY(KNIFE_UP_MACRO,0,-1,&turn);
 KnifePrint(ways[KNIFE_UP_MACRO],&turn,tuck);
 CHECK(turn.clip==WANIM_RAISE && turn.round && turn.apart>90);
 CHECK(fabs(-turn.net*tuck-(360-turn.apart))<1 && fabs(turn.turned-fabs(turn.net))<1 && turn.out>170);
 CHECK(fabs(turn.handNet*tuck-turn.apart)<1 && turn.hand<turn.apart+2 && turn.slip<=knifeChord);
 CHECK(turn.fastest<360/8.0f && turn.wide>=3*MACRO_MSEC);
 /* Peace's own crossfades go the short way whatever side a key is stored on.
  * The draw's lock runs out with the clip on its last frames, all but idle's
  * hold written the other way, and the move layer hands them to idle over its
  * crossfade: at equal weight, where MW2's mix of the two would be nothing at
  * all, the blade is where it rests, in the hand. And so after a forced idle
  * has been and gone on the same layer. */
 LoadAuthoredPoses(KNIFE_MODEL);
 for(k=0;k<2;k++) {
  Ready(&ps,WP_G19);
  if(k) {
   /* a draw kept through a holster begun in a sprint, cancelled: mixed MW2's way */
   ps.pm_flags=PMF_SPRINTING; ps.weaponstate=WEAPON_RAISING; ps.weaponTime=BG_WeaponRaiseTime(WP_G19)/2; Picture(&ps,8,&before);
   ps.weaponstate=WEAPON_DROPPING; ps.weaponTime=BG_WeaponDropTime(WP_G19); Picture(&ps,8,&before);
   CHECK(CG_WeapAnim_HoldsDrop() && cg_weapLayers[LAYER_RETAINED].clip==WANIM_RAISE);
   ps.pm_flags=0; ps.weaponstate=WEAPON_READY; ps.weaponTime=0; Picture(&ps,8,&before);
   CHECK(cg_weapLayers[LAYER_MOVE].fit==MOVE_FIT_FORCED_IDLE && cg_weapLayers[LAYER_MOVE].clip==WANIM_RAISE);
   CHECK(cg_weapLayers[LAYER_MOVE].mixTracks && cg_weapLayers[LAYER_MOVE].mixSide==MIX_SIDE_STORED);
   for(f=0;f<FORCE_IDLE_MS+40;f+=8) Picture(&ps,8,&before);
   CHECK(cg_weapLayers[LAYER_MOVE].fit==MOVE_FIT_NONE && cg_weapLayers[LAYER_MOVE].weight==0);
  }
  ps.weaponstate=WEAPON_RAISING; ps.weaponTime=20; Picture(&ps,8,&before);
  CHECK(cg_weapLayers[LAYER_MOVE].clip==WANIM_RAISE && cg_weapLayers[LAYER_MOVE].weight==1 && !cg_weapLayers[LAYER_MOVE].mixTracks);
  ps.weaponstate=WEAPON_READY; ps.weaponTime=0; Picture(&ps,20,&after);
  CHECK(cg_weapLayers[LAYER_MOVE].weight==.5f);
  CHECK(JointTurn(after.joints[G19_KNIFE_JOINT].rotate,rest)<1 && KnifeOut(&after,&restPose)<.5f);
 }
 nativePose=qfalse;
 CG_WeapAnim_RegisterClips(WP_G19,0,NULL);
}

/* The SPAS's turn: the barrel roll. Nothing in cgame knows of it either. It is
 * the same forced idle, mixed the same way, over the SPAS's clips.
 *
 * The pullout (assets/source/spas12/draw.json, on the path of MW2's own)
 * brings the gun up from behind the shoulder, upside down and pointing back,
 * over the top and down into idle's hold: more than half a turn in all. The
 * baker stores each clip's first key within half a turn of where idle holds
 * its joint and every key after on the side of the one before, so the raise
 * and the first raise start on idle's side, pass to the far side where the
 * gun passes half a turn from idle's hold, early on, and stay there to their
 * end, which is idle's hold written the other way.
 *
 * The inputs are the owner's: while the gun is coming up, sprint (the raise
 * runs on), Y (the holster starts and nothing replaces the raise on screen),
 * end the sprint, Y. The gun is ready on that command, and the raise, still
 * coming up, is added to idle: from where it is stored on the far side the
 * gun goes the long way round, the rest of a full turn. It hangs where the
 * raise has it while the raise has the weight and turns as the two weights
 * come level; the later in the raise, the less of the turn is left to see,
 * and late in the raise there is nothing. A shot takes the picture at once
 * and the turn is not made. Every other way to a forced idle goes the short
 * way: Y, Y with no sprint (the draw run back down), a sprint begun in that
 * holster, YY from rest, the glide out of the carry, and the sprint still on
 * at the second Y. */
#define SPAS_MODEL "assets/baseq3/models/weapons2/spas12/view.iqm"
#define GUN_JOINT 0	/* the gun's own joint, gun.json's: the first in the model (spas_asset_test.py) */
static int gunMsec;
static void GunStep(void) {
 playerState_t before;
 flow.cmd.serverTime+=gunMsec; Pmove(&flow); cg.time+=gunMsec;
 before=flowPs; CG_WeapAnim_BuildPose(&flowPs,1,gunMsec);
 CHECK(!memcmp(&before,&flowPs,sizeof(flowPs)));
}
/* The SPAS coming up, on a floor, running forward: its first draw or a later one. */
static void GunBegin(qboolean first) {
 int t;
 FlowBeginWith(WP_SHOTGUN);
 /* the server's spawn leaves every slot's first draw pending (ClientSpawn) */
 flowPs.slotFlags[0]&=~BG_GUN_FIRST_DRAW;
 if(first) flowPs.slotFlags[1]|=BG_GUN_FIRST_DRAW; else flowPs.slotFlags[1]&=~BG_GUN_FIRST_DRAW;
 flow.trace=FlowFloorTrace; flow.pointcontents=FlowFloorContents; flow.tracemask=MASK_PLAYERSOLID;
 flow.cmd.forwardmove=127; flowPs.commandTime=flow.cmd.serverTime;
 flowPs.speed=BG_PLAYER_SPEED; flowPs.gravity=800; flowPs.origin[2]=24;
 flowPs.groundEntityNum=ENTITYNUM_WORLD;
 for(t=0;t<200;t+=gunMsec) GunStep();
 CHECK(flowPs.weapon==WP_MACHINEGUN && flowPs.weaponstate==WEAPON_READY && flowPs.groundEntityNum==ENTITYNUM_WORLD);
 FlowSlot(SLOT_SECONDARY);
 for(t=0;t<10000 && !(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_RAISING);t+=gunMsec) GunStep();
 CHECK(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_RAISING);
 CHECK((flowPs.weaponDraw==WDRAW_FIRST)==(first!=qfalse));
}
/* where a rotation points the barrel (the model's +X) */
static void GunBarrel(const float *q,vec3_t out) {
 float n=QuatDot4(q,q);
 out[0]=1-2*(q[1]*q[1]+q[2]*q[2])/n; out[1]=2*(q[0]*q[1]+q[2]*q[3])/n; out[2]=2*(q[0]*q[2]-q[1]*q[3])/n;
}
/* The owner's rule: the SPAS never leaves the screen completely. Whether any
 * of the gun's line, from its own joint at the grip out to the muzzle (the
 * model's last joint, on the gun's own: build_spas_sprint.py), is inside the
 * narrowest view the game draws: cg_fov at its least, at 4:3, where
 * tan(fovY/2) is 0.75 tan(fov/2) and a wider screen only adds width
 * (CG_ProjectFov), in front of the near plane. The model's coordinates are the
 * view's: +X forward from the eye, +Y left, +Z up. The pullout starts where
 * MW2's does, behind the shoulder and off the screen, so the rule is what
 * happens once the gun has come on: spas_asset_test.py asks it of every vertex
 * of the gun on every frame of the draw and the drop. */
#define GUN_VIEW_NEAR 4	/* r_znear */
static qboolean GunInView(const modelPose_t *pose) {
 const modelJointTransform_t *gun=&pose->joints[GUN_JOINT],*muzzle=&pose->joints[pose->numJoints-1];
 const float *q=gun->rotate,*v=muzzle->translate;
 float side=tanf(CG_FOV_MIN*M_PI/360.0f),up=0.75f*side,n=QuatDot4(q,q);
 vec3_t line,at;
 int i;
 /* the muzzle's place on the gun, turned as the gun is */
 line[0]=v[0]+2*(-(q[1]*q[1]+q[2]*q[2])*v[0]+(q[0]*q[1]-q[2]*q[3])*v[1]+(q[0]*q[2]+q[1]*q[3])*v[2])/n;
 line[1]=v[1]+2*((q[0]*q[1]+q[2]*q[3])*v[0]-(q[0]*q[0]+q[2]*q[2])*v[1]+(q[1]*q[2]-q[0]*q[3])*v[2])/n;
 line[2]=v[2]+2*((q[0]*q[2]-q[1]*q[3])*v[0]+(q[1]*q[2]+q[0]*q[3])*v[1]-(q[0]*q[0]+q[1]*q[1])*v[2])/n;
 for(i=0;i<=16;i++) {
  VectorMA(gun->translate,i/16.0f,line,at);
  if(at[0]>GUN_VIEW_NEAR && fabs(at[1])<at[0]*side && fabs(at[2])<at[0]*up) return qtrue;
 }
 return qfalse;
}
enum { GUN_STICK_UP, GUN_PRESS_AGAIN, GUN_SPRINT_ON, GUN_NO_SPRINT, GUN_Y_FIRST, GUN_AT_REST, GUN_CARRY, GUN_WAYS, GUN_MACRO };
/* The public bind for the roll (macro_player.h's shotroll, written for MW2 at
 * com_maxfps 57), as commands counted from the raise's first: the command its
 * sprint is first in, the one its Y is first seen on, and the one its Y back
 * is, which is the command its stick and its sprint are let go on. Its first Y
 * is the NAC that brings the SPAS up (macro_test.c). */
static int gunMacroSprint,gunMacroY,gunMacroBack;
static void GunMacro(void) {
 macro_t m;
 int b,f,raise,sprint=Macro_BitIndex(BUTTON_SPRINT);
 Macro_Begin(&m,macroLines[L_SHOTROLL].mw2,NULL);
 while(!Macro_Over(&m)) Macro_Frame(&m,&b,&f);
 CHECK(!m.unknown && m.nY==3);
 raise=m.yFrame[0]+1;	/* a weapnext's selection is first in the next frame's command */
 gunMacroSprint=m.downFrame[sprint]-raise;
 gunMacroY=m.yFrame[1]+1-raise;
 gunMacroBack=m.yFrame[2]+1-raise;
 CHECK(m.forwardDown>=raise && m.forwardDown<m.downFrame[sprint]);
 CHECK(gunMacroSprint>0 && gunMacroY>gunMacroSprint && gunMacroBack>gunMacroY);
 CHECK(m.forwardUp-raise==gunMacroBack && m.upFrame[sprint]-raise==gunMacroBack);
}
typedef struct {
 int clip;		/* the clip the forced idle took */
 qboolean round;	/* the gun came home from the other side: it went round, the long way */
 int cross;		/* ms after the gun was readied that it first passed half a turn from rest */
 float apart;		/* degrees from rest when it was readied */
 float turned;		/* degrees it turned in all from there */
 float far;		/* the furthest from rest it got */
 float stray;		/* the furthest its barrel pointed from where it rests */
 int wide;		/* ms it was more than a quarter turn from rest */
 int unseen;		/* ms after it was readied before any of it was on screen */
 int gone;		/* ms none of it was on screen after that */
 float shotFar;		/* how far from rest it was when the trigger was pressed */
 float afterShot;	/* the furthest from rest it got after that */
} gunTurn_t;
/* One holster and Y back, drawn every command. `sixth` is how far up the raise
 * the first button comes, `wait` the ms the holster is left before Y back,
 * `shoot` the ms after Y back the trigger is pressed (-1: never). Every frame
 * of the forced idle is checked against MW2's mix by hand. */
static void GunYY(int way,qboolean first,int sixth,int wait,int shoot,gunTurn_t *out) {
 const weapAnimDef_t *def=&bg_weapAnimDefs[WP_SHOTGUN];
 animLayer_t *move=&cg_weapLayers[LAYER_MOVE],*retained=&cg_weapLayers[LAYER_RETAINED];
 const float *rest=authored[def->clips[WANIM_IDLE].firstFrame].joints[GUN_JOINT].rotate;
 modelPose_t pose,last,want,source;
 float q[4],r[4],time,span,side,away;
 vec3_t home,barrel;
 int t,k,elapsed,draw,shown,dir=1,shotAt=-1;
 qboolean seen=qfalse;
 memset(out,0,sizeof(*out)); out->clip=out->cross=-1;
 GunBegin(first);
 draw=CG_WeapAnim_DrawClip(def,&flowPs);
 CHECK(draw==(first ? WANIM_FIRST_RAISE : WANIM_RAISE));
 if(way==GUN_AT_REST || way==GUN_CARRY) {
  for(t=0;t<10000 && !(flowPs.weaponstate==WEAPON_READY && move->weight==0);t+=gunMsec) GunStep();
  CHECK(flowPs.weaponstate==WEAPON_READY && move->weight==0);
  if(way==GUN_CARRY) {
   flow.cmd.buttons=BUTTON_SPRINT;
   for(t=0;t<BG_WeaponSprintInTime(WP_SHOTGUN)+80;t+=gunMsec) GunStep();
   CHECK(flowPs.weaponstate==WEAPON_SPRINTING);
  }
 } else {
  if(way==GUN_MACRO) for(k=1;k<gunMacroSprint;k++) GunStep();	/* the bind's own commands, from the raise's first */
  else for(t=0;t<10000 && flowPs.weaponTime>BG_WeaponDrawTime(&flowPs)*(6-sixth)/6;t+=gunMsec) GunStep();
  CHECK(flowPs.weaponstate==WEAPON_RAISING && move->clip==draw && move->fit==MOVE_FIT_FORWARD);
  if(way!=GUN_NO_SPRINT && way!=GUN_Y_FIRST) {
   /* sprint: the flag goes on and the gun comes on up */
   flow.cmd.buttons=BUTTON_SPRINT; GunStep();
   CHECK((flowPs.pm_flags&PMF_SPRINTING) && flowPs.weaponstate==WEAPON_RAISING);
   CHECK(cg_retainedActive && retained->clip==draw);
  }
  if(way==GUN_MACRO) for(k=gunMacroSprint+1;k<gunMacroY;k++) GunStep();
 }
 /* Y */
 FlowSlot(SLOT_PRIMARY); GunStep();
 CHECK(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_DROPPING);
 switch(way) {
 case GUN_AT_REST:
  /* from rest the holster draws its drop */
  CHECK(!cg_retainedActive && move->clip==WANIM_DROP && move->fit==MOVE_FIT_FORWARD);
  for(t=0;t<120;t+=gunMsec) GunStep();
  break;
 case GUN_NO_SPRINT:
  /* with no sprint the holster runs the draw back down */
  CHECK(!cg_retainedActive && move->clip==draw && move->fit==MOVE_FIT_REVERSE);
  GunStep();
  break;
 case GUN_Y_FIRST:
  /* a sprint begun in that holster: the flag goes on, and the draw goes on down */
  flow.cmd.buttons=BUTTON_SPRINT; GunStep();
  CHECK((flowPs.pm_flags&PMF_SPRINTING) && flowPs.weaponstate==WEAPON_DROPPING);
  CHECK(!cg_retainedActive && move->clip==draw && move->fit==MOVE_FIT_REVERSE);
  flow.cmd.buttons=0; flow.cmd.forwardmove=0; GunStep();
  CHECK(!(flowPs.pm_flags&PMF_SPRINTING) && !cg_retainedActive && move->fit==MOVE_FIT_REVERSE);
  break;
 default:
  /* begun in a sprint, the holster draws nothing: what was on screen runs on */
  CHECK(CG_WeapAnim_HoldsDrop() && retained->weight==1 && move->weight==0);
  CHECK(retained->clip==(way==GUN_CARRY ? WANIM_SPRINT_LOOP : draw));
  /* the sprint ends: the stick let go, or a fresh press; or it does not */
  if(way==GUN_PRESS_AGAIN) {
   flow.cmd.buttons=0; GunStep(); CHECK(flowPs.pm_flags&PMF_SPRINTING);
   flow.cmd.buttons=BUTTON_SPRINT; GunStep(); flow.cmd.buttons=0;
  } else if(way==GUN_SPRINT_ON) GunStep();
  else if(way==GUN_MACRO) { for(k=gunMacroY+1;k<gunMacroBack;k++) GunStep(); }	/* the sprint runs on to the Y back */
  else { flow.cmd.buttons=0; flow.cmd.forwardmove=0; GunStep(); }
  CHECK(flowPs.weaponstate==WEAPON_DROPPING && CG_WeapAnim_HoldsDrop());
  CHECK(!(flowPs.pm_flags&PMF_SPRINTING)==(way!=GUN_SPRINT_ON && way!=GUN_MACRO));
 }
 for(t=0;t<wait;t+=gunMsec) GunStep();
 CHECK(flowPs.weaponstate==WEAPON_DROPPING);
 if(cg_retainedActive) { shown=retained->clip; time=retained->time; }
 else { shown=move->clip; time=move->time; if(move->fit==MOVE_FIT_REVERSE) dir=-1; }
 /* The turn is counted from the side the clip on screen stores the gun on. */
 Picture(&flowPs,0,&last);
 ClipPose(def,shown,time,&source);
 memcpy(q,last.joints[GUN_JOINT].rotate,sizeof(q));
 if(QuatDot4(q,source.joints[GUN_JOINT].rotate)<0) for(k=0;k<4;k++) q[k]=-q[k];
 side=QuatDot4(q,rest);
 out->apart=JointTurn(q,rest);
 GunBarrel(rest,home);
 /* Y back: ready at once (the bind lets go of the stick and the sprint on this very command) */
 if(way==GUN_MACRO) { flow.cmd.buttons=0; flow.cmd.forwardmove=0; }
 FlowSlot(SLOT_SECONDARY); GunStep();
 CHECK(flowPs.weapon==WP_SHOTGUN && flowPs.weaponstate==WEAPON_READY && flowPs.weaponTime==0);
 if(way==GUN_MACRO) CHECK(!(flowPs.pm_flags&PMF_SPRINTING));
 CHECK(!CG_WeapAnim_HoldsDrop() && move->fit==MOVE_FIT_FORCED_IDLE && move->clip==shown);
 out->clip=move->clip;
 span=CG_WeapAnim_ClockSpan(def,move->clip);
 time+=gunMsec*dir;
 ForcedIdleBegins();
 for(elapsed=gunMsec;elapsed<FORCE_IDLE_MS+3*gunMsec;elapsed+=gunMsec) {
  Picture(&flowPs,0,&pose);
  /* how long before any of the gun is on screen, and how long it is off it after that */
  if(GunInView(&pose)) seen=qtrue;
  else if(seen) out->gone+=gunMsec;
  else out->unseen+=gunMsec;
  if(move->fit==MOVE_FIT_FORCED_IDLE) {
   float share=ForcedIdleShare(1,(float)elapsed);
   if(!def->clips[move->clip].loop) { if(time>span) time=span; if(time<0) time=0; }
   CHECK(flowPs.weaponstate==WEAPON_READY && flowPs.weaponTime==0);
   CHECK(fabs(move->weight-share)<.0001f && fabs(move->time-time)<.01f);
   ForcedIdlePose(def,move->clip,time,(float)elapsed,share,dir,&want);
   if(RigDistance(&pose,&want)>=.002f)
    fprintf(stderr,"gun turn: way %d sixth %d at %dms (%dms commands) off MW2's mix by %.4f\n",way,sixth,elapsed,gunMsec,RigDistance(&pose,&want));
   CHECK(RigDistance(&pose,&want)<.002f);
  }
  for(k=0;k<4;k++) r[k]=pose.joints[GUN_JOINT].rotate[k];
  if(QuatDot4(r,q)<0) for(k=0;k<4;k++) r[k]=-r[k];
  out->turned+=JointTurn(r,q); memcpy(q,r,sizeof(q));
  away=JointTurn(q,rest);
  if(away>out->far) out->far=away;
  if(away>90) out->wide+=gunMsec;
  if(shotAt>=0 && away>out->afterShot) out->afterShot=away;
  if(shotAt>=0 && (elapsed-shotAt-gunMsec)*MOVE_BLEND_SPEED>=1) CHECK(move->weight==0);
  if(out->cross<0 && (QuatDot4(q,rest)<0)!=(side<0)) out->cross=elapsed;
  GunBarrel(q,barrel);
  away=DotProduct(barrel,home); away=away>=1 ? 0 : acosf(away)*180/M_PI;
  if(away>out->stray) out->stray=away;
  if(shoot>=0 && shotAt<0 && elapsed>=shoot) {
   /* the trigger: the gun is ready, so it fires on this command, and the shot takes the picture */
   CHECK(flowPs.weaponstate==WEAPON_READY && move->fit==MOVE_FIT_FORCED_IDLE);
   shotAt=elapsed; out->shotFar=JointTurn(q,rest);
   flow.cmd.buttons=BUTTON_ATTACK; GunStep(); flow.cmd.buttons=0;
   CHECK(flowPs.weaponstate==WEAPON_FIRING && move->fit==MOVE_FIT_NONE && move->targetWeight==0);
   CHECK(cg_weapLayers[LAYER_BASE].clip==WANIM_FIRE && cg_returnTime==RETURN_BLEND_MSEC);
  } else {
   GunStep();
   if(way==GUN_SPRINT_ON && elapsed==gunMsec) {
    /* the sprint takes the ready gun on the next command, and the picture with it */
    CHECK(flowPs.weaponstate==WEAPON_SPRINT_IN && move->fit==MOVE_FIT_NONE && move->weight==0);
   }
  }
  time+=gunMsec*dir;
 }
 CHECK(move->fit==MOVE_FIT_NONE && move->weight==0);
 /* The turn was followed from the side the clip stored the gun on. A turn that
  * ends on the other side has passed half a turn from rest once more than it
  * has come back through it: the gun went all the way round. (One that goes
  * past it following the clip, and comes back the way it went, has not.) */
 out->round=(QuatDot4(q,rest)<0)!=(side<0);
 if(way!=GUN_SPRINT_ON && shoot<0) {
  CHECK(flowPs.weaponstate==WEAPON_READY);
  CHECK(JointTurn(q,rest)<1);	/* home, but for idle's breathing */
 }
}
/* POSE_GUN_TURNS=1 prints what TestGunTracks measured, for tuning draw.json. */
static void GunPrint(const char *when,qboolean first,const gunTurn_t *turn) {
 if(!getenv("POSE_GUN_TURNS")) return;
 printf("%2dms commands, %s draw, %-24s %5.1f from rest, turned %5.1f, furthest %5.1f, barrel %5.1f off its line, on screen after %3dms, off it again %2dms, ",
  gunMsec,first ? "first" : "later",when,turn->apart,turn->turned,turn->far,turn->stray,turn->unseen,turn->gone);
 if(turn->round) printf("past the half turn %dms after ready, %dms over a quarter turn from rest\n",turn->cross,turn->wide);
 else printf("the short way\n");
}
static void TestGunTracks(void) {
 static const int rates[]={8,16,33};
 weapAnimDef_t *def=&bg_weapAnimDefs[WP_SHOTGUN];
 const float *rest;
 gunTurn_t turn,soonest,early,mid,late;
 float kick=0;
 int r,way,first,clip,f,j,crossed[WANIM_COUNT];
 /* The data. The config says the clips are continuous tracks, and they are.
  * Every clip's first key stores every joint on idle's side, and so does every
  * later key of every clip a forced idle can take (a reload is never one: a
  * joint may wind on past the half turn in it), but the gun's own joint in
  * three: the pullout swings the gun over the shoulder, through more than half
  * a turn in all, so the raise and the first raise pass to the far side of idle
  * early on, stay there and end there, in idle's hold written the other way;
  * and the drop, which swings it back over, passes as it ends. No arm joint is
  * ever past the half turn: what a forced idle takes round is the gun alone. */
 CHECK(def->tracks && !bg_weapAnimDefs[WP_M40A3].tracks);
 LoadAuthoredPoses(SPAS_MODEL);
 rest=authored[def->clips[WANIM_IDLE].firstFrame].joints[GUN_JOINT].rotate;
 for(clip=0;clip<WANIM_COUNT;clip++) {
  const weapAnimClip_t *c=&def->clips[clip];
  qboolean swung=clip==WANIM_RAISE || clip==WANIM_FIRST_RAISE || clip==WANIM_DROP;
  crossed[clip]=-1;
  for(f=c->firstFrame;f<c->firstFrame+c->numFrames;f++) for(j=0;j<authored[0].numJoints;j++) {
   float side=QuatDot4(authored[f].joints[j].rotate,authored[def->clips[WANIM_IDLE].firstFrame].joints[j].rotate);
   if(f>c->firstFrame) CHECK(QuatDot4(authored[f].joints[j].rotate,authored[f-1].joints[j].rotate)>0);
   if(f==c->firstFrame || CG_WeapAnim_Retainable(clip)) {
    qboolean far=swung && j==GUN_JOINT && f>c->firstFrame && (crossed[clip]>=0 || side<=0);
    if((side<=0) != far)
     fprintf(stderr,"gun tracks: clip %d joint %d frame %d is on the %s side of idle\n",clip,j,f,side<=0 ? "far" : "near");
    CHECK((side<=0) == far);
    if(far && crossed[clip]<0) crossed[clip]=f-c->firstFrame;
   }
   /* how far the shot kicks the gun */
   if(j==GUN_JOINT && clip==WANIM_FIRE && JointTurn(authored[f].joints[j].rotate,rest)>kick) kick=JointTurn(authored[f].joints[j].rotate,rest);
  }
  /* where it passes: in the first quarter of a raise, in the last eighth of the drop */
  if(clip==WANIM_RAISE || clip==WANIM_FIRST_RAISE) CHECK(crossed[clip]>0 && crossed[clip]<c->numFrames/4);
  else if(clip==WANIM_DROP) CHECK(crossed[clip]>c->numFrames*7/8);
  else CHECK(crossed[clip]<0);
 }
 /* the model's last joint is the muzzle's, on the gun's own: at rest it is in view */
 CHECK(GunInView(&authored[def->clips[WANIM_IDLE].firstFrame]));
 /* the raise ends at rest, on the far side: idle's hold written the other way */
 f=def->clips[WANIM_RAISE].firstFrame+def->clips[WANIM_RAISE].numFrames-1;
 CHECK(JointTurn(authored[f].joints[GUN_JOINT].rotate,rest)<.5f && QuatDot4(authored[f].joints[GUN_JOINT].rotate,rest)<0);
 /* and starts more than a quarter turn from it, on idle's side */
 f=def->clips[WANIM_RAISE].firstFrame;
 CHECK(JointTurn(authored[f].joints[GUN_JOINT].rotate,rest)>90 && QuatDot4(authored[f].joints[GUN_JOINT].rotate,rest)>0);
 /* a raise a sixth of the way from its end is over before idle has half the weight */
 CHECK(BG_WeaponRaiseTime(WP_SHOTGUN)/6<FORCE_IDLE_MS/2);
 nativePose=qtrue;
 for(r=0;r<ARRAY_LEN(rates);r++) {
  gunMsec=rates[r];
  /* The owner's inputs, on the first draw and on any later one: at once, a
   * sixth of the way up, half way and five sixths. */
  for(first=0;first<2;first++) {
   GunYY(GUN_STICK_UP,first,0,0,-1,&soonest);
   GunYY(GUN_STICK_UP,first,1,0,-1,&early);
   GunYY(GUN_STICK_UP,first,3,0,-1,&mid);
   GunYY(GUN_STICK_UP,first,5,0,-1,&late);
   clip=first ? WANIM_FIRST_RAISE : WANIM_RAISE;
   CHECK(soonest.clip==clip && early.clip==clip && mid.clip==clip && late.clip==clip);
   GunPrint("at once:",first,&soonest); GunPrint("a sixth of the way up:",first,&early);
   GunPrint("half way up:",first,&mid); GunPrint("five sixths up:",first,&late);
   /* A sixth of the way up the gun is past the half turn of its swing, coming
    * over the shoulder, and the raise stores it on the far side: it goes
    * round, the rest of a full turn at the least. It hangs where it is while
    * the raise still has the weight, then whips over, further from rest than
    * it began, for more than a frame. (It passes below the view for a few
    * frames on the way, which MW2's own does not: the pack holds the gun
    * nearer the eye than MW2 does. An open gap, not asked here:
    * dev/MW2_VIEWMODEL_ANIM.md, "Where the gun is held".) */
   CHECK(early.round && early.turned>360-early.apart-1 && early.far>early.apart+30);
   CHECK(early.wide>=2*gunMsec && early.stray>45);
   /* Done at once the swing has not reached the half turn, or is at it: the
    * gun is behind the shoulder, all but upside down, and off the screen.
    * Whichever way it then goes is half a turn. */
   CHECK(soonest.apart>150 && soonest.apart>early.apart && soonest.far>165 && soonest.unseen>0);
   /* The later, the less of it. Half way up the gun is level and all but
    * home, still stored on the far side: the whole turn is made in the few
    * milliseconds the two weights are level, a frame at the most, and nothing
    * of the gun leaves the screen. */
   CHECK(early.wide>mid.wide && mid.wide>=late.wide && early.stray>mid.stray);
   CHECK(mid.apart<60 && mid.wide<=gunMsec && mid.unseen==0 && mid.gone==0);
   /* Late in the raise the raise is over before idle has half the weight, and
    * it ends in idle's hold: nothing turns. */
   CHECK(late.apart<5 && late.far<5 && !late.round && late.unseen==0 && late.gone==0);
  }
  /* Left longer before the second Y, the raise has come further up: less of a turn. */
  GunYY(GUN_STICK_UP,qfalse,1,BG_WeaponRaiseTime(WP_SHOTGUN)/6,-1,&turn);
  CHECK(turn.wide<early.wide && turn.stray<early.stray && turn.apart<early.apart);
  GunPrint("a slower second Y:",qfalse,&turn);
  /* The sprint ended by a fresh press is the same turn, two commands later. */
  GunYY(GUN_PRESS_AGAIN,qfalse,1,0,-1,&turn);
  CHECK(turn.clip==WANIM_RAISE && turn.round && turn.turned>360-turn.apart-1 && turn.apart<early.apart);
  GunPrint("a fresh sprint press:",qfalse,&turn);
  /* Every other way to a forced idle goes the short way: the gun comes home
   * the way it went, and is never further from rest than its clip has it. */
  for(way=GUN_SPRINT_ON;way<GUN_WAYS;way++) {
   static const char *names[]={"the sprint still on:","no sprint:","the sprint after Y:","from rest:","out of the carry:"};
   GunYY(way,qfalse,1,0,-1,&turn);
   CHECK(turn.clip==(way==GUN_AT_REST ? WANIM_DROP : way==GUN_CARRY ? WANIM_SPRINT_LOOP : WANIM_RAISE));
   if(turn.round) fprintf(stderr,"gun turn: way %d went round at %dms commands (far %.1f)\n",way,gunMsec,turn.far);
   CHECK(!turn.round);
   GunPrint(names[way-GUN_SPRINT_ON],qfalse,&turn);
  }
  /* A shot. The gun is ready, so it fires on the trigger's command, and the
   * shot takes the picture: pressed before the gun has passed the half turn,
   * the turn is not made; pressed on the frame it has, what is left of it is
   * not. Either way the gun is never again as far from rest as when the
   * trigger was pressed, and the fire clip is alone on screen once the move
   * layer's crossfade is over. */
  GunYY(GUN_STICK_UP,qfalse,1,0,early.cross/2,&turn);
  CHECK(!turn.round && turn.cross<0 && turn.shotFar>kick && turn.afterShot<turn.shotFar);
  GunPrint("a shot before the turn:",qfalse,&turn);
  GunYY(GUN_STICK_UP,qfalse,1,0,early.cross,&turn);
  CHECK(turn.round && turn.cross==early.cross && turn.shotFar>kick && turn.afterShot<turn.shotFar);
  GunPrint("a shot in the turn:",qfalse,&turn);
  /* A model whose config does not say its clips are tracks is mixed the short
   * way whatever it stores: the same inputs, and the gun does not go round. */
  def->tracks=qfalse;
  GunYY(GUN_STICK_UP,qfalse,1,0,-1,&turn);
  def->tracks=qtrue;
  CHECK(turn.clip==WANIM_RAISE && !turn.round && turn.cross<0);
 }
 /* The public bind's own buttons, at the 17ms of the 57 a second it was written
  * for: its sprint a moment into the raise, its Y in that sprint, and its Y
  * back on the command it lets go of the stick. The sprint ends on that command
  * and the holster is taken back on it, a quarter of the way up the raise: the
  * gun has come over the top and is on its way down, about to come on to the
  * screen. It goes round, the rest of a full turn, in sight for more than a
  * frame of it, and once it is on the screen it does not leave it. */
 gunMsec=MACRO_MSEC;
 GunMacro();
 for(first=0;first<2;first++) {
  GunYY(GUN_MACRO,first,0,0,-1,&turn);
  CHECK(turn.clip==(first ? WANIM_FIRST_RAISE : WANIM_RAISE));
  CHECK(turn.round && turn.turned>360-turn.apart-1 && turn.far>turn.apart+30);
  CHECK(turn.apart>60 && turn.apart<120 && turn.wide>=3*MACRO_MSEC && turn.gone==0 && turn.unseen<=6*MACRO_MSEC);
  GunPrint("the public bind:",first,&turn);
 }
 nativePose=qfalse;
}

int main(void) {
 playerState_t ps;
 const int states[]={WEAPON_READY,WEAPON_FIRING,WEAPON_BOLTING};
 int i,clip;
 weapAnimDef_t *def;
 CG_WeapAnim_Init();
 CG_WeapAnim_RegisterClips(WP_SHOTGUN,1,"assets/baseq3/models/weapons2/spas12/view.cfg");
 def=&bg_weapAnimDefs[WP_SHOTGUN];
 CHECK(CG_WeapAnim_ClipLength(def,WANIM_RAISE)>0);
 /* The clip table and the gameplay timers are the same numbers: a mismatch is
  * a time-warped, jittery draw or holster. */
 CHECK(fabs(CG_WeapAnim_ClipLength(def,WANIM_RAISE)-BG_WeaponRaiseTime(WP_SHOTGUN))<.5f);
 CHECK(fabs(CG_WeapAnim_ClipLength(def,WANIM_DROP)-BG_WeaponDropTime(WP_SHOTGUN))<.5f);
 for(clip=WANIM_RAISE;clip<=WANIM_DROP;clip++) for(i=0;i<ARRAY_LEN(states);i++) {
  Ready(&ps,WP_SHOTGUN); ps.weaponstate=states[i];
  cg_weapLayers[LAYER_MOVE].clip=clip;
  cg_weapLayers[LAYER_MOVE].weight=1;
  cg_weapLayers[LAYER_MOVE].time=0;
  CHECK(CG_WeapAnim_TransitionBusy(def,&cg_weapLayers[LAYER_MOVE]));
  CG_WeapAnim_UpdateLayers(def,&ps,1);
  CHECK(cg_weapLayers[LAYER_MOVE].targetWeight==0);
  CHECK(cg_weapLayers[LAYER_MOVE].weight<1);
  CHECK(cg_weapLayers[LAYER_BASE].clip==(i ? WANIM_FIRE : WANIM_IDLE));
 }
 TestSprint(def,WP_SHOTGUN);
 TestOwnership(def); TestExclusions(def); TestRelease(def); TestContext(def);
 TestFirstDraw(def,WP_SHOTGUN);
 TestReloadPerk(def,WP_SHOTGUN);
 TestFlow(def); TestCutIn(def); TestKnifePicture(def,0); TestKnifePicture(def,BG_MELEE_RANGE+34); TestKeptHolster(def);
 TestLadderKeepsDrop(def,WP_SHOTGUN); TestRetainedKeptHolster(); TestSnapshotRestamp(def);
 TestLadderHeldPicture(def,WP_SHOTGUN);
 TestShortDropKept();
 TestSprintFlow(def);
 TestSprintAfterTheCycle(WP_SHOTGUN);
 TestShotPictureAcrossReady(WP_SHOTGUN);
 TestDryFirePicture(WP_SHOTGUN);
 TestForcedIdlePicture(def,WP_SHOTGUN,"assets/baseq3/models/weapons2/spas12/view.iqm");
 TestForcedIdleFromUnmovedEntry(def,WP_SHOTGUN,"assets/baseq3/models/weapons2/spas12/view.iqm");
 TestLoopWrapIsFinished(def,WP_SHOTGUN);
 TestRaiseKeptThroughSprintHolster(def,WP_SHOTGUN,"assets/baseq3/models/weapons2/spas12/view.iqm");
 TestSprintReentry(def);
 TestSprintWithHolster(def,WP_SHOTGUN,"assets/baseq3/models/weapons2/spas12/view.iqm");
 TestPictureContinuity(def,WP_SHOTGUN,"assets/baseq3/models/weapons2/spas12/view.iqm");
 TestActionHandoff(WP_SHOTGUN);
 TestKnifePullPicture();
 CG_WeapAnim_RegisterClips(WP_M40A3,2,"assets/baseq3/models/weapons2/m40a3/view.cfg");
 def=&bg_weapAnimDefs[WP_M40A3];
 TestLadderKeepsDrop(def,WP_M40A3);
 TestLadderHeldPicture(def,WP_M40A3);
 TestSprint(def,WP_M40A3); TestFirstDraw(def,WP_M40A3);
 TestForcedIdlePicture(def,WP_M40A3,"assets/baseq3/models/weapons2/m40a3/view.iqm");
 TestForcedIdleFromUnmovedEntry(def,WP_M40A3,"assets/baseq3/models/weapons2/m40a3/view.iqm");
 TestLoopWrapIsFinished(def,WP_M40A3);
 TestRaiseKeptThroughSprintHolster(def,WP_M40A3,"assets/baseq3/models/weapons2/m40a3/view.iqm");
 TestSprintWithHolster(def,WP_M40A3,"assets/baseq3/models/weapons2/m40a3/view.iqm");
 TestReloadPerk(def,WP_M40A3);
 TestOwnership(def); TestExclusions(def);
 TestPictureContinuity(def,WP_M40A3,"assets/baseq3/models/weapons2/m40a3/view.iqm");
 TestActionHandoff(WP_M40A3);
 TestSprintAfterTheCycle(WP_M40A3);
 TestShotPictureAcrossReady(WP_M40A3);
 TestDryFirePicture(WP_M40A3);
 TestModeSwitchPicture();
 TestSFPicture();
 TestKnifeTracks();
 TestGunTracks();
 printf("PASS: %d weapon presentation ownership checks\n",checks); return 0;
}
