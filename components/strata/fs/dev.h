/**
 * @file dev.h
 * @brief Public C++20 entry point for the Strata single-file filesystem.
 * @details Link the strata target and include <components/strata/fs/dev.h>.
 * Configure Options before Volume::Attach. Use absolute paths with Volume or
 * create a Posix session for relative paths and a separate descriptor namespace.
 * Keep the volume alive until all sessions and callbacks have finished.
 *
 * Check negative results and errno. In workspace mode, use Flush or Volume::Fsync
 * for a checked durability boundary including pending namespace mutations. Closing
 * an empty file can leave its name pending. Use CreateSnapshot and Rollback on the whole
 * volume and pass Version::snapshot_ from History to historical read operations.
 *
 * Dev returns typed status values for workspace history, export and erasure operations.
 * Multi-workspace files use OpenWorkspaceVolume followed by CreateWorkspace or
 * OpenWorkspace on a separate Volume for each independent root and version graph.
 * The database and cache implementation remain private.
 */

#ifndef STRATA_FS_DEV_H
#define STRATA_FS_DEV_H

#include "block.h"
#include "file-edit.h"
#include "file-version.h"
#include "key-store.h"
#include "options.h"
#include "posix.h"
#include "space.h"
#include "version.h"
#include "volume.h"
#include "workspace.h"
#include "workspace-volume.h"

#include <cerrno>
#include <fcntl.h>

namespace XOS::Strata::Dev {

/**
 * @brief Public development API outcomes. The original errno remains available on failure.
 */
enum class Status : std::uint8_t {
    /**
     * @brief The requested operation completed.
     */
    SUCCESS,

    /**
     * @brief The workspace has no net changes to publish.
     */
    NO_CHANGES,

    /**
     * @brief Metadata was redacted but the original vault still has pending work.
     */
    REVOCATION_PENDING,

    /**
     * @brief A path, version or pending operation was not found.
     */
    NOT_FOUND,

    /**
     * @brief The requested host destination already exists.
     */
    ALREADY_EXISTS,

    /**
     * @brief A path, version selector or label is invalid.
     */
    INVALID_ARGUMENT,

    /**
     * @brief The path or one of its components is too long.
     */
    PATH_TOO_LONG,

    /**
     * @brief An open handle, live alias or active transaction prevents the operation.
     */
    BUSY,

    /**
     * @brief A file was supplied where a directory was required.
     */
    NOT_DIRECTORY,

    /**
     * @brief A directory was supplied where a file was required.
     */
    IS_DIRECTORY,

    /**
     * @brief The volume, selected content or host lacks the required support.
     */
    UNSUPPORTED,

    /**
     * @brief The requested operation or key access was denied.
     */
    ACCESS_DENIED,

    /**
     * @brief The volume has not been opened or the connection is unusable.
     */
    NOT_OPEN,

    /**
     * @brief The volume or host cannot allocate enough disk space.
     */
    NO_SPACE,

    /**
     * @brief An allocation failed.
     */
    NO_MEMORY,

    /**
     * @brief A storage, integrity or provider error occurred.
     */
    IO_ERROR,

    /**
     * @brief The requested file exceeds a configured size or read limit.
     */
    TOO_LARGE,

    /**
     * @brief A branch head changed or both branches changed the same path incompatibly.
     */
    CONFLICT,

    /**
     * @brief An asynchronous operation stopped at a safe cancellation point.
     */
    CANCELLED,

