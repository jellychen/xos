/**
 * @file inspection.h
 * @brief Bridges the offline Strata doctor to the UI thread.
 */

#ifndef APP_POCKET_FOLDER_BIZ_HEALTH_INSPECTION_H
#define APP_POCKET_FOLDER_BIZ_HEALTH_INSPECTION_H

#include <components/strata/fs/dev-cxx.h>
#include <mutex>
#include <string>

namespace XOS::PocketFolder {

class Disk;

/**
 * @brief Serializes doctor callbacks and releases the offline file before reopening.
 */
class Inspection final {
public:

    /**
     * @brief Bind all callbacks and reports to a single storage session.
     * @param disk Owning disk.
     */
    explicit Inspection(Disk& disk) : disk_(disk) {
    }

    /**
     * @brief Check whether a final report is available.
     * @return True after joining a task and before starting another one.
     */
    [[nodiscard]] bool Finished() const noexcept {
        return finished_ && !waiting_;
    }

    /**
     * @brief Check whether cancellation is awaiting acknowledgement.
     * @return True while a stop request is outstanding.
     */
    [[nodiscard]] bool Stopping() const noexcept {
        return stopping_;
    }

    /**
     * @brief Cancel and join before any callback context is destroyed.
     */
    ~Inspection();

    /**
     * @brief Acquire an offline file after an explicit user confirmation.
     * @param mode Read-only inspection or separately confirmed repair.
     * @return Admission or shutdown error.
     */
    [[nodiscard]] Strata::Dev::Status Start(Strata::Dev::DoctorMode mode);

    /**
     * @brief Obtain a consistent copy for one frame.
     * @return Most recent cumulative report.
     */
    [[nodiscard]] Strata::Dev::DoctorReport Report() const;

    /**
     * @brief Test whether this controller still owns a live worker or an unjoined result.
     * @return True until Poll has joined the worker.
     */
    [[nodiscard]] bool Active() const noexcept {
        return waiting_ || active_;
    }

    /**
     * @brief Disconnect the confirmed desktop folder before a read-only check.
     * @param target Path shown by the confirmation for this disk.
     * @return Admission status. The UI thread polls the driver before starting a worker.
     */
    [[nodiscard]] Strata::Dev::Status CheckConnected(const std::string& target);

    /**
     * @brief Continue once, after this disk has joined its desktop service.
     * @param result Status returned by the driver.
     * @return Driver or inspection startup status.
     */
    [[nodiscard]] Strata::Dev::Status Detached(Strata::Dev::Status result);

    /**
     * @brief Check whether external writers are still being released.
     * @return True until the desktop thread collects the service result.
     */
    [[nodiscard]] bool Waiting() const noexcept {
        return waiting_;
    }

    /**
     * @brief Offer desktop access again on explicit reopen.
     * @return Whether this offline session started with a desktop connection.
     */
    [[nodiscard]] bool Reconnect() const noexcept {
        return reconnect_;
    }

    /**
     * @brief Identify the kind of check behind the current report.
     * @return True when the last admitted task attempted recovery.
     */
    [[nodiscard]] bool Repairing() const noexcept {
        return repairing_;
    }

    /**
     * @brief Ask the worker to stop between verified units of work.
     */
    void Cancel();

    /**
     * @brief Collect a completed job without waiting on a running check.
     * @return True exactly once for each completed job.
     */
    [[nodiscard]] bool Poll();

private:

    /**
     * @brief Receive serialized updates from the worker.
     * @param report Borrowed progress report.
     * @param context Owning controller.
     * @return True to continue.
     */
    static bool Update(const Strata::Dev::DoctorReport& report, void* context);

    /**
     * @brief Owning session, accessed on the UI thread only.
     */
    Disk& disk_;

    /**
     * @brief Whether the terminal report has been collected.
     */
    bool finished_ = false;

    /**
     * @brief Prevent duplicate cancellation requests.
     */
    bool stopping_ = false;

    /**
     * @brief Protects the copied report across worker and UI threads.
     */
    mutable std::mutex mutex_;

    /**
     * @brief Last consistent callback result.
     */
    Strata::Dev::DoctorReport report_;

    /**
     * @brief Job lifetime includes the final callback.
     */
    Strata::Dev::Doctor job_;

    /**
     * @brief Changed only on the UI thread.
     */
    bool active_ = false;

    /**
     * @brief Whether the most recently admitted task can modify metadata.
     */
    bool repairing_ = false;

    // Bound to the owning disk even if the user changes the current selection.
    bool waiting_   = false;
    bool reconnect_ = false;
};

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_HEALTH_INSPECTION_H
