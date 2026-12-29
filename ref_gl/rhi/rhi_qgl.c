/*
 * The fixed-function state ref_gl sets through the qgl table, turned into
 * triangle batches for a backend (rhi.h).
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "rhi_gl.h"
#include "../qgl_table.h"
#include "rhi.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define MATRIX_STACK 16
/* packet entities, the view weapon */
#define ENTITY_KEYS 1040

typedef struct rhi_texture_state
{
   unsigned short width, height;
   unsigned char min_filter; /* RHI_SAMPLER_MIN */
   unsigned char mag_linear;
   unsigned char live;
   unsigned char pad;
} rhi_texture_state_t;

typedef struct rhi_entity_state
{
   unsigned stamp;
   float now[16];
   float before[16];
   /* the poses it was drawn in, as a model */
   unsigned model_stamp, model;
   unsigned pose_now[2], pose_before[2];
   float rows_now[12], rows_before[12];
} rhi_entity_state_t;

static const rhi_backend_t *backend;
static retro_environment_t rhi_env;
static bool context_ready;
static bool white_needed;

/* --- GL state --- */
static float projection[MATRIX_STACK][16];
static float modelview[MATRIX_STACK][16];
static int projection_top, modelview_top;
static bool mode_projection;

static bool cap_texture, cap_blend, cap_alpha_test, cap_depth_test;
static bool cap_cull, cap_scissor, cap_stencil;
static bool array_texcoord, array_color;
static const float *ptr_vertex, *ptr_texcoord, *ptr_color;
static float current_color[4];
static unsigned blend_mode;
static bool depth_mask;
static unsigned cull_mode;
static bool env_replace;
static float depth_min, depth_max;
static float clear_color[4];
static int gl_viewport[4];
static int gl_scissor[4];
static unsigned bound;
static rhi_texture_state_t textures[RHI_MAX_TEXTURES];

/* An image ref_gl defined that may yet get its mipmaps: uploaded when the
 * next thing is drawn or bound */
static struct
{
   uint32_t *pixels;
   size_t capacity;
   unsigned slot, width, height;
   bool live, mipmaps;
} pending;

/* --- the frame --- */
static unsigned virtual_width, virtual_height;
static unsigned render_width, render_height;
static float frame_ms;
static bool frame_open;
/* something was drawn or cleared in it: it has a picture to hand over */
static bool frame_drew;
static bool frame_failed;
static rhi_frame_t frame;
static unsigned vertex_count, index_count, batch_count;
/* false once a draw has taken the geometry memory back (backends with
 * geometry_map) */
static bool geometry_lent = true;
static rhi_draw_t batch;
static bool batch_open;
static bool state_dirty;
static unsigned dropped;
/* what is kept on the GPU: a bit for each shader that draws it */
static unsigned fixed_shaders;
static float batch_more[RHI_MORE_ROWS * 4];

/* --- what of it the CPU wrote, said when the context goes --- */
static retro_log_printf_t rhi_log;
static struct
{
   uint64_t frames, vertices, indices, fans, models, particles;
} written;

/* --- the upscaler --- */
static const struct retro_hw_render_upscaler_interface *upscaler;
static struct retro_hw_upscaler_request request;
static struct retro_hw_upscaler_inputs inputs;
static bool upscaling;
static bool upscaler_reset;
static unsigned jitter_index;
static float jitter_x, jitter_y;
static unsigned frame_stamp;
/* the world view of this frame and of the one before */
static bool view_world, view_before_valid, view_seen;
static float view_now[16], view_now_inverse[16], view_before[16];
static float view_delta[16]; /* view_before * inverse(view_now) */
static int entity_key;
static rhi_entity_state_t entities[ENTITY_KEYS];

/* --- matrices (column-major, as OpenGL's) --- */

static void matrix_identity(float *m)
{
   memset(m, 0, 16 * sizeof(float));
   m[0] = m[5] = m[10] = m[15] = 1.0f;
}

/* out = a * b */
static void matrix_multiply(float *out, const float *a, const float *b)
{
   float r[16];
   int c, row;
   for (c = 0; c < 4; c++)
      for (row = 0; row < 4; row++)
         r[c * 4 + row] = a[row] * b[c * 4] + a[4 + row] * b[c * 4 + 1]
            + a[8 + row] * b[c * 4 + 2] + a[12 + row] * b[c * 4 + 3];
   memcpy(out, r, sizeof(r));
}

/* A view matrix is rotations, a mirror and a translation: its 3x3 part is
 * orthogonal */
static void matrix_inverse_rigid(float *out, const float *m)
{
   int i, j;
   matrix_identity(out);
   for (i = 0; i < 3; i++)
      for (j = 0; j < 3; j++)
         out[i * 4 + j] = m[j * 4 + i];
   for (i = 0; i < 3; i++)
      out[12 + i] = -(out[i] * m[12] + out[4 + i] * m[13] + out[8 + i] * m[14]);
}

static float *matrix_current(void)
{
   return mode_projection ? projection[projection_top] : modelview[modelview_top];
}

static void matrix_apply(const float *m)
{
   float *cur = matrix_current();
   matrix_multiply(cur, cur, m);
   state_dirty = true;
}

bool rhi_upscaling(void)
{
   return upscaling;
}

/* --- the frame's lazy start --- */

static void upscaler_poll(void)
{
   bool wanted = false;
   unsigned w = virtual_width, h = virtual_height;
   if (upscaler && (backend->caps & RHI_CAP_UPSCALER)
         && upscaler->get_request(upscaler->handle, &request)
         && request.render_width && request.render_height)
   {
      wanted = true;
      w = request.render_width;
      h = request.render_height;
   }
   if (wanted != upscaling || w != render_width || h != render_height)
      upscaler_reset = true;
   upscaling = wanted;
   render_width = w;
   render_height = h;
}

static float halton(unsigned index, unsigned base)
{
   float r = 0.0f, f = 1.0f;
   for (index++; index > 0; index /= base)
   {
      f /= (float)base;
      r += f * (float)(index % base);
   }
   return r;
}

static bool frame_ensure(void)
{
   if (frame_open)
      return true;
   if (!context_ready || frame_failed || !virtual_width)
      return false;
   upscaler_poll();
   frame.width = render_width;
   frame.height = render_height;
   frame.motion = upscaling;
   frame.vertices = NULL;
   frame.indices = NULL;
   if (!backend->frame_begin(&frame) || !frame.vertices || !frame.indices)
   {
      frame_failed = true;
      return false;
   }
   if (upscaling)
   {
      /* Halton (2, 3) over the phase the size ratio wants, 8 at least */
      float ratio = (float)request.output_width / (float)render_width;
      unsigned phase = (unsigned)ceil(8.0f * ratio * ratio);
      if (phase < 8)
         phase = 8;
      if (phase > 64)
         phase = 64;
      jitter_x = halton(jitter_index % phase, 2) - 0.5f;
      jitter_y = halton(jitter_index % phase, 3) - 0.5f;
   }
   else
      jitter_x = jitter_y = 0.0f;
   frame_stamp++;
   view_seen = false;
   vertex_count = index_count = batch_count = 0;
   geometry_lent = true;
   batch_open = false;
   state_dirty = true;
   frame_open = true;
   frame_drew = false;
   if (white_needed)
   {
      static const uint32_t white = 0xffffffffu;
      backend->texture_image(RHI_TEX_WHITE, 1, 1, 1, &white);
      white_needed = false;
   }
   return true;
}

