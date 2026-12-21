/**
 * @file writer.h
 * @brief XDR reply construction with bounded, zero-padded opaque fields.
 */

#ifndef MINIOS_USER_NFS_WRITER_H
#define MINIOS_USER_NFS_WRITER_H

#include "user/include/string.h"

#include <stdint.h>

namespace XOS::MiniOS::User::Nfs {

/**
 * @brief Serializes one accepted or denied RPC into reusable storage.
 */
class Writer {
public:

    /**
     * @brief Starts a new reply without retaining data from a former request.
     */
    Writer(uint8_t* data, unsigned capacity) noexcept : data_(data), capacity_(capacity) {
    }

    /**
     * @brief Emits one network-order integer.
     */
    void Word(uint32_t value) noexcept {
        const auto wire = __builtin_bswap32(value);
        Bytes(&wire, 4);
    }

    /**
     * @brief Encodes an unsigned hyper integer, high word first.
     */
    void Wide(uint64_t value) noexcept {
        Word(value >> 32);
        Word(value);
    }

    /**
     * @brief Copies a fixed-length byte field with zero-filled alignment.
     */
    void Bytes(const void* bytes, unsigned length) noexcept {
        const unsigned padded = (length + 3) & ~3u;
        if (padded > capacity_ - used_ || padded < length) {
            failed_ = true;
            return;
        }
        memcpy(data_ + used_, bytes, length);
        memset(data_ + used_ + length, 0, padded - length);
        used_ += padded;
    }

    /**
     * @brief Emits a counted string without its C terminator.
     */
    void Text(const char* text) noexcept {
        const auto length = strlen(text);
        Word(length);
        Bytes(text, length);
    }

    /**
     * @brief Reports the complete wire length, or zero after overflow.
     */
    [[nodiscard]] unsigned Size() const noexcept {
        return failed_ ? 0 : used_;
    }

private:

    /**
     * @brief Caller-owned reply storage.
     */
    uint8_t* data_;

    /**
     * @brief Available record bytes excluding the TCP marker.
     */
    unsigned capacity_;

    /**
     * @brief Prefix already initialized for transmission.
     */
    unsigned used_{};

    /**
     * @brief Overflow prevents sending a partial reply.
     */
    bool failed_{};
};

}  // namespace XOS::MiniOS::User::Nfs

#endif
