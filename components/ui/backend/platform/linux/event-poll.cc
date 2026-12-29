/**
 * @file event-poll.cc
 * @brief Shares native desktop blocking waits with GLib without a polling timer.
 */

#include "event-poll.h"

#include <algorithm>
#include <limits>

#if defined(NXR_UI_LINUX_GLIB)
#include <cerrno>
#include <utility>
#endif

namespace XOS::UI::Detail {

/**
 * @brief Collect the default context's descriptors before native read preparation.
 * @param descriptors Stable native poll descriptors and their result storage.
 */
LinuxEventPoll::LinuxEventPoll(std::span<pollfd> descriptors) : native_(descriptors) {
#if defined(NXR_UI_LINUX_GLIB)
    auto* context = g_main_context_default();
    if (!g_main_context_acquire(context)) {
        return;
    }
    context_.reset(context);
    g_main_context_prepare(context, &priority_);

    /*
     * GLib may add sources from another thread between two size queries.
     */
    const auto nativeCount = native_.size();
    combined_.resize(nativeCount + 8);
    for (;;) {
        const auto capacity = static_cast<gint>(combined_.size() - nativeCount);
        const auto count    = g_main_context_query(
            context, priority_, &timeout_, combined_.data() + nativeCount, capacity);
        combined_.resize(nativeCount + count);
        if (count <= capacity) {
            break;
        }
    }
#endif
}

/**
 * @brief Wait for the native connection or a GLib source, whichever becomes ready first.
 * @param timeout Maximum wait in whole milliseconds, or a negative value for an unbounded wait.
 * @return Poll result, with errno set on failure.
 */
int LinuxEventPoll::Wait(std::chrono::milliseconds timeout) {
    using Rep = std::chrono::milliseconds::rep;
    int limit =
        static_cast<int>(std::clamp<Rep>(timeout.count(), -1, std::numeric_limits<int>::max()));
#if defined(NXR_UI_LINUX_GLIB)
    static_assert(
        G_IO_IN == POLLIN && G_IO_PRI == POLLPRI && G_IO_OUT == POLLOUT && G_IO_ERR == POLLERR &&
        G_IO_HUP == POLLHUP && G_IO_NVAL == POLLNVAL);
    if (context_) {
        if (timeout_ >= 0 && (limit < 0 || timeout_ < limit)) {
            limit = timeout_;
        }
        for (std::size_t index = 0; index < native_.size(); ++index) {
            combined_[index] = {native_[index].fd, static_cast<gushort>(native_[index].events), 0};
        }
        const int result = g_poll(combined_.data(), static_cast<guint>(combined_.size()), limit);
        const int savedError = errno;
        for (std::size_t index = 0; index < native_.size(); ++index) {
            native_[index].revents = static_cast<short>(combined_[index].revents);
        }
        waited_ = result >= 0;
        errno   = savedError;
        return result;
    }
#endif
    return poll(native_.data(), native_.size(), limit);
}

/**
 * @brief Dispatch the captured sources on the owning thread after native I/O completes.
 */
void LinuxEventPoll::Dispatch() {
#if defined(NXR_UI_LINUX_GLIB)
    auto context = std::move(context_);
    if (context && waited_ &&
        g_main_context_check(
            context.get(),
            priority_,
            combined_.data() + native_.size(),
            static_cast<gint>(combined_.size() - native_.size()))) {
        g_main_context_dispatch(context.get());
    }
#endif
}

/**
 * @brief Give ready sources a turn even when native events keep the pump busy.
 * @return True when the context dispatched work.
 */
bool LinuxEventPoll::DispatchPending() {
#if defined(NXR_UI_LINUX_GLIB)
    return g_main_context_iteration(g_main_context_default(), FALSE);
#else
    return false;
#endif
}

}
