/**
 * @file export-job.h
 * @brief Exposes polling and cancellation for an asynchronous composition export.
 */

#ifndef XOS_AV_VIDEO_EXPORT_JOB_H
#define XOS_AV_VIDEO_EXPORT_JOB_H

#include "../error.h"
#include "../async.h"

#if XOS_AV_HAS_ASYNC

#include <atomic>
#include <memory>
#include <optional>

namespace XOS::AV {

/**
 * @brief Copyable control handle for a file export started by Composition.
 * @details The export continues if the handle is dropped. Cancel explicitly to stop it.
 * Progress and result queries are safe from the UI while the worker is exporting.
 */
class ExportJob final {
public:

    /**
     * @brief Read the last reported progress without waiting.
     * @return Fraction in [0, 1]. One means the output was published.
     */
    [[nodiscard]] double Progress() const noexcept;

    /**
     * @brief Request cancellation without waiting on the encoder or blocking file I/O.
     */
    void Cancel() const noexcept;

    /**
     * @brief Check whether the export has completed.
     * @return Empty while pending, or the final result.
     */
    [[nodiscard]] std::optional<Result<>> Poll() const;

    /**
     * @brief Wait until the export publishes its file or reports failure.
     * @return Final result. Use Poll() on the UI thread.
     */
    Result<> Wait() const;

private:

    friend class Composition;

    /**
     * @brief Attach the state of a started export.
     * @param result Shared future completed by the worker.
     * @param progress Progress counter updated by the export.
     * @param stop Token source forwarded to I/O and export.
     */
    ExportJob(
        std::shared_future<Result<>>         result,
        std::shared_ptr<std::atomic<double>> progress,
        Common::StopSource                   stop);

    std::shared_future<Result<>> result_;  ///< Final result shared by copies of this handle.
    std::shared_ptr<std::atomic<double>> progress_;  ///< Fraction received from the export worker.
    Common::StopSource                   stop_;      ///< Cancellation authority for this job.
};

}  // namespace XOS::AV

#endif  // XOS_AV_HAS_ASYNC

#endif