    /**
     * @brief The recovered view is readable but a redundant root needs repair.
     */
    NEEDS_REPAIR
};

namespace Detail {

/**
 * @brief Classify the last failed volume call without clearing its detailed errno.
 * @return Typed outcome for the public development API.
 */
[[nodiscard]] inline Status Failure() noexcept {
    switch (errno) {
    case ECANCELED:    return Status::CANCELLED;
    case EAGAIN:       return Status::CONFLICT;
    case EALREADY:     return Status::NO_CHANGES;
    case EINPROGRESS:  return Status::REVOCATION_PENDING;
    case ENOENT:       return Status::NOT_FOUND;
    case EEXIST:       return Status::ALREADY_EXISTS;
    case EINVAL:       return Status::INVALID_ARGUMENT;
    case ENAMETOOLONG: return Status::PATH_TOO_LONG;
    case EBUSY:        return Status::BUSY;
    case ENOTDIR:      return Status::NOT_DIRECTORY;
    case EISDIR:       return Status::IS_DIRECTORY;
    case ENOTSUP:      return Status::UNSUPPORTED;
    case EPERM:
    case EACCES:       return Status::ACCESS_DENIED;
    case EBADF:        return Status::NOT_OPEN;
    case ENOSPC:       return Status::NO_SPACE;
    case ENOMEM:       return Status::NO_MEMORY;
    case EFBIG:        return Status::TOO_LARGE;
    default:           return Status::IO_ERROR;
    }
}

}

/**
 * @brief Open or create a single-file directory of independent LOG workspaces.
 * @param volume Directory owner.
 * @param path Multi-workspace host file.
 * @param cache Default follows the volume size. Other byte limits cap the shared tier.
 * @param pages Shared metadata page cache limit in bytes, rounded down to whole MiB.
 * @param interval Physical collection period in milliseconds, zero for manual only.
 * @return Typed open status.
 */
[[nodiscard]] inline Status OpenWorkspaceVolume(
    WorkspaceVolume&             volume,
    const std::filesystem::path& path,
    std::int64_t                 cache    = Options::default_cache_bytes_,
    std::int64_t                 pages    = Options::default_metadata_cache_bytes_,
    std::int64_t                 interval = Options::default_gc_interval_ms_) {
    return volume.Open(path, cache, pages, interval);
}

/**
 * @brief Create and open a new filesystem in the physical volume.
 * @param volume Open directory.
 * @param name Unique directory entry.
 * @param output Fresh child volume with its own version history.
 * @param options Independent geometry and session policy.
 * @return Typed creation status.
 */
[[nodiscard]] inline Status CreateWorkspace(
    WorkspaceVolume&   volume,
    const std::string& name,
    Volume&            output,
    const Options&     options = {}) {
    return volume.CreateWorkspace(name, output, options);
}

/**
 * @brief Publish a new workspace without keeping it open.
 * @param volume Open directory.
 * @param name Unique directory entry.
 * @param options Independent geometry and session policy.
 * @return Typed creation and close status.
 */
[[nodiscard]] inline Status
CreateWorkspace(WorkspaceVolume& volume, const std::string& name, const Options& options = {}) {
    return volume.CreateWorkspace(name, options);
}

/**
 * @brief Reopen an existing named workspace without creating a missing one.
 * @param volume Open directory.
 * @param name Current workspace name.
 * @param output Fresh native volume for this workspace.
 * @param options Session settings for this open.
 * @return Typed open status.
 */
[[nodiscard]] inline Status OpenWorkspace(
    WorkspaceVolume&   volume,
    const std::string& name,
    Volume&            output,
    const Options&     options = {}) {
    return volume.OpenWorkspace(name, output, options);
}

/**
 * @brief List all published workspace names in byte order.
 * @param volume Open directory.
 * @param names Caller-owned results.
 * @return Typed enumeration status.
 */
[[nodiscard]] inline Status ListWorkspaces(
    const WorkspaceVolume&    volume,
    std::vector<std::string>& names) {
    return volume.ListWorkspaces(names);
}

/**
 * @brief Advance logical compaction by one slice.
 * @param volume Standalone or shared workspace engine.
 * @param more Receives the continuation indication.
 * @return Typed status for the current stage.
 */
[[nodiscard]] inline Status Compact(Volume& volume, bool& more) {
    return volume.Compact(more) == 0 ? Status::SUCCESS : Detail::Failure();
}

/**
 * @brief Rename without changing the workspace identity or creating a version.
 * @param volume Open directory.
 * @param from Existing name.
 * @param to Unused destination name.
 * @return Typed rename status.
 */
[[nodiscard]] inline Status
RenameWorkspace(WorkspaceVolume& volume, const std::string& from, const std::string& to) {
    return volume.RenameWorkspace(from, to);
}

/**
 * @brief Permanently remove a closed workspace including its history.
 * @param volume Open directory.
 * @param name Entry to delete, with no rollback or undo.
 * @return BUSY for an active session or the deletion result.
 */
[[nodiscard]] inline Status DeleteWorkspace(WorkspaceVolume& volume, const std::string& name) {
    return volume.DeleteWorkspace(name);
}

/**
 * @brief Run one synchronous slice of physical compaction across workspaces.
 * @param volume Open directory.
 * @param more Receives the continuation flag.
 * @return Checked result of this slice.
 */
[[nodiscard]] inline Status Compact(WorkspaceVolume& volume, bool& more) {
    return volume.Compact(more);
}

/**
 * @brief Release the physical volume after closing all children with Shutdown.
 * @param volume Directory owner.
 * @return BUSY for live children or the checked shutdown status.
 */
[[nodiscard]] inline Status ShutdownWorkspaceVolume(WorkspaceVolume& volume) {
    return volume.Shutdown();
}

/**
 * @brief Request one maintenance pass for open workspaces and the physical volume.
 * @param volume Physical volume owner.
 * @return Typed maintenance result.
 */
[[nodiscard]] inline Status TriggerMaintenance(WorkspaceVolume& volume) {
    return volume.TriggerMaintenance();
}

/**
 * @brief Join maintenance on open workspaces and their shared storage.
 * @param volume Physical volume owner.
 * @param more Optional continuation indication across both layers.
 * @return Typed maintenance result.
 */
[[nodiscard]] inline Status WaitForMaintenance(WorkspaceVolume& volume, bool* more = nullptr) {
    return volume.WaitForMaintenance(more);
}

/**
 * @brief Post volume-wide garbage collection.
 * @param volume Physical volume owner.
 * @return Typed maintenance result.
 */
[[nodiscard]] inline Status TriggerGc(WorkspaceVolume& volume) {
    return volume.TriggerGc();
}

/**
 * @brief Join volume-wide garbage collection.
 * @param volume Physical volume owner.
 * @return Typed maintenance result.
 */
[[nodiscard]] inline Status WaitForGc(WorkspaceVolume& volume) {
    return volume.WaitForGc();
}

/**
 * @brief Stop accepting new work and let the volume worker perform final writeback.
 * @param volume Attached volume kept alive through shutdown.
 * @return SUCCESS when accepted or a failure status.
 */
[[nodiscard]] inline Status RequestShutdown(Volume& volume) {
    return volume.RequestShutdown() == 0 ? Status::SUCCESS : Detail::Failure();
}

/**
 * @brief Wait for a previously requested shutdown without starting a retry.
 * @param volume Volume with a shutdown request.
 * @return SUCCESS after durable closure or the shutdown failure.
 */
[[nodiscard]] inline Status WaitForShutdown(Volume& volume) {
    return volume.WaitForShutdown() == 0 ? Status::SUCCESS : Detail::Failure();
}

/**
 * @brief Stop new work, publish outstanding writes and release the container.
 * @param volume Volume with no active leases. Successful closure is terminal and idempotent.
 * @return SUCCESS when safe to exit or a failure status.
 */
[[nodiscard]] inline Status Shutdown(Volume& volume) {
    return volume.Shutdown() == 0 ? Status::SUCCESS : Detail::Failure();
}

/**
 * @brief Poll shutdown progress without waiting for I/O.
 * @param volume Volume that remains alive through this call.
 * @return True only after durable closure.
 */
[[nodiscard]] inline bool CanExit(const Volume& volume) noexcept {
    return volume.CanExit();
}

/**
 * @brief Publish all previously accepted data and namespace changes before returning.
 * @param volume Attached volume. Keep benchmark-only unsafe mode disabled for durability.
 * @return SUCCESS after the configured commit boundary, or a storage failure.
 */
[[nodiscard]] inline Status Flush(Volume& volume) {
    return volume.Flush() == 0 ? Status::SUCCESS : Detail::Failure();
}

/**
 * @brief Commit pending writes and create a named version of the complete workspace.
 * @param volume Attached volume.
 * @param version Receives the new snapshot identifier after a successful commit.
 * @param label Optional display name, at most 255 bytes.
 * @param message Optional description up to 8192 bytes without embedded NULs.
 * @return SUCCESS, NO_CHANGES or a failure status. Failure leaves version untouched.
 * @details Comparison uses the selected workspace version or the original empty volume.
 * Changes to labels, descriptions or timestamps alone do not produce a new version.
 */
[[nodiscard]] inline Status CreateVersion(
    Volume&            volume,
    std::int64_t&      version,
    const std::string& label   = {},
    const std::string& message = {}) {
    return volume.CreateSnapshot(version, label, message) == 0 ? Status::SUCCESS
                                                               : Detail::Failure();
}

/**
 * @brief Check storage under the volume lock, including live and historical ordinary pages.
 * @param volume Attached volume outside a transaction.
 * @return SUCCESS after verification or UNSUPPORTED if any payload requires a protected key.
 */
[[nodiscard]] inline Status VerifyStorage(const Volume& volume) {
    return volume.VerifyStorage() == 0 ? Status::SUCCESS : Detail::Failure();
}

/**
 * @brief List all retained workspace versions, newest first.
 * @param volume Attached volume.
 * @param versions Receives the identifiers, creation times, labels and descriptions.
 * @return SUCCESS or a failure status.
 */
[[nodiscard]] inline Status GetVersions(const Volume& volume, std::vector<Snapshot>& versions) {
    return volume.Snapshots(versions) == 0 ? Status::SUCCESS : Detail::Failure();
}

/**
 * @brief Compare two retained workspace snapshots without switching the live view.
 * @param volume Attached volume.
 * @param from First retained version.
 * @param to Second retained version.
 * @param paths Receives sorted changed names, including both sides of a rename.
 * @return SUCCESS or a failure status.
 */
[[nodiscard]] inline Status DiffVersions(
    const Volume&             volume,
    std::int64_t              from,
    std::int64_t              to,
    std::vector<std::string>& paths) {
    return volume.Diff(from, to, paths) == 0 ? Status::SUCCESS : Detail::Failure();
}

/**
 * @brief Create an independent file sharing storage with a live or historical source.
 * @param volume Attached volume.
 * @param source Ordinary file inside this volume.
 * @param destination New absolute path in the live workspace.
 * @param version Retained version or zero for the live file.
 * @return SUCCESS or a failure status. Existing files are never overwritten.
 */
[[nodiscard]] inline Status CloneFile(
    Volume&            volume,
    const std::string& source,
    const std::string& destination,
    std::int64_t       version = 0) {
    return volume.CloneFile(source, destination, version) == 0 ? Status::SUCCESS
                                                               : Detail::Failure();
}

/**
 * @brief Follow one file across renamed paths and retained versions.
 * @param volume Attached volume.
 * @param path Live absolute path or last known name.
 * @param versions Receives historical paths and metadata in descending snapshot order.
 * @return SUCCESS or a failure status.
 */
[[nodiscard]] inline Status
GetFileHistory(const Volume& volume, const std::string& path, std::vector<FileVersion>& versions) {
    return volume.FileHistory(path, versions) == 0 ? Status::SUCCESS : Detail::Failure();
}

/**
 * @brief Read a range from one retained file without changing the live workspace.
 * @param volume Attached source volume.
 * @param file Historical locator from GetFileHistory.
 * @param buffer Caller-owned storage for up to count bytes.
 * @param count Buffer capacity.
 * @param offset Nonnegative logical byte position.
 * @param copied Receives the byte count, zero at end of file or on error.
 * @return SUCCESS or a failure status, including NOT_FOUND for an expired view.
 */
[[nodiscard]] inline Status ReadFileVersion(
    const Volume&      volume,
    const FileVersion& file,
    void*              buffer,
    std::size_t        count,
    std::int64_t       offset,
    std::size_t&       copied) {
    auto result = volume.PreadVersion(file.path_, file.info_.snapshot_, buffer, count, offset);
    copied      = result < 0 ? 0 : static_cast<std::size_t>(result);
    return result < 0 ? Detail::Failure() : Status::SUCCESS;
}

/**
 * @brief Copy one retained version to a new host file in bounded chunks.
 * @param volume Attached source volume.
 * @param file Historical locator from GetFileHistory.
 * @param destination New host path. Existing paths are never overwritten.
 * @return SUCCESS after closing the file, or a failure status.
 * @details The exported copy is plaintext and cannot be revoked by shredding the source.
 */
[[nodiscard]] Status ExportFileVersion(
    const Volume&                volume,
    const FileVersion&           file,
    const std::filesystem::path& destination);

/**
 * @brief Keep the newest workspace versions and persist this limit for future versions.
 * @param volume Attached volume.
 * @param limit Positive maximum number of retained versions, excluding the live view.
 * @return SUCCESS after atomic pruning or a failure status. Expired versions cannot be restored.
 */
[[nodiscard]] inline Status SetRetention(Volume& volume, std::int64_t limit) {
    return volume.SetRetention(limit) == 0 ? Status::SUCCESS : Detail::Failure();
}

/**
 * @brief Queue writeback, retired version cleanup, segment reclamation and tail compaction.
 * @param volume Attached volume. Zero timer intervals allow external scheduling.
 * @return SUCCESS when queued. Check WaitForMaintenance for storage errors.
 */
[[nodiscard]] inline Status TriggerMaintenance(Volume& volume) {
    return volume.TriggerMaintenance() == 0 ? Status::SUCCESS : Detail::Failure();
}

/**
 * @brief Wait for manual maintenance requests posted by entry.
 * @param volume Attached volume that must remain alive through this call.
 * @param more Optional output indicating whether another bounded pass can do work.
 * @return SUCCESS after a completed pass or the last observed storage error.
 */
[[nodiscard]] inline Status WaitForMaintenance(Volume& volume, bool* more = nullptr) {
    return volume.WaitForMaintenance(more) == 0 ? Status::SUCCESS : Detail::Failure();
}

/**
 * @brief Queue asynchronous reclamation of unreferenced space on the volume worker.
 * @param volume Attached volume.
 * @return SUCCESS when queued or a failure status. Concurrent requests may coalesce.
 */
[[nodiscard]] inline Status TriggerGc(Volume& volume) {
    return volume.TriggerGc() == 0 ? Status::SUCCESS : Detail::Failure();
}

/**
 * @brief Wait for already requested asynchronous collection passes.
 * @param volume Attached volume that must remain alive through the call.
 * @return SUCCESS on completion or a failure status for the last observed pass.
 */
[[nodiscard]] inline Status WaitForGc(Volume& volume) {
    return volume.WaitForGc() == 0 ? Status::SUCCESS : Detail::Failure();
}

/**
 * @brief Restore one retained workspace version, replacing unsaved changes.
 * @param volume Attached volume.
 * @param version Snapshot identifier from GetVersions.
 * @return SUCCESS or a failure status.
 * @details Commits a selector after draining pending data. Direct path reads honor it
 * immediately. Opening descriptors or using writable indexes projects changed paths.
 */
[[nodiscard]] inline Status Rollback(Volume& volume, std::int64_t version) {
    return volume.Rollback(version) == 0 ? Status::SUCCESS : Detail::Failure();
}

/**
 * @brief Revoke the external key for a closed file created with Volume::CreateProtected.
 * @param volume Attached volume with its original external keystore.
 * @param path Absolute file path. All retained aliases of this file are redacted.
 * @return SUCCESS, UNSUPPORTED for plaintext, REVOCATION_PENDING or a failure status.
 */
[[nodiscard]] inline Status ShredFile(Volume& volume, const std::string& path) {
    return volume.Shred(path) == 0 ? Status::SUCCESS : Detail::Failure();
}

/**
 * @brief Revoke the keys of a closed protected subtree across the live view and snapshots.
 * @param volume Attached volume with its original external keystore.
 * @param path Absolute directory path. Root, open files and mixed plaintext trees are rejected.
 * @return SUCCESS only after all keys are retired, REVOCATION_PENDING or a failure status.
 */
[[nodiscard]] inline Status ShredDirectory(Volume& volume, const std::string& path) {
    return volume.ShredDirectory(path) == 0 ? Status::SUCCESS : Detail::Failure();
}

/**
 * @brief Retry pending external key revocations after an interrupted erasure.
 * @param volume Reopened volume with the same external keystore.
 * @param path Original absolute erasure target. Newly created contents are unaffected.
 * @return SUCCESS, NOT_FOUND if no outstanding records remain, or a failure status.
 */
[[nodiscard]] inline Status ResumeShred(Volume& volume, const std::string& path) {
    return volume.ResumeShred(path) == 0 ? Status::SUCCESS : Detail::Failure();
}

}

#endif
