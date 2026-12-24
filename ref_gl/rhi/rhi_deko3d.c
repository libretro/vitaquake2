/*
 * ref_gl's batches on deko3d (Nintendo Switch, and drako3d on the Switch
 * 2), through libretro's deko3d interface (libretro_deko3d.h): on the
 * frontend's device, with a queue of the core's own. The library is the
 * frontend's as well: its functions are referred to weakly, and a frontend
 * that has none of it gets no such context asked for.
 *
 * One colour image per sync index is drawn into and handed to the
 * frontend as it is (set_image), behind a fence. What a frame is recorded
 * with is not the index's: the frontend can ask for the same index twice
 * with the first frame still on the GPU (a frame it skips while
 * fast-forwarding), so that comes from a ring gone by its own fences.
 * There are no pipelines: a key's state is a few words of a frame's
 * commands. The shaders are DKSH kept in shaders/q2_dksh.inc, and the
 * Switch 2's, for another GPU, in shaders/q2_dksh2.inc.
 *
 * The device's origin is the upper left: clip space's y points up, as
 * OpenGL's, and a picture's top row is its first.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#ifdef HAVE_DEKO3D

#include <malloc.h>
#include <stdlib.h>
#include <string.h>

#include <libretro_deko3d.h>

#include "rhi.h"
#ifdef __SWITCH2__
#include "shaders/q2_dksh2.inc"
#else
#include "shaders/q2_dksh.inc"
#endif

/* Every function of deko3d's that is called here */
#define DK_LIBRARY(F) \
    F(dkCmdBufAddMemory) F(dkCmdBufBarrier) F(dkCmdBufBindBlendStates) F(dkCmdBufBindColorState) \
    F(dkCmdBufBindColorWriteState) F(dkCmdBufBindDepthStencilState) F(dkCmdBufBindIdxBuffer) \
    F(dkCmdBufBindImageDescriptorSet) F(dkCmdBufBindRasterizerState) F(dkCmdBufBindRenderTargets) \
    F(dkCmdBufBindSamplerDescriptorSet) F(dkCmdBufBindShaders) F(dkCmdBufBindTextures) \
    F(dkCmdBufBindUniformBuffers) F(dkCmdBufBindVtxAttribState) F(dkCmdBufBindVtxBufferState) \
    F(dkCmdBufBindVtxBuffers) F(dkCmdBufClear) F(dkCmdBufClearColor) F(dkCmdBufClearDepthStencil) \
    F(dkCmdBufCopyBufferToImage) F(dkCmdBufCreate) F(dkCmdBufDestroy) F(dkCmdBufDraw) \
    F(dkCmdBufDrawIndexed) F(dkCmdBufFinishList) F(dkCmdBufPushConstants) F(dkCmdBufSetScissors) F(dkCmdBufSetStencil) \
    F(dkCmdBufSetViewports) F(dkFenceWait) F(dkImageDescriptorInitialize) F(dkImageInitialize) \
    F(dkImageLayoutGetAlignment) F(dkImageLayoutGetSize) F(dkImageLayoutInitialize) F(dkMemBlockCreate) \
    F(dkMemBlockDestroy) F(dkMemBlockGetCpuAddr) F(dkMemBlockGetGpuAddr) F(dkQueueCreate) F(dkQueueDestroy) \
    F(dkQueueFlush) F(dkQueueIsInErrorState) F(dkQueueSignalFence) F(dkQueueSubmitCommands) \
    F(dkQueueWaitIdle) F(dkSamplerDescriptorInitialize) F(dkShaderInitialize) F(dkShaderIsValid)

#pragma weak dkCmdBufAddMemory
#pragma weak dkCmdBufBarrier
#pragma weak dkCmdBufBindBlendStates
#pragma weak dkCmdBufBindColorState
#pragma weak dkCmdBufBindColorWriteState
#pragma weak dkCmdBufBindDepthStencilState
#pragma weak dkCmdBufBindIdxBuffer
#pragma weak dkCmdBufBindImageDescriptorSet
#pragma weak dkCmdBufBindRasterizerState
#pragma weak dkCmdBufBindRenderTargets
#pragma weak dkCmdBufBindSamplerDescriptorSet
#pragma weak dkCmdBufBindShaders
#pragma weak dkCmdBufBindTextures
#pragma weak dkCmdBufBindUniformBuffers
#pragma weak dkCmdBufBindVtxAttribState
#pragma weak dkCmdBufBindVtxBufferState
#pragma weak dkCmdBufBindVtxBuffers
#pragma weak dkCmdBufClear
#pragma weak dkCmdBufClearColor
#pragma weak dkCmdBufClearDepthStencil
#pragma weak dkCmdBufCopyBufferToImage
#pragma weak dkCmdBufCreate
#pragma weak dkCmdBufDestroy
#pragma weak dkCmdBufDraw
#pragma weak dkCmdBufDrawIndexed
#pragma weak dkCmdBufFinishList
#pragma weak dkCmdBufPushConstants
#pragma weak dkCmdBufSetScissors
#pragma weak dkCmdBufSetStencil
#pragma weak dkCmdBufSetViewports
#pragma weak dkFenceWait
#pragma weak dkImageDescriptorInitialize
#pragma weak dkImageInitialize
#pragma weak dkImageLayoutGetAlignment
#pragma weak dkImageLayoutGetSize
#pragma weak dkImageLayoutInitialize
#pragma weak dkMemBlockCreate
#pragma weak dkMemBlockDestroy
#pragma weak dkMemBlockGetCpuAddr
#pragma weak dkMemBlockGetGpuAddr
#pragma weak dkQueueCreate
#pragma weak dkQueueDestroy
#pragma weak dkQueueFlush
#pragma weak dkQueueIsInErrorState
#pragma weak dkQueueSignalFence
#pragma weak dkQueueSubmitCommands
#pragma weak dkQueueWaitIdle
#pragma weak dkSamplerDescriptorInitialize
#pragma weak dkShaderInitialize
#pragma weak dkShaderIsValid

#define MAX_SYNC 8
#define STAGING_CHUNK (4u << 20)
#define MAX_GARBAGE 4096
#define DESCRIPTORS (RHI_MAX_TEXTURES * 2)

/* A frame's commands: chunks of this much. One is made with the slot;
 * more than 4096 batches or copies in a frame take another, which is
 * kept. deko3d ends the process when a command finds no room, so room is
 * made sure of first: the most a step here records is 880 bytes to open
 * a pass, 820 to draw, 1120 more with rows of its own, and 160 to copy
 * (deko3d's own reservations). */
#define COMMAND_CHUNK (2u << 20)
#define COMMAND_CHUNKS 8
#define PASS_BYTES 2048
#define DRAW_BYTES 1024
#define MORE_BYTES 1280
#define STEP_BYTES (DRAW_BYTES + MORE_BYTES) /* the most a step is */
#define COPY_BYTES 512

