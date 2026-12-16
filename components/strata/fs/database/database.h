/**
 * @file database.h
 * @brief Serial access to the selected metadata backend with sticky transaction errors.
 */

#ifndef STRATA_FS_DATABASE_DATABASE_H
#define STRATA_FS_DATABASE_DATABASE_H

#include "../io-cost.h"
#include "record.h"
#ifndef STRATA_NO_SQLITE
#include "sqlite/sqlite3-dev.h"
#endif

#include "../options.h"
#include "../inspection.h"
#include "../metadata/page-budget.h"
#include "../space.h"
#ifndef STRATA_NO_METADATA
#include "../metadata/store.h"
#endif

#include <cerrno>
#include <new>

namespace XOS::Strata::Detail {

/**
 * @brief Own the exclusive metadata store. The first failure blocks subsequent mutations.
 */
class Database {
public:

    /**
     * @brief Start disconnected.
     */
    Database() = default;

    /**
     * @brief Keep cursor ownership unique.
     * @param other Existing connection.
     */
    Database(const Database& other) = delete;

    /**
     * @brief Prevent transferring a borrowed cursor.
     * @param other Existing connection.
     */
    Database& operator=(const Database& other) = delete;

    /**
     * @brief Release all pager resources.
     */
    ~Database() {
        Close();
    }

    /**
     * @brief Invalidate the VFS pointer after closing the tree.
     */
    void Close() noexcept {
#ifndef STRATA_NO_METADATA
        delete log_;
        log_ = nullptr;
#endif
#ifndef STRATA_NO_SQLITE
        StrataClose(tree_);
        tree_ = nullptr;
#endif
        file_ = nullptr;
    }

    /**
     * @brief Preserve the first error until the outer operation consumes it.
     * @param error Positive errno.
     * @return Minus one for propagation through file operations.
     */
    int Fail(int error) noexcept {
        if (!error_) {
            error_ = error;
        }
        return -1;
    }

    /**
     * @brief Translate native storage results without relying on global errno.
     * @param code SQLite status.
     * @return True on success.
     */
    bool Check(int code) noexcept {
        switch (code & 255) {
        case SQLITE_OK:        return true;
        case SQLITE_INTERRUPT: Fail(ECANCELED); break;
        case SQLITE_FULL:      Fail(ENOSPC); break;
        case SQLITE_NOMEM:     Fail(ENOMEM); break;
        case SQLITE_READONLY:  Fail(EROFS); break;
        case SQLITE_LOCKED:
        case SQLITE_BUSY:      Fail(EBUSY); break;
        case SQLITE_CANTOPEN:  Fail(EACCES); break;
        case SQLITE_FORMAT:    Fail(ENOTSUP); break;
        case SQLITE_NOTADB:    Fail(EINVAL); break;
        case SQLITE_TOOBIG:    Fail(EFBIG); break;
        default:               Fail(EIO); break;
        }
        return false;
    }

    /**
     * @brief Open the requested volume format. Never reinterpret an existing file.
     * @param path Absolute UTF-8 path.
     * @param vfs Name of the registered striped VFS.
     * @param options Session settings and requested backend.
     * @param fresh Receives one for a new volume.
     * @param stream Optional locked workspace stream for the LOG backend.
     * @param pages Optional aggregate page allowance for multi-workspace files.
     * @return True when an exclusive writer is ready.
     */
    [[nodiscard]] bool Open(
        const char*                            path,
        [[maybe_unused]] const char*           vfs,
        const Options&                         options,
        int&                                   fresh,
        [[maybe_unused]] sqlite3_file*         stream = nullptr,
        [[maybe_unused]] Metadata::PageBudget* pages  = nullptr) {
        if (IsOpen()) {
            Fail(EBUSY);
            return false;
        }
        if (!SupportsBackend(options.metadata_backend_)) {
            Fail(
                options.metadata_backend_ == MetadataBackend::SQLITE ||
                        options.metadata_backend_ == MetadataBackend::LOG
                    ? ENOTSUP
                    : EINVAL);
            return false;
        }
        if ((stream || options.log_wal_) && options.metadata_backend_ != MetadataBackend::LOG) {
            Fail(EINVAL);
            return false;
        }
#ifndef STRATA_NO_SQLITE
        if (options.metadata_backend_ == MetadataBackend::SQLITE) {
            return Check(StrataOpen(&tree_, path, vfs, options.unsafe_no_sync_, &fresh, &file_));
        }
#endif
        if (options.metadata_backend_ != MetadataBackend::LOG ||
            options.metadata_checkpoint_bytes_ < 0 ||
            options.metadata_memory_bytes_ < Options::min_metadata_bytes_ ||
            options.metadata_memory_bytes_ > Options::max_metadata_bytes_) {
            Fail(EINVAL);
            return false;
        }
#ifdef STRATA_NO_METADATA
        Fail(ENOTSUP);
        return false;
#else
        log_ = new (std::nothrow) Metadata::Store;
        if (!log_) {
            Fail(ENOMEM);
            return false;
        }
        return Check(log_->Open(path, options, fresh, file_, stream, pages, inspection_));
#endif
    }

