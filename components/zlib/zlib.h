/**
 * @file zlib.h
 * @brief Declares the native counterpart to the Node.js v26.4.0 zlib module.
 * @details TryCompress, TryDecompress and the Try size and buffer operations are always
 *          available. Missing formats return std::errc::operation_not_supported. Native
 *          stream constructors report the same condition through Error::Code() == "unsupported".
 *          For RPC messages use Format::SNAPPY, Format::LZ4, Format::LZ4_BLOCK or Format::LZF.
 *          These formats process one complete message per call. The transport must supply
 *          the exact block boundary. Set a decoded byte limit for incoming messages.
 *          Use CompressFast to favor encoding speed, DecompressInto to reuse caller storage,
 *          and DecompressText to produce a string directly. Use the format-specific Sync
 *          functions for codec options or the Create functions for chunked input. The
 *          asynchronous overloads deliver their result on the calling thread's run loop.
 * @code
 * auto compressed = XOS::Zlib::TryCompress("hello");
 * if (compressed) {
 *     auto text = XOS::Zlib::TryDecompressText(compressed.GetValue());
 * }
 * @endcode
 */

#ifndef NXR_COMPONENTS_ZLIB_ZLIB_H
#define NXR_COMPONENTS_ZLIB_ZLIB_H

#include "common/types/result.h"
#include "system-support.h"
#include "types.h"

#if !defined(XOS_ZLIB_PORTABLE_ONLY) && !defined(__wasi__) && \
    __has_include("components/zlib/streams.h")
#define XOS_ZLIB_HAS_STREAMS 1
#include "constants.h"
#include "error.h"
#include "result.h"
#include "streams.h"

#if !defined(XOS_ZLIB_NO_WORKERS) && __has_include("components/zlib/async-context.h")
#define XOS_ZLIB_HAS_ASYNC 1
#include "async-context.h"
#endif
#endif

#include <cstddef>
#include <exception>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace XOS::Zlib {

/**
 * @brief Result of a portable operation. Missing codecs return operation_not_supported.
 * @tparam T Output type on success.
 */
template <class T>
using CodecResult = Common::Result<T, std::errc>;

/**
 * @brief Compress bytes without throwing, including on targets without codecs.
 * @param input Borrowed bytes.
 * @param format Output format.
 * @return Compressed data or an error.
 */
[[nodiscard]] CodecResult<Buffer> TryCompress(Bytes input, Format format = Format::GZIP) noexcept;

/**
 * @brief Compress a string without throwing.
 * @param input Borrowed string bytes.
 * @param format Output format.
 * @return Compressed data or an error.
 */
[[nodiscard]] inline CodecResult<Buffer> TryCompress(
    std::string_view input,
    Format           format = Format::GZIP) noexcept {
    return TryCompress(AsBytes(input), format);
}

/**
 * @brief Prefer compression speed over output size without throwing.
 * @param input Borrowed bytes.
 * @param format Output format.
 * @return Compressed bytes or an error, including operation_not_supported.
 */
[[nodiscard]] CodecResult<Buffer> TryCompressFast(
    Bytes  input,
    Format format = Format::GZIP) noexcept;

/**
 * @brief Compress string bytes with speed-oriented settings.
 * @param input Borrowed string bytes.
 * @param format Output format.
 * @return Compressed bytes or an error.
 */
[[nodiscard]] inline CodecResult<Buffer> TryCompressFast(
    std::string_view input,
    Format           format = Format::GZIP) noexcept {
    return TryCompressFast(AsBytes(input), format);
}

/**
 * @brief Decode bytes without throwing.
 * @param input Compressed bytes.
 * @param format Input format.
 * @param maxOutputLength Maximum decoded size.
 * @return Decoded bytes or an error.
 */
[[nodiscard]] CodecResult<Buffer> TryDecompress(
    Bytes       input,
    Format      format          = Format::GZIP,
    std::size_t maxOutputLength = (std::numeric_limits<std::size_t>::max)()) noexcept;

/**
 * @brief Decode directly into a string without throwing.
 * @param input Compressed bytes.
 * @param format Input format.
 * @param maxOutputLength Maximum decoded size.
 * @return Decoded string or an error.
 */
