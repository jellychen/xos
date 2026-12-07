/**
 * @file wayland-ime-server.cc
 * @brief Runs a private compositor for text-input-v3 and native keyboard regression checks.
 */

#include "wayland-ime-scenario.h"

#include "text-input-v3-server-protocol.h"
#include "xdg-shell-server-protocol.h"

#include <wayland-server.h>
#include <xkbcommon/xkbcommon.h>

#include <linux/input-event-codes.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <utility>

namespace {

using namespace XOS::UI::Test;

/**
 * @brief State of the single text input, seat and window used by the fixture.
 */
struct Scenario {
    /**
     * @brief Display used to allocate native keyboard and configure serials.
     */
    wl_display* display_;

    /**
     * @brief Ends a failed test when its sole client disconnects.
     */
    wl_listener client_destroyed_{};

    /**
     * @brief Surface currently receiving keyboard and input-method focus.
     */
    wl_resource* surface_ = nullptr;

    /**
     * @brief Surface role receiving the initial window configuration.
     */
    wl_resource* shell_surface_ = nullptr;

    /**
     * @brief Toplevel receiving the configured test size.
     */
    wl_resource* toplevel_ = nullptr;

    /**
     * @brief Keyboard used for the actual undo and focus changes.
     */
    wl_resource* keyboard_ = nullptr;

    /**
     * @brief Text input object created for the advertised seat.
     */
    wl_resource* input_ = nullptr;

    /**
     * @brief Buffer assigned by attach until the next surface commit.
     */
    wl_resource* buffer_ = nullptr;

    /**
     * @brief Callback retired on the next surface commit.
     */
    wl_resource* frame_ = nullptr;

    /**
     * @brief Compositor state, named by the next client title or input commit expected.
     */
    std::string_view phase_ = "start";

    /**
     * @brief Surrounding text supplied since the last enable, if disclosed.
     */
    std::optional<std::string> context_;

    /**
     * @brief Advertised cursor and anchor in UTF-8 bytes, in that order.
     */
    std::pair<int, int> selection_{};

    /**
     * @brief Native content hints most recently supplied by the client.
     */
    std::uint32_t hints_ = 0;

    /**
     * @brief Native content purpose most recently supplied by the client.
     */
    std::uint32_t purpose_ = 0;

    /**
     * @brief Change cause buffered until the client commits its next editor snapshot.
     */
    std::uint32_t cause_ = 0;

    /**
     * @brief Most recent committed text input request count.
     */
    std::uint32_t serial_ = 0;

    /**
     * @brief Older transaction serial saved for a deliberate acknowledgement race.
     */
    std::uint32_t previous_serial_ = 0;

    /**
     * @brief Last client serial observed before sending an older acknowledgement.
     */
    std::uint32_t sync_serial_ = 0;

    /**
     * @brief Number of editor enable requests observed over the live connection.
     */
    unsigned enables_ = 0;

    /**
     * @brief Modifier mask for Control in the advertised keymap.
     */
    xkb_mod_mask_t control_ = 0;

    /**
     * @brief Whether the initial keyboard and text-input enter events have been sent.
     */
    bool configured_ = false;

    /**
     * @brief Whether the most recent cursor rectangle is valid.
     */
    bool has_caret_ = false;
};

/**
 * @brief End the session with the current protocol checkpoint in the test log.
 * @param scenario Current fixture state.
 * @param reason Explanation of the unexpected observation.
 */
void Fail(Scenario& scenario, const char* reason) {
    std::fprintf(
        stderr,
        "Wayland IME %.*s, commit %u: %s\n",
        static_cast<int>(scenario.phase_.size()),
        scenario.phase_.data(),
        scenario.serial_,
        reason);
    std::fprintf(
        stderr,
        "Context: %zu bytes, cursor %d, anchor %d, %u editor activations\n",
        scenario.context_ ? scenario.context_->size() : 0,
        scenario.selection_.first,
        scenario.selection_.second,
        scenario.enables_);
    scenario.phase_ = "failed";
    wl_display_terminate(scenario.display_);
}

/**
 * @brief Install a US keymap on the keyboard and track its actual Control modifier index.
 * @param scenario Fixture with a live keyboard resource.
 * @return True when the compiled map was sent using a shareable descriptor.
 */
bool SendKeymap(Scenario& scenario) {
    auto* context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!context) {
        return false;
    }
    xkb_rule_names rules{};
    rules.layout = "us";
    auto* keymap = xkb_keymap_new_from_names(context, &rules, XKB_KEYMAP_COMPILE_NO_FLAGS);
    xkb_context_unref(context);
    if (!keymap) {
        return false;
    }
    const auto control = xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_CTRL);
    char*      bytes   = xkb_keymap_get_as_string(keymap, XKB_KEYMAP_FORMAT_TEXT_V1);
    xkb_keymap_unref(keymap);
    if (!bytes || control >= sizeof(scenario.control_) * 8) {
        std::free(bytes);
        return false;
    }
    const auto length = std::strlen(bytes) + 1;
    const int  file   = memfd_create("nxr-ime-keymap", MFD_CLOEXEC);
    const bool ready  = file >= 0 && write(file, bytes, length) == static_cast<ssize_t>(length);
    std::free(bytes);
    if (ready) {
        scenario.control_ = xkb_mod_mask_t{1} << control;
        wl_keyboard_send_keymap(
            scenario.keyboard_,
            WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1,
            file,
            static_cast<uint32_t>(length));
    }
    if (file >= 0) {
        close(file);
    }
    return ready;
}

