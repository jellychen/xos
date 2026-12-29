/**
 * @file command-list.h
 * @brief Resolve an ordered list of command identifiers and menu separators.
 */

#ifndef XOS_UI_VIEW_MODEL_COMMAND_LIST_H
#define XOS_UI_VIEW_MODEL_COMMAND_LIST_H

#include "bindings.h"

namespace XOS::UI::Detail {

/**
 * @brief Visit without allocating in the replay path. Empty keys and redundant dividers
 * are rejected before the caller swaps out an active command surface.
 * @param names Registered names in display order.
 * @param dividers Dividers.
 * @param visit Visitor returning false to stop enumeration.
 * @param error Receives diagnostic text on failure.
 * @return True if the operation succeeds.
 */
template <class Visit>
bool VisitCommandList(
    std::string_view names,
    bool             dividers,
    Visit&&          visit,
    std::string*     error = nullptr) {
    bool separator = true;
    for (;;) {
        const auto end = names.find('|');
        const auto key = names.substr(0, end);
        if (key.empty() || (key == "-" && (!dividers || separator || end == names.npos)) ||
            !visit(key)) {
            if (error) {
                *error = "invalid or unknown " + std::string(dividers ? "command" : "menu") + " '" +
                         std::string(key) + "'";
            }
            return false;
        }
        if (end == names.npos) {
            return true;
        }
        separator = key == "-";
        names.remove_prefix(end + 1);
    }
}

#if defined(__APPLE__) && !defined(XOS_UI_DISABLE_VIEW_MENU_BAR)
/**
 * @brief Install native application menus for the registered commands.
 * @param groups Groups.
 * @return A token that keeps the subscription active until released.
 */
Observation InstallAppKitMenus(const std::vector<std::shared_ptr<const Bindings::Menu>>& groups);
#endif

}

#endif  // XOS_UI_VIEW_MODEL_COMMAND_LIST_H
