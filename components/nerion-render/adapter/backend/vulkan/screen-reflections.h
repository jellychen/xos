/**
 * @file screen-reflections.h
 * @brief Vulkan pipeline for tracing the captured opaque scene's specular reflections.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_SCREEN_REFLECTIONS_H
#define NXR_RENDER_ADAPTER_VULKAN_SCREEN_REFLECTIONS_H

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
     * @brief Trace accepted rays into the opaque scene or its alternate correction atlas.
     * @param guides Native opaque color and guide attachments.
     * @param target Writable destination with its color layout already established.
     * @param slot Recording frame slot whose depth and color layouts are ready.
     * @param index Reflection operation index among enabled scenes.
     */
    void Trace(
        const VulkanSceneTarget& guides,
        const VulkanSceneTarget& target,
        VulkanFrameSlot&         slot,
        std::size_t              index);

    /**
     * @brief Reconstruct an already-readable reflection atlas into the full-resolution scene.
     * @param target Native opaque destination color.
     * @param slot Recording frame that owns the descriptors.
     * @param index Sequential reflection operation in this slot.
     */
    void Reconstruct(const VulkanSceneTarget& target, VulkanFrameSlot& slot, std::size_t index);

private:

    /**
     * @brief Physical device context and required offset alignment for aligned scene records.
     */
    const VulkanContext& context_;
    std::size_t          alignment_{};

    /**
     * @brief One fullscreen pipeline family, cached for byte and HDR destinations.
     */
    VulkanCompositePipeline pipeline_;

    /**
     * @brief Lazily created full-resolution reconstruction pipeline.
     */
    std::optional<VulkanCompositePipeline> reconstruction_;
};

}  // namespace XOS::Nerion::Detail
#endif
