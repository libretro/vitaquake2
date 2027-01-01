/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune: the things that stand about. A prop's class names the
 * directory its model is in; how large it is, the model says. */

#include "../header/local.h"
#include "sf_models.h"

/* qcommon/ghoulkit.c */
qboolean GhoulKit_Size(const char *name, float *mins, float *maxs,
		int *frames, float *ms);

typedef struct
{
	const char *classname;
	const char *model;
	float size; /* (0: as it is) */
} sf_prop_t;

/* what breaks: after how much, what it sounds like and is in pieces of, how
 * many (0: by how large it is) and how large ones */
typedef struct
{
	const char *classname;
	short health;
	byte surface, kind, count, size;
} sf_break_t;

static const sf_break_t sf_breaks[] = {
	{ "light_generic_candelabra", 500, 28, 10, 0, 1 },
	{ "misc_bosnia_searchlight", 1000, 28, 9, 0, 0 },
	{ "misc_castle_armor", 500, 28, 9, 0, 0 },
	{ "misc_castle_bust", 1000, 18, 16, 0, 0 },
	{ "misc_castle_cannon", 1000, 28, 9, 0, 0 },
	{ "misc_castle_chair", 500, 15, 18, 0, 0 },
	{ "misc_castle_chair_big", 500, 15, 18, 0, 0 },
	{ "misc_castle_globe", 1000, 0, 25, 0, 0 },
	{ "misc_castle_hedge", 500, 15, 18, 25, 1 },
	{ "misc_castle_tree", 1000, 15, 18, 35, 2 },
	{ "misc_generic_barbwire_coil", 500, 28, 0, 15, 1 },
	{ "misc_generic_barrel_burning", 260, 28, 9, 0, 2 },
	{ "misc_generic_barrel_chemical", 260, 28, 9, 0, 0 },
	{ "misc_generic_bench", 250, 14, 17, 10, 2 },
	{ "misc_generic_bookshelf", 500, 14, 17, 0, 3 },
	{ "misc_generic_broom", 60, 14, 17, 0, 1 },
	{ "misc_generic_bunk", 500, 28, 8, 0, 2 },
	{ "misc_generic_car_american", 2000, 28, 8, 0, 1 },
	{ "misc_generic_car_european", 2000, 28, 8, 0, 1 },
	{ "misc_generic_car_honda", 2000, 28, 8, 0, 1 },
	{ "misc_generic_car_sports", 2000, 28, 8, 0, 1 },
	{ "misc_generic_cart", 1000, 28, 8, 0, 1 },
	{ "misc_generic_cash_register", 500, 28, 8, 0, 1 },
	{ "misc_generic_chair_legs", 400, 28, 8, 0, 1 },
	{ "misc_generic_chair_office", 600, 28, 11, 0, 1 },
	{ "misc_generic_chunks_brick", 50, 20, 2, 0, 1 },
	{ "misc_generic_comp_keyboard", 100, 28, 25, 0, 1 },
	{ "misc_generic_comp_monitor", 250, 38, 25, 0, 1 },
	{ "misc_generic_comp_monitor2", 250, 38, 25, 0, 1 },
	{ "misc_generic_crate_fish", 500, 14, 17, 0, 1 },
	{ "misc_generic_desk_phone", 50, 28, 25, 0, 1 },
	{ "misc_generic_fan_big", 500, 28, 11, 0, 1 },
	{ "misc_generic_faucet", 150, 28, 11, 0, 1 },
	{ "misc_generic_fire_extinguisher", 150, 28, 9, 0, 1 },
	{ "misc_generic_fire_hydrant", 500, 28, 9, 0, 1 },
	{ "misc_generic_fish", 150, 35, 32, 0, 1 },
	{ "misc_generic_fish_dead", 150, 35, 32, 0, 1 },
	{ "misc_generic_flag_pole", 500, 28, 9, 0, 1 },
	{ "misc_generic_forklift", 2000, 28, 9, 0, 1 },
	{ "misc_generic_garbage_bag", 100, 0, 25, 0, 1 },
	{ "misc_generic_heap", 200, 0, 17, 0, 1 },
	{ "misc_generic_orange_cone", 500, 21, 31, 5, 2 },
	{ "misc_generic_palette_jack", 1000, 28, 11, 15, 1 },
	{ "misc_generic_paper_blowing", 25, 0, 0, 0, 1 },
	{ "misc_generic_phone_booth", 1000, 28, 11, 0, 1 },
	{ "misc_generic_pillow", 100, 21, 31, 4, 1 },
	{ "misc_generic_plant_potted", 200, 0, 11, 0, 1 },
	{ "misc_generic_plant_tall", 200, 0, 0, 0, 1 },
	{ "misc_generic_radar_dish", 5000, 28, 9, 0, 1 },
	{ "misc_generic_radio", 100, 28, 9, 0, 1 },
	{ "misc_generic_security_camera", 200, 28, 9, 10, 1 },
	{ "misc_generic_shovel", 200, 28, 9, 0, 1 },
	{ "misc_generic_shrub", 200, 0, 0, 0, 1 },
	{ "misc_generic_sink", 200, 17, 15, 0, 1 },
	{ "misc_generic_sofa", 2000, 0, 0, 0, 1 },
	{ "misc_generic_sofa_chair", 1000, 0, 0, 0, 1 },
	{ "misc_generic_speaker", 100, 28, 9, 0, 1 },
	{ "misc_generic_sword", 150, 28, 9, 0, 1 },
	{ "misc_generic_sword_large", 150, 28, 9, 0, 1 },
	{ "misc_tokyo_samurai_suit", 1000, 28, 10, 10, 2 },
	{ "misc_tokyo_samurai_suit_small", 1000, 28, 10, 10, 1 },
	{ "misc_generic_table1", 400, 14, 17, 0, 1 },
	{ "misc_generic_table2", 1000, 28, 9, 0, 1 },
	{ "misc_generic_table_round", 400, 14, 17, 0, 1 },
	{ "misc_generic_tank_gas", 8, 28, 9, 0, 3 },
	{ "misc_generic_tank_propane", 8, 28, 9, 0, 0 },
	{ "misc_generic_toilet", 200, 21, 31, 0, 2 },
	{ "misc_generic_trash_ashtray", 100, 28, 9, 0, 1 },
	{ "misc_generic_trashcan_barrel", 200, 28, 9, 0, 1 },
	{ "misc_generic_tv_ceiling", 300, 28, 9, 0, 0 },
	{ "misc_generic_tv_wall", 300, 28, 9, 0, 0 },
	{ "misc_generic_urinal", 200, 21, 31, 0, 1 },
	{ "misc_generic_urinal_cake", 100, 21, 15, 0, 4 },
	{ "misc_generic_urn", 25, 37, 23, 20, 1 },
	{ "misc_generic_waste_basket_wire", 150, 28, 9, 0, 1 },
	{ "misc_generic_wet_floor_sign", 150, 0, 0, 0, 1 },
	{ "misc_iraq_basket", 50, 15, 18, 0, 0 },
	{ "misc_iraq_cart_camel", 300, 15, 18, 0, 0 },
	{ "misc_iraq_fruit_melon", 50, 27, 0, 0, 0 },
	{ "misc_iraq_fruit_orange", 50, 12, 0, 0, 0 },
	{ "misc_iraq_fruit_stand", 125, 15, 18, 0, 0 },
	{ "misc_iraq_partition", 400, 0, 0, 0, 0 },
	{ "misc_iraq_pottery", 25, 4, 0, 0, 0 },
	{ "misc_iraq_tree_palm", 1000, 15, 18, 0, 0 },
	{ "misc_newyork_burned_car", 10000, 28, 10, 20, 1 },
	{ "misc_newyork_gumball", 1000, 28, 11, 10, 1 },
	{ "misc_newyork_trashcan", 300, 28, 10, 10, 1 },
	{ "misc_siberia_carton3", 10000, 28, 9, 10, 1 },
	{ "misc_siberia_flag", 500, 0, 0, 0, 0 },
	{ "misc_siberia_searchlight", 10000, 28, 9, 10, 1 },
	{ "misc_siberia_snowcat", 10000, 28, 9, 20, 1 },
	{ "misc_tokyo_bowl", 100, 14, 17, 6, 1 },
	{ "misc_tokyo_fan", 50, 14, 14, 13, 4 },
	{ "misc_tokyo_gong", 1000, 28, 11, 10, 1 },
	{ "misc_tokyo_plant_bonsai", 100, 14, 17, 10, 1 },
	{ "misc_tokyo_samurai_suit_small", 1000, 28, 10, 10, 1 },
	{ "misc_tokyo_shoe", 100, 14, 17, 4, 1 },
	{ "misc_tokyo_stone_light", 1000, 17, 15, 10, 1 },
	{ "misc_uganda_chainsaw", 500, 28, 9, 10, 1 },
	{ "misc_uganda_cow_head", 100, 27, 0, 0, 0 },
	{ "misc_uganda_gore_pile", 300, 27, 0, 0, 0 },
	{ "misc_uganda_gutted_cow", 1000, 27, 32, 20, 1 },
	{ "misc_uganda_hook", 1000, 28, 9, 10, 1 },
	{ "misc_uganda_rocket_core", 500, 28, 9, 11, 1 },
	{ "misc_uganda_rocket_engine", 500, 28, 9, 20, 1 },
	{ "misc_uganda_side_o_beef", 500, 27, 32, 14, 1 }
};

