/**
 * @file disk.h
 * @brief Coordinates multi-workspace storage with a single desktop folder per volume.
 */

#ifndef APP_POCKET_FOLDER_BIZ_STORAGE_DISK_H
#define APP_POCKET_FOLDER_BIZ_STORAGE_DISK_H

#include "directory.h"
#include "summary.h"
#include "../health/inspection.h"
#include "../history/comparison.h"
#include "../settings/preferences.h"
#include <functional>
#include <future>
#include <map>
#include <utility>

namespace XOS::PocketFolder {

/**
 * @brief Manual maintenance is tracked separately from the engine's periodic collector.
 */
enum class Maintenance {
    IDLE,
    RUNNING,
    FINISHED,
    MORE,
    FAILED
};

/**
 * @brief A single open catalog with a bounded lifetime for each non-mounted workspace.
 */
class Disk final {
public:

    /**
     * @brief Borrow per-user preferences across volume reopen operations.
     * @param preferences Optional store that outlives this disk.
     */
    explicit Disk(Preferences* preferences = nullptr) : preferences_(preferences) {
    }

    /**
     * @brief Resolve a storage or workspace scope independently of the display name.
     * @param name Empty for disk preferences.
     * @return Prefix for the local settings keys or empty on lookup failure.
     */
    [[nodiscard]] std::string Scope(const std::string& name = {}) const;

    /** @brief Number of available folder colors, including the default blue. */
    static constexpr std::size_t color_count_ = 7;

    /**
     * @brief Resolve the local workspace appearance without changing version history.
     * @param name Current workspace name.
     * @return Validated palette index.
     */
    [[nodiscard]] std::size_t Color(const std::string& name);

    /**
     * @brief Release mounts before the catalog.
     */
    ~Disk();

    /**
     * @brief Exclusively create a file or attach a populated existing volume.
     * @param path Absolute host path.
     * @param create Reserve a new name without replacing existing bytes.
     * @return Typed host or catalog error.
     */
    [[nodiscard]] Status Open(const std::filesystem::path& path, bool create);

    /**
     * @brief Release the volume only after every mount has detached.
     * @return BUSY when clients still hold the volume.
     */
    [[nodiscard]] Status Close();

    /**
     * @brief Borrow the directory for management operations.
     * @return Catalog for this disk.
     */
    [[nodiscard]] Volume& Catalog() noexcept {
        summaries_.clear();
        colors_.clear();
        return volume_;
    }

    /**
     * @brief Get the stable file name for the volume selector and offline verification.
     * @return Absolute host path.
     */
    [[nodiscard]] const std::filesystem::path& Path() const noexcept {
        return path_;
    }

    /**
     * @brief Check whether the volume is online.
     * @return True until a successful close.
     */
    [[nodiscard]] bool Online() const noexcept {
        return online_;
    }

    /**
     * @brief Borrow a mounted handle or open and close a temporary one.
     * @param name Existing workspace.
     * @param operation Synchronous operation that must not retain the handle.
     * @return First operation or shutdown error.
     */
    [[nodiscard]] Status Use(
        const std::string&                       name,
        const std::function<Status(Workspace&)>& operation);

    /**
     * @brief Borrow this disk's single desktop connection, including in-flight registration.
     * @return Active service or null.
     */
    [[nodiscard]] Mount* Connection() const noexcept {
        return mount_.get();
    }

    /**
     * @brief Check a bounded batch of workspace cursors for external edits.
     * @param names Workspace list on the home page.
     * @return True when at least one displayed state is stale.
     */
    [[nodiscard]] bool PollEdits(const std::vector<std::string>& names);

    /**
     * @brief Check a visible workspace without opening an idle one or invalidating the catalog.
     * @param name Workspace displayed by the file or history page.
     * @param displayed Last displayed edit state.
     * @param differences Net edit count if an active session is available.
     * @return True when the displayed edit state needs to change.
     */
    [[nodiscard]] bool
    EditsChanged(const std::string& name, bool displayed, std::int64_t& differences);

    /**
     * @brief Check whether an offline operation must wait.
     * @return True until every service is joined.
     */
    [[nodiscard]] bool Busy() const noexcept {
        return Working() || mount_ != nullptr;
    }

    /**
     * @brief Check for operations that must never be interrupted by forced ejection.
     * @return True for application work independent of the desktop mount.
     */
    [[nodiscard]] bool Working() const noexcept {
        return comparison_.Active() || maintenance_.valid() || inspection_.Active() ||
               directory_.Loading() || (mount_ && mount_->PendingImport());
    }

