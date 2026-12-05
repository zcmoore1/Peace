/* The real cg_sights.c for view_test.c, in its own TU (Q3 headers have no
 * include guards), with its aim times read out so the test never copies one. */
#include "../../code/cgame/cg_sights.c"
int ViewTestSightIn( int weapon ) { return (int)cg_sights[weapon].inTime; }
/* The time the aim clock runs a way on: the sight file's, or with none the default. */
float ViewTestAimTime( int weapon, qboolean in ) {
	const weaponSights_t *def = &cg_sights[weapon];
	if ( !def->iron.valid ) return in ? CG_SIGHTS_DEFAULT_IN_TIME : CG_SIGHTS_DEFAULT_OUT_TIME;
	return in ? def->inTime : def->outTime;
}
