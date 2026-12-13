/*
===========================================================================
cg_anim.c  --  weapon viewmodel animation state machine

Drives per-weapon skeletal animation via the pose-blending interface
(trap_R_BuildModelPose / trap_R_BlendModelPoses). The result is stored
in cg.weaponPose and passed to the renderer each frame via
refEntity_t::pose.

Layer stack (evaluated low→high, each blended onto the previous):
  LAYER_BASE      idle / fire cycle; always active
  LAYER_MOVE      raise, drop; active during weapon transitions
  LAYER_SPRINT    sprint-in / sprint-loop / sprint-out
  LAYER_RETAINED  current non-reload animation carried through sprint/holster

Each layer has:
  clip     -- index into the weapon's weapAnimClips_t table
  time     -- current position within the clip (ms)
  weight   -- current blend weight [0..1]
  target   -- weight we're lerping toward
  speed    -- weight lerp speed (units/ms)
===========================================================================
*/

#include "cg_local.h"

// ---------------------------------------------------------------------------
// Clip indices used by the viewmodel config.
// ---------------------------------------------------------------------------
#define WANIM_IDLE          0
#define WANIM_FIRE          1
#define WANIM_RAISE         2
#define WANIM_DROP          3
#define WANIM_RELOAD_START  4       // matches RSEQ_START
#define WANIM_RELOAD_LOOP   5       // matches RSEQ_LOOP  (one shell per pass)
#define WANIM_RELOAD_END    6       // matches RSEQ_END
#define WANIM_SPRINT_IN     7
#define WANIM_SPRINT_LOOP   8
#define WANIM_SPRINT_OUT    9
#define WANIM_FIRST_RAISE    10
#define WANIM_ALT_RAISE      11      // MW2's alt switch: the raise that ends a mode change
#define WANIM_SELECT_AUTO    12
#define WANIM_SELECT_SEMI    13
#define WANIM_CHARGE_RAISE   14      // MW2's lunge (weapAnim 9): the knife's draw, optional (raise)
#define WANIM_CHARGE_FIRE    15      // and the rest of its time after the hit, optional (fire)
#define WANIM_COUNT          16

#define ANIM_LAYER_COUNT    4
#define LAYER_BASE          0
#define LAYER_MOVE          1
#define LAYER_SPRINT        2
#define LAYER_RETAINED      3
#define RETAINED_BLEND_SPEED 0.0125f // 80ms picture release; never a gameplay lock
#define MOVE_BLEND_SPEED     0.025f  // 40ms move-layer crossfade into or out of idle
#define FORCE_IDLE_MS        500.0f  // MW2's forced-idle transition (the float at iw4x 0x711ddc)
#define FORCE_IDLE_FLOOR     0.001f  // where MW2 starts a weight of 0 on its way up (0x652380)
#define RETURN_BLEND_MSEC    100.0f  // release a completed/interrupted base action

// How the move layer's clip clock is driven. Every mode is picture only: the
// gameplay lock decides readiness, and these only decide where the gun is drawn.
#define MOVE_FIT_NONE        0
#define MOVE_FIT_FORWARD     1   // clip runs to its end over the gameplay lock
#define MOVE_FIT_REVERSE     2   // a draw a holster interrupted runs back to its start
#define MOVE_FIT_FORCED_IDLE 3   // a cancelled holster plays on while idle takes its weight (MW2's)
#define MOVE_FIT_CUT         4   // a drop cut in from its first frame at the whole drop's rate (MW2's)

// Which side of a joint's rotation a layer mixed over tracks adds
// (CG_WeapAnim_MixTracks). Picture only.
#define MIX_SIDE_STORED      0   // the side its clip stores: MW2's sum
#define MIX_SIDE_PICK        1   // the side nearer what is under it, taken by the next pose built
#define MIX_SIDE_HELD        2   // the side taken, for as long as this blend lasts

typedef struct {
	int     firstFrame;
	int     numFrames;
	float   framerate;      // frames per second
	qboolean loop;
} weapAnimClip_t;

typedef struct {
	weapAnimClip_t clips[WANIM_COUNT];
	qboolean tracks;        // every clip's rotations are a continuous track (the config's "tracks" line)
} weapAnimDef_t;

typedef struct {
	int     clip;           // WANIM_* index
	float   time;           // ms within clip
	float   startFraction;  // picture-only reversal point for sprint/raise/drop transitions
	float   weight;
	float   targetWeight;
	float   blendSpeed;     // weight units per ms
	int     fit;            // MOVE_FIT_* (move layer only)
	float   step;           // clip ms its own clock moved it by in the last update
	float   rate;           // MOVE_FIT_FORCED_IDLE: clip ms per ms; -1 for a draw running back down
	float   fadeTime;       // MOVE_FIT_FORCED_IDLE: ms since it began
	float   fadeFrom;       // MOVE_FIT_FORCED_IDLE: the weight it began with
	qboolean mixTracks;     // mixed MW2's way over what is under it: set by its forced idle, until a clip fades in on it again
	int     mixSide;        // MIX_SIDE_*: which side of each joint that mix adds
	float   cutTime, cutLength;	// MOVE_FIT_CUT: real ms since the cut, and the drop's whole time
} animLayer_t;

// Per-weapon animation definitions.
// All zeroed = no IQM animation yet; blend tree falls back to frame-number path.
static weapAnimDef_t bg_weapAnimDefs[WP_NUM_WEAPONS];
static qboolean      bg_weapAnimDefsLoaded = qfalse;

// Active layer state for the local player's viewmodel.
static animLayer_t   cg_weapLayers[ANIM_LAYER_COUNT];
static int           cg_weapAnimWeapon = WP_NONE;   // weapon these layers belong to
static int           cg_weapAnimChangeTime;         // cg.time the picture first showed it
static qboolean      cg_retainedActive, cg_retainedDrop, cg_previousSprint, cg_previousDrop;
static qboolean      cg_retainedStandIn;	// the holster it is kept through began with the sprint over
static float         cg_retainedRate = 1.0f;
static qboolean      cg_animContextValid;
static int           cg_animClient, cg_animSpawn, cg_animTeleport, cg_animSlot, cg_animAttachments;
static int           cg_dropLock, cg_dropDuration;	// the drop as last fitted
static float         cg_ladderLower, cg_ladderLowerFrom;	// the ladder holster's own lowering, on screen and where its return began
static float         cg_ladderLowerStart;	// the lowering on screen when the holster now going down began
static qboolean      cg_ladderHolster;	// the last picture was a ladder holster going down or hung
static qboolean      cg_ladderStowed;	// the last picture was a ladder holster run out, the gun out of view
// Base-action releases start from the last picture, including a blend already
// in progress. A cancelled holster is the move layer's forced idle instead.
static qboolean      cg_lastFrameValid, cg_lastPoseValid, cg_returnPoseValid;
static refEntity_t   cg_lastFrame, cg_returnSource;
static modelPose_t   cg_returnPose;
static int           cg_returnFrame;
static qboolean      cg_previousBaseAction;
static float         cg_returnTime;
static qboolean      cg_animTimeValid;
static int           cg_animUpdateTime;
// A correction that puts down a gun other than the one you were shown
// (cg_weappicture.c): the state it asked a cut for, and whether the frame
// being built draws it.
static qboolean      cg_cutPending, cg_cutNow;
static int           cg_cutCommandTime, cg_cutWeapon, cg_cutSlot;
// The joints the move layer's mix adds the other way round from how its clip
// stores them (MIX_SIDE_HELD).
static byte          cg_mixFlip[MAX_MODEL_JOINTS];

static qboolean CG_WeapAnim_SampleLayers(const weapAnimDef_t *def, refEntity_t *entity);

// Start the 100ms pose release from the picture last drawn.
static void CG_WeapAnim_ReleaseLastPicture(void) {
	if (!cg_lastFrameValid) return;
	cg_returnSource = cg_lastFrame;
	cg_returnFrame = cg_lastFrame.backlerp >= .5f ? cg_lastFrame.oldframe : cg_lastFrame.frame;
	cg_returnPoseValid = cg_lastPoseValid;
	if (cg_returnPoseValid) cg_returnPose = cg.weaponPose;
	cg_returnTime = 0;
}

static void CG_WeapAnim_ResetReturn(void) {
	cg_lastFrameValid = cg_lastPoseValid = cg_returnPoseValid = qfalse;
	cg_returnTime = RETURN_BLEND_MSEC;
	cg_previousBaseAction = qfalse;
	cg_animTimeValid = qfalse;
}

// The fire clip is the gun's picture: the shot, the action, and the command
// between them, where pmove has the shot READY owing its action with the
// clip's clock at the open note (BG_ShotAwaitsAction, MW2's READY command).
// On a pump gun the shot and the action are one authored animation, so the
// picture keeps running across that command instead of easing out into idle.
// MW2's dry fire out of the last round's shot (BG_DryFiring) is FIRING with
// the idle playing (PM_Weapon_CheckFiringAmmo, 5770a0): no fire clip.
// The SF (the G19's select-fire switch) is worked as a bolt is
// (WEAPON_BOLTING), so it is an action's clip to everything here; only the
// clip drawn is its own.
static qboolean CG_WeapAnim_FireClip(const playerState_t *ps) {
	return ( ps->weaponstate == WEAPON_FIRING && !BG_DryFiring(ps) ) ||
		ps->weaponstate == WEAPON_BOLTING || BG_ShotAwaitsAction(ps);
}

