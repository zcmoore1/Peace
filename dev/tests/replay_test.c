/* Exercise the real engine recorder and snapshot builder with two disjoint
 * visibility areas. Replay must be identical for every lobby recipient. */
#include "../../code/server/sv_snapshot.c"

server_t sv;
serverStatic_t svs;
static cvar_t maxclients;
cvar_t *sv_maxclients=&maxclients;
static sharedEntity_t entities[MAX_GENTITIES];
static playerState_t players[MAX_CLIENTS];
static client_t clients[4];
static entityState_t packetEntities[4096];
static int checks;
#define CHECK(x) do { checks++; if (!(x)) { \
 fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); exit(1); } } while (0)

void QDECL Com_Error(int code,const char *fmt,...) { (void)code; (void)fmt; abort(); }
void QDECL Com_Printf(const char *fmt,...) { (void)fmt; }
void QDECL Com_DPrintf(const char *fmt,...) { (void)fmt; }
sharedEntity_t *SV_GentityNum(int n) { return &entities[n]; }
playerState_t *SV_GameClientNum(int n) { return &players[n]; }
svEntity_t *SV_SvEntityForGentity(sharedEntity_t *e) { return &sv.svEntities[e-entities]; }
int CM_PointLeafnum(const vec3_t p) { return p[0] >= 500 ? 1 : 0; }
int CM_LeafArea(int leaf) { return leaf; }
int CM_LeafCluster(int leaf) { return leaf; }
qboolean CM_AreasConnected(int a,int b) { return a==b; }
byte *CM_ClusterPVS(int cluster) { static byte pvs[2]={1,2}; return &pvs[cluster]; }
int CM_WriteAreaBits(byte *bits,int area) { bits[0]|=1<<area; return 1; }

static void Reset(void) {
 int i;
 SV_ReplayReset(qfalse);
 memset(&sv,0,sizeof(sv)); memset(&svs,0,sizeof(svs));
 memset(entities,0,sizeof(entities)); memset(players,0,sizeof(players));
 memset(clients,0,sizeof(clients));
 sv.state=SS_GAME; sv.num_entities=7; maxclients.integer=4;
 svs.clients=clients; svs.snapshotEntities=packetEntities;
 svs.numSnapshotEntities=ARRAY_LEN(packetEntities);
 for(i=0;i<sv.num_entities;i++) {
  entities[i].s.number=i; entities[i].r.linked=qtrue;
  sv.svEntities[i].numClusters=1;
 }
 for(i=0;i<4;i++) {
  clients[i].state=CS_ACTIVE; clients[i].gentity=&entities[i];
  players[i].clientNum=i; players[i].viewheight=DEFAULT_VIEWHEIGHT;
  players[i].weapon=WP_SHOTGUN; players[i].weaponstate=WEAPON_READY;
  players[i].stats[STAT_HEALTH]=100;
 }
 /* A distant survivor and spectator cannot see the victim in live play. */
 players[2].origin[0]=players[3].origin[0]=1000;
 players[3].persistant[PERS_TEAM]=TEAM_SPECTATOR;
 for(i=2;i<=3;i++) {
  sv.svEntities[i].areanum=sv.svEntities[i].areanum2=1;
  sv.svEntities[i].clusternums[0]=1;
 }
 entities[4].r.svFlags=SVF_NOCLIENT;
 entities[5].r.svFlags=SVF_SINGLECLIENT; entities[5].r.singleClient=1;
 entities[6].r.svFlags=SVF_BROADCAST;
 entities[6].s.eType=ET_MISSILE;
 entities[6].s.pos.trType=TR_GRAVITY; entities[6].s.pos.trTime=1200;
 entities[6].s.time=123; /* overloaded duration/parameter, not an absolute clock */
 SV_ReplayReset(qtrue);
}

