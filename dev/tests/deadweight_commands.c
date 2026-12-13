/* Use the real cgame command handler in its own translation unit. The game
 * module's console traps have different signatures from the client's. */
#define trap_SendConsoleCommand DW_ClientConsole
#define trap_Argv DW_ClientArgv
#define trap_Argc DW_ClientArgc
#include "../../code/cgame/cg_servercmds.c"

void DW_DispatchClassCommand(void) {
	CG_ClassCommand(CG_Argv(0));
}
