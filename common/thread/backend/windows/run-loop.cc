/**
 * @file run-loop.cc
 * @brief Delivers bounded Common tasks through a Win32 message-only window.
 */

#include "run-loop.h"
#include "../../sequence-token.h"
#include "../../../diagnostics/check.h"
#include "../../../diagnostics/log.h"
#include "../../../functional/scope-exit.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <mutex>
#include <ratio>
#include <string>
#include <system_error>
#include <utility>

#include <windows.h>

namespace XOS::Common {
namespace {

/**
 * @brief Message consumed only by the adapter's private window class.
 */
constexpr UINT kWakeMessage = WM_APP + 1;

/**
 * @brief Bound both callback count and elapsed time before yielding to the host queue.
 */
constexpr std::size_t kMaxBatch    = 32;
constexpr auto        kBatchBudget = std::chrono::milliseconds(4);

/**
 * @brief Deferral after a full batch and retry interval after a failed PostMessage.
 */
constexpr auto kYieldDelay = std::chrono::milliseconds(1);
constexpr auto kRetryDelay = std::chrono::milliseconds(10);

/**
 * @brief Arm a one-shot timer using a relative timeout in units of 100 nanoseconds.
 * @param timer Reusable Win32 thread pool timer.
 * @param delay Positive steady-clock duration, clamped to one day per arm.
 */
void ArmTimerAfter(PTP_TIMER timer, Deadline::Duration delay) noexcept {
    using Tick = std::chrono::duration<std::int64_t, std::ratio<1, 10000000>>;
    constexpr auto kMaximum =
        std::chrono::duration_cast<Deadline::Duration>(std::chrono::hours(24));
    const auto ticks =
        std::max<std::int64_t>(1, std::chrono::ceil<Tick>(std::min(delay, kMaximum)).count());
    const auto relative = static_cast<std::uint64_t>(-ticks);
    FILETIME   timeout{static_cast<DWORD>(relative), static_cast<DWORD>(relative >> 32)};
    SetThreadpoolTimer(timer, &timeout, 0, 0);
}

/**
 * @brief Report the immediately preceding Win32 resource error.
 * @param operation Name of the failed native operation.
 * @throws std::system_error With the native error code.
 */
[[noreturn]] void ThrowWindowsError(const char* operation) {
    throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), operation);
}

}  // namespace

/**
 * @brief Service window messages and all Common sources attached to this thread.
 * @param timeout Maximum idle wait.
 * @return True while native dispatch can continue.
 */
