/* MW2's aim fraction (fWeaponPosFrac) as PM_UpdateAimDownSightLerp (0x4A8370)
 * moves it, written out from the exe for the tests, apart from the code they
 * test (BG_AdsLerp):
 * - fOOPosAnimLength is one over the gun's aim-in and aim-out times, kept as
 *   floats (0x57ACF5-0x57AD2F);
 * - the step is the Pmove step's msec as a float (0x4A8393-0x4A839E), times
 *   perk_quickDrawSpeedScale with Sleight of Hand Pro (0x4A85AF-0x4A85D1),
 *   whichever way the aim is going: the multiply comes before the branch on
 *   the aim (0x4A85F2);
 * - aiming adds fOOPosAnimLength[0] times the step, not aiming takes
 *   fOOPosAnimLength[1] times the step off (0x4A85F6-0x4A863A), and the sum,
 *   stored as a float, is held to 0..1 (0x4A8643-0x4A865D);
 * - the x87 runs at 53 bits (the CRT's _controlfp_s with _PC_53 at 0x6BCFF0,
 *   from _cinit's _FPinit; CreateDevice's BehaviorFlags 0x46 keep it,
 *   D3DCREATE_FPU_PRESERVE, 0x507481): the product of the two floats is
 *   exact, the sum is rounded to 53 bits, and fstps stores the float.
 * Peace runs it once a rendered frame on the frame's milliseconds, so a frame
 * here is MW2's command there. `scale` is the perk's scale where the player
 * has it and 1 where not, as the test decides it. */
static float Mw2AimStep(float frac, int aiming, float inTime, float outTime, int msec, float scale) {
	float oo[2], step = (float)msec;
	oo[0] = 1.0f / inTime;
	oo[1] = 1.0f / outTime;
	if (scale != 1.0f) step = scale * step;
	frac = (float)(aiming ? (double)frac + (double)oo[0] * step : (double)frac - (double)oo[1] * step);
	return frac < 0.0f ? 0.0f : frac > 1.0f ? 1.0f : frac;
}
/* The frames from the hip to full aim (aiming) or from full aim to the hip
 * (not): the frame the fraction first reaches its end, the first counted 1. */
static int Mw2AimFrames(int aiming, float inTime, float outTime, int msec, float scale) {
	float frac = aiming ? 0.0f : 1.0f, end = aiming ? 1.0f : 0.0f;
	int n = 0;
	while (frac != end) {
		frac = Mw2AimStep(frac, aiming, inTime, outTime, msec, scale);
		n++;
	}
	return n;
}
