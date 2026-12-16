/**
 * @file workspace-volume.h
 * @brief One physical LOG container with independently recoverable, mountable workspaces.
 */

#ifndef STRATA_FS_WORKSPACE_VOLUME_H
#define STRATA_FS_WORKSPACE_VOLUME_H

#include "volume.h"

namespace XOS::Strata::Dev {

class Workspace;
enum class Status : std::uint8_t;

/**
 * @brief Own the unversioned directory of a multi-workspace file.
 * @details Each successful open binds an ordinary Workspace with its own root, history,
 * branches, handles and mount lease. Decoded cache space and scheduling are shared. Names are
 * case-sensitive and unique per file.
 */
class WorkspaceVolume {
public:

    /**
     * @brief Prepare a closed directory.
     */
    WorkspaceVolume() noexcept;

    /**
     * @brief Release ownership. Active workspaces keep the physical file alive.
     */
    ~WorkspaceVolume();

    WorkspaceVolume(const WorkspaceVolume&)            = delete;
    WorkspaceVolume& operator=(const WorkspaceVolume&) = delete;

    /**
     * @brief Exclusively open or initialize a multi-workspace LOG file.
     * @param path Host filename. Ordinary single-workspace files are never converted.
     * @param cache Default follows the volume size. Other byte limits cap the tier. Zero disables
     * it.
     * @param pages Shared metadata page cache limit in bytes, rounded down to whole MiB.
     * @param interval Physical collection period in milliseconds. Zero selects manual only.
     * @return SUCCESS or a typed format, locking or storage error.
     */
    [[nodiscard]] Status Open(
        const std::filesystem::path& path,
        std::int64_t                 cache    = Options::default_cache_bytes_,
        std::int64_t                 pages    = Options::default_metadata_cache_bytes_,
        std::int64_t                 interval = Options::default_gc_interval_ms_);

    /**
     * @brief Initialize a workspace on a caller-owned native volume.
     * @param name Unique workspace name.
     * @param output Fresh volume for POSIX or functional API users.
     * @param options Independent LOG settings.
     * @return Typed creation status.
     */
    [[nodiscard]] Status
    CreateWorkspace(const std::string& name, Volume& output, const Options& options = {});

    /**
     * @brief Bind a native volume to an existing workspace.
     * @param name Existing workspace name.
     * @param output Fresh volume for POSIX or functional API users.
     * @param options Session policy.
     * @return Typed open status.
     */
    [[nodiscard]] Status
    OpenWorkspace(const std::string& name, Volume& output, const Options& options = {});

    /**
     * @brief Publish a new empty workspace and return its open session.
     * @param name Unique name of 1 to 255 bytes without path separators.
     * @param output Fresh, unopened workspace.
     * @param options Independent LOG geometry, retention and runtime limits.
     * @return SUCCESS only after the new root and directory entry are durable.
     */
    [[nodiscard]] Status
    CreateWorkspace(const std::string& name, Workspace& output, const Options& options = {});

    /**
     * @brief Create a closed workspace for a later independent open.
     * @param name New unique name.
     * @param options Independent LOG geometry and initial settings.
     * @return SUCCESS after publication and checked close.
     */
    [[nodiscard]] Status CreateWorkspace(const std::string& name, const Options& options = {});

    /**
     * @brief Bind an existing workspace without implicitly creating it.
     * @param name Current directory name.
     * @param output Fresh, unopened workspace.
     * @param options Session policy applied when reopening the stored geometry.
     * @return SUCCESS, NOT_FOUND, BUSY or another typed error.
     */
    [[nodiscard]] Status
    OpenWorkspace(const std::string& name, Workspace& output, const Options& options = {});

    /**
     * @brief Borrow a live workspace without opening an inactive one.
     * @param name Current workspace name.
     * @param output Fresh, unopened handle. Destroy it to release this reference.
     * @return SUCCESS, NOT_FOUND when inactive, or a typed error.
     */
    [[nodiscard]] Status ShareWorkspace(const std::string& name, Workspace& output);

    /**
     * @brief Return a consistent, lexically ordered copy of the live directory.
     * @param names Replaced only after a successful scan.
     * @return SUCCESS or a typed error.
     */
    [[nodiscard]] Status ListWorkspaces(std::vector<std::string>& names) const;

    /**
     * @brief Read the immutable catalog identifier used across workspace renames.
     * @param name Current workspace name.
     * @param id Receives a positive identifier on success.
     * @return SUCCESS or the typed lookup failure.
     */
    [[nodiscard]] Status WorkspaceId(const std::string& name, std::int64_t& id) const;

    /**
     * @brief Change the directory name without changing an open workspace's identity.
     * @param from Current name.
     * @param to New unique name. Existing destinations are never replaced.
     * @return SUCCESS after the directory change is durable.
     */
    [[nodiscard]] Status RenameWorkspace(const std::string& from, const std::string& to);

    /**
     * @brief Permanently remove a closed workspace and its complete version history.
     * @param name Existing name. Deletion has no undo and is not a secure media erase.
     * @return BUSY while open, SUCCESS after durable removal or another typed error.
     */
    [[nodiscard]] Status DeleteWorkspace(const std::string& name);

    /**
     * @brief Run one synchronous physical compaction slice, moving at most one MiB.
     * @param more True when the scan has not finished or a busy extent was skipped.
     * @return SUCCESS or a checked storage error. No workspace is closed or rolled back.
     */
    [[nodiscard]] Status Compact(bool& more);

    /**
     * @brief Release the physical lock after every workspace has closed.
     * @return BUSY if a session remains open, otherwise the storage result.
     */
    [[nodiscard]] Status Shutdown();

    /**
     * @brief Queue writeback, GC and compaction slices on the shared scheduler.
     * @return Typed submission result. Concurrent posts may coalesce.
     */
    [[nodiscard]] Status TriggerMaintenance();

    /**
     * @brief Wait for the requested physical and logical maintenance slices.
     * @param more Optional output indicating further work at the time of inspection.
     * @return First reported failure, or SUCCESS.
     */
    [[nodiscard]] Status WaitForMaintenance(bool* more = nullptr);

    /**
     * @brief Request volume-wide writeback and garbage collection.
     * @return Typed submission result.
     */
    [[nodiscard]] Status TriggerGc() {
        return TriggerMaintenance();
    }

    /**
     * @brief Join the previously submitted collection passes.
     * @return First maintenance error, or SUCCESS.
     */
    [[nodiscard]] Status WaitForGc() {
        return WaitForMaintenance();
    }

    /**
     * @brief Query the shared content cache ceiling after the latest volume publication.
     * @return Budget in bytes. CacheReserved can temporarily exceed it while writers drain.
     */
    [[nodiscard]] std::int64_t CacheBudget() const noexcept;

    /**
     * @brief Inspect the aggregate decoded content allowance held by active workspaces.
     * @return Reserved bytes. This excludes dirty journals, metadata and application memory.
     */
    [[nodiscard]] std::int64_t CacheReserved() const noexcept;

    /**
     * @brief Inspect the combined directory and workspace metadata page pool.
     * @return Bytes charged for cached B+ tree slabs, excluding transaction buffers.
     */
    [[nodiscard]] std::int64_t MetadataCacheReserved() const noexcept;

private:

    friend class XOS::Strata::Detail::WorkspaceCatalog;
    /**
     * @brief One directory reference in addition to those held by open workspace streams.
     */
    XOS::Strata::Detail::WorkspaceCatalog* catalog_ = nullptr;
};

}

#endif
