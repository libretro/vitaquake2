/* A frontend's side of libretro's Direct3D 12 interface, enough to run the
 * renderer and read its picture back (under wine, where there is no
 * Windows).
 *
 *   host_d3d12.exe OUT.rgba [frames] [v1|v2|upscaler] [CORE.dll GAME.pak]
 *
 * "v1": the first version of the interface. "upscaler": a temporal
 * upscaler asks for frames, and the motion vectors of the last frame are
 * checked by carrying the frame before along them. With a core and its
 * content, runs the core itself for @frames frames instead of the scene,
 * as a frontend would. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../ref_gl/rhi/rhi.h"
#define COBJMACROS
#define CINTERFACE
#include <libretro_d3d12.h>
#include "scene.h"
#include "motion_check.h"

static struct retro_hw_render_interface_d3d12 iface;
static ID3D12Device *device;
static ID3D12CommandQueue *queue;
static ID3D12Resource *handed;
static ID3D12Fence *handed_fence;
static UINT64 handed_value;
static unsigned sync_index;
static struct retro_hw_upscaler_inputs last_inputs;
static bool have_inputs, want_upscaler, core_mode;
/* the size frames are read back at, and the one the upscaler asks for */
static unsigned frame_width = SCENE_WIDTH, frame_height = SCENE_HEIGHT;
static unsigned ask_width = SCENE_WIDTH, ask_height = SCENE_HEIGHT;

static void queue_wait(void)
{
   ID3D12Fence *fence = NULL;
   HANDLE event = CreateEventA(NULL, FALSE, FALSE, NULL);
   ID3D12Device_CreateFence(device, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence);
   ID3D12CommandQueue_Signal(queue, fence, 1);
   ID3D12Fence_SetEventOnCompletion(fence, 1, event);
   WaitForSingleObject(event, INFINITE);
   ID3D12Fence_Release(fence);
   CloseHandle(event);
}

static void set_texture(void *handle, ID3D12Resource *texture, DXGI_FORMAT format)
{
   (void)handle; (void)format;
   handed = texture;
}
static unsigned get_sync_index(void *handle) { (void)handle; return sync_index; }
static unsigned get_sync_index_mask(void *handle) { (void)handle; return 7; }
/* RHITEST_SKIP=n: the frontend fast-forwarding. It shows one frame in
 * n + 1; over the rest its sync index stays put and it has no frame of
 * its own to wait for. */
static unsigned skip_frames, skip_count;
static void wait_sync_index(void *handle) { (void)handle; if (!skip_frames) queue_wait(); }
static void set_texture_fenced(void *handle, ID3D12Resource *texture, DXGI_FORMAT format, ID3D12Fence *fence, UINT64 value)
{
   (void)handle; (void)format;
   handed = texture;
   handed_fence = fence;
   handed_value = value;
}

static bool upscaler_get_request(void *handle, struct retro_hw_upscaler_request *request)
{
   (void)handle;
   memset(request, 0, sizeof(*request));
   request->output_width = ask_width * 2;
   request->output_height = ask_height * 2;
   request->render_width = request->min_render_width = request->max_render_width = ask_width;
   request->render_height = request->min_render_height = request->max_render_height = ask_height;
   return true;
}
static void upscaler_set_inputs(void *handle, const struct retro_hw_upscaler_inputs *inputs)
{
   (void)handle;
   last_inputs = *inputs;
   have_inputs = true;
}
static const struct retro_hw_render_upscaler_interface upscaler =
{
   RETRO_HW_RENDER_UPSCALER_INTERFACE_VERSION, NULL, upscaler_get_request, upscaler_set_inputs
};

