/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune's panels: what is used next (left), how the player is
 * (middle), his weapon (right). The outer two have a tray that comes up with
 * the name of what was just chosen; through a scope there is that instead of
 * them. The status bar has them drawn ("sofhud"); places are in pixels of the game's own pictures. */

#include "client.h"

#define HUD_GREEN	0xff00dc00u		/* (alpha, blue, green, red) */
#define HUD_RED		0xff0000ffu
#define HUD_WHITE	0xffffffffu
#define HUD_CLOSED	0xafffffffu
#define HUD_WIDE	440				/* what the three of them need */

#define TRAY_SPEED	(3*0.001f)		/* it goes a quarter of a circle at that */
#define TRAY_STAYS	2500

enum
{
	HUD_FONT, HUD_HEALTH_FRAME, HUD_HEALTH, HUD_ARMOR, HUD_STEALTH, HUD_BOTTOM, HUD_LIP, HUD_TOP, HUD_TOP2,
	HUD_ITEMS, HUD_DIGITS = HUD_ITEMS + 6, HUD_RETICLE = HUD_DIGITS + 10, HUD_VIGNETTE, HUD_ROUND,
	HUD_POINTER, HUD_GAUGE, HUD_MARKS, HUD_PICS = HUD_MARKS + 4
};

static const char *hud_names[HUD_PICS] = {
	"menus/fonts/font1", "interface2/frame_health", "interface2/health", "interface2/armor",
	"interface2/frame_stealth", "interface2/frame_bottom", "interface2/frame_lip", "interface2/frame_top",
	"interface2/frame_top2",
	/* (as SF_EquipStats numbers them) */
	"interface2/item_flash", "interface2/item_c4", "interface2/item_nightvision", "interface2/item_claymore",
	"interface2/item_medkit", "interface2/item_h_grenade",
	"interface2/no_0", "interface2/no_1", "interface2/no_2", "interface2/no_3", "interface2/no_4",
	"interface2/no_5", "interface2/no_6", "interface2/no_7", "interface2/no_8", "interface2/no_9",
	"scope/reticle", "scope/vinette", "scope/bullet", "scope/big_arrow", "scope/gauge",
	"scope/arrows128_1", "scope/arrows128_2", "scope/arrows128_3", "scope/arrows128_4"
};

/* what each is called: a line of strip/items.sp, and of strip/weapons.sp */
static const int	hud_lines[2][13] = {
	{ 5, 1, 0, 3, 4, 53, 54, -1, -1, -1, -1, -1, -1 }, { 12, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }
};

typedef struct { float part[4]; int width, height, baseline; } hudglyph_t;

static struct
{
	struct image_s	*image;
	int				width, height;
} hud_pics[HUD_PICS];
static hudglyph_t	hud_glyphs[96];
static char			hud_labels[2][13][16];

static scenequad_t	hud_quads[96];
static int			hud_numquads;
static float		hud_x, hud_y, hud_scale;

/* ------------------------------------------------------------- with a level */

static void SofHud_LoadPic (int i)
{
	char	path[MAX_QPATH];
	byte	*data = NULL;
	int		length, at = 4 + 128*4;

	hud_pics[i].image = NULL;
	Com_sprintf (path, sizeof(path), "+pics/%s.m32", hud_names[i]);
	length = FS_LoadFile (path + 1, (void **)&data);
	if (!data)
		return;
	if (length > at + 16*3*4)
	{
		memcpy (&hud_pics[i].width, data + at, 4);
		memcpy (&hud_pics[i].height, data + at + 16*4, 4);
		hud_pics[i].width = LittleLong (hud_pics[i].width);
		hud_pics[i].height = LittleLong (hud_pics[i].height);
		if (hud_pics[i].width > 0 && hud_pics[i].height > 0)
			hud_pics[i].image = re.RegisterSkin (path);
	}
	FS_FreeFile (data);
}

static void SofHud_LoadLabels (int side, const char *path)
{
	byte	*data = NULL;
	int		length = FS_LoadFile ((char *)path, (void **)&data), i, j, line;
	char	*text, *at;

	memset (hud_labels[side], 0, sizeof(hud_labels[side]));
	if (!data)
		return;
	if (length > 0)
	{
		text = (char *)data;
		text[length - 1] = 0;	/* (a file ends with a line's end) */
		for (at=strstr (text, "INDEX") ; at ; at=strstr (at, "INDEX"))
		{
			char	*end;

			at += 5;
			line = atoi (at);
			end = strstr (at, "INDEX");
			for (i=0 ; i<13 && hud_lines[side][i] != line ; i++)
				;
			at = strstr (at, "TEXT_ENGLISH");
			if (!at)
				break;
			if (i == 13 || (end && at > end))
				continue;
			at = strchr (at, '"');
			for (j=0 ; at && j<(int)sizeof(hud_labels[0][0]) - 1 && at[1 + j] && at[1 + j] != '"' && at[1 + j] != '\n' ; j++)
				hud_labels[side][i][j] = at[1 + j];
			if (!at)
				break;
		}
	}
	FS_FreeFile (data);
}

