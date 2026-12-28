/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* What Soldier of Fortune's people wear. One model has everybody of a level
 * in it, with every kind of head, coat and boot: which of its parts somebody
 * has not is in a file of his name, and what he wears and holds is here. */

#include "qcommon.h"
#include "ghoulkit.h"

typedef struct
{
	const char	*name;
	const char	*looks;		/* material=picture; *x is b_x and a_x; -part, +part */
	const char	*heads;		/* the same, one of these: &x is h_x and f_x_n */
	const char	*wears;		/* model=picture@place>its own; ?: not all of them do */
} person_t;

static const person_t	people[] = {
	/* officers, workers, townsmen */
	{ "skinleader", "*nycskinhleader c_black", "&w_12_s|&w_1_s", "w_pistol1 ?acc_holster=acc_holster_blck ?acc_ecto_glasses=acc_glasses_sun ?acc_hat_baseball=acc_hat_baseball_grcamo>to_abolt_head_t_bkwd" },
	{ "stockbroke", "*nycmalestockbroker c_black", "&w_2_c|&w_2_c -_lhairbang -_rhairbang", "?w_briefcase=rubbish@wbolt_hand_l ?acc_ecto_glasses=acc_glasses_norm" },
	{ "stockbroke2", "b_nycmalestockbroker a_nycmalestockbrokerb c_black", "&b_1_s", "?w_briefcase=rubbish@wbolt_hand_l ?acc_ecto_glasses=acc_glasses_norm" },
	{ "tourist", "*dcmaletourist c_black", "&w_4_s", "?acc_ecto_glasses=acc_glasses_norm" },
	{ "bum", "*nycbum c_black", "hb_h_1_b f_hb_1_n", "acc_hat_flop=acc_hat_flop_brwn" },
	{ "irqcitizen", "*irqmalecitizen c_black -_headbeard", "&m_2_s", "?acc_ecto_glasses=acc_glasses_norm ?acc_hat_turbin=acc_hat_turbin_wht" },
	{ "commander", "*ugncommander c_black", "&b_2_s|&b_1_s", "w_pistol2 acc_hat_general=acc_hat_general_brwn ?acc_ecto_glasses=acc_glasses_sun ?acc_holster=acc_holster_brwn ?acc_pouch_thigh=acc_pouch_thigh_tan ?acc_box_hip_smll=acc_box_hip_smll_brwn" },
	{ "serbofficer", "*kosofficer c_black", "&h_6_s|&w_5_c|&w_2_c", "w_pistol2 acc_hat_general2=acc_hat_general2_grn ?acc_holster=acc_holster_brwn" },
	{ "kosrefugee", "*kosrefugee c_black -_headbeard", "&w_4_s", "w_pistol2 ?acc_hat_baseball=acc_hat_baseball_tan ?acc_holster=acc_holster_brwn" },
	{ "iraqofficer", "*irqofficer c_black", "&m_1_s", "w_pistol2 acc_hat_beret=acc_hat_beret_blck ?acc_ecto_glasses=acc_glasses_sun ?acc_holster=acc_holster_brwn ?acc_pouch_thigh=acc_pouch_thigh_blck ?acc_box_hip_smll=acc_box_hip_smll_brwn" },
	{ "factory", "*ugnfactoryworker c_black -_headcrew", "&b_3_s|&b_4_c", "w_pistol2 acc_hat_top=acc_hat_top_wht ?acc_box_hip_smll=acc_box_hip_smll_blck" },
	{ "sibsuit1", "*sibsuit c_black -_headcrew", "&w_5_c", "w_pistol1 acc_hat_tall=acc_hat_tall_gry ?acc_ecto_glasses=acc_glasses_norm ?w_briefcase=rubbish@wbolt_hand_l ?acc_box_hip_smll=acc_box_hip_smll_blck" },
	{ "sibsuit2", "*sibsuit c_black -_headcrew", "&w_3_s", "w_pistol1 acc_hat_tall=acc_hat_tall_gry ?acc_ecto_glasses=acc_glasses_norm ?w_briefcase=rubbish@wbolt_hand_l ?acc_box_hip_smll=acc_box_hip_smll_blck" },
	{ "sibscience1", "*sibscientist c_black", "&w_2_c", "?acc_ecto_glasses=acc_glasses_norm ?acc_box_hip_smll=acc_box_hip_smll_blck" },
	{ "sibscience2", "*sibscientist c_black", "&w_1_s", "?acc_ecto_glasses=acc_glasses_norm ?acc_box_hip_smll=acc_box_hip_smll_blck" },
	{ "zitpunk", "*nycpunk2 c_black", "&w_12_s", "w_pistol1 ?acc_ecto_glasses=acc_glasses_sun" },

	/* women */
	{ "skinchick", "*nycskinchick", "&w_15_c", "w_pistol1" },
	{ "nywoman", "", "*nycwomanw &w_18_m -_crewhair -_lear -_rear|*nycwomanb &b_8_c -_medmhairmhead", "" },
	{ "sibguard:f", "*sibguard2", "&w_17_c -_medmhairmhead|&w_18_m -_crewhair -_lear -_rear", "w_machinepistol ?acc_hat_baseball=acc_hat_baseball_sib" },
	{ "sibscience", "*sibscientist2", "&w_17_c -_medmhairmhead -_lbang -_rbang|&w_18_m -_crewhair -_lear -_rear", "" },
	{ "irqwoman1", "*irqwoman1 h_irqwoman1 f_irqwoman1", "", "" },
	{ "irqwoman2", "*irqwoman2 h_irqwoman2 f_irqwoman2", "", "" },
	{ "tokwoman1", "*tokwoman1", "&j_7_c -_medmhairmhead|&j_8_m -_crewhair -_lear -_rear", "?acc_glasses=acc_glasses_norm" },
	{ "tokwoman2", "*tokwoman2", "&j_7_c -_medmhairmhead|&j_8_m -_crewhair -_lear -_rear", "?acc_glasses=acc_glasses_norm" },
	{ "tokassassin", "*tokassassin", "&j_7_c -_medmhairmhead|&j_8_m -_crewhair -_lear -_rear", "w_pistol1" },
	{ "raider", "*dcfemale h_raider5 f_raider5", "", "w_flamethrower acc_tanks=acc_tanks_cas" },
	{ "taylor", "*xtaylor h_taylor f_taylor_n", "", "w_assault_rifle" },

	/* who goes along, and who is met */
	{ "john", "*xjohn h_john f_john_n c_black", "", "w_pistol1 acc_backpack_smll=acc_backpack_smll_dgrey acc_hat_flop3 acc_headset acc_box_hip=acc_box_hip_canteen1" },
	{ "johnsnow", "*xjohn_snow h_john f_john_n c_black", "", "w_pistol1 acc_backpack_lrg=acc_backpack_lrg_blk acc_hat_snow acc_headset" },
	{ "johndesert", "*xjohn_desert h_john f_john_n c_black", "", "w_pistol1 acc_backpack_smll acc_hat_flop3=acc_hat_flop3_desert acc_headset acc_box_hip=acc_box_hip_canteen1" },
	{ "hawk", "*mercdemo1 c_black", "&b_6_s", "w_machinepistol acc_backpack_lrg=acc_backpack_lrg_tan acc_glasses=acc_glasses_sun acc_headset" },
	{ "sam", "*xsam h_sam f_sam_n c_black", "", "acc_glasses=acc_glasses_norm" },
	{ "nyswatlead", "*nycswat c_black", "&b_4_c", "w_pistol1 acc_helmet2 acc_goggles acc_holster=acc_holster_blck acc_box_hip_smll=acc_box_hip_smll_blck" },
	{ "nyswatguy", "b_nycswat a_nycswat2 c_black", "&w_3_s", "w_pistol1 acc_helmet2 acc_goggles ?acc_holster=acc_holster_blck ?acc_box_hip_smll=acc_box_hip_smll_blck" },
	{ "kosrebel", "*kosrebel2 c_black", "&w_19_s -_helmethead -_helmetface -_crewhead", "w_assault_rifle ?acc_hat_baseball=acc_hat_baseball_grcamo ?acc_backpack_low=acc_backpack_low_dgrey ?acc_box_hip=acc_box_hip_canteen1" },
	{ "kosklaguy", "*kosrebel2 c_black", "&w_20_c -_helmethead -_helmetface -_crewhead", "w_assault_rifle acc_hat_baseball=acc_hat_baseball_grcamo acc_box_hip=acc_box_hip_canteen1" },
	{ "politician", "*dcmalepol c_black", "&b_2_s", "?w_briefcase=rubbish@wbolt_hand_l ?acc_glasses=acc_glasses_norm" },

	/* New York */
	{ "nypunk", "*nycpunk1 c_black", "&w_3_s", "w_shotgun ?acc_glasses=acc_glasses_sun acc_spikes_shlder@abolt_shoulder_r acc_spikes_shlder@abolt_shoulder_l" },
	{ "skinhead1", "c_black", "*nycskinhead1 &w_3_s|*nycskinhead1b &w_13_s|*nycskinhead1 &w_1_s", "w_shotgun ?acc_glasses=acc_glasses_sun ?acc_hat_baseball=acc_hat_baseball_dgrey>to_abolt_head_t_bkwd" },
	{ "skinhead2", "c_black", "*nycskinhead2 &w_11_c -_baldhead +_crewhead|*nycskinhead2b &w_6_s|*nycskinhead2 &w_9_s", "w_pistol1 ?acc_glasses=acc_glasses_sun" },
	{ "skinhead2b", "c_black", "*nycskinhead2b &w_11_c -_baldhead +_crewhead|*nycskinhead2 &w_6_s|*nycskinhead2b &w_9_s", "w_assault_rifle ?acc_glasses=acc_glasses_sun" },
	{ "skinboss", "*nycskinboss c_black", "&w_8_s", "w_pistol2 acc_holster=acc_holster_blck" },

	/* Iraq */
	{ "irqsoldier1", "*irqsoldier1 c_black", "&m_1_s|&m_3_s", "w_sniperrifle acc_hat_beret=acc_hat_beret_red ?acc_glasses=acc_glasses_sun ?acc_pouch_thigh=acc_pouch_thigh_green" },
	{ "irqsoldier2", "*irqsoldier2 c_black", "&m_3_s|&m_4_c", "w_assault_rifle acc_helmet=acc_helmet_tan1 acc_backpack_low=acc_backpack_low_tan@abolt_hip_r ?acc_pouch_thigh=acc_pouch_thigh_tan ?acc_box_hip_smll=acc_box_hip_smll_brwn" },
	{ "irqsoldier2b", "*irqsoldier2 c_black", "&m_3_s|&m_4_c", "w_machinegun acc_helmet=acc_helmet_tan1 acc_backpack_low=acc_backpack_low_tan@abolt_hip_r ?acc_pouch_thigh=acc_pouch_thigh_tan ?acc_box_hip_smll=acc_box_hip_smll_brwn" },
	{ "irqrepgd", "*irqrepguard c_black", "&m_1_s|&m_5_s", "w_assault_rifle acc_helmet=acc_helmet_green1 acc_backpack_smll=acc_backpack_smll_green ?acc_pouch_thigh=acc_pouch_thigh_dark1 ?acc_box_hip_lrg=acc_box_hip_lrg_green" },
	{ "irqrepgdb", "*irqrepguard c_black", "&m_1_s|&m_5_s", "w_machinegun acc_helmet=acc_helmet_green1 acc_backpack_smll=acc_backpack_smll_green ?acc_pouch_thigh=acc_pouch_thigh_dark1 ?acc_box_hip_lrg=acc_box_hip_lrg_green" },
	{ "irqpolice", "*irqpolice", "&m_5_s|&m_4_c", "w_pistol2 acc_helmet=acc_helmet_wht1 ?acc_glasses=acc_glasses_sun ?acc_pouch_thigh=acc_pouch_thigh_tan ?acc_box_hip_smll=acc_box_hip_smll_blck" },
	{ "irqcommand", "*irqcommander c_black", "&m_5_s -_beardhead -_beardface|h=hb_h_2_b f_hb_1_n -_baldhead -_comface", "w_pistol2 acc_hat_beret=acc_hat_beret_grn ?acc_holster=acc_holster_blck" },
	{ "irqbrute", "*irqbrute c_black", "&m_3_s|&m_5_s", "w_assault_rifle acc_backpack_lrg=acc_backpack_lrg_tan ?acc_holster=acc_holster_brwn ?acc_box_hip=acc_box_hip_blk" },
	{ "irqbruteb", "*irqbrute c_black", "&m_3_s|&m_5_s", "w_flamethrower acc_tanks=acc_tanks_irq ?acc_glasses=acc_glasses_sun ?acc_holster=acc_holster_brwn ?acc_box_hip=acc_box_hip_blk" },
	{ "irqbguard", "*irqbodyguard c_black", "&m_1_s|&m_4_c", "w_sniperrifle acc_hat_beret=acc_hat_beret_blck ?acc_holster=acc_holster_blck ?acc_box_hip=acc_box_hip_blk" },
	{ "irqrocket", "*irqrocket h_irqrocket f_irqrocket c_black", "", "w_rocket acc_faceplate=acc_faceplate_irq ?acc_backpack_smll=acc_backpack_smll_tan" },
	{ "saddam", "*irqsaddam h_saddam f_saddam_n c_black", "", "acc_hat_beret=acc_hat_beret_blck" },
	{ "irqman2", "c_black -_beardhead -_beardface", "*irqman2b &m_1_s|*irqman2a &m_2_s", "?acc_hat_turbin=acc_hat_turbin_wht ?acc_machette@abolt_thigh_r" },
	{ "irqworker", "*irqworker c_black", "&m_1_s|&m_2_s", "acc_hat_hard=acc_hat_hard_wht ?acc_glasses=acc_glasses_norm" },
	{ "amu", "*xamu h_amu f_amu_n c_black", "", "" },

	/* Sudan, Uganda */
	{ "ugsoldier1", "*ugnsoldier1 c_black -_crewhead", "&b_5_s|&b_4_c", "w_pistol1 ?acc_hat_flop2=acc_hat_flop2_tan ?acc_box_hip_smll=acc_box_hip_smll_brwn ?acc_holster=acc_holster_brwn" },
	{ "ugsoldier1b", "*ugnsoldier1 c_black -_crewhead", "&b_5_s|&b_4_c", "w_shotgun ?acc_hat_flop2=acc_hat_flop2_tan ?acc_box_hip_smll=acc_box_hip_smll_brwn ?acc_holster=acc_holster_brwn" },
	{ "ugsoldier2", "*ugnsoldier2 c_black", "&b_3_s|&b_2_s", "w_shotgun acc_hat_flop2=acc_hat_flop2_tan ?acc_box_hip=acc_box_hip_canteen1" },
	{ "ugsoldier3", "*ugnsoldier3 c_black -_helmethead -_helmetface", "&b_3_s", "w_flamethrower acc_tanks=acc_tanks_afr ?acc_glasses=acc_glasses_sun" },
	{ "ugsniper", "*ugnsniper c_black", "&b_5_s|&b_2_s", "w_sniperrifle acc_hat_baseball=acc_hat_baseball_tan>to_abolt_head_t_bkwd ?acc_glasses=acc_glasses_sun ?acc_box_hip_smll=acc_box_hip_smll_brwn" },
	{ "butch", "*ugbutcher c_black", "&b_2_s|&b_7_s", "w_pistol2 w_machete@wbolt_hand_l ?acc_hat_top=acc_hat_top_wht" },
	{ "ugrocket", "*ugnrocket h_afrrocket f_afrrocket c_black", "", "w_rocket acc_faceplate=acc_faceplate_afr ?acc_backpack_smll=acc_backpack_smll_tan" },

	/* Kosovo */
	{ "serbgrunt", "*kosgrunt1 md_serbgrunt1 c_black", "", "w_shotgun acc_tanks=acc_tanks_kos ?acc_box_hip=acc_box_hip_canteen1" },
	{ "serbgrunt2", "*kosgrunt2 md_serbgrunt2 c_black", "", "w_assault_rifle acc_tanks=acc_tanks_kos ?acc_box_hip=acc_box_hip_canteen1" },
	{ "serbgrunt3", "*kosgrunt3 c_black", "&h_6_s|&w_5_c", "w_assault_rifle acc_helmet=acc_helmet_green1 acc_gas_mask2=acc_gas_mask2a ?acc_backpack_low=acc_backpack_low_tan ?acc_box_hip=acc_box_hip_canteen1" },
	{ "serbsniper", "*kossnipe c_black", "&h_6_s|&w_10_s|&w_2_c", "w_sniperrifle acc_helmet2=acc_helmet2_green ?acc_gas_mask2=acc_gas_mask2a" },
	{ "serbcomtroop", "*koscomtroop c_black", "&w_4_s|&w_19_s", "w_pistol2 acc_helmet=acc_helmet_green1 acc_gas_mask2=acc_gas_mask2a acc_backpack_lrg=acc_backpack_lrg_grn acc_antenna" },
	{ "serbbrute", "*kosbrute c_black", "&h_6_s|&w_3_s|&w_5_c", "w_assault_rifle ?acc_hat_beret=acc_hat_beret_red ?acc_holster=acc_holster_brwn" },
	{ "serbmechanic", "*kosmechanic c_black", "&w_4_s -_beardhead -_beardface|h=hb_h_2_b f_hb_1_n -_baldhead -_comface", "acc_hat_hard=acc_hat_hard_kos" },

	/* Siberia */
	{ "sibtroop1a", "*sibtrooper2 hd_sibtroop f_sibtroop c_black", "", "w_assault_rifle acc_gas_mask acc_backpack_lrg=acc_backpack_lrg_wht acc_antenna" },
	{ "sibtroop1b", "*sibtrooper2 hd_sibtroop f_sibtroop c_black", "", "w_sniperrifle acc_gas_mask acc_backpack_smll=acc_backpack_smll_wht acc_box_hip_smll=acc_box_hip_smll_blck" },
	{ "sibtroop2", "*sibtrooper2 hd_sibtroop f_sibtroop2 c_black", "", "w_machinepistol acc_backpack_low=acc_backpack_low_dgrey@abolt_hip_r acc_box_hip_smll=acc_box_hip_smll_blck" },
	{ "sibguard", "*sibguard1 c_black", "&w_16_s|&w_10_s", "w_assault_rifle ?acc_hat_baseball=acc_hat_baseball_sib ?acc_box_hip=acc_box_hip_blk" },
	{ "sibguard3", "*sibguard1 c_black", "&w_16_s", "w_machinepistol acc_hat_tall=acc_hat_tall_gry ?acc_box_hip=acc_box_hip_blk" },
	{ "sibguard4", "*sibguard4 c_black", "&w_21_s", "w_assault_rifle" },
	{ "sibclean", "*sibclean md_clean c_black", "", "w_pistol1 ?acc_box_hip_smll=acc_box_hip_smll_blck@abolt_hip_r" },
	{ "sibmech", "*sibmechanic c_black", "h=hb_h_2_b f_hb_1_n -_baldhead -_comface|&w_19_s -_beardhead -_beardface", "acc_hat_hard=acc_hat_hard_sib" },

	/* Tokyo */
	{ "tokhench1", "*tokhench1 c_black", "&j_5_c -_baldhead|&j_6_s -_crewhead|&j_2_s -_crewhead -_ponytail", "w_pistol1 ?acc_glasses=acc_glasses_sun" },
	{ "tokhench2", "*tokhench2 c_black", "&j_4_s -_crewhead -_ponytail|&j_6_s -_crewhead|&j_3_s -_crewhead -_ponytail", "w_assault_rifle ?acc_glasses=acc_glasses_sun" },
	{ "tokkiller", "*tokkiller c_black", "&j_5_c -_baldhead|&j_2_s -_crewhead", "w_mpg" },
	{ "tokninja", "*tokninja h_ninja f_ninja c_black", "", "w_machinepistol acc_sword" },
	{ "tokbrute", "*tokbrute c_black", "&j_4_s|&j_3_s", "w_assault_rifle" },
	{ "japansuit", "*tokmhostage c_black", "&j_5_c -_baldhead|&j_6_s -_crewhead -_lbang", "?acc_glasses=acc_glasses_norm" },
	{ "tokhostage", "*tokman1 c_black", "&j_1_c -_baldhead|&j_2_s -_crewhead -_lbang -_rbang", "?acc_glasses=acc_glasses_norm" },

	/* the castle */
	{ "dcraider1", "*dcraider1 h_raider1 f_raider2 c_black", "", "w_machinegun acc_goggles ?acc_backpack_smll=acc_backpack_smll_dgrey ?acc_box_hip=acc_box_hip_blk ?acc_pouch_thigh=acc_pouch_thigh_blck" },
	{ "dcraider2", "*dcraider2 h_raider2 f_raider2 c_black", "", "w_machinepistol acc_nightvision2=acc_nightvision ?acc_backpack_smll=acc_backpack_smll_dgrey ?acc_box_hip=acc_box_hip_blk" },
	{ "dcraider2b", "*dcraider2 h_raider2 f_raider2 c_black", "", "w_autoshotgun ?acc_nightvision2=acc_nightvision ?acc_backpack_lrg=acc_backpack_lrg_blk ?acc_box_hip=acc_box_hip_blk" },
	{ "dcraiderbrute", "*dcbrute h_raider4 f_raider4 c_black", "", "w_mpg" },
	{ "dcraiderrocket", "*casrocket h_raider3 f_raider3 c_black", "", "w_rocket acc_faceplate2" },
	{ "dekker1", "*xdekker h_dekker f_dekker c_black", "", "w_pistol2" },
	{ "dekker2", "*xdekker h_dekker f_dekker c_black", "", "w_mpg" }
};

