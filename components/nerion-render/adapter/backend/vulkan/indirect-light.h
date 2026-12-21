/**
 * @file indirect-light.h
 * @brief Vulkan diffuse screen-space and emissive lighting stages.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_INDIRECT_LIGHT_H
#define NXR_RENDER_ADAPTER_VULKAN_INDIRECT_LIGHT_H

#include "composite-pipeline.h"

namespace XOS::Nerion::Detail {

struct Frame;
struct DrawPass;
struct VulkanFrameSlot;

/**
 * @brief Own the Vulkan pipelines and pack their inputs into the fenced scene frame slot.
 */
class VulkanIndirectLight final {
public:

    /**
     * @brief Prepare the native pipeline and descriptor layout families.
     * @param context Logical device and memory properties of the renderer.
     */
    explicit VulkanIndirectLight(const VulkanContext& context);

    /**
     * @brief Bind each enabled opaque scene to a bounded diffuse input range.
     * @param frame Planned 3D passes and shared world-space lights.
     * @param slot Fenced descriptor and scratch owner for the submission.
     */
    void Prepare(const Frame& frame, VulkanFrameSlot& slot);

    /**
     * @brief Gather from opaque color and filter both directions in reduced space.
     * @param target Scene color already transitioned for sampling by the caller.
     * @param slot Fenced scratch and descriptors used during recording.
     * @param index Index of this diffuse-enabled stage in the frame.
     * @param guidesSampled Whether the reflection resolve already published the sampleable guides.
     */
    void Gather(
        const VulkanSceneTarget& target,
        VulkanFrameSlot&         slot,
        std::size_t              index,
        bool                     guidesSampled);

    /**
     * @brief Merge old diffuse samples in an alternate atlas whose color layout is writable.
     * @param target Staged atlas at reduced resolution, with its receiver guides in the right half.
     * @param slot Local recording context and descriptors for this submission.
     * @param index Index of the diffuse-enabled scene.
     */
    void Reproject(const VulkanSceneTarget& target, VulkanFrameSlot& slot, std::size_t index);

    /**
     * @brief Add the filtered diffuse result to the original scene color.
     * @param target Scene color returned to color-attachment layout by the caller.
     * @param slot Frame-slot descriptor and command buffer owner.
     * @param index Index of this diffuse-enabled stage in the frame.
     */
    void Resolve(const VulkanSceneTarget& target, VulkanFrameSlot& slot, std::size_t index);

private:

    /**
     * @brief Parent device and descriptor alignment for frame-local storage ranges.
     */
    const VulkanContext& context_;
    std::size_t          alignment_{};

    /**
     * @brief Gather, separable filter and additive resolve pipeline caches.
     */
    std::array<VulkanCompositePipeline, 3> stages_;

    /**
     * @brief Temporal reprojection is created on the first View that requests history.
     */
    std::optional<VulkanCompositePipeline> history_;
};

}  // namespace XOS::Nerion::Detail
#endif
