/**
 * @file event.h
 * @brief Defines capture, target, bubble and default-action semantics for view events.
 */

#ifndef NXR_UI_VIEW_BASE_EVENT_H
#define NXR_UI_VIEW_BASE_EVENT_H

#include "../../backend/pointer-event.h"
#include "../../backend/file-drop-event.h"
#include "../../backend/text-input-event.h"
#include "../../backend/web-navigation-event.h"

#include "include/core/SkPoint.h"
#include "common/container/inlined-vector.h"

#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace XOS::UI {

class Element;
class ElementHost;

/**
 * @brief Identifies the phase in which a view observes a dispatched event.
 */
enum class EventPhase {
    /**
     * @brief Traverse from the tree root toward the event target.
     */
    CAPTURE,

    /**
     * @brief Deliver directly to the initial target.
     */
    TARGET,

    /**
     * @brief Traverse from the target back toward the root.
     */
    BUBBLE,
};

/**
 * @brief Borrows the target, listener and payload for one view event dispatch.
 */
class ViewEvent final {
public:

    /**
     * @brief Payload of a pointer, keyboard command or semantic component event.
     */
    using Value = std::variant<
        std::monostate,
        PointerEvent,
        bool,
        float,
        std::string,
        double,
        TextCommand,
        FileDropEvent,
        WebNavigationEvent>;

    /**
     * @brief Look up the case-sensitive event name.
     * @return Borrowed event name, valid through dispatch.
     */
    [[nodiscard]] std::string_view GetType() const noexcept;

    /**
     * @brief Read the active event phase.
     * @return Capture, target or bubble.
     */
    [[nodiscard]] EventPhase GetPhase() const noexcept;

    /**
     * @brief Read the view originally chosen for dispatch.
     * @return Borrowed target retained throughout dispatch.
     */
    [[nodiscard]] Element& GetTarget() const noexcept;

    /**
     * @brief Read the view currently receiving the event.
     * @return Borrowed receiver retained throughout dispatch.
     */
    [[nodiscard]] Element& GetCurrentTarget() const noexcept;

    /**
     * @brief Access the current event payload.
     * @return Borrowed pointer or value. Pointer coordinates are local to the current receiver.
     */
    [[nodiscard]] const Value& GetValue() const noexcept;

    /**
     * @brief Read the original point of a native pointer or wheel event.
     * @return Logical window-client coordinates, or no point for a semantic event.
     */
    [[nodiscard]] std::optional<SkPoint> GetWindowPointerPosition() const noexcept;

    /**
     * @brief Keep the event on the current view after its remaining listeners run.
     */
    void StopPropagation() noexcept;

    /**
     * @brief Stop remaining listeners and any traversal to another view.
     */
    void StopImmediatePropagation() noexcept;

    /**
     * @brief Suppress the default control response without changing propagation.
     */
    void PreventDefault() noexcept;

    /**
     * @brief Check whether a receiver suppressed the default action.
     * @return True once PreventDefault was called.
     */
    [[nodiscard]] bool IsDefaultPrevented() const noexcept;

private:

    friend class Element;
    friend class ElementHost;

    /**
     * @brief Initialize a dispatch-local event.
     * @param type Case-sensitive event name.
     * @param target Initial event target.
     * @param value Owned dispatch payload.
     */
    ViewEvent(std::string_view type, Element& target, Value value);

    /**
     * @brief Event name kept stable while listeners mutate the emitter.
     */
    Common::SmallVector<char, 48> type_;

    /**
     * @brief Initial target retained by the dispatch path.
     */
    Element& target_;

    /**
     * @brief Current receiver, retained by the dispatch path.
     */
    Element* current_;

    /**
     * @brief Current phase.
     */
    EventPhase phase_ = EventPhase::TARGET;

    /**
     * @brief Dispatch payload, localized for each pointer receiver.
     */
    Value value_;

    /**
     * @brief Stable window point shared by all receivers of a native pointer event.
     */
    std::optional<SkPoint> window_pointer_;

    /**
     * @brief True once further propagation across views has been canceled.
     */
    bool propagation_stopped_ = false;

    /**
     * @brief True once remaining listeners on the active view have been canceled.
     */
    bool immediate_stopped_ = false;

    /**
     * @brief True once the component's default action was canceled.
     */
    bool default_prevented_ = false;
};

}

#endif
