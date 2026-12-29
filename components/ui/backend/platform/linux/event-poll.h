/**
 * @file event-poll.h
 * @brief Combines desktop descriptors and the GLib main context in one native wait.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_LINUX_EVENT_POLL_H
#define NXR_UI_BACKEND_PLATFORM_LINUX_EVENT_POLL_H

#include <poll.h>

#include <chrono>
#include <span>

#if defined(NXR_UI_LINUX_GLIB)
#include <glib.h>

#include <memory>
#include <vector>
#endif

namespace XOS::UI::Detail {

/**
 * @brief Reports native readiness before dispatching any GLib callback.
 * @details Wayland must finish or cancel its prepared read before application callbacks run.
 */
class LinuxEventPoll final {
public:

    /**
     * @brief Prepare GLib sources before the caller acquires its native read reservation.
     * @param descriptors Borrowed native descriptors, kept at stable addresses until dispatch.
     */
    explicit LinuxEventPoll(std::span<pollfd> descriptors);

    /**
     * @brief Prevent copying of the linux event poll instance.
     */
    LinuxEventPoll(const LinuxEventPoll&) = delete;

    /**
     * @brief Disallow assignment to preserve instance identity.
     */
    LinuxEventPoll& operator=(const LinuxEventPoll&) = delete;

    /**
     * @brief Poll native descriptors and any sources on the process default GLib context.
     * @param timeout Maximum wait, with negative values indicating an unbounded wait.
     * @return Poll result, preserving errno on failure.
     * @pre Call once per instance, then dispatch or destroy it.
     */
    int Wait(std::chrono::milliseconds timeout);

    /**
     * @brief Execute the GLib callbacks found ready in Wait after native readiness is resolved.
     */
    void Dispatch();

    /**
     * @brief Dispatch one batch of already ready GLib sources without blocking.
     * @return True when sources ran during this call.
     */
    static bool DispatchPending();

private:

    /**
     * @brief Writable native readiness descriptors borrowed from the caller.
     */
    std::span<pollfd> native_;

#if defined(NXR_UI_LINUX_GLIB)
    /**
     * @brief Acquired context retained between its readiness check and dispatch.
     */
    std::unique_ptr<GMainContext, decltype(&g_main_context_release)> context_{
        nullptr,
        g_main_context_release};

    /**
     * @brief Source priority boundary returned by GLib preparation.
     */
    gint priority_ = 0;

    /**
     * @brief GLib's deadline, in milliseconds or negative for an unbounded wait.
     */
    gint timeout_ = -1;

    /**
     * @brief Native poll descriptors followed by the GLib descriptors in query order.
     */
    std::vector<GPollFD> combined_;

    /**
     * @brief Whether a successful Wait must be checked before dispatch.
     */
    bool waited_ = false;
#endif
};

}

#endif
