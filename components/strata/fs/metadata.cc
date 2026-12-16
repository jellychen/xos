/**
 * @file metadata.cc
 * @brief Bounded workspace namespace transactions with independent operation rollback.
 */

#include "engine.h"

#include "history.h"

#include <chrono>

namespace XOS::Strata::Detail {

/**
 * @brief Reserve logical quota and defer index operations for an empty regular file.
 * @param from Canonical source, empty for a new file.
 * @param to Canonical target, empty for removal.
 * @param mode Permission and type bits on creation, zero otherwise.
 * @return True for a handled command, including a synchronous validation error.
 */
bool Engine::StageName(const std::string& from, const std::string& to, int mode) {
    auto& run = buffered_;
    if (batch_ || options_.metadata_batch_size_ <= 1 || options_.log_wal_) {
        return false;
    }
    if (db_.error_) {
        return true;
    }
    if (from.empty() && files_ + run.added_ >= options_.max_files_) {
        db_.Fail(ENOSPC);
        return true;
    }
    if (seq_ >= kMax - 1 - static_cast<Number>(run.names_.size())) {
        db_.Fail(EOVERFLOW);
        return true;
    }

    /*
     * Keep the epoch odd while any changes are visible only through the queue.
     * Observing a name materializes the prefix without committing the group.
     */
    if (!run.metadata_) {
        if (!BeginMetadata()) {
            return true;
        }
    } else if (run.names_.empty()) {
        ++epoch_;
    }
    if (!from.empty()) {
        run.changed_.Add(from);
    }
    if (!to.empty()) {
        run.changed_.Add(to);
    }
    run.names_.push_back({from, to, mode});
    run.added_ += static_cast<int>(from.empty()) - static_cast<int>(to.empty());
    if (++run.metadata_ >= options_.metadata_batch_size_) {
        FlushMetadata();
    } else if (run.names_.size() >= 256) {
        /*
         * Limit memory even for a session configured with very large batches.
         */
        ApplyNames();
    }
    return true;
}

/**
 * @brief Apply the validated FIFO under the volume lock using normal history and index updates.
 */
void Engine::ApplyNames() {
    auto& run = buffered_;
    if (run.names_.empty() || db_.error_) {
        return;
    }

    /*
     * Clear the dependency filter before Publish calls Find recursively.
     * No other volume operation can enter until every command has run.
     */
    run.changed_.Clear();
    for (const auto& change : run.names_) {
        const auto& from = change.source_;
        const auto& to   = change.target_;
        Mutate([&] {
            if (from.empty()) {
                Publish(*this, to, {0, 0, change.mode_});
                Touch(*this, to);
            } else if (to.empty()) {
                Publish(*this, from, {});
                Touch(*this, from);
            } else {
                auto info    = Get(*this, from);
                info.source_ = info.version_;
                Publish(*this, to, info, from);
                Publish(*this, from, {});
                Touch(*this, to);
                if (Parent(to) != Parent(from)) {
                    Touch(*this, from);
                }
            }
        });
        if (db_.error_) {
            break;
        }
    }
    run.names_.clear();
    run.added_ = 0;
    if (db_.error_) {
        /*
         * A late pager failure must not leave live descriptors pointing at
         * names rolled back with the group. Reopen to recover the committed view.
         */
        run.metadata_ = 0;
        Abort();
        Disconnect();
        return;
    }
    ++epoch_;
}

/**
 * @brief Open or extend a workspace metadata transaction under the volume lock.
 * @return True if the caller can submit a namespace mutation.
 */
bool Engine::BeginMetadata() {
    ApplyNames();
    if (db_.error_) {
        return false;
    }
    auto& run = buffered_;
    if (!run.metadata_) {
        /*
         * A namespace writer may span calls. Seal the earlier pressure group
         * before the timer can encounter a private transaction.
         */
        if (db_.PendingWal()) {
            SealWal();
            if (db_.error_) {
                return false;
            }
        }
        if (options_.writeback_interval_ms_ && StartWorker() < 0) {
            return false;
        }
        if (!Begin()) {
            return false;
        }
        if (options_.writeback_interval_ms_) {
            run.metadata_deadline_ = std::chrono::steady_clock::now() +
                                     std::chrono::milliseconds(options_.writeback_interval_ms_);
            run.Notify();
        }
        return true;
    }

    /*
     * An error in the first mutation can abort the whole empty group. Later
     * operations use statement journals to keep earlier successful changes.
     */
    if (!db_.Check(db_.Mark())) {
        return false;
    }
    ++epoch_;
    return true;
}

/**
 * @brief End an isolated metadata mutation, restoring the preceding group on failure.
 * @param files Previous live file count.
 * @param bytes Previous logical size.
 * @param differences Previous visible difference count.
 */
void Engine::EndMetadata(Number files, Number bytes, Number differences) {
    auto& count = buffered_.metadata_;
    if (count && !db_.Check(db_.Unmark(!db_.error_))) {
        count = 0;
        Disconnect();
        ++epoch_;
        return;
    }
    if (db_.error_) {
        if (!count) {
            Abort();
            return;
        }

        /*
         * Namespace groups do not allocate extents. A savepoint restores the
         * B-tree and these counters restore the corresponding in-memory state.
         */
#ifndef STRATA_NO_CACHE
        heads_.Clear();
        read_cache_.Clear();
#endif
        files_       = files;
        bytes_       = bytes;
        differences_ = differences;
        comparisons_.clear();
        ++epoch_;
        return;
    }

    /*
     * Publish an even epoch only when every name, ancestor and search key is
     * consistent. The pager remains private to this volume until the group ends.
     */
    ++count;
    ++epoch_;
    if (count >= options_.metadata_batch_size_) {
        FlushMetadata();
    }
}

/**
 * @brief Finish an outstanding namespace group before a durability boundary.
 */
void Engine::FlushMetadata() {
    ApplyNames();
    if (!buffered_.metadata_ || db_.error_) {
        return;
    }
    buffered_.metadata_ = 0;
    ++epoch_;
    Finish();
    if (db_.error_ && db_.IsOpen()) {
        /*
         * Prior callers may already own descriptors in this group. Never reuse
         * them against a rolled-back namespace after a late commit failure.
         */
        Disconnect();
    }
}

}
