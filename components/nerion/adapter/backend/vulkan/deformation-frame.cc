/**
 * @file deformation-frame.cc
 * @brief Packs GPU morph influences and joint palettes once per Vulkan frame slot.
 */

#include "deformation-frame.h"
#include "../../raster-instance.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Byte stride of the vector records addressed by the vertex shader.
 */
constexpr auto recordSize = sizeof(glm::uvec4);
static_assert(recordSize == 16 && sizeof(Matrix) == 4 * recordSize);

/**
 * @brief Find the padding needed for the next storage descriptor start.
 * @param bytes Current byte offset in the shared pose buffer.
 * @param alignment Nonzero native alignment of storage buffer offsets.
 * @return Padding preceding the next point pose.
 */
std::size_t PosePadding(std::size_t bytes, std::size_t alignment) noexcept {
    return (alignment - bytes % alignment) % alignment;
}

}  // namespace

/**
 * @brief Retain the existing device and storage buffer capacity.
 * @param context Borrowed graphics context that must outlive the allocated resource.
 */
VulkanDeformationFrame::VulkanDeformationFrame(const VulkanContext& context) : context_(context) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(context.physical_, &properties);
    max_storage_ = properties.limits.maxStorageBufferRange;
    point_pose_alignment_ =
        std::max<std::size_t>(recordSize, properties.limits.minStorageBufferOffsetAlignment);
}

/**
 * @brief Release the pool and pose after the slot's GPU commands complete.
 */
VulkanDeformationFrame::~VulkanDeformationFrame() {
    vkDestroyDescriptorPool(context_.device_, pool_, nullptr);
}

/**
 * @brief Reset the batch and grow its mapped pose buffer or descriptor pool if needed.
 * @param draws Draws in recorded submission order.
 * @param layout Compatible layout that defines how the resources are bound.
 */
void VulkanDeformationFrame::Prepare(std::span<const Draw> draws, VkDescriptorSetLayout layout) {
    std::size_t bytes  = 0;
    std::size_t active = 0;
    for (const auto& draw : draws) {
        const auto size =
            std::span{draw.palette_}.size_bytes() + std::span{draw.morph_}.size_bytes();
        // Points address a descriptor subrange so their camera and material still fit in the
        // guaranteed 128 bytes of push constants. Meshes keep their existing whole-buffer ABI.
        const auto pad = size && !draw.geometry_->PointVertices().empty()
                             ? PosePadding(bytes, point_pose_alignment_)
                             : 0;
        if (pad > max_storage_ - bytes || size > max_storage_ - bytes - pad) {
            throw std::length_error("Vulkan frame pose data exceeds the storage buffer range");
        }
        bytes += pad + size;
        active += size != 0;
    }
    draws_.clear();
    instances_ = VK_NULL_HANDLE;
    instance_offsets_.clear();
    written_ = 0;
    // Pack a contiguous instance stream after the existing palette and morph region. Preserve
    // the ordinary path when this device's storage limit would be exceeded by the extra data.
    std::vector<std::pair<std::size_t, std::size_t>> runs;
    std::size_t instanceBytes = 0;
    for (std::size_t index = 0; index < draws.size();) {
        const auto count = RasterInstanceCount(draws.subspan(index), draws.size() - index);
        if (count > 1 && count <= (max_storage_ - bytes - instanceBytes) / sizeof(RasterInstance)) {
            runs.emplace_back(index, count);
            instanceBytes += count * sizeof(RasterInstance);
        } else if (count > 1) {
            runs.clear();
            instanceBytes = 0;
            break;
        }
        index += count;
    }
    const auto instanceStart = bytes;
    bytes += instanceBytes;
    active += !runs.empty();
    if (!active) {
        return;
    }
    // Two storage descriptors per draw and power-of-two growth must fit VkDescriptorPoolSize.
    if (active > (std::uint32_t{1} << 30)) {
        throw std::length_error("Vulkan deformation draw count exceeds descriptor capacity");
    }
    const auto count = static_cast<std::uint32_t>(active);
    draws_.resize(draws.size());
    if (!pose_ || pose_->Bytes().size() < bytes) {
        const auto desired = std::max<std::size_t>(bytes, 4096);
        const auto size =
            desired <= std::bit_floor(max_storage_) ? std::bit_ceil(desired) : max_storage_;
        pose_ = std::make_unique<VulkanBuffer>(context_, size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    }
    if (count > capacity_) {
        // Descriptor count is sized in pairs, one immutable and one mutable storage buffer.
        const auto                       grown = std::bit_ceil(count);
        const VkDescriptorPoolSize       size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, grown * 2};
        const VkDescriptorPoolCreateInfo info{
            .sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets       = grown,
            .poolSizeCount = 1,
            .pPoolSizes    = &size};
        VkDescriptorPool replacement{};
        CheckVulkan(
            vkCreateDescriptorPool(context_.device_, &info, nullptr, &replacement),
            "Creating Vulkan deformation descriptor pool");
        vkDestroyDescriptorPool(context_.device_, pool_, nullptr);
        pool_     = replacement;
        capacity_ = grown;
    } else {
        CheckVulkan(
            vkResetDescriptorPool(context_.device_, pool_, 0), "Resetting Vulkan pose descriptors");
    }
    std::vector<VkDescriptorSetLayout> layouts(count, layout);
    std::vector<VkDescriptorSet>       descriptors(count);
    const VkDescriptorSetAllocateInfo  allocate{
         .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
         .descriptorPool     = pool_,
         .descriptorSetCount = count,
         .pSetLayouts        = layouts.data()};
    CheckVulkan(
        vkAllocateDescriptorSets(context_.device_, &allocate, descriptors.data()),
        "Allocating Vulkan pose descriptors");
    std::size_t next = 0;
    for (std::size_t i = 0; i < draws.size(); ++i) {
        if (!draws[i].palette_.empty() || !draws[i].morph_.empty()) {
            draws_[i].descriptor_ = descriptors[next++];
        }
    }
    if (runs.empty()) {
        return;
    }
    instances_ = descriptors[next];
    instance_offsets_.resize(draws.size());
    auto position = instanceStart;
    for (const auto& [first, count] : runs) {
        for (std::size_t index = first; index < first + count; ++index) {
            const auto packed = PackRasterInstance(draws[index], glm::vec2{0});
            instance_offsets_[index] = static_cast<std::uint32_t>(position / recordSize);
            std::memcpy(pose_->Bytes().data() + position, &packed, sizeof(packed));
            position += sizeof(packed);
        }
    }
    const VkDescriptorBufferInfo info{pose_->buffer_, 0, pose_->Bytes().size()};
    // The instanced shader consumes only binding one. Deformed draws keep their existing set.
    const VkWriteDescriptorSet write{
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = instances_, .dstBinding = 1, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &info};
    vkUpdateDescriptorSets(context_.device_, 1, &write, 0, nullptr);
}

