/**
 * @file application.cc
 * @brief Integrates native waits with monotonic timer and frame deadlines.
 */

#include "application.h"

#include "platform/desktop-backend.h"
#include "window-options.h"

#include "common/functional/scope-exit.h"
#include "common/thread/event-looper.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief The desktop application using this thread's native display pump.
 */
thread_local Application* currentApplication = nullptr;

}

/**
 * @brief Open the selected native desktop session.
 * @param kind Requested backend.
 * @return Owned application or null when native initialization fails.
 */
std::unique_ptr<Application> Application::Create(BackendKind kind) {
    const auto* current = Common::EventLooper::Current();
    if (currentApplication || (current && !current->IsHost())) {
        return {};
    }
    auto backend = Detail::CreateDesktopBackend(kind);
    if (!backend) {
        return {};
    }

    std::unique_ptr<Common::EventLooper> looper;
    if (!current) {
        constexpr std::size_t kTaskCapacity = 1024;
        auto result = Common::EventLooper::Create(Common::EventLooper::Mode::HOST, kTaskCapacity);
        if (!result) {
            return {};
        }
        looper = std::move(result.GetValue());
    }
    return std::unique_ptr<Application>(new Application(std::move(backend), std::move(looper)));
}

/**
 * @brief Store the native event source.
 * @param backend Owned desktop connection.
 * @param looper Owned Common task adapter, or null when the current host is borrowed.
 */
Application::Application(
    std::unique_ptr<Detail::DesktopBackend> backend,
    std::unique_ptr<Common::EventLooper>    looper)
    : owned_looper_(std::move(looper)),
      task_runner_(Common::EventLooper::CurrentTaskRunner()),
      backend_(std::move(backend)) {
    backend_->SetWorkHandler([this] { DispatchHostWork(); });
    currentApplication = this;
}

/**
 * @brief Destroy windows before disconnecting their native backend.
 */
Application::~Application() {
    backend_->SetWorkHandler({});
    if (owned_looper_) {
        owned_looper_->Quit();
    }
    for (auto it = windows_.rbegin(); it != windows_.rend(); ++it) {
        (*it)->Release();
    }
    currentApplication = nullptr;
}

/**
 * @brief Query the active window system.
 * @return Concrete backend identity.
 */
BackendKind Application::GetBackend() const noexcept {
    return backend_->GetKind();
}

/**
 * @brief Capture the Common task runner serviced by this native UI thread.
 * @return Cross-thread submission handle for the current host looper.
 */
Common::SequencedTaskRunner Application::GetTaskRunner() const noexcept {
    return task_runner_;
}

/**
 * @brief Read the current display topology.
 * @return Backend display snapshots.
 */
std::vector<Screen> Application::GetScreens() const {
    return backend_->GetScreens();
}

/**
 * @brief Validate dimensions and register a newly created native window.
 * @param options Initial window properties.
 * @return Shared native window or null if creation fails.
 */
