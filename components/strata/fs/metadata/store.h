/**
 * @file store.h
 * @brief Append-only metadata transactions on the existing striped volume descriptor.
 */

#ifndef STRATA_FS_METADATA_STORE_H
#define STRATA_FS_METADATA_STORE_H

#include "layout.h"
#include "pages.h"
#include "tree.h"
#include "wal.h"
#include "../inspection.h"

#include <array>

namespace XOS::Strata::Detail::Metadata {

/**
 * @brief Committed logical log interval and the checksum after its last block.
 */
struct Root {
    /**
     * @brief Sequence zero denotes an unpublished root.
     */
    std::uint64_t sequence_ = 0;

    /**
     * @brief Logical metadata offsets. The first sector holds the second root.
     */
    Number start_ = kSector, end_ = kSector;

    /**
     * @brief Running CRC32C of all blocks since the checkpoint.
     */
    std::uint32_t checksum_ = 0;

    /**
     * @brief This generation may have a recoverable, unsealed WAL suffix.
     */
    bool wal_ = false;

    /**
     * @brief Newest tree first, with the number of active descriptors.
     */
    std::array<Run, kRuns> runs_{};
    unsigned               count_ = 0;

    /**
     * @brief Physical metadata extents protected by this generation's checksum.
     */
    Layout layout_;

    /**
     * @brief Include every immutable tree when trimming the striped container.
     * @return Exclusive logical metadata end.
     */
    Number Limit() const noexcept;

    /**
     * @brief Reserve a continuous redo interval outside all published tree pages.
     * @param floor Protected metadata prefix from an earlier checkpoint, zero when absent.
     * @return First safe journal byte or an out-of-capacity offset.
     */
    Number LogStart(Number floor = 0) const noexcept;

    /**
     * @brief Select a newest-first prefix for an automatic foreground merge.
     * @param pages Estimated page count of the incoming memory tree.
     * @return Number of immutable trees to include, leaving room for the result.
     */
    [[nodiscard]] unsigned MergeInputs(unsigned pages) const noexcept;
};

/**
 * @brief Alternate volume backend. The volume lock protects its index and native file.
 */
class Store {
public:

    /**
     * @brief Release native locks after the last access to the borrowed file.
     */
    ~Store();

    /**
     * @brief Apply an explicitly authorized repair after the private consistency pass.
     * @return Storage status after the last required durability barrier.
     */
    [[nodiscard]] int CommitRecovery();

    /**
     * @brief Acquire the exclusive file and reconstruct the last published index.
     * @param path Absolute UTF-8 path.
     * @param options Session memory, checkpoint and durability policy.
     * @param fresh Receives one for an empty file.
     * @param file Receives a borrowed striped descriptor until destruction.
     * @param stream Optional isolated stream from a workspace directory.
     * @param pages Optional aggregate page allowance for multi-workspace files.
     * @param inspection Optional borrowed offline recovery policy.
     * @return Storage status, including corruption if a published block is invalid.
     */
    [[nodiscard]] int Open(
        const char*    path,
        const Options& options,
        int&           fresh,
        sqlite3_file*& file,
        sqlite3_file*  stream     = nullptr,
        PageBudget*    pages      = nullptr,
        Inspection*    inspection = nullptr);

    /**
     * @brief Report all store-owned memory, including allocated page slabs.
     * @return Bytes reserved for the store and page cache.
     */
    [[nodiscard]] Number Memory() const noexcept {
        return sizeof(Store) + pages_.Memory();
    }

    /**
     * @brief Enter a read transaction or upgrade the sole reader to a writer.
     * @param write Request a mutable view.
     * @param spill Per-transaction limit for LOG writeback pressure, zero otherwise.
     * @return Storage status.
     */
    [[nodiscard]] int Begin(bool write, Number spill = 0) noexcept;

    /**
     * @brief Publish staged records or restore the pre-transaction tree.
     * @param commit True to publish. A failed publication requires close and reopen.
     * @param defer Allow a WAL marker instead of rotating the durable root immediately.
     * @param pressure Allow privately staged checkpoints for multi-file writeback.
     * @return Storage status.
     */
    [[nodiscard]] int End(bool commit, bool defer = false, bool pressure = false);

    /**
     * @brief Distinguish an in-process checkpoint from a replayable WAL suffix.
     * @return True until a root barrier publishes or discards the private interval.
     */
    [[nodiscard]] bool PrivateCheckpoint() const noexcept {
        return protected_end_ != 0;
    }

    /**
     * @brief Report complete transactions after the last durable root.
     * @return True when a barrier is needed, even with no in-memory edits.
     */
    [[nodiscard]] bool PendingWal() const noexcept {
        return pending_ != 0;
    }

