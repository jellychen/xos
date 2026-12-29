/**
 * @file text-input.cc
 * @brief Implements optional Wayland IME and XKB keyboard events.
 */

#include "text-input.h"

#include "wayland-window.h"
#include "../../../key-event.h"
#include "../../../unicode.h"
#include "common/functional/scope-exit.h"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <string>
#include <string_view>
#include <sys/mman.h>
#include <unistd.h>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Native text-input-v3 protocol metadata from wayland-protocols.
 */
extern const wl_interface kInputInterface;
const wl_interface*       kCreateArgs[]{&kInputInterface, &wl_seat_interface};
const wl_message          kManagerRequests[]{
    {       "destroy",   "",     nullptr},
    {"get_text_input", "no", kCreateArgs},
};
const wl_interface kManagerInterface{
    "zwp_text_input_manager_v3",
    1,
    2,
    kManagerRequests,
    0,
    nullptr,
};
const wl_message kInputRequests[]{
    {              "destroy",     "", nullptr},
    {               "enable",     "", nullptr},
    {              "disable",     "", nullptr},
    { "set_surrounding_text",  "sii", nullptr},
    {"set_text_change_cause",    "u", nullptr},
    {     "set_content_type",   "uu", nullptr},
    { "set_cursor_rectangle", "iiii", nullptr},
    {               "commit",     "", nullptr},
};
const wl_interface* kSurfaceArgs[]{&wl_surface_interface};
const wl_message    kInputEvents[]{
    {                  "enter",    "o", kSurfaceArgs},
    {                  "leave",    "o", kSurfaceArgs},
    {         "preedit_string", "?sii",      nullptr},
    {          "commit_string",   "?s",      nullptr},
    {"delete_surrounding_text",   "uu",      nullptr},
    {                   "done",    "u",      nullptr},
};
const wl_interface kInputInterface{"zwp_text_input_v3", 1, 8, kInputRequests, 6, kInputEvents};

/**
 * @brief Release an owned v1 text-input-v3 protocol proxy.
 * @param proxy Proxy to destroy, if present.
 */
void Destroy(wl_proxy* proxy) {
    if (proxy) {
        wl_proxy_marshal_flags(proxy, 0, nullptr, 1, WL_MARSHAL_FLAG_DESTROY);
    }
}

/**
 * @brief Choose a locale for XKB's native Compose table.
 * @return Environment locale or C as a stable fallback.
 */
const char* GetLocale() {
    for (const auto name : {"LC_ALL", "LC_CTYPE", "LANG"}) {
        if (const auto* locale = std::getenv(name); locale && *locale) {
            return locale;
        }
    }
    return "C";
}

/**
 * @brief Capture a physical key and its effective XKB modifiers.
 * @param keys Active XKB state for the seat.
 * @param key Native evdev key number.
 * @param time Native timestamp in milliseconds.
 * @param pressed True for a press or repeat.
 * @return Key event with XKB's keycode and symbol.
 */
KeyEvent MakeKeyEvent(xkb_state* keys, std::uint32_t key, std::uint32_t time, bool pressed) {
    const auto active = [&](const char* name) {
        return xkb_state_mod_name_is_active(keys, name, XKB_STATE_MODS_EFFECTIVE) > 0;
    };
    const auto code = key + 8;
    return {
        .code_      = code,
        .symbol_    = xkb_state_key_get_one_sym(keys, code),
        .time_ms_   = time,
        .pressed_   = pressed,
        .shift_     = active(XKB_MOD_NAME_SHIFT),
        .control_   = active(XKB_MOD_NAME_CTRL),
        .alt_       = active(XKB_MOD_NAME_ALT),
        .super_     = active(XKB_MOD_NAME_LOGO),
        .caps_lock_ = active(XKB_MOD_NAME_CAPS),
    };
}

/**
 * @brief Normalize key symbols used for desktop focus and editing.
 * @param key XKB key symbol.
 * @param control Whether a Control modifier was applied.
 * @param shift Whether a Shift modifier was applied.
 * @param editor Whether the focused control accepts text.
 * @return Portable command or no value for an ordinary printable key.
 */
