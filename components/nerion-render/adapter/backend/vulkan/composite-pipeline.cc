/**
 * @file composite-pipeline.cc
 * @brief Blends reusable Vulkan view textures into a parent without a transfer to CPU memory.
 */

#include "composite-pipeline.h"
#include "../../canvas-instance.h"
#include "../../../postprocess/pass/color-controls.h"
#include "../../../postprocess/pass/occlusion-pass.h"

#include <adapter-vulkan/canvas-fragment-spirv.h>
#include <adapter-vulkan/canvas-vertex-spirv.h>
#include <adapter-vulkan/composite-vertex-spirv.h>
#include <adapter-vulkan/composite-fragment-spirv.h>
#include <adapter-vulkan/canvas-resolve-fragment-spirv.h>
#include <adapter-vulkan/postprocess/fxaa-fragment-spirv.h>
#include <adapter-vulkan/postprocess/color-effects-fragment-spirv.h>
#include <adapter-vulkan/postprocess/halftone-atlas-fragment-spirv.h>
#include <adapter-vulkan/postprocess/halftone-fragment-spirv.h>
#include <adapter-vulkan/postprocess/output-fragment-spirv.h>
#include <adapter-vulkan/postprocess/depth-fragment-spirv.h>
#include <adapter-vulkan/postprocess/bokeh-fragment-spirv.h>
#include <adapter-vulkan/postprocess/occlusion-fragment-spirv.h>
#include <adapter-vulkan/postprocess/render-pixelated-fragment-spirv.h>
#include <adapter-vulkan/postprocess/outline-fragment-spirv.h>
#include <adapter-vulkan/postprocess/unreal-bloom-composite-fragment-spirv.h>
#include <adapter-vulkan/postprocess/smaa-weights-fragment-spirv.h>
#include <adapter-vulkan/postprocess/lut-fragment-spirv.h>
#include <adapter-vulkan/postprocess/transition-fragment-spirv.h>
#include <adapter-vulkan/postprocess/ambient-filter-fragment-spirv.h>
#include <adapter-vulkan/postprocess/ambient-gather-fragment-spirv.h>
#include <adapter-vulkan/postprocess/ambient-resolve-fragment-spirv.h>
#include <adapter-vulkan/postprocess/indirect-gather-fragment-spirv.h>
#include <adapter-vulkan/postprocess/indirect-filter-fragment-spirv.h>
#include <adapter-vulkan/postprocess/indirect-resolve-fragment-spirv.h>
#include <adapter-vulkan/postprocess/indirect-temporal-fragment-spirv.h>
#include <adapter-vulkan/postprocess/screen-reflection-fragment-spirv.h>
#include <adapter-vulkan/postprocess/screen-reflection-resolve-fragment-spirv.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <vector>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Create one shader module from the checked-in bytecode.
 * @param device Backend device that owns the affected resources.
 * @param words SPIR-V instruction words used to create a shader module.
 * @return The native shader module owned by the calling pipeline.
 */
VkShaderModule MakeCompositeShader(VkDevice device, std::span<const uint32_t> words) {
    const VkShaderModuleCreateInfo info{
        .sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = words.size_bytes(),
        .pCode    = words.data(),
    };
    VkShaderModule module{};
    CheckVulkan(
        vkCreateShaderModule(device, &info, nullptr, &module), "Creating Vulkan compositor shader");
    return module;
}

}  // namespace

/**
 * @brief Create resource bindings for both formats of this color pass.
 * @param device Logical device that owns the graphics pipeline.
 * @param mode Shader family and blend behavior to prepare.
 */