/* The copy engine runs beside the 3D engine, and only a full barrier has
 * one wait for the other. It is two pieces of the list deko3d keeps, in runs
 * of 1 KB with room for 62, of which dkCmdBufClear loses all but the last:
 * after this many the slot goes on in a list of its own. */
#define LIST_WAITS 24

/* The constants the shaders read, of one block: a vertex shader's four
 * rows and those of its own (rhi.h's from 10 on), and the fragment
 * shader's alpha reference */
#define UNIFORM_ROWS (4 * 4 * (uint32_t)sizeof(float))
#define UNIFORM_FRAGMENT ALIGN(UNIFORM_ROWS + RHI_MORE_ROWS * 4 * (uint32_t)sizeof(float), (uint32_t)DK_UNIFORM_BUF_ALIGNMENT)
#define UNIFORM_BYTES (UNIFORM_FRAGMENT + DK_UNIFORM_BUF_ALIGNMENT)

#define ALIGN(v, a) (((v) + ((a) - 1)) & ~((a) - 1))

/* Memory the core allocated and the GPU sees. (deko3d would allocate it
 * itself, and end the process when there is none.) */
typedef struct dk_memory
{
   DkMemBlock block;
   void *storage;
   unsigned char *cpu;
   DkGpuAddr gpu;
} dk_memory;

/* Where an image lies: in memory of its own, or in a block */
typedef struct dk_place
{
   dk_memory memory;
   unsigned block;         /* 1 + the block's index, 0 with memory of its own */
   uint32_t offset, size;
} dk_place;

/* Textures' memory: blocks that textures are placed in. A level's
 * textures are of a few sizes, so what one leaves is kept by size for the
 * next of that size; a block with nothing left in it starts over. */
#define POOL_BLOCK  (16u << 20)
#define POOL_BLOCKS 64
#define POOL_HOLES  1024

typedef struct
{
   dk_memory memory;
   unsigned live;
   uint32_t used;
} dk_block;

typedef struct
{
   unsigned block;
   uint32_t offset, size;
} dk_hole;

typedef struct dk_texture
{
   DkImage image;
   dk_place place;
   unsigned descriptor;    /* 1 + its index, 0 when there is no texture */
   unsigned width, height, levels;
} dk_texture;

typedef struct dk_staging
{
   dk_memory memory;
   unsigned capacity, used;
   struct dk_staging *next;
} dk_staging;

typedef struct dk_garbage
{
   dk_place place;
   unsigned descriptor;
} dk_garbage;

/* What one sync index owns: what the frontend is handed, which it may
 * hold until the index comes round again */
typedef struct dk_target
{
   unsigned width, height;
   DkImage color, depth;
   dk_place color_place, depth_place;
} dk_target;

/* What one frame is recorded with: nothing here is touched until the
 * fence of the frame it last went out with has passed */
typedef struct dk_slot
{
   bool made;
   bool pending;
   unsigned serial;
   DkFence fence;
   DkCmdBuf cmd;
   dk_memory commands[COMMAND_CHUNKS];
   unsigned command_chunk, command_used, waits;
   dk_memory vertices, indices;
   dk_staging *staging;
   dk_garbage *garbage;
   unsigned garbage_count;
} dk_slot;

static struct
{
   const struct retro_hw_render_interface_deko3d *iface;
   retro_log_printf_t log;
   DkQueue queue;
   dk_memory code, uniforms, descriptors;
   DkShader vsh[RHI_SHADER_COUNT], fsh;
   /* the level's geometry: vertices, then indices */
   dk_memory fixed;
   uint32_t fixed_vertex_bytes;
   dk_texture textures[RHI_MAX_TEXTURES];
   unsigned free_descriptors[DESCRIPTORS];
   unsigned free_descriptor_count;
   dk_block blocks[POOL_BLOCKS];
   dk_hole holes[POOL_HOLES];
   unsigned hole_count;
   dk_slot slots[MAX_SYNC];
   dk_target targets[MAX_SYNC];
   dk_target *handed;      /* the one the frontend was last given */
   unsigned serial, next;
   /* what the queue has been given since textures were last copied into,
    * and since they were last drawn with: over frames, not within one */
   bool drawn, copied;
   /* the frame */
   dk_slot *cur;
   dk_target *target;
   bool pass_open;
   bool commands_full;
   unsigned draws;
   /* what the commands so far have bound */
   unsigned bound_key;
   DkResHandle bound_texture;
   DkViewport bound_viewport;
   DkScissor bound_scissor;
   float bound_rows[16];
   float bound_alpha;
   /* the shader, and the vertices and indices (0: the frame's own): -1
    * for none */
   int bound_shader, bound_vertices, bound_indices;
   /* retired outside a frame: the next frame takes them */
   dk_garbage *orphans;
   unsigned orphan_count;
} dk;

/* --- memory --- */

static bool memory_make(dk_memory *m, uint32_t size, uint32_t flags)
{
   DkMemBlockMaker maker;
   memset(m, 0, sizeof(*m));
   size = ALIGN(size, DK_MEMBLOCK_ALIGNMENT);
   m->storage = memalign(DK_MEMBLOCK_ALIGNMENT, size);
   if (!m->storage)
      return false;
   dkMemBlockMakerDefaults(&maker, dk.iface->device, size);
   maker.flags = flags;
   maker.storage = m->storage;
   m->block = dkMemBlockCreate(&maker);
   if (!m->block)
   {
      free(m->storage);
      m->storage = NULL;
      return false;
   }
   if (flags & DkMemBlockFlags_CpuAccessMask)
      m->cpu = (unsigned char *)dkMemBlockGetCpuAddr(m->block);
   m->gpu = dkMemBlockGetGpuAddr(m->block);
   return true;
}