void SofHud_Load (void)
{
	byte	*data = NULL;
	int		i, k, length;

	for (i=0 ; i<HUD_PICS ; i++)
		SofHud_LoadPic (i);
	SofHud_LoadLabels (0, "strip/items.sp");
	SofHud_LoadLabels (1, "strip/weapons.sp");

	memset (hud_glyphs, 0, sizeof(hud_glyphs));
	length = FS_LoadFile ("pics/menus/fonts/font1.fnt", (void **)&data);
	for (i=0 ; data && i<96 && (i + 1)*(int)sizeof(hudglyph_t)<=length ; i++)
	{
		hudglyph_t	*g = &hud_glyphs[i];

		memcpy (g, data + i*sizeof(hudglyph_t), sizeof(hudglyph_t));
		g->width = LittleLong (g->width);
		g->height = LittleLong (g->height);
		g->baseline = LittleLong (g->baseline);
		for (k=0 ; k<4 ; k++)
		{
			g->part[k] = LittleFloat (g->part[k]);
			/* (a letter that is not in the picture is none) */
			if (!(g->part[k] >= 0 && g->part[k] <= 1))
				g->width = 0;
		}
		if (g->width < 0 || g->width > 256 || g->height < 0 || g->height > 256 || abs (g->baseline) > 256)
			g->width = 0;
	}
	if (data)
		FS_FreeFile (data);
}

/* ------------------------------------------------------------ in its frames */

static void SofHud_Quad (int pic, float x, float y, float w, float h, float s0, float t0, float s1, float t1, unsigned color)
{
	scenequad_t	*q = &hud_quads[hud_numquads];
	int			i;

	if (!hud_pics[pic].image || w <= 0 || hud_numquads == (int)(sizeof(hud_quads)/sizeof(hud_quads[0])))
		return;
	hud_numquads++;
	q->image = hud_pics[pic].image;
	q->flags = QUAD_NODEPTH | QUAD_PART;
	for (i=0 ; i<4 ; i++)
	{
		q->rgba[i] = (byte)(color >> (i*8));
		/* (whole pixels, or parts of it would be apart) */
		q->xyz[i][0] = (float)(int)(hud_x + (i < 2 ? x : x + w)*hud_scale + 0.5f);
		q->xyz[i][1] = (float)(int)(hud_y + (i == 0 || i == 3 ? y : y + h)*hud_scale + 0.5f);
		q->xyz[i][2] = 0;
	}
	q->part[0] = s0;
	q->part[1] = t0;
	q->part[2] = s1;
	q->part[3] = t1;
}

/* a part of a picture, from sx to ex: the other way round, if that is less */
static void SofHud_Part (int pic, float x, float y, int sx, int sy, int ex, int ey, unsigned color)
{
	float	w = (float)hud_pics[pic].width, h = (float)hud_pics[pic].height;

	SofHud_Quad (pic, x, y, (float)abs (ex - sx), (float)(ey - sy), sx/w, sy/h, ex/w, ey/h, color);
}

static void SofHud_Text (const char *text, float x, float y, unsigned color)
{
	for ( ; *text ; text++)
	{
		int					c = *(const byte *)text;
		const hudglyph_t	*g;

		if (c <= 32 || c >= 128)
		{
			x += 5;
			continue;
		}
		g = &hud_glyphs[c - 32];
		SofHud_Quad (HUD_FONT, x, y + 8 - g->baseline, (float)g->width, (float)g->height, g->part[0], g->part[1], g->part[2], g->part[3], color);
		x += g->width;
	}
}

/* How far a tray is down, from 0 (up) to 27: it goes up when something else
 * is chosen, and down again after a while. Less than 0: it is shut. */
static float SofHud_Tray (int side, int chosen)
{
	struct sofhud_tray_s	*tray = &cl.sof_tray[side];
	float					up = 0, most = (float)(M_PI/2);
	int						since = cl.time - tray->since;

	/* (there is none before the first) */
	if (tray->seen)
	{
		up = tray->from + since*TRAY_SPEED;
		up = up > most ? most : up;
		if (since > TRAY_STAYS)
			up = most - (since - TRAY_STAYS)*TRAY_SPEED;
		up = up < 0 ? 0 : up;
	}
	if (tray->seen != chosen + 1)
	{
		tray->seen = chosen + 1;
		tray->since = cl.time;
		tray->from = up;
		up = up > 0 ? up : 0.001f;
	}
	/* (a right angle's cosine is a little less than 0) */
	return up <= 0 ? -1 : up >= most ? 0 : (float)cos (up)*27;
}