/* (which parts were not there, kept: who is shot at is not read of again) */
#define KEPT_PEOPLE	96

static struct
{
	char	name[MAX_QPATH];
	byte	off[sizeof(((ghoulkit_t *)0)->off)];
	unsigned	can;
	short	stump[LIMBS + 1], end[LIMBS + 1];
} kept[KEPT_PEOPLE];
static int	next_kept;

const byte *GhoulKit_PersonOff (const char *name)
{
	int		i;

	for (i=0 ; i<KEPT_PEOPLE ; i++)
		if (!strcmp (kept[i].name, name))
			return kept[i].off;
	return NULL;
}

/* Where somebody's limb is cut - a node of his model, of his or of its own -
 * or -1, he cannot lose it. */
int GhoulKit_PersonCut (const char *name, int limb, qboolean own)
{
	int		i;

	for (i=0 ; i<KEPT_PEOPLE ; i++)
		if (!strcmp (kept[i].name, name))
			return (kept[i].can & (1u << limb)) ? (own ? kept[i].end[limb] : kept[i].stump[limb]) : -1;
	return -1;
}

/* where a thing is worn that is not told of */
static const char	*places[][2] = {
	{ "w_", "WBOLT_HAND_R" },
	{ "acc_backpack", "ABOLT_BACK" },
	{ "acc_tanks", "ABOLT_BACK" },
	{ "acc_antenna", "ABOLT_BACK" },
	{ "acc_sword", "ABOLT_BACK" },
	{ "acc_holster", "ABOLT_HIP_R" },
	{ "acc_box_hip", "ABOLT_HIP_L" },
	{ "acc_pouch", "ABOLT_THIGH_L" },
	{ "acc_", "ABOLT_HEAD_T" }
};

