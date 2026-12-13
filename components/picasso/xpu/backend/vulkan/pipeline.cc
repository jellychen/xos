/**
 * @file pipeline.cc
 * @brief Dynamic viewport, vertex layout and premultiplied Vulkan blending.
 */

#include "pipeline.h"
#include "../../core/instance.h"

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Create a shared strip pipeline from offline SPIR-V.
 * @param gpu Submission device.
 * @param pass Compatible pass.
 * @param layout Layout shared by solid and sampled draws.
 * @param samples Coverage samples.
 * @param blendEnabled Enable premultiplied source-over blending.
 * @param sampled Read packed pixels and composite in the fragment stage.
 * @return Exclusive pipeline.
 * @throws std::runtime_error On native failure.
 */
vk::UniquePipeline MakeStripPipeline(
    vk::Device              gpu,
    vk::RenderPass          pass,
    vk::PipelineLayout      layout,
    vk::SampleCountFlagBits samples,
    bool                    blendEnabled,
    bool                    sampled) {
    /*
     * Shader modules can be released once the graphics pipeline is complete.
     */
    static constexpr std::uint32_t kVertex[] = {
#include "shader/vert.inc"
    };
    static constexpr std::uint32_t kFragment[] = {
#include "shader/frag.inc"
    };
    static constexpr std::uint32_t kSample[] = {
#include "shader/sample.inc"
    };
    auto vertex   = gpu.createShaderModuleUnique({{}, sizeof(kVertex), kVertex});
    auto fragment = gpu.createShaderModuleUnique(
        {{}, sampled ? sizeof(kSample) : sizeof(kFragment), sampled ? kSample : kFragment});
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
    /*
     * All layer crops share a single set of pipelines. The active command
     * buffer supplies one viewport and scissor for the current attachment.
     */
    constexpr vk::DynamicState states[] = {vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    const vk::PipelineDynamicStateCreateInfo  dynamic{{}, 2, states};
    const vk::PipelineViewportStateCreateInfo view{{}, 1, nullptr, 1, nullptr};
    vk::PipelineRasterizationStateCreateInfo  raster;
    raster.lineWidth = 1;
    const vk::PipelineMultisampleStateCreateInfo coverage{{}, samples};

    /*
     * Identical blend factors apply to premultiplied RGB and alpha.
     */
    vk::PipelineColorBlendAttachmentState attachment;
    attachment.blendEnable         = blendEnabled;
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
        &dynamic,
        layout,
        pass};
    return gpu.createGraphicsPipelineUnique({}, pipeline).value;
}

}
