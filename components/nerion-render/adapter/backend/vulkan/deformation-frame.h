/**
 * @file deformation-frame.h
 * @brief Reuses native Vulkan pose data and descriptors behind a frame-slot fence.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_DEFORMATION_FRAME_H
#define NXR_RENDER_ADAPTER_VULKAN_DEFORMATION_FRAME_H

#include "../../draw.h"
#include "../../../core/mesh-instance-stats.h"
#include "deformed-draw.h"
#include "raster-instance-run.h"
#include "shadow-instance-batch.h"

#include <algorithm>
#include <array>
#include <unordered_map>
#include <utility>
#include <vector>

namespace XOS::Nerion::Detail {

struct Frame;
struct ShadowPlan;

/**
 * @brief Own the per-slot storage buffer and bindings for one or more deformed meshes.
 */
class VulkanDeformationFrame final {
public:

    /**
     * @brief Retain the existing device and storage buffer capacity.
     */
    explicit VulkanDeformationFrame(const VulkanContext& context);

    /**
     * @brief Release the pool and pose after the slot's GPU commands complete.
     */
    ~VulkanDeformationFrame();

    /**
     * @brief Disallows duplicating ownership of the owned Vulkan resources.
     */
    VulkanDeformationFrame(const VulkanDeformationFrame&) = delete;

    /**
     * @brief Disallows replacing the owned Vulkan resources by copy.
     */
    VulkanDeformationFrame& operator=(const VulkanDeformationFrame&) = delete;

    /**
     * @brief Reset the batch and grow its mapped pose buffer or descriptor pool if needed.
     * @param frame Packet list and shadow plans whose poses and instance runs will be bound.
     * @param layout Descriptor set layout for the deformation bindings.
     * @param stats Native placement bytes written or reused in this frame slot.
     */
    void Prepare(const Frame& frame, VkDescriptorSetLayout layout, MeshInstanceStats& stats);

    /**
     * @brief Return the compact depth draws recorded for one light atlas, in caster-run order.
     * @param plan Current frame's shadow plan.
     * @return Borrowed draw list valid until the slot is prepared again, or empty on fallback.
     */
    [[nodiscard]] std::span<const VulkanShadowInstanceBatch> ShadowBatches(
        const ShadowPlan& plan) const noexcept;

    /**
     * @brief Borrow a descriptor exposing the active delta stream and packed instance buffer.
     * @param batch Command previously returned by ShadowBatches.
     * @return The native descriptor for the depth-only vertex stage.
     */
    [[nodiscard]] VkDescriptorSet ShadowDescriptor(
        const VulkanShadowInstanceBatch& batch) const noexcept;

    /**
     * @brief Populate a planned pose range and retain its immutable attribute streams.
     * @param index Draw index in the current frame.
     * @param draw Draw providing the matrices and Morph weights for this pose.
     * @param streams Shared allocation retained by the descriptor's first pose.
     * @param skinOffset Joint attribute offset in the geometry's vector records.
     */
    void Set(
        std::size_t                          index,
        const Draw&                          draw,
        const std::shared_ptr<VulkanBuffer>& streams,
        std::uint32_t                        skinOffset);

    /**
     * @brief Publish all bindings before recording graphics commands from this prepared slot.
     */
    void CommitBindings() noexcept;

    /**
     * @brief Resolve both independent and inherited draws to their one prepared snapshot.
     * @param index Draw index in the current frame.
     * @return Active descriptor and offsets, or null for a rigid draw.
     */
    [[nodiscard]] const VulkanDeformedDraw* At(std::size_t index) const noexcept {
        if (draws_.empty()) {
            return nullptr;
        }
        const auto& source = draws_[draws_[index].pose_source_.value_or(index)];
        return source.descriptor_ ? &source : nullptr;
    }

    /**
     * @brief Select the packet preparing each distinct geometry and pose binding.
     * @param index Draw index in the current frame.
     * @return True for the owning draw, false for rigid draws and borrowed poses.
     */
    [[nodiscard]] bool NeedsPoseUpload(std::size_t index) const noexcept {
        return !draws_.empty() && draws_[index].descriptor_ != VK_NULL_HANDLE;
    }

