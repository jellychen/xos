/**
 * @file workspace-compact.cc
 * @brief Bounded physical compaction shared by the scheduler and explicit requests.
 */

#include "workspace-catalog.h"

#include "container.h"
#include "engine.h"
#include "workspace-file.h"

#include <algorithm>
#include <array>

namespace XOS::Strata::Detail {

namespace {

#ifdef STRATA_NO_SQLITE
/**
 * @brief Admit cached reads during barriers and drain them on every exit from a slice.
 */
class CompactView {
public:

    /**
     * @brief Direct arriving readers to a short gate before copying any extent.
     * @param gate Reader gate kept exclusive until the mapping stops changing.
     * @param target Shared admission pointer checked again by readers under the gate.
     */
    CompactView(std::shared_mutex& gate, std::atomic<Container*>& target)
        : guard_(gate), target_(target) {
        target_.store(&view_, std::memory_order_release);
    }

    /**
     * @brief Close admission before retiring the borrowed stack mapping.
     */
    ~CompactView() {
        target_.store(nullptr, std::memory_order_release);
        if (!guard_.owns_lock()) {
            guard_.lock();
        }
    }

    /**
     * @brief Freeze only the native descriptor and layout for read-only transfers.
     * @param source Catalog pager whose metadata layout can grow during publication.
     */
    void Publish(const Container& source) {
        view_.logged_ = true;
        view_.host_   = source.host_;
        view_.layout_ = source.layout_;
        guard_.unlock();
    }

private:

