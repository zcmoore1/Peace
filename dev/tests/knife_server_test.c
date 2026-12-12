/* MW2's knife hit through the real server: the real ClientThink (g_active.c),
 * so the real Pmove runs each command and ClientEvents sends the knife's
 * EV_FIRE_WEAPON to the real FireWeapon (g_weapon.c), whose G_MeleeTrace and
 * Weapon_Knife are MW2's MeleeTrace (iw4x 0x5FC8A0) and MeleeHit (0x5FCCF0),
 * and the real G_Damage (g_combat.c), wrapped by the linker so the test sees
 * every call the knife makes. Covered: the nine rays' reach, BG_MELEE_RANGE
 * ahead of the eye and from BG_MELEE_TRACE_BACK behind it; the square at
 * their end, per side and at a corner; a player found by any ray taken in ray
 * order, over a nearer wall or thing and over a nearer player found later;
 * the nearest of everything else, a later ray winning a tie; a noimpact
 * surface and a ray's end as misses; corpses passed (Peace's rule); the damage
 * (BG_MELEE_DAMAGE + rand() % BG_MELEE_DAMAGE_RANDOM, every value, times
 * the quad), its direction (forward + (0, 0, 0.25), not normalised), its
 * means of death and the blood; the bullet-only hit volumes (owner's
 * decision): a prone player's legs behind the box and a player whose eye is
 * still above the box on a downward leg; the Tactical Insertion (MW2's
 * script-model contents, unverified: knifeable); and through real presses,
 * the hit on the knife's delay command at 8, 16 and 33ms, a lunge's hit from
 * the moved origin and the same press with no lunge out of reach. Every
 * geometry number comes from the BG_MELEE_* constants and the boxes pmove
 * left (BG_PlayerBox); every wait is for a state or a table time. The world
 * is a floor at z = 0, a list of boxes and the linked entities. */
#include "../../code/game/g_local.h"
static int checks;
static usercmd_t nextCmd;
void trap_GetUsercmd(int n,usercmd_t *cmd) { (void)n; *cmd=nextCmd; }
void trap_Cvar_Set(const char *name,const char *value) { (void)name;(void)value; }
void trap_Cvar_Update(vmCvar_t *c) { (void)c; }
void BotTestSolid(vec3_t o) { (void)o; }
qboolean G_SNDClientThink(gentity_t *e,usercmd_t *c) { (void)e;(void)c; return qfalse; }
qboolean G_SNDClientEndFrame(gentity_t *e) { (void)e; return qfalse; }
qboolean G_SNDFrozen(gentity_t *e) { (void)e; return qfalse; }
qboolean G_SNDCanRespawn(void) { return qtrue; }
void Cmd_Kill_f(gentity_t *ent);	/* g_cmds.c's, which g_local.h does not declare */
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); exit(1); } } while(0)
#define NEAR(a,b) (fabs((a)-(b))<0.01f)
level_locals_t level;
gentity_t g_entities[MAX_GENTITIES];
#define CLIENTS 3
static gclient_t cl[CLIENTS];
vmCvar_t g_gametype, g_weaponRespawn, g_weaponTeamRespawn, g_smoothClients, g_friendlyFire, g_debugDamage,
 g_knockback, g_inactivity, g_quadfactor, g_forcerespawn, g_teamForceBalance, g_maxGameClients, g_dmflags,
 g_blood, g_cheats, g_teamAutoJoin, g_singlePlayer, g_doWarmup, g_warmup, g_motd, g_synchronousClients,
 g_speed, g_gravity, g_allowVote, g_restarted, g_logfile, pmove_fixed, pmove_msec, g_filterBan, g_password,
 g_needpass, g_maxclients, g_timelimit, g_fraglimit, g_capturelimit, g_obeliskHealth, g_obeliskRegenPeriod,
 g_obeliskRegenAmount, g_obeliskRespawnDelay, g_cubeTimeout, g_redteam, g_blueteam, g_enableDust,
 g_enableBreath, g_proxMineTimeout, g_rankings, g_listEntity, g_banIPs, g_dedicated, g_debugMove,
 g_debugAlloc, g_weaponDebug, g_inactivityWarning;
void QDECL Com_Printf(const char *fmt,...) { (void)fmt; }
void QDECL Com_Error(int code,const char *fmt,...) { va_list a; (void)code; va_start(a,fmt); vfprintf(stderr,fmt,a); va_end(a); abort(); }
void QDECL G_Error(const char *fmt,...) { va_list a; va_start(a,fmt); vfprintf(stderr,fmt,a); va_end(a); abort(); }
void QDECL G_Printf(const char *fmt,...) { (void)fmt; }
void QDECL G_LogPrintf(const char *fmt,...) { (void)fmt; }

/* ---- every G_Damage the game code calls (the knife's, from g_weapon.c) ---- */
typedef struct { int targ, inflictor, attacker, damage, dflags, mod; qboolean hasDir; vec3_t dir, point; } hit_t;
#define MAX_HITS 16
static hit_t hits[MAX_HITS];
static int hitCount;
void __real_G_Damage(gentity_t *targ,gentity_t *inflictor,gentity_t *attacker,vec3_t dir,vec3_t point,int damage,int dflags,int mod);
void __wrap_G_Damage(gentity_t *targ,gentity_t *inflictor,gentity_t *attacker,vec3_t dir,vec3_t point,int damage,int dflags,int mod) {
 if(hitCount<MAX_HITS) {
  hit_t *h=&hits[hitCount];
  memset(h,0,sizeof(*h));
  h->targ=targ->s.number; h->inflictor=inflictor ? inflictor->s.number : -1; h->attacker=attacker ? attacker->s.number : -1;
  h->damage=damage; h->dflags=dflags; h->mod=mod; h->hasDir=dir!=NULL;
  if(dir) VectorCopy(dir,h->dir);	/* as passed: G_Damage normalises it in place */
  if(point) VectorCopy(point,h->point);
 }
 hitCount++;
 __real_G_Damage(targ,inflictor,attacker,dir,point,damage,dflags,mod);
}

