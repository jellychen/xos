/**
 * @file element-group.h
 * @brief Owns children of a Yoga flex container.
 */

#ifndef NXR_UI_VIEW_BASE_ELEMENT_GROUP_H
#define NXR_UI_VIEW_BASE_ELEMENT_GROUP_H

#include "element.h"

#include <span>

namespace XOS::UI {

/**
 * @brief A container with a single-parent Yoga child list.
 */
class ElementGroup : public Element {
public:

    /**
     * @brief Create an empty container using Yoga's default column direction.
     */
    ElementGroup();

    /**
     * @brief Attach a child at the end of the paint and layout order.
     * @param child Shared detached view.
     * @return True when attached. Existing parents and cycles are rejected.
     */
    bool AddChild(std::shared_ptr<Element> child);

    /**
     * @brief Insert a child at a specific Yoga and paint order position.
     * @param index Insertion index from zero through child count.
     * @param child Shared detached view.
     * @return True if attached.
     */
    virtual bool InsertChild(std::size_t index, std::shared_ptr<Element> child);

    /**
     * @brief Move an existing child within the same parent.
     * @param from Current child index.
     * @param to Final child index.
     * @return True for valid indices.
     */
    virtual bool MoveChild(std::size_t from, std::size_t to);

    /**
     * @brief Detach an existing child and its subtree.
     * @param child Direct child to remove.
     * @return An owned detached view, or null if the child was not found.
     */
    [[nodiscard]] virtual std::shared_ptr<Element> RemoveChild(const Element& child);

    /**
     * @brief Inspect children in Yoga insertion order.
     * @return Borrowed span valid until the child list is modified.
     */
    [[nodiscard]] std::span<const std::shared_ptr<Element>> GetChildren() const noexcept;

    /**
     * @brief Find the first matching child or descendant in insertion order.
     * @param id Nonempty declarative identifier.
     * @return Shared matching descendant, or null.
     */
    [[nodiscard]] std::shared_ptr<Element> FindViewById(std::string_view id) const;

protected:

    /**
     * @brief Create a container with optional frame preparation.
     * @param automaticFrame True to call the component's OnFrame hook before painting.
     */
    explicit ElementGroup(bool automaticFrame);

    /**
     * @brief Keep direct children in the ownership tree and opt into a bounded layout subset.
     * @pre Call before inserting any children.
     */
    void EnableSparseChildLayout();

    /**
     * @brief Publish the direct children participating in Yoga and live scene traversal.
     * @param children Unique direct children in the desired layout order.
     * @pre Enable sparse layout before calling this method.
     */
    void SetLayoutChildren(std::span<const std::shared_ptr<Element>> children);

    /**
     * @brief Control whether a direct child participates in layout, painting and input.
     * @param child Direct child to show or hide.
     * @param presented True to honor the child's own visibility setting.
     */
    void SetChildPresented(Element& child, bool presented) noexcept;

    /**
     * @brief Invalidate a direct child's raster caches during a batched container update.
     * @param child Direct child whose painted content changed.
     */
    void MarkChildPaintDirty(Element& child) noexcept;
};

/**
 * @brief Compatibility name for the original container base.
 */
using ViewGroup = ElementGroup;

}

#endif
