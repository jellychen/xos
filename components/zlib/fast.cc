/**
 * @file fast.cc
 * @brief Implements speed-oriented whole-buffer compression without changing stream defaults.
 */

#include "zlib.h"

#include "message-codec.h"

#include <memory>
#include <stdexcept>

#if defined(XOS_ZLIB_HAS_LIBDEFLATE)
#include <libdeflate.h>
#endif

namespace XOS::Zlib {
namespace {

#if defined(XOS_ZLIB_HAS_LIBDEFLATE)
/**
 * @brief Compress a bounded input with the optional whole-buffer DEFLATE encoder.
 * @param input Contiguous nonempty source bytes.
 * @param format Requested DEFLATE wrapper.
 * @return Compressed data, or an empty buffer to use the streaming encoder.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
Buffer FastDeflate(Bytes input, Format format) {
    /*
     * Limit worst-case temporary storage. Larger inputs retain incremental allocation.
     */
    constexpr std::size_t kMinInput = 4096;
    constexpr std::size_t kMaxInput = 64 * 1024 * 1024;
    if (input.size() < kMinInput || input.size() > kMaxInput) {
        return {};
    }
    std::unique_ptr<libdeflate_compressor, decltype(&libdeflate_free_compressor)> encoder(
        libdeflate_alloc_compressor(Constants::kZBestSpeed), libdeflate_free_compressor);
    if (!encoder) {
        return {};
    }
    auto bound  = libdeflate_deflate_compress_bound;
    auto encode = libdeflate_deflate_compress;
    if (format == Format::GZIP) {
        bound  = libdeflate_gzip_compress_bound;
        encode = libdeflate_gzip_compress;
    } else if (format == Format::ZLIB) {
        bound  = libdeflate_zlib_compress_bound;
        encode = libdeflate_zlib_compress;
    }

    Buffer     output(bound(encoder.get(), input.size()));
    const auto size =
        encode(encoder.get(), input.data(), input.size(), output.data(), output.size());
    output.resize(size);

    /*
     * Release excess capacity for highly compressible payloads.
     */
    if (output.capacity() > 4096 && size < output.capacity() / 2) {
        output.shrink_to_fit();
    }
    return output;
}
#endif

}  // namespace

/**
 * @brief Choose fast settings for the requested wire format.
 * @param input Contiguous bytes borrowed for the call.
 * @param format Output format.
 * @return Owned compressed bytes.
 * @throws std::invalid_argument If the format is unknown.
 * @throws Error If the codec fails or is unavailable.
 * @throws std::bad_alloc If allocation fails.
 */
Buffer CompressFast(Bytes input, Format format) {
    switch (format) {
    case Format::LZ4:
    case Format::LZ4_BLOCK:
    case Format::SNAPPY:
    case Format::LZF:         return Detail::RequireMessageCodec(format).encode_(input, true);
    case Format::GZIP:
    case Format::ZLIB:
    case Format::DEFLATE_RAW: {
        if (GetFormatSupport(format) == SystemSupport::UNSUPPORTED) {
            throw Error(0, "unsupported", "DEFLATE format is disabled");
        }
#if defined(XOS_ZLIB_HAS_LIBDEFLATE)
        auto encoded = FastDeflate(input, format);
        if (!encoded.empty()) {
            return encoded;
        }
#endif
        Options options;
        options.level_ = Constants::kZBestSpeed;

        /*
         * A short message needs neither a 32 KiB history nor a full hash table.
         * Leave room for zlib's match lookahead inside the smaller window.
         */
        if (input.size() <= 1024) {
            options.window_bits_ = 11;
            options.mem_level_   = 3;
        }
        if (format == Format::GZIP) {
            return CreateGzip(options).End(input);
        }
        if (format == Format::ZLIB) {
            return CreateDeflate(options).End(input);
        }
        return CreateDeflateRaw(options).End(input);
    }
    case Format::BROTLI: {
        BrotliOptions options;
        options.params_[Constants::kBrotliParamQuality] = 0;
        return CreateBrotliCompress(options).End(input);
    }
    case Format::ZSTD: {
        ZstdOptions options;
        options.params_[Constants::kZstdCCompressionLevel] = 1;
        return CreateZstdCompress(options).End(input);
    }
    }
    throw std::invalid_argument("unknown compression format");
}

}  // namespace XOS::Zlib