/* the next word, and where after it */
static const char *next_word (const char *text, char *word, int size)
{
	int		n = 0;

	while (*text && *text <= ' ')
		text++;
	for ( ; *text > ' ' && *text != '|' ; text++)
		if (n < size - 1)
			word[n++] = *text;
	word[n] = 0;
	return text;
}

static void set_part (ghoulkit_t *k, const char *name, qboolean there)
{
	int		i = Ghoul_FindMesh (k->pieces[0].g, name);

	if (i < 0 || i >= (int)sizeof(k->off)*8)
		return;
	if (there)
		k->off[i >> 3] &= ~(1 << (i & 7));
	else
		k->off[i >> 3] |= 1 << (i & 7);
}

/* a list of parts that are not there; a line with # is another list */
static void read_parts (ghoulkit_t *k, const char *dir, const char *list, int depth)
{
	char	path[MAX_QPATH], word[GHOUL_NAME + 1], *text;
	int		len, i, n = 0;

	Com_sprintf (path, sizeof(path), "%s%s.gsq", dir, list);
	len = FS_LoadFile (path, (void **)&text);
	if (!text)
		return;
	for (i=0 ; i<=len ; i++)
	{
		if (i < len && text[i] > ' ')
		{
			if (n < GHOUL_NAME)
				word[n++] = text[i];
			continue;
		}
		word[n] = 0;
		if (word[0] == '#' && depth < 4)
			read_parts (k, dir, word + 1, depth + 1);
		else if (n)
			set_part (k, word, false);
		n = 0;
	}
	FS_FreeFile (text);
}