// What a base-action release eases out of: a reload or an action's clip.
static qboolean CG_WeapAnim_BaseAction(const playerState_t *ps) {
	return ps->weaponstate == WEAPON_RELOADING || CG_WeapAnim_FireClip(ps);
}

static int CG_WeapAnim_DrawClip(const weapAnimDef_t *def, const playerState_t *ps) {
	if (ps->weaponDraw == WDRAW_ALT && def->clips[WANIM_ALT_RAISE].numFrames > 0) return WANIM_ALT_RAISE;
	return ps->weaponDraw == WDRAW_FIRST && def->clips[WANIM_FIRST_RAISE].numFrames > 0 ? WANIM_FIRST_RAISE : WANIM_RAISE;
}

// ---------------------------------------------------------------------------
// Clip definitions.
//
// A clip is four numbers: where it starts in the IQM's frame list, how many
// frames it runs, its playback rate, and whether it loops.
//
// Everything starts zeroed and numFrames 0 means "no data" - that clip is
// skipped and the legacy torso path is used instead. So a weapon can be filled
// in one animation at a time rather than being all-or-nothing.
//
// Duration in ms is numFrames / framerate * 1000. That is the SAME number that
// belongs in the reload note table in bg_pmove.c, so the picture and the
// gameplay agree by construction instead of being tuned to match.
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// CG_WeapAnim_Init
// Called once on cgame init.
// ---------------------------------------------------------------------------
void CG_WeapAnim_Init( void ) {
	Com_Memset( bg_weapAnimDefs, 0, sizeof(bg_weapAnimDefs) );
	CG_WeapAnim_Reset();
	bg_weapAnimDefsLoaded = qtrue;
}

// Discard pose ownership at a camera cut without losing registered clips.
void CG_WeapAnim_Reset( void ) {
	Com_Memset( cg_weapLayers,   0, sizeof(cg_weapLayers) );
	cg_weapAnimWeapon = WP_NONE;
	cg_retainedActive = cg_retainedDrop = cg_retainedStandIn = cg_previousSprint = cg_previousDrop = qfalse;
	cg_animContextValid = qfalse;
	cg_dropLock = cg_dropDuration = 0;
	cg_ladderLower = cg_ladderLowerFrom = cg_ladderLowerStart = 0.0f;
	cg_ladderHolster = cg_ladderStowed = qfalse;
	cg_cutPending = cg_cutNow = qfalse;
	CG_WeapAnim_ResetReturn();
}

// ---------------------------------------------------------------------------
// CG_WeapAnim_WeaponChanged
// Reset layer state when the player switches weapons.
// ---------------------------------------------------------------------------
static void CG_WeapAnim_WeaponChanged( int weapon ) {
	Com_Memset( cg_weapLayers, 0, sizeof(cg_weapLayers) );
	cg_retainedActive = cg_retainedDrop = cg_retainedStandIn = cg_previousSprint = cg_previousDrop = qfalse;
	cg_retainedRate = 1.0f;
	cg_ladderLower = cg_ladderLowerFrom = cg_ladderLowerStart = 0.0f;
	cg_ladderHolster = cg_ladderStowed = qfalse;
	CG_WeapAnim_ResetReturn();

	// Start with idle on base layer at full weight.
	cg_weapLayers[LAYER_BASE].clip         = WANIM_IDLE;
	cg_weapLayers[LAYER_BASE].weight       = 1.0f;
	cg_weapLayers[LAYER_BASE].targetWeight = 1.0f;
	cg_weapLayers[LAYER_BASE].blendSpeed   = 10.0f;

	// Start raise on the move layer, blend in fast.
	cg_weapLayers[LAYER_MOVE].clip         = WANIM_RAISE;
	cg_weapLayers[LAYER_MOVE].weight       = 0.0f;
	cg_weapLayers[LAYER_MOVE].targetWeight = 1.0f;
	cg_weapLayers[LAYER_MOVE].blendSpeed   = 8.0f;
	cg_weapLayers[LAYER_SPRINT].blendSpeed = 0.02f;

	cg_weapAnimWeapon = weapon;
	cg_weapAnimChangeTime = cg.time;
}

// ---------------------------------------------------------------------------
// CG_WeapAnim_ClipLength
// Duration of a clip in ms. 0 when the weapon has no animation data yet.
// ---------------------------------------------------------------------------
static float CG_WeapAnim_ClipLength( const weapAnimDef_t *def, int clip ) {
	const weapAnimClip_t *c;

	if ( clip < 0 || clip >= WANIM_COUNT ) {
		return 0.0f;
	}
	c = &def->clips[clip];
	if ( c->numFrames <= 0 || c->framerate <= 0.0f ) {
		return 0.0f;
	}
	return (float)c->numFrames * ( 1000.0f / c->framerate );
}

// Transition clips interpolate between their first and last authored poses.
// There are numFrames-1 intervals between those poses, even though the clip's
// metadata duration includes the final frame. Use that span when mapping a
// normalized transition/reversal, so unequal entry/exit frame counts agree.
static float CG_WeapAnim_LastFrameTime( const weapAnimDef_t *def, int clip ) {
	const weapAnimClip_t *c;
	if ( clip < 0 || clip >= WANIM_COUNT ) return 0.0f;
	c = &def->clips[clip];
	if ( c->numFrames < 2 || c->framerate <= 0.0f ) return 0.0f;
	return (float)(c->numFrames - 1) * (1000.0f / c->framerate);
}

// The stretch of a clip its own clock runs over: a sprint entry or exit maps
// onto its first-to-last authored poses, every other clip onto its length.
static float CG_WeapAnim_ClockSpan( const weapAnimDef_t *def, int clip ) {
	return clip == WANIM_SPRINT_IN || clip == WANIM_SPRINT_OUT ?
		CG_WeapAnim_LastFrameTime( def, clip ) : CG_WeapAnim_ClipLength( def, clip );
}

// ---------------------------------------------------------------------------
// CG_WeapAnim_TransitionBusy
//
// Whether a one-shot has reached its end. A retained holster is allowed to
// keep that endpoint; otherwise normal sprint presentation can take over.
// ---------------------------------------------------------------------------
static qboolean CG_WeapAnim_TransitionBusy( const weapAnimDef_t *def, const animLayer_t *l ) {
	float len = CG_WeapAnim_ClipLength( def, l->clip );

	if ( len <= 0.0f ) {
		return qfalse;			// no data - never blocks
	}
	return ( l->weight > 0.0f && l->time < len );
}

// ---------------------------------------------------------------------------
// CG_WeapAnim_PlayLayer
// Point a layer at a clip. Restart on a clip change or reactivation after its
// release; repeated active requests do not stutter the animation.
// ---------------------------------------------------------------------------
static void CG_WeapAnim_PlayLayer( animLayer_t *l, int clip ) {
	if ( l->clip != clip || l->targetWeight <= 0.0f ) {
		l->clip = clip;
		l->time = 0.0f;
		l->startFraction = 0.0f;
		l->mixTracks = qfalse;
	}
	l->targetWeight = 1.0f;
}

static qboolean CG_WeapAnim_Retainable(int clip) {
	return clip != WANIM_IDLE && (clip < WANIM_RELOAD_START || clip > WANIM_RELOAD_END);
}

static qboolean CG_WeapAnim_IsDrawClip(int clip) {
	return clip == WANIM_RAISE || clip == WANIM_FIRST_RAISE || clip == WANIM_ALT_RAISE;
}

// A holster starts from the pose on screen, never from a clip's first frame.
// Interrupting an unfinished draw takes the gun back down the way it came. A gun
// at rest starts the drop clip over, faded in from idle; so does one still in a
// forced idle, whose caller released it from the pose on screen first.
static void CG_WeapAnim_BeginHolster(const weapAnimDef_t *def, animLayer_t *move) {
	float len = CG_WeapAnim_ClipLength(def, move->clip);
	qboolean shown = move->weight > 0.0f && move->targetWeight > 0.0f && len > 0.0f;

	if (shown && CG_WeapAnim_IsDrawClip(move->clip) && move->time < len) {
		move->fit = MOVE_FIT_REVERSE;
		move->startFraction = move->time / len;
	} else if (shown && move->clip == WANIM_DROP) {
		move->fit = MOVE_FIT_FORWARD;
		move->startFraction = move->time / len;
		if (move->startFraction > 1.0f) move->startFraction = 1.0f;
	} else {
		move->clip = WANIM_DROP;
		move->time = 0.0f;
		move->startFraction = 0.0f;
		move->fit = MOVE_FIT_FORWARD;
		move->mixTracks = qfalse;
	}
	move->targetWeight = 1.0f;
}

// MW2 draws its viewmodel from the predicted state every frame
// (WeaponRunXModelAnims, 0x59B5E0, on cg.predictedPlayerState). A drop starts
// where prediction starts one: from the clip's first frame, at full weight
// with no transition and every other animation let go (StartWeaponAnim,
// 0x59B3C0-0x59B40B), played at the rate that stretches the clip over the
// state's whole time (GetWeaponAnimRate, 0x59B1F0), however much of it the
// server has already run. Peace's picture flows instead (BeginHolster above)
// and keeps MW2's start for one case only, the owner's choice: prediction
// corrected so that it puts down a gun other than the one you were shown (a
// gun change, or a knife or equipment, taken back), so that no pose of that
// gun is on screen to flow from (cg_weappicture.c). Pmove ends the drop
// where it ends, and the next gun's draw then cuts the clip short.
static void CG_WeapAnim_CutToDrop(const playerState_t *ps, animLayer_t *move) {
	int i;
	for (i = LAYER_MOVE; i < ANIM_LAYER_COUNT; i++) {
		cg_weapLayers[i].weight = cg_weapLayers[i].targetWeight = 0.0f;
	}
	cg_retainedActive = cg_retainedDrop = cg_retainedStandIn = qfalse;
	move->clip = WANIM_DROP;
	move->time = move->startFraction = 0.0f;
	move->weight = move->targetWeight = 1.0f;
	move->fit = MOVE_FIT_CUT;
	move->cutTime = 0.0f;
	move->cutLength = (float)BG_HolsterTime(ps);
}

