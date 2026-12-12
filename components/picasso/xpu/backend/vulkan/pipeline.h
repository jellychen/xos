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
 * @param layout Empty descriptor layout.
 * @param extent Physical target size.
 * @param samples Color attachment samples.
 * @return Exclusive pipeline.
 * @throws std::runtime_error On driver failure.
 */
[[nodiscard]] vk::UniquePipeline MakeStripPipeline(
    vk::Device              gpu,
    vk::RenderPass          pass,
    vk::PipelineLayout      layout,
    vk::Extent2D            extent,
    vk::SampleCountFlagBits samples);

}

#endif
