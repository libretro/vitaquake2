/*
 * Copyright (C) 1997-2001 Id Software, Inc.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or (at
 * your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 *
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA
 * 02111-1307, USA.
 *
 * =======================================================================
 *
 * The CTF ingame menu.
 *
 * =======================================================================
 */

#include "../header/local.h"

/* A client's menu: the entries are a copy of the set it is opened from, so
 * that one set does for all clients and is changed for each on its own. The
 * room is the game's from its start (PMenu_Init): a save state has the menus
 * with it, and nothing is allocated for one in play. */
typedef struct
{
	pmenuhnd_t hnd;
	pmenu_t entries[PMENU_MAX_ENTRIES];
	char text[PMENU_MAX_ENTRIES][PMENU_MAX_TEXT];
	union
	{
		char bytes[PMENU_MAX_ARG];
		void *align;
	} arg;
} pmenuslot_t;

static pmenuslot_t *slots; /* game.maxclients of them */

/* Called once game.clients is there */
void
PMenu_Init(void)
{
	int i;

	slots = gi.TagMalloc(game.maxclients * sizeof(*slots), TAG_GAME);

	for (i = 0; i < game.maxclients; i++)
	{
		game.clients[i].menu = NULL;
	}
}

static void
PMenu_Text(char *to, const char *text)
{
	size_t len = strlen(text);

	if (len >= PMENU_MAX_TEXT)
	{
		len = PMENU_MAX_TEXT - 1;
	}

	memcpy(to, text, len);
	to[len] = '\0';
}

/* @arg, of @arg_size bytes, is copied too: hnd->arg is the menu's own */
pmenuhnd_t *
PMenu_Open(edict_t *ent, pmenu_t *entries, int cur, int num, const void *arg,
		size_t arg_size)
{
	pmenuslot_t *slot;
	pmenuhnd_t *hnd;
	pmenu_t *p;
	int i;

	if (!ent->client)
	{
		return NULL;
	}

	if (ent->client->menu)
	{
		gi.dprintf("warning, ent already has a menu\n");
		PMenu_Close(ent);
	}

	if ((num <= 0) || (num > PMENU_MAX_ENTRIES) || (arg_size > PMENU_MAX_ARG))
	{
		return NULL;
	}

	slot = &slots[ent->client - game.clients];
	hnd = &slot->hnd;
	hnd->entries = slot->entries;
	hnd->arg = NULL;

	if (arg)
	{
		memcpy(slot->arg.bytes, arg, arg_size);
		hnd->arg = slot->arg.bytes;
	}

	for (i = 0; i < num; i++)
	{
		slot->entries[i] = entries[i];

		if (entries[i].text)
		{
			PMenu_Text(slot->text[i], entries[i].text);
			slot->entries[i].text = slot->text[i];
		}
	}

	hnd->num = num;

	if ((cur < 0) || !entries[cur].SelectFunc)
	{
		for (i = 0, p = entries; i < num; i++, p++)
		{
			if (p->SelectFunc)
			{
				break;
			}
		}
	}
	else
	{
		i = cur;
	}

	if (i >= num)
	{
		hnd->cur = -1;
	}
	else
	{
		hnd->cur = i;
	}

	ent->client->showscores = true;
	ent->client->inmenu = true;
	ent->client->menu = hnd;

	PMenu_Do_Update(ent);
	gi.unicast(ent, true);

	return hnd;
}

void
PMenu_Close(edict_t *ent)
{
	if (!ent->client->menu)
	{
		return;
	}

	ent->client->menu = NULL;
	ent->client->showscores = false;
}

/*
 * Only use on the entries of a menu that PMenu_Open has opened
 */
void
PMenu_UpdateEntry(pmenu_t *entry, const char *text, int align,
		SelectFunc_t SelectFunc)
{
	pmenuslot_t *slot = &slots[((char *)entry - (char *)slots) / sizeof(*slots)];

	entry->text = slot->text[entry - slot->entries];
	PMenu_Text(entry->text, text);
	entry->align = align;
	entry->SelectFunc = SelectFunc;
}