[[nodiscard]] CodecResult<std::string> TryDecompressText(
    Bytes       input,
    Format      format          = Format::GZIP,
    std::size_t maxOutputLength = (std::numeric_limits<std::size_t>::max)()) noexcept;

/**
 * @brief Read a decoded size hint without decompressing the payload.
 * @param input Compressed bytes borrowed for the call.
 * @param format Format of the input, gzip by default.
 * @return The advertised byte count, or std::nullopt if a hint is unavailable.
 * @details For gzip, pass one complete member with no trailing bytes. Its trailer records
 *          the size modulo 4 GiB. For Zstandard, the hint comes from the first frame,
 *          when that frame advertises its size. Snappy carries a length prefix. LZ4 frames
 *          may include a content size. Raw LZ4 and LZF require MeasureDecompressedSize.
 *          The metadata is unchecked and can be
 *          incorrect or exceed an application limit. Use MeasureDecompressedSize when
 *          you need the actual output size, including for formats without size metadata.
 */
[[nodiscard]] std::optional<std::size_t> EstimateDecompressedSize(
    Bytes  input,
    Format format = Format::GZIP) noexcept;

/**
 * @brief Count decoded bytes without allocating a complete output buffer.
 * @param input Compressed bytes.
 * @param format Input format.
 * @param maxOutputLength Maximum decoded size.
 * @return Exact size or an error.
 */
[[nodiscard]] CodecResult<std::size_t> TryMeasureDecompressedSize(
    Bytes       input,
    Format      format          = Format::GZIP,
    std::size_t maxOutputLength = (std::numeric_limits<std::size_t>::max)()) noexcept;

/**
 * @brief Decode into existing storage without throwing.
 * @param input Compressed bytes.
 * @param output Destination, left unchanged when the codec is unsupported.
 * @param format Input format.
 * @return Bytes written or an error. A short buffer may contain partial output.
 */
[[nodiscard]] CodecResult<std::size_t> TryDecompressInto(
    Bytes                   input,
    std::span<std::uint8_t> output,
    Format                  format = Format::GZIP) noexcept;

#if defined(XOS_ZLIB_HAS_STREAMS)

/**
 * @brief Compress a buffer synchronously using the format's default settings.
 * @param input Bytes borrowed during the call.
 * @param format Format to produce, gzip by default.
 * @return Owned compressed bytes.
 * @throws std::invalid_argument If the format is unknown.
 * @throws Error If the codec fails.
 * @throws std::bad_alloc If codec state or output storage cannot be allocated.
 */
[[nodiscard]] Buffer Compress(Bytes input, Format format = Format::GZIP);

/**
 * @brief Compress a string synchronously, preserving its original bytes.
 * @param input String bytes borrowed during the call.
 * @param format Format to produce, gzip by default.
 * @return Owned compressed bytes.
 * @throws std::invalid_argument If the format is unknown.
 * @throws Error If the codec fails.
 * @throws std::bad_alloc If codec state or output storage cannot be allocated.
 */
[[nodiscard]] Buffer Compress(std::string_view input, Format format = Format::GZIP);

/**
 * @brief Prefer compression speed over output size for a complete buffer.
 * @details Uses DEFLATE level 1, Brotli quality 0 or Zstandard level 1. Encoded
 *          bytes may differ between backends but retain the requested wire format.
 * @param input Borrowed input bytes.
 * @param format Output format.
 * @return Compressed bytes.
 * @throws std::invalid_argument If the format is unknown.
 * @throws Error If the codec fails or is unavailable.
 * @throws std::bad_alloc If allocation fails.
 */
[[nodiscard]] Buffer CompressFast(Bytes input, Format format = Format::GZIP);

/**
 * @brief Compress a string using speed-oriented settings.
 * @param input Borrowed string bytes.
 * @param format Output format.
 * @return Compressed bytes.
 * @throws std::exception If compression or allocation fails.
 */
[[nodiscard]] inline Buffer CompressFast(std::string_view input, Format format = Format::GZIP) {
    return CompressFast(AsBytes(input), format);
}

