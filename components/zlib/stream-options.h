/**
 * @file stream-options.h
 * @brief Declares settings shared by all compression formats.
 */

#ifndef NXR_COMPONENTS_ZLIB_STREAM_OPTIONS_H
#define NXR_COMPONENTS_ZLIB_STREAM_OPTIONS_H

#include <cstddef>
#include <optional>

namespace XOS::Zlib {

/**
 * @brief Configures output buffering and flush behavior.
 */
struct StreamOptions {
    /**
     * @brief Native flush operation for Write, or the codec default when absent.
     */
    std::optional<int> flush_;

    /**
     * @brief Native flush operation for End, or the codec default when absent.
     */
    std::optional<int> finish_flush_;

    /**
     * @brief Intermediate output slab size in bytes, with a minimum of 64.
     */
    std::size_t chunk_size_ = 16 * 1024;

    /**
     * @brief Maximum result size in bytes for a one-shot operation.
     */
    std::size_t max_output_length_ = static_cast<std::size_t>(-1);

    /**
     * @brief Retains the closed engine alongside one-shot output when enabled.
     */
    bool info_ = false;

    /**
     * @brief Reject input left after decoding a complete stream when enabled.
     */
    bool reject_garbage_after_end_ = false;
};

}  // namespace XOS::Zlib

#endif
