/**
 * @file support-tests.cc
 * @brief Check portable operations with all, some or none of the codecs installed.
 */

#if defined(_WIN32)
// Consumers may include the Windows SDK with its min/max macros enabled.
#include <windows.h>
#endif
#include "components/zlib/zlib.h"

#include <array>

namespace {

using namespace XOS::Zlib;
using XOS::SystemSupport;

/**
 * @brief Compare a format with the codecs selected by the build.
 * @param format Format to check.
 * @return Whether the build linked this codec.
 */
bool Expected(Format format) {
    switch (format) {
#if defined(TEST_HAS_GZIP)
    case Format::GZIP: return true;
#endif
#if defined(TEST_HAS_ZLIB)
    case Format::ZLIB: return true;
#endif
#if defined(TEST_HAS_DEFLATE_RAW)
    case Format::DEFLATE_RAW: return true;
#endif
#if defined(TEST_HAS_BROTLI)
    case Format::BROTLI: return true;
#endif
#if defined(TEST_HAS_ZSTD)
    case Format::ZSTD: return true;
#endif
#if defined(TEST_HAS_LZ4)
    case Format::LZ4: return true;
#endif
#if defined(TEST_HAS_LZ4_BLOCK)
    case Format::LZ4_BLOCK: return true;
#endif
#if defined(TEST_HAS_SNAPPY)
    case Format::SNAPPY: return true;
#endif
#if defined(TEST_HAS_LZF)
    case Format::LZF: return true;
#endif
    default: return false;
    }
}

/**
 * @brief Require a typed unsupported error.
 * @tparam T Operation result type.
 * @param result Operation being checked.
 * @return Whether the operation reported unsupported.
 */
template <class T>
bool Unsupported(const CodecResult<T>& result) {
    return !result && result.GetError() == std::errc::operation_not_supported;
}

/**
 * @brief Check rejection without modifying preallocated storage.
 * @param format Missing format.
 * @return True for consistent errors from all entry points.
 */
bool CheckMissing(Format format) {
    const Buffer input{1, 2, 3};
    Buffer       output{42};
    if (!Unsupported(TryCompressFast(input, format)) || !Unsupported(TryCompress(input, format)) ||
        !Unsupported(TryDecompress(input, format)) ||
        !Unsupported(TryDecompressText(input, format)) ||
        !Unsupported(TryMeasureDecompressedSize(input, format)) ||
        !Unsupported(TryDecompressInto(input, output, format)) || output[0] != 42 ||
        EstimateDecompressedSize(input, format)) {
        return false;
    }
#if defined(XOS_ZLIB_HAS_STREAMS)
    try {
        static_cast<void>(CompressFast(input, format));
        return false;
    } catch (const Error& error) {
        if (error.Code() != "unsupported") {
            return false;
        }
    }
    try {
        static_cast<void>(Compress(input, format));
        return false;
    } catch (const Error& error) {
        return error.Code() == "unsupported";
    }
#else
    return true;
#endif
}

/**
 * @brief Check the size query and preallocated decode against a round trip.
 * @param format Available format.
 * @return True when the decoded bytes and limits match.
 */
bool CheckAvailable(Format format) {
    const Buffer input{'p', 'e', 't'};
    const auto   fast = TryCompressFast("pet", format);
    if (!fast) {
        return false;
    }
    const auto restored = TryDecompress(fast.GetValue(), format);
    if (!restored || restored.GetValue() != input) {
        return false;
    }
    const auto encoded = TryCompress("pet", format);
    if (!encoded) {
        return false;
    }
    const auto& data = encoded.GetValue();
    const auto  hint = EstimateDecompressedSize(data, format);
    const auto  size = TryMeasureDecompressedSize(data, format);
    if (!size || size.GetValue() != input.size() || (hint && *hint != input.size())) {
        return false;
    }
    Buffer     output(size.GetValue());
    const auto count   = TryDecompressInto(data, output, format);
    const auto decoded = TryDecompress(data, format);
    const auto text    = TryDecompressText(data, format);
    const auto limited = TryDecompress(data, format, 2);
    return count && count.GetValue() == input.size() && output == input && decoded &&
           decoded.GetValue() == input && text && text.GetValue() == "pet" && !limited &&
           limited.GetError() == std::errc::no_buffer_space;
}

}  // namespace

/**
 * @brief Validate every public format and the aggregate support level.
 * @return Zero on success or a distinct failure location.
 */
int main() {
    constexpr std::array kFormats{
        Format::GZIP,
        Format::ZLIB,
        Format::DEFLATE_RAW,
        Format::BROTLI,
        Format::ZSTD,
        Format::LZ4,
        Format::LZ4_BLOCK,
        Format::SNAPPY,
        Format::LZF};
    std::size_t available = 0;
    for (const auto format : kFormats) {
        if (Expected(format)) {
            if (GetFormatSupport(format) != SystemSupport::SUPPORTED || !CheckAvailable(format)) {
                return 1;
            }
            ++available;
        } else if (
            GetFormatSupport(format) != SystemSupport::UNSUPPORTED || !CheckMissing(format)) {
            return 2;
        }
    }
    auto support = available == 0 ? SystemSupport::UNSUPPORTED : SystemSupport::PARTIALLY_SUPPORTED;
#if defined(XOS_ZLIB_HAS_ASYNC)
    if (available == kFormats.size()) {
        support = SystemSupport::SUPPORTED;
    }
#endif
#if defined(XOS_ZLIB_HAS_STREAMS)
    if (Crc32("56789", Crc32("1234")) != 0xcbf43926U) {
        return 3;
    }
#endif
    return IsCurrentSystemSupported() == support ? 0 : 4;
}
