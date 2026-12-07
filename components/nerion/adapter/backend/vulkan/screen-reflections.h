/**
 * @file screen-reflections.h
 * @brief Vulkan pipeline for tracing the captured opaque scene's specular reflections.
 */

#ifndef NXR_ADAPTER_VULKAN_SCREEN_REFLECTIONS_H
#define NXR_ADAPTER_VULKAN_SCREEN_REFLECTIONS_H

#include "composite-pipeline.h"

namespace XOS::Nerion::Detail {

struct Frame;
struct VulkanFrameSlot;

/**
 * @brief Bind and resolve screen reflections using the existing opaque View attachments.
 */
class VulkanScreenReflections final {
public:

    /**
     * @brief Prepare the screen-reflection layout and native storage alignment.
     * @param context Parent Vulkan device and physical properties.
     */
    explicit VulkanScreenReflections(const VulkanContext& context);

    /**
     * @brief Update all descriptors and projection data after the frame-slot fence.
     * @param frame Recorded scene commands and their lighting state.
     * @param slot Fenced source captures, images and descriptor pools.
     */
    void Prepare(const Frame& frame, VulkanFrameSlot& slot);

    /**
     * @brief Trace and replace accepted reflection pixels in the loaded opaque scene color.
     * @param target Current scene color and guides.
     * @param slot Recording frame slot whose depth and color layouts are ready.
     * @param index Reflection operation index among enabled scenes.
     */
    void Resolve(const VulkanSceneTarget& target, VulkanFrameSlot& slot, std::size_t index);

private:

    /**
     * @brief Physical device context and per-scene data stride.
     */
    const VulkanContext& context_;
    std::size_t          stride_{};

    /**
     * @brief One fullscreen pipeline family, cached for byte and HDR destinations.
     */
    VulkanCompositePipeline pipeline_;
};

}  // namespace XOS::Nerion::Detail
#endif
