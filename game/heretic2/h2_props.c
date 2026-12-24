/*
 * Heretic II in the base game's module: the things a level is furnished
 * with. An obj_ or light_ class is a model standing where the level put
 * it - a barrel, a chair, a torch on the wall: its model is the one in
 * models/objects of its name, and the room it takes is the model's own
 * (the half-width and the heights below are the first frame's, as the
 * game's data has them).
 *
 * They stand and, the solid ones, are in the way; none of them burns,
 * breaks, is pushed or does what its level expects of it yet.
 */

#include "../header/local.h"

typedef struct
{
	const char *classname;
	const char *model;
	short solid;		/* in the way, or walked through */
	short radius;		/* half its width, no more than a player's reach */
	short bottom, height;	/* (the model's lowest and highest) */
} h2_prop_t;

static const h2_prop_t h2_props[] = {
	{ "light_buglight", "models/objects/lights/bug/tris.fm", 0, 7, -8, 27 },
	{ "light_chandelier1", "models/objects/chandelier/chan1/tris.fm", 0, 32, -44, 44 },
	{ "light_chandelier2", "models/objects/chandelier/chan2/tris.fm", 0, 29, -39, 39 },
	{ "light_chandelier3", "models/objects/chandelier/chan3/tris.fm", 0, 32, -81, 0 },
	{ "light_floortorch", "models/objects/lights/floortorch/tris.fm", 1, 20, -19, 19 },
	{ "light_gem2", "models/objects/lights/sinkcity/light-2/tris.fm", 0, 7, -7, 7 },
	{ "light_lantern1", "models/objects/lights/lantern-1/tris.fm", 0, 17, -26, 22 },
	{ "light_lantern2", "models/objects/lights/lantern-2/tris.fm", 0, 5, -26, 41 },
	{ "light_lantern3", "models/objects/lights/lantern-3/tris.fm", 0, 5, -14, 12 },
	{ "light_lantern4", "models/objects/lights/lantern-4/tris.fm", 0, 20, -7, 16 },
	{ "light_lantern5", "models/objects/lights/lantern-4/tris.fm", 0, 20, -7, 16 },
	{ "light_torch1", "models/objects/lights/sinkcity/light-1/tris.fm", 0, 13, -9, 9 },
	{ "light_walltorch", "models/objects/lights/walltorch/tris.fm", 0, 16, -16, 16 },
	{ "obj_andwallhanging", "models/objects/andwallhang/tris.fm", 0, 23, -22, 23 },
	{ "obj_banner", "models/objects/banner/wall/tris.fm", 0, 32, -250, 0 },
	{ "obj_banneronpole", "models/objects/banner/onpole/tris.fm", 0, 32, -23, 33 },
	{ "obj_barrel", "models/objects/barrel/normal/tris.fm", 1, 16, -19, 19 },
	{ "obj_barrel_explosive", "models/objects/barrel/normal/tris.fm", 1, 16, -19, 19 },
	{ "obj_barrel_metal", "models/objects/barrel/metal/tris.fm", 1, 12, -19, 19 },
	{ "obj_basket", "models/objects/pots/basket/tris.fm", 1, 15, -22, 22 },
	{ "obj_bench", "models/objects/chairs/bench/tris.fm", 1, 22, -10, 10 },
	{ "obj_bigcrystal", "models/objects/crystals/bigcrystal/tris.fm", 1, 32, -54, 51 },
	{ "obj_biotank", "models/objects/labs/biotank/tris.fm", 1, 31, -52, 52 },
	{ "obj_bookclosed", "models/objects/books/bookclosed/tris.fm", 0, 8, -2, 2 },
	{ "obj_bookopen", "models/objects/books/bookopen/tris.fm", 0, 13, -1, 1 },
	{ "obj_bottle1", "models/objects/jars/bottle/tris.fm", 0, 5, -7, 7 },
	{ "obj_broom", "models/objects/broom/tris.fm", 0, 10, -24, 24 },
	{ "obj_bucket", "models/objects/bucket/tris.fm", 0, 10, -9, 9 },
	{ "obj_bush1", "models/objects/plants/bush1/tris.fm", 0, 32, -20, 20 },
	{ "obj_bush2", "models/objects/plants/bush2/tris.fm", 0, 32, -62, 62 },
	{ "obj_cactus", "models/objects/plants/cactus/tris.fm", 1, 23, -45, 45 },
	{ "obj_cactus3", "models/objects/plants/cactus3/tris.fm", 1, 17, -33, 37 },
	{ "obj_cactus4", "models/objects/plants/cactus4/tris.fm", 1, 10, -11, 11 },
	{ "obj_cauldron", "models/objects/pots/caldrn/tris.fm", 1, 24, -10, 10 },
	{ "obj_chair1", "models/objects/chairs/chair1/tris.fm", 1, 17, -28, 28 },
	{ "obj_chair2", "models/objects/chairs/chair2/tris.fm", 1, 30, -30, 30 },
	{ "obj_chair3", "models/objects/chairs/chair3/tris.fm", 1, 23, -28, 28 },
	{ "obj_chest1", "models/objects/chests/chest1/tris.fm", 1, 28, -19, 19 },
	{ "obj_chest2", "models/objects/chests/chest2/tris.fm", 1, 17, -10, 10 },
	{ "obj_chest3", "models/objects/chests/chest3/tris.fm", 1, 20, -6, 6 },
	{ "obj_choppeddude", "models/objects/torture/guy2/tris.fm", 0, 32, -8, 8 },
	{ "obj_claybowl", "models/objects/pots/claybowl/tris.fm", 0, 8, -2, 2 },
	{ "obj_clayjar", "models/objects/pots/clayjar/tris.fm", 1, 18, -25, 25 },
	{ "obj_cocoon", "models/objects/eggs/cocoon/tris.fm", 0, 30, -35, 35 },
	{ "obj_cocoonopen", "models/objects/eggs/cocoon/tris.fm", 0, 30, -35, 35 },
	{ "obj_cog1", "models/objects/cogs/cog1/tris.fm", 1, 12, -22, 22 },
	{ "obj_eggpan", "models/objects/pots/eggpan/tris.fm", 0, 11, -1, 1 },
	{ "obj_firepot", "models/objects/pots/firepot/tris.fm", 1, 20, -13, 13 },
	{ "obj_fishhead1", "models/objects/fishheads/fishhead1/tris.fm", 0, 32, -88, 119 },
	{ "obj_fishhead2", "models/objects/fishheads/fishhead2/tris.fm", 0, 32, -113, 126 },
	{ "obj_fishtrap", "models/objects/fishtrap/tris.fm", 1, 28, -13, 13 },
	{ "obj_flagonpole", "models/objects/flags/onpole/tris.fm", 0, 32, -64, 144 },
	{ "obj_floor_candelabrum", "models/objects/lights/candelabrum/tris.fm", 1, 11, -36, 36 },
	{ "obj_fountain_fish", "models/objects/fountainfish/tris.fm", 1, 32, -50, 50 },
	{ "obj_frypan", "models/objects/pots/frypan/tris.fm", 0, 5, -11, 11 },
	{ "obj_gascan", "models/objects/barrel/gascan/tris.fm", 1, 8, -14, 14 },
	{ "obj_gorgonbones", "models/objects/bones/gorgon/tris.fm", 0, 32, -9, 9 },
	{ "obj_grass", "models/objects/plants/grass/tris.fm", 0, 15, -12, 11 },
	{ "obj_hanging_ogle", "models/objects/torture/ogle/tris.fm", 0, 13, -35, 36 },
	{ "obj_hangingdude", "models/objects/torture/guy1/tris.fm", 0, 12, -55, 9 },
	{ "obj_jawbone", "models/objects/bones/jaws/tris.fm", 0, 12, -13, 9 },
	{ "obj_jug1", "models/objects/jars/jug/tris.fm", 0, 7, -7, 6 },
	{ "obj_kettle", "models/objects/pots/kettle/tris.fm", 0, 7, -9, 9 },
	{ "obj_lab_parts_container", "models/objects/labs/container1/tris.fm", 1, 8, -11, 16 },
	{ "obj_lab_tray", "models/objects/labs/tray/tris.fm", 0, 12, -6, 6 },
	{ "obj_larva", "models/objects/eggs/larva/tris.fm", 0, 12, -5, 6 },
	{ "obj_larvabrokenegg", "models/objects/eggs/brokenegg/tris.fm", 0, 6, -5, 5 },
	{ "obj_larvaegg", "models/objects/eggs/eggs/tris.fm", 0, 14, -6, 6 },
	{ "obj_lever1", "models/objects/levers/lever1/tris.fm", 1, 13, -17, 17 },
	{ "obj_lever2", "models/objects/levers/lever2/tris.fm", 1, 14, -9, 9 },
	{ "obj_lever3", "models/objects/levers/lever3/tris.fm", 1, 7, -12, 12 },
	{ "obj_metalchunk1", "models/objects/pipes/metalchunks/tris.fm", 0, 25, -4, 4 },
	{ "obj_metalchunk2", "models/objects/pipes/metalchunks/tris.fm", 0, 25, -4, 4 },
	{ "obj_metalchunk3", "models/objects/pipes/metalchunks/tris.fm", 0, 25, -4, 4 },
	{ "obj_minecart", "models/objects/carts/mine/tris.fm", 1, 28, -21, 20 },
	{ "obj_minecart2", "models/objects/carts/mine/tris.fm", 1, 28, -21, 20 },
	{ "obj_minecart3", "models/objects/carts/mine/tris.fm", 1, 28, -21, 20 },
	{ "obj_moss1", "models/objects/moss/tris.fm", 0, 20, 0, 80 },
	{ "obj_moss2", "models/objects/moss/tris.fm", 0, 20, 0, 80 },
	{ "obj_moss3", "models/objects/moss/tris.fm", 0, 20, 0, 80 },
	{ "obj_moss4", "models/objects/moss/tris.fm", 0, 20, 0, 80 },
	{ "obj_moss5", "models/objects/moss/tris.fm", 0, 20, 0, 80 },
	{ "obj_nest", "models/objects/nest/tris.fm", 0, 32, -4, 4 },
	{ "obj_pick", "models/objects/tools/pick/tris.fm", 0, 12, -2, 3 },
	{ "obj_pipe1", "models/objects/pipes/pipe1/tris.fm", 1, 24, -7, 5 },
	{ "obj_pipe2", "models/objects/pipes/pipe2/tris.fm", 1, 25, -5, 6 },
	{ "obj_pipewheel", "models/objects/pipes/pipewheel/tris.fm", 0, 14, -12, 12 },
	{ "obj_plant1", "models/objects/plants/plant1/tris.fm", 0, 19, -25, 25 },
	{ "obj_plant2", "models/objects/plants/plant2/tris.fm", 0, 32, -22, 22 },
	{ "obj_plant3", "models/objects/plants/plant3/tris.fm", 0, 11, -12, 12 },
	{ "obj_pottedplant", "models/objects/pots/plant/tris.fm", 1, 32, -31, 31 },
	{ "obj_pushcart", "models/objects/carts/pushcart/tris.fm", 1, 32, -18, 17 },
	{ "obj_queenchair", "models/objects/chairs/queen/tris.fm", 1, 32, -49, 49 },
	{ "obj_queenthrone", "models/objects/chairs/queen/tris.fm", 1, 32, -49, 49 },
	{ "obj_rocks1", "models/objects/rocks/rock1/tris.fm", 1, 12, -4, 4 },
	{ "obj_rocks2", "models/objects/rocks/rock2/tris.fm", 1, 32, -19, 19 },
	{ "obj_rope", "models/objects/rope/tris.fm", 0, 32, -14, 14 },
	{ "obj_scroll", "models/objects/scroll/tris.fm", 0, 18, -3, 3 },
	{ "obj_shovel", "models/objects/shovel/tris.fm", 0, 7, -21, 21 },
	{ "obj_shrine", "models/objects/shrine/tris.fm", 1, 32, -40, 40 },
	{ "obj_sign1", "models/objects/signs/sign1/tris.fm", 0, 29, -5, 19 },
	{ "obj_sign4", "models/objects/signs/sign4/tris.fm", 0, 20, -30, 30 },
	{ "obj_skullpole", "models/objects/flags/totempole/tris.fm", 1, 16, -47, 47 },
	{ "obj_spellbook", "models/objects/spellbook/book/tris.fm", 1, 15, -35, 42 },
	{ "obj_statue_corvus", "models/objects/statue/corvus/tris.fm", 1, 29, 0, 119 },
	{ "obj_statue_dolphin1", "models/objects/statue/dolphin/tris.fm", 1, 32, -31, 31 },
	{ "obj_statue_dragon", "models/objects/statue/dragon/tris.fm", 1, 32, -72, 72 },
	{ "obj_statue_duckbill1", "models/objects/statue/duckbill/tris.fm", 1, 32, -53, 53 },
	{ "obj_statue_guardian", "models/objects/statue/guardian/tris.fm", 1, 32, -159, 217 },
	{ "obj_statue_saraphbust", "models/objects/statue/saraphbust/tris.fm", 1, 18, -24, 24 },
	{ "obj_statue_sariph", "models/objects/statue/sariph/tris.fm", 1, 28, -41, 49 },
	{ "obj_statue_sithraguard", "models/objects/statue/sithraguard/tris.fm", 1, 32, -58, 40 },
	{ "obj_statue_tchecktrik_bust", "models/objects/statue/tchecktrikbust/tris.fm", 1, 11, -15, 15 },
	{ "obj_statue_techeckrikleft", "models/objects/statue/tcheckrik/tris.fm", 1, 32, -49, 49 },
	{ "obj_statue_techeckrikright", "models/objects/statue/tcheckrik/tris.fm", 1, 32, -49, 49 },
	{ "obj_statue_techeckriktomb", "models/objects/statue/tomb/tris.fm", 1, 32, -15, 15 },
	{ "obj_stein", "models/objects/stein/tris.fm", 0, 4, -4, 4 },
	{ "obj_table1", "models/objects/tables/table1/tris.fm", 1, 32, -18, 18 },
	{ "obj_table2", "models/objects/tables/table2/tris.fm", 1, 32, -18, 18 },
	{ "obj_tapper", "models/objects/tapper/tris.fm", 0, 5, -2, 3 },
	{ "obj_throne", "models/objects/chairs/throne/tris.fm", 1, 23, -44, 44 },
	{ "obj_torture_ironmaiden", "models/objects/torture/ironmaiden/tris.fm", 1, 32, -50, 50 },
	{ "obj_torture_rack", "models/objects/torture/rack/tris.fm", 1, 32, -20, 20 },
	{ "obj_torture_table", "models/objects/torture/table/tris.fm", 1, 32, -23, 23 },
	{ "obj_torture_wallring", "models/objects/torture/wallring/tris.fm", 0, 4, -6, 6 },
	{ "obj_tree2", "models/objects/plants/tree2/tris.fm", 0, 32, -287, 287 },
	{ "obj_tree3", "models/objects/plants/tree3/tris.fm", 0, 32, -288, 296 },
	{ "obj_treestump", "models/objects/plants/treestump/tris.fm", 1, 19, -17, 17 },
	{ "obj_treetall", "models/objects/plants/talltree/tris.fm", 0, 32, -344, 344 },
	{ "obj_urn", "models/objects/pots/urn/tris.fm", 1, 13, -30, 30 },
	{ "obj_wallringplaque", "models/objects/torture/plaque/tris.fm", 0, 21, -16, 16 },
	{ "obj_web", "models/objects/web/web/tris.fm", 0, 30, -20, 20 },
	{ "obj_wheelbarrow", "models/objects/wheelbarrow/tris.fm", 1, 32, -21, 21 },
	{ "obj_wheelbarrowdamaged", "models/objects/wheelbarrow/tris.fm", 1, 32, -21, 21 },
	{ "obj_woodpile", "models/objects/wood/tris.fm", 1, 21, -9, 11 },
	{ NULL, NULL, 0, 0, 0, 0 }
};

