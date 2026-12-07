/**
 * @file brotli-options.h
 * @brief Declares settings for Brotli streams.
 */

#ifndef NXR_COMPONENTS_ZLIB_BROTLI_OPTIONS_H
#define NXR_COMPONENTS_ZLIB_BROTLI_OPTIONS_H

#include "stream-options.h"

#include <cstdint>
#include <map>

namespace XOS::Zlib {

/**
 * @brief Configures a Brotli encoder or decoder.
 */
struct BrotliOptions : StreamOptions {
    /**
     * @brief Native Brotli parameter keys and their unsigned values.
     */
    std::map<int, std::uint32_t> params_;
};

}  // namespace XOS::Zlib

#endif
