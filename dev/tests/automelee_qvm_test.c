/* MW2's auto melee across the QVM boundary: cgame's third exception is one
 * export (CG_AUTO_MELEE, which the client asks once a command) and one import
 * (trap_SetAutoMelee, cgame's answer). automelee_test.c drives the native
 * pair. A cgame.qvm has no C wrapper: its call goes through the equ stub in
 * cg_syscalls.asm, and the arguments are exactly the words q3lcc pushes for
 * cg_automelee.c's call, two floats and three ints. That is what a client
 * runs by default (vm_cgame 2), and always on a pure server.
 *
 * This loads a QVM that q3lcc and q3asm built from the real cg_automelee.c
 * and cg_syscalls.asm (automelee_qvm_cgame.c is its driver). The real vm.c and
 * vm_interpreted.c run it; the client's call is CL_AutoMelee's own,
 * VM_Call( cgvm, CG_AUTO_MELEE, buttons, frame msec ); the real
 * CL_CgameSystemCalls answers the trap into the real CL_SetAutoMelee. Each
 * answer must reach the client exactly as cgame pushed it: a press's lunge
 * (its distance and 16-bit yaw), the pull's two angles, and its UPDATING. */
#include "qvm_engine.h"	/* the engine state and the QVM loader (client.h: bg_public.h's BG_MELEE_*) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the QVM driver's own commands (automelee_qvm_cgame.c) */
#define AQ_SETUP	1000	/* returns the target's distance */
#define AQ_STATE	1001
#define AQ_LERP		1002	/* returns AIM_AUTOMELEE_LERP */

static int checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); exit(1); } } while (0)

static int traps;
static intptr_t lastArgs[6];

/* Every trap the QVM makes goes through the engine's own dispatcher. */
static intptr_t CountedSystemCalls( intptr_t *args ) {
	if ( args[0] == CG_SETAUTOMELEE ) {
		traps++;
		memcpy( lastArgs, args, sizeof( lastArgs ) );
	}
	return CL_CgameSystemCalls( args );
}

static int Bits( float f ) { int i; memcpy( &i, &f, sizeof( i ) ); return i; }

/* One command's question, as CL_AutoMelee asks it: cgame answers once, and
 * the client holds exactly what it pushed. */
static void Ask( int buttons, int msec ) {
	int before = traps;
	VM_Call( cgvm, CG_AUTO_MELEE, buttons, msec );
	CHECK( traps == before + 1 );
	CHECK( Bits( cl.autoMeleePitch ) == (int)lastArgs[1] && Bits( cl.autoMeleeYaw ) == (int)lastArgs[2] );
	CHECK( cl.autoMeleeChargeYaw == (int)lastArgs[3] && cl.autoMeleeChargeDist == (int)lastArgs[4] );
	CHECK( cl.autoMeleePulling == ( lastArgs[5] != 0 ) );
}

int main( int argc, char **argv ) {
	static const int msecs[] = { 8, 16, 33 };
	const float view = 15;
	float track, step;
	int k, r, range, lerp;
	CHECK( argc == 2 );
	qvmPath = argv[1];
	VM_Init();
	cgvm = VM_Create( "cgame", CountedSystemCalls, VMI_BYTECODE );
	CHECK( cgvm != NULL && !cgvm->compiled );
	lerp = VM_Call( cgvm, AQ_LERP );

	for ( r = 0; r < (int)( sizeof( msecs ) / sizeof( msecs[0] ) ); r++ ) {
		const int msec = msecs[r];
		/* a press: a target in range and region, 15 degrees off the view; the
		 * lunge is its distance less BG_MELEE_CHARGE_TARGET_GAP toward yaw 0,
		 * and nothing pulls yet */
		range = VM_Call( cgvm, AQ_SETUP, (int)view );
		Ask( BUTTON_MELEE, msec );
		CHECK( cl.autoMeleeChargeDist == range - BG_MELEE_CHARGE_TARGET_GAP && cl.autoMeleeChargeYaw == 0 );
		CHECK( cl.autoMeleePitch == 0 && cl.autoMeleeYaw == 0 && !cl.autoMeleePulling );
		/* the knife's draw: UPDATING, each command closing lerp * dt of the yaw
		 * left, or all of it once that would pass it (DiffTrack), the lunge
		 * sent only on the press */
		VM_Call( cgvm, AQ_STATE, 1 );
		for ( track = view, k = 0; k < 5; k++ ) {
			Ask( 0, msec );
			step = ( 0 - track ) * lerp * ( msec * 0.001f );
			if ( fabs( track ) <= 0.001f || fabs( step ) > fabs( track ) ) {
				step = -track;
			}
			CHECK( cl.autoMeleePulling && cl.autoMeleeChargeDist == 0 && cl.autoMeleeChargeYaw == 0 );
			CHECK( fabs( cl.autoMeleeYaw - step ) < 1e-4f && cl.autoMeleePitch == 0 );
			track += step;
		}
		/* the hit resets it */
		VM_Call( cgvm, AQ_STATE, 2 );
		Ask( 0, msec );
		CHECK( !cl.autoMeleePulling && cl.autoMeleeYaw == 0 );
		/* a press with the target behind the view: nothing */
		VM_Call( cgvm, AQ_SETUP, 180 );
		Ask( BUTTON_MELEE, msec );
		CHECK( cl.autoMeleeChargeDist == 0 && !cl.autoMeleePulling );
	}

	VM_Free( cgvm );
	printf( "PASS: %d auto melee QVM boundary checks (q3lcc/q3asm cg_automelee.c + cg_syscalls.asm, vm_interpreted.c, CL_CgameSystemCalls, CL_SetAutoMelee)\n", checks );
	return 0;
}
