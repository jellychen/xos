/**
 * @file tool-bar.h
 * @brief Present bound commands as toolbar actions.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_BASIC_TOOL_BAR_H
#define XOS_UI_VIEW_CONTROLLER_BASIC_TOOL_BAR_H

#include "command-bar.h"

namespace XOS::UI {

#if !defined(XOS_UI_DISABLE_VIEW_TOOL_BAR)
/**
 * @brief Command bar presenting actions in a horizontal tool strip.
 */
class ToolBar final : public CommandBar {
public:

    /**
     * @brief Initialize the tool bar.
     */
    ToolBar() : CommandBar(false) {
    }

    /**
     * @brief Populate the tool bar from registered action names.
     * @param scope Scope for commands.
     * @param names Registered names in display order.
     * @param error Receives diagnostic text on failure.
     * @return True if the change to commands was accepted.
     */
    bool SetCommands(const Bindings& scope, std::string_view names, std::string* error = nullptr) {
        return SetItems(scope, names, error);
    }

    using CommandBar::SetRaised;
    using CommandBar::SetShowLabels;
};
#endif

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_CONTROLLER_BASIC_TOOL_BAR_H
