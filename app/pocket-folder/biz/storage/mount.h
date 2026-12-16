/**
 * @file mount.h
 * @brief Keeps a blocking platform mount and its borrowed workspace alive.
 */

#ifndef APP_POCKET_FOLDER_BIZ_STORAGE_MOUNT_H
#define APP_POCKET_FOLDER_BIZ_STORAGE_MOUNT_H

#include <utility>
#include <components/strata/fs/dev-cxx.h>
#include <components/strata/platform/mount.h>
#include <atomic>
#include <future>
#include <memory>
#include <thread>
#ifdef __APPLE__
#include "../../platform/desktop-folder.h"
#endif

namespace XOS::PocketFolder {

using Status    = Strata::Dev::Status;
using Workspace = Strata::Dev::Workspace;
using Volume    = Strata::Dev::WorkspaceVolume;

/**
 * @brief Open a private workspace or share a desktop client's existing engine.
 * @param volume Storage file owner.
 * @param name Workspace selected in the application.
 * @param workspace New handle owned by the caller.
 * @param mounted Whether the volume is exposed to external clients.
 * @return Storage status.
 */
[[nodiscard]] Status
OpenSession(Volume& volume, const std::string& name, Workspace& workspace, bool mounted);

/**
 * @brief Release a session without shutting down a shared desktop engine.
 * @param workspace Handle to be destroyed immediately after this call.
 * @param mounted Whether the volume was exposed to external clients.
 * @return Storage status.
 */
[[nodiscard]] Status CloseSession(Workspace& workspace, bool mounted);

/**
 * @brief Own one service thread from registration until the OS releases its last reference.
 */
class Mount final {
public:

    /**
     * @brief Stop and join before destroying the native session.
     */
    ~Mount();

    /**
     * @brief Remove an unused reservation without following links or removing contents.
     * @param target Path reserved by the desktop.
     * @param identity Host identity captured during reservation.
     */
    static void ReleaseDirectory(const std::filesystem::path& target, const std::string& identity);

    /**
     * @brief Bind a workspace or the volume root to an operating system target.
     * @param volume Owner that outlives this mount.
     * @param target Absolute host folder or drive.
     * @param identity Nonempty for a desktop reservation owned by this process.
     * @return Startup admission status, final driver errors are returned by Finish.
     */
    [[nodiscard]] Status
    Start(Volume& volume, const std::string& target, const std::string& identity);

    /**
     * @brief Update desktop entries after a catalog change.
     * @param names Existing workspace names.
     * @return First publication error.
     */
    [[nodiscard]] Status UpdateFolder(std::vector<std::string>& names);

    /**
     * @brief Poll desktop-originated workspace creations while the driver is online.
     * @param volume Catalog owner.
     * @param status Receives the first import error.
     * @return True when the home page needs a refresh.
     */
    [[nodiscard]] bool PollFolder(Volume& volume, Status& status);

    /** @brief An active import must finish before the borrowed catalog can be released. */
    [[nodiscard]] bool Importing() const noexcept {
#ifdef __APPLE__
        return folder_ && folder_->Importing();
#else
        return false;
#endif
    }

    /** @brief Include folders created since the last UI tick in the exit barrier. */
    [[nodiscard]] bool PendingImport() const {
#ifdef __APPLE__
        return folder_ && (folder_->Importing() ||
            (State() == Strata::Platform::MountState::MOUNTED && folder_->Pending()));
#else
        return false;
#endif
    }

    /** @brief Retrieve the name of the local copy retained by the last desktop import. */
    [[nodiscard]] std::string TakeOriginal() {
#ifdef __APPLE__
        if (folder_) {
            return folder_->TakeOriginal();
        }
#endif
        return {};
    }

    /**
     * @brief Return the backing root to protect both direct and resolved file operations.
     * @return Native driver target.
     */
    [[nodiscard]] const std::string& DriverTarget() const noexcept {
#ifdef __APPLE__
        if (folder_) {
            return folder_->Backing();
        }
#endif
        return target_;
    }