    /**
     * @brief Start a forward scan of uploaded instance runs at a raster pass's first packet.
     * @param first Inclusive beginning of the draw pass in the frame's packet list.
     * @return Borrowed suffix containing or following the first packet.
     */
    [[nodiscard]] std::span<const VulkanRasterInstanceRun> InstanceRuns(
        std::size_t first) const noexcept;

    /**
     * @brief Borrow the instance buffer's descriptor and the geometry's deltas when needed.
     * @param batch Uploaded run containing the placements submitted by the command.
     * @return Storage binding and whether any placement in the prepared run has Morph influences.
     */
    [[nodiscard]] std::pair<VkDescriptorSet, bool> InstanceDescriptor(
        const VulkanRasterInstanceRun& batch) const noexcept;

private:

    /**
     * @brief Stage all compact shadow placements after the forward and deformation records.
     * @param frame Native frame with stable caster lists and morph records.
     * @param offset Start of the additional records in the mapped buffer, aligned to a vector.
     */
    void PrepareShadowBatches(const Frame& frame, std::size_t offset);

    /**
     * @brief Keep previously allocated native handles until this fenced slot needs more sets.
     * @param count Number of pose and instance descriptors needed by this frame.
     * @param layout Layout expected by the receiving scene shaders.
     */
    void ReserveDescriptors(std::uint32_t count, VkDescriptorSetLayout layout);

    /**
     * @brief Stage one pair of storage bindings for the slot's batched descriptor update.
     * @param descriptor Set owned by this slot's descriptor pool.
     * @param buffers Immutable geometry deltas and mutable pose or instance storage.
     */
    void QueueBindings(
        VkDescriptorSet                              descriptor,
        const std::array<VkDescriptorBufferInfo, 2>& buffers);

    /**
     * @brief Parent queue device.
     */
    const VulkanContext& context_;

    /**
     * @brief Maximum range exposed by a storage buffer descriptor.
     */
    std::size_t max_storage_{};

    /**
     * @brief Storage binding alignment for a point draw's subrange of the shared pose buffer.
     */
    std::size_t point_pose_alignment_{};

    /**
     * @brief Pool owning descriptors for the reusable frame slot.
     */
    VkDescriptorPool pool_{};

    /**
     * @brief Native handles and their layout, retained across frames that reuse this slot.
     */
    VkDescriptorSetLayout        descriptor_layout_{};
    std::vector<VkDescriptorSet> descriptors_;

    /**
     * @brief Storage descriptor records queued for one driver call after all poses are written.
     * @details The parallel vectors have the same index. Buffer pointers are set at commit.
     */
    std::vector<VkDescriptorBufferInfo> binding_buffers_;
    std::vector<VkWriteDescriptorSet>   binding_writes_;

    /**
     * @brief Host-coherent storage for pose data followed by rigid raster instances.
     */
    std::unique_ptr<VulkanBuffer> pose_;

    /**
     * @brief Previously initialized byte interval of native instance records in pose_.
     */
    std::size_t retained_instance_begin_{};
    std::size_t retained_instance_end_{};

    /**
     * @brief Bounded comparison copy used only when reading the GPU mapping would be uncached.
     */
    std::vector<std::byte> instance_mirror_;

    /**
     * @brief Per-draw retained pose bindings, allocated only if a packet has a pose.
     */
    std::vector<VulkanDeformedDraw> draws_;

    /**
     * @brief Storage-buffer descriptor for instanced batches without active Morphs.
     */
    VkDescriptorSet instances_{};

    /**
     * @brief Uploaded runs in frame packet order, with one record per native batch.
     */
    std::vector<VulkanRasterInstanceRun> instance_runs_;

    /**
     * @brief Previous packed layout, used to distinguish full records from compact ranges.
     */
    std::vector<VulkanRasterInstanceRun> previous_instance_runs_;

    /**
     * @brief Staged light-space data copied once to the same fenced pose buffer as forward draws.
     */
    std::vector<std::byte> shadow_upload_;

    /**
     * @brief Native shadow command ranges, indexed by this frame's immutable atlas plans.
     */
    std::vector<VulkanShadowInstanceBatch>                                     shadow_batches_;
    std::unordered_map<const ShadowPlan*, std::pair<std::size_t, std::size_t>> shadow_views_;
};

}  // namespace XOS::Nerion::Detail
#endif