std::optional<TextCommand> GetCommand(xkb_keysym_t key, bool control, bool shift, bool editor) {
    const bool word = control && editor;
    if (control) {
        if (key == XKB_KEY_c || key == XKB_KEY_C || key == XKB_KEY_Insert) {
            return TextCommand::COPY;
        }
        if (key == XKB_KEY_x || key == XKB_KEY_X) {
            return TextCommand::CUT;
        }
        if (key == XKB_KEY_v || key == XKB_KEY_V) {
            return TextCommand::PASTE;
        }
        if (key == XKB_KEY_a || key == XKB_KEY_A) {
            return TextCommand::SELECT_ALL;
        }
        if (key == XKB_KEY_z || key == XKB_KEY_Z) {
            return shift ? TextCommand::REDO : TextCommand::UNDO;
        }
        if (key == XKB_KEY_y || key == XKB_KEY_Y) {
            return TextCommand::REDO;
        }
    }
    if (shift && key == XKB_KEY_Insert) {
        return TextCommand::PASTE;
    }
    if (shift && key == XKB_KEY_Delete && !word) {
        return TextCommand::CUT;
    }
    switch (key) {
    case XKB_KEY_Left:  return word ? TextCommand::PREVIOUS_WORD_START : TextCommand::LEFT;
    case XKB_KEY_Right: return word ? TextCommand::NEXT_WORD_START : TextCommand::RIGHT;
    case XKB_KEY_Up:    return TextCommand::UP;
    case XKB_KEY_Down:  return TextCommand::DOWN;
    case XKB_KEY_Home:  return TextCommand::HOME;
    case XKB_KEY_End:   return TextCommand::END;
    case XKB_KEY_BackSpace:
        return word ? TextCommand::DELETE_WORD_BACKWARD : TextCommand::BACKSPACE;
    case XKB_KEY_Delete:
        return word ? TextCommand::DELETE_WORD_FORWARD : TextCommand::DELETE_FORWARD;
    case XKB_KEY_Return:
    case XKB_KEY_KP_Enter:     return TextCommand::ENTER;
    case XKB_KEY_Tab:
    case XKB_KEY_ISO_Left_Tab: return TextCommand::TAB;
    case XKB_KEY_Escape:       return TextCommand::ESCAPE;
    case XKB_KEY_space:        return editor ? std::nullopt : std::optional(TextCommand::ACTIVATE);
    }
    return {};
}

/**
 * @brief Determine whether two snapshots refer to the same surrounding-text range.
 * @param left Previously advertised editor state.
 * @param right Current editor state.
 * @return True when the text and range still identify the same bytes.
 */
bool SameSurrounding(const TextInputState& left, const TextInputState& right) {
    const auto sameText = left.document_revision_ && right.document_revision_
                              ? left.document_revision_ == right.document_revision_
                              : left.text_ == right.text_;
    return sameText && left.anchor_ == right.anchor_ && left.caret_ == right.caret_ &&
           left.marked_replacement_ == right.marked_replacement_;
}

/**
 * @brief Determine whether consecutive editor snapshots require a protocol commit.
 * @param left Previously advertised state.
 * @param right Current state.
 * @return True when native input method options or coordinates changed.
 */
bool Changed(const TextInputState& left, const TextInputState& right) {
    const bool cursorMoved = right.height_ > 0 && (left.x_ != right.x_ || left.y_ != right.y_ ||
                                                   left.height_ != right.height_);
    return left.enabled_ != right.enabled_ || left.multiline_ != right.multiline_ ||
           left.numeric_ != right.numeric_ || left.password_ != right.password_ || cursorMoved ||
           !SameSurrounding(left, right);
}

/**
 * @brief Test whether an acknowledgement is recent enough, including serial rollover.
 * @param serial Incoming native commit count.
 * @param reference Client commit being checked.
 * @return True when the acknowledgement is no older than the reference commit.
 */
bool IsCurrent(std::uint32_t serial, std::uint32_t reference) noexcept {
    return serial - reference <= std::numeric_limits<std::int32_t>::max();
}

}

/**
 * @brief Set up the keyboard layout and locale composition engines.
 */
WaylandTextInput::WaylandTextInput() : xkb_(xkb_context_new(XKB_CONTEXT_NO_FLAGS)) {
    if (xkb_) {
        if (auto* table = xkb_compose_table_new_from_locale(
                xkb_, GetLocale(), XKB_COMPOSE_COMPILE_NO_FLAGS)) {
            compose_ = xkb_compose_state_new(table, XKB_COMPOSE_STATE_NO_FLAGS);
            xkb_compose_table_unref(table);
        }
    }
}

