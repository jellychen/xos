/**
 * @file view-group.h
 * @brief Ordered collection of child views with a shared clip.
 */

#ifndef NXR_VIEW_VIEW_GROUP_H
#define NXR_VIEW_VIEW_GROUP_H

#include "view.h"

#include <concepts>
#include <memory>
#include <type_traits>

namespace XOS::Nerion {

/**
 * @brief Ordered collection of child views with a shared clip. Add later children to paint above
 * earlier ones.
 */
class ViewGroup final : public View {
public:

    /**
     * @brief Transfer ownership and return a reference valid until the child is removed.
     * @param child Ownership of a concrete view.
     * @return Reference to the inserted view.
     */
    View& Add(std::unique_ptr<View> child);

    /**
     * @brief Remove a direct child and release its image after GPU submissions finish.
     */
    bool Remove(const View& child) noexcept;

    /**
     * @brief Clear this group's children and their retained image identities.
     */
    void Clear() noexcept;

    /**
     * @brief Add a concrete view by value, e.g. group.Add(SceneView{scene, camera}).
     * @tparam T Concrete movable view type.
     * @param child View value to move into the group.
     * @return Reference to the retained concrete view.
     */
    template <class T>
        requires std::derived_from<std::remove_cvref_t<T>, View>
    std::remove_cvref_t<T>& Add(T&& child) {
        using Child = std::remove_cvref_t<T>;
        return static_cast<Child&>(Add(std::make_unique<Child>(std::forward<T>(child))));
    }

    /**
     * @brief Borrow the children in paint order until the group is edited.
     */
    [[nodiscard]] std::span<const std::unique_ptr<View>> Children() const noexcept {
        return children_;
    }

private:

    /**
     * @brief Sole owners of the child views.
     */
    std::vector<std::unique_ptr<View>> children_;
};

}  // namespace XOS::Nerion
#endif