/**
 * @brief Count the bytes a whole-buffer decode produces without storing the decoded buffer.
 * @param input Compressed bytes borrowed for the call.
 * @param format Format of the input, gzip by default.
 * @param maxOutputLength Maximum decoded size in bytes.
 * @return The number of bytes that Decompress would return for the same input.
 * @throws std::invalid_argument If the format is unknown.
 * @throws Error If the codec reports malformed input.
 * @throws std::length_error If the decoded size exceeds the limit.
 * @throws std::bad_alloc If decoder state cannot be allocated.
 */
[[nodiscard]] std::size_t MeasureDecompressedSize(
    Bytes       input,
    Format      format          = Format::GZIP,
    std::size_t maxOutputLength = (std::numeric_limits<std::size_t>::max)());

/**
 * @brief Decompress a whole buffer into preallocated storage.
 * @param input Compressed bytes borrowed for the call.
 * @param output Writable storage borrowed for the call, disjoint from input.
 * @param format Format of the input, gzip by default.
 * @return Bytes written to the start of output. The remaining bytes are untouched.
 * @throws std::invalid_argument If the format is unknown or input and output overlap.
 * @throws Error If the codec reports malformed input. Output may contain a partial result.
 * @throws std::length_error If output is too small. Output may contain a partial result.
 * @throws std::bad_alloc If decoder state cannot be allocated.
 */
[[nodiscard]] std::size_t
DecompressInto(Bytes input, std::span<std::uint8_t> output, Format format = Format::GZIP);

/**
 * @brief Decompress a whole buffer synchronously.
 * @param input Compressed bytes borrowed during the call.
 * @param format Format of the input, gzip by default.
 * @param maxOutputLength Maximum decoded size in bytes. Zero permits only an empty result.
 * @return Owned decoded bytes.
 * @throws std::invalid_argument If the format is unknown.
 * @throws Error If the codec reports malformed input.
 * @throws std::length_error If the decoded size exceeds the limit.
 * @throws std::bad_alloc If codec state or output storage cannot be allocated.
 */
[[nodiscard]] Buffer Decompress(
    Bytes       input,
    Format      format          = Format::GZIP,
    std::size_t maxOutputLength = (std::numeric_limits<std::size_t>::max)());

/**
 * @brief Decompress a whole buffer directly to a string.
 * @param input Compressed bytes borrowed during the call.
 * @param format Format of the input, gzip by default.
 * @param maxOutputLength Maximum decoded size in bytes. Zero permits only an empty result.
 * @return Owned string preserving all decoded bytes, including embedded nulls.
 * @throws std::invalid_argument If the format is unknown.
 * @throws Error If the codec reports malformed input.
 * @throws std::length_error If the decoded size exceeds the limit or string capacity.
 * @throws std::bad_alloc If codec state or output storage cannot be allocated.
 */
[[nodiscard]] std::string DecompressText(
    Bytes       input,
    Format      format          = Format::GZIP,
    std::size_t maxOutputLength = (std::numeric_limits<std::size_t>::max)());

/**
 * @brief Compresses data with a zlib wrapper.
 * @param options Codec settings copied as needed by the stream.
 * @return An open stream.
 */
[[nodiscard]] Streams::Deflate CreateDeflate(const Options& options = {});

/**
 * @brief Compresses data with a zlib wrapper.
 * @param input Bytes borrowed for the call.
 * @param options Codec and result settings.
 * @return Owned result and optional closed engine.
 * @throws std::exception If input, settings, or output size are invalid, or allocation fails.
 */
[[nodiscard]] Result DeflateSync(Bytes input, const Options& options = {});

/**
 * @brief Decompresses zlib-wrapped data.
 * @param options Codec settings copied as needed by the stream.
 * @return An open stream.
 */
[[nodiscard]] Streams::Inflate CreateInflate(const Options& options = {});

/**
 * @brief Decompresses zlib-wrapped data.
 * @param input Bytes borrowed for the call.
 * @param options Codec and result settings.
 * @return Owned result and optional closed engine.
 * @throws std::exception If input, settings, or output size are invalid, or allocation fails.
 */
[[nodiscard]] Result InflateSync(Bytes input, const Options& options = {});

/**
 * @brief Compresses data with a gzip wrapper.
 * @param options Codec settings copied as needed by the stream.
 * @return An open stream.
 */
