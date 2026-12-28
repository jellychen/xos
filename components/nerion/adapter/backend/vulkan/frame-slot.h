/**
 * @file frame-slot.h
 * @brief Command and synchronization names owned by one Vulkan device frame slot.
 */

#ifndef NXR_ADAPTER_VULKAN_FRAME_SLOT_H
#define NXR_ADAPTER_VULKAN_FRAME_SLOT_H

#include <vulkan/vulkan.h>

#include "buffer.h"
#include "volume-frame.h"
#include "deformation-frame.h"
#include "lit-frame.h"
#include "planar-frame.h"
#include "retired-forward-pipelines.h"
#include "scene-target.h"
#include "shadow-frame.h"
#include "texture-frame.h"
#include "transmission-target.h"

#include <memory>
#include <vector>

namespace XOS::Nerion::Detail {

class VulkanCompositePipeline;

/**
 * @brief Tracks when a command buffer and image-available semaphore can be reused.
 */
struct VulkanFrameSlot {
    /**
     * @brief Isolate camera data and retain volume uploads until this slot's fence signals.
     */
    std::unique_ptr<VulkanVolumeFrame> volumes_;

    /**
     * @brief Indices of immutable volume packets in the prepared frame.
     */
    std::vector<std::size_t> volume_indices_;

    /**
     * @brief Primary graphics command buffer reused after its fence signals.
     */
    VkCommandBuffer commands_{VK_NULL_HANDLE};

    /**
     * @brief Signals that GPU work for this slot no longer references its resources.
     */
    VkFence complete_{VK_NULL_HANDLE};

    /**
     * @brief Whether the fence is associated with accepted work whose completion is still unknown.
     */
    bool pending_{};

    /**
     * @brief Host image retained until the queue completes the external texture write.
     */
    std::shared_ptr<const void> host_texture_owner_;

    /**
     * @brief Evicted pipelines still protected by this slot's last submitted work.
     */
    std::vector<std::shared_ptr<VulkanRetiredForwardPipelines>> retired_forward_pipelines_;

    /**
     * @brief Signals that the next presentation image can be written by the queue.
     */
    VkSemaphore acquired_{VK_NULL_HANDLE};

    /**
     * @brief Start of the timestamp pair for this slot when profiling is enabled.
     */
    std::uint32_t timing_query_{};

    /**
     * @brief Submission order of the pending sample. Zero means the pair can be overwritten.
     */
    std::uint64_t timing_sequence_{};

    /**
     * @brief Whether this sample closes a presented frame or records a separate View update.
     */
    bool timing_present_{};

    /**
     * @brief Transient attachments reusable after the slot's fence signals.
     */
    std::vector<std::shared_ptr<VulkanSceneTarget>> transient_targets_;

    /**
     * @brief Attachments referenced by this submission and retained until its fence signals.
     */
    std::vector<std::shared_ptr<VulkanSceneTarget>> targets_;

    /**
     * @brief Working layout table for the planned operations of this frame.
     */
    std::vector<VkImageLayout> layouts_;

    /**
     * @brief Texture bindings for the slot's GPU-produced planar reflections.
     */
    std::unique_ptr<VulkanPlanarFrame> planar_;

    /**
     * @brief Fenced custom shader allocations in recorded pass order.
     */
    VkDescriptorPool                                      shader_pool_{};
    unsigned                                              shader_capacity_{};
    std::vector<VkDescriptorSet>                          shader_sets_;
    std::vector<std::shared_ptr<VulkanCompositePipeline>> shader_pipelines_;

    /** @brief Reduced-resolution gather/filter pairs shared by sequential Views of equal size. */
    std::vector<std::array<std::unique_ptr<VulkanSceneTarget>, 2>> screen_scratch_;

    /** @brief Borrowed gather/filter pair for each AO-enabled scene in execution order. */
    std::vector<std::array<VulkanSceneTarget*, 2>> ambient_targets_;

    /** @brief Independent descriptor pools, capacities and sets for the three AO stages. */
    std::array<VkDescriptorPool, 3> ambient_pools_{};
    std::array<unsigned, 3> ambient_capacity_{};
    std::array<std::vector<VkDescriptorSet>, 3> ambient_sets_;

    /**
     * @brief Borrowed scratch pairs in diffuse-enabled scene order.
     */
    std::vector<std::array<VulkanSceneTarget*, 2>> indirect_targets_;