std::shared_ptr<Window> Application::OpenWindow(const WindowOptions& options) {
    constexpr int kMaxLogicalSize = 16384;
    const auto    validAxis       = [](int initial, int minimum, int maximum) {
        return initial > 0 && initial <= kMaxLogicalSize && minimum >= 0 &&
               minimum <= kMaxLogicalSize && maximum >= 0 && maximum <= kMaxLogicalSize &&
               (!maximum || minimum <= maximum);
    };
    if ((options.anchor_ &&
         (options.popup_placement_ || static_cast<unsigned>(*options.anchor_) > 8)) ||
        (!options.focusable_ && options.modal_) ||
        (options.popup_placement_ && (!options.owner_ || !options.borderless_ || options.modal_ ||
                                      !options.owner_->SupportsNativeToolPopup() ||
                                      !options.popup_placement_->anchor_.isFinite() ||
                                      options.popup_placement_->anchor_.isEmpty() ||
                                      options.popup_placement_->size_.isEmpty() ||
                                      !std::isfinite(options.popup_placement_->size_.width()) ||
                                      !std::isfinite(options.popup_placement_->size_.height()))) ||
        !validAxis(options.width_, options.min_width_, options.max_width_) ||
        !validAxis(options.height_, options.min_height_, options.max_height_) ||
        (options.owner_ &&
         (options.owner_->IsClosed() ||
          std::find(windows_.begin(), windows_.end(), options.owner_) == windows_.end()))) {
        return {};
    }

    auto normalized = options;
    if (!IsValidWindowBackdrop(options.backdrop_) || !normalized.ResolveTitleBar(GetBackend())) {
        return {};
    }
    normalized.width_ = std::clamp(
        options.width_,
        std::max(1, options.min_width_),
        options.max_width_ ? options.max_width_ : kMaxLogicalSize);
    normalized.height_ = std::clamp(
        options.height_,
        std::max(1, options.min_height_),
        options.max_height_ ? options.max_height_ : kMaxLogicalSize);

    /*
     * Resolve implicit tools before creating the platform handle. A late style
     * change can briefly publish an independent taskbar item during startup.
     */
    normalized.SetRole(options.GetRole());
    if (normalized.tool_window_ && !options.modal_ && options.focusable_ && !options.anchor_ &&
        !normalized.owner_ && GetBackend() == BackendKind::WAYLAND) {
        /*
         * Prefer a transient when possible. Standalone tools can still use a
         * regular xdg_toplevel when the compositor has no task-list control.
         */
        const auto owner = std::find_if(windows_.rbegin(), windows_.rend(), [](const auto& window) {
            return !window->IsClosed() && !window->GetOwner();
        });
        if (owner != windows_.rend()) {
            normalized.owner_ = *owner;
        }
    }

    if (options.modal_ && (!normalized.owner_ || normalized.owner_->IsInputBlocked())) {
        return {};
    }

    auto window = backend_->OpenWindow(normalized);
    if (window) {
        windows_.push_back(window);
        dispatch_windows_.reset();
        retirement_pending_ |= window->IsClosed();
        window->application_ = this;
        if (options.modal_) {
            normalized.owner_->modal_child_ = window;
        }
        UpdateModalWindows();
        ScheduleWork();
    }
    return window;
}

/**
 * @brief Append an owned message and wake the normal native event loop.
 * @param recipient Weak identity of the target window.
 * @param message Data retained until this queue entry is consumed.
 * @return True when the live application accepted the message.
 */
bool Application::QueueWindowMessage(std::weak_ptr<Window> recipient, WindowMessage message) {
    if (quit_) {
        return false;
    }
    window_messages_.emplace_back(std::move(recipient), std::move(message));
    ScheduleWork();
    return true;
}

/**
 * @brief Record a timer deadline relative to the monotonic clock.
 * @param interval Positive interval in milliseconds.
 * @param repeating True for an ongoing timer.
 * @param callback Owned callback executed on the UI thread.
 * @return Timer ID or zero when the timer is invalid.
 */
Application::TimerId Application::StartTimer(
    std::chrono::milliseconds interval,
    bool                      repeating,
    std::function<void()>     callback) {
    /*
     * Keep deadline arithmetic representable across steady-clock implementations.
     */
    if (!callback || interval <= std::chrono::milliseconds::zero() ||
        interval > std::chrono::hours(24 * 365)) {
        return 0;
    }
    const auto id  = next_timer_++;
    const auto due = Window::Clock::now() + interval;
    timers_.emplace(
        id,
        Timer{
            due,
            repeating ? interval : std::chrono::milliseconds::zero(),
            std::make_shared<std::function<void()>>(std::move(callback)),
        });
    backend_->ScheduleWork(due);
    return id;
}

/**
 * @brief Cancel a pending timer by identity.
 * @param id Timer identity returned by StartTimer.
 */
void Application::CancelTimer(TimerId id) noexcept {
    timers_.erase(id);
}

