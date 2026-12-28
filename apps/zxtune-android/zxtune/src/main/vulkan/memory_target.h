/**
 *
 * @file
 *
 * @brief Oscilloscope rendering into memory (video export)
 *
 * @author vitamin.caig@gmail.com
 *
 **/

#pragma once

#include "apps/zxtune-android/zxtune/src/main/vulkan/renderer.h"

#include <memory>

namespace VulkanScope
{
  /*
   * The same renderer as on screen draws into own image, which is copied into host visible buffer by the same
   * submission. Start() returns immediately, so caller draws other parts of picture while GPU works, then Finish()
   * waits and copies pixels.
   */
  class Offscreen
  {
  public:
    Offscreen(std::unique_ptr<Device> device, uint32_t width, uint32_t height);
    ~Offscreen();

    Offscreen(const Offscreen&) = delete;
    Offscreen& operator=(const Offscreen&) = delete;

    ScopeRenderer& Renderer()
    {
      return *Scope;
    }

    const Device& Dev() const
    {
      return *Owned;
    }

    void Start(const int16_t* samples, uint32_t channels, uint32_t points, int gainPercent, const float* shapes,
               uint32_t shapesCount, int64_t nanos = 0);

    //! RGBA rows of width * 4 bytes copied with target's stride
    void Finish(uint8_t* target, std::size_t stride);

  private:
    const std::unique_ptr<Device> Owned;
    const Api& Vk;
    const VkExtent2D Extent;
    VkImage Image = VK_NULL_HANDLE;
    VkDeviceMemory ImageMemory = VK_NULL_HANDLE;
    VkBuffer Buffer = VK_NULL_HANDLE;
    VkDeviceMemory BufferMemory = VK_NULL_HANDLE;
    bool Coherent = false;
    void* Mapped = nullptr;
    VkCommandPool Pool = VK_NULL_HANDLE;
    VkCommandBuffer Copy = VK_NULL_HANDLE;
    VkFence Fence = VK_NULL_HANDLE;
    VkSemaphore Rendered = VK_NULL_HANDLE;
    bool Pending = false;
    std::unique_ptr<ScopeRenderer> Scope;
  };
}  // namespace VulkanScope