// BG_HolsterTime handed the running drop to another rule (a grenade keeping a
// heavy holster, once less of it is left than a quick drop; a ladder's
// holster left toward another gun), or a snapshot shows its lock restamped.
// (A ladder grabbed during a drop restamps nothing: PM_LadderKeepsDrop.)
// Carry on from where the old fit has the picture, so the rest of the clip
// spans what is left of the lock. The fit stays BG_HolsterTime.
static float CG_WeapAnim_DropFit(const animLayer_t *move, float f) {
	if (f < 0.0f) f = 0.0f;
	if (f > 1.0f) f = 1.0f;
	return move->fit == MOVE_FIT_REVERSE ? move->startFraction * (1.0f - f) :
		move->startFraction + (1.0f - move->startFraction) * f;
}
static void CG_WeapAnim_ReanchorDrop(const playerState_t *ps, animLayer_t *move, int msec) {
	int duration = BG_HolsterTime(ps);
	// The old fit runs on by this frame at most: a lock found lower than the
	// frame's step leaves it must not skip the picture.
	int lock = ps->weaponTime > cg_dropLock - msec ? ps->weaponTime : cg_dropLock - msec;
	float p, f;
	if (lock > cg_dropLock) lock = cg_dropLock;
	if (duration <= 0 || cg_dropDuration <= 0) return;
	p = CG_WeapAnim_DropFit(move, 1.0f - (float)lock / cg_dropDuration);
	f = 1.0f - (float)ps->weaponTime / duration;
	if (f < 0.0f) f = 0.0f;
	if (f > 0.99f) f = 0.99f;
	// Unclamped: a fit made longer at the same lock anchors outside [0,1] (below
	// for a forward drop, above for a reversed draw); the fraction drawn stays
	// in it and runs on at the old rate.
	move->startFraction = move->fit == MOVE_FIT_REVERSE ? p / (1.0f - f) : (p - f) / (1.0f - f);
}

// Gameplay cancelled the holster (Y back to the gun in hand): the gun is ready
// at once, and the picture is MW2's forced idle. MW2's pmove asks its viewmodel
// for it on that command (PM_Weapon_CheckForChangeWeapon, iw4x
// 0x578d0e-0x578d46). WeaponRunXModelAnims (0x59b5e0) then starts idle over 0.5s
// if any weapon animation has not finished, and at once if all have
// (XAnimHasFinished, 0x4166b0: at its end, or a loop on the update that wrapped
// it). StartWeaponAnim (0x59b270) gives every other animation a goal weight of
// 0 over that time and a rate of 1, so what was on screen is not stopped: it
// plays on at its authored speed while its weight falls in a straight line and
// idle's rises (XAnimUpdateInfoInternal, 0x652b50).
//
// MW2 has no test for which animation that is, and neither has this. A holster
// begun while sprinting starts no drop animation there (PM_BeginWeaponChange,
// 0x57611e), which is the retained layer here: the animation left running, and
// blended into idle by this, can be a sprint carry, a sprint entry, a shot, or
// a raise the sprint never took. See dev/MW2_VIEWMODEL_ANIM.md.
//
// qfalse when nothing is still running: the layer is not shown, or its clip has
// finished. The caller lets it go as it lets any finished clip go.
static qboolean CG_WeapAnim_BeginForcedIdle(const weapAnimDef_t *def, animLayer_t *l, qboolean reversed, qboolean standIn) {
	float span = CG_WeapAnim_ClockSpan(def, l->clip);

	if (l->weight <= 0.0f || l->targetWeight <= 0.0f || span <= 0.0f) return qfalse;
	if (def->clips[l->clip].loop) {
		if ((int)(l->time / span) != (int)((l->time - l->step) / span)) return qfalse;
	} else if (reversed ? l->time <= 0.0f : l->time >= span) {
		return qfalse;
	}
	l->rate = reversed ? -1.0f : 1.0f;
	l->fadeTime = 0.0f;
	l->fadeFrom = l->weight;
	l->fit = MOVE_FIT_FORCED_IDLE;
	// MW2 adds what it was playing to idle's, and two pictures here are not
	// what it would have been playing: a draw run back down, Peace's own
	// picture of a holster that interrupts a draw, and a clip kept through a
	// holster begun with the sprint over (standIn). MW2 cuts to its drop
	// animation in both (StartWeaponAnim with no transition; only a holster
	// begun while sprinting starts none, PM_BeginWeaponChange 0x57611e), and a
	// drop starts where idle stands, on idle's side. Their keys are not what
	// MW2 would be adding, so they go the short way: over tracks each joint is
	// added on the side nearer idle's as this begins, and that side is kept.
	// The clip plays on, and a gun's pullout swings it through more than half
	// a turn: chosen again on every frame, the nearer side would change as the
	// clip passed half a turn from idle, and the picture would jump there.
	l->mixTracks = def->tracks;
	l->mixSide = reversed || standIn ? MIX_SIDE_PICK : MIX_SIDE_STORED;
	// MW2 starts idle from its first frame. Where idle is hidden under the clip
	// that costs nothing; under a clip still fading in it would jump.
	if (l->fadeFrom >= 1.0f) cg_weapLayers[LAYER_BASE].time = 0.0f;
	return qtrue;
}

// Something else takes the picture from a forced idle: another holster, a
// raise, a sprint, a reload. MW2 starts every animation but idle with no
// transition, so it cuts to it; here it is released from the pose on screen.
// A shot is not this: it takes the picture over as it always has.
static void CG_WeapAnim_EndForcedIdle(animLayer_t *move) {
	if (move->fit != MOVE_FIT_FORCED_IDLE) return;
	CG_WeapAnim_ReleaseLastPicture();
	move->weight = move->targetWeight = 0.0f;
	move->fit = MOVE_FIT_NONE;
}