/* What has a beam or a glow in its model, or hangs in the way, takes no more
 * room than this */
typedef struct
{
	const char *classname;
	short mins[3], maxs[3];
} sf_room_t;

static const sf_room_t sf_rooms[] = {
	{ "light_generic_candelabra_small", { -10, -5, -17 }, { 10, 5, 0 } },
	{ "light_generic_caged", { -3, -3, -10 }, { 3, 3, 5 } },
	{ "light_generic_emergency", { -6, -6, -5 }, { 6, 6, 5 } },
	{ "light_generic_emergency_blue", { -6, -6, -5 }, { 6, 6, 5 } },
	{ "light_generic_hanging", { -10, -10, -6 }, { 10, 10, 44 } },
	{ "light_generic_lantern", { -7, -6, -22 }, { 7, 6, 22 } },
	{ "light_generic_military_door_outside", { -19, -22, -8 }, { 19, 27, 10 } },
	{ "misc_generic_banner", { -4, -51, -70 }, { 4, 51, 70 } },
	{ "misc_generic_car_american", { -69, -30, -25 }, { 69, 30, 25 } },
	{ "misc_generic_car_european", { -91, -33, -28 }, { 91, 33, 30 } },
	{ "misc_generic_flag_pole", { -4, -65, -417 }, { 4, 38, 36 } },
	{ "misc_iraq_stealth", { -32, -32, -54 }, { 32, 32, 53 } },
	{ "misc_tokyo_fan", { -14, -24, -32 }, { 19, 24, 32 } },
	{ "misc_tokyo_gong", { -3, -29, -34 }, { 3, 29, 34 } }
};

