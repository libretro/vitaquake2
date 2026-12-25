/* The places of textures in the GPU's memory (ref_gl/rhi/rhi_pool.h): level
 * after level of textures of any sizes. No two of them are ever in the same
 * place, each is aligned as asked and within its block; free places never
 * touch, so that nothing is lost between them, and add up with the textures
 * to all there is. */
#include <stdio.h>
#include <string.h>
#include "../../ref_gl/rhi/rhi_pool.h"

#define TEXTURES 1500

typedef struct { unsigned block; uint64_t offset, size; } place;

static rhi_pool pool;
static place all[TEXTURES];

static unsigned seed = 2463534242u;
static unsigned below(unsigned limit)
{
   seed ^= seed << 13;
   seed ^= seed >> 17;
   seed ^= seed << 5;
   return (seed & 0xffffff) % limit;
}

static int apart(unsigned ab, uint64_t ao, uint64_t as, unsigned bb, uint64_t bo, uint64_t bs)
{
   return ab != bb || ao + as <= bo || bo + bs <= ao;
}

int main(void)
{
   unsigned blocks = 0, most = 0, i, k, step, wrong = 0;
   for (step = 0; step < 60; step++)
   {
      uint64_t used = 0, spare = 0;
      /* a new level: most of the last one's go, in any order */
      for (i = 0; i < TEXTURES; i++)
         if (all[i].size && below(10))
         {
            rhi_pool_give(&pool, all[i].block, all[i].offset, all[i].size);
            all[i].size = 0;
         }
      for (i = 0; i < TEXTURES; i++)
      {
         const uint64_t alignment = (uint64_t)1024 << below(7);
         const uint64_t size = (1 + below(1u << (4 + below(6)))) * alignment / 4 + 256 * below(4);
         place *p = &all[i];
         if (p->size || size > RHI_POOL_BLOCK / 4)
            continue;
         if (!rhi_pool_take(&pool, ~(uint64_t)0, size, alignment, &p->block, &p->offset))
         {
            if (blocks == RHI_POOL_BLOCKS)
               continue;
            rhi_pool_add(&pool, blocks++);
            if (!rhi_pool_take(&pool, ~(uint64_t)0, size, alignment, &p->block, &p->offset))
            {
               wrong++;
               continue;
            }
         }
         p->size = size;
         if (p->offset % alignment || p->offset + size > RHI_POOL_BLOCK || p->block >= blocks)
            wrong++;
      }
      for (i = 0; i < TEXTURES; i++)
      {
         used += all[i].size;
         for (k = 0; k < i; k++)
            if (all[i].size && all[k].size
                  && !apart(all[i].block, all[i].offset, all[i].size, all[k].block, all[k].offset, all[k].size))
               wrong++;
      }
      for (i = 0; i < pool.count; i++)
      {
         const rhi_hole *h = &pool.holes[i];
         spare += h->size;
         for (k = 0; k < i; k++)
            if (h->block == pool.holes[k].block && h->offset <= pool.holes[k].offset + pool.holes[k].size
                  && pool.holes[k].offset <= h->offset + h->size)
               wrong++;
      }
      if (used + spare != blocks * RHI_POOL_BLOCK)
         wrong++;
      if (pool.count > most)
         most = pool.count;
   }
   for (i = 0; i < TEXTURES; i++)
      if (all[i].size)
         rhi_pool_give(&pool, all[i].block, all[i].offset, all[i].size);
   if (pool.count != blocks)
      wrong++;
   printf("pool: %u blocks, %u holes at the most, %u wrong\n", blocks, most, wrong);
   return wrong != 0;
}
