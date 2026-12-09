/**
 * @file raster-instance.cc
 * @brief Packs Metal and GLES instance streams and tracks the updated record interval.
 */

#include "raster-instance.h"
#include "compact-raster-instance.h"

#if defined(NXR_NERION_PARALLEL)
#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_reduce.h>
#include <oneapi/tbb/task_group.h>

#include <new>
#endif

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Report a changed record during one ascending range of packing work.
 * @param upload Counters and interval owned exclusively by this range.
 * @param index Placement index in the complete native batch.
 * @param written Number of bytes updated in this placement.
 * @param attributes Number of those bytes outside the clip matrix.
 */
void ReportInstanceWrite(
    RasterInstanceUpload& upload,
    std::size_t           index,
    std::size_t           written,
    std::size_t           attributes) noexcept {
    if (!written) {
        return;
    }
    // The first and last writes delimit a contiguous upload covering any unchanged records
    // between them. The byte count still records only the fields actually packed.
    if (!upload.written_bytes_) {
        upload.first_changed_ = index;
    }
    upload.end_changed_ = index + 1;
    upload.written_bytes_ += written;
    if (written > attributes) {
        if (!upload.end_clip_changed_) {
            upload.first_clip_changed_ = index;
        }
        upload.end_clip_changed_ = index + 1;
    }
    if (attributes) {
        // A camera update can change clip matrices without modifying the attribute texture band.
        if (!upload.end_attribute_changed_) {
            upload.first_attribute_changed_ = index;
        }
        upload.end_attribute_changed_ = index + 1;
    }
}

/**
 * @brief Append a pose's influences once for each consecutive group sharing its snapshot.
 * @param draw Placement whose pose is staged for the next record.
 * @param morph Storage large enough for every distinct pose run accepted by the planner.
 * @param count Number of influence records already written in this batch.
 * @param previous Last pose staged in this pass over the placements.
 * @param first First influence shared by the current pose run.
 */
void AppendInstanceMorph(
    const Draw&           draw,
    std::span<glm::uvec4> morph,
    std::size_t&          count,
    const DrawPose*&      previous,
    std::uint32_t&        first) {
    if (draw.pose_.get() != previous) {
        // Preserve the order of contributions to each vertex, including color and tint tags.
        const auto values = draw.Morph();
        first             = static_cast<std::uint32_t>(count);
        std::ranges::copy(values, morph.begin() + count);
        count += values.size();
        previous = draw.pose_.get();
    }
}

#if defined(NXR_NERION_PARALLEL)
/**
 * @brief Check a native placement range before selecting the parallel rigid packer.
 * @param draws Compatible packets with any certified prefixes captured by scene collection.
 * @return True when none of the addressed placements holds skin or Morph records.
 */
[[nodiscard]] bool IsRigidBatch(std::span<const Draw> draws) noexcept {
    for (std::size_t i = 0; i < draws.size();) {
        const auto& draw = draws[i];
        if (draw.pose_) {
            return false;
        }
        i += RigidInstanceAdvance(draw, draws.size() - i);
    }
    return true;
}

/**
 * @brief Join dirty intervals from independent ranges without depending on scheduling order.
 * @param left Result from a rigid range or the empty reduction identity.
 * @param right Result from a non-overlapping rigid range.
 * @return Combined byte count and enclosing interval for the two ranges.
 */
[[nodiscard]] RasterInstanceUpload MergeRigidUploads(
    const RasterInstanceUpload& left,
    const RasterInstanceUpload& right) noexcept {
    // Empty intervals must not contribute their default endpoints to the reduction.
    if (!left.written_bytes_) {
        return right;
    }
    if (!right.written_bytes_) {
        return left;
    }
    // In a group of records the absence of one kind of change contributes no lower endpoint.
    const auto first = [](std::size_t a, std::size_t aEnd, std::size_t b, std::size_t bEnd) {
        return !aEnd ? b : !bEnd ? a : std::min(a, b);
    };
    return {
        .written_bytes_      = left.written_bytes_ + right.written_bytes_,
        .first_changed_      = std::min(left.first_changed_, right.first_changed_),
        .end_changed_        = std::max(left.end_changed_, right.end_changed_),
        .first_clip_changed_ = first(
            left.first_clip_changed_,
            left.end_clip_changed_,
            right.first_clip_changed_,
            right.end_clip_changed_),
        .end_clip_changed_        = std::max(left.end_clip_changed_, right.end_clip_changed_),
        .first_attribute_changed_ = first(
            left.first_attribute_changed_,
            left.end_attribute_changed_,
            right.first_attribute_changed_,
            right.end_attribute_changed_),
        .end_attribute_changed_ =
            std::max(left.end_attribute_changed_, right.end_attribute_changed_)};
}
#endif

}  // namespace