    /**
     * @brief Reusable descriptors for gather, both filters, diffuse resolve, and temporal history.
     */
    std::array<VkDescriptorPool, 4> indirect_pools_{};
    std::array<unsigned, 4> indirect_capacity_{};
    std::array<std::vector<VkDescriptorSet>, 4> indirect_sets_;

    /**
     * @brief Fenced packed matrices and world-space emissive records for this submission.
     */
    std::unique_ptr<VulkanBuffer> indirect_data_;

    /**
     * @brief Coherent rectangle instance stream reusable after this slot's fence signals.
     */
    std::unique_ptr<VulkanBuffer> canvas_;

    /**
     * @brief Generated pairs for partial closed paths, recycled after the frame fence.
     */
    std::unique_ptr<VulkanBuffer> loop_closures_;

    /**
     * @brief One-based closure index per draw. The empty vector denotes no partial loops.
     */
    std::vector<std::size_t> loop_offsets_;

    /**
     * @brief Descriptor pool reset only after the frame-slot fence signals.
     */
    VkDescriptorPool composite_pool_{VK_NULL_HANDLE};

    /**
     * @brief Number of composition descriptors that fit in the cached pool.
     */
    unsigned composite_capacity_{};

    /**
     * @brief Per-pass sampled images in composite order for the active frame.
     */
    std::vector<VkDescriptorSet> composites_;

    /**
     * @brief Reusable bindings for the weighted scene samples in this slot.
     */
    VkDescriptorPool             sample_pool_{VK_NULL_HANDLE};
    unsigned                     sample_capacity_{};
    std::vector<VkDescriptorSet> samples_;

    /**
     * @brief Descriptor pool and capacity for this slot's independent FXAA bindings.
     */
    VkDescriptorPool fxaa_pool_{VK_NULL_HANDLE};
    unsigned         fxaa_capacity_{};

    /**
     * @brief Per-pass FXAA sampled images retained until command completion.
     */
    std::vector<VkDescriptorSet> effects_;

    /**
     * @brief Pool, capacity, and sampled inputs for the shared color effects pipeline.
     */
    VkDescriptorPool             color_effects_pool_{VK_NULL_HANDLE};
    unsigned                     color_effects_capacity_{};
    std::vector<VkDescriptorSet> color_effects_;

    /**
     * @brief Reusable pool, capacity, and color-depth descriptor pairs for Bokeh.
     */
    VkDescriptorPool             bokeh_pool_{VK_NULL_HANDLE};
    unsigned                     bokeh_capacity_{};
    std::vector<VkDescriptorSet> bokeh_;

    /**
     * @brief Reuse grid descriptor pairs only after this slot's submission completes.
     */
    VkDescriptorPool             coordinate_pool_{VK_NULL_HANDLE};
    unsigned                     coordinate_capacity_{};
    std::vector<VkDescriptorSet> coordinates_;

    /**
     * @brief Normal and depth bindings for the current submission's SSAO gathers.
     */
    VkDescriptorPool occlusion_pool_{VK_NULL_HANDLE};
    unsigned occlusion_capacity_{};
    std::vector<VkDescriptorSet> occlusion_;

    /**
     * @brief Reusable pool, capacity, and sampled inputs for the pixelated resolve.
     */
    VkDescriptorPool             pixelated_pool_{VK_NULL_HANDLE};
    unsigned                     pixelated_capacity_{};
    std::vector<VkDescriptorSet> pixelated_;

    /**
     * @brief Reusable outline storage for linear color stages and nearest native depth stages.
     */
    std::array<VkDescriptorPool, 3> outline_pools_{};
    std::array<unsigned, 3> outline_capacities_{};
    std::array<std::vector<VkDescriptorSet>, 3> outlines_;

    /**
     * @brief Reusable descriptor pool, capacity and sets for View transitions in this slot.
     */
    VkDescriptorPool             transition_pool_{VK_NULL_HANDLE};
    unsigned                     transition_capacity_{};
    std::vector<VkDescriptorSet> transitions_;

    /**
     * @brief Reused descriptor pool and sampled mip arrays for Unreal Bloom resolves.
     */
    VkDescriptorPool             unreal_bloom_pool_{VK_NULL_HANDLE};
    unsigned                     unreal_bloom_capacity_{};
    std::vector<VkDescriptorSet> unreal_bloom_;

    /**
     * @brief Retained descriptor storage for each SMAA area-search pass in this frame slot.
     */
    VkDescriptorPool             smaa_pool_{VK_NULL_HANDLE};
    unsigned                     smaa_capacity_{};
    std::vector<VkDescriptorSet> smaa_weights_;