static void add_skin (ghoulkit_t *k, const char *material, const char *picture)
{
	int		i;

	for (i=0 ; i<k->numskins ; i++)
		if (!Q_stricmp (k->skins[i][0], (char *)material))
			break;
	if (i == GHOUL_SKINS)
		return;
	if (i == k->numskins)
		k->numskins++;
	Com_sprintf (k->skins[i][0], GHOUL_NAME, "%s", material);
	Com_sprintf (k->skins[i][1], GHOUL_NAME, "%s", picture);
}

static void read_looks (ghoulkit_t *k, const char *text)
{
	char	word[GHOUL_NAME*2], name[GHOUL_NAME*2 + 8], *is;

	while (1)
	{
		text = next_word (text, word, sizeof(word));
		if (!word[0])
			return;
		is = strchr (word, '=');
		if (word[0] == '-' || word[0] == '+')
			set_part (k, word + 1, word[0] == '+');
		else if (word[0] == '*' || word[0] == '&')
		{
			Com_sprintf (name, sizeof(name), "%c_%s", word[0] == '*' ? 'b' : 'h', word + 1);
			add_skin (k, word[0] == '*' ? "B" : "H", name);
			if (word[0] == '&')
			{
				/* (a head's last letter is of its hair) */
				is = strrchr (word, '_');
				if (is)
					*is = 0;
				Com_sprintf (name, sizeof(name), "f_%s_n", word + 1);
			}
			else
				Com_sprintf (name, sizeof(name), "a_%s", word + 1);
			add_skin (k, word[0] == '*' ? "A" : "F", name);
		}
		else if (is)
		{
			*is = 0;
			add_skin (k, word, is + 1);
		}
		else if ((is = strchr (word, '_')) != NULL)
		{
			strcpy (name, word);
			*is = 0;
			add_skin (k, word, name);
		}
	}
}

