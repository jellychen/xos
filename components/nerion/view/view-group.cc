/**
 * @file view-group.cc
 * @brief Implements child ownership for View Groups.
 */

#include "view-group.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Transfer ownership and return a reference valid until the child is removed.
 * @param child Ownership of a concrete view.
 * @return Reference to the inserted view.
 */
View& ViewGroup::Add(std::unique_ptr<View> child) {
    if (!child) {
        throw std::invalid_argument("Cannot add an empty view");
    }
    children_.push_back(std::move(child));
    return *children_.back();
}

/**
 * @brief Remove a direct child and release its image after GPU submissions finish.
 * @param child Direct child view to detach from the group.
 * @return True if the requested view was a direct child and was removed.
 */
bool ViewGroup::Remove(const View& child) noexcept {
    const auto entry = std::ranges::find(children_, &child, &std::unique_ptr<View>::get);
    if (entry == children_.end()) {
        return false;
    }
    children_.erase(entry);
    return true;
}

/**
 * @brief Clear this group's children and their retained image identities.
 */
void ViewGroup::Clear() noexcept {
    children_.clear();
}

}  // namespace XOS::Nerion