bool WindowsRunLoop::PumpNativeMessages(std::chrono::milliseconds timeout) {
    const auto duration = std::clamp(
        timeout.count(),
        std::chrono::milliseconds::rep{0},
        static_cast<std::chrono::milliseconds::rep>(INFINITE - 1));
    if (MsgWaitForMultipleObjectsEx(
            0, nullptr, static_cast<DWORD>(duration), QS_ALLINPUT, MWMO_INPUTAVAILABLE) ==
        WAIT_FAILED) {
        return false;
    }

    constexpr int kMaxMessages = 64;
    MSG           message{};
    for (int index = 0; index < kMaxMessages && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);
         ++index) {
        if (message.message == WM_QUIT) {
            return false;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return true;
}

/**
 * @brief Owns the queue, message target and reusable timer registrations.
 */
struct WindowsRunLoop::Impl {
    /**
     * @brief Acquire all native resources before binding the queue to the window.
     * @param capacity Maximum number of pending tasks.
     * @throws std::invalid_argument If the queue capacity is zero.
     * @throws std::bad_alloc If queue or class-name storage cannot be allocated.
     * @throws std::system_error If a native resource cannot be created.
     */
    explicit Impl(std::size_t capacity);

    /**
     * @brief Join native timer callbacks before destroying the private window class.
     */
    ~Impl();

    /**
     * @brief Claim a wake slot and post a message if the host has no outstanding wake.
     */
    void Wake() noexcept;

    /**
     * @brief Deliver the claimed wake or retry after the host frees message queue space.
     */
    void PostWakeOrRetry() noexcept;

    /**
     * @brief Run a bounded batch on the owner without letting exceptions cross Win32.
     */
    void Dispatch() noexcept;

    /**
     * @brief Yield a ready continuation or set the next monotonic deadline.
     */
    void ScheduleNext() noexcept;

    /**
     * @brief Post the due work back to the owning window.
     * @param context Live adapter retained until this callback returns.
     */
    static void CALLBACK OnDeadline(PTP_CALLBACK_INSTANCE, void* context, PTP_TIMER) noexcept;

    /**
     * @brief Retry or continue the wake already claimed for this window.
     * @param context Live adapter retained until this callback returns.
     */
    static void CALLBACK OnDeferredWake(PTP_CALLBACK_INSTANCE, void* context, PTP_TIMER) noexcept;

    /**
     * @brief Route private notifications to the live adapter on the owning thread.
     * @param window Message-only window receiving the event.
     * @param message Win32 message identifier.
     * @param wparam First message argument or low bits of the private wake identity.
     * @param lparam Second message argument or high bits of the private wake identity.
     * @return Native window procedure result.
     */
    static LRESULT CALLBACK
    OnMessage(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;

    // The queue is shared with producers. Thread and wake identities are stable for this adapter.

    /**
     * @brief Queue of callbacks admitted for dispatch on the window's thread.
     */
    TaskQueue queue_;

    /**
     * @brief Physical thread token that owns the native window and dispatch state.
     */
    const std::uint64_t owning_thread_ = Detail::CurrentThreadToken();

    /**
     * @brief Unique token that lets the window ignore messages from an earlier instance.
     */
    const std::uint64_t wake_identity_ = Detail::AllocateSequenceToken();

    // Native resources are immutable after construction and live until both timers are joined.

    /**
     * @brief Process module handle used to register and release the window class.
     */
    HMODULE instance_ = nullptr;

    /**
     * @brief Atom of the registered message-window class, or zero before registration.
     */
    ATOM window_class_ = 0;

    /**
     * @brief Owned message-only window used to deliver wake and deadline messages.
     */
    HWND window_ = nullptr;

    /**
     * @brief Owned thread pool timer for the nearest task or timer deadline.
     */
    PTP_TIMER deadline_timer_ = nullptr;

    /**
     * @brief Owned thread pool timer for yielding or retrying a wake post.
     */
    PTP_TIMER deferred_wake_timer_ = nullptr;

    // At most one posted, deferred or currently dispatching wake owns the slot.

    /**
     * @brief Whether a wake has already been posted or is pending retry.
     */
    std::atomic<bool> wake_pending_{false};

    // Serializes native posting and retry rearming with timer cancellation during teardown.

    /**
     * @brief Guards native posting against concurrent shutdown of the message window.
     */
    std::mutex post_mutex_;

    /**
     * @brief Whether native wake posts are disabled during teardown.
     */
    bool stopping_ = false;

    // These fields are touched on the owning thread only.

    /**
     * @brief Prevents nested message loops from reentering the task dispatch batch.
     */
    bool dispatching_ = false;

    /**
     * @brief Whether a deadline is currently represented by the native timer.
     */
    bool deadline_armed_ = false;
};

/**
 * @brief Create per-adapter timers and a private window on the calling thread.
 * @param capacity Maximum number of pending task entries.
 * @throws std::invalid_argument If capacity is zero.
 * @throws std::bad_alloc If queue or class-name storage cannot be allocated.
 * @throws std::system_error If a native operation fails.
 */
WindowsRunLoop::Impl::Impl(std::size_t capacity) : queue_(capacity) {
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&OnMessage),
            &instance_)) {
        ThrowWindowsError("GetModuleHandleExW");
    }

    // A per-instance class is unregistered at teardown even if the caller lives in a DLL.
    const auto name = L"Common.WindowsRunLoop." + std::to_wstring(wake_identity_);
    WNDCLASSW  description{};
    description.lpfnWndProc   = &OnMessage;
    description.hInstance     = instance_;
    description.lpszClassName = name.c_str();
    window_class_             = RegisterClassW(&description);
    if (!window_class_) {
        ThrowWindowsError("RegisterClassW");
    }
    ScopeExit unregister(
        [this]() noexcept { UnregisterClassW(MAKEINTRESOURCEW(window_class_), instance_); });

    deadline_timer_ = CreateThreadpoolTimer(&OnDeadline, this, nullptr);
    if (!deadline_timer_) {
        ThrowWindowsError("CreateThreadpoolTimer");
    }
    ScopeExit closeDeadline([this]() noexcept { CloseThreadpoolTimer(deadline_timer_); });

    deferred_wake_timer_ = CreateThreadpoolTimer(&OnDeferredWake, this, nullptr);
    if (!deferred_wake_timer_) {
        ThrowWindowsError("CreateThreadpoolTimer");
    }
    ScopeExit closeWake([this]() noexcept { CloseThreadpoolTimer(deferred_wake_timer_); });

    window_ = CreateWindowExW(
        0,
        MAKEINTRESOURCEW(window_class_),
        nullptr,
        0,
        0,
        0,
        0,
        0,
        HWND_MESSAGE,
        nullptr,
        instance_,
        this);
    if (!window_) {
        ThrowWindowsError("CreateWindowExW");
    }

    closeWake.Release();
    closeDeadline.Release();
    unregister.Release();
}

