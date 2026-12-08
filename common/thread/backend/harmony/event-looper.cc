/**
 * @file event-looper.cc
 * @brief Schedules bounded Common work on an OpenHarmony ArkTS thread using Node-API.
 */

#include "event-looper.h"
#include "../event-looper-backend.h"
#include "../posix/io-run-loop.h"
#include "../../task-queue-state.h"
#include "../../../diagnostics/check.h"
#include "../../../diagnostics/log.h"
#include "../../../functional/scope-exit.h"

#include <chrono>
#include <thread>

namespace XOS::Common::Detail {

/**
 * @brief Keeps callbacks safe after the C++ adapter detaches from the environment.
 */
struct HarmonyDispatchContext {
    class HarmonyHostEventLooper*
        /**
         * @brief Borrowed adapter, only accessed on the host thread.
         */
        backend_;
};

/**
 * @brief Coalesces wakes to one Node-API call and dispatches only on the ArkTS thread.
 */
class HarmonyHostEventLooper final : public EventLooperBackend {
public:

    /**
     * @brief Construct the adapter and publish the thread's Common task and timer handles.
     * @param env Node-API environment borrowed from the current thread.
     * @param capacity Maximum pending tasks and timers.
     * @return The installed looper or a portable setup error.
     */
    [[nodiscard]] static EventLooper::CreateResult Create(napi_env env, std::size_t capacity) {
        using Result = EventLooper::CreateResult;
        if (!env || capacity == 0) {
            return Result::Failure(std::make_error_code(std::errc::invalid_argument));
        }
        if (EventLooper::Current()) {
            return Result::Failure(std::make_error_code(std::errc::device_or_resource_busy));
        }
        try {
            return EventLooper::Adopt(
                EventLooper::Mode::HOST, std::make_unique<HarmonyHostEventLooper>(env, capacity));
        } catch (const std::system_error& error) {
            return Result::Failure(error.code());
        }
    }

    /**
     * @brief Install the UI wake callback and start the timed waiter.
     * @param env Environment that will dispatch the callback and invoke cleanup.
     * @param capacity Maximum pending tasks.
     * @throws std::system_error If the native wake, cleanup hook or waiter cannot be installed.
     */
    HarmonyHostEventLooper(napi_env env, std::size_t capacity)
        : loop_(capacity, 1), queue_(loop_.GetTaskRunner().queue_.lock()), env_(env) {
        // Node-API keeps the context alive until all scheduled invocations have been retired.
        auto context      = std::make_unique<HarmonyDispatchContext>();
        context->backend_ = this;
        napi_value name;
        CheckStatus(
            napi_create_string_utf8(env, "Common EventLooper", NAPI_AUTO_LENGTH, &name),
            "create OpenHarmony EventLooper resource name");
        CheckStatus(
            napi_create_threadsafe_function(
                env,
                nullptr,
                nullptr,
                name,
                1,
                1,
                context.get(),
                &Finalize,
                context.get(),
                &Dispatch,
                &wake_),
            "create OpenHarmony EventLooper wake function");
        context_ = context.release();
        ScopeExit rollback([this]() noexcept { Detach(true); });
        CheckStatus(
            napi_add_env_cleanup_hook(env, &Cleanup, context_),
            "register OpenHarmony EventLooper cleanup");
        cleanup_registered_ = true;
        CheckStatus(
            napi_unref_threadsafe_function(env, wake_),
            "unref OpenHarmony EventLooper wake function");
        waiter_ = std::thread([this] { WaitForWork(); });
        rollback.Release();
    }

    /**
     * @brief Stop scheduling and invalidate outstanding callbacks before releasing the queue.
     */
    ~HarmonyHostEventLooper() override {
        CHECK(!dispatching_);
        Detach(true);
    }

    /**
     * @brief Borrow the queue whose work will run on the ArkTS thread.
     * @return Copyable cross-thread task submission handle.
     */
    [[nodiscard]] SequencedTaskRunner GetTaskRunner() const noexcept override {
        return loop_.GetTaskRunner();
    }

    /**
     * @brief Leave ownership of the host's event loop with ArkTS.
     * @return Unsupported-operation error.
     */
    [[nodiscard]] EventLooper::RunResult Run() override {
        return EventLooper::RunResult::Failure(
            std::make_error_code(std::errc::operation_not_supported));
    }

    /**
     * @brief Close the task queue and wake the timed waiter.
     */
    void Quit() override {
        loop_.Quit();
    }

private:

    /**
     * @brief Convert native initialization failures to portable platform errors.
     * @param status Node-API operation status.
     * @param operation Operation that produced the status.
     * @throws std::system_error If the operation failed.
     */
    static void CheckStatus(napi_status status, const char* operation) {
        if (status != napi_ok) {
            const auto error =
                status == napi_invalid_arg ? std::errc::invalid_argument : std::errc::io_error;
            throw std::system_error(std::make_error_code(error), operation);
        }
    }

