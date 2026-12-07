/**
 * @file zstd-options.h
 * @brief Declares settings for Zstandard streams.
 */

#ifndef NXR_COMPONENTS_ZLIB_ZSTD_OPTIONS_H
#define NXR_COMPONENTS_ZLIB_ZSTD_OPTIONS_H

#include "stream-options.h"
#include "types.h"

#include <cstdint>
#include <map>

namespace XOS::Zlib {

/**
 * @brief Configures a Zstandard encoder or decoder.
 */
struct ZstdOptions : StreamOptions {
    /**
     * @brief Native Zstandard parameter keys and their signed values.
     */
    std::map<int, int> params_;

    /**
     * @brief Expected total uncompressed bytes for an encoder, when known.
     */
    std::optional<std::uint64_t> pledged_src_size_;

    /**
     * @brief Dictionary bytes shared with the other end of the stream.
     */
    Buffer dictionary_;
};

}  // namespace XOS::Zlib

#endif
