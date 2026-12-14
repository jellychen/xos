/**
 * @file wayland-configure-server.cc
 * @brief Drives deterministic xdg-shell configure bursts and shared-buffer backpressure.
 */

#include "xdg-shell-server-protocol.h"
#include "fractional-scale-v1-server-protocol.h"
#include "viewporter-server-protocol.h"
#include "wayland-configure-scenario.h"

#include <wayland-server.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <linux/input-event-codes.h>
#include <string_view>

namespace {

using namespace XOS::UI::Test;

/**
 * @brief Protocol state for the single test window and output.
 */
struct Scenario {
    /**
     * @brief Display server used to allocate configure serials.
     */
    wl_display* display_;

    /**
     * @brief Whether each buffer must carry premultiplied alpha.
     */
    bool layered_ = false;

    /**
     * @brief Whether to negotiate a preferred scale and verify logical viewport commits.
     */
    bool fractional_ = false;

    /**
     * @brief Stops the server when the single test client closes its connection.
     */
    wl_listener disconnected_{};

    /**
     * @brief Toplevel which receives the suggested client sizes.
     */
    wl_resource* toplevel_ = nullptr;

    /**
     * @brief Surface role which receives the matching configure serials.
     */
    wl_resource* xdg_surface_ = nullptr;

    /**
     * @brief Main surface receiving finger input and paced frames after resize.
     */
    wl_resource* surface_ = nullptr;

    /**
     * @brief Native pointer bound by the UI backend.
     */
    wl_resource* pointer_ = nullptr;

    /**
     * @brief Output which changes to scale two before the final buffer.
     */
    wl_resource* output_ = nullptr;

    /**
     * @brief Surface receiving the preferred scale while the fixture is in fractional mode.
     */
    wl_resource* fractional_scale_ = nullptr;

    /**
     * @brief Logical destination width submitted with the upcoming buffer.
     */
    int destination_width_ = 0;

    /**
     * @brief Logical destination height submitted with the upcoming buffer.
     */
    int destination_height_ = 0;

    /**
     * @brief Buffer assigned by the next surface commit.
     */
    wl_resource* attached_ = nullptr;

    /**
     * @brief Callback to signal only after the expected buffer sequence.
     */
    wl_resource* frame_ = nullptr;

    /**
     * @brief Timer delivering display-paced callbacks during the scroll scenario.
     */
    wl_event_source* scroll_tick_ = nullptr;

    /**
     * @brief Monotonic simulated display timestamp in milliseconds.
     */
    std::uint32_t scroll_ms_ = 1000;

    /**
     * @brief Three buffers kept busy until the final configure is acknowledged.
     */
    std::array<wl_resource*, 3> held_{};

    /**
     * @brief Latest expected configure serial.
     */
    std::uint32_t serial_ = 0;

    /**
     * @brief Serial acknowledged by the client for the next commit.
     */
    std::uint32_t acknowledged_ = 0;

    /**
     * @brief Number of accepted buffer attachments.
     */
    std::size_t frames_ = 0;

    /**
     * @brief Native shared-memory pools allocated by the client during the test.
     */
    std::size_t pools_ = 0;

    /**
     * @brief Current output scale published by the test server.
     */
    int scale_ = 1;

    /**
     * @brief Buffer scale declared by the most recent surface commit.
     */
    int buffer_scale_ = 1;

    /**
     * @brief Whether the resize sequence arrived at its final clock-only callback.
     */
    bool resized_ = false;