    /**
     * @brief Descriptor storage for every color LUT pass recorded in the slot.
     */
    VkDescriptorPool            lut_pool_{VK_NULL_HANDLE};
    unsigned                    lut_capacity_{};
    std::vector<VkDescriptorSet> lookups_;

    /**
     * @brief Reusable pool, capacity and source descriptors for halftone draws in this slot.
     */
    VkDescriptorPool             halftone_pool_{VK_NULL_HANDLE};
    unsigned                     halftone_capacity_{};
    std::vector<VkDescriptorSet> halftones_;

    /**
     * @brief Reusable source descriptors for the halftone atlas writers in this slot.
     */
    VkDescriptorPool             halftone_atlas_pool_{VK_NULL_HANDLE};
    unsigned                     halftone_atlas_capacity_{};
    std::vector<VkDescriptorSet> halftone_atlases_;

    /**
     * @brief Pool for descriptors sampling the composited image during output conversion.
     */
    VkDescriptorPool output_pool_{VK_NULL_HANDLE};

    /**
     * @brief Number of output conversion descriptors cached in this pool.
     */
    unsigned output_capacity_{};

    /**
     * @brief Sampled images for each planned display conversion pass.
     */
    std::vector<VkDescriptorSet> outputs_;

    /**
     * @brief Pool for descriptors sampling depth attachments.
     */
    VkDescriptorPool depth_pool_{VK_NULL_HANDLE};

    /**
     * @brief Number of depth preview descriptors cached in this pool.
     */
    unsigned depth_capacity_{};

    /**
     * @brief Sampled depth descriptors in the planned preview order.
     */
    std::vector<VkDescriptorSet> depths_;

    /**
     * @brief Owns the geometry allocations referenced by the draw tables through the slot fence.
     * @details Consecutive packets with the same source share one owner per used vertex or index
     * allocation. The preparation path clears the tables before releasing the owners.
     */
    std::vector<std::shared_ptr<VulkanBuffer>> geometry_owners_;

    /**
     * @brief Primary vertex and index allocations in draw order, borrowing from geometry_owners_.
     */
    std::vector<const VulkanBuffer*> geometry_;

    /**
     * @brief Optional compact stroke streams in draw order, borrowing from geometry_owners_.
     */
    std::vector<const VulkanBuffer*> line_endpoints_;

    /**
     * @brief Alternate element buffers in draw order, borrowing from geometry_owners_.
     * @details Empty when the submission contains no wireframes.
     */
    std::vector<const VulkanBuffer*> wireframes_;

    /**
     * @brief Optional shadow element buffers keyed by a batch's first draw index.
     * @details Borrowed from geometry_owners_ until the frame slot fence signals.
     */
    std::vector<const VulkanBuffer*> shadow_indices_;

    /**
     * @brief Descriptor and pose memory retained through the slot's fence.
     */
    std::unique_ptr<VulkanDeformationFrame> deformation_;

    /**
     * @brief Texture descriptors, images and staging bytes retained through the slot fence.
     */
    std::unique_ptr<VulkanTextureFrame> textures_;

    /**
     * @brief Shared view lighting and per-draw material blocks for this slot.
     */
    std::unique_ptr<VulkanLitFrame> lighting_;

    /**
     * @brief Reusable capture textures, keyed by extent and format within this fenced slot.
     */
    std::vector<std::unique_ptr<VulkanTransmissionTarget>> transmission_cache_;

    /**
     * @brief Borrowed captures in the order of transmissive DrawPass operations.
     */
    std::vector<VulkanTransmissionTarget*> transmissions_;

    /**
     * @brief Opaque color snapshots borrowed in reflection-enabled scene order.
     */
    std::vector<VulkanTransmissionTarget*> reflection_inputs_;

    /**
     * @brief Fenced descriptor storage and native constants for screen reflection draws.
     */
    VkDescriptorPool reflection_pool_{VK_NULL_HANDLE};
    unsigned reflection_capacity_{};
    std::vector<VkDescriptorSet> reflections_;
    std::unique_ptr<VulkanBuffer> reflection_data_;

    /**
     * @brief Optional full-resolution reconstruction descriptors for the traced atlases.
     */
    VkDescriptorPool reflection_composite_pool_{VK_NULL_HANDLE};
    unsigned reflection_composite_capacity_{};
    std::vector<VkDescriptorSet> reflection_composites_;

    /**
     * @brief Reusable atlas and per-view descriptor bindings for this fenced submission.
     */
    std::unique_ptr<VulkanShadowFrame> shadows_;
};

}  // namespace XOS::Nerion::Detail
#endif