/**
 * @brief Append the palette and active morphs and retain their immutable attribute streams.
 * @param index Zero-based index of the entry to update.
 * @param draw Draw whose geometry, material or pose is being prepared.
 * @param streams Immutable attribute streams used by the deformation shader.
 * @param skinOffset Offset into the frame's packed skinning data.
 */
void VulkanDeformationFrame::Set(
    std::size_t                          index,
    const Draw&                          draw,
    const std::shared_ptr<VulkanBuffer>& streams,
    std::uint32_t                        skinOffset) {
    // Vectors and matrices use precisely the packed storage layout read by GLSL.
    const auto append = [&](auto values) {
        const auto start = static_cast<std::uint32_t>(written_ / recordSize);
        if (!values.empty()) {
            std::memcpy(pose_->Bytes().data() + written_, values.data(), values.size_bytes());
            written_ += values.size_bytes();
        }
        return start;
    };
    auto& prepared    = draws_[index];
    prepared.streams_ = streams;
    const bool points = !draw.geometry_->PointVertices().empty();
    if (points) {
        written_ += PosePadding(written_, point_pose_alignment_);
    }
    prepared.offsets_ = {
        draw.palette_.empty() ? std::numeric_limits<std::uint32_t>::max() : skinOffset,
        append(std::span{draw.palette_}),
        append(std::span{draw.morph_}),
        static_cast<std::uint32_t>(draw.morph_.size())};
    // Expose exactly the influences for a point draw. GLSL obtains their count from the range.
    const auto       pointBytes = std::span{draw.morph_}.size_bytes();
    const std::array info{
        VkDescriptorBufferInfo{streams->buffer_,                              0,streams->Bytes().size()                                                 },
        VkDescriptorBufferInfo{
                               pose_->buffer_,
                               points ? written_ - pointBytes : 0,
                               points ? pointBytes : pose_->Bytes().size()},
    };
    std::array<VkWriteDescriptorSet, 2> writes{};
    for (std::uint32_t binding = 0; binding < writes.size(); ++binding) {
        writes[binding] = {
            .sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet          = prepared.descriptor_,
            .dstBinding      = binding,
            .descriptorCount = 1,
            .descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .pBufferInfo     = &info[binding]};
    }
    vkUpdateDescriptorSets(
        context_.device_, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
}

}  // namespace XOS::Nerion::Detail
