/* The scene with OpenGL itself (Mesa, off screen): the picture the other
 * renderers are held to.
 *
 *   host_gl OUT.rgba [step] [CORE.so GAME.pak]
 *
 * With a core and its content, runs the core itself on its OpenGL
 * renderer for @step frames instead, as a frontend would: the picture
 * the core's other renderers are held to. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <GL/gl.h>
#include <GL/osmesa.h>
#include <libretro.h>
#include "../../ref_gl/qgl_table.h"
#include "scene.h"

extern void glGenerateMipmap(GLenum);
extern GLsync glFenceSync(GLenum, GLbitfield);
extern GLenum glClientWaitSync(GLsync, GLbitfield, GLuint64);
extern void glDeleteSync(GLsync);

static void RETRO_CALLCONV logger(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   if (level < RETRO_LOG_WARN && !getenv("RHITEST_VERBOSE"))
      return;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

/* A frontend shows its frames, and so the core is never far ahead of the
 * drawing. Without this the software renderer is handed hundreds, and the
 * core stands still for seconds when something waits for them all. Every
 * eighth frame is waited for, sixteen later: a fence a frame is slower. */
static void frame_shown(void)
{
   static GLsync shown[2];
   static unsigned count;
   GLsync *fence = &shown[(count >> 3) & 1];
   if (count++ & 7)
      return;
   if (*fence)
   {
      glClientWaitSync(*fence, GL_SYNC_FLUSH_COMMANDS_BIT, ~(GLuint64)0);
      glDeleteSync(*fence);
   }
   *fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
}
static void idle(void) { glFinish(); }

#define CORE_CONTEXT RETRO_HW_CONTEXT_OPENGL
#define core_log logger
#define core_frame_shown frame_shown
#include "core_host.h"

static uintptr_t RETRO_CALLCONV current_framebuffer(void) { return 0; }
static retro_proc_address_t RETRO_CALLCONV proc_address(const char *sym)
{
   return (retro_proc_address_t)OSMesaGetProcAddress(sym);
}

static bool environment(unsigned cmd, void *data)
{
   if (cmd == RETRO_ENVIRONMENT_SET_HW_RENDER)
   {
      struct retro_hw_render_callback *cb = (struct retro_hw_render_callback *)data;
      if (cb->context_type != RETRO_HW_CONTEXT_OPENGL)
         return core_environment(cmd, data);
      cb->get_current_framebuffer = current_framebuffer;
      cb->get_proc_address = proc_address;
      core_hw = *cb;
      return true;
   }
   return core_environment(cmd, data);
}

/* The core's picture: its frames are 960x544 unless an option says
 * otherwise, and none does here */
#define CORE_WIDTH 960
#define CORE_HEIGHT 544

static int core_main(int argc, char **argv)
{
   static unsigned char pixels[CORE_WIDTH * CORE_HEIGHT * 4], flipped[CORE_WIDTH * CORE_HEIGHT * 4];
   OSMesaContext ctx = OSMesaCreateContextExt(OSMESA_RGBA, 24, 8, 0, NULL);
   int y;
   (void)argc;
   if (!ctx || !OSMesaMakeCurrent(ctx, pixels, GL_UNSIGNED_BYTE, CORE_WIDTH, CORE_HEIGHT))
      return 2;
   snprintf(core_dir, sizeof(core_dir), "%s.dir", argv[1]);
   if (core_run("host_gl", argv[3], argv[4], atoi(argv[2]), environment, idle))
      return 1;
   if (core_width != CORE_WIDTH || core_height != CORE_HEIGHT)
   {
      fprintf(stderr, "host_gl: the core's frames are %ux%u\n", core_width, core_height);
      return 1;
   }
   for (y = 0; y < CORE_HEIGHT; y++)
      memcpy(flipped + y * CORE_WIDTH * 4, pixels + (CORE_HEIGHT - 1 - y) * CORE_WIDTH * 4, CORE_WIDTH * 4);
   return core_picture_check("host_gl", argv[1], flipped);
}

int main(int argc, char **argv)
{
   static unsigned char pixels[SCENE_WIDTH * SCENE_HEIGHT * 4], flipped[SCENE_WIDTH * SCENE_HEIGHT * 4];
   OSMesaContext ctx = OSMesaCreateContextExt(OSMESA_RGBA, 24, 8, 0, NULL);
   int step = argc > 2 ? atoi(argv[2]) : 0, y;
   FILE *f;
   if (argc > 4)
   {
      OSMesaDestroyContext(ctx);
      return core_main(argc, argv);
   }
   if (argc < 2 || !ctx || !OSMesaMakeCurrent(ctx, pixels, GL_UNSIGNED_BYTE, SCENE_WIDTH, SCENE_HEIGHT))
      return 2;
   qglBlendFunc = glBlendFunc; qglTexImage2D = glTexImage2D; qglTexParameteri = glTexParameteri;
   qglGenerateMipmap = glGenerateMipmap; qglTexSubImage2D = glTexSubImage2D; qglDepthMask = glDepthMask;
   qglPushMatrix = glPushMatrix; qglRotatef = glRotatef; qglTranslatef = glTranslatef; qglDepthRange = glDepthRange;
   qglClear = glClear; qglEnable = glEnable; qglDisable = glDisable; qglPopMatrix = glPopMatrix;
   qglGetFloatv = glGetFloatv; qglOrtho = glOrtho; qglFrustum = glFrustum; qglLoadMatrixf = glLoadMatrixf;
   qglLoadIdentity = glLoadIdentity; qglMatrixMode = glMatrixMode; qglBindTexture = glBindTexture;
   qglReadPixels = glReadPixels; qglPolygonMode = glPolygonMode; qglVertexPointer = glVertexPointer;
   qglColorPointer = glColorPointer; qglTexCoordPointer = glTexCoordPointer; qglDrawElements = glDrawElements;
   qglClearColor = glClearColor; qglCullFace = glCullFace; qglViewport = glViewport;
   qglDeleteTextures = glDeleteTextures; qglClearStencil = glClearStencil; qglColor4f = glColor4f;
   qglScissor = glScissor; qglEnableClientState = glEnableClientState; qglDisableClientState = glDisableClientState;
   qglStencilFunc = glStencilFunc; qglStencilOp = glStencilOp; qglScalef = glScalef; qglDepthFunc = glDepthFunc;
   qglTexEnvi = glTexEnvi; qglAlphaFunc = glAlphaFunc;
   scene_load();
   scene_draw(step);
   glFinish();
   /* (OpenGL's rows start at the bottom) */
   for (y = 0; y < SCENE_HEIGHT; y++)
      memcpy(flipped + y * SCENE_WIDTH * 4, pixels + (SCENE_HEIGHT - 1 - y) * SCENE_WIDTH * 4, SCENE_WIDTH * 4);
   f = fopen(argv[1], "wb");
   if (!f)
      return 2;
   fwrite(flipped, 1, sizeof(flipped), f);
   fclose(f);
   OSMesaDestroyContext(ctx);
   return 0;
}
