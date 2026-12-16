/**
 * @file volume.h
 * @brief Single-file versioned filesystem with private POSIX-style descriptors.
 */

#ifndef STRATA_FS_VOLUME_H
#define STRATA_FS_VOLUME_H

#include "branch.h"
#include "branch-options.h"
#include "branch-query.h"
#include "branch-result.h"
#include "file-edit.h"
#include "file-version.h"
#include "key-store.h"
#include "options.h"
#include "space.h"
#include "version.h"
#include "workspace.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <type_traits>
#include <string>
#include <utility>
#include <vector>

namespace XOS::Strata {

namespace Detail {
class Engine;
class WorkspaceCatalog;
class DoctorScan;
class Lease;
}

/**
 * @brief Observable lifecycle of a volume during a checked exit.
 */
enum class ExitState : std::uint8_t {
    /**
     * @brief Normal operation, including an instance not yet attached.
     */
    RUNNING,

    /**
     * @brief Admission is closed and the worker is finishing outstanding writes.
     */
    CLOSING,

    /**
     * @brief Shutdown failed. Check WaitForShutdown before retrying.
     */
    FAILED,

    /**
     * @brief The durable commit succeeded and the container lock has been released.
     */
    CLOSED,
};

/**
 * @brief Owns one exclusive volume. Calls serialize internally. Stop all callers
 * before destruction. Paths are absolute UTF-8 strings. Errors return -1 and set errno.
 */
class Volume {
public:

    /**
     * @brief Create an unattached volume with optional shared key storage.
     * @param keys Secret provider borrowed until destruction, or null to disable protected files.
     */
    explicit Volume(KeyStore* keys = nullptr);

    /**
     * @brief Release the exclusive connection after all users finish.
     */
    ~Volume();

    /**
     * @brief Keep the exclusive volume handle unique.
     * @param other Source volume.
     */
    Volume(const Volume& other) = delete;

    /**
     * @brief Disallow overwriting a live handle.
     * @param other Source volume.
     */
    Volume& operator=(const Volume& other) = delete;

    /**
     * @brief Create or exclusively reopen a Strata container and recover its metadata journal.
     * @param file Host path to the single volume container.
     * @param options Creation geometry and per-open settings including workspace durability.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Attach(const std::filesystem::path& file, const Options& options = {});

    /**
     * @brief Stop admission and queue final writeback. Release active leases first.
     * @return Zero if queued or already closed, or minus one with errno.
     */
    [[nodiscard]] int RequestShutdown();

    /**
     * @brief Wait for the current shutdown request and join its worker.
     * @return Zero on safe closure, or minus one with errno including deferred I/O errors.
     */
    [[nodiscard]] int WaitForShutdown();

    /**
     * @brief Request and wait for checked shutdown. On success all handles are invalid.
     * @return Zero after durable closure, or minus one with errno.
     */
    [[nodiscard]] int Shutdown();

    /**
     * @brief Observe the current shutdown state without taking the volume lock.
     * @return Current state, including a failed request awaiting attention.
     */
    [[nodiscard]] ExitState GetExitState() const noexcept;

    /**
     * @brief Check for completed shutdown without a race with subsequent writes.
     * @return True only after the volume is durably closed.
     */
    [[nodiscard]] bool CanExit() const noexcept;

    /**
     * @brief Copy the effective geometry and runtime limits.
     * @param options Receives the persisted geometry and effective limits.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Settings(Options& options) const;

    /**
     * @brief Read the current cache ceiling without changing persisted settings.
     * @param bytes Receives the content budget after applying the shared volume cap.
     * @return Zero on success, or minus one with errno.
     */
    [[nodiscard]] int CacheBudget(std::int64_t& bytes) const;

    /**
     * @brief Persist the workspace snapshot limit and expire excess views atomically.
     * @param limit Maximum snapshots in addition to the live workspace.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int SetRetention(std::int64_t limit);

    /**
     * @brief Request deferred writeback and one bounded maintenance pass on the volume worker.
     * @return Zero on submission, or minus one with errno. Concurrent requests may coalesce.
     */
    [[nodiscard]] int TriggerMaintenance();

