/*
This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.
*/
/* gl_gpu.c: what of a level lies on the GPU.
 *
 * A level's faces and every pose of its models go into one buffer when the
 * level loads. A frame then names what it draws: a face by its place, a
 * model by two of its poses, water by the time, a particle by its own
 * sixteen bytes; vertex shaders do the rest. (After the hardware renderers
 * of tyrquake, common/hw_render.c.)
 *
 * On Vulkan, Direct3D, deko3d and Metal that is rhi/rhi.h's. On OpenGL it is
 * buffer objects, ARB vertex programs before the fixed-function fragments,
 * and instances where there are any: each is asked for, and what a context
 * has not is drawn from the arrays as OpenGL 1.1 draws it. The programs'
 * parameters are the rows tools/shadergen/shadergen.c describes, by their
 * numbers. */

typedef struct
{
	unsigned		width, height;			/* coordinates from main game */
} viddef_t;

#include <stddef.h>
#include "gl_local.h"

/* (rhi.h's, for a build that has only OpenGL) */
#ifndef HAVE_RHI
#define RHI_SHADER_BASE		0
#define RHI_SHADER_WARP		1
#define RHI_SHADER_MODEL	2
#define RHI_SHADER_PARTICLE	3
#define RHI_MORE_TABLE		4
#define RHI_WARP_ROWS		68
#define RHI_MODEL_ROWS		48
#define RHI_MODEL_MOTION	3
#define RHI_PARTICLE_ROWS	4
#endif

#define GPU_HAS(s)		(gpu.shaders & (1u << (s)))
/* The poses may take so much: a level's do a few megabytes */
#define GPU_POSE_BYTES	(64 << 20)

/* what a vertex of a face is (rhi_vertex_t) */
typedef struct
{
	float			x, y, z;
	unsigned		color;
	float			s, t;
} gpuvert_t;

extern cvar_t	*gl_gpu;
extern vec3_t	shadevector;

static struct
{
	unsigned		shaders;		/* what can be drawn from there, a bit each */
	int				lights;			/* from a face's vertices to those with its light's places */
	int				corners;		/* a particle's, in bytes */
	const gpumodel_t	*last;
	int				lastframe, lastoldframe;
	const float		*lastshade;
	float			rows[RHI_MODEL_ROWS][4];
} gpu;

#ifdef HAVE_OPENGL
/*
=============================================================

  OPENGL

=============================================================
*/

/* (32-bit Windows' own convention, which qgl.h leaves out for MinGW) */
#if defined(_WIN32) && !defined(_WIN64)
#define GPUENTRY __stdcall
#else
#define GPUENTRY
#endif

#define GPU_ARRAY_BUFFER			0x8892
#define GPU_ELEMENT_ARRAY_BUFFER	0x8893
#define GPU_STATIC_DRAW				0x88E4
#define GPU_VERTEX_PROGRAM			0x8620
#define GPU_PROGRAM_FORMAT_ASCII	0x8875
#define GPU_PROGRAM_ERROR_POSITION	0x864B
#define GPU_MAX_PROGRAM_PARAMETERS	0x88A9
#define GPU_UNSIGNED_INT			0x1405

/* faces wait here for the texture to change */
#define GPU_WAIT_INDEXES	32768

static struct
{
	qboolean		up;
	void			(GPUENTRY *GenBuffers) (GLsizei, GLuint *);
	void			(GPUENTRY *DeleteBuffers) (GLsizei, const GLuint *);
	void			(GPUENTRY *BindBuffer) (GLenum, GLuint);
	void			(GPUENTRY *BufferData) (GLenum, ptrdiff_t, const void *, GLenum);
	void			(GPUENTRY *GenPrograms) (GLsizei, GLuint *);
	void			(GPUENTRY *BindProgram) (GLenum, GLuint);
	void			(GPUENTRY *ProgramString) (GLenum, GLenum, GLsizei, const void *);
	void			(GPUENTRY *ProgramEnv) (GLenum, GLuint, const GLfloat *);
	void			(GPUENTRY *GetProgramiv) (GLenum, GLenum, GLint *);
	void			(GPUENTRY *AttribPointer) (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *);
	void			(GPUENTRY *EnableAttrib) (GLuint);
	void			(GPUENTRY *DisableAttrib) (GLuint);
	void			(GPUENTRY *AttribDivisor) (GLuint, GLuint);
	void			(GPUENTRY *DrawInstances) (GLenum, GLint, GLsizei, GLsizei);
	void			(GPUENTRY *Enable) (GLenum);
	void			(GPUENTRY *Disable) (GLenum);
	void			(GPUENTRY *ArrayOn) (GLenum);
	void			(GPUENTRY *ArrayOff) (GLenum);
	void			(GPUENTRY *GetIntegerv) (GLenum, GLint *);
	const unsigned char	*(GPUENTRY *GetString) (GLenum);
	GLuint			buffers[2];
	GLuint			programs[4];	/* by RHI_SHADER_ */
	qboolean		has_programs, has_instances;
	const float		*table;			/* what the programs' table was last set to */
	unsigned		*wait;
	int				waiting;
	int				wrong;			/* 1 + where a program was not taken */
	retro_log_printf_t	log;
	unsigned		models, faces, particles;
} glx;

