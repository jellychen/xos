/**
 * @file trace-storage-write.h
 * @brief Describe a single aligned replacement in retained device storage.
 */

#ifndef NXR_RENDER_TRACER_TRACE_STORAGE_WRITE_H
#define NXR_RENDER_TRACER_TRACE_STORAGE_WRITE_H

#include <cstddef>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief A borrowed contiguous upload, relative to a binding or the whole packed buffer.
 * @details The captured scene owns the bytes until the synchronous update returns.
 */
struct TraceStorageWrite {
    /**
     * @brief Byte offset from the beginning of the target, aligned to a 32-bit word.
     */
    std::size_t offset_{};

    /**
     * @brief Replacement bytes, empty when the original data still matches.
     */
    std::span<const std::byte> data_;
};

}

#endif