static void add_piece (ghoulkit_t *k, char *word, float scale)
{
	ghoulpiece_t	*p = &k->pieces[k->numpieces];
	char			path[MAX_QPATH*2], own[GHOUL_NAME*2];
	char			*to = strchr (word, '>'), *at, *skin;
	int				i;

	if (k->numpieces == GHOUL_PIECES)
		return;
	if (to)
		*to++ = 0;
	at = strchr (word, '@');
	if (at)
		*at++ = 0;
	skin = strchr (word, '=');
	if (skin)
		*skin++ = 0;
	for (i=0 ; !at && i<(int)(sizeof(places)/sizeof(places[0])) ; i++)
		if (!Q_strncasecmp (word, (char *)places[i][0], (int)strlen (places[i][0])))
			at = (char *)places[i][1];
	if (!at)
		return;
	Com_sprintf (path, sizeof(path), "ghoul/enemy/bolt/%s.ghb", word);
	p->host = Ghoul_FindNode (k->pieces[0].g, at);
	p->g = p->host < 0 ? NULL : Ghoul_Load (path);
	if (!p->g)
		return;
	Com_sprintf (own, sizeof(own), "_TO_%s", at);
	p->own = Ghoul_FindNode (p->g, to ? to : own + 1);
	if (p->own < 0)
		p->own = Ghoul_FindNode (p->g, own);
	for (i=0 ; p->own < 0 && i<p->g->numnodes ; i++)
		if (!Q_strncasecmp (p->g->nodes[i].name, "TO_", 3))
			p->own = i;
	if (p->own < 0)
		return;
	p->scale = word[0] == 'w' ? 1 : scale;
	Com_sprintf (p->skin, sizeof(p->skin), "%s", skin ? skin : "");
	k->numpieces++;
}

