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
 * @brief Allocate reusable descriptors only when the pool layout or capacity changes.
 * @param count Number of storage sets requested by visible draws in this slot.
 * @param layout Descriptor set layout borrowed from the scene pipeline.
 */
void VulkanDeformationFrame::ReserveDescriptors(std::uint32_t count, VkDescriptorSetLayout layout) {
    if (layout == descriptor_layout_ && count <= descriptors_.size()) {
        return;
    }

    const auto grown =
        std::max(std::bit_ceil(count), static_cast<std::uint32_t>(descriptors_.size()));
    const std::vector<VkDescriptorSetLayout> layouts(grown, layout);
    std::vector<VkDescriptorSet>             descriptors(grown);
    const VkDescriptorPoolSize               size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, grown * 2};
    const VkDescriptorPoolCreateInfo         info{
                .sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                .maxSets       = grown,
                .poolSizeCount = 1,
                .pPoolSizes    = &size};
    VkDescriptorPool replacement{};
    CheckVulkan(
        vkCreateDescriptorPool(context_.device_, &info, nullptr, &replacement),
        "Creating Vulkan deformation descriptor pool");
    const VkDescriptorSetAllocateInfo allocate{
        .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool     = replacement,
        .descriptorSetCount = grown,
        .pSetLayouts        = layouts.data()};
    try {
        CheckVulkan(
            vkAllocateDescriptorSets(context_.device_, &allocate, descriptors.data()),
            "Allocating Vulkan pose descriptors");
    } catch (...) {
        // A failed growth must leave the previous fenced pool intact for a later submission.
        vkDestroyDescriptorPool(context_.device_, replacement, nullptr);
        throw;
    }
    vkDestroyDescriptorPool(context_.device_, pool_, nullptr);
    pool_              = replacement;
    descriptor_layout_ = layout;
    descriptors_       = std::move(descriptors);
}

/**
 * @brief Collect the two buffer descriptors addressed by one queued instanced or posed draw.
 * @param descriptor Destination allocated from the current frame slot's pool.
 * @param buffers Delta and pose or raster instance ranges, in shader binding order.
 */
void VulkanDeformationFrame::QueueBindings(
    VkDescriptorSet                              descriptor,
    const std::array<VkDescriptorBufferInfo, 2>& buffers) {
    for (std::uint32_t binding = 0; binding < buffers.size(); ++binding) {
        binding_buffers_.push_back(buffers[binding]);
        binding_writes_.push_back(
            {.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
             .dstSet          = descriptor,
             .dstBinding      = binding,
             .descriptorCount = 1,
             .descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER});
    }
}

/**
 * @brief Update every active deformation set in one call after the upload regions are finalized.
 */
void VulkanDeformationFrame::CommitBindings() noexcept {
    if (binding_writes_.empty()) {
        return;
    }
    // Assign pointers only after the vectors have reached their final sizes for this slot.
    for (std::size_t i = 0; i < binding_writes_.size(); ++i) {
        binding_writes_[i].pBufferInfo = &binding_buffers_[i];
    }
    vkUpdateDescriptorSets(
        context_.device_,
        static_cast<std::uint32_t>(binding_writes_.size()),
        binding_writes_.data(),
        0,
        nullptr);
}

/**
 * @brief Reset the batch and grow its mapped pose buffer or descriptor pool if needed.
 * @param draws Draws in recorded submission order.
 * @param layout Compatible layout that defines how the resources are bound.
 * @param stats Counters for placement storage refreshed or retained by this slot.
 */
