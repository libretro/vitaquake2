/*
 * ref_gl's batches on Direct3D 9, through libretro's D3D9 interface.
 *
 * ref_gl is a fixed-function renderer and so is this: the batch's matrix
 * goes to the device's projection transform and its texture is modulated
 * by the vertex colour in the first texture stage. What of a level lies
 * on the GPU has vertex shaders, where the device takes shader model 2.0,
 * before the same texture stage; particles are instances where it takes
 * 3.0, whose vertex shaders need a pixel shader beside them. They are
 * bytecode kept in shaders/q2_d3d9.inc. (No motion vectors either: the frontend has no upscaler for D3D9.)
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#ifdef HAVE_D3D9

#include <stdlib.h>
#include <string.h>

#include "rhi.h"

#define COBJMACROS
#define CINTERFACE
#include <libretro_d3d9.h>

#include "shaders/q2_d3d9.inc"

#define MAX_SYNC 8
#define FVF (D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1)

#define RELEASE(p) do { if (p) { (p)->lpVtbl->Release(p); (p) = NULL; } } while (0)

typedef struct d3d9_texture
{
   IDirect3DTexture9 *texture;
   unsigned width, height, levels;
} d3d9_texture;

typedef struct d3d9_target
{
   IDirect3DTexture9 *texture;
   IDirect3DSurface9 *surface;
   unsigned width, height;
} d3d9_target;

static struct
{
   const struct retro_hw_render_interface_d3d9 *iface;
   IDirect3DDevice9 *device;
   IDirect3DVertexBuffer9 *vertices;
   IDirect3DIndexBuffer9 *indices;
   /* the level's geometry */
   IDirect3DVertexBuffer9 *fixed_vertices;
   IDirect3DIndexBuffer9 *fixed_indices;
   IDirect3DVertexShader9 *vs[RHI_SHADER_COUNT];
   IDirect3DVertexDeclaration9 *layout[RHI_SHADER_COUNT];
   IDirect3DPixelShader9 *ps_particle;
   d3d9_texture textures[RHI_MAX_TEXTURES];
   d3d9_target targets[MAX_SYNC];
   IDirect3DSurface9 *depth;
   unsigned depth_width, depth_height;
   /* what the frontend had bound, put back at the frame's end */
   IDirect3DSurface9 *saved_target, *saved_depth;
   bool geometry_locked;
   d3d9_target *cur;
   bool cleared;
   unsigned bound_key, bound_sampler;
   IDirect3DTexture9 *bound_texture;
   bool bound_alpha_test;
   float bound_bias;
   /* the vertex shader (none for RHI_SHADER_BASE), and the vertices and
    * indices (0: the frame's own) bound; -1 for neither */
   int bound_shader, bound_vertices, bound_indices;
} dx;

static void target_free(d3d9_target *t)
{
   RELEASE(t->surface);
   RELEASE(t->texture);
   t->width = t->height = 0;
}

static bool target_make(d3d9_target *t, unsigned width, unsigned height)
{
   target_free(t);
   if (FAILED(IDirect3DDevice9_CreateTexture(dx.device, width, height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8,
               D3DPOOL_DEFAULT, &t->texture, NULL))
         || FAILED(IDirect3DTexture9_GetSurfaceLevel(t->texture, 0, &t->surface)))
   {
      target_free(t);
      return false;
   }
   t->width = width;
   t->height = height;
   return true;
}

