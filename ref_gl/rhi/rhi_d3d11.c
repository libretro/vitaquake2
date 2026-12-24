/*
 * ref_gl's batches on Direct3D 11, through libretro's D3D11 interface
 * (version 2 where the frontend has it: the context taken in turns and a
 * texture per sync index; version 1 otherwise).
 *
 * Under version 2 a frame is recorded on a deferred context of the core's
 * own, with nothing held, and the frontend's context is taken only to
 * play the recording at the frame's end: the frontend's thread is not
 * kept from its own frame while the game runs.
 *
 * The shaders are DXBC kept in shaders/q2_dxbc.inc; nothing is compiled.
 * Every state object is made at context reset.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#ifdef HAVE_D3D11

#include <stdlib.h>
#include <string.h>

#include "rhi.h"

#define COBJMACROS
#define CINTERFACE
#include <libretro_d3d11.h>

#include "shaders/q2_dxbc.inc"

#define MAX_SYNC 8

typedef struct d3d11_texture
{
   ID3D11Texture2D *texture;
   ID3D11ShaderResourceView *view;
   unsigned width, height, levels;
} d3d11_texture;

typedef struct d3d11_target
{
   ID3D11Texture2D *texture;
   ID3D11RenderTargetView *rtv;
   ID3D11ShaderResourceView *srv;
   unsigned width, height;
} d3d11_target;

static struct
{
   const struct retro_hw_render_interface_d3d11 *iface;
   ID3D11Device *device;
   /* what the frame is drawn with: the frontend's context, or the
    * deferred one the frame is recorded on */
   ID3D11DeviceContext *context;
   ID3D11DeviceContext *immediate, *deferred;
   bool v2;
   ID3D11VertexShader *vs[RHI_SHADER_COUNT];
   ID3D11PixelShader *ps;
   ID3D11InputLayout *layout[RHI_SHADER_COUNT];
   ID3D11BlendState *blend[4];
   /* [depth test][depth write][stencil] */
   ID3D11DepthStencilState *depth[2][2][2];
   ID3D11RasterizerState *raster[3];
   ID3D11SamplerState *samplers[RHI_SAMPLER_COUNT];
   /* the constants of a batch, and of one with rows of its own */
   ID3D11Buffer *constants, *more_constants, *vertices, *indices;
   /* the level's geometry, and what it is written in before */
   ID3D11Buffer *fixed_vertices, *fixed_indices;
   void *fixed_memory;
   size_t fixed_vertex_bytes, fixed_index_bytes;
   d3d11_texture textures[RHI_MAX_TEXTURES];
   d3d11_target targets[MAX_SYNC];
   ID3D11Texture2D *depth_texture;
   ID3D11DepthStencilView *dsv;
   unsigned depth_width, depth_height;
   /* the frame's geometry, copied to the buffers as it is drawn */
   bool geometry_mapped;
   d3d11_target *cur;
   bool locked;
   bool cleared;
   unsigned bound_key;
   ID3D11ShaderResourceView *bound_view;
   ID3D11SamplerState *bound_sampler;
   /* the shader, the constants (0: a plain batch's) and the vertices and
    * indices (0: the frame's own) bound; -1 for neither */
   int bound_shader, bound_constants, bound_vertices, bound_indices;
} dx;

#define RELEASE(p) do { if (p) { (p)->lpVtbl->Release(p); (p) = NULL; } } while (0)

static void target_free(d3d11_target *t)
{
   RELEASE(t->srv);
   RELEASE(t->rtv);
   RELEASE(t->texture);
   t->width = t->height = 0;
}

static bool target_make(d3d11_target *t, unsigned width, unsigned height)
{
   D3D11_TEXTURE2D_DESC desc;
   target_free(t);
   memset(&desc, 0, sizeof(desc));
   desc.Width = width;
   desc.Height = height;
   desc.MipLevels = 1;
   desc.ArraySize = 1;
   desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   desc.SampleDesc.Count = 1;
   desc.Usage = D3D11_USAGE_DEFAULT;
   desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
   if (FAILED(ID3D11Device_CreateTexture2D(dx.device, &desc, NULL, &t->texture))
         || FAILED(ID3D11Device_CreateRenderTargetView(dx.device, (ID3D11Resource *)t->texture, NULL, &t->rtv))
         || FAILED(ID3D11Device_CreateShaderResourceView(dx.device, (ID3D11Resource *)t->texture, NULL, &t->srv)))
   {
      target_free(t);
      return false;
   }
   t->width = width;
   t->height = height;
   return true;
}

