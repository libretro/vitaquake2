/* gl_gpu.h: what of a level lies on the GPU and is drawn from there (gl_gpu.c) */
#ifndef GL_GPU_H
#define GL_GPU_H

#include <libretro.h>

/* A model's places in it: none (corners is 0) for one that is drawn from
 * the arrays */
typedef struct
{
	int		corners;				/* its vertices, one to each picture's place on it */
	int		firstindex, numindexes;
	int		texcoords, poses;		/* bytes into the vertices */
} gpumodel_t;

struct model_s;
struct glpoly_s;

/* When a context is new, and when a level's models are all there. The
 * first asks OpenGL's own functions of the frontend, NULL when another
 * API draws, or when the context has gone; what it finds is said to the
 * frontend's log. */
typedef void (*(*gpuproc_t)(const char *name))(void);
void	GL_GpuContext (gpuproc_t proc, retro_log_printf_t log);
void	GL_GpuBuild (void);

/* Each draws what it is given and says so, or nothing: then the caller
 * draws it from the arrays */
qboolean	GL_GpuPoly (const struct glpoly_s *p, qboolean light);
qboolean	GL_GpuWarp (const struct glpoly_s *p, float time, float scroll);
/* (@shade: a light for each of the normals. NULL for @model when it is
 * drawn from the arrays whatever there is: its shadow then is too) */
qboolean	GL_GpuModel (const struct model_s *model, int frame, int oldframe, const float *move, const float *frontv,
				const float *backv, const float *shade, const float *light, float alpha);
/* the shadow of the model drawn last, on the floor @lheight under it;
 * false when that one was drawn from the arrays */
qboolean	GL_GpuModelShadow (float lheight, float height);
qboolean	GL_GpuParticles (int count, const particle_t *particles, const unsigned *colours, const float *up,
				const float *right);
/* Faces wait to go out together: before another state is set, or anything
 * else is drawn over them */
void	GL_GpuFlush (void);

#endif