/* number r.x of the table, whole, in r.x */
#define GPU_TABLE(first) \
	"MUL r.y, r.x, c.z;\n" \
	"FLR r.z, r.y;\n" \
	"SUB r.w, r.y, r.z;\n" \
	"MUL r.w, r.w, c.w;\n" \
	"ARL a.x, r.y;\n" \
	"SUB w, r.w, k;\n" \
	"ABS w, w;\n" \
	"SUB w, k.y, w;\n" \
	"MAX w, w, k.x;\n" \
	"DP4 r.x, w, rows[a.x + " first "];\n"

#define GPU_CLIP \
	"MOV p.w, k.y;\n" \
	"DP4 result.position.x, mvp[0], p;\n" \
	"DP4 result.position.y, mvp[1], p;\n" \
	"DP4 result.position.z, mvp[2], p;\n" \
	"DP4 result.position.w, mvp[3], p;\n"

#define GPU_HEAD \
	"!!ARBvp1.0\n" \
	"PARAM mvp[4] = { state.matrix.mvp };\n" \
	"PARAM c = { 255.0, 0.5, 0.25, 4.0 };\n" \
	"PARAM k = { 0.0, 1.0, 2.0, 3.0 };\n" \
	"TEMP p, r, w, q;\n"

static const char glx_warp[] =
	GPU_HEAD
	"ADDRESS a;\n"
	"PARAM rows[68] = { program.env[10..77] };\n"
	"PARAM turn = { 5.09295818, 0.00390625, 256.0, 0.0 };\n"
	"MOV p, vertex.position;\n"
	GPU_CLIP
	/* q.x, q.y = how far each coordinate goes, by the other */
	"MUL q, vertex.texcoord[0].yxyx, turn.x;\n"
	"ADD w, q, rows[0].z;\n"
	"ADD q, q, rows[0].y;\n"
	"FLR p, q;\n"
	"FLR q, -q;\n"
	/* (cut towards nought, as C makes an integer) */
	"SLT w, w, k.x;\n"
	"SUB q, -q, p;\n"
	"MAD q, q, w, p;\n"
	"MUL p, q, turn.y;\n"
	"FLR p, p;\n"
	"MAD q, p, -turn.z, q;\n"
	"MOV r.x, q.x;\n"
	GPU_TABLE ("4")
	"MOV q.x, r.x;\n"
	"MOV r.x, q.y;\n"
	GPU_TABLE ("4")
	"MOV q.y, r.x;\n"
	"MAD q, q, rows[0].x, vertex.texcoord[0];\n"
	"ADD q.x, q.x, rows[0].w;\n"
	"MUL p, q, rows[2].x;\n"
	"MOV p.zw, k.xxxy;\n"
	"MOV result.texcoord[0], p;\n"
	"MOV result.color, vertex.color;\n"
	"END\n";

static const char glx_model[] =
	GPU_HEAD
	"ADDRESS a;\n"
	"PARAM rows[45] = { program.env[10..54] };\n"
	"ATTRIB pose = vertex.attrib[0];\n"
	"MOV p, rows[0];\n"
	"MAD p, vertex.attrib[1], rows[2], p;\n"
	"MAD p, pose, rows[1], p;\n"
	GPU_CLIP
	"MAD r.x, pose.w, c.x, c.y;\n"
	"FLR r.x, r.x;\n"
	GPU_TABLE ("4")
	"MUL p, r.x, rows[3];\n"
	"MOV p.w, rows[0].w;\n"
	"MOV result.color, p;\n"
	"MOV result.texcoord[0], vertex.attrib[2];\n"
	"END\n";

static const char glx_particle[] =
	GPU_HEAD
	"PARAM rows[4] = { program.env[10..13] };\n"
	"PARAM size = { 20.0, 0.004, 1.0, 0.0625 };\n"
	"ATTRIB corner = vertex.attrib[0];\n"
	"ATTRIB place = vertex.attrib[1];\n"
	"SUB r, place, rows[3];\n"
	"DP3 r.x, r, rows[2];\n"
	"SLT r.y, r.x, size.x;\n"
	"MAD r.z, r.x, size.y, size.z;\n"
	"SUB r.w, size.z, r.z;\n"
	"MAD r.x, r.y, r.w, r.z;\n"
	"MUL w, corner.x, rows[0];\n"
	"MAD w, corner.y, rows[1], w;\n"
	"MAD p, w, r.x, place;\n"
	GPU_CLIP
	"MOV w, k.xxxy;\n"
	"ADD w.xy, corner, size.w;\n"
	"MOV result.texcoord[0], w;\n"
	"MOV result.color, vertex.attrib[2];\n"
	"END\n";

