/**
 * @file pipe-buffer.h
 * @brief Variable-capacity pipe storage with a compact default page directory.
 */
#ifndef MINIOS_PROCESS_PIPE_BUFFER_H
#define MINIOS_PROCESS_PIPE_BUFFER_H

#include "kernel/frame-allocator.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Owns ring frames and an optional extended directory under the I/O serializer.
 * @details The first frame stays resident for direct hand-off. Further frames are lazy.
 */
class PipeBuffer {
public:

    static constexpr size_t kDefault = 16 * kPageSize;
    static constexpr size_t kMaximum = 1024 * 1024;
    static_assert(kMaximum / kPageSize * sizeof(uint8_t*) <= kPageSize);

    /**
     * @brief Initializes empty storage at a power-of-two byte capacity.
     * @param capacity Requested capacity in bytes.
     * @return False after releasing any incomplete allocation.
     */
    bool Initialize(size_t capacity) noexcept;

    /**
     * @brief Reserves all pages before exposing any bytes of a write.
     * @param offset First ring byte, within the logical capacity.
     * @param length Number of bytes, at most one complete ring.
     * @return False if the transaction needed more frames than were available.
     */
    bool Reserve(size_t offset, size_t length) noexcept;

    /**
     * @brief Returns the borrowed kernel alias for an already populated byte.
     * @param offset Byte position, wrapped automatically.
     * @return Pointer valid through the end of this physical page.
     */
    uint8_t* At(size_t offset) noexcept {
        offset &= capacity_ - 1;
        return Pages()[offset / kPageSize] + offset % kPageSize;
    }

    /**
     * @brief Reports the logical capacity, independent of committed pages.
     */
    size_t Capacity() const noexcept {
        return capacity_;
    }

    /**
     * @brief Transfers a prefix of another ring, exchanging frames at page boundaries.
     * @param source Another ring with readable input.
     * @param from Source offset.
     * @param to First unused destination byte.
     * @param count Bytes to transfer.
     * @param move Permit page ownership exchange for consumed source pages.
     * @return False without publishing partial results on allocation failure.
     */
    bool Transfer(PipeBuffer& source, size_t from, size_t to, size_t count, bool move) noexcept;

    /**
     * @brief Exchanges complete storage ownership, including the page directories.
     */
    void Swap(PipeBuffer& other) noexcept;

    /**
     * @brief Returns all extra data pages when the pipe drains.
     */
    void Trim() noexcept;

    /**
     * @brief Releases all payload and directory pages.
     */
    void Release() noexcept;

private:

    /**
     * @brief Borrows the selected directory. It never contains pointers into this object.
     */
    uint8_t** Pages() noexcept {
        return extended_ ? extended_ : local_;
    }

    size_t    capacity_;
    uint8_t*  local_[kDefault / kPageSize];
    uint8_t** extended_;
    unsigned  resident_;
};

}  // namespace XOS::MiniOS::Detail
#endif