/* the limb a thing is on, by the place it has there */
static int piece_limb (const char *place)
{
	int		right = place[0] ? place[strlen (place) - 1] == 'R' : 0;

	return strstr (place, "HEAD") || strstr (place, "MOUTH") ? LIMB_HEAD : strstr (place, "HAND") ? LIMB_FOREARM_L + right :
		strstr (place, "THIGH") ? LIMB_LEG_L + right : strstr (place, "CALF") ? LIMB_CALF_L + right : 0;
}

/* bone, and what hangs about it */
static void add_torn (ghoulkit_t *k, int limb, qboolean own_end)
{
	ghoulpiece_t	*p = &k->pieces[k->numpieces];
	const char		*file = !limb ? "g_guts_lrg" : limb == LIMB_HEAD ? "g_neck_torn_anim2" : limb <= LIMB_ARM_R ? "g_arm_torn_anim1" : "g_bone_anim1";
	const char		*own = !limb ? "TO_GBOLT_CAP_CHEST_HIPS" : limb == LIMB_HEAD ? "TO_GBOLT_CAP_CHEST_HEAD" : limb == LIMB_ARM_L ? "TO_GBOLT_CAP_CHEST_LBICEP" :
		limb == LIMB_ARM_R ? "TO_GBOLT_CAP_CHEST_RBICEP" : "TO_GBOLT";

	if (k->numpieces == GHOUL_PIECES)
		return;
	memset (p, 0, sizeof(*p));
	p->host = own_end ? k->end[limb] : k->stump[limb];
	p->g = Ghoul_Load (va ("ghoul/enemy/bolt/%s.ghb", file));
	p->own = p->g ? Ghoul_FindNode (p->g, own) : -1;
	if (p->own < 0)
		return;
	p->scale = 1;
	p->limb = limb;
	p->torn = true;
	k->numpieces++;
}

