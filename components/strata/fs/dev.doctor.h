/**
 * @file dev.doctor.h
 * @brief Asynchronous offline inspection and recovery of existing Strata LOG files.
 */

#ifndef STRATA_FS_DEV_DOCTOR_H
#define STRATA_FS_DEV_DOCTOR_H

#include "dev.h"
#include "../platform/worker.h"

#include <atomic>
#include <mutex>

namespace XOS::Strata::Dev {

/**
 * @brief Select whether the private recovery reader may publish verified repairs.
 */
enum class DoctorMode : std::uint8_t {
    /**
     * @brief Inspect the recovered view in memory without modifying the host file.
     */
    CHECK,

    /**
     * @brief Repair redundant roots and seal only a verified WAL prefix.
     */
    RECOVER
};

/**
 * @brief Events delivered serially on the worker of one accepted request.
 */
enum class DoctorEvent : std::uint8_t {
    /**
     * @brief The worker started, before opening the input file.
     */
    STARTED,

    /**
     * @brief A phase began or more work has completed.
     */
    PROGRESS,

    /**
     * @brief All files have been closed. The final status and counters are available.
     */
    FINISHED
};

/**
 * @brief Current operation, retained on failure to identify the failing phase.
 */
enum class DoctorPhase : std::uint8_t {
    /**
     * @brief Host lock, redundant roots, metadata tree pages and log replay.
     */
    OPEN,

    /**
     * @brief Directory, version, branch, inode and link consistency.
     */
    METADATA,

    /**
     * @brief Stored payload checksums, decompression and delta reconstruction.
     */
    CONTENT,

    /**
     * @brief Free extents, reverse indexes and pending discard records.
     */
    GARBAGE,

    /**
     * @brief Copy a selected immutable file to a new host path.
     */
    EXPORT,

    /**
     * @brief Last cancellation boundary before committing checked repairs for one store.
     */
    REPAIR
};

/**
 * @brief Cumulative job counters. A failed or cancelled job describes only the scanned prefix.
 */
struct DoctorReport {
    /**
     * @brief Event kind, active phase and terminal status with its worker errno.
     */
    DoctorEvent event_  = DoctorEvent::STARTED;
    DoctorPhase phase_  = DoctorPhase::OPEN;
    Status      status_ = Status::SUCCESS;
    int         error_  = 0;

    /**
     * @brief Current workspace name, empty for an ordinary file or the outer directory.
     */
    std::string workspace_;

    /**
     * @brief Completed workspaces, validated immutable metadata pages and scanned index rows.
     */
    std::uint64_t workspaces_ = 0, pages_ = 0, records_ = 0;

    /**
     * @brief Materialized regular files, retained markers and revision rows including tombstones.
     */
    std::uint64_t files_ = 0, snapshots_ = 0, revisions_ = 0;

    /**
     * @brief Damaged redundant descriptors, durable repairs and complete WAL transactions found.
     */
    std::uint64_t damaged_roots_ = 0, repaired_roots_ = 0, wal_transactions_ = 0;

    /**
     * @brief Verified ordinary payloads and stored bytes, plus unsupported encrypted payloads.
     */
    std::uint64_t payloads_ = 0, verified_bytes_ = 0, protected_payloads_ = 0;

    /**
     * @brief Reusable inner extent count and bytes, outer free blocks and deferred revisions.
     */
    std::uint64_t holes_ = 0, reusable_bytes_ = 0, free_blocks_ = 0, discards_ = 0;

    /**
     * @brief Current payload id and arena offset, retained when verification fails.
     */
    std::int64_t payload_ = 0, offset_ = 0;

    /**
     * @brief Bytes completed and total for the current content walk or file export.
     */
    std::int64_t completed_bytes_ = 0, total_bytes_ = 0;
};

/**
 * @brief Borrow the report during a worker callback. Return false to cancel before FINISHED.
 * @details The context must remain valid until Wait returns. Do not destroy the job in a callback.
 */
using DoctorCallback = bool (*)(const DoctorReport&, void*);

/**
 * @brief Own one reusable, joinable offline job. An open volume must be closed before inspection.
 * @details Start copies all paths. Cancel and IsRunning are safe from the callback and other
 * threads. Wait joins the worker, including the final callback. A callback cannot join its own
 * worker.
 * @code
 * XOS::Strata::Dev::Doctor job;
 * if (job.Start(path, callback, context) == XOS::Strata::Dev::Status::SUCCESS) {
 *     XOS::Strata::Dev::DoctorReport report;
 *     const auto status = job.Wait(&report);
 * }
 * @endcode
 */
class Doctor {
public:

