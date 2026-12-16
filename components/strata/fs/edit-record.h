/**
 * @file edit-record.h
 * @brief Compact descriptors for page-local writes in a bounded memory run.
 */

#ifndef STRATA_FS_EDIT_RECORD_H
#define STRATA_FS_EDIT_RECORD_H

#include <cstdint>

namespace XOS::Strata::Detail {

/**
 * @brief One nonempty page fragment. The increasing input offset also orders overlaps.
 */
struct EditRecord {
    /**
     * @brief Logical page in the file, independent of the content arena location.
     */
    std::int64_t page_;

    /**
     * @brief Destination byte within the page, source byte in the arena, and byte count.
     */
    std::uint32_t start_, source_, count_;

    /**
     * @brief Sort by logical page, then by the original input position for overlaps.
     * @param other Fragment in the same run.
     * @return True when this fragment must be replayed first.
     */
    bool operator<(const EditRecord& other) const noexcept {
        return page_ == other.page_ ? source_ < other.source_ : page_ < other.page_;
    }
};

}

#endif
