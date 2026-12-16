/**
 * @file page-codec.cc
 * @brief Independent page frames for packed and legacy containers.
 */

#include "page-codec.h"

#include "../platform/parallel.h"
#include "byte-scan.h"
#include "io-cost.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <new>

#ifndef STRATA_NO_COMPRESSION
#include <zlib.h>
#ifdef STRATA_HAS_ZSTD
#include <zstd.h>
#endif
#endif

namespace XOS::Strata::Detail {

/**
 * @brief Release the volume-local workspaces, including partially initialized pairs.
 */
PageCodec::~PageCodec() {
#ifdef STRATA_HAS_ZSTD
    for (auto* encoder : encoders_) {
        ZSTD_freeCCtx(encoder);
    }
    for (auto* decoder : decoders_) {
        ZSTD_freeDCtx(decoder);
    }
    delete[] slots_;
#endif
}

#ifndef STRATA_NO_COMPRESSION
namespace {

/**
 * @brief Probe only the first KiB and require strictly more than 1/32 savings.
 */
constexpr std::size_t kProbeBytes = 1024;
constexpr std::size_t kProbeLimit = kProbeBytes - kProbeBytes / 32;

}

/**
 * @brief Encode one page with a reusable destination and no cross-page dictionary.
 * @param input Nonempty source with its implicit zero suffix already removed.
 * @param output Reusable buffer. An empty result selects the original payload.
 * @param options Effective volume compression settings.
 * @return Zero on success or a positive errno.
 */
int PageCodec::Encode(ByteView input, Bytes& output, const Options& options) {
    STRATA_IO_STAGE(PACK);

    /*
     * Empty on success is the raw-storage sentinel for both page and
     * writeback callers. Never carry a previous candidate across a refusal.
     */
    output.clear();
    if (!options.compression_ || input.empty() ||
        (!options.prefix_probe_ && !TryCompression(input))) {
        return 0;
    }
    const bool probe = options.prefix_probe_ && input.size() > kProbeBytes;

#ifdef STRATA_HAS_ZSTD
    if (options.zstd_) {
        if (!encoders_.front()) {
            encoders_.front() = ZSTD_createCCtx();
            if (!encoders_.front()) {
                return ENOMEM;
            }
        }
        const auto compress = [&](Bytes& buffer, int level) {
            buffer.resize(ZSTD_compressBound(input.size()));
            const auto size = ZSTD_compressCCtx(
                encoders_.front(), buffer.data(), buffer.size(), input.data(), input.size(), level);
            if (ZSTD_isError(size)) {
                return false;
            }
            buffer.resize(size);
            return true;
        };

        /*
         * Higher levels can produce larger frames on structured records. Probe
         * periodically without changing the codec, page identity or decode path.
         */
        const bool adaptive = options.adaptive_compression_ && options.compression_ > 1 &&
                              input.size() >= 16384 && input.size() <= 65536;
        const bool seekable =
            adaptive && options.seekable_compression_ && options.page_size_ == 65536;
        const bool sample = !pending_ || level_ > options.compression_;

        /*
         * Nearby pages with similar frame ratios can reuse a winning trial.
         * Large changes in ratio or codec policy force a whole-page
         * measurement. A sampled preference expires after seven followers.
         */
        const bool trial = seekable && !sample && followers_;
        const int  level = adaptive && !sample ? level_ : options.compression_;

        /*
         * Probe at the level of the first candidate. Refused pages leave
         * the adaptive sampling counters and the output buffer untouched.
         */
        if (probe) {
            unsigned char prefix[ZSTD_COMPRESSBOUND(kProbeBytes)];
            const auto    size = ZSTD_compressCCtx(
                encoders_.front(),
                prefix,
                sizeof(prefix),
                input.data(),
                kProbeBytes,
                trial ? 1 : level);
            if (ZSTD_isError(size)) {
                return EIO;
            }
            if (size >= kProbeLimit) {
                return 0;
            }
        }

        const bool encoded = trial && TryFrames(input, input.size() - 1, options.parallel_frames_);
        if (encoded) {
            const auto ratio = probe_.size() * 256 / input.size();
            if (ratio >= 64 && ratio + 32 >= frame_ratio_ && ratio <= frame_ratio_ + 32) {
                output.swap(probe_);
                --followers_;
                --pending_;
                return 0;
            }
        }
        followers_ = 0;
        if (adaptive && sample) {
            if (!compress(output, options.compression_) || !compress(probe_, 1)) {
                return EIO;
            }
            level_ = options.compression_;
            if (probe_.size() <= output.size()) {
                output.swap(probe_);
                level_ = 1;
            }
            pending_ = 63;
        } else {
            if (!compress(output, level)) {
                return EIO;
            }
            if (adaptive) {
                --pending_;
            }
        }
        /*
         * Compare a fresh sample against the whole page. Only grant
         * another run when the independent encoding stays within 1/64
         * of this sample and still saves space over the raw payload.
         */
        if (seekable && output.size() >= input.size() / 4 && output.size() < input.size()) {
            const auto limit = std::min(input.size() - 1, output.size() + output.size() / 64);
            if (trial ? encoded && probe_.size() <= limit
                      : TryFrames(input, limit, options.parallel_frames_)) {
                frame_ratio_ = probe_.size() * 256 / input.size();
                output.swap(probe_);
                followers_ = 7;
            }
        }
        if (output.size() >= input.size()) {
            output.clear();
        }
        return 0;
    }
#endif

    /*
     * Legacy volumes keep their DEFLATE format and use its own frame costs.
     */
    if (probe) {
        uLongf length = compressBound(kProbeBytes);
        output.resize(length);
        const auto status =
            compress2(output.data(), &length, input.data(), kProbeBytes, options.compression_);
        output.clear();
        if (status != Z_OK) {
            return status == Z_MEM_ERROR ? ENOMEM : EIO;
        }
        if (length >= kProbeLimit) {
            return 0;
        }
    }
    uLongf length = compressBound(input.size());
    output.resize(length);
    const auto status =
        compress2(output.data(), &length, input.data(), input.size(), options.compression_);
    if (status != Z_OK) {
        return status == Z_MEM_ERROR ? ENOMEM : EIO;
    }
    output.resize(length < input.size() ? length : 0);
    return 0;
}

#ifdef STRATA_HAS_ZSTD
namespace {

/**
 * @brief Reuse native contexts across joined batches, including partial allocation failures.
 * @param contexts First entry is the existing serial context.
 * @param create Native allocator returning null on failure.
 * @return True when every lane has a private context.
 */
template <typename Context, std::size_t Count>
bool Ready(std::array<Context*, Count>& contexts, Context* (*create)()) noexcept {
    for (std::size_t lane = 1; lane < Count; ++lane) {
        if (!contexts[lane]) {
            contexts[lane] = create();
            if (!contexts[lane]) {
                return false;
            }
        }
    }
    return true;
}

}

/**
 * @brief Encode each frame independently, then concatenate in logical order.
 * @param input A single page with at most eight frames.
 * @param limit Strict budget for all stored bytes together.
 * @return True when all lanes succeeded and the result fits.
 */
bool PageCodec::PackFrames(ByteView input, std::size_t limit) {
    /*
     * Each slot fits the worst case even when a later frame is shorter.
     * Each lane exclusively owns one encoder and its strided set of slots.
     */
    constexpr auto                          kWidth  = SliceRecord::frame_bytes_;
    constexpr auto                          kStride = ZSTD_COMPRESSBOUND(kWidth);
    std::array<std::size_t, 65536 / kWidth> sizes{};
    const auto                              count  = (input.size() + kWidth - 1) / kWidth;
    auto                                    encode = [&](std::size_t lane) noexcept {
        for (auto i = lane; i < count; i += lanes_) {
            const auto pos = i * kWidth;
            sizes[i]       = ZSTD_compressCCtx(
                encoders_[lane],
                slots_ + i * kStride,
                kStride,
                input.data() + pos,
                std::min(kWidth, input.size() - pos),
                1);
        }
    };
    Platform::ParallelApply(lanes_, encode);

    /*
     * The join makes every size visible. Check the whole budget before
     * copying any bytes into the caller-visible candidate.
     */
    std::size_t total = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (ZSTD_isError(sizes[i]) || sizes[i] > limit - total) {
            return false;
        }
        total += sizes[i];
    }
    probe_.resize(total);
    auto* out = probe_.data();
    for (std::size_t i = 0; i < count; ++i) {
        std::memcpy(out, slots_ + i * kStride, sizes[i]);
        out += sizes[i];
    }
    return true;
}

