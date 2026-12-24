/*
 * ref_gl's batches on Vulkan 1.0, through libretro's Vulkan interface.
 *
 * One colour image per sync index is drawn into and handed to the
 * frontend as it is (set_image). What a frame is recorded with is not the
 * index's: the frontend can ask for the same index twice with the first
 * frame still on the GPU (a frame it skips while fast-forwarding), so
 * that comes from a ring gone by its own fences. Every pipeline is made at context reset;
 * the shaders are SPIR-V kept in shaders/q2_spv.inc.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */
#ifdef HAVE_VULKAN

#include <stdlib.h>
#include <string.h>

#define VK_NO_PROTOTYPES
#include <libretro_vulkan.h>

#include "rhi.h"
#include "shaders/q2_spv.inc"

#define MAX_SYNC 8
#define CONSTANT_STRIDE 256
/* the rows a vertex shader reads: five strides at most */
#define CONSTANT_RANGE ((RHI_CONSTANT_FLOATS + RHI_MORE_ROWS * 4) * sizeof(float))
#define STAGING_CHUNK (4u << 20)
#define MAX_GARBAGE 4096
#define COLOR_FORMAT VK_FORMAT_R8G8B8A8_UNORM
#define MOTION_FORMAT VK_FORMAT_R16G16_SFLOAT

#define VK_DEVICE_FUNCS(X) \
   X(AllocateCommandBuffers) X(AllocateDescriptorSets) X(AllocateMemory) X(BeginCommandBuffer) \
   X(BindBufferMemory) X(BindImageMemory) X(CmdBeginRenderPass) X(CmdBindDescriptorSets) \
   X(CmdBindIndexBuffer) X(CmdBindPipeline) X(CmdBindVertexBuffers) X(CmdClearAttachments) \
   X(CmdCopyBuffer) X(CmdCopyBufferToImage) X(CmdDraw) X(CmdDrawIndexed) X(CmdEndRenderPass) X(CmdPipelineBarrier) \
   X(CmdSetScissor) X(CmdSetViewport) X(CreateBuffer) X(CreateCommandPool) X(CreateDescriptorPool) \
   X(CreateDescriptorSetLayout) X(CreateFence) X(CreateFramebuffer) X(CreateGraphicsPipelines) X(CreateImage) \
   X(CreateImageView) X(CreatePipelineCache) X(CreatePipelineLayout) X(CreateRenderPass) \
   X(CreateSampler) X(CreateShaderModule) X(DestroyBuffer) X(DestroyCommandPool) \
   X(DestroyDescriptorPool) X(DestroyDescriptorSetLayout) X(DestroyFence) X(DestroyFramebuffer) X(DestroyImage) \
   X(DestroyImageView) X(DestroyPipeline) X(DestroyPipelineCache) X(DestroyPipelineLayout) \
   X(DestroyRenderPass) X(DestroySampler) X(DestroyShaderModule) X(DeviceWaitIdle) \
   X(EndCommandBuffer) X(FreeDescriptorSets) X(FreeMemory) X(GetBufferMemoryRequirements) \
   X(GetImageMemoryRequirements) X(GetFenceStatus) X(MapMemory) X(QueueSubmit) X(ResetCommandPool) \
   X(ResetFences) X(UpdateDescriptorSets) X(WaitForFences)

typedef struct vk_funcs
{
#define X(name) PFN_vk##name name;
   VK_DEVICE_FUNCS(X)
#undef X
   PFN_vkGetPhysicalDeviceMemoryProperties GetPhysicalDeviceMemoryProperties;
   PFN_vkGetPhysicalDeviceFormatProperties GetPhysicalDeviceFormatProperties;
} vk_funcs;

typedef struct vk_buffer
{
   VkBuffer buffer;
   VkDeviceMemory memory;
   void *mapped;
} vk_buffer;

typedef struct vk_image
{
   VkImage image;
   VkDeviceMemory memory;  /* its own, or NULL when it lies in a block */
   VkImageView view;
   unsigned block;         /* 1 + the block's index, 0 with memory of its own */
   VkDeviceSize offset, size;
} vk_image;

/* Textures' memory: blocks of device memory that textures are placed in,
 * where each had an allocation of its own - hundreds of calls into the
 * driver for a level, and a count drivers cap. A level's textures are of
 * a few sizes, so what one leaves is kept by size for the next of that
 * size; a block with nothing left in it starts over. */
#define POOL_BLOCK  ((VkDeviceSize)16 << 20)
#define POOL_BLOCKS 64
#define POOL_HOLES  1024

typedef struct
{
   VkDeviceMemory memory;
   unsigned type;
   unsigned live;
   VkDeviceSize used;
} vk_block;

typedef struct
{
   unsigned block;
   VkDeviceSize offset, size;
} vk_hole;

typedef struct vk_texture
{
   vk_image image;
   VkDescriptorSet set;
   unsigned width, height, levels;
} vk_texture;

typedef struct vk_staging
{
   vk_buffer buffer;
   unsigned capacity, used;
   struct vk_staging *next;
} vk_staging;

typedef struct vk_garbage
{
   vk_image image;
   VkDescriptorSet set;
   vk_buffer buffer;
} vk_garbage;

/* What one sync index owns: what the frontend is handed, which it may
 * hold until the index comes round again */
typedef struct vk_target
{
   unsigned width, height;
   bool motion;
   vk_image color, depth, motion_image;
   VkImageView depth_only;
   VkFramebuffer framebuffer;
   struct retro_vulkan_image handoff;
} vk_target;

/* What one frame is recorded with: nothing here is touched until the
 * fence of the frame it last went out with has signalled */
typedef struct vk_sync
{
   bool made;
   bool pending;
   unsigned serial;
   VkFence fence;
   VkCommandPool pool;
   VkCommandBuffer cmd;
   vk_buffer vertices, indices, constants;
   VkDescriptorSet constants_set;
   vk_staging *staging;
   vk_garbage *garbage;
   unsigned garbage_count;
} vk_sync;

static struct
{
   const struct retro_hw_render_interface_vulkan *iface;
   retro_log_printf_t log;
   vk_funcs f;
   VkDevice device;
   VkPhysicalDeviceMemoryProperties memory;
   VkFormat depth_format;
   /* [motion][resumed] */
   VkRenderPass pass[2][2];
   VkDescriptorSetLayout layout_constants, layout_texture, layout_sampler;
   VkPipelineLayout layout;
   VkDescriptorPool descriptors;
   VkShaderModule vs[RHI_SHADER_COUNT], fs, fs_motion;
   VkPipelineCache cache;
   /* [motion][shader][key] */
   VkPipeline pipelines[2][RHI_SHADER_COUNT][RHI_KEY_COUNT];
   VkSampler samplers[RHI_SAMPLER_COUNT];
   VkDescriptorSet sampler_sets[RHI_SAMPLER_COUNT];
   vk_texture textures[RHI_MAX_TEXTURES];
   vk_block blocks[POOL_BLOCKS];
   vk_hole holes[POOL_HOLES];
   unsigned hole_count;
   vk_sync sync[MAX_SYNC];
   vk_target targets[MAX_SYNC];
   /* the level's geometry, and what it is written in on its way there */
   vk_buffer fixed_vertices, fixed_indices, fixed_staging;
   VkDeviceSize fixed_vertex_bytes, fixed_index_bytes;
   unsigned serial, next;
   /* the frame */
   vk_sync *cur;
   vk_target *target;
   bool pass_open, pass_begun;
   unsigned draws;
   VkPipeline bound_pipeline;
   VkDescriptorSet bound_texture, bound_sampler;
   unsigned bound_constants;
   /* the vertices and indices bound: the frame's own (0) or the fixed */
   int bound_vertices, bound_indices;
   /* retired outside a frame: the next frame takes them */
   vk_garbage *orphans;
   unsigned orphan_count;
} vk;

/* --- memory --- */

static bool memory_allocate(const VkMemoryRequirements *req, VkMemoryPropertyFlags want, VkDeviceMemory *out)
{
   VkMemoryAllocateInfo info;
   unsigned i;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   info.allocationSize = req->size;
   for (i = 0; i < vk.memory.memoryTypeCount; i++)
   {
      if ((req->memoryTypeBits & (1u << i)) && (vk.memory.memoryTypes[i].propertyFlags & want) == want)
      {
         info.memoryTypeIndex = i;
         return vk.f.AllocateMemory(vk.device, &info, NULL, out) == VK_SUCCESS;
      }
   }
   return false;
}