    /**
     * @brief Count pending WAL records and private writeback batches.
     * @return Logical transaction count excluding the last stable root.
     */
    [[nodiscard]] Number PendingTransactions() const noexcept {
        return pending_;
    }

    /**
     * @brief Publish all accepted WAL records and private batches without an empty record.
     * @return Storage status. Reopen after an ambiguous failure.
     */
    [[nodiscard]] int Seal();

    /**
     * @brief Isolate one namespace operation within a group.
     * @return Storage status.
     */
    [[nodiscard]] int Mark() noexcept;

    /**
     * @brief Release or revert the last isolated operation.
     * @param keep True to keep its changes.
     * @return Storage status.
     */
    [[nodiscard]] int Unmark(bool keep) noexcept;

    /**
     * @brief Copy a visible record into a caller-owned cursor result.
     * @param key Binary probe.
     * @param direction Signed neighbor mode, three for strict successor.
     * @param row Destination independent of the tree after return.
     * @param prefix Restrict neighbor searches to this leading part of the probe.
     * @return SQLITE_DONE for absence, otherwise storage status.
     */
    [[nodiscard]] int Read(View key, int direction, StrataRecord& row, View prefix) noexcept;

    /**
     * @brief Apply a binary mutation inside the current writer.
     * @param key Ordered binary key.
     * @param value Borrowed serialized data.
     * @param remove True for deletion.
     * @return Storage status.
     */
    [[nodiscard]] int Set(View key, View value, bool remove) noexcept;

    /**
     * @brief Fold a bounded prefix, or schedule a full checkpoint for an explicit vacuum.
     * @param pages Optional merge budget in 8 KiB units. Zero requests a full merge.
     * @return Storage status.
     */
    [[nodiscard]] int Checkpoint(Number pages) noexcept;

    /**
     * @brief Check if a small checkpoint can be copied into the now vacant log prefix.
     * @param pages Maximum input size in 8 KiB units.
     * @return True when one bounded rewrite would free a physical suffix.
     */
    [[nodiscard]] bool CanRelocate(Number pages) const noexcept;

    /**
     * @brief Estimate obsolete space when the log is large enough to consolidate.
     * @return Approximate number of reclaimable 8 KiB units.
     */
    [[nodiscard]] Number FreePages() const noexcept;

    /**
     * @brief Report committed redo bytes requiring replay on the next open.
     * @return Logical bytes excluding obsolete ranges.
     */
    [[nodiscard]] Number JournalBytes() const noexcept {
        return root_.end_ - root_.start_;
    }

    /**
     * @brief Measure committed immutable pages excluding vacant table ranges.
     * @return Number of bytes in published B+ trees.
     */
    [[nodiscard]] Number TableBytes() const noexcept {
        Number bytes = 0;
        for (unsigned i = 0; i < root_.count_; ++i) {
            bytes += Number(root_.runs_[i].pages_) * kPageSize;
        }
        return bytes;
    }

    /**
     * @brief Distinguish unreferenced log space exhaustion from an ambiguous root write.
     * @return True only before publication has been attempted.
     */
    [[nodiscard]] bool CanUndoPublication() const noexcept {
        return writer_ && !publishing_;
    }

    /**
     * @brief Let the next ordered root authorize recoverable branch transactions.
     * @param enabled True for a buffered branch session. This never skips a requested barrier.
     */
    void ArmBranches(bool enabled) noexcept {
        branch_wal_ = enabled;
    }

private:

    /**
     * @brief Invalidate per-run search bounds before changing the order or identity of runs.
     */
    void ResetCursors() noexcept {
        for (auto& cursor : cursors_) {
            cursor.upper_size_ = 0;
            cursor.lower_size_.fill(0);
            cursor.leaves_.fill(0);
        }
    }

    /**
     * @brief Produce a sorted tree without changing the last published root.
     * @param all Merge every table and discard obsolete tombstones.
     * @return Storage status.
     */
    int Stage(bool all);

    /**
     * @brief Merge the active buffer and a prefix of immutable tables in sorted order.
     * @param inputs Number of newest tables participating.
     * @param result Receives the newly loaded tree.
     * @return Storage status.
     */
    int Merge(unsigned inputs, Run& result);

    /**
     * @brief Choose a root and validate the entire referenced log before admitting requests.
     * @param size Physical host file length.
     * @return Storage status.
     */
    [[nodiscard]] int Recover(Number size);