    /**
     * @brief Construct an idle job.
     */
    Doctor() = default;

    /**
     * @brief Request cancellation and join any worker before releasing its storage.
     */
    ~Doctor();

    Doctor(const Doctor&)            = delete;
    Doctor& operator=(const Doctor&) = delete;

    /**
     * @brief Inspect a single-workspace LOG file.
     * @param path Existing host file.
     * @param callback Optional serialized event receiver.
     * @param context Borrowed callback state, possibly null.
     * @param mode Check only by default. Recovery may publish verified metadata.
     * @return Submission status. SUCCESS guarantees one STARTED and one FINISHED if subscribed.
     */
    [[nodiscard]] Status Start(
        const std::filesystem::path& path,
        DoctorCallback               callback = nullptr,
        void*                        context  = nullptr,
        DoctorMode                   mode     = DoctorMode::CHECK);

    /**
     * @brief Inspect the physical catalog and all its workspaces in directory order.
     * @param path Existing multi-workspace host file.
     * @param callback Optional serialized event receiver.
     * @param context Borrowed callback state, possibly null.
     * @param mode Check only or permit verified recovery.
     * @return Submission status. The first unreadable workspace ends the scan.
     */
    [[nodiscard]] Status StartVolume(
        const std::filesystem::path& path,
        DoctorCallback               callback = nullptr,
        void*                        context  = nullptr,
        DoctorMode                   mode     = DoctorMode::CHECK);

    /**
     * @brief Rescue a live or retained ordinary file independently of unrelated payload failures.
     * @param path Existing host file.
     * @param file Absolute path inside the selected view.
     * @param snapshot Positive immutable snapshot id or zero for the recovered live view.
     * @param destination New host path. An existing file is never replaced.
     * @param callback Optional serialized event receiver.
     * @param context Borrowed callback state, possibly null.
     * @param workspace Child name for a multi-workspace file, empty for a standalone file.
     * @return Submission status. The live head and source volume remain unchanged.
     */
    [[nodiscard]] Status RecoverFile(
        const std::filesystem::path& path,
        const std::string&           file,
        std::int64_t                 snapshot,
        const std::filesystem::path& destination,
        DoctorCallback               callback  = nullptr,
        void*                        context   = nullptr,
        const std::string&           workspace = {});

    /**
     * @brief Cooperatively stop at the next safe boundary without interrupting an active barrier.
     */
    void Cancel() noexcept;

    /**
     * @brief Observe worker lifetime including delivery of the final event.
     * @return True until all callbacks have returned.
     */
    [[nodiscard]] bool IsRunning() const noexcept;

    /**
     * @brief Join the most recently submitted request, serialized with other waiters.
     * @param report Optional destination for a copy of the terminal report.
     * @return Job status, NOT_OPEN before submission or BUSY for a recursive wait.
     */
    [[nodiscard]] Status Wait(DoctorReport* report = nullptr);

private:

    friend class XOS::Strata::Detail::DoctorScan;

    /**
     * @brief Serialize submission and joining. Neither cancellation nor callback delivery takes it.
     */
    std::mutex        mutex_;
    Platform::Worker  worker_;
    std::atomic<bool> running_{false}, cancelled_{false};
    bool              submitted_ = false;

    /**
     * @brief Immutable job inputs until the worker has joined.
     */
    std::filesystem::path path_, destination_;
    std::string           file_, workspace_;
    std::int64_t          snapshot_  = 0;
    bool                  directory_ = false;
    DoctorMode            mode_      = DoctorMode::CHECK;
    DoctorCallback        callback_  = nullptr;
    void*                 context_   = nullptr;

    /**
     * @brief Written by the worker and copied by Wait only after joining it.
     */
    DoctorReport report_;

    /**
     * @brief Prepare and launch a single request using the already serialized input fields.
     * @param path Existing host file.
     * @param callback Optional event receiver.
     * @param context Borrowed state through Wait.
     * @param mode Requested source write policy.
     * @param directory Whether the source is a physical workspace directory.
     * @return Submission status.
     */
    Status Launch(
        const std::filesystem::path& path,
        DoctorCallback               callback,
        void*                        context,
        DoctorMode                   mode,
        bool                         directory);

    /**
     * @brief Deliver one event without holding the lifecycle mutex.
     * @param event Callback kind.
     * @return False if a stop was requested.
     */
    bool Notify(DoctorEvent event);

    /**
     * @brief Run the sole worker, closing every descriptor before the terminal notification.
     * @param context Borrowed Doctor instance until Wait returns.
     */
    static void Run(void* context);
};

}

#endif