static qboolean GLX_Extension (const char *name)
{
	const char	*all = (const char *)glx.GetString (GL_EXTENSIONS);
	size_t		length = strlen (name);

	for ( ; all && (all = strstr (all, name)) != NULL ; all += length)
		if (all[length] == ' ' || !all[length])
			return true;
	return false;
}

static qboolean GLX_Program (int shader, const char *text)
{
	GLint	wrong = -1;

	glx.BindProgram (GPU_VERTEX_PROGRAM, glx.programs[shader]);
	glx.ProgramString (GPU_VERTEX_PROGRAM, GPU_PROGRAM_FORMAT_ASCII, (GLsizei)strlen (text), text);
	glx.GetIntegerv (GPU_PROGRAM_ERROR_POSITION, &wrong);
	glx.BindProgram (GPU_VERTEX_PROGRAM, 0);
	if (wrong != -1)
		glx.wrong = (int)wrong + 1;
	return wrong == -1;
}

typedef void (*gpufn_t)(void);

/* What the context has. Nothing is asked of it again. */
static void GLX_Start (gpuproc_t proc)
{
	GLint	most = 0;

	gpufn_t	got;

/* (from one kind of function pointer to another by its bytes) */
#define GPU_PROC(name, what)	((got = proc (what)) != NULL && memcpy (&glx.name, &got, sizeof(got)))
	if (!GPU_PROC (GetString, "glGetString") || !GPU_PROC (GetIntegerv, "glGetIntegerv")
			|| !GPU_PROC (Enable, "glEnable") || !GPU_PROC (Disable, "glDisable")
			|| !GPU_PROC (ArrayOn, "glEnableClientState") || !GPU_PROC (ArrayOff, "glDisableClientState"))
		return;
	if (!GLX_Extension ("GL_ARB_vertex_buffer_object")
			|| !GPU_PROC (GenBuffers, "glGenBuffersARB") || !GPU_PROC (DeleteBuffers, "glDeleteBuffersARB")
			|| !GPU_PROC (BindBuffer, "glBindBufferARB") || !GPU_PROC (BufferData, "glBufferDataARB"))
		return;
	if (!glx.wait)
		glx.wait = (unsigned *)malloc (GPU_WAIT_INDEXES * sizeof(unsigned));
	if (!glx.wait)
		return;
	glx.up = true;
	if (!GLX_Extension ("GL_ARB_vertex_program")
			|| !GPU_PROC (GenPrograms, "glGenProgramsARB") || !GPU_PROC (BindProgram, "glBindProgramARB")
			|| !GPU_PROC (ProgramString, "glProgramStringARB") || !GPU_PROC (GetProgramiv, "glGetProgramivARB")
			|| !GPU_PROC (ProgramEnv, "glProgramEnvParameter4fvARB")
			|| !GPU_PROC (AttribPointer, "glVertexAttribPointerARB")
			|| !GPU_PROC (EnableAttrib, "glEnableVertexAttribArrayARB")
			|| !GPU_PROC (DisableAttrib, "glDisableVertexAttribArrayARB"))
		return;
	/* (every implementation has 96; this one uses 78) */
	glx.GetProgramiv (GPU_VERTEX_PROGRAM, GPU_MAX_PROGRAM_PARAMETERS, &most);
	if (most < 78)
		return;
	glx.GenPrograms (4, glx.programs);
	if (!GLX_Program (RHI_SHADER_WARP, glx_warp) || !GLX_Program (RHI_SHADER_MODEL, glx_model))
		return;
	glx.has_programs = true;
	if (GLX_Extension ("GL_ARB_instanced_arrays") && GLX_Extension ("GL_ARB_draw_instanced")
			&& GPU_PROC (AttribDivisor, "glVertexAttribDivisorARB")
			&& GPU_PROC (DrawInstances, "glDrawArraysInstancedARB")
			&& GLX_Program (RHI_SHADER_PARTICLE, glx_particle))
		glx.has_instances = true;
#undef GPU_PROC
}

/* Rows @first and on of a program */
static void GLX_Rows (int first, const float *rows, int count)
{
	int		i;

	for (i=0 ; i<count ; i++)
		glx.ProgramEnv (GPU_VERTEX_PROGRAM, (GLuint)(first + i), rows + i*4);
}

/* A program with its rows, and with its table, which stays from one draw
 * to the next */
static void GLX_ProgramOn (int shader, const float *rows, int count, const float *table)
{
	glx.Enable (GPU_VERTEX_PROGRAM);
	glx.BindProgram (GPU_VERTEX_PROGRAM, glx.programs[shader]);
	if (count > RHI_MORE_TABLE)
	{
		GLX_Rows (10, rows, RHI_MORE_TABLE);
		if (glx.table != table)
			GLX_Rows (10 + RHI_MORE_TABLE, rows + RHI_MORE_TABLE*4, count - RHI_MORE_TABLE);
		glx.table = table;
	}
	else
		GLX_Rows (10, rows, count);
}

