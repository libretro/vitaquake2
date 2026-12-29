/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/

#include <libretro_file.h>

#include "qcommon.h"

// define this to dissalow any data but the demo pak file
//#define	NO_ADDONS

// if a packfile directory differs from this, it is assumed to be hacked
// Full version
#define	PAK0_CHECKSUM	0x40e614e0
// Demo
//#define	PAK0_CHECKSUM	0xb2c6d7ea
// OEM
//#define	PAK0_CHECKSUM	0x78e135c

/*
=============================================================================

QUAKE FILESYSTEM

=============================================================================
*/

//
// in memory
//

typedef struct
{
	char	name[MAX_QPATH];
	int		filepos, filelen;
} packfile_t;

typedef struct pack_s
{
	char	filename[MAX_OSPATH];
	RFILE	*handle;
	int		numfiles;
	packfile_t	*files;
	int		hashsize;		/* power of two, or 0 if no index */
	int		*hash_heads;	/* [hashsize]  first file in bucket, or -1 */
	int		*hash_next;		/* [numfiles]  next file in bucket, or -1 */
} pack_t;

char	fs_gamedir[MAX_OSPATH];
cvar_t	*fs_basedir;
cvar_t	*fs_cddir;
cvar_t	*fs_gamedirvar;

typedef struct filelink_s
{
	struct filelink_s	*next;
	char	*from;
	int		fromlength;
	char	*to;
} filelink_t;

filelink_t	*fs_links;

typedef struct searchpath_s
{
	char	filename[MAX_OSPATH];
	pack_t	*pack;		// only one of filename / pack will be used
	struct searchpath_s *next;
} searchpath_t;

searchpath_t	*fs_searchpaths;
searchpath_t	*fs_base_searchpaths;	// without gamedirs


/*

All of Quake's data access is through a hierchal file system, but the contents of the file system can be transparently merged from several sources.

The "base directory" is the path to the directory holding the quake.exe and all game directories.  The sys_* files pass this to host_init in quakeparms_t->basedir.  This can be overridden with the "-basedir" command line parm to allow code debugging in a different directory.  The base directory is
only used during filesystem initialization.

The "game directory" is the first tree on the search path and directory that all generated files (savegames, screenshots, demos, config files) will be saved to.  This can be overridden with the "-game" command line parameter.  The game directory can never be changed while quake is executing.  This is a precacution against having a malicious server instruct clients to write files over areas they shouldn't.

*/


/*
================
FS_filelength
================
*/
int FS_filelength (RFILE *f)
{
	int		pos;
	int		end;

	pos = rftell (f);
	rfseek (f, 0, SEEK_END);
	end = rftell (f);
	rfseek (f, pos, SEEK_SET);

	return end;
}


/*
============
FS_CreatePath

Creates any directories needed to store the given filename
============
*/
void	FS_CreatePath (char *path)
{
	char  *ofs;

	for (ofs = path+1 ; *ofs ; ofs++)
	{
		if (*ofs == '/')
		{  // create the directory
			*ofs = 0;
			Sys_Mkdir (path);
			*ofs = '/';
		}
	}
}


/*
==============
FS_FCloseFile

For some reason, other dll's can't just cal rfclose()
on files returned by FS_FOpenFile...
==============
*/
void FS_FCloseFile (RFILE *f)
{
	rfclose (f);
}


// RAFAEL
/*
	Developer_searchpath
*/
int	Developer_searchpath (int who)
{
	
	// PMM - warning removal
//	char	*start;
	searchpath_t	*search;
	
	for (search = fs_searchpaths ; search ; search = search->next)
	{
		if (strstr (search->filename, "xatrix"))
			return 1;

		if (strstr (search->filename, "rogue"))
			return 2;
/*
		start = strchr (search->filename, ch);

		if (start == NULL)
			continue;

		if (strcmp (start ,"xatrix") == 0)
			return (1);
*/
	}
	return (0);

}