// Sprint does not erase an in-flight action. Carry its presentation forward;
// a holster then owns that same clip until its destination completes. This is
// independent of pmove's busy/note clocks and cannot confer weapon readiness.
static void CG_WeapAnim_UpdateRetention(const weapAnimDef_t *def, const playerState_t *ps, int msec) {
	animLayer_t *retained = &cg_weapLayers[LAYER_RETAINED];
	qboolean sprinting = (ps->pm_flags & PMF_SPRINTING) ||
		ps->weaponstate == WEAPON_SPRINT_IN || ps->weaponstate == WEAPON_SPRINTING;
	qboolean dropping = ps->weaponstate == WEAPON_DROPPING;
	qboolean released = qfalse;
	// A holster keeps its source through its whole duration, also once a quick
	// action takes over where it goes (pmove keeps or shortens that same drop).
	// A quick action still never starts a retention or becomes its source.
	qboolean holding = cg_retainedActive && cg_retainedDrop && dropping;
	qboolean forbidden = ((ps->weaponAction & WA_TYPE_MASK) && !holding) || BG_IsActionWeapon(ps->weapon) ||
		ps->weaponstate == WEAPON_RELOADING ||
		ps->weaponstate == WEAPON_LADDER || ps->stats[STAT_HEALTH] <= 0;
	int i, source = -1;
	qboolean entry = qfalse;
	retained->blendSpeed = RETAINED_BLEND_SPEED;

	if (forbidden) {
		cg_retainedActive = qfalse;
		retained->weight = retained->targetWeight = 0;
	} else if (cg_retainedActive) {
		if (dropping && !cg_retainedDrop) {
			cg_retainedDrop = qtrue;
			cg_retainedStandIn = !sprinting;
		}
		if ((cg_retainedDrop && !dropping) || (!cg_retainedDrop && !sprinting) ||
			(!dropping && !def->clips[retained->clip].loop &&
			 !CG_WeapAnim_TransitionBusy(def, retained))) {
			cg_retainedActive = qfalse;
			// A cancelled holster hands the picture it actually carried to the
			// same forced idle as any cancelled drop, whatever that picture is.
			if (cg_retainedDrop && ps->weaponstate == WEAPON_READY &&
				CG_WeapAnim_BeginForcedIdle(def, retained, qfalse, cg_retainedStandIn)) {
				cg_weapLayers[LAYER_MOVE] = *retained;
				retained->weight = 0;
			}
			retained->targetWeight = 0;
			released = qtrue;
		}
	}

	if (!forbidden && !released && !cg_retainedActive && retained->targetWeight <= 0 &&
		((sprinting && !cg_previousSprint) || (dropping && (cg_previousSprint ||
		 (cg_weapLayers[LAYER_SPRINT].weight > 0 && cg_weapLayers[LAYER_SPRINT].targetWeight > 0))))) {
		// Choose the animation the player actually saw, not the newly requested
		// weapon state. Reload clips cannot become a retained source.
		for (i=LAYER_BASE; i<=LAYER_SPRINT; i++) {
			animLayer_t *l = &cg_weapLayers[i];
			// A forced idle is on its way out; it is not an action to carry.
			// A holster still fading in from idle is already the action on screen.
			// A draw a holster is running back down is that holster's own picture
			// (MW2's drop animation, which a sprint begun in it leaves running:
			// PM_Weapon_CheckForSprint returns in DROPPING, 0x578060). It goes on
			// down on the move layer; carried, it would come back up.
			if (l->fit == MOVE_FIT_FORCED_IDLE || l->fit == MOVE_FIT_REVERSE) continue;
			if ((l->weight >= .5f || (i == LAYER_MOVE && l->weight > 0)) && l->targetWeight > 0 &&
				CG_WeapAnim_ClipLength(def, l->clip) > 0) source = i;
		}
		// Initial pullout can coincide with the first rendered frame.
		if ((source < 0 || cg_weapLayers[source].clip == WANIM_IDLE) &&
			ps->weaponstate == WEAPON_RAISING && sprinting) {
			animLayer_t *move = &cg_weapLayers[LAYER_MOVE];
			move->clip = CG_WeapAnim_DrawClip(def, ps);
			move->time = (BG_WeaponDrawTime(ps) > 0 ? 1.0f - (float)ps->weaponTime / BG_WeaponDrawTime(ps) : 1.0f) *
				CG_WeapAnim_ClipLength(def, move->clip);
			source = LAYER_MOVE;
		}
		// A holster and a sprint first seen together, the gun at rest. MW2's
		// sprint check runs before its change check (PM_Weapon, 0x44c4ca and
		// 0x44c4d7): the sprint's entry starts, and the change after it starts no
		// drop animation while sprinting (PM_BeginWeaponChange, 0x57611e), so the
		// entry is what plays on through the holster. The state here is only
		// the holster's, which hid the sprint's own; the entry began with it.
		if ((source < 0 || cg_weapLayers[source].clip == WANIM_IDLE) && dropping && !cg_previousDrop &&
			sprinting && !cg_previousSprint && CG_WeapAnim_LastFrameTime(def, WANIM_SPRINT_IN) > 0.0f) {
			CG_WeapAnim_PlayLayer(&cg_weapLayers[LAYER_SPRINT], WANIM_SPRINT_IN);
			source = LAYER_SPRINT;
			entry = qtrue;
		}
		// Sprint-to-sprint changes already preserve continuity by reversing the
		// posture layer. Retain across competing owners, not within that layer.
		if (source >= 0 && (source != LAYER_SPRINT || dropping) &&
			CG_WeapAnim_Retainable(cg_weapLayers[source].clip) &&
			CG_WeapAnim_ClipLength(def, cg_weapLayers[source].clip) > 0) {
			int duration = 0;
			float length;
			*retained = cg_weapLayers[source];
			retained->weight = retained->targetWeight = 1;
			retained->blendSpeed = RETAINED_BLEND_SPEED;
			cg_retainedActive = qtrue;
			cg_retainedDrop = dropping;
			cg_retainedStandIn = dropping && !sprinting;
			cg_retainedRate = 1;
			length = CG_WeapAnim_ClipLength(def, retained->clip);
			switch (retained->clip) {
			case WANIM_RAISE: duration = BG_WeaponRaiseTime(ps->weapon); break;
			case WANIM_FIRST_RAISE: duration = BG_WeaponFirstRaiseTime(ps->weapon); break;
			case WANIM_ALT_RAISE: duration = BG_WeaponAltRaiseTime(ps->weapon); break;
			case WANIM_DROP: duration = BG_WeaponDropTime(ps->weapon); break;
			case WANIM_FIRE: duration = BG_WeaponFireLength(ps->weapon); break;
			case WANIM_SELECT_AUTO: case WANIM_SELECT_SEMI: duration = BG_ActionLength(ps); break;
			case WANIM_SPRINT_IN:
				duration = BG_WeaponSprintInTime(ps->weapon);
				length = CG_WeapAnim_LastFrameTime(def, retained->clip); break;
			case WANIM_SPRINT_OUT:
				duration = BG_WeaponSprintOutTime(ps->weapon);
				length = CG_WeapAnim_LastFrameTime(def, retained->clip); break;
			}
			if (duration > 0) cg_retainedRate = length / duration;
			if (entry) {
				// It is as far in as the holster is; this update's own step,
				// added below, is already in that.
				int elapsed = BG_HolsterTime(ps) - ps->weaponTime;
				retained->time = (float)((elapsed > 0 ? elapsed : 0) - msec) * cg_retainedRate;
			}
		}
	}
	// Actual fire owns the picture immediately; a cosmetic blend is not a lock.
	if (!cg_retainedActive && ps->weaponstate == WEAPON_FIRING)
		retained->weight = retained->targetWeight = 0;
	cg_previousSprint = sprinting && !forbidden;
	cg_previousDrop = dropping;
}

