/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* Soldier of Fortune's own menus: pages of text with tags in them
 * (menus/x.rmf), models that carry the buttons, and what is chosen between
 * two missions.
 *
 * A page is laid out once, as it is opened, on a screen of 640x480, which is
 * as large in the middle of the picture as fits. It is drawn as a scene of
 * its own: quads and models before an eye so far off that nothing gets
 * smaller with distance. What the core has menus for itself - controls, sound,
 * the network - are those. */

#include <ctype.h>
#include "client.h"
#include "../qcommon/ghoulkit.h"

#define WIDE		640
#define HIGH		480
#define EYE			8.0f				/* from the eye to the page, */
#define UNIT		(EYE/3800.0f)		/* on which a pixel is as large */

#define MAX_WIDGETS	2000
#define MAX_MFRAMES	24
#define MAX_KEYS	400
#define MAX_TINTS	64
#define MAX_MMODELS	40
#define MAX_SCREENS	3					/* one, and what pops up over it */
#define MAX_STACK	16
#define MAX_PACKS	16
#define MAX_PICS	96
#define TEXT_ROOM	0x60000

typedef enum { W_TEXT, W_CTEXT, W_LIST, W_SLIDER, W_INPUT, W_IMAGE, W_HBAR, W_VBAR, W_TICKER, W_HR,
	W_BLANK, W_SELECTION, W_LOADBOX } widgettype_t;

enum { ALIGN_NORMAL, ALIGN_CENTER, ALIGN_LEFT, ALIGN_RIGHT };

typedef struct
{
	const char	*key;			/* a key's name; with bound, a command keys have */
	const char	*command, *other;
	const char	*cvar;			/* not 0: the other command */
	qboolean	bound;
	int			next;			/* of the same widget's or page's, -1: the last */
} mkey_t;

typedef struct
{
	widgettype_t type;
	int			frame;
	float		x, y, w, h;		/* in the page, the border and all */
	float		xoff, yoff, scale;
	int			align, font;
	unsigned	tint, atint, btint, ctint, dtint;
	int			pad, thick;		/* a border */
	unsigned	border;
	const char	*text, *atext, *tip;
	const char	*cvar;
	int			pic, pic2;
	int			keys;
	int			bolt, node;		/* the model it is on, and where; -1: none */
	qboolean	active, noshade, hidden, absolute, tab;
	const char	**labels, **match;
	int			numlabels, bit;
	float		lo, hi, step, speed, delay;
	int			line, length;
	int			category;
	const char	*setimage, *words, *wordscvar;
	float		wordsx, wordsy;
} widget_t;

typedef struct
{
	char		name[32];
	float		x, y, w, h;		/* all of it */
	float		fx, fy, fw, fh;	/* what is left of it for a page */
	int			pad, thick;
	unsigned	border, backfill;
	qboolean	filled, page, global, nocursor;
	/* the page in it */
	unsigned	bgcolor;
	int			bgpic, bgmode;
	int			keys;
	float		scroll, high, autoscroll;
	int			vbar;			/* a widget, or -1 */
	/* the layout, as it goes on */
	float		penx, peny, top, bottom, anchor;
	int			align, font, tabs[8], numtabs;
	unsigned	tint, atint;
	int			defpad, defthick;
	unsigned	defborder;
	int			model, bgmodel;	/* the latest, and the first behind it all */
	qboolean	closed;			/* nothing goes after the last one */
} mframe_t;

typedef struct
{
	char		name[MAX_QPATH];
	ghoul_t		*g;
	int			frame;
	int			parent, on, by;	/* a node of the parent's, and one of its own */
	float		x, y, scale;
	qboolean	oneshot, still;
	float		at;				/* (still) seconds */
	float		turn;			/* a second, about its third axis */
	const char	*end;
	int			started, now;
	float		m[4][3];		/* as it stands, in the screen's pixels */
	struct model_s *model;
} mmodel_t;

typedef struct { char name[24]; unsigned color; } tint_t;

typedef struct
{
	char		name[MAX_QPATH];
	qboolean	popup;
	int			firstwidget, firstframe, firstmodel, firstkey, text;
	int			numtints;
	tint_t		tints[MAX_TINTS];
	unsigned	tiptint, tipback;
	qboolean	nopush, global;
	int			opened, timeout;
	const char	*timecommand;
	float		x, y;
} screen_t;

typedef struct { float s0, t0, s1, t1; int width, height, baseline; } glyph_t;

static const struct { const char *name, *file; int high, base, first; } fonts[4] = {
	{ "small", "font1", 10, 8, 32 }, { "medium", "font4", 12, 10, 32 },
	{ "title", "font2", 18, 14, 32 }, { "interface", "inttext", 32, 24, 32 }
};

/* a page's text: what is included, or stands for a name, is read before the
 * rest of it */
#define MAX_NESTED	16
typedef struct
{
	const char	*at[MAX_NESTED], *end[MAX_NESTED];
	int			depth;
	qboolean	plain[MAX_NESTED];	/* a " in it is no more than that */
} reader_t;

/* all of it is there while a menu is up, and only then */
typedef struct
{
	char		text[TEXT_ROOM];
	int			used;
	widget_t	widgets[MAX_WIDGETS];
	int			numwidgets;
	mframe_t		frames[MAX_MFRAMES];
	int			numframes;
	mkey_t		keys[MAX_KEYS];
	int			numkeys;
	mmodel_t	models[MAX_MMODELS];
	int			nummodels;
	screen_t	screens[MAX_SCREENS];
	int			numscreens;
	struct { char name[32]; const char *text; } packs[MAX_PACKS];
	int			numpacks;
	char		packtext[0x30000];
	int			packused;
	struct { char name[MAX_QPATH]; struct image_s *image; int width, height; } pics[MAX_PICS];
	int			numpics;
	glyph_t		glyphs[4][224];
	int			fontpic[4];
	float		solid[2];		/* where the first font's picture is all there */
	/* what is drawn */
	scenequad_t	quads[MAX_QUADS];
	int			numquads;
	entity_t	entities[MAX_MMODELS];
	int			numentities;
} sofmenu_t;

static sofmenu_t	*sm;

/* where one is (it outlasts what is above) */
static char		stack[MAX_STACK][MAX_QPATH];
static int		stackdepth;
static qboolean	forced;
static qboolean	outfitted;			/* arms were chosen for the next level */
static float	pointer_x = WIDE/2, pointer_y = HIGH/2;
static int		hovered = -1, hovered_since;
static qboolean	holding;			/* a slider, or the bar, is held */
static float	clip[4];			/* left, top, right, bottom */
static float	view_k, view_x, view_y;	/* the 640x480 of it in the picture */

extern qboolean	menu_cursor_in_field;
extern char		m_savestrings[15][32];
extern qboolean	m_savevalid[15];
void Create_Savestrings (void);
void SV_WipeSavegame (char *savename);
extern char		g_save_dir[1024];

void M_PushMenu (void (*draw) (void), const char *(*key) (int k));
void M_PopMenu (void);
void M_ForceMenuOff (void);
void M_Menu_Options_f (void);
void M_Menu_Multiplayer_f (void);
static void SofMenu_Draw (void);
static const char *SofMenu_Key (int key);
static void ParsePage (int frame, const char *name);
static void Run (const char *command);

/* ------------------------------------------------------------------- text */

static const char *Keep (const char *s, int length)
{
	char	*to;

	if (length < 0)
		length = (int)strlen (s);
	if (sm->used + length + 1 > TEXT_ROOM)
		return "";
	to = sm->text + sm->used;
	memcpy (to, s, length);
	to[length] = 0;
	sm->used += length + 1;
	return to;
}

/* (a file, with a 0 after it) */
static const char *KeepFile (const char *path, char *room, int *used, int size, int *length)
{
	byte	*data = NULL;
	int		n = FS_LoadFile ((char *)path, (void **)&data);
	char	*to = room + *used;

	if (!data)
		return NULL;
	if (n < 0 || *used + n + 1 > size)
	{
		FS_FreeFile (data);
		return NULL;
	}
	memcpy (to, data, n);
	to[n] = 0;
	*used += n + 1;
	FS_FreeFile (data);
	if (length)
		*length = n;
	return to;
}

static void AddStrings (const char *name)
{
	char	path[MAX_QPATH];
	int		i;

	for (i=0 ; i<sm->numpacks ; i++)
		if (!Q_stricmp (sm->packs[i].name, (char *)name))
			return;
	if (sm->numpacks == MAX_PACKS)
		return;
	Com_sprintf (path, sizeof(path), "strip/%s.sp", name);
	sm->packs[sm->numpacks].text = KeepFile (path, sm->packtext, &sm->packused, sizeof(sm->packtext), NULL);
	if (!sm->packs[sm->numpacks].text)
		return;
	Q_strlcpy (sm->packs[sm->numpacks].name, name, sizeof(sm->packs[0].name));
	sm->numpacks++;
}

/* the text of a name: the package's own, a line under it, and one in it */
static const char *FindString (const char *name, int *length)
{
	int		i, n;

	for (i=0 ; i<sm->numpacks ; i++)
	{
		const char	*at = strstr (sm->packs[i].text, "REFERENCE");
		char		own[64];

		if (!at || sscanf (at + 9, " %63s", own) != 1)
			continue;
		n = (int)strlen (own);
		if (Q_strncasecmp (own, (char *)name, n) || name[n] != '_')
			continue;
		while ((at = strstr (at + 9, "REFERENCE")) != NULL)
		{
			char		one[64];
			const char	*text;

			if (sscanf (at + 9, " %63s", one) != 1 || Q_stricmp (one, (char *)name + n + 1))
				continue;
			text = strstr (at, "TEXT_ENGLISH");
			text = text ? strchr (text, '"') : NULL;
			if (!text)
				return NULL;
			/* (what is between has quotes of its own) */
			text++;
			for (i=0, *length=0 ; text[i] && text[i] != '\n' ; i++)
				if (text[i] == '"')
					*length = i;
			return text;
		}
	}
	return NULL;
}

/* ------------------------------------------------------------- the reader */

static void Insert (reader_t *r, const char *text, int length)
{
	if (r->depth == MAX_NESTED || !text)
		return;
	r->at[r->depth] = text;
	r->end[r->depth] = text + length;
	r->plain[r->depth] = false;
	r->depth++;
}

static int Peek (reader_t *r)
{
	while (r->depth && r->at[r->depth-1] >= r->end[r->depth-1])
		r->depth--;
	return r->depth ? *(const byte *)r->at[r->depth-1] : -1;
}

/* One word, or what is between quotes. False: none, or a tag's end: '<' or
 * '>' is then the word if single is asked for, and is left there if not. */
static qboolean Token (reader_t *r, char *to, int size, qboolean single)
{
	int			c, n = 0;
	qboolean	any = false, quoted = false;

	to[0] = 0;
	while ((c = Peek (r)) >= 0)
	{
		const char	**at = &r->at[r->depth-1];

		if (c == '<' || c == '>')
		{
			if (any)
				break;
			if (single)
			{
				(*at)++;
				to[0] = (char)c;
				to[1] = 0;
			}
			return false;
		}
		(*at)++;
		if (c == '^')
		{
			char		name[64];
			int			k = 0, length = 0;
			const char	*text;

			while ((c = Peek (r)) >= 0 && c != '^' && c != '<' && c != '>' && k < 63)
			{
				r->at[r->depth-1]++;
				if (c > ' ' && c != '"')
					name[k++] = (char)c;
			}
			if (c == '^')
				r->at[r->depth-1]++;
			name[k] = 0;
			text = FindString (name, &length);
			if (text && r->depth < MAX_NESTED)
			{
				Insert (r, text, length);
				r->plain[r->depth-1] = true;
			}
			continue;
		}
		if (c == '"' && !r->plain[r->depth-1])
		{
			quoted = !quoted;
			any = true;
			if (!quoted)
				break;
			continue;
		}
		if (c <= ' ')
		{
			if (!quoted)
			{
				if (any)
					break;
				continue;
			}
			c = ' ';
		}
		any = true;
		if (n < size - 1)
			to[n++] = (char)c;
	}
	to[n] = 0;
	return any;
}

/* a tag's argument */
static const char *Arg (reader_t *r)
{
	static char	word[4][1024];
	static int	turn;
	char		*w = word[turn = (turn + 1) & 3];

	Token (r, w, sizeof(word[0]), false);
	return w;
}

static float Number (reader_t *r)
{
	return (float)atof (Arg (r));
}