/*
===========
FS_FOpenFile

Finds the file in the search path.
returns filesize and an open RFILE *
Used for streaming data out of either a pak file or
a seperate file.
===========
*/
int file_from_pak = 0;

/*
==============
FS_HashPakName

Case-insensitive (ASCII, matching Q_strcasecmp's a-z -> A-Z fold) FNV-1a
hash of a pak path, reduced into a pack's power-of-two bucket count.
==============
*/
static unsigned FS_HashPakName (const char *name, int hashsize)
{
	unsigned	h = 2166136261u;
	int			c;

	while ((c = *(const unsigned char *)name++) != 0)
	{
		if (c >= 'a' && c <= 'z')
			c -= ('a' - 'A');
		h ^= (unsigned)c;
		h *= 16777619u;
	}

	return h & (unsigned)(hashsize - 1);
}

/* Names no search path has: an asset asked for again - a model's skin in
 * another format, a player's sound that falls back to the male one - is
 * not looked for on disk again in every directory of the path. Only the
 * kinds of file the game never writes are kept, so nothing that comes to
 * be in a session (a config, a save) is ever taken for missing. Emptied
 * when the path changes. */
#define FS_MISS_SLOTS 1024
static char		fs_miss[FS_MISS_SLOTS][MAX_QPATH];
static int		fs_miss_count;

static qboolean FS_MissKind (const char *name)
{
	static const char *kinds[] = { ".wal", ".pcx", ".tga", ".jpg", ".png",
		".md2", ".sp2", ".wav", ".ogg", ".bsp", ".cin", ".smk", ".m32", ".ghb", ".ifl", ".adp" };
	size_t	len = strlen (name);
	int		i;

	if (len < 5 || len >= MAX_QPATH)
		return false;
	for (i = 0; i < (int)(sizeof(kinds) / sizeof(kinds[0])); i++)
		if (!Q_strcasecmp ((char *)name + len - 4, (char *)kinds[i]))
			return true;
	return !Q_strcasecmp ((char *)name + len - 3, ".m8");
}

/* The name's slot, or the empty one it would take */
static char *FS_MissSlot (const char *name)
{
	unsigned	at = FS_HashPakName (name, FS_MISS_SLOTS);
	int			i;

	for (i = 0; i < FS_MISS_SLOTS; i++, at = (at + 1) & (FS_MISS_SLOTS - 1))
		if (!fs_miss[at][0] || !Q_strcasecmp (fs_miss[at], (char *)name))
			return fs_miss[at];
	return NULL;
}

static void FS_MissClear (void)
{
	memset (fs_miss, 0, sizeof(fs_miss));
	fs_miss_count = 0;
}

/* One of Heretic II's films */
qboolean FS_IsSmacker (const char *name)
{
	size_t	len = strlen (name);

	return len > 4 && !Q_strcasecmp ((char *)name + len - 4, ".smk");
}

/* The kinds of file that Heretic II has beside its paks, in capitals or
 * not as it came: "Intro.smk" and "Default.cfg" are asked for as
 * "intro.smk" and "default.cfg". */
static qboolean FS_BesidePaks (const char *name)
{
	size_t	len = strlen (name);

	return FS_IsSmacker (name) || (len > 4 && !Q_strcasecmp ((char *)name + len - 4, ".cfg"));
}

/* The file of a directory that is @path's but for capitals: into @path */
static qboolean FS_AnyCase (char *path)
{
	char	all[MAX_OSPATH], *name = strrchr (path, '/'), *found;
	qboolean	same = false;

	if (!name)
		return false;
	name++;
	Com_sprintf (all, sizeof(all), "%.*s*", (int)(name - path), path);
	for (found = Sys_FindFirst (all, 0, 0); found; found = Sys_FindNext (0, 0))
	{
		char	*is = strrchr (found, '/');

		if (is && !Q_strcasecmp (is + 1, name))
		{
			strcpy (name, is + 1);
			same = true;
			break;
		}
	}
	Sys_FindClose ();
	return same;
}