    /**
     * @brief Wait for requests submitted before entry and optionally check for remaining work.
     * @param more Optional output for queued writes, obsolete links, snapshots or reusable space.
     * @return Zero after a successful pass, or minus one with errno.
     */
    [[nodiscard]] int WaitForMaintenance(bool* more = nullptr);

    /**
     * @brief Compatibility entry point for asynchronous maintenance.
     * @return Zero when queued, or minus one with errno. Concurrent requests may coalesce.
     */
    [[nodiscard]] int TriggerGc();

    /**
     * @brief Wait for the manual collection requests already queued at entry.
     * @return Zero on completion or minus one with errno if the pass failed.
     */
    [[nodiscard]] int WaitForGc();

    /**
     * @brief Inspect pending data and shrink budgets, excluding shared metadata transactions.
     * @param bytes Receives unsubmitted bytes including sparse write descriptors.
     * @details A privately staged prefix is excluded. Use Flush to confirm durability.
     * @return Zero on success or minus one with errno for a background failure.
     */
    [[nodiscard]] int PendingBytes(std::int64_t& bytes) const;

    /**
     * @brief Commit deferred writes with the session's configured journaling and sync policy.
     * @return Zero on success, or minus one with errno set. Retry after resolving ENOSPC.
     */
    [[nodiscard]] int Flush();

    /**
     * @brief Advance one bounded maintenance stage, releasing the lock before the next call.
     * @param more True if a later call should continue. Check errors before reading.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int Compact(bool& more);

    /**
     * @brief Synchronously finish the sliced operation, yielding between transactions.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Compact();

    /**
     * @brief Open a file or directory, optionally creating or truncating a file.
     * @param path Absolute path within the volume.
     * @param flags POSIX access mode and optional creation or append flags.
     * @param mode Requested Unix permissions in the low nine bits.
     * @return Private descriptor on success, or -1 with errno set.
     */
    [[nodiscard]] int Open(const std::string& path, int flags, int mode = 0644);

    /**
     * @brief Drain this writer and release one descriptor, collecting a detached object on last
     * close.
     * @details An empty creation can leave the directory entry pending. Flush covers all names.
     * @param fd Open private descriptor owned by this volume.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Close(int fd);

    /**
     * @brief Read from the cursor and advance it by the number of returned bytes.
     * @param fd Open private descriptor owned by this volume.
     * @param buffer Borrowed storage for at least count bytes, nullable only for zero length.
     * @param count Requested byte count.
     * @return Bytes read, zero at EOF, or -1 with errno set.
     */
    [[nodiscard]] std::int64_t Read(int fd, void* buffer, std::size_t count);

    /**
     * @brief Publish one file revision and advance the cursor, honoring append mode.
     * @param fd Open private descriptor owned by this volume.
     * @param buffer Borrowed storage for at least count bytes, nullable only for zero length.
     * @param count Requested byte count.
     * @return Bytes written or -1 with errno set.
     */
    [[nodiscard]] std::int64_t Write(int fd, const void* buffer, std::size_t count);

    /**
     * @brief Read from a byte offset without changing the descriptor cursor.
     * @param fd Open private descriptor owned by this volume.
     * @param buffer Borrowed storage for at least count bytes, nullable only for zero length.
     * @param count Requested byte count.
     * @param offset Nonnegative stream offset in bytes.
     * @return Bytes read, zero at EOF, or -1 with errno set.
     */
    [[nodiscard]] std::int64_t Pread(int fd, void* buffer, std::size_t count, std::int64_t offset);

