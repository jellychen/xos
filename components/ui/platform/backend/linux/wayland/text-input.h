/**
 * @file text-input.h
 * @brief Declares Wayland text-input-v3 and XKB keyboard integration.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_LINUX_WAYLAND_TEXT_INPUT_H
#define NXR_UI_PLATFORM_BACKEND_LINUX_WAYLAND_TEXT_INPUT_H

#include "key-repeat.h"
#include "platform/pointer-event.h"
#include "platform/text-input-event.h"
#include "platform/text-input-state.h"
#include "platform/utf8-surrounding-text.h"

#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-compose.h>

#include <optional>

namespace XOS::UI::Detail {

class WaylandWindow;

/**
 * @brief Owns the current Wayland seat's keyboard layout and optional text-input-v3 context.
 */
class WaylandTextInput final {
public:

    /**
     * @brief Create an XKB keyboard context and optional locale compose table.
     */
    WaylandTextInput();

    /**
     * @brief Release keyboard, input-method and XKB state.
     */
    ~WaylandTextInput();

    /**
     * @brief Configure a new seat or detach the active seat.
     * @param seat Borrowed native seat or null.
     */
    void SetSeat(wl_seat* seat);

    /**
     * @brief Adopt a keyboard when the active seat advertises it.
     * @param keyboard Owned native keyboard or null when removed.
     */
    void SetKeyboard(wl_keyboard* keyboard);

    /**
     * @brief Transfer the seat's active Shift and Control state to a pointer action.
     * @param event Pointer event for the same Wayland seat.
     */
    void ApplyPointerModifiers(PointerEvent& event) const noexcept;

    /**
     * @brief Bind the optional Wayland input-method manager.
     * @param registry Borrowed native registry.
     * @param id Compositor-advertised global identity.
     */
    void Bind(wl_registry* registry, std::uint32_t id);

    /**
     * @brief Drop the input-method manager when its global disappears.
     * @param id Removed registry identity.
     */
    void Remove(std::uint32_t id);

    /**
     * @brief Drop focus references to a window before it is destroyed.
     * @param view Closing Wayland toplevel.
     */
    void Unregister(WaylandWindow* view) noexcept;

    /**
     * @brief Submit current editor data to the compositor.
     * @param view Native editor window.
     * @param state Current client editor snapshot.
     */
    void Update(WaylandWindow* view, const TextInputState& state);

    /**
     * @brief Check whether a window's next update needs bounded surrounding text.
     * @param view Window originating the update.
     * @return True for the compositor's active text-input-v3 target.
     */
    [[nodiscard]] bool NeedsEditorContext(const WaylandWindow* view) const noexcept;

    /**
     * @brief Respect the next held-key deadline when blocking in the native event loop.
     * @param timeout Maximum wait requested by application and connection work.
     * @return Maximum wait rounded up to the poll timer's millisecond resolution.
     */
    [[nodiscard]] std::chrono::milliseconds LimitRepeatWait(
        std::chrono::milliseconds timeout) const noexcept;

    /**
     * @brief Run a due repeat after native events had a chance to release the key or focus.
     */
    void DispatchKeyRepeat();

private:

    /**
     * @brief Transfer keyboard focus between surfaces and invalidate their caret rendering.
     * @param target Focused toplevel or null when the keyboard leaves it.
     */
    void SetKeyboardTarget(WaylandWindow* target) noexcept;

    /**
     * @brief Discard an unfinished local compose sequence.
     */
    void ResetCompose() noexcept;

    /**
     * @brief Discard pending local input when it no longer belongs to the active editor.
     * @param state Snapshot of the keyboard target's current editor.
     */
    void ResetComposeIfFocusChanged(const TextInputState& state) noexcept;

    /**
     * @brief Create a new seat-scoped text-input-v3 proxy.
     */
    void BindSeat();

    /**
     * @brief Forget context and staged edits when the native focus or protocol object changes.
     */
    void ClearInputState() noexcept;

    /**
     * @brief Discard events that belong to the previous native editing session.
     */
    void ClearPendingInput() noexcept;

    /**
     * @brief Preserve an external context change while a matching acknowledgement is pending.
     * @param state Current snapshot of the same editor.
     */
    void RecordExternalChange(const TextInputState& state);

    /**
     * @brief Publish editor context without sending state during a mismatched transaction.
     * @param view Native editor window.
     * @param state Current editor snapshot.
     * @param fromInputMethod True when the context changed in response to a native edit.
     */
    void SubmitState(WaylandWindow* view, const TextInputState& state, bool fromInputMethod);