    /**
     * @brief Apply deferred offline repairs to the checked LOG generation only.
     * @return Zero or a positive errno.
     */
    int CommitRecovery() {
#ifndef STRATA_NO_METADATA
        if (log_ && !error_) {
            Check(log_->CommitRecovery());
        }
        return log_ ? error_ : ENOTSUP;
#else
        return ENOTSUP;
#endif
    }

    /**
     * @brief Inspect the descriptor shared with the content stream.
     * @return True while an active backend owns the descriptor.
     */
    [[nodiscard]] bool IsOpen() const noexcept {
        return file_ != nullptr;
    }

    /**
     * @brief Identify failures before a log root write, while undo is still safe.
     * @return False for the SQLite pager and uncertain root writes.
     */
    [[nodiscard]] bool CanUndoPublication() const noexcept {
#ifndef STRATA_NO_METADATA
        return log_ && log_->CanUndoPublication();
#else
        return false;
#endif
    }

    /**
     * @brief Start a reader or upgrade it to the sole writer.
     * @param write True to start a write transaction.
     * @param spill Optional maximum recoverable payload for a LOG pressure spill.
     * @return Storage status.
     */
    [[nodiscard]] int Begin(bool write, [[maybe_unused]] Number spill = 0) {
        STRATA_IO_STAGE(COMMIT);

#ifndef STRATA_NO_METADATA
        if (log_) {
            return log_->Begin(write, spill);
        }
#endif
#ifndef STRATA_NO_SQLITE
        return StrataBegin(tree_, write);
#else
        return SQLITE_MISUSE;
#endif
    }

    /**
     * @brief Publish or roll back the active transaction.
     * @param commit True to publish, false to discard.
     * @param defer Permit an asynchronous LOG commit when the session opted in.
     * @param pressure Permit private checkpoints only for bounded multi-file writeback.
     * @return Storage status.
     */
    [[nodiscard]] int
    End(bool commit, [[maybe_unused]] bool defer = false, [[maybe_unused]] bool pressure = false) {
        STRATA_IO_STAGE(COMMIT);

#ifndef STRATA_NO_METADATA
        if (log_) {
            return log_->End(commit, defer, pressure);
        }
#endif
#ifndef STRATA_NO_SQLITE
        return StrataEnd(tree_, commit);
#else
        return SQLITE_MISUSE;
#endif
    }

    /**
     * @brief Identify a private writeback checkpoint for performance accounting.
     * @return True while the protected root must remain intact until publication.
     */
    [[nodiscard]] bool PrivateCheckpoint() const noexcept {
#ifndef STRATA_NO_METADATA
        return log_ && log_->PrivateCheckpoint();
#else
        return false;
#endif
    }

    /**
     * @brief Check for unsealed transactions in the native LOG backend.
     * @return True while a prior root and its content still require protection.
     */
    [[nodiscard]] bool PendingWal() const noexcept {
#ifndef STRATA_NO_METADATA
        return log_ && log_->PendingWal();
#else
        return false;
#endif
    }