/**
 * @brief Retire native keyboard and input method resources before disconnect.
 */
WaylandTextInput::~WaylandTextInput() {
    SetSeat(nullptr);
    Destroy(manager_);
    xkb_compose_state_unref(compose_);
    xkb_state_unref(keys_);
    xkb_context_unref(xkb_);
}

/**
 * @brief Replace the seat and its keyboard or IME state.
 * @param seat New borrowed seat or null.
 */
void WaylandTextInput::SetSeat(wl_seat* seat) {
    if (seat == seat_) {
        return;
    }
    SetKeyboard(nullptr);
    Destroy(std::exchange(input_, nullptr));
    input_target_ = nullptr;
    ClearInputState();
    seat_ = seat;
    BindSeat();
}

/**
 * @brief Copy XKB's effective pointer selection modifiers.
 * @param event Same-seat pointer input.
 */
void WaylandTextInput::ApplyPointerModifiers(PointerEvent& event) const noexcept {
    if (keys_ && keyboard_ && keyboard_target_) {
        event.extend_selection_ =
            xkb_state_mod_name_is_active(keys_, XKB_MOD_NAME_SHIFT, XKB_STATE_MODS_EFFECTIVE) > 0;
        event.toggle_selection_ =
            xkb_state_mod_name_is_active(keys_, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0;
    }
}

/**
 * @brief Subscribe to the keyboard keymap, focus, and modifier events.
 * @param keyboard Owned native keyboard or null.
 */
void WaylandTextInput::SetKeyboard(wl_keyboard* keyboard) {
    if (keyboard_ == keyboard) {
        return;
    }
    SetKeyboardTarget(nullptr);
    repeat_.Configure(0, 0, WaylandKeyRepeat::Clock::now());
    if (keyboard_) {
        if (wl_keyboard_get_version(keyboard_) >= WL_KEYBOARD_RELEASE_SINCE_VERSION) {
            wl_keyboard_release(keyboard_);
        } else {
            wl_keyboard_destroy(keyboard_);
        }
    }
    keyboard_ = keyboard;
    if (!keyboard_) {
        return;
    }
    static const wl_keyboard_listener kListener = [] {
        wl_keyboard_listener listener{};
        listener.keymap =
            [](void* data, wl_keyboard*, std::uint32_t format, int fd, std::uint32_t size) {
                auto& self = *static_cast<WaylandTextInput*>(data);
                self.repeat_.Cancel();
                if (self.xkb_ && format == WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 && size > 0) {
                    /*
                     * The compositor writes a NUL-terminated keymap into the shared descriptor.
                     */
                    auto* bytes = static_cast<const char*>(
                        mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0));
                    if (bytes != MAP_FAILED) {
                        auto* map = xkb_keymap_new_from_buffer(
                            self.xkb_,
                            bytes,
                            bytes[size - 1] == '\0' ? size - 1 : size,
                            XKB_KEYMAP_FORMAT_TEXT_V1,
                            XKB_KEYMAP_COMPILE_NO_FLAGS);
                        munmap(const_cast<char*>(bytes), size);
                        if (map) {
                            self.ResetCompose();
                            xkb_state_unref(self.keys_);
                            self.keys_ = xkb_state_new(map);
                            xkb_keymap_unref(map);
                        }
                    }
                }
                close(fd);
            };
        listener.enter =
            [](void* data, wl_keyboard*, std::uint32_t, wl_surface* surface, wl_array*) {
                /*
                 * libwayland clears event arguments for proxies destroyed before dispatch.
                 */
                if (!surface) {
                    return;
                }
                auto& self = *static_cast<WaylandTextInput*>(data);
                self.SetKeyboardTarget(
                    static_cast<WaylandWindow*>(wl_surface_get_user_data(surface)));
            };
        listener.leave = [](void* data, wl_keyboard*, std::uint32_t, wl_surface*) {
            static_cast<WaylandTextInput*>(data)->SetKeyboardTarget(nullptr);
        };
        listener.key = [](void* data,
                          wl_keyboard*,
                          std::uint32_t serial,
                          std::uint32_t time,
                          std::uint32_t key,
                          std::uint32_t state) {
            static_cast<WaylandTextInput*>(data)->OnKey(serial, time, key, state);
        };
        listener.modifiers = [](void* data,
                                wl_keyboard*,
                                std::uint32_t,
                                std::uint32_t depressed,
                                std::uint32_t latched,
                                std::uint32_t locked,
                                std::uint32_t group) {
            if (auto* keys = static_cast<WaylandTextInput*>(data)->keys_) {
                xkb_state_update_mask(keys, depressed, latched, locked, 0, 0, group);
            }
        };
        listener.repeat_info = [](void* data, wl_keyboard*, std::int32_t rate, std::int32_t delay) {
            auto& self = *static_cast<WaylandTextInput*>(data);
            self.repeat_.Configure(rate, delay, WaylandKeyRepeat::Clock::now());
        };
        return listener;
    }();
    wl_keyboard_add_listener(keyboard_, &kListener, this);
}

