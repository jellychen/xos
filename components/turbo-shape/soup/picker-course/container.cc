/**
 * @file container.cc
 * @brief Container for polygon soup.
 */

#include "container.h"

namespace XOS::TS {

/**
 * @brief Transfers the soup picker container state from another instance.
 * @param other Instance whose contents can be moved.
 */
SoupPickerContainer::SoupPickerContainer(SoupPickerContainer&& other) {
    operator=(std::move(other));
}

/**
 * @brief Replaces the current state by moving from the source instance.
 * @param other Source instance whose state is moved.
 * @return Reference to the updated instance.
 */
SoupPickerContainer& SoupPickerContainer::operator=(SoupPickerContainer&& other) {
    selected_edges_count_       = other.selected_edges_count_;
    edges_selected_mask_        = std::move(other.edges_selected_mask_);
    other.selected_edges_count_ = 0;
    return *this;
}

}
