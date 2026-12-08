/**
 * @file event-looper.cc
 * @brief Drives Win32 window messages and the native task and timer adapter.
 */

#include "../event-looper-backend.h"

#if defined(COMMON_HAS_WINDOWS_RUN_LOOP)

#include "run-loop.h"
#include "../../../diagnostics/check.h"

#include <atomic>
#include <windows.h>

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Uses the message-only window of WindowsRunLoop and optionally owns the message pump.
 */
class WindowsEventLooper final : public EventLooperBackend {
public:

    /**
     * @brief Create the Win32 adapter on the current thread.
     * @param mode Whether the calling application already drives the message pump.
     * @param capacity Maximum pending tasks.
     */
    WindowsEventLooper(EventLooper::Mode mode, std::size_t capacity) : loop_(capacity) {
        if (mode == EventLooper::Mode::OWNED) {
            stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!stop_) {
                throw std::system_error(
                    static_cast<int>(GetLastError()), std::system_category(), "CreateEventW");
            }
        }
    }

    /**
     * @brief Close the owned pump's stop event after dispatch has ended.
     */
    ~WindowsEventLooper() override {
        if (stop_) {
            CloseHandle(stop_);
        }
    }

    /**
     * @brief Borrow the queue attached to the message-only window.
     * @return Copyable task submission handle.
     */
    [[nodiscard]] SequencedTaskRunner GetTaskRunner() const noexcept override {
        return loop_.GetTaskRunner();
    }

    /**
     * @brief Process translated window messages until Quit or WM_QUIT.
     * @return Exit code or a Win32 wait error.
     */
    [[nodiscard]] EventLooper::RunResult Run() override {
        using RunResult = EventLooper::RunResult;
        while (!stopping_.load(std::memory_order_acquire)) {
            MSG message{};
            if (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                if (message.message == WM_QUIT) {
                    Quit();
                    return RunResult::Success(static_cast<int>(message.wParam));
                }
                TranslateMessage(&message);
                DispatchMessageW(&message);
                continue;
            }
            // A persistent stop event prevents losing a quit request before the pump waits.
            if (MsgWaitForMultipleObjectsEx(
                    1, &stop_, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE) == WAIT_FAILED) {
                const std::error_code error(
                    static_cast<int>(GetLastError()), std::system_category());
                Quit();
                return RunResult::Failure(error);
            }
        }
        return RunResult::Success(0);
    }

    /**
     * @brief Close Common work and wake the owned pump without posting WM_QUIT to a host.
     */
    void Quit() override {
        if (stop_) {
            stopping_.store(true, std::memory_order_release);
            CHECK(SetEvent(stop_) != FALSE);
        }
        loop_.Quit();
    }

private:

    /**
     * @brief Message-only window and the existing Win32 timing bridge.
     */
    WindowsRunLoop loop_;
    /**
     * @brief Manual-reset event for an owned pump.
     */
    HANDLE stop_ = nullptr;
    /**
     * @brief Quit request checked before processing messages.
     */
    std::atomic<bool> stopping_{false};
};

}  // namespace

/**
 * @brief Check the supported Win32 event loop modes.
 * @param mode Requested dispatch mode.
 * @return True when using a Win32 message pump.
 */
bool SupportsNativeEventLooper(EventLooper::Mode mode) noexcept {
    return mode == EventLooper::Mode::OWNED || mode == EventLooper::Mode::HOST;
}

/**
 * @brief Allocate the Win32 event backend.
 * @param mode Requested dispatch mode.
 * @param capacity Maximum pending tasks.
 * @return Owned backend.
 */
std::unique_ptr<EventLooperBackend> CreateNativeEventLooper(
    EventLooper::Mode mode,
    std::size_t       capacity) {
    return std::make_unique<WindowsEventLooper>(mode, capacity);
}

}  // namespace XOS::Common::Detail

#endif  // COMMON_HAS_WINDOWS_RUN_LOOP
