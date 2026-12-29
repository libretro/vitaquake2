/* The floors of a level that a shadow falls on, for R_ShadowFloorFace.
 * No guard, and the code is here: each renderer has a model_t of its own, of
 * which the members used here are the same, and includes this once. */

#define FLOOR_STEEP		0.5f		/* what is steeper is a wall */

static void R_ShadowFloors (const rshadow_t *s, const model_t *m, const mnode_t *node)
{
	float	xyz[RSHADOW_CORNERS][3], nearest, farthest, up;
	int		i, j, e;

	while (node->contents == -1)
	{
		nearest = farthest = -node->plane->dist;
		for (i=0 ; i<3 ; i++)
		{
			nearest += node->plane->normal[i]*(node->plane->normal[i] > 0 ? s->mins[i] : s->maxs[i]);
			farthest += node->plane->normal[i]*(node->plane->normal[i] > 0 ? s->maxs[i] : s->mins[i]);
		}
		if (nearest > 0)
		{
			node = node->children[0];
			continue;
		}
		if (farthest < 0)
		{
			node = node->children[1];
			continue;
		}
		for (i=0 ; i<node->numsurfaces ; i++)
		{
			const msurface_t	*f = &m->surfaces[node->firstsurface + i];
			vec3_t				normal;

			up = (f->flags & SURF_PLANEBACK) ? -1.0f : 1.0f;
			for (j=0 ; j<3 ; j++)
				normal[j] = f->plane->normal[j]*up;
			if (normal[2] < FLOOR_STEEP || f->numedges > RSHADOW_CORNERS || (f->flags & (SURF_DRAWSKY|SURF_DRAWTURB))
				|| (f->texinfo->flags & (SURF_SKY|SURF_WARP|SURF_TRANS33|SURF_TRANS66|SURF_NODRAW)))
				continue;
			for (j=0 ; j<f->numedges ; j++)
			{
				e = m->surfedges[f->firstedge + j];
				VectorCopy (m->vertexes[e >= 0 ? m->edges[e].v[0] : m->edges[-e].v[1]].position, xyz[j]);
			}
			R_ShadowFloorFace (s, xyz, f->numedges, normal);
		}
		R_ShadowFloors (s, m, node->children[0]);
		node = node->children[1];
	}
}
