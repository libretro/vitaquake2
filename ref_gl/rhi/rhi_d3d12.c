/*
 * ref_gl's batches on Direct3D 12, through libretro's D3D12 interface
 * (version 2 where the frontend has it: a texture per sync index, handed
 * over with a fence; version 1 otherwise). What a frame is recorded with
 * is not the index's: the frontend can ask for the same index twice with
 * the first frame still on the GPU (a frame it skips while
 * fast-forwarding), so that comes from a ring gone by the fence.
 *
 * The shaders are DXIL where the device takes shader model 6.0 and DXBC
 * where it does not (shaders/q2_dxil.inc, q2_dxbc.inc); nothing is
 * compiled. Every pipeline state is made at context reset.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#ifdef HAVE_D3D12

#include <stdlib.h>
#include <string.h>

#include "rhi.h"

#define COBJMACROS
#define CINTERFACE
#include <libretro_d3d12.h>

#include "shaders/q2_dxbc.inc"
#include "shaders/q2_dxil.inc"

#define MAX_SYNC 8
#define V1_SLOTS 3
#define CONSTANT_STRIDE 256
/* the rows a vertex shader reads: five strides at most */
#define CONSTANT_RANGE ((RHI_CONSTANT_FLOATS + RHI_MORE_ROWS * 4) * sizeof(float))
#define STAGING_CHUNK (4u << 20)
#define MAX_GARBAGE 4096
#define SRV_SLOTS (RHI_MAX_TEXTURES * 2)
#define COLOR_FORMAT DXGI_FORMAT_R8G8B8A8_UNORM
#define MOTION_FORMAT DXGI_FORMAT_R16G16_FLOAT
#define DEPTH_PICTURE_FORMAT DXGI_FORMAT_R32_FLOAT
#define DEPTH_FORMAT DXGI_FORMAT_D32_FLOAT_S8X24_UINT
#define HANDOFF_STATE ((D3D12_RESOURCE_STATES)(D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE \
         | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE))

#define RELEASE(p) do { if (p) { (p)->lpVtbl->Release(p); (p) = NULL; } } while (0)

typedef struct d3d12_texture
{
   ID3D12Resource *resource;
   int srv;
   unsigned width, height, levels;
   unsigned block;         /* 1 + the heap it is placed in, 0 with one of its own */
   UINT64 offset, size;
} d3d12_texture;

/* Textures' memory: heaps that textures are placed in, where each was a
 * committed resource with a heap of its own - hundreds of them for a
 * level. A level's textures are of a few sizes, so what one leaves is
 * kept by size for the next of that size; a heap with nothing left in it
 * starts over. */
#define POOL_BLOCK  ((UINT64)16 << 20)
#define POOL_BLOCKS 64
#define POOL_HOLES  1024

typedef struct
{
   ID3D12Heap *heap;
   unsigned live;
   UINT64 used;
} d3d12_block;

typedef struct
{
   unsigned block;
   UINT64 offset, size;
} d3d12_hole;

typedef struct d3d12_staging
{
   ID3D12Resource *buffer;
   unsigned char *mapped;
   unsigned capacity, used;
   struct d3d12_staging *next;
} d3d12_staging;

typedef struct d3d12_garbage
{
   ID3D12Resource *resource;
   int srv;
   unsigned block;
   UINT64 offset, size;
} d3d12_garbage;

typedef struct d3d12_buffer
{
   ID3D12Resource *resource;
   void *mapped;
   D3D12_GPU_VIRTUAL_ADDRESS address;
} d3d12_buffer;

/* What one sync index owns: what the frontend is handed */
typedef struct d3d12_target
{
   unsigned width, height;
   bool motion;
   ID3D12Resource *color, *depth, *motion_image, *depth_picture;
} d3d12_target;

/* What one frame is recorded with: nothing here is touched until the
 * fence has passed the frame it last went out with */
typedef struct d3d12_slot
{
   bool made;
   ID3D12CommandAllocator *allocator;
   ID3D12GraphicsCommandList *cmd;
   d3d12_buffer vertices, indices, constants;
   d3d12_staging *staging;
   d3d12_garbage *garbage;
   unsigned garbage_count;
   UINT64 fence_value;
} d3d12_slot;

static struct
{
   const struct retro_hw_render_interface_d3d12 *iface;
   retro_log_printf_t log;
   ID3D12Device *device;
   ID3D12CommandQueue *queue;
   bool v2;
   D3D12_RESOURCE_STATES required_state;
   ID3D12RootSignature *root;
   /* [motion][shader][key] */
   ID3D12PipelineState *pipelines[2][RHI_SHADER_COUNT][RHI_KEY_COUNT];
   ID3D12DescriptorHeap *srv_heap, *sampler_heap, *rtv_heap, *dsv_heap;
   D3D12_CPU_DESCRIPTOR_HANDLE srv_cpu, sampler_cpu, rtv_cpu, dsv_cpu;
   D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu, sampler_gpu;
   unsigned srv_size, sampler_size, rtv_size, dsv_size;
   int *srv_free;
   unsigned srv_free_count;
   ID3D12Fence *fence;
   UINT64 fence_value;
   HANDLE fence_event;
   d3d12_texture textures[RHI_MAX_TEXTURES];
   d3d12_block blocks[POOL_BLOCKS];
   d3d12_hole holes[POOL_HOLES];
   unsigned hole_count;
   d3d12_slot slots[MAX_SYNC];
   d3d12_target targets[MAX_SYNC];
   /* the level's geometry, and what it is written in on its way there */
   ID3D12Resource *fixed;
   d3d12_buffer fixed_staging;
   D3D12_GPU_VIRTUAL_ADDRESS fixed_address;
   UINT64 fixed_vertex_bytes, fixed_index_bytes;
   unsigned next;
   d3d12_garbage *orphans;
   unsigned orphan_count;
   unsigned v1_next;
   /* the frame */
   d3d12_slot *cur;
   d3d12_target *target;
   unsigned cur_index;
   unsigned draws;
   bool cleared;
   ID3D12PipelineState *bound_pipeline;
   int bound_srv;
   unsigned bound_sampler;
   /* the vertices and indices bound: the frame's own (0) or the fixed */
   int bound_vertices, bound_indices;
} dx;

/* The C declarations of the methods that return a structure differ
 * between SDKs; called through the slot, with the result's address as
 * the compiler passes it */
typedef void (STDMETHODCALLTYPE *heap_cpu_start_fn)(ID3D12DescriptorHeap *, D3D12_CPU_DESCRIPTOR_HANDLE *);
typedef void (STDMETHODCALLTYPE *heap_gpu_start_fn)(ID3D12DescriptorHeap *, D3D12_GPU_DESCRIPTOR_HANDLE *);
typedef void (STDMETHODCALLTYPE *heap_slot_fn)(void);
/* ID3D12DescriptorHeap's methods: IUnknown's three, ID3D12Object's four,
 * GetDevice, GetDesc, then the two handles */
typedef struct heap_slots
{
   heap_slot_fn slot[11];
} heap_slots;

static D3D12_CPU_DESCRIPTOR_HANDLE heap_cpu_start(ID3D12DescriptorHeap *heap)
{
   D3D12_CPU_DESCRIPTOR_HANDLE h;
   ((heap_cpu_start_fn)(*(heap_slots **)heap)->slot[9])(heap, &h);
   return h;
}

static D3D12_GPU_DESCRIPTOR_HANDLE heap_gpu_start(ID3D12DescriptorHeap *heap)
{
   D3D12_GPU_DESCRIPTOR_HANDLE h;
   ((heap_gpu_start_fn)(*(heap_slots **)heap)->slot[10])(heap, &h);
   return h;
}

static D3D12_CPU_DESCRIPTOR_HANDLE cpu_at(D3D12_CPU_DESCRIPTOR_HANDLE start, unsigned size, unsigned i)
{
   start.ptr += (SIZE_T)size * i;
   return start;
}

