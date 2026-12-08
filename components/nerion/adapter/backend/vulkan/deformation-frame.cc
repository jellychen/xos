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
#include <new>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Byte stride of the vector records addressed by the vertex shader.
 */
constexpr auto recordSize = sizeof(glm::uvec4);
static_assert(recordSize == 16 && sizeof(Matrix) == 4 * recordSize);

/**
 * @brief Mark instance batches that never read the immutable delta binding.
 */
constexpr auto noPoseSource = std::numeric_limits<std::size_t>::max();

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
 * @param stats Counters for placement storage refreshed or retained by this slot.
 */
void VulkanDeformationFrame::Prepare(std::span<const Draw> draws, VkDescriptorSetLayout layout,
                                     MeshInstanceStats& stats) {
    // Invalidate until a full preparation publishes the new interval. Palette sizes may change.
    auto previousEnd = std::exchange(retained_instance_end_, 0);
    std::size_t bytes = 0;
    // Pose identities are shared only by packets that borrow the same geometry streams.
    std::unordered_map<const DrawPose*, std::pair<std::size_t, std::uint32_t>> firstDraw;
    std::vector<std::pair<std::size_t, std::size_t>> shared;
    for (std::size_t index = 0; index < draws.size(); ++index) {
        const auto& draw = draws[index];
        if (!draw.pose_) {
            continue;
        }
        const auto [source, first] = firstDraw.try_emplace(draw.pose_.get(), index, 0);
        if (!first) {
            shared.emplace_back(index, source->second.first);
            continue;
        }
        const auto size = draw.Palette().size_bytes() + draw.Morph().size_bytes();
        // Points address a descriptor subrange so their camera and material still fit in the
        // guaranteed 128 bytes of push constants. Meshes keep their existing whole-buffer ABI.
        const auto pad = size && !draw.geometry_->PointVertices().empty()
                             ? PosePadding(bytes, point_pose_alignment_)
                             : 0;
        if (pad > max_storage_ - bytes || size > max_storage_ - bytes - pad) {
            throw std::length_error("Vulkan frame pose data exceeds the storage buffer range");
        }
        // Set writes snapshots in this same order. The batch can address their morph records
        // without making another copy in the instance stream.
        source->second.second =
            static_cast<std::uint32_t>((bytes + pad + draw.Palette().size_bytes()) / recordSize);
        bytes += pad + size;
    }
    draws_.clear();
    instances_ = VK_NULL_HANDLE;
    instance_offsets_.clear();
    instance_counts_.clear();
    instance_pose_sources_.clear();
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
    const auto active = firstDraw.size() + unsigned(!runs.empty());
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
        previousEnd = 0;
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
    for (const auto& [pose, source] : firstDraw) {
        auto& entry = draws_[source.first];
        entry.descriptor_ = descriptors[next++];
        entry.offsets_[2] = source.second;
    }
    for (const auto& [index, source] : shared) {
        draws_[index].pose_source_ = source;
        draws_[index].offsets_[2]  = draws_[source].offsets_[2];
    }
    if (runs.empty()) {
        return;
    }
    instances_ = descriptors[next];
    instance_offsets_.resize(draws.size());
    instance_counts_.resize(draws.size());
    const auto mapped = std::as_writable_bytes(pose_->Bytes());
    const bool hostCached = pose_->HostCached();
    const auto previousMirrorSize = instance_mirror_.size();
    if (!hostCached) {
        // Avoid repeated CPU reads from write-optimized host-visible heaps on discrete GPUs.
        constexpr std::size_t kMirrorLimit = 8 * 1024 * 1024;
        const auto desired = std::min(instanceBytes, kMirrorLimit / sizeof(RasterInstance) *
                                                     sizeof(RasterInstance));
        if (instance_mirror_.size() < desired) {
            try {
                instance_mirror_.resize(desired);
            } catch (const std::bad_alloc&) {
                // Unmirrored placements can still be packed directly into the GPU mapping.
            }
        }
    }
    auto position = instanceStart;
    std::size_t modified = 0;
    const bool sameLayout = retained_instance_begin_ == instanceStart;
    for (const auto& [first, count] : runs) {
        const auto placements = draws.subspan(first, count);
        const auto morphed = std::ranges::find_if(placements, [](const Draw& draw) {
            return !draw.Morph().empty();
        });
        if (morphed != placements.end()) {
            if (instance_pose_sources_.empty()) {
                instance_pose_sources_.assign(draws.size(), noPoseSource);
            }
            // All placements in this run have the same geometry. A single descriptor exposes
            // its deltas and the full packed pose buffer, even when it starts with rigid slots.
            const auto source = first + static_cast<std::size_t>(morphed - placements.begin());
            std::ranges::fill(std::span{instance_pose_sources_}.subspan(first, count), source);
        }
        for (std::size_t index = first; index < first + count; ++index) {
            instance_offsets_[index] = static_cast<std::uint32_t>(position / recordSize);
            instance_counts_[index]  = static_cast<std::uint32_t>(first + count - index);
            // The slot fence makes the earlier mapped bytes safe to read or write here.
            const auto relative = position - instanceStart;
            auto* const gpu     = mapped.data() + position;
            const bool mirror   = !hostCached && relative < instance_mirror_.size();
            auto* const record  = mirror ? instance_mirror_.data() + relative : gpu;
            const bool readable = hostCached || (mirror && relative < previousMirrorSize);
            const bool initialized = readable && sameLayout && position < previousEnd;
            const bool changed = StoreRasterInstance(draws[index], glm::vec2{0},
                draws_[index].offsets_[2], record, initialized);
            if (changed && mirror) {
                std::memcpy(gpu, record, sizeof(RasterInstance));
            }
            modified += changed;
            position += sizeof(RasterInstance);
        }
    }
    const VkDescriptorBufferInfo info{pose_->buffer_, 0, pose_->Bytes().size()};
    // Rigid batches still bind both storage inputs. Their zero counts prevent delta reads.
    const std::array writes{
        VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                             .dstSet = instances_, .dstBinding = 0, .descriptorCount = 1,
                             .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &info},
        VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                             .dstSet = instances_, .dstBinding = 1, .descriptorCount = 1,
                             .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &info}};
    vkUpdateDescriptorSets(context_.device_, writes.size(), writes.data(), 0, nullptr);
    retained_instance_begin_ = instanceStart;
    retained_instance_end_   = position;
    stats.uploaded_bytes_    += modified * sizeof(RasterInstance);
    stats.reused_bytes_      += instanceBytes - modified * sizeof(RasterInstance);
}

