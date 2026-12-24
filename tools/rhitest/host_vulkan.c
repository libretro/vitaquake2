/* A frontend's side of libretro's Vulkan interface, enough to run the
 * renderer off screen (lavapipe will do) and read its picture back.
 *
 *   host_vulkan OUT.rgba [frames] [upscaler|plain] [CORE.so GAME.pak]
 *
 * Draws the scene for @frames steps and writes the last picture. With
 * "upscaler" a temporal upscaler asks for frames: the motion vectors of
 * the last frame are checked by carrying the frame before along them.
 * With a core and its content, runs the core itself for @frames frames
 * instead of the scene, as a frontend would, and expects a picture.
 * Fails on any message from the validation layer (RHITEST_VALIDATE=1). */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dlfcn.h>

#define VK_NO_PROTOTYPES
#include <libretro_vulkan.h>

#include "../../ref_gl/rhi/rhi.h"
#include "scene.h"
#define MOTION_POSES
#include "motion_check.h"

#define SYNC_COUNT 3

static void *lib;
static PFN_vkGetInstanceProcAddr gipa;
static PFN_vkGetDeviceProcAddr gdpa;
static VkInstance instance;
static VkPhysicalDevice gpu;
static VkDevice device;
static VkQueue queue;
static uint32_t family;
static unsigned sync_index;
static struct retro_vulkan_image last_image;
static struct retro_hw_upscaler_inputs last_inputs;
static bool have_inputs;
static bool want_upscaler;
static unsigned validation_messages;
/* the size frames are read back at, and the one the upscaler asks for */
static unsigned frame_width = SCENE_WIDTH, frame_height = SCENE_HEIGHT;
static unsigned ask_width = SCENE_WIDTH, ask_height = SCENE_HEIGHT;
/* the core is run, not the scene */
static bool core_mode;

#define I(name) ((PFN_vk##name)gipa(instance, "vk" #name))
#define D(name) ((PFN_vk##name)gdpa(device, "vk" #name))

static VKAPI_ATTR VkBool32 VKAPI_CALL on_message(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
      VkDebugUtilsMessageTypeFlagsEXT types, const VkDebugUtilsMessengerCallbackDataEXT *data, void *user)
{
   (void)types; (void)user;
   if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
   {
      validation_messages++;
      fprintf(stderr, "validation: %s\n", data->pMessage);
   }
   return VK_FALSE;
}

static void set_image(void *handle, const struct retro_vulkan_image *image, uint32_t num, const VkSemaphore *sems, uint32_t src)
{
   (void)handle; (void)num; (void)sems; (void)src;
   last_image = *image;
}
static uint32_t get_sync_index(void *handle) { (void)handle; return sync_index; }
static uint32_t get_sync_index_mask(void *handle) { (void)handle; return (1u << SYNC_COUNT) - 1; }
static void set_command_buffers(void *handle, uint32_t n, const VkCommandBuffer *cmd) { (void)handle; (void)n; (void)cmd; }
/* (nothing, as in RetroArch: its wait is at its own swap) */
static void wait_sync_index(void *handle) { (void)handle; }
static void lock_queue(void *handle) { (void)handle; }
static void unlock_queue(void *handle) { (void)handle; }
static void set_signal_semaphore(void *handle, VkSemaphore s) { (void)handle; (void)s; }

static struct retro_hw_render_interface_vulkan iface;

/* RHITEST_SKIP=n: the frontend fast-forwarding. It shows one frame in
 * n + 1 and its sync index stays put over the rest; nothing the core
 * submits meanwhile runs - a GPU that is behind - until the core waits
 * for it or the frontend shows a frame. Command buffers begun again
 * with their last submission still out are counted. */
#define HELD_MAX 64
static unsigned skip_frames, skip_count, held_count, owned_count, held_violations, held_most;
static struct { VkCommandBuffer cmd; VkFence fence; } held[HELD_MAX];
static struct { VkCommandBuffer cmd; VkCommandPool pool; } owned[HELD_MAX];

/* RHITEST_STALL=from:to: over those runs the GPU does nothing at all -
 * every submission is held - and a core that waits for it then has
 * stopped: its frame is late and so is its sound. Waits are counted
 * (and let through, or the run would never end). */
static unsigned core_runs;
static unsigned stall_from, stall_to, stall_waits;
static int stalled(void) { return stall_to && core_runs >= stall_from && core_runs < stall_to; }

