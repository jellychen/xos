/**
 * @file application.h
 * @brief Owns the desktop event loop, windows, outputs and UI timers.
 */

#ifndef NXR_UI_PLATFORM_APPLICATION_H
#define NXR_UI_PLATFORM_APPLICATION_H

#include "backend-kind.h"
#include "screen.h"
#include "window.h"

#include "common/thread/sequenced-task-runner.h"

#include <cstdint>
#include <deque>
#include <map>
#include <utility>
#include <vector>

namespace XOS::Common {
class EventLooper;
}

namespace XOS::UI {

struct WindowOptions;

namespace Detail {
class DesktopBackend;
}

/**
 * @brief Drives one native desktop session.
 * @details Create and use one Application on the main thread. Window, timer and client
 *          callbacks all run there. Callbacks can change windows and timers.
 *          An existing Common HOST looper can be reused and must outlive this application.
 */
class Application final {
public:

    /**
     * @brief Opaque timer identity. Zero denotes a rejected timer.
     */
    using TimerId = std::uint64_t;

    /**
     * @brief Open a desktop connection on the main thread.
     * @param kind Native backend selection.
     * @return Owned application, or null if the backend is unsupported or unavailable.
     */
    [[nodiscard]] static std::unique_ptr<Application> Create(
        BackendKind kind = BackendKind::AUTOMATIC);

    /**
     * @brief Close native windows and discard pending callbacks.
     * @pre Destroy on the UI thread outside native event dispatch and task callbacks.
     */
    ~Application();

    /**
     * @brief Report the session's active backend.
     * @return Concrete native backend.
     */
    [[nodiscard]] BackendKind GetBackend() const noexcept;

    /**
     * @brief Obtain the UI thread's Common task sequence.
     * @return Copyable runner for posting immediate, delayed or cancellable work from any thread.
     * @details Obtain the handle on the UI thread. A runner borrowed from an external host
     *          follows the lifetime of that host.
     */
    [[nodiscard]] Common::SequencedTaskRunner GetTaskRunner() const noexcept;

    /**
     * @brief Enumerate connected displays.
     * @return Current display snapshots.
     */
    [[nodiscard]] std::vector<Screen> GetScreens() const;

    /**
     * @brief Create and show a native desktop window.
     * @param options Initial size, title and behavior.
     * @return Shared window or null if the options or native drawable are unavailable.
     */
    [[nodiscard]] std::shared_ptr<Window> OpenWindow(const WindowOptions& options);

    /**
     * @brief Compatibility spelling for OpenWindow.
     * @param options Initial size, title and behavior.
     * @return Shared window or null if opening fails.
     * @details Prefer OpenWindow in code that includes the Win32 SDK.
     */
    [[nodiscard]] std::shared_ptr<Window>(CreateWindow)(const WindowOptions& options) {
        return OpenWindow(options);
    }

    /**
     * @brief Add a monotonic timer which dispatches on the UI thread.
     * @param interval Delay between invocations, in milliseconds and at least one millisecond.
     * @param repeating True to reschedule until canceled.
     * @param callback Callback owned by the application until delivery or cancellation.
     * @return ID for cancellation, or zero for invalid input.
     */
    [[nodiscard]] TimerId
    StartTimer(std::chrono::milliseconds interval, bool repeating, std::function<void()> callback);

    /**
     * @brief Remove a timer, including a repeating timer from inside its callback.
     * @param id ID returned by StartTimer.
     */
    void CancelTimer(TimerId id) noexcept;

    /**
     * @brief Pump native events, timers and pending frames once.
     * @param maxWait Maximum native idle wait in milliseconds.
     * @return True while the event loop can continue.
     * @pre Call from outside the application's callbacks.
     */
    bool Pump(std::chrono::milliseconds maxWait = {});

    /**
     * @brief Run until Quit, a native disconnect, or the final window closes.
     */
    void Run();