    /**
     * @brief Request detach and preserve a busy session so the user can retry.
     * @return Native detach result.
     */
    [[nodiscard]] Status Stop();

    /**
     * @brief Inspect the effective mount driver, including platform fallback.
     * @return NONE before registration and after the driver exits.
     */
    [[nodiscard]] Strata::Platform::MountBackend Backend() const {
        return session_ ? session_->Backend() : Strata::Platform::MountBackend::NONE;
    }

    /**
     * @brief Dispatch one native detach without waiting on the window thread.
     * @param force True only after the user confirms revoking external handles.
     * @return Admission status. PollStop reports the result of native ejection.
     */
    [[nodiscard]] Status RequestStop(bool force);

    /**
     * @brief Inspect a mounted workspace without re-enumerating its files.
     * @param volume Owner of the stable catalog identity.
     * @param name Workspace shown by the client.
     * @return A transient invalidation stamp scoped to this connection.
     */
    [[nodiscard]] std::uint64_t ChangeStamp(const Volume& volume, const std::string& name) const {
        std::int64_t id = 0;
        return session_ && volume.WorkspaceId(name, id) == Status::SUCCESS
                   ? session_->ChangeStamp(id)
                   : 0;
    }

    /**
     * @brief Consume a completed ejection before destroying the driver.
     * @param status Receives the first native error.
     * @return True while the ejection still owns the registration.
     */
    [[nodiscard]] bool PollStop(Status& status);

    /** @brief Whether native ejection is still in progress on another thread. */
    [[nodiscard]] bool Ejecting() const noexcept {
        return stopping_.valid();
    }

    /**
     * @brief Join a completed service and flush the borrowed workspace.
     * @return First service or storage error.
     */
    [[nodiscard]] Status Finish();

    /**
     * @brief Query the release flag without touching the worker result.
     * @return True after the service has returned.
     */
    [[nodiscard]] bool Done() const noexcept {
        return done_.load(std::memory_order_acquire);
    }

    /**
     * @brief Query registration for the status view.
     * @return Current native state.
     */
    [[nodiscard]] Strata::Platform::MountState State() const {
        return stopping_.valid() ? Strata::Platform::MountState::STOPPING : session_->State();
    }

    /**
     * @brief Get the host location used by this session.
     * @return Stable UTF-8 folder or drive.
     */
    [[nodiscard]] const std::string& Target() const noexcept {
        return target_;
    }

    /**
     * @brief Reveal a host directory once the disk is available.
     * @param path The volume root or a workspace below it.
     */
    void RevealWhenReady(std::string path) {
        reveal_ = std::move(path);
    }

    /**
     * @brief Consume a pending reveal after successful registration.
     * @return Path to open, empty otherwise.
     */
    [[nodiscard]] std::string TakeReveal() {
        return State() == Strata::Platform::MountState::MOUNTED ? std::exchange(reveal_, {})
                                                                : std::string{};
    }

private:

    /**
     * @brief UI-thread pending path.
     */
    std::string reveal_;

    /**
     * @brief Borrows the volume for the lifetime of its desktop folder.
     */
    std::unique_ptr<Strata::Platform::MountSession> session_;

    /**
     * @brief OS-visible destination.
     */
    std::string target_;

    /**
     * @brief Empty for all manually chosen paths.
     */
    std::string directory_id_;

#ifdef __APPLE__
    /**
     * @brief Keep the Finder folder independent of the kernel's volume root.
     */
    std::unique_ptr<Platform::DesktopFolder> folder_;
#endif

    /**
     * @brief Joined before either borrowed object is released.
     */
    std::thread service_;

    /** @brief Only the window thread accesses this pending detach. */
    std::future<Status> stopping_;

    /**
     * @brief Wait for registration and request release on the worker thread.
     * @param force True only after confirmation.
     * @return Native release status.
     */
    [[nodiscard]] Status Detach(bool force);

    /**
     * @brief Published before done_ becomes true.
     */
    Status result_ = Status::SUCCESS;

    /**
     * @brief Separates pre-registration IDLE from a completed service.
     */
    std::atomic_bool done_{false};
};

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_STORAGE_MOUNT_H