/*
=================
GhoulKit_OpenPerson

"<the level's model>:<who>.<which of them>", the first piece being the body.
The number has the head in its lower half, and in the upper which of the
things not everyone has he does.
=================
*/
qboolean GhoulKit_OpenPerson (ghoulkit_t *k, const char *name)
{
	const char		*who = strchr (name, ':') + 1, *text;
	char			path[MAX_QPATH*2], word[GHOUL_NAME*3];
	const char		*dot = strrchr (who, '.');
	const person_t	*p = NULL;
	int				len = dot ? (int)(dot - who) : (int)strlen (who);
	int				which = dot ? atoi (dot + 1) : 0, i, heads, head;
	qboolean		woman = !Q_strncasecmp ((char *)name, "ghoul/enemy/female/", 19);

	k->pieces[0].g = GhoulKit_PersonBody (name);
	if (!k->pieces[0].g)
		return false;
	k->person = true;
	k->ground = Ghoul_FindNode (k->pieces[0].g, "QUAKE_GROUND");

	for (i=0 ; !p && i<(int)(sizeof(people)/sizeof(people[0])) ; i++)
	{
		const char	*is = people[i].name;

		/* (a name both a man and a woman have) */
		if (!Q_strncasecmp ((char *)is, (char *)who, len) && (!is[len] || is[len] == ':')
			&& (is[len] == ':') == (woman && len == 8 && !Q_strncasecmp ((char *)who, "sibguard", 8)))
			p = &people[i];
	}
	Com_sprintf (path, sizeof(path), "%s", name);
	strrchr (path, '/')[1] = 0;
	if (len >= GHOUL_NAME)
		return true;
	memcpy (word, who, len);
	strcpy (word + len, "_poff");
	read_parts (k, path, word, 0);
	if (!p)
		return true;

	read_looks (k, p->looks);
	for (heads=1, text=p->heads ; *text ; text++)
		heads += *text == '|';
	for (head = (which & 15) % heads, text=p->heads ; head ; text++)
		head -= *text == '|';
	read_looks (k, text);

	add_skin (k, "C", "c_blood");
	GhoulKit_Gore (k, woman);

	if (!GhoulKit_PersonOff (name) && strlen (name) < MAX_QPATH)
	{
		kept[next_kept].can = k->can;
		memcpy (kept[next_kept].stump, k->stump, sizeof(k->stump));
		memcpy (kept[next_kept].end, k->end, sizeof(k->end));
		strcpy (kept[next_kept].name, name);
		memcpy (kept[next_kept].off, k->off, sizeof(k->off));
		next_kept = (next_kept + 1) % KEPT_PEOPLE;
	}

	for (i=4, text=p->wears ; ; )
	{
		text = next_word (text, word, sizeof(word));
		if (!word[0])
			break;
		if (word[0] != '?')
			add_piece (k, word, woman || strstr (path, "/ecto/") ? 1.125f : 1.14286f);
		else if (which & (1 << i++))
			add_piece (k, word + 1, woman || strstr (path, "/ecto/") ? 1.125f : 1.14286f);
	}
	for (i=1 ; i<k->numpieces ; i++)
	{
		const char	*place = k->pieces[0].g->nodes[k->pieces[i].host].name;

		k->pieces[i].limb = piece_limb (place);
		k->pieces[i].low = strstr (place, "HIP") != NULL;
	}
	for (i=1 ; i<=LIMBS ; i++)
		if (k->can & (1u << i))
			add_torn (k, i, false);
	/* (what is seen of him at the waist is as well on the one half as the
	 * other) */
	if (k->can & 1)
		add_torn (k, 0, true);
	return true;
}

/* (who has the body's movements needs no more of him) */
ghoul_t *GhoulKit_PersonBody (const char *name)
{
	const char	*colon = strchr (name, ':');
	char		path[MAX_QPATH];
	int			len = (int)(colon - name);

	if (len + 5 > (int)sizeof(path))
		return NULL;
	memcpy (path, name, len);
	strcpy (path + len, ".ghb");
	return Ghoul_Load (path);
}