/* @fixed: the GPU's own memory, which the CPU does not see */
static bool buffer_make(vk_buffer *b, VkDeviceSize size, VkBufferUsageFlags usage, bool fixed)
{
   VkBufferCreateInfo info;
   VkMemoryRequirements req;
   memset(b, 0, sizeof(*b));
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   info.size = size;
   info.usage = usage;
   info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   if (vk.f.CreateBuffer(vk.device, &info, NULL, &b->buffer) != VK_SUCCESS)
      return false;
   vk.f.GetBufferMemoryRequirements(vk.device, b->buffer, &req);
   if (fixed)
      return (memory_allocate(&req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &b->memory) || memory_allocate(&req, 0, &b->memory))
         && vk.f.BindBufferMemory(vk.device, b->buffer, b->memory, 0) == VK_SUCCESS;
   if (!memory_allocate(&req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &b->memory)
         || vk.f.BindBufferMemory(vk.device, b->buffer, b->memory, 0) != VK_SUCCESS
         || vk.f.MapMemory(vk.device, b->memory, 0, VK_WHOLE_SIZE, 0, &b->mapped) != VK_SUCCESS)
      return false;
   return true;
}

static void buffer_free(vk_buffer *b)
{
   if (b->buffer)
      vk.f.DestroyBuffer(vk.device, b->buffer, NULL);
   if (b->memory)
      vk.f.FreeMemory(vk.device, b->memory, NULL);
   memset(b, 0, sizeof(*b));
}

/* A place for @req in the blocks: a hole of its size, the end of a block
 * with room, or a new block. */
static bool pool_take(const VkMemoryRequirements *req, vk_image *im)
{
   unsigned i, type = ~0u, pass;
   if (req->size > POOL_BLOCK / 4 || !req->alignment)
      return false;
   for (i = 0; i < vk.hole_count; i++)
   {
      const vk_hole *h = &vk.holes[i];
      if (h->size == req->size && !(h->offset % req->alignment)
            && (req->memoryTypeBits & (1u << vk.blocks[h->block].type)))
      {
         im->block = h->block + 1;
         im->offset = h->offset;
         im->size = h->size;
         vk.holes[i] = vk.holes[--vk.hole_count];
         vk.blocks[im->block - 1].live++;
         return true;
      }
   }
   /* (the memory an image would be given by itself: on the device if any) */
   for (pass = 0; pass < 2 && type == ~0u; pass++)
      for (i = 0; i < vk.memory.memoryTypeCount && type == ~0u; i++)
         if ((req->memoryTypeBits & (1u << i)) && (pass
                  || (vk.memory.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)))
            type = i;
   if (type == ~0u)
      return false;
   for (i = 0; i < POOL_BLOCKS; i++)
   {
      vk_block *b = &vk.blocks[i];
      VkDeviceSize at;
      if (!b->memory)
      {
         VkMemoryAllocateInfo info;
         memset(&info, 0, sizeof(info));
         info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
         info.allocationSize = POOL_BLOCK;
         info.memoryTypeIndex = type;
         if (vk.f.AllocateMemory(vk.device, &info, NULL, &b->memory) != VK_SUCCESS)
         {
            b->memory = VK_NULL_HANDLE;
            return false;
         }
         b->type = type;
         b->used = 0;
         b->live = 0;
      }
      else if (b->type != type)
         continue;
      at = (b->used + req->alignment - 1) / req->alignment * req->alignment;
      if (at + req->size > POOL_BLOCK)
         continue;
      b->used = at + req->size;
      b->live++;
      im->block = i + 1;
      im->offset = at;
      im->size = req->size;
      return true;
   }
   return false;
}

static void pool_give(vk_image *im)
{
   vk_block *b = &vk.blocks[im->block - 1];
   unsigned i;
   if (b->live && --b->live)
   {
      /* (a list that is full forgets the place until its block empties) */
      if (vk.hole_count < POOL_HOLES)
      {
         vk_hole *h = &vk.holes[vk.hole_count++];
         h->block = im->block - 1;
         h->offset = im->offset;
         h->size = im->size;
      }
      return;
   }
   /* the block's last: it starts over */
   b->used = 0;
   for (i = 0; i < vk.hole_count; )
   {
      if (vk.holes[i].block == im->block - 1)
         vk.holes[i] = vk.holes[--vk.hole_count];
      else
         i++;
   }
}

static void pool_free(void)
{
   unsigned i;
   for (i = 0; i < POOL_BLOCKS; i++)
      if (vk.blocks[i].memory)
         vk.f.FreeMemory(vk.device, vk.blocks[i].memory, NULL);
   memset(vk.blocks, 0, sizeof(vk.blocks));
   vk.hole_count = 0;
}

/* @pooled: a texture, placed in the blocks when it fits them */
static bool image_make(vk_image *im, VkFormat format, unsigned width, unsigned height, unsigned levels,
      VkImageUsageFlags usage, VkImageAspectFlags aspect, bool pooled)
{
   VkImageCreateInfo info;
   VkImageViewCreateInfo view;
   VkMemoryRequirements req;
   memset(im, 0, sizeof(*im));
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
   info.imageType = VK_IMAGE_TYPE_2D;
   info.format = format;
   info.extent.width = width;
   info.extent.height = height;
   info.extent.depth = 1;
   info.mipLevels = levels;
   info.arrayLayers = 1;
   info.samples = VK_SAMPLE_COUNT_1_BIT;
   info.tiling = VK_IMAGE_TILING_OPTIMAL;
   info.usage = usage;
   info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   if (vk.f.CreateImage(vk.device, &info, NULL, &im->image) != VK_SUCCESS)
      return false;
   vk.f.GetImageMemoryRequirements(vk.device, im->image, &req);
   if (pooled && pool_take(&req, im))
   {
      if (vk.f.BindImageMemory(vk.device, im->image, vk.blocks[im->block - 1].memory, im->offset) != VK_SUCCESS)
         return false;
   }
   else
   {
      if (!memory_allocate(&req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &im->memory)
            && !memory_allocate(&req, 0, &im->memory))
         return false;
      if (vk.f.BindImageMemory(vk.device, im->image, im->memory, 0) != VK_SUCCESS)
         return false;
   }
   memset(&view, 0, sizeof(view));
   view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
   view.image = im->image;
   view.viewType = VK_IMAGE_VIEW_TYPE_2D;
   view.format = format;
   view.subresourceRange.aspectMask = aspect;
   view.subresourceRange.levelCount = levels;
   view.subresourceRange.layerCount = 1;
   return vk.f.CreateImageView(vk.device, &view, NULL, &im->view) == VK_SUCCESS;
}

static void image_free(vk_image *im)
{
   if (im->view)
      vk.f.DestroyImageView(vk.device, im->view, NULL);
   if (im->image)
      vk.f.DestroyImage(vk.device, im->image, NULL);
   if (im->memory)
      vk.f.FreeMemory(vk.device, im->memory, NULL);
   if (im->block)
      pool_give(im);
   memset(im, 0, sizeof(*im));
}

/* --- what is made once, at reset --- */

