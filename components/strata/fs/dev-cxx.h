/**
 * @file dev-cxx.h
 * @brief Object-oriented C++20 API for Strata live files and workspace history.
 * @details Create a Workspace, call Open, and check Shutdown before releasing it.
 * A File borrows its workspace. A SnapshotView borrows the same volume without pinning data.
 * See ../OPTIONS.md for configuration and ../../../benchmark/strata/dev-cxx.cc for examples.
 */

#ifndef STRATA_FS_DEV_CXX_H
#define STRATA_FS_DEV_CXX_H

#include "dev-file.h"
#include "dev.doctor.h"
#include "snapshot-view.h"
#include "workspace-volume.h"

namespace XOS::Strata::Dev {

/**
 * @brief Own one volume and expose typed status results for workspace operations.
 * @details Keep this object alive until all files, views and concurrent users finish.
 * Ordinary writes can be buffered. Check Flush, File::Sync or Shutdown for durability.
 */
class Workspace {
public:

    /**
     * @brief Construct a closed workspace with optional external key storage.
     * @param keys Borrowed key provider, or null to disable protected creation.
     */
    explicit Workspace(KeyStore* keys = nullptr) : volume_(keys) {
    }

    Workspace(const Workspace&)            = delete;
    Workspace& operator=(const Workspace&) = delete;

    /**
     * @brief Create a missing volume or open an existing one for exclusive use.
     * @param file Host container path.
     * @param options Creation and session options matching the on-disk format.
     * @return SUCCESS or an open or recovery error.
     */
    [[nodiscard]] Status Open(const std::filesystem::path& file, const Options& options = {}) {
        return Result(volume_.Attach(file, options));
    }

    /**
     * @brief Create and open an independent root in an existing workspace volume.
     * @param volume Open multi-workspace file.
     * @param name New directory name.
     * @param options Independent LOG settings.
     * @return Typed creation result.
     */
    [[nodiscard]] Status
    Create(WorkspaceVolume& volume, const std::string& name, const Options& options = {}) {
        return volume.CreateWorkspace(name, *this, options);
    }

    /**
     * @brief Attach this fresh session to a named workspace in an open volume.
     * @param volume Open multi-workspace file.
     * @param name Existing directory name.
     * @param options Session policy.
     * @return Typed open result without implicit creation.
     */
    [[nodiscard]] Status
    Open(WorkspaceVolume& volume, const std::string& name, const Options& options = {}) {
        return volume.OpenWorkspace(name, *this, options);
    }

    /**
     * @brief Access advanced operations such as Posix sessions and explicit transactions.
     * @return Borrowed native volume, valid for this workspace's lifetime.
     */
    [[nodiscard]] Volume& Native() noexcept {
        return volume_;
    }

    /**
     * @brief Select a retained read-only view without switching the workspace.
     * @param version Positive snapshot ID from GetVersions.
     * @return Borrowed view. Each operation checks whether the selection still exists.
     */
    [[nodiscard]] SnapshotView At(std::int64_t version) const& noexcept {
        return SnapshotView(volume_, version);
    }

    SnapshotView At(std::int64_t version) const&& = delete;

    /**
     * @brief Replace all bytes as one checked transaction, creating the file if needed.
     * @param path Absolute regular file path.
     * @param bytes Borrowed input, empty to clear the file.
     * @return SUCCESS after publication or a storage error. Use File for buffered updates.
     */
    [[nodiscard]] Status WriteFile(const std::string& path, std::span<const unsigned char> bytes);

    /**
     * @brief Replace a file with text in one checked transaction.
     * @param path Absolute regular file path.
     * @param text Borrowed input, including any embedded zero bytes.
     * @return SUCCESS after publication or a storage error.
     */
    [[nodiscard]] Status WriteFile(const std::string& path, std::string_view text) {
        return WriteFile(
            path, std::span(reinterpret_cast<const unsigned char*>(text.data()), text.size()));
    }