static bool depth_make(unsigned width, unsigned height)
{
   D3D11_TEXTURE2D_DESC desc;
   RELEASE(dx.dsv);
   RELEASE(dx.depth_texture);
   memset(&desc, 0, sizeof(desc));
   desc.Width = width;
   desc.Height = height;
   desc.MipLevels = 1;
   desc.ArraySize = 1;
   desc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
   desc.SampleDesc.Count = 1;
   desc.Usage = D3D11_USAGE_DEFAULT;
   desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
   if (FAILED(ID3D11Device_CreateTexture2D(dx.device, &desc, NULL, &dx.depth_texture))
         || FAILED(ID3D11Device_CreateDepthStencilView(dx.device, (ID3D11Resource *)dx.depth_texture, NULL, &dx.dsv)))
      return false;
   dx.depth_width = width;
   dx.depth_height = height;
   return true;
}

/* The frame's vertices and indices are written straight into the
 * buffers.  A buffer cannot be drawn from while it is mapped, so a draw
 * unmaps both and the state tracker asks for them again (geometry_map)
 * before it writes more: what is there already is not touched. */
static void geometry_unmap(void)
{
   if (!dx.geometry_mapped)
      return;
   ID3D11DeviceContext_Unmap(dx.context, (ID3D11Resource *)dx.vertices, 0);
   ID3D11DeviceContext_Unmap(dx.context, (ID3D11Resource *)dx.indices, 0);
   dx.geometry_mapped = false;
}

static void geometry_map(rhi_frame_t *frame, D3D11_MAP how)
{
   D3D11_MAPPED_SUBRESOURCE v, i;
   frame->vertices = NULL;
   frame->indices = NULL;
   if (dx.geometry_mapped)
      geometry_unmap();
   if (FAILED(ID3D11DeviceContext_Map(dx.context, (ID3D11Resource *)dx.vertices, 0, how, 0, &v)))
      return;
   if (FAILED(ID3D11DeviceContext_Map(dx.context, (ID3D11Resource *)dx.indices, 0, how, 0, &i)))
   {
      ID3D11DeviceContext_Unmap(dx.context, (ID3D11Resource *)dx.vertices, 0);
      return;
   }
   dx.geometry_mapped = true;
   frame->vertices = (rhi_vertex_t *)v.pData;
   frame->indices = (uint32_t *)i.pData;
}

static void d3d11_geometry_map(rhi_frame_t *frame)
{
   if (dx.cur)
      geometry_map(frame, D3D11_MAP_WRITE_NO_OVERWRITE);
}

