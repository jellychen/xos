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
    const Value       value_;

    /**
     * @brief Original and current receivers, shared with normal DOM lookups.
     */
    const NodeRef target_;
    const NodeRef current_;

    /**
     * @brief Propagation phase at callback entry.
     */
    const std::string phase_;

    /**
     * @brief Cancellation and propagation decisions applied when the callback returns.
     */
    bool prevented_;
    bool stopped_   = false;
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
