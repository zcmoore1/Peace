/* Real game, client selection, snapshots and replay. The S&D fixture supplies
 * a world, game traps and G_RunFrame's entity / round / end-frame order. The
 * client's clock below is independent of those 50ms server frames. */
struct gentity_s;
void Cmd_Kill_f(struct gentity_s *ent);
#define main RoundChecks
#include "snd_roundend_test.c"
#undef main
#include "../../code/qcommon/qcommon.h"

cvar_t *cl_shownet;
void DW_Snapshot(const playerState_t *ps);
void DW_PendingSnapshot(const playerState_t *ps,int flags);
void DW_ResetClient(const playerState_t *ps);
int DW_Command(void);
int DW_Buttons(void);
void DW_Next(void);
void DW_Alt(void);
void DW_Number(int weapon);
void DW_Empty(void);
int DW_Lockout(void);
void DW_ServerCommand(const char *text);
int DW_Ticket(void);
void DW_ReplayReset(void);
void DW_Record(int time,const playerState_t *ps);
int DW_Playback(int grant,int step);

#define MENU_FLAGS (PWF_DISABLE_WEAPON_SWITCH|PWF_DISABLE_OFFHANDS|PWF_DISABLE_USABILITY)
#define CHANGE_FLAGS (PWF_DISABLE_WEAPONS|PWF_DISABLE_OFFHANDS|PWF_DISABLE_USABILITY)
#define ALL_DISABLES (MENU_FLAGS|CHANGE_FLAGS)
static playerState_t snapshot, prediction;
static playerState_t *const ps=&clients[SHOOTER].ps;
static gentity_t *const owner=&g_entities[SHOOTER];
static int spacing, commandTime, readCommand, opened, closed, selected, selection, alternate;
static int bagArgs;
static char ticket[32], choice[MAX_TOKEN_CHARS];
static qboolean recording;

int trap_Argc(void) { return bagArgs; }
void trap_Argv(int n,char *out,int size) {
 Q_strncpyz(out,n==1 ? ticket : choice,size);
}

static void Receive(void) {
 msg_t msg;
 byte data[MAX_MSGLEN];
 playerState_t copy;
 int prior=selected;
 MSG_Init(&msg,data,sizeof(data));
 MSG_WriteDeltaPlayerstate(&msg,&snapshot,ps);
 CHECK(!msg.overflowed);
 MSG_BeginReading(&msg);
 MSG_ReadDeltaPlayerstate(&msg,&snapshot,&copy);
 CHECK(copy.weapFlags==ps->weapFlags && copy.weapon==ps->weapon &&
       copy.weaponAction==ps->weaponAction && copy.weaponstate==ps->weaponstate &&
       copy.weaponTime==ps->weaponTime && copy.weaponShotCount==ps->weaponShotCount &&
       copy.stats[STAT_USE_TARGET]==ps->stats[STAT_USE_TARGET] &&
       copy.stats[STAT_USE_PROGRESS]==ps->stats[STAT_USE_PROGRESS] &&
       copy.stats[STAT_ACTIVE_SLOT]==ps->stats[STAT_ACTIVE_SLOT] &&
       copy.perks==ps->perks && copy.moveClass==ps->moveClass &&
       !memcmp(copy.ammo,ps->ammo,sizeof(ps->ammo)) &&
       !memcmp(copy.ammoReserve,ps->ammoReserve,sizeof(ps->ammoReserve)));
 snapshot=prediction=copy;
 DW_PendingSnapshot(&snapshot,0);
 while(readCommand<sentCount) {
  const char *text=sent[readCommand].text;
  if(!strncmp(text,"dw",2)) {
   CHECK(sent[readCommand].client==SHOOTER);
   DW_ServerCommand(text);
  }
  if(!strncmp(text,"dwmenu ",7)) {
   opened++;
   Q_strncpyz(ticket,text+7,sizeof(ticket));
   CHECK(atoi(ticket)>0 && DW_Ticket()==atoi(ticket) && sent[readCommand].time==level.time);
  } else if(!strcmp(text,"dwclose")) {
   closed++;
   CHECK(!DW_Ticket());
  } else if(sscanf(text,"dwweapon %d %d",&selection,&alternate)==2) {
   selected++;
  }
  readCommand++;
 }
 DW_Snapshot(&snapshot);
 if(prior!=selected) CHECK(DW_Command()==BG_WeaponCommand(&copy,selection,alternate));
}

/* Replay all commands since the last received snapshot. The authoritative
 * copy is driven independently through ClientThink, including event handling.
 * Use/reload can be answered by the server after Pmove, so compare the
 * weapon controls separately from that subsequent server request. */
static void Predict(const usercmd_t *cmd) {
 pmove_t move;
 memset(&move,0,sizeof(move));
 move.trace=trap_Trace;
 move.pointcontents=trap_PointContents;
 move.tracemask=MASK_PLAYERSOLID;
 move.pickupItem=G_FindWeaponPickup(owner);
 move.pmove_msec=pmove_msec.integer;
 move.cmd=*cmd;
 move.ps=&prediction;
 Pmove(&move);
 CHECK(cmd->buttons==move.cmd.buttons && cmd->weapon==move.cmd.weapon);
}