/* Where @filename is: in a pak (*pak and *index set, nothing opened) or
 * a file of its own (*file opened). Returns its length, -1 without it. */
static int FS_Locate (char *filename, RFILE **file, pack_t **pak_out, int *index)
{
	searchpath_t	*search;
	char			netpath[MAX_OSPATH];
	pack_t			*pak;
	filelink_t		*link;
	qboolean		kind;
	char			*slot = NULL;

	*file = NULL;
	*pak_out = NULL;

	// check for links first
	for (link = fs_links ; link ; link=link->next)
	{
		if (!strncmp (filename, link->from, link->fromlength))
		{
			Com_sprintf (netpath, sizeof(netpath), "%s%s",link->to, filename+link->fromlength);
			*file = rfopen (netpath, "rb");
			if (*file)
			{		
				Com_DPrintf ("link file: %s\n",netpath);
				return FS_filelength (*file);
			}
			return -1;
		}
	}

	kind = FS_MissKind (filename);
	if (kind)
		slot = FS_MissSlot (filename);

//
// search through the path, one element at a time
//
	for (search = fs_searchpaths ; search ; search = search->next)
	{
	// is the element a pak file?
		if (search->pack)
		{
		// look up in the pak's hash index
			int	idx;
			pak = search->pack;
			for (idx = pak->hash_heads[FS_HashPakName (filename, pak->hashsize)];
			     idx != -1;
			     idx = pak->hash_next[idx])
			{
				if (!Q_strcasecmp (pak->files[idx].name, filename))
				{
					Com_DPrintf ("PackFile: %s : %s\n",pak->filename, filename);
					*pak_out = pak;
					*index = idx;
					return pak->files[idx].filelen;
				}
			}
		}
		else if (!slot || !slot[0])
		{		
	// check a file in the directory tree
			
			Com_sprintf (netpath, sizeof(netpath), "%s/%s",search->filename, filename);
			
			*file = rfopen (netpath, "rb");
			if (!*file && FS_BesidePaks (filename) && FS_AnyCase (netpath))
				*file = rfopen (netpath, "rb");
			if (!*file)
				continue;
			
			Com_DPrintf ("FindFile: %s\n",netpath);

			return FS_filelength (*file);
		}
		
	}
	
	Com_DPrintf ("FindFile: can't find %s\n", filename);

	if (slot && !slot[0] && fs_miss_count < FS_MISS_SLOTS / 2)
	{
		strcpy (slot, filename);
		fs_miss_count++;
	}
	return -1;
}

int FS_FOpenFile (char *filename, RFILE **file)
{
	pack_t	*pak;
	int		index = 0;
	int		len = FS_Locate (filename, file, &pak, &index);

	file_from_pak = 0;
	if (pak)
	{
		file_from_pak = 1;
	// open a new file on the pakfile
		*file = rfopen (pak->filename, "rb");
		if (!*file)
			Com_Error (ERR_FATAL, "Couldn't reopen %s", pak->filename);
		rfseek (*file, pak->files[index].filepos, SEEK_SET);
	}
	return len;
}


/*
=================
FS_ReadFile

Properly handles partial reads
=================
*/
void CDAudio_Stop(void);
#define	MAX_READ	0x10000		// read in blocks of 64k
void FS_Read (void *buffer, int len, RFILE *f)
{
	int		block, remaining;
	int		read;
	byte	*buf;
	int		tries;

	buf = (byte *)buffer;

	// read in chunks for progress bar
	remaining = len;
	tries = 0;
	while (remaining)
	{
		block = remaining;
		if (block > MAX_READ)
			block = MAX_READ;
		read = rfread (buf, 1, block, f);
		if (read == 0)
		{
			// we might have been trying to read from a CD
			if (!tries)
			{
				tries = 1;
				CDAudio_Stop();
			}
			else
				Com_Error (ERR_FATAL, "FS_Read: 0 bytes read");
		}

		if (read == -1)
			Com_Error (ERR_FATAL, "FS_Read: -1 bytes read");

		// do some progress bar thing here...

		remaining -= read;
		buf += read;
	}
}