/**
 * @brief Give the test surface keyboard focus and a new protocol editing session.
 * @param scenario Current fixture resources.
 */
void Enter(Scenario& scenario) {
    wl_array held{};
    wl_keyboard_send_enter(
        scenario.keyboard_, wl_display_next_serial(scenario.display_), scenario.surface_, &held);
    zwp_text_input_v3_send_enter(scenario.input_, scenario.surface_);
}

/**
 * @brief Send a physical press or release without generating any compositor repeats.
 * @param scenario Current test keyboard.
 * @param key Linux evdev key code.
 * @param pressed True for press and false for release.
 */
void SendHeldKey(Scenario& scenario, std::uint32_t key, bool pressed) {
    wl_keyboard_send_key(
        scenario.keyboard_,
        wl_display_next_serial(scenario.display_),
        0,
        key,
        pressed ? WL_KEYBOARD_KEY_STATE_PRESSED : WL_KEYBOARD_KEY_STATE_RELEASED);
}

/**
 * @brief Deliver a key with the corresponding native modifier events.
 * @param scenario Current keyboard and modifier map.
 * @param key Linux evdev key index.
 * @param modifiers Active modifier mask for the press.
 */
void SendKey(Scenario& scenario, std::uint32_t key, xkb_mod_mask_t modifiers = 0) {
    const auto serial = [&] { return wl_display_next_serial(scenario.display_); };
    wl_keyboard_send_modifiers(scenario.keyboard_, serial(), modifiers, 0, 0, 0);
    SendHeldKey(scenario, key, true);
    SendHeldKey(scenario, key, false);
    wl_keyboard_send_modifiers(scenario.keyboard_, serial(), 0, 0, 0, 0);
}

/**
 * @brief Match the text and its directional selection as transported on the wire.
 * @param scenario Committed protocol context.
 * @param text Expected UTF-8 document window.
 * @param cursor Expected cursor as a byte offset.
 * @param anchor Expected anchor as a byte offset.
 * @return True when the exact surrounding context was sent.
 */
bool HasContext(const Scenario& scenario, std::string_view text, int cursor, int anchor) {
    return scenario.context_ == text && scenario.selection_ == std::pair{cursor, anchor};
}

/**
 * @brief Process state that has just been committed on the input method object.
 * @param scenario Fixture with its current client commit count and context.
 */
