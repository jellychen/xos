/**
 * @file operations.cc
 * @brief Implements portable compression calls with explicit error results.
 */

#include "zlib.h"

namespace XOS::Zlib {

#if defined(XOS_ZLIB_HAS_STREAMS)
namespace {

/**
 * @brief Check availability before touching input or allocating a stream.
 * @tparam Operation Callable returning owned bytes or a byte count.
 * @param format Requested codec.
 * @param operation Native operation to perform when supported.
 * @return Output or a portable error code.
 */
template <class Operation>
auto Run(Format format, Operation operation) noexcept {
    using Output = CodecResult<decltype(operation())>;
    if (GetFormatSupport(format) == SystemSupport::UNSUPPORTED) {
        return Output::Failure(std::errc::operation_not_supported);
    }
    try {
        return Output::Success(operation());
    } catch (const std::bad_alloc&) {
        return Output::Failure(std::errc::not_enough_memory);
    } catch (const std::length_error&) {
        return Output::Failure(std::errc::no_buffer_space);
    } catch (const std::invalid_argument&) {
        return Output::Failure(std::errc::invalid_argument);
    } catch (const Error&) {
        return Output::Failure(std::errc::bad_message);
    } catch (...) {
        return Output::Failure(std::errc::io_error);
    }
}

}  // namespace

/**
 * @brief Encode a complete buffer.
 * @param input Borrowed input.
 * @param format Output format.
 * @return Compressed bytes or an error.
 */
CodecResult<Buffer> TryCompress(Bytes input, Format format) noexcept {
    return Run(format, [&] { return Compress(input, format); });
}

/**
 * @brief Encode a complete buffer with speed-oriented settings.
 * @param input Borrowed bytes.
 * @param format Output format.
 * @return Compressed bytes or an error.
 */
CodecResult<Buffer> TryCompressFast(Bytes input, Format format) noexcept {
    return Run(format, [&] { return CompressFast(input, format); });
}

/**
 * @brief Decode a complete buffer.
 * @param input Compressed input.
 * @param format Input format.
 * @param maxOutputLength Output byte limit.
 * @return Decoded bytes or an error.
 */
CodecResult<Buffer>
TryDecompress(Bytes input, Format format, std::size_t maxOutputLength) noexcept {
    return Run(format, [&] { return Decompress(input, format, maxOutputLength); });
}

/**
 * @brief Decode a complete string.
 * @param input Compressed input.
 * @param format Input format.
 * @param maxOutputLength Output byte limit.
 * @return Decoded text or an error.
 */
CodecResult<std::string>
TryDecompressText(Bytes input, Format format, std::size_t maxOutputLength) noexcept {
    return Run(format, [&] { return DecompressText(input, format, maxOutputLength); });
}

/**
 * @brief Count output using bounded scratch storage.
 * @param input Compressed input.
 * @param format Input format.
 * @param maxOutputLength Output byte limit.
 * @return Decoded size or an error.
 */
CodecResult<std::size_t>
TryMeasureDecompressedSize(Bytes input, Format format, std::size_t maxOutputLength) noexcept {
    return Run(format, [&] { return MeasureDecompressedSize(input, format, maxOutputLength); });
}

/**
 * @brief Decode directly into a caller's storage.
 * @param input Compressed input.
 * @param output Writable storage.
 * @param format Input format.
 * @return Number of bytes written or an error.
 */
CodecResult<std::size_t>
TryDecompressInto(Bytes input, std::span<std::uint8_t> output, Format format) noexcept {
    return Run(format, [&] { return DecompressInto(input, output, format); });
}

#else
/**
 * @brief No decoder is available to consume a size hint.
 * @return No estimate.
 */
std::optional<std::size_t> EstimateDecompressedSize(Bytes, Format) noexcept {
    return std::nullopt;
}

/**
 * @brief Report that the target has no codec backend for TryCompress.
 * @return The unsupported error without accessing caller storage.
 */
CodecResult<Buffer> TryCompress(Bytes, Format) noexcept {
    return CodecResult<Buffer>::Failure(std::errc::operation_not_supported);
}

/**
 * @brief Reject fast compression on a target without codecs.
 * @return The unsupported error.
 */
CodecResult<Buffer> TryCompressFast(Bytes, Format) noexcept {
    return CodecResult<Buffer>::Failure(std::errc::operation_not_supported);
}

/**
 * @brief Report that the target has no codec backend for TryDecompress.
 * @return The unsupported error without accessing caller storage.
 */
CodecResult<Buffer> TryDecompress(Bytes, Format, std::size_t) noexcept {
    return CodecResult<Buffer>::Failure(std::errc::operation_not_supported);
}

/**
 * @brief Report that the target has no codec backend for TryDecompressText.
 * @return The unsupported error without accessing caller storage.
 */
CodecResult<std::string> TryDecompressText(Bytes, Format, std::size_t) noexcept {
    return CodecResult<std::string>::Failure(std::errc::operation_not_supported);
}

/**
 * @brief Report that the target has no codec backend for TryMeasureDecompressedSize.
 * @return The unsupported error without accessing caller storage.
 */
CodecResult<std::size_t> TryMeasureDecompressedSize(Bytes, Format, std::size_t) noexcept {
    return CodecResult<std::size_t>::Failure(std::errc::operation_not_supported);
}

/**
 * @brief Report that the target has no codec backend for TryDecompressInto.
 * @return The unsupported error without accessing caller storage.
 */
CodecResult<std::size_t> TryDecompressInto(Bytes, std::span<std::uint8_t>, Format) noexcept {
    return CodecResult<std::size_t>::Failure(std::errc::operation_not_supported);
}
#endif  // XOS_ZLIB_HAS_STREAMS

}  // namespace XOS::Zlib