static void GLX_ProgramOff (void)
{
	glx.BindProgram (GPU_VERTEX_PROGRAM, 0);
	glx.Disable (GPU_VERTEX_PROGRAM);
}

static const void *GLX_At (int bytes)
{
	return (const char *)NULL + bytes;
}
#endif

/*
=============================================================

  THE LEVEL'S OWN

=============================================================
*/

void GL_GpuContext (gpuproc_t proc, retro_log_printf_t log)
{
	gpu.shaders = 0;
	gpu.last = NULL;
#ifdef HAVE_OPENGL
	{
		unsigned	*wait = glx.wait;

		if (glx.log && glx.faces)
			glx.log (RETRO_LOG_INFO, "[opengl] drew %u models, %u faces and %u particles from what the GPU has\n",
					glx.models, glx.faces, glx.particles);
		memset (&glx, 0, sizeof(glx));
		glx.wait = wait;
		if (proc)
		{
			GLX_Start (proc);
			glx.log = log;
			if (log)
				log (RETRO_LOG_INFO, "[opengl] the context has%s buffers,%s vertex programs,%s instances\n",
						glx.up ? "" : " no", glx.has_programs ? "" : " no", glx.has_instances ? "" : " no");
			if (log && glx.wrong)
				log (RETRO_LOG_WARN, "[opengl] a vertex program is not taken at %d\n", glx.wrong - 1);
		}
		else
		{
			free (glx.wait);
			glx.wait = NULL;
		}
	}
#else
	(void)proc;
	(void)log;
#endif
}

static void *GL_GpuBegin (size_t bytes, size_t indexes, unsigned **index)
{
#ifdef HAVE_RHI
	if (rhi_active ())
		return rhi_fixed_begin (bytes, indexes, (uint32_t **)index);
#endif
#ifdef HAVE_OPENGL
	if (glx.up)
	{
		byte	*memory = (byte *)malloc (bytes + indexes * sizeof(unsigned));

		*index = (unsigned *)(void *)(memory ? memory + bytes : NULL);
		return memory;
	}
#endif
	return NULL;
}

static unsigned GL_GpuEnd (void *memory, size_t bytes, size_t indexes)
{
#ifdef HAVE_RHI
	if (rhi_active ())
		return rhi_fixed_end ();
#endif
#ifdef HAVE_OPENGL
	if (glx.buffers[0])
		glx.DeleteBuffers (2, glx.buffers);
	glx.GenBuffers (2, glx.buffers);
	glx.BindBuffer (GPU_ARRAY_BUFFER, glx.buffers[0]);
	glx.BufferData (GPU_ARRAY_BUFFER, (ptrdiff_t)bytes, memory, GPU_STATIC_DRAW);
	glx.BindBuffer (GPU_ARRAY_BUFFER, 0);
	glx.BindBuffer (GPU_ELEMENT_ARRAY_BUFFER, glx.buffers[1]);
	glx.BufferData (GPU_ELEMENT_ARRAY_BUFFER, (ptrdiff_t)(indexes * sizeof(unsigned)), (byte *)memory + bytes, GPU_STATIC_DRAW);
	glx.BindBuffer (GPU_ELEMENT_ARRAY_BUFFER, 0);
	free (memory);
	return (1u << RHI_SHADER_BASE)
		| (glx.has_programs ? (1u << RHI_SHADER_WARP) | (1u << RHI_SHADER_MODEL) : 0)
		| (glx.has_instances ? 1u << RHI_SHADER_PARTICLE : 0);
#else
	return 0;
#endif
}

/* The corners of a model's fans and strips, each vertex with each place on
 * the picture once: which vertex each is (@xyz), its place (@st) and the
 * triangles (@index), into what is not NULL. @last and @next hold a chain
 * for each vertex. Returns their number, 0 for a model with none. */
static int GL_GpuCorners (const dmdl_t *hdr, int *xyz, float *st, unsigned *index, int *numindexes, int *last, int *next)
{
	const int	*order = (const int *)((const byte *)hdr + hdr->ofs_glcmds);
	const int	*was;
	int			corners = 0, count = 0, n, i, v, c, a = 0, b = 0;
	qboolean	fan;

	for (i=0 ; i<hdr->num_xyz ; i++)
		last[i] = -1;
	while ((n = *order++) != 0)
	{
		fan = n < 0;
		if (fan)
			n = -n;
		for (i=0 ; i<n ; i++, order+=3)
		{
			v = order[2];
			for (c=last[v] ; c>=0 ; c=next[c])
			{
				was = (const int *)(const void *)(st + c*2);
				if (was[0] == order[0] && was[1] == order[1])
					break;
			}
			if (c < 0)
			{
				c = corners++;
				next[c] = last[v];
				last[v] = c;
				xyz[c] = v;
				memcpy (st + c*2, order, 2*sizeof(float));
			}
			if (i >= 2)
			{
				if (index)
				{
					/* (wound as rhi_qgl.c winds them) */
					index[count] = (!fan && (i & 1)) ? b : a;
					index[count + 1] = (!fan && (i & 1)) ? a : b;
					index[count + 2] = c;
				}
				count += 3;
			}
			if (i == 0 || (i >= 2 && !fan))
				a = i ? b : c;
			if (i >= 1)
				b = c;
		}
	}
	*numindexes = count;
	return corners;
}

