/**
 * @file chat-keyboard-probe.cc
 * @brief Pairs confirmed keyboard edits with the first eligible native submission.
 */

#include "chat-keyboard-probe.h"

#include <algorithm>

namespace XOS::UI::Sample {

/**
 * @brief Register target listeners without changing the composer's default editing behavior.
 * @param composer Live editor measured by the native benchmark.
 */
ChatKeyboardProbe::ChatKeyboardProbe(TextField& composer)
    : composer_(composer),
      listeners_{
          composer.AddEventListener(
              "text-input",
              EventPhase::TARGET,
              [&](ViewEvent& event) { OnInput(event); }),
          composer.AddEventListener(
              "key-command",
              EventPhase::TARGET,
              [&](ViewEvent& event) { OnInput(event); }),
          composer.AddEventListener(
              "text-changed",
              EventPhase::TARGET,
              [&](ViewEvent& event) { OnChanged(event); }),
      } {
    valid_ = std::ranges::all_of(listeners_, [](auto id) { return id != 0; });
}

/**
 * @brief Remove the benchmark listeners before releasing their captured state.
 */
ChatKeyboardProbe::~ChatKeyboardProbe() {
    for (const auto listener : listeners_) {
        composer_.RemoveEventListener(listener);
    }
}

/**
 * @brief Start tracking one expected native edit after validating the preceding text.
 * @param insertion Whether the requested key inserts an ASCII character.
 * @return True when the probe can accept the requested key.
 */
bool ChatKeyboardProbe::Arm(bool insertion) {
    if (!valid_ || pending_ || composer_.GetText() != (insertion ? "" : "a")) {
        return false;
    }
    dispatched_.reset();
    changed_.reset();
    expected_ = insertion ? "a" : "";
    pending_  = true;
    return true;
}

/**
 * @brief Check whether another key would overlap the current sample.
 * @return True until the current edit has reached a qualifying frame.
 */
bool ChatKeyboardProbe::IsPending() const noexcept {
    return pending_;
}

/**
 * @brief Check the input sequence for invalid observation.
 * @return True while listeners and observed edits agree.
 */
bool ChatKeyboardProbe::IsValid() const noexcept {
    return valid_;
}

/**
 * @brief Start timing at the last matched dispatch before the committed change.
 * @param event Editor text input or command event.
 */
void ChatKeyboardProbe::OnInput(const ViewEvent& event) {
    if (!pending_ || changed_) {
        return;
    }
    const auto* command = std::get_if<TextCommand>(&event.GetValue());
    const bool  matches = expected_.empty() ? command && *command == TextCommand::BACKSPACE
                                            : event.GetType() == "text-input";
    if (matches) {
        dispatched_ = Window::Clock::now();
    }
}

/**
 * @brief Accept one expected change and retain its completion time.
 * @param event Editor notification containing the confirmed text.
 */
void ChatKeyboardProbe::OnChanged(const ViewEvent& event) {
    const auto* text = std::get_if<std::string>(&event.GetValue());
    if (pending_ && dispatched_ && !changed_ && text && *text == expected_) {
        changed_ = Window::Clock::now();
    } else {
        valid_ = false;
    }
}

/**
 * @brief Measure the first submission whose draw began after the committed edit.
 * @param frame Native frame reported by the same window as the editor.
 * @return Dispatch-based work and submission timings for one edit.
 */
std::optional<KeyboardSample> ChatKeyboardProbe::ObserveFrame(const FrameSubmission& frame) {
    if (!pending_ || !valid_ || !changed_ || frame.draw_started_ < *changed_) {
        return {};
    }
    if (frame.submitted_ < frame.draw_started_ || composer_.GetText() != expected_) {
        valid_ = false;
        return {};
    }
    pending_ = false;
    return KeyboardSample{
        *changed_ - *dispatched_,
        frame.draw_started_ - *changed_,
        frame.submitted_ - frame.draw_started_,
        frame.submitted_ - *dispatched_};
}

}
