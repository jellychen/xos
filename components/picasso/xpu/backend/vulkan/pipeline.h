/**
 * @file pipeline.h
 * @brief Vulkan pipeline assembly for instanced strip draws.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_VULKAN_PIPELINE_H
#define XOS_PICASSO_XPU_BACKEND_VULKAN_PIPELINE_H

#include <vulkan/vulkan.hpp>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Create an immutable Vulkan graphics pipeline.
 * @param gpu Submission device.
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
    vk::RenderPass          pass,
    vk::PipelineLayout      layout,
    vk::SampleCountFlagBits samples,
    bool                    blendEnabled,
    bool                    sampled = false);

}

#endif
