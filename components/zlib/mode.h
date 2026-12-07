/**
 * @file mode.h
 * @brief Identifies the wire format and direction of a compression stream.
 */

#ifndef NXR_COMPONENTS_ZLIB_MODE_H
#define NXR_COMPONENTS_ZLIB_MODE_H

namespace XOS::Zlib {

/**
 * @brief Codec identifiers matching the Node.js mode constants.
 */
enum class Mode {
    /**
     * @brief Compresses data with a zlib wrapper.
     */
    DEFLATE = 1,

    /**
     * @brief Decompresses zlib-wrapped data.
     */
    INFLATE = 2,

    /**
     * @brief Compresses data with a gzip wrapper.
     */
    GZIP = 3,

    /**
     * @brief Decompresses gzip members.
     */
    GUNZIP = 4,

    /**
     * @brief Compresses raw DEFLATE data.
     */
    DEFLATE_RAW = 5,

    /**
     * @brief Decompresses raw DEFLATE data.
     */
    INFLATE_RAW = 6,

    /**
     * @brief Detects and decompresses gzip or zlib-wrapped data.
     */
    UNZIP = 7,

    /**
     * @brief Decompresses Brotli data.
     */
    BROTLI_DECOMPRESS = 8,

    /**
     * @brief Compresses Brotli data.
     */
    BROTLI_COMPRESS = 9,

    /**
     * @brief Compresses Zstandard data.
     */
    ZSTD_COMPRESS = 10,

    /**
     * @brief Decompresses Zstandard data.
     */
    ZSTD_DECOMPRESS = 11,
};

}  // namespace XOS::Zlib

#endif