static void RETRO_CALLCONV logger(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   if (core_mode && level < RETRO_LOG_WARN && !getenv("RHITEST_VERBOSE"))
      return;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

static void frame_shown(void);

#define CORE_CONTEXT RETRO_HW_CONTEXT_D3D12
#define core_log logger
#define core_frame_shown frame_shown
static void run_done(void);
#define core_run_done run_done
#include "core_host.h"

/* A frame's time passes: the GPU has done its work by the next frame
 * the frontend shows (one in n + 1 when it skips). */
static void run_done(void)
{
   if (skip_frames && core_runs % (skip_frames + 1))
      return;
   queue_wait();
}

static void frame_shown(void)
{
   frame_width = core_width;
   frame_height = core_height;
   if (skip_frames && ++skip_count % (skip_frames + 1))
      return;
   sync_index = (sync_index + 1) % 3;
}

static bool environment(unsigned cmd, void *data)
{
   if (cmd == RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE)
   {
      *(const struct retro_hw_render_interface_d3d12 **)data = &iface;
      return true;
   }
   if (cmd == RETRO_ENVIRONMENT_GET_HW_RENDER_UPSCALER_INTERFACE && want_upscaler)
   {
      *(const struct retro_hw_render_upscaler_interface **)data = &upscaler;
      return true;
   }
   return core_mode && core_environment(cmd, data);
}

/* @texture's pixels, tightly packed; it is in @state and left in it */
static void *read_back(ID3D12Resource *texture, DXGI_FORMAT format, D3D12_RESOURCE_STATES state, unsigned bytes_per_pixel)
{
   D3D12_HEAP_PROPERTIES props;
   D3D12_RESOURCE_DESC desc;
   D3D12_TEXTURE_COPY_LOCATION dst, src;
   D3D12_RESOURCE_BARRIER barrier;
   ID3D12Resource *buffer = NULL;
   ID3D12CommandAllocator *allocator = NULL;
   ID3D12GraphicsCommandList *cmd = NULL;
   ID3D12CommandList *list;
   unsigned pitch = (frame_width * bytes_per_pixel + 255u) & ~255u, y;
   unsigned char *mapped, *copy;
   memset(&props, 0, sizeof(props));
   props.Type = D3D12_HEAP_TYPE_READBACK;
   memset(&desc, 0, sizeof(desc));
   desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   desc.Width = (UINT64)pitch * frame_height;
   desc.Height = 1;
   desc.DepthOrArraySize = 1;
   desc.MipLevels = 1;
   desc.SampleDesc.Count = 1;
   desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   if (FAILED(ID3D12Device_CreateCommittedResource(device, &props, D3D12_HEAP_FLAG_NONE, &desc,
               D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void **)&buffer)))
      return NULL;
   ID3D12Device_CreateCommandAllocator(device, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&allocator);
   ID3D12Device_CreateCommandList(device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, NULL, &IID_ID3D12GraphicsCommandList, (void **)&cmd);
   memset(&barrier, 0, sizeof(barrier));
   barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   barrier.Transition.pResource = texture;
   barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   barrier.Transition.StateBefore = state;
   barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
   if (state != D3D12_RESOURCE_STATE_COPY_SOURCE)
      ID3D12GraphicsCommandList_ResourceBarrier(cmd, 1, &barrier);
   memset(&src, 0, sizeof(src));
   src.pResource = texture;
   src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   memset(&dst, 0, sizeof(dst));
   dst.pResource = buffer;
   dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
   dst.PlacedFootprint.Footprint.Format = format;
   dst.PlacedFootprint.Footprint.Width = frame_width;
   dst.PlacedFootprint.Footprint.Height = frame_height;
   dst.PlacedFootprint.Footprint.Depth = 1;
   dst.PlacedFootprint.Footprint.RowPitch = pitch;
   ID3D12GraphicsCommandList_CopyTextureRegion(cmd, &dst, 0, 0, 0, &src, NULL);
   barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
   barrier.Transition.StateAfter = state;
   if (state != D3D12_RESOURCE_STATE_COPY_SOURCE)
      ID3D12GraphicsCommandList_ResourceBarrier(cmd, 1, &barrier);
   ID3D12GraphicsCommandList_Close(cmd);
   list = (ID3D12CommandList *)cmd;
   ID3D12CommandQueue_ExecuteCommandLists(queue, 1, &list);
   queue_wait();
   if (FAILED(ID3D12Resource_Map(buffer, 0, NULL, (void **)&mapped)))
      return NULL;
   copy = (unsigned char *)malloc((size_t)frame_width * frame_height * bytes_per_pixel);
   for (y = 0; y < frame_height; y++)
      memcpy(copy + (size_t)y * frame_width * bytes_per_pixel, mapped + (size_t)y * pitch, (size_t)frame_width * bytes_per_pixel);
   ID3D12Resource_Unmap(buffer, 0, NULL);
   ID3D12GraphicsCommandList_Release(cmd);
   ID3D12CommandAllocator_Release(allocator);
   ID3D12Resource_Release(buffer);
   return copy;
}

