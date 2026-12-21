/**
 * @file lit-frame.cc
 * @brief Pack material and lighting blocks into a persistently mapped frame-slot buffer.
 */

#include "lit-frame.h"
#include "deformation-frame.h"
#include "../../lit-draw-cache.h"
#include "../../rect-area-tables.h"
#include "../../shadow-draw.h"
#include "../../../scene/ibl/specular-integration.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief std140 layout of DrawMaterial in the vertex and fragment stages.
 */
struct alignas(16) MaterialBlock {
    /**
     * @brief World transform, with the corresponding inverse-transpose and orientation.
     */
    Matrix model_;
    Matrix normal_;

    /**
     * @brief Shared material semantics packed by LitDraw.
     */
    decltype(LitDraw::parameters_) parameters_;
};

static_assert(offsetof(MaterialBlock, parameters_) == 128 && sizeof(MaterialBlock) == 1344);

/**
 * @brief Uniform block usage for ordinary draws and commands with a separate instance stream.
 */
constexpr std::uint8_t kOrdinary  = 1;
constexpr std::uint8_t kInstanced = 2;

/**
 * @brief Round a block stride to the required Vulkan alignment, which is a power of two.
 * @param size Requested dimensions or storage size for the resource.
 * @param alignment Required alignment of the buffer offset or data layout.
 * @return Device offset rounded up to the required alignment.
 */
VkDeviceSize Align(VkDeviceSize size, VkDeviceSize alignment) {
    return (size + alignment - 1) & ~(alignment - 1);
}

}  // namespace

/**
 * @brief Borrow the device and cache its required alignment for dynamic offsets.
 * @param context Borrowed graphics context that must outlive the allocated resource.
 */
VulkanLitFrame::VulkanLitFrame(const VulkanContext& context) : context_(context) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(context.physical_, &properties);
    alignment_       = properties.limits.minUniformBufferOffsetAlignment;
    lighting_stride_ = Align(sizeof(SceneLighting), alignment_);
    clipping_stride_ = Align(sizeof(RasterMaterial), alignment_);
}

/**
 * @brief Release the slot's descriptor after its frame fence has finished.
 */
VulkanLitFrame::~VulkanLitFrame() {
    vkDestroyDescriptorPool(context_.device_, pool_, nullptr);
}

/**
 * @brief Upload one light block per view and the materials referenced by scheduled commands.
 * @param frame Frame data for the current submission.
 * @param layout Compatible layout that defines how the resources are bound.
 * @param deformation Actual instance storage selected by this frame slot.
 */