void VulkanDeformationFrame::Prepare(
    std::span<const Draw> draws,
    VkDescriptorSetLayout layout,
    MeshInstanceStats&    stats) {
    // Invalidate until a full preparation publishes the new interval. Palette sizes may change.
    auto previousEnd = std::exchange(retained_instance_end_, 0);
    draws_.clear();
    instances_ = VK_NULL_HANDLE;
    instance_offsets_.clear();
    instance_counts_.clear();
    instance_pose_sources_.clear();
    binding_buffers_.clear();
    binding_writes_.clear();

    std::size_t bytes = 0;
    // A whole pose shares its descriptors and offsets. Distinct per-placement morphs can still
    // address the same immutable joint matrices using an independent palette offset.
    std::unordered_map<const DrawPose*, std::size_t> firstDraw;
    std::unordered_map<const Matrix*, std::uint32_t> paletteOffsets;
    for (std::size_t index = 0; index < draws.size(); ++index) {
        const auto& draw = draws[index];
        if (!draw.pose_) {
            continue;
        }
        if (draws_.empty()) {
            draws_.resize(draws.size());
        }
        auto& prepared             = draws_[index];
        const auto [source, first] = firstDraw.try_emplace(draw.pose_.get(), index);
        if (!first) {
            prepared.pose_source_ = source->second;
            continue;
        }

        const auto palette = draw.Palette();
        if (!palette.empty()) {
            const auto [binding, inserted] = paletteOffsets.try_emplace(
                palette.data(), static_cast<std::uint32_t>(bytes / recordSize));
            if (inserted) {
                if (palette.size_bytes() > max_storage_ - bytes) {
                    throw std::length_error("Vulkan frame poses exceed the storage buffer range");
                }
                bytes += palette.size_bytes();
            }
            prepared.uploads_palette_ = inserted;
            prepared.offsets_[1]      = binding->second;
        }

        // Point shaders consume a descriptor subrange of the morph records, with no extra
        // push-constant offset. Align that binding regardless of earlier palette placement.
        const auto morph = draw.Morph();
        const auto pad   = !morph.empty() && !draw.geometry_->PointVertices().empty()
                               ? PosePadding(bytes, point_pose_alignment_)
                               : 0;
        if (pad > max_storage_ - bytes || morph.size_bytes() > max_storage_ - bytes - pad) {
            throw std::length_error("Vulkan frame pose data exceeds the storage buffer range");
        }
        bytes += pad;
        prepared.offsets_[2] = static_cast<std::uint32_t>(bytes / recordSize);
        prepared.offsets_[3] = static_cast<std::uint32_t>(morph.size());
        bytes += morph.size_bytes();
    }
    // Pack a contiguous instance stream after the palettes and Morph records. Keep every batch
    // that fits, including a prefix of a run at the buffer limit. The rest draw individually.
    std::vector<std::pair<std::size_t, std::size_t>> runs;
    std::size_t                                      instanceBytes = 0;
    for (std::size_t index = 0; index < draws.size();) {
        const auto available = (max_storage_ - bytes - instanceBytes) / sizeof(RasterInstance);
        if (available < 2) {
            break;
        }
        const auto count = RasterInstanceCount(draws.subspan(index), available);
        if (count > 1) {
            runs.emplace_back(index, count);
            instanceBytes += count * sizeof(RasterInstance);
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
    if (!pose_ || pose_->Bytes().size() < bytes) {
        const auto desired = std::max<std::size_t>(bytes, 4096);
        const auto size =
            desired <= std::bit_floor(max_storage_) ? std::bit_ceil(desired) : max_storage_;
        pose_ = std::make_unique<VulkanBuffer>(context_, size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        previousEnd = 0;
    }
    ReserveDescriptors(count, layout);
    binding_buffers_.reserve(std::size_t{2} * count);
    binding_writes_.reserve(std::size_t{2} * count);
    std::size_t next = 0;
    for (const auto& [pose, index] : firstDraw) {
        draws_[index].descriptor_ = descriptors_[next++];
    }
    if (runs.empty()) {
        return;
    }
    instances_ = descriptors_[next];
    // Pack lookup data through the last accepted run. An unbatched tail needs neither offsets
    // nor counts, even when it is much larger than the storage range available for instancing.
    const auto batchedEnd = runs.back().first + runs.back().second;
    instance_offsets_.resize(batchedEnd);
    instance_counts_.resize(batchedEnd);
    const auto mapped             = std::as_writable_bytes(pose_->Bytes());
    const bool hostCached         = pose_->HostCached();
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
    std::size_t uploaded = 0;
    const bool sameLayout = retained_instance_begin_ == instanceStart;
    for (const auto& [first, count] : runs) {
        const auto placements = draws.subspan(first, count);
        // Entirely rigid frames have no pose table or Morph descriptors to scan.
        const auto morphed   = draws_.empty()
                                   ? placements.end()
                                   : std::ranges::find_if(placements, [](const Draw& draw) {
                                       return !draw.Morph().empty();
                                   });
        const bool hasMorphs = morphed != placements.end();
        if (hasMorphs) {
            if (instance_pose_sources_.empty()) {
                instance_pose_sources_.assign(batchedEnd, noPoseSource);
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
            const auto  relative    = position - instanceStart;
            auto* const gpu         = mapped.data() + position;
            const bool  mirror      = !hostCached && relative < instance_mirror_.size();
            auto* const record      = mirror ? instance_mirror_.data() + relative : gpu;
            const bool  readable    = hostCached || (mirror && relative < previousMirrorSize);
            const bool  initialized = readable && sameLayout && position < previousEnd;
            // Only runs with active Morph influences address the per-draw pose table.
            const auto morphOffset =
                hasMorphs ? draws_[draws_[index].pose_source_.value_or(index)].offsets_[2] : 0u;
            auto written =
                StoreRasterInstance(draws[index], morphOffset, record, initialized);
            if (written && mirror) {
                std::memcpy(gpu, record, sizeof(RasterInstance));
                written = sizeof(RasterInstance);
            }
            uploaded += written;
            position += sizeof(RasterInstance);
        }
    }
    const VkDescriptorBufferInfo info{pose_->buffer_, 0, pose_->Bytes().size()};
    // Rigid batches still bind both storage inputs. Their zero counts prevent delta reads.
    QueueBindings(instances_, {info, info});
    retained_instance_begin_ = instanceStart;
    retained_instance_end_   = position;
    stats.uploaded_bytes_ += uploaded;
    stats.reused_bytes_ += instanceBytes - uploaded;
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
 * @brief Populate a planned pose range and retain its immutable attribute streams.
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
    auto& prepared       = draws_[index];
    prepared.streams_    = streams;
    const auto palette   = draw.Palette();
    prepared.offsets_[0] = palette.empty() ? std::numeric_limits<std::uint32_t>::max() : skinOffset;
    auto* const data     = pose_->Bytes().data();
    if (prepared.uploads_palette_) {
        std::memcpy(data + prepared.offsets_[1] * recordSize, palette.data(), palette.size_bytes());
    }
    const auto morph       = draw.Morph();
    const auto morphOffset = prepared.offsets_[2] * recordSize;
    if (!morph.empty()) {
        std::memcpy(data + morphOffset, morph.data(), morph.size_bytes());
    }

    // Expose exactly the influences for a point draw. GLSL obtains their count from the range.
    const bool       points = !draw.geometry_->PointVertices().empty();
    const std::array info{
        VkDescriptorBufferInfo{streams->buffer_,                    0,streams->Size()                                       },
        VkDescriptorBufferInfo{
                               pose_->buffer_,
                               points ? morphOffset : 0,
                               points ? morph.size_bytes() : pose_->Bytes().size()},
    };
    QueueBindings(prepared.descriptor_, info);
}

}  // namespace XOS::Nerion::Detail
