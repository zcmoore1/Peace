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
#include "../game/bg_g19_data.h"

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
#define WANIM_COUNT          14

#define ANIM_LAYER_COUNT    4
#define LAYER_BASE          0
#define LAYER_MOVE          1
#define LAYER_SPRINT        2
#define LAYER_RETAINED      3
#define RETAINED_BLEND_SPEED 0.0125f // 80ms picture release; never a gameplay lock
#define MOVE_BLEND_SPEED     0.025f  // 40ms move-layer crossfade into or out of idle
#define MOVE_RETURN_MS       250.0f  // longest draw/drop picture return after a cancel
#define RETURN_BLEND_MSEC    100.0f  // release a completed/interrupted base action

// How the move layer's clip clock is driven. Every mode is picture only: the
// gameplay lock decides readiness, and these only decide where the gun is drawn.
#define MOVE_FIT_NONE        0
#define MOVE_FIT_FORWARD     1   // clip runs to its end over the gameplay lock
#define MOVE_FIT_REVERSE     2   // a draw a holster interrupted runs back to its start
#define MOVE_FIT_RETURN      3   // a cancelled transition eases back to the ready pose
#define MOVE_FIT_CUT         4   // a drop cut in from its first frame at the whole drop's rate (MW2's)

typedef struct {
	int     firstFrame;
	int     numFrames;
	float   framerate;      // frames per second
	qboolean loop;
} weapAnimClip_t;

typedef struct {
	weapAnimClip_t clips[WANIM_COUNT];
} weapAnimDef_t;