/**
 * @brief Publish a compositor keyboard focus transition to its affected views.
 * @param target Borrowed window becoming focused, or null on loss of focus.
 */
void WaylandTextInput::SetKeyboardTarget(WaylandWindow* target) noexcept {
    if (keyboard_target_ == target) {
        return;
    }
    repeat_.Cancel();
    ResetCompose();
    if (auto* previous = std::exchange(keyboard_target_, target)) {
        previous->OnKeyboardFocusChanged(false);
    }
    if (target) {
        target->OnKeyboardFocusChanged(true);
    }
}

/**
 * @brief Reset XKB and release the unfinished sequence's editor identity.
 */
void WaylandTextInput::ResetCompose() noexcept {
    if (compose_) {
        xkb_compose_state_reset(compose_);
    }
    compose_focus_session_.reset();
}

/**
 * @brief Keep local Compose within the editor that received its first key.
 * @param state Current editor snapshot from the keyboard target.
 */
void WaylandTextInput::ResetComposeIfFocusChanged(const TextInputState& state) noexcept {
    if (compose_focus_session_ &&
        (!state.enabled_ || *compose_focus_session_ != state.focus_session_)) {
        ResetCompose();
    }
}

/**
 * @brief Bind the optional global Wayland input-method client protocol.
 * @param registry Borrowed Wayland registry.
 * @param id Advertised manager identity.
 */
void WaylandTextInput::Bind(wl_registry* registry, std::uint32_t id) {
    if (!manager_) {
        manager_    = static_cast<wl_proxy*>(wl_registry_bind(registry, id, &kManagerInterface, 1));
        manager_id_ = id;
        BindSeat();
    }
}

/**
 * @brief Drop the protocol objects when the compositor removes the input global.
 * @param id Removed global name.
 */
void WaylandTextInput::Remove(std::uint32_t id) {
    if (manager_ && manager_id_ == id) {
        Destroy(std::exchange(input_, nullptr));
        Destroy(std::exchange(manager_, nullptr));
        input_target_ = nullptr;
        ClearInputState();
    }
}

/**
 * @brief Remove all non-owning references to the closing toplevel.
 * @param view Closing Wayland window.
 */
void WaylandTextInput::Unregister(WaylandWindow* view) noexcept {
    if (keyboard_target_ == view) {
        repeat_.Cancel();
        ResetCompose();
        keyboard_target_ = nullptr;
    }
    if (input_target_ == view) {
        input_target_ = nullptr;
        ClearInputState();
    }
}

/**
 * @brief Reset buffered edits so a native event cannot carry them into a different focus session.
 */
void WaylandTextInput::ClearPendingInput() noexcept {
    preedit_.reset();
    commit_.reset();
    delete_before_ = 0;
    delete_after_  = 0;
    preedit_start_ = -1;
    preedit_end_   = -1;
}

/**
 * @brief Forget all editor snapshots on native focus loss or protocol replacement.
 */
void WaylandTextInput::ClearInputState() noexcept {
    ClearPendingInput();
    submitted_ = {};
    surrounding_.reset();
    deferred_ime_state_.reset();
    deferred_external_change_ = false;
    awaiting_serial_          = false;
    composing_                = false;
}