static clientSnapshot_t *Build(int n) {
 SV_BuildClientSnapshot(&clients[n]);
 return &clients[n].frames[0];
}
static qboolean Has(clientSnapshot_t *snap,int n) {
 int i;
 for(i=0;i<snap->num_entities;i++) if(packetEntities[(snap->first_entity+i)%ARRAY_LEN(packetEntities)].number==n) return qtrue;
 return qfalse;
}
/* A server frame of play: the killer moves, aims and works the gun. */
static void Play(int t) {
 sv.time=t; players[0].commandTime=t;
 players[0].origin[1]=t*.01f;
 players[0].viewangles[1]=t*.03f;
 players[0].weaponAnimTime=t%1000; players[0].weaponTime=1000-t%1000;
 players[0].pm_flags=PMF_ADS|PMF_PRONE;
 players[0].moveClass=MOVECLASS_ROCKETLAUNCHER;	/* spawn-owned, not a clock */
 /* MW2's stance: a leg's elapsed ms, its eye and the prone body, none a clock */
 players[0].viewHeightTarget=BG_EYE_PRONE; players[0].viewHeightLerpTarget=BG_EYE_PRONE;
 players[0].viewHeightLerpDown=1; players[0].viewHeightLerpTime=t%BG_PRONE_LERP_MS;
 players[0].viewheight=CROUCH_VIEWHEIGHT-(t%BG_PRONE_LERP_MS)*.0625f;
 players[0].proneDirection=t*.07f; players[0].proneTorsoPitch=-(t%45)*.5f;
 players[0].powerups[PW_QUAD]=15000;
 players[0].powerups[PW_REDFLAG]=INT_MAX;
 entities[1].s.pos.trBase[1]=t*.02f;
 SV_RecordReplayFrame();
}
/* S&D's round-winning killcam (g_snd.c): asked for the frame after the death,
 * MW2's window around it (4s before, 1.95s after), played 5.05s after it. Play
 * and recording go on to the window's end; the clip then plays, pinned. */