static screen_t *Top (void)
{
	return &sm->screens[sm->numscreens-1];
}

static unsigned Color (const char *name)
{
	screen_t	*s = Top ();
	int			i;

	for (i=0 ; i<s->numtints ; i++)
		if (!strcmp (s->tints[i].name, name))
			return s->tints[i].color;
	return (unsigned)strtoul (name, NULL, 0);
}

static void SkipTag (reader_t *r)
{
	char	word[1024];

	while (Token (r, word, sizeof(word), false))
		;
	if (Peek (r) == '>')
		r->at[r->depth-1]++;
}

/* --------------------------------------------------------------- pictures */

static int Pic (const char *name)
{
	char	path[MAX_QPATH];
	byte	*data = NULL;
	int		i, length;

	for (i=0 ; i<sm->numpics ; i++)
		if (!Q_stricmp (sm->pics[i].name, (char *)name))
			return sm->pics[i].image ? i : -1;
	if (sm->numpics == MAX_PICS)
		return -1;
	Q_strlcpy (sm->pics[i].name, name, sizeof(sm->pics[i].name));
	sm->pics[i].image = NULL;
	sm->numpics++;
	Com_sprintf (path, sizeof(path), "+pics/menus/%s.m32", name);
	/* (how large it is stands after its name, and three others') */
	length = FS_LoadFile (path + 1, (void **)&data);
	if (!data)
		return -1;
	if (length > 4 + 128*4 + 16*3*4)
	{
		int	at = 4 + 128*4, w, h;

		memcpy (&w, data + at, 4);
		memcpy (&h, data + at + 16*4, 4);
		w = LittleLong (w);
		h = LittleLong (h);
		if (w > 0 && h > 0 && w <= 2048 && h <= 2048)
		{
			sm->pics[i].width = w;
			sm->pics[i].height = h;
			sm->pics[i].image = re.RegisterSkin (path);
			if (i == 0 && length >= at + 16*3*4 + w*h*4)
			{
				int			from, k;
				const byte	*p;

				memcpy (&from, data + at + 32*4, 4);
				from = LittleLong (from);
				for (k=0, p=data + from ; from > 0 && from + w*h*4 <= length && k<w*h ; k++, p+=4)
					if (p[0] == 255 && p[1] == 255 && p[2] == 255 && p[3] == 255)
					{
						sm->solid[0] = (k % w + 0.5f)/w;
						sm->solid[1] = (k/w + 0.5f)/h;
						break;
					}
			}
		}
	}
	FS_FreeFile (data);
	return sm->pics[i].image ? i : -1;
}

static int TextWidth (const char *s, int font)
{
	int		w = 0;

	for ( ; *s ; s++)
	{
		int	c = *(const byte *)s;

		if (c == ' ')
			w += fonts[font].high/2;
		else if (c > 32)
			w += sm->glyphs[font][c - 32].width ? sm->glyphs[font][c - 32].width : sm->glyphs[font]['.' - 32].width;
	}
	return w;
}

/* ----------------------------------------------------------- what is drawn */

static void Flush (void)
{
	refdef_t	rd;
	static lightstyle_t	styles[MAX_LIGHTSTYLES];
	float		half = (viddef.height/2.0f)/view_k*UNIT/EYE;

	if (!sm->numquads && !sm->numentities)
		return;
	if (styles[0].white == 0)
	{
		int	i;

		for (i=0 ; i<MAX_LIGHTSTYLES ; i++)
		{
			VectorSet (styles[i].rgb, 1, 1, 1);
			styles[i].white = 3;
		}
	}
	memset (&rd, 0, sizeof(rd));
	rd.width = viddef.width;
	rd.height = viddef.height;
	rd.fov_y = (float)(2*atan (half)*180/M_PI);
	rd.fov_x = (float)(2*atan (half*viddef.width/viddef.height)*180/M_PI);
	rd.time = cls.realtime*0.001f;
	rd.rdflags = RDF_NOWORLDMODEL | RDF_OVER;
	rd.lightstyles = styles;
	rd.num_entities = sm->numentities;
	rd.entities = sm->entities;
	rd.num_quads = sm->numquads;
	rd.quads = sm->quads;
	re.RenderFrame (&rd);
	sm->numentities = sm->numquads = 0;
}

/* a part of a picture somewhere, no further than the clip goes */
static void Quad (int pic, float x, float y, float w, float h, float s0, float t0, float s1, float t1, unsigned color)
{
	scenequad_t	*q;
	float		x2 = x + w, y2 = y + h, f;
	int			i;

	if (pic < 0 || !(color >> 24) || w <= 0 || h <= 0)
		return;
	if (x < clip[0]) { f = (clip[0] - x)/w; s0 += (s1 - s0)*f; w -= clip[0] - x; x = clip[0]; }
	if (y < clip[1]) { f = (clip[1] - y)/h; t0 += (t1 - t0)*f; h -= clip[1] - y; y = clip[1]; }
	if (w <= 0 || h <= 0)
		return;
	if (x2 > clip[2]) { s1 = s0 + (s1 - s0)*(clip[2] - x)/w; x2 = clip[2]; }
	if (y2 > clip[3]) { t1 = t0 + (t1 - t0)*(clip[3] - y)/h; y2 = clip[3]; }
	if (x2 <= x || y2 <= y)
		return;
	if (sm->numquads == MAX_QUADS)
		Flush ();
	q = &sm->quads[sm->numquads++];
	q->image = sm->pics[pic].image;
	q->flags = QUAD_NODEPTH | QUAD_PART;
	for (i=0 ; i<4 ; i++)
		q->rgba[i] = (byte)(color >> (i*8));
	q->part[0] = s0;
	q->part[1] = t0;
	q->part[2] = s1;
	q->part[3] = t1;
	for (i=0 ; i<4 ; i++)
	{
		q->xyz[i][0] = EYE;
		q->xyz[i][1] = -((i < 2 ? x : x2) - WIDE/2)*UNIT;
		q->xyz[i][2] = -((i == 0 || i == 3 ? y : y2) - HIGH/2)*UNIT;
	}
}

static void Picture (int pic, float x, float y, float w, float h, unsigned color)
{
	Quad (pic, x, y, w, h, 0, 0, 1, 1, color);
}

/* (of what is white in a font's picture) */
static void Fill (float x, float y, float w, float h, unsigned color)
{
	Quad (sm->fontpic[0], x, y, w, h, sm->solid[0], sm->solid[1], sm->solid[0], sm->solid[1], color);
}

static void Outline (float x, float y, float w, float h, int thick, unsigned color)
{
	Fill (x, y, w, (float)thick, color);
	Fill (x, y + h - thick, w, (float)thick, color);
	Fill (x, y + thick, (float)thick, h - 2*thick, color);
	Fill (x + w - thick, y + thick, (float)thick, h - 2*thick, color);
}

static float Text (const char *s, float x, float y, int font, unsigned color)
{
	for ( ; *s ; s++)
	{
		int				c = *(const byte *)s;
		const glyph_t	*g;

		if (c == ' ')
			x += fonts[font].high/2;
		/* (what is of the whole game is told apart so) */
		if (c == 0x1f)
			color = 0xff2080ff;
		if (c <= 32)
			continue;
		g = &sm->glyphs[font][c - 32];
		if (!g->width)
			g = &sm->glyphs[font]['.' - 32];
		Quad (sm->fontpic[font], x, y + fonts[font].base - g->baseline, (float)g->width, (float)g->height,
				g->s0, g->t0, g->s1, g->t1, color);
		x += g->width;
	}
	return x;
}

static unsigned Shade (unsigned color)
{
	return (color & 0xff000000) | ((color & 255)*7/10) | (((color >> 8) & 255)*7/10 << 8) | (((color >> 16) & 255)*7/10 << 16);
}

/* ------------------------------------------------------------------ models */

/* c = what a does after b has been done */
static void Concat (float a[4][3], float b[4][3], float c[4][3])
{
	int		i, j;

	for (i=0 ; i<4 ; i++)
		for (j=0 ; j<3 ; j++)
			c[i][j] = b[i][0]*a[0][j] + b[i][1]*a[1][j] + b[i][2]*a[2][j] + (i == 3 ? a[3][j] : 0);
}

static void NodeIs (const ghoul_t *g, int node, int frame, float m[4][3])
{
	int		i;

	Ghoul_NodeMatrix (g, &g->nodes[node], frame, m);
	for (i=0 ; i<3 ; i++)
		VectorNormalize (m[i]);
}

static void StandModel (int i)
{
	mmodel_t	*mm = &sm->models[i];
	const ghoul_t *g = mm->g;
	float		ms = g->numseqs && g->seqs[0].ms > 0 ? g->seqs[0].ms : 100, since;
	int			frame, j, k;

	if (!mm->started)
		mm->started = cls.realtime;
	since = mm->still ? mm->at*1000 : (float)(cls.realtime - mm->started);
	frame = (int)(since/ms);
	if (mm->still || mm->oneshot)
		frame = frame >= g->numframes ? g->numframes - 1 : frame;
	else
		frame %= g->numframes;
	if (!mm->still)
		for (j=0 ; j<g->numevents ; j++)
		{
			int	when = (int)(g->events[j].ms/ms);

			if (when > mm->now && when <= frame && !Q_stricmp (g->events[j].type, "sound"))
				S_StartLocalSound (va ("%s.wav", g->events[j].what));
		}
	if (mm->end && frame == g->numframes - 1)
	{
		Run (mm->end);
		mm->end = NULL;
	}
	mm->now = frame;

	if (mm->parent < 0)
	{
		memset (mm->m, 0, sizeof(mm->m));
		for (j=0 ; j<3 ; j++)
			mm->m[j][j] = mm->scale;
		mm->m[3][0] = mm->x;
		mm->m[3][1] = mm->y;
	}
	else
	{
		const mmodel_t	*p = &sm->models[mm->parent];
		float			on[4][3], by[4][3], back[4][3], both[4][3];

		NodeIs (p->g, mm->on, p->now, on);
		NodeIs (g, mm->by, frame, by);
		for (j=0 ; j<3 ; j++)
			for (k=0 ; k<3 ; k++)
				back[j][k] = by[k][j];
		for (j=0 ; j<3 ; j++)
			back[3][j] = -(by[3][0]*back[0][j] + by[3][1]*back[1][j] + by[3][2]*back[2][j]);
		Concat (on, back, both);
		Concat ((float (*)[3])p->m, both, mm->m);
	}
	if (mm->turn)
	{
		float	a = mm->turn*cls.realtime, c = (float)cos (a), n = (float)sin (a);

		for (j=0 ; j<3 ; j++)
		{
			float	x = mm->m[0][j], y = mm->m[1][j];

			mm->m[0][j] = x*c + y*n;
			mm->m[1][j] = y*c - x*n;
		}
	}
}

/* how far behind the page a model's own are: what is on it is on the page */
static float ModelDepth (int i)
{
	while (sm->models[i].parent >= 0)
		i = sm->models[i].parent;
	return -100*sm->models[i].scale;
}

static void DrawModel (int i)
{
	mmodel_t	*mm = &sm->models[i];
	entity_t	*e;
	float		size, axis[3][3];
	int			j;

	if (sm->numentities == MAX_MMODELS)
		return;
	e = &sm->entities[sm->numentities++];
	memset (e, 0, sizeof(*e));
	e->model = mm->model;
	e->frame = e->oldframe = mm->now;
	e->flags = RF_FULLBRIGHT;
	size = VectorLength (mm->m[0]);
	e->scale = size*UNIT;
	/* (right, down and away from the eye are -y, -z and x to a scene) */
	for (j=0 ; j<3 ; j++)
	{
		axis[j][0] = mm->m[j][2]/size;
		axis[j][1] = -mm->m[j][0]/size;
		axis[j][2] = -mm->m[j][1]/size;
	}
	e->origin[0] = EYE + (mm->m[3][2] - ModelDepth (i))*UNIT;
	e->origin[1] = -(mm->m[3][0] - WIDE/2)*UNIT;
	e->origin[2] = -(mm->m[3][1] - HIGH/2)*UNIT;
	VectorCopy (e->origin, e->oldorigin);
	e->angles[YAW] = (float)(atan2 (axis[0][1], axis[0][0])*180/M_PI);
	e->angles[PITCH] = (float)(-asin (axis[0][2] > 1 ? 1 : axis[0][2] < -1 ? -1 : axis[0][2])*180/M_PI);
	e->angles[ROLL] = (float)(atan2 (axis[1][2], axis[2][2])*180/M_PI);
}

