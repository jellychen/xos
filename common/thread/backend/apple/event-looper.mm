/**
 * @file event-looper.mm
 * @brief Connects EventLooper to an owned or host-managed Core Foundation run loop.
 */

#include "../event-looper-backend.h"
#include "event-loop-pump.h"
#include "run-loop.h"

#include <atomic>

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Hosts Common work in the Apple run loop and optionally drives its default mode.
 */
class AppleEventLooper final : public EventLooperBackend {
public:

    /**
     * @brief Create a native task source and a stop signal for owned dispatch.
     * @param mode Whether the application owns the host run loop.
     * @param capacity Maximum pending tasks.
     */
    AppleEventLooper(EventLooper::Mode mode, std::size_t capacity)
        : loop_(capacity), owned_(mode == EventLooper::Mode::OWNED), pump_(owned_, stopping_) {
    }

    /**
     * @brief Borrow the queue attached to the current CFRunLoop.
     * @return Copyable task submission handle.
     */
    [[nodiscard]] SequencedTaskRunner GetTaskRunner() const noexcept override {
        return loop_.GetTaskRunner();
    }

    /**
     * @brief Drive default-mode sources until Common or Core Foundation stops the loop.
     * @return Successful exit.
     */
    [[nodiscard]] EventLooper::RunResult Run() override {
        pump_.Run();
        if (!stopping_.load(std::memory_order_acquire)) {
            Quit();
        }
        return EventLooper::RunResult::Success(0);
    }

    /**
     * @brief Detach Common work from the active pump and wake an owned wait.
     */
    void Quit() override {
        if (owned_) {
            stopping_.store(true, std::memory_order_release);
            pump_.Wake();
        }
        loop_.Quit();
    }

private:

    /**
     * @brief Sources and native timer registered on this thread.
     */
    AppleRunLoop loop_;
    /**
     * @brief True when Common drives the native loop.
     */
    const bool owned_;
    /**
     * @brief Cross-thread stop flag for the owned pump.
     */
    std::atomic<bool> stopping_{false};
    /**
     * @brief Default-mode dispatcher and stop signal.
     */
    AppleEventLoopPump pump_;
};

}  // namespace

/**
 * @brief Check the native modes implemented on Apple platforms.
 * @param mode Requested dispatch mode.
 * @return True for owned or hosted native dispatch.
 */
bool SupportsNativeEventLooper(EventLooper::Mode mode) noexcept {
    return mode == EventLooper::Mode::OWNED || mode == EventLooper::Mode::HOST;
}

/**
 * @brief Allocate the Apple event backend.
 * @param mode Requested dispatch mode.
 * @param capacity Maximum pending tasks.
 * @return Owned backend.
 */
std::unique_ptr<EventLooperBackend> CreateAppleEventLooper(
    EventLooper::Mode mode,
    std::size_t       capacity) {
    return std::make_unique<AppleEventLooper>(mode, capacity);
}

}  // namespace XOS::Common::Detail
