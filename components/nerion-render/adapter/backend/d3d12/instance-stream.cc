/**
 * @file instance-stream.cc
 * @brief Pack and reuse native D3D12 instance records across draws and frames.
 */

#include "instance-stream.h"
#include "../../compact-raster-instance.h"

#include <bit>
#include <cstring>

namespace XOS::Nerion::Detail::D3D {
namespace {

/**
 * @brief Bound reusable upload allocations to 32 MiB even after a much larger frame.
 */
constexpr std::size_t kRetainedBatches = 16;
constexpr std::size_t kRetainedBytes   = 2 * 1024 * 1024;

/**
 * @brief Count pose bytes once per contiguous snapshot before reserving its writable span.
 * @param draws Accepted batch with any recorded rigid prefixes intact.
 * @return Number of Morph records needed by the shader, including per-slot color modifiers.
 */
[[nodiscard]] std::size_t InstanceInfluenceCount(std::span<const Draw> draws) noexcept {
    const DrawPose* previous = nullptr;
    std::size_t     count    = 0;
    for (std::size_t index = 0; index < draws.size();) {
        const auto& draw = draws[index];
        /*
         * A repeat of the same immutable pose points into the first copy's influence range.
         * A certified rigid prefix has zero influences and needs only one inspection.
         */
        if (draw.pose_.get() != previous) {
            count += draw.Morph().size();
            previous = draw.pose_.get();
        }
        index += RigidInstanceAdvance(draw, draws.size() - index);
    }
    return count;
}

}  // namespace

/**
 * @brief Restart positional lookup and discard expired in-frame packet addresses.
 */
void InstanceStream::BeginFrame() {
    if (retained_count_) {
        /*
         * Trim tail buffers no longer needed by the last drawing frame. A composition-only
         * submission keeps the cache available for the next invalidated View.
         */
        retained_.resize(retained_count_);
    }
    retained_count_ = 0;
    sampled_.clear();
}

/**
 * @brief Reuse a sampled draw or pack one compatible native run from this phase.
 * @param device Native device used for persistent or frame-local upload memory.
 * @param slot Submission owning every buffer used by the returned addresses.
 * @param candidates Nonempty remainder of the current phase, after culling and draw ordering.
 * @param reuseSample True for camera sample passes sharing an unjittered packet list.
 * @param stats Counts for placement bytes and reuse, separate from transient pose staging.
 * @return Selected count and GPU inputs. Individual draws use the ordinary renderer bindings.
 */
InstanceBinding InstanceStream::Stage(
    ID3D12Device*         device,
    FrameSlot&            slot,
    std::span<const Draw> candidates,
    bool                  reuseSample,
    MeshInstanceStats&    stats) {
    if (reuseSample) {
        const auto known = sampled_.find(candidates.data());
        if (known != sampled_.end() && known->second.count_ <= candidates.size()) {
            /*
             * These packets are immutable for the submission. Reuse their count and
             * GPU ranges before scanning compatibility or Morph influences again.
             */
            stats.reused_bytes_ += known->second.bytes_;
            return known->second;
        }
    }

    const auto count = RasterInstanceCount(candidates, batch_capacity_, morph_capacity_);
    if (count == 1) {
        return {.count_ = 1};
    }

    /*
     * Choose the packed layout and its initialized CPU mirror before generating any
     * bytes. A changed layout must initialize every record even if the sizes match.
     */
    const auto draws     = candidates.first(count);
    const bool compact   = count >= kCompactInstanceThreshold && HasCompactInstanceBasis(draws);
    const auto basis     = compact ? sizeof(RasterInstanceBasis) : 0;
    const auto stride    = compact ? sizeof(CompactRasterInstance) : sizeof(RasterInstance);
    const auto byteCount = basis + stride * count;
    const bool retain    = count >= kCompactInstanceThreshold && byteCount <= kRetainedBytes &&
                        retained_count_ < kRetainedBatches;
    InstanceBuffer* entry = nullptr;
    if (retain) {
        entry =
            &(retained_count_ < retained_.size() ? retained_[retained_count_]
                                                 : retained_.emplace_back());
        ++retained_count_;
    }
    auto&      bytes       = entry ? entry->bytes_ : placements_;
    const bool initialized = entry && bytes.size() == byteCount && entry->stride_ == stride;

    /*
     * Invalidate the old layout even when the byte count changed. An allocation or
     * packing failure after this point cannot advertise unpublished bytes on a retry.
     */
    if (entry) {
        entry->stride_ = 0;
    }
    bytes.resize(byteCount);
    morph_.resize(InstanceInfluenceCount(draws));
    auto                 records    = std::span{bytes}.subspan(basis);
    std::size_t          basisBytes = 0;
    RasterInstanceUpload packed;
    if (compact) {
        /*
         * Keep the basis in the same root SRV and track it independently so a
         * change there does not include unchanged placement records in the copy.
         */
        const auto matrices = MakeRasterInstanceBasis(draws.front());
        if (!initialized || std::memcmp(bytes.data(), matrices.data(), basis) != 0) {
            std::memcpy(bytes.data(), matrices.data(), basis);
            basisBytes = basis;
        }
        packed = PackCompactRasterInstanceBatch(draws, records, morph_, initialized ? count : 0);
    } else {
        packed = PackRasterInstanceBatch(draws, records, morph_, initialized ? count : 0);
    }

    InstanceBinding result{.count_ = count, .bytes_ = byteCount, .compact_ = compact};
    if (entry) {
        /*
         * The shared packer reports the dirty record interval while producing the
         * data. Retained full records also reuse normal matrices for stable bases.
         */
        const auto dirty = records.subspan(
            packed.first_changed_ * stride, (packed.end_changed_ - packed.first_changed_) * stride);
        result.placements_ = Publish(device, slot, *entry, basisBytes, dirty, stats);
        entry->stride_     = stride;
    } else {
        /*
         * Transient or over-budget batches can use the slot's linear staging allocator.
         */
        const auto upload = slot.Upload(device, byteCount, sizeof(glm::uvec4));
        std::memcpy(upload.data_, bytes.data(), byteCount);
        result.placements_ = upload.Address();
        stats.uploaded_bytes_ += byteCount;
    }
    if (packed.influences_) {
        /*
         * A stable placement record can address changed weights. The Morph range
         * is tied to the current slot or the exact same immutable camera packets.
         */
        const auto pose   = std::as_bytes(std::span{morph_}.first(packed.influences_));
        const auto upload = slot.Upload(device, pose.size(), sizeof(glm::vec4));
        std::memcpy(upload.data_, pose.data(), pose.size());
        result.morph_ = upload.Address();
    }
    if (reuseSample) {
        sampled_.insert_or_assign(draws.data(), result);
    }
    return result;
}

/**
 * @brief Transfer dirty CPU bytes, or publish a new allocation when the previous page is leased.
 * @param device Native allocator used when the retained page cannot be patched.
 * @param slot Submission that holds a read lease for the resulting address.
 * @param entry Retained CPU mirror and its previous native upload allocation.
 * @param basisBytes Dirty prefix size in bytes, zero when the shared basis is unchanged.
 * @param records Contiguous dirty interval of placement records within the CPU mirror.
 * @param stats Counts updated by the actual byte interval written to GPU storage.
 * @return Leased native virtual address valid for the recorded draw.
 */
D3D12_GPU_VIRTUAL_ADDRESS InstanceStream::Publish(
    ID3D12Device*              device,
    FrameSlot&                 slot,
    InstanceBuffer&            entry,
    std::size_t                basisBytes,
    std::span<const std::byte> records,
    MeshInstanceStats&         stats) {
    const auto& bytes   = entry.bytes_;
    auto        written = basisBytes + records.size();

    /*
     * Every frame keeps a read lease until its fence retires. Unchanged bytes may
     * be shared immediately, and a changed buffer with readers gets a new page.
     */
    if (!entry.page_ || entry.page_->size_ < bytes.size() ||
        (written && entry.page_.use_count() != 1)) {
        entry.page_ = std::make_shared<UploadPage>(device, std::bit_ceil(bytes.size()));
        written     = bytes.size();
        std::memcpy(entry.page_->mapped_, bytes.data(), written);
    } else {
        if (basisBytes) {
            std::memcpy(entry.page_->mapped_, bytes.data(), basisBytes);
        }
        if (!records.empty()) {
            const auto offset = records.data() - bytes.data();
            std::memcpy(entry.page_->mapped_ + offset, records.data(), records.size());
        }
    }
    slot.instance_uploads_.push_back(entry.page_);
    stats.uploaded_bytes_ += written;
    stats.reused_bytes_ += bytes.size() - written;
    return entry.page_->resource_->GetGPUVirtualAddress();
}

}  // namespace XOS::Nerion::Detail::D3D