/*
 * Spawns ent if its class is one of the table's: false if it is not.
 */
qboolean
H2_SpawnProp(edict_t *ent)
{
	const h2_prop_t *prop;
	const char *digit;

	for (prop = h2_props; prop->classname; prop++)
	{
		if (!strcmp(prop->classname, ent->classname))
		{
			break;
		}
	}

	if (!prop->classname)
	{
		return false;
	}

	ent->movetype = MOVETYPE_NONE;
	ent->solid = prop->solid ? SOLID_BBOX : SOLID_NOT;
	VectorSet(ent->mins, -prop->radius, -prop->radius, prop->bottom);
	VectorSet(ent->maxs, prop->radius, prop->radius, prop->height);
	ent->s.modelindex = gi.modelindex((char *)prop->model);

	/* (a class in several looks - obj_moss1 to obj_moss5 - is one model
	 * with a skin for each; a level may name the skin itself) */
	if (st.skinnum > 0)
	{
		ent->s.skinnum = st.skinnum;
	}
	else if (!strncmp(ent->classname, "obj_moss", 8))
	{
		digit = ent->classname + 8;

		if ((*digit >= '1') && (*digit <= '4'))
		{
			ent->s.skinnum = *digit - '1';
		}
	}

	gi.linkentity(ent);
	return true;
}
