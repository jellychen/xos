/**
 * @file zlib-base.cc
 * @brief Implements incremental output, input accounting, and stream lifecycle.
 */

#include "zlib-base.h"

#include "codec.h"
#include "constants.h"
#include "error.h"
#include "zlib.h"

#include <algorithm>
#include <functional>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace XOS::Zlib {

/**
 * @brief Construct a zlib-family stream.
 * @param mode Wire format and direction.
 * @param options Encoder or decoder settings.
 */
ZlibBase::ZlibBase(Mode mode, const Options& options)
    : ZlibBase(mode, Detail::MakeZlibCodec(mode, options), options) {
}

/**
 * @brief Construct a Brotli stream.
 * @param mode Brotli direction.
 * @param options Encoder or decoder settings.
 */
ZlibBase::ZlibBase(Mode mode, const BrotliOptions& options)
    : ZlibBase(mode, Detail::MakeBrotliCodec(mode, options), options) {
}

/**
 * @brief Construct a Zstandard stream.
 * @param mode Zstandard direction.
 * @param options Encoder or decoder settings.
 */
ZlibBase::ZlibBase(Mode mode, const ZstdOptions& options)
    : ZlibBase(mode, Detail::MakeZstdCodec(mode, options), options) {
}

/**
 * @brief Set flush defaults without allocating intermediate storage.
 * @param mode Wire format and direction.
 * @param codec Native engine transferred to this stream.
 * @param options Shared flush and buffer settings.
 * @throws std::invalid_argument If the flush or chunk settings are invalid.
 */
ZlibBase::ZlibBase(Mode mode, std::unique_ptr<Detail::Codec>&& codec, const StreamOptions& options)
    : codec_(std::move(codec)),
      chunk_size_(options.chunk_size_),
      mode_(mode),
      flush_(options.flush_.value_or(codec_->process_)),
      finish_flush_(options.finish_flush_.value_or(codec_->finish_)),
      default_flush_(codec_->flush_),
      reject_garbage_after_end_(options.reject_garbage_after_end_) {
    codec_->ValidateFlush(flush_);
    codec_->ValidateFlush(finish_flush_);
    if (options.chunk_size_ < Constants::kZMinChunk || options.max_output_length_ == 0) {
        throw std::invalid_argument("invalid codec chunk size or output limit");
    }
    if (chunk_size_ > Buffer{}.max_size()) {
        throw std::length_error("codec chunk size exceeds addressable storage");
    }
}

/**
 * @brief Release the native codec and byte storage.
 */
ZlibBase::~ZlibBase() = default;

/**
 * @brief Move native state and byte storage.
 * @param other Stream that becomes closed.
 */
ZlibBase::ZlibBase(ZlibBase&& other) noexcept = default;

/**
 * @brief Replace native state and byte storage.
 * @param other Stream that becomes closed.
 * @return This stream.
 */
ZlibBase& ZlibBase::operator=(ZlibBase&& other) noexcept = default;

/**
 * @brief Process a regular write.
 * @param input Borrowed bytes.
 * @return Newly available output.
 */
Buffer ZlibBase::Write(Bytes input) {
    return Collect<Buffer>(input, flush_, std::numeric_limits<std::size_t>::max());
}

/**
 * @brief Drain pending output using the codec's default flush kind.
 * @return Newly available output.
 */
Buffer ZlibBase::Flush() {
    return Flush(default_flush_);
}

/**
 * @brief Drain pending output using a selected flush kind.
 * @param kind Native operation.
 * @return Newly available output.
 */
Buffer ZlibBase::Flush(int kind) {
    return Collect<Buffer>({}, kind, std::numeric_limits<std::size_t>::max());
}

/**
 * @brief Process the last input chunk and mark the stream finished.
 * @param input Final bytes borrowed for this call.
 * @param maxOutputLength Maximum bytes to return.
 * @return Final available output.
 */
Buffer ZlibBase::End(Bytes input, std::size_t maxOutputLength) {
    // Mark the stream finished only after the last native operation succeeds.
    auto output = Collect<Buffer>(input, finish_flush_, maxOutputLength);
    finished_   = true;
    return output;
}

/**
 * @brief Finish directly into a string without materializing a byte vector.
 * @param input Borrowed final bytes.
 * @param maxOutputLength Maximum bytes to return.
 * @return The complete final output.
 * @throws std::exception If the stream cannot finish or exceeds its limit.
 */
std::string ZlibBase::EndText(Bytes input, std::size_t maxOutputLength) {
    auto output = Collect<std::string>(input, finish_flush_, maxOutputLength);
    finished_   = true;
    return output;
}

/**
 * @brief Finish the stream and write output into the supplied span.
 * @param input Borrowed final bytes.
 * @param output Borrowed writable storage disjoint from input.
 * @return Number of output bytes written.
 * @throws std::invalid_argument If input overlaps output.
 * @throws std::exception If processing fails or the span is too small.
 */