[[nodiscard]] Streams::Gzip CreateGzip(const Options& options = {});

/**
 * @brief Compresses data with a gzip wrapper.
 * @param input Bytes borrowed for the call.
 * @param options Codec and result settings.
 * @return Owned result and optional closed engine.
 * @throws std::exception If input, settings, or output size are invalid, or allocation fails.
 */
[[nodiscard]] Result GzipSync(Bytes input, const Options& options = {});

/**
 * @brief Decompresses gzip members.
 * @param options Codec settings copied as needed by the stream.
 * @return An open stream.
 */
[[nodiscard]] Streams::Gunzip CreateGunzip(const Options& options = {});

/**
 * @brief Decompresses gzip members.
 * @param input Bytes borrowed for the call.
 * @param options Codec and result settings.
 * @return Owned result and optional closed engine.
 * @throws std::exception If input, settings, or output size are invalid, or allocation fails.
 */
[[nodiscard]] Result GunzipSync(Bytes input, const Options& options = {});

/**
 * @brief Compresses raw DEFLATE data.
 * @param options Codec settings copied as needed by the stream.
 * @return An open stream.
 */
[[nodiscard]] Streams::DeflateRaw CreateDeflateRaw(const Options& options = {});

/**
 * @brief Compresses raw DEFLATE data.
 * @param input Bytes borrowed for the call.
 * @param options Codec and result settings.
 * @return Owned result and optional closed engine.
 * @throws std::exception If input, settings, or output size are invalid, or allocation fails.
 */
[[nodiscard]] Result DeflateRawSync(Bytes input, const Options& options = {});

/**
 * @brief Decompresses raw DEFLATE data.
 * @param options Codec settings copied as needed by the stream.
 * @return An open stream.
 */
[[nodiscard]] Streams::InflateRaw CreateInflateRaw(const Options& options = {});

/**
 * @brief Decompresses raw DEFLATE data.
 * @param input Bytes borrowed for the call.
 * @param options Codec and result settings.
 * @return Owned result and optional closed engine.
 * @throws std::exception If input, settings, or output size are invalid, or allocation fails.
 */
[[nodiscard]] Result InflateRawSync(Bytes input, const Options& options = {});

/**
 * @brief Detects and decompresses gzip or zlib-wrapped data.
 * @param options Codec settings copied as needed by the stream.
 * @return An open stream.
 */
[[nodiscard]] Streams::Unzip CreateUnzip(const Options& options = {});

/**
 * @brief Detects and decompresses gzip or zlib-wrapped data.
 * @param input Bytes borrowed for the call.
 * @param options Codec and result settings.
 * @return Owned result and optional closed engine.
 * @throws std::exception If input, settings, or output size are invalid, or allocation fails.
 */
[[nodiscard]] Result UnzipSync(Bytes input, const Options& options = {});

/**
 * @brief Decompresses Brotli data.
 * @param options Codec settings copied as needed by the stream.
 * @return An open stream.
 */
[[nodiscard]] Streams::BrotliDecompress CreateBrotliDecompress(const BrotliOptions& options = {});

/**
 * @brief Decompresses Brotli data.
 * @param input Bytes borrowed for the call.
 * @param options Codec and result settings.
 * @return Owned result and optional closed engine.
 * @throws std::exception If input, settings, or output size are invalid, or allocation fails.
 */
[[nodiscard]] Result BrotliDecompressSync(Bytes input, const BrotliOptions& options = {});

/**
 * @brief Compresses Brotli data.
 * @param options Codec settings copied as needed by the stream.
 * @return An open stream.
 */
[[nodiscard]] Streams::BrotliCompress CreateBrotliCompress(const BrotliOptions& options = {});

/**
 * @brief Compresses Brotli data.
 * @param input Bytes borrowed for the call.
 * @param options Codec and result settings.
 * @return Owned result and optional closed engine.
 * @throws std::exception If input, settings, or output size are invalid, or allocation fails.
 */
[[nodiscard]] Result BrotliCompressSync(Bytes input, const BrotliOptions& options = {});

/**
 * @brief Compresses Zstandard data.
 * @param options Codec settings copied as needed by the stream.
 * @return An open stream.
 */