/* a whole picture, turned to the left so many times */
static void SofHud_Turned (int pic, float x, float y, float w, float h, int turns)
{
	int		s = turns == 1 || turns == 2, t = turns > 1, before = hud_numquads;

	SofHud_Quad (pic, x, y, w, h, (float)s, (float)t, (float)!s, (float)!t, HUD_GREEN);
	if (hud_numquads > before && (turns & 1))
		hud_quads[before].flags |= QUAD_TURNED;
}

/* What is seen through a scope: in the middle of the screen, as large as
 * it goes there, and black beside it. */
static void SofHud_Scope (int rounds)
{
	float	z = (cl.refdef.fov_x - 5)/55;
	int		i, left, high, marks;

	hud_scale = viddef.width/640.0f < viddef.height/480.0f ? viddef.width/640.0f : viddef.height/480.0f;
	hud_x = (viddef.width - 640*hud_scale)/2;
	hud_y = (viddef.height - 480*hud_scale)/2;
	left = (int)(hud_x + 0.5f);
	high = (int)(hud_y + 0.5f);
	i = (int)(hud_x + 640*hud_scale + 0.5f);
	if (left > 0)
		re.DrawFill (0, 0, left, viddef.height, 0);
	if (i < viddef.width)
		re.DrawFill (i, 0, viddef.width - i, viddef.height, 0);
	i = (int)(hud_y + 480*hud_scale + 0.5f);
	if (high > 0)
		re.DrawFill (0, 0, viddef.width, high, 0);
	if (i < viddef.height)
		re.DrawFill (0, i, viddef.width, viddef.height - i, 0);
	SCR_AddDirtyPoint (0, 0);
	SCR_AddDirtyPoint (viddef.width - 1, viddef.height - 1);

	z = z < 0 ? 0 : z > 1 ? 1 : z;
	/* the cross, */
	SofHud_Quad (HUD_RETICLE, 192, 232, 128, 16, 0, 0, 1, 1, HUD_GREEN);
	SofHud_Quad (HUD_RETICLE, 320, 232, 128, 16, 1, 0, 0, 1, HUD_GREEN);
	SofHud_Turned (HUD_RETICLE, 312, 112, 16, 128, 3);
	SofHud_Turned (HUD_RETICLE, 312, 240, 16, 128, 1);
	/* what is black around it, */
	for (i=0 ; i<4 ; i++)
		SofHud_Quad (HUD_VIGNETTE, (i & 1)*320.0f, (i >> 1)*240.0f, 320, 240,
			(float)(i & 1), (float)(i >> 1), (float)!(i & 1), (float)!(i >> 1), HUD_WHITE);
	/* the rounds, */
	rounds = rounds < 0 ? 0 : rounds > 16 ? 16 : rounds;
	for (i=0 ; i<rounds ; i++)
		SofHud_Turned (HUD_ROUND, 560, 320.0f + (2 - rounds + i)*20, 64, 16, 0);
	/* marks that go round as it is made nearer, */
	marks = HUD_MARKS + ((int)(z*100) & 3);
	SofHud_Turned (marks, 195, 115, 128, 128, 0);
	SofHud_Turned (marks, 195, 236, 128, 128, 1);
	SofHud_Turned (marks, 320, 238, 125, 125, 2);
	SofHud_Turned (marks, 318, 115, 128, 128, 3);
	SofHud_Turned (HUD_POINTER, 313, 105, 16, 32, 0);
	SofHud_Turned (HUD_POINTER, 312, 342, 16, 32, 2);
	SofHud_Turned (HUD_POINTER, 186, 232, 32, 16, 1);
	SofHud_Turned (HUD_POINTER, 423, 233, 32, 16, 3);
	/* and how near that is */
	SofHud_Text (va ("x %02d", (int)((1 - z)*15 + 6)), 20, 162, HUD_GREEN);
	SofHud_Turned (HUD_POINTER, 30, 178 + 110*z, 26, 12, 3);
	SofHud_Turned (HUD_GAUGE, 20, 176, 16, 128, 0);
}