    /**
     * @brief Whether the client verified native scroll input and signaled completion.
     */
    bool completed_ = false;
};

/**
 * @brief Send one logical size and save its corresponding configure serial.
 * @param scenario Current test window.
 * @param size Suggested logical client geometry.
 */
void Configure(Scenario& scenario, ConfigureSize size) {
    wl_array states{};
    xdg_toplevel_send_configure(scenario.toplevel_, size.width_, size.height_, &states);
    scenario.serial_ = wl_display_next_serial(scenario.display_);
    xdg_surface_send_configure(scenario.xdg_surface_, scenario.serial_);
}

/**
 * @brief Offer an intermediate size and the real target in the same configure batch.
 * @param scenario Current test window.
 * @param surface Surface receiving output changes.
 */
void ConfigureNext(Scenario& scenario, wl_resource* surface) {
    const auto size = GetConfigureSize(scenario.frames_);
    if (scenario.frames_ < kConfigureFrames) {
        // Reverse direction in a single dispatch, including while all buffers
        // are held. Only the final serial and size may be attached.
        Configure(scenario, {size.width_ + 16, size.height_ + 8, size.scale_});
        Configure(scenario, {size.width_ - 8, size.height_ - 4, size.scale_});
    }
    if (scenario.scale_ != size.scale_) {
        scenario.scale_ = size.scale_;
        wl_output_send_scale(scenario.output_, scenario.scale_);
        wl_output_send_done(scenario.output_);
        if (scenario.frames_ == kConfigureWarmup.size() - 1) {
            wl_surface_send_enter(surface, scenario.output_);
        }
    }
    if (scenario.fractional_scale_) {
        wp_fractional_scale_v1_send_preferred_scale(
            scenario.fractional_scale_, GetConfigureScaleUnits(scenario.frames_, true));
    }
    if (scenario.frames_ < kConfigureFrames) {
        Configure(scenario, size);
    }
}

/**
 * @brief Check both corner markers written into the client buffer.
 * @param resource Native shared-memory buffer handle.
 * @param index Expected frame index.
 * @param layered True to require a premultiplied translucent marker.
 * @return True when the pixels still belong to that frame.
 */
bool HasMarker(wl_resource* resource, std::size_t index, bool layered) {
    auto* buffer = wl_shm_buffer_get(resource);
    const auto format = layered ? WL_SHM_FORMAT_ARGB8888 : WL_SHM_FORMAT_XRGB8888;
    if (!buffer || wl_shm_buffer_get_format(buffer) != format) {
        return false;
    }
    const auto width  = wl_shm_buffer_get_width(buffer);
    const auto height = wl_shm_buffer_get_height(buffer);
    if (width <= 0 || height <= 0) {
        return false;
    }
    std::uint32_t first = 0;
    std::uint32_t last  = 0;
    wl_shm_buffer_begin_access(buffer);
    const auto* pixels = static_cast<const std::byte*>(wl_shm_buffer_get_data(buffer));
    const auto  row    = static_cast<std::size_t>(height - 1) * wl_shm_buffer_get_stride(buffer);
    std::memcpy(&first, pixels, sizeof(first));
    std::memcpy(
        &last, pixels + row + static_cast<std::size_t>(width - 1) * sizeof(last), sizeof(last));
    wl_shm_buffer_end_access(buffer);
    // At alpha 128 the marker's even RGB components round to exactly half their inputs.
    const auto expected = layered ? 0x80123400u | static_cast<std::uint32_t>(index)
                                  : GetConfigureMarker(index) & 0xFFFFFFu;
    const auto mask     = layered ? 0xFFFFFFFFu : 0xFFFFFFu;
    return (first & mask) == expected && (last & mask) == expected;
}

/**
 * @brief Release the first shared buffer after the client sees the final configure.
 * @param data Scenario whose buffers are still held by the server.
 * @return Zero after sending exactly one release.
 */
int ReleaseFirst(void* data) {
    auto& scenario = *static_cast<Scenario*>(data);
    if (!HasMarker(scenario.held_[0], 0, scenario.layered_)) {
        std::fputs("An owned Wayland buffer was overwritten before release\n", stderr);
        wl_display_terminate(scenario.display_);
        return 0;
    }
    wl_buffer_send_release(scenario.held_[0]);
    scenario.held_[0] = nullptr;
    return 0;
}

/**
 * @brief Deliver the next frame callback for the scrolling surface.
 * @param data Fixture awaiting a native tick.
 * @return Zero after advancing the simulated 60 Hz output.
 */
int ScrollTick(void* data) {
    auto& scenario = *static_cast<Scenario*>(data);
    if (scenario.frame_) {
        scenario.scroll_ms_ += kScrollFrameMs;
        wl_callback_send_done(scenario.frame_, scenario.scroll_ms_);
        wl_resource_destroy(scenario.frame_);
        scenario.frame_ = nullptr;
    }
    return 0;
}

/**
 * @brief Send scroll samples and releases in response to in-band title checkpoints.
 * @param scenario Fixture with a mapped surface and bound pointer.
 * @param phase Next scroll checkpoint observed on the client connection.
 * @return Zero when the request was handled.
 */
int Scroll(Scenario& scenario, std::string_view phase) {
    if (!scenario.pointer_) {
        std::fputs("No native pointer for Wayland scroll fixture\n", stderr);
        wl_display_terminate(scenario.display_);
        return 0;
    }
    auto*      pointer    = scenario.pointer_;
    const auto coordinate = [](int x) { return wl_fixed_from_int(x); };
    const auto serial     = [&] { return wl_display_next_serial(scenario.display_); };
    if (phase == "scroll:contact" || phase == "scroll:restart" || phase == "scroll:edge") {
        const std::uint32_t first = phase == "scroll:contact"   ? 1000
                                    : phase == "scroll:restart" ? 2000
                                                                : 3000;
        if (phase == "scroll:contact") {
            wl_pointer_send_enter(
                pointer, serial(), scenario.surface_, coordinate(40), coordinate(120));
        } else {
            wl_pointer_send_motion(pointer, first - 10, coordinate(40), coordinate(120));
        }
        for (const auto time : {first, first + kScrollFrameMs}) {
            wl_pointer_send_axis_source(pointer, WL_POINTER_AXIS_SOURCE_FINGER);
            wl_pointer_send_axis(
                pointer, time, WL_POINTER_AXIS_VERTICAL_SCROLL, coordinate(kFingerStep));
            wl_pointer_send_frame(pointer);
        }
    } else if (
        phase == "scroll:release" || phase == "scroll:restart-release" ||
        phase == "scroll:edge-release") {
        const std::uint32_t time = phase == "scroll:release"           ? 1020
                                   : phase == "scroll:restart-release" ? 2020
                                                                       : 3020;
        // End the gesture above the list to check that it retains ownership of the release.
        wl_pointer_send_motion(pointer, time, coordinate(40), coordinate(10));
        wl_pointer_send_axis_stop(pointer, time, WL_POINTER_AXIS_VERTICAL_SCROLL);
        wl_pointer_send_frame(pointer);
    } else if (phase == "scroll:interrupt") {
        wl_pointer_send_button(pointer, serial(), 1036, BTN_LEFT, WL_POINTER_BUTTON_STATE_PRESSED);
        wl_pointer_send_frame(pointer);
        wl_pointer_send_button(pointer, serial(), 1036, BTN_LEFT, WL_POINTER_BUTTON_STATE_RELEASED);
        wl_pointer_send_frame(pointer);
    } else if (phase == "scroll:replace") {
        wl_pointer_send_axis_source(pointer, WL_POINTER_AXIS_SOURCE_FINGER);
        wl_pointer_send_axis(
            pointer, 2036, WL_POINTER_AXIS_VERTICAL_SCROLL, coordinate(kFingerStep));
        wl_pointer_send_frame(pointer);
        wl_pointer_send_axis_stop(pointer, 2040, WL_POINTER_AXIS_VERTICAL_SCROLL);
        wl_pointer_send_frame(pointer);
    } else if (phase == "scroll:done") {
        scenario.completed_ = true;
    }
    return 0;
}

/**
 * @brief Validate attached buffers and advance the server's scripted sequence.
 * @param scenario Current test window.
 * @param surface Native surface receiving the commit.
 */
void Commit(Scenario& scenario, wl_resource* surface) {
    if (surface != scenario.surface_) {
        return;
    }
    if (scenario.resized_) {
        if (scenario.attached_) {
            wl_buffer_send_release(scenario.attached_);
            scenario.attached_ = nullptr;
        }
        if (scenario.frame_) {
            if (!scenario.scroll_tick_) {
                scenario.scroll_tick_ = wl_event_loop_add_timer(
                    wl_display_get_event_loop(scenario.display_), ScrollTick, &scenario);
            }
            if (!scenario.scroll_tick_ ||
                wl_event_source_timer_update(scenario.scroll_tick_, kScrollFrameMs) != 0) {
                wl_display_terminate(scenario.display_);
            }
        }
        return;
    }
    const auto frameCount = GetConfigureFrameCount(scenario.fractional_);
    if (!scenario.attached_) {
        if (!scenario.serial_) {
            // Deliver an entire burst before accepting the first client buffer.
            ConfigureNext(scenario, surface);
        } else if (scenario.frames_ == frameCount && scenario.frame_) {
            wl_callback_send_done(scenario.frame_, 1);
            wl_resource_destroy(scenario.frame_);
            scenario.frame_   = nullptr;
            scenario.resized_ = true;
        }
        return;
    }
    if (scenario.frames_ >= frameCount) {
        std::fputs("Unexpected extra buffer submission\n", stderr);
        scenario.completed_ = false;
        wl_display_terminate(scenario.display_);
        return;
    }
    const auto size   = GetConfigureSize(scenario.frames_);
    const auto units  = GetConfigureScaleUnits(scenario.frames_, scenario.fractional_);
    auto*      buffer = wl_shm_buffer_get(scenario.attached_);
    const bool viewportMatches = !scenario.fractional_ ||
        (scenario.destination_width_ == size.width_ && scenario.destination_height_ == size.height_);
    if (!buffer || scenario.buffer_scale_ != (scenario.fractional_ ? 1 : size.scale_) ||
        !viewportMatches || wl_shm_buffer_get_width(buffer) != GetConfigurePixels(size.width_, units) ||
        wl_shm_buffer_get_height(buffer) != GetConfigurePixels(size.height_, units) ||
        scenario.acknowledged_ != scenario.serial_ ||
        !HasMarker(scenario.attached_, scenario.frames_, scenario.layered_)) {
        std::fprintf(
            stderr,
            "Unexpected buffer dimensions, serial or pixels for frame %zu\n",
            scenario.frames_);
        wl_display_terminate(scenario.display_);
        return;
    }

    if (scenario.frames_ < scenario.held_.size()) {
        scenario.held_[scenario.frames_] = scenario.attached_;
    } else {
        if (scenario.frames_ == scenario.held_.size()) {
            for (std::size_t index = 1; index < scenario.held_.size(); ++index) {
                if (!HasMarker(scenario.held_[index], index, scenario.layered_)) {
                    std::fputs("An owned Wayland buffer was overwritten before release\n", stderr);
                    wl_display_terminate(scenario.display_);
                    return;
                }
                wl_buffer_send_release(scenario.held_[index]);
            }
        }
        wl_buffer_send_release(scenario.attached_);
    }
    scenario.attached_ = nullptr;
    if (++scenario.frames_ < frameCount) {
        ConfigureNext(scenario, surface);
    }
}

/**
 * @brief Handle the requests used by the test window and acknowledge no-op role settings.
 * @param implementation Unused dispatcher implementation value.
 * @param target Resource receiving the request.
 * @param opcode Unused numeric request index.
 * @param message Request metadata identifying the operation.
 * @param arguments Wire arguments decoded by libwayland-server.
 * @return Zero after handling the request or -1 on allocation failure.
 */
int Dispatch(
    const void*       implementation,
    void*             target,
    std::uint32_t     opcode,
    const wl_message* message,
    wl_argument*      arguments) {
    static_cast<void>(implementation);
    static_cast<void>(opcode);
    auto*                  resource = static_cast<wl_resource*>(target);
    auto&                  scenario = *static_cast<Scenario*>(wl_resource_get_user_data(resource));
    auto*                  client   = wl_resource_get_client(resource);
    const std::string_view name(message->name);
    const auto             create = [&](const wl_interface& interface) -> wl_resource* {
        auto* result = wl_resource_create(client, &interface, 1, arguments[0].n);
        if (result) {
            wl_resource_set_dispatcher(result, Dispatch, nullptr, &scenario, nullptr);
        } else {
            wl_client_post_no_memory(client);
        }
        return result;
    };
    if (name == "destroy" || name == "release") {
        wl_resource_destroy(resource);
    } else if (name == "create_surface") {
        auto* surface = wl_resource_create(client, &wl_surface_interface, 3, arguments[0].n);
        if (!surface) {
            wl_client_post_no_memory(client);
            return -1;
        }
        wl_resource_set_dispatcher(surface, Dispatch, nullptr, &scenario, nullptr);
    } else if (name == "get_xdg_surface") {
        scenario.surface_     = reinterpret_cast<wl_resource*>(arguments[1].o);
        scenario.xdg_surface_ = create(xdg_surface_interface);
    } else if (name == "get_toplevel") {
        scenario.toplevel_ = create(xdg_toplevel_interface);
    } else if (name == "get_fractional_scale") {
        scenario.fractional_scale_ = create(wp_fractional_scale_v1_interface);
    } else if (name == "get_viewport") {
        create(wp_viewport_interface);
    } else if (name == "set_destination") {
        scenario.destination_width_  = arguments[0].i;
        scenario.destination_height_ = arguments[1].i;
    } else if (name == "get_pointer") {
        scenario.pointer_ = wl_resource_create(client, &wl_pointer_interface, 5, arguments[0].n);
        if (!scenario.pointer_) {
            return -1;
        }
        wl_resource_set_dispatcher(scenario.pointer_, Dispatch, nullptr, &scenario, nullptr);
    } else if (name == "attach" && resource == scenario.surface_) {
        scenario.attached_ = reinterpret_cast<wl_resource*>(arguments[0].o);
    } else if (name == "set_buffer_scale" && resource == scenario.surface_) {
        scenario.buffer_scale_ = arguments[0].i;
    } else if (name == "frame") {
        scenario.frame_ = create(wl_callback_interface);
    } else if (name == "ack_configure") {
        scenario.acknowledged_ = arguments[0].u;
        if (scenario.frames_ == 3 && scenario.acknowledged_ == scenario.serial_) {
            // Retain the buffers across a client work batch even on a fast connection.
            auto* timer = wl_event_loop_add_timer(
                wl_display_get_event_loop(scenario.display_), ReleaseFirst, &scenario);
            if (!timer || wl_event_source_timer_update(timer, kConfigureHoldMs) < 0) {
                return -1;
            }
        }
    } else if (name == "set_title" && scenario.resized_) {
        return Scroll(scenario, arguments[0].s);
    } else if (name == "commit") {
        Commit(scenario, resource);
    }
    return 0;
}

/**
 * @brief Start the private socket server used by the Wayland client regression.
 * @param layered True to expect per-pixel alpha on client buffers.
 * @param fractional True to negotiate per-surface fractional scale.
 * @return Zero if all scripted steps completed and the client disconnected.
 */
int RunServer(bool layered, bool fractional) {
    auto* display = wl_display_create();
    if (!display) {
        return 1;
    }
    Scenario scenario{.display_ = display, .layered_ = layered, .fractional_ = fractional};
    auto*    logger = wl_display_add_protocol_logger(
        display,
        [](void* data, wl_protocol_logger_type direction, const wl_protocol_logger_message* entry) {
            if (direction == WL_PROTOCOL_LOGGER_REQUEST &&
                std::string_view(entry->message->name) == "create_pool" &&
                std::string_view(wl_resource_get_class(entry->resource)) == "wl_shm") {
                auto& state = *static_cast<Scenario*>(data);
                state.pools_ += !state.resized_;
            }
        },
        &scenario);
    const auto compositor =
        [](wl_client* client, void* data, std::uint32_t version, std::uint32_t id) {
            auto& state                = *static_cast<Scenario*>(data);
            state.disconnected_.notify = [](wl_listener* listener, void*) {
                Scenario* scenario = wl_container_of(listener, scenario, disconnected_);
                wl_display_terminate(scenario->display_);
            };
            wl_client_add_destroy_listener(client, &state.disconnected_);
            if (auto* resource =
                    wl_resource_create(client, &wl_compositor_interface, version, id)) {
                wl_resource_set_dispatcher(resource, Dispatch, nullptr, data, nullptr);
            } else {
                wl_client_post_no_memory(client);
            }
        };
    const auto shell = [](wl_client* client, void* data, std::uint32_t version, std::uint32_t id) {
        if (auto* resource = wl_resource_create(client, &xdg_wm_base_interface, version, id)) {
            wl_resource_set_dispatcher(resource, Dispatch, nullptr, data, nullptr);
        } else {
            wl_client_post_no_memory(client);
        }
    };
    const auto output = [](wl_client* client, void* data, std::uint32_t version, std::uint32_t id) {
        auto& state   = *static_cast<Scenario*>(data);
        state.output_ = wl_resource_create(client, &wl_output_interface, version, id);
        if (state.output_) {
            wl_output_send_mode(state.output_, WL_OUTPUT_MODE_CURRENT, 2560, 1600, 60000);
            wl_output_send_scale(state.output_, 1);
            wl_output_send_done(state.output_);
        } else {
            wl_client_post_no_memory(client);
        }
    };
    const auto seat = [](wl_client* client, void* data, std::uint32_t version, std::uint32_t id) {
        if (auto* resource = wl_resource_create(client, &wl_seat_interface, version, id)) {
            wl_resource_set_dispatcher(resource, Dispatch, nullptr, data, nullptr);
            wl_seat_send_capabilities(resource, WL_SEAT_CAPABILITY_POINTER);
        } else {
            wl_client_post_no_memory(client);
        }
    };
    const auto scaleManager = [](wl_client* client, void* data, std::uint32_t version,
                                 std::uint32_t id) {
        if (auto* resource = wl_resource_create(
                client, &wp_fractional_scale_manager_v1_interface, version, id)) {
            wl_resource_set_dispatcher(resource, Dispatch, nullptr, data, nullptr);
        } else {
            wl_client_post_no_memory(client);
        }
    };
    const auto viewporter = [](wl_client* client, void* data, std::uint32_t version,
                               std::uint32_t id) {
        if (auto* resource = wl_resource_create(client, &wp_viewporter_interface, version, id)) {
            wl_resource_set_dispatcher(resource, Dispatch, nullptr, data, nullptr);
        } else {
            wl_client_post_no_memory(client);
        }
    };
    const bool opened =
        logger && wl_display_init_shm(display) == 0 &&
        wl_global_create(display, &wl_compositor_interface, 3, &scenario, compositor) &&
        wl_global_create(display, &xdg_wm_base_interface, 1, &scenario, shell) &&
        wl_global_create(display, &wl_output_interface, 2, &scenario, output) &&
        wl_global_create(display, &wl_seat_interface, 5, &scenario, seat) &&
        (!fractional ||
         (wl_global_create(
              display, &wp_fractional_scale_manager_v1_interface, 1, &scenario, scaleManager) &&
          wl_global_create(display, &wp_viewporter_interface, 1, &scenario, viewporter))) &&
        wl_display_add_socket(display, "nxr-configure") == 0;
    if (opened) {
        // The shell runner bounds the process wait if a client stops responding.
        wl_display_run(display);
    }
    wl_display_destroy_clients(display);
    if (logger) {
        wl_protocol_logger_destroy(logger);
    }
    if (scenario.scroll_tick_) {
        wl_event_source_remove(scenario.scroll_tick_);
    }
    wl_display_destroy(display);
    if (scenario.completed_) {
        std::printf(
            "Wayland accepted %zu sized buffers using %zu shared-memory pools\n",
            scenario.frames_,
            scenario.pools_);
    }
    return opened && scenario.completed_ ? 0 : 1;
}
}

/**
 * @brief Run the isolated configure protocol server.
 * @param argc Command-line argument count.
 * @param argv Arguments selecting alpha inspection and fractional scale.
 * @return Process exit status.
 */
int main(int argc, char** argv) {
    bool layered    = false;
    bool fractional = false;
    for (int index = 1; index < argc; ++index) {
        const std::string_view option(argv[index]);
        if (option == "--layered") {
            layered = true;
        } else if (option == "--fractional") {
            fractional = true;
        } else {
            return 2;
        }
    }
    return RunServer(layered, fractional);
}