    /**
     * @brief Hold the gate while installing and retiring the immutable read view.
     */
    std::unique_lock<std::shared_mutex> guard_;
    std::atomic<Container*>&            target_;
    Container                           view_{};
};
#endif

/**
 * @brief Copy a committed range into an unused extent without materializing a whole block.
 * @param db Directory database whose transaction will publish the replacement.
 * @param source First logical content byte of the original extent.
 * @param destination First content byte of a lower free slot.
 * @param valid Bytes below the committed high-water mark.
 * @param length Total destination length, including any required zero suffix.
 * @return True if every transferred byte reached the host interface.
 */
bool CopyExtent(Database& db, Number source, Number destination, Number valid, Number length) {
    /*
     * The streams can cross metadata stripes. Never use raw host offsets or
     * copy a partial extent's stale suffix from a previous allocation.
     */
    std::array<unsigned char, 65536> bytes;
    auto&                            host = Backing(db);
    for (Number offset = 0; offset < length;) {
        const int size = static_cast<int>(std::min<Number>(length - offset, bytes.size()));
        const int used = static_cast<int>(std::clamp<Number>(valid - offset, 0, size));
        if (used && !db.Check(host.Transfer(false, false, bytes.data(), used, source + offset))) {
            return false;
        }
        std::fill(bytes.begin() + used, bytes.begin() + size, 0);
        if (!db.Check(host.Transfer(false, true, bytes.data(), size, destination + offset))) {
            return false;
        }
        offset += size;
    }
    return true;
}

}

/**
 * @brief Visit at most 256 mappings, move one extent and retire at most 128 suffix entries.
 * @param more Set while a later slice can continue the scan or retry a busy owner.
 * @return Zero or positive errno. A failed publication requires a checked reopen.
 */
int WorkspaceCatalog::Compact(bool& more) {
    std::lock_guard lock(mutex_);
    more = false;
    if (const auto error = Ready()) {
        return error;
    }

    /*
     * Do not publish a sibling's unfinished allocation or reuse an extent
     * retired by a transaction that has not crossed its durability barrier.
     */
    if (creating_ || dirty_ || writing_) {
        more = true;
        return 0;
    }
#ifdef STRATA_NO_SQLITE
    CompactView view(view_mutex_, view_);
#endif
    Row        hole;
    const Data free(Table::WORKSPACE_FREE);
    if (!db_.Read(free, hole, 1, free)) {
        scan_id_ = scan_index_ = 0;
        return db_.error_;
    }
    const auto target = Field(hole.Key(), 1);
    if (hole.Key().size() != 9 || !hole.Value().empty() || target <= 0 || target > blocks_) {
        db_.Fail(EIO);
        return db_.error_;
    }

    /*
     * Suffix deletion itself is interruptible. A published free row remains
     * available for reuse even if shutdown arrives before the next slice.
     */
    Row row;
    more = true;
    if (!db_.Read(Data(Table::WORKSPACE_FREE, blocks_), row)) {
        const Data prefix(Table::WORKSPACE_BLOCK);
        for (int probes = 0; probes < 256; ++probes) {
            const Data after(Table::WORKSPACE_BLOCK, scan_id_, scan_index_);
            if (!db_.Read(after, row, 2, prefix)) {
                /*
                 * Reaching the end with no candidate means an inconsistent
                 * free list. Allocation and retirement always reset the cursor.
                 */
                db_.Fail(EIO);
                return db_.error_;
            }
            const auto id    = Field(row.Key(), 1);
            const auto index = Field(row.Key(), 9);
            const auto block = row.Int();
            if (row.Key().size() != 17 || row.Value().size() != 8 || id <= 0 || id > next_ ||
                index < 0 || block <= 0 || block > blocks_ || block == target) {
                db_.Fail(EIO);
                return db_.error_;
            }

            /*
             * Moving into the first free slot can only increase its successor.
             * Previously visited mappings stay below the next candidate.
             */
            if (block < target) {
                scan_id_    = id;
                scan_index_ = index;
                continue;
            }
            WorkspaceFile* stream = nullptr;
            if (const auto live = active_.find(id); live != active_.end()) {
                stream = live->second->stream_;
                if (stream->readers_.load(std::memory_order_acquire)) {
                    return 0;
                }
            }

            /*
             * Preserve the exact last extent when moving one slot towards
             * the front. Otherwise the entire new interior slot must be valid.
             */
            const auto from     = (block - 1) * extent_;
            const auto to       = (target - 1) * extent_;
            const auto valid    = std::min(extent_, tail_ - from);
            const bool exactEnd = exact_ && block == blocks_ && block == target + 1;
            if (!CopyExtent(db_, from, to, valid, exactEnd ? valid : extent_)) {
                return db_.error_;
            }
            db_.Put(row.Key(), Data(target));
            db_.Erase(hole.Key());
            db_.Put(Data(Table::WORKSPACE_FREE, block));
            if (exactEnd) {
                tail_ = to + valid;
            }
            if (stream) {
                /*
                 * The destination is byte-identical and complete. Readers can
                 * use it across both barriers, including after suffix trim.
                 */
                auto& cached = stream->cache_[index % stream->cache_.size()];
                if (!cached[0] || cached[0] == index + 1) {
                    cached = {index + 1, target};
                }
            }
            scan_id_    = id;
            scan_index_ = index;
            dirty_      = true;
            break;
        }
        if (!dirty_) {
            return db_.error_;
        }
    }

    /*
     * The old source stays readable until the new root is durable. Only then
     * can Publish truncate the suffix. Recheck the optional trim for errors.
     */
    DropFreeTail(128);
    if (db_.error_) {
        return db_.error_;
    }
#ifdef STRATA_NO_SQLITE
    view.Publish(Backing(db_));
#endif
    const auto error = Publish();
    if (error) {
        return error;
    }
    db_.Check(Backing(db_).Trim(tail_));
    more = db_.Read(free, hole, 1, free);
    if (!more) {
        scan_id_ = scan_index_ = 0;
    }
    return db_.error_;
}

/**
 * @brief Join automatic and manual directory work on the same single worker.
 * @return Next retry deadline. Busy foreground operations always get priority.
 */
std::chrono::steady_clock::time_point WorkspaceCatalog::Service() {
    using Clock = std::chrono::steady_clock;
    std::unique_lock lock(mutex_, std::try_to_lock);
    if (!lock) {
        return Clock::now() + std::chrono::milliseconds(2);
    }

    /*
     * No child mutex is acquired here. A pending reader or writer is retried
     * on a later visit. Slow host barriers cannot start a simultaneous pass.
     */
    group_.pending_.store(false, std::memory_order_release);
    if (!db_.IsOpen()) {
        return Clock::time_point::max();
    }
    if (completed_ == requested_ && Clock::now() < deadline_) {
        return deadline_;
    }
    bool       more    = false;
    const auto error   = Compact(more);
    remaining_         = more && !error;
    maintenance_error_ = error;
    if (completed_ != requested_) {
        completed_ = requested_;
        serviced_.notify_all();
    }
    const auto delay = remaining_ ? std::min(interval_, std::chrono::milliseconds(25)) : interval_;
    deadline_        = interval_.count() ? Clock::now() + delay : Clock::time_point::max();
    return deadline_;
}

}
