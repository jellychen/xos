/**
 * @file script-event.h
 * @brief Defines the script-owned snapshot of one synchronous UI dispatch.
 */

#ifndef COMPONENTS_UI_SCRIPTER_SCRIPT_EVENT_H
#define COMPONENTS_UI_SCRIPTER_SCRIPT_EVENT_H

#include "dom-node.h"

namespace XOS::UI::Scripter::Detail {

/**
 * @brief Captures data and decisions without retaining a borrowed native event pointer.
 */
struct ScriptEvent {
    /**
     * @brief Native event name and immutable payload snapshot.
     */
    const std::string type_;

    /**
     * @brief Event payload exposed to the script callback.
     */
    const Value value_;

    /**
     * @brief Original and current receivers, shared with normal DOM lookups.
     */
    const NodeRef target_;

    /**
     * @brief Active entry used for subsequent navigation.
     */
    const NodeRef current_;

    /**
     * @brief Propagation phase at callback entry.
     */
    const std::string phase_;

    /**
     * @brief Cancellation and propagation decisions applied when the callback returns.
     */
    bool prevented_;

    /**
     * @brief Whether propagation to further elements has been cancelled.
     */
    bool stopped_ = false;

    /**
     * @brief Whether the current listener list must stop immediately.
     */
    bool immediate_ = false;

    /**
     * @brief Check the cancellation state, including changes in this handler.
     * @return True when default handling should be skipped.
     */
    [[nodiscard]] bool IsPrevented() const {
        return prevented_;
    }

    /**
     * @brief Request cancellation of the default action.
     */
    void PreventDefault() {
        prevented_ = true;
    }

    /**
     * @brief Prevent delivery to subsequent nodes.
     */
    void StopPropagation() {
        stopped_ = true;
    }

    /**
     * @brief Prevent delivery to all remaining listeners.
     */
    void StopImmediatePropagation() {
        immediate_ = true;
    }
};

}

#endif