/* (a batch with rows of its own takes the constants of four more) */
static unsigned batch_cost(void)
{
   return batch.shader == RHI_SHADER_BASE ? 1 : 5;
}

static void batch_flush(void)
{
   if (batch_open && batch.index_count)
   {
      frame_drew = true;
      backend->draw(&batch);
      geometry_lent = false;
      batch_count += batch_cost();
   }
   batch_open = false;
}

/* Before a vertex is written: false when there is nowhere to write it */
static bool geometry_ready(void)
{
   if (!geometry_lent && backend->geometry_map)
      backend->geometry_map(&frame);
   geometry_lent = true;
   return frame.vertices && frame.indices;
}

static void pending_flush(void)
{
   unsigned levels = 1;
   if (!pending.live)
      return;
   pending.live = false;
   if (pending.mipmaps)
   {
      /* box filter, each level from the one before */
      unsigned w = pending.width, h = pending.height;
      const uint32_t *src = pending.pixels;
      uint32_t *dst = pending.pixels + (size_t)w * h;
      while (w > 1 || h > 1)
      {
         unsigned nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;
         unsigned x, y;
         for (y = 0; w > 1 && h > 1 && y < nh; y++)
         {
            /* four texels to one, two channels of each at a time */
            const uint32_t *r0 = src + (size_t)y * 2 * w;
            const uint32_t *r1 = r0 + w;
            uint32_t *out = dst + (size_t)y * nw;
            for (x = 0; x < nw; x++)
            {
               uint32_t a = r0[x * 2], b = r0[x * 2 + 1], c = r1[x * 2], d = r1[x * 2 + 1];
               uint32_t lo = (a & 0x00ff00ffu) + (b & 0x00ff00ffu) + (c & 0x00ff00ffu) + (d & 0x00ff00ffu) + 0x00020002u;
               uint32_t hi = ((a >> 8) & 0x00ff00ffu) + ((b >> 8) & 0x00ff00ffu) + ((c >> 8) & 0x00ff00ffu)
                  + ((d >> 8) & 0x00ff00ffu) + 0x00020002u;
               out[x] = ((lo >> 2) & 0x00ff00ffu) | (((hi >> 2) & 0x00ff00ffu) << 8);
            }
         }
         for (y = 0; (w <= 1 || h <= 1) && y < nh; y++)
         {
            const unsigned char *r0 = (const unsigned char *)(src + (size_t)(h > 1 ? y * 2 : 0) * w);
            const unsigned char *r1 = (const unsigned char *)(src + (size_t)(h > 1 ? y * 2 + 1 : 0) * w);
            unsigned char *out = (unsigned char *)(dst + (size_t)y * nw);
            for (x = 0; x < nw; x++)
            {
               unsigned x0 = (w > 1 ? x * 2 : 0) * 4, x1 = (w > 1 ? x * 2 + 1 : 0) * 4;
               int c;
               for (c = 0; c < 4; c++)
                  out[x * 4 + c] = (unsigned char)((r0[x0 + c] + r0[x1 + c] + r1[x0 + c] + r1[x1 + c] + 2) >> 2);
            }
         }
         src = dst;
         dst += (size_t)nw * nh;
         w = nw;
         h = nh;
         levels++;
      }
   }
   if (!frame_ensure())
      return;
   batch_flush();
   backend->texture_image(pending.slot, pending.width, pending.height, levels, pending.pixels);
   textures[pending.slot].width = (unsigned short)pending.width;
   textures[pending.slot].height = (unsigned short)pending.height;
   textures[pending.slot].live = 1;
}

/* --- qgl: matrices --- */

static void APIENTRY rhi_MatrixMode(GLenum mode)
{
   mode_projection = mode == GL_PROJECTION;
}

static void APIENTRY rhi_LoadIdentity(void)
{
   matrix_identity(matrix_current());
   state_dirty = true;
}

static void APIENTRY rhi_LoadMatrixf(const GLfloat *m)
{
   memcpy(matrix_current(), m, 16 * sizeof(float));
   state_dirty = true;
}

static void APIENTRY rhi_PushMatrix(void)
{
   if (mode_projection)
   {
      if (projection_top + 1 < MATRIX_STACK)
      {
         memcpy(projection[projection_top + 1], projection[projection_top], 16 * sizeof(float));
         projection_top++;
      }
   }
   else if (modelview_top + 1 < MATRIX_STACK)
   {
      memcpy(modelview[modelview_top + 1], modelview[modelview_top], 16 * sizeof(float));
      modelview_top++;
   }
}

static void APIENTRY rhi_PopMatrix(void)
{
   if (mode_projection)
   {
      if (projection_top > 0)
         projection_top--;
   }
   else if (modelview_top > 0)
      modelview_top--;
   state_dirty = true;
}

static void APIENTRY rhi_Rotatef(GLfloat angle, GLfloat x, GLfloat y, GLfloat z)
{
   float m[16];
   float len = (float)sqrt(x * x + y * y + z * z);
   float s = (float)sin(angle * M_PI / 180.0), c = (float)cos(angle * M_PI / 180.0);
   float t = 1.0f - c;
   if (len == 0.0f)
      return;
   x /= len;
   y /= len;
   z /= len;
   matrix_identity(m);
   m[0] = x * x * t + c;
   m[1] = y * x * t + z * s;
   m[2] = x * z * t - y * s;
   m[4] = x * y * t - z * s;
   m[5] = y * y * t + c;
   m[6] = y * z * t + x * s;
   m[8] = x * z * t + y * s;
   m[9] = y * z * t - x * s;
   m[10] = z * z * t + c;
   matrix_apply(m);
}

static void APIENTRY rhi_Translatef(GLfloat x, GLfloat y, GLfloat z)
{
   float m[16];
   matrix_identity(m);
   m[12] = x;
   m[13] = y;
   m[14] = z;
   matrix_apply(m);
}

static void APIENTRY rhi_Scalef(GLfloat x, GLfloat y, GLfloat z)
{
   float m[16];
   matrix_identity(m);
   m[0] = x;
   m[5] = y;
   m[10] = z;
   matrix_apply(m);
}

static void APIENTRY rhi_Ortho(GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)
{
   float m[16];
   matrix_identity(m);
   m[0] = (float)(2.0 / (r - l));
   m[5] = (float)(2.0 / (t - b));
   m[10] = (float)(-2.0 / (f - n));
   m[12] = (float)(-(r + l) / (r - l));
   m[13] = (float)(-(t + b) / (t - b));
   m[14] = (float)(-(f + n) / (f - n));
   matrix_apply(m);
}