int main(int argc, char **argv)
{
   D3D12_COMMAND_QUEUE_DESC qd;
   int frames = argc > 2 ? atoi(argv[2]) : 1, step, fails = 0;
   bool v1 = argc > 3 && !strcmp(argv[3], "v1");
   unsigned char *picture, *before = NULL;
   FILE *f;
   if (argc < 2)
      return 2;
   want_upscaler = argc > 3 && !strcmp(argv[3], "upscaler");
   core_mode = argc > 5;
   if (core_mode)
   {
      /* a size no option of the core's has: its frames are this size
       * only if it draws for the upscaler */
      ask_width = 600;
      ask_height = 340;
      snprintf(core_dir, sizeof(core_dir), "%s.dir", argv[1]);
   }
   if (FAILED(D3D12CreateDevice(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&device)))
   {
      fprintf(stderr, "host_d3d12: no Direct3D 12 device\n");
      return 77;
   }
   memset(&qd, 0, sizeof(qd));
   qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
   if (FAILED(ID3D12Device_CreateCommandQueue(device, &qd, &IID_ID3D12CommandQueue, (void **)&queue)))
      return 77;
   iface.interface_type = RETRO_HW_RENDER_INTERFACE_D3D12;
   iface.interface_version = v1 ? RETRO_HW_RENDER_INTERFACE_D3D12_VERSION : RETRO_HW_RENDER_INTERFACE_D3D12_VERSION_2;
   iface.device = device;
   iface.queue = queue;
   iface.required_state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
   iface.set_texture = set_texture;
   if (!v1)
   {
      skip_frames = getenv("RHITEST_SKIP") ? (unsigned)atoi(getenv("RHITEST_SKIP")) : 0;
      iface.get_sync_index = get_sync_index;
      iface.get_sync_index_mask = get_sync_index_mask;
      iface.wait_sync_index = wait_sync_index;
      iface.set_texture_fenced = set_texture_fenced;
   }
   if (core_mode)
   {
      if (core_run("host_d3d12", argv[4], argv[5], frames, environment, queue_wait) || !handed)
         return 1;
      picture = (unsigned char *)read_back(handed, DXGI_FORMAT_R8G8B8A8_UNORM, iface.required_state, 4);
      if (!picture)
         return 1;
      fails += core_picture_check("host_d3d12", argv[1], picture);
      if (want_upscaler && (!have_inputs || frame_width != ask_width || frame_height != ask_height
               || last_inputs.depth.width != ask_width || last_inputs.motion_vectors.height != ask_height))
      {
         fprintf(stderr, "host_d3d12: the core did not draw for the upscaler\n");
         fails++;
      }
      if (want_upscaler != core_resolution_hidden)
      {
         fprintf(stderr, "host_d3d12: the resolution option is %s\n", core_resolution_hidden ? "hidden with no upscaler" : "shown under the upscaler");
         fails++;
      }
      return fails ? 1 : 0;
   }
   rhi_install(&rhi_backend_d3d12);
   if (!rhi_context_reset(environment, logger))
   {
      fprintf(stderr, "host_d3d12: the renderer did not start\n");
      return 1;
   }
   for (step = 0; step < frames; step++)
   {
      unsigned w, h;
      if (step == frames - 1 && frames > 1 && want_upscaler)
         before = (unsigned char *)read_back(handed, DXGI_FORMAT_R8G8B8A8_UNORM, iface.required_state, 4);
      rhi_frame_begin(SCENE_WIDTH, SCENE_HEIGHT, 1000.0f / 60.0f);
      if (step == 0)
         scene_load();
      scene_draw(step);
      if (!rhi_frame_end(&w, &h) || w != SCENE_WIDTH || h != SCENE_HEIGHT || !handed)
      {
         fprintf(stderr, "host_d3d12: frame %d handed over nothing\n", step);
         return 1;
      }
      if (!v1 && (!handed_fence || !handed_value))
      {
         fprintf(stderr, "host_d3d12: frame %d came without a fence\n", step);
         return 1;
      }
      sync_index = (sync_index + 1) % 3;
   }
   /* frames of uploads alone, over every sync index: none is a picture,
    * and the one handed over stands */
   for (step = 0; step < 3; step++)
   {
      unsigned w, h;
      rhi_frame_begin(SCENE_WIDTH, SCENE_HEIGHT, 1000.0f / 60.0f);
      scene_touch();
      if (rhi_frame_end(&w, &h))
      {
         fprintf(stderr, "host_d3d12: a frame of uploads alone was handed over as a picture\n");
         return 1;
      }
      sync_index = (sync_index + 1) % 3;
   }
   picture = (unsigned char *)read_back(handed, DXGI_FORMAT_R8G8B8A8_UNORM, iface.required_state, 4);
   if (!picture)
      return 1;
   f = fopen(argv[1], "wb");
   if (!f)
      return 2;
   fwrite(picture, 1, (size_t)SCENE_WIDTH * SCENE_HEIGHT * 4, f);
   fclose(f);
   if (want_upscaler)
   {
      if (!have_inputs || !last_inputs.motion_vectors.image || !last_inputs.depth.image)
      {
         fprintf(stderr, "host_d3d12: the upscaler got no inputs\n");
         fails++;
      }
      else if (before)
      {
         unsigned short *motion = (unsigned short *)read_back((ID3D12Resource *)(uintptr_t)last_inputs.motion_vectors.image,
               (DXGI_FORMAT)last_inputs.motion_vectors.format, (D3D12_RESOURCE_STATES)last_inputs.motion_vectors.state, 4);
         float *depth = (float *)read_back((ID3D12Resource *)(uintptr_t)last_inputs.depth.image,
               (DXGI_FORMAT)last_inputs.depth.format, (D3D12_RESOURCE_STATES)last_inputs.depth.state, 4);
         if (!motion || !depth)
            fails++;
         else
         {
            /* the depth's picture: far where nothing is, nearer on the floor */
            float sky = depth[10 * SCENE_WIDTH + 10], floor_depth = depth[230 * SCENE_WIDTH + 100];
            printf("depth: %.4f where nothing is, %.4f on the floor\n", sky, floor_depth);
            if (sky != 1.0f || floor_depth <= 0.0f || floor_depth >= 1.0f)
            {
               fprintf(stderr, "host_d3d12: the depth handed to the upscaler is not the scene's\n");
               fails++;
            }
            fails += motion_check("host_d3d12", picture, before, motion, last_inputs.mv_scale_x, last_inputs.mv_scale_y);
         }
      }
   }
   rhi_context_destroy();
   return fails ? 1 : 0;
}
