/**
 * @file mesh-stream.mm
 * @brief Stream placements and deformations through reusable Metal vertex buffer pages.
 */

#include "mesh-stream.h"
#include "../../compact-raster-instance.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Alignment shared by all constant and device-buffer vertex bindings.
 */
constexpr std::size_t kAlignment = 256;

/**
 * @brief Placement uploads need larger native pages than a handful of animated meshes.
 */
constexpr std::size_t kPlacementPageBytes        = 512 * 1024;
constexpr std::size_t kCompactPlacementPageBytes = 128 * 1024;
constexpr std::size_t kPosePageBytes              = 16 * 1024;

/**
 * @brief Retain inline bindings for small lists to avoid allocating a page for those scenes.
 */
constexpr std::size_t kInlineCount = 4096 / sizeof(RasterInstance);
static_assert(MetalMeshStream::morph_capacity_ * sizeof(glm::uvec4) == 4096);

}  // namespace

/**
 * @brief Make existing pages reusable once this slot has completed all GPU reads.
 */
void MetalMeshStream::Reset() noexcept {
    // Only ranges published by the most recent use of this fence-protected slot remain valid.
    sampled_ranges_.clear();
    poses_.clear();
    ranges_.resize(batch_);
    page_   = 0;
    offset_ = 0;
    batch_  = 0;
}

/**
 * @brief Reserve a new aligned range while retaining pages that earlier draws still reference.
 * @param device Metal device used when this frame exceeds the retained capacity.
 * @param bytes Unpadded size of the data copied into this range.
 * @param minimumPageSize Minimum allocation size in bytes for this family of uploads.
 * @return Page index and aligned byte offset into that native buffer.
 * @throws std::runtime_error If Metal cannot allocate another shared page.
 */
std::pair<std::size_t, std::size_t>
MetalMeshStream::Reserve(id<MTLDevice> device, std::size_t bytes, std::size_t minimumPageSize) {
    const auto alignedBytes = (bytes + kAlignment - 1) & ~(kAlignment - 1);
    // Once a range is bound its page must stay alive and its bytes must stay untouched.
    while (page_ < pages_.size() && alignedBytes > pages_[page_].length - offset_) {
        ++page_;
        offset_ = 0;
    }
    if (page_ == pages_.size()) {
        id<MTLBuffer> page = [device newBufferWithLength:std::max(minimumPageSize, alignedBytes)
                                                 options:MTLResourceStorageModeShared];
        if (!page) {
            throw std::runtime_error("Could not allocate a Metal mesh upload page");
        }
        pages_.push_back(page);
    }
    const auto location = std::pair{page_, offset_};
    offset_ += alignedBytes;
    return location;
}

/**
 * @brief Copy the pose once and share its native range between all consumers of the snapshot.
 * @param device Metal device used to allocate a shared page if required.
 * @param encoder Render encoder receiving the pose binding.
 * @param bytes Nonempty complete palette or influence record borrowed until Reset().
 * @param binding Vertex buffer index selected by the skin or Morph shader.
 */
void MetalMeshStream::BindPose(
    id<MTLDevice>               device,
    id<MTLRenderCommandEncoder> encoder,
    std::span<const std::byte>  bytes,
    NSUInteger                  binding) {
    auto range = poses_.find(bytes.data());
    if (range == poses_.end()) {
        // Shadow and camera passes reference the same immutable arrays, even across encoders.
        const auto location       = Reserve(device, bytes.size(), kPosePageBytes);
        const auto [page, offset] = location;
        std::memcpy(
            static_cast<std::byte*>(pages_[page].contents) + offset, bytes.data(), bytes.size());
        range = poses_.emplace(bytes.data(), location).first;
    }
    const auto [page, offset] = range->second;
    [encoder setVertexBuffer:pages_[page] offset:offset atIndex:binding];
}

/**
 * @brief Recover a known batch without rescanning its individual placements.
 * @param candidates Remaining draws in the current camera sample.
 * @return Known native count if the current range contains the complete batch, otherwise zero.
 */
std::size_t MetalMeshStream::SampledCount(std::span<const Draw> candidates) const noexcept {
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
 * @return Vertex input layout required by the bound placement and influence ranges.
 */
MetalMeshStream::Layout MetalMeshStream::Bind(
    id<MTLDevice>               device,
    id<MTLRenderCommandEncoder> encoder,
    std::span<const Draw>       draws,
    bool                        reuseSample,
    MeshInstanceStats&          stats) {
    // Inline commands carry their own bytes. Repeated rigid page-backed draws can instead bind
    // the same range again, because the encoder supplies the sample offset separately.
    if (reuseSample && draws.size() > kInlineCount) {
        const auto known = sampled_ranges_.find(draws.data());
        if (known != sampled_ranges_.end() && ranges_[known->second].count_ == draws.size()) {
            const auto& range = ranges_[known->second];
            [encoder setVertexBuffer:pages_[range.page_] offset:range.offset_ atIndex:14];
            constexpr glm::uvec4 noMorph{};
            [encoder setVertexBytes:&noMorph length:sizeof(noMorph) atIndex:9];
            const auto stride =
                range.shared_basis_ ? sizeof(CompactRasterInstance) : sizeof(RasterInstance);
            stats.reused_bytes_ += draws.size() * stride;
            return range.shared_basis_ ? Layout::SHARED_BASIS : Layout::RIGID;
        }
    }

    const bool sharedBasis =
        draws.size() >= kCompactInstanceThreshold && HasCompactInstanceBasis(draws);
    const auto stride = sharedBasis ? sizeof(CompactRasterInstance) : sizeof(RasterInstance);
    const auto bytes  = draws.size() * stride;
    std::array<glm::uvec4, morph_capacity_> morph;
    RasterInstanceUpload                    upload;
    const auto pack = [&](std::span<std::byte> destination, std::size_t initialized) {
        if (sharedBasis) {
            upload = PackCompactRasterInstanceBatch(draws, destination, morph, initialized);
        } else {
            upload = PackRasterInstanceBatch(draws, destination, morph, initialized);
        }
    };
    if (draws.size() <= kInlineCount) {
        // Keep the existing inline threshold so sampled batches can still share mapped pages.
        std::array<RasterInstance, kInlineCount> records;
        pack(std::as_writable_bytes(std::span{records}).first(bytes), 0);
        [encoder setVertexBytes:records.data() length:bytes atIndex:14];
    } else {
        // A new compact-only slot should benefit from the smaller record even below 512 KiB.
        const auto pageBytes      = sharedBasis ? kCompactPlacementPageBytes : kPlacementPageBytes;
        const auto [page, offset] = Reserve(device, bytes, pageBytes);
        const auto  buffer        = pages_[page];
        auto* const data          = static_cast<std::byte*>(buffer.contents) + offset;
        if (batch_ == ranges_.size()) {
            ranges_.emplace_back();
        }
        const auto binding  = batch_++;
        auto&      previous = ranges_[binding];
        // Match the offset and representation before comparing records from the last submission.
        const auto initialized = previous.page_ == page && previous.offset_ == offset &&
                                         previous.shared_basis_ == sharedBasis
                                     ? previous.count_
                                     : 0;
        pack({data, bytes}, initialized);
        previous = {page, offset, draws.size(), sharedBasis};
        [encoder setVertexBuffer:buffer offset:offset atIndex:14];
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
    return sharedBasis ? (upload.influences_ ? Layout::SHARED_BASIS_MORPH : Layout::SHARED_BASIS)
                       : (upload.influences_ ? Layout::MORPH : Layout::RIGID);
}

}  // namespace XOS::Nerion::Detail