// ---------------------------------------------------------------------------
// CG_WeapAnim_UpdateLayers
// Called every frame with current weapon state. Updates layer weights and
// clip times based on weaponstate, sprint flag, etc.
// ---------------------------------------------------------------------------
static void CG_WeapAnim_UpdateLayers( const weapAnimDef_t *def, playerState_t *ps, int msec ) {
	animLayer_t *base   = &cg_weapLayers[LAYER_BASE];
	animLayer_t *move   = &cg_weapLayers[LAYER_MOVE];
	animLayer_t *sprint = &cg_weapLayers[LAYER_SPRINT];
	animLayer_t *posture = NULL;
	int i;
	int baseClip = WANIM_IDLE;

	// Normal layers follow state; a retained source owns only the picture.
	// Its authored loop flag decides whether to loop or hold the final frame.
	qboolean swapping    = ( ps->weaponstate == WEAPON_RAISING ||
	                         ps->weaponstate == WEAPON_DROPPING );
	CG_WeapAnim_UpdateRetention(def, ps, msec);
	// Only a posture still on screen can supply a reversal point. Inactive
	// layers retain their clip clocks, but those clocks are not a visible pose.
	for (i = LAYER_MOVE; i < ANIM_LAYER_COUNT; i++) {
		animLayer_t *l = &cg_weapLayers[i];
		// A faint carry/action overlay is still fading to the underlying pose;
		// promoting it to a full-weight entry would jump back into that pose.
		// (A forced idle is such a fade from its first frame: MW2's floor.)
		if (l->weight >= 1.0f && (l->clip == WANIM_SPRINT_IN || l->clip == WANIM_SPRINT_OUT))
			posture = l;
	}

	// -- Base layer: swap between idle and fire --
	// Firing and pumping share one clip. On a pump gun the shot and the action
	// working are a single authored animation; the split into two states is a
	// gameplay distinction, not a second piece of art, so the picture just
	// keeps running across the boundary, the shot's READY command included.
	// The SF plays its own clip, the way it moves.
	if ( ps->weaponstate == WEAPON_BOLTING && BG_IS_SELECT_SEQ( ps->weaponAnimSeq ) ) {
		baseClip = ps->weaponAnimSeq == ASEQ_SELECT_AUTO ? WANIM_SELECT_AUTO : WANIM_SELECT_SEMI;
	} else if ( CG_WeapAnim_FireClip( ps ) ) {
		baseClip = WANIM_FIRE;
	} else if ( ps->weaponstate == WEAPON_RELOADING ) {
		// The reload is segmented in pmove, so the picture follows the same
		// segment rather than playing one clip over the whole thing. A magazine
		// gun only ever uses LOOP, so it needs no special handling here.
		if ( ps->weaponAnimSeq == RSEQ_START ) {
			baseClip = WANIM_RELOAD_START;
		} else if ( ps->weaponAnimSeq == RSEQ_END ) {
			baseClip = WANIM_RELOAD_END;
		} else {
			baseClip = WANIM_RELOAD_LOOP;
		}
	}
	CG_WeapAnim_PlayLayer( base, baseClip );

	// -- Move layer: raise / drop transitions --
	// Outside sprint retention, a new transition replaces the old one normally,
	// but always from the pose on screen: YY must flow, never snap.
	if ( !swapping && (ps->weaponstate == WEAPON_READY ||
	                         ps->weaponstate == WEAPON_FIRING ||
	                         ps->weaponstate == WEAPON_BOLTING) ) {
		// Gameplay has released the transition (including a reversed holster).
		// Ready means ready: the clip is never a lock, and a shot takes the
		// picture over at once.
		if ( ps->weaponstate == WEAPON_READY && move->fit != MOVE_FIT_FORCED_IDLE &&
		     move->fit != MOVE_FIT_NONE ) {
			if ( move->fit == MOVE_FIT_FORWARD && CG_WeapAnim_IsDrawClip( move->clip ) ) {
				// The raise ran its lock out: MW2's plain idle, which waits for
				// the animation's end and takes over there. The fit ends the
				// clip with the lock; the picture last showed it a frame short.
				move->time = CG_WeapAnim_ClipLength( def, move->clip );
			} else {
				// Only a cancel leaves a holster for a ready gun.
				CG_WeapAnim_BeginForcedIdle( def, move, move->fit == MOVE_FIT_REVERSE, qfalse );
			}
		}
		if ( ps->weaponstate != WEAPON_READY || move->fit != MOVE_FIT_FORCED_IDLE ) {
			// a shot: what is left of a forced idle fades out on the side nearer the shot's
			if ( move->fit == MOVE_FIT_FORCED_IDLE ) move->mixSide = MIX_SIDE_PICK;
			move->fit = MOVE_FIT_NONE;
			move->targetWeight = 0.0f;
		}
		move->blendSpeed = MOVE_BLEND_SPEED;
	} else {
		CG_WeapAnim_EndForcedIdle( move );
		move->blendSpeed = 8.0f;
		if ( ps->weaponstate == WEAPON_RAISING ) {
			CG_WeapAnim_PlayLayer( move, CG_WeapAnim_DrawClip(def, ps) );
			move->fit = MOVE_FIT_FORWARD;
		} else if ( ps->weaponstate == WEAPON_DROPPING ) {
			if ( cg_cutNow ) {
				CG_WeapAnim_CutToDrop( ps, move );
			} else if ( move->fit == MOVE_FIT_CUT && move->clip == WANIM_DROP ) {
				// a drop cut in runs on at its own rate (below)
			} else if ( move->fit != MOVE_FIT_REVERSE &&
			     ( move->fit != MOVE_FIT_FORWARD || move->clip != WANIM_DROP ) ) {
				CG_WeapAnim_BeginHolster( def, move );
			} else if ( ps->weaponTime > cg_dropLock || BG_HolsterTime( ps ) != cg_dropDuration ) {
				CG_WeapAnim_ReanchorDrop( ps, move, msec );
			}
			cg_dropLock = ps->weaponTime;
			cg_dropDuration = BG_HolsterTime( ps );
			// A gun at rest fades into the drop like it fades out of the draw.
			if ( move->clip == WANIM_DROP ) move->blendSpeed = MOVE_BLEND_SPEED;
		} else {
			move->fit = MOVE_FIT_NONE;
			move->targetWeight = 0.0f;
		}
	}

	// -- Sprint layer --
	// Retention is independent of this requested posture. Outside retention,
	// ordinary posture changes follow gameplay immediately, including reversal.
	{
		int clip = -1;
		if ( ps->weaponstate == WEAPON_SPRINT_IN ) {
			clip = WANIM_SPRINT_IN;
		} else if ( ps->weaponstate == WEAPON_SPRINTING ) {
			clip = WANIM_SPRINT_LOOP;
		} else if ( ps->weaponstate == WEAPON_SPRINT_OUT ) {
			clip = WANIM_SPRINT_OUT;
		}
		if ( clip < 0 ) {
			sprint->targetWeight = 0.0f;
		} else {
			float start = 0.0f;
			qboolean restarting = sprint->clip != clip || sprint->targetWeight <= 0.0f;
			if (restarting && posture && clip != WANIM_SPRINT_LOOP) {
				float len = CG_WeapAnim_LastFrameTime(def, posture->clip);
				float carry = len > 0.0f ? posture->time / len : 0.0f;
				if (posture->clip == WANIM_SPRINT_OUT) carry = 1.0f - carry;
				start = clip == WANIM_SPRINT_IN ? carry : 1.0f - carry;
				if (start < 0.0f) start = 0.0f;
				if (start > 1.0f) start = 1.0f;
				// Transfer ownership of the visible posture. Leaving its old copy
				// fading above this layer would obscure the new transition.
				if (posture != sprint && !cg_retainedActive)
					posture->weight = posture->targetWeight = 0.0f;
			}
			CG_WeapAnim_PlayLayer( sprint, clip );
			if ( restarting ) sprint->startFraction = start;
			// Entry/exit clips already interpolate idle <-> carry. Blending their
			// weight again delays a fast entry and makes a short tap snap to carry.
			if ( CG_WeapAnim_ClipLength( def, clip ) > 0.0f ) sprint->weight = 1.0f;
		}
	}

	if (cg_retainedActive) {
		// Hidden transition clips must not leak back out during cancellation.
		move->weight = move->targetWeight = 0;
		move->fit = MOVE_FIT_NONE;
		sprint->weight = sprint->targetWeight = 0;
	}
	// -- Advance clip times and lerp weights --
	for ( i = 0; i < ANIM_LAYER_COUNT; i++ ) {
		animLayer_t *l = &cg_weapLayers[i];
		float delta, step, advance = 0.0f;

		if ( i == LAYER_MOVE && l->fit == MOVE_FIT_FORCED_IDLE ) {
			// MW2's weights. Each travels in a straight line from where it stood
			// to its goal over the transition: the clip to 0, idle to 1. Idle
			// stands at what the clip left of it; from nothing MW2 starts it at
			// FORCE_IDLE_FLOOR of its goal. MW2 adds every weighted animation in
			// and divides by the total, which for this layer over idle is the
			// clip's share of the two.
			l->fadeTime += (float)msec;
			if ( l->fadeTime >= FORCE_IDLE_MS ) {
				l->weight = l->targetWeight = 0.0f;
				l->fit = MOVE_FIT_NONE;
			} else {
				float span = CG_WeapAnim_ClockSpan( def, l->clip );
				float s = l->fadeTime / FORCE_IDLE_MS;
				float clip = l->fadeFrom * ( 1.0f - s );
				float idle = 1.0f - l->fadeFrom;
				if ( idle <= 0.0f ) idle = FORCE_IDLE_FLOOR;
				idle += ( 1.0f - idle ) * s;
				l->weight = clip / ( clip + idle );
				// It plays on at its authored speed. A one-shot stops at its end
				// and holds it; a loop keeps turning.
				advance = (float)msec * l->rate;
				if ( !def->clips[l->clip].loop ) {
					if ( l->time + advance > span ) advance = span - l->time;
					if ( l->time + advance < 0.0f ) advance = -l->time;
				}
				l->time += advance;
			}
			if ( msec > 0 ) l->step = advance;
			continue;
		}

		// Lerp weight toward target.
		delta = l->targetWeight - l->weight;
		step  = l->blendSpeed * (float)msec;
		if ( step > 0.0f ) {
			if ( delta > 0.0f ) {
				l->weight += step < delta ? step : delta;
			} else if ( delta < 0.0f ) {
				l->weight -= step < -delta ? step : -delta;
			}
		}

		// Advance clip time (will be clamped/looped in pose sample).
		// A move clip handed to idle has reached its endpoint. Keep that
		// endpoint during the fade instead of playing outward again.
		if ( l->weight > 0.0f && (i != LAYER_MOVE || l->targetWeight > 0.0f) ) {
			advance = (float)msec * (i == LAYER_RETAINED ? cg_retainedRate : 1.0f);
			l->time += advance;
		}
		if ( msec > 0 ) l->step = advance;
	}

	// Base pictures follow the PREDICTED anim clock that the gameplay notes fire
	// off, so the frame on screen is the frame the notes are being read from. A
	// loop wrap or a cancelled reload cannot leave the viewmodel on a stale
	// client-side stopwatch, because there is no client-side stopwatch.
	// An action's clip, the fire clip's or an SF's, runs on its own
	// segment's clock (BG_ActionLength), as a reload's runs on its segment's.
	if ( ps->weaponstate == WEAPON_RELOADING ) {
		int duration = BG_ReloadSegmentTime( ps, ps->weaponAnimSeq );
		base->time = duration > 0 ? (float)ps->weaponAnimTime / duration *
		             CG_WeapAnim_ClipLength( def, base->clip ) : 0.0f;
	} else if ( CG_WeapAnim_FireClip( ps ) &&
	            ps->weaponAnimSeq >= ASEQ_FIRE && ps->weaponAnimTime >= 0 ) {
		int duration = BG_ActionLength( ps );
		base->time = duration > 0 ? (float)ps->weaponAnimTime / duration *
		             CG_WeapAnim_ClipLength( def, base->clip ) : 0.0f;
	} else if ( ps->weaponstate == WEAPON_FIRING ) {
		// Weapon with no modelled fire animation: no predicted clock exists for
		// it, so fall back to real time since the shot.
		base->time = cg.time - cg.predictedPlayerEntity.muzzleFlashTime;
	}
	// Fit the supplied draw/drop clips to the existing gameplay transitions.
	// When another transition interrupts one, the layer ownership rule above
	// still decides whether the previous clip holds the picture.
	// The reversal point only changes the distance the picture travels, exactly as
	// for sprint entry/exit; the lock it is fitted to is pmove's.
	if ( (ps->weaponstate == WEAPON_RAISING && move->clip == CG_WeapAnim_DrawClip(def, ps)) ||
	     (ps->weaponstate == WEAPON_DROPPING && move->fit == MOVE_FIT_FORWARD && move->clip == WANIM_DROP) ||
	     (ps->weaponstate == WEAPON_DROPPING && move->fit == MOVE_FIT_REVERSE) ) {
		int duration = ps->weaponstate == WEAPON_RAISING ?
		               BG_WeaponDrawTime( ps ) :
		               BG_HolsterTime( ps );	// the same rule pmove stamped with
		float fraction = CG_WeapAnim_DropFit( move, duration > 0 ? 1.0f - (float)ps->weaponTime / duration : 1.0f );
		move->time = fraction * CG_WeapAnim_ClipLength( def, move->clip );
	} else if ( ps->weaponstate == WEAPON_DROPPING && move->fit == MOVE_FIT_CUT ) {
		// The cut's own frame draws the clip's first frame; from the next on
		// it runs at the whole drop's rate (CG_WeapAnim_CutToDrop).
		if ( !cg_cutNow ) move->cutTime += (float)msec;
		move->time = move->cutLength > 0.0f ? move->cutTime / move->cutLength *
			CG_WeapAnim_ClipLength( def, WANIM_DROP ) : CG_WeapAnim_ClipLength( def, WANIM_DROP );
	}
	// Fit sprint entry/exit to the same predicted transition timers. The
	// reversal point affects only the distance the picture travels, never the
	// busy lock. During a swap this is deliberately NOT re-aimed: non-looping
	// entry holds its final pose, while a looping carry keeps running.
	if ( (ps->weaponstate == WEAPON_SPRINT_IN && sprint->clip == WANIM_SPRINT_IN) ||
	     (ps->weaponstate == WEAPON_SPRINT_OUT && sprint->clip == WANIM_SPRINT_OUT) ) {
		int duration = ps->weaponstate == WEAPON_SPRINT_IN ?
			BG_WeaponSprintInTime( ps->weapon ) : BG_WeaponSprintOutTime( ps->weapon );
		float fraction = 1.0f - (float)ps->weaponTime / duration;
		if ( fraction < 0.0f ) fraction = 0.0f;
		if ( fraction > 1.0f ) fraction = 1.0f;
		fraction = sprint->startFraction + (1.0f - sprint->startFraction) * fraction;
		sprint->time = fraction * CG_WeapAnim_LastFrameTime( def, sprint->clip );
	}
	// The ladder's holster also lowers the whole gun (CG_AddViewWeapon), over
	// the holster's own time; a retained picture keeps its pose instead. Held
	// under the trigger's lock (weaponTime 1) it stays down, and the gun is not
	// drawn at all there (BG_LadderHolsterDown). Pmove gives the gun back at
	// once when the ladder is left with the holster unfinished (PM_LadderLeft),
	// and YY flows, it never snaps: with the gun READY the lowering goes with
	// the drop's weight through the move layer's forced idle. A shot or the
	// action started on that command takes the picture instead. Out of a holster
	// still on screen that is the move layer's crossfade, from the pose shown;
	// out of one run out and hung there was no gun on screen to flow from, and
	// it is in hand at once, already firing or being worked (MW2 starts that
	// animation with no blend, and its drop has played out: WeaponRunXModelAnims,
	// 59b5e0). A drop that runs on toward another gun keeps the lowering to
	// its end.
	// A holster starts from the lowering on screen, like its drop clip
	// (CG_WeapAnim_BeginHolster): a ladder grabbed again while a cancelled
	// holster is still in its forced idle takes the gun down from where it is,
	// over the new holster's time, never from the top.
	if ( ( ps->stats[STAT_LADDER] & LADDER_HOLSTER ) && ps->weaponstate == WEAPON_DROPPING ) {
		float fraction = CG_WeapAnim_HoldsDrop() ? 0.0f : 1.0f - (float)ps->weaponTime / BG_LADDER_DROP_TIME;
		if ( fraction < 0.0f ) fraction = 0.0f;
		if ( fraction > 1.0f ) fraction = 1.0f;
		if ( !cg_ladderHolster ) cg_ladderLowerStart = cg_ladderLower;
		cg_ladderLower = cg_ladderLowerFrom = cg_ladderLowerStart + ( 1.0f - cg_ladderLowerStart ) * fraction;
	} else if ( ps->weaponstate == WEAPON_LADDER ) {
		cg_ladderLower = cg_ladderLowerFrom = 0.0f;	// hidden; the raise after it is its own clip
	} else if ( ps->weaponstate != WEAPON_DROPPING ) {
		if ( cg_ladderStowed && ps->weaponstate != WEAPON_READY ) {
			cg_ladderLower = cg_ladderLowerFrom = 0.0f;
			for ( i = LAYER_MOVE; i < ANIM_LAYER_COUNT; i++ ) {
				if ( cg_weapLayers[i].targetWeight <= 0.0f ) cg_weapLayers[i].weight = 0.0f;
			}
		} else if ( move->fit == MOVE_FIT_FORCED_IDLE && move->fadeFrom > 0.0f ) {
			// the lowering is part of the drop's picture: it goes with its weight
			cg_ladderLower = cg_ladderLowerFrom * move->weight / move->fadeFrom;
		} else {
			cg_ladderLower -= MOVE_BLEND_SPEED * (float)msec;
			cg_ladderLowerFrom = cg_ladderLower;
		}
		if ( cg_ladderLower < 0.0f ) cg_ladderLower = cg_ladderLowerFrom = 0.0f;
	}
	cg_ladderHolster = ( ps->stats[STAT_LADDER] & LADDER_HOLSTER ) && ps->weaponstate == WEAPON_DROPPING;
	cg_ladderStowed = CG_WeapAnim_LadderStowed( ps );
}