static void RunCommand(int buttons) {
  memset(&nextCmd,0,sizeof(nextCmd));
  commandTime+=spacing;
  nextCmd.serverTime=commandTime;
  nextCmd.buttons=buttons|DW_Buttons();
  nextCmd.weapon=DW_Command();
  nextCmd.forwardmove=shooterForward;
  Predict(&nextCmd);
  ClientThink(SHOOTER);
  CHECK(prediction.commandTime==ps->commandTime && prediction.weapon==ps->weapon &&
        prediction.weaponstate==ps->weaponstate && prediction.weaponTime==ps->weaponTime &&
        prediction.weaponAnimTime==ps->weaponAnimTime && prediction.weaponAction==ps->weaponAction &&
        !((prediction.weapFlags^ps->weapFlags)&ALL_DISABLES) &&
        prediction.weaponShotCount==ps->weaponShotCount &&
        !memcmp(prediction.ammo,ps->ammo,sizeof(ps->ammo)));
}
static void Step(int buttons) {
 int finish=level.time+FRAME;
 while(commandTime+spacing<finish) RunCommand(buttons);
 ServerFrame(finish);
 if(recording) DW_Record(level.time,ps);
 Receive();
}

static void Start(int primary) {
 bg_class_t *spawn;
 int limit;
 Com_sprintf(caseText,sizeof(caseText),"weapon %d, %dms commands",primary,spacing);
 recording=qfalse;
 ResetMatch();
 spawn=&clients[SHOOTER].pers.selectedLoadout;
 spawn->slot[0]=shooterWeapon=primary;
 spawn->perk[0]=PERK_DEADWEIGHT;
 CHECK(BG_ValidateClass(spawn));
 /* Real ClientSpawn still gives the primary its first raise. */
 ServerFrame(level.time+FRAME);
 CHECK(snd.phase==SND_COUNTDOWN && Frozen(SHOOTER));
 CHECK(ps->weapon==primary && ps->weaponstate==WEAPON_RAISING && ps->weaponDraw==WDRAW_FIRST);
 CHECK(ps->weaponTime>0 && ps->weaponTime<=BG_WeaponFirstRaiseTime(primary));
 Place(SHOOTER,0,0);
 Place(VICTIM,0,200);
 Place(MATE,0,-200);
 commandTime=ps->commandTime;
 opened=closed=selected=0;
 bagArgs=3;
 ticket[0]=0;
 readCommand=sentCount;
 memset(&snapshot,0,sizeof(snapshot));
 DW_ResetClient(ps);
 Receive();
 DW_Next();
 CHECK(BG_RequestedWeapon(ps,DW_Command())==primary);
 limit=snd.deadline+BG_WeaponFirstRaiseTime(primary)+2*FRAME;
 while((snd.phase!=SND_LIVE || ps->weaponstate!=WEAPON_READY) && level.time<limit) Step(0);
 CHECK(snd.phase==SND_LIVE && ps->weaponstate==WEAPON_READY && !opened);
 CHECK(ps->stats[STAT_SLOT_SECONDARY]==WP_DEADWEIGHT && !ps->slotAttachments[SLOT_SECONDARY]);
 ps->ammo[primary]=1;
 ps->ammo[WP_THROWING_KNIFE]=ps->ammo[WP_FLASH]=0;
 owner->health=ps->stats[STAT_HEALTH]=47;
 ps->persistant[PERS_SCORE]=5;
 Receive();
}

static void WaitReady(int weapon) {
 int limit=level.time+BG_WeaponRaiseTime(weapon)+BG_WeaponDropTime(ps->weapon)+
           BG_WeaponFirstRaiseTime(weapon)+BG_WeaponAltRaiseTime(weapon)+3*FRAME;
 while((ps->weapon!=weapon || ps->weaponstate!=WEAPON_READY) && level.time<limit) Step(0);
 CHECK(ps->weapon==weapon && ps->weaponstate==WEAPON_READY);
}

static void OpenBag(void) {
 int before=opened, start=commandTime, drop=BG_WeaponDropTime(ps->weapon);
 CHECK(BG_RequestedWeapon(ps,DW_Command())==WP_DEADWEIGHT);
 while(opened==before && commandTime-start<drop+3*FRAME) {
  Step(0);
  if(ps->weapon!=WP_DEADWEIGHT) CHECK(opened==before && !(ps->weapFlags&ALL_DISABLES));
 }
 CHECK(opened==before+1 && ps->weapon==WP_DEADWEIGHT && ps->weaponstate==WEAPON_RAISING);
 CHECK(ps->weaponTime>0 && ps->weaponTime<=BG_WeaponRaiseTime(WP_DEADWEIGHT));
 CHECK((ps->weapFlags&ALL_DISABLES)==MENU_FLAGS);
 CHECK(!G_DropWeapon(owner,SLOT_SECONDARY));
 CHECK(!ps->ammo[WP_DEADWEIGHT] && !ps->ammoReserve[WP_DEADWEIGHT]);
}

