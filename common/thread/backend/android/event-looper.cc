/**
 * @file event-looper.cc
 * @brief Dispatches Common tasks and timers on the Android and Wear OS ALooper.
 */

#include "../event-looper-backend.h"
#include "../../../diagnostics/check.h"
#include "../../../diagnostics/log.h"
#include "../../../functional/scope-exit.h"

#include <android/looper.h>

#include <cstdint>
#include <limits>

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Attaches a pollable Common queue to the Android looper on the calling thread.
 */
class AndroidHostEventLooper final : public EventLooperBackend {
public:

    /**
     * @brief Register the Common epoll descriptor with an existing Android looper.
     * @param capacity Maximum pending tasks.
     * @throws std::system_error If the current thread has no looper or registration fails.
     */
    explicit AndroidHostEventLooper(std::size_t capacity) : host_(ALooper_forThread()) {
        if (!host_) {
            throw std::system_error(
                std::make_error_code(std::errc::operation_not_supported),
                "Android HOST requires an ALooper on the current thread");
        }
        if (last_registration_ == std::numeric_limits<std::uintptr_t>::max()) {
            throw std::system_error(std::make_error_code(std::errc::value_too_large));
        }
        poll_         = CreatePollHostEventLooper(capacity);
        descriptor_   = poll_->GetHostDescriptor();
        registration_ = ++last_registration_;
        ALooper_acquire(host_);
        ScopeExit release([this]() noexcept { ALooper_release(host_); });
        if (ALooper_addFd(
                host_,
                descriptor_,
                ALOOPER_POLL_CALLBACK,
                ALOOPER_EVENT_INPUT,
                &OnWake,
                reinterpret_cast<void*>(registration_)) != 1) {
            throw std::system_error(
                std::make_error_code(std::errc::io_error),
                "register Common descriptor with ALooper");
        }
        active_ = this;
        release.Release();
    }

    /**
     * @brief Detach the callback before closing or recycling its descriptor.
     */
    ~AndroidHostEventLooper() override {
        CHECK(!dispatching_);
        // Discarding a task during teardown can install a replacement on the same thread.
        if (active_ == this) {
            active_ = nullptr;
        }
        // The platform already detached registrations whose callbacks returned zero.
        if (registered_) {
            ALooper_removeFd(host_, descriptor_);
        }
        ALooper_release(host_);
    }

    /**
     * @brief Borrow the runner for the queue notified via ALooper.
     * @return Copyable cross-thread task submission handle.
     */
    [[nodiscard]] SequencedTaskRunner GetTaskRunner() const noexcept override {
        return poll_->GetTaskRunner();
    }

    /**
     * @brief Report that Android owns the surrounding message pump.
     * @return Unsupported-operation error.
     */
    [[nodiscard]] EventLooper::RunResult Run() override {
        return poll_->Run();
    }

    /**
     * @brief Close the queue and let the ALooper callback remove its registration.
     */
    void Quit() override {
        poll_->Quit();
    }

private:

    /**
     * @brief Consume one bounded batch of work on Android's looper thread.
     * @param descriptor Borrowed epoll descriptor registered with ALooper.
     * @param events ALooper readiness flags.
     * @param opaque Registration token. It is never dereferenced.
     * @return One to keep the registration, or zero to detach it.
     */
    static int OnWake(int descriptor, int events, void* opaque) noexcept {
        auto* const loop = active_;
        // ALooper may already have copied a readiness notification before removal.
        if (!loop || loop->descriptor_ != descriptor ||
            loop->registration_ != reinterpret_cast<std::uintptr_t>(opaque) || loop->dispatching_) {
            return 1;
        }
        loop->dispatching_ = true;
        const ScopeExit reset([loop]() noexcept { loop->dispatching_ = false; });
        try {
            if (events & (ALOOPER_EVENT_ERROR | ALOOPER_EVENT_HANGUP | ALOOPER_EVENT_INVALID)) {
                Log(LogLevel::FAILURE, "Android ALooper lost the Common wake descriptor");
                loop->Quit();
            } else {
                loop->poll_->DispatchHostEvents();
            }
        } catch (const std::exception& error) {
            Log(LogLevel::FAILURE, error.what());
        } catch (...) {
            Log(LogLevel::FAILURE, "Unhandled exception in Android EventLooper callback");
        }
        loop->registered_ = loop->poll_->GetHostDescriptor() >= 0;
        return loop->registered_ ? 1 : 0;
    }

    /**
     * @brief Per-thread bridge attached to the current Android looper.
     */
    static inline thread_local AndroidHostEventLooper* active_ =
        /**
         * @brief Current callback owner.
         */
        nullptr;
    /**
     * @brief Stale callback guard.
     */
    static inline thread_local std::uintptr_t last_registration_ = 0;

    /**
     * @brief Retained Android looper.
     */
    ALooper* const host_;
    /**
     * @brief Owns the epoll and timerfd pair.
     */
    std::unique_ptr<EventLooperBackend> poll_;
    /**
     * @brief Token passed to ALooper.
     */
    std::uintptr_t registration_ = 0;
    /**
     * @brief Descriptor to detach on teardown.
     */
    int descriptor_ = -1;
    /**
     * @brief Guards nested platform callbacks.
     */
    bool dispatching_ = false;
    /**
     * @brief Whether ALooper still owns a watch.
     */
    bool registered_ = true;
};

}  // namespace

/**
 * @brief Attach Common to the Android thread that owns an ALooper.
 * @param capacity Maximum pending tasks.
 * @return Owned Android adapter.
 */
std::unique_ptr<EventLooperBackend> CreateAndroidHostEventLooper(std::size_t capacity) {
    return std::make_unique<AndroidHostEventLooper>(capacity);
}

}  // namespace XOS::Common::Detail
