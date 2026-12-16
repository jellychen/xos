/**
 * @file page-codec.h
 * @brief Reusable, volume-local lossless page encoder and bounded decoder.
 */

#ifndef STRATA_FS_PAGE_CODEC_H
#define STRATA_FS_PAGE_CODEC_H

#include "database/record.h"
#include "options.h"
#include "slice-record.h"

#include <array>
#include <span>

#ifdef STRATA_HAS_ZSTD
struct ZSTD_CCtx_s;
struct ZSTD_DCtx_s;
#endif

namespace XOS::Strata::Detail {

/**
 * @brief Own codec workspaces under the engine lock. Each page is independently decodable.
 */
class PageCodec {
public:

    /**
     * @brief Delay all workspace allocation until the first compressible page.
     */
    PageCodec() = default;

    /**
     * @brief Release contexts after any active writer has stopped.
     */
    ~PageCodec();

    /**
     * @brief Disable copying native codec contexts.
     * @param other Unshared source context.
     */
    PageCodec(const PageCodec& other) = delete;

    /**
     * @brief Prevent reassignment of owned workspaces.
     * @param other Source context.
     * @return Assignment is disabled.
     */
    PageCodec& operator=(const PageCodec& other) = delete;

#ifndef STRATA_NO_COMPRESSION
    /**
     * @brief Try one page without retaining its source.
     * @param input Uncompressed page.
     * @param output Reusable destination. Empty on success selects the original bytes.
     * @param options Effective settings restored from the volume.
     * @return Zero or a positive errno.
     */
    [[nodiscard]] int Encode(ByteView input, Bytes& output, const Options& options);

    /**
     * @brief Require exactly the declared uncompressed size.
     * @param input Complete encoded page.
     * @param output Bounded destination of the exact expected size.
     * @param options Root codec and session scheduling policy.
     * @param slices Optional unpublished page record. A zero first end means no frame index.
     * @return Zero or a positive errno.
     */
    [[nodiscard]] int Decode(
        ByteView                 input,
        std::span<unsigned char> output,
        const Options&           options,
        SliceRecord*             slices = nullptr);

#ifdef STRATA_HAS_ZSTD
    /**
     * @brief Identify a complete sequence of independently decodable subframes.
     * @param input One compressed page before any in-place expansion.
     * @param slices Unpublished checkpoint record for this page.
     * @return True only when each frame declares the expected byte length.
     */
    [[nodiscard]] static bool IndexFrames(ByteView input, SliceRecord& slices) noexcept;
#endif
#endif

private:

#ifdef STRATA_HAS_ZSTD
    /**
     * @brief Maximum concurrent jobs on a page. Each lane processes up to two frames.
     */
    static constexpr std::size_t lanes_ = 4;

    /**
     * @brief Lazily owned encoders. The first also handles serial calls under the engine lock.
     */
    std::array<ZSTD_CCtx_s*, lanes_> encoders_{};

    /**
     * @brief Per-lane decoders with the first reserved for ordinary calls between batches.
     */
    std::array<ZSTD_DCtx_s*, lanes_> decoders_{};

    /**
     * @brief Disjoint candidate slots allocated only on the first parallel write.
     */
    unsigned char* slots_ = nullptr;

    /**
     * @brief Reusable sample and level choice for compressible pages under the volume lock.
     */
    Bytes probe_;

    /**
     * @brief Attempt an independently decodable sequence in the trial buffer.
     * @param input A 16 to 64 KiB prefix from a 64 KiB page.
     * @param limit Maximum stored bytes.
     * @param parallel Whether the session allows concurrent frame trials.
     * @return True if the sequence fits the limit.
     */
    [[nodiscard]] bool TryFrames(ByteView input, std::size_t limit, bool parallel);

    /**
     * @brief Join frame encoders and retain only complete candidates within budget.
     * @param input Independent source page.
     * @param limit Maximum candidate size.
     * @return True if the trial buffer holds the concatenated result.
     */
    [[nodiscard]] bool PackFrames(ByteView input, std::size_t limit);

    /**
     * @brief Decode a checked frame sequence into disjoint ranges.
     * @param input Compressed bytes matching the validated index.
     * @param output Unpublished destination with the exact declared size.
     * @param frames Complete index built over input.
     * @return Zero after all frames decode or EIO on a size or decoder error.
     */
    [[nodiscard]] int UnpackFrames(
        ByteView                 input,
        std::span<unsigned char> output,
        const SliceRecord&       frames) noexcept;

    /**
     * @brief Remaining trials eligible for reuse, and sampled bytes per 256 raw bytes.
     */
    unsigned    followers_   = 0;
    std::size_t frame_ratio_ = 0;

    /**
     * @brief Remaining pages before level selection, and the last winning level.
     */
    unsigned pending_ = 0;
    int      level_   = 0;
#endif
};

}

#endif