/* ---- the world: a floor at z = 0, boxes, and the linked entities ---- */
#define MAX_WORLD_BOXES 8
static vec3_t worldLo[MAX_WORLD_BOXES], worldHi[MAX_WORLD_BOXES];
static int worldSurface[MAX_WORLD_BOXES], worldBoxes;
/* a box (mins/maxs) swept from s to e against [lo, hi]: the Minkowski box against the segment */
static void Sweep(trace_t *t,const vec3_t s,const vec3_t e,const vec3_t mins,const vec3_t maxs,
 const vec3_t lo,const vec3_t hi,int num,int contents,int surface) {
 float enter=-1,leave=1; vec3_t normal={0,0,0},a,b; int k; qboolean inside=qtrue;
 for(k=0;k<3;k++) { a[k]=lo[k]-maxs[k]; b[k]=hi[k]-mins[k]; if(!(s[k]>a[k] && s[k]<b[k])) inside=qfalse; }
 if(inside) {
  if(t->fraction>0 || !t->startsolid) {
   t->startsolid=qtrue; t->fraction=0; t->entityNum=num; t->contents=contents; t->surfaceFlags=surface; VectorClear(t->plane.normal);
   t->allsolid=e[0]>a[0] && e[0]<b[0] && e[1]>a[1] && e[1]<b[1] && e[2]>a[2] && e[2]<b[2];
  }
  return;
 }
 for(k=0;k<3;k++) {
  float d=e[k]-s[k], t0, t1, side=-1;
  if(d==0) { if(s[k]<=a[k] || s[k]>=b[k]) return; continue; }
  t0=(a[k]-s[k])/d; t1=(b[k]-s[k])/d;
  if(t0>t1) { float x=t0; t0=t1; t1=x; side=1; }
  if(t0>enter) { enter=t0; VectorClear(normal); normal[k]=side; }
  if(t1<leave) leave=t1;
  if(enter>=leave) return;
 }
 if(enter<0 || enter>1) return;
 if(enter<t->fraction) {
  t->fraction=enter; VectorCopy(normal,t->plane.normal); t->entityNum=num; t->contents=contents; t->surfaceFlags=surface;
 }
}
void trap_Trace(trace_t *t,const vec3_t start,const vec3_t mins,const vec3_t maxs,const vec3_t end,int pass,int mask) {
 static const vec3_t zero={0,0,0};
 vec3_t floorLo={-100000,-100000,-100000}, floorHi={100000,100000,0};
 int i, passOwner=-1;
 if(!mins) mins=zero;
 if(!maxs) maxs=zero;
 memset(t,0,sizeof(*t)); t->fraction=1; t->entityNum=ENTITYNUM_NONE;
 if(mask&(CONTENTS_SOLID|CONTENTS_PLAYERCLIP)) {
  Sweep(t,start,end,mins,maxs,floorLo,floorHi,ENTITYNUM_WORLD,CONTENTS_SOLID,0);
  for(i=0;i<worldBoxes;i++) Sweep(t,start,end,mins,maxs,worldLo[i],worldHi[i],ENTITYNUM_WORLD,CONTENTS_SOLID,worldSurface[i]);
 }
 if(pass!=ENTITYNUM_NONE && g_entities[pass].r.ownerNum!=ENTITYNUM_NONE) passOwner=g_entities[pass].r.ownerNum;
 for(i=0;i<level.num_entities;i++) {
  gentity_t *e=&g_entities[i]; vec3_t lo,hi;
  if(!e->inuse || !e->r.linked || !(e->r.contents&mask)) continue;
  if(pass!=ENTITYNUM_NONE && (i==pass || e->r.ownerNum==pass || e->r.ownerNum==passOwner)) continue;
  VectorAdd(e->r.currentOrigin,e->r.mins,lo); VectorAdd(e->r.currentOrigin,e->r.maxs,hi);
  Sweep(t,start,end,mins,maxs,lo,hi,i,e->r.contents,0);
 }
 for(i=0;i<3;i++) t->endpos[i]=start[i]+t->fraction*(end[i]-start[i]);
}
void trap_LinkEntity(gentity_t *e) {
 e->r.linked=qtrue; VectorAdd(e->r.currentOrigin,e->r.mins,e->r.absmin); VectorAdd(e->r.currentOrigin,e->r.maxs,e->r.absmax);
}
void trap_UnlinkEntity(gentity_t *e) { e->r.linked=qfalse; }
static qboolean Overlap(const vec3_t mins,const vec3_t maxs,const gentity_t *e) {
 int k;
 for(k=0;k<3;k++) if(mins[k]>e->r.absmax[k] || maxs[k]<e->r.absmin[k]) return qfalse;
 return qtrue;
}
int trap_EntitiesInBox(const vec3_t mins,const vec3_t maxs,int *list,int maxcount) {
 int i,n=0;
 for(i=0;i<level.num_entities && n<maxcount;i++)
  if(g_entities[i].inuse && g_entities[i].r.linked && Overlap(mins,maxs,&g_entities[i])) list[n++]=i;
 return n;
}
qboolean trap_EntityContact(const vec3_t mins,const vec3_t maxs,const gentity_t *e) { return Overlap(mins,maxs,e); }
int trap_PointContents(const vec3_t p,int pass) { (void)pass; return p[2]<0 ? CONTENTS_SOLID : 0; }