/* a <ghoul>, or with back a <bghoul> */
static void ParseModel (reader_t *r, int f, qboolean back)
{
	mframe_t		*fr = &sm->frames[f];
	mmodel_t	*mm = &sm->models[sm->nummodels];
	char		word[256];

	Token (r, word, sizeof(word), false);
	if (sm->nummodels == MAX_MMODELS)
	{
		SkipTag (r);
		return;
	}
	memset (mm, 0, sizeof(*mm));
	Com_sprintf (mm->name, sizeof(mm->name), "ghoul/menus/%s.ghb", word);
	mm->g = Ghoul_Load (mm->name);
	mm->parent = -1;
	mm->scale = 1;
	mm->now = -1;
	mm->frame = f;
	while (Token (r, word, sizeof(word), false))
	{
		if (!Q_stricmp (word, "xoff"))
			mm->x = Number (r);
		else if (!Q_stricmp (word, "yoff"))
			mm->y = Number (r);
		else if (!Q_stricmp (word, "scale"))
			mm->scale = Number (r);
		else if (!Q_stricmp (word, "oneshot"))
			mm->oneshot = true;
		else if (!Q_stricmp (word, "time"))
		{
			mm->still = true;
			mm->at = Number (r);
		}
		else if (!Q_stricmp (word, "rotate"))
		{
			Arg (r);
			Arg (r);
			mm->turn = Number (r);
		}
		else if (!Q_stricmp (word, "end"))
			mm->end = Keep (Arg (r), -1);
		else if (!Q_stricmp (word, "gbolt") || !Q_stricmp (word, "bgbolt"))
		{
			int		parent = (word[0] | 32) == 'b' ? fr->bgmodel : fr->model;
			char	on[64];

			Q_strlcpy (on, Arg (r), sizeof(on));
			Q_strlcpy (word, Arg (r), sizeof(word));
			if (parent < 0 || !mm->g)
				continue;
			mm->on = Ghoul_FindNode (sm->models[parent].g, on);
			mm->by = Ghoul_FindNode (mm->g, word);
			mm->parent = parent;
			mm->scale = 1;
			continue;
		}
		else if (!Q_stricmp (word, "width") || !Q_stricmp (word, "height") || !Q_stricmp (word, "yaw") ||
				!Q_stricmp (word, "pitch") || !Q_stricmp (word, "roll"))
			Arg (r);
	}
	if (Peek (r) == '>')
		r->at[r->depth-1]++;
	if (!mm->g)
		return;
	mm->x += fr->fx + fr->pad;
	mm->y += fr->fy + fr->pad;
	if (mm->parent >= 0 && (mm->on < 0 || mm->by < 0))
		return;
	mm->model = re.RegisterModel (mm->name);
	if (!mm->model)
		return;
	fr->model = sm->nummodels;
	if (back && fr->bgmodel < 0)
		fr->bgmodel = sm->nummodels;
	sm->nummodels++;
}

/* ------------------------------------------------------------- the widgets */

static int AddKey (int first, const char *key, const char *command)
{
	mkey_t	*k;

	if (sm->numkeys == MAX_KEYS)
		return first;
	k = &sm->keys[sm->numkeys];
	memset (k, 0, sizeof(*k));
	k->key = Keep (key, -1);
	k->command = Keep (command, -1);
	k->next = first;
	return sm->numkeys++;
}

/* key, ikey and ckey: false if it is none of them */
static qboolean ParseKey (reader_t *r, const char *word, int *first)
{
	char	key[64], cvar[64];
	int		was = *first;

	if (!Q_stricmp ((char *)word, "key") || !Q_stricmp ((char *)word, "ikey"))
	{
		Q_strlcpy (key, Arg (r), sizeof(key));
		*first = AddKey (was, key, Arg (r));
		if (*first != was)
			sm->keys[*first].bound = (word[0] | 32) == 'i';
		return true;
	}
	if (!Q_stricmp ((char *)word, "ckey"))
	{
		Q_strlcpy (key, Arg (r), sizeof(key));
		Q_strlcpy (cvar, Arg (r), sizeof(cvar));
		*first = AddKey (was, key, Arg (r));
		if (*first != was)
		{
			sm->keys[*first].cvar = Keep (cvar, -1);
			sm->keys[*first].other = Keep (Arg (r), -1);
		}
		else
			Arg (r);
		return true;
	}
	return false;
}

static const char **Split (const char *text, int *count)
{
	const char	**list;
	int			n = 1, i;
	const char	*s;

	for (s=text ; *s ; s++)
		n += *s == ',';
	sm->used = (sm->used + 7) & ~7;
	if (sm->used + n*(int)sizeof(char *) > TEXT_ROOM)
	{
		*count = 0;
		return NULL;
	}
	list = (const char **)(sm->text + sm->used);
	sm->used += n*sizeof(char *);
	for (i=0 ; i<n ; i++)
	{
		int	length = (int)strcspn (text, ",");

		list[i] = Keep (text, length);
		text += length + 1;
	}
	*count = n;
	return list;
}

static float ContentWidth (const mframe_t *f)
{
	return f->fw - 2*f->pad - (f->vbar >= 0 ? 16 : 0);
}

static void Break (mframe_t *f, qboolean anchor)
{
	f->penx = 0;
	if (f->bottom == f->top)
		f->bottom += fonts[f->font].high;
	f->top = f->peny = f->bottom;
	if (anchor)
		f->anchor = f->top;
	f->high = f->bottom > f->high ? f->bottom : f->high;
}

/* one that is in the way of it, on the page; -1: none */
static int InWay (int frame, const widget_t *w)
{
	int		i;

	for (i=Top ()->firstwidget ; i<sm->numwidgets ; i++)
	{
		const widget_t	*o = &sm->widgets[i];

		if (o == w || o->frame != frame || o->bolt >= 0 || o->absolute || o->type == W_VBAR)
			continue;
		if (w->x < o->x + o->w && w->x + w->w > o->x && w->y < o->y + o->h && w->y + w->h > o->y)
			return i;
	}
	return -1;
}

static qboolean Place (widget_t *w, qboolean pen)
{
	mframe_t	*f = &sm->frames[w->frame];
	float	wide = ContentWidth (f), low = 0;
	int		o, tries;

	if (f->closed || w->w > wide)
		return false;
	w->x = f->penx;
	w->y = pen ? f->peny : f->top;
	switch (w->align)
	{
	case ALIGN_NORMAL:
		if (w->x + w->w > wide)
		{
			w->x = 0;
			w->y += fonts[f->font].high;
		}
		for (tries=0 ; tries<4000 && (o = InWay (w->frame, w)) >= 0 ; tries++)
		{
			w->x = sm->widgets[o].x + sm->widgets[o].w;
			if (w->x + w->w > wide)
			{
				w->x = 0;
				w->y += fonts[f->font].high;
			}
		}
		break;
	case ALIGN_CENTER:
		w->x = (float)floor ((wide - w->w)/2);
		for (tries=0 ; tries<4000 && (o = InWay (w->frame, w)) >= 0 ; tries++)
			w->y = sm->widgets[o].y + sm->widgets[o].h;
		break;
	default:
		w->x = w->align == ALIGN_LEFT ? 0 : wide - w->w;
		for (tries=0 ; tries<4000 && (o = InWay (w->frame, w)) >= 0 ; tries++)
		{
			const widget_t	*b = &sm->widgets[o];

			low = b->y + b->h > low ? b->y + b->h : low;
			w->x = w->align == ALIGN_LEFT ? b->x + b->w : b->x - w->w;
			if (w->x < 0 || w->x + w->w > wide)
			{
				w->x = w->align == ALIGN_LEFT ? 0 : wide - w->w;
				w->y = low;
				low = 0;
			}
		}
		break;
	}
	f->penx = w->x + w->w;
	f->peny = w->y;
	f->bottom = w->y + w->h > f->bottom ? w->y + w->h : f->bottom;
	f->high = f->bottom > f->high ? f->bottom : f->high;
	return true;
}

static widget_t *NewWidget (int frame, widgettype_t type)
{
	const mframe_t	*f = &sm->frames[frame];
	widget_t		*w;

	if (sm->numwidgets == MAX_WIDGETS)
		return NULL;
	w = &sm->widgets[sm->numwidgets];
	memset (w, 0, sizeof(*w));
	w->type = type;
	w->frame = frame;
	w->scale = 1;
	w->align = f->align;
	w->font = f->font;
	w->tint = f->tint;
	w->atint = f->atint;
	w->ctint = w->dtint = 0xffffffff;
	w->pad = f->defpad;
	w->thick = f->defthick;
	w->border = f->defborder;
	w->pic = w->pic2 = w->bolt = w->keys = w->bit = -1;
	return w;
}

static void AddText (int frame, const char *text)
{
	widget_t	*w = NewWidget (frame, W_TEXT);

	if (!w)
		return;
	w->text = Keep (text, -1);
	w->w = (float)(TextWidth (text, w->font) + fonts[w->font].high/2 + 2*w->pad);
	w->h = (float)(fonts[w->font].high + 2*w->pad);
	if (Place (w, true))
		sm->numwidgets++;
}

static int ListIndex (const widget_t *w)
{
	const char	*s = Cvar_VariableString ((char *)(w->cvar ? w->cvar : ""));
	int			i;

	if (w->bit >= 0)
		return ((int)atof (s) & (1 << w->bit)) != 0 && w->numlabels > 1;
	if (w->match)
	{
		for (i=0 ; i<w->numlabels ; i++)
			if (!Q_stricmp ((char *)w->match[i], (char *)s))
				return i;
		return 0;
	}
	i = (int)atof (s);
	return i < 0 ? 0 : i >= w->numlabels ? w->numlabels - 1 : i;
}

static void ListApply (const widget_t *w, int i)
{
	if (!w->cvar)
		return;
	if (w->bit >= 0)
	{
		int	v = (int)Cvar_VariableValue ((char *)w->cvar);

		Cvar_Set ((char *)w->cvar, va ("%i", i ? v | (1 << w->bit) : v & ~(1 << w->bit)));
	}
	else
		Cvar_Set ((char *)w->cvar, w->match ? (char *)w->match[i] : va ("%i", i));
}

/* what an arms' or an items' cvar says of one: its picture, how many of it,
 * what it shoots and how much room it takes */
static qboolean ItemInfo (const char *name, char *pic, int size, int *amount, char *ammo, int *cells)
{
	const char	*s = Cvar_VariableString (va ("%s_info", name));
	int			n = (int)strcspn (s, ",");

	if (!s[n] || n >= size)
		return false;
	memcpy (pic, s, n);
	pic[n] = 0;
	*amount = 1;
	*cells = 1;
	ammo[0] = 0;
	return sscanf (s + n + 1, "%i,%31[^,],%i", amount, ammo, cells) == 3;
}

/* (in the order in which a strip shows them) */
static const char *const	kit_weapons[] = { "pistol1", "pistol2", "shotgun", "sniper", "assault", "mpistol",
	"machinegun", "slugger", "flamegun", "rocket", "mpg", NULL };
static const char *const	kit_items[] = { "armor", "grenade", "fpak", "goggles", "c4", "medkit", NULL };

static int CellsUsed (int category)
{
	const char *const	*list = category ? kit_items : kit_weapons;
	int					n = 0, amount, cells;
	char				pic[64], ammo[32];

	for ( ; *list ; list++)
		if (Cvar_VariableValue ((char *)*list) && ItemInfo (*list, pic, sizeof(pic), &amount, ammo, &cells))
			n += cells;
	return n;
}

/* a tag that is placed. What was left of its options is read, and it is put
 * where it goes if there is a condition for it that holds */