    /**
     * @brief Request loop exit from the UI thread.
     */
    void Quit() noexcept;

private:

    friend class Window;

    /**
     * @brief Retains one cancellable timer and its next monotonic deadline.
     */
    struct Timer {
        /**
         * @brief Next eligible callback time.
         */
        Window::Clock::time_point due_;

        /**
         * @brief Repeat interval, with zero used for single-shot timers.
         */
        std::chrono::milliseconds repeat_;

        /**
         * @brief Shared callable so cancellation during dispatch is safe.
         */
        std::shared_ptr<std::function<void()>> callback_;
    };

    /**
     * @brief Adopt a successfully opened native session.
     * @param backend Owned native backend.
     * @param looper Owned task-capable host adapter, or null when borrowing the current adapter.
     */
    Application(
        std::unique_ptr<Detail::DesktopBackend> backend,
        std::unique_ptr<Common::EventLooper>    looper);

    /**
     * @brief Enqueue an application message addressed to a specific window.
     * @param recipient Weak window identity that does not extend the window's lifetime.
     * @param message Owned data retained until dispatch or shutdown.
     * @return True when the application is still accepting work.
     */
    bool QueueWindowMessage(std::weak_ptr<Window> recipient, WindowMessage message);

    /**
     * @brief Dispatch ready window messages, timers and frames, then retire closed windows.
     */
    void DispatchWork();

    /**
     * @brief Schedule newly queued work in the integrated native loop.
     * @param due Earliest monotonic time, with the default epoch meaning ready now.
     */
    void ScheduleWork(Window::Clock::time_point due = {}) noexcept;

    /**
     * @brief Run a host-loop work batch, then schedule the next deadline or stop.
     */
    void DispatchHostWork();

    /**
     * @brief Reconcile native input after opening or closing owned modal windows.
     */
    void UpdateModalWindows();

    /**
     * @brief Find the first deadline for a posted message, timer or drawable window.
     * @return Next monotonic wake time, or no value while idle.
     */
    [[nodiscard]] std::optional<Window::Clock::time_point> GetWorkDeadline() const noexcept;

    /**
     * @brief Compute the earliest pending deadline.
     * @param limit Caller-supplied upper bound on the wait.
     * @return Native wait budget rounded up to whole milliseconds.
     */
    [[nodiscard]] std::chrono::milliseconds GetWait(std::chrono::milliseconds limit) const;

    /**
     * @brief Task adapter created for this application, if the thread had no host loop.
     */
    std::unique_ptr<Common::EventLooper> owned_looper_;

    /**
     * @brief Submission handle bound to the native UI thread.
     */
    Common::SequencedTaskRunner task_runner_;

    /**
     * @brief Native desktop connection and event source.
     */
    std::unique_ptr<Detail::DesktopBackend> backend_;

    /**
     * @brief Live windows in creation order.
     */
    std::vector<std::shared_ptr<Window>> windows_;

    /**
     * @brief Dispatch snapshot reused until registration or retirement changes the window list.
     *        Callbacks retain their own copy of the handle across nested event pumps.
     */
    std::shared_ptr<const std::vector<std::shared_ptr<Window>>> dispatch_windows_;

    /**
     * @brief A close request arrived, or an active frame still holds a closing native window.
     */
    bool retirement_pending_ = false;

    /**
     * @brief Posted messages in insertion order with weak recipients and owned payloads.
     */
    std::deque<std::pair<std::weak_ptr<Window>, WindowMessage>> window_messages_;

    /**
     * @brief Registered application timers keyed by cancellation ID.
     */
    std::map<TimerId, Timer> timers_;

    /**
     * @brief Prevents reentry if an application callback runs a nested native loop.
     */
    bool dispatching_ = false;

    /**
     * @brief Next nonzero identity for timer registration.
     */
    TimerId next_timer_ = 1;

    /**
     * @brief True once the native event loop has been asked to return.
     */
    bool quit_ = false;
};

}

#endif