/**
 * @brief Verify the exact output length of every independent frame after joining.
 * @param input Indexed page bytes, disjoint from the destination.
 * @param output Complete unverified plaintext page.
 * @param frames Validated byte ends in input, including any partial final frame.
 * @return Zero or EIO. The caller still verifies the content fingerprint.
 */
int PageCodec::UnpackFrames(
    ByteView                 input,
    std::span<unsigned char> output,
    const SliceRecord&       frames) noexcept {
    /*
     * Keep one result per lane. A failed lane cannot cancel other jobs or
     * release their borrowed spans before the synchronous join.
     */
    constexpr auto           kWidth = SliceRecord::frame_bytes_;
    std::array<bool, lanes_> valid{};
    auto                     decode = [&](std::size_t lane) noexcept {
        for (auto i = lane; i * kWidth < output.size(); i += lanes_) {
            const auto start  = i ? frames.ends_[i - 1] : 0;
            const auto size   = frames.ends_[i] - start;
            const auto pos    = i * kWidth;
            const auto length = std::min(kWidth, output.size() - pos);
            if (ZSTD_decompressDCtx(
                    decoders_[lane], output.data() + pos, length, input.data() + start, size) !=
                length) {
                return;
            }
        }
        valid[lane] = true;
    };
    Platform::ParallelApply(lanes_, decode);
    return std::all_of(valid.begin(), valid.end(), [](bool value) { return value; }) ? 0 : EIO;
}