void VulkanLitFrame::Prepare(
    const Frame&                  frame,
    VkDescriptorSetLayout         layout,
    const VulkanDeformationFrame* deformation) {
    if (frame.lighting_.empty()) {
        return;
    }
    const auto draws = std::span{frame.draws_};
    material_use_.assign(draws.size(), 0);
    const auto mark = [&](const DrawPass& pass, std::size_t first, std::size_t end) {
        auto instanceRuns = deformation ? deformation->InstanceRuns(first)
                                        : std::span<const VulkanRasterInstanceRun>{};
        for (auto index = first; index < end;) {
            const auto& draw = draws[index];
            // Backdrop-only glass capture omits opaque packets in the resumed range.
            if (pass.CapturesBackfacesAt(index) && !draw.CapturesTransmissionBackface()) {
                ++index;
                continue;
            }
            const auto* run   = FindRasterInstanceRun(instanceRuns, index);
            const auto  count = run ? std::min(run->end_, end) - index : 1;
            if (draw.Material().UsesSurfaceShader()) {
                material_use_[index] |= count > 1 ? kInstanced : kOrdinary;
            }
            index += count;
        }
    };
    for (const auto& operation : frame.passes_) {
        if (const auto* pass = std::get_if<DrawPass>(&operation)) {
            // A boundary may turn a suffix of a planned instance run into an individual draw.
            const auto boundary = pass->OpaqueEnd();
            mark(*pass, pass->first_, boundary);
            mark(*pass, boundary, pass->first_ + pass->count_);
        }
    }
    for (const auto& plan : frame.shadow_plans_) {
        for (const auto caster : plan->casters_) {
            // A rigid depth-only caster needs no additional surface block. A lit silhouette
            // needs its own block even when the color draw is natively instanced.
            if (!(material_use_[caster] & kOrdinary) &&
                ShadowDraw{draws[caster]}.NeedsSurfaceShader(draws[caster])) {
                material_use_[caster] |= kOrdinary;
            }
        }
    }
    VkDeviceSize materialCount = 0;
    for (const auto usage : material_use_) {
        materialCount += std::popcount(usage);
    }
    const auto stride = Align(sizeof(MaterialBlock), alignment_);
    // Keep the immutable fits before the frame data. Each LTC block remains within 16 KiB.
    const auto& dfg         = SpecularIntegrationWords();
    const auto& areaTables  = RectAreaTables();
    const auto  areaOffset  = Align(sizeof(dfg), alignment_);
    const auto  areaStride  = Align(sizeof(areaTables.front()), alignment_);
    const auto  lookupBytes = areaOffset + areaTables.size() * areaStride;
    // Dynamic descriptor offsets are 32-bit, including on a 64-bit host.
    constexpr VkDeviceSize limit = std::numeric_limits<std::uint32_t>::max();
    if (frame.lighting_.size() > (limit - lookupBytes) / lighting_stride_) {
        throw std::length_error("Vulkan view lighting offsets exceed the device descriptor range");
    }
    const auto lightBytes = lookupBytes + frame.lighting_.size() * lighting_stride_;
    if (materialCount > (limit - lightBytes) / stride) {
        throw std::length_error("Vulkan material offsets exceed the device descriptor range");
    }
    clipping_base_ = lightBytes + materialCount * stride;
    // Index zero always exists so unclipped draws share one descriptor offset.
    const auto clipCount = std::max<std::size_t>(1, frame.raster_materials_.size());
    if (clipCount > (limit - clipping_base_) / clipping_stride_) {
        throw std::length_error("Vulkan clipping offsets exceed the device descriptor range");
    }
    const auto required = clipping_base_ + clipCount * clipping_stride_;
    const bool replace  = !buffer_ || buffer_->Size() < required;
    if (replace) {
        auto buffer = std::make_unique<VulkanBuffer>(
            context_, std::bit_ceil(required), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        std::memcpy(buffer->Bytes().data(), dfg.data(), sizeof(dfg));
        for (std::size_t index = 0; index < areaTables.size(); ++index) {
            const auto& words = areaTables[index];
            std::memcpy(
                buffer->Bytes().data() + areaOffset + index * areaStride,
                words.data(),
                sizeof(words));
        }
        if (!descriptor_) {
            if (!pool_) {
                constexpr std::array sizes{
                    VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 3},
                    VkDescriptorPoolSize{        VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4}
                };
                const VkDescriptorPoolCreateInfo info{
                    .sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                    .maxSets       = 1,
                    .poolSizeCount = sizes.size(),
                    .pPoolSizes    = sizes.data()};
                CheckVulkan(
                    vkCreateDescriptorPool(context_.device_, &info, nullptr, &pool_),
                    "Creating Vulkan forward uniform pool");
            }
            const VkDescriptorSetAllocateInfo info{
                .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                .descriptorPool     = pool_,
                .descriptorSetCount = 1,
                .pSetLayouts        = &layout};
            CheckVulkan(
                vkAllocateDescriptorSets(context_.device_, &info, &descriptor_),
                "Allocating Vulkan forward uniform bindings");
        }
        const std::array bindings{
            VkDescriptorBufferInfo{buffer->buffer_,                           0,      sizeof(MaterialBlock)                                   },
            VkDescriptorBufferInfo{buffer->buffer_,                 lookupBytes,      sizeof(SceneLighting)},
            VkDescriptorBufferInfo{buffer->buffer_,                           0,                sizeof(dfg)},
            VkDescriptorBufferInfo{buffer->buffer_,                           0,     sizeof(RasterMaterial)},
            VkDescriptorBufferInfo{buffer->buffer_,                  areaOffset, sizeof(areaTables.front())},
            VkDescriptorBufferInfo{
                                   buffer->buffer_,     areaOffset + areaStride, sizeof(areaTables.front())},
            VkDescriptorBufferInfo{
                                   buffer->buffer_, areaOffset + 2 * areaStride, sizeof(areaTables.front())}
        };
        std::array<VkWriteDescriptorSet, bindings.size()> writes{};
        for (std::uint32_t binding = 0; binding < writes.size(); ++binding) {
            writes[binding] = {
                .sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet          = descriptor_,
                .dstBinding      = binding,
                .descriptorCount = 1,
                .descriptorType  = binding == 0 || binding == 1 || binding == 3
                                       ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
                                       : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                .pBufferInfo     = &bindings[binding]};
        }
        vkUpdateDescriptorSets(context_.device_, writes.size(), writes.data(), 0, nullptr);
        buffer_ = std::move(buffer);
    }

    // Only compare a fenced, host-cached mapping whose previous material layout matches.
    // Updating light or clipping data can otherwise overwrite bytes belonging to an old layout.
    const auto previous = std::exchange(material_range_, {});
    const bool compare =
        !replace && buffer_->HostCached() && previous == std::array{lightBytes, clipping_base_};
    auto bytes = buffer_->Bytes();
    for (std::size_t i = 0; i < frame.lighting_.size(); ++i) {
        std::memcpy(
            bytes.data() + lookupBytes + i * lighting_stride_,
            &frame.lighting_[i],
            sizeof(SceneLighting));
    }
    for (std::size_t i = 0; i < clipCount; ++i) {
        std::memcpy(
            bytes.data() + clipping_base_ + i * clipping_stride_,
            &frame.RasterState(static_cast<unsigned>(i)),
            sizeof(RasterMaterial));
    }
    offsets_.resize(frame.draws_.size());
    instance_offsets_.resize(frame.draws_.size());
    auto       position = lightBytes;
    const auto write    = [&](const Draw& draw, const LitDraw& lit) {
        auto* const destination = bytes.data() + position;
        const auto  offset      = static_cast<std::uint32_t>(position);
        position += stride;
        // Copy each field from its producer directly into the mapped std140 layout. Avoid
        // constructing a second full material block just to write its matrix and parameter rows.
        std::memcpy(
            destination + offsetof(MaterialBlock, model_), &draw.model_, sizeof(draw.model_));
        std::memcpy(
            destination + offsetof(MaterialBlock, normal_),
            &lit.normal_matrix_,
            sizeof(lit.normal_matrix_));
        auto* const material   = destination + offsetof(MaterialBlock, parameters_);
        const auto* parameters = lit.parameters_.data();
        if (!compare || std::memcmp(material, parameters, sizeof(lit.parameters_)) != 0) {
            std::memcpy(material, parameters, sizeof(lit.parameters_));
        }
        return offset;
    };
    LitDrawCache packedLit;
    for (std::size_t i = 0; i < draws.size(); ++i) {
        const auto usage = material_use_[i];
        if (!usage) {
            continue;
        }
        const auto& draw = draws[i];
        auto&       lit  = packedLit.Prepare(draw);
        if (usage & kOrdinary) {
            offsets_[i] = write(draw, lit);
        }
        if (usage & kInstanced) {
            // Native placements supply their own tinted RGB while retaining shared alpha.
            lit.UseInstanceTint();
            instance_offsets_[i] = write(draw, lit);
        }
    }
    material_range_ = {lightBytes, clipping_base_};
}

