/**
 * @file poll-host-event-looper.cc
 * @brief Gives Linux and Android host loops a pollable epoll descriptor for tasks and timerfd
 * deadlines.
 */

#include "../event-looper-backend.h"

#if defined(__linux__) && !defined(__OHOS__)

#include "io-run-loop.h"
#include "../../../functional/scope-exit.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <sys/timerfd.h>
#include <unistd.h>

namespace XOS::Common::Detail {

/**
 * @brief Adapts the Common epoll loop to the wait already owned by a platform host.
 */
class PollHostEventLooper final : public EventLooperBackend {
public:

    /**
     * @brief Put one monotonic timerfd in the same epoll instance as producer wakeups.
     * @param capacity Maximum pending tasks.
     * @throws std::system_error If the timer cannot be created or registered.
     */
    explicit PollHostEventLooper(std::size_t capacity) : loop_(capacity, 1) {
        const int timer = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
        if (timer < 0) {
            throw std::system_error(errno, std::generic_category(), "timerfd_create");
        }
        ScopeExit  cleanup([timer]() noexcept { close(timer); });
        const auto watch = loop_.Watch(
            timer, PosixIoRunLoop::Interest::READ, [this](int fd, PosixIoRunLoop::Events) {
                std::uint64_t expired;
                ssize_t       readCount;
                do {
                    readCount = read(fd, &expired, sizeof(expired));
                } while (readCount < 0 && errno == EINTR);
                if (readCount < 0 && errno != EAGAIN) {
                    throw std::system_error(errno, std::generic_category(), "read host timerfd");
                }
                armed_.reset();
            });
        if (!watch) {
            throw std::system_error(watch.GetError(), "register host timerfd");
        }
        timer_ = timer;
        cleanup.Release();
    }

    /**
     * @brief Close the timer descriptor after the host stops processing readiness.
     */
    ~PollHostEventLooper() override {
        close(timer_);
    }

    /**
     * @brief Borrow the host-bound task queue.
     * @return Copyable cross-thread task submission handle.
     */
    [[nodiscard]] SequencedTaskRunner GetTaskRunner() const noexcept override {
        return loop_.GetTaskRunner();
    }

    /**
     * @brief Leave ownership of the native wait with the GUI host.
     * @return Unsupported-operation error.
     */
    [[nodiscard]] EventLooper::RunResult Run() override {
        return EventLooper::RunResult::Failure(
            std::make_error_code(std::errc::operation_not_supported));
    }

    /**
     * @brief Stop dispatch and wake the GUI's native wait.
     */
    void Quit() override {
        stopped_.store(true, std::memory_order_release);
        loop_.Quit();
    }

    /**
     * @brief Expose one descriptor for both new posts and timer expiration.
     * @return Borrowed epoll descriptor or -1 after shutdown.
     */
    [[nodiscard]] int GetHostDescriptor() const noexcept override {
        return stopped_.load(std::memory_order_acquire) ? -1 : loop_.GetNativeDescriptor();
    }

    /**
     * @brief Drain native wake signals and refresh the earliest monotonic deadline.
     * @return True if any task or timer callback ran.
     */
    bool DispatchHostEvents() override {
        if (stopped_.load(std::memory_order_acquire)) {
            return false;
        }
        bool ran;
        try {
            ran = loop_.DispatchNativeBatch();
        } catch (...) {
            ArmNextDeadline();
            throw;
        }
        ArmNextDeadline();
        return ran;
    }

private:

    /**
     * @brief Arm the timerfd for the earliest deadline still queued.
     */
    void ArmNextDeadline() {
        const auto next = loop_.NextDeadline();
        if (next == armed_) {
            return;
        }
        itimerspec spec{};
        if (next) {
            using namespace std::chrono;
            const auto remaining = std::clamp(
                ceil<nanoseconds>(Deadline(*next).Remaining()),
                nanoseconds(1),
                duration_cast<nanoseconds>(hours(24)));
            const auto wholeSeconds = duration_cast<seconds>(remaining);
            spec.it_value.tv_sec    = static_cast<time_t>(wholeSeconds.count());
            spec.it_value.tv_nsec   = static_cast<long>((remaining - wholeSeconds).count());
        }
        if (timerfd_settime(timer_, 0, &spec, nullptr) != 0) {
            throw std::system_error(errno, std::generic_category(), "arm host timerfd");
        }
        armed_ = next;
    }

    /**
     * @brief Bounded task queue and epoll instance.
     */
    PosixIoRunLoop loop_;
    /**
     * @brief Owned descriptor for the GUI deadline.
     */
    int timer_ = -1;
    /**
     * @brief Owner-thread deadline currently armed.
     */
    std::optional<Deadline::TimePoint> armed_;
    /**
     * @brief Stops further host polling after Quit().
     */
    std::atomic<bool> stopped_{false};
};

/**
 * @brief Create the descriptor exposed to the native host.
 * @param capacity Maximum pending tasks.
 * @return Owned adapter.
 */
std::unique_ptr<EventLooperBackend> CreatePollHostEventLooper(std::size_t capacity) {
    return std::make_unique<PollHostEventLooper>(capacity);
}

}  // namespace XOS::Common::Detail

#endif  // Linux or Android