void CommitEditor(Scenario& scenario) {
    ++scenario.serial_;
    const auto cause = std::exchange(scenario.cause_, ZWP_TEXT_INPUT_V3_CHANGE_CAUSE_INPUT_METHOD);
    if (scenario.phase_ == "resend" || scenario.phase_ == "reenabled") {
        const bool reentered = scenario.phase_ == "reenabled";
        if (!HasContext(scenario, std::string(kImeOriginal) + "!", 15, 15) ||
            scenario.enables_ != (reentered ? 2u : 1u)) {
            Fail(scenario, "missing refreshed context after matching done or surface re-entry");
            return;
        }
        if (!reentered && cause != ZWP_TEXT_INPUT_V3_CHANGE_CAUSE_OTHER) {
            Fail(scenario, "refreshed context must identify the deferred hardware caret move");
            return;
        }
        scenario.phase_ = reentered ? "tab" : "leave";
        zwp_text_input_v3_send_preedit_string(scenario.input_, "旧", -1, -1);
        zwp_text_input_v3_send_done(scenario.input_, scenario.serial_);
    } else if (scenario.phase_ == "password") {
        if (scenario.enables_ != 3 || scenario.context_ ||
            scenario.purpose_ != ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_PASSWORD ||
            scenario.hints_ != (ZWP_TEXT_INPUT_V3_CONTENT_HINT_HIDDEN_TEXT |
                                ZWP_TEXT_INPUT_V3_CONTENT_HINT_SENSITIVE_DATA) ||
            !scenario.has_caret_) {
            Fail(scenario, "password editor must enable a fresh session without surrounding text");
            return;
        }
        scenario.phase_ = "large";
        // A late result belongs to the previous focused editor.
        zwp_text_input_v3_send_commit_string(scenario.input_, "BAD");
        zwp_text_input_v3_send_done(scenario.input_, scenario.previous_serial_);
        zwp_text_input_v3_send_delete_surrounding_text(scenario.input_, 200, 200);
        zwp_text_input_v3_send_commit_string(scenario.input_, "终");
        zwp_text_input_v3_send_done(scenario.input_, scenario.serial_);
    }
}

/**
 * @brief Advance when the client has observed the intended editor state.
 * @param scenario Current protocol state.
 * @param title Toplevel title used as an ordering barrier on the same wire.
 */
void Advance(Scenario& scenario, std::string_view title) {
    if (!title.starts_with("ime:")) {
        return;
    }
    title.remove_prefix(4);
    if (title != scenario.phase_ || !scenario.input_) {
        Fail(scenario, "unexpected client checkpoint");
        return;
    }
    if (title == "start") {
        if (scenario.enables_ != 1 || scenario.hints_ != ZWP_TEXT_INPUT_V3_CONTENT_HINT_MULTILINE ||
            scenario.purpose_ != ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NORMAL || !scenario.has_caret_ ||
            !HasContext(scenario, kImeOriginal, 8, 11)) {
            Fail(scenario, "expected a native caret, multiline hint and backward byte selection");
            return;
        }
        scenario.phase_ = "compose";
        zwp_text_input_v3_send_preedit_string(scenario.input_, "候🙂補", 3, 7);
        zwp_text_input_v3_send_done(scenario.input_, scenario.serial_);
    } else if (title == "compose") {
        if (!HasContext(scenario, "A你🙂界Z", 8, 8)) {
            Fail(
                scenario, "preedit replaced selection must be omitted from the advertised context");
            return;
        }
        scenario.phase_ = "finish";
        zwp_text_input_v3_send_delete_surrounding_text(scenario.input_, 4, 3);
        zwp_text_input_v3_send_commit_string(scenario.input_, "好");
        zwp_text_input_v3_send_preedit_string(scenario.input_, "新", 3, 3);
        zwp_text_input_v3_send_done(scenario.input_, scenario.serial_);
    } else if (title == "finish") {
        if (!HasContext(scenario, kImeReplacement, 7, 7)) {
            Fail(scenario, "missing context after replacement and continuing preedit");
            return;
        }
        scenario.phase_ = "undo";
        zwp_text_input_v3_send_done(scenario.input_, scenario.serial_);
    } else if (title == "undo") {
        scenario.phase_           = "stale";
        scenario.previous_serial_ = scenario.serial_;
        SendKey(scenario, KEY_Z, scenario.control_);
    } else if (title == "stale") {
        if (scenario.previous_serial_ == scenario.serial_ ||
            !HasContext(scenario, kImeOriginal, 15, 15)) {
            Fail(scenario, "client did not publish the restored text and new caret");
            return;
        }
        scenario.phase_       = "sync";
        scenario.sync_serial_ = scenario.serial_;
        zwp_text_input_v3_send_commit_string(scenario.input_, "!");
        zwp_text_input_v3_send_done(scenario.input_, scenario.previous_serial_);
    } else if (title == "sync" || title == "external") {
        if (scenario.serial_ != scenario.sync_serial_) {
            Fail(scenario, "client changed state before receiving the matching done");
            return;
        }
        if (title == "sync") {
            scenario.phase_ = "external";
            SendKey(scenario, KEY_LEFT);
        } else {
            scenario.phase_ = "resend";
            zwp_text_input_v3_send_done(scenario.input_, scenario.serial_);
        }
    } else if (title == "leave") {
        scenario.phase_ = "enter";
        scenario.context_.reset();
        zwp_text_input_v3_send_leave(scenario.input_, scenario.surface_);
        wl_keyboard_send_leave(
            scenario.keyboard_, wl_display_next_serial(scenario.display_), scenario.surface_);
    } else if (title == "enter") {
        scenario.phase_ = "reenabled";
        Enter(scenario);
    } else if (title == "tab") {
        scenario.phase_           = "password";
        scenario.previous_serial_ = scenario.serial_;
        SendKey(scenario, KEY_TAB);
    } else if (title == "large") {
        if (scenario.enables_ != 4 || !HasContext(scenario, MakeImeDocument(1000), 2000, 2000)) {
            Fail(scenario, "long selection context must retain 4000 complete UTF-8 bytes");
            return;
        }
        scenario.phase_ = "done";
        zwp_text_input_v3_send_delete_surrounding_text(scenario.input_, 4, 4);
        zwp_text_input_v3_send_commit_string(scenario.input_, "尾");
        zwp_text_input_v3_send_done(scenario.input_, scenario.serial_);
    } else if (title == "done") {
        if (!scenario.context_ || scenario.context_->size() > 4000 ||
            scenario.context_->find("尾") == std::string::npos) {
            Fail(scenario, "client did not report the committed replacement in its latest context");
            return;
        }
        scenario.phase_ = "repeat-release";
        wl_keyboard_send_repeat_info(scenario.keyboard_, 25, 120);
        SendHeldKey(scenario, KEY_X, true);
    } else if (title == "repeat-release") {
        scenario.phase_ = "repeat-switch";
        SendHeldKey(scenario, KEY_X, false);
        zwp_text_input_v3_send_commit_string(scenario.input_, "|");
        zwp_text_input_v3_send_done(scenario.input_, scenario.serial_);
    } else if (title == "repeat-switch") {
        scenario.phase_ = "repeat-window";
        SendHeldKey(scenario, KEY_BACKSPACE, true);
    } else if (title == "repeat-window") {
        scenario.phase_ = "repeat-leave";
        SendHeldKey(scenario, KEY_BACKSPACE, false);
        SendHeldKey(scenario, KEY_X, true);
    } else if (title == "repeat-leave") {
        scenario.phase_ = "repeat-done";
        zwp_text_input_v3_send_leave(scenario.input_, scenario.surface_);
        wl_keyboard_send_leave(
            scenario.keyboard_, wl_display_next_serial(scenario.display_), scenario.surface_);
    } else if (title == "repeat-done") {
        scenario.phase_ = "complete";
        wl_display_terminate(scenario.display_);
    }
}

