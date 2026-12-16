/**
 * @file record.h
 * @brief Binary composite keys and bounds-checked metadata fields.
 */

#ifndef STRATA_FS_DATABASE_RECORD_H
#define STRATA_FS_DATABASE_RECORD_H

#include "storage.h"

#include <bit>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Strata::Detail {

using ByteView = std::span<const unsigned char>;
using Number   = std::int64_t;
using Bytes    = std::vector<unsigned char>;
using View     = std::string_view;

/**
 * @brief Stable first-byte namespaces in metadata format two.
 */
enum class Table : unsigned char {
    /**
     * @brief Geometry, revision counter, snapshot boundaries and allocation state.
     */
    CONFIG = 1,

    /**
     * @brief Path and revision to immutable inode state.
     */
    REVISION = 2,

    /**
     * @brief Parent and basename to a live directory entry.
     */
    CHILD = 3,

    /**
     * @brief Live absolute paths in lexical order.
     */
    NAME = 4,

    /**
     * @brief Folded filename trigram and absolute path.
     */
    GRAM = 5,

    /**
     * @brief File revision and block slot to segment identifier.
     */
    LINK = 6,

    /**
     * @brief Segment identifier to owner count and birth revision.
     */
    SEGMENT = 7,

    /**
     * @brief Segment and bucket to leaf identifier.
     */
    LAYOUT = 8,

    /**
     * @brief Reference count, birth revision and sixteen payload identifiers.
     */
    LEAF = 9,

    /**
     * @brief Immutable payload location, fingerprint, size and references.
     */
    PAYLOAD = 10,

    /**
     * @brief Content fingerprint, size and payload identifier.
     */
    HASH = 11,

    /**
     * @brief Physical start to payload identifier.
     */
    OFFSET = 12,

    /**
     * @brief Reusable extent start to length.
     */
    FREE = 13,

    /**
     * @brief Length and start ordered for best fit.
     */
    FIT = 14,

    /**
     * @brief File birth identifier, path and revision for erasure.
     */
    IDENTITY = 15,

    /**
     * @brief A delta to its base, or a composite and ordinal to a direct source page.
     * @details Tag 16 is retired. Keep all existing on-disk tag numbers stable.
     */
    BASE = 17,

    /**
     * @brief Workspace sequence to creation time, optional label and free-form description.
     */
    SNAPSHOT = 18,

    /**
     * @brief Last observing snapshot and path to its pinned predecessor and optional difference
     * bit.
     */
    CHANGE = 19,

    /**
     * @brief Erasure path and file identity to an external key identifier awaiting retirement.
     */
    REVOKE = 20,

    /**
     * @brief Legacy checkout selector imported into the extended configuration on upgrade.
     */
    CHECKOUT = 21,

    /**
     * @brief Retired path and revision whose remaining segment links await collection.
     */
    DISCARD = 22,

    /**
     * @brief Named branch to head, fork point and source name.
     */
    BRANCH = 23,

    /**
     * @brief Active branch selector. An empty name denotes a detached rollback.
     */
    ACTIVE = 24,

    /**
     * @brief Commit id to the first and optional second parent.
     */
    PARENTS = 25,

    /**
     * @brief Removed branch names awaiting explicit compaction.
     */
    RETIRED_BRANCH = 26,

    /**
     * @brief Exclusive namespaces of the outer multi-workspace directory.
     */
    WORKSPACE        = 27,
    WORKSPACE_LENGTH = 28,
    WORKSPACE_BLOCK  = 29,
    WORKSPACE_FREE   = 30,

    /**
     * @brief One checked child root per slot, published with the parent extent transaction.
     */
    WORKSPACE_ROOT = 31,

    /**
     * @brief Branch generation and source snapshot to the immutable publication node.
     */
    PUBLICATION = 32,
};

/**
 * @brief Encode ordered fields inline, spilling only long paths to a string.
 */
class Data {
public:

    /**
     * @brief Concatenate self-delimiting paths and fixed-width big-endian numbers.
     * @param fields Fields in physical key or value order.
     */
    template <typename... Fields>
    explicit Data(const Fields&... fields) {
        (Append(fields), ...);
    }

    /**
     * @brief Borrow the bytes until this object is destroyed.
     * @return An immutable view including all zero bytes.
     */
    operator View() const noexcept {
        return long_.empty() ? View(local_, used_) : View(long_);
    }

private:

    /**
     * @brief Copy bytes to the current inline or spilled buffer.
     * @param bytes Source used only during the copy.
     */
    void Push(View bytes) {
        if (long_.empty() && bytes.size() <= sizeof(local_) - used_) {
            if (!bytes.empty()) {
                std::memcpy(local_ + used_, bytes.data(), bytes.size());
            }
            used_ += bytes.size();
        } else {
            if (long_.empty()) {
                long_.assign(local_, used_);
            }
            long_.append(bytes);
        }
    }

    /**
     * @brief Add one namespace tag.
     * @param table On-disk table number.
     */
    void Append(Table table) {
        Push(View(reinterpret_cast<const char*>(&table), 1));
    }

    /**
     * @brief Preserve unsigned byte ordering for nonnegative offsets.
     * @param number Bit pattern, including signed fingerprints.
     */
    void Append(Number number) {
        /*
         * Write most significant bytes first for index comparisons.
         */
        char bytes[8];
        for (int i = 0; i < 8; ++i) {
            bytes[i] = static_cast<char>(static_cast<std::uint64_t>(number) >> (56 - i * 8));
        }
        Push({bytes, 8});
    }

    /**
     * @brief Paths and key identifiers cannot contain zero.
     * @param text Borrowed validated string field.
     */
    void Append(View text) {
        Push(text);
        Push(View("", 1));
    }

    /**
     * @brief Short fields live in the stack frame. Larger keys use owned storage.
     */
    char        local_[160];
    std::size_t used_ = 0;
    std::string long_;
};

/**
 * @brief Decode an eight-byte field at a byte offset without unaligned loads.
 * @param bytes Serialized record.
 * @param offset Byte offset within the record.
 * @return Signed field bits, zero if out of range.
 */
inline Number Field(View bytes, std::size_t offset = 0) noexcept {
    if (offset > bytes.size() || bytes.size() - offset < 8) {
        return 0;
    }

    /*
     * Preserve the bit pattern of fingerprints on either host byte order.
     */
    std::uint64_t value = 0;
    for (unsigned char byte : bytes.substr(offset, 8)) {
        value = (value << 8) | byte;
    }
    return std::bit_cast<Number>(value);
}

/**
 * @brief Own a cursor result across nested database operations.
 */
struct Row {
    /**
     * @brief Native storage filled by a successful lookup.
     */
    StrataRecord storage_;

    /**
     * @brief Borrow the matched key.
     * @return Bytes valid until the next read into this row.
     */
    View Key() const noexcept {
        return {storage_.data + storage_.start, storage_.key_size};
    }

    /**
     * @brief Borrow the matched value.
     * @return Bytes valid until the next read into this row.
     */
    View Value() const noexcept {
        return {storage_.data + storage_.start + storage_.key_size, storage_.value_size};
    }

    /**
     * @brief Read an integer from a fixed-width value tuple.
     * @param index Zero-based integer column.
     * @return Signed integer at that position.
     */
    Number Int(std::size_t index = 0) const noexcept {
        return Field(Value(), index * 8);
    }
};

}

#endif
