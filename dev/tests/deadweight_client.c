/* A client's public weapon commands operating on playerstate decoded from the
 * server. The module has its own console trap, as it does in the engine. */
#define trap_SendConsoleCommand DW_ClientConsole
#define trap_Argv DW_ClientArgv
#define trap_Argc DW_ClientArgc
#include "../../code/cgame/cg_weapons.c"
cg_t cg;
static snapshot_t net, pending;
static int pressed;
static char argument[3][16];
const char *CG_Argv(int n) {
 if (n<0 || n>=ARRAY_LEN(argument)) abort();
 return argument[n];
}
#ifdef MISSIONPACK
void CG_CenterPrint(const char *text, int y, int width) {
 if (!strstr(text,"class back")) abort();
}
#endif
void DW_ClientConsole(const char *command) {
 if (!strcmp(command, "ui_enddeadweight\n") ||
     !strcmp(command, va("ui_deadweight %i\n",cg.deadweightTicket))) return;
 if (strcmp(command, "_peaceWeaponSwap\n")) abort();
 pressed = BUTTON_WEAPON_SWAP;
}
void DW_DispatchClassCommand(void);
void DW_ServerCommand(const char *text) {
 memset(argument,0,sizeof(argument));
 if (sscanf(text,"%15s %15s %15s",argument[0],argument[1],argument[2])<1) abort();
 DW_DispatchClassCommand();
}
int DW_Ticket(void) { return cg.deadweightTicket; }
void DW_PendingSnapshot(const playerState_t *ps,int flags) {
 pending.ps=*ps; pending.snapFlags=flags; cg.nextSnap=&pending;
}
void DW_Snapshot(const playerState_t *ps) {
 net.ps = *ps; cg.snap = &net; cg.nextSnap=NULL; cg.predictedPlayerState = *ps;
 cg.time = ps->commandTime;
}
void DW_ResetClient(const playerState_t *ps) {
 memset(&cg, 0, sizeof(cg)); cg.clientNum=ps->clientNum; pressed = 0; DW_Snapshot(ps);
 CG_SelectWeaponSlot(ps, ps->stats[STAT_ACTIVE_SLOT]);
}
int DW_Command(void) {
 CG_ValidateWeaponSelect();
 return BG_WeaponCommand(&net.ps,cg.weaponSelectSlot,cg.weaponSelectAlternate);
}
int DW_Buttons(void) { int result=pressed; pressed=0; return result; }
void DW_Next(void) { CG_NextWeapon_f(); }
void DW_Alt(void) { CG_AltWeapon_f(); }
void DW_Empty(void) { CG_OutOfAmmoChange(); }
void DW_Number(int weapon) {
 Com_sprintf(argument[1],sizeof(argument[1]),"%i",weapon);
 CG_Weapon_f();
}
int DW_Lockout(void) { return cg.weaponForcedSelectTime; }