static void Draw(int primary) {
 Start(primary);
 DW_Next();
 OpenBag();
}

static void Choose(const char *text) {
 Q_strncpyz(choice,text,sizeof(choice));
 G_DeadweightChoice(owner);
 Receive();
}

static void TestCancel(qboolean direct) {
 int generation[SLOT_COUNT],i,want=direct ? WP_MASTERKEY : WP_M16;
 Start(WP_M16);
 DW_Alt(); Step(0); WaitReady(WP_MASTERKEY);
 if(direct) {
  DW_Number(WP_DEADWEIGHT);
 } else {
  DW_Next();
  CHECK(BG_RequestedWeapon(ps,DW_Command())==WP_M16);
  Step(0); WaitReady(WP_M16);
  DW_Next();
 }
 OpenBag();
 for(i=0;i<SLOT_COUNT;i++) generation[i]=ps->slotFlags[i]&BG_GUN_GENERATION;
 DW_Next(); CHECK(BG_RequestedWeapon(ps,DW_Command())==WP_DEADWEIGHT);
 DW_Alt(); CHECK(BG_RequestedWeapon(ps,DW_Command())==WP_DEADWEIGHT);
 DW_Number(WP_M16); CHECK(BG_RequestedWeapon(ps,DW_Command())==WP_DEADWEIGHT);
 CHECK(!DW_Buttons());
 Choose("back");
 CHECK(closed==1 && selected==1 && selection==SLOT_PRIMARY && alternate==direct);
 CHECK(ps->weapon==WP_DEADWEIGHT && (ps->weapFlags&ALL_DISABLES)==MENU_FLAGS);
 CHECK(BG_RequestedWeapon(ps,DW_Command())==want);
 Step(0);
 CHECK(ps->weaponstate==WEAPON_DROPPING && ps->weapon==WP_DEADWEIGHT);
 CHECK(ps->weaponTime>BG_WeaponDropTime(WP_DEADWEIGHT)-FRAME);
 for(i=0;ps->weapon==WP_DEADWEIGHT;i+=FRAME) {
  CHECK(i<=BG_WeaponDropTime(WP_DEADWEIGHT)+FRAME);
  CHECK((ps->weapFlags&ALL_DISABLES)==MENU_FLAGS);
  Step(0);
 }
 CHECK(ps->weapon==want && ps->weaponstate==WEAPON_RAISING && ps->weaponDraw==WDRAW_NORMAL);
 CHECK(ps->weaponTime>BG_WeaponRaiseTime(want)-FRAME && ps->weaponTime<=BG_WeaponRaiseTime(want));
 CHECK(!(ps->weapFlags&ALL_DISABLES));
 WaitReady(want);
 CHECK(ps->ammo[WP_M16]==1 && !ps->ammo[WP_THROWING_KNIFE] && owner->health==47);
 for(i=0;i<SLOT_COUNT;i++) CHECK((ps->slotFlags[i]&BG_GUN_GENERATION)==generation[i]);
 CHECK(opened==1 && closed==1 && selected==1);
}

static bg_class_t Destination(qboolean perk) {
 bg_class_t c=*BG_Class(0);
 c.slot[0]=WP_M40A3; c.slot[1]=WP_MACHINEGUN;
 c.lethal=WP_THROWING_KNIFE; c.lethalCount=BG_ClassEquipmentCount(c.lethal);
 c.tactical=WP_FLASH; c.tacticalCount=BG_ClassEquipmentCount(c.tactical);
 c.perk[0]=perk ? PERK_DEADWEIGHT : PERK_NONE;
 c.perk[1]=PERK_LIGHTWEIGHT;
 CHECK(BG_ValidateClass(&c));
 return c;
}

static void TestChoice(void) {
 static const char *invalid[]={"","-1","1x","999999999999999999999","2|0|0","1 | bad"};
 char saved[sizeof(ticket)], bad[MAX_TOKEN_CHARS], valid[BG_CLASS_STRING_SIZE];
 bg_class_t kit=Destination(qfalse);
 int i,deadline;
 Draw(WP_SHOTGUN);
 for(i=0;i<ARRAY_LEN(invalid);i++) {
  Choose(invalid[i]);
  CHECK(!closed && !selected && (ps->weapFlags&ALL_DISABLES)==MENU_FLAGS);
 }
 CHECK(BG_SerializeClass(&kit,valid,sizeof(valid)));
 Q_strncpyz(saved,ticket,sizeof(saved));
 Q_strncpyz(ticket,"0",sizeof(ticket));
 Choose(valid);
 CHECK(!closed && !clients[SHOOTER].deadweightDeadline);
 Q_strncpyz(ticket,saved,sizeof(ticket));
 bagArgs=4;
 Choose(valid);
 CHECK(!closed && !clients[SHOOTER].deadweightDeadline);
 bagArgs=3;
 memset(bad,'z',sizeof(bad)); memcpy(bad,valid,strlen(valid)); bad[sizeof(bad)-1]=0;
 Choose(bad);
 Com_sprintf(bad,sizeof(bad),"%i",BG_ClassCount());
 Choose(bad);
 Com_sprintf(bad,sizeof(bad),"2|%i|%i|0|0|0|0|0|0|0|0|0|Invalid",WP_SHOTGUN,WP_SHOTGUN);
 Choose(bad);
 CHECK(!closed && !clients[SHOOTER].deadweightDeadline);
 Choose("0");
 deadline=level.time+DEADWEIGHT_SWAP_MSEC;
 CHECK(closed==1 && !selected && clients[SHOOTER].deadweightDeadline==deadline);
 Choose(valid); Choose("back");
 CHECK(clients[SHOOTER].deadweightDeadline==deadline && !selected);
 while(level.time<deadline) Step(0);
 CHECK(ps->weapon==BG_Class(0)->slot[0] && !BG_HasPerk(ps,PERK_DEADWEIGHT));
 CHECK(clients[SHOOTER].knifeMax==0);
}

