/**
 * @file backend.cc
 * @brief Native frame and display operations for linux.
 */

#include "../backend.h"
#include "../../system-support.h"

#include "window.h"
#include "x11/connection.h"
#include "wayland/connection.h"

namespace XOS::Animation {

namespace {
/**
 * @brief Read GTK logical coordinates and millihertz refresh information.
 * @param monitor Borrowed connected monitor.
 * @return A snapshot with a topology-local identifier.
 */
Display Describe(GdkMonitor* monitor) {
    GdkRectangle area{};
    gdk_monitor_get_geometry(monitor, &area);
    return {
        reinterpret_cast<DisplayId>(monitor),
        area.x,
        area.y,
        area.width,
        area.height,
        static_cast<double>(gdk_monitor_get_scale_factor(monitor)),
        gdk_monitor_get_refresh_rate(monitor) / 1000.0,
        monitor == Detail::PrimaryMonitor(gdk_monitor_get_display(monitor))};
}
}

/**
 * @brief Find the application window on the UI thread.
 * @param window Receives a borrowed handle valid until native destruction on success.
 * @return OK, NOT_FOUND when no window exists, or UNSUPPORTED.
 */
[[nodiscard]] DisplayStatus GetDefaultWindow(void*& window) {
    window = Detail::ResolveWindow(nullptr);
    return window ? DisplayStatus::OK : DisplayStatus::NOT_FOUND;
}

/**
 * @brief Snapshot connected displays on the UI thread.
 * @param displays Receives the owned snapshot on success.
 * @return OK, NOT_FOUND for no outputs, or a platform error.
 */
[[nodiscard]] DisplayStatus EnumerateDisplays(std::vector<Display>& displays) {
    auto* connection = gdk_display_get_default();
    if (!connection) {
        return DisplayStatus::NOT_FOUND;
    }
    if (IsCurrentSystemSupported() == SystemSupport::UNSUPPORTED) {
        return DisplayStatus::UNSUPPORTED;
    }
    displays.clear();
    for (int i = 0; i < gdk_display_get_n_monitors(connection); ++i) {
        displays.push_back(Describe(gdk_display_get_monitor(connection, i)));
    }
    return displays.empty() ? DisplayStatus::NOT_FOUND : DisplayStatus::OK;
}

/**
 * @brief Resolve the output containing the window on the UI thread.
 * @param display Receives current output properties on success.
 * @param window Borrowed native window or null to query the primary display.
 * @return OK, NOT_FOUND for missing resources, or a platform error.
 */
[[nodiscard]] DisplayStatus GetWindowDisplay(Display& display, void* window) {
    if (!window) {
        auto* primary = Detail::PrimaryMonitor(gdk_display_get_default());
        if (!primary) {
            return DisplayStatus::NOT_FOUND;
        }
        display = Describe(primary);
        return DisplayStatus::OK;
    }
    window = Detail::ResolveWindow(window);
    if (!window) {
        return DisplayStatus::NOT_FOUND;
    }
    auto* connection = gtk_widget_get_display(GTK_WIDGET(window));
    if (!Detail::IsWayland(connection) && !Detail::IsX11(connection)) {
        return DisplayStatus::UNSUPPORTED;
    }
    auto* surface = gtk_widget_get_window(GTK_WIDGET(window));
    if (!surface) {
        return DisplayStatus::NOT_FOUND;
    }
    auto* monitor = gdk_display_get_monitor_at_window(gdk_window_get_display(surface), surface);
    if (!monitor) {
        return DisplayStatus::NOT_FOUND;
    }
    display = Describe(monitor);
    return DisplayStatus::OK;
}

/**
 * @brief Report native frame and display capabilities without scheduling work.
 * @return Full, partial or unavailable support in the current build and system.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept {
    auto* connection = gdk_display_get_default();
    if (Detail::IsX11(connection)) {
        return SystemSupport::SUPPORTED;
    }
    return Detail::IsWayland(connection) ? SystemSupport::PARTIALLY_SUPPORTED
                                         : SystemSupport::UNSUPPORTED;
}

namespace Detail {

/**
 * @brief Arm one native frame notification on the calling UI thread.
 * @param ticket Unique batch identifier to pass to Deliver asynchronously.
 * @param window Borrowed native window or null for the primary display clock.
 * @return OK when armed or a platform error.
 */
[[nodiscard]] DisplayStatus Schedule(RequestId ticket, void* window) {
    const bool primaryOnly = !window;
    window                 = ResolveWindow(window, primaryOnly);
    if (!window && primaryOnly) {
        return DisplayStatus::UNSUPPORTED;
    }
    if (!window) {
        return DisplayStatus::NOT_FOUND;
    }

    /*
     * GDK owns Wayland frame commits and X11 presentation feedback. Never attach a second
     * protocol reader or commit a foreign surface behind the toolkit's back.
     */
    auto* connection = gtk_widget_get_display(GTK_WIDGET(window));
    if (!IsWayland(connection) && !IsX11(connection)) {
        return DisplayStatus::UNSUPPORTED;
    }
    const auto source = gtk_widget_add_tick_callback(
        GTK_WIDGET(window),
        [](GtkWidget*, GdkFrameClock* clock, gpointer data) -> gboolean {
            Deliver(
                reinterpret_cast<RequestId>(data), gdk_frame_clock_get_frame_time(clock) / 1000.0);
            return G_SOURCE_REMOVE;
        },
        reinterpret_cast<void*>(ticket),
        [](gpointer data) { Fail(reinterpret_cast<RequestId>(data)); });
    if (!source) {
        return DisplayStatus::FAILED;
    }
    SetCancellation(
        ticket, [window, source] { gtk_widget_remove_tick_callback(GTK_WIDGET(window), source); });
    return DisplayStatus::OK;
}

}

}