static void APIENTRY rhi_Frustum(GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)
{
   float m[16];
   memset(m, 0, sizeof(m));
   m[0] = (float)(2.0 * n / (r - l));
   m[5] = (float)(2.0 * n / (t - b));
   m[8] = (float)((r + l) / (r - l));
   m[9] = (float)((t + b) / (t - b));
   m[10] = (float)(-(f + n) / (f - n));
   m[11] = -1.0f;
   m[14] = (float)(-2.0 * f * n / (f - n));
   matrix_apply(m);
}

static void APIENTRY rhi_GetFloatv(GLenum pname, GLfloat *params)
{
   if (pname == GL_MODELVIEW_MATRIX)
      memcpy(params, modelview[modelview_top], 16 * sizeof(float));
}

/* --- qgl: state --- */

static void cap_set(GLenum cap, bool on)
{
   bool *flag;
   switch (cap)
   {
      case GL_TEXTURE_2D:   flag = &cap_texture; break;
      case GL_BLEND:        flag = &cap_blend; break;
      case GL_ALPHA_TEST:   flag = &cap_alpha_test; break;
      case GL_DEPTH_TEST:   flag = &cap_depth_test; break;
      case GL_CULL_FACE:    flag = &cap_cull; break;
      case GL_SCISSOR_TEST: flag = &cap_scissor; break;
      case GL_STENCIL_TEST: flag = &cap_stencil; break;
      default: return;
   }
   if (*flag != on)
   {
      *flag = on;
      state_dirty = true;
   }
}

static void APIENTRY rhi_Enable(GLenum cap) { cap_set(cap, true); }
static void APIENTRY rhi_Disable(GLenum cap) { cap_set(cap, false); }

static void client_state(GLenum array, bool on)
{
   if (array == GL_TEXTURE_COORD_ARRAY)
   {
      /* (what texture a batch has is settled when it starts) */
      if (array_texcoord != on)
         state_dirty = true;
      array_texcoord = on;
   }
   else if (array == GL_COLOR_ARRAY)
      array_color = on;
}

static void APIENTRY rhi_EnableClientState(GLenum array) { client_state(array, true); }
static void APIENTRY rhi_DisableClientState(GLenum array) { client_state(array, false); }

static void APIENTRY rhi_VertexPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *p)
{
   (void)size; (void)type; (void)stride;
   ptr_vertex = (const float *)p;
}

static void APIENTRY rhi_TexCoordPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *p)
{
   (void)size; (void)type; (void)stride;
   ptr_texcoord = (const float *)p;
}

static void APIENTRY rhi_ColorPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *p)
{
   (void)size; (void)type; (void)stride;
   ptr_color = (const float *)p;
}

static void APIENTRY rhi_Color4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a)
{
   current_color[0] = r;
   current_color[1] = g;
   current_color[2] = b;
   current_color[3] = a;
}

static void APIENTRY rhi_BlendFunc(GLenum src, GLenum dst)
{
   unsigned mode = RHI_BLEND_ALPHA;
   if (src == GL_ONE && dst == GL_ONE)
      mode = RHI_BLEND_ADD;
   else if (src == GL_ZERO && dst == GL_SRC_COLOR)
      mode = RHI_BLEND_MODULATE;
   if (mode != blend_mode)
   {
      blend_mode = mode;
      state_dirty = true;
   }
}

static void APIENTRY rhi_DepthMask(GLboolean flag)
{
   if (depth_mask != (flag != 0))
   {
      depth_mask = flag != 0;
      state_dirty = true;
   }
}

static void APIENTRY rhi_DepthRange(GLdouble n, GLdouble f)
{
   depth_min = (float)n;
   depth_max = (float)f;
   state_dirty = true;
}

static void APIENTRY rhi_DepthFunc(GLenum func) { (void)func; }

static void APIENTRY rhi_CullFace(GLenum mode)
{
   unsigned cull = mode == GL_FRONT ? RHI_CULL_FRONT : RHI_CULL_BACK;
   if (cull != cull_mode)
   {
      cull_mode = cull;
      state_dirty = true;
   }
}

static void APIENTRY rhi_AlphaFunc(GLenum func, GLfloat ref) { (void)func; (void)ref; }
static void APIENTRY rhi_PolygonMode(GLenum face, GLenum mode) { (void)face; (void)mode; }
static void APIENTRY rhi_StencilFunc(GLenum func, GLint ref, GLuint mask) { (void)func; (void)ref; (void)mask; }
static void APIENTRY rhi_StencilOp(GLenum fail, GLenum zfail, GLenum zpass) { (void)fail; (void)zfail; (void)zpass; }
static void APIENTRY rhi_ClearStencil(GLint s) { (void)s; }
static void APIENTRY rhi_BindFramebuffer(GLenum target, GLuint fb) { (void)target; (void)fb; }

static void APIENTRY rhi_TexEnvi(GLenum target, GLenum pname, GLint param)
{
   (void)target; (void)pname;
   env_replace = param == GL_REPLACE;
}

static void APIENTRY rhi_Viewport(GLint x, GLint y, GLsizei w, GLsizei h)
{
   gl_viewport[0] = x;
   gl_viewport[1] = y;
   gl_viewport[2] = w;
   gl_viewport[3] = h;
   state_dirty = true;
}

static void APIENTRY rhi_Scissor(GLint x, GLint y, GLsizei w, GLsizei h)
{
   gl_scissor[0] = x;
   gl_scissor[1] = y;
   gl_scissor[2] = w;
   gl_scissor[3] = h;
   state_dirty = true;
}

static void APIENTRY rhi_ClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a)
{
   clear_color[0] = r;
   clear_color[1] = g;
   clear_color[2] = b;
   clear_color[3] = a;
}

static uint32_t color_pack(const float *c);

/* GL's rectangle (virtual pixels, y up) in target pixels, y down */
static void rect_to_target(const int *gl, int *out)
{
   float sx = (float)render_width / (float)virtual_width;
   float sy = (float)render_height / (float)virtual_height;
   int x0 = (int)floor(gl[0] * sx + 0.5f);
   int x1 = (int)floor((gl[0] + gl[2]) * sx + 0.5f);
   int y0 = (int)floor(((int)virtual_height - gl[1] - gl[3]) * sy + 0.5f);
   int y1 = (int)floor(((int)virtual_height - gl[1]) * sy + 0.5f);
   if (x0 < 0) x0 = 0;
   if (y0 < 0) y0 = 0;
   if (x1 > (int)render_width) x1 = (int)render_width;
   if (y1 > (int)render_height) y1 = (int)render_height;
   if (x1 < x0) x1 = x0;
   if (y1 < y0) y1 = y0;
   out[0] = x0;
   out[1] = y0;
   out[2] = x1 - x0;
   out[3] = y1 - y0;
}

/* A rectangle of the clear colour over @rect, for a backend that clears
 * whole targets only */
