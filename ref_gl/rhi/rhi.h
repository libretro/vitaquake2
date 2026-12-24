/*
 * ref_gl over Vulkan, Direct3D 9, 11 and 12, and deko3d.
 *
 * ref_gl draws through the qgl function table. rhi_qgl.c fills that table
 * with a fixed-function state tracker (matrix stacks, client arrays,
 * texture environment) that turns what ref_gl draws into indexed triangle
 * batches, and a backend (rhi_vulkan.c, rhi_d3d9.c, rhi_d3d11.c,
 * rhi_d3d12.c, rhi_deko3d.c) draws those.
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

typedef struct rhi_draw
{
   unsigned key;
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
} rhi_backend_t;

extern const rhi_backend_t rhi_backend_vulkan;
extern const rhi_backend_t rhi_backend_d3d9;
extern const rhi_backend_t rhi_backend_d3d11;
extern const rhi_backend_t rhi_backend_d3d12;
extern const rhi_backend_t rhi_backend_deko3d;

/* The backend of a renderer option's value ("vulkan", "d3d9", "d3d11",
 * "d3d12", "deko3d"), NULL when this build has none of that name */
const rhi_backend_t *rhi_backend_find(const char *name);
/* ...and of the frontend's preferred context type */
const rhi_backend_t *rhi_backend_for_context(unsigned context_type);

/* Points the qgl table at the state tracker, drawing with @backend */
void rhi_install(const rhi_backend_t *backend);
const rhi_backend_t *rhi_active(void);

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

RETRO_END_DECLS

#endif