/* ---- the rest of the engine and modules these files call ---- */
void trap_GetUserinfo(int n,char *b,int s) { (void)n; if(s>0) b[0]=0; }
void trap_SetUserinfo(int n,const char *b) { (void)n;(void)b; }
void trap_SetConfigstring(int n,const char *s) { (void)n;(void)s; }
void trap_GetConfigstring(int n,char *b,int s) { (void)n; if(s>0) b[0]=0; }
void trap_SendServerCommand(int n,const char *s) { (void)n;(void)s; }
void trap_LocateGameData(gentity_t *g,int n,int s,playerState_t *c,int cs) { (void)g;(void)n;(void)s;(void)c;(void)cs; }
void trap_SnapVector(float *v) { v[0]=rintf(v[0]); v[1]=rintf(v[1]); v[2]=rintf(v[2]); }
void trap_DropClient(int n,const char *r) { (void)n;(void)r; }
void trap_SendConsoleCommand(int when,const char *t) { (void)when;(void)t; }
int trap_BotAllocateClient(void) { return -1; }
void trap_BotFreeClient(int n) { (void)n; }
qboolean G_SNDWaitForRound(gentity_t *e) { (void)e; return qfalse; }
void G_SNDClientSpawned(gentity_t *e) { (void)e; }
void G_SNDClientDied(gentity_t *e) { (void)e; }
qboolean G_SNDCanDamage(gentity_t *e) { (void)e; return qtrue; }
qboolean G_SNDUsable(gentity_t *e) { (void)e; return qfalse; }
qboolean G_SNDUse(gentity_t *e,usercmd_t *c) { (void)e;(void)c; return qfalse; }
team_t G_SNDSpawnTeam(team_t t) { return t; }
void G_SNDPlayerKilled(gentity_t *v,gentity_t *a) { (void)v;(void)a; }
void G_SNDRecordKill(gentity_t *v,gentity_t *a) { (void)v;(void)a; }
#ifdef MISSIONPACK
qboolean CheckObeliskAttack(gentity_t *o,gentity_t *a) { (void)o;(void)a; return qfalse; }
gentity_t *neutralObelisk;
void DropPortalSource(gentity_t *e) { (void)e; }
void DropPortalDestination(gentity_t *e) { (void)e; }
#endif
/* g_team.c's, as it is */
qboolean OnSameTeam(gentity_t *a,gentity_t *b) {
 return a->client && b->client && g_gametype.integer>=GT_TEAM && a->client->sess.sessionTeam==b->client->sess.sessionTeam;
}
static vec3_t ctfSpot={600,600,33};
gentity_t *SelectCTFSpawnPoint(team_t team,int state,vec3_t origin,vec3_t angles,qboolean bot) {
 (void)team;(void)state;(void)bot; VectorCopy(ctfSpot,origin); VectorSet(angles,0,180,0); return NULL;
}
void MoveClientToIntermission(gentity_t *e) { (void)e; }
void FindIntermissionPoint(void) { }
void CalculateRanks(void) { }
/* player_die's final killcam: nothing here reaches a score limit */
int trap_ReplayStart(int killer,int from,int to,int begin) { (void)killer;(void)from;(void)to;(void)begin; abort(); return 0; }
int BotAIShutdownClient(int n,qboolean r) { (void)n;(void)r; return 0; }
void G_RemoveQueuedBotBegin(int n) { (void)n; }
void BotTestAAS(vec3_t o) { (void)o; }
void G_CheckBotSpawn(void) { }
qboolean G_FilterPacket(char *from) { (void)from; return qfalse; }
qboolean G_BotConnect(int n,qboolean restart) { (void)n;(void)restart; return qtrue; }
void G_InitSessionData(gclient_t *c,char *u) { (void)c;(void)u; }
void G_ReadSessionData(gclient_t *c) { (void)c; }
void G_WriteClientSessionData(gclient_t *c) { (void)c; }
void Team_CheckHurtCarrier(gentity_t *t,gentity_t *a) { (void)t;(void)a; }
void Team_FragBonuses(gentity_t *t,gentity_t *i,gentity_t *a) { (void)t;(void)i;(void)a; }
void Team_ReturnFlag(int team) { (void)team; }
void Team_CheckDroppedItem(gentity_t *e) { (void)e; }
void Team_DroppedFlagThink(gentity_t *e) { (void)e; }
int Pickup_Team(gentity_t *e,gentity_t *o) { (void)e;(void)o; return 1; }
void SetLeader(int team,int client) { (void)team;(void)client; }
void CheckTeamLeader(int team) { (void)team; }
void AddTournamentQueue(gclient_t *c) { (void)c; }
void Touch_DoorTrigger(gentity_t *e,gentity_t *o,trace_t *t) { (void)e;(void)o;(void)t; }
void TeleportPlayer(gentity_t *e,vec3_t o,vec3_t a) { (void)e;(void)o;(void)a; }
void G_RunThink(gentity_t *e) {
 if(e->nextthink<=0 || e->nextthink>level.time) return;
 e->nextthink=0; if(e->think) e->think(e);
}