    /**
     * @brief Complete the current WAL group, if any.
     * @return Storage status.
     */
    [[nodiscard]] int Seal() {
        STRATA_IO_STAGE(COMMIT);

#ifndef STRATA_NO_METADATA
        if (log_) {
            return log_->Seal();
        }
#endif
        return SQLITE_OK;
    }

    /**
     * @brief Pin an undo boundary for a namespace statement.
     * @return Storage status.
     */
    [[nodiscard]] int Mark() {
        STRATA_IO_STAGE(COMMIT);

#ifndef STRATA_NO_METADATA
        if (log_) {
            return log_->Mark();
        }
#endif
#ifndef STRATA_NO_SQLITE
        return StrataMark(tree_);
#else
        return SQLITE_MISUSE;
#endif
    }

    /**
     * @brief Resolve a namespace statement without closing its group.
     * @param keep False to undo the most recent statement.
     * @return Storage status.
     */
    [[nodiscard]] int Unmark(bool keep) {
        STRATA_IO_STAGE(COMMIT);

#ifndef STRATA_NO_METADATA
        if (log_) {
            return log_->Unmark(keep);
        }
#endif
#ifndef STRATA_NO_SQLITE
        return StrataUnmark(tree_, keep);
#else
        return SQLITE_MISUSE;
#endif
    }

    /**
     * @brief Select recoverable branch groups for future LOG transactions.
     * @param enabled A named workspace is using asynchronous metadata publication.
     */
    void ArmBranches([[maybe_unused]] bool enabled) noexcept {
#ifndef STRATA_NO_METADATA
        if (log_) {
            log_->ArmBranches(enabled);
        }
#endif
    }

    /**
     * @brief Check whether another bounded LOG checkpoint can release a trailing tree.
     * @param pages Maximum merge input in 8 KiB units.
     * @return True only for an eligible immutable LOG tree.
     */
    [[nodiscard]] bool CanRelocate([[maybe_unused]] Number pages) const noexcept {
#ifndef STRATA_NO_METADATA
        return log_ && log_->CanRelocate(pages);
#else
        return false;
#endif
    }

    /**
     * @brief Estimate reusable metadata units in the active backend.
     * @return Count in 8192-byte units.
     */
    [[nodiscard]] Number FreePages() const {
#ifndef STRATA_NO_METADATA
        if (log_) {
            return log_->FreePages();
        }
#endif
#ifndef STRATA_NO_SQLITE
        return StrataFree(tree_);
#else
        return 0;
#endif
    }

    /**
     * @brief Collect metadata memory and disk counters at a serialized boundary.
     * @param space Destination for the LOG-specific counters only.
     */
    void MetadataUsage(Space& space) const noexcept {
        space.metadata_pages_ = space.metadata_log_ = space.metadata_memory_ = 0;
        space.wal_transactions_                                              = 0;
#ifndef STRATA_NO_METADATA
        if (log_) {
            space.metadata_pages_   = log_->TableBytes();
            space.metadata_log_     = log_->JournalBytes();
            space.metadata_memory_  = log_->Memory();
            space.wal_transactions_ = log_->PendingTransactions();
        }
#endif
    }

    /**
     * @brief Vacuum the pager or fold a prefix of the LOG index.
     * @param pages Reclaim budget in 8 KiB units, zero for an explicit full merge.
     * @return Storage status.
     */
    [[nodiscard]] int Vacuum([[maybe_unused]] Number pages) {
#ifndef STRATA_NO_METADATA
        if (log_) {
            return log_->Checkpoint(pages);
        }
#endif
#ifndef STRATA_NO_SQLITE
        return StrataVacuum(tree_, pages);
#else
        return SQLITE_MISUSE;
#endif
    }