static void heap_properties(D3D12_HEAP_PROPERTIES *props, D3D12_HEAP_TYPE type)
{
   memset(props, 0, sizeof(*props));
   props->Type = type;
   props->CreationNodeMask = 1;
   props->VisibleNodeMask = 1;
}

static bool buffer_make(d3d12_buffer *b, UINT64 size)
{
   D3D12_HEAP_PROPERTIES props;
   D3D12_RESOURCE_DESC desc;
   D3D12_RANGE none;
   memset(b, 0, sizeof(*b));
   heap_properties(&props, D3D12_HEAP_TYPE_UPLOAD);
   memset(&desc, 0, sizeof(desc));
   desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   desc.Width = size;
   desc.Height = 1;
   desc.DepthOrArraySize = 1;
   desc.MipLevels = 1;
   desc.SampleDesc.Count = 1;
   desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   if (FAILED(ID3D12Device_CreateCommittedResource(dx.device, &props, D3D12_HEAP_FLAG_NONE, &desc,
               D3D12_RESOURCE_STATE_GENERIC_READ, NULL, &IID_ID3D12Resource, (void **)&b->resource)))
      return false;
   none.Begin = none.End = 0;
   if (FAILED(ID3D12Resource_Map(b->resource, 0, &none, &b->mapped)))
      return false;
   b->address = ID3D12Resource_GetGPUVirtualAddress(b->resource);
   return true;
}

static void buffer_free(d3d12_buffer *b)
{
   RELEASE(b->resource);
   memset(b, 0, sizeof(*b));
}

static bool texture2d_make(ID3D12Resource **out, DXGI_FORMAT format, unsigned width, unsigned height, unsigned levels,
      D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE *clear)
{
   D3D12_HEAP_PROPERTIES props;
   D3D12_RESOURCE_DESC desc;
   heap_properties(&props, D3D12_HEAP_TYPE_DEFAULT);
   memset(&desc, 0, sizeof(desc));
   desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
   desc.Width = width;
   desc.Height = height;
   desc.DepthOrArraySize = 1;
   desc.MipLevels = (UINT16)levels;
   desc.Format = format;
   desc.SampleDesc.Count = 1;
   desc.Flags = flags;
   return SUCCEEDED(ID3D12Device_CreateCommittedResource(dx.device, &props, D3D12_HEAP_FLAG_NONE, &desc, state, clear,
            &IID_ID3D12Resource, (void **)out));
}

static void transition(ID3D12GraphicsCommandList *cmd, ID3D12Resource *resource, UINT sub,
      D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
{
   D3D12_RESOURCE_BARRIER b;
   if (before == after)
      return;
   memset(&b, 0, sizeof(b));
   b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   b.Transition.pResource = resource;
   b.Transition.Subresource = sub;
   b.Transition.StateBefore = before;
   b.Transition.StateAfter = after;
   ID3D12GraphicsCommandList_ResourceBarrier(cmd, 1, &b);
}

static void fence_wait(UINT64 value)
{
   if (!value || ID3D12Fence_GetCompletedValue(dx.fence) >= value)
      return;
   if (SUCCEEDED(ID3D12Fence_SetEventOnCompletion(dx.fence, value, dx.fence_event)))
      WaitForSingleObject(dx.fence_event, INFINITE);
}

/* --- a slot's own --- */

/* ID3D12Device::GetResourceAllocationInfo returns a struct, which C
 * compilers do not agree with the interface on: called by its slot (the
 * 26th: IUnknown's three, ID3D12Object's four, then the device's own),
 * as the descriptor heap's handles are. */
typedef void (STDMETHODCALLTYPE *device_allocation_fn)(ID3D12Device *, D3D12_RESOURCE_ALLOCATION_INFO *,
      UINT, UINT, const D3D12_RESOURCE_DESC *);
typedef struct device_slots
{
   heap_slot_fn slot[26];
} device_slots;

/* A place of @size at @alignment in the heaps: a hole of that size, the
 * end of a heap with room, or a new heap. */
static bool pool_take(UINT64 size, UINT64 alignment, unsigned *block, UINT64 *offset)
{
   unsigned i;
   if (!size || size > POOL_BLOCK / 4 || !alignment)
      return false;
   for (i = 0; i < dx.hole_count; i++)
   {
      const d3d12_hole *h = &dx.holes[i];
      if (h->size == size && !(h->offset % alignment))
      {
         *block = h->block + 1;
         *offset = h->offset;
         dx.blocks[h->block].live++;
         dx.holes[i] = dx.holes[--dx.hole_count];
         return true;
      }
   }
   for (i = 0; i < POOL_BLOCKS; i++)
   {
      d3d12_block *b = &dx.blocks[i];
      UINT64 at;
      if (!b->heap)
      {
         D3D12_HEAP_DESC desc;
         memset(&desc, 0, sizeof(desc));
         desc.SizeInBytes = POOL_BLOCK;
         heap_properties(&desc.Properties, D3D12_HEAP_TYPE_DEFAULT);
         desc.Alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
         desc.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES;
         if (FAILED(ID3D12Device_CreateHeap(dx.device, &desc, &IID_ID3D12Heap, (void **)&b->heap)))
         {
            b->heap = NULL;
            return false;
         }
         b->used = 0;
         b->live = 0;
      }
      at = (b->used + alignment - 1) / alignment * alignment;
      if (at + size > POOL_BLOCK)
         continue;
      b->used = at + size;
      b->live++;
      *block = i + 1;
      *offset = at;
      return true;
   }
   return false;
}

static void pool_give(unsigned block, UINT64 offset, UINT64 size)
{
   d3d12_block *b = &dx.blocks[block - 1];
   unsigned i;
   if (b->live && --b->live)
   {
      /* (a list that is full forgets the place until its heap empties) */
      if (dx.hole_count < POOL_HOLES)
      {
         d3d12_hole *h = &dx.holes[dx.hole_count++];
         h->block = block - 1;
         h->offset = offset;
         h->size = size;
      }
      return;
   }
   /* the heap's last: it starts over */
   b->used = 0;
   for (i = 0; i < dx.hole_count; )
   {
      if (dx.holes[i].block == block - 1)
         dx.holes[i] = dx.holes[--dx.hole_count];
      else
         i++;
   }
}

/* A texture to draw with: placed in the heaps when it fits them, a
 * committed resource otherwise. */
static bool texture_make(d3d12_texture *t, unsigned width, unsigned height, unsigned levels)
{
   D3D12_RESOURCE_DESC desc;
   D3D12_RESOURCE_ALLOCATION_INFO info;
   memset(&desc, 0, sizeof(desc));
   desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
   desc.Width = width;
   desc.Height = height;
   desc.DepthOrArraySize = 1;
   desc.MipLevels = (UINT16)levels;
   desc.Format = COLOR_FORMAT;
   desc.SampleDesc.Count = 1;
   memset(&info, 0, sizeof(info));
   ((device_allocation_fn)(*(device_slots **)dx.device)->slot[25])(dx.device, &info, 0, 1, &desc);
   t->block = 0;
   if (info.SizeInBytes != ~(UINT64)0 && pool_take(info.SizeInBytes, info.Alignment, &t->block, &t->offset))
   {
      t->size = info.SizeInBytes;
      if (SUCCEEDED(ID3D12Device_CreatePlacedResource(dx.device, dx.blocks[t->block - 1].heap, t->offset, &desc,
                  D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void **)&t->resource)))
         return true;
      t->resource = NULL;
      pool_give(t->block, t->offset, t->size);
      t->block = 0;
   }
   return texture2d_make(&t->resource, COLOR_FORMAT, width, height, levels, D3D12_RESOURCE_FLAG_NONE,
         D3D12_RESOURCE_STATE_COPY_DEST, NULL);
}

static void garbage_drop(d3d12_garbage *g)
{
   RELEASE(g->resource);
   if (g->block)
      pool_give(g->block, g->offset, g->size);
   if (g->srv >= 0)
      dx.srv_free[dx.srv_free_count++] = g->srv;
}

