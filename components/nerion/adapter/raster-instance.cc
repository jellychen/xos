/**
 * @file raster-instance.cc
 * @brief Packs Metal and GLES instance streams and tracks the updated record interval.
 */

#include "raster-instance.h"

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
 */
void ReportInstanceWrite(
    RasterInstanceUpload& upload,
    std::size_t           index,
    std::size_t           written) noexcept {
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
}

#if defined(NXR_NERION_PARALLEL)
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
    return {
        .written_bytes_ = left.written_bytes_ + right.written_bytes_,
        .first_changed_ = std::min(left.first_changed_, right.first_changed_),
        .end_changed_   = std::max(left.end_changed_, right.end_changed_)};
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
    if (draws.size() >= kParallelThreshold &&
        std::ranges::none_of(draws, [](const Draw& draw) { return bool(draw.pose_); })) {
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
                        const auto written = StoreRasterInstance(
                            draws[index],
                            0,
                            records.data() + index * sizeof(RasterInstance),
                            index < initialized);
                        ReportInstanceWrite(upload, index, written);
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
        if (draw.pose_.get() != previous) {
            // Preserve the ordering used by the shader to address each placement's influences.
            const auto values = draw.Morph();
            first             = static_cast<std::uint32_t>(upload.influences_);
            std::ranges::copy(values, morph.begin() + upload.influences_);
            upload.influences_ += values.size();
            previous = draw.pose_.get();
        }
        const auto written = StoreRasterInstance(
            draw, first, records.data() + index * sizeof(RasterInstance), index < initialized);
        ReportInstanceWrite(upload, index, written);
    }
    return upload;
}

}  // namespace XOS::Nerion::Detail