std::size_t ZlibBase::EndInto(Bytes input, std::span<std::uint8_t> output) {
    // Later native steps must still be able to read the original compressed bytes.
    if (!input.empty() && !output.empty() &&
        std::less{}(input.data(), output.data() + output.size()) &&
        std::less{}(output.data(), input.data() + input.size())) {
        throw std::invalid_argument("compressed input overlaps output storage");
    }

    const auto size = Process<Buffer>(input, finish_flush_, output.size(), nullptr, output);
    finished_       = true;
    return size;
}

/**
 * @brief Finish the stream and discard each chunk after counting it.
 * @param input Borrowed final bytes.
 * @param maxOutputLength Maximum bytes to count.
 * @return Total output produced by the final operation.
 * @throws std::exception If processing fails or the output limit is exceeded.
 */
std::size_t ZlibBase::MeasureEnd(Bytes input, std::size_t maxOutputLength) {
    const auto size = Process<Buffer>(input, finish_flush_, maxOutputLength, nullptr, {});
    finished_       = true;
    return size;
}

/**
 * @brief Flush old settings before applying a new deflate level or strategy.
 * @param level Proposed zlib level.
 * @param strategy Proposed zlib strategy.
 * @return Output produced while switching settings.
 */
Buffer ZlibBase::Params(int level, int strategy) {
    RequireOpen();
    if (!codec_->NeedsParams(level, strategy)) {
        return {};
    }

    // A synchronous flush creates a block boundary before deflateParams.
    auto output = Flush(Constants::kZSyncFlush);
    try {
        const auto scratch  = Scratch();
        const auto produced = codec_->SetParams(level, strategy, scratch);
        output.insert(output.end(), scratch.data(), scratch.data() + produced);
    } catch (...) {
        Close();
        throw;
    }
    return output;
}

/**
 * @brief Reinitialize native state without changing the cumulative byte count.
 * @throws std::logic_error If the stream has been closed.
 */
void ZlibBase::Reset() {
    if (!codec_) {
        throw std::logic_error("codec stream is closed");
    }
    try {
        codec_->Reset();
    } catch (...) {
        Close();
        throw;
    }
    finished_     = false;
    member_ended_ = false;
    ignore_input_ = false;
}

/**
 * @brief Close the stream and release allocated storage.
 */
void ZlibBase::Close() noexcept {
    codec_.reset();
    scratch_.reset();
}

/**
 * @brief Read the total number of input bytes consumed.
 * @return Cumulative consumed bytes.
 */
std::size_t ZlibBase::BytesWritten() const noexcept {
    return bytes_written_;
}

/**
 * @brief Reject processing on a closed stream or after End.
 * @throws std::logic_error If a write cannot start.
 */
void ZlibBase::RequireOpen() const {
    if (!codec_ || finished_) {
        throw std::logic_error("codec stream is closed or finished");
    }
}

/**
 * @brief Lazily acquire writable storage for output without an existing destination.
 * @return Reusable storage of the configured size.
 * @throws std::bad_alloc If allocation fails.
 */
std::span<std::uint8_t> ZlibBase::Scratch() {
    if (!scratch_) {
        scratch_ = std::make_unique_for_overwrite<std::uint8_t[]>(chunk_size_);
    }
    return {scratch_.get(), chunk_size_};
}

/**
 * @brief Use metadata only to size the first allocation, never to determine completion.
 * @param input Borrowed input.
 * @param maxOutputLength Output limit.
 * @return Initial byte count, or zero to use incremental growth.
 */
std::size_t ZlibBase::InitialSize(Bytes input, std::size_t maxOutputLength) const noexcept {
    /*
     * Avoid speculative allocations for partial streams, custom slabs and oversized
     * hints. A gzip trailer describes just the last member and may include padding.
     */
    constexpr std::size_t kMaxHint = 4 * 1024 * 1024;
    if (bytes_written_ != 0 || chunk_size_ != Constants::kZDefaultChunk) {
        return 0;
    }
    Format format;
    switch (mode_) {
    case Mode::GUNZIP:
    case Mode::UNZIP:           format = Format::GZIP; break;
    case Mode::ZSTD_DECOMPRESS: format = Format::ZSTD; break;
    default:                    return 0;
    }
    const auto hint = EstimateDecompressedSize(input, format).value_or(0);

    /*
     * A trailing byte sequence can look like a large gzip size. For implausible
     * expansion factors, grow only as bytes are actually produced.
     */
    if (format == Format::GZIP && hint / 1024 > input.size()) {
        return 0;
    }
    return hint <= std::min(kMaxHint, maxOutputLength) ? hint : 0;
}

/**
 * @brief Fill a bounded initial allocation directly, then append any additional output.
 * @tparam Output Byte vector or string.
 * @param input Borrowed bytes to process.
 * @param kind Native flush operation.
 * @param maxOutputLength Maximum result size.
 * @return Newly produced bytes.
 * @throws std::exception If processing or allocation fails.
 */