/**
 * @brief Dispatch ready work around a bounded native wait.
 * @param maxWait Caller-supplied wait limit.
 * @return True while the application is running.
 */
bool Application::Pump(std::chrono::milliseconds maxWait) {
    if (quit_) {
        return false;
    }
    const bool hadWindows = !windows_.empty();
    DispatchWork();
    if (quit_ || (hadWindows && windows_.empty())) {
        return !quit_;
    }
    if (!backend_->Pump(GetWait(maxWait))) {
        Quit();
        return false;
    }
    DispatchWork();
    return !quit_;
}

/**
 * @brief Drive the loop until exit or the final window closes.
 */
void Application::Run() {
    if (windows_.empty() || quit_) {
        return;
    }
    ScheduleWork();
    if (backend_->RunHostLoop()) {
        return;
    }
    while (!windows_.empty() && Pump(std::chrono::hours(1))) {
    }
}

/**
 * @brief Request a return from the UI event loop.
 */
void Application::Quit() noexcept {
    quit_ = true;
    backend_->StopHostLoop();
    if (owned_looper_) {
        owned_looper_->Quit();
    }
}

/**
 * @brief Enqueue the next eligible UI work batch on the integrated host loop.
 * @param due Earliest monotonic time, with the default epoch meaning ready now.
 */
void Application::ScheduleWork(Window::Clock::time_point due) noexcept {
    if (!quit_) {
        backend_->ScheduleWork(due);
    }
}

/**
 * @brief Run application work from the integrated native event source.
 */
void Application::DispatchHostWork() {
    if (quit_ || dispatching_) {
        return;
    }
    DispatchWork();
    if (quit_ || windows_.empty()) {
        backend_->StopHostLoop();
    }

    if (!quit_) {
        if (const auto due = GetWorkDeadline()) {
            backend_->ScheduleWork(*due);
        }
    }
}

/**
 * @brief Run a stable batch while allowing callbacks to create or cancel work.
 */
