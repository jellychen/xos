/**
 * @file deformation-frame.cc
 * @brief Packs GPU morph influences and joint palettes once per Vulkan frame slot.
 */

#include "deformation-frame.h"
#include "../../shadow-instance.h"
#include "../../raster-instance.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>
#include <functional>
#include <limits>
#include <new>
#include <stdexcept>
#include <type_traits>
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

/**
 * @brief Check that an entire instance value fits in the bounded comparison mirror.
 * @param mirror Mapped-offset copy held in CPU memory.
 * @param offset Byte offset relative to the first instance value.
 * @param size Size of the requested basis or placement.
 * @return True when every byte is available for comparison or storage.
 */
bool FitsInstanceMirror(std::size_t mirror, std::size_t offset, std::size_t size) noexcept {
    return offset <= mirror && size <= mirror - offset;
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
 * @brief Stage immutable depth batches without allocating another GPU buffer or descriptor pool.
 * @param frame Native caster lists and vertex sources.
 * @param offset Start of the compact records in the complete pose buffer.
 */
void VulkanDeformationFrame::PrepareShadowBatches(const Frame& frame, std::size_t offset) {
    shadow_upload_.clear();
    shadow_batches_.clear();
    shadow_views_.clear();
    constexpr std::size_t kShadowStagingBudget = 16 * 1024 * 1024;
    const auto            maximum = std::min(max_storage_ - offset, kShadowStagingBudget);

    // If staging is too large, every caster can still use the ordinary deformation descriptor.
    const auto abandon = [&] {
        shadow_upload_.clear();
        shadow_batches_.clear();
        shadow_views_.clear();
    };
    const auto append = [&](std::span<const std::byte> bytes) {
        const auto start = shadow_upload_.size();
        if (!bytes.empty()) {
            shadow_upload_.resize(start + bytes.size());
            std::memcpy(shadow_upload_.data() + start, bytes.data(), bytes.size());
        }
        return static_cast<std::uint32_t>((offset + start) / recordSize);
    };
    try {
        for (const auto& owned : frame.shadow_plans_) {
            const auto& plan       = *owned;
            const auto  firstBatch = shadow_batches_.size();
            for (std::size_t caster = 0; caster < plan.casters_.size();) {
                const auto& draw = frame.draws_[plan.casters_[caster]];
                const auto  end  = ShadowInstanceRunEnd(frame, plan, caster, ShadowDraw{draw});
                if (end > caster + 1) {
                    // Each run uses the same immutable geometry. Any posed packet in it can
                    // expose the deltas and the entire slot buffer through its existing set.
                    auto source = noPoseSource;
                    for (auto i = caster; i < end; ++i) {
                        const auto index = plan.casters_[i];
                        if (!frame.draws_[index].Morph().empty()) {
                            source = index;
                            break;
                        }
                    }
                    bool full = false;
                    VisitShadowInstanceBatches(
                        frame,
                        plan,
                        caster,
                        end,
                        [&](unsigned                        face,
                            std::span<const ShadowInstance> instances,
                            std::span<const glm::uvec4>     morph) {
                            if (full || instances.size_bytes() + morph.size_bytes() >
                                            maximum - shadow_upload_.size()) {
                                full = true;
                                return;
                            }
                            const auto records = append(std::as_bytes(instances));
                            const auto weights = append(std::as_bytes(morph));
                            shadow_batches_.push_back({
                                caster,
                                end,
                                source,
                                {records, weights},
                                face,
                                static_cast<std::uint32_t>(instances.size())
                            });
                        });
                    if (full) {
                        abandon();
                        return;
                    }
                }
                caster = end;
            }
            if (firstBatch != shadow_batches_.size()) {
                shadow_views_.emplace(
                    &plan, std::pair{firstBatch, shadow_batches_.size() - firstBatch});
            }
        }
    } catch (const std::bad_alloc&) {
        abandon();
    }
}

/**
 * @brief Read the depth command range for a prepared atlas.
 * @param plan Shadow plan whose caster order was used during recording.
 * @return Borrowed native command list, or empty if no optimized batch was prepared.
 */
std::span<const VulkanShadowInstanceBatch> VulkanDeformationFrame::ShadowBatches(
    const ShadowPlan& plan) const noexcept {
    const auto range = shadow_views_.find(&plan);
    return range == shadow_views_.end()
               ? std::span<const VulkanShadowInstanceBatch>{}
               : std::span{shadow_batches_}.subspan(range->second.first, range->second.second);
}

/**
 * @brief Borrow the depth shader's two storage bindings from the same fenced slot.
 * @param batch Prepared command specifying its geometry delta source.
 * @return Existing descriptor for posed or rigid instancing.
 */
VkDescriptorSet VulkanDeformationFrame::ShadowDescriptor(
    const VulkanShadowInstanceBatch& batch) const noexcept {
    return batch.pose_source_ == noPoseSource ? instances_ : At(batch.pose_source_)->descriptor_;
}

/**
 * @brief Reset the batch and grow its mapped pose buffer or descriptor pool if needed.
 * @param frame Draws in recorded submission order and their light-space shadow plans.
 * @param layout Compatible layout that defines how the resources are bound.
 * @param stats Counters for placement storage refreshed or retained by this slot.
 */
void VulkanDeformationFrame::Prepare(
    const Frame&          frame,
    VkDescriptorSetLayout layout,
    MeshInstanceStats&    stats) {
    // Invalidate until a full preparation publishes the new interval. Palette sizes may change.
    auto       previousEnd = std::exchange(retained_instance_end_, 0);
    const auto draws       = std::span{frame.draws_};
    draws_.clear();
    instances_ = VK_NULL_HANDLE;
    previous_instance_runs_.swap(instance_runs_);
    instance_runs_.clear();
    binding_buffers_.clear();
    binding_writes_.clear();

    std::size_t bytes = 0;
    /*
     * Primitives sharing a skeleton can have different vertex counts, joint
     * indices and weights. Share the descriptor only for the exact geometry
     * and pose pair. The separate palette table still uploads matrices once.
     */
    using BindingKey       = std::pair<const Geometry*, const DrawPose*>;
    const auto hashBinding = [](const BindingKey& key) noexcept {
        return std::hash<const Geometry*>{}(key.first) ^
               std::rotl(std::hash<const DrawPose*>{}(key.second), 13);
    };
    std::unordered_map<BindingKey, std::size_t, decltype(hashBinding)> firstDraw;
    std::unordered_map<const Matrix*, std::uint32_t>                   paletteOffsets;
    // Mesh shaders use per-draw pose offsets into the full slot buffer. All poses on one
    // geometry therefore need only one set, even when their influence ranges differ.
    std::unordered_map<const Geometry*, std::size_t> meshBindings;
    std::size_t                                      bindingCount = 0;
    for (std::size_t index = 0; index < draws.size(); ++index) {
        const auto& draw = draws[index];
        if (!draw.pose_) {
            index += RigidInstanceAdvance(draw, draws.size() - index) - 1;
            continue;
        }
        if (draws_.empty()) {
            draws_.resize(draws.size());
        }
        auto& prepared = draws_[index];
        const auto [source, first] =
            firstDraw.try_emplace(BindingKey{draw.geometry_.get(), draw.pose_.get()}, index);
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
        const auto morph  = draw.Morph();
        const bool points = !draw.geometry_->PointVertices().empty();
        const auto pad = points && !morph.empty() ? PosePadding(bytes, point_pose_alignment_) : 0;
        if (pad > max_storage_ - bytes || morph.size_bytes() > max_storage_ - bytes - pad) {
            throw std::length_error("Vulkan frame pose data exceeds the storage buffer range");
        }
        bytes += pad;
        prepared.offsets_[2] = static_cast<std::uint32_t>(bytes / recordSize);
        prepared.offsets_[3] = static_cast<std::uint32_t>(morph.size());
        bytes += morph.size_bytes();
        // Point shaders derive the influence count from the bound range and require a set per
        // distinct pose. Mesh shaders address their independent ranges through push constants.
        if (points) {
            prepared.binding_index_ = bindingCount;
            prepared.binds_streams_ = true;
        } else {
            const auto [binding, inserted] =
                meshBindings.try_emplace(draw.geometry_.get(), bindingCount);
            prepared.binding_index_ = binding->second;
            prepared.binds_streams_ = inserted;
        }
        bindingCount += prepared.binds_streams_;
    }
    // Pack a contiguous instance stream after the palettes and Morph records. Keep every batch
    // that fits, including a prefix of a run at the buffer limit. The rest draw individually.
    std::size_t instanceBytes = 0;
    for (std::size_t index = 0; index < draws.size();) {
        const auto room         = max_storage_ - bytes - instanceBytes;
        const auto fullCapacity = room / sizeof(RasterInstance);
        const auto compactCapacity =
            room >= sizeof(RasterInstanceBasis)
                ? (room - sizeof(RasterInstanceBasis)) / sizeof(CompactRasterInstance)
                : 0;
        const auto limit = std::max(
            fullCapacity, compactCapacity >= kCompactInstanceThreshold ? compactCapacity : 0);
        if (limit < 2) {
            break;
        }
        // Keep a native command spanning compatible but different bases in the full layout.
        const auto inspected = RasterInstanceCount(draws.subspan(index), limit);
        const bool compact   = inspected >= kCompactInstanceThreshold &&
                             inspected <= compactCapacity &&
                             HasCompactInstanceBasis(draws.subspan(index, inspected));
        const auto count = compact ? inspected : std::min(inspected, fullCapacity);
        if (count > 1) {
            const auto basisBytes = compact ? sizeof(RasterInstanceBasis) : 0;
            instance_runs_.push_back(
                {.first_ = index,
                 .end_   = index + count,
                 .first_vector_ =
                     static_cast<std::uint32_t>((bytes + instanceBytes + basisBytes) / recordSize),
                 .compact_ = compact});
            const auto stride = compact ? sizeof(CompactRasterInstance) : sizeof(RasterInstance);
            instanceBytes += basisBytes + count * stride;
        }
        index += std::max(std::size_t{1}, count);
    }
    const auto instanceStart = bytes;
    bytes += instanceBytes;
    const auto shadowStart = bytes;
    PrepareShadowBatches(frame, shadowStart);
    bytes += shadow_upload_.size();
    const bool needsInstanceBinding = !instance_runs_.empty() || !shadow_batches_.empty();
    const auto active               = bindingCount + unsigned(needsInstanceBinding);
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
    for (const auto& [pose, index] : firstDraw) {
        auto& prepared       = draws_[index];
        prepared.descriptor_ = descriptors_[prepared.binding_index_];
    }
    if (needsInstanceBinding) {
        instances_ = descriptors_[bindingCount];
        const VkDescriptorBufferInfo info{pose_->buffer_, 0, pose_->Bytes().size()};
        // Rigid instances do not read geometry deltas. Both bindings can borrow frame storage.
        QueueBindings(instances_, {info, info});
    }
    if (!shadow_upload_.empty()) {
        std::memcpy(
            pose_->Bytes().data() + shadowStart, shadow_upload_.data(), shadow_upload_.size());
    }
    if (instance_runs_.empty()) {
        return;
    }
    const auto mapped             = std::as_writable_bytes(pose_->Bytes());
    const bool hostCached         = pose_->HostCached();
    const auto previousMirrorSize = instance_mirror_.size();
    if (!hostCached) {
        // Avoid repeated CPU reads from write-optimized host-visible heaps on discrete GPUs.
        constexpr std::size_t kMirrorLimit = 8 * 1024 * 1024;
        const auto            desired      = std::min(instanceBytes, kMirrorLimit);
        if (instance_mirror_.size() < desired) {
            try {
                instance_mirror_.resize(desired);
            } catch (const std::bad_alloc&) {
                // Unmirrored placements can still be packed directly into the GPU mapping.
            }
        }
    }
    auto        position = instanceStart;
    std::size_t uploaded = 0;
    auto        previous = retained_instance_begin_ == instanceStart && previousEnd > instanceStart
                               ? std::span{previous_instance_runs_}
                               : std::span<VulkanRasterInstanceRun>{};
    // Compare through the ordinary CPU mirror on a write-optimized heap. A partial mirrored
    // value is never read. Without readable storage, write the full value into this slot.
    const auto stageCompact = [&](const auto& value, bool initialized) {
        const auto  relative = position - instanceStart;
        auto* const gpu      = mapped.data() + position;
        const bool  mirror =
            !hostCached && FitsInstanceMirror(instance_mirror_.size(), relative, sizeof(value));
        auto* const record = mirror ? instance_mirror_.data() + relative : gpu;
        const bool  readable =
            hostCached ||
            (mirror && FitsInstanceMirror(previousMirrorSize, relative, sizeof(value)));
        const auto write = [&](const auto& field, std::size_t offset) {
            std::memcpy(gpu + offset, &field, sizeof(field));
            if (mirror) {
                std::memcpy(record + offset, &field, sizeof(field));
            }
            uploaded += sizeof(field);
        };
        if (!initialized || !readable) {
            write(value, 0);
        } else if constexpr (std::is_same_v<
                                 std::remove_cvref_t<decltype(value)>,
                                 CompactRasterInstance>) {
            // Clip origin changes with the camera. Keep the world origin and tint resident
            // whenever their two contiguous vectors still hold the required values.
            constexpr auto kWorld = offsetof(CompactRasterInstance, model_origin_);
            constexpr auto kTint  = offsetof(CompactRasterInstance, tint_);
            const auto     bytes  = std::as_bytes(std::span{&value, 1});
            if (std::memcmp(record, &value.clip_origin_, kWorld) != 0) {
                write(value.clip_origin_, 0);
            }
            if (std::memcmp(record + kWorld, bytes.data() + kWorld, sizeof(value) - kWorld) != 0) {
                if (std::memcmp(record + kWorld, &value.model_origin_, sizeof(glm::vec4)) != 0) {
                    write(value.model_origin_, kWorld);
                }
                if (std::memcmp(record + kTint, &value.tint_, sizeof(glm::vec4)) != 0) {
                    write(value.tint_, kTint);
                }
            }
        } else if (std::memcmp(record, &value, sizeof(value)) != 0) {
            write(value, 0);
        }
        position += sizeof(value);
    };
    for (auto& run : instance_runs_) {
        const auto first      = run.first_;
        const auto count      = run.end_ - first;
        const auto placements = draws.subspan(first, count);
        // A growing or shrinking batch may move subsequent ranges. Only complete records
        // from a previous run with the same address and stride can be compared.
        while (!previous.empty() && previous.front().first_vector_ < run.first_vector_) {
            previous = previous.subspan(1);
        }
        const bool matching = !previous.empty() &&
                              previous.front().first_vector_ == run.first_vector_ &&
                              previous.front().compact_ == run.compact_;
        const auto initialized =
            matching ? std::min(count, previous.front().end_ - previous.front().first_) : 0;
        // Entirely rigid frames have no pose table or Morph descriptors to scan.
        const auto morphed   = draws_.empty()
                                   ? placements.end()
                                   : std::ranges::find_if(placements, [](const Draw& draw) {
                                       return !draw.Morph().empty();
                                   });
        const bool hasMorphs = morphed != placements.end();
        if (hasMorphs) {
            // All placements in this run have the same geometry. A single descriptor exposes
            // its deltas and the full packed pose buffer, even when it starts with rigid slots.
            run.morph_source_ = first + static_cast<std::size_t>(morphed - placements.begin());
        }
        const auto morphOffset = [&](std::size_t index) {
            return hasMorphs ? draws_[draws_[index].pose_source_.value_or(index)].offsets_[2] : 0u;
        };
        if (run.compact_) {
            stageCompact(MakeRasterInstanceBasis(placements.front()), matching);
            for (std::size_t index = 0; index < count; ++index) {
                const auto placement =
                    PackCompactRasterInstance(placements[index], morphOffset(first + index));
                stageCompact(placement, index < initialized);
            }
            continue;
        }

#if defined(NXR_RENDER_NERION_PARALLEL)
        constexpr std::size_t kParallelRigidRun = 4096;
        if (hostCached && !hasMorphs && count >= kParallelRigidRun) {
            // A rigid run has no influence offsets to serialize. Reuse the same parallel
            // packer as Metal and GLES inside this frame slot's fenced mapped range.
            const auto bytes  = count * sizeof(RasterInstance);
            const auto upload = PackRasterInstanceBatch(
                placements, mapped.subspan(position, bytes), {}, initialized);
            uploaded += upload.written_bytes_;
            position += bytes;
            continue;
        }
#endif
        for (std::size_t index = first; index < first + count; ++index) {
            // The slot fence makes the earlier mapped bytes safe to read or write here.
            const auto  relative = position - instanceStart;
            auto* const gpu      = mapped.data() + position;
            const bool  mirror =
                !hostCached &&
                FitsInstanceMirror(instance_mirror_.size(), relative, sizeof(RasterInstance));
            auto* const record = mirror ? instance_mirror_.data() + relative : gpu;
            const bool  readable =
                hostCached || (mirror && FitsInstanceMirror(
                                             previousMirrorSize, relative, sizeof(RasterInstance)));
            auto written = StoreRasterInstance(
                draws[index], morphOffset(index), record, readable && index - first < initialized);
            if (written && mirror) {
                std::memcpy(gpu, record, sizeof(RasterInstance));
                written = sizeof(RasterInstance);
            }
            uploaded += written;
            position += sizeof(RasterInstance);
        }
    }
    retained_instance_begin_ = instanceStart;
    retained_instance_end_   = position;
    stats.uploaded_bytes_ += uploaded;
    stats.reused_bytes_ += instanceBytes - uploaded;
}

/**
 * @brief Skip any uploaded runs preceding the first packet of this pass.
 * @param first Inclusive draw index where rasterization starts.
 * @return Borrowed ordered suffix for a monotonic command scan.
 */
std::span<const VulkanRasterInstanceRun> VulkanDeformationFrame::InstanceRuns(
    std::size_t first) const noexcept {
    const auto start =
        std::ranges::upper_bound(instance_runs_, first, {}, &VulkanRasterInstanceRun::end_);
    return {start, instance_runs_.end()};
}

/**
 * @brief Select the descriptor carrying the prepared delta and instance storage.
 * @param batch Prepared instance run that supplies the command's deltas.
 * @return Rigid descriptor and false, or the bound geometry's Morph descriptor and true.
 */
std::pair<VkDescriptorSet, bool> VulkanDeformationFrame::InstanceDescriptor(
    const VulkanRasterInstanceRun& batch) const noexcept {
    if (!batch.morph_source_) {
        return {instances_, false};
    }
    return {At(*batch.morph_source_)->descriptor_, true};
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
    auto&      prepared  = draws_[index];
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

    // Every distinct pose contributes its upload above. Retain and bind the native streams
    // once for all mesh poses sharing this descriptor.
    if (!prepared.binds_streams_) {
        return;
    }
    prepared.streams_ = streams;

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
