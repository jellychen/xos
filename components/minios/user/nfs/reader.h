/**
 * @file reader.h
 * @brief Bounded XDR decoding for one reassembled RPC record.
 */

#ifndef MINIOS_USER_NFS_READER_H
#define MINIOS_USER_NFS_READER_H

#include "user/include/string.h"

#include <stdint.h>

namespace XOS::MiniOS::User::Nfs {

/**
 * @brief Borrows a record and latches the first decoding error.
 */
class Reader {
public:

    /**
     * @brief Restricts all reads to the bytes actually received.
     */
    Reader(const uint8_t* data, unsigned length) noexcept : data_(data), left_(length) {
    }

    /**
     * @brief Consumes a big-endian 32-bit word, returning zero after an error.
     */
    uint32_t Word() noexcept {
        if (left_ < 4) {
            failed_ = true;
            return 0;
        }
        uint32_t value;
        memcpy(&value, data_, 4);
        data_ += 4;
        left_ -= 4;
        return __builtin_bswap32(value);
    }

    /**
     * @brief Reads an unsigned hyper integer without assuming buffer alignment.
     */
    uint64_t Wide() noexcept {
        const uint64_t high = Word();
        return (high << 32) | Word();
    }

    /**
     * @brief Borrows a bounded opaque field including validation of its padding.
     * @param size Unpadded length in bytes.
     * @param maximum Protocol maximum, checked before computing padded length.
     * @return Data valid until the next RPC, or null for a malformed field.
     */
    const uint8_t* Bytes(unsigned size, unsigned maximum) noexcept {
        if (size > maximum || size > left_) {
            failed_ = true;
            return nullptr;
        }
        const unsigned padded = (size + 3) & ~3u;
        if (padded > left_) {
            failed_ = true;
            return nullptr;
        }
        const uint8_t* result = data_;
        data_ += padded;
        left_ -= padded;
        return result;
    }

    /**
     * @brief Requires an exact argument list before any requested mutation.
     */
    [[nodiscard]] bool Complete() const noexcept {
        return !failed_ && !left_;
    }

    /**
     * @brief Indicates whether the RPC envelope was well formed.
     */
    [[nodiscard]] bool Failed() const noexcept {
        return failed_;
    }

private:

    /**
     * @brief Next unread wire byte.
     */
    const uint8_t* data_;

    /**
     * @brief Bytes left in this record only.
     */
    unsigned left_;

    /**
     * @brief Sticky bounds failure.
     */
    bool failed_{};
};

}  // namespace XOS::MiniOS::User::Nfs

#endif
