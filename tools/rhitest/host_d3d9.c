/* A frontend's side of libretro's Direct3D 9 interface, enough to run the
 * renderer and read its picture back (under wine, where there is no
 * Windows).
 *
 *   host_d3d9.exe OUT.rgba [frames] [- CORE.dll GAME.pak]
 *
 * With a core and its content, runs the core itself for @frames frames
 * instead of the scene, as a frontend would. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../ref_gl/rhi/rhi.h"
#define COBJMACROS
#define CINTERFACE
#include <libretro_d3d9.h>
#include "scene.h"

static struct retro_hw_render_interface_d3d9 iface;
static IDirect3DTexture9 *handed;
static unsigned sync_index;
static int locks;

static bool lock_context(void *handle) { (void)handle; locks++; return true; }
static void unlock_context(void *handle) { (void)handle; locks--; }
static void set_texture(void *handle, LPDIRECT3DTEXTURE9 texture) { (void)handle; handed = texture; }
static unsigned get_sync_index(void *handle) { (void)handle; return sync_index; }
static unsigned get_sync_index_mask(void *handle) { (void)handle; return 3; }
static void wait_sync_index(void *handle)
{
   (void)handle;
   if (locks)
   {
      fprintf(stderr, "host_d3d9: wait_sync_index with the device held\n");
      exit(1);
   }
}

static bool core_mode;

static void RETRO_CALLCONV logger(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   if (core_mode && level < RETRO_LOG_WARN && !getenv("RHITEST_VERBOSE"))
      return;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

static void frame_shown(void) { sync_index ^= 1; }
static void idle(void) { }

#define CORE_CONTEXT RETRO_HW_CONTEXT_D3D9
#define core_log logger
#define core_frame_shown frame_shown
#include "core_host.h"

static bool environment(unsigned cmd, void *data)
{
   if (cmd == RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE)
   {
      *(const struct retro_hw_render_interface_d3d9 **)data = &iface;
      return true;
   }
   return core_mode && core_environment(cmd, data);
}

int main(int argc, char **argv)
{
   IDirect3D9 *d3d = Direct3DCreate9(D3D_SDK_VERSION);
   IDirect3DDevice9 *device = NULL;
   IDirect3DSurface9 *surface = NULL, *copy = NULL;
   D3DPRESENT_PARAMETERS pp;
   D3DLOCKED_RECT lock;
   HWND window;
   int frames = argc > 2 ? atoi(argv[2]) : 1, step, x, y;
   int width = SCENE_WIDTH, height = SCENE_HEIGHT;
   unsigned char *picture;
   FILE *f;
   if (argc < 2)
      return 2;
   core_mode = argc > 5;
   window = CreateWindowA("STATIC", "rhitest", WS_OVERLAPPEDWINDOW, 0, 0, 640, 480, NULL, NULL, NULL, NULL);
   memset(&pp, 0, sizeof(pp));
   pp.Windowed = TRUE;
   pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
   pp.BackBufferFormat = D3DFMT_X8R8G8B8;
   pp.BackBufferWidth = 640;
   pp.BackBufferHeight = 480;
   pp.hDeviceWindow = window;
   if (!d3d || FAILED(IDirect3D9_CreateDevice(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window,
               D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &device)))
   {
      fprintf(stderr, "host_d3d9: no Direct3D 9 device\n");
      return 77;
   }
   iface.interface_type = RETRO_HW_RENDER_INTERFACE_D3D9;
   iface.interface_version = RETRO_HW_RENDER_INTERFACE_D3D9_VERSION;
   iface.device = device;
   iface.lock_context = lock_context;
   iface.unlock_context = unlock_context;
   iface.set_texture = set_texture;
   iface.get_sync_index = get_sync_index;
   iface.get_sync_index_mask = get_sync_index_mask;
   iface.wait_sync_index = wait_sync_index;

   if (core_mode)
   {
      snprintf(core_dir, sizeof(core_dir), "%s.dir", argv[1]);
      if (core_run("host_d3d9", argv[4], argv[5], frames, environment, idle) || !handed)
         return 1;
      width = (int)core_width;
      height = (int)core_height;
   }
   else
   {
      rhi_install(&rhi_backend_d3d9);
      if (!rhi_context_reset(environment, logger))
      {
         fprintf(stderr, "host_d3d9: the renderer did not start\n");
         return 1;
      }
   }
   for (step = 0; step < frames && !core_mode; step++)
   {
      unsigned w, h;
      rhi_frame_begin(SCENE_WIDTH, SCENE_HEIGHT, 1000.0f / 60.0f);
      if (step == 0)
         scene_load();
      scene_draw(step);
      if (!rhi_frame_end(&w, &h) || w != SCENE_WIDTH || h != SCENE_HEIGHT || !handed)
      {
         fprintf(stderr, "host_d3d9: frame %d handed over nothing\n", step);
         return 1;
      }
      if (locks)
      {
         fprintf(stderr, "host_d3d9: the device is still held after frame %d\n", step);
         return 1;
      }
      sync_index ^= 1;
   }
   /* frames of uploads alone, over every sync index: none is a picture,
    * and the one handed over stands */
   for (step = 0; step < 3 && !core_mode; step++)
   {
      unsigned w, h;
      rhi_frame_begin(SCENE_WIDTH, SCENE_HEIGHT, 1000.0f / 60.0f);
      scene_touch();
      if (rhi_frame_end(&w, &h))
      {
         fprintf(stderr, "host_d3d9: a frame of uploads alone was handed over as a picture\n");
         return 1;
      }
      sync_index ^= 1;
   }
   if (FAILED(IDirect3DTexture9_GetSurfaceLevel(handed, 0, &surface))
         || FAILED(IDirect3DDevice9_CreateOffscreenPlainSurface(device, width, height, D3DFMT_X8R8G8B8,
               D3DPOOL_SYSTEMMEM, &copy, NULL))
         || FAILED(IDirect3DDevice9_GetRenderTargetData(device, surface, copy))
         || FAILED(IDirect3DSurface9_LockRect(copy, &lock, NULL, D3DLOCK_READONLY)))
   {
      fprintf(stderr, "host_d3d9: the picture could not be read back\n");
      return 1;
   }
   picture = (unsigned char *)malloc((size_t)width * height * 4);
   for (y = 0; y < height; y++)
   {
      const unsigned char *row = (const unsigned char *)lock.pBits + (size_t)y * lock.Pitch;
      for (x = 0; x < width; x++)
      {
         unsigned char *rgba = picture + ((size_t)y * width + x) * 4;
         rgba[0] = row[x * 4 + 2];
         rgba[1] = row[x * 4 + 1];
         rgba[2] = row[x * 4];
         rgba[3] = 255;
      }
   }
   if (core_mode)
      return core_picture_check("host_d3d9", argv[1], picture);
   f = fopen(argv[1], "wb");
   if (!f)
      return 2;
   fwrite(picture, 1, (size_t)width * height * 4, f);
   fclose(f);
   IDirect3DSurface9_UnlockRect(copy);
   IDirect3DSurface9_Release(copy);
   IDirect3DSurface9_Release(surface);
   rhi_context_destroy();
   return 0;
}
