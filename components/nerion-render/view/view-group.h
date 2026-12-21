/**
 * @file view-group.h
 * @brief Ordered collection of child views with a shared clip.
 */

#ifndef NXR_RENDER_VIEW_VIEW_GROUP_H
#define NXR_RENDER_VIEW_VIEW_GROUP_H

#include "view.h"

#include <concepts>
#include <memory>
#include <type_traits>

namespace XOS::Nerion {

/**
 * @brief Ordered collection of child views with a shared clip. Add later children to paint above
 * earlier ones.
 */
class ViewGroup : public View {
public:

    /**
     * @brief Create an empty detached composition group.
     */
    ViewGroup() = default;

    /**
     * @brief Transfer a detached group and update its children's parent links.
     * @param other Detached source group.
     */
    ViewGroup(ViewGroup&& other);

    /**
     * @brief Replace a detached group's content with another detached group.
     * @param other Source group.
     * @return This group after transfer.
     */
    ViewGroup& operator=(ViewGroup&& other);

    /**
     * @brief Clear all parent links before releasing the children.
     */
    ~ViewGroup() override;

    /**
     * @brief Append or reparent a View at the end of the paint order.
     * @param child View owner, which may also be retained by the caller.
     * @return The inserted View owner.
     * @throws std::invalid_argument If the child is empty, fixed to a transition or cyclic.
     */
    std::shared_ptr<View> AppendChild(std::shared_ptr<View> child);

    /**
     * @brief Move a View already owned by a group to this group's last slot.
     * @param child Existing group child.
     * @return The inserted View owner.
     */
    std::shared_ptr<View> AppendChild(View& child);

    /**
     * @brief Insert a View before a direct child, or append when before is null.
     * @param child Owned View to insert or move.
     * @param before Direct child selecting the new position.
     * @return The inserted View owner.
     * @throws std::invalid_argument If the child, reference or ancestry is invalid.
     */
    std::shared_ptr<View> InsertBefore(std::shared_ptr<View> child, const View* before);

    /**
     * @brief Move a View currently owned by a group before the supplied sibling.
     * @param child Existing group child.
     * @param before Direct child selecting the position, or null to append.
     * @return The inserted View owner.
     */
    std::shared_ptr<View> InsertBefore(View& child, const View* before);

    /**
     * @brief Replace a direct child in paint order.
     * @param replacement View to insert or move into the child's position.
     * @param child Direct child to replace.
     * @return The removed View, or the same attached View for self replacement.
     */
    std::shared_ptr<View> ReplaceChild(std::shared_ptr<View> replacement, const View& child);

    /**
     * @brief Detach a direct child without clearing its completed device image.
     * @param child Direct child to detach.
     * @return Detached owner, which can be reattached to a group.
     * @throws std::invalid_argument If the View is not a direct child.
     */
    std::shared_ptr<View> RemoveChild(const View& child);

    /**
     * @brief Borrow the bottom-most direct child, or null when empty.
     */
    [[nodiscard]] View* FirstChild() const noexcept {
        return children_.empty() ? nullptr : children_.front().get();
    }

    /**
     * @brief Borrow the top-most direct child, or null when empty.
     */
    [[nodiscard]] View* LastChild() const noexcept {
        return children_.empty() ? nullptr : children_.back().get();
    }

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
        auto owned  = std::make_shared<Child>(std::forward<T>(child));
        AppendChild(owned);
        return *owned;
    }

    /**
     * @brief Borrow the children in paint order until the group is edited.
     */
    [[nodiscard]] std::span<const std::shared_ptr<View>> Children() const noexcept {
        return children_;
    }

private:

    /**
     * @brief Find the direct child entry by its address.
     * @param child Address used to look up the child.
     * @return Iterator in the child list or its end.
     */
    [[nodiscard]] std::vector<std::shared_ptr<View>>::const_iterator ChildEntry(
        const View* child) const noexcept;

    /**
     * @brief Detach the child at a validated iterator.
     * @param entry Direct child entry.
     * @return The formerly attached View.
     */
    std::shared_ptr<View> DetachChild(
        std::vector<std::shared_ptr<View>>::const_iterator entry) noexcept;

    /**
     * @brief Obtain an owner for a View currently attached to another group.
     * @param child Borrowed View within a group.
     * @return Shared owner that survives its detachment.
     */
    [[nodiscard]] static std::shared_ptr<View> RetainAttached(View& child);

    /**
     * @brief Refresh child observer links after moving the group value.
     */
    void RelinkChildren() noexcept;

    /**
     * @brief Shared child owners in back-to-front composition order.
     */
    std::vector<std::shared_ptr<View>> children_;
};

}  // namespace XOS::Nerion
#endif