static void TestLobby(int step) {
 int t,n,i,end,offset,head,count,death,last=0;
 clientSnapshot_t expected,*snap;
 entityState_t expectedEntities[MAX_SNAPSHOT_ENTITIES];
 playerState_t live;
 Reset();
 for(t=1000;t<=10000;t+=step) Play(t);
 CHECK(replay.count>2 && replay.count<=REPLAY_FRAMES);
 CHECK(SV_ReplayFrame(0)->time <= sv.time-KILLCAM_REWIND);
 CHECK(!Has(Build(2),1) && !Has(Build(3),1));
 death=sv.time; Play(sv.time+step);
 end=SV_ReplayStart(0,death-KILLCAM_REWIND,death+KILLCAM_LINGER,death+KILLCAM_ROUND_DELAY);
 CHECK(replay.beginTime==death+KILLCAM_ROUND_DELAY && replay.toTime==death+KILLCAM_LINGER);
 CHECK(end==replay.beginTime+replay.toTime-replay.fromTime && end>sv.time);
 CHECK(replay.fromTime>=death-KILLCAM_REWIND);
 CHECK(replay.fromTime<death-KILLCAM_REWIND+step+REPLAY_SAMPLE_MSEC);
 CHECK(!SV_ReplayStart(1,sv.time-1000,sv.time+200,sv.time+1000)); /* no competing replay */
 /* until beginTime everyone gets the live game, and the window keeps recording */
 while(sv.time+step<replay.beginTime) {
  Play(sv.time+step);
  CHECK(!Build(0)->snapFlags && !Build(3)->snapFlags && Build(3)->ps.clientNum==3);
 }
 CHECK(SV_ReplayFrame(replay.count-1)->time<=replay.toTime);
 CHECK(SV_ReplayFrame(replay.count-1)->time>replay.toTime-step-REPLAY_SAMPLE_MSEC);
 head=replay.head; count=replay.count; offset=replay.beginTime-replay.fromTime;
 for(t=replay.beginTime;t<end;t+=step) {
  sv.time=t; live=players[0]; SV_RecordReplayFrame();
  CHECK(replay.head==head && replay.count==count); /* pinned history */
  expected=*Build(0);
  CHECK(expected.snapFlags==SNAPFLAG_REPLAY && expected.ps.clientNum==0);
  CHECK(expected.serverTime<=sv.time && expected.serverTime>=replay.beginTime);
  /* constant offset at game speed: the frame's own time, shifted */
  CHECK(expected.ps.commandTime==expected.serverTime && expected.ps.origin[1]==(expected.serverTime-offset)*.01f);
  if(t==replay.beginTime) CHECK(expected.serverTime==replay.beginTime); /* the window's first frame is kept */
  last=expected.serverTime-offset;
  CHECK(expected.ps.pm_flags&PMF_ADS);
  CHECK(expected.ps.moveClass==MOVECLASS_ROCKETLAUNCHER);	/* never rebased */
  CHECK((expected.ps.pm_flags&PMF_PRONE) && expected.ps.viewHeightLerpTarget==BG_EYE_PRONE);
  CHECK(expected.ps.viewHeightLerpTime==(expected.serverTime-offset)%BG_PRONE_LERP_MS);	/* elapsed, never rebased */
  CHECK(expected.ps.viewheight==CROUCH_VIEWHEIGHT-((expected.serverTime-offset)%BG_PRONE_LERP_MS)*.0625f);
  CHECK(expected.ps.proneDirection==(expected.serverTime-offset)*.07f);
  CHECK(expected.ps.proneTorsoPitch==-((expected.serverTime-offset)%45)*.5f);
  CHECK(expected.ps.powerups[PW_QUAD]==15000+offset);
  CHECK(expected.ps.powerups[PW_REDFLAG]==INT_MAX);
  CHECK(expected.ps.weaponAnimTime+expected.ps.weaponTime==1000);
  CHECK(Has(&expected,1) && Has(&expected,6));
  CHECK(!Has(&expected,0) && !Has(&expected,2) && !Has(&expected,4) && !Has(&expected,5));
  for(i=0;i<expected.num_entities;i++) {
   expectedEntities[i]=packetEntities[(expected.first_entity+i)%ARRAY_LEN(packetEntities)];
   if(expectedEntities[i].number==6) {
    CHECK(expectedEntities[i].pos.trTime==1200+offset && expectedEntities[i].time==123);
   }
  }
  for(n=1;n<4;n++) {
   snap=Build(n);
   CHECK(snap->serverTime==expected.serverTime && snap->snapFlags==expected.snapFlags);
   CHECK(!memcmp(&snap->ps,&expected.ps,sizeof(snap->ps)));
   CHECK(!memcmp(snap->areabits,expected.areabits,sizeof(snap->areabits)));
   CHECK(snap->num_entities==expected.num_entities);
   for(i=0;i<snap->num_entities;i++) CHECK(!memcmp(&expectedEntities[i],
    &packetEntities[(snap->first_entity+i)%ARRAY_LEN(packetEntities)],sizeof(entityState_t)));
  }
  CHECK(!memcmp(&live,&players[0],sizeof(live))); /* never edits simulation */
 }
 /* it showed play up to the window's end, after the death */
 CHECK(last>death+KILLCAM_LINGER-step-REPLAY_SAMPLE_MSEC && last<=death+KILLCAM_LINGER);
 sv.time=end; CHECK(!Build(3)->snapFlags && Build(3)->ps.clientNum==3);
 SV_ReplayReset(qtrue); CHECK(!replay.count && !replay.endTime && replay.frames);
 CHECK(!Build(0)->snapFlags); /* map/round restart cancels playback */
}