/**
 * @brief Encode a bounded sequence of independent frames in the reusable trial buffer.
 * @param input Page prefix between 16 KiB and 64 KiB, without a dictionary.
 * @param limit Maximum candidate size in bytes, strictly below the raw length.
 * @param parallel Enable independent lanes for pages large enough to fill them.
 * @return True when the complete sequence fits. Ignore the trial buffer on failure.
 */
bool PageCodec::TryFrames(ByteView input, std::size_t limit, bool parallel) {
    constexpr auto kWidth = SliceRecord::frame_bytes_;
    if (Platform::kParallelApply && parallel && input.size() >= lanes_ * kWidth) {
        if (!slots_) {
            slots_ = new (std::nothrow) unsigned char[65536 / kWidth * ZSTD_COMPRESSBOUND(kWidth)];
        }
        if (slots_ && Ready(encoders_, ZSTD_createCCtx)) {
            return PackFrames(input, limit);
        }
    }

    /*
     * Give every serial frame the same output allowance as its parallel slot.
     * Zstandard may need temporary room beyond its final frame length. Enforce
     * the page limit only after the codec reports that length.
     */
    constexpr auto kStride = ZSTD_COMPRESSBOUND(kWidth);
    probe_.resize(limit + kStride);
    std::size_t used = 0;
    for (std::size_t pos = 0; pos < input.size(); pos += kWidth) {
        const auto size = ZSTD_compressCCtx(
            encoders_.front(),
            probe_.data() + used,
            kStride,
            input.data() + pos,
            std::min(kWidth, input.size() - pos),
            1);
        if (ZSTD_isError(size) || size > limit - used) {
            return false;
        }
        used += size;
    }
    probe_.resize(used);
    return true;
}

/**
 * @brief Validate each frame boundary before indexing a concatenated page.
 * @param input Stored payload, smaller than one 64 KiB page.
 * @param slices Unpublished checkpoint record. A failed probe cannot be used as raw storage.
 * @return True for independent 8 KiB frames and an optional short final frame.
 */
bool PageCodec::IndexFrames(ByteView input, SliceRecord& slices) noexcept {
    constexpr auto kWidth = SliceRecord::frame_bytes_;
    if (slices.length_ <= kWidth || slices.length_ > 65536 || input.size() >= slices.length_) {
        return false;
    }

    std::size_t used = 0;
    for (std::size_t pos = 0; pos < slices.length_; pos += kWidth) {
        const auto part = input.subspan(used);
        if (part.empty() || ZSTD_getFrameContentSize(part.data(), part.size()) !=
                                std::min(kWidth, slices.length_ - pos)) {
            return false;
        }
        const auto size = ZSTD_findFrameCompressedSize(part.data(), part.size());
        if (ZSTD_isError(size) || !size || size > part.size()) {
            return false;
        }
        used += size;
        slices.ends_[pos / kWidth] = static_cast<std::uint16_t>(used);
    }
    return used == input.size();
}
#endif

/**
 * @brief Limit decoding to a checked page size before the caller verifies its fingerprint.
 * @param input Stored bytes of a single page.
 * @param output Exact size established by the metadata reader.
 * @param options Root codec and session policy for independent frames.
 * @param slices Optional candidate index, publishable only after the caller verifies the page.
 * @return Zero on complete decoding, otherwise a positive errno.
 */
int PageCodec::Decode(
    ByteView                 input,
    std::span<unsigned char> output,
    const Options&           options,
    SliceRecord*             slices) {
    STRATA_IO_STAGE(UNPACK);

    if (slices) {
        slices->ends_.front() = 0;
    }

    if (options.zstd_) {
#ifdef STRATA_HAS_ZSTD
        if (!decoders_.front()) {
            decoders_.front() = ZSTD_createDCtx();
            if (!decoders_.front()) {
                return ENOMEM;
            }
        }
        /*
         * Scan the encoded boundaries once for both the range cache and the
         * decoder. An invalid index never bypasses normal whole-page decoding.
         */
        const bool parallel = Platform::kParallelApply && options.parallel_frames_ &&
                              output.size() >= lanes_ * SliceRecord::frame_bytes_;
        if ((parallel || slices) && output.size() <= 65536) {
            SliceRecord local;
            auto&       frames = slices ? *slices : local;
            frames.length_     = static_cast<std::uint32_t>(output.size());
            if (!IndexFrames(input, frames)) {
                frames.ends_.front() = 0;
            } else if (parallel && Ready(decoders_, ZSTD_createDCtx)) {
                return UnpackFrames(input, output, frames);
            }
        }
        const auto size = ZSTD_decompressDCtx(
            decoders_.front(), output.data(), output.size(), input.data(), input.size());
        return size == output.size() ? 0 : EIO;
#else
        return ENOTSUP;
#endif
    }
    uLongf     length = output.size();
    const auto status = uncompress(output.data(), &length, input.data(), input.size());
    return status == Z_OK && length == output.size() ? 0 : EIO;
}
#endif

}
