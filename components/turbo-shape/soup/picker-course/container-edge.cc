/**
 * @file container-edge.cc
 * @brief Container edge for polygon soup.
 */

#include "container.h"

namespace XOS::TS {

/**
 * @brief Constructs the edges count.
 * @param count Number of entries to process.
 */
void SoupPickerContainer::ConstructEdgesCount(size_t count) {
    edges_selected_mask_.assign(count, false);
    selected_edges_count_ = 0;
}

/**
 * @brief Reports the number of selected edges.
 * @return Number of selected edges in the active range.
 */
size_t SoupPickerContainer::SelectedEdgesCount() const {
    return selected_edges_count_;
}

/**
 * @brief Retrieves the edges selected mask of the soup picker container.
 * @return Borrowed edges selected mask reference, valid while the underlying storage is unchanged.
 */
const std::vector<bool>& SoupPickerContainer::EdgesSelectedMask() const {
    return edges_selected_mask_;
}

/**
 * @brief Updates the edge selected.
 * @param index Zero-based element index.
 * @param selected Selection state.
 * @return True on success, false if the input or operation is invalid.
 * @throws std::out_of_range Index out of range.
 */
bool SoupPickerContainer::SetEdgeSelected(int index, bool selected) {
    if (index < 0 || index >= edges_selected_mask_.size()) {
        throw std::out_of_range("index out of range");
    }

    if (edges_selected_mask_.at(index) == selected) {
        return false;
    }

    if (selected) {
        selected_edges_count_++;
    } else {
        selected_edges_count_--;
    }

    edges_selected_mask_[index] = selected;

    return true;
}

/**
 * @brief Tests whether the soup picker container is edge selected.
 * @param index Zero-based element index.
 * @return True when the soup picker container is edge selected.
 * @throws std::out_of_range Index out of range.
 */
bool SoupPickerContainer::IsEdgeSelected(int index) const {
    if (index < 0 || index >= edges_selected_mask_.size()) {
        throw std::out_of_range("index out of range");
    }

    return edges_selected_mask_[index];
}

/**
 * @brief Clears the current edge selection.
 */
void SoupPickerContainer::DismissAllSelectedEdges() {
    if (selected_edges_count_ == 0) {
        return;
    }

    for (size_t i = 0; i < edges_selected_mask_.size(); ++i) {
        edges_selected_mask_[i] = false;
    }
    selected_edges_count_ = 0;
}

}