/**
 * @brief Pack one compatible batch and return the exact changed interval.
 * @param draws Consecutive placements accepted by a native backend.
 * @param records Destination for one native record per placement.
 * @param morph Storage for the batch's active influence records.
 * @param initialized Number of previously published records at the start of the destination.
 * @return Populated influences and bytes written, with the affected interval in batch order.
 */
RasterInstanceUpload PackRasterInstanceBatch(
    std::span<const Draw> draws,
    std::span<std::byte>  records,
    std::span<glm::uvec4> morph,
    std::size_t           initialized) {
#if defined(NXR_NERION_PARALLEL)
    // Independent rigid placements can update disjoint byte ranges. Small batches stay on the
    // recording thread, and Morph batches keep their serial influence offsets.
    constexpr std::size_t kParallelThreshold = 4096;
    constexpr std::size_t kPackingGrain      = 1024;
    if (draws.size() >= kParallelThreshold && IsRigidBatch(draws)) {
        try {
            // Host applications may record inside a cancellable task. This upload must finish
            // once a range starts writing to the backend's storage.
            using Range = oneapi::tbb::blocked_range<std::size_t>;
            oneapi::tbb::task_group_context context{oneapi::tbb::task_group_context::isolated};
            return oneapi::tbb::parallel_reduce(
                Range{0, draws.size(), kPackingGrain},
                RasterInstanceUpload{},
                [&](const Range& range, const RasterInstanceUpload& accumulated) {
                    RasterInstanceUpload upload;
                    for (auto index = range.begin(); index < range.end(); ++index) {
                        std::size_t attributes;
                        const auto  written = StoreRasterInstance(
                            draws[index],
                            0,
                            records.data() + index * sizeof(RasterInstance),
                            index < initialized,
                            &attributes);
                        ReportInstanceWrite(upload, index, written, attributes);
                    }
                    return MergeRigidUploads(accumulated, upload);
                },
                MergeRigidUploads,
                context);
        } catch (const std::bad_alloc&) {
            // Previously started tasks may have updated records. Repack every slot so a
            // backend gets the full changed interval even after discarding task results.
            initialized = 0;
        }
    }
#endif

    RasterInstanceUpload upload;
    std::uint32_t        first    = 0;
    const DrawPose*      previous = nullptr;
    for (std::size_t index = 0; index < draws.size(); ++index) {
        const auto& draw = draws[index];
        AppendInstanceMorph(draw, morph, upload.influences_, previous, first);
        std::size_t attributes;
        const auto  written = StoreRasterInstance(
            draw,
            first,
            records.data() + index * sizeof(RasterInstance),
            index < initialized,
            &attributes);
        ReportInstanceWrite(upload, index, written, attributes);
    }
    return upload;
}