static void clear_rectangle(const int *rect)
{
   static const float corners[4][2] = { { -1.0f, -1.0f }, { 1.0f, -1.0f }, { 1.0f, 1.0f }, { -1.0f, 1.0f } };
   rhi_draw_t d;
   rhi_vertex_t *v;
   uint32_t *idx;
   uint32_t color = color_pack(clear_color);
   unsigned i;
   if (vertex_count + 4 > RHI_MAX_VERTICES || index_count + 6 > RHI_MAX_INDICES || batch_count >= RHI_MAX_BATCHES - 16)
      return;
   memset(&d, 0, sizeof(d));
   d.texture = RHI_TEX_WHITE;
   d.viewport[2] = (float)render_width;
   d.viewport[3] = (float)render_height;
   d.depth_max = 1.0f;
   memcpy(d.scissor, rect, sizeof(d.scissor));
   /* clip = (x, y, 0, 1), before as now */
   d.constants[0] = d.constants[5] = d.constants[15] = 1.0f;
   d.constants[16] = d.constants[21] = d.constants[31] = 1.0f;
   d.constants[34] = -1.0f;
   d.constants[38] = 1.0f;
   d.first_vertex = vertex_count;
   d.vertex_count = 4;
   d.first_index = index_count;
   d.index_count = 6;
   if (!geometry_ready())
      return;
   v = frame.vertices + vertex_count;
   for (i = 0; i < 4; i++, v++)
   {
      v->x = corners[i][0];
      v->y = corners[i][1];
      v->z = 0.0f;
      v->color = color;
      v->u = v->v = 0.0f;
   }
   idx = frame.indices + index_count;
   idx[0] = vertex_count;
   idx[1] = vertex_count + 1;
   idx[2] = vertex_count + 2;
   idx[3] = vertex_count;
   idx[4] = vertex_count + 2;
   idx[5] = vertex_count + 3;
   vertex_count += 4;
   index_count += 6;
   frame_drew = true;
   backend->draw(&d);
   geometry_lent = false;
   batch_count++;
}

static void APIENTRY rhi_Clear(GLbitfield mask)
{
   unsigned m = 0;
   int rect[4];
   if (!frame_ensure())
      return;
   pending_flush();
   batch_flush();
   if (mask & GL_COLOR_BUFFER_BIT)   m |= RHI_CLEAR_COLOR;
   if (mask & GL_DEPTH_BUFFER_BIT)   m |= RHI_CLEAR_DEPTH;
   if (mask & GL_STENCIL_BUFFER_BIT) m |= RHI_CLEAR_STENCIL;
   frame_drew = true;
   if (cap_scissor)
   {
      rect_to_target(gl_scissor, rect);
      if (rect[2] <= 0 || rect[3] <= 0)
         return;
      if (backend->caps & RHI_CAP_NO_CLEAR_RECT)
      {
         /* (the depth goes whole: what is cleared this way, a view
          * without a world, has nothing in depth around it) */
         if (m & RHI_CLEAR_COLOR)
            clear_rectangle(rect);
         if (m & ~RHI_CLEAR_COLOR)
            backend->clear(m & ~RHI_CLEAR_COLOR, clear_color, NULL);
      }
      else
         backend->clear(m, clear_color, rect);
   }
   else
      backend->clear(m, clear_color, NULL);
}

static void APIENTRY rhi_ReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, GLvoid *pixels)
{
   /* A readback would wait for the GPU; the frontend takes screenshots */
   (void)x; (void)y; (void)type;
   memset(pixels, 0, (size_t)w * h * (format == GL_RGBA ? 4 : 3));
}

/* --- qgl: textures --- */

static void APIENTRY rhi_BindTexture(GLenum target, GLuint texture)
{
   (void)target;
   if (texture >= RHI_TEX_WHITE)
      texture = 0;
   if (bound != texture)
   {
      pending_flush();
      bound = texture;
      state_dirty = true;
   }
}

static bool pending_room(size_t texels)
{
   size_t need = texels + texels / 2 + 64; /* with a mip chain */
   if (pending.capacity < need)
   {
      uint32_t *grown = (uint32_t *)realloc(pending.pixels, need * sizeof(uint32_t));
      if (!grown)
         return false;
      pending.pixels = grown;
      pending.capacity = need;
   }
   return true;
}

uint32_t *rhi_texture_lend(size_t texels)
{
   if (!backend)
      return NULL;
   /* (what is in it goes on its way first) */
   pending_flush();
   return pending_room(texels) ? pending.pixels : NULL;
}

static void APIENTRY rhi_TexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height,
      GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
   size_t texels = (size_t)width * height;
   (void)target; (void)internalformat; (void)border; (void)format; (void)type;
   pending_flush();
   if (level != 0 || width <= 0 || height <= 0 || width > 4096 || height > 4096)
      return;
   /* (lent memory is the buffer's own start: asked for again here it
    * stays where it is) */
   if (!pending_room(texels))
      return;
   if (pixels == (const GLvoid *)pending.pixels)
      ;
   else if (pixels)
      memcpy(pending.pixels, pixels, texels * 4);
   else
      memset(pending.pixels, 0, texels * 4);
   pending.slot = bound;
   pending.width = (unsigned)width;
   pending.height = (unsigned)height;
   pending.mipmaps = false;
   pending.live = true;
}

static void APIENTRY rhi_GenerateMipmap(GLenum target)
{
   (void)target;
   if (pending.live && pending.slot == bound)
      pending.mipmaps = true;
}

static void APIENTRY rhi_TexSubImage2D(GLenum target, GLint level, GLint x, GLint y, GLsizei width, GLsizei height,
      GLenum format, GLenum type, const GLvoid *pixels)
{
   const rhi_texture_state_t *t;
   (void)target; (void)format; (void)type;
   pending_flush();
   t = &textures[bound];
   if (level != 0 || !t->live || x < 0 || y < 0 || width <= 0 || height <= 0
         || x + width > t->width || y + height > t->height)
      return;
   if (!frame_ensure())
      return;
   batch_flush();
   backend->texture_sub(bound, (unsigned)x, (unsigned)y, (unsigned)width, (unsigned)height, (const uint32_t *)pixels);
}

static void APIENTRY rhi_TexParameteri(GLenum target, GLenum pname, GLint param)
{
   rhi_texture_state_t *t = &textures[bound];
   (void)target;
   if (pname == GL_TEXTURE_MAG_FILTER)
      t->mag_linear = param == GL_LINEAR;
   else if (pname == GL_TEXTURE_MIN_FILTER)
   {
      switch (param)
      {
         case GL_NEAREST:                t->min_filter = 0; break;
         case GL_LINEAR:                 t->min_filter = 1; break;
         case GL_NEAREST_MIPMAP_NEAREST: t->min_filter = 2; break;
         case GL_LINEAR_MIPMAP_NEAREST:  t->min_filter = 3; break;
         case GL_NEAREST_MIPMAP_LINEAR:  t->min_filter = 4; break;
         default:                        t->min_filter = 5; break;
      }
   }
   else
      return;
   state_dirty = true;
}