/* the item's is the weapon's, mirrored */
static void SofHud_Panel (int side, int chosen, int count)
{
	int			from = side ? 0 : 128, to = 128 - from;
	float		down = SofHud_Tray (side, chosen);
	unsigned	color = HUD_WHITE;

	if (down < 0)
	{
		color = HUD_CLOSED;
		SofHud_Part (HUD_TOP2, 0, 27, from, 0, to, 32, color);
	}
	else
	{
		SofHud_Part (HUD_LIP, 0, 27, from, 0, to, 32, color);
		down = (float)(int)down;
		SofHud_Part (HUD_TOP, 0, down, from, 0, to, 64, color);
		SofHud_Text (hud_labels[side][chosen], side ? 49.0f : 17.0f, down + 21, HUD_GREEN);
	}
	SofHud_Part (HUD_BOTTOM, 0, 28, from, 0, to, 64, color);
	if (count >= 0)
		SofHud_Text (va ("%d", count), side ? 31.0f : 76.0f, 63, side && count < 2 && (cl.time & 1023) <= 512 ? HUD_RED : HUD_GREEN);
}

/* a lamp of the panel's: on, then fading, then off */
static unsigned SofHud_Lamp (void)
{
	float	at = (cl.time % 800)*0.00375f;

	return (unsigned)(at < 1 ? 255 : at < 2 ? sin ((2 - at)*(M_PI/2))*255 : 0) << 24 | 0xffffff;
}

static float SofHud_Stat (int stat)
{
	int		value = cl.frame.playerstate.stats[stat];

	return value < 0 ? 0 : value > 100 ? 1 : value*0.01f;
}

static void SofHud_Player (void)
{
	int		alarm = cl.frame.playerstate.stats[STAT_SF_ALARM];
	float	health = SofHud_Stat (STAT_HEALTH), armor = SofHud_Stat (STAT_ARMOR);

	SofHud_Part (HUD_HEALTH_FRAME, 0, 10, 3, 1, 158, 28, HUD_WHITE);
	SofHud_Part (HUD_HEALTH, 26, 21, 2, 3, (int)(124*health + 2), 12, HUD_WHITE);
	if (armor > 0)
		SofHud_Part (HUD_ARMOR, 16, 10, 57, 1, (int)(141*armor + 57), 13, HUD_WHITE);
	if (health < 0.25f)
		SofHud_Part (HUD_HEALTH_FRAME, 12, 19, 181, 10, 188, 17, SofHud_Lamp ());
	if (!alarm)
		return;
	/* (one more than how far it is up) */
	alarm = alarm > 101 ? 100 : alarm - 1;
	SofHud_Part (HUD_STEALTH, 0, 37, 3, 0, 155, 10, HUD_WHITE);
	SofHud_Part (HUD_STEALTH, 21, 40, 24, 19, 24 + 115*alarm/100, 23, HUD_WHITE);
	if (alarm > 99)
		SofHud_Part (HUD_STEALTH, 137, 40, 140, 19, 152, 24, SofHud_Lamp ());
}

void SofHud_Draw (void)
{
	const short	*stats = cl.frame.playerstate.stats;
	int			weapon = stats[STAT_AMMO_ICON], item = stats[STAT_TIMER_ICON], clip = stats[STAT_AMMO];

	hud_numquads = 0;
	if (stats[STAT_SF_SCOPE])
	{
		SofHud_Scope (stats[STAT_SF_SCOPE] == 2 ? 6 : clip);
		weapon = 0;
	}
	hud_scale = SCR_GetHudScale ();
	if (hud_scale > viddef.width/(float)HUD_WIDE)
		hud_scale = viddef.width/(float)HUD_WIDE;
	SCR_AddDirtyPoint (0, viddef.height - (int)(95*hud_scale));
	SCR_AddDirtyPoint (viddef.width - 1, viddef.height - 1);

	/* (whose hands are empty in a scene has neither of the two) */
	if (weapon > 0 && weapon < 13)
	{
		hud_y = viddef.height - 95*hud_scale;
		hud_x = 0;
		item = item < 0 || item > 6 ? 0 : item;
		SofHud_Panel (0, item, stats[STAT_TIMER]);
		if (item)
			SofHud_Part (HUD_ITEMS + item - 1, 29, 44, 0, 0, 39, 32, HUD_GREEN);
		hud_x = viddef.width - 130*hud_scale;
		SofHud_Panel (1, weapon, stats[STAT_SELECTED_ICON]);
		clip = clip > 99 ? 99 : clip;
		if (clip >= 0)
			SofHud_Part (HUD_DIGITS + clip % 10, 83, 42, 0, 0, 32, 32, HUD_GREEN);
		if (clip > 9)
			SofHud_Part (HUD_DIGITS + clip / 10, 65, 42, 0, 0, 32, 32, HUD_GREEN);
	}
	hud_x = (viddef.width - 160*hud_scale)/2;
	hud_y = viddef.height - 52*hud_scale;
	if (stats[STAT_SF_SCOPE] != 2)
		SofHud_Player ();
	if (hud_numquads)
		re.DrawQuads (hud_quads, hud_numquads);
}
