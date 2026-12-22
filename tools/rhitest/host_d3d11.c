/* A frontend's side of libretro's Direct3D 11 interface, enough to run the
 * renderer and read its picture back (under wine, where there is no
 * Windows).
 *
 *   host_d3d11.exe OUT.rgba [frames] [v1|v2] [CORE.dll GAME.pak]
 *
 * "v1": the first version of the interface, the frame left bound at the
 * pixel shader's slot 0. With a core and its content, runs the core
 * itself for @frames frames instead of the scene, as a frontend would. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../ref_gl/rhi/rhi.h"
#define COBJMACROS
#define CINTERFACE
#include <libretro_d3d11.h>
#include "scene.h"

static struct retro_hw_render_interface_d3d11 iface;
static ID3D11Texture2D *handed;
static unsigned sync_index;
static int locks;

static bool lock_context(void *handle) { (void)handle; locks++; return true; }
static void unlock_context(void *handle) { (void)handle; locks--; }
static void set_texture(void *handle, ID3D11Texture2D *texture) { (void)handle; handed = texture; }
static unsigned get_sync_index(void *handle) { (void)handle; return sync_index; }
static unsigned get_sync_index_mask(void *handle) { (void)handle; return 3; }
static void wait_sync_index(void *handle) { (void)handle; }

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

#define CORE_CONTEXT RETRO_HW_CONTEXT_D3D11
#define core_log logger
#define core_frame_shown frame_shown
#include "core_host.h"

static bool environment(unsigned cmd, void *data)
{
   if (cmd == RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE)
   {
      *(const struct retro_hw_render_interface_d3d11 **)data = &iface;
      return true;
   }
   return core_mode && core_environment(cmd, data);
}

int main(int argc, char **argv)
{
   static const D3D_FEATURE_LEVEL levels[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
   D3D_FEATURE_LEVEL level;
   ID3D11Device *device = NULL;
   ID3D11DeviceContext *context = NULL;
   ID3D11Texture2D *staging = NULL;
   ID3D11Resource *source = NULL;
   D3D11_TEXTURE2D_DESC desc;
   D3D11_MAPPED_SUBRESOURCE map;
   int frames = argc > 2 ? atoi(argv[2]) : 1, step, y;
   bool v1 = argc > 3 && !strcmp(argv[3], "v1");
   unsigned width = SCENE_WIDTH, height = SCENE_HEIGHT;
   FILE *f;
   if (argc < 2)
      return 2;
   core_mode = argc > 5;
   if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, levels, 2, D3D11_SDK_VERSION, &device, &level, &context)))
   {
      fprintf(stderr, "host_d3d11: no Direct3D 11 device\n");
      return 77;
   }
   iface.interface_type = RETRO_HW_RENDER_INTERFACE_D3D11;
   iface.interface_version = v1 ? RETRO_HW_RENDER_INTERFACE_D3D11_VERSION : RETRO_HW_RENDER_INTERFACE_D3D11_VERSION_2;
   iface.device = device;
   iface.context = context;
   iface.featureLevel = level;
   iface.lock_context = lock_context;
   iface.unlock_context = unlock_context;
   iface.set_texture = set_texture;
   iface.get_sync_index = get_sync_index;
   iface.get_sync_index_mask = get_sync_index_mask;
   iface.wait_sync_index = wait_sync_index;

   if (core_mode)
   {
      snprintf(core_dir, sizeof(core_dir), "%s.dir", argv[1]);
      if (core_run("host_d3d11", argv[4], argv[5], frames, environment, idle))
         return 1;
      width = core_width;
      height = core_height;
   }
   else
   {
      rhi_install(&rhi_backend_d3d11);
      if (!rhi_context_reset(environment, logger))
      {
         fprintf(stderr, "host_d3d11: the renderer did not start\n");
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
      if (!rhi_frame_end(&w, &h) || w != SCENE_WIDTH || h != SCENE_HEIGHT)
      {
         fprintf(stderr, "host_d3d11: frame %d handed over nothing\n", step);
         return 1;
      }
      if (locks)
      {
         fprintf(stderr, "host_d3d11: the context is still held after frame %d\n", step);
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
         fprintf(stderr, "host_d3d11: a frame of uploads alone was handed over as a picture\n");
         return 1;
      }
      sync_index ^= 1;
   }
   if (v1)
   {
      ID3D11ShaderResourceView *view = NULL;
      ID3D11DeviceContext_PSGetShaderResources(context, 0, 1, &view);
      if (view)
         ID3D11ShaderResourceView_GetResource(view, &source);
   }
   else
      source = (ID3D11Resource *)handed;
   if (!source)
   {
      fprintf(stderr, "host_d3d11: no frame was handed over\n");
      return 1;
   }
   ID3D11Texture2D_GetDesc((ID3D11Texture2D *)source, &desc);
   desc.Usage = D3D11_USAGE_STAGING;
   desc.BindFlags = 0;
   desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   if (FAILED(ID3D11Device_CreateTexture2D(device, &desc, NULL, &staging)))
      return 1;
   ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)staging, source);
   if (FAILED(ID3D11DeviceContext_Map(context, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &map)))
      return 1;
   if (core_mode)
   {
      unsigned char *picture = (unsigned char *)malloc((size_t)width * height * 4);
      for (y = 0; y < (int)height; y++)
         memcpy(picture + (size_t)y * width * 4, (const unsigned char *)map.pData + (size_t)y * map.RowPitch, (size_t)width * 4);
      return core_picture_check("host_d3d11", argv[1], picture);
   }
   f = fopen(argv[1], "wb");
   if (!f)
      return 2;
   for (y = 0; y < SCENE_HEIGHT; y++)
      fwrite((const unsigned char *)map.pData + (size_t)y * map.RowPitch, 1, SCENE_WIDTH * 4, f);
   fclose(f);
   ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)staging, 0);
   rhi_context_destroy();
   return 0;
}