/**
 * @brief Select the descriptor carrying the prepared delta and instance storage.
 * @param index First placement in this native command.
 * @return Rigid descriptor, or the descriptor of a morph pose using these geometry buffers.
 */
VkDescriptorSet VulkanDeformationFrame::InstanceDescriptor(std::size_t index) const noexcept {
    const auto source = instance_pose_sources_.empty() ? noPoseSource : instance_pose_sources_[index];
    return source == noPoseSource ? instances_ : At(source)->descriptor_;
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
    auto& prepared = draws_[index];
    // Vectors and matrices use precisely the packed storage layout read by GLSL.
    const auto append = [&](auto values) {
        const auto start = static_cast<std::uint32_t>(written_ / recordSize);
        if (!values.empty()) {
            std::memcpy(pose_->Bytes().data() + written_, values.data(), values.size_bytes());
            written_ += values.size_bytes();
        }
        return start;
    };
    prepared.streams_ = streams;
    const bool points = !draw.geometry_->PointVertices().empty();
    if (points) {
        written_ += PosePadding(written_, point_pose_alignment_);
    }
    prepared.offsets_ = {
        draw.Palette().empty() ? std::numeric_limits<std::uint32_t>::max() : skinOffset,
        append(draw.Palette()),
        append(draw.Morph()),
        static_cast<std::uint32_t>(draw.Morph().size())};
    // Expose exactly the influences for a point draw. GLSL obtains their count from the range.
    const auto       pointBytes = draw.Morph().size_bytes();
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