    /**
     * @brief Inspect the persistent snapshot limit for the whole workspace.
     * @param limit Receives the maximum number of retained snapshots on success.
     * @return SUCCESS or a settings error.
     */
    [[nodiscard]] Status GetRetention(std::int64_t& limit) const {
        Options    options;
        const auto status = GetSettings(options);
        if (status == Status::SUCCESS) {
            limit = options.retention_;
        }
        return status;
    }

    /**
     * @brief Inspect effective persistent and session options.
     * @param options Receives current settings.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status GetSettings(Options& options) const {
        return Result(volume_.Settings(options));
    }

    /**
     * @brief Inspect the current size tier after any per-workspace cap.
     * @param bytes Receives the content cache ceiling, excluding metadata and writeback.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status GetCacheBudget(std::int64_t& bytes) const {
        return Result(volume_.CacheBudget(bytes));
    }

    /**
     * @brief Inspect allocation, cached metadata and pending WAL transactions.
     * @param space Receives current space counters.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status GetUsage(Space& space) const {
        return Result(volume_.Usage(space));
    }

    /**
     * @brief Count buffered bytes which have not reached a transaction.
     * @param bytes Receives the current pending byte count.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status PendingBytes(std::int64_t& bytes) const {
        return Result(volume_.PendingBytes(bytes));
    }

    /**
     * @brief Change the session ceiling for the host container.
     * @param bytes Physical byte limit or zero to remove the ceiling.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status SetCapacity(std::int64_t bytes) {
        return Result(volume_.SetCapacity(bytes));
    }

    /**
     * @brief Create one directory under an existing parent.
     * @param path Absolute name inside the volume.
     * @param mode Initial permissions.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status CreateDirectory(const std::string& path, int mode = 0755) {
        return Result(volume_.Mkdir(path, mode));
    }

    /**
     * @brief List the live directory entries.
     * @param path Absolute name inside the volume.
     * @param names Receives the entry names.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status List(const std::string& path, std::vector<std::string>& names) const {
        return Result(volume_.Readdir(path, names));
    }

    /**
     * @brief Inspect a live entry.
     * @param path Absolute name inside the volume.
     * @param info Receives live metadata.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status Stat(const std::string& path, Version& info) const {
        return Result(volume_.Stat(path, info));
    }

    /**
     * @brief Read a complete live file. For large data use File::ReadAt.
     * @param path Absolute name inside the volume.
     * @param bytes Receives the full live contents.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status ReadFile(const std::string& path, std::vector<unsigned char>& bytes)
        const {
        return Result(volume_.ReadFile(path, bytes));
    }

    /**
     * @brief Resize a live file without affecting retained versions.
     * @param path Absolute name inside the volume.
     * @param size New length in bytes.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status Truncate(const std::string& path, std::int64_t size) {
        return Result(volume_.Truncate(path, size));
    }

    /**
     * @brief Move the live entry and preserve its identity.
     * @param path Absolute name inside the volume.
     * @param destination New absolute name in the same volume.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status Rename(const std::string& path, const std::string& destination) {
        return Result(volume_.Rename(path, destination));
    }

    /**
     * @brief Unlink a live file while preserving retained history.
     * @param path Absolute name inside the volume.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status RemoveFile(const std::string& path) {
        return Result(volume_.Unlink(path));
    }

    /**
     * @brief Remove an empty live directory.
     * @param path Absolute name inside the volume.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status RemoveDirectory(const std::string& path) {
        return Result(volume_.Rmdir(path));
    }

    /**
     * @brief Search the live namespace by name.
     * @param path Absolute name inside the volume.
     * @param term Name substring.
     * @param matches Receives matching paths.
     * @param limit Maximum number of results.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status Search(
        const std::string&        path,
        const std::string&        term,
        std::vector<std::string>& matches,
        std::size_t               limit = 100) const {
        return Result(volume_.Search(path, term, matches, limit));
    }

    /**
     * @brief Clone a live or historical file into a new live path.
     * @param source Name in the selected view.
     * @param destination New absolute name in the same volume.
     * @param version Snapshot ID or zero for the live file.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status
    CloneFile(const std::string& source, const std::string& destination, std::int64_t version = 0) {
        return Dev::CloneFile(volume_, source, destination, version);
    }

    /**
     * @brief Enumerate current branch heads in name order under one read lock.
     * @param branches Receives one page of branch records.
     * @param query Prefix filters, page size and exclusive cursor.
     * @param next Optional next cursor, empty at the end.
     * @return SUCCESS or a typed error.
     */
    [[nodiscard]] Status ListBranches(
        std::vector<Branch>& branches,
        const BranchQuery&   query = {},
        std::string*         next  = nullptr) const {
        return Result(volume_.ListBranches(branches, query, next));
    }

