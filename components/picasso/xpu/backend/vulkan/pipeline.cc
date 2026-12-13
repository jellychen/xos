/**
 * @file pipeline.cc
 * @brief Dynamic viewport, vertex layout and premultiplied Vulkan blending.
 */

#include "pipeline.h"
#include "../../core/instance.h"
#include "../../core/sample-plan.h"

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Create a shared strip pipeline from offline SPIR-V.
 * @param gpu Submission device.
 * @param cache Driver compilation cache for this logical device.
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
    vk::PipelineCache       cache,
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
    return gpu.createGraphicsPipelineUnique(cache, pipeline).value;
}

/**
 * @brief Prepare compatible load and clear render passes and the fixed graphics variants.
 * @param gpu Logical device retained by the owning context until all stages are released.
 * @throws std::runtime_error On a native allocation or pipeline failure.
 */
VulkanPipelines::VulkanPipelines(vk::Device gpu) {
    constexpr auto            kColor = vk::ImageLayout::eColorAttachmentOptimal;
    constexpr auto            kRead  = vk::ImageLayout::eTransferSrcOptimal;
    vk::AttachmentDescription desc;
    desc.format         = format_;
    desc.samples        = samples_;
    desc.loadOp         = vk::AttachmentLoadOp::eLoad;
    desc.storeOp        = vk::AttachmentStoreOp::eStore;
    desc.stencilLoadOp  = vk::AttachmentLoadOp::eDontCare;
    desc.stencilStoreOp = vk::AttachmentStoreOp::eDontCare;
    desc.initialLayout = desc.finalLayout = kRead;
    cache_                                = gpu.createPipelineCacheUnique({});
    /*
     * External dependencies make prior attachment writes visible to loads and later
     * copies.
     */
    const vk::AttachmentReference color{0, kColor};
    const vk::SubpassDescription  subpass{
         {}, vk::PipelineBindPoint::eGraphics, 0, nullptr, 1, &color};
    using Stage       = vk::PipelineStageFlagBits;
    using Access      = vk::AccessFlagBits;
    const auto access = Access::eColorAttachmentWrite | Access::eColorAttachmentRead;
    const vk::SubpassDependency dependencies[] = {
        {VK_SUBPASS_EXTERNAL,
         0,           Stage::eAllCommands,
         Stage::eColorAttachmentOutput,
         Access::eMemoryWrite,
         access                     },
        {                  0,
         VK_SUBPASS_EXTERNAL, Stage::eColorAttachmentOutput,
         Stage::eAllCommands,
         access, Access::eMemoryRead}
    };
    const vk::RenderPassCreateInfo pass{{}, 1, &desc, 1, &subpass, 2, dependencies};
    load_              = gpu.createRenderPassUnique(pass);
    desc.loadOp        = vk::AttachmentLoadOp::eClear;
    desc.initialLayout = vk::ImageLayout::eUndefined;
    clear_             = gpu.createRenderPassUnique(pass);
    const vk::DescriptorSetLayoutBinding binding{0, storage_type_, 1, sample_stages_};
    bindings_ = gpu.createDescriptorSetLayoutUnique({{}, 1, &binding});
    const vk::PushConstantRange constants{sample_stages_, 0, sizeof(SamplePlan)};
    layout_   = gpu.createPipelineLayoutUnique({{}, 1, &*bindings_, 1, &constants});
    pipeline_ = MakeStripPipeline(gpu, *cache_, *load_, *layout_, desc.samples, true);
    replace_  = MakeStripPipeline(gpu, *cache_, *load_, *layout_, desc.samples, false);
}

/**
 * @brief Populate the shared sampled stages only for batches that need them.
 * @param gpu Logical device owning the fixed stages and native compiler cache.
 * @param filter True for an action requiring one or more compute passes.
 * @throws std::runtime_error On a driver failure during pipeline creation.
 */
void VulkanPipelines::PrepareSampling(vk::Device gpu, bool filter) {
    /*
     * Compile the programmable pipeline once, only for targets that use it.
     * The parent and every child submit compatible single-sample BGRA passes.
     */
    if (!sampled_) {
        sampled_ = MakeStripPipeline(gpu, *cache_, *load_, *layout_, samples_, false, true);
    }
    if (filter && !filter_) {
        static constexpr std::uint32_t kFilter[] = {
#include "shader/filter.inc"
        };
        auto module = gpu.createShaderModuleUnique({{}, sizeof(kFilter), kFilter});
        const vk::PipelineShaderStageCreateInfo stage{
            {}, vk::ShaderStageFlagBits::eCompute, *module, "main"};
        filter_ = gpu.createComputePipelineUnique(*cache_, {{}, stage, *layout_}).value;
    }
}

}
