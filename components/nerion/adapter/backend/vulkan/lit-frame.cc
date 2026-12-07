/**
 * @file lit-frame.cc
 * @brief Pack material and lighting blocks into a persistently mapped frame-slot buffer.
 */

#include "lit-frame.h"
#include "../../lit-draw.h"
#include "../../../scene/ibl/specular-integration.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <stdexcept>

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

static_assert(offsetof(MaterialBlock, parameters_) == 128 && sizeof(MaterialBlock) == 1104);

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
}

/**
 * @brief Release the slot's descriptor after its frame fence has finished.
 */
VulkanLitFrame::~VulkanLitFrame() {
    vkDestroyDescriptorPool(context_.device_, pool_, nullptr);
}

/**
 * @brief Upload one light block per SceneView and one material block per lit draw.
 * @param frame Frame data for the current submission.
 * @param layout Compatible layout that defines how the resources are bound.
 */
void VulkanLitFrame::Prepare(const Frame& frame, VkDescriptorSetLayout layout) {
    // An instance range can reuse a single neutral RGB block. Standalone and shadow shaders
    // retain their original material and alpha data even when a beauty pass batches the mesh.
    const auto draws = std::span{frame.draws_};
    std::vector<std::pair<std::size_t, std::size_t>> runs;
    VkDeviceSize litCount = 0;
    for (std::size_t index = 0; index < draws.size();) {
        const auto count = RasterInstanceCount(draws.subspan(index), draws.size() - index);
        if (draws[index].material_.UsesSurfaceShader()) {
            litCount += count;
            if (count > 1) {
                runs.emplace_back(index, count);
            }
        }
        index += count;
    }
    if (frame.lighting_.empty()) {
        return;
    }
    const auto materialCount = litCount + runs.size();
    const auto stride = Align(sizeof(MaterialBlock), alignment_);
    // Keep one immutable lookup at the start of each frame slot, outside both dynamic blocks.
    const auto& dfg = SpecularIntegrationWords();
    const auto  lookupBytes = Align(sizeof(dfg), alignment_);
    // Dynamic descriptor offsets are 32-bit, including on a 64-bit host.
    constexpr VkDeviceSize limit = std::numeric_limits<std::uint32_t>::max();
    if (frame.lighting_.size() > (limit - lookupBytes) / lighting_stride_) {
        throw std::length_error("Vulkan view lighting offsets exceed the device descriptor range");
    }
    const auto lightBytes = lookupBytes + frame.lighting_.size() * lighting_stride_;
    if (materialCount > (limit - lightBytes) / stride) {
        throw std::length_error("Vulkan material offsets exceed the device descriptor range");
    }
    const auto required = lightBytes + materialCount * stride;
    if (!buffer_ || buffer_->Bytes().size() < required) {
        auto buffer = std::make_unique<VulkanBuffer>(
            context_, std::bit_ceil(required), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        std::memcpy(buffer->Bytes().data(), dfg.data(), sizeof(dfg));
        if (!descriptor_) {
            if (!pool_) {
                constexpr std::array sizes{
                    VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 2},
                    VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1}};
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
            VkDescriptorBufferInfo{buffer->buffer_, 0, sizeof(MaterialBlock)},
            VkDescriptorBufferInfo{buffer->buffer_, lookupBytes, sizeof(SceneLighting)},
            VkDescriptorBufferInfo{buffer->buffer_, 0, sizeof(dfg)}
        };
        std::array<VkWriteDescriptorSet, bindings.size()> writes{};
        for (std::uint32_t binding = 0; binding < writes.size(); ++binding) {
            writes[binding] = {
                .sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet          = descriptor_,
                .dstBinding      = binding,
                .descriptorCount = 1,
                .descriptorType  = binding == 2 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
                                                : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
                .pBufferInfo     = &bindings[binding]};
        }
        vkUpdateDescriptorSets(context_.device_, writes.size(), writes.data(), 0, nullptr);
        buffer_ = std::move(buffer);
    }

    auto bytes = buffer_->Bytes();
    for (std::size_t i = 0; i < frame.lighting_.size(); ++i) {
        std::memcpy(
            bytes.data() + lookupBytes + i * lighting_stride_, &frame.lighting_[i],
            sizeof(SceneLighting));
    }
    offsets_.resize(frame.draws_.size());
    auto position = lightBytes;
    for (std::size_t i = 0; i < frame.draws_.size(); ++i) {
        const auto& draw = frame.draws_[i];
        if (draw.material_.UsesSurfaceShader()) {
            LitDraw lit{draw};
            const MaterialBlock block{draw.model_, lit.normal_matrix_, lit.parameters_};
            std::memcpy(bytes.data() + position, &block, sizeof(block));
            offsets_[i] = static_cast<std::uint32_t>(position);
            position += stride;
        }
    }
    instance_offsets_.clear();
    if (!runs.empty()) {
        instance_offsets_.resize(draws.size());
    }
    for (const auto& [first, count] : runs) {
        const auto& draw = draws[first];
        LitDraw lit{draw};
        lit.parameters_[0] = {1, 1, 1, lit.parameters_[0].w};
        const MaterialBlock block{draw.model_, lit.normal_matrix_, lit.parameters_};
        std::memcpy(bytes.data() + position, &block, sizeof(block));
        std::ranges::fill(std::span{instance_offsets_}.subspan(first, count),
                          static_cast<std::uint32_t>(position));
        position += stride;
    }
}

/**
 * @brief Bind the draw and view offsets while retaining the same buffer descriptor set.
 * @param commands Recording command buffer that receives the GPU work.
 * @param layout Compatible layout that defines how the resources are bound.
 * @param draw Draw whose geometry, material or pose is being prepared.
 * @param lighting Scene-view lighting index used to select the uniform block.
 * @param instanced Whether per-instance RGB replaces the uniform material RGB.
 */
void VulkanLitFrame::Bind(
    VkCommandBuffer  commands,
    VkPipelineLayout layout,
    std::size_t      draw,
    std::size_t      lighting,
    bool             instanced) const noexcept {
    const std::array offsets{
        instanced ? instance_offsets_[draw] : offsets_[draw],
        static_cast<std::uint32_t>(lighting * lighting_stride_)};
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
 * @param lighting View index used to select the scene's fog block.
 */
void VulkanLitFrame::BindView(
    VkCommandBuffer commands, VkPipelineLayout layout, std::size_t lighting) const noexcept {
    const std::array offsets{0u, static_cast<std::uint32_t>(lighting * lighting_stride_)};
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout,
                            2, 1, &descriptor_, offsets.size(), offsets.data());
}

}  // namespace XOS::Nerion::Detail