typedef struct {
	int     clip;           // WANIM_* index
	float   time;           // ms within clip
	float   startFraction;  // picture-only reversal point for sprint/raise/drop transitions
	float   weight;
	float   targetWeight;
	float   blendSpeed;     // weight units per ms
	int     fit;            // MOVE_FIT_* (move layer only)
	float   returnFrom, returnTo, returnTime, returnLength;	// MOVE_FIT_RETURN, in clip ms / real ms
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
static qboolean      cg_retainedActive, cg_retainedDrop, cg_previousSprint;
static float         cg_retainedRate = 1.0f;
static qboolean      cg_animContextValid;
static int           cg_animClient, cg_animSpawn, cg_animTeleport, cg_animSlot, cg_animAttachments;
static int           cg_dropLock, cg_dropDuration;	// the drop as last fitted
static float         cg_ladderLower, cg_ladderLowerFrom;	// the ladder holster's own lowering, on screen and where its return began
static float         cg_ladderLowerStart;	// the lowering on screen when the holster now going down began
static qboolean      cg_ladderHolster;	// the last picture was a ladder holster going down or hung
static qboolean      cg_ladderStowed;	// the last picture was a ladder holster run out, the gun out of view
// Base-action releases start from the last picture, including a blend already
// in progress. Draw/drop cancellation stays with the move layer's clip return.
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

static qboolean CG_WeapAnim_SampleLayers(const weapAnimDef_t *def, refEntity_t *entity);

// The support wrist can take the running posture while the pistol is still
// drawing. Remember the wrist actually displayed when its pose changes.
static int cg_wristGoal, cg_wristStart;
static qboolean cg_wristValid;
static modelJointTransform_t cg_wristFrom, cg_wristShown;

static void CG_WeapAnim_ResetReturn(void) {
	cg_wristValid = qfalse;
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
	cg_retainedActive = cg_retainedDrop = cg_previousSprint = qfalse;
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
	cg_retainedActive = cg_retainedDrop = cg_previousSprint = qfalse;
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
// Interrupting an unfinished draw takes the gun back down the way it came; a
// holster asked for while a cancelled one is still returning carries on from
// there. Only a gun at rest starts the drop clip over, faded in from idle.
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
	cg_retainedActive = cg_retainedDrop = qfalse;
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

// Gameplay cancelled the transition (YY): the gun is already ready to fire.
// The picture travels back along the clip it was showing - up the draw, or back
// up the drop - instead of cutting to idle. It eases in and out, and takes the
// time that stretch of clip would naturally take, capped at MOVE_RETURN_MS
// (a cancelled 829ms SPAS holster must not take most of a second to undo).
//
// A sprint posture comes home exactly as the sprint layer's own exit brings it
// home, only without that exit's lock: the weapon's sprint-out time is the one
// number, and no return cap applies. A carry plays its authored exit from the
// carry; an exit already under way keeps its pace; an entry runs back over the
// whole sprint-out time, as a sprint tap reverses one (pmove stamps the full
// exit for any reversal), so even a slight entry eases home rather than flicking
// back in a few frames. The authored clip already eases the pose, so this
// clock stays linear: it leaves at the exit's pace and settles as the exit does.
static qboolean CG_WeapAnim_BeginReturn(const weapAnimDef_t *def, const playerState_t *ps, animLayer_t *move) {
	float len, from, natural;

	if (move->weight <= 0.0f || move->targetWeight <= 0.0f) return qfalse;
	// The way home from the carry is its exit, starting on the carry the exit
	// starts on, as when a sprint stops in its loop.
	if (move->clip == WANIM_SPRINT_LOOP) {
		if (CG_WeapAnim_LastFrameTime(def, WANIM_SPRINT_OUT) <= 0.0f) return qfalse;
		move->clip = WANIM_SPRINT_OUT;
		move->time = move->startFraction = 0.0f;
	}
	len = move->clip == WANIM_SPRINT_IN || move->clip == WANIM_SPRINT_OUT ?
		CG_WeapAnim_LastFrameTime(def, move->clip) : CG_WeapAnim_ClipLength(def, move->clip);
	if (len <= 0.0f) return qfalse;
	from = move->time;
	if (from < 0.0f) from = 0.0f;
	if (from > len) from = len;
	if (move->clip == WANIM_DROP) {
		move->returnTo = 0.0f;
		natural = from / len * BG_WeaponDropTime(ps->weapon);
		if (natural > MOVE_RETURN_MS) natural = MOVE_RETURN_MS;
	} else if (CG_WeapAnim_IsDrawClip(move->clip)) {
		move->returnTo = len;
		natural = (len - from) / len * BG_WeaponDrawTime(ps);
		if (natural > MOVE_RETURN_MS) natural = MOVE_RETURN_MS;
	} else if (move->clip == WANIM_SPRINT_IN) {
		move->returnTo = 0.0f;
		natural = from > 0.0f ? BG_WeaponSprintOutTime(ps->weapon) : 0.0f;
	} else if (move->clip == WANIM_SPRINT_OUT) {
		move->returnTo = len;
		natural = (len - from) / len * BG_WeaponSprintOutTime(ps->weapon);
	} else {
		return qfalse;
	}
	// Even a transition cancelled at its ready endpoint transfers ownership.
	// Otherwise the released retained layer would advance away during its fade.
	if (natural < 1.0f) natural = 1.0f;
	move->returnFrom = from;
	move->returnTime = 0.0f;
	move->returnLength = natural;
	move->fit = MOVE_FIT_RETURN;
	return qtrue;
}

// Sprint does not erase an in-flight action. Carry its presentation forward;
// a holster then owns that same clip until its destination completes. This is
// independent of pmove's busy/note clocks and cannot confer weapon readiness.
static void CG_WeapAnim_UpdateRetention(const weapAnimDef_t *def, const playerState_t *ps) {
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
	retained->blendSpeed = RETAINED_BLEND_SPEED;

	if (forbidden) {
		cg_retainedActive = qfalse;
		retained->weight = retained->targetWeight = 0;
	} else if (cg_retainedActive) {
		if (dropping) cg_retainedDrop = qtrue;
		if ((cg_retainedDrop && !dropping) || (!cg_retainedDrop && !sprinting) ||
			(!dropping && !def->clips[retained->clip].loop &&
			 !CG_WeapAnim_TransitionBusy(def, retained))) {
			cg_retainedActive = qfalse;
			// A cancelled holster returns the picture it actually carried. A
			// sprint entry, carry or exit follows the same clip return as a draw
			// or drop; fading the carry straight into idle loses that motion.
			if (cg_retainedDrop && ps->weaponstate == WEAPON_READY &&
				CG_WeapAnim_BeginReturn(def, ps, retained)) {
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
			// A returning cancel is easing back to rest; it is not an action to carry.
			// A holster still fading in from idle is already the action on screen.
			if (l->fit == MOVE_FIT_RETURN) continue;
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
		}
	}
	// Actual fire owns the picture immediately; a cosmetic blend is not a lock.
	if (!cg_retainedActive && ps->weaponstate == WEAPON_FIRING)
		retained->weight = retained->targetWeight = 0;
	cg_previousSprint = sprinting && !forbidden;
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
	CG_WeapAnim_UpdateRetention(def, ps);
	// Only a posture still on screen can supply a reversal point. Inactive
	// layers retain their clip clocks, but those clocks are not a visible pose.
	// A cancelled holster may have transferred the entry/exit to the move layer.
	for (i = LAYER_MOVE; i < ANIM_LAYER_COUNT; i++) {
		animLayer_t *l = &cg_weapLayers[i];
		// A faint carry/action overlay is still fading to the underlying pose;
		// promoting it to a full-weight entry would jump back into that pose.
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
		// Ready means ready: a cancelled clip only eases the picture home, and a
		// shot takes the picture over at once. Its clip is never a lock.
		if ( ps->weaponstate == WEAPON_READY && move->fit != MOVE_FIT_RETURN &&
		     move->fit != MOVE_FIT_NONE ) {
			CG_WeapAnim_BeginReturn( def, ps, move );
		}
		if ( ps->weaponstate != WEAPON_READY || move->fit != MOVE_FIT_RETURN ) {
			move->fit = MOVE_FIT_NONE;
			move->targetWeight = 0.0f;
		}
		move->blendSpeed = MOVE_BLEND_SPEED;
	} else {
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
			// A cancel still easing home must not pop when the next state arrives.
			if ( move->fit == MOVE_FIT_RETURN ) move->blendSpeed = MOVE_BLEND_SPEED;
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

		// Lerp weight toward target.
		float delta = l->targetWeight - l->weight;
		float step  = l->blendSpeed * (float)msec;
		if ( step > 0.0f ) {
			if ( delta > 0.0f ) {
				l->weight += step < delta ? step : delta;
			} else if ( delta < 0.0f ) {
				l->weight -= step < -delta ? step : -delta;
			}
		}

		// Advance clip time (will be clamped/looped in pose sample).
		// A move return has reached its endpoint before fading to idle. Keep
		// that endpoint during the fade instead of playing outward again.
		if ( l->weight > 0.0f && (i != LAYER_MOVE || l->targetWeight > 0.0f) ) {
			l->time += (float)msec * (i == LAYER_RETAINED ? cg_retainedRate : 1.0f);
		}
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
	} else if ( move->fit == MOVE_FIT_RETURN ) {
		float s, eased;
		move->returnTime += (float)msec;
		s = move->returnLength > 0.0f ? move->returnTime / move->returnLength : 1.0f;
		if ( s > 1.0f ) s = 1.0f;
		// The sprint clips already ease their pose, and the sprint layer plays
		// them on a linear clock. Easing this clock as well would hold near the
		// carry and then rush home. Linear, it is the ordinary exit's own motion.
		eased = move->clip == WANIM_SPRINT_IN || move->clip == WANIM_SPRINT_OUT ?
			s : s * s * ( 3.0f - 2.0f * s );
		move->time = move->returnFrom + ( move->returnTo - move->returnFrom ) * eased;
		if ( s >= 1.0f ) {
			// Home: hand back to idle with the same short crossfade a draw ends on.
			move->fit = MOVE_FIT_NONE;
			move->targetWeight = 0.0f;
			move->blendSpeed = MOVE_BLEND_SPEED;
		}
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
	// and YY flows, it never snaps: with the gun READY the lowering comes home
	// with the move layer's return, up the drop it went down. A shot or the
	// action started on that command takes the picture instead. Out of a holster
	// still on screen that is the move layer's crossfade, from the pose shown;
	// out of one run out and hung there was no gun on screen to flow from, and
	// it is in hand at once, already firing or being worked (MW2 starts that
	// animation with no blend, and its drop has played out: WeaponRunXModelAnims,
	// 59b5e0). A drop that runs on toward another gun keeps the lowering to
	// its end.
	// A holster starts from the lowering on screen, like its drop clip
	// (CG_WeapAnim_BeginHolster): a ladder grabbed again while a cancelled
	// holster is still coming home takes the gun down from where it is, over
	// the new holster's time, never from the top.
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
		} else if ( move->fit == MOVE_FIT_RETURN && move->returnFrom != move->returnTo ) {
			cg_ladderLower = cg_ladderLowerFrom * ( move->time - move->returnTo ) / ( move->returnFrom - move->returnTo );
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
	if (ps->weaponstate == WEAPON_RAISING) {
		sample.clip = WANIM_RAISE;
		duration = BG_WeaponDrawTime(ps);
	} else if (ps->weaponstate == WEAPON_FIRING) {
		sample.clip = WANIM_FIRE;
		duration = BG_QuickActionInPlace(ps->weapon) ? BG_MELEE_TIME - BG_MELEE_DELAY : BG_QUICK_ACTION_HOLD;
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
	// cover it. YY's draw/drop traversal has its own move-layer cancellation.
	if (next == WEAPON_FIRING) {
		cg_returnTime = RETURN_BLEND_MSEC;
	} else if (cg_lastFrameValid && transition) {
		cg_returnSource = cg_lastFrame;
		cg_returnFrame = cg_lastFrame.backlerp >= .5f ? cg_lastFrame.oldframe : cg_lastFrame.frame;
		cg_returnPoseValid = cg_lastPoseValid;
		if (cg_returnPoseValid) cg_returnPose = cg.weaponPose;
		cg_returnTime = 0;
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
			// Blend onto accumulated pose.
			modelPose_t blended;
			trap_R_BlendModelPoses( &blended,
			                        &cg.weaponPose, 1.0f - l->weight,
			                        &layerPose,     l->weight );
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

// Each interruption starts from the displayed wrist. The renderer takes the
// shortest arc to the new ordinary clip. The pistol retains its own layers.
static void CG_WeapAnim_SupportWrist(const playerState_t *ps, refEntity_t *entity) {
	const weapAnimDef_t *def = &bg_weapAnimDefs[WP_G19];
	static modelPose_t shown;
	modelPose_t source, target, mixed;
	int goal = -1;
	float weight;

	if (!entity->pose || entity->pose->numJoints <= G19_WRIST_JOINT) {
		cg_wristValid = qfalse;
		return;
	}
	if ((ps->pm_flags & PMF_SPRINTING) && !(ps->weaponAction & WA_TYPE_MASK) &&
		(ps->weaponstate == WEAPON_RAISING || ps->weaponstate == WEAPON_DROPPING ||
		 ps->weaponstate == WEAPON_READY || ps->weaponstate == WEAPON_SPRINT_IN ||
		 ps->weaponstate == WEAPON_SPRINTING || ps->weaponstate == WEAPON_SPRINT_OUT))
		goal = WANIM_SPRINT_LOOP;
	else if (ps->weaponstate == WEAPON_READY || ps->weaponstate == WEAPON_SPRINT_OUT)
		goal = WANIM_IDLE;

	if (goal >= 0) {
		int frame = def->clips[goal].firstFrame;
		if (!trap_R_BuildModelPose(entity->hModel, frame, frame, 0, &target)) return;
		target.joints[0] = target.joints[G19_WRIST_JOINT];
	} else {
		target.joints[0] = entity->pose->joints[G19_WRIST_JOINT];
	}
	if (!cg_wristValid || cg.time < cg_wristStart) {
		cg_wristFrom = target.joints[0];
		cg_wristStart = cg.time;
	} else if (goal != cg_wristGoal) {
		cg_wristFrom = cg_wristShown;
		cg_wristStart = cg.time;
	}
	cg_wristGoal = goal;
	cg_wristValid = qtrue;
	weight = (cg.time - cg_wristStart) * MOVE_BLEND_SPEED;
	if (weight < 1.0f) {
		source.numJoints = target.numJoints = 1;
		source.joints[0] = cg_wristFrom;
		trap_R_BlendModelPoses(&mixed, &source, 1.0f-weight, &target, weight);
		cg_wristShown = mixed.joints[0];
	} else {
		cg_wristShown = target.joints[0];
	}
	shown = *entity->pose;
	shown.joints[G19_WRIST_JOINT] = cg_wristShown;
	entity->pose = &shown;
}

qboolean CG_WeapAnim_Apply( playerState_t *ps, refEntity_t *entity, int msec ) {
	if ( ps->weapon <= WP_NONE || ps->weapon >= WP_NUM_WEAPONS ) return qfalse;
	// native or QVM alike: a QVM's pose pointer is translated, and bounds
	// checked, at the engine's boundary (CL_AddRefEntityFromVM)
	entity->pose = CG_WeapAnim_BuildPose( ps, entity->hModel, msec ) ? &cg.weaponPose : NULL;
	if (ps->weapon == WP_G19) CG_WeapAnim_SupportWrist(ps, entity);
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
// here already reads as "no animation for this".
//
// hModel of 0 or a NULL path clears the table, so the weapon falls back to the
// legacy torso-mapped frame path instead of inheriting a previous weapon's.
// ---------------------------------------------------------------------------
void CG_WeapAnim_RegisterClips( int weapon, qhandle_t hModel, const char *cfgPath ) {
	// Indexed by WANIM_*; keep in step with the defines at the top of the file.
	static const char *names[WANIM_COUNT] = {
		"idle", "fire", "raise", "drop",
		"reload_start", "reload_loop", "reload_end",
		"sprint_in", "sprint_loop", "sprint_out", "first_raise", "alt_raise", "select_auto", "select_semi"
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
