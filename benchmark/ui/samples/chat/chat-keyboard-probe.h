/**
 * @file chat-keyboard-probe.h
 * @brief Observes a real keyboard edit through editor dispatch and frame submission.
 */

#ifndef NXR_BENCHMARK_UI_SAMPLES_CHAT_CHAT_KEYBOARD_PROBE_H
#define NXR_BENCHMARK_UI_SAMPLES_CHAT_CHAT_KEYBOARD_PROBE_H

#include "ui/platform/window.h"
#include "ui/view/controller/basic/text-field.h"

#include <array>
#include <optional>
#include <string_view>

namespace XOS::UI::Sample {

/**
 * @brief Durations for one native keyboard edit verified against the composer's text.
 */
struct KeyboardSample {
    /**
     * @brief Time from dispatch at the editor to the confirmed text mutation.
     */
    Window::Clock::duration edit_work_;

    /**
     * @brief Time from confirmed editor mutation to the start of drawing its frame.
     */
    Window::Clock::duration wait_for_draw_;

    /**
     * @brief Time to prepare, draw and hand off the edited frame.
     */
    Window::Clock::duration frame_work_;

    /**
     * @brief Time from dispatch at the editor to backend acceptance of the edited frame.
     */
    Window::Clock::duration submission_;
};

/**
 * @brief Observe alternating insertion and deletion with one keyboard operation in flight.
 */
class ChatKeyboardProbe final {
public:

    /**
     * @brief Observe the editor's input and text-change events.
     * @param composer Editor that remains alive until after this probe is destroyed.
     */
    explicit ChatKeyboardProbe(TextField& composer);

    /**
     * @brief Detach exactly the listeners installed for this measurement.
     */
    ~ChatKeyboardProbe();

    ChatKeyboardProbe(const ChatKeyboardProbe&)            = delete;
    ChatKeyboardProbe& operator=(const ChatKeyboardProbe&) = delete;

    /**
     * @brief Arm the probe before sending a native input event.
     * @param insertion True for an ASCII insertion, false for Backspace.
     * @return True when the next operation can be measured.
     */
    [[nodiscard]] bool Arm(bool insertion);

    /**
     * @brief Determine whether the previous key still needs an edited frame.
     * @return True when the driver should wait before sending another key.
     */
    [[nodiscard]] bool IsPending() const noexcept;

    /**
     * @brief Check whether the observed keyboard sequence is still usable.
     * @return False after an unexpected, disconnected or duplicate edit.
     */
    [[nodiscard]] bool IsValid() const noexcept;

    /**
     * @brief Complete the sample when the submitted frame began after the verified edit.
     * @param frame Frame accepted by the native backend.
     * @return Completed sample or no value while the expected frame is pending.
     */
    [[nodiscard]] std::optional<KeyboardSample> ObserveFrame(const FrameSubmission& frame);

private:

    /**
     * @brief Record when the matching input reaches view dispatch.
     * @param event Editor-targeted text event or command.
     */
    void OnInput(const ViewEvent& event);

    /**
     * @brief Validate that input produced the expected committed composer text.
     * @param event Text change notification containing the committed text.
     */
    void OnChanged(const ViewEvent& event);

    /**
     * @brief Borrowed editor whose native counters and text are being measured.
     */
    TextField& composer_;

    /**
     * @brief Listener identities for text input, key commands and text changes.
     */
    std::array<Element::ListenerId, 3> listeners_;

    /**
     * @brief Time at which the current key reached editor dispatch.
     */
    std::optional<Window::Clock::time_point> dispatched_;

    /**
     * @brief Time at which the current key changed the editor contents.
     */
    std::optional<Window::Clock::time_point> changed_;

    /**
     * @brief Expected text after the current key.
     */
    std::string_view expected_;

    /**
     * @brief Whether the current key has been requested and has no qualifying submission yet.
     */
    bool pending_ = false;

    /**
     * @brief Whether the native sequence has remained consistent.
     */
    bool valid_ = true;
};

}

#endif