static void TestEmpty(void) {
 int i,ev,events,limit;
 Start(WP_SHOTGUN);
 ps->ammo[WP_SHOTGUN]=ps->ammoReserve[WP_SHOTGUN]=0;
 Receive();
 events=ps->eventSequence;
 Step(BUTTON_ATTACK);
 for(ev=0;events<ps->eventSequence;events++)
  if(ps->events[events&(MAX_PS_EVENTS-1)]==EV_NOAMMO) ev++;
 CHECK(ev==1);
 DW_Empty();
 CHECK(BG_RequestedWeapon(ps,DW_Command())==WP_SHOTGUN && DW_Lockout()>ps->commandTime);
 limit=DW_Lockout();
 while(ps->commandTime<limit) Step(0);
 DW_Next(); OpenBag(); WaitReady(WP_DEADWEIGHT);
 /* Exercise the bag's own empty handling independently of the menu. */
 prediction=snapshot;
 prediction.weapFlags&=~PWF_DISABLE_WEAPON_SWITCH;
 prediction.ammo[WP_SHOTGUN]=prediction.slotAmmo[SLOT_PRIMARY]=1;
 DW_Snapshot(&prediction);
 i=DW_Lockout();
 DW_Empty();
 CHECK(DW_Lockout()==i && BG_RequestedWeapon(ps,DW_Command())==WP_DEADWEIGHT);
 Receive();
 events=ps->eventSequence;
 Step(BUTTON_ATTACK|BUTTON_ADS|BUTTON_RELOAD);
 CHECK(ps->weapon==WP_DEADWEIGHT && ps->weaponstate==WEAPON_READY && !(ps->pm_flags&PMF_ADS));
 for(;events<ps->eventSequence;events++) {
  ev=ps->events[events&(MAX_PS_EVENTS-1)];
  CHECK(ev!=EV_FIRE_WEAPON && ev!=EV_NOAMMO);
 }
}

static void CheckHeld(int buttons) {
 int held=0;
 if(buttons&BUTTON_MELEE) held|=1;
 if(buttons&BUTTON_LETHAL) held|=2;
 if(buttons&BUTTON_TACTICAL) held|=4;
 CHECK((ps->weaponAction&WA_HELD_MASK)==(held<<WA_HELD_SHIFT));
 CHECK(!!(ps->weaponAction&WA_ATTACK_HELD)==!!(buttons&BUTTON_ATTACK));
 CHECK(!!(ps->weaponAction&WA_SWAP_HELD)==!!(buttons&BUTTON_WEAPON_SWAP));
 CHECK(!(ps->weaponAction&WA_TYPE_MASK));
}