    /**
     * @brief Publish a positioned write without changing the cursor, even under O_APPEND.
     * @details Workspace overwrites may be deferred. Check Flush or Fsync for durability.
     * @param fd Open private descriptor owned by this volume.
     * @param buffer Borrowed storage for at least count bytes, nullable only for zero length.
     * @param count Requested byte count.
     * @param offset Nonnegative stream offset in bytes.
     * @return Bytes written or -1 with errno set.
     */
    [[nodiscard]] std::int64_t
    Pwrite(int fd, const void* buffer, std::size_t count, std::int64_t offset);

    /**
     * @brief Publish all nonempty positioned writes as one revision without moving the cursor.
     * @param fd Writable private descriptor, borrowed under the volume lock.
     * @param action Synchronous callback receiving FileEdit&. Use only this edit on this thread.
     * @return Zero after success or minus one with errno. A nonzero callback cancels the edit.
     * @details Inside Batch the enclosing transaction controls durability and cancellation.
     */
    template <typename Action>
    [[nodiscard]] int Edit(int fd, const Action& action) {
        return RunEdit(fd, &action, [](const void* data, FileEdit& edit) {
            return (*static_cast<const Action*>(data))(edit);
        });
    }

    /**
     * @brief Set the descriptor cursor without allocating storage for holes.
     * @param fd Open private descriptor owned by this volume.
     * @param offset Signed displacement in bytes relative to origin.
     * @param origin SEEK_SET, SEEK_CUR or SEEK_END.
     * @return New byte position or -1 with errno set.
     */
    [[nodiscard]] std::int64_t Lseek(int fd, std::int64_t offset, int origin);

    /**
     * @brief Commit pending overwrites and request a full host sync of the container.
     * @param fd Open private descriptor owned by this volume.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Fsync(int fd);

    /**
     * @brief Resize the writable object identified by a descriptor.
     * @param fd Open private descriptor owned by this volume.
     * @param size New logical byte length.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Ftruncate(int fd, std::int64_t size);

    /**
     * @brief Resize a regular file and zero-fill any logical extension.
     * @param path Absolute path within the volume.
     * @param size New logical byte length.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Truncate(const std::string& path, std::int64_t size);

    /**
     * @brief Create one directory under an existing parent.
     * @param path Absolute path within the volume.
     * @param mode Requested Unix permissions in the low nine bits.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Mkdir(const std::string& path, int mode = 0755);

    /**
     * @brief Create an empty protected file with a fresh independent external key.
     * @param path Absolute path within the volume.
     * @param mode Requested Unix permissions in the low nine bits.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int CreateProtected(const std::string& path, int mode = 0600);

    /**
     * @brief Destroy the key and remove all retained revisions of a closed protected file.
     * @param path Absolute live file path.
     * @return Zero after revocation, or minus one with errno. ResumeShred retries pending keys.
     */
    [[nodiscard]] int Shred(const std::string& path);

    /**
     * @brief Shred a closed directory tree, including protected files retained only by snapshots.
     * @param path Absolute live directory path other than the volume root.
     * @return Zero after all revocations, or minus one with errno. Rejects ordinary content.
     * @details No snapshot can restore the erased content. A vault failure after redaction
     * leaves persistent revocations to finish with the same external provider.
     */
    [[nodiscard]] int ShredDirectory(const std::string& path);

    /**
     * @brief Finish a previously committed erasure without touching any new path contents.
     * @param path Original absolute path. Supply the same vault used for the original operation.
     * @return Zero when finished, or minus one with errno. ENOENT means no pending operation.
     */
    [[nodiscard]] int ResumeShred(const std::string& path);

    /**
     * @brief Redact an ordinary file's history without claiming physical erasure.
     * @param path Absolute path within the volume.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Purge(const std::string& path);

    /**
     * @brief Publish a deletion while retaining live descriptors and historical versions.
     * @param path Absolute path within the volume.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Unlink(const std::string& path);

    /**
     * @brief Remove an empty non-root directory.
     * @param path Absolute path within the volume.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Rmdir(const std::string& path);

    /**
     * @brief Move a file or subtree atomically and preserve open descriptions.
     * @param path Absolute path within the volume.
     * @param destination Absolute replacement path.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Rename(const std::string& path, const std::string& destination);

    /**
     * @brief Rename within a workspace without replacing another entry.
     * @param path Absolute source path.
     * @param destination Absolute destination path.
     * @return Zero on success or -1 with EEXIST for an occupied target or another errno on failure.
     */
    [[nodiscard]] int RenameExclusive(const std::string& path, const std::string& destination);

