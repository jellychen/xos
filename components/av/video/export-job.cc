/**
 * @file export-job.cc
 * @brief Implements asynchronous composition export control and progress access.
 */

#include "export-job.h"
#include "composition.h"

#if XOS_AV_HAS_ASYNC

#include <chrono>
#include <utility>

namespace XOS::AV {

/**
 * @brief Start an export and expose progress and cancellation without caller callbacks.
 * @param output Owned destination path.
 * @param settings Options copied into the worker, including any caller stop token or callbacks.
 * @return Pollable export handle.
 */
ExportJob Composition::StartExport(std::filesystem::path output, CompositionSettings settings)
    const {
#if defined(XOS_AV_STUB)
    // A completed rejection needs neither a progress counter nor a cancellation relay.
    return ExportJob(
        ExportAsync(std::move(output), std::move(settings)).share(),
        {},
        Common::StopSource(Common::NoStopState));
#else
    Common::StopSource stop;
    auto               progress = std::make_shared<std::atomic<double>>(0.0);
    auto               forward  = [stop]() mutable noexcept { stop.request_stop(); };
    auto               relay =
        std::make_shared<Common::StopCallback<decltype(forward)>>(settings.control_.stop_, forward);
    settings.control_.stop_ = stop.get_token();
    settings.control_.progress_ =
        [progress, relay = std::move(relay), notify = std::move(settings.control_.progress_)](
            double fraction) {
            // Retain the caller's cancellation registration for the lifetime of the export.
            static_cast<void>(relay);
            progress->store(fraction, std::memory_order_relaxed);
            if (notify) {
                notify(fraction);
            }
        };
    auto result = ExportAsync(std::move(output), std::move(settings)).share();
    return ExportJob(std::move(result), std::move(progress), std::move(stop));
#endif
}

/**
 * @brief Create a control handle for the export worker.
 * @param result Shared completion future.
 * @param progress Shared progress counter.
 * @param stop Owned cancellation source.
 */
ExportJob::ExportJob(
    std::shared_future<Result<>>         result,
    std::shared_ptr<std::atomic<double>> progress,
    Common::StopSource                   stop)
    : result_(std::move(result)), progress_(std::move(progress)), stop_(std::move(stop)) {
}

/**
 * @brief Read the last progress fraction.
 * @return Fraction in [0, 1], or zero on a moved-from handle.
 */
double ExportJob::Progress() const noexcept {
    return progress_ ? progress_->load(std::memory_order_relaxed) : 0.0;
}

/**
 * @brief Signal the export worker and its I/O.
 */
void ExportJob::Cancel() const noexcept {
    auto signal = stop_;
    signal.request_stop();
}

/**
 * @brief Read a completed job without waiting.
 * @return Empty while rendering, or the final result.
 */
std::optional<Result<>> ExportJob::Poll() const {
    if (!result_.valid() ||
        result_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        return Wait();
    }
    return std::nullopt;
}

/**
 * @brief Retrieve the job outcome or a typed error for an invalid handle.
 * @return Result after the export worker finishes.
 */
Result<> ExportJob::Wait() const {
    if (!result_.valid()) {
        return Result<>::Failure({Error::Code::INVALID_ARGUMENT, "Export job has no state"});
    }
    try {
        return result_.get();
    } catch (const std::exception& error) {
        return Result<>::Failure({Error::Code::INTERNAL, error.what()});
    }
}

}  // namespace XOS::AV

#endif  // XOS_AV_HAS_ASYNC