namespace {

/**
 * @brief Write compact placement vectors into an initialized native prefix.
 * @tparam Banded Whether each row separates its clip origins from the attribute pairs.
 * @param draws Batch using the same immutable clip, model and normal bases.
 * @param records Native destination with room for all placements and any row padding.
 * @param morph Scratch storage for the accepted influence budget.
 * @param rowWidth Power-of-two slots per row when Banded is true.
 * @param initialized Slots that can be compared with previously published bytes.
 * @return Changed record and band intervals used by the backend's transfer policy.
 */
template <bool Banded>
RasterInstanceUpload PackCompactPlacements(
    std::span<const Draw>        draws,
    std::span<std::byte>         records,
    std::span<glm::uvec4>        morph,
    [[maybe_unused]] std::size_t rowWidth,
    std::size_t                  initialized) {
    constexpr auto kVector = sizeof(glm::vec4);
    constexpr auto kRecord = sizeof(CompactRasterInstance);
    const auto     pack    = [&](std::size_t first, std::size_t end) {
        RasterInstanceUpload upload;
        const DrawPose*      previous   = nullptr;
        std::uint32_t        morphFirst = 0;
        for (auto index = first; index < end; ++index) {
            const auto& draw = draws[index];
            AppendInstanceMorph(draw, morph, upload.influences_, previous, morphFirst);
            const auto packed = PackCompactRasterInstance(draw, morphFirst);
            const auto bytes  = std::as_bytes(std::span{&packed, 1});
            std::byte* clip;
            std::byte* attributes;
            if constexpr (Banded) {
                const auto slot = index & (rowWidth - 1);
                auto*      row  = records.data() + (index - slot) * kRecord;
                clip            = row + slot * kVector;
                attributes      = row + (rowWidth + 2 * slot) * kVector;
            } else {
                clip       = records.data() + index * kRecord;
                attributes = clip + kVector;
            }
            // The bands can be transferred independently. Keep all unchanged vectors resident.
            const auto store = [&](std::byte* output, const std::byte* value) -> std::size_t {
                if (index < initialized && std::memcmp(output, value, kVector) == 0) {
                    return 0;
                }
                std::memcpy(output, value, kVector);
                return kVector;
            };
            const auto writtenClip  = store(clip, bytes.data());
            const auto writtenModel = store(attributes, bytes.data() + kVector);
            const auto writtenTint  = store(attributes + kVector, bytes.data() + 2 * kVector);
            if constexpr (Banded) {
                ReportInstanceWrite(
                    upload,
                    index,
                    writtenClip + writtenModel + writtenTint,
                    writtenModel + writtenTint);
            } else {
                upload.written_bytes_ += writtenClip + writtenModel + writtenTint;
            }
        }
        return upload;
    };
#if defined(NXR_NERION_PARALLEL)
    constexpr std::size_t kParallelThreshold = 4096;
    if (draws.size() >= kParallelThreshold && IsRigidBatch(draws)) {
        try {
            // Workers write disjoint placement vectors, even if a row straddles two ranges.
            using Range = oneapi::tbb::blocked_range<std::size_t>;
            oneapi::tbb::task_group_context context{oneapi::tbb::task_group_context::isolated};
            return oneapi::tbb::parallel_reduce(
                Range{0, draws.size(), 1024},
                RasterInstanceUpload{},
                [&](const Range& range, const RasterInstanceUpload& previous) {
                    return MergeRigidUploads(previous, pack(range.begin(), range.end()));
                },
                MergeRigidUploads,
                context);
        } catch (const std::bad_alloc&) {
            // Partial writes cannot count as retained bytes when the reduction discarded them.
            initialized = 0;
        }
    }
#endif
    return pack(0, draws.size());
}

}  // namespace

/**
 * @brief Store consecutive compact records while retaining unchanged vectors.
 * @param draws Batch verified by HasCompactInstanceBasis().
 * @param records Byte storage for consecutive compact placements.
 * @param morph Destination for the batch's independently addressed influences.
 * @param initialized Number of previously published records at the start of records.
 * @return Number of active influences and bytes written into the compact placement stream.
 */
RasterInstanceUpload PackCompactRasterInstanceBatch(
    std::span<const Draw> draws,
    std::span<std::byte>  records,
    std::span<glm::uvec4> morph,
    std::size_t           initialized) {
    return PackCompactPlacements<false>(draws, records, morph, 0, initialized);
}

/**
 * @brief Store compact placements directly in texture rows with two transferable bands.
 * @param draws Batch verified by HasCompactInstanceBasis().
 * @param rows Byte storage with room for all complete rows.
 * @param morph Destination for the batch's independently addressed influences.
 * @param rowWidth Nonzero power-of-two number of slots per row.
 * @param initialized Number of previously published records in the prefix.
 * @return Updated vectors and their dirty intervals in authored placement order.
 */
RasterInstanceUpload PackCompactRasterInstanceRows(
    std::span<const Draw> draws,
    std::span<std::byte>  rows,
    std::span<glm::uvec4> morph,
    std::size_t           rowWidth,
    std::size_t           initialized) {
    return PackCompactPlacements<true>(draws, rows, morph, rowWidth, initialized);
}

}  // namespace XOS::Nerion::Detail