static bool pass_make(bool motion, bool resumed, VkRenderPass *out)
{
   VkAttachmentDescription att[3];
   VkAttachmentReference color[2], depth;
   VkSubpassDescription sub;
   VkRenderPassCreateInfo info;
   unsigned count = motion ? 3 : 2;
   /* the depth is read by the upscaler after the pass */
   VkImageLayout depth_final = motion ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
      : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
   memset(att, 0, sizeof(att));
   att[0].format = COLOR_FORMAT;
   att[0].samples = VK_SAMPLE_COUNT_1_BIT;
   att[0].loadOp = resumed ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
   att[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
   att[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
   att[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
   att[0].initialLayout = resumed ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
   att[0].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
   att[1] = att[0];
   att[1].format = vk.depth_format;
   att[1].stencilLoadOp = att[1].loadOp;
   att[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
   att[1].initialLayout = resumed ? depth_final : VK_IMAGE_LAYOUT_UNDEFINED;
   att[1].finalLayout = depth_final;
   att[2] = att[0];
   att[2].format = MOTION_FORMAT;
   color[0].attachment = 0;
   color[0].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
   color[1].attachment = 2;
   color[1].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
   depth.attachment = 1;
   depth.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
   memset(&sub, 0, sizeof(sub));
   sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
   sub.colorAttachmentCount = motion ? 2 : 1;
   sub.pColorAttachments = color;
   sub.pDepthStencilAttachment = &depth;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
   info.attachmentCount = count;
   info.pAttachments = att;
   info.subpassCount = 1;
   info.pSubpasses = &sub;
   return vk.f.CreateRenderPass(vk.device, &info, NULL, out) == VK_SUCCESS;
}

static bool set_layout_make(VkDescriptorType type, VkShaderStageFlags stages, VkDescriptorSetLayout *out)
{
   VkDescriptorSetLayoutBinding binding;
   VkDescriptorSetLayoutCreateInfo info;
   memset(&binding, 0, sizeof(binding));
   binding.descriptorType = type;
   binding.descriptorCount = 1;
   binding.stageFlags = stages;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
   info.bindingCount = 1;
   info.pBindings = &binding;
   return vk.f.CreateDescriptorSetLayout(vk.device, &info, NULL, out) == VK_SUCCESS;
}

static bool set_allocate(VkDescriptorSetLayout layout, VkDescriptorSet *out)
{
   VkDescriptorSetAllocateInfo info;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
   info.descriptorPool = vk.descriptors;
   info.descriptorSetCount = 1;
   info.pSetLayouts = &layout;
   return vk.f.AllocateDescriptorSets(vk.device, &info, out) == VK_SUCCESS;
}

/* What the vertex shaders read, and from where: the frame's vertices or
 * the level's; a model's texture coordinates and its poses, by their
 * places in the one buffer; the particles' corners, and an instance's own */
#define VERTEX_BINDINGS 5
#define VERTEX_ATTRIBUTES 5
typedef struct vk_layout
{
   unsigned bindings, attributes;
   VkVertexInputBindingDescription binding[VERTEX_BINDINGS];
   VkVertexInputAttributeDescription attribute[VERTEX_ATTRIBUTES];
} vk_layout;
static const vk_layout vertex_layouts[RHI_SHADER_COUNT] =
{
   {
      1, 3,
      { { 0, sizeof(rhi_vertex_t), VK_VERTEX_INPUT_RATE_VERTEX } },
      {
         { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(rhi_vertex_t, x) },
         { 1, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(rhi_vertex_t, color) },
         { 2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(rhi_vertex_t, u) }
      }
   },
   {
      1, 2,
      { { 0, sizeof(rhi_vertex_t), VK_VERTEX_INPUT_RATE_VERTEX } },
      {
         { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(rhi_vertex_t, x) },
         { 1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(rhi_vertex_t, u) }
      }
   },
   {
      5, 5,
      {
         { 0, 8, VK_VERTEX_INPUT_RATE_VERTEX },
         { 1, 4, VK_VERTEX_INPUT_RATE_VERTEX },
         { 2, 4, VK_VERTEX_INPUT_RATE_VERTEX },
         { 3, 4, VK_VERTEX_INPUT_RATE_VERTEX },
         { 4, 4, VK_VERTEX_INPUT_RATE_VERTEX }
      },
      {
         { 0, 0, VK_FORMAT_R32G32_SFLOAT, 0 },
         { 1, 1, VK_FORMAT_R8G8B8A8_UNORM, 0 },
         { 2, 2, VK_FORMAT_R8G8B8A8_UNORM, 0 },
         { 3, 3, VK_FORMAT_R8G8B8A8_UNORM, 0 },
         { 4, 4, VK_FORMAT_R8G8B8A8_UNORM, 0 }
      }
   },
   {
      2, 3,
      {
         { 0, 8, VK_VERTEX_INPUT_RATE_VERTEX },
         { 1, sizeof(rhi_particle_t), VK_VERTEX_INPUT_RATE_INSTANCE }
      },
      {
         { 0, 0, VK_FORMAT_R32G32_SFLOAT, 0 },
         { 1, 1, VK_FORMAT_R32G32B32_SFLOAT, offsetof(rhi_particle_t, x) },
         { 2, 1, VK_FORMAT_R8G8B8A8_UNORM, offsetof(rhi_particle_t, color) }
      }
   }
};

static bool pipeline_make(bool motion, unsigned shader, unsigned key, VkPipeline *out)
{
   VkGraphicsPipelineCreateInfo info;
   VkPipelineShaderStageCreateInfo stages[2];
   const vk_layout *layout = &vertex_layouts[shader];
   VkPipelineVertexInputStateCreateInfo vertex;
   VkPipelineInputAssemblyStateCreateInfo assembly;
   VkPipelineViewportStateCreateInfo viewport;
   VkPipelineRasterizationStateCreateInfo raster;
   VkPipelineMultisampleStateCreateInfo multisample;
   VkPipelineDepthStencilStateCreateInfo ds;
   VkPipelineColorBlendAttachmentState blend[2];
   VkPipelineColorBlendStateCreateInfo blending;
   VkPipelineDynamicStateCreateInfo dynamic;
   static const VkDynamicState dynamics[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
   unsigned cull = (key & RHI_KEY_CULL_MASK) >> RHI_KEY_CULL_SHIFT;

   memset(stages, 0, sizeof(stages));
   stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
   stages[0].module = vk.vs[shader];
   stages[0].pName = "main";
   stages[1] = stages[0];
   stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
   stages[1].module = motion ? vk.fs_motion : vk.fs;

   memset(&vertex, 0, sizeof(vertex));
   vertex.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
   vertex.vertexBindingDescriptionCount = layout->bindings;
   vertex.pVertexBindingDescriptions = layout->binding;
   vertex.vertexAttributeDescriptionCount = layout->attributes;
   vertex.pVertexAttributeDescriptions = layout->attribute;

   memset(&assembly, 0, sizeof(assembly));
   assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
   assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

   memset(&viewport, 0, sizeof(viewport));
   viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
   viewport.viewportCount = 1;
   viewport.scissorCount = 1;

   memset(&raster, 0, sizeof(raster));
   raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
   raster.polygonMode = VK_POLYGON_MODE_FILL;
   raster.cullMode = cull == RHI_CULL_FRONT ? VK_CULL_MODE_FRONT_BIT
      : cull == RHI_CULL_BACK ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
   /* OpenGL's front faces wind counter-clockwise with y up. Clip space y
    * is turned over for Vulkan and the picture is the same one, which
    * Vulkan reads with y down: the same faces wind counter-clockwise */
   raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
   raster.lineWidth = 1.0f;

   memset(&multisample, 0, sizeof(multisample));
   multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
   multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

   memset(&ds, 0, sizeof(ds));
   ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
   ds.depthTestEnable = (key & RHI_KEY_DEPTH_TEST) != 0;
   ds.depthWriteEnable = (key & RHI_KEY_DEPTH_WRITE) != 0;
   ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
   ds.stencilTestEnable = (key & RHI_KEY_STENCIL) != 0;
   ds.front.failOp = VK_STENCIL_OP_KEEP;
   ds.front.depthFailOp = VK_STENCIL_OP_KEEP;
   ds.front.passOp = VK_STENCIL_OP_INCREMENT_AND_CLAMP;
   ds.front.compareOp = VK_COMPARE_OP_EQUAL;
   ds.front.compareMask = 2;
   ds.front.writeMask = 0xff;
   ds.front.reference = 1;
   ds.back = ds.front;

   memset(blend, 0, sizeof(blend));
   blend[0].colorWriteMask = 0xf;
   switch (key & RHI_KEY_BLEND_MASK)
   {
      case RHI_BLEND_ALPHA:
         blend[0].blendEnable = VK_TRUE;
         blend[0].srcColorBlendFactor = blend[0].srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
         blend[0].dstColorBlendFactor = blend[0].dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
         break;
      case RHI_BLEND_ADD:
         blend[0].blendEnable = VK_TRUE;
         blend[0].srcColorBlendFactor = blend[0].srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
         blend[0].dstColorBlendFactor = blend[0].dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
         break;
      case RHI_BLEND_MODULATE:
         blend[0].blendEnable = VK_TRUE;
         blend[0].srcColorBlendFactor = blend[0].srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
         blend[0].dstColorBlendFactor = VK_BLEND_FACTOR_SRC_COLOR;
         blend[0].dstAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
         break;
      default:
         break;
   }
   blend[0].colorBlendOp = blend[0].alphaBlendOp = VK_BLEND_OP_ADD;
   /* the motion target blends as the colour does: independent blending
    * is a device feature the frontend may not have turned on */
   blend[1] = blend[0];
   memset(&blending, 0, sizeof(blending));
   blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
   blending.attachmentCount = motion ? 2 : 1;
   blending.pAttachments = blend;

   memset(&dynamic, 0, sizeof(dynamic));
   dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
   dynamic.dynamicStateCount = 2;
   dynamic.pDynamicStates = dynamics;

   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
   info.stageCount = 2;
   info.pStages = stages;
   info.pVertexInputState = &vertex;
   info.pInputAssemblyState = &assembly;
   info.pViewportState = &viewport;
   info.pRasterizationState = &raster;
   info.pMultisampleState = &multisample;
   info.pDepthStencilState = &ds;
   info.pColorBlendState = &blending;
   info.pDynamicState = &dynamic;
   info.layout = vk.layout;
   info.renderPass = vk.pass[motion ? 1 : 0][0];
   return vk.f.CreateGraphicsPipelines(vk.device, vk.cache, 1, &info, NULL, out) == VK_SUCCESS;
}

static bool sampler_make(unsigned s, VkSampler *out)
{
   VkSamplerCreateInfo info;
   unsigned min = RHI_SAMPLER_MIN(s);
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
   info.magFilter = RHI_SAMPLER_MAG_LINEAR(s) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
   info.minFilter = (min & 1) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
   info.mipmapMode = min >= 4 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
   info.addressModeU = info.addressModeV = info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
   info.maxLod = min >= 2 ? 1000.0f : 0.25f;
   return vk.f.CreateSampler(vk.device, &info, NULL, out) == VK_SUCCESS;
}

/* --- a sync index's own --- */

static void sync_targets_free(vk_target *s)
{
   if (s->framebuffer)
      vk.f.DestroyFramebuffer(vk.device, s->framebuffer, NULL);
   s->framebuffer = VK_NULL_HANDLE;
   if (s->depth_only)
      vk.f.DestroyImageView(vk.device, s->depth_only, NULL);
   s->depth_only = VK_NULL_HANDLE;
   image_free(&s->color);
   image_free(&s->depth);
   image_free(&s->motion_image);
   s->width = s->height = 0;
}

static bool sync_targets_make(vk_target *s, unsigned width, unsigned height, bool motion)
{
   VkFramebufferCreateInfo fb;
   VkImageViewCreateInfo view;
   VkImageView views[3];
   sync_targets_free(s);
   if (!image_make(&s->color, COLOR_FORMAT, width, height, 1,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT, false)
         || !image_make(&s->depth, vk.depth_format, width, height, 1,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, false))
      return false;
   if (motion && !image_make(&s->motion_image, MOTION_FORMAT, width, height, 1,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT, false))
      return false;
   memset(&view, 0, sizeof(view));
   view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
   view.image = s->depth.image;
   view.viewType = VK_IMAGE_VIEW_TYPE_2D;
   view.format = vk.depth_format;
   view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
   view.subresourceRange.levelCount = 1;
   view.subresourceRange.layerCount = 1;
   if (vk.f.CreateImageView(vk.device, &view, NULL, &s->depth_only) != VK_SUCCESS)
      return false;
   views[0] = s->color.view;
   views[1] = s->depth.view;
   views[2] = s->motion_image.view;
   memset(&fb, 0, sizeof(fb));
   fb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
   fb.renderPass = vk.pass[motion ? 1 : 0][0];
   fb.attachmentCount = motion ? 3 : 2;
   fb.pAttachments = views;
   fb.width = width;
   fb.height = height;
   fb.layers = 1;
   if (vk.f.CreateFramebuffer(vk.device, &fb, NULL, &s->framebuffer) != VK_SUCCESS)
      return false;
   s->width = width;
   s->height = height;
   s->motion = motion;
   /* what the frontend is told the picture is */
   memset(&s->handoff, 0, sizeof(s->handoff));
   s->handoff.image_view = s->color.view;
   s->handoff.image_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
   s->handoff.create_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
   s->handoff.create_info.image = s->color.image;
   s->handoff.create_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
   s->handoff.create_info.format = COLOR_FORMAT;
   s->handoff.create_info.components.r = VK_COMPONENT_SWIZZLE_R;
   s->handoff.create_info.components.g = VK_COMPONENT_SWIZZLE_G;
   s->handoff.create_info.components.b = VK_COMPONENT_SWIZZLE_B;
   s->handoff.create_info.components.a = VK_COMPONENT_SWIZZLE_A;
   s->handoff.create_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   s->handoff.create_info.subresourceRange.levelCount = 1;
   s->handoff.create_info.subresourceRange.layerCount = 1;
   return true;
}

static vk_staging *staging_make(vk_sync *s, unsigned capacity);

static bool sync_make(vk_sync *s)
{
   VkCommandPoolCreateInfo pool;
   VkCommandBufferAllocateInfo alloc;
   VkDescriptorBufferInfo range;
   VkWriteDescriptorSet write;
   VkFenceCreateInfo fence;
   memset(&fence, 0, sizeof(fence));
   fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
   if (vk.f.CreateFence(vk.device, &fence, NULL, &s->fence) != VK_SUCCESS)
      return false;
   memset(&pool, 0, sizeof(pool));
   pool.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
   pool.queueFamilyIndex = vk.iface->queue_index;
   if (vk.f.CreateCommandPool(vk.device, &pool, NULL, &s->pool) != VK_SUCCESS)
      return false;
   memset(&alloc, 0, sizeof(alloc));
   alloc.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   alloc.commandPool = s->pool;
   alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   alloc.commandBufferCount = 1;
   if (vk.f.AllocateCommandBuffers(vk.device, &alloc, &s->cmd) != VK_SUCCESS)
      return false;
   if (!buffer_make(&s->vertices, (VkDeviceSize)RHI_MAX_VERTICES * sizeof(rhi_vertex_t), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, false)
         || !buffer_make(&s->indices, (VkDeviceSize)RHI_MAX_INDICES * sizeof(uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, false)
         || !buffer_make(&s->constants, (VkDeviceSize)RHI_MAX_BATCHES * CONSTANT_STRIDE + CONSTANT_RANGE,
            VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, false)
         || !set_allocate(vk.layout_constants, &s->constants_set))
      return false;
   range.buffer = s->constants.buffer;
   range.offset = 0;
   range.range = CONSTANT_RANGE;
   memset(&write, 0, sizeof(write));
   write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
   write.dstSet = s->constants_set;
   write.descriptorCount = 1;
   write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
   write.pBufferInfo = &range;
   vk.f.UpdateDescriptorSets(vk.device, 1, &write, 0, NULL);
   s->garbage = (vk_garbage *)calloc(MAX_GARBAGE, sizeof(vk_garbage));
   if (!s->garbage || !staging_make(s, STAGING_CHUNK))
      return false;
   s->made = true;
   return true;
}

static void sync_garbage_empty(vk_sync *s)
{
   unsigned i;
   for (i = 0; i < s->garbage_count; i++)
   {
      image_free(&s->garbage[i].image);
      buffer_free(&s->garbage[i].buffer);
      if (s->garbage[i].set)
         vk.f.FreeDescriptorSets(vk.device, vk.descriptors, 1, &s->garbage[i].set);
   }
   s->garbage_count = 0;
}

static void sync_free(vk_sync *s)
{
   vk_staging *st, *next;
   if (s->garbage)
      sync_garbage_empty(s);
   free(s->garbage);
   for (st = s->staging; st; st = next)
   {
      next = st->next;
      buffer_free(&st->buffer);
      free(st);
   }
   buffer_free(&s->vertices);
   buffer_free(&s->indices);
   buffer_free(&s->constants);
   if (s->pool)
      vk.f.DestroyCommandPool(vk.device, s->pool, NULL);
   if (s->fence)
      vk.f.DestroyFence(vk.device, s->fence, NULL);
   memset(s, 0, sizeof(*s));
}

/* --- the frame --- */

static void pass_close(void)
{
   if (vk.pass_open)
   {
      vk.f.CmdEndRenderPass(vk.cur->cmd);
      vk.pass_open = false;
   }
}

static void pass_ensure(void)
{
   VkRenderPassBeginInfo info;
   VkClearValue clear[3];
   vk_sync *s = vk.cur;
   if (vk.pass_open)
      return;
   memset(clear, 0, sizeof(clear));
   clear[1].depthStencil.depth = 1.0f;
   clear[1].depthStencil.stencil = 1;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
   info.renderPass = vk.pass[vk.target->motion ? 1 : 0][vk.pass_begun ? 1 : 0];
   info.framebuffer = vk.target->framebuffer;
   info.renderArea.extent.width = vk.target->width;
   info.renderArea.extent.height = vk.target->height;
   info.clearValueCount = vk.target->motion ? 3 : 2;
   info.pClearValues = clear;
   vk.f.CmdBeginRenderPass(s->cmd, &info, VK_SUBPASS_CONTENTS_INLINE);
   vk.bound_vertices = vk.bound_indices = -1;
   vk.pass_open = true;
   vk.pass_begun = true;
   vk.bound_pipeline = VK_NULL_HANDLE;
   vk.bound_texture = VK_NULL_HANDLE;
   vk.bound_sampler = VK_NULL_HANDLE;
   vk.bound_constants = ~0u;
}

/* Whether the frame @s last went out with is off the GPU. Never waits. */
static bool sync_idle(vk_sync *s)
{
   if (!s->pending)
      return true;
   if (vk.f.GetFenceStatus(vk.device, s->fence) != VK_SUCCESS)
      return false;
   vk.f.ResetFences(vk.device, 1, &s->fence);
   s->pending = false;
   return true;
}

/* All of them, waited for: a change of size, a context going away */
static void sync_wait_all(void)
{
   unsigned i;
   for (i = 0; i < MAX_SYNC; i++)
   {
      vk_sync *s = &vk.sync[i];
      if (!s->made || !s->pending)
         continue;
      vk.f.WaitForFences(vk.device, 1, &s->fence, VK_TRUE, UINT64_MAX);
      vk.f.ResetFences(vk.device, 1, &s->fence);
      s->pending = false;
   }
}

/* One the GPU is done with. The frontend's index says nothing of that:
 * it stays where it is over every frame the frontend skips. Only with
 * every one still out is the oldest waited for, and a frame of play is
 * not begun then (vulkan_frame_ready): what is left to wait is a level
 * loading or a menu, whose uploads cannot be put off. */
static vk_sync *sync_take(void)
{
   unsigned i;
   vk_sync *oldest = NULL;
   /* in turn, so what each one holds on to is let go of in turn */
   for (i = 0; i < MAX_SYNC; i++)
   {
      vk_sync *s = &vk.sync[(vk.next + i) % MAX_SYNC];
      if (!s->made)
         continue;
      if (sync_idle(s))
      {
         vk.next = (unsigned)(s - vk.sync) + 1;
         return s;
      }
      if (!oldest || (int)(s->serial - oldest->serial) < 0)
         oldest = s;
   }
   if (!oldest)
      return sync_make(&vk.sync[0]) ? &vk.sync[0] : NULL;
   if (vk.f.WaitForFences(vk.device, 1, &oldest->fence, VK_TRUE, UINT64_MAX) != VK_SUCCESS)
      return NULL;
   vk.f.ResetFences(vk.device, 1, &oldest->fence);
   oldest->pending = false;
   return oldest;
}

static bool vulkan_frame_ready(void)
{
   unsigned i, made = 0;
   for (i = 0; i < MAX_SYNC; i++)
   {
      if (!vk.sync[i].made)
         continue;
      made++;
      if (sync_idle(&vk.sync[i]))
         return true;
   }
   return !made;
}

static bool vulkan_frame_begin(rhi_frame_t *frame)
{
   VkCommandBufferBeginInfo begin;
   unsigned index;
   vk_sync *s;
   vk_target *t;
   if (!vk.iface)
      return false;
   /* the frontend is done with what this index was handed */
   vk.iface->wait_sync_index(vk.iface->handle);
   index = vk.iface->get_sync_index(vk.iface->handle);
   if (index >= MAX_SYNC)
      return false;
   t = &vk.targets[index];
   if (t->width != frame->width || t->height != frame->height || t->motion != frame->motion)
   {
      /* a frame drawn into the old ones may still be out */
      sync_wait_all();
      if (!sync_targets_make(t, frame->width, frame->height, frame->motion))
         return false;
   }
   s = sync_take();
   if (!s)
      return false;
   sync_garbage_empty(s);
   {
      vk_staging *st;
      for (st = s->staging; st; st = st->next)
         st->used = 0;
   }
   vk.f.ResetCommandPool(vk.device, s->pool, 0);
   memset(&begin, 0, sizeof(begin));
   begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   if (vk.f.BeginCommandBuffer(s->cmd, &begin) != VK_SUCCESS)
      return false;
   vk.cur = s;
   vk.target = t;
   while (vk.orphan_count && s->garbage_count < MAX_GARBAGE)
      s->garbage[s->garbage_count++] = vk.orphans[--vk.orphan_count];
   vk.pass_open = vk.pass_begun = false;
   vk.draws = 0;
   frame->vertices = (rhi_vertex_t *)s->vertices.mapped;
   frame->indices = (uint32_t *)s->indices.mapped;
   return true;
}

static void vulkan_frame_end(struct retro_hw_upscaler_inputs *inputs, bool picture)
{
   VkSubmitInfo submit;
   vk_sync *s = vk.cur;
   vk_target *t = vk.target;
   if (!s)
      return;
   /* (a frame with no picture never opened a pass: its target is as
    * it was) */
   if (picture)
      pass_ensure();
   pass_close();
   vk.f.EndCommandBuffer(s->cmd);
   memset(&submit, 0, sizeof(submit));
   submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   submit.commandBufferCount = 1;
   submit.pCommandBuffers = &s->cmd;
   vk.iface->lock_queue(vk.iface->handle);
   s->pending = vk.f.QueueSubmit(vk.iface->queue, 1, &submit, s->fence) == VK_SUCCESS;
   vk.iface->unlock_queue(vk.iface->handle);
   s->serial = ++vk.serial;
   if (inputs && t->motion)
   {
      inputs->motion_vectors.image = (uint64_t)t->motion_image.image;
      inputs->motion_vectors.view = (uint64_t)t->motion_image.view;
      inputs->motion_vectors.format = (unsigned)MOTION_FORMAT;
      inputs->motion_vectors.state = (unsigned)VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      inputs->motion_vectors.width = t->width;
      inputs->motion_vectors.height = t->height;
      inputs->depth.image = (uint64_t)t->depth.image;
      inputs->depth.view = (uint64_t)t->depth_only;
      inputs->depth.format = (unsigned)vk.depth_format;
      inputs->depth.state = (unsigned)VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
      inputs->depth.width = t->width;
      inputs->depth.height = t->height;
   }
   if (picture)
      vk.iface->set_image(vk.iface->handle, &t->handoff, 0, NULL, VK_QUEUE_FAMILY_IGNORED);
   vk.cur = NULL;
   vk.target = NULL;
}

/* --- textures --- */

static vk_staging *staging_make(vk_sync *s, unsigned capacity)
{
   vk_staging *st = (vk_staging *)calloc(1, sizeof(*st));
   if (!st)
      return NULL;
   st->capacity = capacity;
   if (!buffer_make(&st->buffer, st->capacity, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false))
   {
      buffer_free(&st->buffer);
      free(st);
      return NULL;
   }
   st->next = s->staging;
   s->staging = st;
   return st;
}

/* @size bytes of this frame's staging memory */
static void *staging_take(unsigned size, VkBuffer *buffer, VkDeviceSize *offset)
{
   vk_sync *s = vk.cur;
   vk_staging *st;
   size = (size + 15u) & ~15u;
   for (st = s->staging; st; st = st->next)
   {
      if (st->capacity - st->used >= size)
         break;
   }
   if (!st)
   {
      /* a level's load of textures needs more chunks than a frame of
       * play ever does (the lightmaps a frame's lights change fit the
       * one each starts with): made here, and kept */
      st = staging_make(s, size > STAGING_CHUNK ? size : STAGING_CHUNK);
      if (!st)
         return NULL;
   }
   *buffer = st->buffer.buffer;
   *offset = st->used;
   st->used += size;
   return (unsigned char *)st->buffer.mapped + *offset;
}

static void texture_barrier(VkImage image, unsigned level, unsigned levels, VkImageLayout from, VkImageLayout to)
{
   VkImageMemoryBarrier b;
   VkPipelineStageFlags src, dst;
   memset(&b, 0, sizeof(b));
   b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
   b.oldLayout = from;
   b.newLayout = to;
   b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   b.image = image;
   b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   b.subresourceRange.baseMipLevel = level;
   b.subresourceRange.levelCount = levels;
   b.subresourceRange.layerCount = 1;
   if (to == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
   {
      b.srcAccessMask = from == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_SHADER_READ_BIT;
      b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      src = from == VK_IMAGE_LAYOUT_UNDEFINED ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
      dst = VK_PIPELINE_STAGE_TRANSFER_BIT;
   }
   else
   {
      b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
      src = VK_PIPELINE_STAGE_TRANSFER_BIT;
      dst = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
   }
   vk.f.CmdPipelineBarrier(vk.cur->cmd, src, dst, 0, 0, NULL, 0, NULL, 1, &b);
}

static void texture_copy(vk_texture *t, unsigned level, unsigned x, unsigned y, unsigned width, unsigned height,
      const uint32_t *pixels, VkImageLayout from)
{
   VkBufferImageCopy region;
   VkBuffer buffer;
   VkDeviceSize offset;
   void *dst = staging_take(width * height * 4, &buffer, &offset);
   if (!dst)
      return;
   memcpy(dst, pixels, (size_t)width * height * 4);
   texture_barrier(t->image.image, level, 1, from, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
   memset(&region, 0, sizeof(region));
   region.bufferOffset = offset;
   region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   region.imageSubresource.mipLevel = level;
   region.imageSubresource.layerCount = 1;
   region.imageOffset.x = (int32_t)x;
   region.imageOffset.y = (int32_t)y;
   region.imageExtent.width = width;
   region.imageExtent.height = height;
   region.imageExtent.depth = 1;
   vk.f.CmdCopyBufferToImage(vk.cur->cmd, buffer, t->image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
   texture_barrier(t->image.image, level, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

static void texture_retire(vk_texture *t)
{
   vk_sync *s = vk.cur;
   if (!t->image.image)
      return;
   if (s && s->garbage_count < MAX_GARBAGE)
   {
      /* frames already handed over may still draw with it: freed when
       * this frame's fence has signalled */
      memset(&s->garbage[s->garbage_count], 0, sizeof(vk_garbage));
      s->garbage[s->garbage_count].image = t->image;
      s->garbage[s->garbage_count].set = t->set;
      s->garbage_count++;
   }
   else if (!s && vk.orphans && vk.orphan_count < MAX_GARBAGE)
   {
      vk.orphans[vk.orphan_count].image = t->image;
      vk.orphans[vk.orphan_count].set = t->set;
      vk.orphan_count++;
   }
   else
   {
      /* (more retired in a frame than any level has textures) */
      vk.f.DeviceWaitIdle(vk.device);
      image_free(&t->image);
      if (t->set)
         vk.f.FreeDescriptorSets(vk.device, vk.descriptors, 1, &t->set);
   }
   memset(t, 0, sizeof(*t));
}

/* --- what stays: a level's geometry --- */

/* (frames already handed over may still draw from it: freed when this
 * frame's fence has signalled) */
static void buffer_retire(vk_buffer *b)
{
   vk_sync *s = vk.cur;
   if (!b->buffer)
      return;
   if (s->garbage_count < MAX_GARBAGE)
   {
      vk_garbage *g = &s->garbage[s->garbage_count++];
      memset(g, 0, sizeof(*g));
      g->buffer = *b;
   }
   else
   {
      vk.f.DeviceWaitIdle(vk.device);
      buffer_free(b);
   }
   memset(b, 0, sizeof(*b));
}

static unsigned vulkan_shaders(void)
{
   return (1u << RHI_SHADER_WARP) | (1u << RHI_SHADER_MODEL) | (1u << RHI_SHADER_PARTICLE);
}

static bool vulkan_fixed_begin(size_t vertex_bytes, size_t indices, void **vertices, uint32_t **index)
{
   if (!vk.cur)
      return false;
   buffer_retire(&vk.fixed_vertices);
   buffer_retire(&vk.fixed_indices);
   buffer_free(&vk.fixed_staging);
   vk.fixed_vertex_bytes = (vertex_bytes + 3) & ~(size_t)3;
   vk.fixed_index_bytes = indices * sizeof(uint32_t);
   if (!buffer_make(&vk.fixed_staging, vk.fixed_vertex_bytes + vk.fixed_index_bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false))
   {
      buffer_free(&vk.fixed_staging);
      return false;
   }
   *vertices = vk.fixed_staging.mapped;
   *index = (uint32_t *)(void *)((unsigned char *)vk.fixed_staging.mapped + vk.fixed_vertex_bytes);
   return true;
}

static bool vulkan_fixed_end(void)
{
   VkBufferCopy copy;
   VkMemoryBarrier b;
   if (!vk.cur || !vk.fixed_staging.buffer)
      return false;
   if (!buffer_make(&vk.fixed_vertices, vk.fixed_vertex_bytes,
            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, true)
         || !buffer_make(&vk.fixed_indices, vk.fixed_index_bytes,
            VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, true))
   {
      buffer_free(&vk.fixed_vertices);
      buffer_free(&vk.fixed_indices);
      buffer_free(&vk.fixed_staging);
      return false;
   }
   pass_close();
   memset(&copy, 0, sizeof(copy));
   copy.size = vk.fixed_vertex_bytes;
   vk.f.CmdCopyBuffer(vk.cur->cmd, vk.fixed_staging.buffer, vk.fixed_vertices.buffer, 1, &copy);
   copy.srcOffset = vk.fixed_vertex_bytes;
   copy.size = vk.fixed_index_bytes;
   vk.f.CmdCopyBuffer(vk.cur->cmd, vk.fixed_staging.buffer, vk.fixed_indices.buffer, 1, &copy);
   memset(&b, 0, sizeof(b));
   b.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
   b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
   b.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT;
   vk.f.CmdPipelineBarrier(vk.cur->cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, 0,
         1, &b, 0, NULL, 0, NULL);
   buffer_retire(&vk.fixed_staging);
   return true;
}

static void vulkan_texture_image(unsigned slot, unsigned width, unsigned height, unsigned levels, const uint32_t *pixels)
{
   vk_texture *t = &vk.textures[slot];
   VkImageLayout from = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
   unsigned level;
   if (!vk.cur)
      return;
   /* copies are not allowed inside a render pass */
   pass_close();
   if (t->width != width || t->height != height || t->levels != levels)
   {
      VkDescriptorImageInfo image;
      VkWriteDescriptorSet write;
      texture_retire(t);
      if (!image_make(&t->image, COLOR_FORMAT, width, height, levels,
               VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, true)
            || !set_allocate(vk.layout_texture, &t->set))
      {
         image_free(&t->image);
         memset(t, 0, sizeof(*t));
         return;
      }
      image.sampler = VK_NULL_HANDLE;
      image.imageView = t->image.view;
      image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      memset(&write, 0, sizeof(write));
      write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      write.dstSet = t->set;
      write.descriptorCount = 1;
      write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
      write.pImageInfo = &image;
      vk.f.UpdateDescriptorSets(vk.device, 1, &write, 0, NULL);
      t->width = width;
      t->height = height;
      t->levels = levels;
      from = VK_IMAGE_LAYOUT_UNDEFINED;
   }
   for (level = 0; level < levels; level++)
   {
      texture_copy(t, level, 0, 0, width, height, pixels, from);
      pixels += (size_t)width * height;
      width = width > 1 ? width / 2 : 1;
      height = height > 1 ? height / 2 : 1;
   }
}

static void vulkan_texture_sub(unsigned slot, unsigned x, unsigned y, unsigned width, unsigned height, const uint32_t *pixels)
{
   vk_texture *t = &vk.textures[slot];
   if (!vk.cur || !t->image.image)
      return;
   pass_close();
   texture_copy(t, 0, x, y, width, height, pixels, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

static void vulkan_texture_free(unsigned slot)
{
   texture_retire(&vk.textures[slot]);
}

/* --- drawing --- */

static void vulkan_clear(unsigned mask, const float *color, const int *rect)
{
   VkClearAttachment att[2];
   VkClearRect area;
   unsigned count = 0;
   vk_sync *s = vk.cur;
   if (!s)
      return;
   pass_ensure();
   memset(att, 0, sizeof(att));
   if (mask & RHI_CLEAR_COLOR)
   {
      att[count].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      att[count].colorAttachment = 0;
      memcpy(att[count].clearValue.color.float32, color, 4 * sizeof(float));
      count++;
   }
   if (mask & (RHI_CLEAR_DEPTH | RHI_CLEAR_STENCIL))
   {
      if (mask & RHI_CLEAR_DEPTH)
         att[count].aspectMask |= VK_IMAGE_ASPECT_DEPTH_BIT;
      if (mask & RHI_CLEAR_STENCIL)
         att[count].aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
      att[count].clearValue.depthStencil.depth = 1.0f;
      att[count].clearValue.depthStencil.stencil = 1;
      count++;
   }
   if (!count)
      return;
   memset(&area, 0, sizeof(area));
   area.layerCount = 1;
   if (rect)
   {
      area.rect.offset.x = rect[0];
      area.rect.offset.y = rect[1];
      area.rect.extent.width = (uint32_t)rect[2];
      area.rect.extent.height = (uint32_t)rect[3];
   }
   else
   {
      area.rect.extent.width = vk.target->width;
      area.rect.extent.height = vk.target->height;
   }
   vk.f.CmdClearAttachments(s->cmd, count, att, 1, &area);
}

/* The vertices and indices @d is drawn with, where the last one's are not
 * the same */
static void streams_bind(const rhi_draw_t *d)
{
   vk_sync *s = vk.cur;
   VkBuffer buffers[VERTEX_BINDINGS];
   VkDeviceSize offsets[VERTEX_BINDINGS];
   unsigned i;
   if (d->shader == RHI_SHADER_MODEL || d->shader == RHI_SHADER_PARTICLE)
   {
      const unsigned count = vertex_layouts[d->shader].bindings;
      for (i = 0; i < count; i++)
      {
         buffers[i] = i && d->shader == RHI_SHADER_PARTICLE ? s->vertices.buffer : vk.fixed_vertices.buffer;
         offsets[i] = d->streams[i];
      }
      vk.f.CmdBindVertexBuffers(s->cmd, 0, count, buffers, offsets);
      vk.bound_vertices = -1;
   }
   else if (vk.bound_vertices != d->fixed)
   {
      buffers[0] = d->fixed ? vk.fixed_vertices.buffer : s->vertices.buffer;
      offsets[0] = 0;
      vk.f.CmdBindVertexBuffers(s->cmd, 0, 1, buffers, offsets);
      vk.bound_vertices = d->fixed;
   }
   i = d->shader == RHI_SHADER_MODEL;
   if (d->shader != RHI_SHADER_PARTICLE && vk.bound_indices != (int)i)
   {
      vk.f.CmdBindIndexBuffer(s->cmd, i ? vk.fixed_indices.buffer : s->indices.buffer, 0, VK_INDEX_TYPE_UINT32);
      vk.bound_indices = (int)i;
   }
}

static void vulkan_draw(const rhi_draw_t *d)
{
   vk_sync *s = vk.cur;
   const vk_texture *t;
   VkPipeline pipeline;
   VkViewport viewport;
   VkRect2D scissor;
   uint32_t offset;
   if (!s || vk.draws >= RHI_MAX_BATCHES)
      return;
   t = &vk.textures[d->texture];
   if (!t->set)
      t = &vk.textures[RHI_TEX_WHITE];
   pipeline = vk.pipelines[vk.target->motion ? 1 : 0][d->shader][d->key & (RHI_KEY_COUNT - 1)];
   if (!t->set || !pipeline || d->scissor[2] <= 0 || d->scissor[3] <= 0)
      return;
   pass_ensure();
   if (pipeline != vk.bound_pipeline)
   {
      vk.f.CmdBindPipeline(s->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
      vk.bound_pipeline = pipeline;
   }
   viewport.x = d->viewport[0];
   viewport.y = d->viewport[1];
   viewport.width = d->viewport[2];
   viewport.height = d->viewport[3];
   viewport.minDepth = d->depth_min;
   viewport.maxDepth = d->depth_max;
   vk.f.CmdSetViewport(s->cmd, 0, 1, &viewport);
   scissor.offset.x = d->scissor[0];
   scissor.offset.y = d->scissor[1];
   scissor.extent.width = (uint32_t)d->scissor[2];
   scissor.extent.height = (uint32_t)d->scissor[3];
   vk.f.CmdSetScissor(s->cmd, 0, 1, &scissor);

   offset = vk.draws * CONSTANT_STRIDE;
   memcpy((unsigned char *)s->constants.mapped + offset, d->constants, sizeof(d->constants));
   if (d->more_rows)
      memcpy((unsigned char *)s->constants.mapped + offset + sizeof(d->constants), d->more, d->more_rows * 4 * sizeof(float));
   vk.f.CmdBindDescriptorSets(s->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.layout, 0, 1, &s->constants_set, 1, &offset);
   if (t->set != vk.bound_texture)
   {
      vk.f.CmdBindDescriptorSets(s->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.layout, 1, 1, &t->set, 0, NULL);
      vk.bound_texture = t->set;
   }
   if (vk.sampler_sets[d->sampler] != vk.bound_sampler)
   {
      vk.f.CmdBindDescriptorSets(s->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.layout, 2, 1, &vk.sampler_sets[d->sampler], 0, NULL);
      vk.bound_sampler = vk.sampler_sets[d->sampler];
   }
   streams_bind(d);
   if (d->shader == RHI_SHADER_PARTICLE)
      vk.f.CmdDraw(s->cmd, d->vertex_count, d->instances, 0, 0);
   else
      vk.f.CmdDrawIndexed(s->cmd, d->index_count, 1, d->first_index, 0, 0);
   vk.draws += (unsigned)((sizeof(d->constants) + d->more_rows * 4 * sizeof(float) + CONSTANT_STRIDE - 1) / CONSTANT_STRIDE);
}

/* --- the context --- */

static void vulkan_destroy(void)
{
   unsigned i, m, k;
   if (!vk.device)
   {
      memset(&vk, 0, sizeof(vk));
      return;
   }
   vk.f.DeviceWaitIdle(vk.device);
   for (i = 0; i < MAX_SYNC; i++)
   {
      if (vk.sync[i].made)
         sync_free(&vk.sync[i]);
      sync_targets_free(&vk.targets[i]);
   }
   for (i = 0; i < RHI_MAX_TEXTURES; i++)
      image_free(&vk.textures[i].image);
   for (i = 0; i < vk.orphan_count; i++)
      image_free(&vk.orphans[i].image);
   free(vk.orphans);
   pool_free();
   buffer_free(&vk.fixed_vertices);
   buffer_free(&vk.fixed_indices);
   buffer_free(&vk.fixed_staging);
   for (m = 0; m < 2; m++)
      for (k = 0; k < RHI_SHADER_COUNT; k++)
         for (i = 0; i < RHI_KEY_COUNT; i++)
            if (vk.pipelines[m][k][i])
               vk.f.DestroyPipeline(vk.device, vk.pipelines[m][k][i], NULL);
   for (i = 0; i < RHI_SAMPLER_COUNT; i++)
      if (vk.samplers[i])
         vk.f.DestroySampler(vk.device, vk.samplers[i], NULL);
   if (vk.cache)
      vk.f.DestroyPipelineCache(vk.device, vk.cache, NULL);
   for (i = 0; i < RHI_SHADER_COUNT; i++)
      if (vk.vs[i])
         vk.f.DestroyShaderModule(vk.device, vk.vs[i], NULL);
   if (vk.fs)
      vk.f.DestroyShaderModule(vk.device, vk.fs, NULL);
   if (vk.fs_motion)
      vk.f.DestroyShaderModule(vk.device, vk.fs_motion, NULL);
   if (vk.descriptors)
      vk.f.DestroyDescriptorPool(vk.device, vk.descriptors, NULL);
   if (vk.layout)
      vk.f.DestroyPipelineLayout(vk.device, vk.layout, NULL);
   if (vk.layout_constants)
      vk.f.DestroyDescriptorSetLayout(vk.device, vk.layout_constants, NULL);
   if (vk.layout_texture)
      vk.f.DestroyDescriptorSetLayout(vk.device, vk.layout_texture, NULL);
   if (vk.layout_sampler)
      vk.f.DestroyDescriptorSetLayout(vk.device, vk.layout_sampler, NULL);
   for (m = 0; m < 2; m++)
      for (i = 0; i < 2; i++)
         if (vk.pass[m][i])
            vk.f.DestroyRenderPass(vk.device, vk.pass[m][i], NULL);
   memset(&vk, 0, sizeof(vk));
}

static bool module_make(const uint32_t *words, size_t bytes, VkShaderModule *out)
{
   VkShaderModuleCreateInfo info;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
   info.codeSize = bytes;
   info.pCode = words; /* handed over in place */
   return vk.f.CreateShaderModule(vk.device, &info, NULL, out) == VK_SUCCESS;
}

static bool vulkan_make(void)
{
   static const VkFormat depth_formats[3] =
   {
      VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D16_UNORM_S8_UINT
   };
   VkDescriptorPoolSize sizes[3];
   VkDescriptorPoolCreateInfo pool;
   VkDescriptorSetLayout layouts[3];
   VkPipelineLayoutCreateInfo layout;
   VkPipelineCacheCreateInfo cache;
   unsigned i, m, n, k;

   vk.orphans = (vk_garbage *)calloc(MAX_GARBAGE, sizeof(vk_garbage));
   if (!vk.orphans)
      return false;
   vk.depth_format = VK_FORMAT_UNDEFINED;
   for (i = 0; i < 3; i++)
   {
      VkFormatProperties props;
      vk.f.GetPhysicalDeviceFormatProperties(vk.iface->gpu, depth_formats[i], &props);
      if ((props.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
            && (props.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT))
      {
         vk.depth_format = depth_formats[i];
         break;
      }
   }
   if (vk.depth_format == VK_FORMAT_UNDEFINED)
      return false;
   for (m = 0; m < 2; m++)
      for (i = 0; i < 2; i++)
         if (!pass_make(m != 0, i != 0, &vk.pass[m][i]))
            return false;
   if (!set_layout_make(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, &vk.layout_constants)
         || !set_layout_make(VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_SHADER_STAGE_FRAGMENT_BIT, &vk.layout_texture)
         || !set_layout_make(VK_DESCRIPTOR_TYPE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT, &vk.layout_sampler))
      return false;
   layouts[0] = vk.layout_constants;
   layouts[1] = vk.layout_texture;
   layouts[2] = vk.layout_sampler;
   memset(&layout, 0, sizeof(layout));
   layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   layout.setLayoutCount = 3;
   layout.pSetLayouts = layouts;
   if (vk.f.CreatePipelineLayout(vk.device, &layout, NULL, &vk.layout) != VK_SUCCESS)
      return false;

   sizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
   sizes[0].descriptorCount = MAX_SYNC;
   sizes[1].type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
   sizes[1].descriptorCount = RHI_MAX_TEXTURES * 2;
   sizes[2].type = VK_DESCRIPTOR_TYPE_SAMPLER;
   sizes[2].descriptorCount = RHI_SAMPLER_COUNT;
   memset(&pool, 0, sizeof(pool));
   pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
   pool.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
   pool.maxSets = MAX_SYNC + RHI_MAX_TEXTURES * 2 + RHI_SAMPLER_COUNT;
   pool.poolSizeCount = 3;
   pool.pPoolSizes = sizes;
   if (vk.f.CreateDescriptorPool(vk.device, &pool, NULL, &vk.descriptors) != VK_SUCCESS)
      return false;

   for (i = 0; i < RHI_SAMPLER_COUNT; i++)
   {
      VkDescriptorImageInfo image;
      VkWriteDescriptorSet write;
      if (!sampler_make(i, &vk.samplers[i]) || !set_allocate(vk.layout_sampler, &vk.sampler_sets[i]))
         return false;
      memset(&image, 0, sizeof(image));
      image.sampler = vk.samplers[i];
      memset(&write, 0, sizeof(write));
      write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      write.dstSet = vk.sampler_sets[i];
      write.descriptorCount = 1;
      write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
      write.pImageInfo = &image;
      vk.f.UpdateDescriptorSets(vk.device, 1, &write, 0, NULL);
   }

   if (!module_make(q2_vs_warp_spv, sizeof(q2_vs_warp_spv), &vk.vs[RHI_SHADER_WARP])
         || !module_make(q2_vs_model_spv, sizeof(q2_vs_model_spv), &vk.vs[RHI_SHADER_MODEL])
         || !module_make(q2_vs_particle_spv, sizeof(q2_vs_particle_spv), &vk.vs[RHI_SHADER_PARTICLE])
         || !module_make(q2_vs_spv, sizeof(q2_vs_spv), &vk.vs[RHI_SHADER_BASE]) || !module_make(q2_fs_spv, sizeof(q2_fs_spv), &vk.fs)
         || !module_make(q2_fs_motion_spv, sizeof(q2_fs_motion_spv), &vk.fs_motion))
      return false;
   memset(&cache, 0, sizeof(cache));
   cache.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
   if (vk.f.CreatePipelineCache(vk.device, &cache, NULL, &vk.cache) != VK_SUCCESS)
      return false;
   /* every pipeline a frame can ask for, before the first frame */
   for (m = 0; m < 2; m++)
      for (k = 0; k < RHI_SHADER_COUNT; k++)
         for (i = 0; i < RHI_KEY_COUNT; i++)
            if (RHI_SHADER_KEY_VALID(k, i) && !pipeline_make(m != 0, k, i, &vk.pipelines[m][k][i]))
               return false;
   /* ...and what frames are recorded with: one for each sync index the
    * frontend has, and one more for a frame begun before the last of
    * those is back */
   m = vk.iface->get_sync_index_mask(vk.iface->handle);
   for (i = 0, n = 1; i < MAX_SYNC; i++)
      if (m & (1u << i))
         n++;
   for (i = 0; i < n && i < MAX_SYNC; i++)
      if (!sync_make(&vk.sync[i]))
         return false;
   return true;
}

static bool vulkan_reset(retro_environment_t env, retro_log_printf_t log)
{
   const struct retro_hw_render_interface_vulkan *iface = NULL;
   memset(&vk, 0, sizeof(vk));
   if (!env(RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE, (void *)&iface) || !iface
         || iface->interface_type != RETRO_HW_RENDER_INTERFACE_VULKAN
         || iface->interface_version < 5)
   {
      if (log)
         log(RETRO_LOG_ERROR, "[vulkan] no usable render interface from the frontend\n");
      return false;
   }
   vk.iface = iface;
   vk.log = log;
   vk.device = iface->device;
#define X(name) \
   vk.f.name = (PFN_vk##name)iface->get_device_proc_addr(iface->device, "vk" #name); \
   if (!vk.f.name) { memset(&vk, 0, sizeof(vk)); return false; }
   VK_DEVICE_FUNCS(X)
#undef X
   vk.f.GetPhysicalDeviceMemoryProperties = (PFN_vkGetPhysicalDeviceMemoryProperties)
      iface->get_instance_proc_addr(iface->instance, "vkGetPhysicalDeviceMemoryProperties");
   vk.f.GetPhysicalDeviceFormatProperties = (PFN_vkGetPhysicalDeviceFormatProperties)
      iface->get_instance_proc_addr(iface->instance, "vkGetPhysicalDeviceFormatProperties");
   if (!vk.f.GetPhysicalDeviceMemoryProperties || !vk.f.GetPhysicalDeviceFormatProperties)
   {
      memset(&vk, 0, sizeof(vk));
      return false;
   }
   vk.f.GetPhysicalDeviceMemoryProperties(iface->gpu, &vk.memory);
   if (!vulkan_make())
   {
      if (log)
         log(RETRO_LOG_ERROR, "[vulkan] could not make the renderer's objects\n");
      vulkan_destroy();
      return false;
   }
   return true;
}

static void vulkan_setup(struct retro_hw_render_callback *cb, retro_environment_t env)
{
   (void)env;
   cb->context_type = RETRO_HW_CONTEXT_VULKAN;
   cb->version_major = VK_MAKE_VERSION(1, 0, 18);
   cb->version_minor = 0;
}

const rhi_backend_t rhi_backend_vulkan =
{
   "vulkan",
   RETRO_HW_CONTEXT_VULKAN,
   RHI_CAP_CLIP_Y_DOWN | RHI_CAP_UPSCALER,
   vulkan_setup,
   vulkan_reset,
   vulkan_destroy,
   vulkan_frame_begin,
   vulkan_frame_ready,
   vulkan_frame_end,
   vulkan_texture_image,
   vulkan_texture_sub,
   vulkan_texture_free,
   vulkan_clear,
   vulkan_draw,
   NULL,
   vulkan_shaders,
   vulkan_fixed_begin,
   vulkan_fixed_end
};

#endif