void Application::DispatchWork() {
    const bool                   outerDispatch = std::exchange(dispatching_, true);
    const XOS::Common::ScopeExit resume([&]() noexcept { dispatching_ = outerDispatch; });

    /*
     * Bound the batch so busy receivers yield to timers and frames.
     */
    constexpr std::size_t kMessageBatchSize = 64;
    const auto            messageCount      = std::min(window_messages_.size(), kMessageBatchSize);
    for (std::size_t index = 0; index < messageCount && !quit_ && !window_messages_.empty();
         ++index) {
        auto [recipient, message] = std::move(window_messages_.front());
        window_messages_.pop_front();
        if (const auto window = recipient.lock()) {
            window->SendWindowMessage(message);
        }
    }

    const auto           now = Window::Clock::now();
    std::vector<TimerId> ready;
    for (const auto& [id, timer] : timers_) {
        if (timer.due_ <= now) {
            ready.push_back(id);
        }
    }
    std::stable_sort(ready.begin(), ready.end(), [&](TimerId left, TimerId right) {
        return timers_.at(left).due_ < timers_.at(right).due_;
    });

    for (const auto id : ready) {
        auto timer = timers_.find(id);
        if (quit_ || timer == timers_.end()) {
            continue;
        }
        auto callback = timer->second.callback_;
        if (timer->second.repeat_ == std::chrono::milliseconds::zero()) {
            timers_.erase(timer);
        } else {
            /*
             * Skip elapsed intervals after a slow dispatch instead of replaying them.
             */
            timer->second.due_ = Window::Clock::now() + timer->second.repeat_;
        }
        (*callback)();
    }

    /*
     * Opening or closing a window invalidates the cached registration list. A dispatch already
     * on the stack holds the old list until every callback in its batch has returned.
     */
    if (!dispatch_windows_ && !windows_.empty()) {
        dispatch_windows_ = std::make_shared<const std::vector<std::shared_ptr<Window>>>(windows_);
    }
    const auto windows = dispatch_windows_;
    if (!windows) {
        return;
    }
    for (const auto& window : *windows) {
        if (quit_) {
            break;
        }
        window->RenderPending();
    }

    /*
     * Frames, timers and input dominate dispatch. Only traverse owner chains and partition the
     * registry after an actual close. A close from native teardown arms the following batch.
     */
    if (!std::exchange(retirement_pending_, false)) {
        return;
    }

    /*
     * A nested native pump can observe closure while a frame still borrows its drawable.
     * Closing an owner can destroy its native children, so defer that branch as well.
     */
    std::vector<const Window*> paintingBranch;
    for (const auto& window : windows_) {
        if (window->rendering_ && window->IsClosed()) {
            /*
             * GetOwner only exposes live owners. The native handles survive until Release.
             */
            for (auto current = window; current && current->IsClosed();
                 current      = current->owner_.lock()) {
                paintingBranch.push_back(current.get());
            }
        }
    }
    retirement_pending_ = !paintingBranch.empty();

    /*
     * Remove each retired entry before native teardown can synchronously dispatch messages.
     */
    auto closed = std::stable_partition(windows_.begin(), windows_.end(), [&](const auto& window) {
        return !window->IsClosed() ||
               std::find(paintingBranch.begin(), paintingBranch.end(), window.get()) !=
                   paintingBranch.end();
    });
    std::vector<std::shared_ptr<Window>> retired(closed, windows_.end());
    std::vector<std::function<void()>>   completions;
    completions.reserve(retired.size());
    if (closed != windows_.end()) {
        dispatch_windows_.reset();
        windows_.erase(closed, windows_.end());
    }

    /*
     * Native ownership references are created in opening order, so release dependents first.
     */
    for (auto it = retired.rbegin(); it != retired.rend(); ++it) {
        if ((*it)->close_completion_) {
            completions.push_back(std::exchange((*it)->close_completion_, {}));
        }
        (*it)->Release();
    }
    if (!retired.empty()) {
        UpdateModalWindows();
    }

    /*
     * Results can open another modal after all owner input has been restored.
     */
    std::exception_ptr completionError;
    for (const auto& complete : completions) {
        try {
            complete();
        } catch (...) {
            if (!completionError) {
                completionError = std::current_exception();
            }
        }
    }
    if (completionError) {
        std::rethrow_exception(completionError);
    }
}

/**
 * @brief Apply modal input gating without holding iterators across user callbacks.
 */
void Application::UpdateModalWindows() {
    const auto windows = windows_;
    for (const auto& window : windows) {
        window->UpdateModalInput();
    }
}

/**
 * @brief Choose the earliest deadline for posted messages, timers and drawable windows.
 * @return Monotonic wake time, or no value when no work is ready or scheduled.
 */
std::optional<Window::Clock::time_point> Application::GetWorkDeadline() const noexcept {
    if (!window_messages_.empty()) {
        return Window::Clock::time_point{};
    }
    auto due = Window::Clock::time_point::max();
    for (const auto& [id, timer] : timers_) {
        due = std::min(due, timer.due_);
    }
    for (const auto& window : windows_) {
        if (const auto frame = window->GetFrameDeadline()) {
            due = std::min(due, *frame);
        }
    }
    return due == Window::Clock::time_point::max() ? std::nullopt : std::optional{due};
}

/**
 * @brief Select the first work deadline within the caller's wait budget.
 * @param limit Maximum wait.
 * @return Nonnegative idle timeout.
 */
std::chrono::milliseconds Application::GetWait(std::chrono::milliseconds limit) const {
    using namespace std::chrono;
    auto wait = std::clamp(limit, milliseconds::zero(), duration_cast<milliseconds>(hours(1)));
    if (const auto due = GetWorkDeadline()) {
        const auto now = Window::Clock::now();

        /*
         * A default-constructed deadline denotes work ready now.
         */
        if (*due <= now) {
            return milliseconds::zero();
        }
        wait = std::min(wait, ceil<milliseconds>(*due - now));
    }
    return std::max(wait, milliseconds::zero());
}
}