    /**
     * @brief Read both publication sectors without inferring a lost generation.
     * @param slots Two decoded roots in physical order.
     * @param repairs Offset of the damaged copy in each sector, or minus one.
     * @return Storage status.
     */
    [[nodiscard]] int ReadRoots(Root (&slots)[2], int (&repairs)[2]);

    /**
     * @brief Synchronize verified roots and restore only lost redundant copies.
     * @param slots Roots selected under the same exclusive lock.
     * @param repairs Per-sector damaged copy offsets, or minus one.
     * @return First write or synchronization failure.
     */
    [[nodiscard]] int Stabilize(const Root (&slots)[2], const int (&repairs)[2]);

    /**
     * @brief Append one block to an unpublished range and advance its running checksum.
     * @param marker Append a commit marker in the padding of the final frame.
     * @return Storage status.
     */
    [[nodiscard]] int FlushBlock(bool marker = false);

    /**
     * @brief Accumulate one record without splitting its fields between blocks.
     * @param entry Current entry or deletion.
     * @return Storage status.
     */
    [[nodiscard]] int Encode(const Entry& entry);

    /**
     * @brief Append a delta or disjoint checkpoint before publishing the alternate root.
     * @param defer Allow recoverable WAL appends on ordinary, non-shrinking writes.
     * @param pressure Permit private checkpoints under bounded writeback pressure.
     * @return First failure from serialization or either durability barrier.
     */
    [[nodiscard]] int Publish(bool defer, bool pressure);

    /**
     * @brief Read one bounded, checksummed frame into reusable scratch space.
     * @param offset Logical input position, advanced only after verification.
     * @param end Exclusive logical end of the permitted region.
     * @param checksum Running frame checksum, updated on success.
     * @return Storage status, including corruption on malformed input.
     */
    [[nodiscard]] int ReadFrame(Number& offset, Number end, std::uint32_t& checksum);

    /**
     * @brief Rebuild the specified accepted portion of the redo stream.
     * @param offset Logical starting position.
     * @param checksum Checksum immediately before this range.
     * @return Storage status. Damage inside the accepted interval is fatal.
     */
    [[nodiscard]] int Replay(Number offset, std::uint32_t checksum);

    /**
     * @brief Validate whole WAL transactions and retire the previous writer generation.
     * @param size Physical size under the exclusive file lock.
     * @return Storage status. Incomplete suffixes stop the scan.
     */
    [[nodiscard]] int RecoverWal(Number size);

    /**
     * @brief Publish next_ with ordered content and root barriers.
     * @param spill Enable bounded replay for the next pressure spill.
     * @return Storage status.
     */
    [[nodiscard]] int Rotate(bool spill = false);

    /**
     * @brief Memory index, owned VFS name and exclusive container descriptor.
     */
    Tree                      tree_;
    Pages                     pages_;
    std::array<Cursor, kRuns> cursors_;
#ifndef STRATA_NO_SQLITE
    const char* name_ = nullptr;
#endif
    sqlite3_file* file_ = nullptr;

    /**
     * @brief Non-null only while an exclusive offline reader owns this store.
     */
    Inspection* inspection_ = nullptr;

    /**
     * @brief Published and tentative intervals with an upper bound protecting the live range.
     */
    Root   root_, active_, next_;
    Number threshold_ = 0;

    /**
     * @brief Exclusive end of the durable trees and accepted WAL before the first private root.
     */
    Number protected_end_ = 0;

    /**
     * @brief Checksum, pending bytes, per-write and pressure limits, then transaction count.
     */
    WalPayload payload_;
    Number     pending_bytes_ = 0, wal_limit_ = 0, spill_limit_ = 0;
    Number     pending_ = 0;

    /**
     * @brief First failed barrier or root write. Only reopening can resolve the outcome.
     */
    int publication_error_ = SQLITE_OK;

    /**
     * @brief Reusable aligned-block scratch and used bytes including its fixed header.
     */
    std::array<unsigned char, 65536> block_;
    unsigned                         used_ = 8;

    /**
     * @brief Transaction role, statement boundary, checkpoint request and benchmark policy.
     */
    bool   publishing_ = false, staged_ = false;
    Entry* mark_ = nullptr;
    /*
     * Publication must precede all branch WAL appends in this generation.
     */
    bool branch_wal_ = false;

    /**
     * @brief Maximum additional immutable input pages for a scheduled checkpoint.
     */
    Number merge_pages_ = 0;
    bool   writer_ = false, marked_ = false, checkpoint_ = false, unsafe_ = false;
};

/**
 * @brief Reserve headroom for native handles and the bounded call stack.
 */
static_assert(sizeof(Store) < (29U << 20));

}

#endif