/* ---- the fixture: a shooter, a target and a third player, all real clients ---- */
#define SHOOTER 0
#define TARGET 1
#define THIRD 2
static int cmdMsec=8;
static usercmd_t cmds[CLIENTS];
static gentity_t *Ent(int n) { return &g_entities[n]; }
static void Link(gentity_t *e) {
 VectorCopy(e->client->ps.origin,e->r.currentOrigin); VectorCopy(e->client->ps.origin,e->s.pos.trBase); trap_LinkEntity(e);
}
static void PlaceZ(int n,float x,float y,float z) {
 VectorSet(cl[n].ps.origin,x,y,z); cl[n].ps.groundEntityNum=ENTITYNUM_WORLD; Link(Ent(n));
}
static void Place(int n,float x,float y) { PlaceZ(n,x,y,-MINS_Z+0.125f); }
static void Reset(void) {
 int i;
 memset(&level,0,sizeof(level)); memset(g_entities,0,sizeof(g_entities)); memset(cl,0,sizeof(cl)); memset(cmds,0,sizeof(cmds));
 worldBoxes=0; hitCount=0;
 level.time=10000; level.previousTime=level.time-cmdMsec; level.num_entities=MAX_CLIENTS; level.maxclients=CLIENTS;
 level.clients=cl; level.gentities=g_entities;
 g_gametype.integer=GT_FFA; g_knockback.integer=1000; g_speed.value=BG_PLAYER_SPEED; g_gravity.value=DEFAULT_GRAVITY;
 g_quadfactor.value=3; pmove_msec.integer=8; pmove_fixed.integer=0;
 for(i=0;i<CLIENTS;i++) {
  gentity_t *e=Ent(i); bg_class_t c=*BG_Class(0);
  c.slot[0]=WP_MACHINEGUN; c.slot[1]=WP_SHOTGUN;
  CHECK(BG_ValidateClass(&c));
  e->client=&cl[i]; e->inuse=qtrue; e->s.number=i; e->s.eType=ET_PLAYER; e->classname="player"; e->r.ownerNum=ENTITYNUM_NONE;
  cl[i].ps.clientNum=i; cl[i].pers.connected=CON_CONNECTED; cl[i].pers.enterTime=100+i;
  cl[i].pers.selectedLoadout=c; cl[i].pers.maxHealth=100; cl[i].sess.sessionTeam=TEAM_FREE;
  BG_ApplyClass(&cl[i].ps,&c); cl[i].ps.stats[STAT_MAX_HEALTH]=100;
  BG_SpawnStance(&cl[i].ps);
  cl[i].ps.commandTime=level.time; cl[i].lastCmdTime=level.time; cl[i].useHold=ENTITYNUM_NONE;
  e->health=cl[i].ps.stats[STAT_HEALTH]=100; e->takedamage=qtrue; e->r.contents=CONTENTS_BODY; e->die=player_die;
  cl[i].ps.pm_type=PM_NORMAL; cl[i].ps.speed=BG_PLAYER_SPEED; cl[i].ps.gravity=DEFAULT_GRAVITY;
  BG_PlayerBox(&cl[i].ps,e->r.mins,e->r.maxs);
 }
 Place(SHOOTER,0,0); Place(TARGET,1000,0); Place(THIRD,-1000,1000);
 InitBodyQue();
}
/* one server frame: each client's command (its own buttons, view and stick) */
static void Frame(void) {
 int i;
 level.previousTime=level.time; level.time+=cmdMsec;
 for(i=0;i<CLIENTS;i++) { nextCmd=cmds[i]; nextCmd.serverTime=level.time; ClientThink(i); }
 for(i=0;i<CLIENTS;i++) ClientEndFrame(Ent(i));
}
static void Eye(int n,vec3_t eye) { VectorCopy(cl[n].ps.origin,eye); eye[2]+=cl[n].ps.viewheight; }
static void View(int n,float pitch,float yaw) { VectorSet(cl[n].ps.viewangles,pitch,yaw,0); }
/* the view straight at p from n's eye */
static void AimAt(int n,const vec3_t p) {
 vec3_t eye,d,f; Eye(n,eye); VectorSubtract(p,eye,d);
 View(n,-RAD2DEG(atan2(d[2],sqrt(d[0]*d[0]+d[1]*d[1]))),RAD2DEG(atan2(d[1],d[0])));
 AngleVectors(cl[n].ps.viewangles,f,NULL,NULL); VectorNormalize(d);
 CHECK(DotProduct(f,d)>0.99999f);
}
/* MW2's melee rays (0x73DB00), written out here apart from the code: each
 * ray's end on the square BG_MELEE_RANGE ahead, in BG_MELEE_WIDTH along the
 * view's right and BG_MELEE_HEIGHT along its up */
static const float rays[9][2] = { {0,0}, {0.5f,0}, {-0.5f,0}, {0,0.5f}, {0,-0.5f}, {1,1}, {-1,1}, {1,-1}, {-1,-1} };
static void Ray(int n,int i,vec3_t start,vec3_t end) {
 vec3_t eye,f,r,u; Eye(n,eye); AngleVectors(cl[n].ps.viewangles,f,r,u);
 VectorMA(eye,-BG_MELEE_TRACE_BACK,f,start);
 VectorMA(eye,BG_MELEE_RANGE,f,end); VectorMA(end,rays[i][0]*BG_MELEE_WIDTH,r,end); VectorMA(end,rays[i][1]*BG_MELEE_HEIGHT,u,end);
}
static void RayPoint(int n,int i,float f,vec3_t p) {
 vec3_t s,e; Ray(n,i,s,e); p[0]=s[0]+f*(e[0]-s[0]); p[1]=s[1]+f*(e[1]-s[1]); p[2]=s[2]+f*(e[2]-s[2]);
}
/* what ray i of n's knife meets against the engine's boxes alone */
static int RayBox(int n,int i,int mask,float *fraction) {
 trace_t tr; vec3_t s,e; Ray(n,i,s,e); trap_Trace(&tr,s,NULL,NULL,e,n,mask);
 if(fraction) *fraction=tr.fraction;
 return tr.fraction<1 ? tr.entityNum : ENTITYNUM_NONE;
}
static void WorldBox(const vec3_t lo,const vec3_t hi,int surface) {
 VectorCopy(lo,worldLo[worldBoxes]); VectorCopy(hi,worldHi[worldBoxes]); worldSurface[worldBoxes++]=surface;
}
/* a thing that takes damage and is no player: a box from lo to hi */
static gentity_t *Thing(const vec3_t lo,const vec3_t hi,int contents,qboolean takedamage) {
 gentity_t *e=G_Spawn(); int k;
 e->classname="thing"; e->s.eType=ET_GENERAL; e->r.contents=contents; e->takedamage=takedamage; e->health=1000000;
 for(k=0;k<3;k++) { e->r.currentOrigin[k]=0.5f*(lo[k]+hi[k]); e->r.mins[k]=lo[k]-e->r.currentOrigin[k]; e->r.maxs[k]=hi[k]-e->r.currentOrigin[k]; }
 VectorCopy(e->r.currentOrigin,e->s.pos.trBase); trap_LinkEntity(e);
 return e;
}
/* a small square thing across ray i of the shooter's, its near face at fraction f */
static gentity_t *ThingOnRay(int i,float f,qboolean takedamage) {
 vec3_t p,lo,hi; RayPoint(SHOOTER,i,f,p);
 VectorSet(lo,p[0],p[1]-0.5f,p[2]-0.5f); VectorSet(hi,p[0]+0.25f,p[1]+0.5f,p[2]+0.5f);	/* the view looks along +x */
 return Thing(lo,hi,CONTENTS_SOLID,takedamage);
}
/* the real FireWeapon on the shooter's knife hit, now: the entity damaged, or -1 */
static int Knife(void) {
 int i;
 for(i=MAX_CLIENTS;i<level.num_entities;i++)	/* last knife's blood, gone */
  if(g_entities[i].inuse && g_entities[i].freeAfterEvent) G_FreeEntity(&g_entities[i]);
 hitCount=0; Ent(SHOOTER)->s.weapon=WP_KNIFE;
 FireWeapon(Ent(SHOOTER));
 CHECK(hitCount<=1);	/* one hit at most */
 if(hitCount) CHECK(hits[0].inflictor==SHOOTER && hits[0].attacker==SHOOTER && hits[0].mod==MOD_GAUNTLET && !hits[0].dflags);
 return hitCount ? hits[0].targ : -1;
}
static int Blood(int target) {	/* the blood temp entities on target */
 int i,n=0;
 for(i=MAX_CLIENTS;i<level.num_entities;i++)
  if(g_entities[i].inuse && g_entities[i].s.eType==ET_EVENTS+EV_MISSILE_HIT && g_entities[i].s.otherEntityNum==target) n++;
 return n;
}
/* the target stands with its front face d ahead of the shooter's eye, along +x, y off the axis */
static void Facing(int n,float d,float y) {
 vec3_t eye; Eye(SHOOTER,eye);
 Place(n,eye[0]+d-Ent(n)->r.mins[0],y);
}

