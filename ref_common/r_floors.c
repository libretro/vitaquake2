/*
 * This file is part of vitaQuakeII and is distributed under the terms of
 * the GNU General Public License, version 2 or later (see LICENSE).
 */

/* What of a level's floors a shadow is laid on (r_ghoul.h): r_floors.h finds
 * the faces, here they are cut to its square. */

#include "../client/ref.h"
#include "r_ghoul.h"

rshadowfloor_t		r_shadowfloor;

void R_ShadowFloorBegin (void)
{
	r_shadowfloor.numfaces = 0;
	r_shadowfloor.first[0] = 0;
}

/* what of a face is in the shadow's box; a little over it, for the depth */
void R_ShadowFloorFace (const rshadow_t *s, float xyz[RSHADOW_CORNERS][3], int count, const float *normal)
{
	float	in[2][RSHADOW_CORNERS + 6][3], (*from)[3] = in[0], (*to)[3] = in[1], (*other)[3], *out;
	float	a, b, side, limit;
	int		i, j, k, n, plane, first = r_shadowfloor.first[r_shadowfloor.numfaces];

	if (count < 3 || count > RSHADOW_CORNERS || r_shadowfloor.numfaces == RSHADOW_FACES)
		return;
	memcpy (from, xyz, count*sizeof(from[0]));
	for (plane=0 ; plane<6 ; plane++)
	{
		k = plane >> 1;
		side = (plane & 1) ? -1.0f : 1.0f;
		limit = (plane & 1) ? -s->maxs[k] : s->mins[k];
		for (i=n=0 ; i<count ; i++)
		{
			const float	*p = from[i], *q = from[i + 1 < count ? i + 1 : 0];

			a = side*p[k] - limit;
			b = side*q[k] - limit;
			if (a >= 0)
			{
				VectorCopy (p, to[n]);
				n++;
			}
			/* (rounding can make one that is hardly bent cross it more
			 * often than twice) */
			if ((a >= 0) != (b >= 0) && n < RSHADOW_CORNERS + 6)
			{
				for (j=0 ; j<3 ; j++)
					to[n][j] = p[j] + (q[j] - p[j])*(a/(a - b));
				n++;
			}
			if (n >= RSHADOW_CORNERS + 6)
				break;
		}
		if (n < 3)
			return;
		other = from;
		from = to;
		to = other;
		count = n;
	}
	if (first + count > RSHADOW_POINTS)
		return;
	for (i=0 ; i<count ; i++)
	{
		out = r_shadowfloor.points[first + i];
		for (j=0 ; j<3 ; j++)
			out[j] = from[i][j] + 0.4f*normal[j];
		for (j=0 ; j<2 ; j++)
			out[3 + j] = (from[i][j] - s->mins[j])/(s->maxs[j] - s->mins[j]);
	}
	r_shadowfloor.first[++r_shadowfloor.numfaces] = first + count;
}

void R_ShadowFloorEnd (const rshadow_t *s)
{
	static const float	flat[3] = { 0, 0, 1 };
	float				xyz[RSHADOW_CORNERS][3];
	int					i;

	if (r_shadowfloor.numfaces)
		return;
	for (i=0 ; i<4 ; i++)
	{
		xyz[i][0] = i >= 2 ? s->maxs[0] : s->mins[0];
		xyz[i][1] = i == 1 || i == 2 ? s->maxs[1] : s->mins[1];
		xyz[i][2] = s->mins[2] + RSHADOW_STEP;
	}
	R_ShadowFloorFace (s, xyz, 4, flat);
}