static void TestDelivery(qboolean perk,int held) {
 bg_class_t kit=Destination(perk);
 char text[BG_CLASS_STRING_SIZE];
 int deadline,prior,empty=0,sprinted=0,oldCommand;
 Draw(WP_SHOTGUN);
 /* A raise would reject melee by itself. Exercise the change's disable
  * with a ready bag, when the menu alone still allows a knife. */
 if(held==BUTTON_MELEE) WaitReady(WP_DEADWEIGHT);
 CHECK(BG_SerializeClass(&kit,text,sizeof(text)));
 Choose(text);
 oldCommand=DW_Command();
 deadline=level.time+DEADWEIGHT_SWAP_MSEC;
 CHECK((ps->weapFlags&ALL_DISABLES)==CHANGE_FLAGS);
 CHECK(!ps->stats[STAT_USE_PROGRESS] && ps->stats[STAT_USE_TARGET]==BG_USE_CHANGE_KIT);
 CHECK(closed==1 && !selected);
 if(!perk && !held) {
  DW_ReplayReset();
  recording=qtrue;
 }
 shooterForward=127;
 prior=ps->eventSequence;
 while(level.time+FRAME<deadline) {
  DW_Next();
  CHECK(DW_Command()==oldCommand && !DW_Buttons());
  Step(held);
  if(ps->weaponstate==WEAPON_DROPPING) {
   CHECK(!empty && BG_HolsterTime(ps)==BG_WeaponDropTime(WP_DEADWEIGHT));
   CHECK(ps->weaponTime>0 && ps->weaponTime<=BG_WeaponDropTime(WP_DEADWEIGHT));
  } else {
   CHECK(ps->weaponstate==WEAPON_LADDER);
   empty++;
  }
  if(ps->pm_flags&PMF_SPRINTING) sprinted++;
  CHECK(ps->stats[STAT_USE_PROGRESS]==(level.time+DEADWEIGHT_SWAP_MSEC-deadline)*1000/DEADWEIGHT_SWAP_MSEC);
  CHECK(ps->stats[STAT_USE_TARGET]==BG_USE_CHANGE_KIT);
  CHECK(ps->stats[STAT_SLOT_PRIMARY]==WP_SHOTGUN && !ps->ammo[WP_THROWING_KNIFE]);
  CHECK((ps->weapFlags&ALL_DISABLES)==CHANGE_FLAGS && !(ps->pm_flags&PMF_ADS));
  CheckHeld(held);
  for(;prior<ps->eventSequence;prior++) {
   int event=ps->events[prior&(MAX_PS_EVENTS-1)];
   CHECK(event!=EV_FIRE_WEAPON && event!=EV_NOAMMO);
  }
 }
 CHECK(empty && ps->origin[0]>0);
 if(held==BUTTON_SPRINT) CHECK(sprinted>0 && (ps->weapFlags&PWF_SPRINT_RELEASE));
 Step(held);
 CHECK(level.time==deadline && selected==1 && selection==SLOT_PRIMARY && !alternate);
 CHECK(ps->weapon==kit.slot[0] && ps->weaponstate==WEAPON_READY && !ps->weaponTime);
 CHECK(!(ps->slotFlags[SLOT_PRIMARY]&BG_GUN_FIRST_DRAW));
 CHECK((ps->slotFlags[SLOT_SECONDARY]&BG_GUN_FIRST_DRAW) && !BG_SlotCommandCurrent(ps,oldCommand));
 CHECK(ps->stats[STAT_SLOT_PRIMARY]==kit.slot[0] && ps->moveClass==BG_WeaponMoveClass(kit.slot[0]));
 CHECK(!!BG_HasPerk(ps,PERK_DEADWEIGHT)==!!perk && BG_HasPerk(ps,PERK_LIGHTWEIGHT));
 CHECK(ps->stats[STAT_SLOT_SECONDARY]==(perk?WP_DEADWEIGHT:kit.slot[1]));
 CHECK(ps->ammo[WP_M40A3]==BG_WeaponMagSize(WP_M40A3));
 CHECK(ps->ammoReserve[WP_M40A3]==BG_WeaponStartReserve(WP_M40A3));
 CHECK(ps->ammo[WP_THROWING_KNIFE]==kit.lethalCount && ps->ammo[WP_FLASH]==kit.tacticalCount);
 CHECK(clients[SHOOTER].knifeMax==BG_ClassEquipmentCount(WP_THROWING_KNIFE));
 CHECK(owner->health==47 && ps->persistant[PERS_SCORE]==5);
 CHECK(clients[SHOOTER].pers.selectedLoadout.slot[0]==WP_SHOTGUN);
 CHECK(!(ps->weapFlags&ALL_DISABLES) && !ps->stats[STAT_USE_PROGRESS] && ps->stats[STAT_USE_TARGET]==-1);
 CheckHeld(held);
 Step(held);
 CheckHeld(held);
 CHECK(ps->weapon==kit.slot[0]);
 if(held==BUTTON_SPRINT) CHECK(ps->weapFlags&PWF_SPRINT_RELEASE);
 if(recording) {
  while(level.time<deadline+KILLCAM_LINGER) Step(0);
  recording=qfalse;
  checks+=DW_Playback(deadline,FRAME);
 }
}

static void TestUse(void) {
 gentity_t *item;
 int i;
 Start(WP_SHOTGUN);
 item=G_DropWeapon(&g_entities[VICTIM],SLOT_SECONDARY);
 CHECK(item);
 G_SetOrigin(item,tv(44,0,20));
 trap_LinkEntity(item);
 CHECK(G_FindWeaponPickup(owner)==&item->s && G_HoldUsable(owner));
 DW_Next(); OpenBag(); WaitReady(WP_DEADWEIGHT);
 CHECK(!G_FindWeaponPickup(owner) && !G_HoldUsable(owner));
 snd.carrier=SHOOTER;
 G_SetOrigin(snd.sites[0],tv(30,0,20));
 CHECK(!G_SNDUsable(owner));
 for(i=0;i<BG_UseHoldTime(BUTTON_USE_RELOAD)+FRAME;i+=FRAME) Step(BUTTON_USE_RELOAD);
 CHECK(item->inuse && !ps->pickupTime && ps->cursorHint==CURSOR_HINT_NONE && !(ps->weapFlags&PWF_USE_RELOAD));
 RunCommand(0);
 CHECK(ps->weapFlags&PWF_USE_RELOAD);
 RunCommand(0);
 CHECK(!(ps->weapFlags&PWF_USE_RELOAD) && ps->weaponstate==WEAPON_READY);
 Choose("0");
 for(i=0;i<BG_UseHoldTime(BUTTON_USE_RELOAD)+FRAME;i+=FRAME) Step(BUTTON_USE_RELOAD);
 CHECK(!G_SNDUsable(owner) && item->inuse && !G_FindWeaponPickup(owner));
 CHECK(ps->stats[STAT_USE_TARGET]==BG_USE_CHANGE_KIT && ps->stats[STAT_USE_PROGRESS]>0);
}