/* What FS_LoadFile gives, but for what is done to it. */
static int FS_LoadFileAsIs (char *path, void **buffer)
{
	RFILE	*h;
	pack_t	*pak;
	byte	*buf;
	int		index = 0;
	int		len;

// look for it in the filesystem or pack files
	len = FS_Locate (path, &h, &pak, &index);
	file_from_pak = pak != NULL;
	if (pak)
	{
		/* in a pak: read through the handle the pak is held open by -
		 * no file is opened and closed for each one a level loads, and
		 * none at all to learn that it is there */
		if (!buffer)
			return len;
		buf = Z_MallocUnset(len);
		rfseek (pak->handle, pak->files[index].filepos, SEEK_SET);
		if (rfread (buf, 1, len, pak->handle) != (int64_t)len)
		{
			Z_Free (buf);
			*buffer = NULL;
			return -1;
		}
		*buffer = buf;
		return len;
	}
	/* (a directory opens, and is as long as no file is) */
	if (h && len < 0)
	{
		rfclose (h);
		h = NULL;
	}
	if (!h)
	{
		if (buffer)
			*buffer = NULL;
		return -1;
	}
	
	if (!buffer)
	{
		rfclose (h);
		return len;
	}

	buf = Z_MallocUnset(len);
	*buffer = buf;

	FS_Read (buf, len, h);

	rfclose (h);

	return len;
}

/* A level's file, which its collision model has done with and the renderer
 * asks for next: handed on as it is, and not read, and converted, again. */
static struct
{
	char	name[MAX_QPATH];
	void	*buffer;
	int		len, from_pak;
} fs_lent;

/*
============
FS_LendFile

What FS_LoadFile returned for path, instead of FS_FreeFile: the next one to
load it has it. With no buffer, what was not asked for again is let go
============
*/
void FS_LendFile (char *path, void *buffer, int len)
{
	void	*old = fs_lent.buffer;

	fs_lent.buffer = NULL;
	if (old)
		Z_Free (old);
	if (!buffer)
		return;
	if (strlen (path) >= sizeof(fs_lent.name))
	{
		Z_Free (buffer);
		return;
	}
	strcpy (fs_lent.name, path);
	fs_lent.buffer = buffer;
	fs_lent.len = len;
	fs_lent.from_pak = file_from_pak;
}

/*
============
FS_LoadFile

Filename are reletive to the quake search path
a null buffer will just return the file length without loading
============
*/
int FS_LoadFile (char *path, void **buffer)
{
	int		len;
	byte	*buf, *level;

	if (buffer && fs_lent.buffer && !strcmp (path, fs_lent.name))
	{
		*buffer = fs_lent.buffer;
		fs_lent.buffer = NULL;
		file_from_pak = fs_lent.from_pak;
		return fs_lent.len;
	}
	len = FS_LoadFileAsIs (path, buffer);

	/* (a level of Soldier of Fortune's is handed over as one of Quake
	 * II's) */
	if (buffer && *buffer && len > 8 && ((byte *)*buffer)[4] == 46
		&& !memcmp (*buffer, "IBSP", 4))
	{
		buf = *buffer;
		level = BSP46_Convert (buf, len, &len);
		if (level)
		{
			Z_Free (buf);
			*buffer = level;
		}
	}
	return len;
}


/*
=============
FS_FreeFile
=============
*/
void FS_FreeFile (void *buffer)
{
	Z_Free (buffer);
}