    /**
     * @brief Read current metadata for a live path.
     * @param path Absolute path within the volume.
     * @param info Receives a copy of the selected file metadata.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Stat(const std::string& path, Version& info) const;

    /**
     * @brief Read metadata for an open file, including an unlinked object.
     * @param fd Open private descriptor owned by this volume.
     * @param info Receives a copy of the selected file metadata.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Fstat(int fd, Version& info) const;

    /**
     * @brief List immediate child names in bytewise order without dot entries.
     * @param path Absolute path within the volume.
     * @param names Receives direct child basenames.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Readdir(const std::string& path, std::vector<std::string>& names) const;

    /**
     * @brief List snapshots containing this path, followed by any imported read-only history.
     * @param path Absolute path within the volume.
     * @param versions Receives newest states first. Pass snapshot_ to historical read calls.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int History(const std::string& path, std::vector<Version>& versions) const;

    /**
     * @brief Enumerate retained views of one file identity across path changes.
     * @param path Absolute live path or the last known name of a deleted file.
     * @param versions Receives newest-first historical names and metadata.
     * @return Zero on success, or minus one with errno set.
     */
    [[nodiscard]] int FileHistory(const std::string& path, std::vector<FileVersion>& versions)
        const;

    /**
     * @brief Trace the identity at an exact historical path, including later renames.
     * @param path Name inside the selected snapshot, or the current name for zero.
     * @param version Retained snapshot identifier, or zero for the live or last known file.
     * @param versions Receives newest-first retained locations of this file only.
     * @return Zero on success, minus one for a missing, expired or invalid selection.
     */
    [[nodiscard]] int FileHistory(
        const std::string&        path,
        std::int64_t              version,
        std::vector<FileVersion>& versions) const;

    /**
     * @brief Enumerate allocated segment numbers and their last modification revisions.
     * @param path Absolute path within the volume.
     * @param version Workspace snapshot identifier or exact legacy revision.
     * @param blocks Receives allocated segments ordered by index.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int
    Blocks(const std::string& path, std::int64_t version, std::vector<Block>& blocks) const;

    /**
     * @brief List changes in existence, directory identity, mode or content between snapshots.
     * @param from First workspace version.
     * @param to Second workspace version. The result is symmetric.
     * @param paths Receives sorted absolute paths. A rename contributes both names.
     * @return Zero on success or minus one with errno on a missing view or read failure.
     */
    [[nodiscard]] int Diff(std::int64_t from, std::int64_t to, std::vector<std::string>& paths)
        const;

    /**
     * @brief Sample changed paths with bounded marker and content comparison work.
     * @param from First retained version.
     * @param to Second retained version.
     * @param paths Receives sorted proven differences from the examined markers.
     * @param more True if inspection stopped early. Use Diff for the complete set.
     * @return Zero on success or minus one with errno on failure.
     */
    [[nodiscard]] int PreviewDiff(
        std::int64_t              from,
        std::int64_t              to,
        std::vector<std::string>& paths,
        bool&                     more) const;

    /**
     * @brief Copy an ordinary file in the same volume by sharing immutable segments.
     * @param source Absolute path to an ordinary file.
     * @param destination New absolute path with an existing parent directory.
     * @param version Retained workspace version, or zero for the live source.
     * @return Zero on success or minus one with errno. Existing destinations are preserved.
     */
    [[nodiscard]] int
    CloneFile(const std::string& source, const std::string& destination, std::int64_t version = 0);

