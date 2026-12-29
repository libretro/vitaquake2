/*
 * ref_gl over Vulkan, Direct3D 9, 11 and 12, deko3d and Metal.
 *
 * ref_gl draws through the qgl function table. rhi_qgl.c fills that table
 * with a fixed-function state tracker (matrix stacks, client arrays,
 * texture environment) that turns what ref_gl draws into indexed triangle
 * batches, and a backend (rhi_vulkan.c, rhi_d3d9.c, rhi_d3d11.c,
 * rhi_d3d12.c, rhi_deko3d.c, rhi_metal.c) draws those.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#ifndef RHI_H
#define RHI_H

#include <stddef.h>
#include <boolean.h>
#include <retro_common_api.h>
#include <libretro.h>

RETRO_BEGIN_DECLS

/* Texture numbers ref_gl binds: 0 (cinematics), the lightmaps, the scrap
 * and the images. The last slot is the white texel untextured draws use. */
#define RHI_MAX_TEXTURES 2304
#define RHI_TEX_WHITE    (RHI_MAX_TEXTURES - 1)

/* A frame's geometry: no more than ref_gl's own buffers hold. */
#define RHI_MAX_VERTICES 400000
#define RHI_MAX_INDICES  1200000
#define RHI_MAX_BATCHES  16384

/* The order Direct3D 9's fixed function wants (position, diffuse, tex). */
typedef struct rhi_vertex
{
   float x, y, z;
   uint32_t color;
   float u, v;
} rhi_vertex_t;

/* Pipeline key. Depth is tested LEQUAL; stencil is the shadows' (EQUAL 1,
 * read mask 2, INCR on pass). */
#define RHI_BLEND_NONE     0
#define RHI_BLEND_ALPHA    1 /* SRC_ALPHA, ONE_MINUS_SRC_ALPHA */
#define RHI_BLEND_ADD      2 /* ONE, ONE */
#define RHI_BLEND_MODULATE 3 /* ZERO, SRC_COLOR */
#define RHI_KEY_BLEND_MASK 0x03
#define RHI_KEY_DEPTH_TEST  (1 << 2)
#define RHI_KEY_DEPTH_WRITE (1 << 3)
#define RHI_CULL_NONE  0
#define RHI_CULL_FRONT 1 /* GL_FRONT: counter-clockwise faces go */
#define RHI_CULL_BACK  2
#define RHI_KEY_CULL_SHIFT 4
#define RHI_KEY_CULL_MASK  (3 << RHI_KEY_CULL_SHIFT)
#define RHI_KEY_STENCIL     (1 << 6)
#define RHI_KEY_COUNT 128
#define RHI_KEY_VALID(k) ((((k) & RHI_KEY_CULL_MASK) != RHI_KEY_CULL_MASK) \
      && (((k) & RHI_KEY_DEPTH_TEST) || !((k) & RHI_KEY_DEPTH_WRITE)))

/* Samplers: min filter (GL's six) + 6 * (mag linear). All repeat. */
#define RHI_SAMPLER_COUNT 12
#define RHI_SAMPLER_MIN(s) ((s) % 6) /* 0 N, 1 L, 2 N_mip_N, 3 L_mip_N, 4 N_mip_L, 5 L_mip_L */
#define RHI_SAMPLER_MAG_LINEAR(s) ((s) >= 6)

/* What a batch's shaders read: ten rows of four floats.
 *  0..3  clip = rows . (position, 1), this frame's jitter in it
 *  4..7  the same for where the vertex was the frame before, unjittered
 *  8     x, y: jitter as a fraction of clip w; z: alpha reference (a
 *        fragment passes when its alpha is greater); w: mip bias
 *  9     the motion target gets (motion * x + y, y, z): both targets
 *        blend alike (Vulkan has independent blending only as a device
 *        feature), so a blended batch writes what its blend leaves the
 *        motion behind it unchanged with */
#define RHI_CONSTANT_FLOATS 40

/* What lies on the GPU: the level's faces and its models' poses, put there
 * when the level loads (fixed_begin), and drawn from there by a vertex
 * shader of their own. The rows from 10 on are theirs: the top of
 * tools/shadergen/shadergen.c has what each is. */
#define RHI_SHADER_BASE     0 /* rhi_vertex_t: a frame's, or the level's faces */
#define RHI_SHADER_WARP     1 /* the level's water, and its faces in one colour */
#define RHI_SHADER_MODEL    2
#define RHI_SHADER_PARTICLE 3
#define RHI_SHADER_COUNT    4
#define RHI_MORE_ROWS       68
#define RHI_MORE_TABLE      4  /* of those, the first of the table's */
#define RHI_WARP_ROWS       68
#define RHI_MODEL_ROWS      48
#define RHI_MODEL_MOTION    3  /* of those, the last ones: for the motion vectors */
#define RHI_PARTICLE_ROWS   4
/* The keys each is drawn with, and has pipelines for: all of them; those
 * of what is in the level's depth, opaque or blended by its alpha; those
 * and the shadows'; the particles' own */