// ---------------------------------------------------------------------------
// CG_WeapAnim_SampleLayer
// Sample a single layer into outPose. Returns qfalse if no IQM data available
// (falls back to frame-number path in CG_AddViewWeapon).
// ---------------------------------------------------------------------------
static qboolean CG_WeapAnim_SampleFrame( const weapAnimDef_t *def,
                                       const animLayer_t *layer, refEntity_t *entity ) {
	const weapAnimClip_t *clip;
	float totalMs, frameDuration, clipTime;
	int   frame, oldframe;
	float backlerp;

	if ( layer->clip < 0 || layer->clip >= WANIM_COUNT )
		return qfalse;

	clip = &def->clips[layer->clip];
	if ( clip->numFrames <= 0 || clip->framerate <= 0.0f )
		return qfalse;

	frameDuration = 1000.0f / clip->framerate;
	totalMs       = (float)clip->numFrames * frameDuration;

	clipTime = layer->time;
	if ( clip->loop ) {
		// fmod equivalent
		while ( clipTime >= totalMs ) clipTime -= totalMs;
		while ( clipTime <  0.0f   ) clipTime += totalMs;
	} else {
		if ( clipTime >= totalMs ) clipTime = totalMs - 0.001f;
		if ( clipTime < 0.0f    ) clipTime = 0.0f;
	}

	oldframe = (int)( clipTime / frameDuration );
	frame = oldframe + 1;
	if ( frame >= clip->numFrames ) {
		frame = clip->loop ? 0 : clip->numFrames - 1;
	}
	backlerp = 1.0f - ( (clipTime / frameDuration) - (int)(clipTime / frameDuration) );
	entity->frame = clip->firstFrame + frame;
	entity->oldframe = clip->firstFrame + oldframe;
	entity->backlerp = backlerp;
	return qtrue;
}

// MD3 quick-action hands have authored clips and an animated grip tag. Sample
// their existing predicted timer directly, without advancing a layer clock.
// This also makes stereo views, prediction correction and replay deterministic.
qboolean CG_WeapAnim_ActionFrame(const playerState_t *ps, refEntity_t *entity) {
	const weapAnimDef_t *def;
	animLayer_t sample;
	int duration = 0;
	float fraction = 0;
	if (ps->weapon <= WP_NONE || ps->weapon >= WP_NUM_WEAPONS) return qfalse;
	// Switching to MD3 hands discards the previous gun's picture ownership,
	// just as the skeletal path does. Its later return starts a fresh draw.
	if (ps->weapon != cg_weapAnimWeapon) CG_WeapAnim_WeaponChanged(ps->weapon);
	def = &bg_weapAnimDefs[ps->weapon];
	memset(&sample, 0, sizeof(sample));
	sample.clip = WANIM_IDLE;
	// The knife's kind (MW2's weapAnim 8 or 9, the lunge's) is its weaponDraw,
	// and its two times are BG_MeleeDelay and BG_MeleeTime: the draw and the
	// rest after the hit are fitted to them, a lunge's to 100 and 1059. MW2
	// plays its own clip for each kind (meleeAnim and meleeChargeAnim); the
	// charge clips are optional data, and without them the knife's own raise
	// and fire are fitted to the lunge's times.
	if (ps->weaponstate == WEAPON_RAISING) {
		sample.clip = ps->weaponDraw == WDRAW_MELEE_CHARGE && def->clips[WANIM_CHARGE_RAISE].numFrames > 0 ?
			WANIM_CHARGE_RAISE : WANIM_RAISE;
		duration = BG_WeaponDrawTime(ps);
	} else if (ps->weaponstate == WEAPON_FIRING) {
		sample.clip = ps->weaponDraw == WDRAW_MELEE_CHARGE && def->clips[WANIM_CHARGE_FIRE].numFrames > 0 ?
			WANIM_CHARGE_FIRE : WANIM_FIRE;
		duration = BG_QuickActionInPlace(ps->weapon) ? BG_MeleeTime(ps) - BG_MeleeDelay(ps) : BG_QUICK_ACTION_HOLD;
	} else if (ps->weaponstate == WEAPON_DROPPING) {
		sample.clip = WANIM_DROP;
		duration = BG_HolsterTime(ps);
	}
	// A transition with no length (a 0 holdFireTime, the throwing knife's) is over.
	if (duration > 0) fraction = 1.0f - (float)ps->weaponTime / duration;
	else if (sample.clip != WANIM_IDLE) fraction = 1;
	if (fraction < 0) fraction = 0;
	if (fraction > 1) fraction = 1;
	sample.time = fraction * CG_WeapAnim_LastFrameTime(def, sample.clip);
	// Picture only: an authored raise longer than the gameplay raise (the
	// throwing knife's pull-out, where MW2's holdFireTime is 0) finishes playing
	// at its own length, counted from when the picture first showed the weapon,
	// while the weapon rests in hand. Gameplay is ready all along; a throw,
	// drop or anything else that moves the weapon takes the picture at once.
	if (ps->weaponstate == WEAPON_READY && cg.time >= cg_weapAnimChangeTime &&
		cg.time - cg_weapAnimChangeTime < CG_WeapAnim_LastFrameTime(def, WANIM_RAISE)) {
		sample.clip = WANIM_RAISE;
		sample.time = (float)( cg.time - cg_weapAnimChangeTime );
	}
	return CG_WeapAnim_SampleFrame(def, &sample, entity);
}

