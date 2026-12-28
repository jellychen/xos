#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::UI::Detail {

// Test the common replay path before allocating any captions. Validation completes
// before the control replaces its children or changes its selection.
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
