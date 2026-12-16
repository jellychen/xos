/**
 * @file directory.h
 * @brief Owns one asynchronous directory read and a stable handle for visible metadata.
 */

#ifndef APP_POCKET_FOLDER_BIZ_STORAGE_DIRECTORY_H
#define APP_POCKET_FOLDER_BIZ_STORAGE_DIRECTORY_H

#include "mount.h"
#include <future>
#include <utility>
#include <mutex>
#include <functional>

namespace XOS::PocketFolder {

/**
 * @brief A directory read owns its names until the virtual list is replaced.
 */
class Directory final {
public:

    /**
     * @brief Run a worker read only while the original workspace is still attached.
     * @details The synchronous visitor must not retain the handle or touch UI state.
     * Returns false for an expired directory, even after reopening the same path.
     */
    using Reader = std::function<bool(const std::function<void(Workspace&)>&)>;

    /**
     * @brief Borrow a revocable read handle for background previews.
     * @return A visitor runner, empty if no listing is currently available.
     */
    [[nodiscard]] Reader Borrow() const;

    /**
     * @brief Join the outstanding enumeration before releasing its workspace lease.
     */
    ~Directory();

    /**
     * @brief Acquire a revocable workspace reader without enumerating a directory.
     * @param volume Catalog owner.
     * @param mounted Existing desktop service, when present.
     * @param name Workspace containing the file to preview.
     * @return SUCCESS or a typed admission error.
     */
    [[nodiscard]] Status Attach(Volume& volume, Mount* mounted, const std::string& name);

    /**
     * @brief Launch one read on a previously acquired session.
     * @param volume Catalog owner.
     * @param mounted Existing mount, if any.
     * @param name Workspace name.
     * @param path Absolute directory path.
     * @param version Snapshot identifier or zero for live content.
     */
    void Start(
        Volume&            volume,
        Mount*             mounted,
        const std::string& name,
        const std::string& path,
        std::int64_t       version);

    /**
     * @brief Publish completed enumeration on the UI thread.
     * @return True once when the result becomes visible.
     */
    [[nodiscard]] bool Poll();

    /**
     * @brief Re-enumerate only a live view invalidated by an external mutation.
     * @param volume Mounted catalog owner.
     * @param mount Desktop connection serving the catalog.
     * @param name Current workspace, verified against the lease.
     * @param path Current folder, verified against the last request.
     * @return True when an asynchronous replacement scan has started.
     */
    [[nodiscard]] bool CheckChanges(
        const Volume&      volume,
        const Mount&       mount,
        const std::string& name,
        const std::string& path);

    /** @brief Consume a completed external update once when rebuilding the same list. */
    [[nodiscard]] bool TakeRefresh() noexcept {
        return std::exchange(refreshed_, false);
    }

    /**
     * @brief Run a host transfer under the existing lease and publish a fresh listing.
     * @param path Directory to enumerate after completion, or empty for a preview export.
     * @param version Historical view or zero for the live tree.
     * @param operation Worker callback using only the leased workspace and captured values.
     * @return Admission status.
     */
    [[nodiscard]] Status Transfer(
        const std::string&                path,
        std::int64_t                      version,
        std::function<Status(Workspace&)> operation);

    /**
     * @brief Read the last completed transfer independently of the directory scan.
     * @return Any error to show alongside a valid listing.
     */
    [[nodiscard]] Status TransferResult() const noexcept {
        return Loading() ? Status::BUSY : transfer_result_;
    }

    /**
     * @brief Determine whether the latest operation has copied a file successfully.
     * @return True until the next directory is opened or transfer starts.
     */
    [[nodiscard]] bool Transferred() const noexcept {
        return transferred_ && !Loading() && transfer_result_ == Status::SUCCESS;
    }

    /**
     * @brief Release the directory session outside active input callbacks.
     * @return BUSY while an enumeration is in progress.
     */
    [[nodiscard]] Status Close();

    /**
     * @brief Test whether worker data is still private.
     * @return True until the UI joins this enumeration.
     */
    [[nodiscard]] bool Loading() const noexcept {
        return task_.valid();
    }

    /**
     * @brief Borrow the live workspace when the list owns its lease.
     * @param name Workspace selector.
     * @return An attached workspace or null.
     */
    [[nodiscard]] Workspace* Find(const std::string& name) const noexcept {
        return name == name_ ? workspace_ : nullptr;
    }

    /**
     * @brief Read a published directory name array.
     * @return Stable storage, empty after failure.
     */
    [[nodiscard]] const std::vector<std::string>& Names() const noexcept {
        return names_;
    }

    /**
     * @brief Inspect the enumeration result.
     * @return Typed status.
     */
    [[nodiscard]] Status Result() const noexcept {
        return status_;
    }

private:

    /**
     * @brief Protect a single listing lifetime without retaining the owning disk.
     */
    struct Lease {
        /**
         * @brief Close waits only for a running read, never for decoding or UI dispatch.
         */
        std::mutex mutex_;

        /**
         * @brief Null after detach, otherwise borrowed under mutex_.
         */
        Workspace* workspace_ = nullptr;
    };

    /**
     * @brief New identity for every Start, including refreshes of the same folder.
     */
    std::shared_ptr<Lease> lease_;

    /**
     * @brief Catalog name of the temporarily attached workspace.
     */
    std::string name_;

    /** @brief Only live listings track host mutations. Historical listings stay immutable. */
    std::string   live_path_;
    std::uint64_t host_stamp_ = 0;
    bool          refreshing_ = false, refreshed_ = false;

    /**
     * @brief Temporary lease for an unmounted workspace.
     */
    std::unique_ptr<Workspace> owned_;

    /**
     * @brief The volume could have other OS clients during this session.
     */
    bool mounted_ = false;

    /**
     * @brief Refers to the owned or borrowed workspace until Close.
     */
    Workspace* workspace_ = nullptr;

    /**
     * @brief Written exclusively by the worker until Poll joins it.
     */
    std::vector<std::string> names_;

    /** @brief Keep the displayed names intact until an external update is complete. */
    std::vector<std::string> incoming_;

    /**
     * @brief Worker publishes its result through the future.
     */
    std::future<Status> task_;

    /**
     * @brief Result read only on the owner thread.
     */
    Status status_ = Status::NOT_OPEN;

    /**
     * @brief Set by the owner when a transfer has been admitted.
     */
    bool transferred_ = false;

    /**
     * @brief Read only after joining the worker.
     */
    Status transfer_result_ = Status::SUCCESS;
};

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_STORAGE_DIRECTORY_H
