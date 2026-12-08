/**
 * @file deformation-frame.h
 * @brief Reuses native Vulkan pose data and descriptors behind a frame-slot fence.
 */

#ifndef NXR_ADAPTER_VULKAN_DEFORMATION_FRAME_H
#define NXR_ADAPTER_VULKAN_DEFORMATION_FRAME_H

#include "../../draw.h"
#include "../../../core/mesh-instance-stats.h"
#include "deformed-draw.h"

#include <algorithm>
#include <array>
#include <vector>

namespace XOS::Nerion::Detail {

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
     * @param draws Packet list whose poses and native instance runs will be bound.
     * @param layout Descriptor set layout for the deformation bindings.
     * @param stats Native placement bytes written or reused in this frame slot.
     */
    void Prepare(std::span<const Draw> draws, VkDescriptorSetLayout layout, MeshInstanceStats& stats);

    /**
     * @brief Populate a planned pose range and retain its immutable attribute streams.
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
     * @brief Select only the packet charged with uploading each distinct pose.
     * @param index Draw index in the current frame.
     * @return True for the owning draw, false for rigid draws and borrowed poses.
     */
    [[nodiscard]] bool NeedsPoseUpload(std::size_t index) const noexcept {
        return !draws_.empty() && draws_[index].descriptor_ != VK_NULL_HANDLE;
    }

    /**
     * @brief Read how many instances were actually uploaded for the current command range.
     * @param first First scene packet of the prospective command.
     * @param end Exclusive packet boundary of the current raster phase.
     * @return Native count, or one when the frame storage limit required individual draws.
     */
    [[nodiscard]] std::size_t InstanceCount(std::size_t first, std::size_t end) const noexcept {
        return first >= instance_counts_.size() || !instance_counts_[first]
                   ? 1
                   : std::min<std::size_t>(instance_counts_[first], end - first);
    }

    /**
     * @brief Borrow the instance buffer's descriptor and the geometry's deltas when needed.
     * @param index First placement of a submitted batch or a slice of that batch.
     * @pre InstanceCount() returned more than one for this command.
     */
    [[nodiscard]] VkDescriptorSet InstanceDescriptor(std::size_t index) const noexcept;

    /**
     * @brief Read the vector offset of a placement in the frame's storage buffer.
     * @param index Draw index in a prepared compatible batch.
     * @return Starting offset in sixteen-byte vectors.
     * @pre InstanceCount() returned more than one for this command.
     */
    [[nodiscard]] std::uint32_t InstanceOffset(std::size_t index) const noexcept {
        return instance_offsets_[index];
    }

private:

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
    VkDescriptorSetLayout descriptor_layout_{};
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
     * @brief Record offsets indexed by packet up to the last accepted batch.
     */
    std::vector<std::uint32_t> instance_offsets_;

    /**
     * @brief Length from a prepared placement to the end of its compatible run, zero otherwise.
     */
    std::vector<std::uint32_t> instance_counts_;

    /**
     * @brief One draw supplying the shared delta buffer for each morphed instance batch.
     */
    std::vector<std::size_t> instance_pose_sources_;
};

}  // namespace XOS::Nerion::Detail
#endif
