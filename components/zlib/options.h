/**
 * @file options.h
 * @brief Declares settings for zlib, gzip, and raw deflate.
 */

#ifndef NXR_COMPONENTS_ZLIB_OPTIONS_H
#define NXR_COMPONENTS_ZLIB_OPTIONS_H

#include "stream-options.h"
#include "types.h"

namespace XOS::Zlib {

/**
 * @brief Configures a zlib-family encoder or decoder.
 */
struct Options : StreamOptions {
    /**
     * @brief Logarithm of the window size, or the format default when absent.
     */
    std::optional<int> window_bits_;

    /**
     * @brief Compression level from -1 through 9.
     */
    int level_ = -1;

    /**
     * @brief Encoder memory level from 1 through 9.
     */
    int mem_level_ = 8;

    /**
     * @brief Native zlib compression strategy.
     */
    int strategy_ = 0;

    /**
     * @brief Preset dictionary bytes for deflate and inflate.
     */
    Buffer dictionary_;
};

}  // namespace XOS::Zlib

#endif