/* The reach: every ray ends BG_MELEE_RANGE ahead of the eye (the square is
 * across the view), so a player whose face is a quarter unit nearer is hit
 * and a quarter unit farther is not; and the rays start BG_MELEE_TRACE_BACK
 * behind the eye, so a thing between there and the eye is hit too. */
static void TestReach(void) {
 vec3_t eye,lo,hi;
 Reset(); View(SHOOTER,0,0); Eye(SHOOTER,eye);
 Facing(TARGET,BG_MELEE_RANGE-0.25f,0);
 CHECK(Knife()==TARGET && NEAR(hits[0].point[0],eye[0]+BG_MELEE_RANGE-0.25f));
 Facing(TARGET,BG_MELEE_RANGE+0.25f,0);
 CHECK(Knife()==-1);
 /* behind the eye: from the ray's start on */
 Place(TARGET,1000,0);
 VectorSet(lo,eye[0]-BG_MELEE_TRACE_BACK+0.25f,-20,eye[2]-20); VectorSet(hi,lo[0]+0.25f,20,eye[2]+20);
 { gentity_t *t=Thing(lo,hi,CONTENTS_SOLID,qtrue);
   CHECK(Knife()==t->s.number && NEAR(hits[0].point[0],lo[0]));
   G_FreeEntity(t); }
 VectorSet(hi,eye[0]-BG_MELEE_TRACE_BACK-0.25f,20,eye[2]+20); VectorSet(lo,hi[0]-0.25f,-20,eye[2]-20);
 { gentity_t *t=Thing(lo,hi,CONTENTS_SOLID,qtrue); CHECK(Knife()==-1); G_FreeEntity(t); }
}

/* The square at the rays' end, BG_MELEE_WIDTH to either side and
 * BG_MELEE_HEIGHT up and down, the corners its corners: a thing whose edge is
 * a unit inside it, just short of the end, is hit, a unit outside is not; on
 * each side, at a corner, and for a player to either side. */
static void TestSquare(void) {
 static const struct { float right, up; } sides[] = { {1,0}, {-1,0}, {0,1}, {0,-1}, {1,1}, {-1,-1} };
 vec3_t eye,f,r,u,lo,hi,a,b; int i, k, inside;
 float x=BG_MELEE_RANGE-0.5f, reach=(x+BG_MELEE_TRACE_BACK)/(BG_MELEE_RANGE+BG_MELEE_TRACE_BACK);	/* of the square, at x */
 CHECK(BG_MELEE_WIDTH*reach>BG_MELEE_WIDTH-1 && BG_MELEE_HEIGHT*reach>BG_MELEE_HEIGHT-1);
 for(i=0;i<ARRAY_LEN(sides);i++) for(inside=1;inside>=0;inside--) {
  float off=inside ? -1 : 1;
  Reset(); View(SHOOTER,0,0); Eye(SHOOTER,eye); AngleVectors(cl[SHOOTER].ps.viewangles,f,r,u);
  /* a slab from the square's edge plus off, outward 40, and 40 either way along the other axis */
  VectorMA(eye,x,f,a); VectorMA(eye,x+0.25f,f,b);
  for(k=1;k<3;k++) {
   float s=k==1 ? -sides[i].right : sides[i].up, size=k==1 ? BG_MELEE_WIDTH : BG_MELEE_HEIGHT;	/* right is -y */
   float e0=s ? s*(size+off) : -40, e1=s ? s*(size+off+40) : 40;
   lo[k]=eye[k]+(e0<e1 ? e0 : e1); hi[k]=eye[k]+(e0<e1 ? e1 : e0);
  }
  lo[0]=a[0]; hi[0]=b[0];
  { gentity_t *t=Thing(lo,hi,CONTENTS_SOLID,qtrue); CHECK((Knife()==t->s.number)==inside); G_FreeEntity(t); }
 }
 /* a player to either side, its box from BG_PlayerBox */
 for(i=-1;i<=1;i+=2) {
  Reset(); View(SHOOTER,0,0);
  Facing(TARGET,x,i*(BG_MELEE_WIDTH-1-Ent(TARGET)->r.mins[1]));
  CHECK(Knife()==TARGET);
  Facing(TARGET,x,i*(BG_MELEE_WIDTH+1-Ent(TARGET)->r.mins[1]));
  CHECK(Knife()==-1);
 }
}

