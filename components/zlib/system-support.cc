/**
 * @file system-support.cc
 * @brief Reports the compression capabilities linked into this library.
 */

#include "zlib.h"

#if defined(XOS_ZLIB_HAS_STREAMS)
#include "message-codec.h"
#endif

#include <array>

namespace XOS::Zlib {

/**
 * @brief Report availability across the enabled wire formats and worker pool.
 * @return Full support for all formats and workers, partial for a subset, otherwise unsupported.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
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
        available += GetFormatSupport(format) == SystemSupport::SUPPORTED;
    }
    if (available == 0) {
        return SystemSupport::UNSUPPORTED;
    }
#if defined(XOS_ZLIB_HAS_ASYNC)
    if (available == kFormats.size()) {
        return SystemSupport::SUPPORTED;
    }
#endif
    return SystemSupport::PARTIALLY_SUPPORTED;
}

/**
 * @brief Check a wire format independently of other formats sharing the same library.
 * @param format Wire format to check.
 * @return Linked encoder and decoder support.
 */
SystemSupport GetFormatSupport(Format format) noexcept {
#if defined(XOS_ZLIB_HAS_STREAMS)
    switch (format) {
#if defined(XOS_ZLIB_ENABLE_GZIP)
    case Format::GZIP: return SystemSupport::SUPPORTED;
#endif
#if defined(XOS_ZLIB_ENABLE_ZLIB)
    case Format::ZLIB: return SystemSupport::SUPPORTED;
#endif
#if defined(XOS_ZLIB_ENABLE_DEFLATE_RAW)
    case Format::DEFLATE_RAW: return SystemSupport::SUPPORTED;
#endif
#if !defined(XOS_ZLIB_NO_BROTLI)
    case Format::BROTLI: return SystemSupport::SUPPORTED;
#endif
#if !defined(XOS_ZLIB_NO_ZSTD)
    case Format::ZSTD: return SystemSupport::SUPPORTED;
#endif
    default:
        return Detail::FindMessageCodec(format) ? SystemSupport::SUPPORTED
                                                : SystemSupport::UNSUPPORTED;
    }
#else
    (void)format;
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::Zlib