/**
 * @brief Dispatch the single window, its keyboard and text input protocol requests.
 * @param implementation Unused resource dispatcher metadata.
 * @param target Wayland resource receiving the decoded request.
 * @param opcode Unused numeric request ID.
 * @param message Wayland request description.
 * @param arguments Wire arguments decoded by libwayland-server.
 * @return Zero on success or minus one if a resource cannot be created.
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
    const std::string_view request(message->name);
    const auto             create = [&](const wl_interface& interface, int version = 1) {
        auto* child = wl_resource_create(client, &interface, version, arguments[0].n);
        if (child) {
            wl_resource_set_dispatcher(child, Dispatch, nullptr, &scenario, nullptr);
        } else {
            wl_client_post_no_memory(client);
        }
        return child;
    };
    if (request == "destroy" || request == "release") {
        wl_resource_destroy(resource);
    } else if (request == "create_surface") {
        scenario.surface_ = create(wl_surface_interface, 3);
    } else if (request == "get_xdg_surface") {
        scenario.shell_surface_ = create(xdg_surface_interface);
    } else if (request == "get_toplevel") {
        scenario.toplevel_ = create(xdg_toplevel_interface);
    } else if (request == "get_keyboard") {
        scenario.keyboard_ = create(wl_keyboard_interface, wl_resource_get_version(resource));
        if (!scenario.keyboard_ || !SendKeymap(scenario)) {
            Fail(scenario, "could not create the native test keyboard");
        } else if (
            wl_resource_get_version(scenario.keyboard_) >= WL_KEYBOARD_REPEAT_INFO_SINCE_VERSION) {
            wl_keyboard_send_repeat_info(scenario.keyboard_, 0, 0);
        }
    } else if (request == "get_text_input") {
        scenario.input_ = create(zwp_text_input_v3_interface);
    } else if (request == "set_title") {
        Advance(scenario, arguments[0].s);
    } else if (request == "enable") {
        ++scenario.enables_;
        scenario.context_.reset();
        scenario.has_caret_ = false;
    } else if (request == "set_content_type") {
        scenario.hints_   = arguments[0].u;
        scenario.purpose_ = arguments[1].u;
    } else if (request == "set_surrounding_text") {
        scenario.context_   = arguments[0].s;
        scenario.selection_ = {arguments[1].i, arguments[2].i};
    } else if (request == "set_text_change_cause") {
        scenario.cause_ = arguments[0].u;
    } else if (request == "set_cursor_rectangle") {
        scenario.has_caret_ = arguments[2].i > 0 && arguments[3].i > 0;
    } else if (request == "attach") {
        scenario.buffer_ = reinterpret_cast<wl_resource*>(arguments[0].o);
    } else if (request == "frame") {
        scenario.frame_ = create(wl_callback_interface);
    } else if (request == "commit" && resource == scenario.input_) {
        CommitEditor(scenario);
    } else if (request == "commit" && resource == scenario.surface_) {
        if (!scenario.configured_ && scenario.keyboard_ && scenario.input_ && scenario.toplevel_) {
            wl_array states{};
            xdg_toplevel_send_configure(scenario.toplevel_, 480, 260, &states);
            xdg_surface_send_configure(
                scenario.shell_surface_, wl_display_next_serial(scenario.display_));
            Enter(scenario);
            scenario.configured_ = true;
        }
        if (auto* buffer = std::exchange(scenario.buffer_, nullptr)) {
            wl_buffer_send_release(buffer);
        }
        if (auto* frame = std::exchange(scenario.frame_, nullptr)) {
            wl_callback_send_done(frame, 1);
            wl_resource_destroy(frame);
        }
    }
    return 0;
}

/**
 * @brief Bind a global using the protocol dispatcher shared by the fixture objects.
 * @tparam Interface Wire interface to advertise.
 * @param client New owner of the resource.
 * @param data Fixture state supplied by the global registration.
 * @param version Version negotiated by the client.
 * @param id Client-assigned resource name.
 */
