/**
 * @file open-options.h
 * @brief Defines the settings accepted by native high-level open functions.
 */

#ifndef NXR_IO_OPEN_OPTIONS_H
#define NXR_IO_OPEN_OPTIONS_H

#include "file-io.h"
#include "text-options.h"

namespace XOS::IO {

/**
 * @brief Buffering, ownership, and optional text settings for Open.
 */
struct OpenOptions {
    /**
     * @brief -1 for automatic, 0 for raw binary, 1 for line buffered text, otherwise byte capacity.
     */
    std::int64_t buffering_ = -1;

    /**
     * @brief Whether to close a supplied descriptor. Opening a path always owns its descriptor.
     */
    bool close_descriptor_ = true;

    /**
     * @brief Optional descriptor opener for path-based calls.
     */
    FileOpener opener_ = nullptr;

    /**
     * @brief Policy used for text streams.
     */
    TextOptions text_{};
};

}  // namespace XOS::IO

#endif  // NXR_IO_OPEN_OPTIONS_H