#define RHI_SHADER_KEY_VALID(shader, k) (RHI_KEY_VALID(k) && ((shader) == RHI_SHADER_BASE \
      || (((k) & RHI_KEY_DEPTH_TEST) && ((k) & RHI_KEY_BLEND_MASK) <= RHI_BLEND_ALPHA \
         && ((shader) == RHI_SHADER_MODEL || !((k) & RHI_KEY_STENCIL)) \
         && ((shader) != RHI_SHADER_PARTICLE \
            || (((k) & RHI_KEY_BLEND_MASK) == RHI_BLEND_ALPHA && !((k) & RHI_KEY_DEPTH_WRITE))))))

/* A particle: an instance of three corners */
typedef struct rhi_particle
{
   float x, y, z;
   uint32_t color;
} rhi_particle_t;

typedef struct rhi_draw
{
   unsigned key;
   unsigned shader;
   unsigned texture;
   unsigned sampler;
   unsigned first_index;
   unsigned index_count;
   /* the vertices the indices reach */
   unsigned first_vertex;
   unsigned vertex_count;
   /* target pixels, y down */
   float viewport[4];
   float depth_min, depth_max;
   int scissor[4];
   float constants[RHI_CONSTANT_FLOATS];
   /* the vertices are the fixed ones (rhi_vertex_t from their start; the
    * indices are the frame's); a model's indices are the fixed ones too */
   bool fixed;
   /* MODEL: where in the fixed vertices its texture coordinates (two
    * floats) and four poses (four bytes) are: this frame's and its old
    * one, and those of the frame before. PARTICLE: where in them the
    * corners (two floats) are, and in the frame's vertices the instances;
    * its indices, 0, 1 and 2, are the first of the fixed ones, for an API
    * that has instances only with indices */
   unsigned streams[5];
   unsigned instances;
   /* the rows from 10 on */
   const float *more;
   unsigned more_rows;
} rhi_draw_t;

#define RHI_CLEAR_COLOR   1
#define RHI_CLEAR_DEPTH   2
#define RHI_CLEAR_STENCIL 4

typedef struct rhi_frame
{
   /* in */
   unsigned width, height;
   bool motion; /* the upscaler takes this frame: draw motion vectors */
   /* out: where the frame's geometry is written */
   rhi_vertex_t *vertices;
   uint32_t *indices;
} rhi_frame_t;

/* Clip space and vertex colour conventions of a backend */
#define RHI_CAP_CLIP_Y_DOWN  (1 << 0)
#define RHI_CAP_COLOR_BGRA   (1 << 1)
#define RHI_CAP_HALF_PIXEL   (1 << 2)
/* Hands depth and motion vectors to the frontend's upscaler */
#define RHI_CAP_UPSCALER     (1 << 3)
/* Clears whole targets only: the state tracker draws a rectangle for a
 * clear of part of the colour */
#define RHI_CAP_NO_CLEAR_RECT (1 << 4)

typedef struct rhi_backend
{
   const char *name;
   enum retro_hw_context_type context_type;
   unsigned caps;
   /* Before SET_HW_RENDER: version and negotiation */
   void (*setup)(struct retro_hw_render_callback *cb, retro_environment_t env);
   /* The frontend's context came or went. Everything a frame needs,
    * pipelines included, is made in reset. */
   bool (*reset)(retro_environment_t env, retro_log_printf_t log);
   void (*destroy)(void);
   bool (*frame_begin)(rhi_frame_t *frame);
   /* NULL, or whether frame_begin would start a frame without waiting for
    * the GPU. Asked before a frame of play is drawn; never waits. */
   bool (*frame_ready)(void);
   /* Submits and, with @picture, hands the picture (and, with @inputs,
    * the upscaler's images in inputs->depth and motion_vectors) to the
    * frontend; the caller then calls retro_video_refresh_t. Without
    * @picture nothing was drawn or cleared - a frame of texture uploads -
    * and the frontend keeps what it has, which is not touched until
    * something is drawn: no target is cleared before the first draw. */
   void (*frame_end)(struct retro_hw_upscaler_inputs *inputs, bool picture);
   /* @pixels: RGBA8, the levels one after another, each half the one
    * before (at least 1) */
   void (*texture_image)(unsigned slot, unsigned width, unsigned height,
         unsigned levels, const uint32_t *pixels);
   void (*texture_sub)(unsigned slot, unsigned x, unsigned y,
         unsigned width, unsigned height, const uint32_t *pixels);
   void (*texture_free)(unsigned slot);
   /* @rect: target pixels, y down; NULL the whole target */
   void (*clear)(unsigned mask, const float *color, const int *rect);
   void (*draw)(const rhi_draw_t *draw);
   /* NULL where the frame's geometry memory stays good for the whole
    * frame.  Otherwise a draw takes it back, and this lends it again
    * (@frame's vertices and indices, which may have moved) before the
    * next vertex is written.  The memory is written and never read. */
   void (*geometry_map)(rhi_frame_t *frame);
   /* Which shaders beside the first the device has, a bit each; asked
    * after reset. NULL: none, and nothing is kept on the GPU. */
   unsigned (*shaders)(void);
   /* Inside a frame: memory for so much geometry that stays, in place of
    * what there was, to be written once (never read) and then handed
    * over. False: there is none, and the backend keeps nothing. */
   bool (*fixed_begin)(size_t vertex_bytes, size_t indices, void **vertices, uint32_t **index);
   bool (*fixed_end)(void);
} rhi_backend_t;

