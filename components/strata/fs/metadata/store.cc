/**
 * @file store.cc
 * @brief Ordered metadata queries, statement isolation and transaction lifecycle.
 */

#include "store.h"

#include "../container.h"

#include <algorithm>

namespace XOS::Strata::Detail::Metadata {

/**
 * @brief Release the file before releasing the name retained by its VFS.
 */
Store::~Store() {
    CloseLogFile(file_);
#ifndef STRATA_NO_SQLITE
    StrataReleaseFilename(name_);
#endif
}

/**
 * @brief Open only the host VFS. No SQLite connection, B-tree or pager is used.
 * @param path Absolute UTF-8 main filename.
 * @param options Session settings validated before any file creation.
 * @param fresh Receives one only for an empty host file.
 * @param file Receives the borrowed container descriptor.
 * @param stream Optional isolated stream from a workspace directory.
 * @param pages Optional aggregate page allowance for multi-workspace files.
 * @param inspection Optional borrowed offline recovery policy.
 * @return Storage status.
 */
int Store::Open(
    const char*    path,
    const Options& options,
    int&           fresh,
    sqlite3_file*& file,
    sqlite3_file*  stream,
    PageBudget*    pages,
    Inspection*    inspection) {
    const bool unsafe    = options.unsafe_no_sync_;
    const auto threshold = options.metadata_checkpoint_bytes_;
#ifndef STRATA_UNSAFE_BENCH
    if (unsafe) {
        return SQLITE_MISUSE;
    }
#endif
    if (options.log_wal_ && (unsafe || !options.workspace_ || options.writeback_bytes_ <= 0 ||
                             options.writeback_bytes_ > WalPayload::limit_)) {
        return SQLITE_MISUSE;
    }
    if (file_ || !RegisterContainer() || threshold < 0 || threshold > kLogLimit ||
        options.metadata_memory_bytes_ < Options::min_metadata_bytes_ ||
        options.metadata_memory_bytes_ > Options::max_metadata_bytes_) {
        return SQLITE_MISUSE;
    }
#ifndef STRATA_NO_SQLITE
    name_ = StrataFilename(path);
    if (!name_) {
        return SQLITE_NOMEM;
    }
    path = name_;
#endif
    inspection_      = inspection;
    const int status = OpenLogFile(path, file_, stream, !inspection_);
    if (status != SQLITE_OK) {
        return status;
    }
    file       = file_;
    unsafe_    = unsafe;
    threshold_ = threshold ? threshold : kLogLimit;
    wal_limit_ = options.log_wal_ ? options.writeback_bytes_ : 0;
    pages_.Open(*reinterpret_cast<Container*>(file_), options.metadata_memory_bytes_, pages);
    auto size = reinterpret_cast<Container*>(file_)->PhysicalSize();
    if (size < 0) {
        return SQLITE_IOERR;
    }
    if (inspection_ && !size) {
        return SQLITE_CORRUPT;
    }
    fresh = size == 0;
    if (fresh && options.packed_log_) {
        /*
         * Reserve two small metadata regions around the first MiB of
         * content. All subsequent space grows on demand.
         */
        root_.layout_.count_    = 2;
        root_.layout_.stops_[1] = Layout::unit_;
#ifdef STRATA_HAS_ZSTD
        root_.layout_.zstd_ = options.zstd_ && options.compression_ > 0;
#endif
        reinterpret_cast<Container*>(file_)->layout_ = root_.layout_;
        active_                                      = root_;
    }
    writer_ = true;
    return fresh ? SQLITE_OK : Recover(size);
}

/**
 * @brief Transition the exclusive connection from idle or read-only to the requested role.
 * @param write True for a writer.
 * @param spill Optional payload ceiling for an automatic writeback transaction.
 * @return Storage status.
 */
int Store::Begin(bool write, Number spill) noexcept {
    if (publication_error_ != SQLITE_OK) {
        return publication_error_;
    }
    if (writer_) {
        return SQLITE_MISUSE;
    }
    if (spill && (!write || unsafe_ || wal_limit_ || spill < 0 || spill > WalPayload::limit_)) {
        return SQLITE_MISUSE;
    }
    spill_limit_ = spill;
    if (write && (wal_limit_ || spill_limit_)) {
        payload_                                  = {};
        reinterpret_cast<Container*>(file_)->wal_ = &payload_;
    }
    writer_ = write;
    return SQLITE_OK;
}

/**
 * @brief Resolve an ordinary WAL append or a full synchronous publication.
 * @param commit True for publication, false to undo all pending work.
 * @param defer Allow the enabled WAL writer to defer the root barriers.
 * @param pressure Permit private checkpoints for multi-file writeback.
 * @return Storage status.
 */
int Store::End(bool commit, bool defer, bool pressure) {
    if (commit && publication_error_ != SQLITE_OK) {
        return publication_error_;
    }
    if (commit && marked_) {
        return SQLITE_MISUSE;
    }
    auto& file = *reinterpret_cast<Container*>(file_);
    file.wal_  = nullptr;
    if (commit && (tree_.head_ || checkpoint_ || staged_)) {
        const int status = Publish(defer, pressure);
        if (status != SQLITE_OK) {
            return status;
        }
        tree_.Commit();
        if (pending_) {
            active_ = root_;
        }
    } else if (!commit) {
        file.index_  = std::max(protected_end_, root_.Limit());
        file.layout_ = root_.layout_;
        if (staged_) {
            /*
             * A large transaction may have spilled several unpublished trees.
             * Reload the protected journal before discarding its temporary roots.
             */
            tree_.Clear();
            pages_.Clear();
            ResetCursors();
            active_ = root_;
            if (root_.sequence_) {
                /*
                 * The accepted prefix can extend past the stable root. Never
                 * discover a failed writer's partial tail during local undo.
                 */
                const auto status = Replay(root_.start_, 0);
                if (status != SQLITE_OK) {
                    return status;
                }
            }
        } else {
            tree_.Undo(nullptr);
        }
    }
    merge_pages_ = 0;
    staged_      = false;
    publishing_ = marked_ = checkpoint_ = writer_ = false;
    mark_                                         = nullptr;
    return SQLITE_OK;
}

/**
 * @brief Save the current undo boundary without copying the index.
 * @return Storage status.
 */
int Store::Mark() noexcept {
    if (!writer_ || marked_) {
        return SQLITE_MISUSE;
    }
    /*
     * A statement cannot spill while its undo link points into the arena.
     * Leave the same headroom as a normal LOG publication, even for long
     * paths with many search keys. Stage keeps the durable root intact.
     */
    if (tree_.used_ >= (20U << 20)) {
        const auto status = Stage(false);
        if (status != SQLITE_OK) {
            return status;
        }
    }
    mark_   = tree_.head_;
    marked_ = true;
    return SQLITE_OK;
}

/**
 * @brief Restore a failed statement without losing earlier accepted names.
 * @param keep True for successful statements.
 * @return Storage status.
 */
int Store::Unmark(bool keep) noexcept {
    if (!marked_) {
        return SQLITE_MISUSE;
    }
    if (!keep) {
        tree_.Undo(mark_);
    }
    mark_   = nullptr;
    marked_ = false;
    return SQLITE_OK;
}

/**
 * @brief Read a copied result so nested scans may reposition or mutate the index.
 * @param key Ordered probe, possibly inside the destination row.
 * @param direction Exact, inclusive, exclusive or sequential neighbor.
 * @param row Caller-owned result.
 * @param prefix Required leading bytes shared with the probe, empty for unrestricted scans.
 * @return SQLITE_OK or SQLITE_DONE.
 */
int Store::Read(View key, int direction, StrataRecord& row, View prefix) noexcept {
    /*
     * For a point lookup a tombstone terminates the search. For a range
     * lookup the closest key wins, with newer tables breaking ties.
     */
    const bool forward    = direction > 0;
    const bool sequential = direction == 3;
    if (sequential && active_.count_) {
        direction = 2;
    }
    for (;;) {
        const bool  bounded = direction == -1 && !prefix.empty() && key.starts_with(prefix);
        const auto* item    = tree_.Find(key, direction);
        View        best    = item ? item->Key() : View{};
        View        value   = item ? item->Value() : View{};
        bool        removed = item && item->removed_;
        for (unsigned i = 0; i < active_.count_; ++i) {
            if ((!direction && !best.empty()) ||
                (direction == -1 && best == key && !best.empty())) {
                break;
            }
            auto&       cursor = cursors_[i];
            const auto& run    = active_.runs_[i];
            int         status = SQLITE_OK;
            if (bounded && cursor.Excludes(prefix, key)) {
                continue;
            }
            if (sequential) {
                if (!cursor.Key().empty() && cursor.Key() == key) {
                    status = pages_.Advance(run, cursor);
                }
            } else {
                status = pages_.Seek(run, key, direction, cursor);
            }
            if (status != SQLITE_OK) {
                return status;
            }
            const auto probe = cursor.Key();
            if (bounded && probe < prefix) {
                cursor.RememberGap();
                continue;
            }
            if (!probe.empty() && (best.empty() || (forward ? probe < best : probe > best))) {
                best    = probe;
                value   = cursor.Value();
                removed = cursor.removed_;
            }
        }

        /*
         * A prefix occupies one contiguous interval. Stop before following
         * tombstones in a different index, even when that index is very large.
         */
        if (best.empty() || (!direction && removed) ||
            (!prefix.empty() && !best.starts_with(prefix))) {
            return SQLITE_DONE;
        }
        row.start      = 0;
        row.key_size   = static_cast<unsigned>(best.size());
        row.value_size = static_cast<unsigned>(value.size());
        std::memcpy(row.data, best.data(), best.size() + value.size());
        if (!removed) {
            return SQLITE_OK;
        }

        /*
         * Skip every copy of a deleted key. The result owns these bytes even
         * if the next lookup replaces the cursor that supplied the marker.
         */
        key       = View(row.data, row.key_size);
        direction = forward ? 2 : -2;
    }
}

/**
 * @brief Stage a single exact mutation in the ordered tree.
 * @param key Nonempty binary key.
 * @param value Optional serialized data.
 * @param remove True for an erase.
 * @return Storage status.
 */
int Store::Set(View key, View value, bool remove) noexcept {
    if (!writer_) {
        return SQLITE_READONLY;
    }
    if (!marked_ && tree_.used_ >= (24U << 20)) {
        const auto status = Stage(false);
        if (status != SQLITE_OK) {
            return status;
        }
    }
    return tree_.Set(key, value, remove);
}

/**
 * @brief Request a checkpoint without forcing every cold table into a background merge.
 * @param pages Optional input budget in 8 KiB units. Zero requests a full checkpoint.
 * @return Storage status.
 */
int Store::Checkpoint(Number pages) noexcept {
    if (!writer_ || marked_) {
        return SQLITE_MISUSE;
    }
    /*
     * A second checkpoint of a clean, already packed tree would bounce it
     * back behind the payload. Retain the current root and just trim instead.
     */
    if (pages && !tree_.head_ && !staged_ && !JournalBytes() && root_.count_ <= 1 &&
        !CanRelocate(pages)) {
        return SQLITE_OK;
    }
    merge_pages_ = pages > 0 ? std::max<Number>(1, pages / (kPageSize / 8192)) : 0;
    checkpoint_  = true;
    return SQLITE_OK;
}

/**
 * @brief Detect a small tree stranded behind a retired redo interval.
 * @param pages Maximum input size in 8 KiB units.
 * @return True if the empty prefix fits the full tree and the tree pins the tail.
 */
bool Store::CanRelocate(Number pages) const noexcept {
    if (root_.count_ != 1 || root_.start_ != root_.end_ || pages <= 0) {
        return false;
    }
    const auto& run = root_.runs_[0];
    if (run.first_ < run.pages_ || Number(run.pages_) * (kPageSize / 8192) > pages) {
        return false;
    }
    const auto& host = *reinterpret_cast<const Container*>(file_);
    return host.Position(true, run.End() - 1) >
           (host.content_end_ ? host.Position(false, host.content_end_ - 1) : kHeader - 1);
}

/**
 * @brief Avoid repeated checkpoints when most of the log is still live.
 * @return Approximate obsolete pages above both the threshold and the live-size limit.
 */
Number Store::FreePages() const noexcept {
    const auto bytes = root_.end_ - root_.start_;
    return bytes >= threshold_ / 2 && bytes >= 8192 && bytes > 2 * tree_.bytes_ ? bytes / 8192 : 0;
}

}