/* A player found by any ray is the hit at once, in ray order: over a wall
 * (or a thing) nearer on the centre rays, and over a nearer player found
 * only by a later ray. */
static void TestPlayerFirst(void) {
 vec3_t eye,lo,hi; float wall, player; int i, pass;
 for(pass=0;pass<2;pass++) {
  gentity_t *thing=NULL;
  Reset(); View(SHOOTER,0,0); Eye(SHOOTER,eye);
  /* a post across the centre column, 20 ahead, as wide as the cross's rays there */
  VectorSet(lo,eye[0]+20,-3,0); VectorSet(hi,eye[0]+21,3,eye[2]+40);
  if(pass) thing=Thing(lo,hi,CONTENTS_SOLID,qtrue); else WorldBox(lo,hi,0);
  /* the target beside it, off to the left: only the left corner rays (6 and 8) find it */
  Facing(TARGET,50,PLAYER_WIDTH+5);
  for(i=0,wall=player=1;i<9;i++) {
   float fr; int e=RayBox(SHOOTER,i,MASK_MELEE,&fr);
   if(e==TARGET) { CHECK(i==6 || i==8); if(fr<player) player=fr; }
   else if(i<5) { CHECK(e==(pass ? thing->s.number : ENTITYNUM_WORLD)); if(fr<wall) wall=fr; }
  }
  CHECK(wall<player && player<1);
  CHECK(Knife()==TARGET);
 }
 /* two players: the third straight ahead at 60 (the centre ray, first), the
  * target off to the right and nearer, found only by the right corner rays */
 Reset(); View(SHOOTER,0,0);
 Facing(THIRD,60,0);
 Facing(TARGET,20,-(PLAYER_WIDTH+5));
 { float third, target; CHECK(RayBox(SHOOTER,0,MASK_MELEE,&third)==THIRD);
   CHECK(RayBox(SHOOTER,5,MASK_MELEE,&target)==TARGET && target<third);
   for(i=1;i<5;i++) CHECK(RayBox(SHOOTER,i,MASK_MELEE,NULL)!=TARGET); }
 CHECK(Knife()==THIRD);
}

/* Anything else: the nearest hit, whichever ray found it first; a later ray
 * wins a tie. */
static void TestNearest(void) {
 gentity_t *a, *b;
 Reset(); View(SHOOTER,0,0);
 a=ThingOnRay(1,0.5f,qtrue); b=ThingOnRay(3,0.75f,qtrue);	/* the earlier ray nearer */
 CHECK(Knife()==a->s.number);
 Reset(); View(SHOOTER,0,0);
 a=ThingOnRay(1,0.75f,qtrue); b=ThingOnRay(3,0.5f,qtrue);	/* the later ray nearer */
 CHECK(Knife()==b->s.number);
 /* rays 1 and 2 reach two things at one distance: ray 2's */
 Reset(); View(SHOOTER,0,0);
 a=ThingOnRay(1,0.9f,qtrue); b=ThingOnRay(2,0.9f,qtrue);
 { float fa, fb; CHECK(RayBox(SHOOTER,1,MASK_MELEE,&fa)==a->s.number && RayBox(SHOOTER,2,MASK_MELEE,&fb)==b->s.number && fa==fb); }
 CHECK(Knife()==b->s.number);
 /* the nearest is the world, which takes no damage: nothing is damaged */
 Reset(); View(SHOOTER,0,0);
 a=ThingOnRay(1,0.75f,qtrue);
 { vec3_t p,lo,hi; RayPoint(SHOOTER,0,0.5f,p);
   VectorSet(lo,p[0],p[1]-0.5f,p[2]-0.5f); VectorSet(hi,p[0]+0.25f,p[1]+0.5f,p[2]+0.5f); WorldBox(lo,hi,0); }
 CHECK(Knife()==-1);
 /* a thing that takes no damage is nearest: nothing is damaged */
 Reset(); View(SHOOTER,0,0);
 a=ThingOnRay(1,0.75f,qtrue); b=ThingOnRay(4,0.5f,qfalse);
 CHECK(Knife()==-1);
 (void)a; (void)b;
}

/* A ray that ends on a noimpact surface has missed: a nearer one does not
 * hide a thing another ray reaches, as a nearer plain wall does. */
static void TestNoImpact(void) {
 int surface;
 for(surface=0;surface<2;surface++) {
  gentity_t *t; vec3_t p,lo,hi;
  Reset(); View(SHOOTER,0,0);
  t=ThingOnRay(1,0.8f,qtrue);
  RayPoint(SHOOTER,0,0.3f,p);
  VectorSet(lo,p[0],p[1]-0.5f,p[2]-0.5f); VectorSet(hi,p[0]+0.25f,p[1]+0.5f,p[2]+0.5f);
  WorldBox(lo,hi,surface ? SURF_NOIMPACT : 0);
  CHECK(RayBox(SHOOTER,0,MASK_MELEE,NULL)==ENTITYNUM_WORLD);
  CHECK(Knife()==(surface ? t->s.number : -1));
 }
}

/* Corpses are passed, Peace's rule: MASK_MELEE has no CONTENTS_CORPSE, so a
 * dead player in front takes nothing, where a shot's mask meets it, and a
 * live one behind it is hit. (MW2's mask has no corpse bit either, but its
 * body clone carries a bit the mask has, 0x4004000, until its death
 * animation ends, ClonePlayer 0x5DE783 and its think 0x4413C0, and stops the
 * ray meanwhile: dev/MW2_DIFFERENCES.md, "The knife against a fresh corpse".)
 * The corpse is raised on a step so that its box is across the eye. */