/*
=================
FS_LoadPackFile

Takes an explicit (not game tree related) path to a pak file.

Loads the header and directory, adding the files at the beginning
of the list so they override previous pack files.
=================
*/
pack_t *FS_LoadPackFile (char *packfile)
{
	dpackheader_t	header;
	int				i;
	packfile_t		*newfiles;
	int				numpackfiles;
	pack_t			*pack;
	RFILE			*packhandle;
	dpackfile_t		*info;
	
	packhandle = rfopen(packfile, "rb");
	if (!packhandle){
		return NULL;
	}
	
	if (rfread (&header, 1, sizeof(header), packhandle) != (int64_t)sizeof(header))
	{
		rfclose (packhandle);
		Com_Error (ERR_FATAL, "%s is too small to be a packfile", packfile);
	}
	if (LittleLong(header.ident) != IDPAKHEADER)
	{
		rfclose (packhandle);
		Com_Error (ERR_FATAL, "%s is not a packfile", packfile);
	}
	header.dirofs = LittleLong (header.dirofs);
	header.dirlen = LittleLong (header.dirlen);

	/* The directory offset/length come straight from the (potentially
	 * malicious) file. Reject negative values and a directory length that
	 * is not a whole number of entries before deriving any sizes from them. */
	if (header.dirofs < 0 || header.dirlen < 0
		|| (header.dirlen % (int)sizeof(dpackfile_t)) != 0)
	{
		rfclose (packhandle);
		Com_Error (ERR_FATAL, "%s has a bad directory", packfile);
	}

	numpackfiles = header.dirlen / sizeof(dpackfile_t);

	if (numpackfiles == 0 || numpackfiles > MAX_FILES_IN_PACK)
	{
		rfclose (packhandle);
		Com_Error (ERR_FATAL, "%s has %i files", packfile, numpackfiles);
	}

	/* Read the directory into a right-sized heap buffer rather than a
	 * 256 KB stack array; bound the read so a truncated file errors out
	 * instead of leaving stale data in the buffer. */
	info = (dpackfile_t *)Z_Malloc (header.dirlen);

	rfseek (packhandle, header.dirofs, SEEK_SET);
	if (rfread (info, 1, header.dirlen, packhandle) != (int64_t)header.dirlen)
	{
		Z_Free (info);
		rfclose (packhandle);
		Com_Error (ERR_FATAL, "%s has a truncated directory", packfile);
	}

	/* crc the directory to check for modifications */

	newfiles = Z_Malloc (numpackfiles * sizeof(packfile_t));

	/* parse the directory */
	for (i=0 ; i<numpackfiles ; i++)
	{
		/* info[i].name is 56 bytes and need not be NUL-terminated; copy a
		 * bounded amount into the larger (MAX_QPATH) destination and force a
		 * terminator. */
		memcpy (newfiles[i].name, info[i].name, sizeof(info[i].name));
		newfiles[i].name[sizeof(info[i].name)] = '\0';
		newfiles[i].filepos = LittleLong(info[i].filepos);
		newfiles[i].filelen = LittleLong(info[i].filelen);
	}

	Z_Free (info);

	pack = Z_Malloc (sizeof (pack_t));
	strcpy (pack->filename, packfile);
	pack->handle = packhandle;
	pack->numfiles = numpackfiles;
	pack->files = newfiles;

	/* Build a case-insensitive hash index over the directory so FS_FOpenFile
	 * resolves a name in O(1) instead of a linear Q_strcasecmp scan of every
	 * entry. Chain in descending order so that if a pak ever holds duplicate
	 * names the lowest index is returned first, matching the first-match-wins
	 * behaviour of the old scan. */
	{
		int hs, b;

		for (hs = 1; hs < numpackfiles; hs <<= 1)
			;
		hs <<= 1;   /* keep the load factor <= 0.5 */

		pack->hashsize   = hs;
		pack->hash_heads = Z_Malloc (hs * (int)sizeof(int));
		pack->hash_next  = Z_Malloc (numpackfiles * (int)sizeof(int));

		for (i = 0; i < hs; i++)
			pack->hash_heads[i] = -1;

		for (i = numpackfiles - 1; i >= 0; i--)
		{
			b = (int)FS_HashPakName (newfiles[i].name, hs);
			pack->hash_next[i]  = pack->hash_heads[b];
			pack->hash_heads[b] = i;
		}
	}
	
	Com_Printf ("Added packfile %s (%i files)\n", packfile, numpackfiles);
	return pack;
}