extern const rhi_backend_t rhi_backend_vulkan;
extern const rhi_backend_t rhi_backend_d3d9;
extern const rhi_backend_t rhi_backend_d3d11;
extern const rhi_backend_t rhi_backend_d3d12;
extern const rhi_backend_t rhi_backend_deko3d;
extern const rhi_backend_t rhi_backend_metal;

/* The backend of a renderer option's value ("vulkan", "d3d9", "d3d11",
 * "d3d12", "deko3d", "metal"), NULL when this build has none of that name */
const rhi_backend_t *rhi_backend_find(const char *name);
/* ...and of the frontend's preferred context type */
const rhi_backend_t *rhi_backend_for_context(unsigned context_type);

/* Points the qgl table at the state tracker, drawing with @backend */
void rhi_install(const rhi_backend_t *backend);
const rhi_backend_t *rhi_active(void);

/* None is: what is drawn from here on is with OpenGL itself, or in software */
void rhi_uninstall(void);

bool rhi_context_reset(retro_environment_t env, retro_log_printf_t log);
void rhi_context_destroy(void);
bool rhi_context_ready(void);

/* A frame of @width x @height virtual pixels (what ref_gl lays out in):
 * drawn at that size, or at the size the frontend's upscaler asks for.
 * rhi_frame_end returns false when there is no picture to show. */
void rhi_frame_begin(unsigned width, unsigned height, float frame_time_ms);
bool rhi_frame_end(unsigned *width, unsigned *height);
/* Whether the frame just ended was drawn at the size the frontend's
 * upscaler asked for, not the one given to rhi_frame_begin. */
bool rhi_upscaling(void);
/* False while the GPU still has every frame the renderer can record: one
 * drawn now would wait for it. Never waits. */
bool rhi_frame_ready(void);
/* Memory for @texels RGBA texels that the next glTexImage2D of that size
 * may be given as its pixels: they are then not copied on the way to the
 * backend. Good until that call. NULL without a backend or the memory. */
uint32_t *rhi_texture_lend(size_t texels);

/* ref_gl tells what it draws, for motion vectors: the view just set up
 * (@world: the map's own, not a model preview), and the entity the draws
 * that follow belong to (0: none, or one that keeps no place) */
void rhi_view(const float *modelview, bool world);
void rhi_entity(int key);
/* The next picture does not follow the one before: another state of the game
 * is loaded, and the upscaler keeps nothing of what it had */
void rhi_view_jumps(void);

/* --- what lies on the GPU (ref_gl/gl_gpu.c) ---
 * Each says whether it can: what cannot be drawn so is drawn from the
 * arrays, as OpenGL 1.1 draws it. */

/* Memory for the level's geometry, NULL without; handed over by _end,
 * which says which shaders can draw from it (a bit each; the first's bit
 * is the level's faces drawn as they are) */
void *rhi_fixed_begin(size_t vertex_bytes, size_t indices, uint32_t **index);
unsigned rhi_fixed_end(void);
/* A fan of @count of the level's vertices, in the state and colour set.
 * @warp: NULL, or a water's rows, but for the colour */
bool rhi_fan(unsigned first, unsigned count, const float *warp);
typedef struct rhi_model
{
   unsigned first_index, index_count;
   unsigned texcoords, pose, old_pose; /* bytes into the fixed vertices */
   unsigned vertices;
   const float *rows;                  /* RHI_MODEL_ROWS less the last three */
} rhi_model_t;
bool rhi_model(const rhi_model_t *model);
/* Memory for @count particles, NULL without; drawn by _end with their
 * rows. Nothing else is drawn between the two. */
rhi_particle_t *rhi_particles_begin(unsigned count);
void rhi_particles_end(unsigned count, unsigned corners, const float *rows);
/* A colour as a vertex has it */
uint32_t rhi_color(const float *rgba);

RETRO_END_DECLS

#endif