static void APIENTRY rhi_DeleteTextures(GLsizei n, const GLuint *ids)
{
   GLsizei i;
   pending_flush();
   /* (inside a frame where there can be one: the device is the core's) */
   frame_ensure();
   for (i = 0; i < n; i++)
   {
      unsigned slot = ids[i];
      if (slot >= RHI_TEX_WHITE || !textures[slot].live)
         continue;
      textures[slot].live = 0;
      if (context_ready)
      {
         batch_flush();
         backend->texture_free(slot);
      }
   }
   state_dirty = true;
}

/* --- drawing --- */

/* rows of (fix * m), where fix takes OpenGL's clip space to the backend's:
 * z from [-w, w] to [0, w], y down where the backend's is, and a shift of
 * (dx, dy) * w */
static void clip_rows(float *rows, const float *m, float dx, float dy)
{
   int c;
   float ys = (backend->caps & RHI_CAP_CLIP_Y_DOWN) ? -1.0f : 1.0f;
   for (c = 0; c < 4; c++)
   {
      float x = m[c * 4], y = m[c * 4 + 1], z = m[c * 4 + 2], w = m[c * 4 + 3];
      rows[c] = x + dx * w;
      rows[4 + c] = ys * y + dy * w;
      rows[8 + c] = 0.5f * (z + w);
      rows[12 + c] = w;
   }
}

static unsigned state_key(void)
{
   unsigned key = 0;
   if (cap_blend)
      key |= blend_mode;
   if (cap_depth_test)
   {
      key |= RHI_KEY_DEPTH_TEST;
      if (depth_mask)
         key |= RHI_KEY_DEPTH_WRITE;
   }
   if (cap_cull)
      key |= cull_mode << RHI_KEY_CULL_SHIFT;
   if (cap_stencil)
      key |= RHI_KEY_STENCIL;
   return key;
}

static void batch_start(void)
{
   float mvp[16];
   const float *p = projection[projection_top];
   const float *mv = modelview[modelview_top];
   const rhi_texture_state_t *t;
   float sx = (float)render_width / (float)virtual_width;
   float sy = (float)render_height / (float)virtual_height;
   float dx = 0.0f, dy = 0.0f, jx = 0.0f, jy = 0.0f;
   bool perspective = p[11] != 0.0f;
   unsigned key = state_key();

   memset(&batch, 0, sizeof(batch));
   batch.key = key;
   batch.instances = 1;

   /* ref_gl draws what has no texture with the coordinate array off */
   if (cap_texture && array_texcoord && textures[bound].live)
   {
      t = &textures[bound];
      batch.texture = bound;
      batch.sampler = t->min_filter + (t->mag_linear ? 6 : 0);
   }
   else
      batch.texture = RHI_TEX_WHITE;

   batch.viewport[0] = gl_viewport[0] * sx;
   batch.viewport[1] = ((int)virtual_height - gl_viewport[1] - gl_viewport[3]) * sy;
   batch.viewport[2] = gl_viewport[2] * sx;
   batch.viewport[3] = gl_viewport[3] * sy;
   if (batch.viewport[2] < 1.0f)
      batch.viewport[2] = 1.0f;
   if (batch.viewport[3] < 1.0f)
      batch.viewport[3] = 1.0f;
   batch.depth_min = depth_min;
   batch.depth_max = depth_max;
   if (cap_scissor)
      rect_to_target(gl_scissor, batch.scissor);
   else
   {
      batch.scissor[0] = batch.scissor[1] = 0;
      batch.scissor[2] = (int)render_width;
      batch.scissor[3] = (int)render_height;
   }

   /* The scene is jittered for the upscaler; what is laid out in pixels
    * (the HUD, the menu) is not */
   if (upscaling && perspective)
   {
      float ys = (backend->caps & RHI_CAP_CLIP_Y_DOWN) ? 1.0f : -1.0f;
      jx = 2.0f * jitter_x / batch.viewport[2];
      jy = ys * 2.0f * jitter_y / batch.viewport[3];
   }
   dx = jx;
   dy = jy;
   if (backend->caps & RHI_CAP_HALF_PIXEL)
   {
      /* Direct3D 9's pixel centres are at whole numbers */
      dx -= 1.0f / batch.viewport[2];
      dy += 1.0f / batch.viewport[3];
   }
   matrix_multiply(mvp, p, mv);
   clip_rows(batch.constants, mvp, dx, dy);

   if (upscaling && perspective && view_world && view_before_valid)
   {
      float before[16];
      if (entity_key > 0 && entity_key < ENTITY_KEYS)
      {
         /* where the entity was: its model matrix of the frame before
          * under the view of the frame before */
         rhi_entity_state_t *e = &entities[entity_key];
         if (e->stamp != frame_stamp)
         {
            float model[16];
            matrix_multiply(model, view_now_inverse, mv);
            if (e->stamp + 1 == frame_stamp)
               memcpy(e->before, e->now, sizeof(e->before));
            else
               memcpy(e->before, model, sizeof(e->before));
            memcpy(e->now, model, sizeof(e->now));
            e->stamp = frame_stamp;
         }
         matrix_multiply(before, view_before, e->before);
      }
      else
         matrix_multiply(before, view_delta, mv);
      matrix_multiply(before, p, before);
      clip_rows(batch.constants + 16, before, dx - jx, dy - jy);
   }
   else
   {
      /* stands still: where it is, less the jitter */
      clip_rows(batch.constants + 16, mvp, dx - jx, dy - jy);
   }
   batch.constants[32] = jx;
   batch.constants[33] = jy;
   batch.constants[34] = cap_alpha_test ? 0.666f : -1.0f;
   batch.constants[35] = upscaling ? request.mip_bias : 0.0f;
   /* opaque geometry in depth has motion of its own; what is blended
    * leaves the motion behind it; the rest (the HUD) stands still */
   batch.constants[36] = 0.0f;
   batch.constants[37] = 0.0f;
   batch.constants[38] = 1.0f;
   batch.constants[39] = 0.0f;
   switch (key & RHI_KEY_BLEND_MASK)
   {
      case RHI_BLEND_NONE:
         if (key & RHI_KEY_DEPTH_WRITE)
            batch.constants[36] = 1.0f;
         break;
      case RHI_BLEND_ALPHA:
         batch.constants[38] = 0.0f;
         break;
      case RHI_BLEND_MODULATE:
         batch.constants[37] = 1.0f;
         break;
      default:
         break;
   }

   batch.first_index = index_count;
   batch.first_vertex = vertex_count;
   batch_open = true;
   state_dirty = false;
}