/*
================
FS_AddGameDirectory

Sets fs_gamedir, adds the directory to the head of the path,
then loads and adds pak1.pak pak2.pak ... 
================
*/
void FS_AddGameDirectory (char *dir)
{
	int				i;
	searchpath_t	*search;
	pack_t			*pak;
	char			pakfile[MAX_OSPATH];
	
	strcpy (fs_gamedir, dir);
	FS_MissClear ();

	//
	// add the directory to the search path
	//
	search = Z_Malloc (sizeof(searchpath_t));
	strcpy (search->filename, dir);
	search->next = fs_searchpaths;
	fs_searchpaths = search;

	//
	// add any pak files in the format pak0.pak pak1.pak, ...
	//
	for (i=0; i<10; i++)
	{
		Com_sprintf (pakfile, sizeof(pakfile), "%s/pak%i.pak", dir, i);
		pak = FS_LoadPackFile (pakfile);
		if (!pak)
			continue;
		search = Z_Malloc (sizeof(searchpath_t));
		search->pack = pak;
		search->next = fs_searchpaths;
		fs_searchpaths = search;		
	}

	/* (Heretic II's packs: Htic2-0.pak, Htic2-1.pak, as the game names
	 * them or in one case) */
	for (i=0; i<10; i++)
	{
		static const char *names[] = { "Htic2-%i.pak", "htic2-%i.pak", "HTIC2-%i.PAK" };
		int		n;

		for (n=0, pak=NULL ; n<3 && !pak ; n++)
		{
			Com_sprintf (pakfile, sizeof(pakfile), "%s/", dir);
			Com_sprintf (pakfile + strlen(pakfile), sizeof(pakfile) - strlen(pakfile), names[n], i);
			pak = FS_LoadPackFile (pakfile);
		}
		if (!pak)
			continue;
		search = Z_Malloc (sizeof(searchpath_t));
		search->pack = pak;
		search->next = fs_searchpaths;
		fs_searchpaths = search;
	}
}

/*
============
FS_Gamedir

Called to find where to write a file (demos, savegames, etc)
============
*/
char *FS_Gamedir (void)
{
	return fs_gamedir;
}

/*
=============
FS_ExecAutoexec
=============
*/
void FS_ExecAutoexec (void)
{
	char *dir;
	char name [MAX_QPATH];

	dir = Cvar_VariableString("gamedir");
	if (*dir)
		Com_sprintf(name, sizeof(name), "%s/%s/autoexec.cfg", fs_basedir->string, dir); 
	else
		Com_sprintf(name, sizeof(name), "%s/%s/autoexec.cfg", fs_basedir->string, BASEDIRNAME); 
	if (Sys_FindFirst(name, 0, SFF_SUBDIR | SFF_HIDDEN | SFF_SYSTEM))
		Cbuf_AddText ("exec autoexec.cfg\n");
	Sys_FindClose();
}