static void ParseWidget (reader_t *r, int frame, widgettype_t type)
{
	mframe_t		*f = &sm->frames[frame];
	widget_t	*w = NewWidget (frame, type);
	char		word[1024], text[1024];
	qboolean	wanted = true, regular = false;
	float		inw = 0, inh = 0;
	int			i;

	if (!w)
	{
		SkipTag (r);
		return;
	}
	if (type != W_TEXT && type != W_CTEXT && type != W_LIST && type != W_INPUT && type != W_HBAR && type != W_TICKER && type != W_LOADBOX)
		w->tint = w->atint = 0xffffffff;
	inh = (float)fonts[w->font].high;
	switch (type)
	{
	case W_TEXT:
	case W_TICKER:
		w->text = Keep (Arg (r), -1);
		inw = type == W_TEXT ? (float)(TextWidth (w->text, w->font) + fonts[w->font].high/2) : ContentWidth (f);
		w->speed = 1;
		w->delay = 1;
		break;
	case W_CTEXT:
		w->cvar = Keep (Arg (r), -1);
		break;
	case W_LIST:
		w->labels = Split (Arg (r), &w->numlabels);
		w->active = true;
		break;
	case W_SLIDER:
		w->active = true;
		w->hi = 1;
		w->pic = Pic ("misc/bar");
		w->pic2 = Pic ("misc/button");
		w->category = Pic ("misc/cap");
		if (w->pic < 0 || w->pic2 < 0 || w->category < 0)
			wanted = false;
		else
		{
			inw = (float)(sm->pics[w->pic].width + 2*sm->pics[w->category].height);
			inh = (float)sm->pics[w->pic].height;
		}
		break;
	case W_INPUT:
		w->active = true;
		inw = 100;
		break;
	case W_IMAGE:
		w->pic = w->pic2 = Pic (Arg (r));
		if (w->pic < 0)
		{
			SkipTag (r);
			return;
		}
		inw = (float)sm->pics[w->pic].width;
		inh = (float)sm->pics[w->pic].height;
		break;
	case W_HBAR:
		w->pic = Pic (Arg (r));
		w->pic2 = Pic (Arg (r));
		if (w->pic < 0 || w->pic2 < 0)
			wanted = false;
		else
		{
			inw = (float)sm->pics[w->pic].width;
			inh = (float)sm->pics[w->pic].height;
		}
		break;
	case W_BLANK:
		inw = Number (r);
		inh = Number (r);
		break;
	case W_SELECTION:
		w->active = true;
		w->pic = Pic (Arg (r));
		inw = Number (r);
		inh = Number (r);
		break;
	case W_LOADBOX:
		w->active = true;
		inw = 128;
		inh = (float)(fonts[w->font].high*15);
		w->speed = 0;
		break;
	case W_HR:
		Break (f, true);
		inw = ContentWidth (f);
		inh = 8;
		w->length = (int)inw;
		w->line = 1;
		break;
	case W_VBAR:
		inw = 16;
		inh = f->fh - 2*f->pad;
		w->active = true;
		w->pic = Pic ("misc/vbar");
		w->pic2 = Pic ("misc/vend");
		break;
	}

	while (Token (r, word, sizeof(word), false))
	{
		if (ParseKey (r, word, &w->keys))
			w->active = true;
		else if (!Q_stricmp (word, "tip"))
		{
			w->tip = Keep (Arg (r), -1);
			w->active = true;
		}
		else if (!Q_stricmp (word, "atext"))
			w->atext = Keep (Arg (r), -1);
		else if (!Q_stricmp (word, "cvar") || !Q_stricmp (word, "cvari"))
			w->cvar = Keep (Arg (r), -1);
		else if (!Q_stricmp (word, "tint"))
			w->tint = Color (Arg (r));
		else if (!Q_stricmp (word, "atint"))
			w->atint = Color (Arg (r));
		else if (!Q_stricmp (word, "btint"))
			w->btint = Color (Arg (r));
		else if (!Q_stricmp (word, "ctint"))
			w->ctint = Color (Arg (r));
		else if (!Q_stricmp (word, "dtint"))
			w->dtint = Color (Arg (r));
		else if (!Q_stricmp (word, "noshade"))
			w->noshade = true;
		else if (!Q_stricmp (word, "border"))
		{
			w->pad = (int)Number (r);
			w->thick = (int)Number (r);
			w->border = Color (Arg (r));
		}
		else if (!Q_stricmp (word, "noborder"))
			w->pad = w->thick = 0;
		else if (!Q_stricmp (word, "width"))
		{
			if (type == W_HR)
				w->length = (int)Number (r);
			else
			{
				inw = Number (r);
			}
		}
		else if (!Q_stricmp (word, "height"))
			inh = Number (r);
		else if (!Q_stricmp (word, "line"))
			w->line = (int)Number (r);
		else if (!Q_stricmp (word, "xoff"))
			w->xoff = Number (r);
		else if (!Q_stricmp (word, "yoff"))
			w->yoff = Number (r);
		else if (!Q_stricmp (word, "tab"))
			w->tab = true;
		else if (!Q_stricmp (word, "align"))
		{
			const char	*a = Arg (r);

			w->align = !Q_stricmp ((char *)a, "center") ? ALIGN_CENTER : !Q_stricmp ((char *)a, "right") ? ALIGN_RIGHT : ALIGN_LEFT;
		}
		else if (!Q_stricmp (word, "bolt") || !Q_stricmp (word, "bbolt"))
		{
			int		m = word[1] == 'b' || word[1] == 'B' ? f->bgmodel : f->model;

			Q_strlcpy (text, Arg (r), sizeof(text));
			if (m >= 0)
			{
				w->bolt = m;
				w->node = Ghoul_FindNode (sm->models[m].g, text);
			}
			if (m < 0 || w->node < 0)
				wanted = false;
		}
		else if (!Q_strncasecmp (word, "if", 2) && strlen (word) == 4)
		{
			float	v = Cvar_VariableValue ((char *)Arg (r)), to = Number (r);

			wanted = !Q_stricmp (word, "ifeq") ? v == to : !Q_stricmp (word, "ifne") ? v != to :
				!Q_stricmp (word, "iflt") ? v < to : !Q_stricmp (word, "ifgt") ? v > to :
				!Q_stricmp (word, "ifle") ? v <= to : v >= to;
		}
		else if (!Q_stricmp (word, "ifset") || !Q_stricmp (word, "ifclr"))
		{
			int	v = (int)Cvar_VariableValue ((char *)Arg (r)), bit = (int)Number (r) & 31;

			wanted = ((v >> bit) & 1) == (word[2] == 's' || word[2] == 'S');
		}
		else if (!Q_stricmp (word, "regular"))
			regular = true;
		else if (!Q_stricmp (word, "invisible"))
			w->hidden = true;
		else if (!Q_stricmp (word, "match"))
			w->match = Split (Arg (r), &i);
		else if (!Q_stricmp (word, "bitmask"))
			w->bit = (int)Number (r) & 31;
		else if (!Q_stricmp (word, "min"))
			w->lo = Number (r);
		else if (!Q_stricmp (word, "max"))
			w->hi = Number (r);
		else if (!Q_stricmp (word, "step"))
			w->step = Number (r);
		else if (!Q_stricmp (word, "speed"))
			w->speed = Number (r);
		else if (!Q_stricmp (word, "delay"))
			w->delay = Number (r);
		else if (!Q_stricmp (word, "spacing"))
			w->speed = Number (r);
		else if (!Q_stricmp (word, "scale"))
			w->scale = Number (r);
		else if (!Q_stricmp (word, "maxchars"))
			w->length = (int)Number (r);
		else if (!Q_stricmp (word, "alt"))
			w->pic2 = Pic (Arg (r));
		else if (!Q_stricmp (word, "setimage"))
			w->setimage = Keep (Arg (r), -1);
		else if (!Q_stricmp (word, "text") || !Q_stricmp (word, "cvartext"))
		{
			const char	*s = Keep (Arg (r), -1);

			if (word[0] == 'c' || word[0] == 'C')
				w->wordscvar = s;
			else
				w->words = s;
			w->wordsx = Number (r);
			w->wordsy = Number (r);
		}
		else if (!Q_stricmp (word, "abs"))
		{
			w->absolute = true;
			w->x = Number (r);
			w->y = Number (r);
		}
		else if (!Q_stricmp (word, "items"))
			w->category = 1;
		else if (!Q_stricmp (word, "files"))
		{
			Arg (r);
			Arg (r);
			Arg (r);
		}
		else if (!Q_stricmp (word, "inc") || !Q_stricmp (word, "mod") || !Q_stricmp (word, "sort") || !Q_stricmp (word, "backfill"))
			Arg (r);
	}
	if (Peek (r) == '>')
		r->at[r->depth-1]++;

	if (!wanted || f->closed)
		return;
	switch (type)
	{
	case W_CTEXT:
		inw = (float)(TextWidth (Cvar_VariableString ((char *)w->cvar), w->font) + TextWidth (w->atext ? w->atext : "", w->font));
		break;
	case W_LIST:
		if (!w->numlabels || (w->match && i < w->numlabels))
			return;
		for (i=0, inw=0 ; i<w->numlabels ; i++)
			inw = TextWidth (w->labels[i], w->font) > inw ? (float)TextWidth (w->labels[i], w->font) : inw;
		inw += TextWidth (w->atext ? w->atext : "", w->font);
		ListApply (w, ListIndex (w));
		break;
	case W_SLIDER:
		if (!w->step)
			w->step = w->hi - w->lo > 2 ? 1 : 0.05f;
		if (!w->cvar || w->hi <= w->lo)
			return;
		break;
	case W_LOADBOX:
		inh = (float)(fonts[w->font].high + (w->speed > 0 ? w->speed : 0))*15;
		if (inh > 15*22)
			inh = 15*22;
		break;
	default:
		break;
	}
	w->w = inw*w->scale + 2*w->pad;
	w->h = inh*w->scale + 2*w->pad;
	if (type == W_VBAR)
	{
		w->x = ContentWidth (f) - 16;
		f->vbar = sm->numwidgets;
		sm->numwidgets++;
		return;
	}
	if (w->bolt >= 0)
	{
		if (w->align == ALIGN_CENTER)
		{
			w->xoff += (float)floor (-w->w/2);
			w->yoff += (float)floor (-w->h/2);
		}
		else if (w->align == ALIGN_RIGHT)
		{
			w->xoff -= w->w;
			w->yoff -= w->h;
		}
		sm->numwidgets++;
		return;
	}
	if (w->absolute || Place (w, type == W_TEXT && !regular))
		sm->numwidgets++;
	if (type == W_HR)
		Break (f, true);
}

/* ------------------------------------------------------------------ pages */

static void ParseFrame (reader_t *r)
{
	screen_t	*s = Top ();
	mframe_t		*f, *p;
	char		word[256], page[MAX_QPATH];
	float		w, h, ow, oh;
	int			i, parent = s->firstframe;

	page[0] = 0;
	if (sm->numframes == MAX_MFRAMES)
	{
		SkipTag (r);
		return;
	}
	f = &sm->frames[sm->numframes];
	memset (f, 0, sizeof(*f));
	f->bgpic = f->keys = f->vbar = f->model = f->bgmodel = -1;
	Q_strlcpy (f->name, Arg (r), sizeof(f->name));
	w = ow = Number (r);
	h = oh = Number (r);
	while (Token (r, word, sizeof(word), false))
	{
		if (!Q_stricmp (word, "border"))
		{
			f->pad = (int)Number (r);
			f->thick = (int)Number (r);
			f->border = Color (Arg (r));
		}
		else if (!Q_stricmp (word, "backfill"))
		{
			f->backfill = Color (Arg (r));
			f->filled = true;
		}
		else if (!Q_stricmp (word, "page"))
			Q_strlcpy (page, Arg (r), sizeof(page));
		else if (!Q_stricmp (word, "cpage"))
			Q_strlcpy (page, Cvar_VariableString ((char *)Arg (r)), sizeof(page));
		else if (!Q_stricmp (word, "cut"))
		{
			const char	*name = Arg (r);

			for (i=s->firstframe ; i<sm->numframes ; i++)
				if (!strcmp (sm->frames[i].name, name))
					parent = i;
		}
	}
	if (Peek (r) == '>')
		r->at[r->depth-1]++;

	p = &sm->frames[parent];
	f->x = p->fx + p->pad;
	f->y = p->fy + p->pad;
	w = w >= 1 ? w : p->fw - 2*p->pad + w;
	h = h >= 1 ? h : p->fh - 2*p->pad + h;
	if (p->fw <= 0 || p->fh <= 0)
		w = h = 0;
	if (ow || !oh)
	{
		p->fx += w;
		p->fw -= w;
	}
	if (!ow)
	{
		p->fy += h;
		p->fh -= h;
	}
	f->w = f->fw = w;
	f->h = f->fh = h;
	f->fx = f->x;
	f->fy = f->y;
	i = sm->numframes++;
	if (page[0])
		ParsePage (i, page);
}