    /**
     * @brief Inspect one retained head and its checkout status.
     * @param name Branch name, including main.
     * @param branch Receives the checked reference.
     * @return SUCCESS or a typed error.
     */
    [[nodiscard]] Status GetBranch(const std::string& name, Branch& branch) const {
        return Result(volume_.GetBranch(name, branch));
    }

    /**
     * @brief Create a new branch without copying or switching the workspace.
     * @param name New name, at most 255 bytes.
     * @param from Source branch.
     * @param at Retained snapshot or publication node in the source history, zero for its tip.
     * @return SUCCESS or a typed error.
     */
    [[nodiscard]] Status
    ForkBranch(const std::string& name, const std::string& from = "main", std::int64_t at = 0) {
        return Result(volume_.ForkBranch(name, from, at));
    }

    /**
     * @brief Select a branch for subsequent work. Dirty workspaces are refused.
     * @param name Existing branch. New versions advance only this head.
     * @return SUCCESS or a typed error.
     */
    [[nodiscard]] Status CheckoutBranch(const std::string& name) {
        return Result(volume_.CheckoutBranch(name));
    }

    /**
     * @brief Retire an inactive branch until compaction releases its name.
     * @param name Branch other than main.
     * @param expected Optional expected head.
     * @return SUCCESS or a typed error.
     */
    [[nodiscard]] Status RemoveBranch(const std::string& name, std::int64_t expected = 0) {
        return Result(volume_.RemoveBranch(name, expected));
    }

    /**
     * @brief Merge source into a branch or a new destination without partial conflict writes.
     * @details Success makes the result visible. Check Flush before relying on durability.
     * @param destination Existing destination. Main requires a separate output branch.
     * @param source Branch supplying changes.
     * @param result Receives head, ancestry and conflict details.
     * @param options Expected head, output branch, message and grouped resolution policy.
     * @return SUCCESS or a typed error.
     */
    [[nodiscard]] Status MergeBranch(
        const std::string&   destination,
        const std::string&   source,
        BranchResult&        result,
        const BranchOptions& options = {}) {
        return Result(volume_.MergeBranch(destination, source, result, options));
    }

    /**
     * @brief Advance main to a retained source commit with an optional stale-head check.
     * @param source Branch other than main.
     * @param result Receives publication details, including the observed head on conflict.
     * @param options Expected main head, source commit and explicit overwrite policy.
     * @return SUCCESS or a typed error.
     */
    [[nodiscard]] Status PublishBranch(
        const std::string&   source,
        BranchResult&        result,
        const BranchOptions& options = {}) {
        return Result(volume_.PublishBranch(source, result, options));
    }

    /**
     * @brief Publish a workspace snapshot when the content or namespace changed.
     * @param version Receives the new ID only on success.
     * @param label Optional label of up to 255 bytes.
     * @param message Optional description of up to 8192 bytes.
     * @return SUCCESS, NO_CHANGES or a storage error.
     */
    [[nodiscard]] Status CreateVersion(
        std::int64_t&      version,
        const std::string& label   = {},
        const std::string& message = {}) {
        return Dev::CreateVersion(volume_, version, label, message);
    }