static uint32_t color_pack(const float *c)
{
   uint32_t r, g, b, a;
   float v;
   v = c[0]; r = v <= 0.0f ? 0 : v >= 1.0f ? 255 : (uint32_t)(v * 255.0f + 0.5f);
   v = c[1]; g = v <= 0.0f ? 0 : v >= 1.0f ? 255 : (uint32_t)(v * 255.0f + 0.5f);
   v = c[2]; b = v <= 0.0f ? 0 : v >= 1.0f ? 255 : (uint32_t)(v * 255.0f + 0.5f);
   v = c[3]; a = v <= 0.0f ? 0 : v >= 1.0f ? 255 : (uint32_t)(v * 255.0f + 0.5f);
   if (backend->caps & RHI_CAP_COLOR_BGRA)
      return (a << 24) | (r << 16) | (g << 8) | b;
#ifdef MSB_FIRST
   return (r << 24) | (g << 16) | (b << 8) | a;
#else
   return (a << 24) | (b << 16) | (g << 8) | r;
#endif
}

static void APIENTRY rhi_DrawElements(GLenum mode, GLsizei count, GLenum type, const GLvoid *unused)
{
   rhi_vertex_t *v;
   uint32_t *idx;
   unsigned base, triangles, i;
   bool textured, colored;
   uint32_t flat;
   (void)type; (void)unused;
   /* ref_gl's indices are always 0..count-1 */
   if (count < 3 || !ptr_vertex)
      return;
   if (mode != GL_TRIANGLES && mode != GL_TRIANGLE_FAN && mode != GL_TRIANGLE_STRIP)
      return;
   pending_flush();
   if (!frame_ensure())
      return;
   triangles = mode == GL_TRIANGLES ? (unsigned)count / 3 : (unsigned)count - 2;
   if (vertex_count + (unsigned)count > RHI_MAX_VERTICES || index_count + triangles * 3 > RHI_MAX_INDICES
         || batch_count >= RHI_MAX_BATCHES - 16)
   {
      dropped++;
      return;
   }
   if (state_dirty || !batch_open || batch.fixed)
   {
      batch_flush();
      batch_start();
   }
   if (!geometry_ready())
   {
      dropped++;
      return;
   }

   textured = batch.texture != RHI_TEX_WHITE;
   colored = array_color && ptr_color != NULL;
   flat = 0xffffffffu;
   /* GL_REPLACE: the texture's colour and alpha alone */
   if (!(textured && env_replace) && !colored)
      flat = color_pack(current_color);
   colored = colored && !(textured && env_replace);

   base = vertex_count;
   v = frame.vertices + base;
   for (i = 0; i < (unsigned)count; i++, v++)
   {
      v->x = ptr_vertex[i * 3];
      v->y = ptr_vertex[i * 3 + 1];
      v->z = ptr_vertex[i * 3 + 2];
      v->color = colored ? color_pack(ptr_color + i * 4) : flat;
      if (textured && array_texcoord && ptr_texcoord)
      {
         v->u = ptr_texcoord[i * 2];
         v->v = ptr_texcoord[i * 2 + 1];
      }
      else
         v->u = v->v = 0.0f;
   }
   idx = frame.indices + index_count;
   if (mode == GL_TRIANGLES)
   {
      for (i = 0; i < triangles * 3; i++)
         *idx++ = base + i;
   }
   else if (mode == GL_TRIANGLE_FAN)
   {
      for (i = 0; i < triangles; i++)
      {
         *idx++ = base;
         *idx++ = base + i + 1;
         *idx++ = base + i + 2;
      }
   }
   else
   {
      for (i = 0; i < triangles; i++)
      {
         if (i & 1)
         {
            *idx++ = base + i + 1;
            *idx++ = base + i;
         }
         else
         {
            *idx++ = base + i;
            *idx++ = base + i + 1;
         }
         *idx++ = base + i + 2;
      }
   }
   vertex_count += (unsigned)count;
   index_count += triangles * 3;
   batch.index_count += triangles * 3;
   batch.vertex_count += (unsigned)count;
   written.vertices += (unsigned)count;
   written.indices += triangles * 3;
}

/* --- drawing what lies on the GPU --- */

uint32_t rhi_color(const float *rgba)
{
   return color_pack(rgba);
}

void *rhi_fixed_begin(size_t vertex_bytes, size_t indices, uint32_t **index)
{
   void *vertices = NULL;
   *index = NULL;
   fixed_shaders = 0;
   if (!backend || !backend->shaders || !context_ready)
      return NULL;
   pending_flush();
   if (!frame_ensure())
      return NULL;
   batch_flush();
   if (!backend->fixed_begin(vertex_bytes, indices, &vertices, index) || !*index)
      return NULL;
   return vertices;
}

unsigned rhi_fixed_end(void)
{
   fixed_shaders = backend->fixed_end() ? backend->shaders() | (1u << RHI_SHADER_BASE) : 0;
   return fixed_shaders;
}

/* Whether @shader can draw now: the state is one it has pipelines for, and
 * there is a frame with room for what it takes */
static bool fixed_ready(unsigned shader, unsigned vertices, unsigned indices)
{
   if (!(fixed_shaders & (1u << shader)) || !RHI_SHADER_KEY_VALID(shader, state_key()))
      return false;
   pending_flush();
   return frame_ensure() && vertex_count + vertices <= RHI_MAX_VERTICES
      && index_count + indices <= RHI_MAX_INDICES && batch_count < RHI_MAX_BATCHES - 16;
}

bool rhi_fan(unsigned first, unsigned count, const float *warp)
{
   float rows[12];
   uint32_t *idx;
   unsigned shader = RHI_SHADER_WARP, i;
   if (count < 3)
      return true;
   /* (one face after another in the same state is nearly all of them) */
   if (batch_open && !state_dirty && batch.fixed && batch.shader == RHI_SHADER_BASE && !warp && env_replace
         && geometry_lent && !pending.live && index_count + (count - 2) * 3 <= RHI_MAX_INDICES)
      goto write;
   if (!warp && (env_replace || color_pack(current_color) == 0xffffffffu))
      shader = RHI_SHADER_BASE;
   else
   {
      if (warp)
         memcpy(rows, warp, sizeof(rows));
      else
      {
         memset(rows, 0, sizeof(rows));
         rows[8] = 1.0f;
      }
      /* the one colour, in 255ths as a vertex has it */
      for (i = 0; i < 4; i++)
      {
         float c = env_replace ? 1.0f : current_color[i];
         c = c < 0.0f ? 0.0f : c > 1.0f ? 1.0f : c;
         rows[4 + i] = (float)floor(c * 255.0f + 0.5f) / 255.0f;
      }
   }
   if (!fixed_ready(shader, 0, (count - 2) * 3))
      return false;
   if (state_dirty || !batch_open || !batch.fixed || batch.shader != shader
         || (shader && memcmp(batch_more, rows, sizeof(rows))))
   {
      batch_flush();
      batch_start();
      batch.fixed = true;
      batch.shader = shader;
      batch.first_vertex = first;
      if (shader)
      {
         memcpy(batch_more, rows, sizeof(rows));
         if (warp)
            memcpy(batch_more + RHI_MORE_TABLE * 4, warp + RHI_MORE_TABLE * 4, (RHI_WARP_ROWS - RHI_MORE_TABLE) * 16);
         batch.more = batch_more;
         batch.more_rows = RHI_WARP_ROWS;
      }
   }
   if (!geometry_ready())
      return false;
write:
   /* (the vertices its indices reach: first_vertex and how many) */
   if (first < batch.first_vertex)
   {
      batch.vertex_count += batch.first_vertex - first;
      batch.first_vertex = first;
   }
   if (first + count > batch.first_vertex + batch.vertex_count)
      batch.vertex_count = first + count - batch.first_vertex;
   idx = frame.indices + index_count;
   for (i = 2; i < count; i++)
   {
      *idx++ = first;
      *idx++ = first + i - 1;
      *idx++ = first + i;
   }
   index_count += (count - 2) * 3;
   batch.index_count += (count - 2) * 3;
   written.indices += (count - 2) * 3;
   written.fans++;
   return true;
}

