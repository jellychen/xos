/**
 * @file workspace-extents.cc
 * @brief Reusable physical extents for independent workspace host streams.
 */

#include "workspace-catalog.h"

#include "container.h"

#include <algorithm>
#include <array>
#include <cerrno>

namespace XOS::Strata::Detail {

/**
 * @brief Resolve a single logical extent, allocating it on the first write only.
 * @param id Immutable workspace identifier.
 * @param index Logical extent number.
 * @param allocate True on writes.
 * @param block One-based physical extent, or zero on a sparse lookup.
 * @return Zero or a positive errno.
 */
int WorkspaceCatalog::Resolve(Number id, Number index, bool allocate, Number& block) {
    STRATA_IO_STAGE(MAP);

    const Data key(Table::WORKSPACE_BLOCK, id, index);
    Row        row;
    if (db_.Read(key, row)) {
        if (row.Value().size() != 8 || row.Int() <= 0 || row.Int() > blocks_) {
            return EIO;
        }
        block = row.Int();
        return 0;
    }
    block = 0;
    if (!allocate || db_.error_) {
        return db_.error_;
    }

    const Data free(Table::WORKSPACE_FREE);
    const bool recycle = db_.Read(free, row, 1, free);
    if (db_.error_) {
        return db_.error_;
    }
    const auto candidate = recycle ? Field(row.Key(), 1) : blocks_ + 1;
    if (recycle && (row.Key().size() != 9 || candidate <= 0 || candidate > blocks_)) {
        return EIO;
    }
    if (candidate > kCapacity / extent_) {
        return EFBIG;
    }

    /*
     * A newly mapped tail grows with its first actual write in WS03. Reused
     * interior blocks must always lose their old WAL markers and payloads.
     * Older formats still require the full physical end on every reopen.
     */
    const Number start = (candidate - 1) * extent_;
    if (recycle || !exact_) {
        if (const auto error = ClearGap(start, start + extent_)) {
            return error;
        }
        if (!recycle) {
            unsigned char byte = 0;
            if (!db_.Check(Backing(db_).Transfer(false, true, &byte, 1, start + extent_ - 1))) {
                return db_.error_;
            }
            tail_ = start + extent_;
        }
    }
    if (recycle) {
        db_.Erase(row.Key());
    } else {
        blocks_ = candidate;
    }
    scan_id_ = scan_index_ = 0;
    db_.Put(key, Data(candidate));
    dirty_ = true;
    block  = candidate;
    return db_.error_;
}

/**
 * @brief Reset the part of a new gap that might contain uncommitted or retired bytes.
 * @param first First unused content offset.
 * @param end Exclusive end of the gap.
 * @return Zero or a sticky directory error.
 */
int WorkspaceCatalog::ClearGap(Number first, Number end) {
    auto&      host = Backing(db_);
    const auto size = host.PhysicalSize();
    if (size < 0) {
        db_.Fail(EIO);
        return db_.error_;
    }

    /*
     * Beyond the physical EOF the next positional write supplies zero-filled
     * holes. Keep offsets in the content address space across metadata stripes.
     */
    static constexpr std::array<unsigned char, 65536> zeros{};
    while (first < end && host.Position(false, first) < size) {
        const auto length = static_cast<int>(std::min<Number>(zeros.size(), end - first));
        if (!db_.Check(host.Transfer(
                false, true, const_cast<unsigned char*>(zeros.data()), length, first))) {
            return db_.error_;
        }
        first += length;
    }
    return 0;
}

/**
 * @brief Retire a stream suffix under the outer transaction before any reuse.
 * @param id Immutable workspace identifier.
 * @param first First logical block to retire, zero to remove the entire stream.
 * @return Zero or a positive errno.
 */
int WorkspaceCatalog::Recycle(Number id, Number first) {
    const Data prefix(Table::WORKSPACE_BLOCK, id);
    const Data lower(Table::WORKSPACE_BLOCK, id, first);
    Row        row;
    while (db_.Read(lower, row, 1, prefix)) {
        if (row.Key().size() != 17 || row.Value().size() != 8 || row.Int() <= 0 ||
            row.Int() > blocks_) {
            db_.Fail(EIO);
            break;
        }
        db_.Put(Data(Table::WORKSPACE_FREE, row.Int()));
        db_.Erase(row.Key());
    }
    scan_id_ = scan_index_ = 0;
    DropFreeTail(128);
    return db_.error_;
}

/**
 * @brief Remove only consecutive free extents above the last live mapping.
 * @param limit Maximum suffix length in physical extents.
 */
void WorkspaceCatalog::DropFreeTail(Number limit) {
    /*
     * Retiring a tail never truncates the physical file before the catalog
     * commit. Later allocations reinitialize even formerly uncommitted bytes.
     */
    Row row;
    while (blocks_ && limit-- > 0 && db_.Read(Data(Table::WORKSPACE_FREE, blocks_), row)) {
        db_.Erase(Data(Table::WORKSPACE_FREE, blocks_));
        --blocks_;
    }
    tail_  = std::min(tail_, blocks_ * extent_);
    dirty_ = true;
}

}