/**
 * @brief Distinguish a new external change from a previously deferred IME result.
 * @param state Current snapshot of the same editor while awaiting a matching done.
 */
void WaylandTextInput::RecordExternalChange(const TextInputState& state) {
    if (!deferred_external_change_) {
        const auto& imeState      = deferred_ime_state_ ? *deferred_ime_state_ : submitted_;
        deferred_external_change_ = !SameSurrounding(imeState, state);
    }
}

/**
 * @brief Submit candidate coordinates, content purpose and nearby text to the active IME.
 * @param view Source native window.
 * @param state Current client editor context.
 */
void WaylandTextInput::Update(WaylandWindow* view, const TextInputState& state) {
    if (view == keyboard_target_) {
        /*
         * Local XKB composition is independent of the optional text-input-v3 context.
         */
        ResetComposeIfFocusChanged(state);
    }
    SubmitState(view, state, false);
}

/**
 * @brief Identify updates that require surrounding text and a candidate rectangle.
 * @param view Window originating the update.
 * @return True for an active compositor context outside an input transaction.
 */
bool WaylandTextInput::NeedsEditorContext(const WaylandWindow* view) const noexcept {
    return input_ && input_target_ == view && !dispatching_;
}

/**
 * @brief Send changed native state, starting a fresh session for a different editor.
 * @param view Native editor window.
 * @param state Current editor snapshot.
 * @param fromInputMethod True when the compositor caused the context change.
 */
void WaylandTextInput::SubmitState(
    WaylandWindow*        view,
    const TextInputState& state,
    bool                  fromInputMethod) {
    if (!NeedsEditorContext(view) || view->IsClosed()) {
        return;
    }
    const bool newEditor = state.enabled_ && (!submitted_.enabled_ ||
                                              submitted_.focus_session_ != state.focus_session_ ||
                                              submitted_.password_ != state.password_);
    if (!newEditor && awaiting_serial_ && state.enabled_) {
        /*
         * The compositor has not yet acknowledged the last client state. Keep the source of
         * deferred changes without sending a new revision ahead of that acknowledgement.
         */
        if (fromInputMethod) {
            deferred_ime_state_ = state;
        } else {
            RecordExternalChange(state);
        }
        return;
    }
    if (!newEditor && !Changed(submitted_, state)) {
        deferred_ime_state_.reset();
        deferred_external_change_ = false;
        return;
    }
    const auto encode = [&] {
        if (state.surrounding_ || state.GetTextLength() != state.text_.size()) {
            return state.surrounding_;
        }
        return MakeUtf8SurroundingText(state, kNativeSurroundingLimit);
    };
    auto surrounding =
        state.enabled_
            ? (newEditor || !SameSurrounding(submitted_, state) ? encode() : surrounding_)
            : std::nullopt;
    if (!state.enabled_) {
        wl_proxy_marshal_flags(input_, 2, nullptr, 1, 0);
        ClearInputState();
    } else {
        /*
         * A new enable clears any prior private or no-longer-representable surrounding text.
         */
        const bool reset = newEditor || surrounding_.has_value() != surrounding.has_value();
        if (reset) {
            if (newEditor) {
                ClearPendingInput();
                awaiting_serial_   = false;
                composing_         = false;
                activation_serial_ = serial_ + 1;
            }
            wl_proxy_marshal_flags(input_, 1, nullptr, 1, 0);
        }
        constexpr std::uint32_t kPasswordHints   = 0x40 | 0x80;
        constexpr std::uint32_t kMultilineHint   = 0x200;
        constexpr std::uint32_t kNumberPurpose   = 3;
        constexpr std::uint32_t kPasswordPurpose = 8;
        const auto              hint =
            state.password_ ? kPasswordHints : (state.multiline_ ? kMultilineHint : 0u);
        const auto purpose =
            state.password_ ? kPasswordPurpose : (state.numeric_ ? kNumberPurpose : 0u);
        wl_proxy_marshal_flags(input_, 5, nullptr, 1, 0, hint, purpose);
        if (surrounding && (reset || surrounding != surrounding_)) {
            if ((!fromInputMethod || deferred_external_change_) && !newEditor) {
                constexpr std::uint32_t kOtherChange = 1;
                wl_proxy_marshal_flags(input_, 4, nullptr, 1, 0, kOtherChange);
            }
            wl_proxy_marshal_flags(
                input_,
                3,
                nullptr,
                1,
                0,
                surrounding->text_.c_str(),
                static_cast<int>(surrounding->cursor_),
                static_cast<int>(surrounding->anchor_));
            surrounding_serial_ = serial_ + 1;
        }
        if (state.height_ > 0) {
            wl_proxy_marshal_flags(
                input_,
                6,
                nullptr,
                1,
                0,
                static_cast<int>(state.x_),
                static_cast<int>(state.y_),
                1,
                std::max(1, static_cast<int>(state.height_)));
        }
    }
    submitted_ = state;
    submitted_.surrounding_.reset();
    surrounding_ = std::move(surrounding);
    deferred_ime_state_.reset();
    deferred_external_change_ = false;
    wl_proxy_marshal_flags(input_, 7, nullptr, 1, 0);
    ++serial_;
}

