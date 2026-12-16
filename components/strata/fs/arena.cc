/**
 * @file arena.cc
 * @brief Best-fit content allocator. Never reuse a pre-transaction extent before commit.
 */

#include "arena.h"

#include "container.h"
#include "links.h"

#include <algorithm>

namespace XOS::Strata::Detail {
namespace {

/**
 * @brief Maintain the offset and best-fit orders in the same transaction.
 * @param engine Exclusive writer.
 * @param start Logical byte offset.
 * @param size Extent length in bytes.
 * @param insert True to publish or false to withdraw.
 */
void FreeRange(Engine& engine, Number start, Number size, bool insert) {
    auto& db = engine.db_;
    if (insert) {
        db.Put(Data(Table::FREE, start), Data(size));
        db.Put(Data(Table::FIT, size, start));
        for (auto& cursor : engine.fits_) {
            cursor.Offer(start, size);
        }
    } else {
        db.Erase(Data(Table::FREE, start));
        db.Erase(Data(Table::FIT, size, start));
    }
}

/**
 * @brief Skip already consumed holes without relaxing best-fit order.
 * @param engine Locked writer with a transaction-local hint directory.
 * @param size Minimum allocation length.
 * @param room Receives the first live extent in the requested range.
 * @return True if a fitting extent exists.
 */
bool FindFit(Engine& engine, Number size, Row& room) {
    /*
     * A fresh lower-bound seek from the same length walks an ever growing
     * prefix of LOG tombstones. Keep the exact request as the tag. A hash
     * collision just restarts the seek. The last match may still be free
     * when a larger run was preferred, so the lower bound is inclusive.
     */
    const auto slot   = size == engine.options_.flush_bytes_ ? engine.fits_.size() - 1
                                                             : size % (engine.fits_.size() - 1);
    auto&      cursor = engine.fits_[slot];
    const bool known  = cursor.request_ == size;
    if (known && cursor.length_ == kMax) {
        return false;
    }
    const Data probe =
        known ? Data(Table::FIT, cursor.length_, cursor.offset_) : Data(Table::FIT, size);
    if (!engine.db_.Read(probe, room, 1, Data(Table::FIT))) {
        if (!engine.db_.error_) {
            cursor = {size, kMax, 0};
        }
        return false;
    }
    cursor = {size, Field(room.Key(), 1), Field(room.Key(), 9)};
    return true;
}

}

/**
 * @brief Reserve one contiguous range known free before this WAL group began.
 * @param engine Locked writer about to drain a full multi-file buffer.
 * @param budget Maximum unsealed payload in bytes.
 */
void ReserveSpill(Engine& engine, Number budget) {
    auto& db         = engine.db_;
    auto& start      = engine.spill_start_;
    auto& end        = engine.spill_end_;
    engine.spilling_ = true;
    Row room;
    if (!db.PendingWal()) {
        /*
         * A fresh group can use any committed hole. Prefer the largest so
         * that all transfers of a transaction share a single CRC interval.
         */
        start = end = 0;
        if (!db.Read(Data(Table::FIT, kMax), room, -2, Data(Table::FIT))) {
            return;
        }
        const auto size   = Field(room.Key(), 1);
        const auto offset = Field(room.Key(), 9);
        if (size <= 0 || offset < 0 || offset > engine.tail_ - size) {
            db.Fail(EIO);
            return;
        }

        /*
         * Avoid splitting a spill over small holes, but fall back to normal
         * best fit if the arena exceeds live logical bytes by two budgets.
         * Compression, snapshots and sparse keys make this a heuristic.
         */
        const auto target = std::min<Number>(budget, 2 * engine.options_.writeback_bytes_);
        if (size < target) {
            engine.spilling_ = engine.tail_ - engine.bytes_ < 2 * budget;
            return;
        }
        start = offset;
        end   = offset + size;
    }
    if (start == end) {
        return;
    }

    /*
     * Recycle may have coalesced the old suffix with retired neighbors.
     * Neither neighbor is safe until publication. Take only the intersection
     * proven free in both the durable root and the current transaction.
     */
    if (!db.Read(Data(Table::FREE, start), room, -1, Data(Table::FREE))) {
        db.Fail(EIO);
        return;
    }
    const auto left = Field(room.Key(), 1);
    const auto size = room.Int();
    if (left < 0 || left > start || size <= 0 || left > engine.tail_ - size || left + size < end) {
        db.Fail(EIO);
        return;
    }
    FreeRange(engine, left, size, false);
    if (left < start) {
        FreeRange(engine, left, start - left, true);
    }
    if (end < left + size) {
        FreeRange(engine, end, left + size - end, true);
    }
}

/**
 * @brief Drain adjacent payloads before a disjoint extent or a metadata commit.
 * @param engine Current exclusive writer.
 */
void FlushContent(Engine& engine) {
    const auto run = engine.Output();
    if (!run.empty() && !engine.db_.error_) {
        engine.db_.Check(Backing(engine.db_)
                             .Transfer(
                                 false,
                                 true,
                                 const_cast<unsigned char*>(run.data()),
                                 static_cast<int>(run.size()),
                                 engine.run_start_));
#ifndef STRATA_NO_PERF
        if (current_profile) {
            current_profile->borrowed_bytes_ += engine.borrowed_.size();
        }
#endif
    }
    if (engine.run_free_) {
        FreeRange(
            engine, engine.run_start_ + static_cast<Number>(run.size()), engine.run_free_, true);
        engine.run_free_ = 0;
    }
    engine.run_.clear();
    engine.borrowed_ = {};
    engine.run_miss_ = kMax;
}

/**
 * @brief Claim a fitting extent or grow the stream and write its immutable payload.
 * @param engine Locked storage state borrowed for this operation.
 * @param bytes Borrowed page bytes.
 * @param pinned Input belongs to the current immutable write run until FlushContent.
 * @return Byte offset in the content stream.
 */
Number Allocate(Engine& engine, ByteView bytes, bool pinned) {
    STRATA_IO_STAGE(PAGE);

    auto& db   = engine.db_;
    auto  size = static_cast<Number>(bytes.size());
    if (db.error_ || size <= 0 || size > 16777244) {
        return db.Fail(EIO);
    }

    /*
     * A borrowed span may extend only within the same locked source vector.
     * Compression, deduplication gaps and scratch pages interrupt that span.
     */
    auto&      borrowed = engine.borrowed_;
    const bool split =
        borrowed.empty() ? pinned : !pinned || borrowed.data() + borrowed.size() != bytes.data();
    const auto limit =
        engine.batch_ || engine.editing_ || engine.streaming_ ? engine.options_.flush_bytes_ : 0;
    auto used = static_cast<Number>(engine.Output().size());
    if (used && (split || used + size > limit || (engine.run_free_ && size > engine.run_free_))) {
        FlushContent(engine);
        used = 0;
    }
    if (db.error_) {
        return -1;
    }

    auto append = [&] {
        if (pinned) {
            borrowed = borrowed.empty() ? bytes
                                        : ByteView(borrowed.data(), borrowed.size() + bytes.size());
        } else {
            engine.run_.insert(engine.run_.end(), bytes.begin(), bytes.end());
        }
    };

    /*
     * Consume the reserved suffix directly. Only the unused tail of a run goes
     * back into the free-space indexes, even with hundreds of small patches.
     */
    if (engine.run_free_) {
        auto offset = engine.run_start_ + used;
        engine.run_free_ -= size;
        append();
        return offset;
    }

    /*
     * Prefer a recycled extent large enough for a complete run when both a
     * small and a large hole fit. Fall back to best fit before growing the file.
     */
    Number offset = engine.tail_;
    Row    room;

    /*
     * No new free extent can appear while an append run is active. Recycle
     * adds retired ranges only after FlushContent has reset the bound.
     * A deferred transaction may have placed still-reachable extents in FIT.
     * Only a range reserved before the first frame can be reused across spills.
     */
    if (engine.spilling_ && size <= engine.spill_end_ - engine.spill_start_) {
        offset = engine.spill_start_;
        engine.spill_start_ += size;
    } else if (
        !engine.spilling_ && !db.PendingWal() && (!used || size < engine.run_miss_) &&
        FindFit(engine, size, room)) {
        if (used) {
            FlushContent(engine);
            used = 0;
        }
        auto length = Field(room.Key(), 1);
        offset      = Field(room.Key(), 9);
        if (length < limit) {
            Row larger;
            if (FindFit(engine, limit, larger)) {
                length = Field(larger.Key(), 1);
                offset = Field(larger.Key(), 9);
            }
        }
        if (offset < 0 || length < size || offset > engine.tail_ - length) {
            return db.Fail(EIO);
        }
        FreeRange(engine, offset, length, false);
        if (size < limit) {
            engine.run_free_ = length - size;
        } else if (length > size) {
            FreeRange(engine, offset + size, length - size, true);
        }
    } else {
        if (engine.spilling_ && engine.spill_start_ < engine.spill_end_) {
            engine.retired_.emplace_back(
                engine.spill_start_, engine.spill_end_ - engine.spill_start_);
            engine.spill_start_ = engine.spill_end_;
        }
        if (size > kCapacity - engine.tail_) {
            return db.Fail(ENOSPC);
        }
        if (used && engine.run_start_ + used != offset) {
            FlushContent(engine);
        }
        engine.run_miss_ =
            used && !engine.Output().empty() ? std::min(engine.run_miss_, size) : size;
        engine.tail_ += size;
    }
    if (db.error_) {
        return -1;
    }
    if (size >= limit) {
        db.Check(Backing(db).Transfer(
            false, true, const_cast<unsigned char*>(bytes.data()), static_cast<int>(size), offset));
    } else {
        if (engine.Output().empty()) {
            engine.run_start_ = offset;
        }
        append();
    }
    return offset;
}

/**
 * @brief Read a bounds-checked extent into owned storage.
 * @param engine Locked storage state borrowed for this operation.
 * @param offset Nonnegative stream offset in bytes.
 * @param length Length in bytes.
 * @return Owned bytes from the requested extent.
 */
Bytes Fetch(Engine& engine, Number offset, Number length) {
    STRATA_IO_STAGE(PAGE);

    auto& db = engine.db_;
    if (offset < 0 || length <= 0 || length > engine.options_.page_size_ + 28 ||
        offset > engine.tail_ - length) {
        db.Fail(EIO);
        return {};
    }

    /*
     * A payload is either wholly buffered or wholly written. Deduplication and
     * cold reads in the same transaction must see the pending bytes immediately.
     */
    auto       start  = engine.run_start_;
    const auto source = engine.Output();
    auto       end    = start + static_cast<Number>(source.size());
    if (!source.empty() && offset < end && offset + length > start) {
        if (offset < start || offset + length > end) {
            db.Fail(EIO);
            return {};
        }
        auto data = source.data() + (offset - start);
        return Bytes(data, data + length);
    }
    Bytes bytes(length);
    if (!db.Check(
            Backing(db).Transfer(false, false, bytes.data(), static_cast<int>(length), offset))) {
        return {};
    }
    return bytes;
}

/**
 * @brief Merge retired extents into free ranges after the final mutation of a transaction.
 * @param engine Locked storage state borrowed for this operation.
 */
void Recycle(Engine& engine) {
    auto& db = engine.db_;
    if (engine.spilling_ && engine.spill_start_ < engine.spill_end_) {
        engine.retired_.emplace_back(engine.spill_start_, engine.spill_end_ - engine.spill_start_);
    }
    std::sort(engine.retired_.begin(), engine.retired_.end());

    /*
     * Sorting retired extents permits linear adjacent merging before touching the two indexes.
     */
    for (std::size_t i = 0; i < engine.retired_.size() && !db.error_;) {
        auto [start, size] = engine.retired_[i++];
        if (start < 0 || size <= 0 || start > engine.tail_ - size) {
            db.Fail(EIO);
            break;
        }
        auto end = start + size;
        while (i < engine.retired_.size() && engine.retired_[i].first == end) {
            auto length = engine.retired_[i++].second;
            if (length <= 0 || end > engine.tail_ - length) {
                db.Fail(EIO);
                return;
            }
            end += length;
        }

        Row row;
        if (db.Read(Data(Table::FREE, start), row, -2) &&
            row.Key().starts_with(View(Data(Table::FREE)))) {
            auto left = Field(row.Key(), 1);
            if (left >= 0 && row.Int() == start - left) {
                FreeRange(engine, left, row.Int(), false);
                start = left;
            }
        }
        if (db.Read(Data(Table::FREE, end), row)) {
            if (row.Int() <= 0 || row.Int() > engine.tail_ - end) {
                db.Fail(EIO);
                return;
            }
            FreeRange(engine, end, row.Int(), false);
            end += row.Int();
        }

        /*
         * Protect the physical suffix of every recoverable prefix. A spill
         * may retire the final page without being allowed to truncate it.
         */
        if (end == engine.tail_ && !engine.spilling_) {
            engine.tail_ = start;
        } else {
            FreeRange(engine, start, end - start, true);
        }
    }

    /*
     * On ordered publication reclaim any free suffix left by a WAL group,
     * including one recovered before this process opened the volume.
     */
    if (!engine.spilling_ && (db.PendingWal() || engine.collecting_)) {
        Row last;
        if (db.Read(Data(Table::FREE, engine.tail_), last, -2, Data(Table::FREE))) {
            const auto start = Field(last.Key(), 1);
            if (start >= 0 && last.Int() == engine.tail_ - start) {
                FreeRange(engine, start, last.Int(), false);
                engine.tail_ = start;
            }
        }
    }
    engine.spilling_ = false;
    engine.retired_.clear();
}

/**
 * @brief Check whether an unfinished scan has any interior range to inspect.
 * @param engine Workspace under its exclusive lock.
 * @return True while the allocator has an unexamined hole.
 */
bool PackPending(Engine& engine) {
    if (engine.pack_.done_ && engine.pack_.revision_ == engine.seq_) {
        return false;
    }
    Row        row;
    const Data free(Table::FREE);
    return engine.db_.Read(free, row, 1, free);
}

/**
 * @brief Continue the ordered free-space scan without keeping borrowed rows across calls.
 * @param engine Exclusive workspace with all earlier WAL groups sealed.
 */
void Pack(Engine& engine) {
    /*
     * Bound unsuccessful searches too. A tiny hole in front of millions of
     * larger pages used to keep the writer locked for the entire reverse scan.
     */
    auto& db     = engine.db_;
    auto& cursor = engine.pack_;
    if (cursor.revision_ != engine.seq_) {
        cursor           = {};
        cursor.revision_ = engine.seq_;
    }
    if (cursor.done_) {
        return;
    }
    constexpr Number kBytes = 1 << 20;
    int              probes = 256;
    Row              hole, source, entry;
    Number           start = 0, capacity = 0, offset = 0, size = 0;
    auto             candidate = [&] {
        while (probes >= 2 && !db.error_) {
            --probes;
            if (!db.Read(Data(Table::FREE, cursor.hole_), hole, 1, Data(Table::FREE))) {
                cursor.done_ = true;
                return false;
            }
            start    = Field(hole.Key(), 1);
            capacity = hole.Int();
            if (start < 0 || capacity <= 0 || start > engine.tail_ - capacity) {
                db.Fail(EIO);
                return false;
            }
            if (capacity >= cursor.minimum_) {
                if (!cursor.before_) {
                    cursor.before_ = engine.tail_;

                    /*
                     * A payload only moves toward the beginning of the file.
                     * No new smaller payload can enter a previously rejected
                     * suffix until an unrelated writer invalidates this cursor.
                     */
                    for (const auto& [bound, minimum] : cursor.suffixes_) {
                        if (minimum > capacity && bound < cursor.before_) {
                            cursor.before_   = bound;
                            cursor.smallest_ = minimum;
                        }
                    }
                }
                while (probes) {
                    --probes;
                    if (!db.Read(
                            Data(Table::OFFSET, cursor.before_), source, -2, Data(Table::OFFSET)) ||
                        Field(source.Key(), 1) <= start) {
                        cursor.minimum_ = cursor.smallest_;
                        break;
                    }
                    offset = Field(source.Key(), 1);
                    if (!db.Need(Data(Table::PAYLOAD, source.Int()), entry, 40)) {
                        return false;
                    }
                    size = entry.Int(4);
                    if (entry.Int(1) != offset || size <= 0 || offset > engine.tail_ - size ||
                        offset < start + capacity) {
                        db.Fail(EIO);
                        return false;
                    }
                    if (size <= capacity) {
                        return true;
                    }

                    /*
                     * Resume strictly below a rejected source. An accepted
                     * source is kept eligible until the transaction commits.
                     */
                    cursor.before_   = offset;
                    cursor.smallest_ = std::min(cursor.smallest_, size);
                    if (!probes) {
                        return false;
                    }
                }
            }
            cursor.hole_     = start + capacity;
            cursor.before_   = 0;
            cursor.smallest_ = kMax;
        }
        return false;
    };

    /*
     * An exhausted search is read-only. Publish at most sixteen moves in
     * one COW transaction, allowing a single page larger than the budget.
     */
    if (!candidate()) {
        return;
    }
    /*
     * None of the retired sources can coalesce with a hole preceding the
     * first occupied destination. Retain that proven prefix only on commit.
     */
    const auto resume  = start + size;
    const auto minimum = cursor.minimum_;
    engine.Change([&] {
        Number moved = 0;
        for (int i = 0; i < 16; ++i) {
            if (moved && moved + size > kBytes) {
                break;
            }
            auto bytes = Fetch(engine, offset, size);
            if (db.error_ || !db.Check(Backing(db).Transfer(
                                 false, true, bytes.data(), static_cast<int>(size), start))) {
                return;
            }
            FreeRange(engine, start, capacity, false);
            if (capacity > size) {
                FreeRange(engine, start + size, capacity - size, true);
            }
            db.Put(
                Data(Table::PAYLOAD, source.Int()),
                Data(entry.Int(), start, entry.Int(2), entry.Int(3), size));
            db.Erase(source.Key());
            db.Put(Data(Table::OFFSET, start), Data(source.Int()));
            engine.retired_.emplace_back(offset, size);
            if (cursor.smallest_ != kMax && cursor.before_ < engine.tail_) {
                cursor.suffixes_[cursor.next_] = {cursor.before_, cursor.smallest_};
                cursor.next_                   = (cursor.next_ + 1) % cursor.suffixes_.size();
            }
            moved += size;
            cursor.hole_     = start + size;
            cursor.before_   = 0;
            cursor.smallest_ = kMax;
            if (moved >= kBytes || i == 15 || !candidate()) {
                break;
            }
        }
    });

    /*
     * A later source in the batch may have merged with a previously
     * inspected neighbour. Revisit everything after the first move.
     */
    if (db.error_ || !db.IsOpen()) {
        cursor = {};
        return;
    }
    cursor.hole_     = resume;
    cursor.before_   = 0;
    cursor.smallest_ = kMax;
    cursor.minimum_  = minimum;
    cursor.done_     = false;
    cursor.revision_ = engine.seq_;
}

}
