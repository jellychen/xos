/**
 * @file pages.cc
 * @brief Bound resident pages, walk B+ tree levels and construct a new tree in key order.
 */

#include "pages.h"

#include "../container.h"
#include "../inspection.h"

#include <algorithm>
#include <new>

namespace XOS::Strata::Detail::Metadata {

/**
 * @brief Release page storage once, including slabs reused after a rollback.
 */
Pages::~Pages() {
    for (unsigned i = 0; i < allocated_; ++i) {
        delete[] slabs_[i];
    }
    if (shared_) {
        shared_->Release(Memory());
    }
}

/**
 * @brief Configure the frame ceiling without committing memory for an empty volume.
 * @param file Borrowed exclusive descriptor.
 * @param budget Validated LOG budget in bytes.
 * @param shared Optional physical volume page budget.
 */
void Pages::Open(Container& file, Number budget, PageBudget* shared) noexcept {
    shared_   = shared;
    file_     = &file;
    capacity_ = static_cast<unsigned>((budget - reserved_bytes_) / slab_bytes_) * per_slab_;
    Clear();
}

/**
 * @brief Forget published and tentative frame bindings before recovering old roots.
 */
void Pages::Clear() noexcept {
    buckets_.fill(empty_);
    checked_.fill(0);
    count_  = 0;
    oldest_ = empty_;
}

/**
 * @brief Use the full page budget even when many hot addresses share a hash bucket.
 * @param number Absolute page number.
 * @param reserve Allocate on a miss, or return empty_ without evicting a frame.
 * @return Frame index, or empty_ when the next slab cannot be allocated.
 */
unsigned Pages::Slot(unsigned number, bool reserve) noexcept {
    /*
     * The ring closes at the hottest frame. A hit at either end needs no relinking.
     */
    auto& bucket = buckets_[number % buckets_.size()];
    auto  slot   = bucket;
    while (slot != empty_ && frames_[slot].number_ != number) {
        slot = frames_[slot].chain_;
    }
    if (slot != empty_) {
        const auto& frame = frames_[slot];
        if (frame.newer_ == oldest_) {
            return slot;
        }
        if (slot == oldest_) {
            oldest_ = frame.newer_;
            return slot;
        }
        frames_[frame.older_].newer_ = frame.newer_;
        frames_[frame.newer_].older_ = frame.older_;
    } else {
        if (!reserve) {
            return empty_;
        }
        if (count_ < capacity_ && count_ == allocated_ * per_slab_ &&
            (!shared_ || shared_->Claim(slab_bytes_))) {
            auto* slab = new (std::nothrow) Page[per_slab_];
            if (!slab) {
                if (shared_) {
                    shared_->Release(slab_bytes_);
                }
                return empty_;
            }
            slabs_[allocated_++] = slab;
        }
        if (count_ < allocated_ * per_slab_) {
            slot = count_++;
        } else if (!count_) {
            return uncached_;
        } else {
            /*
             * Detach the victim from its old bucket before reusing its ring position.
             */
            slot        = oldest_;
            auto& frame = frames_[slot];
            auto* link  = &buckets_[frame.number_ % buckets_.size()];
            while (*link != slot) {
                link = &frames_[*link].chain_;
            }
            *link         = frame.chain_;
            oldest_       = frame.newer_;
            frame.number_ = number;
            frame.chain_  = bucket;
            frame.ready_  = false;
            bucket        = slot;
            return slot;
        }
        frames_[slot] = {number, bucket, slot, slot, false};
        bucket        = slot;
        if (oldest_ == empty_) {
            oldest_ = slot;
            return slot;
        }
    }

    /*
     * Append a new or promoted frame just before the oldest entry.
     */
    auto& frame                  = frames_[slot];
    frame.older_                 = frames_[oldest_].older_;
    frame.newer_                 = oldest_;
    frames_[frame.older_].newer_ = slot;
    frames_[oldest_].older_      = slot;
    return slot;
}

/**
 * @brief Validate a disk page exactly once per residency.
 * @param run Owning physical interval.
 * @param number Absolute page number.
 * @param page Receives an unpinned node.
 * @return Storage status.
 */
int Pages::Load(const Run& run, unsigned number, const Page*& page) {
    if (number < run.first_ || number - run.first_ >= run.pages_) {
        return SQLITE_CORRUPT;
    }
    const auto slot = Slot(number);
    if (slot == empty_) {
        return SQLITE_NOMEM;
    }
    auto& frame = slot == uncached_ ? scratch_ : At(slot);
    if (slot == uncached_ || !frames_[slot].ready_) {
        const auto offset = kPageBase + Number(number) * kPageSize;
        const auto status = file_->Transfer(true, false, frame.bytes_.data(), kPageSize, offset);
        if (status != SQLITE_OK) {
            return status;
        }
        /*
         * Recompute the address-bound CRC on every physical read. For a leaf
         * validated in this open session, avoid repeating the ordered walk of
         * every record. All writers invalidate this slot before reuse. Branch
         * references still need the owning run's child bounds at each load.
         */
        const bool  leaf    = number < run.first_ + run.leaves_ && !frame.Level();
        auto*       checked = leaf && number < checked_.size() ? &checked_[number] : nullptr;
        const auto* data    = frame.bytes_.data();
        if (checked && *checked && *checked == Get(data, 4)) {
            if (Checksum(number, data + 4, kPageSize - 4) != *checked) {
                return SQLITE_CORRUPT;
            }
        } else {
            if (!frame.Valid(number, run)) {
                return SQLITE_CORRUPT;
            }
            if (checked) {
                *checked = static_cast<std::uint32_t>(Get(data, 4));
            }
        }
        if (slot != uncached_) {
            frames_[slot].ready_ = true;
        }
    }
    page = &frame;
    return SQLITE_OK;
}

/**
 * @brief Compare the root checksum with the durable table descriptor.
 * @param run Published table.
 * @param inspection Optional offline probe verifying even shadowed leaf and separator pages.
 * @return Storage status.
 */
int Pages::Verify(const Run& run, Inspection* inspection) {
    const Page* page = nullptr;
    if (inspection) {
        /*
         * A normal lookup may never touch older, shadowed rows. Check all
         * page checksums and local structural invariants under the same lock.
         */
        for (unsigned i = 0; i < run.pages_; ++i) {
            if (!inspection->Step()) {
                return SQLITE_INTERRUPT;
            }
            const auto result = Load(run, run.first_ + i, page);
            if (result != SQLITE_OK) {
                return result;
            }
            ++inspection->pages_;
        }
    }
    const auto status = Load(run, run.first_ + run.pages_ - 1, page);
    if (status != SQLITE_OK) {
        return status;
    }
    return Get(page->bytes_.data(), 4) == run.checksum_ ? SQLITE_OK : SQLITE_CORRUPT;
}

/**
 * @brief Reuse the last leaf for each interleaved stream of increasing node IDs.
 * @param key Requested binary key.
 * @param hint Namespace slot in the immutable run cursor.
 * @param cursor Receives the exact result, including a tombstone or proven absence.
 * @return True only for a verified answer without any additional host read.
 */
bool Pages::SeekCached(View key, std::size_t hint, Cursor& cursor) noexcept {
    const auto leaf  = cursor.leaves_[hint] - 1;
    const auto frame = Slot(leaf, false);
    if (frame == empty_ || !frames_[frame].ready_) {
        return false;
    }
    const auto& cached = At(frame);
    const auto  count  = cached.Count();
    auto        pos    = cursor.positions_[hint] + 1;
    if (pos >= count || cached.Key(pos) != key) {
        if (key < cached.Key(0) || key > cached.Key(count - 1)) {
            return false;
        }
        pos = cached.Bound(key, false);
        if (pos == count || cached.Key(pos) != key) {
            return true;
        }
    }
    cursor.page_ = leaf;
    cursor.slot_ = cursor.positions_[hint] = pos;
    cached.Copy(cursor);
    return true;
}

/**
 * @brief Seek via the last separator no greater than the requested key.
 * @param run Immutable table.
 * @param key Binary probe.
 * @param direction Exact or signed neighbor mode.
 * @param cursor Receives one copied row or EOF.
 * @return Storage status.
 */
int Pages::Seek(const Run& run, View key, int direction, Cursor& cursor) {
    /*
     * A run often has no rows in a large part of the requested path range.
     * Consecutive probes in one verified gap share the same predecessor.
     */
    if (direction == -1 && cursor.upper_size_ && key >= cursor.Key() &&
        key < View(cursor.upper_.data(), cursor.upper_size_)) {
        return SQLITE_OK;
    }
    cursor.upper_size_   = 0;
    cursor.row_.key_size = 0;
    const auto hint =
        key.empty() ? 0U : static_cast<unsigned char>(key.front()) % cursor.leaves_.size();
    if (!direction && cursor.leaves_[hint] && SeekCached(key, hint, cursor)) {
        return SQLITE_OK;
    }
    unsigned    number   = run.first_ + run.pages_ - 1;
    unsigned    checksum = run.checksum_;
    unsigned    level    = UINT32_MAX;
    const Page* page     = nullptr;
    for (;;) {
        const auto status = Load(run, number, page);
        if (status != SQLITE_OK) {
            return status;
        }
        if (Get(page->bytes_.data(), 4) != checksum ||
            (level != UINT32_MAX && level != page->Level() + 1)) {
            return SQLITE_CORRUPT;
        }
        level = page->Level();
        if (!level) {
            break;
        }
        const auto upper = page->Bound(key, true);
        if (!upper && direction <= 0) {
            return SQLITE_OK;
        }
        const auto* cell = page->At(upper ? upper - 1 : 0);
        const auto* ref  = cell + 4 + Get(cell, 2);
        number           = static_cast<unsigned>(Get(ref, 4));
        checksum         = static_cast<unsigned>(Get(ref + 4, 4));
    }

    /*
     * Leaves are contiguous. Only strict neighbors can cross a boundary.
     */
    cursor.page_  = number;
    auto position = page->Bound(key, direction == -1 || direction >= 2);
    if (direction < 0) {
        if (!position) {
            if (number == run.first_) {
                return SQLITE_OK;
            }
            const auto status = Load(run, --cursor.page_, page);
            if (status != SQLITE_OK) {
                return status;
            }
            position = page->Count();
        }
        if (direction == -1 && position < page->Count()) {
            /*
             * Only cache a neighbor in the same validated leaf. A page
             * boundary or an unusually long key only reduces the hit rate.
             */
            const auto next    = page->Key(position);
            cursor.upper_size_ = static_cast<unsigned>(std::min(next.size(), cursor.upper_.size()));
            std::memcpy(cursor.upper_.data(), next.data(), cursor.upper_size_);
        }
        --position;
    } else if (!direction) {
        cursor.leaves_[hint]    = number + 1;
        cursor.positions_[hint] = position;
        if (position == page->Count() || page->Key(position) != key) {
            return SQLITE_OK;
        }
    } else if (position == page->Count()) {
        if (++cursor.page_ >= run.first_ + run.leaves_) {
            return SQLITE_OK;
        }
        const auto status = Load(run, cursor.page_, page);
        if (status != SQLITE_OK) {
            return status;
        }
        position = 0;
    }
    cursor.slot_ = position;
    page->Copy(cursor);
    return SQLITE_OK;
}

/**
 * @brief Walk packed leaves without re-seeking any branch.
 * @param run Owning tree.
 * @param cursor Existing iterator.
 * @return Storage status.
 */
int Pages::Advance(const Run& run, Cursor& cursor) {
    cursor.upper_size_ = 0;
    const Page* page   = nullptr;
    auto        status = Load(run, cursor.page_, page);
    if (status != SQLITE_OK) {
        return status;
    }
    if (++cursor.slot_ >= page->Count()) {
        if (++cursor.page_ == run.first_ + run.leaves_) {
            cursor.row_.key_size = 0;
            return SQLITE_OK;
        }
        status = Load(run, cursor.page_, page);
        if (status != SQLITE_OK) {
            return status;
        }
        cursor.slot_ = 0;
    }
    page->Copy(cursor);
    return SQLITE_OK;
}

/**
 * @brief Start the unpublished leaf stream in disjoint storage.
 * @param first First writable page.
 * @param limit Exclusive upper page boundary.
 */
void Pages::Begin(unsigned first, unsigned limit) noexcept {
    output_ = {first};
    limit_  = limit;
    building_.Reset(0);
    parent_count_ = 0;
}

/**
 * @brief Build the first branch level without reading back just-written leaf pages.
 * @param number Absolute page address bound to the sealed leaf checksum.
 */
void Pages::RememberLeaf(unsigned number) noexcept {
    if (parent_count_ > parents_.size()) {
        return;
    }

    /*
     * Preserve the exact separator packing used by the on-disk scan.
     * Overflow invalidates the entire shortcut, never a partial level.
     */
    unsigned char bytes[8];
    Put(bytes, number, 4);
    Put(bytes + 4, output_.checksum_, 4);
    const View value(reinterpret_cast<const char*>(bytes), sizeof(bytes));
    const auto key = building_.Key(0);
    if (parent_count_ && parents_[parent_count_ - 1].Append(key, value, false)) {
        return;
    }
    if (++parent_count_ <= parents_.size()) {
        auto& parent = parents_[parent_count_ - 1];
        parent.Reset(1);
        if (!parent.Append(key, value, false)) {
            parent_count_ = static_cast<unsigned>(parents_.size()) + 1;
        }
    }
}

/**
 * @brief Append a complete node and replace any stale cache entry at this position.
 * @return Storage status.
 */
int Pages::Flush() {
    const auto number = output_.first_ + output_.pages_;
    if (number >= limit_) {
        return SQLITE_FULL;
    }
    const auto slot = Slot(number);
    if (slot == empty_) {
        return SQLITE_NOMEM;
    }
    if (slot != uncached_) {
        frames_[slot].ready_ = false;
    }
    const auto offset = kPageBase + Number(number) * kPageSize;
    output_.checksum_ = building_.Seal(number);
    if (number < checked_.size()) {
        checked_[number] = 0;
    }
    const auto status = file_->Transfer(true, true, building_.bytes_.data(), kPageSize, offset);
    if (status != SQLITE_OK) {
        return status;
    }
    if (slot != uncached_) {
        At(slot)             = building_;
        frames_[slot].ready_ = true;
    }
    ++output_.pages_;
    if (!building_.Level()) {
        RememberLeaf(number);
    }
    building_.Reset(building_.Level());
    return SQLITE_OK;
}

/**
 * @brief Pack sorted leaf or separator cells into a continuous stream.
 * @param key Binary key.
 * @param value Data or child address.
 * @param removed True for a tombstone.
 * @return Storage status.
 */
int Pages::Append(View key, View value, bool removed) {
    if (!building_.Append(key, value, removed)) {
        const int status = Flush();
        if (status != SQLITE_OK) {
            return status;
        }
        if (!building_.Append(key, value, removed)) {
            return SQLITE_TOOBIG;
        }
    }
    return SQLITE_OK;
}

/**
 * @brief Bulk-load parent pages from the first key of each lower node.
 * @param result Receives the sealed tree, empty if every key was deleted.
 * @return Storage status.
 */
int Pages::Finish(Run& result) {
    if (!building_.Count()) {
        result = {};
        return SQLITE_OK;
    }
    auto status = Flush();
    if (status != SQLITE_OK) {
        return status;
    }
    output_.leaves_ = output_.pages_;
    unsigned first = 0, level = 1;
    if (output_.leaves_ > 1 && parent_count_ <= parents_.size()) {
        /*
         * All leaves have their final addresses now. Write the complete
         * first level in order and build any remaining levels as usual.
         */
        first = output_.leaves_;
        for (unsigned i = 0; i < parent_count_; ++i) {
            building_ = parents_[i];
            status    = Flush();
            if (status != SQLITE_OK) {
                return status;
            }
        }
        ++level;
    }
    for (; output_.pages_ - first > 1; ++level) {
        const auto end = output_.pages_;
        building_.Reset(level);
        for (auto i = first; i < end; ++i) {
            const auto  number = output_.first_ + i;
            const Page* child  = nullptr;
            status             = Load(output_, number, child);
            if (status != SQLITE_OK) {
                return status;
            }
            unsigned char ref[8];
            Put(ref, number, 4);
            Put(ref + 4, Get(child->bytes_.data(), 4), 4);

            /*
             * A page split can evict the source. Flush before borrowing its key again.
             */
            const View value(reinterpret_cast<const char*>(ref), sizeof(ref));
            if (!building_.Append(child->Key(0), value, false)) {
                status = Flush();
                if (status == SQLITE_OK) {
                    status = Load(output_, number, child);
                }
                if (status != SQLITE_OK) {
                    return status;
                }
                if (!building_.Append(child->Key(0), value, false)) {
                    return SQLITE_TOOBIG;
                }
            }
        }
        first  = end;
        status = Flush();
        if (status != SQLITE_OK) {
            return status;
        }
    }
    result = output_;
    return SQLITE_OK;
}

}