template <const wl_interface& Interface>
void Bind(wl_client* client, void* data, std::uint32_t version, std::uint32_t id) {
    auto* resource = wl_resource_create(client, &Interface, version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_dispatcher(resource, Dispatch, nullptr, data, nullptr);
    if constexpr (&Interface == &wl_compositor_interface) {
        auto& scenario                    = *static_cast<Scenario*>(data);
        scenario.client_destroyed_.notify = [](wl_listener* listener, void*) {
            Scenario* owner = wl_container_of(listener, owner, client_destroyed_);
            wl_display_terminate(owner->display_);
        };
        wl_client_add_destroy_listener(client, &scenario.client_destroyed_);
    } else if constexpr (&Interface == &wl_seat_interface) {
        wl_seat_send_capabilities(resource, WL_SEAT_CAPABILITY_KEYBOARD);
        if (version >= WL_SEAT_NAME_SINCE_VERSION) {
            wl_seat_send_name(resource, "nxr-test-keyboard");
        }
    }
}

}

/**
 * @brief Run the fixture until both sides finish or the client disconnects.
 * @return Zero for a complete input method scenario.
 */
int main() {
    auto* display = wl_display_create();
    if (!display) {
        return 1;
    }
    Scenario   scenario{display};
    const bool opened =
        wl_display_init_shm(display) == 0 &&
        wl_global_create(
            display, &wl_compositor_interface, 3, &scenario, Bind<wl_compositor_interface>) &&
        wl_global_create(
            display, &xdg_wm_base_interface, 1, &scenario, Bind<xdg_wm_base_interface>) &&
        wl_global_create(display, &wl_seat_interface, 5, &scenario, Bind<wl_seat_interface>) &&
        wl_global_create(
            display,
            &zwp_text_input_manager_v3_interface,
            1,
            &scenario,
            Bind<zwp_text_input_manager_v3_interface>) &&
        wl_display_add_socket(display, "nxr-ime") == 0;
    if (opened) {
        wl_display_run(display);
    }
    wl_display_destroy_clients(display);
    wl_display_destroy(display);
    if (scenario.phase_ == "complete") {
        std::printf(
            "Wayland IME accepted %u context commits across %u editor activations\n",
            scenario.serial_,
            scenario.enables_);
        return 0;
    }
    std::fprintf(
        stderr,
        "Unfinished Wayland IME test at %.*s\n",
        static_cast<int>(scenario.phase_.size()),
        scenario.phase_.data());
    return 1;
}
