/* rhi_pool.h -- places for textures in blocks of the GPU's memory, for the
 * backends that place them themselves (Vulkan, Direct3D 12).
 *
 * What is free is a list of holes, a whole block being one. A texture goes
 * into the smallest hole that has room for it, and what it leaves joins the
 * holes beside it: a place is not kept for textures of one size, and any
 * that is there is used before another block is asked of the driver. No two
 * holes of a block touch, so there is at most one more of them in it than
 * there are textures. Nothing here knows of an API: tools/rhitest/pool.c
 * runs it by itself. */
#ifndef RHI_POOL_H
#define RHI_POOL_H

#include <stdint.h>
#include <stdbool.h>
#include "rhi.h"

#define RHI_POOL_BLOCK  ((uint64_t)16 << 20)
#define RHI_POOL_BLOCKS 64
/* (textures on their way out are there besides those in use) */
#define RHI_POOL_HOLES  (RHI_MAX_TEXTURES * 2 + RHI_POOL_BLOCKS)

typedef struct
{
   unsigned block;
   uint64_t offset, size;
} rhi_hole;

typedef struct
{
   rhi_hole holes[RHI_POOL_HOLES];
   unsigned count;
} rhi_pool;

/* A block that is new: all of it is a hole */
static void rhi_pool_add(rhi_pool *pool, unsigned block)
{
   rhi_hole *h;
   if (pool->count == RHI_POOL_HOLES)
      return;
   h = &pool->holes[pool->count++];
   h->block = block;
   h->offset = 0;
   h->size = RHI_POOL_BLOCK;
}

/* A place of @size at @alignment in one of the blocks that has a bit in
 * @blocks */
static bool rhi_pool_take(rhi_pool *pool, uint64_t blocks, uint64_t size, uint64_t alignment, unsigned *block, uint64_t *offset)
{
   unsigned i, best = ~0u;
   uint64_t at, end;
   rhi_hole *h;
   if (!size || !alignment)
      return false;
   for (i = 0; i < pool->count; i++)
   {
      h = &pool->holes[i];
      if (!((blocks >> h->block) & 1) || (best != ~0u && h->size >= pool->holes[best].size))
         continue;
      at = (h->offset + alignment - 1) / alignment * alignment;
      if (at + size <= h->offset + h->size)
         best = i;
   }
   if (best == ~0u)
      return false;
   h = &pool->holes[best];
   at = (h->offset + alignment - 1) / alignment * alignment;
   end = h->offset + h->size;
   *block = h->block;
   *offset = at;
   /* what is left before it and behind it */
   if (at > h->offset)
   {
      h->size = at - h->offset;
      if (end == at + size || pool->count == RHI_POOL_HOLES)
         return true;
      h = &pool->holes[pool->count++];
      h->block = *block;
   }
   else if (end == at + size)
   {
      *h = pool->holes[--pool->count];
      return true;
   }
   h->offset = at + size;
   h->size = end - h->offset;
   return true;
}

static void rhi_pool_give(rhi_pool *pool, unsigned block, uint64_t offset, uint64_t size)
{
   unsigned i;
   rhi_hole *h;
   for (i = 0; i < pool->count; )
   {
      h = &pool->holes[i];
      if (h->block == block && (h->offset + h->size == offset || offset + size == h->offset))
      {
         if (h->offset < offset)
            offset = h->offset;
         size += h->size;
         *h = pool->holes[--pool->count];
      }
      else
         i++;
   }
   if (pool->count == RHI_POOL_HOLES)
      return;
   h = &pool->holes[pool->count++];
   h->block = block;
   h->offset = offset;
   h->size = size;
}

#endif /* RHI_POOL_H */