/**
 * @brief Disable native posting, wait for native callbacks, and release the window and class.
 */
WindowsRunLoop::Impl::~Impl() {
    {
        const std::lock_guard lock(post_mutex_);
        stopping_ = true;
        SetThreadpoolTimer(deadline_timer_, nullptr, 0, 0);
        SetThreadpoolTimer(deferred_wake_timer_, nullptr, 0, 0);
    }
    WaitForThreadpoolTimerCallbacks(deadline_timer_, TRUE);
    WaitForThreadpoolTimerCallbacks(deferred_wake_timer_, TRUE);
    CloseThreadpoolTimer(deadline_timer_);
    CloseThreadpoolTimer(deferred_wake_timer_);
    CHECK(DestroyWindow(std::exchange(window_, nullptr)));
    CHECK(UnregisterClassW(MAKEINTRESOURCEW(window_class_), instance_));
}

/**
 * @brief Request an asynchronous dispatch through the private window.
 */
void WindowsRunLoop::Impl::Wake() noexcept {
    if (!wake_pending_.exchange(true, std::memory_order_relaxed)) {
        PostWakeOrRetry();
    }
}

/**
 * @brief Keep the wake outstanding across transient native message queue failures.
 */
void WindowsRunLoop::Impl::PostWakeOrRetry() noexcept {
    const std::lock_guard lock(post_mutex_);
    if (stopping_) {
        return;
    }
    const auto low  = static_cast<WPARAM>(static_cast<std::uint32_t>(wake_identity_));
    const auto high = static_cast<LPARAM>(static_cast<std::uint32_t>(wake_identity_ >> 32));
    if (!PostMessageW(window_, kWakeMessage, low, high)) {
        ArmTimerAfter(deferred_wake_timer_, kRetryDelay);
    }
}

/**
 * @brief Pump a bounded group of tasks while keeping wakeups coalesced during dispatch.
 */
void WindowsRunLoop::Impl::Dispatch() noexcept {
    if (dispatching_) {
        return;
    }
    dispatching_ = true;
    const ScopeExit finish([this]() noexcept { dispatching_ = false; });

    const auto budget = Deadline::After(kBatchBudget);
    for (std::size_t count = 0; count < kMaxBatch; ++count) {
        try {
            if (!queue_.TryDispatchNativeTimer()) {
                auto task = queue_.TryTake();
                if (!task) {
                    break;
                }
                std::move(task).Run();
            }
        } catch (const std::exception& error) {
            Log(LogLevel::FAILURE, error.what());
        } catch (...) {
            Log(LogLevel::FAILURE, "Unhandled exception in WindowsRunLoop task");
        }
        if (budget.IsExpired()) {
            break;
        }
    }
    ScheduleNext();
}

/**
 * @brief Release the wake slot only once the queue has no immediately ready work.
 */
void WindowsRunLoop::Impl::ScheduleNext() noexcept {
    const auto next = queue_.NextDeadline();
    if (next && Deadline(*next).IsExpired()) {
        // A new posted message after every batch could starve low-priority paint and timer
        // messages. Keep producers coalesced and use a short timer before continuing the batch.
        ArmTimerAfter(deferred_wake_timer_, kYieldDelay);
        return;
    }

    // Recheck the queue after releasing the wake slot. Producers posting before this release
    // may have coalesced their notifications with the batch that just finished.
    wake_pending_.store(false, std::memory_order_relaxed);
    const auto due = queue_.NextDeadline();
    if (!due || *due == Deadline::TimePoint::max()) {
        if (deadline_armed_) {
            SetThreadpoolTimer(deadline_timer_, nullptr, 0, 0);
            deadline_armed_ = false;
        }
        return;
    }
    const auto remaining = Deadline(*due).Remaining();
    if (remaining == Deadline::Duration::zero()) {
        Wake();
        return;
    }
    ArmTimerAfter(deadline_timer_, remaining);
    deadline_armed_ = true;
}

/**
 * @brief Convert a timer expiry to an owner-thread wake without running user work.
 * @param context Native adapter that owns the firing timer.
 */
void CALLBACK
WindowsRunLoop::Impl::OnDeadline(PTP_CALLBACK_INSTANCE, void* context, PTP_TIMER) noexcept {
    static_cast<Impl*>(context)->Wake();
}

/**
 * @brief Post the already claimed wake on behalf of the dormant owner.
 * @param context Native adapter that owns the firing timer.
 */
void CALLBACK
WindowsRunLoop::Impl::OnDeferredWake(PTP_CALLBACK_INSTANCE, void* context, PTP_TIMER) noexcept {
    static_cast<Impl*>(context)->PostWakeOrRetry();
}