    /**
     * @brief Enumerate current branch heads in name order under one read lock.
     * @param branches Receives one page of branch records.
     * @param query Prefix filters, page size and exclusive cursor.
     * @param next Optional next cursor, empty at the end.
     * @return Zero on success, minus one with errno on failure.
     */
    [[nodiscard]] int ListBranches(
        std::vector<Branch>& branches,
        const BranchQuery&   query = {},
        std::string*         next  = nullptr) const;

    /**
     * @brief Inspect one retained head and its checkout status.
     * @param name Branch name, including main.
     * @param branch Receives the checked reference.
     * @return Zero on success, minus one with errno on failure.
     */
    [[nodiscard]] int GetBranch(const std::string& name, Branch& branch) const;

    /**
     * @brief Create a new branch without copying or switching the workspace.
     * @param name New name, at most 255 bytes.
     * @param from Source branch.
     * @param at Retained snapshot or publication node in the source history, zero for its tip.
     * @return Zero on success, minus one with errno on failure.
     */
    [[nodiscard]] int
    ForkBranch(const std::string& name, const std::string& from = "main", std::int64_t at = 0);

    /**
     * @brief Select a branch for subsequent work. Dirty workspaces are refused.
     * @param name Existing branch. New versions advance only this head.
     * @return Zero on success, minus one with errno on failure.
     */
    [[nodiscard]] int CheckoutBranch(const std::string& name);

    /**
     * @brief Retire an inactive branch until compaction releases its name.
     * @param name Branch other than main.
     * @param expected Optional expected head.
     * @return Zero on success, minus one with errno on failure.
     */
    [[nodiscard]] int RemoveBranch(const std::string& name, std::int64_t expected = 0);

    /**
     * @brief Merge source into a branch or a new destination without partial conflict writes.
     * @details Call Flush to confirm durability after a successful merge.
     * @param destination Existing destination. Main requires a separate output branch.
     * @param source Branch supplying changes.
     * @param result Receives head, ancestry and conflict details.
     * @param options Expected head, output branch, message and grouped resolution policy.
     * @return Zero on success, minus one with errno on failure.
     */
    [[nodiscard]] int MergeBranch(
        const std::string&   destination,
        const std::string&   source,
        BranchResult&        result,
        const BranchOptions& options = {});

    /**
     * @brief Advance main to a retained source commit with an optional stale-head check.
     * @param source Branch other than main.
     * @param result Receives publication details, including the observed head on conflict.
     * @param options Expected main head, source commit and explicit overwrite policy.
     * @return Zero on success, minus one with errno on failure.
     */
    [[nodiscard]] int PublishBranch(
        const std::string&   source,
        BranchResult&        result,
        const BranchOptions& options = {});

    /**
     * @brief Pin the complete workspace in one committed transaction.
     * @param version Receives the workspace identifier only after success.
     * @param label Optional display name up to 255 bytes with no embedded NUL.
     * @param message Optional description up to 8192 bytes without embedded NULs.
     * @return Zero on success, or -1 with errno set. Unchanged views return EALREADY.
     */
    [[nodiscard]] int CreateSnapshot(
        std::int64_t&      version,
        const std::string& label   = {},
        const std::string& message = {});

    /**
     * @brief Test for unsaved edits using the same baseline as snapshot creation.
     * @param changed Receives the result only on success. No version is created or pruned.
     * @return Zero on success or minus one with errno on failure.
     */
    [[nodiscard]] int HasChanges(bool& changed) const;