/*
================
FS_SetGamedir

Sets the gamedir and path to a different directory.
================
*/
void FS_SetGamedir (char *dir)
{
	searchpath_t	*next;

	if (strstr(dir, "..") || strstr(dir, "/")
		|| strstr(dir, "\\") || strstr(dir, ":") )
	{
		Com_Printf ("Gamedir should be a single filename, not a path\n");
		return;
	}

	FS_MissClear ();
	FS_LendFile (NULL, NULL, 0);

	//
	// free up any current game dir info
	//
	while (fs_searchpaths != fs_base_searchpaths)
	{
		if (fs_searchpaths->pack)
		{
			rfclose (fs_searchpaths->pack->handle);
			Z_Free (fs_searchpaths->pack->hash_heads);
			Z_Free (fs_searchpaths->pack->hash_next);
			Z_Free (fs_searchpaths->pack->files);
			Z_Free (fs_searchpaths->pack);
		}
		next = fs_searchpaths->next;
		Z_Free (fs_searchpaths);
		fs_searchpaths = next;
	}

	//
	// flush all data, so it will be forced to reload
	//
	if (dedicated && !dedicated->value)
		Cbuf_AddText ("vid_restart\nsnd_restart\n");

	Com_sprintf (fs_gamedir, sizeof(fs_gamedir), "%s/%s", fs_basedir->string, dir);

	if (!strcmp(dir,BASEDIRNAME) || (*dir == 0))
	{
		Cvar_FullSet ("gamedir", "", CVAR_SERVERINFO|CVAR_NOSET);
		Cvar_FullSet ("game", "", CVAR_LATCH|CVAR_SERVERINFO);
	}
	else
	{
		Cvar_FullSet ("gamedir", dir, CVAR_SERVERINFO|CVAR_NOSET);
		//if (fs_cddir->string[0])
		//	FS_AddGameDirectory (va("%s/%s", fs_cddir->string, dir) );
		FS_AddGameDirectory (va("%s/%s", fs_basedir->string, dir) );
	}
}


/*
================
FS_Link_f

Creates a filelink_t
================
*/
void FS_Link_f (void)
{
	filelink_t	*l, **prev;

	if (Cmd_Argc() != 3)
	{
		Com_Printf ("USAGE: link <from> <to>\n");
		return;
	}

	// see if the link already exists
	prev = &fs_links;
	for (l=fs_links ; l ; l=l->next)
	{
		if (!strcmp (l->from, Cmd_Argv(1)))
		{
			Z_Free (l->to);
			if (!strlen(Cmd_Argv(2)))
			{	// delete it
				*prev = l->next;
				Z_Free (l->from);
				Z_Free (l);
				return;
			}
			l->to = CopyString (Cmd_Argv(2));
			return;
		}
		prev = &l->next;
	}

	// create a new link
	l = Z_Malloc(sizeof(*l));
	l->next = fs_links;
	fs_links = l;
	l->from = CopyString(Cmd_Argv(1));
	l->fromlength = strlen(l->from);
	l->to = CopyString(Cmd_Argv(2));
}

/*
** FS_ListFiles
*/
char **FS_ListFiles( char *findname, int *numfiles, unsigned musthave, unsigned canthave )
{
	char *s;
	int nfiles = 0;
	char **list = 0;

	s = Sys_FindFirst( findname, musthave, canthave );
	while ( s )
	{
		if ( s[strlen(s)-1] != '.' )
			nfiles++;
		s = Sys_FindNext( musthave, canthave );
	}
	Sys_FindClose ();

	if ( !nfiles )
		return NULL;

	nfiles++; // add space for a guard
	*numfiles = nfiles;

	list = malloc( sizeof( char * ) * nfiles );
	memset( list, 0, sizeof( char * ) * nfiles );

	s = Sys_FindFirst( findname, musthave, canthave );
	nfiles = 0;
	while ( s )
	{
		if ( s[strlen(s)-1] != '.' )
		{
			list[nfiles] = strdup( s );
			nfiles++;
		}
		s = Sys_FindNext( musthave, canthave );
	}
	Sys_FindClose ();

	return list;
}

