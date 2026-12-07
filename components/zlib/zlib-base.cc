/**
 * @file zlib-base.cc
 * @brief Implements incremental output, input accounting, and stream lifecycle.
 */

#include "zlib-base.h"

#include "codec.h"
#include "constants.h"
#include "error.h"

#include <algorithm>
#include <functional>
#include <stdexcept>
#include <utility>

namespace XOS::Zlib {

/**
 * @brief Construct a zlib-family stream.
 * @param mode Wire format and direction.
 * @param options Encoder or decoder settings.
 */
ZlibBase::ZlibBase(Mode mode, const Options& options)
    : ZlibBase(Detail::MakeZlibCodec(mode, options), options) {
}

/**
 * @brief Construct a Brotli stream.
 * @param mode Brotli direction.
 * @param options Encoder or decoder settings.
 */
ZlibBase::ZlibBase(Mode mode, const BrotliOptions& options)
    : ZlibBase(Detail::MakeBrotliCodec(mode, options), options) {
}

/**
 * @brief Construct a Zstandard stream.
 * @param mode Zstandard direction.
 * @param options Encoder or decoder settings.
 */
ZlibBase::ZlibBase(Mode mode, const ZstdOptions& options)
    : ZlibBase(Detail::MakeZstdCodec(mode, options), options) {
}

/**
 * @brief Set flush defaults and allocate the reusable output slab.
 * @param codec Native engine transferred to this stream.
 * @param options Shared flush and buffer settings.
 * @throws std::invalid_argument If the flush or chunk settings are invalid.
 */
ZlibBase::ZlibBase(std::unique_ptr<Detail::Codec>&& codec, const StreamOptions& options)
    : codec_(std::move(codec)),
      flush_(options.flush_.value_or(codec_->process_)),
      finish_flush_(options.finish_flush_.value_or(codec_->finish_)),
      default_flush_(codec_->flush_),
      reject_garbage_after_end_(options.reject_garbage_after_end_) {
    codec_->ValidateFlush(flush_);
    codec_->ValidateFlush(finish_flush_);
    if (options.chunk_size_ < Constants::kZMinChunk || options.max_output_length_ == 0) {
        throw std::invalid_argument("invalid codec chunk size or output limit");
    }
    scratch_.resize(options.chunk_size_);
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
    return Process(input, flush_, std::numeric_limits<std::size_t>::max());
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
    return Process({}, kind, std::numeric_limits<std::size_t>::max());
}

/**
 * @brief Process the last input chunk and mark the stream finished.
 * @param input Final bytes borrowed for this call.
 * @param maxOutputLength Maximum bytes to return.
 * @return Final available output.
 */
Buffer ZlibBase::End(Bytes input, std::size_t maxOutputLength) {
    // Mark the stream finished only after the last native operation succeeds.
    auto output = Process(input, finish_flush_, maxOutputLength);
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

    const auto size = Process(input, finish_flush_, output.size(), nullptr, output);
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
    const auto size = Process(input, finish_flush_, maxOutputLength, nullptr, {});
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
        const auto produced = codec_->SetParams(level, strategy, scratch_);
        output.insert(output.end(), scratch_.data(), scratch_.data() + produced);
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
    Buffer{}.swap(scratch_);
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
 * @brief Consume input, collect output, and check the native end condition.
 * @param input Input bytes borrowed while processing.
 * @param kind Native flush operation.
 * @param maxOutputLength Maximum bytes that may be collected.
 * @return Owned output.
 * @throws std::length_error If produced output exceeds its limit or the input counter overflows.
 * @throws std::runtime_error If a required end marker is missing or the codec cannot progress.
 */
Buffer ZlibBase::Process(Bytes input, int kind, std::size_t maxOutputLength) {
    // Keep the growing vector local so a failed operation cannot expose a partial result.
    Buffer output;
    (void)Process(input, kind, maxOutputLength, &output, {});
    return output;
}

/**
 * @brief Drain the codec to a vector, a fixed span, or a byte count.
 * @param input Borrowed input bytes.
 * @param kind Native flush operation.
 * @param maxOutputLength Maximum count before the operation fails.
 * @param collected Optional vector receiving completed chunks.
 * @param destination Optional fixed storage covering maxOutputLength bytes.
 * @return Number of bytes produced.
 * @throws std::length_error If the output or cumulative input size exceeds its limit.
 * @throws std::runtime_error If the codec cannot finish or make progress.
 */
std::size_t ZlibBase::Process(
    Bytes                   input,
    int                     kind,
    std::size_t             maxOutputLength,
    Buffer*                 collected,
    std::span<std::uint8_t> destination) {
    RequireOpen();
    codec_->ValidateFlush(kind);

    // Track the count independently of the chosen output storage.
    std::size_t size = 0;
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

            // Bound each write to scratch and check the limit before retaining its bytes.
            const auto step = codec_->Step(input, scratch_, kind);
            if (step.produced_ > maxOutputLength - size ||
                step.consumed_ > std::numeric_limits<std::size_t>::max() - bytes_written_) {
                throw std::length_error("codec output or input byte count exceeded its limit");
            }
            bytes_written_ += step.consumed_;
            input = input.subspan(step.consumed_);
            if (step.produced_ != 0) {
                if (collected) {
                    collected->insert(
                        collected->end(), scratch_.data(), scratch_.data() + step.produced_);
                } else if (!destination.empty()) {
                    std::copy_n(scratch_.data(), step.produced_, destination.data() + size);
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
