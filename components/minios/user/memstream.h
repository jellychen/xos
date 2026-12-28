/**
 * @file memstream.h
 * @brief Storage and logical cursors for descriptor-free streams.
 */

#ifndef MINIOS_USER_MEMSTREAM_H
#define MINIOS_USER_MEMSTREAM_H

#include "user/file-stream.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Extra state allocated only for streams created over memory.
 */
struct MemoryStream {
    /**
     * @brief Registered handle at offset zero so the normal retirement path owns the allocation.
     */
    FILE file_{};

    /**
     * @brief Borrowed fixed array, private update array or growable result.
     */
    char* data_{};

    /**
     * @brief Bytes allocated including room for any required output terminator.
     */
    size_t capacity_{};

    /**
     * @brief End of valid data in bytes or native wide elements, excluding the appended null.
     */
    size_t length_{};

    /**
     * @brief Logical offset in the same units as length, before buffered writes.
     */
    size_t cursor_{};

    /**
     * @brief Receives the growable byte buffer at synchronization points.
     */
    char** bytes_{};

#if MINIOS_MODULE_wide_io
    /**
     * @brief Receives native wide elements without a codeset conversion.
     */
    wchar_t** wide_{};
#endif

    /**
     * @brief Receives the published prefix length. Null selects fixed capacity.
     */
    size_t* size_{};

    /**
     * @brief True only for private storage obtained for a null fmemopen argument.
     */
    bool private_{};

    /**
     * @brief Returns the stored element width in bytes.
     * @return One for byte arrays or sizeof(wchar_t) for native wide arrays.
     */
    [[nodiscard]] size_t Unit() const noexcept {
#if MINIOS_MODULE_wide_io
        return wide_ ? sizeof(wchar_t) : 1;
#else
        return 1;
#endif
    }

    /**
     * @brief Adds the fully initialized memory handle to the global flush registry.
     * @return The public stream pointer.
     */
    [[nodiscard]] FILE* Attach() noexcept;

    /**
     * @brief Transfers input without interpreting embedded null bytes.
     * @param output Destination array.
     * @param count Maximum bytes to copy.
     * @return Bytes copied, zero at the end of the readable range.
     */
    [[nodiscard]] size_t Read(char* output, size_t count) noexcept;

    /**
     * @brief Writes complete backing elements and fills any gap after a forward seek.
     * @param source Bytes from an output call or a pending flush.
     * @param count Number of bytes, always a multiple of Unit().
     * @return Bytes accepted, or zero with errno set on failure.
     */
    [[nodiscard]] size_t Write(const char* source, size_t count) noexcept;

    /**
     * @brief Calculates the position including pending output and byte pushback.
     * @return Current element position or -1 on arithmetic overflow.
     */
    [[nodiscard]] off_t Position() const noexcept;

    /**
     * @brief Seeks relative to the start, current position or high-water mark.
     * @param offset Signed displacement in backing elements.
     * @param whence One of the standard seek origins.
     * @return Zero on success or -1 without changing the cursor on error.
     */
    [[nodiscard]] int Seek(off_t offset, int whence) noexcept;

    /**
     * @brief Publishes the current prefix of a growable output stream.
     */
    void Publish() const noexcept;
};

static_assert(__builtin_offsetof(MemoryStream, file_) == 0);

}  // namespace XOS::MiniOS::Detail

#endif