[[nodiscard]] Streams::ZstdCompress CreateZstdCompress(const ZstdOptions& options = {});

/**
 * @brief Compresses Zstandard data.
 * @param input Bytes borrowed for the call.
 * @param options Codec and result settings.
 * @return Owned result and optional closed engine.
 * @throws std::exception If input, settings, or output size are invalid, or allocation fails.
 */
[[nodiscard]] Result ZstdCompressSync(Bytes input, const ZstdOptions& options = {});

/**
 * @brief Decompresses Zstandard data.
 * @param options Codec settings copied as needed by the stream.
 * @return An open stream.
 */
[[nodiscard]] Streams::ZstdDecompress CreateZstdDecompress(const ZstdOptions& options = {});

/**
 * @brief Decompresses Zstandard data.
 * @param input Bytes borrowed for the call.
 * @param options Codec and result settings.
 * @return Owned result and optional closed engine.
 * @throws std::exception If input, settings, or output size are invalid, or allocation fails.
 */
[[nodiscard]] Result ZstdDecompressSync(Bytes input, const ZstdOptions& options = {});

/**
 * @brief Update a CRC-32 checksum using the IEEE polynomial.
 * @param input Bytes borrowed for the call.
 * @param value Prior CRC-32, or zero for the first chunk.
 * @return Updated checksum.
 */
[[nodiscard]] std::uint32_t Crc32(Bytes input, std::uint32_t value = 0) noexcept;

/**
 * @brief Update a CRC-32 checksum with a UTF-8 byte string.
 * @param input UTF-8 text borrowed for the call.
 * @param value Prior CRC-32, or zero for the first chunk.
 * @return Updated checksum.
 */
[[nodiscard]] std::uint32_t Crc32(std::string_view input, std::uint32_t value = 0) noexcept;

#if defined(XOS_ZLIB_HAS_ASYNC)

/**
 * @brief Receives the codec exception, or a null exception and owned output.
 */
using Completion = Common::OnceCallback<void(std::exception_ptr, Result)>;

/**
 * @brief Reports whether a one-shot operation was accepted by the task queues.
 */
using Submission = Common::Result<Common::TaskTicket, std::errc>;

/**
 * @brief Compresses data with a zlib wrapper.
 * @param context Worker pool and owner reply loop.
 * @param input Bytes copied before returning.
 * @param callback Completion invoked on the reply loop with an error or result.
 * @param options Codec and result settings copied before returning.
 * @return A worker ticket or the reason submission was rejected.
 * @throws std::bad_alloc If submission data cannot be allocated.
 */
[[nodiscard]] Submission Deflate(
    const AsyncContext& context,
    Bytes               input,
    Completion&&        callback,
    const Options&      options = {});

/**
 * @brief Decompresses zlib-wrapped data.
 * @param context Worker pool and owner reply loop.
 * @param input Bytes copied before returning.
 * @param callback Completion invoked on the reply loop with an error or result.
 * @param options Codec and result settings copied before returning.
 * @return A worker ticket or the reason submission was rejected.
 * @throws std::bad_alloc If submission data cannot be allocated.
 */
[[nodiscard]] Submission Inflate(
    const AsyncContext& context,
    Bytes               input,
    Completion&&        callback,
    const Options&      options = {});

/**
 * @brief Compresses data with a gzip wrapper.
 * @param context Worker pool and owner reply loop.
 * @param input Bytes copied before returning.
 * @param callback Completion invoked on the reply loop with an error or result.
 * @param options Codec and result settings copied before returning.
 * @return A worker ticket or the reason submission was rejected.
 * @throws std::bad_alloc If submission data cannot be allocated.
 */
[[nodiscard]] Submission
Gzip(const AsyncContext& context, Bytes input, Completion&& callback, const Options& options = {});

/**
 * @brief Decompresses gzip members.
 * @param context Worker pool and owner reply loop.
 * @param input Bytes copied before returning.
 * @param callback Completion invoked on the reply loop with an error or result.
 * @param options Codec and result settings copied before returning.
 * @return A worker ticket or the reason submission was rejected.
 * @throws std::bad_alloc If submission data cannot be allocated.
 */