/* Whether there is a model there, whole: one that was refused halfway
 * through leaves its name and its kind, and has no size */
static qboolean GL_GpuLoaded (const model_t *mod)
{
	return mod->name[0] && mod->extradatasize && mod->type == mod_alias && ((const dmdl_t *)mod->extradata)->num_glcmds > 0;
}

/*
=================
GL_GpuBuild

Everything a level is drawn with is loaded: what of it stays the same goes
to the GPU, in place of the level's before
=================
*/
void GL_GpuBuild (void)
{
	model_t			*models, *mod;
	int				nummodels = Mod_Known (&models);
	int				faces = 0, warps = 0, corners = 0, indexes = 3, commands = 0, poses = 0, i, j, pass, at;
	size_t			bytes, texcoords, poseat;
	unsigned		*index;
	byte			*memory;
	gpuvert_t		*vert;
	int				*scratch;
	const model_t	*world = r_worldmodel && r_worldmodel->extradatasize ? r_worldmodel : NULL;
	msurface_t		*surf;
	glpoly_t		*p;

	gpu.shaders = 0;
	gpu.last = NULL;
	if (gl_nobind->value || !gl_gpu->value)
		return;

	/* the faces: all of those with light, then the same again with their
	 * places in the light's pictures, then the water */
	for (pass=0 ; pass<2 ; pass++)
		for (i=0, surf = world ? world->surfaces : NULL ; surf && i<world->numsurfaces ; i++, surf++)
		{
			if (((surf->flags & SURF_DRAWTURB) != 0) != pass || (surf->texinfo->flags & SURF_SKY))
				continue;
			for (p=surf->polys ; p ; p=p->next)
			{
				p->gpu = (pass ? 2*faces + warps : faces) + 1;
				if (pass)
					warps += p->numverts;
				else
					faces += p->numverts;
			}
		}
	gpu.lights = faces;

	/* the models: their corners are counted first */
	for (i=0, mod=models ; i<nummodels ; i++, mod++)
	{
		memset (&mod->gpu, 0, sizeof(mod->gpu));
		if (GL_GpuLoaded (mod) && ((dmdl_t *)mod->extradata)->num_glcmds > commands)
			commands = ((dmdl_t *)mod->extradata)->num_glcmds;
	}
	/* (a corner takes three of its numbers) */
	scratch = (int *)malloc ((MAX_VERTS + (commands/3 + 1)*4) * sizeof(int));
	if (!scratch)
		return;
	for (i=0, mod=models ; i<nummodels ; i++, mod++)
	{
		const dmdl_t	*hdr = (const dmdl_t *)mod->extradata;
		int				n, count;

		if (!GL_GpuLoaded (mod))
			continue;
		j = commands/3 + 1;
		n = GL_GpuCorners (hdr, scratch + MAX_VERTS, (float *)(void *)(scratch + MAX_VERTS + j), NULL, &count, scratch,
				scratch + MAX_VERTS + j*3);
		if (!count || n > (GPU_POSE_BYTES - poses) / 4 / hdr->num_frames)
			continue;
		mod->gpu.corners = n;
		mod->gpu.texcoords = corners * 8;
		mod->gpu.poses = poses;
		mod->gpu.firstindex = indexes;
		mod->gpu.numindexes = count;
		corners += n;
		indexes += count;
		poses += n * hdr->num_frames * 4;
	}

	texcoords = (size_t)(2*faces + warps) * sizeof(gpuvert_t) + 6*sizeof(float);
	poseat = texcoords + (size_t)corners * 8;
	bytes = poseat + poses;
	memory = (byte *)GL_GpuBegin (bytes, indexes, &index);
	if (!memory)
	{
		free (scratch);
		for (i=0, mod=models ; i<nummodels ; i++, mod++)
			mod->gpu.corners = 0;
		return;
	}

	vert = (gpuvert_t *)(void *)memory;
	for (pass=0 ; pass<3 ; pass++)
		for (i=0, surf = world ? world->surfaces : NULL ; surf && i<world->numsurfaces ; i++, surf++)
		{
			if (((surf->flags & SURF_DRAWTURB) != 0) != (pass == 2) || (surf->texinfo->flags & SURF_SKY))
				continue;
			for (p=surf->polys ; p ; p=p->next)
				for (j=0 ; j<p->numverts ; j++, vert++)
				{
					vert->x = p->verts[j][0];
					vert->y = p->verts[j][1];
					vert->z = p->verts[j][2];
					vert->color = 0xffffffffu;
					vert->s = p->verts[j][pass == 1 ? 5 : 3];
					vert->t = p->verts[j][pass == 1 ? 6 : 4];
				}
		}
	/* a particle's corners: itself, one up from it and one right */
	{
		static const float	corner[6] = { 0, 0, 1, 0, 0, 1 };

		gpu.corners = (2*faces + warps) * (int)sizeof(gpuvert_t);
		memcpy (vert, corner, sizeof(corner));
		for (i=0 ; i<3 ; i++)
			index[i] = i;
	}
	for (i=0, mod=models ; i<nummodels ; i++, mod++)
	{
		const dmdl_t	*hdr = (const dmdl_t *)mod->extradata;
		int				*xyz = scratch + MAX_VERTS;
		float			*st;
		int				count;

		if (!mod->gpu.corners)
			continue;
		mod->gpu.texcoords += (int)texcoords;
		mod->gpu.poses += (int)poseat;
		j = commands/3 + 1;
		st = (float *)(void *)(xyz + j);
		GL_GpuCorners (hdr, xyz, st, index + mod->gpu.firstindex, &count, scratch, xyz + j*3);
		memcpy (memory + mod->gpu.texcoords, st, (size_t)mod->gpu.corners * 8);
		for (j=0 ; j<hdr->num_frames ; j++)
		{
			const daliasframe_t	*frame = (const daliasframe_t *)((const byte *)hdr + hdr->ofs_frames + j*hdr->framesize);
			byte				*out = memory + mod->gpu.poses + (size_t)j * mod->gpu.corners * 4;

			for (at=0 ; at<mod->gpu.corners ; at++, out+=4)
				memcpy (out, &frame->verts[xyz[at]], 4);
		}
	}
	free (scratch);
	gpu.shaders = GL_GpuEnd (memory, bytes, indexes);
}