static void TestFollower(void) {
 playerState_t *view=&clients[MATE].ps;
 int deadline;
 Draw(WP_SHOTGUN);
 G_Damage(&g_entities[MATE],&g_entities[VICTIM],&g_entities[VICTIM],NULL,NULL,1000,0,MOD_MACHINEGUN);
 CHECK(!SND_Alive(MATE) && snd.phase==SND_LIVE);
 Step(0);
 CHECK((view->pm_flags&PMF_FOLLOW) && view->clientNum==SHOOTER);
 CHECK(view->weapon==ps->weapon && (view->weapFlags&ALL_DISABLES)==MENU_FLAGS);
 /* Commands and snapshots can arrive together as a player starts following.
  * A viewer must never act on the followed player's menu or selection. */
 DW_PendingSnapshot(view,0);
 DW_ServerCommand("dwmenu 1");
 DW_ServerCommand("dwweapon 0 0");
 CHECK(DW_Ticket()==atoi(ticket) && BG_RequestedWeapon(ps,DW_Command())==WP_DEADWEIGHT);
 DW_PendingSnapshot(ps,SNAPFLAG_REPLAY);
 DW_ServerCommand("dwmenu 1");
 DW_ServerCommand("dwweapon 0 0");
 CHECK(DW_Ticket()==atoi(ticket) && BG_RequestedWeapon(ps,DW_Command())==WP_DEADWEIGHT);
 DW_Snapshot(&snapshot);
 Choose("0");
 deadline=level.time+DEADWEIGHT_SWAP_MSEC;
 while(level.time<deadline) {
  Step(0);
  CHECK(view->weapFlags==ps->weapFlags && view->weapon==ps->weapon);
  CHECK(view->stats[STAT_USE_TARGET]==ps->stats[STAT_USE_TARGET]);
  CHECK(view->stats[STAT_USE_PROGRESS]==ps->stats[STAT_USE_PROGRESS]);
  CHECK(!clients[MATE].deadweightTicket && !clients[MATE].deadweightDeadline);
 }
 CHECK(opened==1 && closed==1 && selected==1 && view->weapon==BG_Class(0)->slot[0]);
}

static void TestMenuActions(void) {
 int before,deadline;
 Draw(WP_SHOTGUN);
 WaitReady(WP_DEADWEIGHT);
 ps->ammo[WP_FLASH]=BG_ClassEquipmentCount(WP_FLASH);
 ps->ammo[WP_THROWING_KNIFE]=BG_ClassEquipmentCount(WP_THROWING_KNIFE);
 Receive();
 Step(BUTTON_TACTICAL);
 CheckHeld(BUTTON_TACTICAL);
 Step(BUTTON_LETHAL);
 CheckHeld(BUTTON_LETHAL);
 CHECK(!ps->grenadeTimeLeft && ps->weapon==WP_DEADWEIGHT);
 Step(0);
 Step(BUTTON_MELEE);
 CHECK(ps->weapon==WP_KNIFE && (ps->weaponAction&WA_TYPE_MASK)==WA_MELEE);
 deadline=level.time+BG_MELEE_TIME+BG_WeaponQuickRaiseTime(WP_DEADWEIGHT)+3*FRAME;
 while((ps->weapon!=WP_DEADWEIGHT || ps->weaponstate!=WEAPON_READY) && level.time<deadline) Step(0);
 CHECK(opened==1 && !closed && (ps->weapFlags&ALL_DISABLES)==MENU_FLAGS);
 CHECK(ps->weapon==WP_DEADWEIGHT && ps->weaponstate==WEAPON_READY);
 shooterForward=127;
 before=ps->origin[0];
 Step(BUTTON_SPRINT);
 CHECK((ps->pm_flags&PMF_SPRINTING) && ps->origin[0]>before);
 CHECK(ps->weaponstate==WEAPON_SPRINT_IN);
}

/* The generic disable applies to a normal gun too. A shot in progress must
 * finish before the drop, then the spent pull holds that drop at one. */