    /**
     * @brief Process a physical keyboard event and update the held-key schedule.
     * @param serial Compositor input serial.
     * @param time Compositor key timestamp in milliseconds.
     * @param key Linux evdev key number.
     * @param state Wayland's pressed or released state.
     */
    void OnKey(std::uint32_t serial, std::uint32_t time, std::uint32_t key, std::uint32_t state);

    /**
     * @brief Dispatch a key using current modifiers and the local compose table.
     * @param view Active native keyboard target.
     * @param key Linux evdev key number.
     * @param time Native timestamp or zero for a repeat.
     * @param state Current editor context.
     */
    void DispatchKey(
        WaylandWindow&        view,
        std::uint32_t         key,
        std::uint32_t         time,
        const TextInputState& state);

    /**
     * @brief Apply the current native input-method transaction in protocol order.
     * @param serial Compositor serial identifying the corresponding client commit.
     */
    void Done(std::uint32_t serial);

    /**
     * @brief Native seat borrowed while the connection advertises it.
     */
    wl_seat* seat_ = nullptr;

    /**
     * @brief Owned native keyboard handle for the active seat.
     */
    wl_keyboard* keyboard_ = nullptr;

    /**
     * @brief Owned input method manager proxy, when the compositor supports it.
     */
    wl_proxy* manager_ = nullptr;

    /**
     * @brief Registry identifier of the input method manager.
     */
    std::uint32_t manager_id_ = 0;

    /**
     * @brief Owned text-input-v3 proxy associated with this native seat.
     */
    wl_proxy* input_ = nullptr;

    /**
     * @brief Surface currently receiving native hardware key events.
     */
    WaylandWindow* keyboard_target_ = nullptr;

    /**
     * @brief Surface currently eligible for text-input-v3 events.
     */
    WaylandWindow* input_target_ = nullptr;

    /**
     * @brief Locale-aware keyboard translation context.
     */
    xkb_context* xkb_ = nullptr;

    /**
     * @brief Compiled keyboard mapping and current modifiers.
     */
    xkb_state* keys_ = nullptr;

    /**
     * @brief Held-key deadline driven by compositor preferences and the Wayland poll loop.
     */
    WaylandKeyRepeat repeat_;

    /**
     * @brief Native compose state for dead keys and local compose sequences.
     */
    xkb_compose_state* compose_ = nullptr;

    /**
     * @brief Focus session that began the unfinished local compose sequence.
     */
    std::optional<std::uint64_t> compose_focus_session_;

    /**
     * @brief Last context sent to the compositor.
     */
    TextInputState submitted_;

    /**
     * @brief Most recent exact byte window advertised to the compositor.
     */
    std::optional<Utf8SurroundingText> surrounding_;

    /**
     * @brief Commit which activated the current editor's focus session.
     */
    std::uint32_t activation_serial_ = 0;

    /**
     * @brief Commit which changed the advertised byte window.
     */
    std::uint32_t surrounding_serial_ = 0;

    /**
     * @brief Pending composed string, absent when the current transaction has no preedit update.
     */
    std::optional<std::string> preedit_;

    /**
     * @brief Pending committed text, absent when the current transaction has no result.
     */
    std::optional<std::string> commit_;

    /**
     * @brief Requested UTF-8 byte count before the current selection.
     */
    std::uint32_t delete_before_ = 0;

    /**
     * @brief Requested UTF-8 byte count after the current selection.
     */
    std::uint32_t delete_after_ = 0;

    /**
     * @brief Native preedit selection start in UTF-8 bytes, or -1 for unspecified.
     */
    int preedit_start_ = -1;

    /**
     * @brief Native preedit moving endpoint in UTF-8 bytes, or -1 for unspecified.
     */
    int preedit_end_ = -1;

    /**
     * @brief Total commits sent on the active input-method object.
     */
    std::uint32_t serial_ = 0;

    /**
     * @brief True when an older compositor transaction must be acknowledged before resubmission.
     */
    bool awaiting_serial_ = false;

    /**
     * @brief Latest IME-produced context that could not yet be sent to the compositor.
     */
    std::optional<TextInputState> deferred_ime_state_;

    /**
     * @brief Whether an external edit or selection change must be reported with deferred context.
     */
    bool deferred_external_change_ = false;

    /**
     * @brief True when a preedit was delivered in the current protocol focus session.
     */
    bool composing_ = false;

    /**
     * @brief True when processing a compositor transaction to coalesce state resubmission.
     */
    bool dispatching_ = false;
};

}

#endif