bool rhi_model(const rhi_model_t *m)
{
   if (!fixed_ready(RHI_SHADER_MODEL, 0, 0))
      return false;
   batch_flush();
   batch_start();
   batch.shader = RHI_SHADER_MODEL;
   batch.fixed = true;
   batch.first_index = m->first_index;
   batch.index_count = m->index_count;
   batch.first_vertex = 0;
   batch.vertex_count = m->vertices;
   batch.streams[0] = m->texcoords;
   batch.streams[1] = batch.streams[3] = m->pose;
   batch.streams[2] = batch.streams[4] = m->old_pose;
   memcpy(batch_more, m->rows, (RHI_MODEL_ROWS - RHI_MODEL_MOTION) * 16);
   memcpy(batch_more + (RHI_MODEL_ROWS - RHI_MODEL_MOTION) * 4, m->rows, RHI_MODEL_MOTION * 16);
   batch.more = batch_more;
   batch.more_rows = RHI_MODEL_ROWS;
   /* the poses it was in the frame before, as with its place */
   if (upscaling && view_world && view_before_valid && entity_key > 0 && entity_key < ENTITY_KEYS
         && (batch.key & RHI_KEY_DEPTH_WRITE))
   {
      rhi_entity_state_t *e = &entities[entity_key];
      if (e->model_stamp != frame_stamp)
      {
         if (e->model_stamp + 1 == frame_stamp && e->model == m->texcoords)
         {
            memcpy(e->pose_before, e->pose_now, sizeof(e->pose_before));
            memcpy(e->rows_before, e->rows_now, sizeof(e->rows_before));
         }
         else
         {
            e->pose_before[0] = m->pose;
            e->pose_before[1] = m->old_pose;
            memcpy(e->rows_before, m->rows, sizeof(e->rows_before));
         }
         e->pose_now[0] = m->pose;
         e->pose_now[1] = m->old_pose;
         memcpy(e->rows_now, m->rows, sizeof(e->rows_now));
         e->model = m->texcoords;
         e->model_stamp = frame_stamp;
      }
      if (e->model == m->texcoords)
      {
         batch.streams[3] = e->pose_before[0];
         batch.streams[4] = e->pose_before[1];
         memcpy(batch_more + (RHI_MODEL_ROWS - RHI_MODEL_MOTION) * 4, e->rows_before, sizeof(e->rows_before));
      }
   }
   batch_flush();
   state_dirty = true;
   written.models++;
   return true;
}

rhi_particle_t *rhi_particles_begin(unsigned count)
{
   unsigned vertices = (unsigned)((count * sizeof(rhi_particle_t) + sizeof(rhi_vertex_t) - 1) / sizeof(rhi_vertex_t));
   if (!count || !fixed_ready(RHI_SHADER_PARTICLE, vertices, 0))
      return NULL;
   batch_flush();
   if (!geometry_ready())
      return NULL;
   return (rhi_particle_t *)(void *)(frame.vertices + vertex_count);
}

void rhi_particles_end(unsigned count, unsigned corners, const float *rows)
{
   batch_start();
   batch.shader = RHI_SHADER_PARTICLE;
   batch.streams[0] = corners;
   batch.streams[1] = vertex_count * (unsigned)sizeof(rhi_vertex_t);
   batch.first_vertex = batch.first_index = 0;
   batch.vertex_count = batch.index_count = 3;
   batch.instances = count;
   batch.more = rows;
   batch.more_rows = RHI_PARTICLE_ROWS;
   vertex_count += (unsigned)((count * sizeof(rhi_particle_t) + sizeof(rhi_vertex_t) - 1) / sizeof(rhi_vertex_t));
   batch_flush();
   state_dirty = true;
   written.particles += count;
}

/* --- for ref_gl and the core --- */

void rhi_view(const float *mv, bool world)
{
   view_world = world;
   state_dirty = true;
   if (!world || view_seen)
      return;
   /* the first world view of a frame is the one motion is measured in */
   view_seen = true;
   if (view_before_valid)
      memcpy(view_before, view_now, sizeof(view_before));
   else
      memcpy(view_before, mv, sizeof(view_before));
   memcpy(view_now, mv, sizeof(view_now));
   matrix_inverse_rigid(view_now_inverse, view_now);
   matrix_multiply(view_delta, view_before, view_now_inverse);
   view_before_valid = true;
}

void rhi_entity(int key)
{
   if (key != entity_key)
   {
      entity_key = key;
      state_dirty = true;
   }
}

void rhi_frame_begin(unsigned width, unsigned height, float ms)
{
   virtual_width = width;
   virtual_height = height;
   frame_ms = ms;
   frame_failed = false;
   if (!frame_open)
   {
      /* until the frame starts, draws scale as the last one did */
      if (!render_width || !upscaling)
      {
         render_width = width;
         render_height = height;
      }
   }
}

void rhi_view_jumps(void)
{
   upscaler_reset = true;
}

bool rhi_frame_ready(void)
{
   if (!backend || frame_open || !backend->frame_ready)
      return true;
   return backend->frame_ready();
}

bool rhi_frame_end(unsigned *width, unsigned *height)
{
   pending_flush();
   if (!frame_open)
      return false;
   batch_flush();
   frame_open = false;
   written.frames += frame_drew;
   if (!frame_drew)
   {
      /* textures went up and nothing was drawn (a level loading behind
       * its plaque): the frontend keeps the picture it has */
      backend->frame_end(NULL, false);
      return false;
   }
   if (upscaling && upscaler)
   {
      memset(&inputs, 0, sizeof(inputs));
      inputs.flags = upscaler_reset || !view_seen ? RETRO_HW_UPSCALER_RESET : 0;
      inputs.jitter_x = jitter_x;
      inputs.jitter_y = jitter_y;
      /* the motion image holds prev - now in clip units: half a target
       * a unit, y up where the backend's clip space is */
      inputs.mv_scale_x = 0.5f * (float)render_width;
      inputs.mv_scale_y = ((backend->caps & RHI_CAP_CLIP_Y_DOWN) ? 0.5f : -0.5f) * (float)render_height;
      inputs.pre_exposure = 1.0f;
      inputs.exposure_scale = 1.0f;
      inputs.frame_time_ms = frame_ms;
      backend->frame_end(&inputs, true);
      if (inputs.depth.image && inputs.motion_vectors.image)
         upscaler->set_inputs(upscaler->handle, &inputs);
      upscaler_reset = false;
      jitter_index++;
      if (!view_seen)
         view_before_valid = false;
   }
   else
      backend->frame_end(NULL, true);
   *width = render_width;
   *height = render_height;
   return true;
}