/* The tags that are no widget. False: it is none that is known. */
static qboolean ParseTag (reader_t *r, int frame, const char *tag)
{
	mframe_t		*f = &sm->frames[frame];
	screen_t	*s = Top ();
	char		a[256], b[1024];

	if (!Q_stricmp ((char *)tag, "br") || !Q_stricmp ((char *)tag, "hbr"))
		Break (f, (tag[0] | 32) == 'h');
	else if (!Q_stricmp ((char *)tag, "normal") || !Q_stricmp ((char *)tag, "center") ||
			!Q_stricmp ((char *)tag, "left") || !Q_stricmp ((char *)tag, "right"))
	{
		f->align = (tag[0] | 32) == 'n' ? ALIGN_NORMAL : (tag[0] | 32) == 'c' ? ALIGN_CENTER :
			(tag[0] | 32) == 'l' ? ALIGN_LEFT : ALIGN_RIGHT;
		f->top = f->bottom = f->anchor;
	}
	else if (!Q_stricmp ((char *)tag, "font"))
	{
		while (Token (r, a, sizeof(a), false))
		{
			const char	*v = Arg (r);
			int			i;

			if (!Q_stricmp (a, "type"))
			{
				for (i=0 ; i<4 ; i++)
					if (!Q_stricmp ((char *)fonts[i].name, (char *)v))
						f->font = i;
			}
			else if (!Q_stricmp (a, "tint"))
				f->tint = Color (v);
			else if (!Q_stricmp (a, "atint"))
				f->atint = Color (v);
		}
	}
	else if (!Q_stricmp ((char *)tag, "tint"))
	{
		Q_strlcpy (a, Arg (r), sizeof(a));
		if (s->numtints < MAX_TINTS)
		{
			Q_strlcpy (s->tints[s->numtints].name, a, sizeof(s->tints[0].name));
			s->tints[s->numtints].color = (unsigned)strtoul (Arg (r), NULL, 0);
			s->numtints++;
		}
	}
	else if (!Q_stricmp ((char *)tag, "strings"))
		AddStrings (Arg (r));
	else if (!Q_stricmp ((char *)tag, "set") || !Q_stricmp ((char *)tag, "fset"))
	{
		Q_strlcpy (a, Arg (r), sizeof(a));
		Q_strlcpy (b, Arg (r), sizeof(b));
		/* ($: another's; there may be something after or before it) */
		if (strchr (b, '$'))
		{
			char	*d = strchr (b, '$'), whole[1024];

			*d = 0;
			Com_sprintf (whole, sizeof(whole), "%s%s", b, Cvar_VariableString (d + 1));
			Q_strlcpy (b, whole, sizeof(b));
		}
		if (a[0])
			Cvar_Set (a, b);
	}
	else if (!Q_stricmp ((char *)tag, "cbuf"))
		Cbuf_AddText ((char *)va ("%s\n", Arg (r)));
	else if (!Q_stricmp ((char *)tag, "timeout"))
	{
		s->timeout = (int)(Number (r)*1000);
		s->timecommand = Keep (Arg (r), -1);
	}
	else if (!Q_stricmp ((char *)tag, "autoscroll"))
		f->autoscroll = Number (r);
	else if (!Q_stricmp ((char *)tag, "cursor"))
		f->nocursor = Number (r) <= 0;
	else if (!Q_stricmp ((char *)tag, "tab"))
	{
		while (Token (r, a, sizeof(a), false))
			if (f->numtabs < 8)
				f->tabs[f->numtabs++] = atoi (a);
	}
	else if (!Q_stricmp ((char *)tag, "defaults"))
	{
		while (Token (r, a, sizeof(a), false))
		{
			if (!Q_stricmp (a, "border"))
			{
				f->defpad = (int)Number (r);
				f->defthick = (int)Number (r);
				f->defborder = Color (Arg (r));
			}
			else if (!Q_stricmp (a, "noborder"))
				f->defpad = f->defthick = 0;
			else if (!Q_stricmp (a, "tiptint"))
				s->tiptint = Color (Arg (r));
			else if (!Q_stricmp (a, "tipbtint"))
				s->tipback = Color (Arg (r));
			else
				Arg (r);
		}
	}
	else if (!Q_stricmp ((char *)tag, "backdrop"))
	{
		while (Token (r, a, sizeof(a), false))
		{
			if (!Q_stricmp (a, "bgcolor"))
				f->bgcolor = Color (Arg (r));
			else if (!Q_stricmp (a, "tile") || !Q_stricmp (a, "stretch") || !Q_stricmp (a, "center") ||
					!Q_stricmp (a, "left") || !Q_stricmp (a, "right"))
			{
				f->bgmode = a[0] | 32;
				f->bgpic = Pic (Arg (r));
			}
		}
	}
	else if (!Q_stricmp ((char *)tag, "bghoul") || !Q_stricmp ((char *)tag, "ghoul"))
	{
		ParseModel (r, frame, (tag[0] | 32) == 'b');
		return true;
	}
	else if (ParseKey (r, tag, &f->keys))
		;
	else if (strstr (tag, "include") || strstr (tag, "INCLUDE"))
	{
		qboolean	yes = true;
		const char	*name, *text;
		int			length = 0;

		a[0] = 0;
		if (!Q_stricmp ((char *)tag, "include"))
			Q_strlcpy (a, Arg (r), sizeof(a));
		else if (!Q_stricmp ((char *)tag, "einclude"))
		{
			Q_strlcpy (b, Arg (r), sizeof(b));
			Q_strlcpy (a, Arg (r), sizeof(a));
			yes = !Q_stricmp (Cvar_VariableString (b), a);
			Q_strlcpy (a, Arg (r), sizeof(a));
		}
		else if (!Q_stricmp ((char *)tag, "exinclude"))
		{
			yes = Cvar_VariableValue ((char *)Arg (r)) != 0;
			Q_strlcpy (a, Arg (r), sizeof(a));
			name = Arg (r);
			if (!yes)
				Q_strlcpy (a, name, sizeof(a));
			yes = true;
		}
		else if (!Q_stricmp ((char *)tag, "cinclude") || !Q_stricmp ((char *)tag, "cninclude"))
		{
			yes = (Cvar_VariableValue ((char *)Arg (r)) != 0) == ((tag[1] | 32) == 'i');
			Q_strlcpy (a, Arg (r), sizeof(a));
		}
		SkipTag (r);
		if (yes && a[0])
		{
			text = KeepFile (va ("menus/%s.rmf", a), sm->text, &sm->used, TEXT_ROOM, &length);
			Insert (r, text, length);
		}
		return true;
	}
	else
		return false;
	SkipTag (r);
	return true;
}

/* what is of the page itself: how large the screen of it is, and so on */
static void ParseStm (reader_t *r, int frame)
{
	screen_t	*s = Top ();
	mframe_t		*f = &sm->frames[frame];
	char		word[256];

	while (Token (r, word, sizeof(word), false))
	{
		if (!Q_stricmp (word, "resize"))
		{
			float	w = Number (r), h = Number (r);

			if (frame == s->firstframe)
			{
				s->popup = true;
				f->w = f->fw = w;
				f->h = f->fh = h;
				f->x = f->fx = (float)floor ((WIDE - w)/2);
				f->y = f->fy = (float)floor ((HIGH - h)/2);
			}
		}
		else if (!Q_stricmp (word, "nopush"))
			s->nopush = true;
		else if (!Q_stricmp (word, "global"))
			f->global = true;
		else if (!Q_stricmp (word, "command"))
		{
			/* (the server's answer is to be there as the page is read) */
			const char	*c = Arg (r);

			if (Com_ServerState () && (!strcmp (c, "updateinven") || !strcmp (c, "getgamestats") || !strcmp (c, "savesleft")))
				Cmd_ExecuteString (va ("sv %s", c));
		}
	}
	if (Peek (r) == '>')
		r->at[r->depth-1]++;
}

static void ParsePage (int frame, const char *name)
{
	static const struct { const char *tag; widgettype_t type; } tags[] = {
		{ "text", W_TEXT }, { "ctext", W_CTEXT }, { "list", W_LIST }, { "slider", W_SLIDER }, { "input", W_INPUT },
		{ "image", W_IMAGE }, { "hbar", W_HBAR }, { "vbar", W_VBAR }, { "ticker", W_TICKER }, { "hr", W_HR },
		{ "blank", W_BLANK }, { "selection", W_SELECTION }, { "loadbox", W_LOADBOX }
	};
	mframe_t		*f = &sm->frames[frame];
	reader_t	r;
	const char	*text, *end;
	char		word[1024], tag[64];
	int			i;

	f->page = true;
	f->tint = f->atint = 0xffffffff;
	f->font = 0;

	text = KeepFile (va ("menus/%s.rmf", name), sm->text, &sm->used, TEXT_ROOM, NULL);
	text = text ? strstr (text, "<stm") : NULL;
	end = text ? strstr (text, "</stm") : NULL;
	if (!end)
		return;
	memset (&r, 0, sizeof(r));
	Insert (&r, text + 4, (int)(end - text) - 4);
	ParseStm (&r, frame);

	while (Peek (&r) >= 0)
	{
		if (Token (&r, word, sizeof(word), true))
		{
			AddText (frame, word);
			continue;
		}
		if (word[0] != '<')
			continue;
		if (!Token (&r, tag, sizeof(tag), false))
			continue;
		if (!Q_stricmp (tag, "frame"))
		{
			ParseFrame (&r);
			continue;
		}
		for (i=0 ; i<(int)(sizeof(tags)/sizeof(tags[0])) ; i++)
			if (!Q_stricmp ((char *)tags[i].tag, tag))
				break;
		if (i < (int)(sizeof(tags)/sizeof(tags[0])))
			ParseWidget (&r, frame, tags[i].type);
		else if (!ParseTag (&r, frame, tag))
			SkipTag (&r);
	}
}

static qboolean PageThere (const char *name)
{
	return strlen (name) < 40 && FS_LoadFile ((char *)va ("menus/%s.rmf", name), NULL) > 0;
}

/* one that says how large it is stands before what is there already */
static qboolean PopsUp (const char *name)
{
	char		*data = NULL;
	const char	*at, *resize;
	int			length = FS_LoadFile ((char *)va ("menus/%s.rmf", name), (void **)&data);
	qboolean	yes = false;

	if (!data)
		return false;
	if (length > 0)
	{
		data[length-1] = 0;
		at = strstr (data, "<stm");
		resize = at ? strstr (at, "resize") : NULL;
		yes = resize && resize < at + strcspn (at, ">");
	}
	FS_FreeFile (data);
	return yes;
}

static void Drop (void)
{
	screen_t	*s = Top ();

	sm->numwidgets = s->firstwidget;
	sm->numframes = s->firstframe;
	sm->nummodels = s->firstmodel;
	sm->numkeys = s->firstkey;
	sm->used = s->text;
	sm->numscreens--;
	hovered = -1;
}

static void Shut (void)
{
	if (sm)
		Z_Free (sm);
	sm = NULL;
	stackdepth = 0;
	forced = outfitted = false;
	hovered = -1;
	menu_cursor_in_field = false;
}

static qboolean OpenPage (const char *name)
{
	screen_t	*s;
	mframe_t		*f;
	int			i, k;

	if (!sm)
	{
		sm = Z_Malloc (sizeof(*sm));
		for (i=0 ; i<4 ; i++)
		{
			byte	*data = NULL;
			int		n = FS_LoadFile ((char *)va ("pics/menus/fonts/%s.fnt", fonts[i].file), (void **)&data);

			for (k=0 ; data && k<224 && k<n/(int)sizeof(glyph_t) ; k++)
			{
				glyph_t	*g = &sm->glyphs[i][k];

				memcpy (g, data + k*sizeof(glyph_t), sizeof(glyph_t));
				g->s0 = LittleFloat (g->s0);
				g->t0 = LittleFloat (g->t0);
				g->s1 = LittleFloat (g->s1);
				g->t1 = LittleFloat (g->t1);
				g->width = LittleLong (g->width);
				g->height = LittleLong (g->height);
				g->baseline = LittleLong (g->baseline);
				if (g->width < 0 || g->width > 256 || g->height < 0 || g->height > 256)
					memset (g, 0, sizeof(*g));
			}
			if (data)
				FS_FreeFile (data);
			sm->fontpic[i] = Pic (va ("fonts/%s", fonts[i].file));
		}
		S_RegisterSound ("menu/small/select.wav");
		S_RegisterSound ("menu/small/invalid.wav");
		S_RegisterSound ("menu/small/hilite.wav");
	}
	if (sm->numscreens == MAX_SCREENS)
		return false;
	s = &sm->screens[sm->numscreens++];
	memset (s, 0, sizeof(*s));
	Q_strlcpy (s->name, name, sizeof(s->name));
	s->firstwidget = sm->numwidgets;
	s->firstframe = sm->numframes;
	s->firstmodel = sm->nummodels;
	s->firstkey = sm->numkeys;
	s->text = sm->used;
	s->opened = cls.realtime;
	s->tiptint = 0xff000000;
	s->tipback = 0xffffa0a0;
	f = &sm->frames[sm->numframes++];
	memset (f, 0, sizeof(*f));
	f->bgpic = f->keys = f->vbar = f->model = f->bgmodel = -1;
	Q_strlcpy (f->name, "default", sizeof(f->name));
	f->w = f->fw = WIDE;
	f->h = f->fh = HIGH;
	Create_Savestrings ();
	ParsePage (sm->numframes - 1, name);
	hovered = -1;
	return true;
}