    /**
     * @brief Read the working tree cursor and edit state under one engine lock.
     * @param changed Receives whether saving would create a version.
     * @param baseline Receives the checked-out version, zero before the first save.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int GetVersionState(bool& changed, std::int64_t& baseline) const;

    /**
     * @brief Read a consistent baseline and count of paths changed since that version.
     * @param changed True if saving would succeed.
     * @param baseline Selected version ID, or zero before the first save.
     * @param differences Net changed paths, or minus one when no baseline exists.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int
    GetVersionState(bool& changed, std::int64_t& baseline, std::int64_t& differences) const;

    /**
     * @brief Enumerate retained workspace snapshots, newest first.
     * @param snapshots Receives identifiers, timestamps and labels.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Snapshots(std::vector<Snapshot>& snapshots) const;

    /**
     * @brief Read retained snapshots and their original graph edges under one read lock.
     * @param snapshots Receives newest-first snapshots.
     * @param parents Parallel first and merge parent IDs. Zero denotes no recorded edge.
     * @return Zero on success or minus one with errno. Parents may have expired.
     */
    [[nodiscard]] int SnapshotGraph(
        std::vector<Snapshot>&                              snapshots,
        std::vector<std::pair<std::int64_t, std::int64_t>>& parents) const;

    /**
     * @brief Restore the entire workspace while retaining newer snapshots for forward rollback.
     * @param version Exact workspace snapshot identifier.
     * @return Zero on success, or -1 with errno set. Cannot run inside a batch.
     */
    [[nodiscard]] int Rollback(std::int64_t version);

    /**
     * @brief Read a complete regular file into caller-owned memory.
     * @param path Absolute path within the volume.
     * @param data Receives an owned copy of the file bytes.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int ReadFile(const std::string& path, std::vector<unsigned char>& data) const;

    /**
     * @brief Find current basenames matching a substring under a directory with ASCII case folding.
     * @param path Absolute path within the volume.
     * @param term UTF-8 basename fragment, empty to match all names.
     * @param matches Receives matching absolute paths in bytewise order.
     * @param limit Maximum result count, zero for an empty result.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Search(
        const std::string&        path,
        const std::string&        term,
        std::vector<std::string>& matches,
        std::size_t               limit = 100) const;

    /**
     * @brief Commit several revisions together and restore descriptors on any failed call.
     * @param action Synchronous callback. Return zero to commit. Do not dispatch volume calls to
     * other threads.
     * @return Zero on success, or -1 with errno set.
     * @details A failed nested operation aborts the entire batch even if the callback ignores it.
     */
    template <class Action>
    [[nodiscard]] int Batch(const Action& action) {
        return RunBatch(&action, [](const void* data, Volume& volume) {
            return (*static_cast<const Action*>(data))(volume);
        });
    }

    /**
     * @brief Limit physical file growth for the current session.
     * @param bytes Physical byte ceiling, zero for unlimited growth within the format.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int SetCapacity(std::int64_t bytes);

    /**
     * @brief Estimate remaining logical capacity without scanning physical extents.
     * @param bytes Remaining logical volume quota capped by the host's free space.
     * @param files Remaining regular file quota.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Capacity(std::int64_t& bytes, std::int64_t& files) const;

    /**
     * @brief Measure allocated, reusable and available space under the volume lock.
     * @param space Receives byte counts for the open volume.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Usage(Space& space) const;

    /**
     * @brief Check extent indexes, page mappings and stored ordinary payloads under the volume
     * lock.
     * @return Zero if verified, -1 with errno on failure or ENOTSUP for encrypted payloads.
     */
    [[nodiscard]] int VerifyStorage() const;

    /**
     * @brief Release free metadata pages and trim unused trailing bytes.
     * @param pages Metadata budget in 8 KiB units, zero for a full checkpoint or vacuum.
     * @return Zero on success, or -1 with errno set.
     */
    [[nodiscard]] int Reclaim(std::int64_t pages = 0);

    /**
     * @brief Resolve the current path of an open description after rename.
     * @param fd Open volume descriptor.
     * @param path Receives the absolute path.
     * @return Zero on success, minus one for a detached or invalid handle.
     */
    [[nodiscard]] int Path(int fd, std::string& path) const;