/**
 * @brief Connect Win32 creation and wake messages to an adapter on its owner thread.
 * @param window Private window owned by the adapter.
 * @param message Win32 message identifier.
 * @param wparam First native argument or lower part of the adapter's wake identity.
 * @param lparam Second native argument or upper part of the adapter's wake identity.
 * @return Handled message result or the result from the default Win32 window procedure.
 */
LRESULT CALLBACK
WindowsRunLoop::Impl::OnMessage(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    if (message == WM_NCCREATE) {
        if (lparam == 0 || GetWindowLongPtrW(window, GWLP_USERDATA) != 0) {
            return FALSE;
        }
        const auto* creation = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        SetLastError(ERROR_SUCCESS);
        if (SetWindowLongPtrW(
                window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(creation->lpCreateParams)) == 0 &&
            GetLastError() != ERROR_SUCCESS) {
            return FALSE;
        }
        return TRUE;
    }
    if (message == kWakeMessage) {
        auto* adapter = reinterpret_cast<Impl*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        // Use both parameters so a stale private message cannot target a replacement window.
        const auto identity = (std::uint64_t{static_cast<std::uint32_t>(lparam)} << 32) |
                              static_cast<std::uint32_t>(wparam);
        if (adapter && adapter->window_ == window && identity == adapter->wake_identity_) {
            adapter->Dispatch();
        }
        return 0;
    }
    if (message == WM_CLOSE) {
        // The owner controls the lifetime of the message-only window.
        return 0;
    }
    if (message == WM_NCDESTROY) {
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

/**
 * @brief Bind a bounded queue to the current thread's Win32 message loop.
 * @param capacity Maximum number of pending tasks.
 * @throws std::invalid_argument If capacity is zero.
 * @throws std::bad_alloc If queue or adapter storage cannot be allocated.
 * @throws std::system_error If the message window or a native timer cannot be created.
 */
WindowsRunLoop::WindowsRunLoop(std::size_t capacity) : impl_(std::make_unique<Impl>(capacity)) {
    impl_->queue_.SetNativeWake(
        impl_.get(), [](void* context) noexcept { static_cast<Impl*>(context)->Wake(); });
}

/**
 * @brief Disconnect the shared queue before releasing its native wake target.
 */
WindowsRunLoop::~WindowsRunLoop() {
    CHECK(IsOnOwningThread());
    CHECK(!impl_->dispatching_);

    // User captures can reenter while the native adapter is still valid.
    impl_->queue_.CloseAndDiscard();
    impl_->queue_.SetNativeWake(nullptr, nullptr);
}

/**
 * @brief Borrow this adapter's scheduling destination.
 * @return Weak posting handle with native wakeups and owner-thread affinity.
 */
SequencedTaskRunner WindowsRunLoop::GetTaskRunner() const noexcept {
    return SequencedTaskRunner(impl_->queue_.state_, impl_->owning_thread_);
}

/**
 * @brief Queue work for immediate dispatch.
 * @param task Callback transferred only on acceptance.
 * @return True when queued.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
bool WindowsRunLoop::TryPost(Task&& task) {
    return impl_->queue_.TryPost(std::move(task));
}

/**
 * @brief Queue work at a steady-clock deadline.
 * @param task Callback transferred only on acceptance.
 * @param due Earliest eligible time.
 * @return True when queued.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
bool WindowsRunLoop::TryPostAt(Task&& task, Deadline::TimePoint due) {
    return impl_->queue_.TryPostAt(std::move(task), due);
}

/**
 * @brief Queue immediate work and issue a cancellation ticket.
 * @param task Callback transferred only on acceptance.
 * @return Ticket or an empty value if rejected.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
TaskTicket WindowsRunLoop::TryPostCancelable(Task&& task) {
    return impl_->queue_.TryPostCancelable(std::move(task));
}

/**
 * @brief Queue delayed work and issue a cancellation ticket.
 * @param task Callback transferred only on acceptance.
 * @param due Earliest eligible time.
 * @return Ticket or an empty value if rejected.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
TaskTicket WindowsRunLoop::TryPostCancelableAt(Task&& task, Deadline::TimePoint due) {
    return impl_->queue_.TryPostCancelableAt(std::move(task), due);
}

/**
 * @brief Discard pending tasks while leaving the host message loop active.
 */
void WindowsRunLoop::Quit() {
    impl_->queue_.CloseAndDiscard();
}

/**
 * @brief Close the queue and let the host dispatch work ready at the cutoff.
 */
void WindowsRunLoop::QuitWhenIdle() {
    impl_->queue_.Close();
}

/**
 * @brief Identify the thread that created the message-only window.
 * @return True on the owning thread.
 */
bool WindowsRunLoop::IsOnOwningThread() const noexcept {
    return Detail::CurrentThreadToken() == impl_->owning_thread_;
}

}  // namespace XOS::Common