static void TestDisableGate(void) {
 int rounds,deadline;
 Start(WP_G19);
 rounds=ps->ammo[WP_G19]=BG_WeaponMagSize(WP_G19);
 Receive();
 Step(BUTTON_ATTACK);
 CHECK(ps->weaponstate==WEAPON_FIRING && ps->ammo[WP_G19]==rounds-1 && ps->weaponShotCount==1);
 deadline=commandTime+ps->weaponTime;
 ps->weapFlags|=PWF_DISABLE_WEAPONS;
 Receive();
 while(commandTime+spacing<deadline) {
  RunCommand(BUTTON_ATTACK);
  CHECK(ps->weaponstate==WEAPON_FIRING);
 }
 RunCommand(BUTTON_ATTACK);
 CHECK(ps->weaponstate==WEAPON_DROPPING && ps->weaponTime==BG_WeaponDropTime(WP_G19));
 deadline=commandTime+BG_WeaponDropTime(WP_G19);
 while(commandTime<deadline) {
  if(commandTime+spacing>=level.time+FRAME) Step(BUTTON_ATTACK);
  else RunCommand(BUTTON_ATTACK);
 }
 CHECK(ps->weaponstate==WEAPON_DROPPING && ps->weaponTime==1 && BG_LadderHolsterDown(ps));
 Step(BUTTON_ATTACK);
 CHECK(ps->weaponShotCount==1 && ps->ammo[WP_G19]==rounds-1);
 Step(0);
 CHECK(ps->weaponstate==WEAPON_LADDER && !ps->weaponShotCount);

 /* An alternate raise leaves its kind on the gun. A new holster to
  * empty hands uses the same ordinary clock for Pmove and the view. */
 Start(WP_M16);
 DW_Alt(); Step(0); WaitReady(WP_MASTERKEY);
 CHECK(ps->weaponDraw==WDRAW_ALT);
 ps->weapFlags|=PWF_DISABLE_WEAPONS;
 Receive();
 RunCommand(0);
 CHECK(ps->weaponstate==WEAPON_DROPPING && ps->weaponTime==BG_WeaponDropTime(WP_MASTERKEY));
 CHECK(ps->weaponDraw==WDRAW_NORMAL && BG_HolsterTime(ps)==ps->weaponTime);
}

static void TestRepeat(void) {
 char text[BG_CLASS_STRING_SIZE],saved[sizeof(ticket)];
 int deadline;
 Draw(WP_SHOTGUN);
 Q_strncpyz(saved,ticket,sizeof(saved));
 CHECK(BG_SerializeClass(&clients[SHOOTER].pers.selectedLoadout,text,sizeof(text)));
 Choose(text);
 deadline=level.time+DEADWEIGHT_SWAP_MSEC;
 while(level.time<deadline) Step(0);
 CHECK(ps->weapon==WP_SHOTGUN && ps->ammo[WP_SHOTGUN]==BG_WeaponMagSize(WP_SHOTGUN));
 CHECK(ps->ammo[WP_FLASH]==BG_ClassEquipmentCount(WP_FLASH));
 DW_Next(); OpenBag();
 CHECK(opened==2 && strcmp(ticket,saved));
 Q_strncpyz(ticket,saved,sizeof(ticket));
 Choose("back");
 CHECK(closed==1 && selected==1 && (ps->weapFlags&ALL_DISABLES)==MENU_FLAGS);
}

/* Preserve the command's own records across a grant, including bits whose
 * normal lifetimes make them difficult to arrange on a live bag. */
static void TestGrantRecords(void) {
 playerState_t copy;
 bg_class_t kit=Destination(qtrue);
 int slot,old[SLOT_COUNT];
 memset(&copy,0,sizeof(copy));
 copy.weaponShotCount=BG_SHOT_COUNT_MAX;
 copy.grenadeTimeLeft=-1;
 copy.pm_flags=PMF_PENDING_MAG|PMF_ADS;
 BG_ApplyClass(&copy,&kit);
 CHECK(copy.weaponShotCount==BG_SHOT_COUNT_MAX && copy.grenadeTimeLeft==-1);
 CHECK((copy.pm_flags&(PMF_PENDING_MAG|PMF_ADS))==(PMF_PENDING_MAG|PMF_ADS));
 copy.weapFlags=PWF_SELECTOR_HELD|PWF_PENDING_PULL|PWF_SPRINT_RELEASE;
 copy.slotFlags[SLOT_PRIMARY]|=BG_GUN_GENERATION;
 for(slot=0;slot<SLOT_COUNT;slot++) {
  copy.slotFlags[slot]|=BG_GUN_UNCHAMBERED;
  old[slot]=BG_WeaponCommand(&copy,slot,qfalse);
 }
 BG_ChangeClass(&copy,&kit);
 for(slot=0;slot<SLOT_COUNT;slot++) {
  CHECK(!BG_SlotCommandCurrent(&copy,old[slot]));
  CHECK(!(copy.slotFlags[slot]&BG_GUN_UNCHAMBERED));
 }
 CHECK(copy.weaponShotCount==BG_SHOT_COUNT_MAX && copy.grenadeTimeLeft==-1);
 CHECK((copy.pm_flags&(PMF_PENDING_MAG|PMF_ADS))==(PMF_PENDING_MAG|PMF_ADS));
 CHECK(copy.weapFlags==(PWF_SELECTOR_HELD|PWF_PENDING_PULL|PWF_SPRINT_RELEASE));
}

enum stage { OPENING, PICKING, RETURNING, HOLSTERING, WAITING, DUE };
enum stop { DEATH, LEAVE, TEAM, PREMATCH, ROUND_END, FREEZE, GAME_END };

