/**
 * @file mesh-instance-stream.mm
 * @brief Encode small placement lists inline and stream larger native batches through Metal buffers.
 */

#include "mesh-instance-stream.h"

#include <array>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Align mapped ranges and amortize allocations for small batches.
 */
constexpr std::size_t kAlignment = 256;
constexpr std::size_t kPageBytes = 512 * 1024;

/**
 * @brief Retain inline bindings for small lists to avoid allocating a page for those scenes.
 */
constexpr std::size_t kInlineCount = 4096 / sizeof(RasterInstance);
static_assert(MetalMeshInstanceStream::morph_capacity_ * sizeof(glm::uvec4) == 4096);

}  // namespace

/**
 * @brief Make existing pages reusable once this slot has completed all GPU reads.
 */
void MetalMeshInstanceStream::Reset() noexcept {
    // Only ranges published by the most recent use of this fence-protected slot remain valid.
    sampled_ranges_.clear();
    ranges_.resize(batch_);
    page_   = 0;
    offset_ = 0;
    batch_  = 0;
}

/**
 * @brief Recover a known batch without rescanning its individual placements.
 * @param candidates Remaining draws in the current camera sample.
 * @return Known native count if the current range contains the complete batch, otherwise zero.
 */
std::size_t MetalMeshInstanceStream::SampledCount(std::span<const Draw> candidates) const noexcept {
    const auto known = sampled_ranges_.find(candidates.data());
    if (known == sampled_ranges_.end()) {
        return 0;
    }
    const auto count = ranges_[known->second].count_;
    // A later phase of this sample may end before the earlier draw's batch.
    return count <= candidates.size() ? count : 0;
}

/**
 * @brief Upload one command's records into inline bytes or an aligned shared range.
 * @param device Device used when a new shared page is required.
 * @param encoder Render encoder that will retain the bound resources with its commands.
 * @param draws Validated run of compatible placements.
 * @param reuseSample Whether the draw list has another subpixel sample in this submission.
 * @param stats Counts of native placement bytes written or reused.
 * @return Whether the bound influence table accesses any geometry deltas.
 */
bool MetalMeshInstanceStream::Bind(
    id<MTLDevice>               device,
    id<MTLRenderCommandEncoder> encoder,
    std::span<const Draw>       draws,
    bool                        reuseSample,
    MeshInstanceStats&          stats) {
    const auto bytes = draws.size() * sizeof(RasterInstance);
    // Inline commands carry their own bytes. Repeated rigid page-backed draws can instead bind
    // the same range again, because the encoder supplies the sample offset separately.
    if (reuseSample && draws.size() > kInlineCount) {
        const auto known = sampled_ranges_.find(draws.data());
        if (known != sampled_ranges_.end() && ranges_[known->second].count_ == draws.size()) {
            const auto& range = ranges_[known->second];
            [encoder setVertexBuffer:pages_[range.page_] offset:range.offset_ atIndex:14];
            constexpr glm::uvec4 noMorph{};
            [encoder setVertexBytes:&noMorph length:sizeof(noMorph) atIndex:9];
            stats.reused_bytes_ += bytes;
            return false;
        }
    }

    std::array<glm::uvec4, morph_capacity_> morph;
    RasterInstanceUpload                    upload;
    if (draws.size() <= kInlineCount) {
        std::array<RasterInstance, kInlineCount> records;
        upload = PackRasterInstanceBatch(draws, std::as_writable_bytes(std::span{records}), morph);
        [encoder setVertexBytes:records.data() length:bytes atIndex:14];
    } else {
        const auto alignedBytes = (bytes + kAlignment - 1) & ~(kAlignment - 1);
        // Existing page indices still identify their previously published bytes. Skip a short
        // page instead of replacing it when a larger batch needs its own contiguous allocation.
        while (page_ < pages_.size() && alignedBytes > pages_[page_].length - offset_) {
            ++page_;
            offset_ = 0;
        }
        if (page_ == pages_.size()) {
            id<MTLBuffer> page = [device newBufferWithLength:std::max(kPageBytes, alignedBytes)
                                                    options:MTLResourceStorageModeShared];
            if (!page) {
                throw std::runtime_error("Could not allocate a Metal mesh instance page");
            }
            pages_.push_back(page);
        }
        const auto page  = pages_[page_];
        auto* const data = static_cast<std::byte*>(page.contents) + offset_;
        if (batch_ == ranges_.size()) {
            ranges_.emplace_back();
        }
        const auto binding  = batch_++;
        auto&      previous = ranges_[binding];
        // Resized batches can shift all later ranges. Comparing unrelated byte offsets is unsafe.
        const auto initialized =
            previous.page_ == page_ && previous.offset_ == offset_ ? previous.count_ : 0;
        upload   = PackRasterInstanceBatch(draws, {data, bytes}, morph, initialized);
        previous = {page_, offset_, draws.size()};
        [encoder setVertexBuffer:page offset:offset_ atIndex:14];
        // Earlier ranges in a command buffer must stay intact until it completes.
        offset_ += alignedBytes;
        if (reuseSample && !upload.influences_) {
            sampled_ranges_.insert_or_assign(draws.data(), binding);
        }
    }
    stats.uploaded_bytes_ += upload.written_bytes_;
    stats.reused_bytes_ += bytes - upload.written_bytes_;
    if (!upload.influences_) {
        // Zero counts skip the fetch, but the shader still declares a table binding.
        morph[0] = glm::uvec4{0};
    }
    [encoder setVertexBytes:morph.data()
                     length:std::max<std::size_t>(1, upload.influences_) * sizeof(glm::uvec4)
                    atIndex:9];
    return upload.influences_ != 0;
}

}  // namespace XOS::Nerion::Detail