    /**
     * @brief Search by exact key or an ordered neighbor.
     * @param key Binary probe.
     * @param row Output valid only on a match.
     * @param direction Zero for exact, signed one inclusive or two exclusive.
     * @param prefix Optional leading bytes of key, independent of the output storage.
     * @return True for a match. Check error_ to distinguish failure from absence.
     */
    bool Read(View key, Row& row, int direction = 0, View prefix = {}) {
        STRATA_IO_STAGE(GET);

        if (error_) {
            return false;
        }
        ++cursor_epoch_;
#ifndef STRATA_NO_METADATA
        if (log_) {
            int status = log_->Read(key, direction, row.storage_, prefix);
            return status != SQLITE_DONE && Check(status);
        }
#endif
#ifndef STRATA_NO_SQLITE
        int status =
            StrataRead(tree_, key.data(), static_cast<int>(key.size()), direction, &row.storage_);
        return status != SQLITE_DONE && Check(status) && row.Key().starts_with(prefix);
#else
        Fail(EINVAL);
        return false;
#endif
    }

    /**
     * @brief Load a mandatory row with a known record size.
     * @param key Binary probe.
     * @param row Receives the validated record.
     * @param bytes Expected value size in bytes.
     * @return False and a sticky error on failure.
     */
    bool Need(View key, Row& row, std::size_t bytes) {
        if (!Read(key, row) || row.Value().size() != bytes) {
            Fail(EIO);
            return false;
        }
        return true;
    }

    /**
     * @brief Replace an ordered entry in the current transaction.
     * @param key Binary key.
     * @param value Serialized value or empty for a secondary index.
     */
    void Put(View key, View value = {}) {
        STRATA_IO_STAGE(SET);

        if (!error_) {
            ++cursor_epoch_;
#ifndef STRATA_NO_METADATA
            if (log_) {
                Check(log_->Set(key, value, false));
                return;
            }
#endif
#ifndef STRATA_NO_SQLITE
            Check(StrataPut(
                tree_,
                key.data(),
                static_cast<int>(key.size()),
                value.data(),
                static_cast<int>(value.size())));
#else
            Fail(EINVAL);
#endif
        }
    }

    /**
     * @brief Remove an entry when present.
     * @param key Exact binary key.
     */
    void Erase(View key) {
        STRATA_IO_STAGE(SET);

        if (!error_) {
            ++cursor_epoch_;
#ifndef STRATA_NO_METADATA
            if (log_) {
                Check(log_->Set(key, {}, true));
                return;
            }
#endif
#ifndef STRATA_NO_SQLITE
            Check(StrataDelete(tree_, key.data(), static_cast<int>(key.size())));
#else
            Fail(EINVAL);
#endif
        }
    }

    /**
     * @brief Visit a prefix in lexical order. Nested lookups and deletion of this row are safe.
     * @param prefix Fixed leading bytes.
     * @param visit Callback returning false to stop.
     */
    template <typename Visitor>
    void Scan(View prefix, const Visitor& visit) {
        Row  row;
        bool found = Read(prefix, row, 1, prefix);
        while (found) {
            /*
             * SQLite advances a read-only cursor directly. Nested operations
             * move the shared cursor and therefore require a strict successor seek.
             */
            auto previous = cursor_epoch_;
            if (!visit(row)) {
                break;
            }
            found = Read(row.Key(), row, previous == cursor_epoch_ ? 3 : 2, prefix);
        }
    }

    /**
     * @brief Return the number of logical cursor operations on this connection.
     * @return Monotonic counter measured under the volume lock.
     */
    std::uint64_t Operations() const noexcept {
        return cursor_epoch_;
    }

#ifndef STRATA_NO_SQLITE
    /**
     * @brief Private SQLite handle when the pager is compiled.
     */
    StrataTree* tree_ = nullptr;
#endif
    /**
     * @brief Borrowed main file and first transaction errno.
     */
    sqlite3_file* file_  = nullptr;
    int           error_ = 0;

    /**
     * @brief Borrowed only during an exclusive offline inspection. Null for ordinary sessions.
     */
    Inspection* inspection_ = nullptr;

private:

#ifndef STRATA_NO_METADATA
    /**
     * @brief Optional log owner, null when using the original SQLite format.
     */
    Metadata::Store* log_ = nullptr;
#endif

    /**
     * @brief Incremented by any operation which might reposition the native cursor.
     */
    std::uint64_t cursor_epoch_ = 0;
};

}

#endif