/* ...and these none at all */
static const char *sf_airy[] = {
	"light_generic_alley_wall", "light_generic_street_modern", "misc_bosnia_searchbeam", "misc_generic_light_beam",
	"misc_generic_light_flare", "misc_generic_web_moss_animated", "misc_iraq_tree_palm"
};

static const sf_prop_t sf_props[] = {
	{ "light_generic_alley_wall", "ghoul/objects/light/alley_wall/light.ghb" },
	{ "light_generic_caged", "ghoul/objects/light/caged/caged.ghb" },
	{ "light_generic_candelabra", "ghoul/:candelabra" },
	{ "light_generic_candelabra_small", "ghoul/:candelabra_small" },
	{ "light_generic_chandelier", "ghoul/objects/light/chandelier/swing.ghb" },
	{ "light_generic_desk_lamp", "ghoul/objects/light/desk_lamp/lamp.ghb" },
	{ "light_generic_emergency", "ghoul/objects/light/emergency/emergency.ghb", 1.75f },
	{ "light_generic_emergency_blue", "ghoul/objects/light/emergency_blue/emergency.ghb", 1.75f },
	{ "light_generic_halfshell", "ghoul/objects/light/halfshell/shell.ghb" },
	{ "light_generic_hanging", "ghoul/objects/light/hanging/hanging.ghb" },
	{ "light_generic_lamp_hang", "ghoul/objects/light/lamp_hang/lamp.ghb" },
	{ "light_generic_lantern", "ghoul/objects/light/lantern/lantern.ghb" },
	{ "light_generic_lantern2", "ghoul/objects/light/lantern2/lantern2.ghb" },
	{ "light_generic_lantern3", "ghoul/objects/light/lantern3/lantern3.ghb" },
	{ "light_generic_military_door_outside", "ghoul/objects/light/military_door_outside/light.ghb" },
	{ "light_generic_shop", "ghoul/objects/light/shop/shop.ghb" },
	{ "light_generic_street_modern", "ghoul/objects/light/street_modern/modern.ghb" },
	{ "light_generic_street_old", "ghoul/objects/light/street_old/old.ghb" },
	{ "misc_bosnia_searchbeam", "ghoul/objects/bosnia/searchbeam/beam.ghb" },
	{ "misc_bosnia_searchlight", "ghoul/:searchlight" },
	{ "misc_bosnia_truck_old", "ghoul/:truck_old" },
	{ "misc_castle_armor", "ghoul/objects/castle/armor/armor.ghb" },
	{ "misc_castle_bust", "ghoul/objects/castle/bust/bust.ghb" },
	{ "misc_castle_cannon", "ghoul/objects/castle/cannon/cannon.ghb" },
	{ "misc_castle_chair", "ghoul/:castle_chair" },
	{ "misc_castle_chair_big", "ghoul/:castle_chair_big" },
	{ "misc_castle_globe", "ghoul/:castle_globe" },
	{ "misc_castle_hedge", "ghoul/objects/castle/hedge/hedge.ghb" },
	{ "misc_castle_tree", "ghoul/objects/castle/tree/tree.ghb" },
	{ "misc_generic_banner", "ghoul/objects/generic/banner_generic/banner.ghb" },
	{ "misc_generic_barbwire_coil", "ghoul/objects/generic/barbwire_coil/barbwire.ghb" },
	{ "misc_generic_barrel_burning", "ghoul/objects/generic/barrel_burning/barrel.ghb" },
	{ "misc_generic_barrel_chemical", "ghoul/objects/generic/barrel_chemical/barrel.ghb" },
	{ "misc_generic_bench", "ghoul/:bench" },
	{ "misc_generic_bookshelf", "ghoul/:bookshelf" },
	{ "misc_generic_broom", "ghoul/objects/generic/broom/broom.ghb" },
	{ "misc_generic_bunk", "ghoul/:bunk" },
	{ "misc_generic_car_american", "ghoul/objects/generic/car_american/off.ghb" },
	{ "misc_generic_car_european", "ghoul/objects/generic/car_european/car.ghb" },
	{ "misc_generic_car_honda", "ghoul/objects/generic/car_honda/car.ghb" },
	{ "misc_generic_car_sports", "ghoul/objects/generic/car_sports/car.ghb" },
	{ "misc_generic_cart", "ghoul/objects/generic/cart/cart.ghb" },
	{ "misc_generic_cash_register", "ghoul/objects/generic/cash_register/register.ghb" },
	{ "misc_generic_chair_legs", "ghoul/:chair_legs" },
	{ "misc_generic_chair_office", "ghoul/:chair_office" },
	{ "misc_generic_chunks_brick", "ghoul/objects/generic/chunks_brick/brick.ghb" },
	{ "misc_generic_comp_keyboard", "ghoul/objects/generic/comp_keyboard/keyboard.ghb" },
	{ "misc_generic_comp_monitor", "ghoul/objects/generic/comp_monitor/monitor.ghb" },
	{ "misc_generic_comp_monitor2", "ghoul/objects/generic/comp_monitor2/monitor2.ghb" },
	{ "misc_generic_crate_fish", "ghoul/objects/generic/crate_fish/crate.ghb" },
	{ "misc_generic_desk_phone", "ghoul/objects/generic/desk_phone/phone.ghb" },
	{ "misc_generic_fan_big", "ghoul/objects/generic/fan/fan.ghb" },
	{ "misc_generic_faucet", "ghoul/objects/generic/faucet/faucet.ghb" },
	{ "misc_generic_fire_extinguisher", "ghoul/objects/generic/fire_extinguisher/exting.ghb" },
	{ "misc_generic_fire_hydrant", "ghoul/objects/generic/fire_hydrant/hydrant.ghb" },
	{ "misc_generic_fish", "ghoul/objects/generic/fish/fish.ghb" },
	{ "misc_generic_fish_dead", "ghoul/objects/generic/fish/fish.ghb" },
	{ "misc_generic_flag_pole", "ghoul/objects/generic/flag_pole/flag_pole.ghb" },
	{ "misc_generic_forklift", "ghoul/objects/generic/forklift/forklift.ghb" },
	{ "misc_generic_garbage_bag", "ghoul/objects/generic/garbage_bag/bag.ghb" },
	{ "misc_generic_heap", "ghoul/objects/generic/heap_generic/heap.ghb" },
	{ "misc_generic_light_beam", "ghoul/objects/generic/beam/beam.ghb" },
	{ "misc_generic_light_flare", "ghoul/objects/light/flare/flare.ghb" },
	{ "misc_generic_orange_cone", "ghoul/objects/generic/orange_cone/orangecone.ghb" },
	{ "misc_generic_palette_jack", "ghoul/objects/generic/palette_jack/pallette_jack.ghb" },
	{ "misc_generic_paper_blowing", "ghoul/objects/generic/paper_blowing/paper.ghb" },
	{ "misc_generic_phone_booth", "ghoul/objects/generic/phone_booth/phone_booth.ghb" },
	{ "misc_generic_pillow", "ghoul/objects/generic/pillow/pillow.ghb" },
	{ "misc_generic_plant_potted", "ghoul/objects/generic/plant_potted/plant.ghb" },
	{ "misc_generic_plant_tall", "ghoul/objects/generic/plant_tall/plant.ghb" },
	{ "misc_generic_radar_dish", "ghoul/:radar_dish" },
	{ "misc_generic_radio", "ghoul/objects/generic/radio/radio.ghb" },
	{ "misc_generic_security_camera", "ghoul/:security_camera", 2 },
	{ "misc_generic_shovel", "ghoul/objects/generic/shovel/shovel.ghb" },
	{ "misc_generic_shrub", "ghoul/objects/generic/shrub1/shrub.ghb" },
	{ "misc_generic_sink", "ghoul/objects/generic/sink/sink.ghb" },
	{ "misc_generic_sofa", "ghoul/objects/generic/sofa/sofa.ghb" },
	{ "misc_generic_sofa_chair", "ghoul/objects/generic/sofa_chair/chair.ghb" },
	{ "misc_generic_speaker", "ghoul/objects/generic/speaker/speaker.ghb" },
	{ "misc_generic_sword", "ghoul/objects/generic/sword/sword.ghb" },
	{ "misc_generic_sword_large", "ghoul/objects/generic/sword/sword.ghb", 1.3f },
	{ "misc_generic_wpn_c4", "ghoul/items/projectiles/c4.ghb" },
	{ "misc_tokyo_samurai_suit", "ghoul/objects/tokyo/samurai_suit_small/samurai_sm.ghb", 1.1f },
	{ "misc_tokyo_samurai_suit_small", "ghoul/objects/tokyo/samurai_suit_small/samurai_sm.ghb", 0.5f },
	{ "misc_generic_table1", "ghoul/:table1" },
	{ "misc_generic_table2", "ghoul/objects/generic/table2/top01.ghb" },
	{ "misc_generic_table_round", "ghoul/objects/generic/table_round/table.ghb" },
	{ "misc_generic_tank_gas", "ghoul/objects/generic/tank_gas/gas.ghb" },
	{ "misc_generic_tank_propane", "ghoul/objects/generic/tank_propane/propane.ghb" },
	{ "misc_generic_toilet", "ghoul/objects/generic/toilet/toilet.ghb" },
	{ "misc_generic_train", "ghoul/:train" },
	{ "misc_generic_trash_ashtray", "ghoul/objects/generic/trash_ashtray/ashtray.ghb" },
	{ "misc_generic_trashcan_barrel", "ghoul/objects/generic/trashcan_barrel/trashcan.ghb" },
	{ "misc_generic_truckcab", "ghoul/objects/generic/truckcab/truckcab.ghb" },
	{ "misc_generic_tv_ceiling", "ghoul/:tv_ceiling", 1.5f },
	{ "misc_generic_tv_wall", "ghoul/objects/generic/tv_wall/tv_wall.ghb", 1.5f },
	{ "misc_generic_urinal", "ghoul/objects/generic/urinal/urinal.ghb" },
	{ "misc_generic_urinal_cake", "ghoul/objects/generic/urinal_cake/urinal_cake.ghb" },
	{ "misc_generic_urn", "ghoul/objects/generic/urn/urn.ghb" },
	{ "misc_generic_waste_basket_wire", "ghoul/objects/generic/waste_basket/waste_basket.ghb" },
	{ "misc_generic_web_moss_animated", "ghoul/objects/generic/web_moss_animated/web_moss.ghb" },
	{ "misc_generic_wet_floor_sign", "ghoul/objects/generic/wet_floor_sign/sign.ghb" },
	{ "misc_iraq_basket", "ghoul/objects/iraq/basket/basket.ghb" },
	{ "misc_iraq_cart_camel", "ghoul/objects/iraq/cart_camel/cart.ghb" },
	{ "misc_iraq_flatbed", "ghoul/:flatbed" },
	{ "misc_iraq_fruit_melon", "ghoul/objects/iraq/fruit_melon/melon.ghb" },
	{ "misc_iraq_fruit_orange", "ghoul/objects/iraq/fruit_orange/orange.ghb" },
	{ "misc_iraq_fruit_stand", "ghoul/objects/iraq/fruit_stand/fruit_stand.ghb" },
	{ "misc_iraq_partition", "ghoul/objects/iraq/partition/partition.ghb" },
	{ "misc_iraq_pottery", "ghoul/objects/iraq/pottery/pottery.ghb" },
	{ "misc_iraq_stealth", "ghoul/objects/iraq/stealth/stealth.ghb" },
	{ "misc_iraq_tree_palm", "ghoul/objects/iraq/tree_palm/tree.ghb" },
	{ "misc_iraq_valve", "ghoul/objects/iraq/valve/valve.ghb" },
	{ "misc_newyork_burned_car", "ghoul/objects/newyork/burned_car/burned_car.ghb" },
	{ "misc_newyork_gumball", "ghoul/objects/newyork/gumball/gumball.ghb" },
	{ "misc_newyork_trashcan", "ghoul/objects/newyork/trashcan/trashcan.ghb" },
	{ "misc_siberia_carton3", "ghoul/objects/siberia/carton3/carton3.ghb" },
	{ "misc_siberia_flag", "ghoul/objects/siberia/flag/flag.ghb" },
	{ "misc_siberia_searchlight", "ghoul/:searchlight_siberia" },
	{ "misc_siberia_snowcat", "ghoul/objects/siberia/snowcat/snowcat.ghb" },
	{ "misc_tokyo_bowl", "ghoul/objects/tokyo/bowl/bowl.ghb" },
	{ "misc_tokyo_fan", "ghoul/objects/tokyo/fan/fan.ghb" },
	{ "misc_tokyo_gong", "ghoul/objects/tokyo/gong/gong.ghb" },
	{ "misc_tokyo_plant_bonsai", "ghoul/objects/tokyo/plant_bonsai/bonsai.ghb" },
	{ "misc_tokyo_samurai_suit_small", "ghoul/objects/tokyo/samurai_suit_small/samurai_sm.ghb" },
	{ "misc_tokyo_shoe", "ghoul/objects/tokyo/shoe/shoe.ghb" },
	{ "misc_tokyo_stone_light", "ghoul/objects/tokyo/stone_light/light.ghb" },
	{ "misc_uganda_chainsaw", "ghoul/objects/uganda/chainsaw/chainsaw.ghb" },
	{ "misc_uganda_cow_head", "ghoul/objects/uganda/cow_head/head.ghb" },
	{ "misc_uganda_gore_pile", "ghoul/objects/uganda/gore_pile/gore_pile.ghb" },
	{ "misc_uganda_gutted_cow", "ghoul/objects/uganda/gutted_cow/gutted_cow.ghb" },
	{ "misc_uganda_hook", "ghoul/objects/uganda/hook/hook.ghb" },
	{ "misc_uganda_nuke", "ghoul/objects/uganda/nuke/nuke.ghb" },
	{ "misc_uganda_rocket_core", "ghoul/objects/uganda/rocket_core/core.ghb" },
	{ "misc_uganda_rocket_engine", "ghoul/objects/uganda/rocket_engine/engine.ghb" },
	{ "misc_uganda_side_o_beef", "ghoul/objects/uganda/side_o_beef/beef.ghb" },
	{ "misc_uganda_train_bumper", "ghoul/objects/uganda/train_bumper/bumper.ghb" },
	{ "misc_uganda_train_coupling", "ghoul/objects/uganda/train_coupling/coupling.ghb" },
	{ NULL, NULL }
};