/**
 * @brief Register a text-input-v3 object and process its batched events.
 */
void WaylandTextInput::BindSeat() {
    if (!manager_ || !seat_ || input_) {
        return;
    }
    input_ = wl_proxy_marshal_flags(manager_, 1, &kInputInterface, 1, 0, nullptr, seat_);
    if (!input_) {
        return;
    }
    serial_ = 0;
    static void (*kListener[])(void){
        reinterpret_cast<void (*)(void)>(+[](void* data, wl_proxy*, wl_surface* surface) {
            /*
             * A queued IME enter can outlive the surface that originally received focus.
             */
            if (!surface) {
                return;
            }
            auto& self         = *static_cast<WaylandTextInput*>(data);
            self.input_target_ = static_cast<WaylandWindow*>(wl_surface_get_user_data(surface));
            self.ClearInputState();
            if (auto* view = self.input_target_) {
                self.Update(view, view->GetEditorState(TextInputQuery::VISIBLE_SURROUNDING));
            }
        }),
        reinterpret_cast<void (*)(void)>(+[](void* data, wl_proxy*, wl_surface*) {
            auto& self = *static_cast<WaylandTextInput*>(data);
            auto* view = std::exchange(self.input_target_, nullptr);
            self.ClearInputState();
            if (view) {
                TextInputEvent event;
                event.type_ = TextInputEvent::Type::UNMARK;
                view->ForwardTextInput(event);
            }
        }),
        reinterpret_cast<void (*)(void)>(
            +[](void* data, wl_proxy*, const char* text, int start, int end) {
                auto& self          = *static_cast<WaylandTextInput*>(data);
                self.preedit_       = text ? std::optional<std::string>(text) : std::nullopt;
                self.preedit_start_ = start;
                self.preedit_end_   = end;
            }),
        reinterpret_cast<void (*)(void)>(+[](void* data, wl_proxy*, const char* text) {
            static_cast<WaylandTextInput*>(data)->commit_ =
                text ? std::optional<std::string>(text) : std::nullopt;
        }),
        reinterpret_cast<void (*)(void)>(
            +[](void* data, wl_proxy*, std::uint32_t before, std::uint32_t after) {
                auto& self          = *static_cast<WaylandTextInput*>(data);
                self.delete_before_ = before;
                self.delete_after_  = after;
            }),
        reinterpret_cast<void (*)(void)>(+[](void* data, wl_proxy*, std::uint32_t serial) {
            static_cast<WaylandTextInput*>(data)->Done(serial);
        }),
    };
    wl_proxy_add_listener(input_, kListener, this);
}

/**
 * @brief Dispatch a physical key and arm repeats when the XKB keymap permits.
 * @param serial Compositor keyboard serial.
 * @param time Compositor event time in milliseconds.
 * @param key Native Wayland evdev key number.
 * @param state Physical key state sent by the compositor.
 */
void WaylandTextInput::OnKey(
    std::uint32_t serial,
    std::uint32_t time,
    std::uint32_t key,
    std::uint32_t state) {
    auto* view = keyboard_target_;
    if (state == WL_KEYBOARD_KEY_STATE_RELEASED) {
        repeat_.Release(key);
        if (keys_ && view) {
            view->ForwardKeyInput(MakeKeyEvent(keys_, key, time, false));
        }
        return;
    }
    if (state != WL_KEYBOARD_KEY_STATE_PRESSED || !keys_ || !view) {
        return;
    }
    view->RecordKeyboardSerial(serial);
    const auto editor = view->GetEditorState(TextInputQuery::SUMMARY);
    if (!view->IsInputBlocked() && xkb_keymap_key_repeats(xkb_state_get_keymap(keys_), key + 8)) {
        repeat_.Press(key, editor.focus_session_, WaylandKeyRepeat::Clock::now());
    }
    DispatchKey(*view, key, time, editor);
}