static qboolean CG_WeapAnim_SampleLayer( qhandle_t hModel, const weapAnimDef_t *def,
                                      const animLayer_t *layer, modelPose_t *outPose ) {
	refEntity_t sample;
	if ( !CG_WeapAnim_SampleFrame( def, layer, &sample ) ) {
		return qfalse;
	}
	return trap_R_BuildModelPose( hModel, sample.frame, sample.oldframe, sample.backlerp, outPose );
}

// MW2's mix (XAnimCalc, iw4x 0x659060; the merge at 0x6565f0). Each
// animation's rotation is normalized, scaled by the animation's weight and
// added to the others'; translations are the weighted average. Nothing asks
// which of q and -q a rotation was stored as, so two clips that store a joint
// on opposite sides are mixed the long way round: the joint turns through the
// rest of a full turn instead of the angle between them. Which side a clip
// stores a joint on is the model's data (dev/tools: the exporter writes each
// clip's first key with w >= 0 and keeps the rest continuous with it, as an
// exporter that knows one clip at a time must), so this is used only for a
// model whose config says its clips are such tracks. A sum of exactly nothing
// is left unturned.
//
// With `flip` it is the same sum the short way: b's rotation of each joint
// flip[] names is added the other way round. `pick` first names them, the
// joints whose rotation in b is on the far side of a's, and the caller keeps
// the choice while the blend lasts: b is still a track, so the sum still
// follows it and does not jump when b passes half a turn from a. That is
// Peace's two stand-ins for the drop (CG_WeapAnim_BeginForcedIdle) and what is
// left of a forced idle once a shot has taken the picture.
static void CG_WeapAnim_MixTracks( modelPose_t *out, const modelPose_t *a, float wa,
                                   const modelPose_t *b, float wb, byte *flip, qboolean pick ) {
	float total = wa + wb, la, lb, length;
	int i, k;

	out->numJoints = a->numJoints < b->numJoints ? a->numJoints : b->numJoints;
	if ( out->numJoints > MAX_MODEL_JOINTS ) out->numJoints = MAX_MODEL_JOINTS;
	for ( i = 0; i < out->numJoints; i++ ) {
		const modelJointTransform_t *ja = &a->joints[i], *jb = &b->joints[i];
		modelJointTransform_t *jo = &out->joints[i];
		for ( k = 0; k < 3; k++ ) {
			jo->translate[k] = ( ja->translate[k] * wa + jb->translate[k] * wb ) / total;
			jo->scale[k] = ( ja->scale[k] * wa + jb->scale[k] * wb ) / total;
		}
		la = (float)sqrt( ja->rotate[0] * ja->rotate[0] + ja->rotate[1] * ja->rotate[1] +
			ja->rotate[2] * ja->rotate[2] + ja->rotate[3] * ja->rotate[3] );
		lb = (float)sqrt( jb->rotate[0] * jb->rotate[0] + jb->rotate[1] * jb->rotate[1] +
			jb->rotate[2] * jb->rotate[2] + jb->rotate[3] * jb->rotate[3] );
		if ( flip ) {
			if ( pick ) {
				flip[i] = (byte)( ja->rotate[0] * jb->rotate[0] + ja->rotate[1] * jb->rotate[1] +
					ja->rotate[2] * jb->rotate[2] + ja->rotate[3] * jb->rotate[3] < 0.0f );
			}
			if ( flip[i] ) lb = -lb;
		}
		for ( k = 0; k < 4; k++ ) {
			jo->rotate[k] = ( la > 0.0f ? ja->rotate[k] * wa / la : 0.0f ) +
				( lb != 0.0f ? jb->rotate[k] * wb / lb : 0.0f );
		}
		length = (float)sqrt( jo->rotate[0] * jo->rotate[0] + jo->rotate[1] * jo->rotate[1] +
			jo->rotate[2] * jo->rotate[2] + jo->rotate[3] * jo->rotate[3] );
		if ( length > 0.0f ) {
			for ( k = 0; k < 4; k++ ) jo->rotate[k] /= length;
		} else {
			jo->rotate[0] = jo->rotate[1] = jo->rotate[2] = 0.0f;
			jo->rotate[3] = 1.0f;
		}
	}
}

static float CG_WeapAnim_ReturnWeight(void) {
	float t = cg_returnTime / RETURN_BLEND_MSEC;
	if (t >= 1) return 0;
	return 1.0f - t * t * (3.0f - 2.0f * t);
}

static void CG_WeapAnim_UpdateReturn(const playerState_t *ps, int msec) {
	// a held dry fire is the gun at rest, for the picture
	int next = BG_DryFiring(ps) ? WEAPON_READY : ps->weaponstate;
	qboolean nextAction = CG_WeapAnim_BaseAction(ps);
	qboolean transition = cg_previousBaseAction && !nextAction &&
		(next == WEAPON_READY || next == WEAPON_DROPPING);

	// A shot takes over immediately; a previous base-action release cannot
	// cover it. A cancelled holster has the move layer's forced idle instead.
	if (next == WEAPON_FIRING) {
		cg_returnTime = RETURN_BLEND_MSEC;
	} else if (cg_lastFrameValid && transition) {
		CG_WeapAnim_ReleaseLastPicture();
	} else if (msec > 0) {
		cg_returnTime += msec;
		if (cg_returnTime > RETURN_BLEND_MSEC) cg_returnTime = RETURN_BLEND_MSEC;
	}
	cg_previousBaseAction = nextAction;
}

// ---------------------------------------------------------------------------
// CG_WeapAnim_BuildPose
// Main entry point. Evaluates all layers and writes the blended result into
// cg.weaponPose. Returns qfalse if no IQM data is available for this weapon,
// in which case the caller should fall back to the legacy frame path.
// ---------------------------------------------------------------------------
qboolean CG_WeapAnim_BuildPose( playerState_t *ps, qhandle_t hModel, int msec ) {
	const weapAnimDef_t *def;
	modelPose_t layerPose;
	int i, timeStep;
	qboolean anyLayer = qfalse;

	if ( ps->weapon <= WP_NONE || ps->weapon >= WP_NUM_WEAPONS )
		return qfalse;
	if ( !bg_weapAnimDefsLoaded )
		CG_WeapAnim_Init();

	// Reset layer state on weapon change.
	if ( ps->weapon != cg_weapAnimWeapon || (cg_animContextValid &&
		(ps->clientNum != cg_animClient || ps->persistant[PERS_SPAWN_COUNT] != cg_animSpawn ||
		 (ps->eFlags & EF_TELEPORT_BIT) != cg_animTeleport ||
		 ps->stats[STAT_ACTIVE_SLOT] != cg_animSlot ||
		 ps->slotAttachments[ps->stats[STAT_ACTIVE_SLOT]] != cg_animAttachments)) )
		CG_WeapAnim_WeaponChanged( ps->weapon );
	cg_animContextValid = qtrue;
	cg_animClient = ps->clientNum;
	cg_animSpawn = ps->persistant[PERS_SPAWN_COUNT];
	cg_animTeleport = ps->eFlags & EF_TELEPORT_BIT;
	cg_animSlot = ps->stats[STAT_ACTIVE_SLOT];
	cg_animAttachments = ps->slotAttachments[cg_animSlot];

	def = &bg_weapAnimDefs[ps->weapon];

	// A cut asked for the state drawn now (CG_WeapAnim_CutIn) is made by the
	// frame that draws it, once: a stereo pair's second eye finds it made.
	cg_cutNow = cg_cutPending && ps->commandTime == cg_cutCommandTime && ps->weapon == cg_cutWeapon &&
		ps->stats[STAT_ACTIVE_SLOT] == cg_cutSlot && ps->weaponstate == WEAPON_DROPPING &&
		CG_WeapAnim_ClipLength( def, WANIM_DROP ) > 0.0f;
	cg_cutPending = qfalse;

	// Both stereo eyes share one cosmetic clock. State changes still apply.
	timeStep = cg_animTimeValid && cg_animUpdateTime == cg.time ? 0 : msec;
	if (timeStep < 0) timeStep = 0;
	cg_animTimeValid = qtrue;
	cg_animUpdateTime = cg.time;
	CG_WeapAnim_UpdateReturn(ps, timeStep);
	CG_WeapAnim_UpdateLayers( def, ps, timeStep );
	if (cg_retainedActive || cg_cutNow || ps->weaponstate == WEAPON_LADDER ||
		(ps->weaponAction & WA_TYPE_MASK) || BG_IsActionWeapon(ps->weapon) ||
		ps->stats[STAT_HEALTH] <= 0) cg_returnTime = RETURN_BLEND_MSEC;

	// Evaluate layers low→high, blending each onto the accumulated pose.
	for ( i = 0; i < ANIM_LAYER_COUNT; i++ ) {
		animLayer_t *l = &cg_weapLayers[i];

		if ( l->weight <= 0.001f )
			continue;

		if ( !CG_WeapAnim_SampleLayer( hModel, def, l, &layerPose ) )
			continue;

		if ( !anyLayer ) {
			// First active layer: copy directly into output pose.
			cg.weaponPose = layerPose;
			anyLayer = qtrue;
		} else {
			// Blend onto accumulated pose. A forced idle is MW2's own blend, and
			// over tracks it is mixed MW2's way while it lasts. A shot takes the
			// picture from it at once: MW2 starts that animation with no
			// transition (StartWeaponAnim), so nothing of the forced idle is
			// left, and whatever turn it was making is not made. Here the layer
			// still fades out over its crossfade: the same sum, the short way.
			// Every other blend here is Peace's, the short way.
			modelPose_t blended;
			if ( i == LAYER_MOVE && l->mixTracks ) {
				CG_WeapAnim_MixTracks( &blended, &cg.weaponPose, 1.0f - l->weight, &layerPose, l->weight,
					l->mixSide == MIX_SIDE_STORED ? NULL : cg_mixFlip, l->mixSide == MIX_SIDE_PICK );
				if ( l->mixSide == MIX_SIDE_PICK ) l->mixSide = MIX_SIDE_HELD;
			} else {
				trap_R_BlendModelPoses( &blended,
				                        &cg.weaponPose, 1.0f - l->weight,
				                        &layerPose,     l->weight );
			}
			cg.weaponPose = blended;
		}
	}

	if (anyLayer && cg_returnPoseValid && CG_WeapAnim_ReturnWeight() > 0) {
		modelPose_t blended;
		float weight = CG_WeapAnim_ReturnWeight();
		trap_R_BlendModelPoses(&blended, &cg.weaponPose, 1.0f - weight, &cg_returnPose, weight);
		cg.weaponPose = blended;
	}
	cg_lastPoseValid = anyLayer;
	cg_lastFrameValid = CG_WeapAnim_SampleLayers(def, &cg_lastFrame);
	cg_cutNow = qfalse;
	return anyLayer;
}

