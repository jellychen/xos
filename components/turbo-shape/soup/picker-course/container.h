/**
 * @file container.h
 * @brief Container for polygon soup.
 */

#ifndef TS_SOUP_PICKER_COURSE_CONTAINER_H
#define TS_SOUP_PICKER_COURSE_CONTAINER_H

#include "base/require.h"
#include "base/containers/noncopyable.h"

namespace XOS::TS {

/**
 * @brief Soup picker container for polygon soup.
 */
class SoupPickerContainer final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the soup picker container with its default state.
     */
    SoupPickerContainer() = default;

    /**
     * @brief Transfers the soup picker container state from another instance.
     * @param other Instance whose contents can be moved.
     */
    SoupPickerContainer(SoupPickerContainer&& other);

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    SoupPickerContainer& operator=(SoupPickerContainer&& other);

    /**
     * @brief Constructs the edges count.
     * @param count Number of entries to process.
     */
    void ConstructEdgesCount(size_t count);

    /**
     * @brief Reports the number of selected edges.
     * @return Number of selected edges in the active range.
     */
    size_t SelectedEdgesCount() const;

    /**
     * @brief Retrieves the edges selected mask of the soup picker container.
     * @return Borrowed edges selected mask reference, valid while the underlying storage is
     *     unchanged.
     */
    const std::vector<bool>& EdgesSelectedMask() const;

    /**
     * @brief Updates the edge selected.
     * @param index Zero-based element index.
     * @param selected Selection state.
     * @return True on success, false if the input or operation is invalid.
     */
    bool SetEdgeSelected(int index, bool selected);

    /**
     * @brief Tests whether the soup picker container is edge selected.
     * @param index Zero-based element index.
     * @return True when the soup picker container is edge selected.
     */
    bool IsEdgeSelected(int index) const;

    /**
     * @brief Clears the current edge selection.
     */
    void DismissAllSelectedEdges();

private:

    /**
     * @brief Number of selected edges entries.
     */
    size_t selected_edges_count_ = 0;

    /**
     * @brief Edges selected mask in storage order.
     */
    std::vector<bool> edges_selected_mask_;
};

}

#endif