    /**
     * @brief Test for unsaved edits using the same baseline as snapshot creation.
     * @param changed Receives the result only on success. No version is created or pruned.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status HasChanges(bool& changed) const {
        return Result(volume_.HasChanges(changed));
    }

    /**
     * @brief Read the working tree cursor and edit state under one engine lock.
     * @param changed Receives whether saving would create a version.
     * @param baseline Receives the checked-out version, zero before the first save.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status GetVersionState(bool& changed, std::int64_t& baseline) const {
        return Result(volume_.GetVersionState(changed, baseline));
    }

    /**
     * @brief Read the working tree state and count its net edits.
     * @param changed Whether the workspace has unsaved edits.
     * @param baseline Checked out snapshot ID or zero.
     * @param differences Net changed paths, minus one before the first save.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status
    GetVersionState(bool& changed, std::int64_t& baseline, std::int64_t& differences) const {
        return Result(volume_.GetVersionState(changed, baseline, differences));
    }

    /**
     * @brief List all retained snapshots of this workspace.
     * @param versions Receives newest-first snapshot descriptions.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status GetVersions(std::vector<Snapshot>& versions) const {
        return Dev::GetVersions(volume_, versions);
    }

    /**
     * @brief Read the retained versions and matching graph links in one view.
     * @param versions Receives immutable markers in descending order.
     * @param parents Receives first and merge parent IDs with zero for absent links.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status GetVersionGraph(
        std::vector<Snapshot>&                              versions,
        std::vector<std::pair<std::int64_t, std::int64_t>>& parents) const {
        return Result(volume_.SnapshotGraph(versions, parents));
    }

    /**
     * @brief Keep only the newest snapshots and persist the limit for future versions.
     * @param limit Positive count excluding the live workspace.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status SetRetention(std::int64_t limit) {
        return Dev::SetRetention(volume_, limit);
    }

    /**
     * @brief Compare retained paths without changing the live workspace.
     * @param from First snapshot ID.
     * @param to Second snapshot ID.
     * @param paths Receives the changed paths.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status
    DiffVersions(std::int64_t from, std::int64_t to, std::vector<std::string>& paths) const {
        return Dev::DiffVersions(volume_, from, to, paths);
    }

    /**
     * @brief Sample changed paths with bounded marker and content comparison work.
     * @param from First retained version.
     * @param to Second retained version.
     * @param paths Receives sorted proven differences from the examined markers.
     * @param more True if inspection stopped early. Use DiffVersions for the complete set.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status PreviewDiff(
        std::int64_t              from,
        std::int64_t              to,
        std::vector<std::string>& paths,
        bool&                     more) const {
        return Result(volume_.PreviewDiff(from, to, paths, more));
    }

    /**
     * @brief Switch the entire workspace and discard unsaved changes.
     * @param version Retained workspace version.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status Rollback(std::int64_t version) {
        return Dev::Rollback(volume_, version);
    }

    /**
     * @brief Follow a file across renames, starting at the live or last known name.
     * @param path Absolute name inside the volume.
     * @param versions Receives newest-first historical locations.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status GetFileHistory(const std::string& path, std::vector<FileVersion>& versions)
        const {
        return Dev::GetFileHistory(volume_, path, versions);
    }

    /**
     * @brief List retained entries under one name, including replacements.
     * @param path Absolute name inside the volume.
     * @param versions Receives newest-first path records.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status GetPathHistory(const std::string& path, std::vector<Version>& versions)
        const {
        return Result(volume_.History(path, versions));
    }

    /**
     * @brief Read a bounded range using the historical name, even after a rename.
     * @param file Historical location from GetFileHistory.
     * @param output Borrowed destination.
     * @param copied Receives the count or zero on error.
     * @param offset Byte position within the historical file.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status ReadFileVersion(
        const FileVersion&       file,
        std::span<unsigned char> output,
        std::size_t&             copied,
        std::int64_t             offset = 0) const {
        return Dev::ReadFileVersion(volume_, file, output.data(), output.size(), offset, copied);
    }

    /**
     * @brief Stream a retained version to a new plaintext file on the host.
     * @param file Historical location from GetFileHistory.
     * @param destination Host filename which must not exist.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status ExportFileVersion(
        const FileVersion&           file,
        const std::filesystem::path& destination) const {
        return Dev::ExportFileVersion(volume_, file, destination);
    }

    /**
     * @brief Create a regular file using an independent external key.
     * @param path Absolute name inside the volume.
     * @param mode Initial permissions.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status CreateProtected(const std::string& path, int mode = 0600) {
        return Result(volume_.CreateProtected(path, mode));
    }

    /**
     * @brief Revoke a closed protected file across all versions.
     * @param path Absolute name inside the volume.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status ShredFile(const std::string& path) {
        return Dev::ShredFile(volume_, path);
    }

    /**
     * @brief Revoke a closed protected subtree across all versions.
     * @param path Absolute name inside the volume.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status ShredDirectory(const std::string& path) {
        return Dev::ShredDirectory(volume_, path);
    }

    /**
     * @brief Retry incomplete external key revocation.
     * @param path Absolute name inside the volume.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status ResumeShred(const std::string& path) {
        return Dev::ResumeShred(volume_, path);
    }

    /**
     * @brief Request asynchronous reclamation.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status TriggerGc() {
        return Dev::TriggerGc(volume_);
    }

    /**
     * @brief Wait for previously requested reclamation.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status WaitForGc() {
        return Dev::WaitForGc(volume_);
    }

    /**
     * @brief Queue a bounded background maintenance pass.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status TriggerMaintenance() {
        return Dev::TriggerMaintenance(volume_);
    }

    /**
     * @brief Wait for previously requested maintenance.
     * @param more Optional output for remaining work.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status WaitForMaintenance(bool* more = nullptr) {
        return Dev::WaitForMaintenance(volume_, more);
    }

    /**
     * @brief Reclaim unused pages and attempt to shorten the container.
     * @param pages SQLite page budget, or zero for all free pages.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status Reclaim(std::int64_t pages = 0) {
        return Result(volume_.Reclaim(pages));
    }

    /**
     * @brief Run a single logical maintenance slice without draining the entire queue.
     * @param more Receives the continuation flag.
     * @return Typed result for the completed slice.
     */
    [[nodiscard]] Status Compact(bool& more) {
        return Dev::Compact(volume_, more);
    }