const rhi_backend_t *rhi_active(void)
{
   return backend;
}

void rhi_uninstall(void)
{
   backend = NULL;
}

bool rhi_context_ready(void)
{
   return context_ready;
}

bool rhi_context_reset(retro_environment_t env, retro_log_printf_t log)
{
   const struct retro_hw_render_upscaler_interface *iface = NULL;
   rhi_env = env;
   rhi_log = log;
   memset(textures, 0, sizeof(textures));
   memset(&written, 0, sizeof(written));
   fixed_shaders = 0;
   frame_open = false;
   frame_failed = false;
   batch_open = false;
   pending.live = false;
   upscaling = false;
   upscaler_reset = true;
   view_before_valid = false;
   upscaler = NULL;
   if (!backend || !backend->reset(env, log))
   {
      context_ready = false;
      return false;
   }
   context_ready = true;
   white_needed = true;
   if ((backend->caps & RHI_CAP_UPSCALER)
         && env(RETRO_ENVIRONMENT_GET_HW_RENDER_UPSCALER_INTERFACE, (void *)&iface)
         && iface && iface->interface_version == RETRO_HW_RENDER_UPSCALER_INTERFACE_VERSION)
      upscaler = iface;
   return true;
}

void rhi_context_destroy(void)
{
   if (context_ready && backend)
      backend->destroy();
   if (context_ready && rhi_log && written.frames)
      rhi_log(RETRO_LOG_INFO, "[%s] a frame: %u bytes of vertices and %u of indices written, %u models, %u faces and "
            "%u particles drawn from what the GPU has (%u frames)\n", backend->name,
            (unsigned)((written.vertices * sizeof(rhi_vertex_t) + written.particles * sizeof(rhi_particle_t)) / written.frames),
            (unsigned)(written.indices * 4 / written.frames), (unsigned)(written.models / written.frames),
            (unsigned)(written.fans / written.frames), (unsigned)(written.particles / written.frames),
            (unsigned)written.frames);
   fixed_shaders = 0;
   context_ready = false;
   frame_open = false;
   batch_open = false;
   upscaler = NULL;
   upscaling = false;
   memset(textures, 0, sizeof(textures));
}

const rhi_backend_t *rhi_backend_find(const char *name)
{
   static const rhi_backend_t *const all[] =
   {
#ifdef HAVE_VULKAN
      &rhi_backend_vulkan,
#endif
#ifdef HAVE_D3D11
      &rhi_backend_d3d11,
#endif
#ifdef HAVE_D3D12
      &rhi_backend_d3d12,
#endif
#ifdef HAVE_D3D9
      &rhi_backend_d3d9,
#endif
#ifdef HAVE_DEKO3D
      &rhi_backend_deko3d,
#endif
#ifdef HAVE_METAL
      &rhi_backend_metal,
#endif
      NULL
   };
   unsigned i;
   for (i = 0; all[i]; i++)
      if (!strcmp(all[i]->name, name))
         return all[i];
   return NULL;
}

const rhi_backend_t *rhi_backend_for_context(unsigned context_type)
{
   switch (context_type)
   {
      case RETRO_HW_CONTEXT_VULKAN: return rhi_backend_find("vulkan");
      case RETRO_HW_CONTEXT_D3D11:  return rhi_backend_find("d3d11");
      case RETRO_HW_CONTEXT_D3D12:  return rhi_backend_find("d3d12");
      case RETRO_HW_CONTEXT_D3D9:   return rhi_backend_find("d3d9");
#ifdef HAVE_DEKO3D
      case RETRO_HW_CONTEXT_DEKO3D: return rhi_backend_find("deko3d");
#endif
      case RETRO_HW_CONTEXT_METAL:  return rhi_backend_find("metal");
      default: break;
   }
   return NULL;
}

void rhi_install(const rhi_backend_t *b)
{
   backend = b;
   matrix_identity(projection[0]);
   matrix_identity(modelview[0]);
   projection_top = modelview_top = 0;
   mode_projection = false;
   cap_texture = true;
   cap_blend = cap_alpha_test = cap_depth_test = false;
   cap_cull = cap_scissor = cap_stencil = false;
   array_texcoord = array_color = false;
   current_color[0] = current_color[1] = current_color[2] = current_color[3] = 1.0f;
   blend_mode = RHI_BLEND_ALPHA;
   depth_mask = true;
   cull_mode = RHI_CULL_BACK;
   env_replace = false;
   depth_min = 0.0f;
   depth_max = 1.0f;
   bound = 0;
   state_dirty = true;

   qglBlendFunc = rhi_BlendFunc;
   qglTexImage2D = rhi_TexImage2D;
   qglTexParameteri = rhi_TexParameteri;
   qglBindFramebuffer = rhi_BindFramebuffer;
   qglGenerateMipmap = rhi_GenerateMipmap;
   qglTexSubImage2D = rhi_TexSubImage2D;
   qglDepthMask = rhi_DepthMask;
   qglPushMatrix = rhi_PushMatrix;
   qglRotatef = rhi_Rotatef;
   qglTranslatef = rhi_Translatef;
   qglDepthRange = rhi_DepthRange;
   qglClear = rhi_Clear;
   qglEnable = rhi_Enable;
   qglDisable = rhi_Disable;
   qglPopMatrix = rhi_PopMatrix;
   qglGetFloatv = rhi_GetFloatv;
   qglOrtho = rhi_Ortho;
   qglFrustum = rhi_Frustum;
   qglLoadMatrixf = rhi_LoadMatrixf;
   qglLoadIdentity = rhi_LoadIdentity;
   qglMatrixMode = rhi_MatrixMode;
   qglBindTexture = rhi_BindTexture;
   qglReadPixels = rhi_ReadPixels;
   qglPolygonMode = rhi_PolygonMode;
   qglVertexPointer = rhi_VertexPointer;
   qglColorPointer = rhi_ColorPointer;
   qglTexCoordPointer = rhi_TexCoordPointer;
   qglDrawElements = rhi_DrawElements;
   qglClearColor = rhi_ClearColor;
   qglCullFace = rhi_CullFace;
   qglViewport = rhi_Viewport;
   qglDeleteTextures = rhi_DeleteTextures;
   qglClearStencil = rhi_ClearStencil;
   qglColor4f = rhi_Color4f;
   qglScissor = rhi_Scissor;
   qglEnableClientState = rhi_EnableClientState;
   qglDisableClientState = rhi_DisableClientState;
   qglStencilFunc = rhi_StencilFunc;
   qglStencilOp = rhi_StencilOp;
   qglScalef = rhi_Scalef;
   qglDepthFunc = rhi_DepthFunc;
   qglTexEnvi = rhi_TexEnvi;
   qglAlphaFunc = rhi_AlphaFunc;
}