// The picture now draws a corrected prediction that puts down a gun other
// than the one you were shown (cg_weappicture.c): the frame that draws this
// state starts its drop as MW2 starts one (CG_WeapAnim_CutToDrop). Only that
// frame: a frame that draws no gun, or another state, lets the request go.
void CG_WeapAnim_CutIn( const playerState_t *ps ) {
	cg_cutPending = qtrue;
	cg_cutCommandTime = ps->commandTime;
	cg_cutWeapon = ps->weapon;
	cg_cutSlot = ps->stats[STAT_ACTIVE_SLOT];
}

// Apply the pose to the actual IQM entity. Both renderers skin from the
// blended pose; the active layers' frames stay set as a crossfaded fallback,
// for a model without poses and for the renderer's tag lookups (tag_flash),
// which sample frames only.
static qboolean CG_WeapAnim_SampleLayers(const weapAnimDef_t *def, refEntity_t *entity) {
	qboolean sampled = qfalse;
	int i;
	for (i=0; i<ANIM_LAYER_COUNT; i++) {
		animLayer_t *layer = &cg_weapLayers[i];
		refEntity_t source;
		if (layer->weight <= .001f || !CG_WeapAnim_SampleFrame(def, layer, &source)) continue;
		if (sampled && layer->weight < .999f) {
			// Frame-only renderers have one interpolation pair, not a full pose
			// stack. Crossfade nearest source/destination samples instead of
			// abruptly changing clips at weight .5 (the old frame-only pop).
			entity->frame = entity->backlerp >= .5f ? entity->oldframe : entity->frame;
			entity->oldframe = source.backlerp >= .5f ? source.oldframe : source.frame;
			entity->backlerp = layer->weight;
		} else {
			entity->frame = source.frame;
			entity->oldframe = source.oldframe;
			entity->backlerp = source.backlerp;
		}
		sampled = qtrue;
	}
	if (sampled && CG_WeapAnim_ReturnWeight() > 0) {
		float t = cg_returnTime / RETURN_BLEND_MSEC;
		// Frame-only renderers have two samples. Settle the previous pair onto
		// its nearest endpoint, then blend that endpoint into the new clip.
		float settle = cg_returnSource.frame != cg_returnSource.oldframe &&
			cg_returnSource.backlerp > .001f && cg_returnSource.backlerp < .999f ? .25f : 0;
		if (t < settle) {
			float f = t / settle;
			float end = cg_returnFrame == cg_returnSource.oldframe ? 1.0f : 0.0f;
			f = f * f * (3.0f - 2.0f * f);
			entity->frame = cg_returnSource.frame;
			entity->oldframe = cg_returnSource.oldframe;
			entity->backlerp = cg_returnSource.backlerp + (end - cg_returnSource.backlerp) * f;
		} else {
			t = (t - settle) / (1.0f - settle);
			entity->frame = entity->backlerp >= .5f ? entity->oldframe : entity->frame;
			entity->oldframe = cg_returnFrame;
			entity->backlerp = 1.0f - t * t * (3.0f - 2.0f * t);
		}
	}
	return sampled;
}

qboolean CG_WeapAnim_HoldsDrop(void) {
	return cg_retainedActive && cg_retainedDrop;
}

// How far the ladder holster's own lowering is on screen: 0 the gun where its
// clips have it, 1 all the way down.
float CG_WeapAnim_LadderLower(void) {
	return cg_ladderLower;
}

// The gun is out of view: a ladder's holster run out and hung under the held
// trigger's lock (BG_LadderHolsterDown), and what is left of that drop when
// something else takes it. Equipment pressed on the command the ladder is
// left keeps the drop and its last 1ms for its own (MW2's OffHandInit,
// 578e15-578e76), with the ladder's mark gone: MW2's drop animation was
// started once and has played out, and nothing starts it again
// (WeaponRunXModelAnims, 59b5e0), so the gun stays stowed until the state
// leaves that drop.
qboolean CG_WeapAnim_LadderStowed( const playerState_t *ps ) {
	return BG_LadderHolsterDown( ps ) ||
		( cg_ladderStowed && ps->weaponstate == WEAPON_DROPPING && ps->weaponTime <= 1 &&
		  ps->weapon == cg_weapAnimWeapon );
}

qboolean CG_WeapAnim_Apply( playerState_t *ps, refEntity_t *entity, int msec ) {
	if ( ps->weapon <= WP_NONE || ps->weapon >= WP_NUM_WEAPONS ) return qfalse;
	// native or QVM alike: a QVM's pose pointer is translated, and bounds
	// checked, at the engine's boundary (CL_AddRefEntityFromVM)
	entity->pose = CG_WeapAnim_BuildPose( ps, entity->hModel, msec ) ? &cg.weaponPose : NULL;
	return CG_WeapAnim_SampleLayers(&bg_weapAnimDefs[ps->weapon], entity);
}

// ---------------------------------------------------------------------------
// CG_WeapAnim_RegisterClips
// Fills in the clip table for one weapon from the text config that sits beside
// its viewmodel. Data, not code: the frame ranges belong to whoever exported
// the model, so changing an export must never mean editing cgame.
//
// Format is one clip per line, "name firstFrame numFrames fps loop", and any
// clip may be omitted - a missing clip has zero length, which every consumer
// here already reads as "no animation for this". A line of the one word
// "tracks" says the exporter wrote every clip's rotations as a continuous
// track (CG_WeapAnim_MixTracks).
//
// hModel of 0 or a NULL path clears the table, so the weapon falls back to the
// legacy torso-mapped frame path instead of inheriting a previous weapon's.
// ---------------------------------------------------------------------------
void CG_WeapAnim_RegisterClips( int weapon, qhandle_t hModel, const char *cfgPath ) {
	// Indexed by WANIM_*; keep in step with the defines at the top of the file.
	static const char *names[WANIM_COUNT] = {
		"idle", "fire", "raise", "drop",
		"reload_start", "reload_loop", "reload_end",
		"sprint_in", "sprint_loop", "sprint_out", "first_raise", "alt_raise", "select_auto", "select_semi",
		"charge_raise", "charge_fire"
	};
	weapAnimDef_t *def;
	fileHandle_t   file;
	char           buffer[4096], *cursor, *token;
	int            length, clip, field;
	float          values[4];

	if ( weapon <= WP_NONE || weapon >= WP_NUM_WEAPONS ) {
		return;
	}
	if ( !bg_weapAnimDefsLoaded ) {
		CG_WeapAnim_Init();
	}
	def = &bg_weapAnimDefs[weapon];
	Com_Memset( def, 0, sizeof(*def) );

	if ( !hModel || !cfgPath || !cfgPath[0] ) {
		return;
	}

	length = trap_FS_FOpenFile( cfgPath, &file, FS_READ );
	if ( length < 0 ) {
		return;
	}
	if ( length >= sizeof(buffer) ) {
		trap_FS_FCloseFile( file );
		CG_Printf( "^3Animation config %s is too large\n", cfgPath );
		return;
	}
	trap_FS_Read( buffer, length, file );
	trap_FS_FCloseFile( file );
	buffer[length] = '\0';

	cursor = buffer;
	while ( ( token = COM_Parse( &cursor ) )[0] ) {
		if ( !Q_stricmp( token, "tracks" ) ) {
			def->tracks = qtrue;
			continue;
		}
		for ( clip = 0; clip < WANIM_COUNT; clip++ ) {
			if ( !Q_stricmp( token, names[clip] ) ) {
				break;
			}
		}
		for ( field = 0; field < 4; field++ ) {
			token = COM_ParseExt( &cursor, qfalse );
			if ( !token[0] ) {
				break;
			}
			values[field] = atof( token );
		}
		// One bad line invalidates the whole table rather than leaving a
		// half-filled one: a clip pointing at frames that are not there draws
		// garbage, and silently drawing garbage is worse than no animation.
		if ( clip == WANIM_COUNT || field != 4 || values[0] < 0 ||
		     values[1] < 1 || values[2] <= 0 ) {
			CG_Printf( "^3Invalid animation config %s\n", cfgPath );
			Com_Memset( def, 0, sizeof(*def) );
			return;
		}
		def->clips[clip].firstFrame = (int)values[0];
		def->clips[clip].numFrames  = (int)values[1];
		def->clips[clip].framerate  = values[2];
		def->clips[clip].loop       = values[3] != 0;
	}
}
