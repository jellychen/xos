/**
 * @file choice-items.h
 * @brief Parse and validate the ordered alternatives used by compact selection controls.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_BASIC_CHOICE_ITEMS_H
#define XOS_UI_VIEW_CONTROLLER_BASIC_CHOICE_ITEMS_H

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::UI::Detail {

/**
 * @brief Test the common replay path before allocating any captions. Validation completes
 * before the control replaces its children or changes its selection.
 * @param control Control.
 * @param value New property value.
 * @return True if the operation succeeds.
 */
template <class Control>
bool ApplyChoiceItems(Control& control, std::string_view value) {
    if (value.empty()) {
        return control.SetItems({});
    }
    const auto  current = control.GetItems();
    std::size_t count   = 0;
    bool        same    = true;
    for (auto rest = value;;) {
        const auto end  = rest.find('|');
        const auto item = rest.substr(0, end);
        if (item.empty()) {
            return false;
        }
        same = same && count < current.size() && current[count] == item;
        ++count;
        if (end == rest.npos) {
            break;
        }
        rest.remove_prefix(end + 1);
    }
    if (same && count == current.size()) {
        return true;
    }
    std::vector<std::string> items;
    items.reserve(count);
    for (;;) {
        const auto end = value.find('|');
        items.emplace_back(value.substr(0, end));
        if (end == value.npos) {
            break;
        }
        value.remove_prefix(end + 1);
    }
    return control.SetItems(std::move(items));
}

}

#endif  // XOS_UI_VIEW_CONTROLLER_BASIC_CHOICE_ITEMS_H