template <class Output>
Output ZlibBase::Collect(Bytes input, int kind, std::size_t maxOutputLength) {
    Output output;
    if (kind == finish_flush_ && codec_ && !finished_) {
        output.resize(InitialSize(input, maxOutputLength));
    }
    const auto size = Process(
        input,
        kind,
        maxOutputLength,
        &output,
        {reinterpret_cast<std::uint8_t*>(output.data()), output.size()});
    if (size < output.size()) {
        output.resize(size);
    }
    return output;
}

/**
 * @brief Drain the codec to a container, fixed span, or byte count.
 * @tparam Output Byte vector or string.
 * @param input Borrowed input bytes.
 * @param kind Native flush operation.
 * @param maxOutputLength Maximum count before the operation fails.
 * @param collected Optional owner receiving overflow beyond the initial allocation.
 * @param destination Optional storage available for direct native writes.
 * @return Number of bytes produced.
 * @throws std::length_error If the output or cumulative input size exceeds its limit.
 * @throws std::runtime_error If the codec cannot finish or make progress.
 */
template <class Output>
std::size_t ZlibBase::Process(
    Bytes                   input,
    int                     kind,
    std::size_t             maxOutputLength,
    Output*                 collected,
    std::span<std::uint8_t> destination) {
    RequireOpen();
    codec_->ValidateFlush(kind);

    constexpr std::size_t kSmallSize = 512;
    std::uint8_t          small[kSmallSize];
    const auto            inputSize = input.size();
    std::size_t           size      = 0;
    try {
        while (!ignore_input_) {
            // Wait for the next chunk before deciding whether another member follows.
            if (member_ended_) {
                if (input.empty()) {
                    break;
                }
                if (!codec_->StartNextMember(input)) {
                    if (reject_garbage_after_end_) {
                        throw Error(
                            0,
                            "ERR_TRAILING_JUNK_AFTER_STREAM_END",
                            "trailing bytes after the end of the stream");
                    }
                    ignore_input_ = true;
                    break;
                }
                member_ended_ = false;
            }

            /*
             * A full destination may still need a trailer or an empty member. Give
             * the codec one private byte to distinguish completion from overflow.
             */
            const auto remaining = maxOutputLength - size;
            const bool direct    = !destination.empty();
            auto       target    = destination;
            if (!direct) {
                if (remaining == 0) {
                    target = {small, 1};
                } else if (
                    !scratch_ && inputSize <= kSmallSize && size == 0 &&
                    chunk_size_ == Constants::kZDefaultChunk) {
                    target = small;
                } else {
                    target = Scratch();
                }
                if (remaining < target.size()) {
                    target = target.first(remaining + 1);
                }
            }
            const auto step = codec_->Step(input, target, kind);
            if (step.produced_ > remaining ||
                step.consumed_ > std::numeric_limits<std::size_t>::max() - bytes_written_) {
                throw std::length_error("codec output or input byte count exceeded its limit");
            }
            bytes_written_ += step.consumed_;
            input = input.subspan(step.consumed_);
            if (step.produced_ != 0) {
                if (direct) {
                    destination = destination.subspan(step.produced_);
                    if (destination.empty()) {
                        /*
                         * A later append can reallocate the owner of this span.
                         */
                        destination = {};
                    }
                } else if (collected) {
                    /*
                     * When the first slab fills on a large input, reserve enough for
                     * near-incompressible data without trusting an unbounded input.
                     */
                    constexpr std::size_t kMaxReserve = 4 * 1024 * 1024;
                    if (size == 0 && step.needs_output_ && inputSize > target.size() &&
                        step.consumed_ / 8 <= step.produced_) {
                        /*
                         * Leave space for framing so a few extra bytes do not cause
                         * a second allocation and a copy of the entire result.
                         */
                        const auto payload  = std::min(inputSize, kMaxReserve);
                        const auto capacity = payload + payload / 128 + 64;
                        collected->reserve(std::min(capacity, maxOutputLength));
                    }
                    if constexpr (std::is_same_v<Output, Buffer>) {
                        collected->insert(
                            collected->end(), target.data(), target.data() + step.produced_);
                    } else {
                        collected->append(
                            reinterpret_cast<const char*>(target.data()), step.produced_);
                    }
                }
                size += step.produced_;
            }
            member_ended_ = step.complete_;
            if (!member_ended_ && !step.needs_output_ && input.empty()) {
                break;
            }
            if (!member_ended_ && step.consumed_ == 0 && step.produced_ == 0) {
                throw std::runtime_error("codec could not make progress");
            }
        }

        if (!member_ended_ && codec_->RequiresEnd(kind)) {
            throw Error(Constants::kZBufError, "Z_BUF_ERROR", "unexpected end of compressed input");
        }
    } catch (...) {
        // A native error can leave partially consumed state. Discard it before returning.
        Close();
        throw;
    }
    return size;
}

}  // namespace XOS::Zlib
