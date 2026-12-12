/**
 * @file pipeline.cc
 * @brief Static viewport, vertex layout and premultiplied Vulkan blending.
 */

#include "pipeline.h"
#include "../../geometry/instance.h"

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Create a fixed-state pipeline from offline SPIR-V.
 * @param gpu Submission device.
 * @param pass Compatible pass.
 * @param layout Empty binding layout.
 * @param extent Target dimensions.
 * @param samples Coverage samples.
 * @return Exclusive pipeline.
 * @throws std::runtime_error On native failure.
 */
vk::UniquePipeline MakeStripPipeline(
    vk::Device              gpu,
    vk::RenderPass          pass,
    vk::PipelineLayout      layout,
    vk::Extent2D            extent,
    vk::SampleCountFlagBits samples) {
    /*
     * Shader modules can be released once the graphics pipeline is complete.
     */
    static constexpr std::uint32_t kVertex[] = {
#include "shader/vert.inc"
    };
    static constexpr std::uint32_t kFragment[] = {
#include "shader/frag.inc"
    };
    auto vertex   = gpu.createShaderModuleUnique({{}, sizeof(kVertex), kVertex});
    auto fragment = gpu.createShaderModuleUnique({{}, sizeof(kFragment), kFragment});
    const vk::PipelineShaderStageCreateInfo stages[] = {
        {{},   vk::ShaderStageFlagBits::eVertex,   *vertex, "main"},
        {{}, vk::ShaderStageFlagBits::eFragment, *fragment, "main"}
    };

    /*
     * Each instance provides two packed coordinate vectors and a pair of channel words.
     */
    const vk::VertexInputBindingDescription binding{
        0, sizeof(Instance), vk::VertexInputRate::eInstance};
    const vk::VertexInputAttributeDescription attributes[] = {
        {0, 0, vk::Format::eR32G32B32A32Sfloat,  0},
        {1, 0, vk::Format::eR32G32B32A32Sfloat, 16},
        {2, 0,         vk::Format::eR32G32Uint, 32}
    };
    const vk::PipelineVertexInputStateCreateInfo   input{{}, 1, &binding, 3, attributes};
    const vk::PipelineInputAssemblyStateCreateInfo assembly{
        {}, vk::PrimitiveTopology::eTriangleStrip};
    const vk::Viewport viewport{0, 0, float(extent.width), float(extent.height), 0, 1};
    const vk::Rect2D   scissor{
          {0, 0},
          extent
    };
    const vk::PipelineViewportStateCreateInfo view{{}, 1, &viewport, 1, &scissor};
    vk::PipelineRasterizationStateCreateInfo  raster;
    raster.lineWidth = 1;
    const vk::PipelineMultisampleStateCreateInfo coverage{{}, samples};

    /*
     * Identical blend factors apply to premultiplied RGB and alpha.
     */
    vk::PipelineColorBlendAttachmentState attachment;
    attachment.blendEnable         = true;
    attachment.srcColorBlendFactor = attachment.srcAlphaBlendFactor = vk::BlendFactor::eOne;
    attachment.dstColorBlendFactor = attachment.dstAlphaBlendFactor =
        vk::BlendFactor::eOneMinusSrcAlpha;
    attachment.colorWriteMask = vk::ColorComponentFlags(15);
    const vk::PipelineColorBlendStateCreateInfo blend{
        {}, false, vk::LogicOp::eCopy, 1, &attachment};
    const vk::GraphicsPipelineCreateInfo pipeline{
        {},
        2,
        stages,
        &input,
        &assembly,
        nullptr,
        &view,
        &raster,
        &coverage,
        nullptr,
        &blend,
        nullptr,
        layout,
        pass};
    return gpu.createGraphicsPipelineUnique({}, pipeline).value;
}

}
