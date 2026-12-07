/**
 * @file test-window-tracking.cc
 * @brief Verifies that a Linux X11 host processes Common work during a window-manager drag.
 */

#include "../../../../../common/diagnostics/check.h"
#include "../../../../../common/functional/scope-exit.h"
#include "../../../../../common/thread/event-looper.h"
#include "../../../../../common/timer/timer.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#include <X11/Xlib.h>
#include <poll.h>

namespace {

using namespace XOS::Common;
using namespace std::chrono_literals;

/**
 * @brief Query whether X11 reports an active left-button drag.
 * @param display Native display used by the test window.
 * @param window Window being dragged under the window manager.
 * @return True while the left mouse button is held.
 */
bool IsMouseHeld(Display* display, Window window) {
    Window   root;
    Window   child;
    int      rootX;
    int      rootY;
    int      windowX;
    int      windowY;
    unsigned mask = 0;
    return XQueryPointer(
               display, window, &root, &child, &rootX, &rootY, &windowX, &windowY, &mask) &&
           (mask & Button1Mask);
}

/**
 * @brief Measure callbacks during a window-manager drag performed by a separate input driver.
 */
void CheckTrackedWindow() {
    auto* const display = XOpenDisplay(nullptr);
    CHECK(display);
    const ScopeExit disconnect([display]() noexcept { XCloseDisplay(display); });
    const auto      screen = DefaultScreen(display);
    const auto      root   = RootWindow(display, screen);
    const auto      window = XCreateSimpleWindow(display, root, 80, 80, 420, 180, 0, 0, 0xE7EDF5);
    CHECK(window != 0);
    const ScopeExit destroy([&]() noexcept { XDestroyWindow(display, window); });
    XStoreName(display, window, "Common EventLooper Tracking Test");
    XSelectInput(display, window, StructureNotifyMask);
    XMapWindow(display, window);
    XFlush(display);

    auto created = EventLooper::Create(EventLooper::Mode::HOST);
    CHECK(created);
    auto&      looper         = *created.GetValue();
    const auto runner         = looper.GetTaskRunner();
    const auto hostDescriptor = looper.GetHostDescriptor();
    CHECK(hostDescriptor >= 0);

    bool                mapped         = false;
    bool                moved          = false;
    bool                held           = false;
    bool                announced      = false;
    int                 initialX       = 0;
    int                 initialY       = 0;
    std::size_t         timerCallbacks = 0;
    std::size_t         taskCallbacks  = 0;
    std::atomic<bool>   finished       = false;
    Deadline::TimePoint lastTimer{};
    Deadline::Duration  maxTaskDelay{};
    Deadline::Duration  maxTimerGap{};
    CHECK(
        Timer::Current()->SetInterval(
            [&] {
                const auto now = Deadline::Clock::now();
                if (mapped && IsMouseHeld(display, window)) {
                    held = true;
                    if (timerCallbacks != 0) {
                        maxTimerGap = std::max(maxTimerGap, now - lastTimer);
                    }
                    lastTimer = now;
                    ++timerCallbacks;
                }
            },
            10));
    std::thread producer([&] {
        while (!finished.load(std::memory_order_relaxed)) {
            const auto posted = Deadline::Clock::now();
            CHECK(runner.TryPost(SequencedTaskRunner::Task([&, posted] {
                const auto delay = Deadline::Clock::now() - posted;
                if (mapped && IsMouseHeld(display, window)) {
                    ++taskCallbacks;
                    maxTaskDelay = std::max(maxTaskDelay, delay);
                }
            })));
            std::this_thread::sleep_for(10ms);
        }
    });

    const auto limit = Deadline::After(12s);
    while (!limit.IsExpired() && !(moved && held && !IsMouseHeld(display, window))) {
        while (XPending(display) > 0) {
            XEvent event{};
            XNextEvent(display, &event);
            if (event.type == MapNotify) {
                mapped = true;
            }
            if (mapped && (event.type == MapNotify || event.type == ConfigureNotify)) {
                int    x;
                int    y;
                Window child;
                CHECK(XTranslateCoordinates(display, window, root, 0, 0, &x, &y, &child));
                if (!announced) {
                    initialX  = x;
                    initialY  = y;
                    announced = true;
                    std::printf("X11_WINDOW=%d,%d\n", x, y);
                    std::fflush(stdout);
                } else if (held && (x != initialX || y != initialY)) {
                    moved = true;
                }
            }
        }
        pollfd ready[]{
            {ConnectionNumber(display), POLLIN, 0},
            {           hostDescriptor, POLLIN, 0},
        };
        CHECK(poll(ready, 2, 100) >= 0);
        if (ready[1].revents & POLLIN) {
            looper.DispatchHostEvents();
        }
    }
    finished.store(true, std::memory_order_relaxed);
    producer.join();
    CHECK(moved && held && taskCallbacks >= 2 && timerCallbacks >= 2);
    CHECK(maxTaskDelay < 250ms && maxTimerGap < 250ms);
    using Micros = std::chrono::duration<double, std::micro>;
    std::printf(
        "X11_DRAG task_callbacks=%zu timer_callbacks=%zu max_task_us=%.0f max_timer_gap_us=%.0f\n",
        taskCallbacks,
        timerCallbacks,
        Micros(maxTaskDelay).count(),
        Micros(maxTimerGap).count());
}

}  // namespace

/**
 * @brief Run the X11 window-tracking fixture.
 * @return Zero if callbacks ran before the native drag ended.
 */
int main() {
    CheckTrackedWindow();
    return 0;
}
