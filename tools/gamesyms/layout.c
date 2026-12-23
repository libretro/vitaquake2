/* The structures a game module shares with the engine, as the module's
 * own headers lay them out: tools/rhitest/run.sh builds this once for
 * every module (HDR and HDR2 its shared.h and game.h) and holds what
 * each prints to what the base game's prints.  A module whose qboolean,
 * trace_t or edict is another size reads the engine's memory as
 * something else. */
#include HDR
#include HDR2
#include <stddef.h>

int layout_sink (const char *format, ...);

#define S(type) (int)sizeof(type)
#define O(type, field) (int)offsetof(type, field)

int main (void)
{
	static const int sizes[] = {
		S(qboolean), S(trace_t), S(csurface_t), S(cplane_t), S(usercmd_t),
		S(pmove_state_t), S(pmove_t), S(entity_state_t), S(player_state_t),
		S(link_t), S(game_import_t), S(game_export_t),
		O(trace_t, ent), O(pmove_t, cmd), O(pmove_t, snapinitial),
		O(pmove_t, numtouch), O(pmove_t, viewangles), O(pmove_t, trace),
		O(player_state_t, gunindex), O(player_state_t, stats),
		O(cvar_t, name), O(cvar_t, string), O(cvar_t, latched_string),
		O(cvar_t, flags), O(cvar_t, modified), O(cvar_t, value),
		O(edict_t, inuse), O(edict_t, linkcount), O(edict_t, area),
		O(edict_t, svflags), O(edict_t, mins), O(edict_t, solid),
		O(edict_t, clipmask), O(edict_t, owner),
		O(gclient_t, ps), O(gclient_t, ping)
	};
	unsigned i;

	for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++)
		layout_sink ("%d ", sizes[i]);
	layout_sink ("\n");
	return 0;
}