[[nodiscard]] Submission Gunzip(
    const AsyncContext& context,
    Bytes               input,
    Completion&&        callback,
    const Options&      options = {});

/**
 * @brief Compresses raw DEFLATE data.
 * @param context Worker pool and owner reply loop.
 * @param input Bytes copied before returning.
 * @param callback Completion invoked on the reply loop with an error or result.
 * @param options Codec and result settings copied before returning.
 * @return A worker ticket or the reason submission was rejected.
 * @throws std::bad_alloc If submission data cannot be allocated.
 */
[[nodiscard]] Submission DeflateRaw(
    const AsyncContext& context,
    Bytes               input,
    Completion&&        callback,
    const Options&      options = {});

/**
 * @brief Decompresses raw DEFLATE data.
 * @param context Worker pool and owner reply loop.
 * @param input Bytes copied before returning.
 * @param callback Completion invoked on the reply loop with an error or result.
 * @param options Codec and result settings copied before returning.
 * @return A worker ticket or the reason submission was rejected.
 * @throws std::bad_alloc If submission data cannot be allocated.
 */
[[nodiscard]] Submission InflateRaw(
    const AsyncContext& context,
    Bytes               input,
    Completion&&        callback,
    const Options&      options = {});

/**
 * @brief Detects and decompresses gzip or zlib-wrapped data.
 * @param context Worker pool and owner reply loop.
 * @param input Bytes copied before returning.
 * @param callback Completion invoked on the reply loop with an error or result.
 * @param options Codec and result settings copied before returning.
 * @return A worker ticket or the reason submission was rejected.
 * @throws std::bad_alloc If submission data cannot be allocated.
 */
[[nodiscard]] Submission
Unzip(const AsyncContext& context, Bytes input, Completion&& callback, const Options& options = {});

/**
 * @brief Decompresses Brotli data.
 * @param context Worker pool and owner reply loop.
 * @param input Bytes copied before returning.
 * @param callback Completion invoked on the reply loop with an error or result.
 * @param options Codec and result settings copied before returning.
 * @return A worker ticket or the reason submission was rejected.
 * @throws std::bad_alloc If submission data cannot be allocated.
 */
[[nodiscard]] Submission BrotliDecompress(
    const AsyncContext&  context,
    Bytes                input,
    Completion&&         callback,
    const BrotliOptions& options = {});

/**
 * @brief Compresses Brotli data.
 * @param context Worker pool and owner reply loop.
 * @param input Bytes copied before returning.
 * @param callback Completion invoked on the reply loop with an error or result.
 * @param options Codec and result settings copied before returning.
 * @return A worker ticket or the reason submission was rejected.
 * @throws std::bad_alloc If submission data cannot be allocated.
 */
[[nodiscard]] Submission BrotliCompress(
    const AsyncContext&  context,
    Bytes                input,
    Completion&&         callback,
    const BrotliOptions& options = {});

/**
 * @brief Compresses Zstandard data.
 * @param context Worker pool and owner reply loop.
 * @param input Bytes copied before returning.
 * @param callback Completion invoked on the reply loop with an error or result.
 * @param options Codec and result settings copied before returning.
 * @return A worker ticket or the reason submission was rejected.
 * @throws std::bad_alloc If submission data cannot be allocated.
 */
[[nodiscard]] Submission ZstdCompress(
    const AsyncContext& context,
    Bytes               input,
    Completion&&        callback,
    const ZstdOptions&  options = {});

/**
 * @brief Decompresses Zstandard data.
 * @param context Worker pool and owner reply loop.
 * @param input Bytes copied before returning.
 * @param callback Completion invoked on the reply loop with an error or result.
 * @param options Codec and result settings copied before returning.
 * @return A worker ticket or the reason submission was rejected.
 * @throws std::bad_alloc If submission data cannot be allocated.
 */
[[nodiscard]] Submission ZstdDecompress(
    const AsyncContext& context,
    Bytes               input,
    Completion&&        callback,
    const ZstdOptions&  options = {});

#endif  // XOS_ZLIB_HAS_ASYNC

#endif  // XOS_ZLIB_HAS_STREAMS

}  // namespace XOS::Zlib

#endif