/*
=============================================================

  DRAWING

=============================================================
*/

void GL_GpuFlush (void)
{
#ifdef HAVE_OPENGL
	if (!glx.waiting)
		return;
	glx.BindBuffer (GPU_ARRAY_BUFFER, glx.buffers[0]);
	qglVertexPointer (3, GL_FLOAT, sizeof(gpuvert_t), GLX_At (0));
	qglTexCoordPointer (2, GL_FLOAT, sizeof(gpuvert_t), GLX_At (offsetof(gpuvert_t, s)));
	glx.BindBuffer (GPU_ARRAY_BUFFER, 0);
	qglDrawElements (GL_TRIANGLES, glx.waiting, GPU_UNSIGNED_INT, glx.wait);
	glx.waiting = 0;
#endif
}

#ifdef HAVE_OPENGL
static void GLX_Fan (unsigned first, int count)
{
	unsigned	*index;
	int			i;

	if (glx.waiting + (count - 2)*3 > GPU_WAIT_INDEXES)
		GL_GpuFlush ();
	if ((count - 2)*3 > GPU_WAIT_INDEXES)
		return;
	index = glx.wait + glx.waiting;
	for (i=2 ; i<count ; i++)
	{
		*index++ = first;
		*index++ = first + i - 1;
		*index++ = first + i;
	}
	if (count > 2)
		glx.waiting += (count - 2)*3;
	glx.faces++;
}
#endif

qboolean GL_GpuPoly (const glpoly_t *p, qboolean light)
{
	unsigned	first;

	if (!GPU_HAS (RHI_SHADER_BASE) || !p->gpu)
		return false;
	first = (unsigned)(p->gpu - 1 + (light ? gpu.lights : 0));
#ifdef HAVE_RHI
	if (rhi_active ())
		return rhi_fan (first, (unsigned)p->numverts, NULL);
#endif
#ifdef HAVE_OPENGL
	GLX_Fan (first, p->numverts);
#endif
	return true;
}

/* speed up sin calculations - Ed */
static const float	gpu_sin[] =
{
	#include "warpsin.h"
};