    /**
     * @brief Publish new permission bits without changing any data block.
     * @param path Absolute path.
     * @param mode Nine Unix permission bits.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int Chmod(const std::string& path, int mode);

    /**
     * @brief Read an exact retained revision without changing the live head.
     * @param path Absolute path.
     * @param version Workspace snapshot identifier or exact legacy revision.
     * @param info Receives the historical metadata.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int StatVersion(const std::string& path, std::int64_t version, Version& info)
        const;

    /**
     * @brief Resolve and copy an entire immutable file in one volume operation.
     * @param path Absolute path inside the chosen snapshot.
     * @param version Retained snapshot or exact legacy revision.
     * @param bytes Caller-owned destination, empty on any error.
     * @param limit Maximum accepted logical length in bytes.
     * @return Zero on success or minus one with errno set.
     */
    [[nodiscard]] int ReadFileVersion(
        const std::string&          path,
        std::int64_t                version,
        std::vector<unsigned char>& bytes,
        std::size_t                 limit = Options::default_cache_bytes_) const;

    /**
     * @brief Read a sparse historical range without materializing a whole file or switching
     * versions.
     * @param path Absolute path.
     * @param version Workspace snapshot identifier or exact legacy revision.
     * @param buffer Destination for count bytes or null for an empty request.
     * @param count Requested number of bytes.
     * @param offset Nonnegative file offset.
     * @return Transferred bytes or minus one with errno.
     */
    [[nodiscard]] std::int64_t PreadVersion(
        const std::string& path,
        std::int64_t       version,
        void*              buffer,
        std::size_t        count,
        std::int64_t       offset) const;

    /**
     * @brief Enumerate direct children visible at a directory revision.
     * @param path Directory path.
     * @param version Workspace snapshot identifier or exact legacy revision.
     * @param names Output basenames in byte order.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int ReaddirVersion(
        const std::string&        path,
        std::int64_t              version,
        std::vector<std::string>& names) const;

    /**
     * @brief Group retained file revisions by a single logical block number.
     * @param path Absolute regular file path.
     * @param slot Zero-based block number.
     * @param blocks Allocated states newest first. Shared states have the same birth revision.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int
    BlockHistory(const std::string& path, std::int64_t slot, std::vector<Block>& blocks) const;

private:

    /**
     * @brief Resolve and move both paths under the same volume lock.
     * @param path Absolute source path.
     * @param destination Absolute destination path.
     * @param replace Allow replacing an existing destination.
     * @return Zero on success, or -1 with errno set.
     */
    int MoveEntry(const std::string& path, const std::string& destination, bool replace);

    friend class Detail::Lease;
    friend class Detail::WorkspaceCatalog;
    friend class Detail::DoctorScan;

    /**
     * @brief Adopt a counted reference to an already open workspace.
     * @param engine Pinned shared engine.
     */
    explicit Volume(Detail::Engine& engine) noexcept : engine_(&engine) {
    }

    /**
     * @brief Own the edit lock and release all borrowed state before returning.
     * @param fd Open writable descriptor.
     * @param context Callable borrowed until this function returns.
     * @param action Invoke the callback on the calling thread.
     * @return Zero on success or minus one with errno.
     */
    int RunEdit(int fd, const void* context, int (*action)(const void*, FileEdit&));

    /**
     * @brief Invoke a synchronous batch without owning a heap-allocated callback.
     * @param context Borrowed callable address.
     * @param action Callback valid for the duration of the call.
     * @return Zero on success or minus one with errno.
     */
    int RunBatch(const void* context, int (*action)(const void*, Volume&));

    /**
     * @brief Preflight the target, redact retained states and journal pending key revocations.
     * @param path Absolute path within the volume.
     * @param protectedOnly True to require cryptographic key destruction.
     * @param directory Require a directory target and include historical descendants.
     * @return Zero on success, or -1 with errno set.
     */
    int Erase(const std::string& path, bool protectedOnly, bool directory);

    /**
     * @brief Owns descriptors, database and transaction mutex.
     */
    Detail::Engine* engine_;
};

}

#endif