static void TestBoundaries(void) {
 int t,first;
 clientSnapshot_t *snap;
 Reset(); CHECK(!SV_ReplayStart(0,0,100,5000));
 for(t=1000;t<=1100;t+=25) { sv.time=t; SV_RecordReplayFrame(); }
 CHECK(!SV_ReplayStart(-1,0,1850,5000)); CHECK(!SV_ReplayStart(4,0,1850,5000));
 CHECK(!SV_ReplayStart(0,1200,1100,5000));
 CHECK(!SV_ReplayStart(0,0,1100+KILLCAM_LINGER+1,8000)); /* the window ends too far ahead */
 CHECK(!SV_ReplayStart(0,0,1099,5000)); /* ... or has ended already */
 CHECK(!SV_ReplayStart(0,1100-REPLAY_HISTORY_MSEC,1100,5000)); /* longer than the history */
 CHECK(!SV_ReplayStart(0,0,1850,1850+REPLAY_SAMPLE_MSEC-1)); /* playback before its last sample */
 CHECK(SV_ReplayStart(0,-4000,1850,1850+REPLAY_SAMPLE_MSEC)); CHECK(replay.fromTime==1000);
 first=replay.beginTime;
 /* Follow state / disconnect cannot transfer the killer's camera to a teammate. */
 players[0].clientNum=2; players[0].origin[0]=1000;
 for(t=1125;t<=1850;t+=25) { sv.time=t; SV_RecordReplayFrame(); }
 sv.time=first+700; snap=Build(3);
 CHECK(snap->ps.clientNum==0 && snap->ps.origin[0]==0 && Has(snap,1));
 /* Arrival during playback needs no prior client history. */
 clients[3].netchan.outgoingSequence=2;
 SV_BuildClientSnapshot(&clients[3]); snap=&clients[3].frames[2];
 CHECK(snap->snapFlags==SNAPFLAG_REPLAY && Has(snap,1));
 SV_ReplayReset(qfalse); CHECK(!replay.frames && !replay.count && !replay.endTime);
}

/* MW2's snapshot rate (SV_UserinfoChanged 0x401a8a; SV_SendMessageToClient
 * 0x48ff84, 0x490033): a loopback or LAN client gets a snapshot every server
 * frame; any other one every 100ms while the server is an online game
 * (onlinegame, default on), else every 50ms. The client's `snaps` has no say. */
static cvar_t onlineGame, lanForceRate, timescale;
cvar_t *sv_onlineGame=&onlineGame, *sv_lanForceRate=&lanForceRate, *com_timescale=&timescale;
qboolean Sys_IsLANAddress(netadr_t adr) { return adr.type==NA_IP && adr.ip[0]==192 && adr.ip[1]==168; }
static void TestSnapshotRate(void) {
 static const int frames[]={ 50, 25, 8 };	/* sv_fps 20 (MW2's), 40, 125 */
 client_t c; int f, kind, online, t, sent, last;
 timescale.value=1; lanForceRate.integer=1;
 onlineGame.integer=1; CHECK(SV_ClientSnapshotMsec()==100);
 onlineGame.integer=0; CHECK(SV_ClientSnapshotMsec()==50);
 for(f=0;f<3;f++) for(kind=0;kind<3;kind++) for(online=0;online<2;online++) {
  memset(&svs,0,sizeof(svs)); memset(&c,0,sizeof(c));
  onlineGame.integer=online;
  c.snapshotMsec=SV_ClientSnapshotMsec();	/* what SV_UserinfoChanged stores */
  if(kind==0) c.netchan.remoteAddress.type=NA_LOOPBACK;
  else { c.netchan.remoteAddress.type=NA_IP; c.netchan.remoteAddress.ip[0]=kind==1 ? 192 : 81; c.netchan.remoteAddress.ip[1]=168; }
  CHECK(SV_SnapshotEveryFrame(&c)==(kind<2));
  for(sent=0,last=-1,t=1000;t<=3000;t+=frames[f]) {
   svs.time=t;
   if(SV_SnapshotDue(&c)) {	/* SV_SendClientMessages sends, and stamps the time */
    if(last>=0) CHECK(t-last==(kind<2 ? frames[f] : ((online ? 100 : 50)+frames[f]-1)/frames[f]*frames[f]));
    last=c.lastSnapshotTime=t; sent++;
   }
   /* A listen server's SV_Frame, and so SV_SendClientMessages, runs every
      client frame: until the server's time moves again nothing more is due,
      to the host's own client either (MW2 sends from its server frame only) */
   CHECK(!SV_SnapshotDue(&c)); CHECK(!SV_SnapshotDue(&c));
  }
  CHECK(sent>1);
  /* a client whose last snapshot time was reset is sent one at once */
  c.lastSnapshotTime=0; CHECK(SV_SnapshotDue(&c));
 }
 /* a bot is sent nothing; its AI reads a snapshot built every frame */
 memset(&c,0,sizeof(c)); c.netchan.remoteAddress.type=NA_BOT; onlineGame.integer=1;
 CHECK(SV_SnapshotEveryFrame(&c));
 /* sv_lanForceRate 0 treats a LAN client as any other */
 memset(&c,0,sizeof(c)); onlineGame.integer=1; lanForceRate.integer=0; c.snapshotMsec=SV_ClientSnapshotMsec();
 c.netchan.remoteAddress.type=NA_IP; c.netchan.remoteAddress.ip[0]=192; c.netchan.remoteAddress.ip[1]=168;
 CHECK(!SV_SnapshotEveryFrame(&c));
 svs.time=c.lastSnapshotTime=1000; svs.time+=50; CHECK(!SV_SnapshotDue(&c)); svs.time+=50; CHECK(SV_SnapshotDue(&c));
 lanForceRate.integer=1;
}

