/* The real server recorder and a viewer in a separate visibility area.
 * The game fixture supplies the shooter's actual end-frame player states. */
#define main ReplayChecks
#define Com_Error ReplayError
#define Com_Printf ReplayPrint
#include "replay_test.c"
#undef main

void DW_ReplayReset(void) { checks=0; Reset(); }

void DW_Record(int time,const playerState_t *ps) {
 sv.time=time;
 players[0]=*ps;
 SV_RecordReplayFrame();
}

int DW_Playback(int grant,int step) {
 int begin=grant+KILLCAM_ROUND_DELAY;
 int end=SV_ReplayStart(0,grant-KILLCAM_REWIND,grant+KILLCAM_LINGER,begin);
 int before=0,after=0,t,offset;
 CHECK(end>begin);
 offset=begin-replay.fromTime;
 for(t=begin;t<end;t+=step) {
  clientSnapshot_t *view;
  int recorded;
  sv.time=t;
  view=Build(3);
  recorded=view->serverTime-offset;
  CHECK(view->snapFlags==SNAPFLAG_REPLAY && view->ps.clientNum==0);
  if(recorded<grant) {
   before++;
   CHECK(view->ps.weapFlags&PWF_DISABLE_WEAPONS);
   CHECK(view->ps.stats[STAT_USE_TARGET]==BG_USE_CHANGE_KIT);
   CHECK(view->ps.stats[STAT_USE_PROGRESS]==
    (recorded-(grant-DEADWEIGHT_SWAP_MSEC))*1000/DEADWEIGHT_SWAP_MSEC);
   CHECK(view->ps.stats[STAT_SLOT_SECONDARY]==WP_DEADWEIGHT);
  } else {
   after++;
   CHECK(!(view->ps.weapFlags&PWF_DISABLE_WEAPONS));
   CHECK(!view->ps.stats[STAT_USE_PROGRESS]);
   CHECK(view->ps.weapon==WP_M40A3 && view->ps.weaponstate==WEAPON_READY);
   CHECK(view->ps.stats[STAT_SLOT_SECONDARY]==WP_MACHINEGUN);
  }
 }
 CHECK(before && after);
 SV_ReplayReset(qfalse);
 return checks;
}