/**
 * @brief Bind the draw and view offsets while retaining the same buffer descriptor set.
 * @param commands Recording command buffer that receives the GPU work.
 * @param layout Compatible layout that defines how the resources are bound.
 * @param draw Draw whose geometry, material or pose is being prepared.
 * @param lighting Scene-view lighting index used to select the uniform block.
 * @param instanced Whether per-instance RGB replaces the uniform material RGB.
 * @param clipping Index of the material planes or the empty record.
 */
void VulkanLitFrame::Bind(
    VkCommandBuffer  commands,
    VkPipelineLayout layout,
    std::size_t      draw,
    std::size_t      lighting,
    bool             instanced,
    unsigned         clipping) const noexcept {
    const std::array offsets{
        instanced ? instance_offsets_[draw] : offsets_[draw],
        static_cast<std::uint32_t>(lighting * lighting_stride_),
        static_cast<std::uint32_t>(clipping_base_ + clipping * clipping_stride_)};
    vkCmdBindDescriptorSets(
        commands,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        layout,
        2,
        1,
        &descriptor_,
        offsets.size(),
        offsets.data());
}

/**
 * @brief Bind only the View mapping for a fragment that does not read surface uniforms.
 * @param commands Recording command buffer.
 * @param layout Pipeline layout using the shared dynamic binding.
 * @param lighting View index used to select the scene raster block.
 * @param clipping Material planes for the current camera or light.
 */
void VulkanLitFrame::BindView(
    VkCommandBuffer  commands,
    VkPipelineLayout layout,
    std::size_t      lighting,
    unsigned         clipping) const noexcept {
    const std::array offsets{
        0u,
        static_cast<std::uint32_t>(lighting * lighting_stride_),
        static_cast<std::uint32_t>(clipping_base_ + clipping * clipping_stride_)};
    vkCmdBindDescriptorSets(
        commands,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        layout,
        2,
        1,
        &descriptor_,
        offsets.size(),
        offsets.data());
}

}  // namespace XOS::Nerion::Detail