/* MW2's ping. A message is stamped with the real clock as it is sent
 * (SV_SendMessageToClient, 0x48ff43-0x48ff55) and again by the first packet
 * of the client's that acknowledges it, and only by that one (the user move
 * reader, 0x4b9f31-0x4b9f70); the ping is the middle one of those times
 * (SV_CalcPings, 0x626b40: sorted, of an even count the mean of the middle
 * two, 999 at most and with none). Quake 3 stamped a message again with every
 * packet that still named it, in server frame time, and took the mean. */
static int realClock;
int Sys_Milliseconds(void) { return realClock; }
void SV_Netchan_Transmit(client_t *client,msg_t *msg) { (void)msg; client->netchan.outgoingSequence++; }
static client_t pinged;
static int PingOf(const int *deltas,int count) {
 int i;
 memset(&pinged,0,sizeof(pinged));
 /* spread over the ring, so the order they are found in is not the sorted one */
 for(i=0;i<count;i++) {
  clientSnapshot_t *f=&pinged.frames[(i*13+5)&PACKET_MASK];
  f->messageSent=70000+i*100; f->messageAcked=f->messageSent+deltas[i];
 }
 return SV_ClientPing(&pinged);
}
static void TestPing(void) {
 static const int one[]={40}, two[]={60,40}, three[]={200,10,30}, four[]={41,10,30,20}, odd[]={31,10,41,20};
 static const int outlier[]={10,900,10,10,10}, zero[]={50,0,0}, late[]={1000,1000,1000}, lateTwo[]={990,1010};
 static const int nearly[]={999,5,999};
 msg_t msg; client_t *c=&pinged; clientSnapshot_t *f;
 int latency, frame, interval, phase, t, seq, i, sentAt[256], sends, low, high;
 /* the middle one, worked out by hand */
 CHECK(PingOf(one,1)==40); CHECK(PingOf(two,2)==50); CHECK(PingOf(three,3)==30);
 CHECK(PingOf(four,4)==25);	/* (20 + 30) / 2 */
 CHECK(PingOf(odd,4)==25);	/* (20 + 31) / 2, rounded down */
 CHECK(PingOf(outlier,5)==10);	/* the mean would be 190 */
 CHECK(PingOf(zero,3)==0);	/* a message acknowledged in the millisecond it was sent counts */
 CHECK(PingOf(late,3)==999); CHECK(PingOf(lateTwo,2)==999); CHECK(PingOf(nearly,3)==999);
 /* nothing acknowledged: 999. A message sent and not acknowledged is not counted */
 memset(c,0,sizeof(*c)); memset(&msg,0,sizeof(msg)); msg.cursize=77;
 CHECK(SV_ClientPing(c)==999);
 realClock=5000; SV_SendMessageToClient(&msg,c);
 f=&c->frames[0];
 CHECK(c->netchan.outgoingSequence==1 && f->messageSize==77 && f->messageSent==5000 && f->messageAcked==-1);
 CHECK(SV_ClientPing(c)==999);
 /* a packet that names a message never sent stamps nothing */
 realClock=5010; c->messageAcknowledge=7; SV_MessageAcked(c);
 CHECK(!c->frames[7].messageAcked && SV_ClientPing(c)==999);
 /* the first packet to name the message stamps it; the packets after it, which
    name it until the next message arrives, do not move the stamp */
 realClock=5038; c->messageAcknowledge=0; SV_MessageAcked(c);
 CHECK(f->messageAcked==5038 && SV_ClientPing(c)==38);
 for(t=5055;t<5140;t+=17) { realClock=t; SV_MessageAcked(c); CHECK(f->messageAcked==5038); }
 CHECK(SV_ClientPing(c)==38);
 /* the slot's next message starts over */
 c->netchan.outgoingSequence=PACKET_BACKUP; realClock=9000; SV_SendMessageToClient(&msg,c);
 CHECK(f->messageSent==9000 && f->messageAcked==-1 && SV_ClientPing(c)==999);
 realClock=9021; c->messageAcknowledge=PACKET_BACKUP; SV_MessageAcked(c);
 CHECK(f->messageAcked==9021 && SV_ClientPing(c)==21);
 /* A client `latency` ms away each way that sends a packet every `frame` ms,
    each naming the newest message it has: a message sent at s reaches it at
    s + latency, the next packet leaves within a frame of that and reaches the
    server latency later. So every time is from twice the latency to a frame
    less a millisecond over it, and so is the ping: whatever the snapshot
    interval, and wherever in it the client's frames fall. */
 for(latency=0;latency<=100;latency+=25) for(frame=8;frame<=33;frame+=(frame==8 ? 9 : 16))
 for(interval=50;interval<=100;interval+=50) for(phase=0;phase<frame;phase++) {
  memset(c,0,sizeof(*c)); sends=0; low=9999; high=-1;
  for(t=1000;t<1000+interval*60;t++) {
   realClock=t;
   if((t-1000)%interval==0 && sends<(int)ARRAY_LEN(sentAt)) {
    CHECK(c->netchan.outgoingSequence==sends);
    sentAt[sends++]=t; SV_SendMessageToClient(&msg,c);
   }
   /* the packet that left the client at t - latency arrives */
   if(t-latency-phase>=1000 && (t-latency-phase)%frame==0) {
    for(seq=-1,i=0;i<sends;i++) if(sentAt[i]+latency<=t-latency) seq=i;
    if(seq>=0) { c->messageAcknowledge=seq; SV_MessageAcked(c); }
   }
  }
  CHECK(sends>PACKET_BACKUP);	/* the ring went round */
  for(i=0;i<PACKET_BACKUP;i++) if(c->frames[i].messageAcked>0) {
   t=c->frames[i].messageAcked-c->frames[i].messageSent;
   if(t<low) low=t;
   if(t>high) high=t;
  }
  CHECK(low>=2*latency && high<2*latency+frame);
  CHECK(SV_ClientPing(c)>=low && SV_ClientPing(c)<=high);
 }
}

int main(void) {
 TestLobby(8); TestLobby(25); TestLobby(50); TestLobby(100); TestBoundaries(); TestSnapshotRate(); TestPing();
 printf("PASS: %i replay visibility, timing, lobby, isolation, reset, snapshot rate and ping checks\n",checks);
 return 0;
}