static bool d3d11_frame_begin(rhi_frame_t *frame)
{
   unsigned index = 0;
   d3d11_target *t;
   if (!dx.device)
      return false;
   if (dx.v2)
   {
      index = dx.iface->get_sync_index(dx.iface->handle);
      if (index >= MAX_SYNC)
         return false;
      if (!dx.deferred)
      {
         /* the frontend is done with this index's texture */
         dx.iface->wait_sync_index(dx.iface->handle);
         dx.iface->lock_context(dx.iface->handle);
         dx.locked = true;
      }
   }
   t = &dx.targets[index];
   if ((t->width != frame->width || t->height != frame->height) && !target_make(t, frame->width, frame->height))
      goto fail;
   if ((dx.depth_width != frame->width || dx.depth_height != frame->height) && !depth_make(frame->width, frame->height))
      goto fail;
   dx.cur = t;
   /* the frontend has had the context: everything is set again */
   {
      ID3D11ShaderResourceView *none = NULL;
      ID3D11DeviceContext_PSSetShaderResources(dx.context, 0, 1, &none);
      ID3D11DeviceContext_OMSetRenderTargets(dx.context, 1, &t->rtv, dx.dsv);
      /* (cleared at the first thing drawn: target_clear) */
      dx.cleared = false;
   }
   ID3D11DeviceContext_IASetPrimitiveTopology(dx.context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   ID3D11DeviceContext_PSSetShader(dx.context, dx.ps, NULL, 0);
   ID3D11DeviceContext_GSSetShader(dx.context, NULL, NULL, 0);
   ID3D11DeviceContext_HSSetShader(dx.context, NULL, NULL, 0);
   ID3D11DeviceContext_DSSetShader(dx.context, NULL, NULL, 0);
   dx.bound_shader = dx.bound_constants = dx.bound_vertices = dx.bound_indices = -1;
   dx.bound_key = ~0u;
   dx.bound_view = NULL;
   dx.bound_sampler = NULL;
   /* (a frame starts the buffers over) */
   geometry_map(frame, D3D11_MAP_WRITE_DISCARD);
   if (frame->vertices)
      return true;
   dx.cur = NULL;
fail:
   if (dx.locked)
   {
      dx.iface->unlock_context(dx.iface->handle);
      dx.locked = false;
   }
   return false;
}

static void d3d11_frame_end(struct retro_hw_upscaler_inputs *inputs, bool picture)
{
   ID3D11RenderTargetView *none = NULL;
   (void)inputs;
   if (!dx.cur)
      return;
   geometry_unmap();
   ID3D11DeviceContext_OMSetRenderTargets(dx.context, 1, &none, NULL);
   if (dx.deferred)
   {
      /* the recording, played with the frontend's context held: only
       * now is this index's texture drawn into, so only now does the
       * frontend have to be done with it */
      ID3D11CommandList *list = NULL;
      HRESULT hr = ID3D11DeviceContext_FinishCommandList(dx.deferred, FALSE, &list);
      dx.iface->wait_sync_index(dx.iface->handle);
      dx.iface->lock_context(dx.iface->handle);
      if (SUCCEEDED(hr) && list)
      {
         ID3D11DeviceContext_ExecuteCommandList(dx.immediate, list, FALSE);
         /* (without a picture the frontend keeps the one it has) */
         if (picture)
            dx.iface->set_texture(dx.iface->handle, dx.cur->texture);
      }
      dx.iface->unlock_context(dx.iface->handle);
      RELEASE(list);
   }
   else if (dx.v2)
   {
      if (picture)
         dx.iface->set_texture(dx.iface->handle, dx.cur->texture);
      dx.iface->unlock_context(dx.iface->handle);
      dx.locked = false;
   }
   else
   {
      /* version 1: the frame is what is bound at the pixel shader's slot 0 */
      ID3D11DeviceContext_PSSetShaderResources(dx.context, 0, 1, &dx.cur->srv);
   }
   dx.cur = NULL;
}

static void d3d11_texture_free(unsigned slot)
{
   d3d11_texture *t = &dx.textures[slot];
   if (dx.bound_view == t->view)
      dx.bound_view = NULL;
   RELEASE(t->view);
   RELEASE(t->texture);
   memset(t, 0, sizeof(*t));
}

static void d3d11_texture_image(unsigned slot, unsigned width, unsigned height, unsigned levels, const uint32_t *pixels)
{
   d3d11_texture *t = &dx.textures[slot];
   unsigned level;
   if (!dx.device)
      return;
   if (t->width != width || t->height != height || t->levels != levels)
   {
      D3D11_TEXTURE2D_DESC desc;
      d3d11_texture_free(slot);
      memset(&desc, 0, sizeof(desc));
      desc.Width = width;
      desc.Height = height;
      desc.MipLevels = levels;
      desc.ArraySize = 1;
      desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      desc.SampleDesc.Count = 1;
      desc.Usage = D3D11_USAGE_DEFAULT;
      desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      if (FAILED(ID3D11Device_CreateTexture2D(dx.device, &desc, NULL, &t->texture))
            || FAILED(ID3D11Device_CreateShaderResourceView(dx.device, (ID3D11Resource *)t->texture, NULL, &t->view)))
      {
         d3d11_texture_free(slot);
         return;
      }
      t->width = width;
      t->height = height;
      t->levels = levels;
   }
   for (level = 0; level < levels; level++)
   {
      ID3D11DeviceContext_UpdateSubresource(dx.context, (ID3D11Resource *)t->texture, level, NULL, pixels, width * 4, 0);
      pixels += (size_t)width * height;
      width = width > 1 ? width / 2 : 1;
      height = height > 1 ? height / 2 : 1;
   }
}

static void d3d11_texture_sub(unsigned slot, unsigned x, unsigned y, unsigned width, unsigned height, const uint32_t *pixels)
{
   d3d11_texture *t = &dx.textures[slot];
   D3D11_BOX box;
   if (!t->texture)
      return;
   box.left = x;
   box.top = y;
   box.front = 0;
   box.right = x + width;
   box.bottom = y + height;
   box.back = 1;
   ID3D11DeviceContext_UpdateSubresource(dx.context, (ID3D11Resource *)t->texture, 0, &box, pixels, width * 4, 0);
}

/* (the state tracker draws a rectangle for a clear of part of the colour:
 * Direct3D 11 clears whole views) */
/* Before the first thing drawn in a frame: one that draws nothing leaves
 * its target, which the frontend may still be showing, as it was */
static void target_clear(void)
{
   static const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   if (dx.cleared)
      return;
   dx.cleared = true;
   ID3D11DeviceContext_ClearRenderTargetView(dx.context, dx.cur->rtv, black);
   ID3D11DeviceContext_ClearDepthStencilView(dx.context, dx.dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 1);
}

static void d3d11_clear(unsigned mask, const float *color, const int *rect)
{
   UINT flags = 0;
   (void)rect;
   if (!dx.cur)
      return;
   target_clear();
   if (mask & RHI_CLEAR_COLOR)
      ID3D11DeviceContext_ClearRenderTargetView(dx.context, dx.cur->rtv, color);
   if (mask & RHI_CLEAR_DEPTH)
      flags |= D3D11_CLEAR_DEPTH;
   if (mask & RHI_CLEAR_STENCIL)
      flags |= D3D11_CLEAR_STENCIL;
   if (flags)
      ID3D11DeviceContext_ClearDepthStencilView(dx.context, dx.dsv, flags, 1.0f, 1);
}

/* --- what stays: a level's geometry --- */

static unsigned d3d11_shaders(void)
{
   return (1u << RHI_SHADER_WARP) | (1u << RHI_SHADER_MODEL) | (1u << RHI_SHADER_PARTICLE);
}

static bool d3d11_fixed_begin(size_t vertex_bytes, size_t indices, void **vertices, uint32_t **index)
{
   RELEASE(dx.fixed_vertices);
   RELEASE(dx.fixed_indices);
   free(dx.fixed_memory);
   dx.fixed_vertex_bytes = (vertex_bytes + 3) & ~(size_t)3;
   dx.fixed_index_bytes = indices * sizeof(uint32_t);
   dx.fixed_memory = malloc(dx.fixed_vertex_bytes + dx.fixed_index_bytes);
   if (!dx.fixed_memory)
      return false;
   *vertices = dx.fixed_memory;
   *index = (uint32_t *)(void *)((unsigned char *)dx.fixed_memory + dx.fixed_vertex_bytes);
   dx.bound_vertices = dx.bound_indices = -1;
   return true;
}

/* A buffer that is made of @data and never written again */
static bool fixed_make(ID3D11Buffer **out, const void *data, size_t size, UINT bind)
{
   D3D11_BUFFER_DESC desc;
   D3D11_SUBRESOURCE_DATA from;
   memset(&desc, 0, sizeof(desc));
   desc.ByteWidth = (UINT)size;
   desc.Usage = D3D11_USAGE_IMMUTABLE;
   desc.BindFlags = bind;
   memset(&from, 0, sizeof(from));
   from.pSysMem = data;
   return SUCCEEDED(ID3D11Device_CreateBuffer(dx.device, &desc, &from, out));
}

static bool d3d11_fixed_end(void)
{
   const unsigned char *from = (const unsigned char *)dx.fixed_memory;
   bool ok = from && fixed_make(&dx.fixed_vertices, from, dx.fixed_vertex_bytes, D3D11_BIND_VERTEX_BUFFER)
      && fixed_make(&dx.fixed_indices, from + dx.fixed_vertex_bytes, dx.fixed_index_bytes, D3D11_BIND_INDEX_BUFFER);
   free(dx.fixed_memory);
   dx.fixed_memory = NULL;
   return ok;
}

/* The shader @d is drawn by, and what it reads, where the last one's are
 * not the same */
static void streams_bind(const rhi_draw_t *d)
{
   ID3D11Buffer *buffers[5];
   UINT strides[5], offsets[5];
   unsigned i, count;
   if (dx.bound_shader != (int)d->shader)
   {
      ID3D11DeviceContext_IASetInputLayout(dx.context, dx.layout[d->shader]);
      ID3D11DeviceContext_VSSetShader(dx.context, dx.vs[d->shader], NULL, 0);
      dx.bound_shader = (int)d->shader;
   }
   if (d->shader == RHI_SHADER_MODEL || d->shader == RHI_SHADER_PARTICLE)
   {
      count = d->shader == RHI_SHADER_MODEL ? 5 : 2;
      for (i = 0; i < count; i++)
      {
         buffers[i] = dx.fixed_vertices;
         strides[i] = i ? 4 : 8;
         offsets[i] = d->streams[i];
      }
      if (d->shader == RHI_SHADER_PARTICLE)
      {
         buffers[1] = dx.vertices;
         strides[1] = sizeof(rhi_particle_t);
      }
      ID3D11DeviceContext_IASetVertexBuffers(dx.context, 0, count, buffers, strides, offsets);
      dx.bound_vertices = -1;
   }
   else if (dx.bound_vertices != d->fixed)
   {
      buffers[0] = d->fixed ? dx.fixed_vertices : dx.vertices;
      strides[0] = sizeof(rhi_vertex_t);
      offsets[0] = 0;
      ID3D11DeviceContext_IASetVertexBuffers(dx.context, 0, 1, buffers, strides, offsets);
      dx.bound_vertices = d->fixed;
   }
   i = d->shader == RHI_SHADER_MODEL;
   if (d->shader != RHI_SHADER_PARTICLE && dx.bound_indices != (int)i)
   {
      ID3D11DeviceContext_IASetIndexBuffer(dx.context, i ? dx.fixed_indices : dx.indices, DXGI_FORMAT_R32_UINT, 0);
      dx.bound_indices = (int)i;
   }
}

static void d3d11_draw(const rhi_draw_t *d)
{
   ID3D11Buffer *constants = d->more_rows ? dx.more_constants : dx.constants;
   const d3d11_texture *t;
   D3D11_MAPPED_SUBRESOURCE map;
   D3D11_VIEWPORT viewport;
   D3D11_RECT scissor;
   if (!dx.cur || d->scissor[2] <= 0 || d->scissor[3] <= 0)
      return;
   target_clear();
   t = &dx.textures[d->texture];
   if (!t->view)
      t = &dx.textures[RHI_TEX_WHITE];
   if (!t->view)
      return;
   geometry_unmap();
   if (FAILED(ID3D11DeviceContext_Map(dx.context, (ID3D11Resource *)constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &map)))
      return;
   memcpy(map.pData, d->constants, sizeof(d->constants));
   if (d->more_rows)
      memcpy((unsigned char *)map.pData + sizeof(d->constants), d->more, d->more_rows * 4 * sizeof(float));
   ID3D11DeviceContext_Unmap(dx.context, (ID3D11Resource *)constants, 0);
   if (dx.bound_constants != (d->more_rows != 0))
   {
      ID3D11DeviceContext_VSSetConstantBuffers(dx.context, 0, 1, &constants);
      ID3D11DeviceContext_PSSetConstantBuffers(dx.context, 0, 1, &constants);
      dx.bound_constants = d->more_rows != 0;
   }
   if (d->key != dx.bound_key)
   {
      static const float factor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
      unsigned test = (d->key & RHI_KEY_DEPTH_TEST) != 0, write = (d->key & RHI_KEY_DEPTH_WRITE) != 0;
      unsigned stencil = (d->key & RHI_KEY_STENCIL) != 0;
      ID3D11DeviceContext_OMSetBlendState(dx.context, dx.blend[d->key & RHI_KEY_BLEND_MASK], factor, 0xffffffffu);
      ID3D11DeviceContext_OMSetDepthStencilState(dx.context, dx.depth[test][write][stencil], 1);
      ID3D11DeviceContext_RSSetState(dx.context, dx.raster[(d->key & RHI_KEY_CULL_MASK) >> RHI_KEY_CULL_SHIFT]);
      dx.bound_key = d->key;
   }
   viewport.TopLeftX = d->viewport[0];
   viewport.TopLeftY = d->viewport[1];
   viewport.Width = d->viewport[2];
   viewport.Height = d->viewport[3];
   viewport.MinDepth = d->depth_min;
   viewport.MaxDepth = d->depth_max;
   ID3D11DeviceContext_RSSetViewports(dx.context, 1, &viewport);
   scissor.left = d->scissor[0];
   scissor.top = d->scissor[1];
   scissor.right = d->scissor[0] + d->scissor[2];
   scissor.bottom = d->scissor[1] + d->scissor[3];
   ID3D11DeviceContext_RSSetScissorRects(dx.context, 1, &scissor);
   if (t->view != dx.bound_view)
   {
      ID3D11ShaderResourceView *view = t->view;
      ID3D11DeviceContext_PSSetShaderResources(dx.context, 0, 1, &view);
      dx.bound_view = t->view;
   }
   if (dx.samplers[d->sampler] != dx.bound_sampler)
   {
      ID3D11DeviceContext_PSSetSamplers(dx.context, 0, 1, &dx.samplers[d->sampler]);
      dx.bound_sampler = dx.samplers[d->sampler];
   }
   streams_bind(d);
   if (d->shader == RHI_SHADER_PARTICLE)
      ID3D11DeviceContext_DrawInstanced(dx.context, d->vertex_count, d->instances, 0, 0);
   else
      ID3D11DeviceContext_DrawIndexed(dx.context, d->index_count, d->first_index, 0);
}

static void d3d11_destroy(void)
{
   unsigned i, j, k;
   if (dx.context)
      geometry_unmap();
   if (dx.locked && dx.iface)
      dx.iface->unlock_context(dx.iface->handle);
   for (i = 0; i < RHI_MAX_TEXTURES; i++)
   {
      RELEASE(dx.textures[i].view);
      RELEASE(dx.textures[i].texture);
   }
   for (i = 0; i < MAX_SYNC; i++)
      target_free(&dx.targets[i]);
   RELEASE(dx.dsv);
   RELEASE(dx.depth_texture);
   for (i = 0; i < RHI_SAMPLER_COUNT; i++)
      RELEASE(dx.samplers[i]);
   for (i = 0; i < 4; i++)
      RELEASE(dx.blend[i]);
   for (i = 0; i < 3; i++)
      RELEASE(dx.raster[i]);
   for (i = 0; i < 2; i++)
      for (j = 0; j < 2; j++)
         for (k = 0; k < 2; k++)
            RELEASE(dx.depth[i][j][k]);
   RELEASE(dx.constants);
   RELEASE(dx.more_constants);
   RELEASE(dx.vertices);
   RELEASE(dx.indices);
   RELEASE(dx.fixed_vertices);
   RELEASE(dx.fixed_indices);
   free(dx.fixed_memory);
   for (i = 0; i < RHI_SHADER_COUNT; i++)
   {
      RELEASE(dx.layout[i]);
      RELEASE(dx.vs[i]);
   }
   RELEASE(dx.ps);
   RELEASE(dx.deferred);
   memset(&dx, 0, sizeof(dx));
}

static bool buffer_make(ID3D11Buffer **out, unsigned size, UINT bind)
{
   D3D11_BUFFER_DESC desc;
   memset(&desc, 0, sizeof(desc));
   desc.ByteWidth = size;
   desc.Usage = D3D11_USAGE_DYNAMIC;
   desc.BindFlags = bind;
   desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
   return SUCCEEDED(ID3D11Device_CreateBuffer(dx.device, &desc, NULL, out));
}

static bool d3d11_make(void)
{
   static const D3D11_INPUT_ELEMENT_DESC elements[3] =
   {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      { "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 }
   };
   static const D3D11_INPUT_ELEMENT_DESC warp_elements[2] =
   {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 }
   };
   static const D3D11_INPUT_ELEMENT_DESC model_elements[5] =
   {
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      { "POSE", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      { "POSE", 1, DXGI_FORMAT_R8G8B8A8_UNORM, 2, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      { "POSE", 2, DXGI_FORMAT_R8G8B8A8_UNORM, 3, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      { "POSE", 3, DXGI_FORMAT_R8G8B8A8_UNORM, 4, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 }
   };
   static const D3D11_INPUT_ELEMENT_DESC particle_elements[3] =
   {
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
      { "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 12, D3D11_INPUT_PER_INSTANCE_DATA, 1 }
   };
   unsigned i, j, k;
#define SHADER_MAKE(which, code, desc) \
   (SUCCEEDED(ID3D11Device_CreateVertexShader(dx.device, code, sizeof(code), NULL, &dx.vs[which])) \
    && SUCCEEDED(ID3D11Device_CreateInputLayout(dx.device, desc, sizeof(desc) / sizeof(desc[0]), code, sizeof(code), &dx.layout[which])))
   if (!SHADER_MAKE(RHI_SHADER_BASE, q2_vs_dxbc, elements)
         || !SHADER_MAKE(RHI_SHADER_WARP, q2_vs_warp_dxbc, warp_elements)
         || !SHADER_MAKE(RHI_SHADER_MODEL, q2_vs_model_dxbc, model_elements)
         || !SHADER_MAKE(RHI_SHADER_PARTICLE, q2_vs_particle_dxbc, particle_elements)
         || FAILED(ID3D11Device_CreatePixelShader(dx.device, q2_ps_dxbc, sizeof(q2_ps_dxbc), NULL, &dx.ps)))
      return false;
#undef SHADER_MAKE
   for (i = 0; i < 4; i++)
   {
      D3D11_BLEND_DESC desc;
      D3D11_RENDER_TARGET_BLEND_DESC *rt = &desc.RenderTarget[0];
      memset(&desc, 0, sizeof(desc));
      rt->RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
      rt->BlendOp = rt->BlendOpAlpha = D3D11_BLEND_OP_ADD;
      rt->SrcBlend = rt->SrcBlendAlpha = D3D11_BLEND_ONE;
      rt->DestBlend = rt->DestBlendAlpha = D3D11_BLEND_ZERO;
      rt->BlendEnable = i != RHI_BLEND_NONE;
      if (i == RHI_BLEND_ALPHA)
      {
         rt->SrcBlend = rt->SrcBlendAlpha = D3D11_BLEND_SRC_ALPHA;
         rt->DestBlend = rt->DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
      }
      else if (i == RHI_BLEND_ADD)
         rt->DestBlend = rt->DestBlendAlpha = D3D11_BLEND_ONE;
      else if (i == RHI_BLEND_MODULATE)
      {
         rt->SrcBlend = rt->SrcBlendAlpha = D3D11_BLEND_ZERO;
         rt->DestBlend = D3D11_BLEND_SRC_COLOR;
         rt->DestBlendAlpha = D3D11_BLEND_SRC_ALPHA;
      }
      if (FAILED(ID3D11Device_CreateBlendState(dx.device, &desc, &dx.blend[i])))
         return false;
   }
   for (i = 0; i < 2; i++)
      for (j = 0; j < 2; j++)
         for (k = 0; k < 2; k++)
         {
            D3D11_DEPTH_STENCIL_DESC desc;
            memset(&desc, 0, sizeof(desc));
            desc.DepthEnable = i != 0;
            desc.DepthWriteMask = j ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
            desc.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
            desc.StencilEnable = k != 0;
            desc.StencilReadMask = 2;
            desc.StencilWriteMask = 0xff;
            desc.FrontFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;
            desc.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
            desc.FrontFace.StencilPassOp = D3D11_STENCIL_OP_INCR_SAT;
            desc.FrontFace.StencilFunc = D3D11_COMPARISON_EQUAL;
            desc.BackFace = desc.FrontFace;
            if (FAILED(ID3D11Device_CreateDepthStencilState(dx.device, &desc, &dx.depth[i][j][k])))
               return false;
         }
   for (i = 0; i < 3; i++)
   {
      D3D11_RASTERIZER_DESC desc;
      memset(&desc, 0, sizeof(desc));
      desc.FillMode = D3D11_FILL_SOLID;
      desc.CullMode = i == RHI_CULL_FRONT ? D3D11_CULL_FRONT : i == RHI_CULL_BACK ? D3D11_CULL_BACK : D3D11_CULL_NONE;
      /* as OpenGL's: the picture is the same way up */
      desc.FrontCounterClockwise = TRUE;
      desc.DepthClipEnable = TRUE;
      desc.ScissorEnable = TRUE;
      if (FAILED(ID3D11Device_CreateRasterizerState(dx.device, &desc, &dx.raster[i])))
         return false;
   }
   for (i = 0; i < RHI_SAMPLER_COUNT; i++)
   {
      D3D11_SAMPLER_DESC desc;
      unsigned min = RHI_SAMPLER_MIN(i);
      bool mag = RHI_SAMPLER_MAG_LINEAR(i), min_linear = (min & 1) != 0, mip_linear = min >= 4;
      memset(&desc, 0, sizeof(desc));
      desc.Filter = (D3D11_FILTER)((min_linear ? 0x10 : 0) | (mag ? 0x4 : 0) | (mip_linear ? 0x1 : 0));
      desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
      desc.MaxAnisotropy = 1;
      desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
      desc.MaxLOD = min >= 2 ? D3D11_FLOAT32_MAX : 0.0f;
      if (FAILED(ID3D11Device_CreateSamplerState(dx.device, &desc, &dx.samplers[i])))
         return false;
   }
   if (!buffer_make(&dx.constants, RHI_CONSTANT_FLOATS * sizeof(float), D3D11_BIND_CONSTANT_BUFFER)
         || !buffer_make(&dx.more_constants, (RHI_CONSTANT_FLOATS + RHI_MORE_ROWS * 4) * sizeof(float), D3D11_BIND_CONSTANT_BUFFER)
         || !buffer_make(&dx.vertices, RHI_MAX_VERTICES * sizeof(rhi_vertex_t), D3D11_BIND_VERTEX_BUFFER)
         || !buffer_make(&dx.indices, RHI_MAX_INDICES * sizeof(uint32_t), D3D11_BIND_INDEX_BUFFER))
      return false;
   return true;
}

static bool d3d11_reset(retro_environment_t env, retro_log_printf_t log)
{
   const struct retro_hw_render_interface_d3d11 *iface = NULL;
   memset(&dx, 0, sizeof(dx));
   if (!env(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void *)&iface) || !iface
         || iface->interface_type != RETRO_HW_RENDER_INTERFACE_D3D11
         || iface->interface_version < RETRO_HW_RENDER_INTERFACE_D3D11_VERSION)
   {
      if (log)
         log(RETRO_LOG_ERROR, "[d3d11] no usable render interface from the frontend\n");
      return false;
   }
   if (iface->featureLevel < D3D_FEATURE_LEVEL_10_0)
   {
      if (log)
         log(RETRO_LOG_ERROR, "[d3d11] the device is below feature level 10.0\n");
      return false;
   }
   dx.iface = iface;
   dx.device = iface->device;
   dx.context = dx.immediate = iface->context;
   dx.v2 = iface->interface_version >= RETRO_HW_RENDER_INTERFACE_D3D11_VERSION_2;
   /* (without a deferred context the frame is drawn with the frontend's,
    * held from the frame's start to its end) */
   if (dx.v2 && SUCCEEDED(ID3D11Device_CreateDeferredContext(dx.device, 0, &dx.deferred)) && dx.deferred)
      dx.context = dx.deferred;
   else
      dx.deferred = NULL;
   if (!d3d11_make())
   {
      if (log)
         log(RETRO_LOG_ERROR, "[d3d11] could not make the renderer's objects\n");
      d3d11_destroy();
      return false;
   }
   return true;
}

static void d3d11_setup(struct retro_hw_render_callback *cb, retro_environment_t env)
{
   static const struct retro_hw_render_context_negotiation_interface_d3d11 negotiation =
   {
      RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D11,
      RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D11_VERSION,
      RETRO_HW_RENDER_INTERFACE_D3D11_VERSION_2
   };
   struct retro_hw_render_context_negotiation_interface probe;
   cb->context_type = RETRO_HW_CONTEXT_D3D11;
   cb->version_major = 11;
   cb->version_minor = 0;
   /* version 2 of the render interface, where the frontend has it */
   probe.interface_type = RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_D3D11;
   probe.interface_version = 0;
   if (env(RETRO_ENVIRONMENT_GET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_SUPPORT, &probe)
         && probe.interface_version >= 1)
      env(RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE, (void *)&negotiation);
}

const rhi_backend_t rhi_backend_d3d11 =
{
   "d3d11",
   RETRO_HW_CONTEXT_D3D11,
   RHI_CAP_NO_CLEAR_RECT,
   d3d11_setup,
   d3d11_reset,
   d3d11_destroy,
   d3d11_frame_begin,
   NULL,
   d3d11_frame_end,
   d3d11_texture_image,
   d3d11_texture_sub,
   d3d11_texture_free,
   d3d11_clear,
   d3d11_draw,
   d3d11_geometry_map,
   d3d11_shaders,
   d3d11_fixed_begin,
   d3d11_fixed_end
};

#endif