qboolean
SF_ModelSize(const char *name, float *mins, float *maxs, int *frames, float *ms)
{
	return GhoulKit_Size(name, mins, maxs, frames, ms);
}

void
SF_SetModel(edict_t *ent, const char *name)
{
	ent->s.renderfx &= ~SF_MODEL_MASK;
	ent->s.renderfx |= (unsigned)SV_GhoulIndex((char *)name) << SF_MODEL_SHIFT;
	ent->s.modelindex = SF_HASMODEL;
}

/* (count: the model's frames; speed: how many of them go by in a frame of
 * the game's; wait: the one it is in) */
void SF_ValveUse(edict_t *self, edict_t *other, edict_t *activator);

void
SF_PropThink(edict_t *self)
{
	if (!self)
	{
		return;
	}

	self->wait += self->speed;

	while (self->wait >= self->count)
	{
		self->wait -= self->count;

		if (self->use == SF_ValveUse)
		{
			self->wait = 0;
			self->s.frame = 0;
			self->nextthink = 0;
			return;
		}
	}

	self->s.frame = (int)self->wait;
	self->nextthink = level.time + FRAMETIME;
}

/* (enemy: the door or lift that turns it, one way as it goes up and the
 * other as it goes down) */
void
SF_ValveTurns(edict_t *self)
{
	int state = self->enemy->inuse ? self->enemy->moveinfo.state : 0;

	if ((state != 2) && (state != 3))
	{
		self->nextthink = 0;
		return;
	}

	self->s.angles[PITCH] = (float)fmod(self->s.angles[PITCH] + ((state == 2) ? 4 : -4), 360);
	self->nextthink = level.time + FRAMETIME;
}