    /**
     * @brief Synchronously finish compaction, releasing the lock between slices.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status Compact() {
        return Result(volume_.Compact());
    }

    /**
     * @brief Check extent mappings, checksums and reachable ordinary content.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status VerifyStorage() const {
        return Dev::VerifyStorage(volume_);
    }

    /**
     * @brief Wait for pending data, metadata and WAL publication.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status Flush() {
        return Dev::Flush(volume_);
    }

    /**
     * @brief Request coordinated asynchronous shutdown.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status RequestShutdown() {
        return Dev::RequestShutdown(volume_);
    }

    /**
     * @brief Wait for asynchronous shutdown and collect its result.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status WaitForShutdown() {
        return Dev::WaitForShutdown(volume_);
    }

    /**
     * @brief Finish pending work and wait for a durable close.
     * @return SUCCESS or the corresponding storage error.
     */
    [[nodiscard]] Status Shutdown() {
        return Dev::Shutdown(volume_);
    }

    /**
     * @brief Check whether all shutdown work has completed successfully.
     * @return True when the owner can safely exit.
     */
    [[nodiscard]] bool CanExit() const noexcept {
        return volume_.CanExit();
    }

private:

    /**
     * @brief Translate a zero-or-error volume operation immediately after the call.
     * @param result Native return value.
     * @return SUCCESS for zero, otherwise the typed native error.
     */
    static Status Result(int result) noexcept {
        return result == 0 ? Status::SUCCESS : Detail::Failure();
    }

    /**
     * @brief Sole owner of the engine and its worker.
     */
    Volume volume_;
};

}

#endif
