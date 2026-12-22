/**
 * @file vulkan-composition.h
 * @brief Present transparent Vulkan frames on opaque-only Win32 WSI implementations.
 */
#ifndef NXR_PLATFORM_WINDOWS_VULKAN_COMPOSITION_H
#define NXR_PLATFORM_WINDOWS_VULKAN_COMPOSITION_H

#include "../../core/pixel-size.h"
#include <vulkan/vulkan_core.h>
#include <memory>

namespace XOS::Nerion::Detail {

class VulkanContext;

// The caller drains the rendering queue before resize or destruction.
class VulkanComposition final {
public:
    VulkanComposition(const VulkanContext& context, void* window);
    ~VulkanComposition();

    [[nodiscard]] bool Alive() const noexcept;
    void Resize(PixelSize size);
    [[nodiscard]] VkImage BeginCopy(VkCommandBuffer commands) const;
    void EndCopy(VkCommandBuffer commands) const;
    [[nodiscard]] const void* Submission() const noexcept;
    void Present();

private:
    struct State;
    std::unique_ptr<State> state_;
};

}  // namespace XOS::Nerion::Detail
#endif
