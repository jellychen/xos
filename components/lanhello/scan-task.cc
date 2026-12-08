/**
 * @file scan-task.cc
 * @brief Owns an asynchronous scan and cancels it automatically on disposal.
 */

#include "scan-task.h"
#include "lanhello.h"

#if defined(XOS_LANHELLO_LEGACY_API)
#include <future>
#include <stdexcept>
#endif

#if defined(XOS_LANHELLO_NATIVE)
#include <new>
#endif

namespace XOS::LanHello {

/**
 * @brief Keeps the cancellation flag alive until the async future has joined.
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
    std::future<std::vector<Device>> result_;

    /**
     * @brief Request cancellation before the async future can wait for its worker.
     */
    ~State() {
        cancellation_.Cancel();
    }
#endif
};

/**
 * @brief Create the task and start its scan, or complete an empty zero-timeout scan inline.
 * @param timeout Nonnegative discovery window.
 * @param excludeId Local instance to omit.
 * @throws std::invalid_argument If the timeout is negative.
 * @throws std::system_error If the scan worker cannot be started.
 */
ScanTask::ScanTask(
    [[maybe_unused]] std::chrono::milliseconds timeout,
    [[maybe_unused]] std::string_view          excludeId)
    : state_(std::make_unique<State>()) {
#if defined(XOS_LANHELLO_NATIVE)
    if (!IsSupported()) {
        std::promise<std::vector<Device>> result;
        state_->result_ = result.get_future();
        result.set_exception(std::make_exception_ptr(
            std::system_error(std::make_error_code(std::errc::operation_not_supported))));
        return;
    }
    if (timeout < std::chrono::milliseconds::zero()) {
        throw std::invalid_argument("LanHello: discovery timeout cannot be negative");
    }
    if (timeout == std::chrono::milliseconds::zero()) {
        std::promise<std::vector<Device>> result;
        state_->result_ = result.get_future();
        result.set_value({});
    } else {
        state_->result_ = DiscoverAsync(timeout, excludeId, &state_->cancellation_);
    }
#endif
}

/**
 * @brief Transfer the task state to the new owner.
 * @param other Task to move from.
 */
ScanTask::ScanTask(ScanTask&& other) noexcept = default;

/**
 * @brief Replace the owned task, canceling the previous scan.
 * @param other Task to move from.
 * @return This task.
 */
ScanTask& ScanTask::operator=(ScanTask&& other) noexcept = default;

/**
 * @brief Release the owned scan and its result.
 */
ScanTask::~ScanTask() = default;

/**
 * @brief Inspect the result without blocking.
 * @return True for an available result or error.
 */
bool ScanTask::IsReady() const {
#if defined(XOS_LANHELLO_NATIVE)
    return state_ && state_->result_.valid() &&
           state_->result_.wait_for(std::chrono::milliseconds::zero()) == std::future_status::ready;
#else
    return static_cast<bool>(state_);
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
#if defined(XOS_LANHELLO_NATIVE)
    try {
        return {Get(), {}};
    } catch (const std::system_error& error) {
        return {{}, error.code()};
    } catch (const std::future_error&) {
        return {{}, std::make_error_code(std::errc::invalid_argument)};
    } catch (const std::invalid_argument&) {
        return {{}, std::make_error_code(std::errc::invalid_argument)};
    } catch (const std::bad_alloc&) {
        return {{}, std::make_error_code(std::errc::not_enough_memory)};
    }
#else
    if (!state_) {
        return {{}, std::make_error_code(std::errc::invalid_argument)};
    }
    state_.reset();
    return {{}, std::make_error_code(std::errc::operation_not_supported)};
#endif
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
    if (!state_ || !state_->result_.valid()) {
        throw std::future_error(std::future_errc::no_state);
    }
    return state_->result_.get();
#else
    if (!state_) {
        throw std::future_error(std::future_errc::no_state);
    }
    state_.reset();
    throw std::system_error(std::make_error_code(std::errc::operation_not_supported));
#endif
}
#endif

}  // namespace XOS::LanHello
