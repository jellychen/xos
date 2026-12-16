/**
 * @file mount.h
 * @brief Optional host integration for an attached Strata volume.
 */

#ifndef STRATA_PLATFORM_MOUNT_H
#define STRATA_PLATFORM_MOUNT_H

#include "features.h"
#include "session.h"
#include "mount-changes.h"

#include "../fs/dev.h"

namespace XOS::Strata::Dev {
class Workspace;
}

namespace XOS::Strata::Platform {

/**
 * @brief One foreground mount bound to one volume and one immutable target.
 * @details Keep both objects alive through the return of Mount. Call Unmount
 * from another thread and join the foreground thread before closing the volume.
 */
class MountSession {
public:

    /**
     * @brief Bind a native volume without performing host I/O.
     * @param volume Borrowed volume.
     * @param target Absolute directory or supported drive letter.
     */
    MountSession(Volume& volume, std::string target);

    /**
     * @brief Bind a developer workspace without performing host I/O.
     * @param workspace Borrowed workspace.
     * @param target Absolute directory or supported drive letter.
     */
    MountSession(Dev::Workspace& workspace, std::string target);

    /**
     * @brief Expose the read-only workspace directory with writable child filesystems.
     * @param directory Open multi-workspace volume.
     * @param target Absolute directory or supported drive letter.
     */
    MountSession(Dev::WorkspaceVolume& directory, std::string target);

    /**
     * @brief Control Finder discovery without changing the mounted namespace.
     */
    enum class Visibility {
        DEFAULT,
        PRIVATE_FOLDER
    };

    /**
     * @brief Mount behind a caller-managed folder instead of advertising a second disk.
     * @param directory Open multi-workspace volume.
     * @param target Private mount directory.
     * @param visibility Presentation preference for hosts supporting hidden mounts.
     */
    MountSession(Dev::WorkspaceVolume& directory, std::string target, Visibility visibility);

    /**
     * @brief Keep one registration per session.
     * @param other Source session.
     */
    MountSession(const MountSession& other) = delete;

    /**
     * @brief Preserve the volume and target for the session lifetime.
     * @param other Source session.
     * @return Assignment is disabled.
     */
    MountSession& operator=(const MountSession& other) = delete;

    /**
     * @brief Serve the host until ejection, shutdown of the driver or an error.
     * @return SUCCESS after clean detach, BUSY for an active lease, or a typed error.
     */
    [[nodiscard]] Dev::Status Mount();

    /**
     * @brief Serve through a specific driver policy without changing the default.
     * @param policy AUTOMATIC or FSKIT_ONLY to forbid fallback for this attempt.
     * @return UNSUPPORTED when FSKit is required but unavailable, otherwise the mount result.
     */
    [[nodiscard]] Dev::Status Mount(MountPolicy policy);

    /**
     * @brief Request ejection of this session without affecting any other mount.
     * @details During startup this waits until the host registers or the attempt ends.
     * @return SUCCESS when accepted, NOT_FOUND when idle, BUSY for a rejected detach,
     * or UNSUPPORTED on a build without a driver.
     */
    [[nodiscard]] Dev::Status Unmount();

    /**
     * @brief Revoke external handles on this mount after explicit confirmation.
     * @return Native detach status, or UNSUPPORTED without a force-capable driver.
     */
    [[nodiscard]] Dev::Status ForceUnmount();

    /**
     * @brief Observe the current attempt from a controller thread.
     * @return IDLE, STARTING, MOUNTED or STOPPING.
     */
    [[nodiscard]] MountState State() const;

    /**
     * @brief Observe the selected driver without probing the host again.
     * @return Registered driver until withdrawal, otherwise MountBackend::NONE.
     */
    [[nodiscard]] MountBackend Backend() const {
        return registration_.Backend();
    }

    /**
     * @brief Sample successful host mutations observed by this mount.
     * @param workspace Catalog identity or zero for a single-volume mount.
     * @return Volatile cache invalidation hint, independent of snapshot identifiers.
     */
    [[nodiscard]] std::uint64_t ChangeStamp(std::int64_t workspace) const noexcept {
        return changes_.Sample(workspace);
    }

private:

    /**
     * @brief Hold the volume open and run the selected host driver.
     * @return Completion status of this foreground attempt.
     */
    [[nodiscard]] Dev::Status Serve();

    /**
     * @brief Borrowed storage, never transferred to a driver.
     */
    Volume*               volume_    = nullptr;
    Dev::WorkspaceVolume* directory_ = nullptr;

    /**
     * @brief User-provided target shared by attach and detach.
     */
    const std::string target_;

    /**
     * @brief Host synchronization and driver registration owned only by this session.
     */
    Session registration_;

    /** @brief Alive until the foreground driver and all callbacks have returned. */
    MountChanges changes_;
};

}

#endif
