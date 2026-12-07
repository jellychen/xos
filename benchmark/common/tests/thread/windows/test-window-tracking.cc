/**
 * @file test-window-tracking.cc
 * @brief Exercises native Win32 move and size loops with Common tasks and timers.
 */

#include "../../../../../common/diagnostics/check.h"
#include "../../../../../common/functional/scope-exit.h"
#include "../../../../../common/thread/event-looper.h"
#include "../../../../../common/thread/waitable-event.h"
#include "../../../../../common/timer/timer.h"

#include <chrono>
#include <cstdio>
#include <thread>
#include <windows.h>

namespace {

using namespace XOS::Common;
using namespace std::chrono_literals;

/**
 * @brief Records entry, progress and exit from the Win32 system's modal loop.
 */
struct TrackingState {
    WaitableEvent      entered_{WaitableEvent::ResetMode::MANUAL};    ///< Native modal entry.
    WaitableEvent      completed_{WaitableEvent::ResetMode::MANUAL};  ///< Both callbacks ran.
    Deadline::Duration task_delay_{};    ///< Time from producer post to owner dispatch.
    Deadline::Duration timer_late_{};    ///< Time from requested deadline to owner dispatch.
    bool               active_ = false;  ///< Only accessed in the window's owning thread.
};

/**
 * @brief Observe the system's move/size messages and leave other handling to Win32.
 * @param window Native window receiving the message.
 * @param message Message number.
 * @param first First native message argument.
 * @param second Second native message argument.
 * @return Normal Win32 window procedure result.
 */
LRESULT CALLBACK WindowProcedure(HWND window, UINT message, WPARAM first, LPARAM second) {
    if (message == WM_NCCREATE) {
        const auto* created = reinterpret_cast<const CREATESTRUCTW*>(second);
        SetWindowLongPtrW(
            window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created->lpCreateParams));
    } else if (message == WM_ENTERSIZEMOVE || message == WM_EXITSIZEMOVE) {
        auto* const state =
            reinterpret_cast<TrackingState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (state) {
            state->active_ = message == WM_ENTERSIZEMOVE;
            if (state->active_) {
                state->entered_.Signal();
            }
        }
    }
    return DefWindowProcW(window, message, first, second);
}

/**
 * @brief Enter a real Win32 modal window loop and check progress before exiting it.
 * @param command Native system command for moving or sizing the test window.
 */
void CheckTrackedWindow(WPARAM command) {
    auto created = EventLooper::Create(EventLooper::Mode::HOST);
    CHECK(created);
    const auto runner = EventLooper::CurrentTaskRunner();

    constexpr auto  kClassName = L"XOSCommonEventLooperTrackingTest";
    const auto      instance   = GetModuleHandleW(nullptr);
    const WNDCLASSW description{
        .lpfnWndProc   = WindowProcedure,
        .hInstance     = instance,
        .lpszClassName = kClassName,
    };
    CHECK(RegisterClassW(&description) != 0);
    const ScopeExit unregister([&]() noexcept { UnregisterClassW(kClassName, instance); });

    TrackingState state;
    const auto    window = CreateWindowExW(
        0,
        kClassName,
        L"Common EventLooper Tracking Test",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        420,
        180,
        nullptr,
        nullptr,
        instance,
        &state);
    CHECK(window);
    const ScopeExit destroy([window]() noexcept { DestroyWindow(window); });
    ShowWindow(window, SW_SHOWNORMAL);
    UpdateWindow(window);

    std::thread producer([&] {
        CHECK(state.entered_.WaitUntil(Deadline::After(5s)));
        const auto posted = Deadline::Clock::now();
        CHECK(runner.TryPost(SequencedTaskRunner::Task([&, posted] {
            CHECK(state.active_ && runner.RunsTasksInCurrentSequence());
            state.task_delay_ = Deadline::Clock::now() - posted;
            const auto due    = Deadline::After(30ms).GetTimePoint();
            CHECK(
                Timer::Current()->SetTimeout(
                    [&, due] {
                        CHECK(state.active_ && runner.RunsTasksInCurrentSequence());
                        state.timer_late_ = Deadline::Clock::now() - due;
                        state.completed_.Signal();
                    },
                    30));
        })));
        const bool completed = state.completed_.WaitUntil(Deadline::After(5s));
        CHECK(PostMessageW(window, WM_KEYDOWN, VK_ESCAPE, 1) != FALSE);
        CHECK(completed);
    });

    // DefWindowProc owns the modal pump until Escape. No outer Common pump runs here.
    SendMessageW(window, WM_SYSCOMMAND, command, 0);
    producer.join();
    CHECK(!state.active_);
    CHECK(state.task_delay_ < 250ms && state.timer_late_ >= 0ms && state.timer_late_ < 250ms);
    using Micros = std::chrono::duration<double, std::micro>;
    std::printf(
        "WIN32_TRACKING command=0x%llx task_us=%.0f timer_late_us=%.0f\n",
        static_cast<unsigned long long>(command),
        Micros(state.task_delay_).count(),
        Micros(state.timer_late_).count());
}

}  // namespace

/**
 * @brief Run real window movement and resizing through the Win32 host.
 * @return Zero on success.
 */
int main() {
    CheckTrackedWindow(SC_MOVE);
    CheckTrackedWindow(SC_SIZE);
    return 0;
}