static void TestInterrupt(enum stage stage,enum stop reason) {
 gclient_t *client=&clients[SHOOTER];
 int requests,due;
 Draw(WP_SHOTGUN);
 Com_sprintf(caseText,sizeof(caseText),"stage %d, interruption %d, %dms commands",stage,reason,spacing);
 if(stage==PICKING) WaitReady(WP_DEADWEIGHT);
 if(stage==RETURNING) {
  Choose("back"); Step(0);
  CHECK(client->deadweightReturning);
 }
 if(stage>=HOLSTERING) {
  Choose("0");
  due=level.time+DEADWEIGHT_SWAP_MSEC;
  Step(0);
  CHECK(ps->weaponstate==WEAPON_DROPPING);
  if(stage>=WAITING) {
   while(level.time<due-FRAME && ps->weaponstate!=WEAPON_LADDER) Step(0);
   CHECK(ps->weaponstate==WEAPON_LADDER);
  }
  if(stage==DUE) while(level.time<due-FRAME) Step(0);
 }
 requests=selected;
 switch(reason) {
 case DEATH:
  G_Damage(owner,&g_entities[VICTIM],&g_entities[VICTIM],NULL,NULL,1000,0,MOD_MACHINEGUN);
  CHECK(owner->health<=0);
  break;
 case LEAVE:
  ClientDisconnect(SHOOTER); CHECK(client->pers.connected==CON_DISCONNECTED);
  break;
 case TEAM:
  SetTeam(owner,"blue"); CHECK(client->sess.sessionTeam==TEAM_BLUE);
  break;
 case PREMATCH:
  snd.phase=SND_COUNTDOWN;
  snd.deadline=level.time+DEADWEIGHT_SWAP_MSEC;
  ServerFrame(level.time+FRAME);
  CHECK(Frozen(SHOOTER));
  break;
 case ROUND_END:
  SND_EndRound(TEAM_BLUE,SND_TIME,level.time);
  ServerFrame(level.time+FRAME);
  CHECK(snd.phase==SND_ROUND_OVER && !Frozen(SHOOTER));
  break;
 case FREEZE:
  g_gametype.integer=GT_TEAM;
  level.intermissionQueued=level.time-ROUNDEND_FREEZE_DELAY;
  ServerFrame(level.time+FRAME);
  CHECK(Frozen(SHOOTER));
  break;
 case GAME_END:
  level.intermissionQueued=level.time;
  ServerFrame(level.time+FRAME);
  break;
 }
 Receive();
 CHECK(!client->deadweightTicket && !client->deadweightDeadline && !client->deadweightReturning);
 CHECK(!(ps->weapFlags&ALL_DISABLES) && ps->stats[STAT_USE_TARGET]!=BG_USE_CHANGE_KIT);
 CHECK(!ps->stats[STAT_USE_PROGRESS] && selected==requests);
 CHECK(closed==1);
 Choose("0");
 CHECK(!client->deadweightDeadline);
}

int main(void) {
 static const int rates[]={8,16,33};
 static const int inputs[]={BUTTON_MELEE,BUTTON_LETHAL,BUTTON_TACTICAL,BUTTON_ATTACK,
  BUTTON_WEAPON_SWAP,BUTTON_SPRINT,BUTTON_MELEE|BUTTON_LETHAL|BUTTON_TACTICAL|BUTTON_ATTACK|BUTTON_WEAPON_SWAP};
 int i,j,k;
 /* The published data is checked separately. All command boundaries above
  * are worked out from the same tables the game reads. */
 CHECK(DEADWEIGHT_SWAP_MSEC==6000);
 CHECK(BG_WeaponRaiseTime(WP_DEADWEIGHT)==829 && BG_WeaponFirstRaiseTime(WP_DEADWEIGHT)==829);
 CHECK(BG_WeaponDropTime(WP_DEADWEIGHT)==829 && BG_WeaponQuickDropTime(WP_DEADWEIGHT)==250);
 CHECK(BG_WeaponQuickRaiseTime(WP_DEADWEIGHT)==750 && BG_WeaponSprintInTime(WP_DEADWEIGHT)==300);
 CHECK(BG_WeaponSprintOutTime(WP_DEADWEIGHT)==300 && !BG_WeaponReloadTime(WP_DEADWEIGHT));
 CHECK(!BG_WeaponMagSize(WP_DEADWEIGHT) && !BG_WeaponMaxReserve(WP_DEADWEIGHT));
 CHECK(BG_CancelAutoHolsterWhenEmpty(WP_DEADWEIGHT) && BG_SuppressAmmoReserveDisplay(WP_DEADWEIGHT));
 TestGrantRecords();
 for(i=0;i<ARRAY_LEN(rates);i++) {
  spacing=rates[i];
  TestCancel(qfalse); TestCancel(qtrue);
  TestChoice(); TestEmpty(); TestUse(); TestFollower();
  TestMenuActions(); TestDisableGate(); TestRepeat();
  TestDelivery(qfalse,0);
  for(j=0;j<ARRAY_LEN(inputs);j++) TestDelivery(qtrue,inputs[j]);
  for(j=OPENING;j<=DUE;j++) for(k=DEATH;k<=GAME_END;k++) TestInterrupt(j,k);
 }
 printf("PASS: %d Deadweight command, frame, snapshot, loadout and replay checks\n",checks);
 return 0;
}