/**
 * @brief Bound the current native wait when a physical key is held.
 * @param timeout Maximum poll time from the application and clipboard.
 * @return Earlier wait, rounded up to the poll timer's millisecond resolution.
 */
std::chrono::milliseconds WaylandTextInput::LimitRepeatWait(
    std::chrono::milliseconds timeout) const noexcept {
    if (const auto due = repeat_.GetDeadline()) {
        const auto remaining =
            std::chrono::ceil<std::chrono::milliseconds>(*due - WaylandKeyRepeat::Clock::now());
        return std::min(timeout, std::max(remaining, std::chrono::milliseconds::zero()));
    }
    return timeout;
}

/**
 * @brief Dispatch a due repeat while the original window and focus session are still active.
 */
void WaylandTextInput::DispatchKeyRepeat() {
    const auto due = repeat_.GetDeadline();
    if (!due || WaylandKeyRepeat::Clock::now() < *due) {
        return;
    }
    auto* view = keyboard_target_;
    if (!view || view->IsClosed() || view->IsInputBlocked()) {
        repeat_.Cancel();
        return;
    }
    const auto editor = view->GetEditorState(TextInputQuery::SUMMARY);
    if (const auto key = repeat_.Take(WaylandKeyRepeat::Clock::now(), editor.focus_session_)) {
        DispatchKey(*view, *key, 0, editor);
    }
}

/**
 * @brief Translate a key using the XKB map, current modifiers and optional compose sequence.
 * @param view Active native keyboard target.
 * @param key Native Wayland evdev key number.
 * @param time Native timestamp, or zero for application-generated repeat.
 * @param state Current editor context.
 */
void WaylandTextInput::DispatchKey(
    WaylandWindow&        view,
    std::uint32_t         key,
    std::uint32_t         time,
    const TextInputState& state) {
    ResetComposeIfFocusChanged(state);
    const auto native  = MakeKeyEvent(keys_, key, time, true);
    const auto command = GetCommand(native.symbol_, native.control_, native.shift_, state.enabled_);
    if (command) {
        if (view.ForwardKeyInput(native) ||
            view.ForwardTextInput(MakeTextCommand(
                *command, native.shift_ || native.symbol_ == XKB_KEY_ISO_Left_Tab))) {
            return;
        }
    }
    if (!state.enabled_ || native.control_) {
        if (!command) {
            view.ForwardKeyInput(native);
        }
        return;
    }

    bool composed = false;
    if (compose_ && xkb_compose_state_feed(compose_, native.symbol_) == XKB_COMPOSE_FEED_ACCEPTED) {
        const auto status = xkb_compose_state_get_status(compose_);
        if (status == XKB_COMPOSE_COMPOSING) {
            compose_focus_session_ = state.focus_session_;
            repeat_.Cancel();
            return;
        }
        if (status == XKB_COMPOSE_CANCELLED) {
            ResetCompose();
            return;
        }
        composed = status == XKB_COMPOSE_COMPOSED;
    }

    /*
     * A Compose result goes through the IME route instead of inserting the final raw key.
     */
    if (!composed && !command && view.ForwardKeyInput(native)) {
        return;
    }

    const auto readText = [&](char* buffer, std::size_t capacity) {
        return composed ? xkb_compose_state_get_utf8(compose_, buffer, capacity)
                        : xkb_state_key_get_utf8(keys_, native.code_, buffer, capacity);
    };
    char local[128]{};
    auto size = readText(local, sizeof(local));
    if (composed && size == 0) {
        ResetCompose();
        composed = false;
        size     = readText(local, sizeof(local));
    }
    const char* text = local;
    std::string overflow;
    if (size >= static_cast<int>(sizeof(local))) {
        /*
         * XKB reports the full size even after truncating the supplied UTF-8 buffer.
         */
        overflow.resize(static_cast<std::size_t>(size) + 1);
        if (readText(overflow.data(), overflow.size()) != size) {
            size = 0;
        }
        text = overflow.data();
    }
    if (composed) {
        ResetCompose();
    }
    if (size > 0 && static_cast<unsigned char>(text[0]) >= 32 && text[0] != 127) {
        TextInputEvent event;
        event.type_ = TextInputEvent::Type::COMMIT;
        event.text_ = ToUtf16(std::string_view(text, static_cast<std::size_t>(size)));
        view.ForwardTextInput(event);
    }
}