static void slot_targets_free(d3d12_target *s)
{
   RELEASE(s->color);
   RELEASE(s->depth);
   RELEASE(s->motion_image);
   RELEASE(s->depth_picture);
   s->width = s->height = 0;
}

static bool slot_targets_make(d3d12_target *s, unsigned index, unsigned width, unsigned height, bool motion)
{
   D3D12_CLEAR_VALUE clear;
   slot_targets_free(s);
   memset(&clear, 0, sizeof(clear));
   clear.Format = COLOR_FORMAT;
   if (!texture2d_make(&s->color, COLOR_FORMAT, width, height, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
            dx.required_state, &clear))
      return false;
   clear.Format = DEPTH_FORMAT;
   clear.DepthStencil.Depth = 1.0f;
   clear.DepthStencil.Stencil = 1;
   if (!texture2d_make(&s->depth, DEPTH_FORMAT, width, height, 1, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,
            D3D12_RESOURCE_STATE_DEPTH_WRITE, &clear))
      return false;
   ID3D12Device_CreateRenderTargetView(dx.device, s->color, NULL, cpu_at(dx.rtv_cpu, dx.rtv_size, index * 3));
   ID3D12Device_CreateDepthStencilView(dx.device, s->depth, NULL, cpu_at(dx.dsv_cpu, dx.dsv_size, index));
   if (motion)
   {
      memset(&clear, 0, sizeof(clear));
      clear.Format = MOTION_FORMAT;
      if (!texture2d_make(&s->motion_image, MOTION_FORMAT, width, height, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
               HANDOFF_STATE, &clear))
         return false;
      clear.Format = DEPTH_PICTURE_FORMAT;
      clear.Color[0] = 1.0f;
      if (!texture2d_make(&s->depth_picture, DEPTH_PICTURE_FORMAT, width, height, 1,
               D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, HANDOFF_STATE, &clear))
         return false;
      ID3D12Device_CreateRenderTargetView(dx.device, s->motion_image, NULL, cpu_at(dx.rtv_cpu, dx.rtv_size, index * 3 + 1));
      ID3D12Device_CreateRenderTargetView(dx.device, s->depth_picture, NULL, cpu_at(dx.rtv_cpu, dx.rtv_size, index * 3 + 2));
   }
   s->width = width;
   s->height = height;
   s->motion = motion;
   return true;
}

static d3d12_staging *staging_make(d3d12_slot *s, unsigned capacity)
{
   d3d12_staging *st = (d3d12_staging *)calloc(1, sizeof(*st));
   d3d12_buffer b;
   if (!st)
      return NULL;
   st->capacity = capacity;
   if (!buffer_make(&b, st->capacity))
   {
      buffer_free(&b);
      free(st);
      return NULL;
   }
   st->buffer = b.resource;
   st->mapped = (unsigned char *)b.mapped;
   st->next = s->staging;
   s->staging = st;
   return st;
}

static bool slot_make(d3d12_slot *s)
{
   if (FAILED(ID3D12Device_CreateCommandAllocator(dx.device, D3D12_COMMAND_LIST_TYPE_DIRECT,
               &IID_ID3D12CommandAllocator, (void **)&s->allocator))
         || FAILED(ID3D12Device_CreateCommandList(dx.device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, s->allocator, NULL,
               &IID_ID3D12GraphicsCommandList, (void **)&s->cmd)))
      return false;
   ID3D12GraphicsCommandList_Close(s->cmd);
   if (!buffer_make(&s->vertices, (UINT64)RHI_MAX_VERTICES * sizeof(rhi_vertex_t))
         || !buffer_make(&s->indices, (UINT64)RHI_MAX_INDICES * sizeof(uint32_t))
         || !buffer_make(&s->constants, (UINT64)RHI_MAX_BATCHES * CONSTANT_STRIDE + CONSTANT_RANGE))
      return false;
   s->garbage = (d3d12_garbage *)calloc(MAX_GARBAGE, sizeof(d3d12_garbage));
   if (!s->garbage || !staging_make(s, STAGING_CHUNK))
      return false;
   s->made = true;
   return true;
}

static void slot_free(d3d12_slot *s)
{
   d3d12_staging *st, *next;
   unsigned i;
   for (i = 0; i < s->garbage_count; i++)
      garbage_drop(&s->garbage[i]);
   free(s->garbage);
   for (st = s->staging; st; st = next)
   {
      next = st->next;
      RELEASE(st->buffer);
      free(st);
   }
   buffer_free(&s->vertices);
   buffer_free(&s->indices);
   buffer_free(&s->constants);
   RELEASE(s->cmd);
   RELEASE(s->allocator);
   memset(s, 0, sizeof(*s));
}

/* --- the frame --- */

/* One the GPU is done with, asked of the fence without waiting. The
 * frontend's index says nothing of that: it stays where it is over every
 * frame the frontend skips. Only with every one still out is the oldest
 * waited for, and a frame of play is not begun then (d3d12_frame_ready):
 * what is left to wait is a level loading or a menu, whose uploads
 * cannot be put off. */
static d3d12_slot *slot_take(void)
{
   UINT64 done = ID3D12Fence_GetCompletedValue(dx.fence);
   d3d12_slot *oldest = NULL;
   unsigned i;
   /* in turn, so what each one holds on to is let go of in turn */
   for (i = 0; i < MAX_SYNC; i++)
   {
      d3d12_slot *s = &dx.slots[(dx.next + i) % MAX_SYNC];
      if (!s->made)
         continue;
      if (done >= s->fence_value)
      {
         dx.next = (unsigned)(s - dx.slots) + 1;
         return s;
      }
      if (!oldest || s->fence_value < oldest->fence_value)
         oldest = s;
   }
   if (!oldest)
      return slot_make(&dx.slots[0]) ? &dx.slots[0] : NULL;
   fence_wait(oldest->fence_value);
   return oldest;
}

static bool d3d12_frame_ready(void)
{
   UINT64 done;
   unsigned i, made = 0;
   if (!dx.fence)
      return true;
   done = ID3D12Fence_GetCompletedValue(dx.fence);
   for (i = 0; i < MAX_SYNC; i++)
   {
      if (!dx.slots[i].made)
         continue;
      made++;
      if (done >= dx.slots[i].fence_value)
         return true;
   }
   return !made;
}

