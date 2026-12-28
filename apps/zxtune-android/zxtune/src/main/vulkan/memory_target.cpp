/**
 *
 * @file
 *
 * @brief Oscilloscope rendering into memory implementation
 *
 * @author vitamin.caig@gmail.com
 *
 **/

#include "apps/zxtune-android/zxtune/src/main/vulkan/memory_target.h"

#include <cstring>

namespace VulkanScope
{
  // as video encoder's input
  const VkFormat OFFSCREEN_FORMAT = VK_FORMAT_R8G8B8A8_UNORM;

  Offscreen::Offscreen(std::unique_ptr<Device> device, uint32_t width, uint32_t height)
    : Owned(std::move(device))
    , Vk(Owned->Vk())
    , Extent{width, height}
  {
    const auto dev = Owned->Handle();
    {
      VkImageCreateInfo info = {};
      info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
      info.imageType = VK_IMAGE_TYPE_2D;
      info.format = OFFSCREEN_FORMAT;
      info.extent = {width, height, 1};
      info.mipLevels = 1;
      info.arrayLayers = 1;
      info.samples = VK_SAMPLE_COUNT_1_BIT;
      info.tiling = VK_IMAGE_TILING_OPTIMAL;
      info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
      Check(Vk.vkCreateImage(dev, &info, nullptr, &Image), "vkCreateImage");
      VkMemoryRequirements req = {};
      Vk.vkGetImageMemoryRequirements(dev, Image, &req);
      VkMemoryAllocateInfo alloc = {};
      alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
      alloc.allocationSize = req.size;
      alloc.memoryTypeIndex = Owned->FindMemory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
      Check(Vk.vkAllocateMemory(dev, &alloc, nullptr, &ImageMemory), "vkAllocateMemory");
      Check(Vk.vkBindImageMemory(dev, Image, ImageMemory, 0), "vkBindImageMemory");
    }
    {
      VkBufferCreateInfo info = {};
      info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
      info.size = VkDeviceSize(width) * height * 4;
      info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
      Check(Vk.vkCreateBuffer(dev, &info, nullptr, &Buffer), "vkCreateBuffer");
      VkMemoryRequirements req = {};
      Vk.vkGetBufferMemoryRequirements(dev, Buffer, &req);
      VkMemoryAllocateInfo alloc = {};
      alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
      alloc.allocationSize = req.size;
      // cached memory is much faster to read by CPU, coherent one doesn't require invalidation
      alloc.memoryTypeIndex = Owned->FindMemory(req.memoryTypeBits,
                                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                                VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
      Check(Vk.vkAllocateMemory(dev, &alloc, nullptr, &BufferMemory), "vkAllocateMemory");
      Check(Vk.vkBindBufferMemory(dev, Buffer, BufferMemory, 0), "vkBindBufferMemory");
      Check(Vk.vkMapMemory(dev, BufferMemory, 0, VK_WHOLE_SIZE, 0, &Mapped), "vkMapMemory");
    }
    {
      VkCommandPoolCreateInfo info = {};
      info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
      info.queueFamilyIndex = Owned->QueueFamily();
      Check(Vk.vkCreateCommandPool(dev, &info, nullptr, &Pool), "vkCreateCommandPool");
      VkCommandBufferAllocateInfo alloc = {};
      alloc.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      alloc.commandPool = Pool;
      alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      alloc.commandBufferCount = 1;
      Check(Vk.vkAllocateCommandBuffers(dev, &alloc, &Copy), "vkAllocateCommandBuffers");
      // prerecorded once: render pass leaves image in transfer source layout
      VkCommandBufferBeginInfo begin = {};
      begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
      Check(Vk.vkBeginCommandBuffer(Copy, &begin), "vkBeginCommandBuffer");
      VkImageMemoryBarrier toCopy = {};
      toCopy.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
      toCopy.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
      toCopy.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
      toCopy.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      toCopy.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      toCopy.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      toCopy.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      toCopy.image = Image;
      toCopy.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      Vk.vkCmdPipelineBarrier(Copy, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                              0, nullptr, 0, nullptr, 1, &toCopy);
      VkBufferImageCopy region = {};
      region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      region.imageExtent = {width, height, 1};
      Vk.vkCmdCopyImageToBuffer(Copy, Image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, Buffer, 1, &region);
      VkBufferMemoryBarrier toHost = {};
      toHost.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
      toHost.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      toHost.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
      toHost.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      toHost.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      toHost.buffer = Buffer;
      toHost.size = VK_WHOLE_SIZE;
      Vk.vkCmdPipelineBarrier(Copy, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1,
                              &toHost, 0, nullptr);
      Check(Vk.vkEndCommandBuffer(Copy), "vkEndCommandBuffer");
    }
    {
      VkFenceCreateInfo info = {};
      info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
      Check(Vk.vkCreateFence(dev, &info, nullptr, &Fence), "vkCreateFence");
      VkSemaphoreCreateInfo sem = {};
      sem.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
      Check(Vk.vkCreateSemaphore(dev, &sem, nullptr, &Rendered), "vkCreateSemaphore");
    }
    Scope = std::make_unique<ScopeRenderer>(*Owned, OFFSCREEN_FORMAT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    Scope->SetTargets({Image}, Extent, Rotation::NONE);
  }

  Offscreen::~Offscreen()
  {
    const auto dev = Owned->Handle();
    Vk.vkDeviceWaitIdle(dev);
    Scope.reset();
    Vk.vkDestroySemaphore(dev, Rendered, nullptr);
    Vk.vkDestroyFence(dev, Fence, nullptr);
    Vk.vkDestroyCommandPool(dev, Pool, nullptr);
    Vk.vkUnmapMemory(dev, BufferMemory);
    Vk.vkDestroyBuffer(dev, Buffer, nullptr);
    Vk.vkFreeMemory(dev, BufferMemory, nullptr);
    Vk.vkDestroyImage(dev, Image, nullptr);
    Vk.vkFreeMemory(dev, ImageMemory, nullptr);
  }

  void Offscreen::Start(const int16_t* samples, uint32_t channels, uint32_t points, int gainPercent,
                        const float* shapes, uint32_t shapesCount, int64_t nanos)
  {
    if (Pending)
    {
      throw Error("Previous picture is not finished");
    }
    Scope->Write(0, samples, channels, points, gainPercent, shapes, shapesCount, nanos);
    Scope->Submit(0, VK_NULL_HANDLE, Rendered, VK_NULL_HANDLE);
    const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo submit = {};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &Rendered;
    submit.pWaitDstStageMask = &stage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &Copy;
    Check(Vk.vkQueueSubmit(Owned->Queue(), 1, &submit, Fence), "vkQueueSubmit");
    Pending = true;
  }

  void Offscreen::Finish(uint8_t* target, std::size_t stride)
  {
    if (!Pending)
    {
      throw Error("No picture started");
    }
    Pending = false;
    Check(Vk.vkWaitForFences(Owned->Handle(), 1, &Fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
    Check(Vk.vkResetFences(Owned->Handle(), 1, &Fence), "vkResetFences");
    const auto rowBytes = std::size_t(Extent.width) * 4;
    const auto* src = static_cast<const uint8_t*>(Mapped);
    for (uint32_t row = 0; row < Extent.height; ++row)
    {
      std::memcpy(target + row * stride, src + row * rowBytes, rowBytes);
    }
  }
}  // namespace VulkanScope