static void Reopen (const char *name)
{
	while (sm && sm->numscreens)
		Drop ();
	if (sm)
	{
		/* (what is only of the last one) */
		sm->numpacks = sm->packused = 0;
		sm->numpics = 4;
	}
	OpenPage (name);
}

/* ------------------------------------------------------------------- open */

/* Those the core has itself. */
static qboolean Core (const char *name)
{
	static const char *const	options[] = { "keys", "misc", "joystick", "options", "video", "audio", "lock",
		"gfxinfo", "scale", NULL };
	static const char *const	network[] = { "player2", "player", "join", "start", "servers", "motd", "chat", NULL };
	int		i;

	for (i=0 ; options[i] ; i++)
		if (!strcmp (options[i], name))
		{
			M_Menu_Options_f ();
			return true;
		}
	for (i=0 ; network[i] ; i++)
		if (!strcmp (network[i], name))
		{
			M_Menu_Multiplayer_f ();
			return true;
		}
	return false;
}

qboolean SofMenu_There (void)
{
	return Cvar_VariableValue ("sof") && PageThere ("main");
}

qboolean SofMenu_Up (void)
{
	return sm != NULL && cls.key_dest == key_menu && M_IsUp (SofMenu_Draw);
}

void SofMenu_Open (const char *name)
{
	char	page[MAX_QPATH];
	int		i;

	Q_strlcpy (page, name, sizeof(page));
	for (i=0 ; page[i] ; i++)
		page[i] = (char)tolower ((byte)page[i]);
	if (Core (page))
		return;
	if (!PageThere (page))
	{
		S_StartLocalSound ("menu/small/invalid.wav");
		return;
	}
	if (!sm)
	{
		stackdepth = 0;
		pointer_x = WIDE/2;
		pointer_y = HIGH/2;
	}
	if (!strcmp (page, "outfit"))
		outfitted = true;
	for (i=0 ; i<stackdepth ; i++)
		if (!strcmp (stack[i], page))
			break;
	if (i == MAX_STACK)
	{
		memmove (stack[0], stack[1], sizeof(stack) - sizeof(stack[0]));
		i--;
	}
	stackdepth = i;
	Q_strlcpy (stack[stackdepth++], page, sizeof(stack[0]));
	/* (one that is the whole of the screen has nothing kept below it) */
	if (PopsUp (page))
	{
		if (!OpenPage (page))
			return;
	}
	else
		Reopen (page);
	if (Top ()->nopush)
		stackdepth--;
	if (!M_IsUp (SofMenu_Draw))
		M_PushMenu (SofMenu_Draw, SofMenu_Key);
}

static void Close (void)
{
	Shut ();
	M_ForceMenuOff ();
}

/* back to the one before */
static void Back (qboolean always)
{
	if (!sm)
		return;
	if (sm->numscreens > 1)
	{
		Drop ();
		if (stackdepth)
			stackdepth--;
		return;
	}
	if (stackdepth > 1)
	{
		stackdepth--;
		Reopen (stack[stackdepth-1]);
		return;
	}
	if (!always && (forced || cls.state != ca_active || cl.frame.playerstate.stats[STAT_HEALTH] <= 0))
	{
		S_StartLocalSound ("menu/small/invalid.wav");
		return;
	}
	Close ();
}

static void Menu_f (void)
{
	if (Cmd_Argc () < 2)
		return;
	/* (what there is to do is the game's to say, if there is no page of it,
	 * and who is ahead) */
	if (!strcmp (Cmd_Argv (1), "objectives") && (!SofMenu_There () || !PageThere ("objectives") ||
			Cvar_VariableValue ("deathmatch")))
	{
		Cbuf_AddText ("cmd help\n");
		return;
	}
	SofMenu_Open (Cmd_Argv (1));
	if (sm && !strcmp (Cmd_Argv (0), "intermission"))
		forced = true;
}

static void Popmenu_f (void) { Back (false); }
static void Killmenu_f (void) { Back (true); }

static void Menuoff_f (void)
{
	if (sm)
		Close ();
}

static void Return_f (void)
{
	if (sm && !forced && cls.state == ca_active && cl.frame.playerstate.stats[STAT_HEALTH] > 0)
		Close ();
	else
		S_StartLocalSound ("menu/small/invalid.wav");
}

static void Select_f (void)
{
	char	pic[64], ammo[32], name[32], more[64], none[32];
	int		amount, cells, category = 0, i, count, room;

	Q_strlcpy (name, Cmd_Argv (1), sizeof(name));
	for (i=0 ; kit_items[i] ; i++)
		if (!strcmp (kit_items[i], name))
			category = 1;
	if (!sm || !ItemInfo (name, pic, sizeof(pic), &amount, ammo, &cells))
		return;
	for (i=0, room=0 ; i<sm->numwidgets ; i++)
		if (sm->widgets[i].type == W_SELECTION && sm->widgets[i].category == category && sm->widgets[i].pic >= 0)
			room = (int)(sm->widgets[i].w/sm->pics[sm->widgets[i].pic].width);
	if (Cvar_VariableValue (name) || CellsUsed (category) + cells > room)
	{
		S_StartLocalSound ("menu/small/invalid.wav");
		return;
	}
	Cvar_Set (name, va ("%i", amount));
	if (Q_stricmp (ammo, "none") && !Cvar_VariableValue (ammo) && ItemInfo (ammo, more, sizeof(more), &count, none, &cells))
		Cvar_Set (ammo, va ("%i", count));
}

/* (menus/newgame.cfg says what one starts with, and where) */
static void Freshgame_f (void)
{
	static const char *const	counts[] = { "stat_guyskilled_base", "stat_friendlieskilled_base",
		"stat_headshots_base", "stat_throatshots_base", "stat_nutshots_base", "stat_gibs_base",
		"stat_savesused_base", "stat_cashearned_base", "stat_playedtime_base" };
	int		i;

	Menuoff_f ();
	for (i=0 ; i<(int)(sizeof(counts)/sizeof(counts[0])) ; i++)
		Cvar_ForceSet ((char *)counts[i], "0");
	Cvar_Set ("sof_outfit", "1");
	Cbuf_AddText ("exec menus/newgame.cfg\n");
}

static void Newsave_f (void)
{
	int		i;

	Create_Savestrings ();
	for (i=1 ; i<15 && m_savevalid[i] ; i++)
		;
	Cbuf_AddText ((char *)va ("save save%i\n", i < 15 ? i : 14));
}

/* Four of them, one after the other; and the last there is, or where the
 * level was come into. (The game's own keys have these.) */
#define QUICKSAVES 4

static void Quicksave_f (void)
{
	int		i = ((int)Cvar_VariableValue ("sv_quicksave_index") + 1) & (QUICKSAVES - 1);

	if (!Com_ServerState ())
		return;
	/* (it is the last there is once it is saved: SV_Savegame_f) */
	Cmd_ExecuteString (va ("save quick%i", i));
}

static void Quickload_f (void)
{
	char	name[MAX_OSPATH];
	int		i = (int)Cvar_VariableValue ("sv_quicksave_index"), k;
	RFILE	*f;

	for (k=0 ; k<QUICKSAVES ; k++, i--)
	{
		Com_sprintf (name, sizeof(name), "%s/save/quick%i/server.ssv", g_save_dir[0] ? g_save_dir : FS_Gamedir (), i & (QUICKSAVES - 1));
		f = rfopen (name, "rb");
		if (f)
		{
			rfclose (f);
			Cbuf_AddText ((char *)va ("load quick%i\n", i & (QUICKSAVES - 1)));
			return;
		}
	}
	Cbuf_AddText ("load save0\n");
}

static void Wipe_f (void)
{
	int		i = atoi (Cmd_Argv (1) + (strncmp (Cmd_Argv (1), "save", 4) ? 0 : 4));

	/* (not the one the game makes itself) */
	if (sm && !strncmp (Cmd_Argv (1), "save", 4) && i > 0 && i < 15)
	{
		SV_WipeSavegame (va ("save%i", i));
		Create_Savestrings ();
	}
}

/* what a page says may be another now */
static void Refresh_f (void)
{
	char	page[MAX_QPATH];

	if (!sm || sm->numscreens != 1)
		return;
	Q_strlcpy (page, Top ()->name, sizeof(page));
	Reopen (page);
}

/* (what of it the game is asked for) */
static void Forward_f (void)
{
	if (Com_ServerState ())
		Cmd_ExecuteString (va ("sv %s", Cmd_Argv (0)));
}

static void Nothing_f (void)
{
}

void SofMenu_Init (void)
{
	/* (another game may have an alias of such a name) */
	if (!Cvar_VariableValue ("sof"))
		return;
	Cvar_Get ("sp_language", "0", 0);
	Cmd_AddCommand ("menu", Menu_f);
	Cmd_AddCommand ("intermission", Menu_f);
	Cmd_AddCommand ("popmenu", Popmenu_f);
	Cmd_AddCommand ("killmenu", Killmenu_f);
	Cmd_AddCommand ("menuoff", Menuoff_f);
	Cmd_AddCommand ("return", Return_f);
	Cmd_AddCommand ("select", Select_f);
	Cmd_AddCommand ("freshgame", Freshgame_f);
	Cmd_AddCommand ("newsave", Newsave_f);
	Cmd_AddCommand ("wipe", Wipe_f);
	Cvar_Get ("sv_quicksave_index", "0", CVAR_ARCHIVE);
	Cmd_AddCommand ("quicksave", Quicksave_f);
	Cmd_AddCommand ("quickload", Quickload_f);
	Cmd_AddCommand ("refresh", Refresh_f);
	Cmd_AddCommand ("updateinvfinal", Forward_f);
	Cmd_AddCommand ("turnoffmissionmsg", Nothing_f);
}

/* A level has been read: what it has no use for is thrown away, and no menu
 * is before it. */
void SofMenu_NewLevel (void)
{
	if (sm)
		Close ();
}

/* No menu is up any more, however that came. */
void SofMenu_Forget (void)
{
	Shut ();
}

/* -------------------------------------------------------------- on screen */

/* where a widget is on the screen, its border and all */
static void WhereIs (const widget_t *w, float *x, float *y)
{
	const mframe_t	*f = &sm->frames[w->frame];

	if (w->bolt >= 0)
	{
		const mmodel_t	*m = &sm->models[w->bolt];
		float			at[4][3], p[3];
		int				i;

		Ghoul_NodeMatrix (m->g, &m->g->nodes[w->node], m->now < 0 ? 0 : m->now, at);
		for (i=0 ; i<3 ; i++)
			p[i] = at[3][0]*m->m[0][i] + at[3][1]*m->m[1][i] + at[3][2]*m->m[2][i] + m->m[3][i];
		*x = p[0] + w->xoff;
		*y = p[1] + w->yoff;
		return;
	}
	*x = f->fx + f->pad + w->x;
	*y = f->fy + f->pad + w->y - (w->type == W_VBAR ? 0 : f->scroll);
}

static float MaxScroll (const mframe_t *f)
{
	float	most = f->high - (f->fh - 2*f->pad);

	return most > 0 ? most : 0;
}

static void Scroll (mframe_t *f, float by)
{
	f->scroll += by;
	f->scroll = f->scroll > MaxScroll (f) ? MaxScroll (f) : f->scroll;
	f->scroll = f->scroll < 0 ? 0 : f->scroll;
}

