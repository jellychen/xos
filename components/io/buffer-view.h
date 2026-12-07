/**
 * @file buffer-view.h
 * @brief Pins a byte buffer while exposing its contents for in-place mutation.
 */

#ifndef NXR_IO_BUFFER_VIEW_H
#define NXR_IO_BUFFER_VIEW_H

#include "types.h"

#include <memory>
#include <span>
#include <utility>

namespace XOS::IO {

/**
 * @brief A view keeps BytesIO storage alive and prevents stream resizing until all copies are gone.
 */
class BufferView {
public:

    /**
     * @brief Return writable contents pinned by this view.
     * @return Span valid while a copy of this view exists, or empty after moving from it.
     */
    [[nodiscard]] std::span<std::byte> GetBytes() const noexcept {
        return bytes_ ? std::span<std::byte>(*bytes_) : std::span<std::byte>{};
    }

private:

    friend class BytesIO;

    /**
     * @brief Retain backing storage for a view.
     * @param bytes Shared, non-null backing storage.
     */
    explicit BufferView(std::shared_ptr<Bytes> bytes) noexcept : bytes_(std::move(bytes)) {
    }

    /**
     * @brief Keeps the storage allocation pinned.
     */
    std::shared_ptr<Bytes> bytes_;
};

}  // namespace XOS::IO

#endif  // NXR_IO_BUFFER_VIEW_H