/* Memory the CPU writes and the GPU reads in place */
static bool buffer_make(dk_memory *m, uint32_t size)
{
   return memory_make(m, size, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
}

static void memory_free(dk_memory *m)
{
   if (m->block)
      dkMemBlockDestroy(m->block);
   free(m->storage);
   memset(m, 0, sizeof(*m));
}

/* A place for @size bytes in the blocks: a hole of that size, the end of
 * a block with room, or a new block. */
static bool pool_take(uint32_t size, uint32_t align, dk_place *p)
{
   unsigned i;
   if (size > POOL_BLOCK / 4)
      return false;
   for (i = 0; i < dk.hole_count; i++)
   {
      const dk_hole *h = &dk.holes[i];
      if (h->size == size && !(h->offset % align))
      {
         p->block = h->block + 1;
         p->offset = h->offset;
         p->size = size;
         dk.holes[i] = dk.holes[--dk.hole_count];
         dk.blocks[p->block - 1].live++;
         return true;
      }
   }
   for (i = 0; i < POOL_BLOCKS; i++)
   {
      dk_block *b = &dk.blocks[i];
      uint32_t at;
      if (!b->memory.block)
      {
         if (!memory_make(&b->memory, POOL_BLOCK, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image))
            return false;
         b->used = 0;
         b->live = 0;
      }
      at = ALIGN(b->used, align);
      if (at + size > POOL_BLOCK)
         continue;
      b->used = at + size;
      b->live++;
      p->block = i + 1;
      p->offset = at;
      p->size = size;
      return true;
   }
   return false;
}

static void pool_give(const dk_place *p)
{
   dk_block *b = &dk.blocks[p->block - 1];
   unsigned i;
   if (b->live && --b->live)
   {
      /* (a list that is full forgets the place until its block empties) */
      if (dk.hole_count < POOL_HOLES)
      {
         dk_hole *h = &dk.holes[dk.hole_count++];
         h->block = p->block - 1;
         h->offset = p->offset;
         h->size = p->size;
      }
      return;
   }
   /* the block's last: it starts over */
   b->used = 0;
   for (i = 0; i < dk.hole_count; )
   {
      if (dk.holes[i].block == p->block - 1)
         dk.holes[i] = dk.holes[--dk.hole_count];
      else
         i++;
   }
}

static void place_free(dk_place *p)
{
   if (p->block)
      pool_give(p);
   memory_free(&p->memory);
   memset(p, 0, sizeof(*p));
}

/* @pooled: a texture, placed in the blocks when it fits them */
static bool image_make(DkImage *image, dk_place *p, DkImageFormat format, unsigned width, unsigned height,
      unsigned levels, uint32_t flags, bool pooled)
{
   DkImageLayoutMaker maker;
   DkImageLayout layout;
   uint32_t size, align;
   memset(p, 0, sizeof(*p));
   dkImageLayoutMakerDefaults(&maker, dk.iface->device);
   maker.flags = flags;
   maker.format = format;
   maker.dimensions[0] = width;
   maker.dimensions[1] = height;
   maker.mipLevels = levels;
   dkImageLayoutInitialize(&layout, &maker);
   size = (uint32_t)dkImageLayoutGetSize(&layout);
   align = dkImageLayoutGetAlignment(&layout);
   if (pooled && pool_take(size, align, p))
      dkImageInitialize(image, &layout, dk.blocks[p->block - 1].memory.block, p->offset);
   else
   {
      if (!memory_make(&p->memory, size, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image))
         return false;
      dkImageInitialize(image, &layout, p->memory.block, 0);
   }
   return true;
}

/* Freed when this frame's fence has passed: frames already handed over
 * may still draw with it */
static void retire(dk_place *p, unsigned descriptor)
{
   dk_garbage *g;
   if (dk.cur && dk.cur->garbage_count < MAX_GARBAGE)
      g = &dk.cur->garbage[dk.cur->garbage_count++];
   else if (!dk.cur && dk.orphan_count < MAX_GARBAGE)
      g = &dk.orphans[dk.orphan_count++];
   else
   {
      /* (more retired in a frame than any level has textures) */
      dkQueueWaitIdle(dk.queue);
      place_free(p);
      if (descriptor)
         dk.free_descriptors[dk.free_descriptor_count++] = descriptor;
      return;
   }
   g->place = *p;
   g->descriptor = descriptor;
   memset(p, 0, sizeof(*p));
}

/* --- a sync index's own --- */

/* The picture is drawn into, then copied from by the frontend's 2D
 * engine */
static bool target_make(dk_target *t, unsigned width, unsigned height)
{
   if (dk.handed == t)
   {
      /* the frontend shows it again until it is given another: not once
       * its memory has gone */
      dk.iface->set_image(dk.iface->handle, NULL, NULL);
      dk.handed = NULL;
   }
   if (t->width)
   {
      retire(&t->color_place, 0);
      retire(&t->depth_place, 0);
   }
   t->width = t->height = 0;
   if (!image_make(&t->color, &t->color_place, DkImageFormat_RGBA8_Unorm, width, height, 1,
            DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine, false))
      return false;
   if (!image_make(&t->depth, &t->depth_place, DkImageFormat_Z24S8, width, height, 1,
            DkImageFlags_UsageRender | DkImageFlags_HwCompression, false))
   {
      place_free(&t->color_place);
      return false;
   }
   t->width = width;
   t->height = height;
   return true;
}

static dk_staging *staging_make(dk_slot *s, unsigned capacity);

static bool slot_make(dk_slot *s)
{
   DkCmdBufMaker maker;
   dkCmdBufMakerDefaults(&maker, dk.iface->device);
   s->cmd = dkCmdBufCreate(&maker);
   s->made = true;
   s->garbage = (dk_garbage *)calloc(MAX_GARBAGE, sizeof(dk_garbage));
   return s->cmd && s->garbage
      && buffer_make(&s->commands[0], COMMAND_CHUNK)
      && buffer_make(&s->vertices, RHI_MAX_VERTICES * (uint32_t)sizeof(rhi_vertex_t))
      && buffer_make(&s->indices, RHI_MAX_INDICES * (uint32_t)sizeof(uint32_t))
      && staging_make(s, STAGING_CHUNK);
}

static void garbage_empty(dk_garbage *garbage, unsigned *count)
{
   unsigned i;
   for (i = 0; i < *count; i++)
   {
      place_free(&garbage[i].place);
      if (garbage[i].descriptor)
         dk.free_descriptors[dk.free_descriptor_count++] = garbage[i].descriptor;
   }
   *count = 0;
}

static void slot_free(dk_slot *s)
{
   dk_staging *st, *next;
   unsigned i;
   if (s->garbage)
      garbage_empty(s->garbage, &s->garbage_count);
   free(s->garbage);
   for (st = s->staging; st; st = next)
   {
      next = st->next;
      memory_free(&st->memory);
      free(st);
   }
   memory_free(&s->vertices);
   memory_free(&s->indices);
   if (s->cmd)
      dkCmdBufDestroy(s->cmd);
   for (i = 0; i < COMMAND_CHUNKS; i++)
      memory_free(&s->commands[i]);
   memset(s, 0, sizeof(*s));
}

/* --- the frame --- */

/* Whether @bytes more of commands can be recorded: in the chunk there
 * is, or in the slot's next, made when no frame has needed it yet */
static bool commands_room(unsigned bytes)
{
   dk_slot *s = dk.cur;
   if (s->command_used + bytes > COMMAND_CHUNK)
   {
      if (dk.commands_full)
         return false;
      if (s->command_chunk + 1 >= COMMAND_CHUNKS
            || (!s->commands[s->command_chunk + 1].block
               && !buffer_make(&s->commands[s->command_chunk + 1], COMMAND_CHUNK)))
      {
         dk.commands_full = true;
         if (dk.log)
            dk.log(RETRO_LOG_WARN, "[deko3d] no memory for a frame's commands: part of it is not drawn\n");
         return false;
      }
      s->command_chunk++;
      s->command_used = 0;
      dkCmdBufAddMemory(s->cmd, s->commands[s->command_chunk].block, 0, COMMAND_CHUNK);
   }
   s->command_used += bytes;
   return true;
}

/* What was copied or drawn so far is finished before what comes next */
static void engines_wait(uint32_t invalidate)
{
   dk_slot *s = dk.cur;
   if (s->waits >= LIST_WAITS && s->command_used + 2 * STEP_BYTES <= COMMAND_CHUNK)
   {
      /* The queue has read the list when this returns. Its commands are
       * the GPU's to read, so the memory behind them is next. What was
       * bound stays bound. */
      dkQueueSubmitCommands(dk.queue, dkCmdBufFinishList(s->cmd));
      dkCmdBufClear(s->cmd);
      dkCmdBufAddMemory(s->cmd, s->commands[s->command_chunk].block, s->command_used,
            COMMAND_CHUNK - s->command_used);
      /* (the caller's step, counted already, is recorded in this one) */
      s->command_used += STEP_BYTES;
      s->waits = 0;
   }
   dkCmdBufBarrier(s->cmd, DkBarrier_Full, invalidate);
   s->waits++;
   dk.drawn = false;
   dk.copied = false;
}

static void scissor_set(int x, int y, int width, int height)
{
   DkScissor s;
   s.x = (uint32_t)x;
   s.y = (uint32_t)y;
   s.width = (uint32_t)width;
   s.height = (uint32_t)height;
   if (!memcmp(&s, &dk.bound_scissor, sizeof(s)))
      return;
   dkCmdBufSetScissors(dk.cur->cmd, 0, &s, 1);
   dk.bound_scissor = s;
}

/* What a frame draws into and with, before the first thing it draws */
static bool pass_ensure(void)
{
   DkImageView color, depth;
   DkColorWriteState writes;
   dk_slot *s = dk.cur;
   if (dk.pass_open)
      return true;
   if (!commands_room(PASS_BYTES))
      return false;
   dkImageViewDefaults(&color, &dk.target->color);
   dkImageViewDefaults(&depth, &dk.target->depth);
   dkCmdBufBindRenderTarget(s->cmd, &color, &depth);
   /* (a clear is within the scissor) */
   memset(&dk.bound_scissor, 0, sizeof(dk.bound_scissor));
   scissor_set(0, 0, (int)dk.target->width, (int)dk.target->height);
   dkCmdBufClearColorFloat(s->cmd, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 0.0f);
   dkCmdBufClearDepthStencil(s->cmd, true, 1.0f, 0xff, 1);

   dkCmdBufBindUniformBuffer(s->cmd, DkStage_Vertex, 0, dk.uniforms.gpu, UNIFORM_FRAGMENT);
   dkCmdBufBindUniformBuffer(s->cmd, DkStage_Fragment, 1, dk.uniforms.gpu + UNIFORM_FRAGMENT, DK_UNIFORM_BUF_ALIGNMENT);
   dkCmdBufBindSamplerDescriptorSet(s->cmd, dk.descriptors.gpu, RHI_SAMPLER_COUNT);
   dkCmdBufBindImageDescriptorSet(s->cmd,
         dk.descriptors.gpu + RHI_SAMPLER_COUNT * sizeof(DkSamplerDescriptor), DESCRIPTORS);
   dkColorWriteStateDefaults(&writes);
   dkCmdBufBindColorWriteState(s->cmd, &writes);
   /* the shadows' stencil test, the one there is: EQUAL 1 under 2 */
   dkCmdBufSetStencil(s->cmd, DkFace_FrontAndBack, 0xff, 1, 2);

   dk.bound_shader = dk.bound_vertices = dk.bound_indices = -1;
   dk.bound_key = ~0u;
   dk.bound_texture = ~0u;
   memset(&dk.bound_viewport, 0, sizeof(dk.bound_viewport));
   dk.pass_open = true;
   return true;
}

/* Whether the frame @s last went out with is off the GPU. Never waits. */
static bool slot_idle(dk_slot *s)
{
   if (s->pending && dkFenceWait(&s->fence, 0) == DkResult_Success)
      s->pending = false;
   return !s->pending;
}

/* One the GPU is done with. The frontend's index says nothing of that:
 * it stays where it is over every frame the frontend skips. Only with
 * every one still out is the oldest waited for, and a frame of play is
 * not begun then (deko3d_frame_ready): what is left to wait is a level
 * loading or a menu, whose uploads cannot be put off. */
static dk_slot *slot_take(void)
{
   unsigned i;
   dk_slot *oldest = NULL;
   /* in turn, so what each one holds on to is let go of in turn */
   for (i = 0; i < MAX_SYNC; i++)
   {
      dk_slot *s = &dk.slots[(dk.next + i) % MAX_SYNC];
      if (!s->made)
         continue;
      if (slot_idle(s))
      {
         dk.next = (unsigned)(s - dk.slots) + 1;
         return s;
      }
      if (!oldest || (int)(s->serial - oldest->serial) < 0)
         oldest = s;
   }
   if (!oldest || dkFenceWait(&oldest->fence, -1) != DkResult_Success)
      return NULL;
   oldest->pending = false;
   return oldest;
}

static bool deko3d_frame_ready(void)
{
   unsigned i, made = 0;
   for (i = 0; i < MAX_SYNC; i++)
   {
      if (!dk.slots[i].made)
         continue;
      made++;
      if (slot_idle(&dk.slots[i]))
         return true;
   }
   return !made;
}

/* What was recorded goes to the GPU, and the slot is its until the fence
 * has passed */
static void slot_send(dk_slot *s)
{
   /* (the fence is the 3D engine's; there is room, a copy left some) */
   if (dk.copied)
      engines_wait(DkInvalidateFlags_Image);
   dkQueueSubmitCommands(dk.queue, dkCmdBufFinishList(s->cmd));
   dkQueueSignalFence(dk.queue, &s->fence, true);
   dkQueueFlush(dk.queue);
   s->pending = true;
   s->serial = ++dk.serial;
   dk.cur = NULL;
   dk.target = NULL;
}

static bool deko3d_frame_begin(rhi_frame_t *frame)
{
   dk_staging *st;
   unsigned index;
   dk_slot *s;
   if (!dk.iface || dkQueueIsInErrorState(dk.queue))
      return false;
   /* the frontend is done with what this index was handed */
   dk.iface->wait_sync_index(dk.iface->handle);
   index = dk.iface->get_sync_index(dk.iface->handle);
   if (index >= MAX_SYNC)
      return false;
   s = slot_take();
   if (!s)
      return false;
   garbage_empty(s->garbage, &s->garbage_count);
   for (st = s->staging; st; st = st->next)
      st->used = 0;
   /* (cleared, it goes on in the last chunk it was given: the first
    * again) */
   dkCmdBufClear(s->cmd);
   dkCmdBufAddMemory(s->cmd, s->commands[0].block, 0, COMMAND_CHUNK);
   s->command_chunk = s->command_used = s->waits = 0;
   dk.cur = s;
   while (dk.orphan_count && s->garbage_count < MAX_GARBAGE)
      s->garbage[s->garbage_count++] = dk.orphans[--dk.orphan_count];
   dk.target = &dk.targets[index];
   if ((dk.target->width != frame->width || dk.target->height != frame->height)
         && !target_make(dk.target, frame->width, frame->height))
   {
      /* (what it was given to let go of may still be drawn with) */
      slot_send(s);
      if (dk.log)
         dk.log(RETRO_LOG_ERROR, "[deko3d] no memory for a picture of %ux%u\n", frame->width, frame->height);
      return false;
   }
   dk.pass_open = false;
   dk.commands_full = false;
   dk.draws = 0;
   frame->vertices = (rhi_vertex_t *)s->vertices.cpu;
   frame->indices = (uint32_t *)s->indices.cpu;
   return true;
}

static void deko3d_frame_end(struct retro_hw_upscaler_inputs *inputs, bool picture)
{
   dk_slot *s = dk.cur;
   dk_target *t = dk.target;
   (void)inputs;
   if (!s)
      return;
   /* (a frame with no picture never opened a pass: its target is as
    * it was) */
   if (picture)
      picture = pass_ensure();
   slot_send(s);
   if (picture)
   {
      struct retro_deko3d_image image;
      image.image = &t->color;
      image.x = image.y = 0;
      image.width = image.image_width = t->width;
      image.height = image.image_height = t->height;
      dk.iface->set_image(dk.iface->handle, &image, &s->fence);
      dk.handed = t;
   }
}

/* --- textures --- */

static dk_staging *staging_make(dk_slot *s, unsigned capacity)
{
   dk_staging *st = (dk_staging *)calloc(1, sizeof(*st));
   if (!st)
      return NULL;
   st->capacity = capacity;
   if (!buffer_make(&st->memory, st->capacity))
   {
      free(st);
      return NULL;
   }
   st->next = s->staging;
   s->staging = st;
   return st;
}

/* @size bytes of this frame's staging memory */
static void *staging_take(unsigned size, DkGpuAddr *gpu)
{
   dk_slot *s = dk.cur;
   dk_staging *st;
   void *at;
   size = ALIGN(size, 16u);
   for (st = s->staging; st; st = st->next)
   {
      if (st->capacity - st->used >= size)
         break;
   }
   if (!st)
   {
      /* a level's load of textures needs more chunks than a frame of
       * play ever does (the lightmaps a frame's lights change fit the
       * one each starts with): made here, and kept */
      st = staging_make(s, size > STAGING_CHUNK ? size : STAGING_CHUNK);
      if (!st)
         return NULL;
   }
   at = st->memory.cpu + st->used;
   *gpu = st->memory.gpu + st->used;
   st->used += size;
   return at;
}

static void texture_copy(const dk_texture *t, unsigned level, unsigned x, unsigned y, unsigned width, unsigned height,
      const uint32_t *pixels)
{
   DkCopyBuf from;
   DkImageView view;
   DkImageRect rect;
   void *dst = staging_take(width * height * 4, &from.addr);
   if (!dst || !commands_room(COPY_BYTES))
      return;
   memcpy(dst, pixels, (size_t)width * height * 4);
   /* (a frame may still sample what was there) */
   if (dk.drawn)
      engines_wait(0);
   from.rowLength = 0;
   from.imageHeight = 0;
   dkImageViewDefaults(&view, &t->image);
   view.mipLevelOffset = (uint8_t)level;
   rect.x = x;
   rect.y = y;
   rect.z = 0;
   rect.width = width;
   rect.height = height;
   rect.depth = 1;
   dkCmdBufCopyBufferToImage(dk.cur->cmd, &from, &view, &rect, 0);
   dk.copied = true;
}

static void texture_retire(dk_texture *t)
{
   if (t->descriptor)
      retire(&t->place, t->descriptor);
   memset(t, 0, sizeof(*t));
}

static void deko3d_texture_image(unsigned slot, unsigned width, unsigned height, unsigned levels, const uint32_t *pixels)
{
   dk_texture *t = &dk.textures[slot];
   unsigned level;
   if (!dk.cur)
      return;
   if (t->width != width || t->height != height || t->levels != levels)
   {
      DkImageDescriptor *set = (DkImageDescriptor *)(void *)(dk.descriptors.cpu
            + RHI_SAMPLER_COUNT * sizeof(DkSamplerDescriptor));
      DkImageView view;
      texture_retire(t);
      if (!dk.free_descriptor_count
            || !image_make(&t->image, &t->place, DkImageFormat_RGBA8_Unorm, width, height, levels, 0, true))
      {
         memset(t, 0, sizeof(*t));
         return;
      }
      t->descriptor = dk.free_descriptors[--dk.free_descriptor_count];
      dkImageViewDefaults(&view, &t->image);
      dkImageDescriptorInitialize(&set[t->descriptor - 1], &view, false, false);
      t->width = width;
      t->height = height;
      t->levels = levels;
   }
   for (level = 0; level < levels; level++)
   {
      texture_copy(t, level, 0, 0, width, height, pixels);
      pixels += (size_t)width * height;
      width = width > 1 ? width / 2 : 1;
      height = height > 1 ? height / 2 : 1;
   }
}

static void deko3d_texture_sub(unsigned slot, unsigned x, unsigned y, unsigned width, unsigned height, const uint32_t *pixels)
{
   const dk_texture *t = &dk.textures[slot];
   if (!dk.cur || !t->descriptor)
      return;
   texture_copy(t, 0, x, y, width, height, pixels);
}

static void deko3d_texture_free(unsigned slot)
{
   texture_retire(&dk.textures[slot]);
}

/* --- drawing --- */

static void deko3d_clear(unsigned mask, const float *color, const int *rect)
{
   if (!dk.cur || !pass_ensure() || !commands_room(COPY_BYTES))
      return;
   if (rect)
      scissor_set(rect[0], rect[1], rect[2], rect[3]);
   else
      scissor_set(0, 0, (int)dk.target->width, (int)dk.target->height);
   if (mask & RHI_CLEAR_COLOR)
      dkCmdBufClearColor(dk.cur->cmd, 0, DkColorMask_RGBA, color);
   if (mask & (RHI_CLEAR_DEPTH | RHI_CLEAR_STENCIL))
      dkCmdBufClearDepthStencil(dk.cur->cmd, (mask & RHI_CLEAR_DEPTH) != 0, 1.0f,
            (mask & RHI_CLEAR_STENCIL) ? 0xff : 0, 1);
}

/* The state @key names, but for what the commands so far have bound */
static void key_bind(unsigned key)
{
   DkCmdBuf cmd = dk.cur->cmd;
   unsigned changed = dk.bound_key == ~0u ? ~0u : key ^ dk.bound_key;
   if (changed & RHI_KEY_CULL_MASK)
   {
      DkRasterizerState raster;
      unsigned cull = (key & RHI_KEY_CULL_MASK) >> RHI_KEY_CULL_SHIFT;
      dkRasterizerStateDefaults(&raster);
      raster.cullMode = cull == RHI_CULL_FRONT ? DkFace_Front : cull == RHI_CULL_BACK ? DkFace_Back : DkFace_None;
      /* as OpenGL's: a face is seen as it is in the picture */
      raster.frontFace = DkFrontFace_CCW;
      dkCmdBufBindRasterizerState(cmd, &raster);
   }
   if (changed & RHI_KEY_BLEND_MASK)
   {
      DkColorState color;
      DkBlendState blend;
      dkColorStateDefaults(&color);
      dkBlendStateDefaults(&blend);
      switch (key & RHI_KEY_BLEND_MASK)
      {
         case RHI_BLEND_ALPHA:
            dkBlendStateSetFactors(&blend, DkBlendFactor_SrcAlpha, DkBlendFactor_InvSrcAlpha,
                  DkBlendFactor_SrcAlpha, DkBlendFactor_InvSrcAlpha);
            break;
         case RHI_BLEND_ADD:
            dkBlendStateSetFactors(&blend, DkBlendFactor_One, DkBlendFactor_One,
                  DkBlendFactor_One, DkBlendFactor_One);
            break;
         case RHI_BLEND_MODULATE:
            dkBlendStateSetFactors(&blend, DkBlendFactor_Zero, DkBlendFactor_SrcColor,
                  DkBlendFactor_Zero, DkBlendFactor_SrcAlpha);
            break;
         default:
            break;
      }
      dkColorStateSetBlendEnable(&color, 0, (key & RHI_KEY_BLEND_MASK) != RHI_BLEND_NONE);
      dkCmdBufBindColorState(cmd, &color);
      dkCmdBufBindBlendState(cmd, 0, &blend);
   }
   if (changed & (RHI_KEY_DEPTH_TEST | RHI_KEY_DEPTH_WRITE | RHI_KEY_STENCIL))
   {
      DkDepthStencilState ds;
      dkDepthStencilStateDefaults(&ds);
      ds.depthTestEnable = (key & RHI_KEY_DEPTH_TEST) != 0;
      ds.depthWriteEnable = (key & RHI_KEY_DEPTH_WRITE) != 0;
      ds.depthCompareOp = DkCompareOp_Lequal;
      ds.stencilTestEnable = (key & RHI_KEY_STENCIL) != 0;
      ds.stencilFrontPassOp = ds.stencilBackPassOp = DkStencilOp_Incr;
      ds.stencilFrontCompareOp = ds.stencilBackCompareOp = DkCompareOp_Equal;
      dkCmdBufBindDepthStencilState(cmd, &ds);
   }
   dk.bound_key = key;
}

/* --- what stays: a level's geometry --- */

static unsigned deko3d_shaders(void)
{
   return (1u << RHI_SHADER_WARP) | (1u << RHI_SHADER_MODEL) | (1u << RHI_SHADER_PARTICLE);
}

/* (written where the GPU reads it: the console's memory is one) */
static bool deko3d_fixed_begin(size_t vertex_bytes, size_t indices, void **vertices, uint32_t **index)
{
   if (!dk.cur)
      return false;
   if (dk.fixed.block)
   {
      dk_place was;
      memset(&was, 0, sizeof(was));
      was.memory = dk.fixed;
      retire(&was, 0);
   }
   memset(&dk.fixed, 0, sizeof(dk.fixed));
   dk.bound_vertices = dk.bound_indices = -1;
   dk.fixed_vertex_bytes = ALIGN((uint32_t)vertex_bytes, 4u);
   if (!buffer_make(&dk.fixed, dk.fixed_vertex_bytes + (uint32_t)(indices * sizeof(uint32_t))))
      return false;
   *vertices = dk.fixed.cpu;
   *index = (uint32_t *)(void *)(dk.fixed.cpu + dk.fixed_vertex_bytes);
   return true;
}

static bool deko3d_fixed_end(void)
{
   return dk.fixed.block != NULL;
}

/* What the vertex shaders read (a model's old poses are for the motion
 * vectors, which are the upscalers') */
typedef struct dk_layout
{
   unsigned attributes, buffers;
   DkVtxAttribState attribute[3];
   DkVtxBufferState buffer[3];
} dk_layout;
static const dk_layout layouts[RHI_SHADER_COUNT] =
{
   {
      3, 1,
      {
         { 0, 0, offsetof(rhi_vertex_t, x),     DkVtxAttribSize_3x32, DkVtxAttribType_Float, 0 },
         { 0, 0, offsetof(rhi_vertex_t, color), DkVtxAttribSize_4x8,  DkVtxAttribType_Unorm, 0 },
         { 0, 0, offsetof(rhi_vertex_t, u),     DkVtxAttribSize_2x32, DkVtxAttribType_Float, 0 }
      },
      { { sizeof(rhi_vertex_t), 0 } }
   },
   {
      2, 1,
      {
         { 0, 0, offsetof(rhi_vertex_t, x),     DkVtxAttribSize_3x32, DkVtxAttribType_Float, 0 },
         { 0, 0, offsetof(rhi_vertex_t, u),     DkVtxAttribSize_2x32, DkVtxAttribType_Float, 0 }
      },
      { { sizeof(rhi_vertex_t), 0 } }
   },
   {
      3, 3,
      {
         { 0, 0, 0, DkVtxAttribSize_2x32, DkVtxAttribType_Float, 0 },
         { 1, 0, 0, DkVtxAttribSize_4x8,  DkVtxAttribType_Unorm, 0 },
         { 2, 0, 0, DkVtxAttribSize_4x8,  DkVtxAttribType_Unorm, 0 }
      },
      { { 8, 0 }, { 4, 0 }, { 4, 0 } }
   },
   {
      3, 2,
      {
         { 0, 0, 0, DkVtxAttribSize_2x32, DkVtxAttribType_Float, 0 },
         { 1, 0, offsetof(rhi_particle_t, x),     DkVtxAttribSize_3x32, DkVtxAttribType_Float, 0 },
         { 1, 0, offsetof(rhi_particle_t, color), DkVtxAttribSize_4x8,  DkVtxAttribType_Unorm, 0 }
      },
      { { 8, 0 }, { sizeof(rhi_particle_t), 1 } }
   }
};

/* The shader @d is drawn by, and what it reads, where the last one's are
 * not the same */
static void streams_bind(const rhi_draw_t *d)
{
   dk_slot *s = dk.cur;
   const dk_layout *layout = &layouts[d->shader];
   DkBufExtents from[3];
   unsigned i;
   if (dk.bound_shader != (int)d->shader)
   {
      DkShader const *shaders[2];
      shaders[0] = &dk.vsh[d->shader];
      shaders[1] = &dk.fsh;
      dkCmdBufBindShaders(s->cmd, DkStageFlag_GraphicsMask, shaders, 2);
      dkCmdBufBindVtxAttribState(s->cmd, layout->attribute, layout->attributes);
      dkCmdBufBindVtxBufferState(s->cmd, layout->buffer, layout->buffers);
      dk.bound_shader = (int)d->shader;
   }
   if (d->shader == RHI_SHADER_MODEL || d->shader == RHI_SHADER_PARTICLE)
   {
      for (i = 0; i < layout->buffers; i++)
      {
         from[i].addr = dk.fixed.gpu + d->streams[i];
         from[i].size = dk.fixed_vertex_bytes - d->streams[i];
      }
      if (d->shader == RHI_SHADER_PARTICLE)
      {
         from[1].addr = s->vertices.gpu + d->streams[1];
         from[1].size = d->instances * (uint32_t)sizeof(rhi_particle_t);
      }
      dkCmdBufBindVtxBuffers(s->cmd, 0, from, layout->buffers);
      dk.bound_vertices = -1;
   }
   else if (dk.bound_vertices != d->fixed)
   {
      dkCmdBufBindVtxBuffer(s->cmd, 0, d->fixed ? dk.fixed.gpu : s->vertices.gpu,
            d->fixed ? dk.fixed_vertex_bytes : RHI_MAX_VERTICES * (uint32_t)sizeof(rhi_vertex_t));
      dk.bound_vertices = d->fixed;
   }
   i = d->shader == RHI_SHADER_MODEL;
   if (d->shader != RHI_SHADER_PARTICLE && dk.bound_indices != (int)i)
   {
      dkCmdBufBindIdxBuffer(s->cmd, DkIdxFormat_Uint32, i ? dk.fixed.gpu + dk.fixed_vertex_bytes : s->indices.gpu);
      dk.bound_indices = (int)i;
   }
}

static void deko3d_draw(const rhi_draw_t *d)
{
   dk_slot *s = dk.cur;
   const dk_texture *t;
   DkResHandle texture;
   DkViewport viewport;
   bool first;
   if (!s || dk.draws >= RHI_MAX_BATCHES || !RHI_KEY_VALID(d->key))
      return;
   t = &dk.textures[d->texture];
   if (!t->descriptor)
      t = &dk.textures[RHI_TEX_WHITE];
   if (!t->descriptor || d->scissor[2] <= 0 || d->scissor[3] <= 0)
      return;
   if (!pass_ensure() || !commands_room(DRAW_BYTES + (d->more_rows ? MORE_BYTES : 0)))
      return;
   first = dk.bound_key == ~0u;
   if (dk.copied)
      engines_wait(DkInvalidateFlags_Image);
   dk.drawn = true;
   if (d->key != dk.bound_key)
      key_bind(d->key);
   viewport.x = d->viewport[0];
   viewport.y = d->viewport[1];
   viewport.width = d->viewport[2];
   viewport.height = d->viewport[3];
   viewport.near = d->depth_min;
   viewport.far = d->depth_max;
   if (memcmp(&viewport, &dk.bound_viewport, sizeof(viewport)))
   {
      dkCmdBufSetViewports(s->cmd, 0, &viewport, 1);
      dk.bound_viewport = viewport;
   }
   scissor_set(d->scissor[0], d->scissor[1], d->scissor[2], d->scissor[3]);
   if (first || memcmp(d->constants, dk.bound_rows, sizeof(dk.bound_rows)))
   {
      dkCmdBufPushConstants(s->cmd, dk.uniforms.gpu, UNIFORM_FRAGMENT, 0, sizeof(dk.bound_rows), d->constants);
      memcpy(dk.bound_rows, d->constants, sizeof(dk.bound_rows));
   }
   if (d->more_rows)
      dkCmdBufPushConstants(s->cmd, dk.uniforms.gpu, UNIFORM_FRAGMENT, UNIFORM_ROWS,
            (d->more_rows - (d->shader == RHI_SHADER_MODEL ? RHI_MODEL_MOTION : 0)) * 4 * (uint32_t)sizeof(float), d->more);
   if (first || d->constants[34] != dk.bound_alpha)
   {
      dkCmdBufPushConstants(s->cmd, dk.uniforms.gpu + UNIFORM_FRAGMENT, DK_UNIFORM_BUF_ALIGNMENT, 0,
            sizeof(float), &d->constants[34]);
      dk.bound_alpha = d->constants[34];
   }
   texture = dkMakeTextureHandle(t->descriptor - 1, d->sampler);
   if (texture != dk.bound_texture)
   {
      dkCmdBufBindTexture(s->cmd, DkStage_Fragment, 0, texture);
      dk.bound_texture = texture;
   }
   streams_bind(d);
   if (d->shader == RHI_SHADER_PARTICLE)
      dkCmdBufDraw(s->cmd, DkPrimitive_Triangles, d->vertex_count, d->instances, 0, 0);
   else
      dkCmdBufDrawIndexed(s->cmd, DkPrimitive_Triangles, d->index_count, 1, d->first_index, 0, 0);
   dk.draws++;
}

/* --- the context --- */

static void deko3d_destroy(void)
{
   unsigned i;
   if (!dk.iface)
      return;
   if (dk.queue)
      dkQueueWaitIdle(dk.queue);
   /* (the frontend may draw on, and shows the last picture again) */
   dk.iface->set_image(dk.iface->handle, NULL, NULL);
   dk.iface->wait_sync_index(dk.iface->handle);
   for (i = 0; i < MAX_SYNC; i++)
      if (dk.slots[i].made)
         slot_free(&dk.slots[i]);
   for (i = 0; i < RHI_MAX_TEXTURES; i++)
      if (dk.textures[i].descriptor)
         place_free(&dk.textures[i].place);
   if (dk.orphans)
      garbage_empty(dk.orphans, &dk.orphan_count);
   free(dk.orphans);
   for (i = 0; i < POOL_BLOCKS; i++)
      memory_free(&dk.blocks[i].memory);
   memory_free(&dk.fixed);
   memory_free(&dk.code);
   memory_free(&dk.uniforms);
   memory_free(&dk.descriptors);
   for (i = 0; i < MAX_SYNC; i++)
   {
      place_free(&dk.targets[i].color_place);
      place_free(&dk.targets[i].depth_place);
   }
   if (dk.queue)
      dkQueueDestroy(dk.queue);
   memset(&dk, 0, sizeof(dk));
}

/* The code of @dksh at @offset of the shaders' memory. Its header:
 * magic, header, control and code sizes; the control section goes to
 * deko3d from where it is. */
static uint32_t shader_make(DkShader *out, const uint32_t *dksh, uint32_t offset)
{
   DkShaderMaker maker;
   memcpy(dk.code.cpu + offset, dksh + dksh[2] / sizeof(uint32_t), dksh[3]);
   dkShaderMakerDefaults(&maker, dk.code.block, offset);
   maker.control = dksh;
   dkShaderInitialize(out, &maker);
   return offset + ALIGN(dksh[3], (uint32_t)DK_SHADER_CODE_ALIGNMENT);
}

static bool deko3d_make(void)
{
   DkQueueMaker queue;
   DkSamplerDescriptor *samplers;
   uint32_t offset, mask;
   unsigned i, n;

   dk.orphans = (dk_garbage *)calloc(MAX_GARBAGE, sizeof(dk_garbage));
   if (!dk.orphans)
      return false;
   dkQueueMakerDefaults(&queue, dk.iface->device);
   queue.flags = DkQueueFlags_Graphics;
   dk.queue = dkQueueCreate(&queue);
   if (!dk.queue)
      return false;

   if (!memory_make(&dk.code, (uint32_t)(sizeof(q2_vsh_dksh) + sizeof(q2_fsh_dksh) + sizeof(q2_warp_vsh_dksh)
               + sizeof(q2_model_vsh_dksh) + sizeof(q2_particle_vsh_dksh)) + DK_SHADER_CODE_UNUSABLE_SIZE,
            DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code))
      return false;
   offset = shader_make(&dk.vsh[RHI_SHADER_BASE], q2_vsh_dksh, 0);
   offset = shader_make(&dk.vsh[RHI_SHADER_WARP], q2_warp_vsh_dksh, offset);
   offset = shader_make(&dk.vsh[RHI_SHADER_MODEL], q2_model_vsh_dksh, offset);
   offset = shader_make(&dk.vsh[RHI_SHADER_PARTICLE], q2_particle_vsh_dksh, offset);
   shader_make(&dk.fsh, q2_fsh_dksh, offset);
   for (i = 0; i < RHI_SHADER_COUNT; i++)
      if (!dkShaderIsValid(&dk.vsh[i]))
         return false;
   if (!dkShaderIsValid(&dk.fsh))
      return false;

   if (!buffer_make(&dk.uniforms, UNIFORM_BYTES)
         || !buffer_make(&dk.descriptors, (uint32_t)(RHI_SAMPLER_COUNT * sizeof(DkSamplerDescriptor)
               + DESCRIPTORS * sizeof(DkImageDescriptor))))
      return false;
   samplers = (DkSamplerDescriptor *)(void *)dk.descriptors.cpu;
   for (i = 0; i < RHI_SAMPLER_COUNT; i++)
   {
      DkSampler sampler;
      unsigned min = RHI_SAMPLER_MIN(i);
      dkSamplerDefaults(&sampler);
      sampler.magFilter = RHI_SAMPLER_MAG_LINEAR(i) ? DkFilter_Linear : DkFilter_Nearest;
      sampler.minFilter = (min & 1) ? DkFilter_Linear : DkFilter_Nearest;
      sampler.mipFilter = min >= 4 ? DkMipFilter_Linear : min >= 2 ? DkMipFilter_Nearest : DkMipFilter_None;
      dkSamplerDescriptorInitialize(&samplers[i], &sampler);
   }
   for (i = DESCRIPTORS; i > 0; i--)
      dk.free_descriptors[dk.free_descriptor_count++] = i;

   /* what frames are recorded with: one for each sync index the
    * frontend has, and one more for a frame begun before the last of
    * those is back */
   mask = dk.iface->get_sync_index_mask(dk.iface->handle);
   for (i = 0, n = 1; i < MAX_SYNC; i++)
      if (mask & (1u << i))
         n++;
   for (i = 0; i < n && i < MAX_SYNC; i++)
      if (!slot_make(&dk.slots[i]))
         return false;
   return true;
}

static bool deko3d_reset(retro_environment_t env, retro_log_printf_t log)
{
   const struct retro_hw_render_interface_deko3d *iface = NULL;
   memset(&dk, 0, sizeof(dk));
   if (!env(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void *)&iface) || !iface
         || iface->interface_type != RETRO_HW_RENDER_INTERFACE_DEKO3D
         || iface->interface_version != RETRO_HW_RENDER_INTERFACE_DEKO3D_VERSION)
   {
      if (log)
         log(RETRO_LOG_ERROR, "[deko3d] no usable render interface from the frontend\n");
      return false;
   }
   dk.iface = iface;
   dk.log = log;
   if (!deko3d_make())
   {
      if (log)
         log(RETRO_LOG_ERROR, "[deko3d] could not make the renderer's objects\n");
      deko3d_destroy();
      return false;
   }
   return true;
}

/* Whether the frontend has the library */
static bool deko3d_linked(void)
{
#define LINKED(f) && f
   return true DK_LIBRARY(LINKED);
#undef LINKED
}

static void deko3d_setup(struct retro_hw_render_callback *cb, retro_environment_t env)
{
   (void)env;
   cb->context_type = deko3d_linked() ? RETRO_HW_CONTEXT_DEKO3D : RETRO_HW_CONTEXT_NONE;
   cb->bottom_left_origin = false;
}

const rhi_backend_t rhi_backend_deko3d =
{
   "deko3d",
   RETRO_HW_CONTEXT_DEKO3D,
   0,
   deko3d_setup,
   deko3d_reset,
   deko3d_destroy,
   deko3d_frame_begin,
   deko3d_frame_ready,
   deko3d_frame_end,
   deko3d_texture_image,
   deko3d_texture_sub,
   deko3d_texture_free,
   deko3d_clear,
   deko3d_draw,
   NULL,
   deko3d_shaders,
   deko3d_fixed_begin,
   deko3d_fixed_end
};

#endif
