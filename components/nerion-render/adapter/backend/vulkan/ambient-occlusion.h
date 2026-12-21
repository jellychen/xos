/**
 * @file ambient-occlusion.h
 * @brief Schedules the Vulkan contact obscurance stages over the scene's opaque guides.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_AMBIENT_OCCLUSION_H
#define NXR_RENDER_ADAPTER_VULKAN_AMBIENT_OCCLUSION_H

#include "composite-pipeline.h"

namespace XOS::Nerion::Detail {

struct DrawPass;
struct Frame;
struct VulkanFrameSlot;

/**
 * @brief Own cached gather, filter and ambient resolve pipelines for a Vulkan device.
 */
class VulkanAmbientOcclusion final {
public:

    /**
     * @brief Bind the renderer's logical device for native resources.
     */
    explicit VulkanAmbientOcclusion(const VulkanContext& context);

    /**
     * @brief Prepare screen inputs and share downsampled color attachments by extent.
     * @param frame Planned opaque scenes with AO enabled.
     * @param slot Fenced scratch and descriptor owner for this submission.
     */
    void Prepare(const Frame& frame, VulkanFrameSlot& slot);

    /**
     * @brief Resolve the prepared scene's ambient occlusion before rendering its transparent draws.
     * @param frame Frame providing camera projection parameters.
     * @param pass Scene containing opaque positions, normals and ambient radiance.
     * @param slot Prepared Vulkan resources and recording command buffer.
     * @param index Index among the submission's AO-enabled scene passes.
     */
    void Encode(const Frame& frame, const DrawPass& pass, VulkanFrameSlot& slot, std::size_t index);

private:

    /**
     * @brief Device and memory allocator used when an extent first appears.
     */
    const VulkanContext& context_;

    /**
     * @brief Cache variants in the order gather, bilateral filter and subtractive resolve.
     */
    std::array<VulkanCompositePipeline, 3> stages_;
};

}  // namespace XOS::Nerion::Detail
#endif
