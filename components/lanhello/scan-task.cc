/**
 * @file scan-task.cc
 * @brief Owns an asynchronous scan and cancels it automatically on disposal.
 */

#include "scan-task.h"
#include "scan-dispatch.h"

#include <utility>

#if defined(XOS_LANHELLO_LEGACY_API)
#include <future>
#endif
#if defined(XOS_LANHELLO_NATIVE)
#include <new>
#endif

namespace XOS::LanHello {

/**
 * @brief Owns the task side of the promise and its cancellation handle.
 */
struct ScanTask::State {
#if defined(XOS_LANHELLO_NATIVE)
    /**
     * @brief Shared request to complete the background scan early.
     */
    Cancellation cancellation_;

    /**
     * @brief Single-consumer result or error from the background scan.
     */
    std::future<ScanResult> result_;

    /**
     * @brief Request cancellation before dropping the task.
     */
    ~State() {
        if (result_.valid()) {
            cancellation_.Cancel();
        }
    }
#endif
};

/**
 * @brief Keep an inactive discovery object's error without allocating a promise.
 * @param error Failure delivered when the result is consumed.
 */
ScanTask::ScanTask(std::error_code error) noexcept : immediate_(error) {
}

/**
 * @brief Create a result future and submit the scan to the shared I/O loop.
 * @param timeout Discovery window.
 * @param excludeId Local instance to omit.
 */
ScanTask::ScanTask(std::chrono::milliseconds timeout, [[maybe_unused]] std::string_view excludeId)
    : immediate_(Detail::ImmediateScanStatus(timeout)) {
#if defined(XOS_LANHELLO_NATIVE)
    if (immediate_) {
        return;
    }
    try {
        auto state     = std::make_unique<State>();
        auto promise   = std::make_shared<std::promise<ScanResult>>();
        state->result_ = promise->get_future();
        Detail::SubmitScan(
            timeout,
            excludeId,
            state->cancellation_,
            [promise](ScanResult result) { promise->set_value(std::move(result)); },
            false);
        state_ = std::move(state);
    } catch (const std::system_error& failure) {
        immediate_ = failure.code();
    } catch (const std::bad_alloc&) {
        immediate_ = std::make_error_code(std::errc::not_enough_memory);
    }
#endif
}

/**
 * @brief Transfer the task state to the new owner.
 * @param other Task to move from.
 */
ScanTask::ScanTask(ScanTask&& other) noexcept
    : state_(std::move(other.state_)), immediate_(std::exchange(other.immediate_, std::nullopt)) {
}

/**
 * @brief Replace the owned task, canceling the previous scan.
 * @param other Task to move from.
 * @return This task.
 */
ScanTask& ScanTask::operator=(ScanTask&& other) noexcept {
    if (this != &other) {
        state_     = std::move(other.state_);
        immediate_ = std::exchange(other.immediate_, std::nullopt);
    }
    return *this;
}

/**
 * @brief Release the owned scan and its result.
 */
ScanTask::~ScanTask() = default;

/**
 * @brief Inspect the result without blocking.
 * @return True for an available result or error.
 */
bool ScanTask::IsReady() const {
    if (immediate_) {
        return true;
    }
#if defined(XOS_LANHELLO_NATIVE)
    return state_ && state_->result_.valid() &&
           state_->result_.wait_for(std::chrono::milliseconds::zero()) == std::future_status::ready;
#else
    return false;
#endif
}

/**
 * @brief Request early completion without accessing the result.
 */
void ScanTask::Cancel() const noexcept {
#if defined(XOS_LANHELLO_NATIVE)
    if (state_) {
        state_->cancellation_.Cancel();
    }
#endif
}

/**
 * @brief Take the devices or the scan's explicit error.
 * @return Single-consumer result or invalid_argument when no result remains.
 */
ScanResult ScanTask::GetResult() {
    if (const auto immediate = std::exchange(immediate_, std::nullopt)) {
        return {{}, *immediate};
    }
#if defined(XOS_LANHELLO_NATIVE)
    if (state_ && state_->result_.valid()) {
        try {
            return state_->result_.get();
        } catch (const std::future_error&) {
            return {{}, std::make_error_code(std::errc::io_error)};
        }
    }
#endif
    return {{}, std::make_error_code(std::errc::invalid_argument)};
}

#if defined(XOS_LANHELLO_LEGACY_API)
/**
 * @brief Take the result from the single-consumer task.
 * @return Devices collected by the scan.
 * @throws std::future_error If result ownership has moved or the result was already consumed.
 * @throws std::system_error If network discovery failed or no multicast backend is available.
 */
std::vector<Device> ScanTask::Get() {
#if defined(XOS_LANHELLO_NATIVE)
    const bool hasPending = state_ && state_->result_.valid();
#else
    constexpr bool hasPending = false;
#endif
    if (!immediate_ && !hasPending) {
        throw std::future_error(std::future_errc::no_state);
    }
    return Detail::UnwrapScan(GetResult());
}
#endif

}  // namespace XOS::LanHello
