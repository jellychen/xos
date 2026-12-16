/**
 * @file workspace-volume.cc
 * @brief Typed C++ directory API for independent workspaces sharing one file.
 */

#include "workspace-volume.h"

#include "dev-cxx.h"
#include "workspace-catalog.h"

#include <new>

namespace XOS::Strata::Dev {

namespace {

/**
 * @brief Translate a directory error at the public API boundary.
 * @param error Zero on success or a positive errno.
 * @return A typed developer status.
 */
Status DirectoryResult(int error) noexcept {
    if (!error) {
        return Status::SUCCESS;
    }
    errno = error;
    return Detail::Failure();
}

}

/**
 * @brief Allocate one directory owner without opening a file.
 */
WorkspaceVolume::WorkspaceVolume() noexcept
    : catalog_(new (std::nothrow) XOS::Strata::Detail::WorkspaceCatalog) {
}

/**
 * @brief Drop this reference without closing another user's live workspace.
 */
WorkspaceVolume::~WorkspaceVolume() {
    if (catalog_) {
        catalog_->Abandon();
    }
}

/**
 * @brief Exclusively open or initialize the file's unversioned directory.
 * @param path Host filename.
 * @param cache Shared decoded content allowance.
 * @param pages Shared metadata page cache limit in bytes, rounded down to whole MiB.
 * @param interval Physical collection period in milliseconds, zero for manual only.
 * @return Typed storage result.
 */
Status WorkspaceVolume::Open(
    const std::filesystem::path& path,
    std::int64_t                 cache,
    std::int64_t                 pages,
    std::int64_t                 interval) {
    return DirectoryResult(catalog_ ? catalog_->Open(path, cache, pages, interval) : ENOMEM);
}

/**
 * @brief Initialize an independent filesystem and publish its name.
 * @param name Unique workspace name.
 * @param output Unopened workspace.
 * @param options Geometry and policy for the new filesystem.
 * @return Typed creation result.
 */
Status WorkspaceVolume::CreateWorkspace(
    const std::string& name,
    Workspace&         output,
    const Options&     options) {
    return CreateWorkspace(name, output.Native(), options);
}

/**
 * @brief Bind a new workspace to a caller-owned volume.
 * @param name Unique workspace name.
 * @param output Fresh volume.
 * @param options Geometry and session settings.
 * @return Typed creation result.
 */
Status
WorkspaceVolume::CreateWorkspace(const std::string& name, Volume& output, const Options& options) {
    return DirectoryResult(catalog_ ? catalog_->Attach(name, output, options, true) : ENOMEM);
}

/**
 * @brief Create an empty workspace without retaining a session.
 * @param name Unique workspace name.
 * @param options Geometry and policy for the new filesystem.
 * @return Typed creation or shutdown result.
 */
Status WorkspaceVolume::CreateWorkspace(const std::string& name, const Options& options) {
    Workspace  workspace;
    const auto status = CreateWorkspace(name, workspace, options);
    return status == Status::SUCCESS ? workspace.Shutdown() : status;
}

/**
 * @brief Reopen one named workspace and recover only its own journal.
 * @param name Existing workspace name.
 * @param output Unopened workspace.
 * @param options Session policy.
 * @return Typed open result.
 */
Status
WorkspaceVolume::OpenWorkspace(const std::string& name, Workspace& output, const Options& options) {
    return OpenWorkspace(name, output.Native(), options);
}

/**
 * @brief Reopen an existing workspace on a caller-owned volume.
 * @param name Existing workspace name.
 * @param output Fresh volume.
 * @param options Session policy.
 * @return Typed open result.
 */
Status
WorkspaceVolume::OpenWorkspace(const std::string& name, Volume& output, const Options& options) {
    return DirectoryResult(catalog_ ? catalog_->Attach(name, output, options, false) : ENOMEM);
}

/**
 * @brief Borrow a live workspace without opening an inactive one.
 * @param name Current workspace name.
 * @param output Fresh, unopened handle. Destroy it to release this reference.
 * @return SUCCESS, NOT_FOUND when inactive, or a typed error.
 */
Status WorkspaceVolume::ShareWorkspace(const std::string& name, Workspace& output) {
    return DirectoryResult(catalog_ ? catalog_->Borrow(name, output.Native()) : ENOMEM);
}

/**
 * @brief Copy directory names in byte order.
 * @param names Caller-owned result.
 * @return Typed scan result.
 */
Status WorkspaceVolume::ListWorkspaces(std::vector<std::string>& names) const {
    return DirectoryResult(catalog_ ? catalog_->List(names) : ENOMEM);
}

/**
 * @brief Read the immutable catalog identifier used across workspace renames.
 * @param name Current workspace name.
 * @param id Receives a positive identifier on success.
 * @return SUCCESS or the typed lookup failure.
 */
Status WorkspaceVolume::WorkspaceId(const std::string& name, std::int64_t& id) const {
    return DirectoryResult(catalog_ ? catalog_->Lookup(name, id) : ENOMEM);
}

/**
 * @brief Rename an entry without changing its stream or history.
 * @param from Existing name.
 * @param to Destination that must be unused.
 * @return Typed rename result.
 */
Status WorkspaceVolume::RenameWorkspace(const std::string& from, const std::string& to) {
    return DirectoryResult(catalog_ ? catalog_->Change(from, &to) : ENOMEM);
}

/**
 * @brief Permanently remove a closed workspace without creating a tombstone version.
 * @param name Existing workspace.
 * @return Typed deletion result.
 */
Status WorkspaceVolume::DeleteWorkspace(const std::string& name) {
    return DirectoryResult(catalog_ ? catalog_->Change(name, nullptr) : ENOMEM);
}

/**
 * @brief Perform one resumable physical move without changing logical coordinates.
 * @param more Receives the continuation flag.
 * @return Typed busy, storage or completion status.
 */
Status WorkspaceVolume::Compact(bool& more) {
    return DirectoryResult(catalog_ ? catalog_->Compact(more) : ENOMEM);
}

/**
 * @brief Check for open sessions before releasing the host file.
 * @return Typed close result.
 */
Status WorkspaceVolume::Shutdown() {
    return DirectoryResult(catalog_ ? catalog_->Shutdown() : ENOMEM);
}

/**
 * @brief Coalesce pending maintenance on the volume worker.
 * @return Typed submission result.
 */
Status WorkspaceVolume::TriggerMaintenance() {
    return DirectoryResult(catalog_ ? catalog_->Maintain(false) : ENOMEM);
}

/**
 * @brief Join active collection generations without holding directory locks.
 * @param more Optional indication that a later pass can make progress.
 * @return Typed completion result.
 */
Status WorkspaceVolume::WaitForMaintenance(bool* more) {
    return DirectoryResult(catalog_ ? catalog_->Maintain(true, more) : ENOMEM);
}

/**
 * @brief Inspect the shared content cache tier independently of grants in use.
 * @return Current volume ceiling in bytes, zero without a directory.
 */
std::int64_t WorkspaceVolume::CacheBudget() const noexcept {
    return catalog_ ? catalog_->CacheBudget() : 0;
}

/**
 * @brief Read the volume-wide logical content cache reservation.
 * @return Total currently granted bytes.
 */
std::int64_t WorkspaceVolume::CacheReserved() const noexcept {
    return catalog_ ? catalog_->Reserved() : 0;
}

/**
 * @brief Observe the aggregate allocation of B+ tree cache slabs.
 * @return Allocated slab bytes.
 */
std::int64_t WorkspaceVolume::MetadataCacheReserved() const noexcept {
    return catalog_ ? catalog_->PageBytes() : 0;
}

}