    /**
     * @brief Wait for an eligible task or timer and enqueue a single wake for ArkTS.
     */
    void WaitForWork() {
        std::unique_lock lock(queue_->mutex_);
        while (!queue_->closed_after_) {
            const auto deadline = queue_->NextDeadlineLocked();
            if (wake_pending_ || !deadline || *deadline == Deadline::TimePoint::max()) {
                queue_->ready_.wait(lock);
                continue;
            }
            if (*deadline > Deadline::Clock::now()) {
                queue_->ready_.wait_until(lock, *deadline);
                continue;
            }

            // Drop the queue lock before calling into the host. The callback takes this lock.
            wake_pending_ = true;
            lock.unlock();
            const auto status =
                napi_call_threadsafe_function(wake_, nullptr, napi_tsfn_nonblocking);
            lock.lock();
            if (status == napi_ok || status == napi_queue_full) {
                continue;
            }
            wake_pending_ = false;
            if (status == napi_closing) {
                // A closing TSFN must not be used again by this producer.
                wake_closing_ = true;
                break;
            }

            // Back off on transient host failures so a ready task cannot busy-spin.
            using namespace std::chrono_literals;
            queue_->ready_.wait_until(lock, Deadline::Clock::now() + 10ms, [this] {
                return queue_->closed_after_.has_value();
            });
        }
    }

    /**
     * @brief Run a bounded batch on the host thread and reenable producer wakes.
     * @param env Live environment, or null when Node-API is draining canceled callbacks.
     * @param opaque Callback context owned by Node-API.
     */
    static void Dispatch(napi_env env, napi_value, void* opaque, void*) noexcept {
        auto* const backend = static_cast<HarmonyDispatchContext*>(opaque)->backend_;
        if (!env || !backend) {
            return;
        }
        backend->dispatching_ = true;
        const ScopeExit finish([backend]() noexcept {
            backend->dispatching_ = false;
            const std::lock_guard lock(backend->queue_->mutex_);
            backend->wake_pending_ = false;
            backend->queue_->ready_.notify_one();
        });
        try {
            backend->loop_.DispatchNativeBatch();
        } catch (const std::exception& error) {
            Log(LogLevel::FAILURE, error.what());
        } catch (...) {
            Log(LogLevel::FAILURE, "Unhandled exception in OpenHarmony EventLooper callback");
        }
    }

    /**
     * @brief Detach the backend before the host environment becomes unusable.
     * @param opaque Context of this environment's wake callback.
     */
    static void Cleanup(void* opaque) noexcept {
        auto* const backend = static_cast<HarmonyDispatchContext*>(opaque)->backend_;
        if (!backend) {
            return;
        }
        // Close both the task queue and the facade-owned timer queue during environment teardown.
        if (auto* facade = EventLooper::Current()) {
            facade->Quit();
        }
        backend->Detach(false);
    }

    /**
     * @brief Delete the wake context when Node-API can no longer invoke it.
     * @param opaque Context transferred at native wake creation.
     */
    static void Finalize(napi_env, void* opaque, void*) noexcept {
        delete static_cast<HarmonyDispatchContext*>(opaque);
    }

    /**
     * @brief Stop the waiter and disconnect the context from the backend on the host thread.
     * @param removeHook Whether this call is outside the environment cleanup hook.
     */
    void Detach(bool removeHook) noexcept {
        if (!context_) {
            return;
        }
        context_->backend_ = nullptr;
        Quit();
        if (waiter_.joinable()) {
            waiter_.join();
        }
        if (removeHook && cleanup_registered_) {
            napi_remove_env_cleanup_hook(env_, &Cleanup, context_);
        }
        if (!wake_closing_) {
            napi_release_threadsafe_function(wake_, napi_tsfn_abort);
        }
        context_ = nullptr;
    }

    /**
     * @brief Owner's task dispatcher.
     */
    PosixIoRunLoop loop_;
    /**
     * @brief State observed by the waiter.
     */
    const std::shared_ptr<TaskQueueState> queue_;
    /**
     * @brief Borrowed host environment.
     */
    const napi_env env_;
    /**
     * @brief Asynchronous host entry.
     */
    napi_threadsafe_function wake_ = nullptr;
    /**
     * @brief Owned by the wake finalizer.
     */
    HarmonyDispatchContext* context_ = nullptr;
    /**
     * @brief Only waits and queues wakes.
     */
    std::thread waiter_;
    /**
     * @brief Protected by queue_->mutex_.
     */
    bool wake_pending_ = false;
    /**
     * @brief Read after joining the waiter.
     */
    bool wake_closing_ = false;
    /**
     * @brief Owner-thread hook state.
     */
    bool cleanup_registered_ = false;
    /**
     * @brief True during an ArkTS callback.
     */
    bool dispatching_ = false;
};

}  // namespace XOS::Common::Detail

namespace XOS::Common {

/**
 * @brief Install a Common looper on the owner of an OpenHarmony Node-API environment.
 * @param env Live environment borrowed from the calling host thread.
 * @param taskCapacity Maximum pending tasks and timers.
 * @return Thread-bound host looper or a setup error.
 */
EventLooper::CreateResult CreateHarmonyEventLooper(napi_env env, std::size_t taskCapacity) {
    return Detail::HarmonyHostEventLooper::Create(env, taskCapacity);
}

}  // namespace XOS::Common