/* a wheel: once round */
void
SF_ValveUse(edict_t *self, edict_t *other, edict_t *activator)
{
	if (self->spawnflags & 128)
	{
		if (other && (other->solid == SOLID_BSP))
		{
			self->enemy = other;
			self->think = SF_ValveTurns;
			self->nextthink = level.time + FRAMETIME;
		}

		return;
	}

	if (self->nextthink || (self->think != SF_PropThink))
	{
		return;
	}

	self->nextthink = level.time + FRAMETIME;
	gi.sound(self, CHAN_ITEM, gi.soundindex("ambient/models/valve/valveturn.wav"), 0.6f, ATTN_NORM, 0);
}

/* what is not there till then */
void
SF_ShowUse(edict_t *self, edict_t *other, edict_t *activator)
{
	self->svflags &= ~SVF_NOCLIENT;
	self->solid = SOLID_BBOX;
	gi.linkentity(self);
}

/* (a box is turned with what it is the box of, by right angles) */
void
SF_TurnBox(edict_t *ent)
{
	int turns = ((int)floor(ent->s.angles[YAW] / 90 + 0.5)) & 3;

	while (turns--)
	{
		float x0 = ent->mins[0], x1 = ent->maxs[0];

		ent->mins[0] = -ent->maxs[1];
		ent->maxs[0] = -ent->mins[1];
		ent->mins[1] = x0;
		ent->maxs[1] = x1;
	}
}

