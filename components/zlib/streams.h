/**
 * @file streams.h
 * @brief Declares the format-specific compression stream types.
 */

#ifndef NXR_COMPONENTS_ZLIB_STREAMS_H
#define NXR_COMPONENTS_ZLIB_STREAMS_H

#include "zlib-base.h"

namespace XOS::Zlib::Streams {

/**
 * @brief Binds a stream to a particular codec and its options type.
 * @tparam CodecMode Wire format and direction.
 * @tparam CodecOptions Settings accepted by the codec.
 */
template <Mode CodecMode, class CodecOptions>
class Stream final : public ZlibBase {
public:

    /**
     * @brief Wire format and direction used when checking worker submissions.
     */
    static constexpr Mode kMode = CodecMode;

    /**
     * @brief Create an open stream using the selected codec.
     * @param options Codec settings copied as needed by the stream.
     * @throws std::invalid_argument If the codec settings are invalid.
     * @throws std::bad_alloc If the stream cannot be allocated.
     */
    explicit Stream(const CodecOptions& options = {}) : ZlibBase(CodecMode, options) {
    }
};

/**
 * @brief Compresses data with a zlib wrapper.
 */
using Deflate = Stream<Mode::DEFLATE, Options>;

/**
 * @brief Decompresses zlib-wrapped data.
 */
using Inflate = Stream<Mode::INFLATE, Options>;

/**
 * @brief Compresses data with a gzip wrapper.
 */
using Gzip = Stream<Mode::GZIP, Options>;

/**
 * @brief Decompresses gzip members.
 */
using Gunzip = Stream<Mode::GUNZIP, Options>;

/**
 * @brief Compresses raw DEFLATE data.
 */
using DeflateRaw = Stream<Mode::DEFLATE_RAW, Options>;

/**
 * @brief Decompresses raw DEFLATE data.
 */
using InflateRaw = Stream<Mode::INFLATE_RAW, Options>;

/**
 * @brief Detects and decompresses gzip or zlib-wrapped data.
 */
using Unzip = Stream<Mode::UNZIP, Options>;

/**
 * @brief Decompresses Brotli data.
 */
using BrotliDecompress = Stream<Mode::BROTLI_DECOMPRESS, BrotliOptions>;

/**
 * @brief Compresses Brotli data.
 */
using BrotliCompress = Stream<Mode::BROTLI_COMPRESS, BrotliOptions>;

/**
 * @brief Compresses Zstandard data.
 */
using ZstdCompress = Stream<Mode::ZSTD_COMPRESS, ZstdOptions>;

/**
 * @brief Decompresses Zstandard data.
 */
using ZstdDecompress = Stream<Mode::ZSTD_DECOMPRESS, ZstdOptions>;

}  // namespace XOS::Zlib::Streams

#endif