static void ClipTo (const mframe_t *f, qboolean page, qboolean popup)
{
	if (f->global)
	{
		clip[0] = (float)-view_x/view_k;
		clip[1] = (float)-view_y/view_k;
		clip[2] = WIDE + view_x/view_k;
		clip[3] = HIGH + view_y/view_k;
		return;
	}
	clip[0] = f->fx + (page ? f->pad : 0);
	clip[1] = f->fy + (page ? f->pad : 0);
	clip[2] = f->fx + f->fw - (page ? f->pad : 0);
	clip[3] = f->fy + f->fh - (page ? f->pad : 0);
	/* (one that goes to the edge goes to the picture's) */
	if (!page && !popup)
	{
		if (clip[0] <= 0) clip[0] = -view_x/view_k;
		if (clip[1] <= 0) clip[1] = -view_y/view_k;
		if (clip[2] >= WIDE) clip[2] = WIDE + view_x/view_k;
		if (clip[3] >= HIGH) clip[3] = HIGH + view_y/view_k;
	}
}

static void DrawBackdrop (const mframe_t *f)
{
	float	x, y, w, h;

	if (f->bgcolor)
		Fill (clip[0], clip[1], clip[2] - clip[0], clip[3] - clip[1], f->bgcolor);
	if (f->bgpic < 0)
		return;
	w = (float)sm->pics[f->bgpic].width;
	h = (float)sm->pics[f->bgpic].height;
	switch (f->bgmode)
	{
	case 't':
		for (y=(float)floor (clip[1]/h)*h ; y<clip[3] ; y+=h)
			for (x=(float)floor (clip[0]/w)*w ; x<clip[2] ; x+=w)
				Picture (f->bgpic, x, y, w, h, 0xffffffff);
		break;
	case 's':
		Picture (f->bgpic, f->fx, f->fy, f->fw, f->fh, 0xffffffff);
		break;
	default:
		Picture (f->bgpic, f->fx + (f->fw - w)/2, f->fy + (f->fh - h)/2, w, h, 0xffffffff);
		break;
	}
}

static float SliderAt (const widget_t *w)
{
	float	v = Cvar_VariableValue ((char *)w->cvar);

	v = v < w->lo ? w->lo : v > w->hi ? w->hi : v;
	return (v - w->lo)/(w->hi - w->lo);
}

static void DrawWidget (int i, qboolean hover)
{
	widget_t	*w = &sm->widgets[i];
	mframe_t		*f = &sm->frames[w->frame];
	unsigned	color = hover && w->active ? w->atint : w->tint;
	float		x, y, wide = w->w - 2*w->pad, high = w->h - 2*w->pad, saved[4];
	const char	*value;

	WhereIs (w, &x, &y);
	if (w->type == W_CTEXT)
	{
		/* (it may say something longer now) */
		float	was = w->w;

		value = Cvar_VariableString ((char *)w->cvar);
		if (w->hidden && !value[0])
			return;
		wide = (float)(TextWidth (value, w->font) + TextWidth (w->atext ? w->atext : "", w->font));
		w->w = wide + 2*w->pad;
		if (w->align == ALIGN_CENTER)
			x += (float)floor ((was - w->w)/2), w->bolt >= 0 ? (w->xoff += (float)floor ((was - w->w)/2)) :
				(w->x += (float)floor ((was - w->w)/2));
	}
	if (w->bolt < 0 && (y > clip[3] || y + w->h < clip[1]))
		return;
	if (w->thick)
		Outline (x, y, w->w, w->h, w->thick, w->border);
	x += w->pad;
	y += w->pad;

	switch (w->type)
	{
	case W_TEXT:
		if (hover && w->btint)
			Fill (x, y, wide, high, w->btint);
		Text (w->text, x, y, w->font, color);
		break;
	case W_CTEXT:
	case W_LIST:
		value = w->type == W_LIST ? w->labels[ListIndex (w)] : Cvar_VariableString ((char *)w->cvar);
		if (w->type == W_LIST && w->align == ALIGN_CENTER)
			x += (float)floor ((wide - TextWidth (value, w->font) - TextWidth (w->atext ? w->atext : "", w->font))/2);
		if (w->atext)
			x = Text (w->atext, x, y, w->font, w->noshade ? color : Shade (color));
		Text (value, x, y, w->font, color);
		break;
	case W_INPUT:
		value = Cvar_VariableString ((char *)(w->cvar ? w->cvar : ""));
		x = Text (value, x, y, w->font, w->tint);
		if ((cls.realtime % 500) > 250)
			Text ("_", x, y, w->font, w->tint);
		break;
	case W_SLIDER:
	{
		const float	bw = (float)sm->pics[w->pic].width, bh = (float)sm->pics[w->pic].height;
		const float	kw = (float)sm->pics[w->pic2].width, kh = (float)sm->pics[w->pic2].height;
		const float	cw = (float)sm->pics[w->category].width, ch = (float)sm->pics[w->category].height;

		Picture (w->category, x, y, cw, ch, color);
		Picture (w->pic, x + cw, y, bw, bh, color);
		Quad (w->category, x + cw + bw, y, cw, ch, 1, 0, 0, 1, color);
		Picture (w->pic2, (float)floor (SliderAt (w)*(bw - kw - 2) + cw + x) + 1, y + (float)floor ((bh - kh)/2), kw, kh, color);
		break;
	}
	case W_IMAGE:
	{
		int		pic = hover && w->active ? w->pic2 : w->pic;

		if (w->setimage)
		{
			value = Cvar_VariableString ((char *)w->setimage);
			pic = value[0] ? Pic (value) : w->pic;
		}
		Picture (pic < 0 ? w->pic : pic, x, y, wide, high, color);
		if (w->words)
			Text (w->words, x + w->wordsx, y + w->wordsy, w->font, f->tint);
		if (w->wordscvar)
			Text (Cvar_VariableString ((char *)w->wordscvar), x + w->wordsx, y + w->wordsy, w->font, f->tint);
		break;
	}
	case W_HBAR:
	{
		float	v = w->cvar ? Cvar_VariableValue ((char *)w->cvar) : 0, fw = (float)sm->pics[w->pic2].width;
		int		k;

		v = v < 0 ? 0 : v > 1 ? 1 : v;
		if (w->hidden && !v)
			break;
		for (k=0 ; k<(int)(wide*v/fw) ; k++)
			Picture (w->pic2, x + k*fw, y, fw, (float)sm->pics[w->pic2].height, 0xffffffff);
		Picture (w->pic, x, y, wide, high, 0xffffffff);
		break;
	}
	case W_VBAR:
	{
		float	eh = w->pic2 >= 0 ? (float)sm->pics[w->pic2].height : 0, room = high - 2*eh;
		float	length = (high - 6)*room/(f->high > high ? f->high : high);

		Picture (w->pic2, x, y, 16, eh, w->tint);
		Quad (w->pic2, x, y + high - eh, 16, eh, 0, 1, 1, 0, w->tint);
		Picture (w->pic, x, y + eh, 16, room, w->tint);
		if (MaxScroll (f) > 0)
			Fill (x + 3, y + eh + 2 + f->scroll*(room - 2)/f->high, 10, length > room - 4 ? room - 4 : length, w->tint);
		break;
	}
	case W_TICKER:
	{
		int		all = TextWidth (w->text, w->font) + (int)wide;
		int		p = (int)((((cls.realtime - Top ()->opened)/1000.0f) - w->delay)*w->speed*10);

		memcpy (saved, clip, sizeof(clip));
		clip[0] = x > clip[0] ? x : clip[0];
		clip[2] = x + wide < clip[2] ? x + wide : clip[2];
		Text (w->text, x - (all ? p % all : 0) + wide, y, w->font, w->tint);
		memcpy (clip, saved, sizeof(clip));
		break;
	}
	case W_HR:
		Fill (x + (float)floor ((wide - w->length)/2), y + high/2, (float)w->length, (float)w->line, w->tint);
		break;
	case W_SELECTION:
	{
		const char *const	*list = w->category ? kit_items : kit_weapons;
		float				cw = w->pic >= 0 ? (float)sm->pics[w->pic].width : 64, end = x + wide;

		for ( ; *list ; list++)
		{
			char	pic[64], ammo[32];
			int		amount, cells, p;

			if (!Cvar_VariableValue ((char *)*list) || !ItemInfo (*list, pic, sizeof(pic), &amount, ammo, &cells))
				continue;
			p = Pic (pic);
			if (p >= 0)
				Picture (p, x + (float)floor ((cells*cw - sm->pics[p].width)/2), y, (float)sm->pics[p].width, (float)sm->pics[p].height, w->tint);
			if (w->category && Cvar_VariableValue ((char *)*list) > 1)
				Text (Cvar_VariableString ((char *)*list), x, y, 2, w->dtint);
			if (ammo[0] && Cvar_VariableValue (ammo))
				Text (Cvar_VariableString (ammo), x, y + 40, 2, w->ctint);
			x += cells*cw;
		}
		for ( ; x + cw <= end + 1 ; x += cw)
			Picture (w->pic, x, y, cw, high, w->tint);
		break;
	}
	case W_LOADBOX:
	{
		int		k, row = high > 0 ? (int)((pointer_y - y)/(high/15)) : 0;

		for (k=0 ; k<15 ; k++)
			Text (m_savevalid[k] ? m_savestrings[k] : "-", x, y + k*(high/15), w->font, hover && k == row ? w->atint : w->tint);
		break;
	}
	default:
		break;
	}
}

/* what is under the pointer that does something: the last of them */
static int Under (void)
{
	const screen_t	*s = Top ();
	int				i;

	for (i=sm->numwidgets-1 ; i>=s->firstwidget ; i--)
	{
		const widget_t	*w = &sm->widgets[i];
		const mframe_t	*f = &sm->frames[w->frame];
		float			x, y;

		if (!w->active)
			continue;
		if (!f->global && (pointer_x < f->fx + f->pad || pointer_x >= f->fx + f->fw - f->pad ||
				pointer_y < f->fy + f->pad || pointer_y >= f->fy + f->fh - f->pad))
			continue;
		WhereIs (w, &x, &y);
		if (pointer_x >= x && pointer_x < x + w->w && pointer_y >= y && pointer_y < y + w->h)
			return i;
	}
	return -1;
}

/* a slider or the bar, where the pointer has it */
static void Drag (void)
{
	widget_t	*w;
	float		x, y;

	if (hovered < 0 || !holding)
		return;
	w = &sm->widgets[hovered];
	WhereIs (w, &x, &y);
	if (w->type == W_SLIDER)
	{
		float	bw = (float)sm->pics[w->pic].width, kw = (float)sm->pics[w->pic2].width;
		float	p = pointer_x - x - w->pad - kw/2 - sm->pics[w->category].width;

		p = p < 0 ? 0 : p > bw - kw ? bw - kw : p;
		Cvar_SetValue ((char *)w->cvar, w->lo + (w->hi - w->lo)*p/(bw - kw));
	}
	else if (w->type == W_VBAR)
	{
		mframe_t	*f = &sm->frames[w->frame];

		f->scroll = (pointer_y - y)/w->h*f->high - w->h/2;
		Scroll (f, 0);
	}
}

static void DrawScreen (int n)
{
	screen_t	*s = &sm->screens[n];
	int			lastframe = n + 1 < sm->numscreens ? sm->screens[n+1].firstframe : sm->numframes;
	int			lastwidget = n + 1 < sm->numscreens ? sm->screens[n+1].firstwidget : sm->numwidgets;
	int			lastmodel = n + 1 < sm->numscreens ? sm->screens[n+1].firstmodel : sm->nummodels;
	int			i, k;

	for (i=s->firstframe ; i<lastframe ; i++)
	{
		mframe_t		*f = &sm->frames[i];
		qboolean	any = false;

		if (f->autoscroll && MaxScroll (f) > 0)
			f->scroll = (float)fmod ((cls.realtime - s->opened)/1000.0f*f->autoscroll*10, MaxScroll (f));
		ClipTo (f, false, s->popup);
		if (f->filled && f->backfill && f->w > 0)
		{
			float	was[4];

			memcpy (was, clip, sizeof(was));
			clip[0] = f->x, clip[1] = f->y, clip[2] = f->x + f->w, clip[3] = f->y + f->h;
			Fill (f->x, f->y, f->w, f->h, f->backfill);
			memcpy (clip, was, sizeof(was));
		}
		if (f->page)
			DrawBackdrop (f);
		for (k=s->firstmodel ; k<lastmodel ; k++)
			if (sm->models[k].frame == i)
			{
				if (!any)
					Flush ();
				any = true;
				StandModel (k);
				DrawModel (k);
			}
		if (any)
			Flush ();
		if (f->page)
		{
			ClipTo (f, !f->global, s->popup);
			for (k=s->firstwidget ; k<lastwidget ; k++)
				if (sm->widgets[k].frame == i)
					DrawWidget (k, k == hovered && n == sm->numscreens - 1);
		}
		if (f->thick)
		{
			clip[0] = f->x, clip[1] = f->y, clip[2] = f->x + f->w, clip[3] = f->y + f->h;
			Outline (f->x, f->y, f->w, f->h, f->thick, f->border);
		}
	}
}