/* its model, so much larger than it is: the client has it in 32nds */
void
SF_Resize(edict_t *ent, float size)
{
	size = (size > 7.9f) ? 7.9f : (size < 0.05f) ? 0.05f : size;
	ent->s.modelindex2 = (int)(size * 32 + 0.5f);
}

/* what its pieces are of */
void
SF_MadeOf(const edict_t *ent, int *kind, int *surface)
{
	int i;

	*kind = 17;
	*surface = 14;

	for (i = 0; i < (int)(sizeof(sf_breaks) / sizeof(sf_breaks[0])); i++)
	{
		if (!strcmp(sf_breaks[i].classname, ent->classname))
		{
			*kind = sf_breaks[i].kind;
			*surface = sf_breaks[i].surface;
		}
	}
}

void
SF_PropDie(edict_t *self, edict_t *inflictor, edict_t *attacker, int damage, vec3_t point)
{
	const sf_break_t *b = NULL;
	vec3_t dir, up = { 0, 0, 1 };
	int i, blast = 0;
	float radius = 0;

	self->takedamage = DAMAGE_NO;

	for (i = 0; i < (int)(sizeof(sf_breaks) / sizeof(sf_breaks[0])); i++)
	{
		if (!strcmp(sf_breaks[i].classname, self->classname))
		{
			b = &sf_breaks[i];
		}
	}

	VectorSubtract(attacker->s.origin, self->s.origin, dir);
	VectorNormalize(dir);

	if (!b && !strncmp(self->classname, "light_", 6))
	{
		SF_ChunksOf(self, dir, 0, 1, 10, 28);
	}

	if (b)
	{
		SF_ChunksOf(self, dir, b->count, b->size, b->kind, b->surface);
	}

	/* (one that has gas in it, or worse) */
	if (!strcmp(self->classname, "misc_generic_barrel_chemical") && (self->spawnflags & 4))
	{
		blast = 350;
		radius = 128;
	}
	else if (!strncmp(self->classname, "misc_generic_tank_", 18))
	{
		blast = 100;
		radius = 100;
	}

	if (blast)
	{
		SF_Effect(SF_EffectIndex("weapons/world/airexplode"), self->s.origin, up, NULL);
		SF_Noise(self->s.origin);
		SF_Alarm(0.5f);
		SF_Blast(self, attacker, self, self->s.origin, (float)blast, 0, radius, MOD_BARREL);

		/* (gas burns) */
		if (strcmp(self->classname, "misc_generic_barrel_chemical"))
		{
			self->health = 100;
			SF_IgniteUse(self, self, self);
		}
	}

	G_UseTargets(self, attacker);

	if (self->inuse)
	{
		self->solid = SOLID_NOT;
		SF_ThingGone(self);
		G_FreeEdict(self);
	}
}