static bool d3d12_frame_begin(rhi_frame_t *frame)
{
   ID3D12DescriptorHeap *heaps[2];
   D3D12_CPU_DESCRIPTOR_HANDLE rtvs[3], dsv;
   d3d12_slot *s;
   d3d12_target *t;
   unsigned index, i;
   if (!dx.device)
      return false;
   if (dx.v2)
   {
      index = dx.iface->get_sync_index(dx.iface->handle);
      if (index >= MAX_SYNC)
         return false;
      /* the frontend is done with this index's texture */
      dx.iface->wait_sync_index(dx.iface->handle);
   }
   else
   {
      index = dx.v1_next;
      dx.v1_next = (dx.v1_next + 1) % V1_SLOTS;
   }
   t = &dx.targets[index];
   if (t->width != frame->width || t->height != frame->height || t->motion != frame->motion)
   {
      /* a frame drawn into the old ones may still be out */
      fence_wait(dx.fence_value);
      if (!slot_targets_make(t, index, frame->width, frame->height, frame->motion))
         return false;
   }
   s = slot_take();
   if (!s)
      return false;
   for (i = 0; i < s->garbage_count; i++)
      garbage_drop(&s->garbage[i]);
   s->garbage_count = 0;
   while (dx.orphan_count && s->garbage_count < MAX_GARBAGE)
      s->garbage[s->garbage_count++] = dx.orphans[--dx.orphan_count];
   {
      d3d12_staging *st;
      for (st = s->staging; st; st = st->next)
         st->used = 0;
   }
   if (FAILED(ID3D12CommandAllocator_Reset(s->allocator))
         || FAILED(ID3D12GraphicsCommandList_Reset(s->cmd, s->allocator, NULL)))
      return false;
   dx.cur = s;
   dx.target = t;
   dx.cur_index = index;
   dx.draws = 0;
   dx.bound_pipeline = NULL;
   dx.bound_srv = -1;
   dx.bound_sampler = ~0u;

   transition(s->cmd, t->color, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, dx.required_state, D3D12_RESOURCE_STATE_RENDER_TARGET);
   rtvs[0] = cpu_at(dx.rtv_cpu, dx.rtv_size, index * 3);
   rtvs[1] = cpu_at(dx.rtv_cpu, dx.rtv_size, index * 3 + 1);
   rtvs[2] = cpu_at(dx.rtv_cpu, dx.rtv_size, index * 3 + 2);
   dsv = cpu_at(dx.dsv_cpu, dx.dsv_size, index);
   if (t->motion)
   {
      transition(s->cmd, t->motion_image, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, HANDOFF_STATE, D3D12_RESOURCE_STATE_RENDER_TARGET);
      transition(s->cmd, t->depth_picture, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, HANDOFF_STATE, D3D12_RESOURCE_STATE_RENDER_TARGET);
   }
   ID3D12GraphicsCommandList_OMSetRenderTargets(s->cmd, t->motion ? 3 : 1, rtvs, FALSE, &dsv);
   /* (cleared at the first thing drawn: target_clear) */
   dx.cleared = false;

   heaps[0] = dx.srv_heap;
   heaps[1] = dx.sampler_heap;
   ID3D12GraphicsCommandList_SetDescriptorHeaps(s->cmd, 2, heaps);
   ID3D12GraphicsCommandList_SetGraphicsRootSignature(s->cmd, dx.root);
   ID3D12GraphicsCommandList_IASetPrimitiveTopology(s->cmd, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   dx.bound_vertices = dx.bound_indices = -1;
   ID3D12GraphicsCommandList_OMSetStencilRef(s->cmd, 1);

   frame->vertices = (rhi_vertex_t *)s->vertices.mapped;
   frame->indices = (uint32_t *)s->indices.mapped;
   return true;
}

static void d3d12_frame_end(struct retro_hw_upscaler_inputs *inputs, bool picture)
{
   d3d12_slot *s = dx.cur;
   d3d12_target *t = dx.target;
   ID3D12CommandList *list;
   if (!s)
      return;
   transition(s->cmd, t->color, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_RENDER_TARGET, dx.required_state);
   if (t->motion)
   {
      transition(s->cmd, t->motion_image, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_RENDER_TARGET, HANDOFF_STATE);
      transition(s->cmd, t->depth_picture, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_RENDER_TARGET, HANDOFF_STATE);
   }
   ID3D12GraphicsCommandList_Close(s->cmd);
   list = (ID3D12CommandList *)s->cmd;
   ID3D12CommandQueue_ExecuteCommandLists(dx.queue, 1, &list);
   s->fence_value = ++dx.fence_value;
   ID3D12CommandQueue_Signal(dx.queue, dx.fence, s->fence_value);
   if (picture && inputs && t->motion)
   {
      inputs->motion_vectors.image = (uint64_t)(uintptr_t)t->motion_image;
      inputs->motion_vectors.format = (unsigned)MOTION_FORMAT;
      inputs->motion_vectors.state = (unsigned)HANDOFF_STATE;
      inputs->motion_vectors.width = t->width;
      inputs->motion_vectors.height = t->height;
      inputs->depth.image = (uint64_t)(uintptr_t)t->depth_picture;
      inputs->depth.format = (unsigned)DEPTH_PICTURE_FORMAT;
      inputs->depth.state = (unsigned)HANDOFF_STATE;
      inputs->depth.width = t->width;
      inputs->depth.height = t->height;
   }
   if (!picture)
      ; /* the frontend keeps the one it has */
   else if (dx.v2)
      dx.iface->set_texture_fenced(dx.iface->handle, t->color, COLOR_FORMAT, dx.fence, s->fence_value);
   else
      dx.iface->set_texture(dx.iface->handle, t->color, COLOR_FORMAT);
   dx.cur = NULL;
   dx.target = NULL;
}

/* --- textures --- */

static unsigned char *staging_take(unsigned size, ID3D12Resource **buffer, UINT64 *offset)
{
   d3d12_slot *s = dx.cur;
   d3d12_staging *st;
   size = (size + 511u) & ~511u;
   for (st = s->staging; st; st = st->next)
   {
      if (st->capacity - st->used >= size)
         break;
   }
   if (!st)
   {
      /* a level's load of textures needs more chunks than a frame of
       * play ever does (the lightmaps a frame's lights change fit the
       * one each slot starts with): made here, kept for this slot */
      st = staging_make(s, size > STAGING_CHUNK ? size : STAGING_CHUNK);
      if (!st)
         return NULL;
   }
   *buffer = st->buffer;
   *offset = st->used;
   st->used += size;
   return st->mapped + *offset;
}

static void texture_copy(d3d12_texture *t, unsigned level, unsigned x, unsigned y, unsigned width, unsigned height,
      const uint32_t *pixels, D3D12_RESOURCE_STATES from)
{
   D3D12_TEXTURE_COPY_LOCATION dst, src;
   ID3D12Resource *buffer;
   UINT64 offset;
   unsigned pitch = (width * 4 + 255u) & ~255u, row;
   unsigned char *out = staging_take(pitch * height, &buffer, &offset);
   ID3D12GraphicsCommandList *cmd = dx.cur->cmd;
   if (!out)
      return;
   for (row = 0; row < height; row++)
      memcpy(out + (size_t)row * pitch, pixels + (size_t)row * width, (size_t)width * 4);
   transition(cmd, t->resource, level, from, D3D12_RESOURCE_STATE_COPY_DEST);
   memset(&dst, 0, sizeof(dst));
   dst.pResource = t->resource;
   dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   dst.SubresourceIndex = level;
   memset(&src, 0, sizeof(src));
   src.pResource = buffer;
   src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
   src.PlacedFootprint.Offset = offset;
   src.PlacedFootprint.Footprint.Format = COLOR_FORMAT;
   src.PlacedFootprint.Footprint.Width = width;
   src.PlacedFootprint.Footprint.Height = height;
   src.PlacedFootprint.Footprint.Depth = 1;
   src.PlacedFootprint.Footprint.RowPitch = pitch;
   ID3D12GraphicsCommandList_CopyTextureRegion(cmd, &dst, x, y, 0, &src, NULL);
   transition(cmd, t->resource, level, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
}

static void texture_retire(d3d12_texture *t)
{
   d3d12_slot *s = dx.cur;
   d3d12_garbage g;
   if (!t->resource)
      return;
   g.resource = t->resource;
   g.srv = t->srv;
   g.block = t->block;
   g.offset = t->offset;
   g.size = t->size;
   /* frames already handed over may still draw with it: released when
    * the fence has passed this frame */
   if (s && s->garbage_count < MAX_GARBAGE)
      s->garbage[s->garbage_count++] = g;
   else if (dx.orphans && dx.orphan_count < MAX_GARBAGE)
      dx.orphans[dx.orphan_count++] = g;
   else
   {
      fence_wait(dx.fence_value);
      garbage_drop(&g);
   }
   memset(t, 0, sizeof(*t));
   t->srv = -1;
}

static void d3d12_texture_image(unsigned slot, unsigned width, unsigned height, unsigned levels, const uint32_t *pixels)
{
   d3d12_texture *t = &dx.textures[slot];
   D3D12_RESOURCE_STATES from = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
   unsigned level;
   if (!dx.cur)
      return;
   if (t->width != width || t->height != height || t->levels != levels)
   {
      texture_retire(t);
      if (!dx.srv_free_count || !texture_make(t, width, height, levels))
         return;
      t->srv = dx.srv_free[--dx.srv_free_count];
      ID3D12Device_CreateShaderResourceView(dx.device, t->resource, NULL, cpu_at(dx.srv_cpu, dx.srv_size, (unsigned)t->srv));
      t->width = width;
      t->height = height;
      t->levels = levels;
      from = D3D12_RESOURCE_STATE_COPY_DEST;
   }
   for (level = 0; level < levels; level++)
   {
      texture_copy(t, level, 0, 0, width, height, pixels, from);
      pixels += (size_t)width * height;
      width = width > 1 ? width / 2 : 1;
      height = height > 1 ? height / 2 : 1;
   }
}

static void d3d12_texture_sub(unsigned slot, unsigned x, unsigned y, unsigned width, unsigned height, const uint32_t *pixels)
{
   d3d12_texture *t = &dx.textures[slot];
   if (!dx.cur || !t->resource)
      return;
   texture_copy(t, 0, x, y, width, height, pixels, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
}

static void d3d12_texture_free(unsigned slot)
{
   texture_retire(&dx.textures[slot]);
}

/* --- drawing --- */

/* Before the first thing drawn in a frame: one that draws nothing leaves
 * its targets, which the frontend may still be showing, as they were */
static void target_clear(void)
{
   static const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   static const float far_away[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
   ID3D12GraphicsCommandList *cmd = dx.cur->cmd;
   if (dx.cleared)
      return;
   dx.cleared = true;
   if (dx.target->motion)
   {
      ID3D12GraphicsCommandList_ClearRenderTargetView(cmd, cpu_at(dx.rtv_cpu, dx.rtv_size, dx.cur_index * 3 + 1), black, 0, NULL);
      ID3D12GraphicsCommandList_ClearRenderTargetView(cmd, cpu_at(dx.rtv_cpu, dx.rtv_size, dx.cur_index * 3 + 2), far_away, 0, NULL);
   }
   ID3D12GraphicsCommandList_ClearRenderTargetView(cmd, cpu_at(dx.rtv_cpu, dx.rtv_size, dx.cur_index * 3), black, 0, NULL);
   ID3D12GraphicsCommandList_ClearDepthStencilView(cmd, cpu_at(dx.dsv_cpu, dx.dsv_size, dx.cur_index),
         D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 1.0f, 1, 0, NULL);
}

static void d3d12_clear(unsigned mask, const float *color, const int *rect)
{
   d3d12_slot *s = dx.cur;
   D3D12_RECT r;
   D3D12_CLEAR_FLAGS flags = (D3D12_CLEAR_FLAGS)0;
   if (!s)
      return;
   target_clear();
   if (rect)
   {
      r.left = rect[0];
      r.top = rect[1];
      r.right = rect[0] + rect[2];
      r.bottom = rect[1] + rect[3];
   }
   if (mask & RHI_CLEAR_COLOR)
      ID3D12GraphicsCommandList_ClearRenderTargetView(s->cmd, cpu_at(dx.rtv_cpu, dx.rtv_size, dx.cur_index * 3),
            color, rect ? 1 : 0, rect ? &r : NULL);
   if (mask & RHI_CLEAR_DEPTH)
      flags = (D3D12_CLEAR_FLAGS)(flags | D3D12_CLEAR_FLAG_DEPTH);
   if (mask & RHI_CLEAR_STENCIL)
      flags = (D3D12_CLEAR_FLAGS)(flags | D3D12_CLEAR_FLAG_STENCIL);
   if (flags)
      ID3D12GraphicsCommandList_ClearDepthStencilView(s->cmd, cpu_at(dx.dsv_cpu, dx.dsv_size, dx.cur_index),
            flags, 1.0f, 1, rect ? 1 : 0, rect ? &r : NULL);
}

/* --- what stays: a level's geometry --- */

/* (frames already handed over may still draw from it: released when the
 * fence has passed this frame) */
static void buffer_retire(ID3D12Resource **resource)
{
   d3d12_slot *s = dx.cur;
   d3d12_garbage g;
   if (!*resource)
      return;
   memset(&g, 0, sizeof(g));
   g.resource = *resource;
   g.srv = -1;
   if (s && s->garbage_count < MAX_GARBAGE)
      s->garbage[s->garbage_count++] = g;
   else
   {
      fence_wait(dx.fence_value);
      garbage_drop(&g);
   }
   *resource = NULL;
}

static unsigned d3d12_shaders(void)
{
   return (1u << RHI_SHADER_WARP) | (1u << RHI_SHADER_MODEL) | (1u << RHI_SHADER_PARTICLE);
}

static bool d3d12_fixed_begin(size_t vertex_bytes, size_t indices, void **vertices, uint32_t **index)
{
   if (!dx.cur)
      return false;
   buffer_retire(&dx.fixed);
   buffer_free(&dx.fixed_staging);
   dx.fixed_vertex_bytes = ((UINT64)vertex_bytes + 3) & ~(UINT64)3;
   dx.fixed_index_bytes = (UINT64)indices * sizeof(uint32_t);
   dx.bound_vertices = dx.bound_indices = -1;
   if (!buffer_make(&dx.fixed_staging, dx.fixed_vertex_bytes + dx.fixed_index_bytes))
   {
      buffer_free(&dx.fixed_staging);
      return false;
   }
   *vertices = dx.fixed_staging.mapped;
   *index = (uint32_t *)(void *)((unsigned char *)dx.fixed_staging.mapped + (size_t)dx.fixed_vertex_bytes);
   return true;
}

static bool d3d12_fixed_end(void)
{
   D3D12_HEAP_PROPERTIES props;
   D3D12_RESOURCE_DESC desc;
   if (!dx.cur || !dx.fixed_staging.resource)
      return false;
   heap_properties(&props, D3D12_HEAP_TYPE_DEFAULT);
   memset(&desc, 0, sizeof(desc));
   desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   desc.Width = dx.fixed_vertex_bytes + dx.fixed_index_bytes;
   desc.Height = 1;
   desc.DepthOrArraySize = 1;
   desc.MipLevels = 1;
   desc.SampleDesc.Count = 1;
   desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   /* (a buffer starts as COMMON, and is a copy's destination by being one) */
   if (FAILED(ID3D12Device_CreateCommittedResource(dx.device, &props, D3D12_HEAP_FLAG_NONE, &desc,
               D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource, (void **)&dx.fixed)))
   {
      dx.fixed = NULL;
      buffer_free(&dx.fixed_staging);
      return false;
   }
   dx.fixed_address = ID3D12Resource_GetGPUVirtualAddress(dx.fixed);
   ID3D12GraphicsCommandList_CopyBufferRegion(dx.cur->cmd, dx.fixed, 0, dx.fixed_staging.resource, 0, desc.Width);
   transition(dx.cur->cmd, dx.fixed, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COPY_DEST,
         (D3D12_RESOURCE_STATES)(D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_INDEX_BUFFER));
   buffer_retire(&dx.fixed_staging.resource);
   buffer_free(&dx.fixed_staging);
   return true;
}

/* The vertices and indices @d is drawn with, where the last one's are not
 * the same */
static void streams_bind(const rhi_draw_t *d)
{
   d3d12_slot *s = dx.cur;
   D3D12_VERTEX_BUFFER_VIEW views[5];
   D3D12_INDEX_BUFFER_VIEW ibv;
   unsigned i, count;
   if (d->shader == RHI_SHADER_MODEL || d->shader == RHI_SHADER_PARTICLE)
   {
      count = d->shader == RHI_SHADER_MODEL ? 5 : 2;
      for (i = 0; i < count; i++)
      {
         views[i].BufferLocation = dx.fixed_address + d->streams[i];
         views[i].SizeInBytes = (UINT)(dx.fixed_vertex_bytes - d->streams[i]);
         views[i].StrideInBytes = i ? 4 : 8;
      }
      if (d->shader == RHI_SHADER_PARTICLE)
      {
         views[1].BufferLocation = s->vertices.address + d->streams[1];
         views[1].SizeInBytes = d->instances * (UINT)sizeof(rhi_particle_t);
         views[1].StrideInBytes = sizeof(rhi_particle_t);
      }
      ID3D12GraphicsCommandList_IASetVertexBuffers(s->cmd, 0, count, views);
      dx.bound_vertices = -1;
   }
   else if (dx.bound_vertices != d->fixed)
   {
      views[0].BufferLocation = d->fixed ? dx.fixed_address : s->vertices.address;
      views[0].SizeInBytes = d->fixed ? (UINT)dx.fixed_vertex_bytes : RHI_MAX_VERTICES * (UINT)sizeof(rhi_vertex_t);
      views[0].StrideInBytes = sizeof(rhi_vertex_t);
      ID3D12GraphicsCommandList_IASetVertexBuffers(s->cmd, 0, 1, views);
      dx.bound_vertices = d->fixed;
   }
   i = d->shader == RHI_SHADER_MODEL;
   if (d->shader != RHI_SHADER_PARTICLE && dx.bound_indices != (int)i)
   {
      ibv.BufferLocation = i ? dx.fixed_address + dx.fixed_vertex_bytes : s->indices.address;
      ibv.SizeInBytes = i ? (UINT)dx.fixed_index_bytes : RHI_MAX_INDICES * (UINT)sizeof(uint32_t);
      ibv.Format = DXGI_FORMAT_R32_UINT;
      ID3D12GraphicsCommandList_IASetIndexBuffer(s->cmd, &ibv);
      dx.bound_indices = (int)i;
   }
}

static void d3d12_draw(const rhi_draw_t *d)
{
   d3d12_slot *s = dx.cur;
   const d3d12_texture *t;
   ID3D12PipelineState *pipeline;
   D3D12_VIEWPORT viewport;
   D3D12_RECT scissor;
   D3D12_GPU_DESCRIPTOR_HANDLE handle;
   if (!s || dx.draws >= RHI_MAX_BATCHES || d->scissor[2] <= 0 || d->scissor[3] <= 0)
      return;
   target_clear();
   t = &dx.textures[d->texture];
   if (!t->resource)
      t = &dx.textures[RHI_TEX_WHITE];
   pipeline = dx.pipelines[dx.target->motion ? 1 : 0][d->shader][d->key & (RHI_KEY_COUNT - 1)];
   if (!t->resource || !pipeline)
      return;
   if (pipeline != dx.bound_pipeline)
   {
      ID3D12GraphicsCommandList_SetPipelineState(s->cmd, pipeline);
      dx.bound_pipeline = pipeline;
   }
   viewport.TopLeftX = d->viewport[0];
   viewport.TopLeftY = d->viewport[1];
   viewport.Width = d->viewport[2];
   viewport.Height = d->viewport[3];
   viewport.MinDepth = d->depth_min;
   viewport.MaxDepth = d->depth_max;
   ID3D12GraphicsCommandList_RSSetViewports(s->cmd, 1, &viewport);
   scissor.left = d->scissor[0];
   scissor.top = d->scissor[1];
   scissor.right = d->scissor[0] + d->scissor[2];
   scissor.bottom = d->scissor[1] + d->scissor[3];
   ID3D12GraphicsCommandList_RSSetScissorRects(s->cmd, 1, &scissor);
   memcpy((unsigned char *)s->constants.mapped + (size_t)dx.draws * CONSTANT_STRIDE, d->constants, sizeof(d->constants));
   if (d->more_rows)
      memcpy((unsigned char *)s->constants.mapped + (size_t)dx.draws * CONSTANT_STRIDE + sizeof(d->constants), d->more,
            d->more_rows * 4 * sizeof(float));
   ID3D12GraphicsCommandList_SetGraphicsRootConstantBufferView(s->cmd, 0,
         s->constants.address + (UINT64)dx.draws * CONSTANT_STRIDE);
   if (t->srv != dx.bound_srv)
   {
      handle = dx.srv_gpu;
      handle.ptr += (UINT64)dx.srv_size * (unsigned)t->srv;
      ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(s->cmd, 1, handle);
      dx.bound_srv = t->srv;
   }
   if (d->sampler != dx.bound_sampler)
   {
      handle = dx.sampler_gpu;
      handle.ptr += (UINT64)dx.sampler_size * d->sampler;
      ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(s->cmd, 2, handle);
      dx.bound_sampler = d->sampler;
   }
   streams_bind(d);
   if (d->shader == RHI_SHADER_PARTICLE)
      ID3D12GraphicsCommandList_DrawInstanced(s->cmd, d->vertex_count, d->instances, 0, 0);
   else
      ID3D12GraphicsCommandList_DrawIndexedInstanced(s->cmd, d->index_count, 1, d->first_index, 0, 0);
   dx.draws += (unsigned)((sizeof(d->constants) + d->more_rows * 4 * sizeof(float) + CONSTANT_STRIDE - 1) / CONSTANT_STRIDE);
}

/* --- the context --- */

static void d3d12_destroy(void)
{
   unsigned i, m, k;
   if (dx.fence && dx.queue)
   {
      /* everything submitted has run before anything is released */
      UINT64 value = ++dx.fence_value;
      if (SUCCEEDED(ID3D12CommandQueue_Signal(dx.queue, dx.fence, value)))
         fence_wait(value);
   }
   for (i = 0; i < MAX_SYNC; i++)
   {
      if (dx.slots[i].made)
         slot_free(&dx.slots[i]);
      slot_targets_free(&dx.targets[i]);
   }
   for (i = 0; i < RHI_MAX_TEXTURES; i++)
      RELEASE(dx.textures[i].resource);
   for (i = 0; i < dx.orphan_count; i++)
      RELEASE(dx.orphans[i].resource);
   free(dx.orphans);
   /* (the heaps after everything placed in them) */
   for (i = 0; i < POOL_BLOCKS; i++)
      RELEASE(dx.blocks[i].heap);
   free(dx.srv_free);
   RELEASE(dx.fixed);
   buffer_free(&dx.fixed_staging);
   for (m = 0; m < 2; m++)
      for (k = 0; k < RHI_SHADER_COUNT; k++)
         for (i = 0; i < RHI_KEY_COUNT; i++)
            RELEASE(dx.pipelines[m][k][i]);
   RELEASE(dx.root);
   RELEASE(dx.srv_heap);
   RELEASE(dx.sampler_heap);
   RELEASE(dx.rtv_heap);
   RELEASE(dx.dsv_heap);
   RELEASE(dx.fence);
   if (dx.fence_event)
      CloseHandle(dx.fence_event);
   memset(&dx, 0, sizeof(dx));
}

static bool heap_make(ID3D12DescriptorHeap **out, D3D12_DESCRIPTOR_HEAP_TYPE type, unsigned count, bool visible)
{
   D3D12_DESCRIPTOR_HEAP_DESC desc;
   memset(&desc, 0, sizeof(desc));
   desc.Type = type;
   desc.NumDescriptors = count;
   desc.Flags = visible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
   return SUCCEEDED(ID3D12Device_CreateDescriptorHeap(dx.device, &desc, &IID_ID3D12DescriptorHeap, (void **)out));
}

typedef HRESULT (WINAPI *serialize_root_fn)(const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob **, ID3DBlob **);

static bool root_make(void)
{
   D3D12_ROOT_PARAMETER params[3];
   D3D12_DESCRIPTOR_RANGE ranges[2];
   D3D12_ROOT_SIGNATURE_DESC desc;
   ID3DBlob *blob = NULL;
   HMODULE lib = GetModuleHandleA("d3d12.dll");
   union
   {
      FARPROC found;
      serialize_root_fn call;
   } serialize;
   bool ok;
   /* (the frontend has d3d12.dll loaded: no import of it is needed) */
   serialize.found = lib ? GetProcAddress(lib, "D3D12SerializeRootSignature") : NULL;
   if (!serialize.found)
      return false;
   memset(params, 0, sizeof(params));
   memset(ranges, 0, sizeof(ranges));
   params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
   params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
   ranges[0].NumDescriptors = 1;
   params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   params[1].DescriptorTable.NumDescriptorRanges = 1;
   params[1].DescriptorTable.pDescriptorRanges = &ranges[0];
   params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
   ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
   ranges[1].NumDescriptors = 1;
   params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   params[2].DescriptorTable.NumDescriptorRanges = 1;
   params[2].DescriptorTable.pDescriptorRanges = &ranges[1];
   params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
   memset(&desc, 0, sizeof(desc));
   desc.NumParameters = 3;
   desc.pParameters = params;
   desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
   if (FAILED(serialize.call(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, NULL)) || !blob)
      return false;
   ok = SUCCEEDED(ID3D12Device_CreateRootSignature(dx.device, 0, blob->lpVtbl->GetBufferPointer(blob),
            blob->lpVtbl->GetBufferSize(blob), &IID_ID3D12RootSignature, (void **)&dx.root));
   blob->lpVtbl->Release(blob);
   return ok;
}

#define SHADER_CODE(name) { { name##_dxbc, sizeof(name##_dxbc) }, { name##_dxil, sizeof(name##_dxil) } }

static bool pipeline_make(bool motion, unsigned shader, unsigned key, bool dxil, ID3D12PipelineState **out)
{
   static const D3D12_INPUT_ELEMENT_DESC elements[3] =
   {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
   };
   static const D3D12_INPUT_ELEMENT_DESC warp_elements[2] =
   {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
   };
   static const D3D12_INPUT_ELEMENT_DESC model_elements[5] =
   {
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "POSE", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "POSE", 1, DXGI_FORMAT_R8G8B8A8_UNORM, 2, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "POSE", 2, DXGI_FORMAT_R8G8B8A8_UNORM, 3, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "POSE", 3, DXGI_FORMAT_R8G8B8A8_UNORM, 4, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
   };
   static const D3D12_INPUT_ELEMENT_DESC particle_elements[3] =
   {
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
      { "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 12, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 }
   };
   static const struct { const D3D12_INPUT_ELEMENT_DESC *elements; unsigned count; } layouts[RHI_SHADER_COUNT] =
   {
      { elements, 3 }, { warp_elements, 2 }, { model_elements, 5 }, { particle_elements, 3 }
   };
   /* [shader][dxil] */
   static const D3D12_SHADER_BYTECODE code[RHI_SHADER_COUNT][2] =
   {
      SHADER_CODE(q2_vs), SHADER_CODE(q2_vs_warp), SHADER_CODE(q2_vs_model), SHADER_CODE(q2_vs_particle)
   };
   D3D12_GRAPHICS_PIPELINE_STATE_DESC desc;
   D3D12_RENDER_TARGET_BLEND_DESC *rt;
   unsigned cull = (key & RHI_KEY_CULL_MASK) >> RHI_KEY_CULL_SHIFT;
   memset(&desc, 0, sizeof(desc));
   desc.pRootSignature = dx.root;
   /* the bytecode is handed over in place */
   desc.VS = code[shader][dxil ? 1 : 0];
   if (dxil)
   {
      desc.PS.pShaderBytecode = motion ? q2_ps_motion_dxil : q2_ps_dxil;
      desc.PS.BytecodeLength = motion ? sizeof(q2_ps_motion_dxil) : sizeof(q2_ps_dxil);
   }
   else
   {
      desc.PS.pShaderBytecode = motion ? q2_ps_motion_dxbc : q2_ps_dxbc;
      desc.PS.BytecodeLength = motion ? sizeof(q2_ps_motion_dxbc) : sizeof(q2_ps_dxbc);
   }
   rt = &desc.BlendState.RenderTarget[0];
   rt->RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
   rt->BlendOp = rt->BlendOpAlpha = D3D12_BLEND_OP_ADD;
   rt->SrcBlend = rt->SrcBlendAlpha = D3D12_BLEND_ONE;
   rt->DestBlend = rt->DestBlendAlpha = D3D12_BLEND_ZERO;
   rt->LogicOp = D3D12_LOGIC_OP_NOOP;
   switch (key & RHI_KEY_BLEND_MASK)
   {
      case RHI_BLEND_ALPHA:
         rt->BlendEnable = TRUE;
         rt->SrcBlend = rt->SrcBlendAlpha = D3D12_BLEND_SRC_ALPHA;
         rt->DestBlend = rt->DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
         break;
      case RHI_BLEND_ADD:
         rt->BlendEnable = TRUE;
         rt->DestBlend = rt->DestBlendAlpha = D3D12_BLEND_ONE;
         break;
      case RHI_BLEND_MODULATE:
         rt->BlendEnable = TRUE;
         rt->SrcBlend = rt->SrcBlendAlpha = D3D12_BLEND_ZERO;
         rt->DestBlend = D3D12_BLEND_SRC_COLOR;
         rt->DestBlendAlpha = D3D12_BLEND_SRC_ALPHA;
         break;
      default:
         break;
   }
   if (motion)
   {
      /* the motion blends as the colour does (the batch's constants
       * see to what that leaves); the picture of the depth is written
       * where the depth is */
      desc.BlendState.IndependentBlendEnable = TRUE;
      desc.BlendState.RenderTarget[1] = *rt;
      desc.BlendState.RenderTarget[2].LogicOp = D3D12_LOGIC_OP_NOOP;
      desc.BlendState.RenderTarget[2].BlendOp = desc.BlendState.RenderTarget[2].BlendOpAlpha = D3D12_BLEND_OP_ADD;
      desc.BlendState.RenderTarget[2].SrcBlend = desc.BlendState.RenderTarget[2].SrcBlendAlpha = D3D12_BLEND_ONE;
      desc.BlendState.RenderTarget[2].DestBlend = desc.BlendState.RenderTarget[2].DestBlendAlpha = D3D12_BLEND_ZERO;
      desc.BlendState.RenderTarget[2].RenderTargetWriteMask =
         (key & RHI_KEY_DEPTH_WRITE) ? D3D12_COLOR_WRITE_ENABLE_ALL : 0;
   }
   desc.SampleMask = 0xffffffffu;
   desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
   desc.RasterizerState.CullMode = cull == RHI_CULL_FRONT ? D3D12_CULL_MODE_FRONT
      : cull == RHI_CULL_BACK ? D3D12_CULL_MODE_BACK : D3D12_CULL_MODE_NONE;
   /* as OpenGL's: the picture is the same way up */
   desc.RasterizerState.FrontCounterClockwise = TRUE;
   desc.RasterizerState.DepthClipEnable = TRUE;
   desc.DepthStencilState.DepthEnable = (key & RHI_KEY_DEPTH_TEST) != 0;
   desc.DepthStencilState.DepthWriteMask = (key & RHI_KEY_DEPTH_WRITE) ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
   desc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
   desc.DepthStencilState.StencilEnable = (key & RHI_KEY_STENCIL) != 0;
   desc.DepthStencilState.StencilReadMask = 2;
   desc.DepthStencilState.StencilWriteMask = 0xff;
   desc.DepthStencilState.FrontFace.StencilFailOp = D3D12_STENCIL_OP_KEEP;
   desc.DepthStencilState.FrontFace.StencilDepthFailOp = D3D12_STENCIL_OP_KEEP;
   desc.DepthStencilState.FrontFace.StencilPassOp = D3D12_STENCIL_OP_INCR_SAT;
   desc.DepthStencilState.FrontFace.StencilFunc = D3D12_COMPARISON_FUNC_EQUAL;
   desc.DepthStencilState.BackFace = desc.DepthStencilState.FrontFace;
   desc.InputLayout.pInputElementDescs = layouts[shader].elements;
   desc.InputLayout.NumElements = layouts[shader].count;
   desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
   desc.NumRenderTargets = motion ? 3 : 1;
   desc.RTVFormats[0] = COLOR_FORMAT;
   if (motion)
   {
      desc.RTVFormats[1] = MOTION_FORMAT;
      desc.RTVFormats[2] = DEPTH_PICTURE_FORMAT;
   }
   desc.DSVFormat = DEPTH_FORMAT;
   desc.SampleDesc.Count = 1;
   return SUCCEEDED(ID3D12Device_CreateGraphicsPipelineState(dx.device, &desc, &IID_ID3D12PipelineState, (void **)out));
}

static bool pipelines_make(bool dxil)
{
   unsigned i, m, k;
   bool ok = true;
   for (m = 0; m < 2; m++)
      for (k = 0; k < RHI_SHADER_COUNT; k++)
         for (i = 0; i < RHI_KEY_COUNT; i++)
            if (ok && RHI_SHADER_KEY_VALID(k, i))
               ok = pipeline_make(m != 0, k, i, dxil, &dx.pipelines[m][k][i]);
   for (m = 0; m < 2 && !ok; m++)
      for (k = 0; k < RHI_SHADER_COUNT; k++)
         for (i = 0; i < RHI_KEY_COUNT; i++)
            RELEASE(dx.pipelines[m][k][i]);
   return ok;
}

static bool d3d12_make(void)
{
   D3D12_FEATURE_DATA_SHADER_MODEL model;
   bool dxil;
   unsigned i;
   dx.fence_event = CreateEventA(NULL, FALSE, FALSE, NULL);
   if (!dx.fence_event
         || FAILED(ID3D12Device_CreateFence(dx.device, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&dx.fence)))
      return false;
   if (!heap_make(&dx.srv_heap, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, SRV_SLOTS, true)
         || !heap_make(&dx.sampler_heap, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, RHI_SAMPLER_COUNT, true)
         || !heap_make(&dx.rtv_heap, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, MAX_SYNC * 3, false)
         || !heap_make(&dx.dsv_heap, D3D12_DESCRIPTOR_HEAP_TYPE_DSV, MAX_SYNC, false))
      return false;
   dx.srv_cpu = heap_cpu_start(dx.srv_heap);
   dx.srv_gpu = heap_gpu_start(dx.srv_heap);
   dx.sampler_cpu = heap_cpu_start(dx.sampler_heap);
   dx.sampler_gpu = heap_gpu_start(dx.sampler_heap);
   dx.rtv_cpu = heap_cpu_start(dx.rtv_heap);
   dx.dsv_cpu = heap_cpu_start(dx.dsv_heap);
   dx.srv_size = ID3D12Device_GetDescriptorHandleIncrementSize(dx.device, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
   dx.sampler_size = ID3D12Device_GetDescriptorHandleIncrementSize(dx.device, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
   dx.rtv_size = ID3D12Device_GetDescriptorHandleIncrementSize(dx.device, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
   dx.dsv_size = ID3D12Device_GetDescriptorHandleIncrementSize(dx.device, D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
   dx.srv_free = (int *)malloc(SRV_SLOTS * sizeof(int));
   dx.orphans = (d3d12_garbage *)calloc(MAX_GARBAGE, sizeof(d3d12_garbage));
   if (!dx.srv_free || !dx.orphans)
      return false;
   for (i = 0; i < SRV_SLOTS; i++)
      dx.srv_free[i] = (int)(SRV_SLOTS - 1 - i);
   dx.srv_free_count = SRV_SLOTS;
   for (i = 0; i < RHI_MAX_TEXTURES; i++)
      dx.textures[i].srv = -1;
   for (i = 0; i < RHI_SAMPLER_COUNT; i++)
   {
      D3D12_SAMPLER_DESC desc;
      unsigned min = RHI_SAMPLER_MIN(i);
      memset(&desc, 0, sizeof(desc));
      desc.Filter = (D3D12_FILTER)(((min & 1) ? 0x10 : 0) | (RHI_SAMPLER_MAG_LINEAR(i) ? 0x4 : 0) | (min >= 4 ? 0x1 : 0));
      desc.AddressU = desc.AddressV = desc.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
      desc.MaxAnisotropy = 1;
      desc.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
      desc.MaxLOD = min >= 2 ? D3D12_FLOAT32_MAX : 0.0f;
      ID3D12Device_CreateSampler(dx.device, &desc, cpu_at(dx.sampler_cpu, dx.sampler_size, i));
   }
   if (!root_make())
      return false;
   /* DXIL where the device says shader model 6.0; if its pipelines do
    * not come, and where it does not, DXBC */
   model.HighestShaderModel = (D3D_SHADER_MODEL)0x60;
   dxil = SUCCEEDED(ID3D12Device_CheckFeatureSupport(dx.device, D3D12_FEATURE_SHADER_MODEL, &model, sizeof(model)))
      && (unsigned)model.HighestShaderModel >= 0x60;
   if (dxil && !pipelines_make(true))
      dxil = false;
   if (!dxil && !pipelines_make(false))
      return false;
   if (dx.log)
      dx.log(RETRO_LOG_INFO, "[d3d12] the shaders as %s\n", dxil ? "DXIL" : "DXBC");
   /* what frames are recorded with: one for each index a frame can come
    * in, and one more for a frame begun before the last of those is back */
   {
      unsigned mask = dx.v2 ? dx.iface->get_sync_index_mask(dx.iface->handle) : (1u << V1_SLOTS) - 1;
      unsigned count = 1;
      for (i = 0; i < MAX_SYNC; i++)
         if (mask & (1u << i))
            count++;
      for (i = 0; i < count && i < MAX_SYNC; i++)
         if (!slot_make(&dx.slots[i]))
            return false;
   }
   return true;
}

static bool d3d12_reset(retro_environment_t env, retro_log_printf_t log)
{
   const struct retro_hw_render_interface_d3d12 *iface = NULL;
   memset(&dx, 0, sizeof(dx));
   if (!env(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void *)&iface) || !iface
         || iface->interface_type != RETRO_HW_RENDER_INTERFACE_D3D12
         || iface->interface_version < RETRO_HW_RENDER_INTERFACE_D3D12_VERSION)
   {
      if (log)
         log(RETRO_LOG_ERROR, "[d3d12] no usable render interface from the frontend\n");
      return false;
   }
   dx.iface = iface;
   dx.log = log;
   dx.device = iface->device;
   dx.queue = iface->queue;
   dx.required_state = iface->required_state;
   dx.v2 = iface->interface_version >= RETRO_HW_RENDER_INTERFACE_D3D12_VERSION_2
      && iface->get_sync_index && iface->wait_sync_index && iface->set_texture_fenced;
   if (!d3d12_make())
   {
      if (log)
         log(RETRO_LOG_ERROR, "[d3d12] could not make the renderer's objects\n");
      d3d12_destroy();
      return false;
   }
   return true;
}

static void d3d12_setup(struct retro_hw_render_callback *cb, retro_environment_t env)
{
   static const struct retro_hw_render_context_negotiation_interface_d3d12 negotiation =
   {
      RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12,
      RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12_VERSION,
      RETRO_HW_RENDER_INTERFACE_D3D12_VERSION_2
   };
   struct retro_hw_render_context_negotiation_interface probe;
   cb->context_type = RETRO_HW_CONTEXT_D3D12;
   cb->version_major = 12;
   cb->version_minor = 0;
   /* version 2 of the render interface, where the frontend has it */
   probe.interface_type = RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D12;
   probe.interface_version = 0;
   if (env(RETRO_ENVIRONMENT_GET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_SUPPORT, &probe)
         && probe.interface_version >= 1)
      env(RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE, (void *)&negotiation);
}

const rhi_backend_t rhi_backend_d3d12 =
{
   "d3d12",
   RETRO_HW_CONTEXT_D3D12,
   RHI_CAP_UPSCALER,
   d3d12_setup,
   d3d12_reset,
   d3d12_destroy,
   d3d12_frame_begin,
   d3d12_frame_ready,
   d3d12_frame_end,
   d3d12_texture_image,
   d3d12_texture_sub,
   d3d12_texture_free,
   d3d12_clear,
   d3d12_draw,
   NULL,
   d3d12_shaders,
   d3d12_fixed_begin,
   d3d12_fixed_end
};

#endif