qboolean GL_GpuWarp (const glpoly_t *p, float time, float scroll)
{
	static float	rows[RHI_WARP_ROWS][4];
	const double	turns = 256.0 / (2 * M_PI);

	if (!GPU_HAS (RHI_SHADER_WARP) || !p->gpu)
		return false;
	if (rows[RHI_MORE_TABLE + 63][3] != gpu_sin[255])
		memcpy (rows[RHI_MORE_TABLE], gpu_sin, 256*sizeof(float));
	rows[0][0] = 0.5f;
	rows[0][1] = (float)fmod (time * turns, 256.0);
	rows[0][2] = (float)(time * turns);
	rows[0][3] = scroll;
	rows[2][0] = 1.0f/64;
#ifdef HAVE_RHI
	if (rhi_active ())
	{
		for ( ; p ; p=p->next)
			if (!rhi_fan ((unsigned)(p->gpu - 1), (unsigned)p->numverts, rows[0]))
				return false;
		return true;
	}
#endif
#ifdef HAVE_OPENGL
	GL_GpuFlush ();
	GLX_ProgramOn (RHI_SHADER_WARP, rows[0], RHI_WARP_ROWS, rows[RHI_MORE_TABLE]);
	for ( ; p ; p=p->next)
		GLX_Fan ((unsigned)(p->gpu - 1), p->numverts);
	GL_GpuFlush ();
	GLX_ProgramOff ();
#endif
	return true;
}

static qboolean GL_GpuModelDraw (void)
{
	const gpumodel_t	*g = gpu.last;
	int					pose = g->poses + gpu.lastframe * g->corners * 4;
	int					oldpose = g->poses + gpu.lastoldframe * g->corners * 4;

#ifdef HAVE_RHI
	if (rhi_active ())
	{
		rhi_model_t		m;

		m.first_index = (unsigned)g->firstindex;
		m.index_count = (unsigned)g->numindexes;
		m.texcoords = (unsigned)g->texcoords;
		m.pose = (unsigned)pose;
		m.old_pose = (unsigned)oldpose;
		m.vertices = (unsigned)g->corners;
		m.rows = gpu.rows[0];
		return rhi_model (&m);
	}
#endif
#ifdef HAVE_OPENGL
	GL_GpuFlush ();
	GLX_ProgramOn (RHI_SHADER_MODEL, gpu.rows[0], RHI_MODEL_ROWS - RHI_MODEL_MOTION, gpu.lastshade);
	glx.BindBuffer (GPU_ARRAY_BUFFER, glx.buffers[0]);
	glx.BindBuffer (GPU_ELEMENT_ARRAY_BUFFER, glx.buffers[1]);
	/* (generic attribute 0 is the vertex array's other name) */
	glx.ArrayOff (GL_VERTEX_ARRAY);
	glx.AttribPointer (0, 4, GL_UNSIGNED_BYTE, GL_TRUE, 4, GLX_At (pose));
	glx.AttribPointer (1, 4, GL_UNSIGNED_BYTE, GL_TRUE, 4, GLX_At (oldpose));
	glx.AttribPointer (2, 2, GL_FLOAT, GL_FALSE, 8, GLX_At (g->texcoords));
	glx.EnableAttrib (0);
	glx.EnableAttrib (1);
	glx.EnableAttrib (2);
	qglDrawElements (GL_TRIANGLES, g->numindexes, GPU_UNSIGNED_INT, GLX_At (g->firstindex * (int)sizeof(unsigned)));
	glx.DisableAttrib (0);
	glx.DisableAttrib (1);
	glx.DisableAttrib (2);
	glx.ArrayOn (GL_VERTEX_ARRAY);
	glx.models++;
	glx.BindBuffer (GPU_ELEMENT_ARRAY_BUFFER, 0);
	glx.BindBuffer (GPU_ARRAY_BUFFER, 0);
	GLX_ProgramOff ();
#endif
	return true;
}

qboolean GL_GpuModel (const model_t *model, int frame, int oldframe, const float *move, const float *frontv,
	const float *backv, const float *shade, const float *light, float alpha)
{
	int		i;

	gpu.last = NULL;
	if (!GPU_HAS (RHI_SHADER_MODEL) || !model || !model->gpu.corners)
		return false;
	for (i=0 ; i<3 ; i++)
	{
		gpu.rows[0][i] = move[i];
		/* (the poses' bytes come as 0 to 1) */
		gpu.rows[1][i] = frontv[i] * 255;
		gpu.rows[2][i] = backv[i] * 255;
		gpu.rows[3][i] = light[i];
	}
	/* (as a vertex's is packed) */
	alpha = alpha < 0 ? 0 : alpha > 1 ? 1 : alpha;
	gpu.rows[0][3] = (float)floor (alpha*255 + 0.5f) / 255;
	memcpy (gpu.rows[RHI_MORE_TABLE], shade, 41*4*sizeof(float));
	gpu.last = &model->gpu;
	gpu.lastframe = frame;
	gpu.lastoldframe = oldframe;
	gpu.lastshade = shade;
	if (GL_GpuModelDraw ())
		return true;
	gpu.last = NULL;
	return false;
}

/* What flattens the entity's model on the floor under it: as
 * GL_DrawAliasShadow does its vertices, then where the entity is, and the view */