static void DrawTip (void)
{
	const screen_t	*s = Top ();
	const char		*tip = hovered >= 0 ? sm->widgets[hovered].tip : NULL;
	int				t = cls.realtime - hovered_since;
	float			x, y, w, h;

	if (!tip || t < 400 || t > 6000)
		return;
	WhereIs (&sm->widgets[hovered], &x, &y);
	w = (float)(TextWidth (tip, 0) + 4);
	h = (float)(fonts[0].high + 4);
	x = pointer_x + w > WIDE ? WIDE - w : pointer_x;
	y += sm->widgets[hovered].h;
	y = y + h > HIGH ? HIGH - h : y;
	Fill (x - 2, y - 2, w, h, s->tipback);
	Text (tip, x, y, 0, s->tiptint);
}

static void SofMenu_Draw (void)
{
	screen_t	*s;
	int			i, was;
	qboolean	nocursor = false;

	if (!sm || !sm->numscreens)
		return;
	view_k = viddef.width*HIGH > viddef.height*WIDE ? (float)viddef.height/HIGH : (float)viddef.width/WIDE;
	view_x = (viddef.width - WIDE*view_k)/2;
	view_y = (viddef.height - HIGH*view_k)/2;

	s = Top ();
	Drag ();
	was = hovered;
	if (!holding)
		hovered = Under ();
	if (hovered != was)
		hovered_since = cls.realtime;
	menu_cursor_in_field = hovered >= 0 && sm->widgets[hovered].type == W_INPUT;

	for (i=0 ; i<sm->numscreens ; i++)
		DrawScreen (i);
	for (i=s->firstframe ; i<sm->numframes ; i++)
		nocursor |= sm->frames[i].nocursor;
	clip[0] = -view_x/view_k, clip[1] = -view_y/view_k, clip[2] = WIDE + view_x/view_k, clip[3] = HIGH + view_y/view_k;
	DrawTip ();
	if (!nocursor)
		Picture (Pic ("cursor/cursor"), pointer_x - 16, pointer_y - 16, 32, 32, 0xffffffff);
	Flush ();

	if (s->timecommand && cls.realtime - s->opened >= s->timeout)
	{
		Run (s->timecommand);
		s->timecommand = NULL;
	}
}

/* ------------------------------------------------------------------- keys */

static void Run (const char *command)
{
	char	line[512];
	const char	*at = command;

	/* (its files of commands are named without what they end in) */
	line[0] = 0;
	while (*at)
	{
		char	one[256];
		int		n = (int)strcspn (at, ";");

		Com_sprintf (one, sizeof(one), "%.*s", n > 240 ? 240 : n, at);
		at += n + (at[n] == ';');
		if (!strncmp (one, "exec menus/", 11) && !strstr (one, ".cfg"))
			Q_strlcat (one, ".cfg", sizeof(one));
		/* (another level is under no menu) */
		if (!strncmp (one, "gamemap ", 8))
			Q_strlcat (line, outfitted ? "set sof_outfit 1\nmenuoff\n" : "menuoff\n", sizeof(line));
		Q_strlcat (line, one, sizeof(line));
		Q_strlcat (line, "\n", sizeof(line));
	}
	Cbuf_AddText (line);
}

/* the first of a list of keys that this one is */
static qboolean RunKeys (int first, const char *name, int key)
{
	int		i, found = -1;

	for (i=first ; i>=0 ; i=sm->keys[i].next)
	{
		const mkey_t	*k = &sm->keys[i];

		if (k->bound)
		{
			if ((key >= 0 && key < 256 && keybindings[key] && !Q_stricmp (keybindings[key], (char *)k->key)) ||
				(!strcmp (name, "mouse1") && !strcmp (k->key, "+attack")))
				found = i;
		}
		else if (!Q_stricmp ((char *)k->key, (char *)name) || !Q_stricmp ((char *)k->key, "any"))
			found = i;
	}
	if (found < 0)
		return false;
	S_StartLocalSound ("menu/small/select.wav");
	Run (sm->keys[found].cvar && Cvar_VariableValue ((char *)sm->keys[found].cvar) ? sm->keys[found].other :
			sm->keys[found].command);
	return true;
}

/* The pad's way about: to the nearest one that way that does something; in
 * that frame alone, or (-1) any. */
static qboolean Step (int dx, int dy, int frame)
{
	const screen_t	*s = Top ();
	int				i, best = -1;
	float			least = 0, bx = 0, by = 0;

	for (i=s->firstwidget ; i<sm->numwidgets ; i++)
	{
		const widget_t	*w = &sm->widgets[i];
		const mframe_t	*f = &sm->frames[w->frame];
		float			x, y, along, across, d;

		if (!w->active || w->type == W_VBAR || i == hovered || (frame >= 0 && w->frame != frame))
			continue;
		WhereIs (w, &x, &y);
		x += w->w/2;
		y += w->h/2;
		if (!f->global && (y < f->fy + f->pad || y > f->fy + f->fh - f->pad))
			continue;
		along = (x - pointer_x)*dx + (y - pointer_y)*dy;
		across = (float)fabs ((x - pointer_x)*dy + (y - pointer_y)*dx);
		if (along < 2)
			continue;
		d = along + across*2;
		if (best < 0 || d < least)
		{
			best = i;
			least = d;
			bx = x;
			by = y;
		}
	}
	if (best < 0)
		return false;
	pointer_x = bx;
	pointer_y = by;
	return true;
}

/* the page that can be read on */
static mframe_t *Longest (void)
{
	int		i;

	for (i=Top ()->firstframe ; i<sm->numframes ; i++)
		if (sm->frames[i].page && MaxScroll (&sm->frames[i]) > 0 &&
			pointer_x >= sm->frames[i].fx && pointer_x < sm->frames[i].fx + sm->frames[i].fw)
			return &sm->frames[i];
	for (i=Top ()->firstframe ; i<sm->numframes ; i++)
		if (sm->frames[i].page && MaxScroll (&sm->frames[i]) > 0)
			return &sm->frames[i];
	return NULL;
}

static const char *Pressed (qboolean second, int key)
{
	const char	*name = second ? "mouse2" : "mouse1";
	widget_t	*w = hovered >= 0 && hovered < sm->numwidgets ? &sm->widgets[hovered] : NULL;
	float		x, y;
	int			i;

	if (w)
	{
		WhereIs (w, &x, &y);
		switch (w->type)
		{
		case W_LIST:
			i = ListIndex (w) + (second ? w->numlabels - 1 : 1);
			ListApply (w, i % w->numlabels);
			RunKeys (w->keys, name, key);
			return "menu/small/select.wav";
		case W_SLIDER:
		case W_VBAR:
			holding = key == K_MOUSE1;
			return NULL;
		case W_LOADBOX:
			i = (int)((pointer_y - y)/(w->h/15));
			i = i < 0 ? 0 : i > 14 ? 14 : i;
			if (w->cvar)
				Cvar_Set ((char *)w->cvar, va ("save%i", i));
			/* (there is nothing to load there, and nothing to write over) */
			if (!m_savevalid[i] && strcmp (Top ()->name, "save"))
				return "menu/small/invalid.wav";
			RunKeys (w->keys, name, key);
			return NULL;
		case W_SELECTION:
		{
			const char *const	*list = w->category ? kit_items : kit_weapons;
			float				cw = w->pic >= 0 ? (float)sm->pics[w->pic].width : 64;
			int					cell = (int)((pointer_x - x)/cw), at = 0, amount, cells;
			char				pic[64], ammo[32];

			for ( ; *list ; list++)
				if (Cvar_VariableValue ((char *)*list) && ItemInfo (*list, pic, sizeof(pic), &amount, ammo, &cells))
				{
					if (cell >= at && cell < at + cells)
					{
						Cvar_Set ((char *)*list, "0");
						return "menu/small/select.wav";
					}
					at += cells;
				}
			return "menu/small/invalid.wav";
		}
		default:
			if (RunKeys (w->keys, name, key))
				return NULL;
			break;
		}
	}
	for (i=Top ()->firstframe ; i<sm->numframes ; i++)
		if (RunKeys (sm->frames[i].keys, name, key))
			break;
	return NULL;
}

static const char *SofMenu_Key (int key)
{
	widget_t	*w;
	mframe_t		*f;
	int			i;

	if (!sm)
		return NULL;
	w = hovered >= 0 && hovered < sm->numwidgets ? &sm->widgets[hovered] : NULL;
	if (w && w->type == W_INPUT && w->cvar && ((key >= 32 && key < 127) || key == K_BACKSPACE))
	{
		char	text[64];
		int		n;

		Q_strlcpy (text, Cvar_VariableString ((char *)w->cvar), sizeof(text));
		n = (int)strlen (text);
		if (key == K_BACKSPACE)
			text[n ? n - 1 : 0] = 0;
		else if (n < (w->length ? w->length : 32) && n < 62 && key != '"' && key != ';' && key != '\\' && key != '$')
		{
			text[n] = (char)key;
			text[n+1] = 0;
		}
		Cvar_Set ((char *)w->cvar, text);
		return NULL;
	}
	switch (key)
	{
	case K_AUX4:
	case K_ESCAPE:
		Back (false);
		return NULL;
	case K_MOUSE1:
	case K_ENTER:
	case K_KP_ENTER:
	case K_AUX1:
		return Pressed (false, key);
	case K_MOUSE2:
	case K_AUX2:
		return Pressed (true, key);
	case K_UPARROW:
	case K_KP_UPARROW:
	case K_DOWNARROW:
	case K_KP_DOWNARROW:
		i = key == K_UPARROW || key == K_KP_UPARROW ? -1 : 1;
		if (w && w->type == W_LOADBOX)
		{
			float	x, y, row = w->h/15;

			WhereIs (w, &x, &y);
			if ((i > 0 && pointer_y + row < y + w->h) || (i < 0 && pointer_y - row >= y))
			{
				pointer_y += i*row;
				return NULL;
			}
		}
		/* (a page that goes on is read on, but for what can be chosen on it) */
		f = Longest ();
		if (f && Step (0, i, (int)(f - sm->frames)))
			return NULL;
		if (f && ((i > 0 && f->scroll < MaxScroll (f)) || (i < 0 && f->scroll > 0)))
		{
			Scroll (f, i*24.0f);
			return NULL;
		}
		Step (0, i, -1);
		return NULL;
	case K_LEFTARROW:
	case K_KP_LEFTARROW:
	case K_RIGHTARROW:
	case K_KP_RIGHTARROW:
		i = key == K_LEFTARROW || key == K_KP_LEFTARROW ? -1 : 1;
		if (w && w->type == W_SLIDER)
		{
			float	v = Cvar_VariableValue ((char *)w->cvar) + i*w->step;

			Cvar_SetValue ((char *)w->cvar, v < w->lo ? w->lo : v > w->hi ? w->hi : v);
			return "menu/small/select.wav";
		}
		Step (i, 0, -1);
		return NULL;
	case K_MWHEELUP:
	case K_MWHEELDOWN:
	case K_PGUP:
	case K_PGDN:
		f = Longest ();
		if (f)
			Scroll (f, key == K_MWHEELUP ? -32.0f : key == K_MWHEELDOWN ? 32.0f : key == K_PGUP ? -200.0f : 200.0f);
		return NULL;
	default:
		break;
	}
	for (i=Top ()->firstframe ; i<sm->numframes ; i++)
		if (RunKeys (sm->frames[i].keys, Key_KeynumToString (key), key))
			break;
	return NULL;
}

/* The mouse, or a stick, by so many of the picture's pixels; down, whether
 * its button is held. */
void SofMenu_Point (float dx, float dy, qboolean down)
{
	if (!down)
		holding = false;
	if (!sm || !view_k || (!dx && !dy))
		return;
	pointer_x += dx/view_k;
	pointer_y += dy/view_k;
	pointer_x = pointer_x < 0 ? 0 : pointer_x > WIDE - 1 ? WIDE - 1 : pointer_x;
	pointer_y = pointer_y < 0 ? 0 : pointer_y > HIGH - 1 ? HIGH - 1 : pointer_y;
}