static void held_release(void)
{
   unsigned i;
   for (i = 0; i < held_count; i++)
   {
      VkSubmitInfo submit;
      memset(&submit, 0, sizeof(submit));
      submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      submit.commandBufferCount = 1;
      submit.pCommandBuffers = &held[i].cmd;
      D(QueueSubmit)(queue, 1, &submit, held[i].fence);
   }
   held_count = 0;
}
static VKAPI_ATTR VkResult VKAPI_CALL h_AllocateCommandBuffers(VkDevice d, const VkCommandBufferAllocateInfo *info, VkCommandBuffer *out)
{
   VkResult r = D(AllocateCommandBuffers)(d, info, out);
   unsigned i;
   for (i = 0; r == VK_SUCCESS && i < info->commandBufferCount && owned_count < HELD_MAX; i++)
   {
      owned[owned_count].cmd = out[i];
      owned[owned_count++].pool = info->commandPool;
   }
   return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL h_QueueSubmit(VkQueue q, uint32_t count, const VkSubmitInfo *submits, VkFence fence)
{
   uint32_t i, j;
   /* (RHITEST_NODRAW: nothing is drawn, for a profile of the core's own
    * share of a frame where the "GPU" is the same processor) */
   if (getenv("RHITEST_NODRAW") && count == 1)
   {
      VkSubmitInfo none = submits[0];
      none.commandBufferCount = 0;
      return D(QueueSubmit)(q, 1, &none, fence);
   }
   if (!skip_frames && !stalled())
   {
      held_release();
      return D(QueueSubmit)(q, count, submits, fence);
   }
   for (i = 0; i < count; i++)
      for (j = 0; j < submits[i].commandBufferCount && held_count < HELD_MAX; j++)
      {
         held[held_count].cmd = submits[i].pCommandBuffers[j];
         held[held_count++].fence = i + 1 == count && j + 1 == submits[i].commandBufferCount ? fence : VK_NULL_HANDLE;
      }
   if (held_count > held_most)
      held_most = held_count;
   return VK_SUCCESS;
}
static VKAPI_ATTR VkResult VKAPI_CALL h_GetFenceStatus(VkDevice d, VkFence fence)
{
   unsigned i;
   if (!skip_frames && !stalled())
      held_release();
   for (i = 0; i < held_count; i++)
      if (held[i].fence == fence)
         return VK_NOT_READY;
   return D(GetFenceStatus)(d, fence);
}
static VKAPI_ATTR VkResult VKAPI_CALL h_WaitForFences(VkDevice d, uint32_t count, const VkFence *fences, VkBool32 all, uint64_t timeout)
{
   if (stalled())
      stall_waits++;
   held_release();
   return D(WaitForFences)(d, count, fences, all, timeout);
}
/* Copies into textures, counted: RHITEST_UPLOADS=n fails a run that
 * makes more - a level's textures going up twice, say. */
static unsigned long upload_count;
static VKAPI_ATTR void VKAPI_CALL h_CmdCopyBufferToImage(VkCommandBuffer cmd, VkBuffer src, VkImage dst,
      VkImageLayout layout, uint32_t count, const VkBufferImageCopy *regions)
{
   upload_count += count;
   D(CmdCopyBufferToImage)(cmd, src, dst, layout, count, regions);
}
/* Allocations of device memory, counted: RHITEST_MEMORY=n fails a run
 * that makes more - one for every texture, say. */
static unsigned long memory_count;
static VKAPI_ATTR VkResult VKAPI_CALL h_AllocateMemory(VkDevice d, const VkMemoryAllocateInfo *info,
      const VkAllocationCallbacks *cb, VkDeviceMemory *out)
{
   memory_count++;
   return D(AllocateMemory)(d, info, cb, out);
}
static VKAPI_ATTR VkResult VKAPI_CALL h_DeviceWaitIdle(VkDevice d)
{
   held_release();
   return D(DeviceWaitIdle)(d);
}
static VKAPI_ATTR VkResult VKAPI_CALL h_ResetCommandPool(VkDevice d, VkCommandPool pool, VkCommandPoolResetFlags flags)
{
   unsigned i, j;
   for (i = 0; i < held_count; i++)
      for (j = 0; j < owned_count; j++)
         if (owned[j].cmd == held[i].cmd && owned[j].pool == pool)
            held_violations++;
   return D(ResetCommandPool)(d, pool, flags);
}
static VKAPI_ATTR VkResult VKAPI_CALL h_BeginCommandBuffer(VkCommandBuffer cmd, const VkCommandBufferBeginInfo *info)
{
   unsigned i;
   for (i = 0; i < held_count; i++)
      if (held[i].cmd == cmd)
         held_violations++;
   return D(BeginCommandBuffer)(cmd, info);
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL host_gdpa(VkDevice d, const char *name)
{
#define H(n) if (!strcmp(name, "vk" #n)) return (PFN_vkVoidFunction)h_##n;
   H(AllocateCommandBuffers) H(QueueSubmit) H(GetFenceStatus) H(WaitForFences)
   H(DeviceWaitIdle) H(ResetCommandPool) H(BeginCommandBuffer) H(CmdCopyBufferToImage)
   H(AllocateMemory)
#undef H
   return gdpa(d, name);
}

static bool upscaler_get_request(void *handle, struct retro_hw_upscaler_request *request)
{
   (void)handle;
   memset(request, 0, sizeof(*request));
   request->output_width = ask_width * 2;
   request->output_height = ask_height * 2;
   request->render_width = ask_width;
   request->render_height = ask_height;
   request->min_render_width = request->max_render_width = ask_width;
   request->min_render_height = request->max_render_height = ask_height;
   request->mip_bias = 0.0f;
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

static void RETRO_CALLCONV logger(enum retro_log_level level, const char *fmt, ...);
static void frame_shown(void);

#define CORE_CONTEXT RETRO_HW_CONTEXT_VULKAN
#define core_log logger
#define core_frame_shown frame_shown
static void run_done(void);
#define core_run_done run_done
#include "core_host.h"

static void frame_shown(void)
{
   frame_width = core_width;
   frame_height = core_height;
   if (skip_frames && ++skip_count % (skip_frames + 1))
      return;
   if (stalled())
      return;
   held_release();
   sync_index = (sync_index + 1) % SYNC_COUNT;
}

/* RHITEST_POSED: a core drawing for an upscaler, whose models are followed
 * from the last frame but one to the last by their motion vectors */
static unsigned posed_from;
static unsigned char *posed_before;
static float posed_jitter[2];
static void *read_back(VkImage image, VkImageLayout layout, VkImageAspectFlags aspect, unsigned bytes_per_pixel);

/* A frame's time passes: at a frontend that shows every frame the GPU
 * has done its work by the next - a core that draws only what the GPU
 * has room for would otherwise outrun the software one here; one that
 * skips shows a frame in n + 1, and a stalled GPU does nothing. */
static void run_done(void)
{
   if (stalled())
      return;
   if (skip_frames && core_runs % (skip_frames + 1))
      return;
   held_release();
   D(QueueWaitIdle)(queue);
   if (posed_from && core_runs == posed_from)
   {
      posed_jitter[0] = last_inputs.jitter_x;
      posed_jitter[1] = last_inputs.jitter_y;
      posed_before = (unsigned char *)read_back(last_image.create_info.image, last_image.image_layout, VK_IMAGE_ASPECT_COLOR_BIT, 4);
   }
}

static void queue_idle(void)
{
   held_release();
   D(QueueWaitIdle)(queue);
}

static bool environment(unsigned cmd, void *data)
{
   if (cmd == RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE)
   {
      *(const struct retro_hw_render_interface_vulkan **)data = &iface;
      return true;
   }
   if (cmd == RETRO_ENVIRONMENT_GET_HW_RENDER_UPSCALER_INTERFACE && want_upscaler)
   {
      *(const struct retro_hw_render_upscaler_interface **)data = &upscaler;
      return true;
   }
   return core_mode && core_environment(cmd, data);
}

static void RETRO_CALLCONV logger(enum retro_log_level level, const char *fmt, ...)
{
   va_list ap;
   if (level < RETRO_LOG_WARN && !getenv("RHITEST_VERBOSE"))
      return;
   va_start(ap, fmt);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}

/* @image's first level, as tightly packed bytes */
static void *read_back(VkImage image, VkImageLayout layout, VkImageAspectFlags aspect, unsigned bytes_per_pixel)
{
   VkBufferCreateInfo bi;
   VkMemoryRequirements req;
   VkMemoryAllocateInfo ai;
   VkPhysicalDeviceMemoryProperties props;
   VkCommandPoolCreateInfo pi;
   VkCommandBufferAllocateInfo ci;
   VkCommandBufferBeginInfo begin;
   VkImageMemoryBarrier barrier;
   VkBufferImageCopy region;
   VkSubmitInfo submit;
   VkBuffer buffer;
   VkDeviceMemory memory;
   VkCommandPool pool;
   VkCommandBuffer cmd;
   void *mapped, *copy;
   size_t size = (size_t)frame_width * frame_height * bytes_per_pixel;
   unsigned i;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   bi.size = size;
   bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
   D(CreateBuffer)(device, &bi, NULL, &buffer);
   D(GetBufferMemoryRequirements)(device, buffer, &req);
   I(GetPhysicalDeviceMemoryProperties)(gpu, &props);
   memset(&ai, 0, sizeof(ai));
   ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   ai.allocationSize = req.size;
   for (i = 0; i < props.memoryTypeCount; i++)
      if ((req.memoryTypeBits & (1u << i)) && (props.memoryTypes[i].propertyFlags
               & (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
            == (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
         break;
   ai.memoryTypeIndex = i;
   D(AllocateMemory)(device, &ai, NULL, &memory);
   D(BindBufferMemory)(device, buffer, memory, 0);
   memset(&pi, 0, sizeof(pi));
   pi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
   pi.queueFamilyIndex = family;
   D(CreateCommandPool)(device, &pi, NULL, &pool);
   memset(&ci, 0, sizeof(ci));
   ci.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   ci.commandPool = pool;
   ci.commandBufferCount = 1;
   D(AllocateCommandBuffers)(device, &ci, &cmd);
   memset(&begin, 0, sizeof(begin));
   begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   D(BeginCommandBuffer)(cmd, &begin);
   memset(&barrier, 0, sizeof(barrier));
   barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
   barrier.oldLayout = layout;
   barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   barrier.image = image;
   barrier.subresourceRange.aspectMask = aspect;
   barrier.subresourceRange.levelCount = 1;
   barrier.subresourceRange.layerCount = 1;
   barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
   D(CmdPipelineBarrier)(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &barrier);
   memset(&region, 0, sizeof(region));
   region.imageSubresource.aspectMask = aspect;
   region.imageSubresource.layerCount = 1;
   region.imageExtent.width = frame_width;
   region.imageExtent.height = frame_height;
   region.imageExtent.depth = 1;
   D(CmdCopyImageToBuffer)(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);
   barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   barrier.newLayout = layout;
   barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
   barrier.dstAccessMask = 0;
   D(CmdPipelineBarrier)(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &barrier);
   D(EndCommandBuffer)(cmd);
   memset(&submit, 0, sizeof(submit));
   submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   submit.commandBufferCount = 1;
   submit.pCommandBuffers = &cmd;
   D(QueueSubmit)(queue, 1, &submit, VK_NULL_HANDLE);
   D(QueueWaitIdle)(queue);
   D(MapMemory)(device, memory, 0, VK_WHOLE_SIZE, 0, &mapped);
   copy = malloc(size);
   memcpy(copy, mapped, size);
   D(DestroyCommandPool)(device, pool, NULL);
   D(DestroyBuffer)(device, buffer, NULL);
   D(FreeMemory)(device, memory, NULL);
   return copy;
}

int main(int argc, char **argv)
{
   static const char *layers[1] = { "VK_LAYER_KHRONOS_validation" };
   static const char *extensions[1] = { VK_EXT_DEBUG_UTILS_EXTENSION_NAME };
   VkApplicationInfo app;
   VkInstanceCreateInfo ici;
   VkDeviceCreateInfo dci;
   VkDeviceQueueCreateInfo qci;
   VkQueueFamilyProperties families[16];
   VkDebugUtilsMessengerCreateInfoEXT mi;
   VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
   uint32_t count = 1, family_count = 16;
   float priority = 1.0f;
   int frames = argc > 2 ? atoi(argv[2]) : 1, step, fails = 0;
   bool validate = getenv("RHITEST_VALIDATE") != NULL;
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
   lib = dlopen("libvulkan.so.1", RTLD_NOW);
   if (!lib)
   {
      fprintf(stderr, "host_vulkan: no libvulkan.so.1\n");
      return 77;
   }
   gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
   memset(&app, 0, sizeof(app));
   app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
   app.apiVersion = VK_MAKE_VERSION(1, 0, 0);
   memset(&ici, 0, sizeof(ici));
   ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
   ici.pApplicationInfo = &app;
   if (validate)
   {
      ici.enabledLayerCount = 1;
      ici.ppEnabledLayerNames = layers;
      ici.enabledExtensionCount = 1;
      ici.ppEnabledExtensionNames = extensions;
   }
   if (((PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance"))(&ici, NULL, &instance) != VK_SUCCESS)
   {
      fprintf(stderr, "host_vulkan: no Vulkan instance%s\n", validate ? " (with the validation layer)" : "");
      return 77;
   }
   if (validate)
   {
      memset(&mi, 0, sizeof(mi));
      mi.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
      mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
      mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT;
      mi.pfnUserCallback = on_message;
      I(CreateDebugUtilsMessengerEXT)(instance, &mi, NULL, &messenger);
   }
   if (I(EnumeratePhysicalDevices)(instance, &count, &gpu) < 0 || !count)
      return 77;
   I(GetPhysicalDeviceQueueFamilyProperties)(gpu, &family_count, families);
   for (family = 0; family < family_count; family++)
      if (families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)
         break;
   memset(&qci, 0, sizeof(qci));
   qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
   qci.queueFamilyIndex = family;
   qci.queueCount = 1;
   qci.pQueuePriorities = &priority;
   memset(&dci, 0, sizeof(dci));
   dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
   dci.queueCreateInfoCount = 1;
   dci.pQueueCreateInfos = &qci;
   if (I(CreateDevice)(gpu, &dci, NULL, &device) != VK_SUCCESS)
      return 77;
   gdpa = I(GetDeviceProcAddr);
   D(GetDeviceQueue)(device, family, 0, &queue);

   iface.interface_type = RETRO_HW_RENDER_INTERFACE_VULKAN;
   iface.interface_version = RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION;
   iface.instance = instance;
   iface.gpu = gpu;
   iface.device = device;
   iface.get_device_proc_addr = host_gdpa;
   skip_frames = getenv("RHITEST_SKIP") ? (unsigned)atoi(getenv("RHITEST_SKIP")) : 0;
   if (getenv("RHITEST_STALL"))
      sscanf(getenv("RHITEST_STALL"), "%u:%u", &stall_from, &stall_to);
   iface.get_instance_proc_addr = gipa;
   iface.queue = queue;
   iface.queue_index = family;
   iface.set_image = set_image;
   iface.get_sync_index = get_sync_index;
   iface.get_sync_index_mask = get_sync_index_mask;
   iface.set_command_buffers = set_command_buffers;
   iface.wait_sync_index = wait_sync_index;
   iface.lock_queue = lock_queue;
   iface.unlock_queue = unlock_queue;
   iface.set_signal_semaphore = set_signal_semaphore;

   if (core_mode)
   {
      if (getenv("RHITEST_POSED") && want_upscaler)
         posed_from = (unsigned)frames - 1;
      if (core_run("host_vulkan", argv[4], argv[5], frames, environment, queue_idle) || !last_image.create_info.image)
         return 1;
      picture = (unsigned char *)read_back(last_image.create_info.image, last_image.image_layout, VK_IMAGE_ASPECT_COLOR_BIT, 4);
      fails += core_picture_check("host_vulkan", argv[1], picture);
      if (want_upscaler && (!have_inputs || frame_width != ask_width || frame_height != ask_height
               || last_inputs.depth.width != ask_width || last_inputs.motion_vectors.height != ask_height))
      {
         fprintf(stderr, "host_vulkan: the core did not draw for the upscaler\n");
         fails++;
      }
      if (posed_before && have_inputs)
      {
         unsigned short *motion = (unsigned short *)read_back((VkImage)last_inputs.motion_vectors.image,
               (VkImageLayout)last_inputs.motion_vectors.state, VK_IMAGE_ASPECT_COLOR_BIT, 4);
         fails += motion_check_poses("host_vulkan", picture, posed_before, motion, last_inputs.mv_scale_x, last_inputs.mv_scale_y,
               posed_jitter[0] - last_inputs.jitter_x, posed_jitter[1] - last_inputs.jitter_y, frame_width, frame_height);
         free(motion);
      }
      if (want_upscaler != core_resolution_hidden)
      {
         fprintf(stderr, "host_vulkan: the resolution option is %s\n", core_resolution_hidden ? "hidden with no upscaler" : "shown under the upscaler");
         fails++;
      }
      if (validation_messages)
      {
         fprintf(stderr, "host_vulkan: %u validation messages\n", validation_messages);
         fails++;
      }
      if (skip_frames)
         printf("core: %u frames at most recorded ahead of the GPU\n", held_most);
      if (getenv("RHITEST_MEMORY"))
      {
         printf("core: %lu allocations of device memory\n", memory_count);
         if (memory_count > strtoul(getenv("RHITEST_MEMORY"), NULL, 10))
         {
            fprintf(stderr, "host_vulkan: the core allocated device memory by the texture\n");
            fails++;
         }
      }
      if (getenv("RHITEST_UPLOADS"))
      {
         printf("core: %lu copies into textures\n", upload_count);
         if (upload_count > strtoul(getenv("RHITEST_UPLOADS"), NULL, 10))
         {
            fprintf(stderr, "host_vulkan: the core uploaded more than a level's textures once\n");
            fails++;
         }
      }
      if (stall_to)
         printf("core: %u waits for the GPU while it did nothing\n", stall_waits);
      if (stall_waits)
      {
         fprintf(stderr, "host_vulkan: the core waited for the GPU in a frame of play\n");
         fails++;
      }
      if (held_violations)
      {
         fprintf(stderr, "host_vulkan: %u command buffers begun again while still on the queue\n", held_violations);
         fails++;
      }
      /* (the process ends with the core's context still up, as a
       * frontend that is killed leaves it) */
      return fails ? 1 : 0;
   }
   rhi_install(&rhi_backend_vulkan);
   if (!rhi_context_reset(environment, logger))
   {
      fprintf(stderr, "host_vulkan: the renderer did not start\n");
      return 1;
   }
   for (step = 0; step < frames; step++)
   {
      unsigned w, h;
      if (step == frames - 1 && frames > 1 && want_upscaler)
         before = (unsigned char *)read_back(last_image.create_info.image, last_image.image_layout, VK_IMAGE_ASPECT_COLOR_BIT, 4);
      rhi_frame_begin(SCENE_WIDTH, SCENE_HEIGHT, 1000.0f / 60.0f);
      if (step == 0)
         scene_load();
      scene_draw(step);
      if (!rhi_frame_end(&w, &h) || w != SCENE_WIDTH || h != SCENE_HEIGHT)
      {
         fprintf(stderr, "host_vulkan: frame %d handed over nothing\n", step);
         return 1;
      }
      sync_index = (sync_index + 1) % SYNC_COUNT;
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
         fprintf(stderr, "host_vulkan: a frame of uploads alone was handed over as a picture\n");
         return 1;
      }
      sync_index = (sync_index + 1) % SYNC_COUNT;
   }
   D(QueueWaitIdle)(queue);
   picture = (unsigned char *)read_back(last_image.create_info.image, last_image.image_layout, VK_IMAGE_ASPECT_COLOR_BIT, 4);
   f = fopen(argv[1], "wb");
   if (!f)
      return 2;
   fwrite(picture, 1, (size_t)SCENE_WIDTH * SCENE_HEIGHT * 4, f);
   fclose(f);

   if (want_upscaler)
   {
      if (!have_inputs || !last_inputs.motion_vectors.image || !last_inputs.depth.image)
      {
         fprintf(stderr, "host_vulkan: the upscaler got no inputs\n");
         fails++;
      }
      else if (before)
      {
         /* every pixel with motion of its own, carried back along it,
          * should land on its colour in the frame before */
         unsigned short *motion = (unsigned short *)read_back((VkImage)last_inputs.motion_vectors.image,
               (VkImageLayout)last_inputs.motion_vectors.state, VK_IMAGE_ASPECT_COLOR_BIT, 4);
         fails += motion_check("host_vulkan", picture, before, motion, last_inputs.mv_scale_x, last_inputs.mv_scale_y);
         free(motion);
      }
   }
   rhi_context_destroy();
   free(picture);
   free(before);
   if (messenger)
      I(DestroyDebugUtilsMessengerEXT)(instance, messenger, NULL);
   D(DestroyDevice)(device, NULL);
   I(DestroyInstance)(instance, NULL);
   if (validation_messages)
   {
      fprintf(stderr, "host_vulkan: %u validation messages\n", validation_messages);
      fails++;
   }
   return fails ? 1 : 0;
}
