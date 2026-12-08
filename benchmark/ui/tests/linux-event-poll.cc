/**
 * @file linux-event-poll.cc
 * @brief Checks the desktop poll's native descriptors and GLib dispatch ordering.
 */

#include "ui/platform/backend/linux/event-poll.h"

#include <array>

#include <unistd.h>

#if defined(NXR_UI_LINUX_GLIB)
#include <glib-unix.h>

#include <thread>
#endif

namespace XOS::UI {

#if defined(NXR_UI_LINUX_GLIB)
namespace {

/**
 * @brief Register a one-shot GLib watch for a readable pipe.
 * @param descriptor Borrowed input descriptor.
 * @param handled Updated when the UI thread dispatches the source.
 * @return Owned source reference to destroy before closing the descriptor.
 */
GSource* WatchPipe(int descriptor, bool& handled) {
    auto* source = g_unix_fd_source_new(descriptor, G_IO_IN);
    g_source_set_callback(
        source,
        G_SOURCE_FUNC(+[](gint, GIOCondition, gpointer data) -> gboolean {
            *static_cast<bool*>(data) = true;
            return G_SOURCE_REMOVE;
        }),
        &handled,
        nullptr);
    g_source_attach(source, nullptr);
    return source;
}

}
#endif

/**
 * @brief Verify independent native input and browser work on the same poll cycle.
 * @return True when readiness is preserved and GLib callbacks run only during dispatch.
 */
bool CheckLinuxEventPoll() {
    using namespace std::chrono_literals;
    using Detail::LinuxEventPoll;
    std::array<int, 2> native{};
    if (pipe(native.data()) != 0) {
        return false;
    }
    std::array descriptors{
        pollfd{native[0], POLLIN, 0}
    };
    const char byte   = 'n';
    bool       passed = write(native[1], &byte, 1) == 1;
#if defined(NXR_UI_LINUX_GLIB)
    std::array<int, 2> glib{};
    if (pipe(glib.data()) != 0) {
        close(native[0]);
        close(native[1]);
        return false;
    }
    bool  callback = false;
    auto* source   = WatchPipe(glib[0], callback);
    passed &= write(glib[1], &byte, 1) == 1;
#endif

    LinuxEventPoll wait(descriptors);
    passed &= wait.Wait(1s) > 0 && (descriptors[0].revents & POLLIN);
#if defined(NXR_UI_LINUX_GLIB)
    passed &= !callback;
#endif
    wait.Dispatch();
#if defined(NXR_UI_LINUX_GLIB)
    passed &= callback;
    g_source_destroy(source);
    g_source_unref(source);

    char consumed{};
    passed   = passed && read(native[0], &consumed, 1) == 1 && read(glib[0], &consumed, 1) == 1;
    callback = false;
    source   = WatchPipe(glib[0], callback);
    // A producer on another thread must wake the wait with the native pipe idle.
    const auto wakeDeadline = std::chrono::steady_clock::now() + 1s;
    {
        std::jthread producer([fd = glib[1], byte] {
            std::this_thread::sleep_for(15ms);
            static_cast<void>(write(fd, &byte, 1));
        });
        while (!callback && std::chrono::steady_clock::now() < wakeDeadline) {
            LinuxEventPoll readWait(descriptors);
            passed &= readWait.Wait(1s) > 0 && descriptors[0].revents == 0 && !callback;
            readWait.Dispatch();
        }
    }
    passed &= callback;
    g_source_destroy(source);
    g_source_unref(source);
    close(glib[0]);
    close(glib[1]);

    bool  expired = false;
    auto* timer   = g_timeout_source_new(5);
    g_source_set_callback(
        timer,
        +[](gpointer data) -> gboolean {
            *static_cast<bool*>(data) = true;
            return G_SOURCE_REMOVE;
        },
        &expired,
        nullptr);
    g_source_attach(timer, nullptr);
    // The wake descriptor may interrupt the first wait after adding a source.
    const auto deadline = std::chrono::steady_clock::now() + 1s;
    while (!expired && std::chrono::steady_clock::now() < deadline) {
        LinuxEventPoll deadlineWait({});
        passed &= deadlineWait.Wait(1s) >= 0 && !expired;
        deadlineWait.Dispatch();
    }
    g_source_destroy(timer);
    g_source_unref(timer);
    passed &= expired;
#endif
    close(native[0]);
    close(native[1]);
    return passed;
}

}
