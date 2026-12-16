/**
 * @file wal.h
 * @brief Content proof for one append-only transaction in the striped LOG volume.
 */

#ifndef STRATA_FS_METADATA_WAL_H
#define STRATA_FS_METADATA_WAL_H

#include "format.h"

namespace XOS::Strata::Detail::Metadata {

/**
 * @brief Bind a metadata commit to its newly written, immutable content range.
 * @details Disjoint transfers use ordinary ordered publication instead. Nothing
 * in this descriptor owns content bytes or requires a second payload copy.
 */
struct WalPayload {
    /**
     * @brief Marker length and absolute recovery work ceiling for a group, in bytes.
     */
    static constexpr unsigned footer_ = 48;
    static constexpr Number   limit_  = 1LL << 30;

    /**
     * @brief Logical content start and length. A negative length forces a synchronous commit.
     */
    Number start_ = 0, length_ = 0;

    /**
     * @brief CRC32C of stored bytes, including any compression or encryption overhead.
     */
    std::uint32_t checksum_ = 0;

    /**
     * @brief Extend the range or disqualify this transaction for asynchronous publication.
     * @param offset Logical content offset.
     * @param bytes Borrowed input bytes before the host write.
     * @param size Transfer length in bytes.
     */
    void Append(Number offset, const unsigned char* bytes, unsigned size) noexcept;

    /**
     * @brief Write a final marker into zero padding excluded from the legacy frame CRC.
     * @param output Exactly footer_ bytes at the end of the last aligned frame.
     * @param generation Stable root sequence identifying this WAL group.
     * @param begin First logical metadata byte of this transaction.
     * @param checksum Cumulative metadata CRC including the final frame.
     */
    void Encode(
        unsigned char* output,
        std::uint64_t  generation,
        Number         begin,
        std::uint32_t  checksum) const noexcept;
};

}

#endif
