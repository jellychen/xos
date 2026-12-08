/**
 * @file x11-present-clock.cc
 * @brief Measures X11 Present cadence independently of rendering and the window manager.
 */

#include <xcb/present.h>
#include <xcb/xcb.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <poll.h>
#include <span>
#include <string_view>

namespace {

using Clock = std::chrono::steady_clock;

/**
 * @brief Record the native refresh and when its notification reached this process.
 */
struct Tick {
    /**
     * @brief Native media stream counter.
     */
    std::uint64_t sequence_;

    /**
     * @brief Server timestamp in microseconds.
     */
    std::uint64_t native_time_;

    /**
     * @brief Local monotonic receipt time.
     */
    Clock::time_point received_;
};

/**
 * @brief Wait for the completion of one NotifyMSC request.
 * @param connection Active XCB connection.
 * @param events Dedicated Present event queue for the probe window.
 * @param window Window whose refresh counter was requested.
 * @param serial Serial sent in the request.
 * @return Native completion or an empty result on timeout or connection failure.
 */
std::optional<Tick> ReadTick(
    xcb_connection_t*    connection,
    xcb_special_event_t* events,
    xcb_window_t         window,
    std::uint32_t        serial) {
    const auto deadline = Clock::now() + std::chrono::seconds(1);
    while (Clock::now() < deadline) {
        const std::unique_ptr<xcb_generic_event_t, decltype(&std::free)> event(
            xcb_poll_for_special_event(connection, events), std::free);
        if (event) {
            const auto& complete =
                *reinterpret_cast<const xcb_present_complete_notify_event_t*>(event.get());
            if (complete.event_type == XCB_PRESENT_COMPLETE_NOTIFY &&
                complete.kind == XCB_PRESENT_COMPLETE_KIND_NOTIFY_MSC &&
                complete.window == window && complete.serial == serial) {
                return Tick{complete.msc, complete.ust, Clock::now()};
            }
            continue;
        }
        const auto remaining =
            std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
        pollfd     descriptor{xcb_get_file_descriptor(connection), POLLIN, 0};
        const auto wait  = std::max(remaining, std::chrono::milliseconds::zero());
        const auto ready = poll(&descriptor, 1, static_cast<int>(wait.count()));
        if ((ready < 0 && errno != EINTR) ||
            (descriptor.revents & (POLLERR | POLLHUP | POLLNVAL))) {
            break;
        }
    }
    return {};
}

/**
 * @brief Print the upper tail of a delivered interval distribution.
 * @param label Name of the time domain represented by the samples.
 * @param intervals Nonempty millisecond samples, sorted for reporting.
 */
void ReportIntervals(std::string_view label, std::span<double> intervals) {
    std::ranges::sort(intervals);
    const auto p95 = (95 * intervals.size() + 99) / 100 - 1;
    std::cout << label << " (ms), p95 " << intervals[p95] << ", max " << intervals.back() << '\n';
}

}

/**
 * @brief Sample consecutive real Present notifications from the selected X11 display.
 * @return Zero for advancing native timestamps and counters.
 */
int main() {
    int                                                                screenIndex = 0;
    const std::unique_ptr<xcb_connection_t, decltype(&xcb_disconnect)> connection(
        xcb_connect(nullptr, &screenIndex), xcb_disconnect);
    if (!connection || xcb_connection_has_error(connection.get())) {
        std::cerr << "Could not connect to the X11 display.\n";
        return 1;
    }
    const auto* present = xcb_get_extension_data(connection.get(), &xcb_present_id);
    if (!present || !present->present) {
        std::cerr << "The X11 display does not provide Present.\n";
        return 1;
    }
    auto screen = xcb_setup_roots_iterator(xcb_get_setup(connection.get()));
    for (int index = 0; index < screenIndex && screen.rem; ++index) {
        xcb_screen_next(&screen);
    }
    if (!screen.rem) {
        std::cerr << "The X11 display did not provide the selected screen.\n";
        return 1;
    }

    const auto              window            = xcb_generate_id(connection.get());
    constexpr std::uint32_t kOverrideRedirect = 1;
    xcb_create_window(
        connection.get(),
        XCB_COPY_FROM_PARENT,
        window,
        screen.data->root,
        screen.data->width_in_pixels / 2,
        screen.data->height_in_pixels / 2,
        64,
        64,
        0,
        XCB_WINDOW_CLASS_INPUT_OUTPUT,
        screen.data->root_visual,
        XCB_CW_OVERRIDE_REDIRECT,
        &kOverrideRedirect);
    xcb_map_window(connection.get(), window);

    const auto eventId = xcb_generate_id(connection.get());
    const auto detach  = [&](xcb_special_event_t* events) {
        xcb_unregister_for_special_event(connection.get(), events);
    };
    const std::unique_ptr<xcb_special_event_t, decltype(detach)> events(
        xcb_register_for_special_xge(connection.get(), &xcb_present_id, eventId, nullptr), detach);
    const auto selected = xcb_present_select_input_checked(
        connection.get(), eventId, window, XCB_PRESENT_EVENT_MASK_COMPLETE_NOTIFY);
    const std::unique_ptr<xcb_generic_error_t, decltype(&std::free)> error(
        xcb_request_check(connection.get(), selected), std::free);
    if (!events || error || xcb_connection_has_error(connection.get())) {
        std::cerr << "Could not subscribe to X11 Present completions.\n";
        return 1;
    }

    constexpr std::size_t        kSamples = 240;
    std::array<double, kSamples> nativeIntervals{};
    std::array<double, kSamples> receiptIntervals{};
    std::optional<Tick>          previous;
    std::uint64_t                missed = 0;
    for (std::uint32_t index = 0; index <= kSamples; ++index) {
        const auto target = previous ? previous->sequence_ + 1 : 0;
        xcb_present_notify_msc(connection.get(), window, index + 1, target, previous ? 0 : 1, 0);
        if (xcb_flush(connection.get()) <= 0) {
            std::cerr << "Could not flush the X11 Present request.\n";
            return 1;
        }
        const auto tick = ReadTick(connection.get(), events.get(), window, index + 1);
        if (!tick) {
            std::cerr << "No X11 Present completion for sample " << index + 1 << ".\n";
            return 1;
        }
        if (!tick->native_time_ || tick->sequence_ == std::numeric_limits<std::uint64_t>::max() ||
            (previous &&
             (tick->sequence_ < target || tick->native_time_ <= previous->native_time_))) {
            std::cerr << "Unusable X11 Present clock at sample " << index + 1 << ", MSC "
                      << tick->sequence_ << ", UST " << tick->native_time_ << ".\n";
            return 1;
        }
        if (previous) {
            missed += tick->sequence_ - target;
            nativeIntervals[index - 1] = (tick->native_time_ - previous->native_time_) / 1000.0;
            receiptIntervals[index - 1] =
                std::chrono::duration<double, std::milli>(tick->received_ - previous->received_)
                    .count();
        }
        previous = tick;
    }
    std::cout << std::fixed << std::setprecision(2) << "X11 Present intervals " << kSamples
              << ", skipped refresh counts " << missed << '\n';
    ReportIntervals("Server timestamp intervals", nativeIntervals);
    ReportIntervals("Client receipt intervals", receiptIntervals);
    return 0;
}
