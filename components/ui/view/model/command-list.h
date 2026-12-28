#pragma once

#include "bindings.h"

namespace XOS::UI::Detail {

// Visit without allocating in the replay path. Empty keys and redundant dividers
// are rejected before the caller swaps out an active command surface.
template<class Visit>
bool VisitCommandList(std::string_view names, bool dividers, Visit&& visit, std::string* error = nullptr) {
    bool separator = true;
    for (;;) {
        const auto end = names.find('|');
        const auto key = names.substr(0, end);
        if (key.empty() || (key == "-" && (!dividers || separator || end == names.npos)) ||
            !visit(key)) {
            if (error) *error = "invalid or unknown " + std::string(dividers ? "command" : "menu") +
                                " '" + std::string(key) + "'";
            return false;
        }
        if (end == names.npos) return true;
        separator = key == "-";
        names.remove_prefix(end + 1);
    }
}

#if defined(__APPLE__) && !defined(XOS_UI_DISABLE_VIEW_MENU_BAR)
Observation InstallAppKitMenus(const std::vector<std::shared_ptr<const Bindings::Menu>>& groups);
#endif

}
