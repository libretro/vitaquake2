/* qcheck.h: what a game file says of itself, held against its length
 * before a loader believes it.
 *
 * The loaders take offsets and counts from the file and read and write
 * by them.  Each function here returns NULL when the numbers hold, or
 * the words for what does not; the loader drops the file with them
 * (Com_Error / ri.Sys_Error with ERR_DROP, which do not come back).
 *
 * Static, so that the refreshers and the collision model share the one
 * text with no file added to any build. */
#ifndef QCHECK_H
#define QCHECK_H

/* (qfiles.h, which has the formats, is included by who includes this) */
#include <retro_inline.h>

/* Is [ofs, ofs + count * size) inside [0, limit)? */
static INLINE int QCheck_Span(int ofs, int count, int size, int limit)
{
	if (ofs < 0 || count < 0 || size < 0 || limit < 0)
		return 0;
	if (count && size > (0x7fffffff - ofs) / count)
		return 0;
	return ofs + count * size <= limit;
}

/* A level's header, its fields already in the host's byte order. */
static INLINE const char *QCheck_Lumps(const dheader_t *h, int filelen)
{
	int i;
	if (filelen < (int)sizeof(*h))
		return "is shorter than its header";
	for (i = 0; i < HEADER_LUMPS; i++)
		if (!QCheck_Span(h->lumps[i].fileofs, h->lumps[i].filelen, 1, filelen))
			return "has a lump outside the file";
	return NULL;
}

/* The loaders read a lump where it lies, as an array of its records:
 * ints and floats, which some machines fault on at an odd address.  The
 * game's own tools put every lump on a four-byte boundary; a level from
 * one that did not is copied to where they all are (QCheck_Realign)
 * before it is read.  These are for a header QCheck_Lumps has passed. */
static INLINE int QCheck_LumpsMisplaced(const dheader_t *h)
{
	int i;
	for (i = 0; i < HEADER_LUMPS; i++)
		if (h->lumps[i].filelen && (h->lumps[i].fileofs & 3))
			return 1;
	return 0;
}

/* The room such a copy takes, or -1 for more than can be asked for. */
static INLINE int QCheck_RealignedSize(const dheader_t *h)
{
	int i, room = (int)sizeof(*h);
	for (i = 0; i < HEADER_LUMPS; i++)
	{
		const int len = (h->lumps[i].filelen + 3) & ~3;
		if (len < 0 || len > 0x7fffffff - room)
			return -1;
		room += len;
	}
	return room;
}

/* Copies the header and each lump there, and gives `h` (in the host's
 * byte order, as the copy's header then is) the lumps' new places. */
static INLINE void QCheck_Realign(const byte *src, dheader_t *h, byte *dst)
{
	int i, at = (int)sizeof(*h);
	for (i = 0; i < HEADER_LUMPS; i++)
	{
		const int len = h->lumps[i].filelen;
		memcpy (dst + at, src + h->lumps[i].fileofs, len);
		memset (dst + at + len, 0, ((len + 3) & ~3) - len);
		h->lumps[i].fileofs = at;
		at += (len + 3) & ~3;
	}
	memcpy (dst, h, sizeof(*h));
}