VulkanCompositePipeline::VulkanCompositePipeline(VkDevice device, Mode mode)
    : device_(device), mode_(mode) {
    try {
        // Canvas consumes only instance attributes, so its layout needs no sampled image.
        if (mode == Mode::CANVAS) {
            const VkPipelineLayoutCreateInfo layout{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            CheckVulkan(
                vkCreatePipelineLayout(device_, &layout, nullptr, &layout_),
                "Creating Vulkan Canvas2D pipeline layout");
            return;
        }

        const bool reflection =
            mode == Mode::SCREEN_REFLECTION || mode == Mode::SCREEN_REFLECTION_RESOLVE;
        const bool dualInput = SampledImageCount() == 2;
        const bool bloom     = mode == Mode::UNREAL_BLOOM;
        // Resample retained View images when destination bounds round to a different extent.
        const auto          filter = mode == Mode::COMPOSITE || mode == Mode::FXAA ||
                                    mode == Mode::HALFTONE_ATLAS || mode == Mode::TRANSITION ||
                                    mode == Mode::OUTLINE || mode == Mode::OUTLINE_SOBEL ||
                                    dualInput || bloom || mode == Mode::OCCLUSION ||
                                    mode == Mode::CUSTOM_SHADER
                                         ? VK_FILTER_LINEAR
                                         : VK_FILTER_NEAREST;
        VkSamplerCreateInfo sampler{
            .sType        = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .magFilter    = filter,
            .minFilter    = filter,
            .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        };
        CheckVulkan(
            vkCreateSampler(device_, &sampler, nullptr, &sampler_), "Creating Vulkan view sampler");
        const bool depthInput = mode == Mode::BOKEH || mode == Mode::OCCLUSION;
        if (depthInput) {
            // Native depth attachments need not support linear sampling.
            sampler.magFilter = VK_FILTER_NEAREST;
            sampler.minFilter = VK_FILTER_NEAREST;
            CheckVulkan(
                vkCreateSampler(device_, &sampler, nullptr, &depth_sampler_),
                "Creating Vulkan post-process depth sampler");
        }
        if (reflection) {
            sampler.magFilter  = VK_FILTER_LINEAR;
            sampler.minFilter  = VK_FILTER_LINEAR;
            sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
            sampler.maxLod     = VK_LOD_CLAMP_NONE;
            CheckVulkan(
                vkCreateSampler(device_, &sampler, nullptr, &reflection_sampler_),
                "Creating Vulkan reflection radiance sampler");
        }
        std::array<VkSampler, UnrealBloomOptions::level_count_> pyramidSamplers;
        if (bloom) {
            pyramidSamplers.fill(sampler_);
        }
        // SSR samples mipmapped radiance at binding zero and stores its camera at binding five.
        const auto*      sourceSampler = mode == Mode::CUSTOM_SHADER ? nullptr
                                         : bloom                     ? pyramidSamplers.data()
                                         : reflection                ? &reflection_sampler_
                                                                     : &sampler_;
        const auto       bindingFour   = UsesLightingData() && !reflection
                                             ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
                                             : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        const std::array bindings{
            VkDescriptorSetLayoutBinding{
                                         0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                         bloom ? UnrealBloomOptions::level_count_ : 1u,
                                         VK_SHADER_STAGE_FRAGMENT_BIT,sourceSampler                                                                                                                       },
            VkDescriptorSetLayoutBinding{
                                         1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                         1, VK_SHADER_STAGE_FRAGMENT_BIT,
                                         depthInput                                                  ? &depth_sampler_
                                         : mode == Mode::COLOR_EFFECT || mode == Mode::CUSTOM_SHADER ? nullptr
                                         : &sampler_                                                                                                                   },
            VkDescriptorSetLayoutBinding{
                                         2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                         1, VK_SHADER_STAGE_FRAGMENT_BIT,
                                         mode == Mode::TRANSITION || mode == Mode::CUSTOM_SHADER ? nullptr : &sampler_                                                 },
            VkDescriptorSetLayoutBinding{
                                         3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                         1, VK_SHADER_STAGE_FRAGMENT_BIT,
                                         mode == Mode::CUSTOM_SHADER ? nullptr : &sampler_                                                                             },
            VkDescriptorSetLayoutBinding{4,                               bindingFour, 1, VK_SHADER_STAGE_FRAGMENT_BIT,                                         nullptr},
            VkDescriptorSetLayoutBinding{
                                         5,         VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,                                         nullptr},
            VkDescriptorSetLayoutBinding{
                                         6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                         1, VK_SHADER_STAGE_FRAGMENT_BIT,
                                         &sampler_                                                                                                                     },
        };
        const VkDescriptorSetLayoutCreateInfo descriptors{
            .sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = bloom ? 1u : SampledImageCount() + unsigned(UsesLightingData()),
            .pBindings    = bindings.data(),
        };
        CheckVulkan(
            vkCreateDescriptorSetLayout(device_, &descriptors, nullptr, &bindings_),
            "Creating Vulkan compositor descriptor layout");
        const bool twoVectors =
            mode == Mode::COLOR_EFFECT || mode == Mode::BOKEH || mode == Mode::LUT;
        const bool oneVector = mode == Mode::OUTPUT || mode == Mode::TRANSITION ||
                               mode == Mode::PIXELATED || mode == Mode::COMPOSITE ||
                               mode == Mode::ACCUMULATE;
        auto floats = twoVectors ? 8u : (oneVector ? 4u : 2u);
        if (mode == Mode::CUSTOM_SHADER) {
            floats = 32u;
        } else if (mode == Mode::OCCLUSION) {
            floats = std::tuple_size_v<decltype(OcclusionPass::controls_)>;
        } else if (bloom) {
            floats = 4 * UnrealBloomOptions::level_count_;
        } else if (mode == Mode::HALFTONE_PASS || mode == Mode::HALFTONE_ATLAS) {
            floats = std::tuple_size_v<decltype(HalftonePass::controls_)>;
        } else if (
            mode == Mode::OUTLINE || mode == Mode::OUTLINE_MASK || mode == Mode::OUTLINE_SOBEL) {
            floats = 12u;
        } else if (SampledImageCount() == 4 && !UsesLightingData()) {
            floats = 24u;
        }
        const VkPushConstantRange filters{
            mode == Mode::CUSTOM_SHADER
                ? VkShaderStageFlags{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT}
                : VkShaderStageFlags{VK_SHADER_STAGE_FRAGMENT_BIT},
            0,
            floats * uint32_t(sizeof(float))};
        const VkPipelineLayoutCreateInfo layout{
            .sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount         = 1,
            .pSetLayouts            = &bindings_,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges    = &filters,
        };
        CheckVulkan(
            vkCreatePipelineLayout(device_, &layout, nullptr, &layout_),
            "Creating Vulkan compositor pipeline layout");
    } catch (...) {
        Reset();
        throw;
    }
}

/**
 * @brief Cache a pipeline and compatible render pass for a destination color format.
 * @param hdr Whether the view stores linear color as RGBA16F.
 * @param customFragment Fragment bytecode for authored programs.
 * @param customVertex Optional replacement fullscreen vertex bytecode.
 * @return Render pass compatible with the target's single color attachment.
 */
VkRenderPass VulkanCompositePipeline::PrepareRaster(
    bool                           hdr,
    std::span<const std::uint32_t> customFragment,
    std::span<const std::uint32_t> customVertex) {
    // Each destination format only needs one pipeline and render pass for this mode.
    if (render_passes_[hdr]) {
        return render_passes_[hdr];
    }

    // Alpha blending reads the color written by earlier painters in this target.
    const bool subtract  = mode_ == Mode::AMBIENT_RESOLVE;
    const bool add       = mode_ == Mode::ACCUMULATE || mode_ == Mode::INDIRECT_RESOLVE;
    const bool blendOver = mode_ == Mode::COMPOSITE || mode_ == Mode::CANVAS ||
                           mode_ == Mode::OUTLINE_SOBEL || subtract || add;
    const auto load       = mode_ == Mode::CUSTOM_SHADER ? VK_ATTACHMENT_LOAD_OP_CLEAR
                            : blendOver || mode_ == Mode::SCREEN_REFLECTION
                                ? VK_ATTACHMENT_LOAD_OP_LOAD
                                : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    const auto renderPass = VulkanSceneTarget::CreateRenderPass(device_, hdr, false, load);

    // Release temporary shader modules as soon as the pipeline is created.
    std::array<VkShaderModule, 2> shaders{};
    VkPipeline                    rasterPipeline{};
    try {
        // Canvas expands vertex attributes. All sampled-image modes generate a fullscreen triangle.
        const bool canvas                  = mode_ == Mode::CANVAS;
        const auto vertexCode              = canvas ? std::span<const uint32_t>{kCanvasVertexSpirv}
                                             : mode_ == Mode::CUSTOM_SHADER && !customVertex.empty()
                                                 ? customVertex
                                                 : std::span<const uint32_t>{kCompositeVertexSpirv};
        shaders[0]                         = MakeCompositeShader(device_, vertexCode);
        std::span<const uint32_t> fragment = kCompositeFragmentSpirv;
        if (mode_ == Mode::CUSTOM_SHADER) {
            fragment = customFragment;
        } else if (mode_ == Mode::CANVAS_RESOLVE) {
            fragment = kCanvasResolveFragmentSpirv;
        } else if (mode_ == Mode::FXAA) {
            fragment = kFxaaFragmentSpirv;
        } else if (mode_ == Mode::COLOR_EFFECT) {
            fragment = kColorEffectsFragmentSpirv;
        } else if (mode_ == Mode::OUTPUT) {
            fragment = kOutputFragmentSpirv;
        } else if (mode_ == Mode::DEPTH) {
            fragment = kDepthFragmentSpirv;
        } else if (mode_ == Mode::BOKEH) {
            fragment = kBokehFragmentSpirv;
        } else if (mode_ == Mode::OCCLUSION) {
            fragment = kOcclusionFragmentSpirv;
        } else if (mode_ == Mode::PIXELATED) {
            fragment = kRenderPixelatedFragmentSpirv;
        } else if (
            mode_ == Mode::OUTLINE || mode_ == Mode::OUTLINE_MASK || mode_ == Mode::OUTLINE_SOBEL) {
            fragment = kOutlineFragmentSpirv;
        } else if (mode_ == Mode::UNREAL_BLOOM) {
            fragment = kUnrealBloomCompositeFragmentSpirv;
        } else if (mode_ == Mode::SMAA_WEIGHTS) {
            fragment = kSmaaWeightsFragmentSpirv;
        } else if (mode_ == Mode::LUT) {
            fragment = kLutFragmentSpirv;
        } else if (mode_ == Mode::TRANSITION) {
            fragment = kTransitionFragmentSpirv;
        } else if (mode_ == Mode::HALFTONE_PASS) {
            fragment = kHalftoneFragmentSpirv;
        } else if (mode_ == Mode::HALFTONE_ATLAS) {
            fragment = kHalftoneAtlasFragmentSpirv;
        } else if (mode_ == Mode::AMBIENT_GATHER) {
            fragment = kAmbientGatherFragmentSpirv;
        } else if (mode_ == Mode::AMBIENT_FILTER) {
            fragment = kAmbientFilterFragmentSpirv;
        } else if (mode_ == Mode::AMBIENT_RESOLVE) {
            fragment = kAmbientResolveFragmentSpirv;
        } else if (mode_ == Mode::INDIRECT_GATHER) {
            fragment = kIndirectGatherFragmentSpirv;
        } else if (mode_ == Mode::INDIRECT_FILTER) {
            fragment = kIndirectFilterFragmentSpirv;
        } else if (mode_ == Mode::INDIRECT_RESOLVE) {
            fragment = kIndirectResolveFragmentSpirv;
        } else if (mode_ == Mode::INDIRECT_TEMPORAL) {
            fragment = kIndirectTemporalFragmentSpirv;
        } else if (mode_ == Mode::SCREEN_REFLECTION) {
            fragment = kScreenReflectionFragmentSpirv;
        } else if (mode_ == Mode::SCREEN_REFLECTION_RESOLVE) {
            fragment = kScreenReflectionResolveFragmentSpirv;
        } else if (canvas) {
            fragment = kCanvasFragmentSpirv;
        }
        shaders[1] = MakeCompositeShader(device_, fragment);
        const std::array stages{
            VkPipelineShaderStageCreateInfo{
                                            .sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                            .stage  = VK_SHADER_STAGE_VERTEX_BIT,
                                            .module = shaders[0],
                                            .pName  = "main"},
            VkPipelineShaderStageCreateInfo{
                                            .sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                            .stage  = VK_SHADER_STAGE_FRAGMENT_BIT,
                                            .module = shaders[1],
                                            .pName  = "main"},
        };
        // A stride advances once per rectangle while four shader-generated corners share its data.
        constexpr VkVertexInputBindingDescription instance{
            0, sizeof(CanvasInstance), VK_VERTEX_INPUT_RATE_INSTANCE};
        constexpr std::array attributes{
            VkVertexInputAttributeDescription{
                                              0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(CanvasInstance, bounds_)},
            VkVertexInputAttributeDescription{
                                              1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(CanvasInstance,  color_)},
        };
        const VkPipelineVertexInputStateCreateInfo vertex{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
            .vertexBindingDescriptionCount   = canvas ? 1u : 0u,
            .pVertexBindingDescriptions      = canvas ? &instance : nullptr,
            .vertexAttributeDescriptionCount = canvas ? uint32_t(attributes.size()) : 0u,
            .pVertexAttributeDescriptions    = canvas ? attributes.data() : nullptr};
        const VkPipelineInputAssemblyStateCreateInfo assembly{
            .sType    = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology = canvas ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP
                               : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
        constexpr VkPipelineViewportStateCreateInfo viewport{
            .sType         = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
            .viewportCount = 1,
            .scissorCount  = 1};
        constexpr VkPipelineRasterizationStateCreateInfo raster{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1};
        constexpr VkPipelineMultisampleStateCreateInfo samples{
            .sType                = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
        const VkPipelineColorBlendAttachmentState alpha{
            .blendEnable         = blendOver ? VK_TRUE : VK_FALSE,
            .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
            .dstColorBlendFactor =
                subtract || add ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
            .colorBlendOp        = subtract ? VK_BLEND_OP_REVERSE_SUBTRACT : VK_BLEND_OP_ADD,
            .srcAlphaBlendFactor = subtract ? VK_BLEND_FACTOR_ZERO : VK_BLEND_FACTOR_ONE,
            .dstAlphaBlendFactor =
                subtract || add ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
            .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                              VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
        };
        const VkPipelineColorBlendStateCreateInfo blend{
            .sType           = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .attachmentCount = 1,
            .pAttachments    = &alpha};
        constexpr std::array dynamicStates{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        const VkPipelineDynamicStateCreateInfo dynamic{
            .sType             = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
            .dynamicStateCount = static_cast<uint32_t>(dynamicStates.size()),
            .pDynamicStates    = dynamicStates.data()};
        const VkGraphicsPipelineCreateInfo pipeline{
            .sType               = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
            .stageCount          = static_cast<uint32_t>(stages.size()),
            .pStages             = stages.data(),
            .pVertexInputState   = &vertex,
            .pInputAssemblyState = &assembly,
            .pViewportState      = &viewport,
            .pRasterizationState = &raster,
            .pMultisampleState   = &samples,
            .pColorBlendState    = &blend,
            .pDynamicState       = &dynamic,
            .layout              = layout_,
            .renderPass          = renderPass,
        };
        CheckVulkan(
            vkCreateGraphicsPipelines(device_, {}, 1, &pipeline, nullptr, &rasterPipeline),
            "Creating Vulkan compositor pipeline");
    } catch (...) {
        for (const auto shader : shaders) {
            vkDestroyShaderModule(device_, shader, nullptr);
        }
        vkDestroyPipeline(device_, rasterPipeline, nullptr);
        vkDestroyRenderPass(device_, renderPass, nullptr);
        throw;
    }
    for (const auto shader : shaders) {
        vkDestroyShaderModule(device_, shader, nullptr);
    }
    render_passes_[hdr] = renderPass;
    pipelines_[hdr]     = rasterPipeline;
    return renderPass;
}

/**
 * @brief Cache the load-clear variant without allocating another graphics pipeline.
 * @param hdr Whether the destination stores linear color as RGBA16F.
 */
void VulkanCompositePipeline::PrepareClear(bool hdr) {
    if (!clear_passes_[hdr]) {
        // Attachment format, samples, layout and dependencies match the normal blend pass.
        clear_passes_[hdr] =
            VulkanSceneTarget::CreateRenderPass(device_, hdr, false, VK_ATTACHMENT_LOAD_OP_CLEAR);
    }
}

/**
 * @brief Destroy the pipeline and bindings after submitted frames have completed.
 */
VulkanCompositePipeline::~VulkanCompositePipeline() {
    Reset();
}

/**
 * @brief Destroy whatever objects were created before a failure or shutdown.
 */
void VulkanCompositePipeline::Reset() noexcept {
    for (std::size_t format = 0; format < render_passes_.size(); ++format) {
        vkDestroyPipeline(device_, pipelines_[format], nullptr);
        vkDestroyRenderPass(device_, render_passes_[format], nullptr);
        vkDestroyRenderPass(device_, clear_passes_[format], nullptr);
    }
    vkDestroyPipelineLayout(device_, layout_, nullptr);
    vkDestroyDescriptorSetLayout(device_, bindings_, nullptr);
    vkDestroySampler(device_, sampler_, nullptr);
    vkDestroySampler(device_, depth_sampler_, nullptr);
    vkDestroySampler(device_, reflection_sampler_, nullptr);
}

/**
 * @brief Reuse a completed frame's descriptors, growing its pool only when needed.
 * @param pool Descriptor pool for the reusable frame slot.
 * @param capacity Allocated descriptor count, updated if the pool grows.
 * @param sets Descriptor sets retained for the frame slot.
 */
void VulkanCompositePipeline::Prepare(
    VkDescriptorPool&          pool,
    unsigned&                  capacity,
    std::span<VkDescriptorSet> sets) const {
    const auto count = static_cast<uint32_t>(sets.size());
    if (count > capacity) {
        const auto       grown = std::bit_ceil(count);
        const std::array sizes{
            VkDescriptorPoolSize{
                                 VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, grown * SampledImageCount()},
            VkDescriptorPoolSize{        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,                       grown}
        };
        const VkDescriptorPoolCreateInfo info{
            .sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets       = grown,
            .poolSizeCount = 1u + unsigned(UsesLightingData()),
            .pPoolSizes    = sizes.data()};
        VkDescriptorPool replacement{};
        CheckVulkan(
            vkCreateDescriptorPool(device_, &info, nullptr, &replacement),
            "Creating Vulkan compositor descriptor pool");
        vkDestroyDescriptorPool(device_, pool, nullptr);
        pool     = replacement;
        capacity = grown;
    } else {
        CheckVulkan(
            vkResetDescriptorPool(device_, pool, 0), "Resetting Vulkan compositor descriptors");
    }
    const std::vector<VkDescriptorSetLayout> layouts(count, bindings_);
    const VkDescriptorSetAllocateInfo        allocate{
               .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
               .descriptorPool     = pool,
               .descriptorSetCount = count,
               .pSetLayouts        = layouts.data()};
    CheckVulkan(
        vkAllocateDescriptorSets(device_, &allocate, sets.data()),
        "Allocating Vulkan compositor descriptors");
}

/**
 * @brief Bind a view's sampleable texture to its compositor descriptor.
 * @param set Descriptor set to update with the sampled image views.
 * @param source View of the main sampled color image.
 * @param layout Image layout in which the source will be sampled.
 * @param overlay Optional second image view. When absent, the main source is reused.
 * @param overlayLayout Layout of the secondary input when supplied.
 * @param overlaySampler Native sampler of an uploaded color-effect texture, when present.
 * @param mask Optional transition mask view, with the source used as a valid fallback.
 * @param maskSampler Native sampler for the transition mask if authored.
 * @param selection Optional receiver mask for selective screen-space reflections.
 */
void VulkanCompositePipeline::Bind(
    VkDescriptorSet set,
    VkImageView     source,
    VkImageLayout   layout,
    VkImageView     overlay,
    VkImageLayout   overlayLayout,
    VkSampler       overlaySampler,
    VkImageView     mask,
    VkSampler       maskSampler,
    VkImageView     selection) const {
    // Keep the second binding valid for the shared color shader without acquiring a dummy image.
    const std::array images{
        VkDescriptorImageInfo{          {},source,                                                 layout                  },
        VkDescriptorImageInfo{
                              overlaySampler ? overlaySampler : sampler_,
                              overlay ? overlay : source,
                              overlay ? overlayLayout : layout                             },
        VkDescriptorImageInfo{
                              maskSampler ? maskSampler : sampler_,
                              mask ? mask : source,
                              mask ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : layout     },
        VkDescriptorImageInfo{
                              {},
                              selection ? selection : source,
                              selection ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : layout}
    };
    std::array<VkWriteDescriptorSet, 4> writes{};
    const unsigned count = mode_ == Mode::OCCLUSION ? 4u : std::min(3u, SampledImageCount());
    for (unsigned binding = 0; binding < count; ++binding) {
        writes[binding] = {
            .sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet          = set,
            .dstBinding      = binding,
            .descriptorCount = 1,
            .descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo      = &images[binding]};
    }
    vkUpdateDescriptorSets(device_, count, writes.data(), 0, nullptr);
}

/**
 * @brief Blend ordered layers with one load/store pair, even when viewports overlap.
 * @param commands Recording buffer with all layer inputs already transitioned.
 * @param frame Owns the ordered composition operations.
 * @param first First operation corresponding to the descriptor span.
 * @param target Parent color attachment shared by this run.
 * @param sets One preallocated descriptor per source in painter order.
 */
void VulkanCompositePipeline::DrawLayers(
    VkCommandBuffer                  commands,
    const Frame&                     frame,
    std::size_t                      first,
    const VulkanSceneTarget&         target,
    std::span<const VkDescriptorSet> sets) const {
    const auto& head = std::get<CompositePass>(frame.passes_[first]);
    if (sets.size() == 1) {
        /*
         * Retain the narrow render area for a single clipped update.
         */
        const std::array filters{
            head.grayscale_, head.opacity_, head.film_offset_[0], head.film_offset_[1]};
        DrawQuad(
            commands,
            head.destination_,
            head.clip_,
            target,
            sets.front(),
            filters,
            head.clear_ ? &*head.clear_ : nullptr);
        return;
    }
    const auto   size = target.color_.size_;
    VkClearValue clear{};
    if (head.clear_) {
        const auto c = *head.clear_;
        clear.color  = {
            {c.r_ * c.a_, c.g_ * c.a_, c.b_ * c.a_, c.a_}
        };
    }
    const VkRenderPassBeginInfo render{
        .sType           = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass      = head.clear_ ? clear_passes_[target.hdr_] : render_passes_[target.hdr_],
        .framebuffer     = target.color_framebuffer_,
        .renderArea      = {{0, 0}, {uint32_t(size.width_), uint32_t(size.height_)}},
        .clearValueCount = head.clear_ ? 1u : 0u,
        .pClearValues    = head.clear_ ? &clear : nullptr
    };
    vkCmdBeginRenderPass(commands, &render, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_[target.hdr_]);
    for (std::size_t i = 0; i < sets.size(); ++i) {
        /*
         * Each layer clips independently. The first clear must cover the whole
         * attachment even when the first viewport covers only a small tile.
         */
        const auto&    layer = std::get<CompositePass>(frame.passes_[first + i]);
        const auto&    clip  = layer.clip_;
        const auto&    rect  = layer.destination_;
        const VkRect2D scissor{
            {              clip.x_,                clip.y_},
            {uint32_t(clip.width_), uint32_t(clip.height_)}
        };
        const VkViewport viewport{
            float(rect.x_), float(rect.y_), float(rect.width_), float(rect.height_), 0, 1};
        const std::array filters{
            layer.grayscale_, layer.opacity_, layer.film_offset_[0], layer.film_offset_[1]};
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetScissor(commands, 0, 1, &scissor);
        vkCmdBindDescriptorSets(
            commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &sets[i], 0, nullptr);
        vkCmdPushConstants(
            commands, layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(filters), filters.data());
        vkCmdDraw(commands, 3, 1, 0, 0);
    }
    vkCmdEndRenderPass(commands);
}

/**
 * @brief Blend the given instance range directly into a View's retained attachment.
 * @param commands Command buffer currently recording outside a render pass.
 * @param pass Destination scissor and range in the instance buffer.
 * @param target Prepared view color attachment.
 * @param instances Native vertex buffer holding the frame's packed rectangle instances.
 */
void VulkanCompositePipeline::DrawCanvas(
    VkCommandBuffer          commands,
    const CanvasPass&        pass,
    const VulkanSceneTarget& target,
    VkBuffer                 instances) const {
    // Render only the visible rectangle of the prepared target.
    const auto&    clip = pass.clip_;
    const auto&    size = target.color_.size_;
    const VkRect2D scissor{
        {              clip.x_,                clip.y_},
        {uint32_t(clip.width_), uint32_t(clip.height_)}
    };

    // The shared instance buffer uses +Y up in clip space. Flip the viewport to keep the
    // origin of the View and its physical scissor at the top-left corner.
    const VkViewport viewport{
        0, float(size.height_), float(size.width_), -float(size.height_), 0, 1};
    const VkRenderPassBeginInfo render{
        .sType       = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass  = render_passes_[target.hdr_],
        .framebuffer = target.color_framebuffer_,
        .renderArea  = scissor};

    // Bind this batch's byte range in the shared instance upload.
    const VkDeviceSize offset = pass.first_ * sizeof(CanvasInstance);
    vkCmdBeginRenderPass(commands, &render, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_[target.hdr_]);
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &scissor);
    vkCmdBindVertexBuffers(commands, 0, 1, &instances, &offset);
    vkCmdDraw(commands, 4, uint32_t(pass.count_), 0, 0);
    vkCmdEndRenderPass(commands);
}

/**
 * @brief Apply FXAA with linearly sampled input texels.
 * @param commands Recording command buffer that receives the GPU work.
 * @param target Destination selected for this pass.
 * @param inputSize Input image width and height in pixels.
 * @param set Descriptor set for the textures or buffers consumed by the draw.
 */
void VulkanCompositePipeline::DrawFxaa(
    VkCommandBuffer          commands,
    const VulkanSceneTarget& target,
    PixelSize                inputSize,
    VkDescriptorSet          set) const {
    const PixelRect  region{0, 0, target.color_.size_.width_, target.color_.size_.height_};
    const std::array pixelSize{1.0f / inputSize.width_, 1.0f / inputSize.height_};
    DrawQuad(commands, region, region, target, set, pixelSize);
}

/**
 * @brief Evaluates one configured color effect into a compatible target.
 * @param commands Recording command buffer that receives the GPU work.
 * @param target Destination selected for this pass.
 * @param pass Effect configuration and resources for this draw.
 * @param inputSize Input image width and height in pixels.
 * @param set Descriptor set for the textures or buffers consumed by the draw.
 */
void VulkanCompositePipeline::DrawColorEffect(
    VkCommandBuffer          commands,
    const VulkanSceneTarget& target,
    const PostProcessPass&   pass,
    PixelSize                inputSize,
    VkDescriptorSet          set) const {
    const PixelRect region{0, 0, target.color_.size_.width_, target.color_.size_.height_};
    const auto      controls = ColorEffectControls(pass, inputSize);
    DrawQuad(commands, region, region, target, set, controls);
}

/**
 * @brief Draw a full-extent replacement pass with its packed shader controls.
 * @param commands Recording command buffer.
 * @param target Current destination attachment.
 * @param controls Pixel-space grid and blend controls.
 * @param set Sampling bindings for the preceding image and optional atlas.
 */
void VulkanCompositePipeline::DrawWithControls(
    VkCommandBuffer          commands,
    const VulkanSceneTarget& target,
    std::span<const float>   controls,
    VkDescriptorSet          set) const {
    const PixelRect region{0, 0, target.color_.size_.width_, target.color_.size_.height_};
    DrawQuad(commands, region, region, target, set, controls);
}

void VulkanCompositePipeline::DrawBokeh(
    VkCommandBuffer          commands,
    const VulkanSceneTarget& target,
    const BokehPass&         pass,
    VkDescriptorSet          set) const {
    const auto      size = target.color_.size_;
    const PixelRect region{0, 0, size.width_, size.height_};
    DrawQuad(commands, region, region, target, set, pass.Controls(size));
}

void VulkanCompositePipeline::BindUnrealBloom(
    VkDescriptorSet                                                set,
    std::span<const VkImageView, UnrealBloomOptions::level_count_> levels) const {
    std::array<VkDescriptorImageInfo, UnrealBloomOptions::level_count_> images;
    for (std::size_t i = 0; i < levels.size(); ++i) {
        images[i] = {{}, levels[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    }
    const VkWriteDescriptorSet write{
        .sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet          = set,
        .dstBinding      = 0,
        .descriptorCount = UnrealBloomOptions::level_count_,
        .descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo      = images.data()};
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
}

void VulkanCompositePipeline::DrawUnrealBloom(
    VkCommandBuffer                 commands,
    const VulkanSceneTarget&        target,
    const UnrealBloomCompositePass& pass,
    VkDescriptorSet                 set) const {
    const auto      size = target.color_.size_;
    const PixelRect region{0, 0, size.width_, size.height_};
    DrawQuad(commands, region, region, target, set, pass.gains_);
}

/**
 * @brief Draw the SMAA weight image using the physical pixel step.
 * @param commands Active recording command buffer.
 * @param target Weight attachment of the same extent as the source edges.
 * @param set Descriptor set containing both sampled images.
 */
void VulkanCompositePipeline::DrawSmaaWeights(
    VkCommandBuffer          commands,
    const VulkanSceneTarget& target,
    VkDescriptorSet          set) const {
    const auto       size = target.color_.size_;
    const PixelRect  region{0, 0, size.width_, size.height_};
    const std::array step{1.0f / size.width_, 1.0f / size.height_};
    DrawQuad(commands, region, region, target, set, step);
}

/**
 * @brief Select descriptor storage shared by both destination color formats.
 * @return Number of image/sampler pairs per pass.
 */
unsigned VulkanCompositePipeline::SampledImageCount() const noexcept {
    switch (mode_) {
    case Mode::UNREAL_BLOOM:              return UnrealBloomOptions::level_count_;
    case Mode::TRANSITION:
    case Mode::PIXELATED:                 return 3;
    case Mode::OUTLINE_MASK:
    case Mode::OUTLINE:
    case Mode::OUTLINE_SOBEL:             return 5;
    case Mode::SCREEN_REFLECTION:
    case Mode::SCREEN_REFLECTION_RESOLVE: return 6;
    case Mode::AMBIENT_GATHER:
    case Mode::OCCLUSION:
    case Mode::AMBIENT_FILTER:
    case Mode::AMBIENT_RESOLVE:
    case Mode::INDIRECT_GATHER:
    case Mode::INDIRECT_FILTER:
    case Mode::INDIRECT_RESOLVE:
    case Mode::INDIRECT_TEMPORAL:
    case Mode::CUSTOM_SHADER:             return 4;
    case Mode::COLOR_EFFECT:
    case Mode::BOKEH:
    case Mode::SMAA_WEIGHTS:
    case Mode::LUT:
    case Mode::HALFTONE_PASS:             return 2;
    default:                              return 1;
    }
}

/**
 * @brief Write the custom pass's four sampled-image bindings as one descriptor update.
 * @param set Native descriptor allocation tied to the current frame slot.
 * @param inputs Primary and auxiliary image views with their selected samplers.
 */
void VulkanCompositePipeline::BindShader(
    VkDescriptorSet                             set,
    const std::array<VkDescriptorImageInfo, 4>& inputs) const {
    auto                                images = inputs;
    std::array<VkWriteDescriptorSet, 4> writes{};
    for (unsigned binding = 0; binding < writes.size(); ++binding) {
        // Unset auxiliary textures use the same clamp and filtering as the primary image.
        if (!images[binding].sampler) {
            images[binding].sampler = sampler_;
        }
        writes[binding] = {
            .sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet          = set,
            .dstBinding      = binding,
            .descriptorCount = 1,
            .descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo      = &images[binding]};
    }
    vkUpdateDescriptorSets(device_, writes.size(), writes.data(), 0, nullptr);
}

/**
 * @brief Bind the four AO image views, including the depth attachment in its sampled layout.
 */
void VulkanCompositePipeline::BindAmbient(
    VkDescriptorSet                   set,
    const std::array<VkImageView, 4>& views) const {
    std::array<VkDescriptorImageInfo, 4> images{};
    std::array<VkWriteDescriptorSet, 4>  writes{};
    for (unsigned binding = 0; binding < views.size(); ++binding) {
        images[binding] = {
            {},
            views[binding],
            binding == 1 ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                         : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        writes[binding] = {
            .sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet          = set,
            .dstBinding      = binding,
            .descriptorCount = 1,
            .descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo      = &images[binding]};
    }
    vkUpdateDescriptorSets(
        device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
}

/**
 * @brief Write mask or color descriptors while preserving authored pattern filtering and wrap.
 * @param set Descriptor set for the current outline stage.
 * @param images Sampled bindings ordered according to the outline shader.
 */
void VulkanCompositePipeline::BindOutline(
    VkDescriptorSet                             set,
    const std::array<VkDescriptorImageInfo, 5>& images) const {
    auto pattern = images.back();
    if (!pattern.sampler) {
        pattern.sampler = sampler_;
    }
    std::array<VkWriteDescriptorSet, 5> writes{};
    for (uint32_t binding = 0; binding < writes.size(); ++binding) {
        writes[binding] = {
            .sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet          = set,
            .dstBinding      = binding,
            .descriptorCount = 1,
            .descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo      = binding == images.size() - 1 ? &pattern : &images[binding]};
    }
    vkUpdateDescriptorSets(
        device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
}

/**
 * @brief Set the four sampled inputs and the bounded scene data range for diffuse lighting.
 * @param set Descriptor set owned by the current frame slot.
 * @param views Radiance or filtered bounce, native depth, world normals and diffuse response.
 * @param data For this draw only, camera matrices and emitter records.
 */
void VulkanCompositePipeline::BindIndirect(
    VkDescriptorSet                   set,
    const std::array<VkImageView, 4>& views,
    const VkDescriptorBufferInfo&     data) const {
    BindAmbient(set, views);
    const VkWriteDescriptorSet storage{
        .sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet          = set,
        .dstBinding      = 4,
        .descriptorCount = 1,
        .descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        .pBufferInfo     = &data};
    vkUpdateDescriptorSets(device_, 1, &storage, 0, nullptr);
}

/**
 * @brief Write SSR sampled inputs and the corresponding scene trace constants.
 * @param set Descriptor set for the current draw.
 * @param views Views of opaque color, depth, normals, response, environment and reflection atlas.
 * @param environmentSampler Native IBL sampling state, absent for the fallback binding.
 * @param data Projection and trace constants retained in fenced storage.
 */
void VulkanCompositePipeline::BindReflection(
    VkDescriptorSet                   set,
    const std::array<VkImageView, 6>& views,
    VkSampler                         environmentSampler,
    const VkDescriptorBufferInfo&     data) const {
    std::array<VkDescriptorImageInfo, 6> images{};
    std::array<VkWriteDescriptorSet, 7>  writes{};
    for (unsigned binding = 0; binding < images.size(); ++binding) {
        images[binding] = {
            binding == 4 ? (environmentSampler ? environmentSampler : sampler_) : VK_NULL_HANDLE,
            views[binding],
            binding == 1 ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                         : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        writes[binding] = {
            .sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet          = set,
            .dstBinding      = binding == 5 ? 6u : binding,
            .descriptorCount = 1,
            .descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo      = &images[binding]};
    }
    writes.back() = {
        .sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet          = set,
        .dstBinding      = 5,
        .descriptorCount = 1,
        .descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        .pBufferInfo     = &data};
    vkUpdateDescriptorSets(
        device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
}

/**
 * @brief Reuse the fullscreen triangle and viewport for the AO stage's own target extent.
 */
void VulkanCompositePipeline::DrawAmbient(
    VkCommandBuffer              commands,
    const VulkanSceneTarget&     target,
    VkDescriptorSet              set,
    const std::array<float, 24>& controls) const {
    const auto      size = target.color_.size_;
    const PixelRect region{0, 0, size.width_, size.height_};
    DrawQuad(commands, region, region, target, set, controls);
}

/**
 * @brief Draw one full-resolution lookup without an additional conversion attachment.
 * @param commands Active command buffer.
 * @param target Output of the grading stage.
 * @param pass Domain, strength, and volume size for the shader.
 * @param set Bindings of the input and volume.
 */
void VulkanCompositePipeline::DrawLut(
    VkCommandBuffer          commands,
    const VulkanSceneTarget& target,
    const LutPass&           pass,
    VkDescriptorSet          set) const {
    const auto      size = target.color_.size_;
    const PixelRect region{0, 0, size.width_, size.height_};
    DrawQuad(commands, region, region, target, set, pass.Controls());
}

/**
 * @brief Apply tone mapping and display encoding after linear-alpha composition.
 * @param commands Recording command buffer that receives the GPU work.
 * @param target Destination selected for this pass.
 * @param pass Color conversion and retained source encoding.
 * @param set Descriptor set for the textures or buffers consumed by the draw.
 */
void VulkanCompositePipeline::DrawOutput(
    VkCommandBuffer          commands,
    const VulkanSceneTarget& target,
    const OutputPass&        pass,
    VkDescriptorSet          set) const {
    const PixelRect  region{0, 0, target.color_.size_.width_, target.color_.size_.height_};
    const std::array controls{
        pass.transform_.exposure_,
        static_cast<float>(pass.transform_.tone_mapping_),
        pass.transform_.srgb_ ? 1.0f : 0.0f,
        pass.decode_srgb_ ? 1.0f : 0.0f};
    DrawQuad(commands, region, region, target, set, controls);
}

/**
 * @brief Display linear near-to-far depth in the View's color image.
 * @param commands Recording command buffer that receives the GPU work.
 * @param target Destination selected for this pass.
 * @param pass Recorded pass data, including the view bounds and render settings.
 * @param set Descriptor set for the textures or buffers consumed by the draw.
 */
void VulkanCompositePipeline::DrawDepth(
    VkCommandBuffer          commands,
    const VulkanSceneTarget& target,
    const DepthPreviewPass&  pass,
    VkDescriptorSet          set) const {
    const PixelRect  region{0, 0, target.color_.size_.width_, target.color_.size_.height_};
    const std::array planes{pass.orthographic_ ? -1.0f : pass.near_plane_, pass.far_plane_};
    DrawQuad(commands, region, region, target, set, planes);
}

/**
 * @brief Record the fullscreen draw with the parameters for this pipeline variant.
 * @param commands Recording command buffer that receives the GPU work.
 * @param rect Destination rectangle before clipping.
 * @param clip Pixel bounds restricting writes to the destination.
 * @param target Destination selected for this pass.
 * @param set Descriptor set for the textures or buffers consumed by the draw.
 * @param parameters Per-draw values passed to the shader.
 * @param clearColor Optional straight-alpha color for an attachment-wide clear.
 */
void VulkanCompositePipeline::DrawQuad(
    VkCommandBuffer          commands,
    PixelRect                rect,
    PixelRect                clip,
    const VulkanSceneTarget& target,
    VkDescriptorSet          set,
    std::span<const float>   parameters,
    const Color*             clearColor) const {
    const VkRect2D scissor{
        {              clip.x_,                clip.y_},
        {uint32_t(clip.width_), uint32_t(clip.height_)}
    };
    const VkViewport viewport{
        float(rect.x_), float(rect.y_), float(rect.width_), float(rect.height_), 0, 1};
    const bool   custom = mode_ == Mode::CUSTOM_SHADER;
    VkClearValue clear{};
    auto         area = scissor;
    if (clearColor) {
        // The load action covers the entire target; the subsequent blend stays clipped.
        const auto extent = target.color_.size_;
        area              = {
            {                      0,                        0},
            {uint32_t(extent.width_), uint32_t(extent.height_)}
        };
        const auto c = *clearColor;
        clear.color  = {
            {c.r_ * c.a_, c.g_ * c.a_, c.b_ * c.a_, c.a_}
        };
    }
    const VkRenderPassBeginInfo render{
        .sType           = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass      = clearColor ? clear_passes_[target.hdr_] : render_passes_[target.hdr_],
        .framebuffer     = target.color_framebuffer_,
        .renderArea      = area,
        .clearValueCount = custom || clearColor ? 1u : 0u,
        .pClearValues    = custom || clearColor ? &clear : nullptr};
    vkCmdBeginRenderPass(commands, &render, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_[target.hdr_]);
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &scissor);
    vkCmdBindDescriptorSets(
        commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &set, 0, nullptr);
    /*
     * The canvas resolve uses integer pixel coordinates and needs no uniforms.
     * Vulkan forbids a zero-length push constant update.
     */
    if (!parameters.empty()) {
        vkCmdPushConstants(
            commands,
            layout_,
            custom ? VkShaderStageFlags{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT}
                   : VkShaderStageFlags{VK_SHADER_STAGE_FRAGMENT_BIT},
            0,
            parameters.size_bytes(),
            parameters.data());
    }
    vkCmdDraw(commands, 3, 1, 0, 0);
    vkCmdEndRenderPass(commands);
}

void VulkanCompositePipeline::DrawCanvasResolve(
    VkCommandBuffer          commands,
    const VulkanSceneTarget& target,
    VkDescriptorSet          set) const {
    const PixelRect region{0, 0, target.color_.size_.width_, target.color_.size_.height_};
    DrawQuad(commands, region, region, target, set, {});
}

}  // namespace XOS::Nerion::Detail
