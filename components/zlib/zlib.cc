/**
 * @file zlib.cc
 * @brief Implements one-shot codecs and task dispatch.
 */

#include "zlib.h"

#include "codec.h"
#include "message-codec.h"

#if defined(XOS_ZLIB_HAS_ASYNC)
#include "common/thread/post-task-and-reply.h"
#endif

#include <array>
#include <stdexcept>
#include <utility>

namespace XOS::Zlib {
namespace {

/**
 * @brief Complete one native stream and return its output and optional metadata.
 * @tparam Stream Format-specific stream type.
 * @tparam CodecOptions Settings for the selected stream.
 * @param input Bytes borrowed while the codec runs.
 * @param options Native stream settings and output limit.
 * @return Owned result.
 */
template <class Stream, class CodecOptions>
Result RunSync(Bytes input, const CodecOptions& options) {
    // Keep the stream on the stack unless its closed state is part of the result.
    Stream stream(options);
    auto   output = stream.End(input, options.max_output_length_);
    stream.Close();
    return {
        std::move(output), options.info_ ? std::make_unique<Stream>(std::move(stream)) : nullptr};
}

/**
 * @brief Run a whole-buffer operation with the selected decoder.
 * @tparam Operation Callable accepting an open decoder as a reference.
 * @param format Wire format of the input.
 * @param operation Work to perform before the decoder is destroyed.
 * @return The result produced by the operation.
 * @throws std::invalid_argument If the format is unknown.
 */
template <class Operation>
auto WithDecoder(Format format, Operation&& operation) {
    switch (format) {
    case Format::GZIP:        return operation(CreateGunzip());
    case Format::ZLIB:        return operation(CreateInflate());
    case Format::DEFLATE_RAW: return operation(CreateInflateRaw());
    case Format::BROTLI:      return operation(CreateBrotliDecompress());
    case Format::ZSTD:        return operation(CreateZstdDecompress());
    case Format::LZ4:
    case Format::LZ4_BLOCK:
    case Format::SNAPPY:
    case Format::LZF:         return operation(Detail::RequireMessageCodec(format));
    }
    throw std::invalid_argument("unknown compression format");
}

#if defined(XOS_ZLIB_HAS_ASYNC)
/**
 * @brief Queue the one-shot operation and deliver its output or exception to the owner.
 * @tparam Stream Format-specific stream type.
 * @tparam CodecOptions Settings for the selected stream.
 * @param context Worker pool and reply loop.
 * @param input Bytes copied during submission.
 * @param callback Completion consumed by the reply.
 * @param options Settings copied during submission.
 * @return Worker ticket on acceptance, or the queue error.
 */
template <class Stream, class CodecOptions>
Submission RunAsync(
    const AsyncContext& context,
    Bytes               input,
    Completion&&        callback,
    const CodecOptions& options) {
    if (!callback) {
        return Submission::Failure(std::errc::invalid_argument);
    }

    /*
     * Reject missing backends before copying input or consuming the callback.
     */
    if (!Detail::IsModeSupported(Stream::kMode)) {
        return Submission::Failure(std::errc::operation_not_supported);
    }

    // Transport the exception as data so the scheduler can still publish a failure reply.
    using Outcome = std::pair<std::exception_ptr, Result>;
    Common::OnceCallback<Outcome()> work(
        [buffer = Buffer(input.begin(), input.end()), options]() -> Outcome {
            try {
                return {nullptr, RunSync<Stream>(buffer, options)};
            } catch (...) {
                return {std::current_exception(), Result{}};
            }
        });
    Common::OnceCallback<void(Outcome)> reply(
        [completion = std::move(callback)](Outcome outcome) mutable {
            std::move(completion).Run(outcome.first, std::move(outcome.second));
        });
    return Common::PostTaskAndReplyWithResult(
        context.worker_, context.origin_.GetTaskRunner(), std::move(work), std::move(reply));
}
#endif

/**
 * @brief Associates status names with consecutive values starting at Z_VERSION_ERROR.
 */
constexpr std::array<std::string_view, 9> kStatusNames{
    "Z_VERSION_ERROR",
    "Z_BUF_ERROR",
    "Z_MEM_ERROR",
    "Z_DATA_ERROR",
    "Z_STREAM_ERROR",
    "Z_ERRNO",
    "Z_OK",
    "Z_STREAM_END",
    "Z_NEED_DICT",
};

}  // namespace

/**
 * @brief Encode a whole buffer with the requested codec.
 * @param input Bytes borrowed by the codec.
 * @param format Output format.
 * @return Owned compressed bytes.
 * @throws std::invalid_argument If the format is unknown.
 * @throws Error If the codec fails.
 * @throws std::bad_alloc If codec state or output storage cannot be allocated.
 */
Buffer Compress(Bytes input, Format format) {
    // A complete input uses the same stream finalization as the format-specific functions.
    switch (format) {
    case Format::GZIP:        return CreateGzip().End(input);
    case Format::ZLIB:        return CreateDeflate().End(input);
    case Format::DEFLATE_RAW: return CreateDeflateRaw().End(input);
    case Format::BROTLI:      return CreateBrotliCompress().End(input);
    case Format::ZSTD:        return CreateZstdCompress().End(input);
    case Format::LZ4:
    case Format::LZ4_BLOCK:
    case Format::SNAPPY:
    case Format::LZF:         return Detail::RequireMessageCodec(format).encode_(input, false);
    }
    throw std::invalid_argument("unknown compression format");
}

/**
 * @brief Encode the original string bytes through the buffer overload.
 * @param input String borrowed while encoding.
 * @param format Output format.
 * @return Owned compressed bytes.
 * @throws std::invalid_argument If the format is unknown.
 * @throws Error If the codec fails.
 * @throws std::bad_alloc If codec state or output storage cannot be allocated.
 */
Buffer Compress(std::string_view input, Format format) {
    return Compress(AsBytes(input), format);
}

/**
 * @brief Decode and count the output with reusable scratch storage.
 * @param input Borrowed compressed bytes.
 * @param format Wire format of the input.
 * @param maxOutputLength Maximum decoded bytes to count.
 * @return Decoded byte count.
 * @throws std::exception If decoding fails or the output limit is exceeded.
 */
std::size_t MeasureDecompressedSize(Bytes input, Format format, std::size_t maxOutputLength) {
    return WithDecoder(
        format, [&](auto&& stream) { return stream.MeasureEnd(input, maxOutputLength); });
}

/**
 * @brief Decode into the supplied storage.
 * @param input Borrowed compressed bytes.
 * @param output Borrowed writable storage disjoint from input.
 * @param format Wire format of the input.
 * @return Number of bytes written.
 * @throws std::exception If decoding fails or the output span is too small.
 */
std::size_t DecompressInto(Bytes input, std::span<std::uint8_t> output, Format format) {
    return WithDecoder(format, [&](auto&& stream) { return stream.EndInto(input, output); });
}

/**
 * @brief Decode a whole buffer with the requested codec and output limit.
 * @param input Compressed bytes borrowed by the codec.
 * @param format Input format.
 * @param maxOutputLength Maximum decoded size in bytes.
 * @return Owned decoded bytes.
 * @throws std::invalid_argument If the format is unknown.
 * @throws Error If the codec reports malformed input.
 * @throws std::length_error If the decoded size exceeds the limit.
 * @throws std::bad_alloc If codec state or output storage cannot be allocated.
 */
Buffer Decompress(Bytes input, Format format, std::size_t maxOutputLength) {
    return WithDecoder(format, [&](auto&& stream) { return stream.End(input, maxOutputLength); });
}

/**
 * @brief Decode a whole buffer and preserve its bytes in a string.
 * @param input Compressed bytes borrowed by the codec.
 * @param format Input format.
 * @param maxOutputLength Maximum decoded size in bytes.
 * @return Owned string containing the decoded bytes.
 * @throws std::invalid_argument If the format is unknown.
 * @throws Error If the codec reports malformed input.
 * @throws std::length_error If the decoded size exceeds the limit or string capacity.
 * @throws std::bad_alloc If codec state or output storage cannot be allocated.
 */
std::string DecompressText(Bytes input, Format format, std::size_t maxOutputLength) {
    return WithDecoder(
        format, [&](auto&& stream) { return stream.EndText(input, maxOutputLength); });
}

/**
 * @brief Build the format-specific stream.
 * @param options Native stream settings.
 * @return Open stream.
 */
Streams::Deflate CreateDeflate(const Options& options) {
    return Streams::Deflate(options);
}

/**
 * @brief Run the format-specific stream on the calling thread.
 * @param input Borrowed input bytes.
 * @param options Native stream and output settings.
 * @return Owned result.
 */
Result DeflateSync(Bytes input, const Options& options) {
    return RunSync<Streams::Deflate>(input, options);
}

/**
 * @brief Build the format-specific stream.
 * @param options Native stream settings.
 * @return Open stream.
 */
Streams::Inflate CreateInflate(const Options& options) {
    return Streams::Inflate(options);
}

/**
 * @brief Run the format-specific stream on the calling thread.
 * @param input Borrowed input bytes.
 * @param options Native stream and output settings.
 * @return Owned result.
 */
Result InflateSync(Bytes input, const Options& options) {
    return RunSync<Streams::Inflate>(input, options);
}

/**
 * @brief Build the format-specific stream.
 * @param options Native stream settings.
 * @return Open stream.
 */
Streams::Gzip CreateGzip(const Options& options) {
    return Streams::Gzip(options);
}

/**
 * @brief Run the format-specific stream on the calling thread.
 * @param input Borrowed input bytes.
 * @param options Native stream and output settings.
 * @return Owned result.
 */
Result GzipSync(Bytes input, const Options& options) {
    return RunSync<Streams::Gzip>(input, options);
}

/**
 * @brief Build the format-specific stream.
 * @param options Native stream settings.
 * @return Open stream.
 */
Streams::Gunzip CreateGunzip(const Options& options) {
    return Streams::Gunzip(options);
}

/**
 * @brief Run the format-specific stream on the calling thread.
 * @param input Borrowed input bytes.
 * @param options Native stream and output settings.
 * @return Owned result.
 */
Result GunzipSync(Bytes input, const Options& options) {
    return RunSync<Streams::Gunzip>(input, options);
}

/**
 * @brief Build the format-specific stream.
 * @param options Native stream settings.
 * @return Open stream.
 */
Streams::DeflateRaw CreateDeflateRaw(const Options& options) {
    return Streams::DeflateRaw(options);
}

/**
 * @brief Run the format-specific stream on the calling thread.
 * @param input Borrowed input bytes.
 * @param options Native stream and output settings.
 * @return Owned result.
 */
Result DeflateRawSync(Bytes input, const Options& options) {
    return RunSync<Streams::DeflateRaw>(input, options);
}

/**
 * @brief Build the format-specific stream.
 * @param options Native stream settings.
 * @return Open stream.
 */
Streams::InflateRaw CreateInflateRaw(const Options& options) {
    return Streams::InflateRaw(options);
}

/**
 * @brief Run the format-specific stream on the calling thread.
 * @param input Borrowed input bytes.
 * @param options Native stream and output settings.
 * @return Owned result.
 */
Result InflateRawSync(Bytes input, const Options& options) {
    return RunSync<Streams::InflateRaw>(input, options);
}

/**
 * @brief Build the format-specific stream.
 * @param options Native stream settings.
 * @return Open stream.
 */
Streams::Unzip CreateUnzip(const Options& options) {
    return Streams::Unzip(options);
}

/**
 * @brief Run the format-specific stream on the calling thread.
 * @param input Borrowed input bytes.
 * @param options Native stream and output settings.
 * @return Owned result.
 */
Result UnzipSync(Bytes input, const Options& options) {
    return RunSync<Streams::Unzip>(input, options);
}

/**
 * @brief Build the format-specific stream.
 * @param options Native stream settings.
 * @return Open stream.
 */
Streams::BrotliDecompress CreateBrotliDecompress(const BrotliOptions& options) {
    return Streams::BrotliDecompress(options);
}

/**
 * @brief Run the format-specific stream on the calling thread.
 * @param input Borrowed input bytes.
 * @param options Native stream and output settings.
 * @return Owned result.
 */
Result BrotliDecompressSync(Bytes input, const BrotliOptions& options) {
    return RunSync<Streams::BrotliDecompress>(input, options);
}

/**
 * @brief Build the format-specific stream.
 * @param options Native stream settings.
 * @return Open stream.
 */
Streams::BrotliCompress CreateBrotliCompress(const BrotliOptions& options) {
    return Streams::BrotliCompress(options);
}

/**
 * @brief Run the format-specific stream on the calling thread.
 * @param input Borrowed input bytes.
 * @param options Native stream and output settings.
 * @return Owned result.
 */
Result BrotliCompressSync(Bytes input, const BrotliOptions& options) {
    return RunSync<Streams::BrotliCompress>(input, options);
}

/**
 * @brief Build the format-specific stream.
 * @param options Native stream settings.
 * @return Open stream.
 */
Streams::ZstdCompress CreateZstdCompress(const ZstdOptions& options) {
    return Streams::ZstdCompress(options);
}

/**
 * @brief Run the format-specific stream on the calling thread.
 * @param input Borrowed input bytes.
 * @param options Native stream and output settings.
 * @return Owned result.
 */
Result ZstdCompressSync(Bytes input, const ZstdOptions& options) {
    return RunSync<Streams::ZstdCompress>(input, options);
}

/**
 * @brief Build the format-specific stream.
 * @param options Native stream settings.
 * @return Open stream.
 */
Streams::ZstdDecompress CreateZstdDecompress(const ZstdOptions& options) {
    return Streams::ZstdDecompress(options);
}

/**
 * @brief Run the format-specific stream on the calling thread.
 * @param input Borrowed input bytes.
 * @param options Native stream and output settings.
 * @return Owned result.
 */
Result ZstdDecompressSync(Bytes input, const ZstdOptions& options) {
    return RunSync<Streams::ZstdDecompress>(input, options);
}

/**
 * @brief Map a numeric status to its constant name.
 * @param status Native zlib status.
 * @return The static name or an empty view.
 */
std::string_view Codes::Name(int status) noexcept {
    if (status < Constants::kZVersionError || status > Constants::kZNeedDict) {
        return {};
    }
    return kStatusNames[static_cast<std::size_t>(status - Constants::kZVersionError)];
}

/**
 * @brief Map a symbolic status name to its numeric status.
 * @param name Borrowed input name.
 * @param status Output status assigned only on success.
 * @return True when the name was recognized.
 */
bool Codes::Value(std::string_view name, int& status) noexcept {
    // Only nine entries were exported by node:zlib, so a linear lookup is sufficient.
    for (int candidate = Constants::kZVersionError; candidate <= Constants::kZNeedDict;
         ++candidate) {
        if (Name(candidate) == name) {
            status = candidate;
            return true;
        }
    }
    return false;
}

#if defined(XOS_ZLIB_HAS_ASYNC)

/**
 * @brief Run the format-specific stream on the worker pool.
 * @param context Worker pool and reply loop.
 * @param input Bytes copied for background processing.
 * @param callback Completion consumed by the reply.
 * @param options Settings copied during submission.
 * @return Worker ticket or scheduling error.
 */
Submission
Deflate(const AsyncContext& context, Bytes input, Completion&& callback, const Options& options) {
    return RunAsync<Streams::Deflate>(context, input, std::move(callback), options);
}

/**
 * @brief Run the format-specific stream on the worker pool.
 * @param context Worker pool and reply loop.
 * @param input Bytes copied for background processing.
 * @param callback Completion consumed by the reply.
 * @param options Settings copied during submission.
 * @return Worker ticket or scheduling error.
 */
Submission
Inflate(const AsyncContext& context, Bytes input, Completion&& callback, const Options& options) {
    return RunAsync<Streams::Inflate>(context, input, std::move(callback), options);
}

/**
 * @brief Run the format-specific stream on the worker pool.
 * @param context Worker pool and reply loop.
 * @param input Bytes copied for background processing.
 * @param callback Completion consumed by the reply.
 * @param options Settings copied during submission.
 * @return Worker ticket or scheduling error.
 */
Submission
Gzip(const AsyncContext& context, Bytes input, Completion&& callback, const Options& options) {
    return RunAsync<Streams::Gzip>(context, input, std::move(callback), options);
}

/**
 * @brief Run the format-specific stream on the worker pool.
 * @param context Worker pool and reply loop.
 * @param input Bytes copied for background processing.
 * @param callback Completion consumed by the reply.
 * @param options Settings copied during submission.
 * @return Worker ticket or scheduling error.
 */
Submission
Gunzip(const AsyncContext& context, Bytes input, Completion&& callback, const Options& options) {
    return RunAsync<Streams::Gunzip>(context, input, std::move(callback), options);
}

/**
 * @brief Run the format-specific stream on the worker pool.
 * @param context Worker pool and reply loop.
 * @param input Bytes copied for background processing.
 * @param callback Completion consumed by the reply.
 * @param options Settings copied during submission.
 * @return Worker ticket or scheduling error.
 */
Submission DeflateRaw(
    const AsyncContext& context,
    Bytes               input,
    Completion&&        callback,
    const Options&      options) {
    return RunAsync<Streams::DeflateRaw>(context, input, std::move(callback), options);
}

/**
 * @brief Run the format-specific stream on the worker pool.
 * @param context Worker pool and reply loop.
 * @param input Bytes copied for background processing.
 * @param callback Completion consumed by the reply.
 * @param options Settings copied during submission.
 * @return Worker ticket or scheduling error.
 */
Submission InflateRaw(
    const AsyncContext& context,
    Bytes               input,
    Completion&&        callback,
    const Options&      options) {
    return RunAsync<Streams::InflateRaw>(context, input, std::move(callback), options);
}

/**
 * @brief Run the format-specific stream on the worker pool.
 * @param context Worker pool and reply loop.
 * @param input Bytes copied for background processing.
 * @param callback Completion consumed by the reply.
 * @param options Settings copied during submission.
 * @return Worker ticket or scheduling error.
 */
Submission
Unzip(const AsyncContext& context, Bytes input, Completion&& callback, const Options& options) {
    return RunAsync<Streams::Unzip>(context, input, std::move(callback), options);
}

/**
 * @brief Run the format-specific stream on the worker pool.
 * @param context Worker pool and reply loop.
 * @param input Bytes copied for background processing.
 * @param callback Completion consumed by the reply.
 * @param options Settings copied during submission.
 * @return Worker ticket or scheduling error.
 */
Submission BrotliDecompress(
    const AsyncContext&  context,
    Bytes                input,
    Completion&&         callback,
    const BrotliOptions& options) {
    return RunAsync<Streams::BrotliDecompress>(context, input, std::move(callback), options);
}

/**
 * @brief Run the format-specific stream on the worker pool.
 * @param context Worker pool and reply loop.
 * @param input Bytes copied for background processing.
 * @param callback Completion consumed by the reply.
 * @param options Settings copied during submission.
 * @return Worker ticket or scheduling error.
 */
Submission BrotliCompress(
    const AsyncContext&  context,
    Bytes                input,
    Completion&&         callback,
    const BrotliOptions& options) {
    return RunAsync<Streams::BrotliCompress>(context, input, std::move(callback), options);
}

/**
 * @brief Run the format-specific stream on the worker pool.
 * @param context Worker pool and reply loop.
 * @param input Bytes copied for background processing.
 * @param callback Completion consumed by the reply.
 * @param options Settings copied during submission.
 * @return Worker ticket or scheduling error.
 */
Submission ZstdCompress(
    const AsyncContext& context,
    Bytes               input,
    Completion&&        callback,
    const ZstdOptions&  options) {
    return RunAsync<Streams::ZstdCompress>(context, input, std::move(callback), options);
}

/**
 * @brief Run the format-specific stream on the worker pool.
 * @param context Worker pool and reply loop.
 * @param input Bytes copied for background processing.
 * @param callback Completion consumed by the reply.
 * @param options Settings copied during submission.
 * @return Worker ticket or scheduling error.
 */
Submission ZstdDecompress(
    const AsyncContext& context,
    Bytes               input,
    Completion&&        callback,
    const ZstdOptions&  options) {
    return RunAsync<Streams::ZstdDecompress>(context, input, std::move(callback), options);
}

#endif  // XOS_ZLIB_HAS_ASYNC

}  // namespace XOS::Zlib
