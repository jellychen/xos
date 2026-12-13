/**
 * @file pipeline.h
 * @brief Vulkan pipeline assembly for instanced strip draws.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_VULKAN_PIPELINE_H
#define XOS_PICASSO_XPU_BACKEND_VULKAN_PIPELINE_H

#include <vulkan/vulkan.hpp>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Shared render passes, descriptors and compiled stages for a Vulkan logical device.
 * @details The recording thread initializes sampled and compute pipelines on first use.
 * Framebuffers, descriptor sets and queue fences stay local to each canvas.
 */
struct VulkanPipelines {
    /**
     * @brief Build load and clear passes with compatible fixed drawing pipelines.
     * @param gpu Logical device owning the render passes and pipeline cache.
     * @throws std::runtime_error On resource creation failure.
     */
    explicit VulkanPipelines(vk::Device gpu);

    /**
     * @brief Compile missing sampling and optional convolution stages.
     * @param gpu Same logical device that created the layout.
     * @param filter Whether the current batch needs compute dispatches.
     * @throws std::runtime_error When shader or pipeline creation fails.
     */
    void PrepareSampling(vk::Device gpu, bool filter);

    /**
     * @brief Attachment byte order shared by every canvas and render pass.
     */
    static constexpr auto format_ = vk::Format::eB8G8R8A8Unorm;

    /**
     * @brief Edge coverage is supplied by geometry on single-sample targets.
     */
    static constexpr auto samples_ = vk::SampleCountFlagBits::e1;

    /**
     * @brief Binding kind shared by the descriptor pool and layout.
     */
    static constexpr auto storage_type_ = vk::DescriptorType::eStorageBuffer;

    /**
     * @brief Stages sharing the sampled buffer and push constant range.
     */
    static constexpr auto sample_stages_ =
        vk::ShaderStageFlagBits::eFragment | vk::ShaderStageFlagBits::eCompute;

    /**
     * @brief Native compiler cache shared by compatible graphics and compute variants.
     */
    vk::UniquePipelineCache cache_;

    /**
     * @brief Compatible load and clear passes share one framebuffer and pipeline.
     */
    vk::UniqueRenderPass load_, clear_;

    /**
     * @brief Packed storage shared by compute and sampled graphics passes.
     */
    vk::UniqueDescriptorSetLayout bindings_;

    /**
     * @brief Pipeline layout retained until the graphics pipeline is released.
     */
    vk::UniquePipelineLayout layout_;

    /**
     * @brief Source and target sampling with explicit integer composition.
     */
    vk::UniquePipeline sampled_;

    /**
     * @brief Lazily created convolution pipeline using the sampled descriptor set.
     */
    vk::UniquePipeline filter_;

    /**
     * @brief Graphics pipeline compatible with both render passes.
     */
    vk::UniquePipeline pipeline_;

    /**
     * @brief Unblended strips for exact replacement of selected device pixels.
     */
    vk::UniquePipeline replace_;
};

/**
 * @brief Create an immutable Vulkan graphics pipeline.
 * @param gpu Submission device.
 * @param cache Driver compilation cache for this logical device.
 * @param pass Compatible render pass.
 * @param layout Layout shared by solid and sampled draws.
 * @param samples Color attachment samples.
 * @param blendEnabled Enable premultiplied source-over blending.
 * @param sampled Read packed pixels and composite in the fragment stage.
 * @return Exclusive pipeline.
 * @throws std::runtime_error On driver failure.
 */
[[nodiscard]] vk::UniquePipeline MakeStripPipeline(
    vk::Device              gpu,
    vk::PipelineCache       cache,
    vk::RenderPass          pass,
    vk::PipelineLayout      layout,
    vk::SampleCountFlagBits samples,
    bool                    blendEnabled,
    bool                    sampled = false);

}

#endif