void
PMenu_Do_Update(edict_t *ent)
{
	char string[1400];
	int i;
	pmenu_t *p;
	int x;
	pmenuhnd_t *hnd;
	char *t;
	qboolean alt = false;
	size_t len;

	if (!ent->client->menu)
	{
		gi.dprintf("warning:  ent has no menu\n");
		return;
	}

	hnd = ent->client->menu;

	len = snprintf(string, sizeof(string), "xv 32 yv 8 picn inventory ");

	for (i = 0, p = hnd->entries; i < hnd->num; i++, p++)
	{
		if (!p->text || !*(p->text))
		{
			continue; /* blank line */
		}

		t = p->text;

		if (*t == '*')
		{
			alt = true;
			t++;
		}

		len += snprintf(string + len, sizeof(string) - len, "yv %d ", 32 + i * 8);

		if (p->align == PMENU_ALIGN_CENTER)
		{
			x = 196 / 2 - strlen(t) * 4 + 64;
		}
		else if (p->align == PMENU_ALIGN_RIGHT)
		{
			x = 64 + (196 - strlen(t) * 8);
		}
		else
		{
			x = 64;
		}

		len += snprintf(string + len, sizeof(string) - len, "xv %d ", x - ((hnd->cur == i) ? 8 : 0));

		if (hnd->cur == i)
		{
			len += snprintf(string + len, sizeof(string) - len, "string2 \"\x0d%s\" ", t);
		}
		else if (alt)
		{
			len += snprintf(string + len, sizeof(string) - len, "string2 \"%s\" ", t);
		}
		else
		{
			len += snprintf(string + len, sizeof(string) - len, "string \"%s\" ", t);
		}

		if (len >= sizeof(string)) {
			break;
		}

		alt = false;
	}

	gi.WriteByte(svc_layout);
	gi.WriteString(string);
}

void
PMenu_Update(edict_t *ent)
{
	if (!ent->client->menu)
	{
		gi.dprintf("warning:  ent has no menu\n");
		return;
	}

	if (level.time - ent->client->menutime >= 1.0)
	{
		/* been a second or more since last update, update now */
		PMenu_Do_Update(ent);
		gi.unicast(ent, true);
		ent->client->menutime = level.time;
		ent->client->menudirty = false;
	}

	ent->client->menutime = level.time + 0.2;
	ent->client->menudirty = true;
}

void
PMenu_Next(edict_t *ent)
{
	pmenuhnd_t *hnd;
	int i;
	pmenu_t *p;

	if (!ent->client->menu)
	{
		gi.dprintf("warning:  ent has no menu\n");
		return;
	}

	hnd = ent->client->menu;

	if (hnd->cur < 0)
	{
		return; /* no selectable entries */
	}

	i = hnd->cur;
	p = hnd->entries + hnd->cur;

	do
	{
		i++, p++;

		if (i == hnd->num)
		{
			i = 0, p = hnd->entries;
		}

		if (p->SelectFunc)
		{
			break;
		}
	}
	while (i != hnd->cur);

	hnd->cur = i;

	PMenu_Update(ent);
}

void
PMenu_Prev(edict_t *ent)
{
	pmenuhnd_t *hnd;
	int i;
	pmenu_t *p;

	if (!ent->client->menu)
	{
		gi.dprintf("warning:  ent has no menu\n");
		return;
	}

	hnd = ent->client->menu;

	if (hnd->cur < 0)
	{
		return; /* no selectable entries */
	}

	i = hnd->cur;
	p = hnd->entries + hnd->cur;

	do
	{
		if (i == 0)
		{
			i = hnd->num - 1;
			p = hnd->entries + i;
		}
		else
		{
			i--, p--;
		}

		if (p->SelectFunc)
		{
			break;
		}
	}
	while (i != hnd->cur);

	hnd->cur = i;

	PMenu_Update(ent);
}

void
PMenu_Select(edict_t *ent)
{
	pmenuhnd_t *hnd;
	pmenu_t *p;

	if (!ent->client->menu)
	{
		gi.dprintf("warning:  ent has no menu\n");
		return;
	}

	hnd = ent->client->menu;

	if (hnd->cur < 0)
	{
		return; /* no selectable entries */
	}

	p = hnd->entries + hnd->cur;

	if (p->SelectFunc)
	{
		p->SelectFunc(ent, hnd);
	}
}