static void GL_ShadowMatrix (float lheight, float height, float *out)
{
	const vec_t	*org = currententity->origin;
	double		turn = currententity->angles[1] * M_PI / 180.0;
	float		c = cos (turn), s = sin (turn);
	float		x = -shadevector[0], y = -shadevector[1];
	float		m[4][4];	/* by columns, as OpenGL's */
	int			i, j;

	memset (m, 0, sizeof(m));
	m[0][0] = c;
	m[0][1] = s;
	m[1][0] = -s;
	m[1][1] = c;
	m[2][0] = c*x - s*y;
	m[2][1] = s*x + c*y;
	m[3][0] = m[2][0]*lheight + org[0];
	m[3][1] = m[2][1]*lheight + org[1];
	m[3][2] = height + org[2];
	m[3][3] = 1;
	for (i=0 ; i<4 ; i++)
		for (j=0 ; j<4 ; j++)
			out[i*4 + j] = r_world_matrix[j]*m[i][0] + r_world_matrix[4 + j]*m[i][1]
				+ r_world_matrix[8 + j]*m[i][2] + r_world_matrix[12 + j]*m[i][3];
}

qboolean GL_GpuModelShadow (float lheight, float height)
{
	float	matrix[16];

	if (!gpu.last)
		return false;
	gpu.rows[3][0] = gpu.rows[3][1] = gpu.rows[3][2] = 0;
	gpu.rows[0][3] = 128/255.0f;
	GL_ShadowMatrix (lheight, height, matrix);
	qglPushMatrix ();
	qglLoadMatrixf (matrix);
	GL_GpuModelDraw ();
	qglPopMatrix ();
	return true;
}

qboolean GL_GpuParticles (int count, const particle_t *particles, const unsigned *colours, const float *up, const float *right)
{
	float		rows[RHI_PARTICLE_ROWS][4];
	byte		color[4];
	int			i;

	if (!GPU_HAS (RHI_SHADER_PARTICLE) || count <= 0)
		return false;
	memset (rows, 0, sizeof(rows));
	for (i=0 ; i<3 ; i++)
	{
		rows[0][i] = up[i];
		rows[1][i] = right[i];
		rows[2][i] = vpn[i];
		rows[3][i] = r_origin[i];
	}
#ifdef HAVE_RHI
	if (rhi_active ())
	{
		rhi_particle_t	*out = rhi_particles_begin ((unsigned)count);
		float			c[4];

		if (!out)
			return false;
		for (i=0 ; i<count ; i++, out++)
		{
			memcpy (color, &colours[particles[i].color], 4);
			c[0] = color[0] / 255.0f;
			c[1] = color[1] / 255.0f;
			c[2] = color[2] / 255.0f;
			c[3] = particles[i].alpha;
			out->x = particles[i].origin[0];
			out->y = particles[i].origin[1];
			out->z = particles[i].origin[2];
			out->color = rhi_color (c);
		}
		rhi_particles_end ((unsigned)count, (unsigned)gpu.corners, rows[0]);
		return true;
	}
#endif
#ifdef HAVE_OPENGL
	{
		float	*out = gVertexBuffer;
		float	alpha;

		GL_GpuFlush ();
		for (i=0 ; i<count ; i++, out+=4)
		{
			memcpy (color, &colours[particles[i].color], 4);
			alpha = particles[i].alpha;
			color[3] = (byte)(alpha <= 0 ? 0 : alpha >= 1 ? 255 : alpha*255 + 0.5f);
			VectorCopy (particles[i].origin, out);
			memcpy (&out[3], color, 4);
		}
		GLX_ProgramOn (RHI_SHADER_PARTICLE, rows[0], RHI_PARTICLE_ROWS, NULL);
		glx.ArrayOff (GL_VERTEX_ARRAY);
		glx.BindBuffer (GPU_ARRAY_BUFFER, glx.buffers[0]);
		glx.AttribPointer (0, 2, GL_FLOAT, GL_FALSE, 8, GLX_At (gpu.corners));
		glx.BindBuffer (GPU_ARRAY_BUFFER, 0);
		glx.AttribPointer (1, 3, GL_FLOAT, GL_FALSE, 16, gVertexBuffer);
		glx.AttribPointer (2, 4, GL_UNSIGNED_BYTE, GL_TRUE, 16, &gVertexBuffer[3]);
		glx.EnableAttrib (0);
		glx.EnableAttrib (1);
		glx.EnableAttrib (2);
		glx.AttribDivisor (1, 1);
		glx.AttribDivisor (2, 1);
		glx.DrawInstances (GL_TRIANGLES, 0, 3, count);
		glx.AttribDivisor (1, 0);
		glx.AttribDivisor (2, 0);
		glx.DisableAttrib (0);
		glx.DisableAttrib (1);
		glx.DisableAttrib (2);
		glx.ArrayOn (GL_VERTEX_ARRAY);
		GLX_ProgramOff ();
		gVertexBuffer = out;
		glx.particles += count;
	}
#endif
	return true;
}