/* A model's header, its fields already in the host's byte order. */
static INLINE const char *QCheck_AliasHeader(const dmdl_t *h, int filelen)
{
	if (filelen < (int)sizeof(*h))
		return "is shorter than its header";
	if (h->ofs_end < (int)sizeof(*h) || h->ofs_end > filelen)
		return "has an end outside the file";
	if (h->skinwidth < 1 || h->skinheight < 1
		|| h->skinwidth > 4096 || h->skinheight > 4096)
		return "has a skin of no size";
	if (h->num_xyz < 1 || h->num_xyz > MAX_VERTS)
		return "has no vertices or too many";
	if (h->num_st < 1 || h->num_st > 0x7fff)
		return "has no st vertices or too many";
	if (h->num_tris < 1 || h->num_tris > MAX_TRIANGLES)
		return "has no triangles or too many";
	if (h->num_frames < 1 || h->num_frames > MAX_FRAMES)
		return "has no frames or too many";
	if (h->num_skins < 0 || h->num_skins > MAX_MD2SKINS)
		return "has too many skins";
	if (h->num_glcmds < 0)
		return "has a bad command count";
	/* (a frame is its header and a vertex each) */
	if (h->framesize < (int)(sizeof(daliasframe_t) - sizeof(dtrivertx_t))
			+ h->num_xyz * (int)sizeof(dtrivertx_t))
		return "has frames too small for its vertices";
	if (   !QCheck_Span(h->ofs_skins, h->num_skins, MAX_SKINNAME, h->ofs_end)
		|| !QCheck_Span(h->ofs_st, h->num_st, (int)sizeof(dstvert_t), h->ofs_end)
		|| !QCheck_Span(h->ofs_tris, h->num_tris, (int)sizeof(dtriangle_t), h->ofs_end)
		|| !QCheck_Span(h->ofs_frames, h->num_frames, h->framesize, h->ofs_end)
		|| !QCheck_Span(h->ofs_glcmds, h->num_glcmds, 4, h->ofs_end))
		return "has a table outside the file";
	if (   h->ofs_skins < (int)sizeof(*h) || h->ofs_st < (int)sizeof(*h)
		|| h->ofs_tris < (int)sizeof(*h) || h->ofs_frames < (int)sizeof(*h)
		|| h->ofs_glcmds < (int)sizeof(*h))
		return "has a table inside its header";
	return NULL;
}

/* The model as the loader leaves it: every table in the host's byte
 * order, at its offset from the header.  What the drawing code indexes
 * by is inside what it indexes. */
static INLINE const char *QCheck_AliasTables(const dmdl_t *h)
{
	const byte        *base = (const byte *)h;
	const dtriangle_t *tri  = (const dtriangle_t *)(base + h->ofs_tris);
	const int         *cmd  = (const int *)(base + h->ofs_glcmds);
	const int         *end  = cmd + h->num_glcmds;
	int i, j;

	for (i = 0; i < h->num_tris; i++)
		for (j = 0; j < 3; j++)
			if (   (unsigned short)tri[i].index_xyz[j] >= (unsigned)h->num_xyz
				|| (unsigned short)tri[i].index_st[j] >= (unsigned)h->num_st)
				return "has a triangle of vertices it does not have";

	for (i = 0; i < h->num_frames; i++)
	{
		const daliasframe_t *f = (const daliasframe_t *)(base + h->ofs_frames + i * h->framesize);
		for (j = 0; j < h->num_xyz; j++)
			if (f->verts[j].lightnormalindex >= 162)
				return "has a vertex normal that is not one";
	}

	/* The command list: counts of vertices (the sign says strip or
	 * fan), three numbers a vertex, a zero at the end. */
	if (h->num_glcmds)
	{
		for (;;)
		{
			int count;
			if (cmd >= end)
				return "has commands with no end";
			count = *cmd++;
			if (!count)
				break;
			if (count < 0)
				count = -count;
			if (count < 0 || count > (int)((end - cmd) / 3))
				return "has commands past their end";
			for (j = 0; j < count; j++, cmd += 3)
				if ((unsigned)cmd[2] >= (unsigned)h->num_xyz)
					return "has a command for a vertex it does not have";
		}
	}
	return NULL;
}

/* A sprite: its frame count against its length. */
static INLINE const char *QCheck_Sprite(int numframes, int filelen)
{
	if (filelen < (int)(sizeof(dsprite_t) - sizeof(dsprframe_t)))
		return "is shorter than its header";
	if (numframes < 0 || numframes > MAX_MD2SKINS)
		return "has too many frames";
	if (!QCheck_Span((int)(sizeof(dsprite_t) - sizeof(dsprframe_t)), numframes,
			(int)sizeof(dsprframe_t), filelen))
		return "has frames outside the file";
	return NULL;
}

/* A wall texture: `bytes` of pixels at `ofs` (the first image, or it
 * and the three below it). */
static INLINE const char *QCheck_Wal(int width, int height, int ofs, int bytes,
		int filelen)
{
	if (filelen < (int)sizeof(miptex_t))
		return "is shorter than its header";
	if (width < 1 || height < 1 || width > 4096 || height > 4096)
		return "has no size";
	if (ofs < (int)sizeof(miptex_t) || !QCheck_Span(ofs, bytes, 1, filelen))
		return "has pixels outside the file";
	return NULL;
}

#endif