/* (1: it does not, but for a few that only then do) */
static void
SF_CanBreak(edict_t *ent)
{
	qboolean only = !strcmp(ent->classname, "misc_generic_barbwire_coil") || !strcmp(ent->classname, "misc_generic_barrel_burning");
	int i;

	for (i = 0; i < (int)(sizeof(sf_breaks) / sizeof(sf_breaks[0])); i++)
	{
		if (strcmp(sf_breaks[i].classname, ent->classname) || (((ent->spawnflags & 1) != 0) != only))
		{
			continue;
		}

		if (!ent->health)
		{
			ent->health = sf_breaks[i].health;

			if (!strcmp(ent->classname, "misc_generic_barrel_chemical") && (ent->spawnflags & 4))
			{
				ent->health = 1;
			}
		}

		ent->takedamage = DAMAGE_YES;
		ent->die = SF_PropDie;

		if (!strncmp(ent->classname, "misc_generic_tank_", 18) || !strcmp(ent->classname, "misc_generic_barrel_chemical"))
		{
			SF_EffectIndex("weapons/world/airexplode");
			SF_EffectIndex("environ/quickfireburst");
		}
	}
}

qboolean
SF_SpawnProp(edict_t *ent)
{
	const sf_prop_t *p;
	float ms, size, speed = ent->speed;
	int frames, i, count = ent->count;

	for (p = sf_props; p->classname && strcmp(p->classname, ent->classname); p++)
	{
	}

	if (!p->classname)
	{
		return false;
	}

	if (!SF_ModelSize(p->model, ent->mins, ent->maxs, &frames, &ms))
	{
		gi.dprintf("%s: no %s\n", ent->classname, p->model);
		G_FreeEdict(ent);
		return true;
	}

	/* (its level may have it drawn larger, which it is not) */
	size = (p->size > 0) ? p->size : 1;
	VectorScale(ent->mins, size, ent->mins);
	VectorScale(ent->maxs, size, ent->maxs);

	for (i = 0; i < (int)(sizeof(sf_rooms) / sizeof(sf_rooms[0])); i++)
	{
		if (!strcmp(sf_rooms[i].classname, ent->classname))
		{
			VectorCopy(sf_rooms[i].mins, ent->mins);
			VectorCopy(sf_rooms[i].maxs, ent->maxs);
		}
	}

	SF_TurnBox(ent);
	size *= (st.scale > 0) ? st.scale : 1;

	if (size != 1)
	{
		SF_Resize(ent, size);
	}

	/* (it is that picture of its list, but for a few) */
	ent->s.skinnum = st.skin;

	if (!strcmp(ent->classname, "misc_generic_barrel_chemical"))
	{
		ent->s.skinnum = (ent->spawnflags & 4) ? 1 : (st.skin == 1) ? 2 : 0;
	}
	else if (!strcmp(ent->classname, "misc_generic_sink"))
	{
		ent->s.skinnum = (st.skin == 2) ? 0 : 2;
	}

	SF_SetModel(ent, p->model);
	ent->movetype = MOVETYPE_NONE;
	ent->solid = SOLID_BBOX;
	ent->clipmask = MASK_SOLID;

	for (i = 0; i < (int)(sizeof(sf_airy) / sizeof(sf_airy[0])); i++)
	{
		if (!strcmp(sf_airy[i], ent->classname))
		{
			ent->solid = SOLID_NOT;
		}
	}

	if (frames > 1)
	{
		ent->count = frames;
		ent->speed = 100 / ms;
		ent->wait = 0;
		ent->think = SF_PropThink;
		ent->nextthink = level.time + FRAMETIME * (1 + (int)(random() * 10));
	}

	/* (one that is turned by somebody) */
	if (!strcmp(ent->classname, "misc_iraq_valve"))
	{
		ent->nextthink = 0;
		ent->use = SF_ValveUse;
		gi.soundindex("ambient/models/valve/valveturn.wav");
	}
	else if ((ent->spawnflags & 4) && (!strcmp(ent->classname, "misc_generic_wpn_c4") ||
		!strcmp(ent->classname, "misc_generic_forklift") || !strcmp(ent->classname, "misc_generic_car_european")))
	{
		ent->svflags |= SVF_NOCLIENT;
		ent->solid = SOLID_NOT;
		ent->use = SF_ShowUse;
	}

	SF_CanBreak(ent);
	SF_Thing(ent, speed, count);
	gi.linkentity(ent);
	return true;
}