/**
 * @brief Apply an input-method transaction, then refresh the context once.
 * @param serial Last compositor-acknowledged client commit.
 */
void WaylandTextInput::Done(std::uint32_t serial) {
    auto view =
        input_target_
            ? std::static_pointer_cast<WaylandWindow>(input_target_->weak_from_this().lock())
            : nullptr;
    const auto result  = std::exchange(commit_, {});
    const auto preedit = std::exchange(preedit_, {});
    const auto before  = std::exchange(delete_before_, 0);
    const auto after   = std::exchange(delete_after_, 0);
    const auto start   = std::exchange(preedit_start_, -1);
    const auto end     = std::exchange(preedit_end_, -1);
    if (!view || !submitted_.enabled_ || !IsCurrent(serial, activation_serial_)) {
        return;
    }

    auto       state    = view->GetEditorState(TextInputQuery::SUMMARY);
    const auto focus    = submitted_.focus_session_;
    const auto password = submitted_.password_;
    if (!state.enabled_ || state.focus_session_ != focus || state.password_ != password) {
        SubmitState(view.get(), view->GetEditorState(TextInputQuery::VISIBLE_SURROUNDING), false);
        return;
    }

    if (awaiting_serial_) {
        /*
         * A programmatic edit can precede the acknowledgement without an intervening draw.
         */
        RecordExternalChange(state);
    }
    awaiting_serial_                   = serial != serial_;
    const Utf8SurroundingText* context = nullptr;
    if ((before || after) && surrounding_ && IsCurrent(serial, surrounding_serial_) &&
        SameSurrounding(state, submitted_)) {
        context = &*surrounding_;
    }
    if (!result && context && state.marked_replacement_ && context->first_ != context->last_ &&
        context->GetReplacementRange(before, after)) {
        /*
         * A deletion-only transaction must keep committed text covered by the preedit.
         */
        state = view->GetEditorState(TextInputQuery::TEXT);
    }
    const auto edit = MakeUtf8SurroundingEdit(
        state,
        context,
        before,
        after,
        result ? std::optional<std::string_view>(*result) : std::nullopt);
    const bool hasPreedit = preedit && !preedit->empty();
    if (!edit && !composing_ && !hasPreedit) {
        SubmitState(view.get(), view->GetEditorState(TextInputQuery::VISIBLE_SURROUNDING), true);
        return;
    }
    {
        dispatching_ = true;
        const XOS::Common::ScopeExit finish([&]() noexcept { dispatching_ = false; });
        if (edit) {
            view->ForwardTextInput(*edit);
        } else if (composing_ && !hasPreedit) {
            TextInputEvent event;
            event.type_ = TextInputEvent::Type::UNMARK;
            view->ForwardTextInput(event);
        }

        if (input_target_ != view.get() || view->IsClosed()) {
            return;
        }
        state = view->GetEditorState(TextInputQuery::SUMMARY);
        const bool sameEditor =
            state.enabled_ && state.focus_session_ == focus && state.password_ == password;
        composing_ = sameEditor && hasPreedit;
        if (composing_) {
            TextInputEvent event;
            event.type_            = TextInputEvent::Type::MARK;
            event.text_            = ToUtf16(*preedit);
            event.mark_start_      = GetUtf16Offset(*preedit, start).value_or(event.text_.size());
            event.mark_end_        = GetUtf16Offset(*preedit, end).value_or(event.text_.size());
            event.hide_mark_caret_ = start == -1 && end == -1;
            view->ForwardTextInput(event);
        }
    }
    if (input_target_ == view.get() && !view->IsClosed()) {
        SubmitState(view.get(), view->GetEditorState(TextInputQuery::VISIBLE_SURROUNDING), true);
    }
}

}