    /**
     * @brief Expose this entire volume as one desktop directory.
     * @param target Destination folder or drive.
     * @param identity Optional identity of the desktop reservation.
     * @return Admission status.
     */
    [[nodiscard]] Status Attach(const std::string& target, const std::string& identity = {});

    /**
     * @brief Check whether a canonical destination would enter a pending or live mount.
     * @param path Canonical absolute folder or host drive.
     * @return True if the path is covered by this disk.
     */
    [[nodiscard]] bool Covers(const std::filesystem::path& path) const;

    /**
     * @brief Join completed services and propagate asynchronous failures.
     * @param result Receives the first driver error.
     * @return True if at least one service was removed.
     */
    [[nodiscard]] bool Poll(Status& result);

    /**
     * @brief Request one bounded engine pass and wait for its result off the UI thread.
     * @return SUCCESS when admitted, BUSY while an earlier request is outstanding.
     */
    [[nodiscard]] Status StartMaintenance();

    /**
     * @brief Collect a completed maintenance request without blocking.
     * @return True exactly once after an admitted request has completed.
     */
    [[nodiscard]] bool PollMaintenance();

    /**
     * @brief Read the last manual maintenance state for this disk only.
     * @return Current state including any remaining work after a completed pass.
     */
    [[nodiscard]] Maintenance Progress() const noexcept {
        return progress_;
    }

    /**
     * @brief Read the error recorded on a failed manual pass.
     * @return Engine status on the UI thread.
     */
    [[nodiscard]] Status MaintenanceResult() const noexcept {
        return maintenance_result_;
    }

    /**
     * @brief Count ready desktop connections for the selected disk.
     * @return Zero or one.
     */
    [[nodiscard]] std::size_t MountCount() const {
        return mount_ && mount_->State() == Strata::Platform::MountState::MOUNTED ? 1 : 0;
    }

    /**
     * @brief List published roots for the tray menu.
     * @return Empty or a single folder.
     */
    [[nodiscard]] std::vector<std::string> Targets() const {
        return MountCount() ? std::vector<std::string>{mount_->Target()}
                            : std::vector<std::string>{};
    }

    /**
     * @brief Keep one asynchronous directory listing per disk.
     */
    Directory directory_;

    /**
     * @brief Retained view comparison. Poll before detaching any mounted reader.
     */
    ComparisonTask comparison_;

    /**
     * @brief Own the offline job and its results for this session.
     */
    Inspection inspection_{*this};

    /**
     * @brief Compare the backing file with the identity captured when opening it.
     * @return False for missing, replaced or inaccessible files.
     */
    [[nodiscard]] bool SameFile() const;

    /**
     * @brief Enumerate the catalog without exposing mutation access.
     * @param names Receives the current workspace names.
     * @return Catalog status.
     */
    [[nodiscard]] Status List(std::vector<std::string>& names) {
        const auto status = volume_.ListWorkspaces(names);
        if (status == Status::SUCCESS && mount_ && !mount_->Done()) {
            return mount_->UpdateFolder(names);
        }
        return status;
    }

    /**
     * @brief Borrow a UI-thread summary until the next workspace operation.
     * @param name Workspace name.
     * @param status Detailed status on failure.
     * @return Borrowed summary or null for an unavailable workspace.
     */
    [[nodiscard]] const Summary* Describe(const std::string& name, Status& status);

private:

    /**
     * @brief Optional per-user store, owned by the application.
     */
    Preferences* preferences_;

    /**
     * @brief Next row to inspect for external edits.
     */
    std::size_t cursor_ = 0;

    /**
     * @brief Host file identity established after reservation.
     */
    std::string identity_;

    /**
     * @brief Immutable display data for workspaces under exclusive application control.
     */
    std::map<std::string, Summary> summaries_;

    /**
     * @brief Avoid profile reads while switching rows. Invalidate on catalog mutations.
     */
    std::map<std::string, std::size_t> colors_;

    /**
     * @brief Host file passed to the offline doctor.
     */
    std::filesystem::path path_;

    /**
     * @brief Owns the cache budget and maintenance scheduler.
     */
    Volume volume_;

    /**
     * @brief One pending engine result per disk, joined before closing the catalog.
     */
    std::future<std::pair<Status, bool>> maintenance_;

    /**
     * @brief Last observed state on the UI thread.
     */
    Maintenance progress_ = Maintenance::IDLE;

    /**
     * @brief Exact task failure for localized feedback.
     */
    Status maintenance_result_ = Status::SUCCESS;

    /**
     * @brief A single UI-owned connection, destroyed before volume_.
     */
    std::unique_ptr<Mount> mount_;

    /**
     * @brief True while the directory has an exclusive lease.
     */
    bool online_ = false;
};

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_STORAGE_DISK_H