static void state_defaults(void)
{
   IDirect3DDevice9 *d = dx.device;
   static const D3DMATRIX identity = { { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } } };
   IDirect3DDevice9_SetPixelShader(d, NULL);
   dx.bound_shader = dx.bound_vertices = dx.bound_indices = -1;
   IDirect3DDevice9_SetTransform(d, D3DTS_WORLD, &identity);
   IDirect3DDevice9_SetTransform(d, D3DTS_VIEW, &identity);
   IDirect3DDevice9_SetRenderState(d, D3DRS_LIGHTING, FALSE);
   IDirect3DDevice9_SetRenderState(d, D3DRS_FOGENABLE, FALSE);
   IDirect3DDevice9_SetRenderState(d, D3DRS_CLIPPING, TRUE);
   IDirect3DDevice9_SetRenderState(d, D3DRS_FILLMODE, D3DFILL_SOLID);
   IDirect3DDevice9_SetRenderState(d, D3DRS_SHADEMODE, D3DSHADE_GOURAUD);
   IDirect3DDevice9_SetRenderState(d, D3DRS_COLORVERTEX, TRUE);
   IDirect3DDevice9_SetRenderState(d, D3DRS_SPECULARENABLE, FALSE);
   IDirect3DDevice9_SetRenderState(d, D3DRS_COLORWRITEENABLE, 0xf);
   IDirect3DDevice9_SetRenderState(d, D3DRS_SRGBWRITEENABLE, FALSE);
   IDirect3DDevice9_SetRenderState(d, D3DRS_SCISSORTESTENABLE, TRUE);
   IDirect3DDevice9_SetRenderState(d, D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
   IDirect3DDevice9_SetRenderState(d, D3DRS_ALPHAFUNC, D3DCMP_GREATER);
   /* (above 0.666: 170 of 255 and up) */
   IDirect3DDevice9_SetRenderState(d, D3DRS_ALPHAREF, 169);
   IDirect3DDevice9_SetRenderState(d, D3DRS_BLENDOP, D3DBLENDOP_ADD);
   IDirect3DDevice9_SetRenderState(d, D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
   IDirect3DDevice9_SetRenderState(d, D3DRS_STENCILFUNC, D3DCMP_EQUAL);
   IDirect3DDevice9_SetRenderState(d, D3DRS_STENCILREF, 1);
   IDirect3DDevice9_SetRenderState(d, D3DRS_STENCILMASK, 2);
   IDirect3DDevice9_SetRenderState(d, D3DRS_STENCILWRITEMASK, 0xff);
   IDirect3DDevice9_SetRenderState(d, D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
   IDirect3DDevice9_SetRenderState(d, D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
   IDirect3DDevice9_SetRenderState(d, D3DRS_STENCILPASS, D3DSTENCILOP_INCRSAT);
   IDirect3DDevice9_SetRenderState(d, D3DRS_TWOSIDEDSTENCILMODE, FALSE);
   /* the texture times the vertex colour, alpha too */
   IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_COLOROP, D3DTOP_MODULATE);
   IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
   IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
   IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
   IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
   IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
   IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_TEXCOORDINDEX, 0);
   IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
   IDirect3DDevice9_SetTextureStageState(d, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
   IDirect3DDevice9_SetTextureStageState(d, 1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
   IDirect3DDevice9_SetSamplerState(d, 0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
   IDirect3DDevice9_SetSamplerState(d, 0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
   IDirect3DDevice9_SetSamplerState(d, 0, D3DSAMP_SRGBTEXTURE, FALSE);
   dx.bound_key = ~0u;
   dx.bound_sampler = ~0u;
   dx.bound_texture = NULL;
   dx.bound_alpha_test = false;
   dx.bound_bias = 0.0f;
   IDirect3DDevice9_SetRenderState(d, D3DRS_ALPHATESTENABLE, FALSE);
   IDirect3DDevice9_SetSamplerState(d, 0, D3DSAMP_MIPMAPLODBIAS, 0);
}

/* The frame's vertices and indices are written straight into the
 * buffers.  A buffer cannot be drawn from while it is locked, so a draw
 * unlocks both and the state tracker asks for them again (geometry_map)
 * before it writes more: what is there already is not touched. */
static void geometry_unlock(void)
{
   if (!dx.geometry_locked)
      return;
   IDirect3DVertexBuffer9_Unlock(dx.vertices);
   IDirect3DIndexBuffer9_Unlock(dx.indices);
   dx.geometry_locked = false;
}

static void geometry_lock(rhi_frame_t *frame, DWORD how)
{
   void *v = NULL, *i = NULL;
   frame->vertices = NULL;
   frame->indices = NULL;
   if (dx.geometry_locked)
      geometry_unlock();
   if (FAILED(IDirect3DVertexBuffer9_Lock(dx.vertices, 0, 0, &v, how)))
      return;
   if (FAILED(IDirect3DIndexBuffer9_Lock(dx.indices, 0, 0, &i, how)))
   {
      IDirect3DVertexBuffer9_Unlock(dx.vertices);
      return;
   }
   dx.geometry_locked = true;
   frame->vertices = (rhi_vertex_t *)v;
   frame->indices = (uint32_t *)i;
}

static void d3d9_geometry_map(rhi_frame_t *frame)
{
   if (dx.cur)
      geometry_lock(frame, D3DLOCK_NOOVERWRITE);
}

static bool d3d9_frame_begin(rhi_frame_t *frame)
{
   unsigned index;
   d3d9_target *t;
   D3DVIEWPORT9 viewport;
   RECT whole;
   if (!dx.device)
      return false;
   index = dx.iface->get_sync_index(dx.iface->handle);
   if (index >= MAX_SYNC)
      return false;
   /* (not with the device held: the frontend needs it to finish) */
   dx.iface->wait_sync_index(dx.iface->handle);
   dx.iface->lock_context(dx.iface->handle);
   t = &dx.targets[index];
   if ((t->width != frame->width || t->height != frame->height) && !target_make(t, frame->width, frame->height))
      goto fail;
   if (dx.depth_width != frame->width || dx.depth_height != frame->height)
   {
      RELEASE(dx.depth);
      if (FAILED(IDirect3DDevice9_CreateDepthStencilSurface(dx.device, frame->width, frame->height, D3DFMT_D24S8,
                  D3DMULTISAMPLE_NONE, 0, FALSE, &dx.depth, NULL)))
         goto fail;
      dx.depth_width = frame->width;
      dx.depth_height = frame->height;
   }
   dx.saved_target = NULL;
   dx.saved_depth = NULL;
   IDirect3DDevice9_GetRenderTarget(dx.device, 0, &dx.saved_target);
   IDirect3DDevice9_GetDepthStencilSurface(dx.device, &dx.saved_depth);
   IDirect3DDevice9_SetTexture(dx.device, 0, NULL);
   if (FAILED(IDirect3DDevice9_SetRenderTarget(dx.device, 0, t->surface))
         || FAILED(IDirect3DDevice9_SetDepthStencilSurface(dx.device, dx.depth)))
      goto restore;
   IDirect3DDevice9_BeginScene(dx.device);
   /* the frontend has had the device: everything is set again */
   state_defaults();
   viewport.X = viewport.Y = 0;
   viewport.Width = frame->width;
   viewport.Height = frame->height;
   viewport.MinZ = 0.0f;
   viewport.MaxZ = 1.0f;
   IDirect3DDevice9_SetViewport(dx.device, &viewport);
   whole.left = whole.top = 0;
   whole.right = (LONG)frame->width;
   whole.bottom = (LONG)frame->height;
   IDirect3DDevice9_SetScissorRect(dx.device, &whole);
   /* (cleared at the first thing drawn: target_clear) */
   dx.cleared = false;
   dx.cur = t;
   /* (a frame starts the buffers over) */
   geometry_lock(frame, D3DLOCK_DISCARD);
   if (frame->vertices)
      return true;
   dx.cur = NULL;
   IDirect3DDevice9_EndScene(dx.device);
restore:
   if (dx.saved_target)
      IDirect3DDevice9_SetRenderTarget(dx.device, 0, dx.saved_target);
   IDirect3DDevice9_SetDepthStencilSurface(dx.device, dx.saved_depth);
   RELEASE(dx.saved_target);
   RELEASE(dx.saved_depth);
fail:
   dx.iface->unlock_context(dx.iface->handle);
   return false;
}

static void d3d9_frame_end(struct retro_hw_upscaler_inputs *inputs, bool picture)
{
   (void)inputs;
   if (!dx.cur)
      return;
   geometry_unlock();
   /* (the frontend sets none of these back) */
   if (dx.bound_shader > 0)
   {
      IDirect3DDevice9_SetStreamSourceFreq(dx.device, 0, 1);
      IDirect3DDevice9_SetStreamSourceFreq(dx.device, 1, 1);
      IDirect3DDevice9_SetPixelShader(dx.device, NULL);
      IDirect3DDevice9_SetVertexShader(dx.device, NULL);
   }
   IDirect3DDevice9_EndScene(dx.device);
   IDirect3DDevice9_SetTexture(dx.device, 0, NULL);
   if (dx.saved_target)
      IDirect3DDevice9_SetRenderTarget(dx.device, 0, dx.saved_target);
   IDirect3DDevice9_SetDepthStencilSurface(dx.device, dx.saved_depth);
   RELEASE(dx.saved_target);
   RELEASE(dx.saved_depth);
   /* (without a picture the frontend keeps the one it has) */
   if (picture)
      dx.iface->set_texture(dx.iface->handle, dx.cur->texture);
   dx.iface->unlock_context(dx.iface->handle);
   dx.cur = NULL;
}

/* --- textures --- */

static void d3d9_texture_free(unsigned slot)
{
   d3d9_texture *t = &dx.textures[slot];
   if (dx.bound_texture == t->texture && t->texture && dx.device)
   {
      IDirect3DDevice9_SetTexture(dx.device, 0, NULL);
      dx.bound_texture = NULL;
   }
   RELEASE(t->texture);
   memset(t, 0, sizeof(*t));
}

/* RGBA bytes into a level's BGRA */
static void texture_write(d3d9_texture *t, unsigned level, unsigned x, unsigned y, unsigned width, unsigned height,
      const uint32_t *pixels)
{
   D3DLOCKED_RECT lock;
   RECT rect;
   unsigned row, i;
   rect.left = (LONG)x;
   rect.top = (LONG)y;
   rect.right = (LONG)(x + width);
   rect.bottom = (LONG)(y + height);
   if (FAILED(IDirect3DTexture9_LockRect(t->texture, level, &lock, &rect, 0)))
      return;
   for (row = 0; row < height; row++)
   {
      const unsigned char *in = (const unsigned char *)(pixels + (size_t)row * width);
      unsigned char *out = (unsigned char *)lock.pBits + (size_t)row * lock.Pitch;
      for (i = 0; i < width; i++, in += 4, out += 4)
      {
         out[0] = in[2];
         out[1] = in[1];
         out[2] = in[0];
         out[3] = in[3];
      }
   }
   IDirect3DTexture9_UnlockRect(t->texture, level);
}

static void d3d9_texture_image(unsigned slot, unsigned width, unsigned height, unsigned levels, const uint32_t *pixels)
{
   d3d9_texture *t = &dx.textures[slot];
   unsigned level;
   if (!dx.device)
      return;
   if (t->width != width || t->height != height || t->levels != levels)
   {
      d3d9_texture_free(slot);
      /* (the default pool, dynamic so it can be locked: a Direct3D 9Ex
       * device has no managed pool) */
      if (FAILED(IDirect3DDevice9_CreateTexture(dx.device, width, height, levels, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8,
                  D3DPOOL_DEFAULT, &t->texture, NULL)))
      {
         t->texture = NULL;
         return;
      }
      t->width = width;
      t->height = height;
      t->levels = levels;
   }
   for (level = 0; level < levels; level++)
   {
      texture_write(t, level, 0, 0, width, height, pixels);
      pixels += (size_t)width * height;
      width = width > 1 ? width / 2 : 1;
      height = height > 1 ? height / 2 : 1;
   }
}

static void d3d9_texture_sub(unsigned slot, unsigned x, unsigned y, unsigned width, unsigned height, const uint32_t *pixels)
{
   d3d9_texture *t = &dx.textures[slot];
   if (t->texture)
      texture_write(t, 0, x, y, width, height, pixels);
}

/* --- drawing --- */

/* Before the first thing drawn in a frame: one that draws nothing leaves
 * its target, which the frontend may still be showing, as it was */
static void target_clear(void)
{
   D3DVIEWPORT9 viewport;
   if (dx.cleared)
      return;
   dx.cleared = true;
   /* Clear stays inside the viewport and the scissor */
   viewport.X = viewport.Y = 0;
   viewport.Width = dx.cur->width;
   viewport.Height = dx.cur->height;
   viewport.MinZ = 0.0f;
   viewport.MaxZ = 1.0f;
   IDirect3DDevice9_SetViewport(dx.device, &viewport);
   IDirect3DDevice9_SetRenderState(dx.device, D3DRS_SCISSORTESTENABLE, FALSE);
   IDirect3DDevice9_Clear(dx.device, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0, 1.0f, 1);
   IDirect3DDevice9_SetRenderState(dx.device, D3DRS_SCISSORTESTENABLE, TRUE);
}

static void d3d9_clear(unsigned mask, const float *color, const int *rect)
{
   D3DVIEWPORT9 viewport;
   D3DRECT r;
   DWORD flags = 0;
   D3DCOLOR c;
   if (!dx.cur)
      return;
   target_clear();
   if (mask & RHI_CLEAR_COLOR)   flags |= D3DCLEAR_TARGET;
   if (mask & RHI_CLEAR_DEPTH)   flags |= D3DCLEAR_ZBUFFER;
   if (mask & RHI_CLEAR_STENCIL) flags |= D3DCLEAR_STENCIL;
   c = D3DCOLOR_COLORVALUE(color[0], color[1], color[2], color[3]);
   /* Clear stays inside the viewport and the scissor */
   viewport.X = viewport.Y = 0;
   viewport.Width = dx.cur->width;
   viewport.Height = dx.cur->height;
   viewport.MinZ = 0.0f;
   viewport.MaxZ = 1.0f;
   IDirect3DDevice9_SetViewport(dx.device, &viewport);
   IDirect3DDevice9_SetRenderState(dx.device, D3DRS_SCISSORTESTENABLE, FALSE);
   if (rect)
   {
      r.x1 = rect[0];
      r.y1 = rect[1];
      r.x2 = rect[0] + rect[2];
      r.y2 = rect[1] + rect[3];
      IDirect3DDevice9_Clear(dx.device, 1, &r, flags, c, 1.0f, 1);
   }
   else
      IDirect3DDevice9_Clear(dx.device, 0, NULL, flags, c, 1.0f, 1);
   IDirect3DDevice9_SetRenderState(dx.device, D3DRS_SCISSORTESTENABLE, TRUE);
}

/* --- what stays: a level's geometry --- */

static unsigned d3d9_shaders(void)
{
   unsigned i, bits = 0;
   for (i = 1; i < RHI_SHADER_COUNT; i++)
      if (dx.vs[i])
         bits |= 1u << i;
   return bits;
}

/* (lent as it is: the buffers' own memory. The device keeps what is freed
 * for the frames that still draw from it.) */
static bool d3d9_fixed_begin(size_t vertex_bytes, size_t indices, void **vertices, uint32_t **index)
{
   void *v = NULL, *i = NULL;
   if (!dx.cur)
      return false;
   dx.bound_vertices = dx.bound_indices = -1;
   IDirect3DDevice9_SetStreamSource(dx.device, 0, NULL, 0, 0);
   IDirect3DDevice9_SetIndices(dx.device, NULL);
   RELEASE(dx.fixed_vertices);
   RELEASE(dx.fixed_indices);
   if (FAILED(IDirect3DDevice9_CreateVertexBuffer(dx.device, (UINT)vertex_bytes, D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT,
               &dx.fixed_vertices, NULL))
         || FAILED(IDirect3DDevice9_CreateIndexBuffer(dx.device, (UINT)(indices * sizeof(uint32_t)), D3DUSAGE_WRITEONLY,
               D3DFMT_INDEX32, D3DPOOL_DEFAULT, &dx.fixed_indices, NULL))
         || FAILED(IDirect3DVertexBuffer9_Lock(dx.fixed_vertices, 0, 0, &v, 0)))
      goto fail;
   if (FAILED(IDirect3DIndexBuffer9_Lock(dx.fixed_indices, 0, 0, &i, 0)))
   {
      IDirect3DVertexBuffer9_Unlock(dx.fixed_vertices);
      goto fail;
   }
   *vertices = v;
   *index = (uint32_t *)i;
   return true;
fail:
   RELEASE(dx.fixed_vertices);
   RELEASE(dx.fixed_indices);
   return false;
}

static bool d3d9_fixed_end(void)
{
   if (!dx.fixed_vertices || !dx.fixed_indices)
      return false;
   return SUCCEEDED(IDirect3DVertexBuffer9_Unlock(dx.fixed_vertices))
      && SUCCEEDED(IDirect3DIndexBuffer9_Unlock(dx.fixed_indices));
}

/* What @d is drawn by and from, where the last one's is not the same */
static void streams_bind(const rhi_draw_t *d)
{
   IDirect3DDevice9 *dev = dx.device;
   unsigned i;
   if (dx.bound_shader != (int)d->shader)
   {
      if (dx.bound_shader == RHI_SHADER_PARTICLE)
      {
         IDirect3DDevice9_SetPixelShader(dev, NULL);
         IDirect3DDevice9_SetStreamSourceFreq(dev, 0, 1);
         IDirect3DDevice9_SetStreamSourceFreq(dev, 1, 1);
      }
      IDirect3DDevice9_SetVertexShader(dev, dx.vs[d->shader]);
      if (d->shader == RHI_SHADER_BASE)
         IDirect3DDevice9_SetFVF(dev, FVF);
      else
         IDirect3DDevice9_SetVertexDeclaration(dev, dx.layout[d->shader]);
      if (d->shader == RHI_SHADER_PARTICLE)
         IDirect3DDevice9_SetPixelShader(dev, dx.ps_particle);
      dx.bound_shader = (int)d->shader;
   }
   if (d->shader == RHI_SHADER_MODEL)
   {
      /* (its poses of the frame before are for motion vectors) */
      for (i = 0; i < 3; i++)
         IDirect3DDevice9_SetStreamSource(dev, i, dx.fixed_vertices, d->streams[i], i ? 4 : 8);
      dx.bound_vertices = -1;
   }
   else if (d->shader == RHI_SHADER_PARTICLE)
   {
      IDirect3DDevice9_SetStreamSource(dev, 0, dx.fixed_vertices, d->streams[0], 8);
      IDirect3DDevice9_SetStreamSource(dev, 1, dx.vertices, d->streams[1], sizeof(rhi_particle_t));
      IDirect3DDevice9_SetStreamSourceFreq(dev, 0, D3DSTREAMSOURCE_INDEXEDDATA | d->instances);
      IDirect3DDevice9_SetStreamSourceFreq(dev, 1, D3DSTREAMSOURCE_INSTANCEDATA | 1u);
      dx.bound_vertices = -1;
   }
   else if (dx.bound_vertices != d->fixed)
   {
      IDirect3DDevice9_SetStreamSource(dev, 0, d->fixed ? dx.fixed_vertices : dx.vertices, 0, sizeof(rhi_vertex_t));
      dx.bound_vertices = d->fixed;
   }
   i = d->shader == RHI_SHADER_MODEL || d->shader == RHI_SHADER_PARTICLE;
   if (dx.bound_indices != (int)i)
   {
      IDirect3DDevice9_SetIndices(dev, i ? dx.fixed_indices : dx.indices);
      dx.bound_indices = (int)i;
   }
}

static void d3d9_draw(const rhi_draw_t *d)
{
   IDirect3DDevice9 *dev = dx.device;
   const d3d9_texture *t;
   D3DMATRIX m;
   D3DVIEWPORT9 viewport;
   RECT scissor;
   bool alpha_test = d->constants[34] >= 0.0f;
   unsigned r, c;
   if (!dx.cur || d->scissor[2] <= 0 || d->scissor[3] <= 0)
      return;
   t = &dx.textures[d->texture];
   if (!t->texture)
      t = &dx.textures[RHI_TEX_WHITE];
   if (!t->texture)
      return;
   target_clear();
   geometry_unlock();
   /* the batch's rows are clip = rows . position; Direct3D 9's vectors
    * are rows, so its matrix is those turned over */
   if (d->shader == RHI_SHADER_BASE)
   {
      for (r = 0; r < 4; r++)
         for (c = 0; c < 4; c++)
            m.m[r][c] = d->constants[c * 4 + r];
      IDirect3DDevice9_SetTransform(dev, D3DTS_PROJECTION, &m);
   }
   else
   {
      IDirect3DDevice9_SetVertexShaderConstantF(dev, 0, d->constants, 4);
      IDirect3DDevice9_SetVertexShaderConstantF(dev, 10, d->more,
            d->more_rows - (d->shader == RHI_SHADER_MODEL ? RHI_MODEL_MOTION : 0));
   }
   if (d->key != dx.bound_key)
   {
      unsigned cull = (d->key & RHI_KEY_CULL_MASK) >> RHI_KEY_CULL_SHIFT;
      unsigned blend = d->key & RHI_KEY_BLEND_MASK;
      IDirect3DDevice9_SetRenderState(dev, D3DRS_ALPHABLENDENABLE, blend != RHI_BLEND_NONE);
      if (blend == RHI_BLEND_ALPHA)
      {
         IDirect3DDevice9_SetRenderState(dev, D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
         IDirect3DDevice9_SetRenderState(dev, D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
      }
      else if (blend == RHI_BLEND_ADD)
      {
         IDirect3DDevice9_SetRenderState(dev, D3DRS_SRCBLEND, D3DBLEND_ONE);
         IDirect3DDevice9_SetRenderState(dev, D3DRS_DESTBLEND, D3DBLEND_ONE);
      }
      else if (blend == RHI_BLEND_MODULATE)
      {
         IDirect3DDevice9_SetRenderState(dev, D3DRS_SRCBLEND, D3DBLEND_ZERO);
         IDirect3DDevice9_SetRenderState(dev, D3DRS_DESTBLEND, D3DBLEND_SRCCOLOR);
      }
      IDirect3DDevice9_SetRenderState(dev, D3DRS_ZENABLE, (d->key & RHI_KEY_DEPTH_TEST) ? D3DZB_TRUE : D3DZB_FALSE);
      IDirect3DDevice9_SetRenderState(dev, D3DRS_ZWRITEENABLE, (d->key & RHI_KEY_DEPTH_WRITE) != 0);
      /* OpenGL's front faces wind counter-clockwise on the screen */
      IDirect3DDevice9_SetRenderState(dev, D3DRS_CULLMODE,
            cull == RHI_CULL_FRONT ? D3DCULL_CCW : cull == RHI_CULL_BACK ? D3DCULL_CW : D3DCULL_NONE);
      IDirect3DDevice9_SetRenderState(dev, D3DRS_STENCILENABLE, (d->key & RHI_KEY_STENCIL) != 0);
      dx.bound_key = d->key;
   }
   if (alpha_test != dx.bound_alpha_test)
   {
      IDirect3DDevice9_SetRenderState(dev, D3DRS_ALPHATESTENABLE, alpha_test);
      dx.bound_alpha_test = alpha_test;
   }
   viewport.X = (DWORD)(d->viewport[0] > 0.0f ? d->viewport[0] + 0.5f : 0.0f);
   viewport.Y = (DWORD)(d->viewport[1] > 0.0f ? d->viewport[1] + 0.5f : 0.0f);
   viewport.Width = (DWORD)(d->viewport[2] + 0.5f);
   viewport.Height = (DWORD)(d->viewport[3] + 0.5f);
   viewport.MinZ = d->depth_min;
   viewport.MaxZ = d->depth_max;
   IDirect3DDevice9_SetViewport(dev, &viewport);
   scissor.left = d->scissor[0];
   scissor.top = d->scissor[1];
   scissor.right = d->scissor[0] + d->scissor[2];
   scissor.bottom = d->scissor[1] + d->scissor[3];
   IDirect3DDevice9_SetScissorRect(dev, &scissor);
   if (t->texture != dx.bound_texture)
   {
      IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)t->texture);
      dx.bound_texture = t->texture;
   }
   if (d->sampler != dx.bound_sampler)
   {
      unsigned min = RHI_SAMPLER_MIN(d->sampler);
      IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, RHI_SAMPLER_MAG_LINEAR(d->sampler) ? D3DTEXF_LINEAR : D3DTEXF_POINT);
      IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MINFILTER, (min & 1) ? D3DTEXF_LINEAR : D3DTEXF_POINT);
      IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MIPFILTER, min < 2 ? D3DTEXF_NONE : min >= 4 ? D3DTEXF_LINEAR : D3DTEXF_POINT);
      dx.bound_sampler = d->sampler;
   }
   streams_bind(d);
   IDirect3DDevice9_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, 0, d->first_vertex, d->vertex_count,
         d->first_index, d->index_count / 3);
}

/* --- the context --- */

static void d3d9_destroy(void)
{
   unsigned i;
   if (dx.vertices && dx.indices)
      geometry_unlock();
   /* everything here is in the default pool: it goes before the device
    * is reset or released */
   for (i = 0; i < RHI_MAX_TEXTURES; i++)
      RELEASE(dx.textures[i].texture);
   for (i = 0; i < MAX_SYNC; i++)
      target_free(&dx.targets[i]);
   RELEASE(dx.depth);
   RELEASE(dx.saved_target);
   RELEASE(dx.saved_depth);
   RELEASE(dx.vertices);
   RELEASE(dx.indices);
   RELEASE(dx.fixed_vertices);
   RELEASE(dx.fixed_indices);
   for (i = 0; i < RHI_SHADER_COUNT; i++)
   {
      RELEASE(dx.vs[i]);
      RELEASE(dx.layout[i]);
   }
   RELEASE(dx.ps_particle);
   memset(&dx, 0, sizeof(dx));
}

/* The vertex shaders the device takes: what it does not is drawn by the
 * fixed function, from the frame's own vertices */
static void shader_make(unsigned shader, const uint32_t *code, const D3DVERTEXELEMENT9 *elements)
{
   if (FAILED(IDirect3DDevice9_CreateVertexShader(dx.device, (const DWORD *)code, &dx.vs[shader]))
         || FAILED(IDirect3DDevice9_CreateVertexDeclaration(dx.device, elements, &dx.layout[shader])))
   {
      RELEASE(dx.vs[shader]);
      RELEASE(dx.layout[shader]);
   }
}

static void shaders_make(void)
{
   static const D3DVERTEXELEMENT9 warp[] =
   {
      { 0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
      { 0, 16, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
      D3DDECL_END()
   };
   static const D3DVERTEXELEMENT9 model[] =
   {
      { 0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
      { 1, 0, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
      { 2, 0, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 1 },
      D3DDECL_END()
   };
   static const D3DVERTEXELEMENT9 particle[] =
   {
      { 0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
      { 1, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
      { 1, 12, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0 },
      D3DDECL_END()
   };
   D3DCAPS9 caps;
   if (FAILED(IDirect3DDevice9_GetDeviceCaps(dx.device, &caps)) || caps.VertexShaderVersion < D3DVS_VERSION(2, 0)
         || !(caps.DevCaps2 & D3DDEVCAPS2_STREAMOFFSET))
      return;
   shader_make(RHI_SHADER_WARP, q2_vs_warp_d3d9, warp);
   shader_make(RHI_SHADER_MODEL, q2_vs_model_d3d9, model);
   if (caps.VertexShaderVersion < D3DVS_VERSION(3, 0) || caps.PixelShaderVersion < D3DPS_VERSION(3, 0)
         || FAILED(IDirect3DDevice9_CreatePixelShader(dx.device, (const DWORD *)q2_ps_particle_d3d9, &dx.ps_particle)))
      return;
   shader_make(RHI_SHADER_PARTICLE, q2_vs_particle_d3d9, particle);
}

static bool d3d9_reset(retro_environment_t env, retro_log_printf_t log)
{
   const struct retro_hw_render_interface_d3d9 *iface = NULL;
   memset(&dx, 0, sizeof(dx));
   if (!env(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void *)&iface) || !iface
         || iface->interface_type != RETRO_HW_RENDER_INTERFACE_D3D9
         || iface->interface_version < RETRO_HW_RENDER_INTERFACE_D3D9_VERSION || !iface->device)
   {
      if (log)
         log(RETRO_LOG_ERROR, "[d3d9] no usable render interface from the frontend\n");
      return false;
   }
   dx.iface = iface;
   dx.device = iface->device;
   iface->lock_context(iface->handle);
   if (FAILED(IDirect3DDevice9_CreateVertexBuffer(dx.device, RHI_MAX_VERTICES * sizeof(rhi_vertex_t),
               D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, FVF, D3DPOOL_DEFAULT, &dx.vertices, NULL))
         || FAILED(IDirect3DDevice9_CreateIndexBuffer(dx.device, RHI_MAX_INDICES * sizeof(uint32_t),
               D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, D3DFMT_INDEX32, D3DPOOL_DEFAULT, &dx.indices, NULL)))
   {
      iface->unlock_context(iface->handle);
      if (log)
         log(RETRO_LOG_ERROR, "[d3d9] could not make the geometry buffers\n");
      d3d9_destroy();
      return false;
   }
   shaders_make();
   iface->unlock_context(iface->handle);
   return true;
}

static void d3d9_setup(struct retro_hw_render_callback *cb, retro_environment_t env)
{
   (void)env;
   cb->context_type = RETRO_HW_CONTEXT_D3D9;
   cb->version_major = 9;
   cb->version_minor = 0;
}

const rhi_backend_t rhi_backend_d3d9 =
{
   "d3d9",
   RETRO_HW_CONTEXT_D3D9,
   RHI_CAP_COLOR_BGRA | RHI_CAP_HALF_PIXEL,
   d3d9_setup,
   d3d9_reset,
   d3d9_destroy,
   d3d9_frame_begin,
   NULL,
   d3d9_frame_end,
   d3d9_texture_image,
   d3d9_texture_sub,
   d3d9_texture_free,
   d3d9_clear,
   d3d9_draw,
   d3d9_geometry_map,
   d3d9_shaders,
   d3d9_fixed_begin,
   d3d9_fixed_end
};

#endif
