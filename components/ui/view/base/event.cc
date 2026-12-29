/**
 * @file event.cc
 * @brief Implements the shared event object used by views and controls.
 */

#include "event.h"

#include <utility>

namespace XOS::UI {

/**
 * @brief Capture the event's initial target and data.
 * @param type Event name.
 * @param target Original view target.
 * @param value Dispatch data.
 */
ViewEvent::ViewEvent(std::string_view type, Element& target, Value value)
    : type_(type.begin(), type.end()),
      target_(target),
      current_(&target),
      value_(std::move(value)) {
}

/**
 * @brief Return the event's declarative type name.
 * @return Borrowed name.
 */
std::string_view ViewEvent::GetType() const noexcept {
    return {type_.data(), type_.size()};
}

/**
 * @brief Return the active dispatch phase.
 * @return Active phase.
 */
EventPhase ViewEvent::GetPhase() const noexcept {
    return phase_;
}

/**
 * @brief Return the original view target.
 * @return Element hit or chosen by the emitter.
 */
Element& ViewEvent::GetTarget() const noexcept {
    return target_;
}

/**
 * @brief Return the view receiving the current callback.
 * @return Retained receiver.
 */
Element& ViewEvent::GetCurrentTarget() const noexcept {
    return *current_;
}

/**
 * @brief Read the payload in the active listener's coordinate space.
 * @return Borrowed dispatch data.
 */
const ViewEvent::Value& ViewEvent::GetValue() const noexcept {
    return value_;
}

/**
 * @brief Return the pointer position before localization to each listener.
 * @return Original logical window point, when routed from native input.
 */
std::optional<SkPoint> ViewEvent::GetWindowPointerPosition() const noexcept {
    return window_pointer_;
}

/**
 * @brief Keep subsequent view receivers from observing this event.
 */
void ViewEvent::StopPropagation() noexcept {
    propagation_stopped_ = true;
}

/**
 * @brief Stop listener iteration as well as traversal.
 */
void ViewEvent::StopImmediatePropagation() noexcept {
    immediate_stopped_ = true;
    StopPropagation();
}

/**
 * @brief Cancel the semantic default action.
 */
void ViewEvent::PreventDefault() noexcept {
    default_prevented_ = true;
}

/**
 * @brief Read whether any listener canceled the default action.
 * @return True when default handling has been suppressed.
 */
bool ViewEvent::IsDefaultPrevented() const noexcept {
    return default_prevented_;
}

}