/*
** FS_Dir_f
*/
void FS_Dir_f( void )
{
	char	*path = NULL;
	char	findname[1024];
	char	wildcard[1024] = "*.*";
	char	**dirnames;
	int		ndirs;

	if ( Cmd_Argc() != 1 )
	{
		strcpy( wildcard, Cmd_Argv( 1 ) );
	}

	while ( ( path = FS_NextPath( path ) ) != NULL )
	{
		char *tmp = findname;

		Com_sprintf( findname, sizeof(findname), "%s/%s", path, wildcard );

		while ( *tmp != 0 )
		{
			if ( *tmp == '\\' ) 
				*tmp = '/';
			tmp++;
		}
		Com_Printf( "Directory of %s\n", findname );
		Com_Printf( "----\n" );

		if ( ( dirnames = FS_ListFiles( findname, &ndirs, 0, 0 ) ) != 0 )
		{
			int i;

			for ( i = 0; i < ndirs-1; i++ )
			{
				if ( strrchr( dirnames[i], '/' ) )
					Com_Printf( "%s\n", strrchr( dirnames[i], '/' ) + 1 );
				else
					Com_Printf( "%s\n", dirnames[i] );

				free( dirnames[i] );
			}
			free( dirnames );
		}
		Com_Printf( "\n" );
	};
}

/*
============
FS_Path_f

============
*/
void FS_Path_f (void)
{
	searchpath_t	*s;
	filelink_t		*l;

	Com_Printf ("Current search path:\n");
	for (s=fs_searchpaths ; s ; s=s->next)
	{
		if (s == fs_base_searchpaths)
			Com_Printf ("----------\n");
		if (s->pack)
			Com_Printf ("%s (%i files)\n", s->pack->filename, s->pack->numfiles);
		else
			Com_Printf ("%s\n", s->filename);
	}

	Com_Printf ("\nLinks:\n");
	for (l=fs_links ; l ; l=l->next)
		Com_Printf ("%s : %s\n", l->from, l->to);
}

/*
================
FS_NextPath

Allows enumerating all of the directories in the search path
================
*/
char *FS_NextPath (char *prevpath)
{
	searchpath_t	*s;
	char			*prev;

	if (!prevpath)
		return fs_gamedir;

	prev = fs_gamedir;
	for (s=fs_searchpaths ; s ; s=s->next)
	{
		if (s->pack)
			continue;
		if (prevpath == prev)
			return s->filename;
		prev = s->filename;
	}

	return NULL;
}

extern char g_rom_dir[1024];
extern char g_save_dir[1024];

/*
================
FS_InitFilesystem
================
*/
void FS_InitFilesystem (void)
{
	Cmd_AddCommand ("path", FS_Path_f);
	Cmd_AddCommand ("link", FS_Link_f);
	Cmd_AddCommand ("dir", FS_Dir_f );

	//
	// basedir <path>
	// allows the game to run from outside the data tree
	//
	fs_basedir = Cvar_Get ("basedir", g_rom_dir, CVAR_NOSET);
	
	Com_Printf ("Using %s as basedir\n", fs_basedir->string);
	
	//
	// start up with baseq2 by default
	//
	FS_AddGameDirectory (va("%s/"BASEDIRNAME, fs_basedir->string) );

	// Add save directory to search paths
	if (g_save_dir[0] != '\0')
		FS_AddGameDirectory (g_save_dir);

	// any set gamedirs will be freed up to here
	fs_base_searchpaths = fs_searchpaths;

	// check for game override
	fs_gamedirvar = Cvar_Get ("game", "", CVAR_LATCH|CVAR_SERVERINFO);
	if (fs_gamedirvar->string[0])
		FS_SetGamedir (fs_gamedirvar->string);
}




/* The packs are closed, and everything found in them forgotten. */
void FS_Shutdown (void)
{
	searchpath_t	*s;

	for (s=fs_searchpaths ; s ; s=s->next)
		if (s->pack)
			rfclose (s->pack->handle);
	FS_LendFile (NULL, NULL, 0);
	FS_MissClear ();
	fs_searchpaths = fs_base_searchpaths = NULL;
	fs_links = NULL;
	fs_basedir = fs_cddir = fs_gamedirvar = NULL;
	fs_gamedir[0] = 0;
}