static void TestCorpse(void) {
 vec3_t eye,lo,hi; int i, shot; float z, feet;
 Reset(); View(SHOOTER,0,0); Eye(SHOOTER,eye);
 Facing(TARGET,30,0);
 G_Damage(Ent(TARGET),Ent(THIRD),Ent(THIRD),NULL,NULL,1000,DAMAGE_NO_KNOCKBACK,MOD_GAUNTLET);
 CHECK(cl[TARGET].ps.pm_type==PM_DEAD && Ent(TARGET)->r.contents==CONTENTS_CORPSE && Ent(TARGET)->takedamage);
 CHECK(Ent(TARGET)->r.maxs[2]==DEAD_HEIGHT);
 z=eye[2]-0.5f*(Ent(TARGET)->r.mins[2]+Ent(TARGET)->r.maxs[2]); feet=z+Ent(TARGET)->r.mins[2];
 PlaceZ(TARGET,cl[TARGET].ps.origin[0],0,z);
 VectorSet(lo,Ent(TARGET)->r.absmin[0],-100,0); VectorSet(hi,lo[0]+200,100,feet); WorldBox(lo,hi,0);
 for(i=shot=0;i<9;i++) shot+=RayBox(SHOOTER,i,MASK_SHOT,NULL)==TARGET;
 CHECK(shot>0);	/* a shot's mask finds it on some rays */
 for(i=0;i<9;i++) CHECK(RayBox(SHOOTER,i,MASK_MELEE,NULL)!=TARGET);
 CHECK(Knife()==-1);
 /* a live player just behind the corpse, on the step, in reach on the centre ray */
 PlaceZ(THIRD,Ent(TARGET)->r.absmax[0]+0.5f-Ent(THIRD)->r.mins[0],0,feet-Ent(THIRD)->r.mins[2]+0.125f);
 CHECK(RayBox(SHOOTER,0,MASK_MELEE,NULL)==THIRD && RayBox(SHOOTER,0,MASK_SHOT,NULL)==TARGET);
 CHECK(Knife()==THIRD);
}

/* The damage: BG_MELEE_DAMAGE + rand() % BG_MELEE_DAMAGE_RANDOM, every value
 * and no other, times the quad; toward forward + (0, 0, 0.25), not
 * normalised; at the hit; the blood on a player, none on a thing. */
static void TestDamage(void) {
 int seen[BG_MELEE_DAMAGE_RANDOM]={0}, i, k, n;
 vec3_t f, dir, eye;
 Reset(); View(SHOOTER,20,30);
 Eye(SHOOTER,eye); AngleVectors(cl[SHOOTER].ps.viewangles,f,NULL,NULL);
 { vec3_t p; VectorMA(eye,BG_MELEE_RANGE/2,f,p); Place(TARGET,p[0],p[1]); }	/* the centre ray at half its reach */
 Ent(TARGET)->health=cl[TARGET].ps.stats[STAT_HEALTH]=1000000;
 VectorCopy(f,dir); dir[2]+=0.25f;
 for(n=0;n<200;n++) {
  trace_t tr; vec3_t s,e;
  CHECK(Knife()==TARGET && Blood(TARGET)==1);
  CHECK(hits[0].damage>=BG_MELEE_DAMAGE && hits[0].damage<BG_MELEE_DAMAGE+BG_MELEE_DAMAGE_RANDOM);
  seen[hits[0].damage-BG_MELEE_DAMAGE]++;
  CHECK(hits[0].hasDir && hits[0].dir[0]==dir[0] && hits[0].dir[1]==dir[1] && hits[0].dir[2]==dir[2]);
  Ray(SHOOTER,0,s,e); trap_Trace(&tr,s,NULL,NULL,e,SHOOTER,MASK_MELEE);
  for(k=0;k<3;k++) CHECK(NEAR(hits[0].point[k],tr.endpos[k]));
 }
 for(i=0;i<BG_MELEE_DAMAGE_RANDOM;i++) CHECK(seen[i]>0);
 /* the quad */
 cl[SHOOTER].ps.powerups[PW_QUAD]=level.time+10000;
 for(n=0;n<50;n++) {
  CHECK(Knife()==TARGET);
  CHECK(hits[0].damage%3==0 && hits[0].damage/3>=BG_MELEE_DAMAGE && hits[0].damage/3<BG_MELEE_DAMAGE+BG_MELEE_DAMAGE_RANDOM);
 }
 cl[SHOOTER].ps.powerups[PW_QUAD]=0;
 /* a thing takes it too, with no blood */
 Place(TARGET,1000,0); View(SHOOTER,0,0);
 { gentity_t *t=ThingOnRay(0,0.5f,qtrue); CHECK(Knife()==t->s.number && !Blood(t->s.number)); }
}

/* The hit volumes (owner's decision: the knife's rays trace them as bullets
 * do): a prone player's legs lying behind the box, and a player whose eye is
 * still over the box on a downward leg; a ray past every volume misses. */
static qboolean Rested(int n,int eye) { return cl[n].ps.viewHeightTarget==eye && !cl[n].ps.viewHeightLerpTarget; }
static void TestHitVolumes(void) {
 bgHitVolume_t vols[BG_MAX_HIT_VOLUMES]; vec3_t p; int t, i, n, v;
 Reset();
 cmds[TARGET].buttons=BUTTON_PRONE;
 Place(TARGET,200,0);
 for(t=0;t<1000 && !Rested(TARGET,BG_EYE_PRONE);t++) Frame();
 CHECK(Rested(TARGET,BG_EYE_PRONE) && (Ent(TARGET)->s.eFlags&EF_PRONE));
 n=BG_PlayerHitVolumes(&Ent(TARGET)->s,Ent(TARGET)->r.currentOrigin,Ent(TARGET)->r.mins,Ent(TARGET)->r.maxs,vols);
 for(v=0;v<n && vols[v].type!=HITVOL_PRONE_BODY;v++);
 CHECK(v<n);
 /* from behind the feet, down at the middle of the legs */
 Place(SHOOTER,vols[v].center[0]-vols[v].halfSize[0]-30,vols[v].center[1]);
 AimAt(SHOOTER,vols[v].center);
 for(i=0;i<9;i++) CHECK(RayBox(SHOOTER,i,MASK_MELEE,NULL)!=TARGET);	/* no ray meets the box */
 CHECK(Knife()==TARGET);
 /* over the body: nothing */
 VectorCopy(vols[v].center,p); p[2]+=vols[v].halfSize[2]+BG_MELEE_HEIGHT+2;
 AimAt(SHOOTER,p);
 CHECK(Knife()==-1);

 /* a leg down: while the eye is over the new box, over the box is hit */
 Reset();
 Facing(TARGET,BG_MELEE_RANGE/2,0);
 cmds[TARGET].buttons=BUTTON_CROUCH; Frame();
 CHECK(Ent(TARGET)->r.maxs[2]==CROUCH_HEIGHT && Ent(TARGET)->s.origin2[2]>CROUCH_HEIGHT);
 { float top=Ent(TARGET)->r.currentOrigin[2]+CROUCH_HEIGHT, eye=Ent(TARGET)->r.currentOrigin[2]+Ent(TARGET)->s.origin2[2];
   vec3_t s; Eye(SHOOTER,s);
   /* aimed between the box's top and the eye: the bottom rays clear the box */
   VectorSet(p,Ent(TARGET)->r.currentOrigin[0],0,top+BG_MELEE_HEIGHT+1);
   CHECK(p[2]<eye+BG_HIT_HEAD_ALLOWANCE);
   AimAt(SHOOTER,p);
   for(i=0;i<9;i++) CHECK(RayBox(SHOOTER,i,MASK_MELEE,NULL)!=TARGET);
   CHECK(Knife()==TARGET);
   /* the eye down at the box: the same rays miss */
   for(t=0;t<1000 && cl[TARGET].ps.viewheight>CROUCH_HEIGHT;t++) Frame();
   CHECK(cl[TARGET].ps.viewheight<=CROUCH_HEIGHT);
   { vec3_t now; Eye(SHOOTER,now); CHECK(VectorCompare(now,s)); }
   AimAt(SHOOTER,p);	/* the frames ran the shooter's own command too */
   CHECK(Knife()==-1); }
}

/* MW2's Tactical Insertion is a script model, clipshot | clipmissile: in the
 * knife's mask (unverified whether MW2's rays reach its model; Peace keeps it
 * knifeable). An enemy's knife smashes it. */
static void TestInsertion(void) {
 gentity_t *ti; vec3_t p; int num;
 Reset(); View(SHOOTER,0,0);
 VectorSet(cl[TARGET].insertionSpot,30,0,cl[TARGET].ps.origin[2]); cl[TARGET].insertionSpotValid=qtrue;
 ti=G_PlantInsertion(Ent(TARGET));
 CHECK(ti && ti->inuse && ti->r.contents==CONTENTS_CLIPSHOT && (ti->r.contents&MASK_MELEE) && !(ti->r.contents&CONTENTS_CORPSE));
 Place(TARGET,1000,0);
 VectorAdd(ti->r.absmin,ti->r.absmax,p); VectorScale(p,0.5f,p);
 AimAt(SHOOTER,p);
 num=ti->s.number;
 CHECK(RayBox(SHOOTER,0,MASK_MELEE,NULL)==num);
 CHECK(Knife()==num && !Blood(num));
 CHECK(hits[0].damage>BG_INSERTION_DESTROY_DAMAGE && !ti->inuse);	/* smashed: freed */
}

/* Through real presses: the hit comes on the knife's delay command, and a
 * lunge's hit is from the moved origin, which the same press with no lunge
 * never reaches. */
static int Press(int chargeDist,float yaw,int *hitCommand) {
 int c, cmdCount=(BG_MELEE_CHARGE_TIME+cmdMsec-1)/cmdMsec;
 *hitCommand=-1; hitCount=0;
 cmds[SHOOTER].buttons=BUTTON_MELEE;
 cmds[SHOOTER].meleeChargeYaw=ANGLE2SHORT(yaw)&0xffff; cmds[SHOOTER].meleeChargeDist=chargeDist;
 for(c=0;c<=cmdCount;c++) {
  int before=hitCount;
  Frame();
  if(c==0) { cmds[SHOOTER].buttons=0; cmds[SHOOTER].meleeChargeYaw=0; cmds[SHOOTER].meleeChargeDist=0; }
  if(hitCount>before && *hitCommand<0) *hitCommand=c;
 }
 return hitCount ? hits[0].targ : -1;
}
static void TestPresses(void) {
 static const int msecs[] = { 8, 16, 33 };
 int m, hit, gap, d;
 for(m=0;m<ARRAY_LEN(msecs);m++) {
  cmdMsec=msecs[m];
  /* in reach, no lunge: the hit on the command the knife's delay runs out */
  Reset(); Facing(TARGET,BG_MELEE_RANGE/2,0);
  CHECK(Press(0,0,&hit)==TARGET && hit==(BG_MELEE_DELAY+cmdMsec-1)/cmdMsec);
  CHECK(cl[SHOOTER].ps.meleeChargeDist==0);
  /* a charge: the target BG_MELEE_CHARGE_TARGET_GAP plus d away, feet to feet */
  d=BG_MELEE_RANGE+26;
  CHECK(d>BG_MELEE_RANGE && d<=BG_MELEE_CHARGE_DIST_MAX);
  gap=BG_MELEE_CHARGE_TARGET_GAP+d;
  Reset(); Place(TARGET,gap,0);
  CHECK(Press(0,0,&hit)==-1);	/* the same press, no lunge: out of reach */
  Reset(); Place(TARGET,gap,0);
  { float x0=cl[SHOOTER].ps.origin[0];
    CHECK(Press(d,0,&hit)==TARGET && hit==(BG_MELEE_CHARGE_DELAY+cmdMsec-1)/cmdMsec);
    CHECK(cl[SHOOTER].ps.origin[0]-x0>d-PLAYER_WIDTH); }	/* it moved */
 }
 cmdMsec=8;
}

int main(void) {
 srand(1);
 TestReach();
 TestSquare();
 TestPlayerFirst();
 TestNearest();
 TestNoImpact();
 TestCorpse();
 TestDamage();
 TestHitVolumes();
 TestInsertion();
 TestPresses();
 printf("PASS: %d knife server checks\n",checks); return 0;
}
